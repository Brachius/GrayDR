#!/usr/bin/env ruby

require "minitest/autorun"
require "socket"
require "tmpdir"

require_relative "workflow_live_validation"

class FakeManyContentionBridge
  def initialize(authority, participants, acquisition_order: participants)
    @authority = authority
    @participants = participants
    @acquisition_order = acquisition_order
    @events = []
    @stopped = false
  end

  def clear_events
    @events.clear
  end

  def request(operation, fields = {})
    case operation
    when "run"
      if fields.fetch("character") == @authority
        @events << event("script", @authority, "LIVE|many-contention|owner-ready\t1")
      end
    when "stop"
      @stopped = true
      @events << event("script_stopped", @authority)
      @acquisition_order.each_with_index do |character, index|
        @events << event(
          "script", character,
          "LIVE|many-contention|acquired\t#{character}\t#{index + 2}"
        )
        @events << event("script_finished", character, nil, "success" => true)
      end
    when "workflow-state"
      active = @stopped ? 0 : 1
      pending = @stopped ? 0 : @participants.length
      return {
        "ok" => true,
        "workflow_state" => {
          "counts" => { "active_leases" => active, "pending_waits" => pending }
        }
      }
    end
    { "ok" => true }
  end

  def wait_event(timeout_seconds:)
    index = @events.index { |event| yield event }
    index ? @events.delete_at(index) : nil
  end

private

  def event(name, character, text = nil, extra = {})
    payload = { "event" => name, "character" => character }.merge(extra)
    payload["text"] = text if text
    { "type" => "event", "payload" => payload }
  end
end

class FakeCooperativeTaskBridge
  def initialize(authority, participant)
    @authority = authority
    @participant = participant
    @events = []
  end

  def clear_events
    @events.clear
  end

  def request(operation, fields = {})
    if operation == "run"
      character = fields.fetch("character")
      marker = if character == @authority
                 "LIVE|task|resume\tresume"
               elsif character == @participant
                 "LIVE|task|finish-current\tfinish_current"
               end
      if marker
        @events << event("script", character, marker)
        @events << event("script_finished", character, nil, "success" => true)
      end
    end
    { "ok" => true }
  end

  def wait_event(timeout_seconds:)
    index = @events.index { |event| yield event }
    index ? @events.delete_at(index) : nil
  end

private

  def event(name, character, text = nil, extra = {})
    payload = { "event" => name, "character" => character }.merge(extra)
    payload["text"] = text if text
    { "type" => "event", "payload" => payload }
  end
end

class WorkflowBridgeClientTest < Minitest::Test
  def test_interleaved_event_is_retained_while_request_result_is_returned
    server = TCPServer.new("127.0.0.1", 0)
    thread = Thread.new do
      socket = server.accept
      socket.puts(JSON.generate("type" => "ready", "ok" => true))
      request = JSON.parse(socket.gets)
      raise "missing request fields" unless request["character"] == "Luxur" && request["script"] == "probe.lua"
      socket.puts(JSON.generate(
        "type" => "event", "ok" => true,
        "payload" => { "event" => "script", "character" => "Luxur", "text" => "marker" }
      ))
      socket.puts(JSON.generate("type" => "result", "ok" => true, "id" => request.fetch("id")))
      socket.close
    end

    client = WorkflowLiveValidation::BridgeClient.new("127.0.0.1", server.addr[1])
    response = client.request("run", { "character" => "Luxur", "script" => "probe.lua" })
    assert response["ok"]
    event = client.wait_event(timeout_seconds: 1) { |item| item.dig("payload", "text") == "marker" }
    refute_nil event
  ensure
    client&.close
    thread&.join
    server&.close
  end

  def test_failed_request_becomes_validation_error
    server = TCPServer.new("127.0.0.1", 0)
    thread = Thread.new do
      socket = server.accept
      socket.puts(JSON.generate("type" => "ready", "ok" => true))
      request = JSON.parse(socket.gets)
      socket.puts(JSON.generate(
        "type" => "error", "ok" => false, "id" => request.fetch("id"), "error" => "nope"
      ))
      socket.close
    end

    client = WorkflowLiveValidation::BridgeClient.new("127.0.0.1", server.addr[1])
    error = assert_raises(WorkflowLiveValidation::ValidationError) { client.request("run") }
    assert_includes error.message, "nope"
  ensure
    client&.close
    thread&.join
    server&.close
  end
