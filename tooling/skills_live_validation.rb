#!/usr/bin/env ruby

require "base64"
require "cgi"
require "fileutils"
require "json"
require "optparse"
require "socket"
require "timeout"
require "time"

require_relative "workflow_live_validation"

module SkillsLiveValidation
  ValidationError = WorkflowLiveValidation::ValidationError

  MIN_CHARACTERS = 2
  MAX_CHARACTERS = 8
  MAX_CAPTURE_BYTES = 4 * 1024 * 1024
  MAX_SKILLS = 256
  MAX_SKILL_NAME_BYTES = 128
  MAX_SKILL_RANK = 100_000
  EXP_COMMAND = "exp all 0"
  MINDSTATES = [
    "clear", "dabbling", "perusing", "learning", "thoughtful", "thinking",
    "considering", "pondering", "ruminating", "concentrating", "attentive",
    "deliberative", "interested", "examining", "understanding", "absorbing",
    "intrigued", "scrutinizing", "analyzing", "studious", "focused",
    "very focused", "engaged", "very engaged", "cogitating", "fascinated",
    "captivated", "engrossed", "riveted", "very riveted", "rapt",
    "very rapt", "enthralled", "nearly locked", "mind lock"
  ].freeze

  class CaptureAnalyzer
    COMPONENT = /<component\b([^>]*\bid=(['"])exp\s+(.*?)\2[^>]*)>(.*?)<\/component\s*>/im
    CLEAR = /<clearStream\b[^>]*\bid=(['"])experience\1[^>]*\/?\s*>/im
    PROMPT = /<prompt\b[^>]*>/im

    def initialize(max_bytes: MAX_CAPTURE_BYTES)
      @max_bytes = max_bytes
    end

    def analyze(path, character:)
      header, events = load_capture(path)
      unless header["provenance"] == "unverified-recorded" &&
             header["sanitized"] == false &&
             header["source_kind"] == "transport-ledger"
        raise ValidationError, "#{character} private capture header is invalid"
      end

      inbound = +"".b
      post_command_inbound = +"".b
      outbound_bytes = 0
      command_seen = false
      events.each do |event|
        if event["contains_authentication_secret"] == true
          raise ValidationError,
                "#{character} capture contains an authentication-secret event"
        end
        payload = decode_payload(event, character)
        if event["direction"] == "inbound"
          inbound << payload
          post_command_inbound << payload if command_seen
        elsif event["direction"] == "outbound"
          outbound_bytes += payload.bytesize
          command_seen ||= exp_command_payload?(payload)
        else
          raise ValidationError, "#{character} capture has an invalid direction"
        end
        if inbound.bytesize + outbound_bytes > @max_bytes
          raise ValidationError, "#{character} capture byte limit exceeded"
        end
      end

      text = inbound.force_encoding(Encoding::UTF_8)
      unless text.valid_encoding?
        raise ValidationError, "#{character} capture contains invalid UTF-8"
      end
      components = text.scan(COMPONENT)
      post_command = analyze_post_command(
        post_command_inbound.force_encoding(Encoding::UTF_8), character
      )
      component_attribute_names = []
      child_attributes = Hash.new { |hash, key| hash[key] = [] }
      child_tags = []
      full = 0
      brief = 0
      mindstates = []
      shapes = []
      value_formats = Hash.new(0)
      normalized_value_shapes = Hash.new(0)

      components.each do |attributes, _quote, name, body|
        component_attribute_names.concat(attribute_names(attributes))
        tags = body.scan(/<\/?([A-Za-z_:][A-Za-z0-9_:.-]*)\b/).flatten
        child_tags.concat(tags)
        body.scan(/<([A-Za-z_:][A-Za-z0-9_:.-]*)\b([^>]*)>/m) do |tag, attrs|
          child_attributes[tag].concat(attribute_names(attrs))
        end
        if body.match?(/<d\b/i)
          brief += 1
        else
          full += 1
          plain = plain_component_text(body)
          match = plain.match(/\b\d{1,6}\s+\d{1,3}\s*%\s+(.+?)\s*\z/)
          if match
            candidate = match[1].downcase
            mindstates << candidate if MINDSTATES.include?(candidate)
          end
        end
        value_formats[value_format(name, body)] += 1
        normalized_value_shapes[normalized_value_shape(body)] += 1
        shapes << sanitized_shape(attributes, body)
      end

      {
        "character" => character,
        "capture_events" => events.length,
        "inbound_bytes" => inbound.bytesize,
        "outbound_bytes" => outbound_bytes,
        "exp_command_seen" => command_seen,
        "post_command" => post_command,
        "experience_clear_count" => text.scan(CLEAR).length,
        "experience_component_count" => components.length,
        "full_component_count" => full,
        "brief_component_count" => brief,
        "prompt_count" => text.scan(PROMPT).length,
        "component_attribute_names" => component_attribute_names.uniq.sort,
        "child_tags" => child_tags.uniq.sort,
        "child_attribute_names" => child_attributes.transform_values { |values| values.uniq.sort }
                                                     .sort.to_h,
        "mindstate_names" => mindstates.uniq.sort,
        "value_formats" => value_formats.sort.to_h,
        "normalized_value_shapes" => normalized_value_shapes.sort.to_h,
        "protocol_shapes" => shapes.uniq.first(8)
      }
    end

    private

    def load_capture(path)
      lines = File.readlines(path, mode: "rb", chomp: true)
      raise ValidationError, "private capture is empty: #{path}" if lines.empty?
      objects = lines.map.with_index do |line, index|
        JSON.parse(line)
      rescue JSON::ParserError => error
        raise ValidationError,
              "private capture JSON is invalid at line #{index + 1}: #{error.message}"
      end
      [objects.shift, objects]
    rescue Errno::ENOENT
      raise ValidationError, "private capture was not created: #{path}"
    end

    def decode_payload(event, character)
      Base64.strict_decode64(event.fetch("payload_base64"))
    rescue KeyError, ArgumentError
      raise ValidationError, "#{character} capture has invalid base64 payload"
    end

    def attribute_names(attributes)
      attributes.scan(/([A-Za-z_:][A-Za-z0-9_:.-]*)\s*=/).flatten
    end

    def exp_command_payload?(payload)
      text = payload.dup.force_encoding(Encoding::UTF_8)
      text.valid_encoding? && text.sub(/\A<c>/i, "").strip.casecmp?(EXP_COMMAND)
    end

    def analyze_post_command(text, character)
      unless text.valid_encoding?
        raise ValidationError, "#{character} post-command capture contains invalid UTF-8"
      end
      without_components = text.gsub(/<component\b.*?<\/component\s*>/im, "\n")
      plain = CGI.unescapeHTML(
        without_components.gsub(/&nbsp;/i, "\u00A0").gsub(/<[^>]+>/m, "\n")
      )
      lines = plain.lines.map { |line| line.gsub(/[[:space:]\u00A0]+/, " ").strip }
                   .reject(&:empty?)
      named_pattern = MINDSTATES.sort_by { |state| -state.length }
                                .map { |state| Regexp.escape(state) }.join("|")
      named = lines.sum do |line|
        line.scan(/\b\d{1,6}\s+\d{1,3}\s*%\s+(?:#{named_pattern})\b/i).length
      end
      numeric = lines.sum do |line|
        line.scan(/\b\d{1,6}\s+\d{1,3}\s*%\s+\[\d{1,2}\s*\/\s*34\]/).length
      end
      shapes = Hash.new(0)
      lines.each do |line|
        shape = line.gsub(/\p{L}[\p{L}\p{M}'-]*/u, "W").gsub(/\d+/, "N")[0, 256]
        shapes[shape] += 1
      end
      {
        "nonempty_line_count" => lines.length,
        "named_skill_value_count" => named,
        "numeric_skill_value_count" => numeric,
        "normalized_line_shapes" => shapes.sort_by { |shape, count| [-count, shape] }
                                           .first(16).to_h
      }
    end

    def plain_component_text(body)
      CGI.unescapeHTML(body.gsub(/&nbsp;/i, "\u00A0").gsub(/<[^>]+>/m, ""))
         .gsub(/[[:space:]\u00A0]+/, " ").strip
    end

    def value_format(name, body)
      return "tdp" if name.casecmp?("tdp")
      plain = plain_component_text(body)
      return "empty" if plain.empty?
      normalized = normalized_value_shape(body)
      return "numeric_brief" if normalized.match?(/N\s+N%\s+\[N\/N\]\z/)
      folded = plain.downcase
      return "named_full" if MINDSTATES.any? { |state| folded.end_with?(state) }
      "unrecognized"
    end

    def normalized_value_shape(body)
      plain_component_text(body)
        .gsub(/\p{L}[\p{L}\p{M}'-]*/u, "W")
        .gsub(/\d+/, "N")[0, 256]
    end

    def sanitized_shape(attributes, body)
      component_attributes = attribute_names(attributes).uniq.sort.join(",")
      child_shapes = body.scan(/<([A-Za-z_:][A-Za-z0-9_:.-]*)\b([^>]*)>/m)
                         .map do |tag, attrs|
        "#{tag}(#{attribute_names(attrs).uniq.sort.join(',')})"
      end.uniq.sort.join(",")
      value = if body.match?(/<d\b/i)
                "SKILL: RANK PERCENT% [MINDSTATE/34]"
              else
                "SKILL: RANK PERCENT% MINDSTATE"
              end
      "component(attributes=#{component_attributes};children=#{child_shapes};value=#{value})"
    end
  end

  class StateValidator
    def self.validate(state, character:)
      unless state.is_a?(Hash) && state["prompt_visible"] == true
        raise ValidationError, "#{character} is not prompt-ready"
      end
      collection = state.dig("structured_state", "skills")
      unless collection.is_a?(Hash)
        raise ValidationError, "#{character} typed skill collection is missing"
      end
      unless collection["complete"] == true
        raise ValidationError, "#{character} typed skill collection is incomplete"
      end
      records = collection["skills"]
      unless records.is_a?(Array) && !records.empty? && records.length <= MAX_SKILLS
        raise ValidationError, "#{character} typed skill count is outside 1..#{MAX_SKILLS}"
      end

      names = {}
      records.each_with_index do |record, index|
        validate_record(record, character, index)
        folded = record.fetch("name").downcase
        raise ValidationError, "#{character} has a duplicate typed skill name" if names[folded]
        names[folded] = true
      end
      {
        "complete" => true,
        "skill_count" => records.length,
        "schema_version" => collection["schema_version"],
        "source_sequence" => collection["source_sequence"],
        "provenance" => collection["provenance"],
        "bounds_checked" => true
      }
    end

    def self.validate_record(record, character, index)
      unless record.is_a?(Hash)
        raise ValidationError, "#{character} skill #{index} is not an object"
      end
      name = record["name"]
      unless name.is_a?(String) && !name.empty? && name == name.strip &&
             name.valid_encoding? && name.bytesize <= MAX_SKILL_NAME_BYTES
        raise ValidationError, "#{character} skill #{index} has an invalid name"
      end
      rank = record["rank"]
      percent = record["percent"]
      mindstate = record["mindstate"]
      unless rank.is_a?(Integer) && rank.between?(0, MAX_SKILL_RANK)
        raise ValidationError, "#{character} skill #{index} rank is invalid"
      end
      unless percent.is_a?(Integer) && percent.between?(0, 100)
        raise ValidationError, "#{character} skill #{index} percent is invalid"
      end
      unless mindstate.is_a?(Integer) && mindstate.between?(0, MINDSTATES.length - 1)
        raise ValidationError, "#{character} skill #{index} mindstate is invalid"
      end
      unless record["mindstate_name"] == MINDSTATES.fetch(mindstate)
        raise ValidationError, "#{character} skill #{index} mindstate name is invalid"
      end
    end
    private_class_method :validate_record
  end

  def self.state_evidence(state, character:)
    StateValidator.validate(state, character: character).merge("ok" => true)
  rescue ValidationError => error
    { "ok" => false, "error" => error.message }
  end

  def self.host_command(stage:, log_path:, capture_directory:, port:, characters:)
    command = [
      File.join(stage, "EngineHost.exe"),
      "--profile", "default",
      "--bridge-port", port.to_s,
      "--log", log_path,
      "--private-capture-after-handshake", capture_directory,
      "--acknowledge-private-capture"
    ]
    characters.each { |character| command.concat(["--character", character]) }
    command
  end

  def self.lua_probe_source
    <<~LUA
      local snapshot = dr.skills.snapshot()
      assert(snapshot.complete, "typed skill snapshot is incomplete")
      assert(#snapshot.skills > 0, "typed skill snapshot is empty")
      local first = snapshot.skills[1]
      local exact, reason = dr.skills.get(string.upper(first.name))
      assert(reason == nil and exact ~= nil, "case-insensitive skill lookup failed")
      assert(exact.name == first.name and exact.rank == first.rank and
             exact.percent == first.percent and exact.mindstate == first.mindstate and
             exact.mindstate_name == first.mindstate_name,
             "typed skill lookup disagrees with snapshot")
      dr.log("LIVE|skills|ok", #snapshot.skills)
    LUA
  end

  class Runner
    def initialize(options)
      @options = options
      @characters = options.fetch(:characters)
      unless (MIN_CHARACTERS..MAX_CHARACTERS).cover?(@characters.length)
        raise ValidationError,
              "#{MIN_CHARACTERS} through #{MAX_CHARACTERS} characters are required for this gate"
      end
      if @characters.uniq.length != @characters.length
        raise ValidationError, "character IDs must be unique"
      end
      invalid = @characters.reject { |value| value.match?(/\A[A-Za-z0-9_-]{1,64}\z/) }
      raise ValidationError, "invalid character ID: #{invalid.first.inspect}" unless invalid.empty?
      raise ValidationError, "live acknowledgement is required (--ack-live)" unless options[:ack_live]
      unless options[:ack_private_capture]
        raise ValidationError,
              "private capture acknowledgement is required (--ack-private-capture)"
      end
      @report = {
        "schema_version" => 1,
        "started_at" => Time.now.iso8601,
        "device" => ENV.fetch("COMPUTERNAME", "unknown"),
        "package" => File.basename(File.expand_path(options.fetch(:package))),
        "characters" => @characters,
        "character_count" => @characters.length,
        "command" => EXP_COMMAND,
        "private_capture_retained" => false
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
        capture_directory = File.join(stage, "private-live-captures")
        FileUtils.mkdir_p(capture_directory)
        script = disposable.write_script("skills-live-probe", SkillsLiveValidation.lua_probe_source)
        log_path = File.join(stage, "skills-live-host.log")
        start_host(stage, log_path, capture_directory)
        connect_bridge
        subscribe
        verify_prompt_ready
        state_results = {}
        command_states = {}
        @characters.each do |character|
          response = @bridge.request("command", {
            "character" => character,
            "command" => EXP_COMMAND,
            "wait" => "prompt",
            "timeout_ms" => @options.fetch(:command_timeout) * 1000
          }, timeout_seconds: @options.fetch(:command_timeout) + 5)
          command_states[character] = response.fetch("state")
        end
        @characters.each do |character|
          state_results[character] = SkillsLiveValidation.state_evidence(
            command_states.fetch(character), character: character
          )
        end
        lua_results = @characters.to_h do |character|
          result = state_results.fetch(character)
          [character, result["ok"] ? run_lua_probe(character, script) :
            { "ok" => false, "skipped" => "invalid_typed_state" }]
        end
        stop_host
        analyzer = CaptureAnalyzer.new
        protocol_results = @characters.to_h do |character|
          path = File.join(capture_directory, "#{character}.private.jsonl")
          [character, analyzer.analyze(path, character: character)]
        end
        @report["states"] = state_results
        @report["lua"] = lua_results
        @report["protocol"] = protocol_results
        @report["coverage"] = {
          "characters_with_full" => protocol_results.count { |_id, item| item["full_component_count"].positive? },
          "characters_with_brief" => protocol_results.count { |_id, item| item["brief_component_count"].positive? },
          "subscribed_and_f2p_classification" => "external-test-input"
        }
        failed_states = state_results.reject { |_character, result| result["ok"] }
        unless failed_states.empty?
          raise ValidationError,
                "typed skill validation failed for: #{failed_states.keys.join(', ')}"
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
          "stage_removed" => stage.nil? || !Dir.exist?(stage),
          "private_capture_retained" => false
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

    def start_host(stage, log_path, capture_directory)
      command = SkillsLiveValidation.host_command(
        stage: stage, log_path: log_path, capture_directory: capture_directory,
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
        if Process.clock_gettime(Process::CLOCK_MONOTONIC) >= deadline
          readiness = @characters.to_h do |character|
            [character, states.dig(character, "prompt_visible") == true]
          end
          raise ValidationError, "characters did not reach prompt-ready state: #{readiness.inspect}"
        end
        sleep 0.5
      end
      @report["login"] = @characters.to_h do |character|
        [character, { "prompt_visible" => true }]
      end
    end

    def run_lua_probe(character, script)
      @bridge.clear_events
      @bridge.request("run", { "character" => character, "script" => script })
      output = @bridge.wait_event(timeout_seconds: 20) do |message|
        payload = message["payload"] || {}
        payload["event"] == "script" && payload["character"] == character &&
          payload["text"].to_s.start_with?("LIVE|skills|ok\t")
      end
      raise ValidationError, "missing Lua skills probe output for #{character}" unless output
      terminal = @bridge.wait_event(timeout_seconds: 20) do |message|
        payload = message["payload"] || {}
        payload["event"] == "script_finished" && payload["character"] == character
      end
      raise ValidationError, "missing Lua skills terminal event for #{character}" unless terminal
      payload = terminal.fetch("payload")
      unless payload["success"] == true
        raise ValidationError, "Lua skills probe failed for #{character}: #{payload['error']}"
      end
      count = Integer(output.dig("payload", "text").split("\t").last, 10)
      { "ok" => true, "skill_count" => count }
    rescue ArgumentError
      raise ValidationError, "Lua skills probe returned an invalid count for #{character}"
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
      ack_live: false,
      ack_private_capture: false,
      characters: [],
      port: 17_911,
      login_timeout: 120,
      command_timeout: 30,
      staging_root: File.expand_path("../../staging", __dir__)
    }
    parser = OptionParser.new do |opts|
      opts.banner = "Usage: ruby skills_live_validation.rb --ack-live --ack-private-capture --package PATH --profile PATH --character NAME --character NAME [options]"
      opts.on("--ack-live", "Acknowledge that this opens live DragonRealms sessions") { options[:ack_live] = true }
      opts.on("--ack-private-capture", "Acknowledge temporary private transport capture") { options[:ack_private_capture] = true }
      opts.on("--package PATH", "Validated package copied into disposable staging") { |value| options[:package] = value }
      opts.on("--profile PATH", "Existing Engine Lab profile with protected credentials") { |value| options[:profile] = value }
      opts.on("--character NAME", "Exact saved character ID; repeat 2..8 times") { |value| options[:characters] << value }
      opts.on("--port PORT", Integer, "Isolated localhost bridge port (default 17911)") { |value| options[:port] = value }
      opts.on("--login-timeout SECONDS", Integer, "Prompt-ready deadline (default 120)") { |value| options[:login_timeout] = value }
      opts.on("--command-timeout SECONDS", Integer, "Per-command deadline (default 30)") { |value| options[:command_timeout] = value }
      opts.on("--staging-root PATH", "Disposable staging root") { |value| options[:staging_root] = value }
      opts.on("--report PATH", "Write a secret-free JSON result") { |value| options[:report] = value }
    end
    parser.parse!(arguments)
    %i[package profile].each do |key|
      raise OptionParser::MissingArgument, "--#{key.to_s.tr('_', '-')}" unless options[key]
    end
    unless (1..65_535).cover?(options[:port])
      raise OptionParser::InvalidArgument, "port must be 1..65535"
    end
    unless (1..600).cover?(options[:login_timeout]) &&
           (1..120).cover?(options[:command_timeout])
      raise OptionParser::InvalidArgument, "timeouts are outside supported bounds"
    end
    options
  end
end

if $PROGRAM_NAME == __FILE__
  begin
    options = SkillsLiveValidation.parse_options(ARGV)
    report = SkillsLiveValidation::Runner.new(options).run
    puts JSON.generate(report)
  rescue StandardError => error
    warn error.message
    exit 1
  end
end
