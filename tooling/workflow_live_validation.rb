#!/usr/bin/env ruby

require "fileutils"
require "json"
require "optparse"
require "socket"
require "tmpdir"
require "timeout"
require "time"

module WorkflowLiveValidation
  class ValidationError < StandardError; end

  class BridgeClient
    attr_reader :events

    def initialize(host, port, timeout_seconds: 15)
      @socket = TCPSocket.new(host, port)
      @socket.sync = true
      @timeout_seconds = timeout_seconds
      @next_id = 1
      @events = []
      @responses = {}
      read_ready
    end

    def close
      @socket.close unless @socket.closed?
    rescue IOError
      nil
    end

    def request(operation, fields = {}, timeout_seconds: @timeout_seconds)
      id = (@next_id += 1).to_s
      payload = fields.merge("id" => id, "op" => operation)
      @socket.write(JSON.generate(payload) + "\n")
      response = wait_for(timeout_seconds) { @responses.delete(id) }
      raise ValidationError, "bridge request timed out: #{operation}" unless response
      unless response["ok"]
        raise ValidationError,
              "bridge request failed: #{operation}: #{response["error"] || response.inspect}"
      end
      response
    end

    def wait_event(timeout_seconds: @timeout_seconds, &predicate)
      event = take_event(&predicate)
      return event if event

      wait_for(timeout_seconds) do
        event = take_event(&predicate)
        event
      end
    end

    def clear_events
      @events.clear
    end

  private

    def read_ready
      message = wait_for(@timeout_seconds) do
        pump_once(0.25)
        @ready
      end
      raise ValidationError, "EngineHost bridge did not send ready" unless message
    end

    def wait_for(timeout_seconds)
      deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) + timeout_seconds
      loop do
        value = yield
        return value if value

        remaining = deadline - Process.clock_gettime(Process::CLOCK_MONOTONIC)
        return nil if remaining <= 0
        pump_once([remaining, 0.25].min)
      end
    end

    def pump_once(timeout_seconds)
      ready = IO.select([@socket], nil, nil, timeout_seconds)
      return unless ready

      line = @socket.gets
      raise ValidationError, "EngineHost bridge disconnected" if line.nil?
      object = JSON.parse(line)
      case object["type"]
      when "ready"
        @ready = object
      when "event"
        @events << object
      else
        id = object["id"].to_s
        @responses[id] = object unless id.empty?
      end
    rescue JSON::ParserError => error
      raise ValidationError, "invalid JSON from EngineHost: #{error.message}"
    end

    def take_event(&predicate)
      index = @events.index(&predicate)
      index ? @events.delete_at(index) : nil
    end
  end

  class DisposablePackage
    attr_reader :path

    def initialize(package:, profile:, staging_root:)
      @package = File.expand_path(package)
      @profile = File.expand_path(profile)
      @staging_root = File.expand_path(staging_root)
    end

    def prepare
      raise ValidationError, "package not found: #{@package}" unless Dir.exist?(@package)
      raise ValidationError, "EngineHost missing: #{@package}" unless File.file?(File.join(@package, "EngineHost.exe"))
      raise ValidationError, "EngineCtl missing: #{@package}" unless File.file?(File.join(@package, "EngineCtl.exe"))
      raise ValidationError, "profile not found: #{@profile}" unless File.file?(@profile)

      FileUtils.mkdir_p(@staging_root)
      @path = Dir.mktmpdir("graydr-workflow-live-", @staging_root)
      FileUtils.cp_r(Dir.children(@package).map { |name| File.join(@package, name) }, @path)
      profile_target = File.join(@path, "profiles", "default", "client.ini")
      FileUtils.mkdir_p(File.dirname(profile_target))
      FileUtils.cp(@profile, profile_target)
      FileUtils.mkdir_p(File.join(@path, "scripts", "live-validation"))
      @path
    end

    def write_script(name, source)
      raise ValidationError, "disposable package is not prepared" unless @path
      script = File.join(@path, "scripts", "live-validation", "#{name}.lua")
      File.binwrite(script, source.gsub("\n", "\r\n"))
      script
    end

    def cleanup
      return unless @path && Dir.exist?(@path)
      FileUtils.remove_entry_secure(@path)
      @path = nil
    end
  end

  class Runner
    DEFAULT_SCENARIO_TIMEOUT = 20
    ScenarioDetails = Struct.new(:values)

    def initialize(options)
      @options = options
      @characters = options.fetch(:characters)
      unless (2..8).cover?(@characters.length)
        raise ValidationError, "two through eight characters are required for this gate"
      end
      if @characters.uniq.length != @characters.length
        raise ValidationError, "character IDs must be unique"
      end
      invalid = @characters.reject { |character| character.match?(/\A[A-Za-z0-9_-]{1,64}\z/) }
      raise ValidationError, "invalid character ID: #{invalid.first.inspect}" unless invalid.empty?
      raise ValidationError, "live acknowledgement is required (--ack-live)" unless options[:ack_live]
      @authority = @characters.first
      @participants = @characters.drop(1)
      @participant = @participants.first
      @report = {
        "schema_version" => 1,
        "started_at" => Time.now.iso8601,
        "device" => ENV.fetch("COMPUTERNAME", "unknown"),
        "package" => File.expand_path(options.fetch(:package)),
        "characters" => @characters,
        "character_count" => @characters.length,
        "scenarios" => []
      }
    end

    def run
      disposable = DisposablePackage.new(
        package: @options.fetch(:package),
        profile: @options.fetch(:profile),
        staging_root: @options.fetch(:staging_root)
      )
      stage = nil
      failure = nil
      begin
        ensure_port_available
        stage = disposable.prepare
        scripts = write_scripts(disposable)
        log_path = File.join(stage, "workflow-live-host.log")
        start_host(stage, log_path)
        connect_bridge
        subscribe
        verify_prompt_ready
        run_mailbox(scripts)
        run_timeout(scripts)
        run_handoff(scripts)
        run_owner_stop_cleanup(scripts)
        run_cooperative_tasks(scripts)
        if @participants.length > 1
          run_many_mailbox(scripts)
          run_many_contention(scripts)
        end
        verify_final_workflow_state
      rescue StandardError => error
        failure = error
      ensure
        cleanup_errors = []
        @bridge&.close
        begin
          stop_host
        rescue StandardError => error
          cleanup_errors << error
        end
        begin
          disposable.cleanup
        rescue StandardError => error
          cleanup_errors << error
        end
        failure ||= cleanup_errors.first
        @report["cleanup"] = {
          "host_stopped" => @host_pid.nil?,
          "stage_removed" => stage.nil? || !Dir.exist?(stage)
        }
        unless cleanup_errors.empty?
          @report["cleanup"]["errors"] = cleanup_errors.map do |error|
            "#{error.class}: #{error.message}"
          end
        end
        @report["ok"] = failure.nil?
        @report["error"] = "#{failure.class}: #{failure.message}" if failure
        @report["finished_at"] = Time.now.iso8601
        write_report
      end
      raise failure if failure
      @report
    end

  private

    def write_scripts(disposable)
      resource = "engine-lab:live:#{Time.now.to_i}:#{Process.pid}"
      scripts = {
        mailbox_receiver: disposable.write_script("mailbox-receiver", <<~LUA),
          local notice = dr.workflow.receive({ timeout_ms = 10000 })
          assert(notice.reason == "message", notice.reason)
          assert(notice.source_owner.character_id == "#{@participant}")
          assert(notice.text == "live-mailbox")
          dr.log("LIVE|mailbox|received", notice.source_owner.character_id)
        LUA
        mailbox_sender: disposable.write_script("mailbox-sender", <<~LUA),
          local sent = dr.workflow.send("#{@authority}", "live-mailbox", { ttl_ms = 10000 })
          assert(sent.reason == "sent" and sent.sent)
          assert(sent.target_owner.character_id == "#{@authority}")
          dr.log("LIVE|mailbox|sent", sent.target_owner.character_id)
        LUA
        timeout: disposable.write_script("mailbox-timeout", <<~LUA),
          local notice = dr.workflow.receive({ timeout_ms = 250 })
          assert(notice.reason == "timeout", notice.reason)
          dr.log("LIVE|mailbox|timeout")
        LUA
        handoff_target: disposable.write_script("handoff-target", <<~LUA),
          local request = dr.workflow.next_handoff({ timeout_ms = 10000 })
          assert(request.reason == "requested", request.reason)
          assert(request.source_owner.character_id == "#{@authority}")
          local claimed = dr.workflow.ack(request.handoff_id, { lease_ttl_ms = 10000 })
          assert(claimed.reason == "acknowledged", claimed.reason)
          local released = dr.workflow.release(claimed.fencing_token)
          assert(released.reason == "released", released.reason)
          dr.log("LIVE|handoff|target", claimed.fencing_token)
        LUA
        handoff_source: disposable.write_script("handoff-source", <<~LUA),
          local lease = dr.workflow.acquire("#{resource}:handoff", { ttl_ms = 15000 })
          assert(lease.reason == "acquired", lease.reason)
          local sent = dr.workflow.handoff(lease.fencing_token, "#{@participant}",
            { request_ttl_ms = 10000 })
          assert(sent.reason == "requested", sent.reason)
          local result = dr.workflow.wait_result(sent.handoff_id, { timeout_ms = 10000 })
          assert(result.reason == "acknowledged", result.reason)
          assert(result.target_owner.character_id == "#{@participant}")
          assert(result.fencing_token > lease.fencing_token)
          dr.log("LIVE|handoff|source", result.fencing_token)
        LUA
        owner: disposable.write_script("owner-stop-holder", <<~LUA),
          local lease = dr.workflow.acquire("#{resource}:owner-stop", { ttl_ms = 30000 })
          assert(lease.reason == "acquired", lease.reason)
          dr.log("LIVE|owner-stop|holder-ready", lease.fencing_token)
          dr.workflow.receive({ timeout_ms = 30000 })
          error("holder resumed without an explicit stop")
        LUA
        waiter: disposable.write_script("owner-stop-waiter", <<~LUA),
          local lease = dr.workflow.wait("#{resource}:owner-stop",
            { lease_ttl_ms = 10000, timeout_ms = 15000 })
          assert(lease.reason == "acquired", lease.reason)
          dr.log("LIVE|owner-stop|waiter-acquired", lease.fencing_token)
          local released = dr.workflow.release(lease.fencing_token)
          assert(released.reason == "released", released.reason)
        LUA
        task_resume: disposable.write_script("task-resume", <<~LUA),
          local task = dr.task.begin("live-task-resume", {
            after_interrupt = "resume"
          })
          assert(task.state == "running", task.state)
          local requested = dr.task.request_interrupt(task.task_id, "live-task-gate")
          assert(requested.state == "interrupt_requested", requested.state)
          local checkpoint = dr.task.checkpoint(task.task_id, "live-safe-checkpoint")
          assert(checkpoint.accepted and checkpoint.reason == "interrupted")
          assert(checkpoint.state == "paused" and checkpoint.after_interrupt == "resume")
          local resumed = dr.task.resume(task.task_id)
          assert(resumed.state == "running", resumed.state)
          local continued = dr.task.checkpoint(task.task_id, "live-after-resume")
          assert(continued.reason == "continue", continued.reason)
          local finished = dr.task.finish(task.task_id)
          assert(finished.state == "finished", finished.state)
          assert(dr.task.current() == nil)
          dr.log("LIVE|task|resume", "resume")
        LUA
        task_finish_current: disposable.write_script("task-finish-current", <<~LUA)
          local task = dr.task.begin("live-task-finish-current", {
            after_interrupt = "finish_current"
          })
          assert(task.state == "running", task.state)
          local requested = dr.task.request_interrupt(task.task_id, "live-task-gate")
          assert(requested.state == "interrupt_requested", requested.state)
          local checkpoint = dr.task.checkpoint(task.task_id, "live-finish-boundary")
          assert(checkpoint.reason == "finish_current", checkpoint.reason)
          assert(checkpoint.after_interrupt == "finish_current")
          local finished = dr.task.finish(task.task_id)
          assert(finished.state == "finished", finished.state)
          assert(dr.task.current() == nil)
          dr.log("LIVE|task|finish-current", "finish_current")
        LUA
      }
      if @participants.length > 1
        scripts.merge!(write_many_scripts(disposable, resource))
      end
      scripts
    end

    def write_many_scripts(disposable, resource)
      expected = @participants.map { |character| %Q{"#{character}"} }.join(", ")
      log_arguments = @participants.map { |character| %Q{"#{character}"} }.join(", ")
      scripts = {
        many_mailbox_receiver: disposable.write_script("many-mailbox-authority", <<~LUA),
          local expected = { #{expected} }
          for index = 1, #expected do
            local notice = dr.workflow.receive({ timeout_ms = 10000 })
            assert(notice.reason == "message", notice.reason)
            assert(notice.source_owner.character_id == expected[index])
            assert(notice.text == "live-many-mailbox:" .. expected[index])
          end
          dr.log("LIVE|many-mailbox|authority", #{log_arguments})
        LUA
        many_mailbox_senders: {},
        many_contention_owner: disposable.write_script("many-contention-owner", <<~LUA),
          local lease = dr.workflow.acquire("#{resource}:many-contention", { ttl_ms = 30000 })
          assert(lease.reason == "acquired", lease.reason)
          dr.log("LIVE|many-contention|owner-ready", lease.fencing_token)
          dr.workflow.receive({ timeout_ms = 30000 })
          error("many-character owner resumed without an explicit stop")
        LUA
        many_contention_waiters: {}
      }
      @participants.each do |character|
        scripts[:many_mailbox_senders][character] = disposable.write_script(
          "many-mailbox-sender-#{character}", <<~LUA
            local sent = dr.workflow.send("#{@authority}",
              "live-many-mailbox:#{character}", { ttl_ms = 10000 })
            assert(sent.reason == "sent" and sent.sent)
            dr.log("LIVE|many-mailbox|sent", "#{character}")
          LUA
        )
        scripts[:many_contention_waiters][character] = disposable.write_script(
          "many-contention-waiter-#{character}", <<~LUA
            local lease = dr.workflow.wait("#{resource}:many-contention",
              { lease_ttl_ms = 10000, timeout_ms = 20000 })
            assert(lease.reason == "acquired", lease.reason)
            dr.log("LIVE|many-contention|acquired", "#{character}", lease.fencing_token)
            local released = dr.workflow.release(lease.fencing_token)
            assert(released.reason == "released", released.reason)
          LUA
        )
      end
      scripts
    end

    def start_host(stage, log_path)
      command = [
        File.join(stage, "EngineHost.exe"),
        "--profile", "default",
        "--bridge-port", @options.fetch(:port).to_s,
        "--log", log_path
      ]
      @characters.each { |character| command.concat(["--character", character]) }
      @host_input_read, @host_input_write = IO.pipe
      @host_log = File.open(log_path, "ab")
      @host_pid = Process.spawn(*command, chdir: stage, in: @host_input_read,
                                out: @host_log, err: [:child, :out])
      @host_input_read.close
      @host_input_read = nil
    end

    def ensure_port_available
      probe = TCPServer.new("127.0.0.1", @options.fetch(:port))
      probe.close
    rescue SystemCallError => error
      raise ValidationError,
            "isolated bridge port #{@options.fetch(:port)} is unavailable: #{error.message}"
    end

    def connect_bridge
      deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) + 15
      loop do
        begin
          @bridge = BridgeClient.new("127.0.0.1", @options.fetch(:port), timeout_seconds: 15)
          return
        rescue Errno::ECONNREFUSED
          raise ValidationError, "EngineHost did not open the bridge port" if Process.clock_gettime(Process::CLOCK_MONOTONIC) >= deadline
          sleep 0.1
        end
      end
    end

    def subscribe
      @bridge.request("subscribe", {
        "events" => %w[script script_finished script_stopped connected disconnected],
        "characters" => @characters
      })
    end

    def verify_prompt_ready
      deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) + @options.fetch(:login_timeout)
      states = nil
      loop do
        response = @bridge.request("list")
        states = response.fetch("characters").to_h { |entry| [entry["id"], entry["state"]] }
        missing = @characters - states.keys
        unless missing.empty?
          raise ValidationError, "saved Engine Lab profile is missing: #{missing.join(', ')}"
        end
        break if @characters.all? { |character| states.dig(character, "prompt_visible") == true }
        raise ValidationError, "characters did not reach prompt-ready state: #{safe_states(states)}" if Process.clock_gettime(Process::CLOCK_MONOTONIC) >= deadline
        sleep 0.5
      end
      @report["login"] = @characters.to_h do |character|
        [character, {
          "prompt_visible" => states.dig(character, "prompt_visible") == true,
          "script_running" => states.dig(character, "script_running") == true
        }]
      end
    end

    def run_mailbox(scripts)
      scenario("mailbox") do
        run_script(@authority, scripts.fetch(:mailbox_receiver))
        run_script(@participant, scripts.fetch(:mailbox_sender))
        wait_for_script_terminal(@authority, "LIVE|mailbox|received")
        wait_for_script_terminal(@participant, "LIVE|mailbox|sent")
      end
    end

    def run_timeout(scripts)
      scenario("mailbox_timeout") do
        run_script(@authority, scripts.fetch(:timeout))
        wait_for_script_terminal(@authority, "LIVE|mailbox|timeout")
      end
    end

    def run_handoff(scripts)
      scenario("lease_handoff") do
        run_script(@participant, scripts.fetch(:handoff_target))
        run_script(@authority, scripts.fetch(:handoff_source))
        wait_for_script_terminal(@participant, "LIVE|handoff|target")
        wait_for_script_terminal(@authority, "LIVE|handoff|source")
      end
    end

    def run_owner_stop_cleanup(scripts)
      scenario("owner_stop_cleanup") do
        run_script(@authority, scripts.fetch(:owner))
        wait_for_script_output(@authority, "LIVE|owner-stop|holder-ready")
        run_script(@participant, scripts.fetch(:waiter))
        wait_for_workflow_counts("active_leases" => 1, "pending_waits" => 1)
        @bridge.request("stop", { "character" => @authority })
        wait_for_script_stopped(@authority)
        wait_for_script_terminal(@participant, "LIVE|owner-stop|waiter-acquired")
        wait_for_workflow_counts("active_leases" => 0, "pending_waits" => 0)
      end
    end

    def run_cooperative_tasks(scripts)
      scenario("cooperative_tasks") do
        run_script(@authority, scripts.fetch(:task_resume))
        run_script(@participant, scripts.fetch(:task_finish_current))
        wait_for_script_terminal(@authority, "LIVE|task|resume")
        wait_for_script_terminal(@participant, "LIVE|task|finish-current")
        ScenarioDetails.new({
          "policies" => {
            @authority => "resume",
            @participant => "finish_current"
          }
        })
      end
    end

    def run_many_mailbox(scripts)
      scenario("many_character_mailbox") do
        run_script(@authority, scripts.fetch(:many_mailbox_receiver))
        @participants.each do |character|
          run_script(character, scripts.fetch(:many_mailbox_senders).fetch(character))
        end
        wait_for_script_terminal(@authority, "LIVE|many-mailbox|authority")
        @participants.each do |character|
          wait_for_script_terminal(character, "LIVE|many-mailbox|sent")
        end
        ScenarioDetails.new({ "sender_order" => @participants })
      end
    end

    def run_many_contention(scripts)
      scenario("many_character_contention") do
        run_script(@authority, scripts.fetch(:many_contention_owner))
        wait_for_script_output(@authority, "LIVE|many-contention|owner-ready")
        @participants.each do |character|
          run_script(character, scripts.fetch(:many_contention_waiters).fetch(character))
        end
        wait_for_workflow_counts(
          "active_leases" => 1, "pending_waits" => @participants.length
        )
        @bridge.request("stop", { "character" => @authority })
        wait_for_script_stopped(@authority)

        acquisitions = @participants.length.times.map do
          event = @bridge.wait_event(timeout_seconds: DEFAULT_SCENARIO_TIMEOUT) do |candidate|
            payload = candidate["payload"] || {}
            payload["event"] == "script" &&
              payload["text"].to_s.start_with?("LIVE|many-contention|acquired")
          end
          raise ValidationError, "missing many-character acquisition event" unless event
          fields = event.dig("payload", "text").split("\t")
          { "character" => fields.fetch(1), "fencing_token" => Integer(fields.fetch(2), 10) }
        end
        order = acquisitions.map { |entry| entry.fetch("character") }
        unless order == @participants
          raise ValidationError,
                "many-character acquisition order mismatch: expected #{@participants.inspect}, got #{order.inspect}"
        end
        fences = acquisitions.map { |entry| entry.fetch("fencing_token") }
        unless fences.first&.positive? && fences.each_cons(2).all? { |left, right| right > left }
          raise ValidationError, "many-character fences did not strictly increase: #{fences.inspect}"
        end
        @participants.each { |character| wait_for_script_success(character) }
        wait_for_workflow_counts("active_leases" => 0, "pending_waits" => 0)
        ScenarioDetails.new({
          "acquisition_order" => order, "fencing_tokens" => fences
        })
      end
    end

    def verify_final_workflow_state
      state = @bridge.request("workflow-state").fetch("workflow_state")
      counts = workflow_counts(state)
      expected = {
        "active_leases" => 0,
        "pending_waits" => 0,
        "pending_handoffs" => 0,
        "pending_messages" => 0
      }
      mismatches = expected.reject { |key, value| counts[key] == value }
      raise ValidationError, "workflow state not clean: #{mismatches.inspect}" unless mismatches.empty?
      @report["final_workflow_counts"] = expected
    end

    def run_script(character, path)
      @bridge.request("run", { "character" => character, "script" => path })
    end

    def wait_for_script_output(character, marker)
      event = @bridge.wait_event(timeout_seconds: DEFAULT_SCENARIO_TIMEOUT) do |candidate|
        payload = candidate["payload"] || {}
        payload["event"] == "script" && payload["character"] == character &&
          payload["text"].to_s.start_with?(marker)
      end
      raise ValidationError, "missing script output #{character}: #{marker}" unless event
      event
    end

    def wait_for_script_terminal(character, marker)
      output = wait_for_script_output(character, marker)
      terminal = wait_for_script_success(character)
      { "output" => output.dig("payload", "text"), "terminal" => terminal }
    end

    def wait_for_script_success(character)
      terminal = @bridge.wait_event(timeout_seconds: DEFAULT_SCENARIO_TIMEOUT) do |candidate|
        payload = candidate["payload"] || {}
        %w[script_finished script_stopped].include?(payload["event"]) &&
          payload["character"] == character
      end
      raise ValidationError, "missing script terminal event for #{character}" unless terminal
      payload = terminal.fetch("payload")
      unless payload["event"] == "script_finished" && payload["success"] == true
        raise ValidationError, "script failed for #{character}: #{payload.inspect}"
      end
      payload["event"]
    end

    def wait_for_script_stopped(character)
      stopped = @bridge.wait_event(timeout_seconds: DEFAULT_SCENARIO_TIMEOUT) do |event|
        payload = event["payload"] || {}
        payload["event"] == "script_stopped" && payload["character"] == character
      end
      raise ValidationError, "script did not emit script_stopped for #{character}" unless stopped
      stopped
    end

    def wait_for_workflow_counts(expected)
      deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) + DEFAULT_SCENARIO_TIMEOUT
      loop do
        state = @bridge.request("workflow-state").fetch("workflow_state")
        counts = workflow_counts(state)
        return state if expected.all? { |key, value| counts[key] == value }
        raise ValidationError, "workflow counts did not reach #{expected.inspect}: #{counts.inspect}" if Process.clock_gettime(Process::CLOCK_MONOTONIC) >= deadline
        sleep 0.05
      end
    end

    def workflow_counts(state)
      counts = state["counts"]
      raise ValidationError, "workflow-state response has no counts object" unless counts.is_a?(Hash)
      counts
    end

    def scenario(name)
      @bridge.clear_events
      started = Process.clock_gettime(Process::CLOCK_MONOTONIC)
      details = yield
      result = {
        "name" => name,
        "ok" => true,
        "duration_ms" => ((Process.clock_gettime(Process::CLOCK_MONOTONIC) - started) * 1000).round
      }
      result.merge!(details.values) if details.is_a?(ScenarioDetails)
      @report["scenarios"] << result
    rescue StandardError => error
      @report["scenarios"] << { "name" => name, "ok" => false, "error" => error.message }
      raise
    end

    def safe_states(states)
      states.transform_values do |state|
        { "prompt_visible" => state["prompt_visible"], "script_running" => state["script_running"] }
      end
    end

    def stop_host
      return unless @host_pid
      begin
        @host_input_write&.write("quit\n")
        @host_input_write&.flush
      rescue IOError, Errno::EPIPE
        nil
      ensure
        @host_input_write&.close
      end
      begin
        Timeout.timeout(10) { Process.wait(@host_pid) }
      rescue Timeout::Error
        Process.kill("KILL", @host_pid)
        Process.wait(@host_pid)
      rescue Errno::ECHILD, Errno::ESRCH
        nil
      ensure
        @host_log&.close
        @host_pid = nil
      end
    end

    def write_report
      path = @options[:report]
      return unless path
      FileUtils.mkdir_p(File.dirname(File.expand_path(path)))
      File.write(path, JSON.pretty_generate(@report) + "\n")
    end
  end

  def self.parse_options(arguments)
    options = {
      characters: [],
      port: 17910,
      login_timeout: 120,
      staging_root: File.expand_path("../../staging", __dir__)
    }
    parser = OptionParser.new do |opts|
      opts.banner = "Usage: ruby workflow_live_validation.rb --ack-live --package PATH --profile PATH --character NAME --character NAME [--character NAME ...] [options]"
      opts.on("--ack-live", "Acknowledge that this opens live DragonRealms sessions") { options[:ack_live] = true }
      opts.on("--package PATH", "Validated package to copy into disposable staging") { |value| options[:package] = value }
      opts.on("--profile PATH", "Existing Engine Lab profile with protected credentials") { |value| options[:profile] = value }
      opts.on("--character NAME", "Exact saved character ID; repeat 2..8 times") { |value| options[:characters] << value }
      opts.on("--port PORT", Integer, "Isolated localhost bridge port (default 17910)") { |value| options[:port] = value }
      opts.on("--login-timeout SECONDS", Integer, "Prompt-ready deadline (default 120)") { |value| options[:login_timeout] = value }
      opts.on("--staging-root PATH", "Disposable staging root") { |value| options[:staging_root] = value }
      opts.on("--report PATH", "Write a secret-free JSON result") { |value| options[:report] = value }
    end
    parser.parse!(arguments)
    %i[package profile].each do |key|
      raise OptionParser::MissingArgument, "--#{key.to_s.tr('_', '-')}" unless options[key]
    end
    raise OptionParser::InvalidArgument, "port must be 1..65535" unless (1..65_535).cover?(options[:port])
    options
  end
end

if $PROGRAM_NAME == __FILE__
  begin
    options = WorkflowLiveValidation.parse_options(ARGV)
    report = WorkflowLiveValidation::Runner.new(options).run
    puts JSON.generate(report)
  rescue StandardError => error
    warn error.message
    exit 1
  end
end
