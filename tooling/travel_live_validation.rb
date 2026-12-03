#!/usr/bin/env ruby

require "fileutils"
require "json"
require "optparse"
require "socket"
require "timeout"
require "time"

require_relative "workflow_live_validation"

# Travel live validation gate (ENGINE_TRAVEL.md slice 6).
#
# Explicit, separately authorized live gate in the workflow/skills mold:
# refuses to run without --ack-live, stages a validated package into a
# disposable copy, imports the protected profile only into that copy, and
# always stops the host and deletes the copy before writing its secrets-free
# report.
#
# Two modes:
# - Readiness (default): opens the named saved characters, verifies
#   prompt-ready state, and runs a bounded dr.travel probe per character —
#   resolve of the character's CURRENT room, a route query to the requested
#   destination, and idle status. Sends NO movement command.
# - Movement (--ack-move): additionally starts one supervised travel attempt
#   per character to --destination via dr.travel.start, polls dr.travel
#   status through the bridge, and reports the typed outcome. Requires the
#   user-approved route/safety plan. Terminal reasons (wrong_room,
#   disconnected, timeout, ...) always end the attempt and fail the gate
#   via non-arrival; --abort-status names response-evidence CATEGORIES
#   that additionally cancel the attempt while it is still active. The
#   defaults (engaged, state_wait, knockdown, stand_blocked, asleep) come
#   from the safety-signals.md audit (2026-08-13): normal travel treats
#   those as pause-and-recover evidence, but on a supervised first walk
#   over safe town routes any of them means something unexpected happened
#   to the character, so the gate stops and hands control to the human.
#   Movement never includes combat and is never triggered by an offline
#   command.
module TravelLiveValidation
  ValidationError = WorkflowLiveValidation::ValidationError

  MIN_CHARACTERS = 1
  MAX_CHARACTERS = 4
  MAX_ROUTE_STEPS = 64

  def self.host_command(stage:, log_path:, port:, characters:)
    command = [
      File.join(stage, "EngineHost.exe"),
      "--profile", "default",
      "--bridge-port", port.to_s,
      "--log", log_path
    ]
    characters.each { |character| command.concat(["--character", character]) }
    command
  end

