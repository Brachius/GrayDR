#!/usr/bin/env ruby

require "minitest/autorun"

require_relative "travel_live_validation"

class TravelLiveValidationTest < Minitest::Test
  def base_arguments
    [
      "--ack-live", "--package", "C:/nonexistent/pkg",
      "--profile", "C:/nonexistent/client.ini",
      "--character", "Brachius", "--destination", "1040038"
    ]
  end

  def parse(extra = [])
    TravelLiveValidation.parse_options(base_arguments + extra)
  end

  def test_requires_package_profile_character_and_destination
    assert_raises(OptionParser::MissingArgument) do
      TravelLiveValidation.parse_options(["--ack-live"])
    end
    assert_raises(OptionParser::MissingArgument) do
      TravelLiveValidation.parse_options(
        ["--ack-live", "--package", "x", "--profile", "y", "--destination", "5"]
      )
    end
  end

  def test_defaults_are_bounded_and_safe
    options = parse
    assert_equal 17_895, options[:port]
    assert_equal %w[engaged state_wait knockdown stand_blocked asleep],
                 options[:abort_statuses]
    refute options[:ack_move]
    refute options[:allow_failure]
    assert_equal 300, options[:movement_timeout]
  end

  def test_rejects_out_of_bounds_timeouts
    assert_raises(OptionParser::InvalidArgument) { parse(["--movement-timeout", "5"]) }
    assert_raises(OptionParser::InvalidArgument) { parse(["--poll-interval", "0.1"]) }
    assert_raises(OptionParser::InvalidArgument) { parse(["--port", "0"]) }
  end

  def test_runner_refuses_without_live_acknowledgement
    options = parse
    options[:ack_live] = nil
    error = assert_raises(TravelLiveValidation::ValidationError) do
      TravelLiveValidation::Runner.new(options)
    end
    assert_includes error.message, "--ack-live"
  end

  def test_runner_refuses_movement_with_multiple_characters
    options = parse(["--ack-move", "--character", "Second"])
    error = assert_raises(TravelLiveValidation::ValidationError) do
      TravelLiveValidation::Runner.new(options)
    end
    assert_includes error.message, "exactly one character"
  end

  def test_runner_validates_destination_and_character_ids
    options = parse
    options[:destination] = -3
    assert_raises(TravelLiveValidation::ValidationError) do
      TravelLiveValidation::Runner.new(options)
    end
    options = parse
    options[:characters] = ["bad name!"]
    assert_raises(TravelLiveValidation::ValidationError) do
      TravelLiveValidation::Runner.new(options)
    end
  end

  def test_readiness_probe_embeds_destination_and_sends_no_movement
    source = TravelLiveValidation.readiness_probe_source(1234)
    assert_includes source, "dr.travel.route({ from = here_id, to = 1234 })"
    assert_includes source, "dr.travel.resolve"
    refute_includes source, "dr.travel.start"
    refute_includes source, "dr.command"
  end

  def test_movement_sources_are_bounded_to_the_typed_api
    start = TravelLiveValidation.movement_start_source(77)
    assert_includes start, "dr.travel.start({ room_id = 77 })"
    refute_includes start, "dr.command"
    status = TravelLiveValidation.movement_status_source
    assert_includes status, "dr.travel.status()"
    cancel = TravelLiveValidation.movement_cancel_source
    assert_includes cancel, "dr.travel.cancel()"
  end

  def test_host_command_is_staged_and_isolated
    command = TravelLiveValidation.host_command(
      stage: "C:/stage", log_path: "C:/stage/log.txt", port: 17_895,
      characters: %w[Brachius]
    )
    assert_equal "C:/stage/EngineHost.exe", command.first
    assert_includes command, "--bridge-port"
    assert_includes command, "17895"
    assert_includes command, "--character"
    assert_includes command, "Brachius"
    refute_includes command.join(" "), "capture"
  end

  def test_runner_reports_mode
    readiness = TravelLiveValidation::Runner.new(parse)
    assert_equal "readiness",
                 readiness.instance_variable_get(:@report)["mode"]
    movement = TravelLiveValidation::Runner.new(parse(["--ack-move"]))
    assert_equal "movement",
                 movement.instance_variable_get(:@report)["mode"]
  end
end
