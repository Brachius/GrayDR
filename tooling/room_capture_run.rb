#!/usr/bin/env ruby

require "fileutils"
require "json"
require "optparse"
require "socket"
require "timeout"
require "time"

require_relative "workflow_live_validation"

# Room evidence capture runner (2026-08-13, user-directed).
#
# Purpose: collect raw protocol captures of room displays for future
# parsing work (room creatures component, crtrStatus tags, roommeta) —
# evidence on disk now, engine handling later. Explicitly authorized live
# tool in the gate mold: refuses to run without --ack-live and
# --ack-private-capture, stages the validated package into a disposable
# copy, imports the protected profile only into that copy, and always
# stops the host and deletes the copy. The capture files land OUTSIDE the
# disposable stage (--capture-dir) so they survive cleanup.
#
# The only game command this runner can send is a single LOOK (--look).
# It never sends movement; position the character by hand beforehand.
module RoomCaptureRun
  ValidationError = WorkflowLiveValidation::ValidationError

  def self.host_command(stage:, log_path:, capture_directory:, port:, character:)
    [
      File.join(stage, "EngineHost.exe"),
      "--profile", "default",
      "--bridge-port", port.to_s,
      "--log", log_path,
      "--character", character,
      "--private-capture-after-handshake", capture_directory,
      "--acknowledge-private-capture"
    ]
  end

  def self.look_probe_source
    <<~LUA
      local result = dr.command("look")
      dr.wait_ms(2000)
      dr.log("LIVE|capture|room", tostring(dr.field("room.number")),
             tostring(dr.field("room.title")))
    LUA
  end

  def self.settle_probe_source
    <<~LUA
      dr.wait_ms(2000)
      dr.log("LIVE|capture|room", tostring(dr.field("room.number")),
             tostring(dr.field("room.title")))
    LUA
  end

  class Runner
    def initialize(options)
      @options = options
      raise ValidationError, "live acknowledgement is required (--ack-live)" unless options[:ack_live]
      unless options[:ack_private_capture]
        raise ValidationError,
              "private capture acknowledgement is required (--ack-private-capture)"
      end
      @character = options.fetch(:character)
      unless @character.match?(/\A[A-Za-z0-9_-]{1,64}\z/)
        raise ValidationError, "invalid character ID: #{@character.inspect}"
      end
      @capture_directory = File.expand_path(options.fetch(:capture_dir))
      @report = {
        "schema_version" => 1,
        "started_at" => Time.now.iso8601,
        "device" => ENV.fetch("COMPUTERNAME", "unknown"),
        "package" => File.basename(File.expand_path(options.fetch(:package))),
        "character" => @character,
        "look" => options[:look] ? true : false,
        "capture_directory" => @capture_directory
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
        FileUtils.mkdir_p(@capture_directory)
        stage = disposable.prepare
        source = @options[:look] ? RoomCaptureRun.look_probe_source
                                 : RoomCaptureRun.settle_probe_source
        script = disposable.write_script("room-capture", source)
        log_path = File.join(stage, "room-capture-host.log")
        start_host(stage, log_path)
        connect_bridge
        subscribe
        verify_prompt_ready
        @report["room"] = run_probe(script)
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
        @report["captures"] = capture_summary
        @report["cleanup"] = {
          "host_stopped" => @host_pid.nil?,
          "stage_removed" => stage.nil? || !Dir.exist?(stage)
        }
        @report["ok"] = failure.nil? && !@report["captures"].empty?
        @report["error"] = "#{failure.class}: #{failure.message}" if failure
        @report["finished_at"] = Time.now.iso8601
        write_report
      end
      raise failure if failure
      @report
    end

    private

    def capture_summary
      Dir.glob(File.join(@capture_directory, "*.jsonl")).sort.map do |path|
        { "file" => path, "bytes" => File.size(path) }
      end
    end

    def ensure_port_available
      probe = TCPServer.new("127.0.0.1", @options.fetch(:port))
      probe.close
    rescue SystemCallError => error
      raise ValidationError,
            "isolated bridge port #{@options.fetch(:port)} is unavailable: #{error.message}"
    end

    def start_host(stage, log_path)
      command = RoomCaptureRun.host_command(
        stage: stage, log_path: log_path,
        capture_directory: @capture_directory,
        port: @options.fetch(:port), character: @character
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
        "characters" => [@character]
      })
    end

    def verify_prompt_ready
      deadline = Process.clock_gettime(Process::CLOCK_MONOTONIC) +
                 @options.fetch(:login_timeout)
      loop do
        response = @bridge.request("list")
        states = response.fetch("characters").to_h { |entry| [entry["id"], entry["state"]] }
        unless states.key?(@character)
          raise ValidationError, "saved Engine Lab profile is missing: #{@character}"
        end
        break if states.dig(@character, "prompt_visible") == true
        if Process.clock_gettime(Process::CLOCK_MONOTONIC) >= deadline
          raise ValidationError, "character did not reach prompt-ready state"
        end
        sleep 0.5
      end
    end

    def run_probe(script, timeout_seconds: 30)
      @bridge.clear_events
      @bridge.request("run", { "character" => @character, "script" => script })
      output = @bridge.wait_event(timeout_seconds: timeout_seconds) do |message|
        payload = message["payload"] || {}
        next false unless payload["character"] == @character
        (payload["event"] == "script" && payload["text"].to_s.start_with?("LIVE|capture|room")) ||
          %w[script_finished script_stopped].include?(payload["event"].to_s)
      end
      raise ValidationError, "missing capture probe output" unless output
      payload = output.fetch("payload")
      if payload["event"] != "script"
        raise ValidationError, "capture probe failed: #{payload['error'] || payload['event']}"
      end
      fields = payload["text"].to_s.split("\t")
      { "room_number" => fields[1], "room_title" => fields[2] }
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
      port: 17_896, login_timeout: 120,
      staging_root: File.expand_path("../../staging", __dir__)
    }
    parser = OptionParser.new do |opts|
      opts.banner = "Usage: ruby room_capture_run.rb --ack-live --ack-private-capture --package PATH --profile PATH --character NAME --capture-dir PATH [--look] [options]"
      opts.on("--ack-live", "Acknowledge this opens a live game session") { options[:ack_live] = true }
      opts.on("--ack-private-capture", "Acknowledge raw private protocol capture to disk") { options[:ack_private_capture] = true }
      opts.on("--package PATH", "Validated package directory") { |value| options[:package] = value }
      opts.on("--profile PATH", "Protected client.ini profile") { |value| options[:profile] = value }
      opts.on("--character NAME", "Saved character") { |value| options[:character] = value }
      opts.on("--capture-dir PATH", "Directory that KEEPS the capture files") { |value| options[:capture_dir] = value }
      opts.on("--look", "Send a single LOOK after login") { options[:look] = true }
      opts.on("--report PATH", "Write the secrets-free JSON report") { |value| options[:report] = value }
      opts.on("--port PORT", Integer, "Isolated bridge port") { |value| options[:port] = value }
      opts.on("--login-timeout SECONDS", Integer) { |value| options[:login_timeout] = value }
      opts.on("--staging-root PATH") { |value| options[:staging_root] = value }
    end
    parser.parse!(arguments)
    %i[package profile character capture_dir].each do |key|
      raise OptionParser::MissingArgument, "--#{key.to_s.tr('_', '-')}" unless options[key]
    end
    unless (1..65_535).cover?(options[:port])
      raise OptionParser::InvalidArgument, "port must be 1..65535"
    end
    if options[:login_timeout] < 10 || options[:login_timeout] > 600
      raise OptionParser::InvalidArgument, "login timeout is outside supported bounds"
    end
    options
  end
end

if $PROGRAM_NAME == __FILE__
  begin
    options = RoomCaptureRun.parse_options(ARGV)
    report = RoomCaptureRun::Runner.new(options).run
    puts "room-capture|ok=#{report['ok']}|captures=#{report['captures'].length}|room=#{report.dig('room', 'room_number')}"
  rescue OptionParser::ParseError => error
    warn "room-capture-usage|#{error.message}"
    exit 2
  rescue RoomCaptureRun::ValidationError => error
    warn "room-capture-error|#{error.message}"
    exit 1
  end
end