# The probe Lua lives in lua/*.lua as the single source: this gate loads
  # the files for live runs and tst_engine_travel_lua.cpp EXECUTES them
  # against the offline engine, so a bad field read fails in the test
  # suite instead of during a login (lesson of 2026-08-13).
  LUA_DIRECTORY = File.expand_path("lua", __dir__)

  def self.probe_file(name)
    path = File.join(LUA_DIRECTORY, name)
    raise ValidationError, "missing probe source: #{path}" unless File.file?(path)
    File.read(path, encoding: "UTF-8")
  end

  def self.substitute_destination(source, destination)
    source.gsub("__TRAVEL_DESTINATION__", Integer(destination).to_s)
  end

  def self.readiness_probe_source(destination)
    substitute_destination(probe_file("travel-readiness.lua"), destination)
  end

  def self.movement_start_source(destination)
    substitute_destination(probe_file("travel-start.lua"), destination)
  end

  def self.movement_status_source
    probe_file("travel-status.lua")
  end

  def self.movement_cancel_source
    probe_file("travel-cancel.lua")
  end

  class Runner
    def initialize(options)
      @options = options
      @characters = options.fetch(:characters)
      unless (MIN_CHARACTERS..MAX_CHARACTERS).cover?(@characters.length)
        raise ValidationError,
              "#{MIN_CHARACTERS} through #{MAX_CHARACTERS} characters are required for this gate"
      end
      raise ValidationError, "character IDs must be unique" if
        @characters.uniq.length != @characters.length
      invalid = @characters.reject { |value| value.match?(/\A[A-Za-z0-9_-]{1,64}\z/) }
      raise ValidationError, "invalid character ID: #{invalid.first.inspect}" unless invalid.empty?
      raise ValidationError, "live acknowledgement is required (--ack-live)" unless options[:ack_live]
      @destination = options.fetch(:destination)
      unless @destination.is_a?(Integer) && @destination.positive?
        raise ValidationError, "--destination must be a positive game room number"
      end
      if options[:ack_move] && @characters.length != 1
        raise ValidationError, "movement mode supervises exactly one character"
      end
      @report = {
        "schema_version" => 1,
        "started_at" => Time.now.iso8601,
        "device" => ENV.fetch("COMPUTERNAME", "unknown"),
        "package" => File.basename(File.expand_path(options.fetch(:package))),
        "characters" => @characters,
        "destination" => @destination,
        "mode" => options[:ack_move] ? "movement" : "readiness"
      }
    end

    def run
      disposable = WorkflowLiveValidation::DisposablePackage.new(
        package: @options.fetch(:package), profile: @options.fetch(:profile),
        staging_root: @options.fetch(:staging_root)
      )
      stage = nil
      failure = nil
      begin
        ensure_port_available
        stage = disposable.prepare
        readiness_script = disposable.write_script(
          "travel-readiness", TravelLiveValidation.readiness_probe_source(@destination)
        )
        start_script = disposable.write_script(
          "travel-start", TravelLiveValidation.movement_start_source(@destination)
        )
        status_script = disposable.write_script(
          "travel-status", TravelLiveValidation.movement_status_source
        )
        cancel_script = disposable.write_script(
          "travel-cancel", TravelLiveValidation.movement_cancel_source
        )
        log_path = File.join(stage, "travel-live-host.log")
        start_host(stage, log_path)
        connect_bridge
        subscribe
        verify_prompt_ready
        @report["readiness"] = @characters.to_h do |character|
          [character, run_readiness(character, readiness_script)]
        end
        if @options[:ack_move]
          @report["movement"] = run_movement(
            @characters.first, start_script, status_script, cancel_script
          )
        end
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
        @report["ok"] = failure.nil?
        @report["error"] = "#{failure.class}: #{failure.message}" if failure
        @report["finished_at"] = Time.now.iso8601
        write_report
      end
      raise failure if failure
      @report
    end

    private

    def ensure_port_available
      probe = TCPServer.new("127.0.0.1", @options.fetch(:port))
      probe.close
    rescue SystemCallError => error
      raise ValidationError,
            "isolated bridge port #{@options.fetch(:port)} is unavailable: #{error.message}"
    end

    def start_host(stage, log_path)
      command = TravelLiveValidation.host_command(
        stage: stage, log_path: log_path,
        port: @options.fetch(:port), characters: @characters
      )
      @host_input_read, @host_input_write = IO.pipe
      @host_log = File.open(log_path, "ab")
      @host_pid = Process.spawn(*command, chdir: stage, in: @host_input_read,
                                out: @host_log, err: [:child, :out])
      @host_input_read.close
      @host_input_read = nil
    end

    def connect_bridge
      deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) + 15
      loop do
        begin
          @bridge = WorkflowLiveValidation::BridgeClient.new(
            "127.0.0.1", @options.fetch(:port), timeout_seconds: 15
          )
          return
        rescue Errno::ECONNREFUSED
          if Process.clock_gettime(Process::CLOCK_MONOTONIC) >= deadline
            raise ValidationError, "EngineHost did not open the bridge port"
          end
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
      deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) +
                 @options.fetch(:login_timeout)
      loop do
        response = @bridge.request("list")
        states = response.fetch("characters").to_h { |entry| [entry["id"], entry["state"]] }
        missing = @characters - states.keys
        unless missing.empty?
          raise ValidationError, "saved Engine Lab profile is missing: #{missing.join(', ')}"
        end
        break if @characters.all? { |character| states.dig(character, "prompt_visible") == true }
        if Process.clock_gettime(Process::CLOCK_MONOTONIC) >= deadline
          readiness = @characters.to_h do |character|
            [character, states.dig(character, "prompt_visible") == true]
          end
          raise ValidationError,
                "characters did not reach prompt-ready state: #{readiness.inspect}"
        end
        sleep 0.5
      end
    end

    def run_script_line(character, script, marker, timeout_seconds: 30)
      @bridge.clear_events
      @bridge.request("run", { "character" => character, "script" => script })
      # Race the marker against script termination so a probe that dies
      # before logging surfaces its real error instead of a generic
      # missing-output timeout (bitten live 2026-08-13).
      output = @bridge.wait_event(timeout_seconds: timeout_seconds) do |message|
        payload = message["payload"] || {}
        next false unless payload["character"] == character
        (payload["event"] == "script" && payload["text"].to_s.start_with?(marker)) ||
          %w[script_finished script_stopped].include?(payload["event"].to_s)
      end
      raise ValidationError, "missing #{marker} output for #{character}" unless output
      early = output.fetch("payload")
      if early["event"] != "script"
        raise ValidationError,
              "probe failed for #{character}: #{early['error'] || early['event']}"
      end
      terminal = @bridge.wait_event(timeout_seconds: timeout_seconds) do |message|
        payload = message["payload"] || {}
        payload["event"] == "script_finished" && payload["character"] == character
      end
      raise ValidationError, "missing script terminal event for #{character}" unless terminal
      payload = terminal.fetch("payload")
      unless payload["success"] == true
        raise ValidationError, "probe failed for #{character}: #{payload['error']}"
      end
      output.dig("payload", "text").to_s.split("\t")
    end

    def run_readiness(character, script)
      fields = run_script_line(character, script, "LIVE|travel|ready")
      {
        "current_room" => fields[1].to_i,
        "route_ok" => fields[2] == "true",
        "route_reason" => fields[3],
        "route_steps" => fields[4].to_i,
        "unsupported_steps" => fields[5].to_i
      }
    end

    def run_movement(character, start_script, status_script, cancel_script)
      start_fields = run_script_line(character, start_script, "LIVE|travel|start")
      movement = {
        "started" => start_fields[1] == "true",
        "start_reason" => start_fields[2],
        "route_steps" => start_fields[3].to_i,
        "polls" => []
      }
      deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) +
                 @options.fetch(:movement_timeout)
      abort_statuses = @options.fetch(:abort_statuses)
      loop do
        sleep @options.fetch(:poll_interval)
        fields = run_script_line(character, status_script, "LIVE|travel|status")
        poll = {
          "active" => fields[1] == "true",
          "reason" => fields[2],
          "completed_steps" => fields[3].to_i,
          "total_steps" => fields[4].to_i,
          "verified_arrivals" => fields[5].to_i,
          "unverified_arrivals" => fields[6].to_i,
          "response_category" => fields[7]
        }
        movement["polls"] << poll
        unless poll["active"]
          movement["final_reason"] = poll["reason"]
          movement["arrived"] = poll["reason"] == "arrived"
          break
        end
        if abort_statuses.include?(poll["response_category"])
          run_script_line(character, cancel_script, "LIVE|travel|cancel")
          movement["final_reason"] = "aborted:#{poll['response_category']}"
          movement["arrived"] = false
          break
        end
        next unless Process.clock_gettime(Process::CLOCK_MONOTONIC) >= deadline

        run_script_line(character, cancel_script, "LIVE|travel|cancel")
        movement["final_reason"] = "aborted:gate_timeout"
        movement["arrived"] = false
        break
      end
      unless movement["arrived"] || @options[:allow_failure]
        raise ValidationError,
              "supervised travel did not arrive: #{movement['final_reason']}"
      end
      movement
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
      characters: [], port: 17_895, login_timeout: 120,
      movement_timeout: 300, poll_interval: 2.0,
      abort_statuses: %w[engaged state_wait knockdown stand_blocked asleep],
      staging_root: File.expand_path("../../staging", __dir__)
    }
    parser = OptionParser.new do |opts|
      opts.banner = "Usage: ruby travel_live_validation.rb --ack-live --package PATH --profile PATH --character NAME --destination ROOM [options]"
      opts.on("--ack-live", "Acknowledge this opens live game sessions") { options[:ack_live] = true }
      opts.on("--ack-move", "Acknowledge supervised movement (requires the approved plan)") { options[:ack_move] = true }
      opts.on("--package PATH", "Validated package directory") { |value| options[:package] = value }
      opts.on("--profile PATH", "Protected client.ini profile") { |value| options[:profile] = value }
      opts.on("--character NAME", "Saved character (repeatable)") { |value| options[:characters] << value }
      opts.on("--destination ROOM", Integer, "Game room number to resolve/route/travel to") { |value| options[:destination] = value }
      opts.on("--report PATH", "Write the secrets-free JSON report") { |value| options[:report] = value }
      opts.on("--port PORT", Integer, "Isolated bridge port") { |value| options[:port] = value }
      opts.on("--login-timeout SECONDS", Integer) { |value| options[:login_timeout] = value }
      opts.on("--movement-timeout SECONDS", Integer) { |value| options[:movement_timeout] = value }
      opts.on("--poll-interval SECONDS", Float) { |value| options[:poll_interval] = value }
      opts.on("--abort-status NAME", "Response-evidence category that aborts movement (repeatable; adds to the safety defaults)") do |value|
        options[:abort_statuses] << value
      end
      opts.on("--allow-failure", "Report a non-arrival outcome instead of failing the gate") do
        options[:allow_failure] = true
      end
      opts.on("--staging-root PATH") { |value| options[:staging_root] = value }
    end
    parser.parse!(arguments)
    %i[package profile destination].each do |key|
      raise OptionParser::MissingArgument, "--#{key}" unless options[key]
    end
    raise OptionParser::MissingArgument, "--character" if options[:characters].empty?
    unless (1..65_535).cover?(options[:port])
      raise OptionParser::InvalidArgument, "port must be 1..65535"
    end
    if options[:movement_timeout] < 10 || options[:movement_timeout] > 3600 ||
       options[:login_timeout] < 10 || options[:login_timeout] > 600 ||
       options[:poll_interval] < 0.5 || options[:poll_interval] > 30
      raise OptionParser::InvalidArgument, "timeouts are outside supported bounds"
    end
    options
  end
end

if $PROGRAM_NAME == __FILE__
  begin
    options = TravelLiveValidation.parse_options(ARGV)
    report = TravelLiveValidation::Runner.new(options).run
    puts "travel-live-validation|ok=#{report['ok']}|mode=#{report['mode']}|characters=#{report['character_count'] || report['characters'].length}"
  rescue OptionParser::ParseError => error
    warn "travel-live-validation-usage|#{error.message}"
    exit 2
  rescue TravelLiveValidation::ValidationError => error
    warn "travel-live-validation-error|#{error.message}"
    exit 1
  end
end
