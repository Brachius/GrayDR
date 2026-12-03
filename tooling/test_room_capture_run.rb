#!/usr/bin/env ruby

require "minitest/autorun"

require_relative "room_capture_run"

class RoomCaptureRunTest < Minitest::Test
  def base_arguments
    [
      "--ack-live", "--ack-private-capture",
      "--package", "C:/nonexistent/pkg",
      "--profile", "C:/nonexistent/client.ini",
      "--character", "Dehaka",
      "--capture-dir", "C:/nonexistent/captures"
    ]
  end

  def parse(extra = [])
    RoomCaptureRun.parse_options(base_arguments + extra)
  end

  def test_requires_package_profile_character_and_capture_dir
    assert_raises(OptionParser::MissingArgument) do
      RoomCaptureRun.parse_options(["--ack-live", "--ack-private-capture"])
    end
  end

  def test_defaults_are_bounded
    options = parse
    assert_equal 17_896, options[:port]
    assert_equal 120, options[:login_timeout]
    refute options[:look]
  end

  def test_runner_refuses_without_acknowledgements
    options = parse
    options[:ack_live] = nil
    error = assert_raises(RoomCaptureRun::ValidationError) do
      RoomCaptureRun::Runner.new(options)
    end
    assert_includes error.message, "--ack-live"

    options = parse
    options[:ack_private_capture] = nil
    error = assert_raises(RoomCaptureRun::ValidationError) do
      RoomCaptureRun::Runner.new(options)
    end
    assert_includes error.message, "--ack-private-capture"
  end

  def test_runner_validates_character_id
    options = parse
    options[:character] = "bad name!"
    assert_raises(RoomCaptureRun::ValidationError) do
      RoomCaptureRun::Runner.new(options)
    end
  end

  def test_probe_sources_send_look_at_most
    look = RoomCaptureRun.look_probe_source
    assert_includes look, "dr.command(\"look\")"
    settle = RoomCaptureRun.settle_probe_source
    refute_includes settle, "dr.command"
    # Never any movement or travel commands from this runner.
    [look, settle].each do |source|
      refute_includes source, "dr.travel"
      refute_includes source, "dr.send"
      %w[north south east west go climb swim retreat].each do |verb|
        refute_includes source, "\"#{verb}\""
      end
    end
  end

  def test_host_command_captures_outside_stage
    command = RoomCaptureRun.host_command(
      stage: "C:/stage", log_path: "C:/stage/log.txt",
      capture_directory: "C:/keep/captures", port: 17_896,
      character: "Dehaka"
    )
    assert_equal "C:/stage/EngineHost.exe", command.first
    assert_includes command, "--private-capture-after-handshake"
    assert_includes command, "C:/keep/captures"
    assert_includes command, "--acknowledge-private-capture"
    assert_includes command, "--character"
    assert_includes command, "Dehaka"
  end
end