end

class WorkflowDisposablePackageTest < Minitest::Test
  def test_stages_package_and_imports_profile_without_changing_sources
    Dir.mktmpdir do |root|
      package = File.join(root, "package")
      staging = File.join(root, "staging")
      profile = File.join(root, "saved", "client.ini")
      FileUtils.mkdir_p(package)
      FileUtils.mkdir_p(File.dirname(profile))
      File.binwrite(File.join(package, "EngineHost.exe"), "host")
      File.binwrite(File.join(package, "EngineCtl.exe"), "ctl")
      File.binwrite(profile, "[EngineSessions]\nprofileCount=2\n")
      disposable = WorkflowLiveValidation::DisposablePackage.new(
        package: package, profile: profile, staging_root: staging
      )

      path = disposable.prepare
      assert_equal "host", File.binread(File.join(path, "EngineHost.exe"))
      assert_equal File.binread(profile),
                   File.binread(File.join(path, "profiles", "default", "client.ini"))
      script = disposable.write_script("probe", "dr.log('ok')\n")
      assert_equal "dr.log('ok')\r\n", File.binread(script)
      runner = WorkflowLiveValidation::Runner.new(
        package: package, profile: profile, staging_root: staging,
        port: 1, login_timeout: 1, characters: %w[Luxur croflux], ack_live: true
      )
      scripts = runner.send(:write_scripts, disposable)
      handoff_source = File.binread(scripts.fetch(:handoff_source))
      assert_includes handoff_source, "result.target_owner.character_id"
      refute_includes handoff_source, "result.new_owner"
      task_resume = File.binread(scripts.fetch(:task_resume))
      assert_includes task_resume, "dr.task.begin"
      assert_includes task_resume, "after_interrupt = \"resume\""
      task_finish_current = File.binread(scripts.fetch(:task_finish_current))
      assert_includes task_finish_current, "after_interrupt = \"finish_current\""
      counts = runner.send(:workflow_counts, "counts" => { "active_leases" => 1 })
      assert_equal 1, counts["active_leases"]
      many_runner = WorkflowLiveValidation::Runner.new(
        package: package, profile: profile, staging_root: staging,
        port: 1, login_timeout: 1,
        characters: %w[Luxur croflux Tirax Braxa], ack_live: true
      )
      many_scripts = many_runner.send(:write_scripts, disposable)
      assert_equal %w[croflux Tirax Braxa],
                   many_scripts.fetch(:many_mailbox_senders).keys
      assert_equal %w[croflux Tirax Braxa],
                   many_scripts.fetch(:many_contention_waiters).keys
      receiver = File.binread(many_scripts.fetch(:many_mailbox_receiver))
      assert_includes receiver, "croflux"
      assert_includes receiver, "Tirax"
      assert_includes receiver, "Braxa"
      assert_equal "host", File.binread(File.join(package, "EngineHost.exe"))

      disposable.cleanup
      refute Dir.exist?(path)
    end
  end

  def test_missing_live_acknowledgement_is_rejected_before_runtime_work
    error = assert_raises(WorkflowLiveValidation::ValidationError) do
      WorkflowLiveValidation::Runner.new(
        package: "missing", profile: "missing", staging_root: "missing",
        port: 1, login_timeout: 1, characters: %w[Luxur croflux]
      )
    end
    assert_includes error.message, "--ack-live"
  end

  def test_occupied_port_is_rejected_before_package_or_profile_access
    server = TCPServer.new("127.0.0.1", 0)
    runner = WorkflowLiveValidation::Runner.new(
      package: "missing", profile: "missing", staging_root: "missing",
      port: server.addr[1], login_timeout: 1,
      characters: %w[Luxur croflux], ack_live: true
    )

    error = assert_raises(WorkflowLiveValidation::ValidationError) do
      runner.send(:ensure_port_available)
    end
    assert_includes error.message, "unavailable"
  ensure
    server&.close
  end

  def test_many_character_contention_records_fifo_order_and_increasing_fences
    characters = %w[Luxur croflux Tirax Braxa]
    runner = WorkflowLiveValidation::Runner.new(
      package: "package", profile: "profile", staging_root: "staging",
      port: 1, login_timeout: 1, characters: characters, ack_live: true
    )
    bridge = FakeManyContentionBridge.new(characters.first, characters.drop(1))
    runner.instance_variable_set(:@bridge, bridge)
    scripts = {
      many_contention_owner: "owner.lua",
      many_contention_waiters: characters.drop(1).to_h do |character|
        [character, "waiter-#{character}.lua"]
      end
    }

    runner.send(:run_many_contention, scripts)

    result = runner.instance_variable_get(:@report).fetch("scenarios").last
    assert result.fetch("ok")
    assert_equal characters.drop(1), result.fetch("acquisition_order")
    assert_equal [2, 3, 4], result.fetch("fencing_tokens")
  end

  def test_cooperative_task_gate_requires_two_character_success
    characters = %w[Luxur croflux]
    runner = WorkflowLiveValidation::Runner.new(
      package: "package", profile: "profile", staging_root: "staging",
      port: 1, login_timeout: 1, characters: characters, ack_live: true
    )
    runner.instance_variable_set(
      :@bridge, FakeCooperativeTaskBridge.new(characters.first, characters.last)
    )

    runner.send(:run_cooperative_tasks, {
      task_resume: "task-resume.lua",
      task_finish_current: "task-finish-current.lua"
    })

    result = runner.instance_variable_get(:@report).fetch("scenarios").last
    assert result.fetch("ok")
    assert_equal({ "Luxur" => "resume", "croflux" => "finish_current" },
                 result.fetch("policies"))
  end

  def test_scenario_metadata_requires_an_explicit_wrapper
    runner = WorkflowLiveValidation::Runner.new(
      package: "package", profile: "profile", staging_root: "staging",
      port: 1, login_timeout: 1,
      characters: %w[Luxur croflux], ack_live: true
    )
    bridge = Object.new
    bridge.define_singleton_method(:clear_events) {}
    runner.instance_variable_set(:@bridge, bridge)

    runner.send(:scenario, "ordinary") { { "internal" => "not-report-data" } }

    result = runner.instance_variable_get(:@report).fetch("scenarios").last
    refute result.key?("internal")
  end

  def test_many_character_contention_rejects_out_of_order_acquisition
    characters = %w[Luxur croflux Tirax Braxa]
    participants = characters.drop(1)
    runner = WorkflowLiveValidation::Runner.new(
      package: "package", profile: "profile", staging_root: "staging",
      port: 1, login_timeout: 1, characters: characters, ack_live: true
    )
    bridge = FakeManyContentionBridge.new(
      characters.first, participants,
      acquisition_order: %w[Tirax croflux Braxa]
    )
    runner.instance_variable_set(:@bridge, bridge)
    scripts = {
      many_contention_owner: "owner.lua",
      many_contention_waiters: participants.to_h do |character|
        [character, "waiter-#{character}.lua"]
      end
    }

    error = assert_raises(WorkflowLiveValidation::ValidationError) do
      runner.send(:run_many_contention, scripts)
    end
    assert_includes error.message, "order mismatch"
  end

  def test_duplicate_character_ids_are_rejected
    error = assert_raises(WorkflowLiveValidation::ValidationError) do
      WorkflowLiveValidation::Runner.new(
        package: "missing", profile: "missing", staging_root: "missing",
        port: 1, login_timeout: 1,
        characters: %w[Luxur croflux Luxur], ack_live: true
      )
    end
    assert_includes error.message, "unique"
  end
end
