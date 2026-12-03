#!/usr/bin/env ruby

require "json"
require "minitest/autorun"
require "open3"
require "tmpdir"

require_relative "map_action_inventory"

class MapActionInventoryTest < Minitest::Test
  def fixture_rooms
    [
      {
        "id" => 1, "title" => ["[One]"], "wayto" => {
          "2" => "east",
          "3" => "go wooden gate",
          "4" => "climb rope",
          "5" => nil,
          "6" => %(say "hello";pause 2;east),
          "7" => "wait;n;go door",
          "8" => "###weird###",
          "NOTES" => "not a real edge"
        },
        "timeto" => { "2" => 0.2, "3" => "5", "4" => nil, "6" => 1.4, "7" => 0.6 },
        "uid" => [101]
      },
      {
        "id" => 2, "title" => ["[Two]"], "wayto" => {}, "timeto" => {}, "uid" => [102]
      }
    ]
  end

  def test_classifies_value_shapes_without_exposing_literal_text
    Dir.mktmpdir("gray-engine-map-action-inventory") do |root|
      source = File.join(root, "map-2.json")
      File.write(source, JSON.generate(fixture_rooms))
      report = GrayEngine::MapActionInventory.new(source).run

      assert_equal "ok", report.fetch("status")
      assert_equal "map-2.json", report.dig("source", "basename")
      assert_match(/\A[0-9a-f]{64}\z/, report.dig("source", "sha256"))

      assert_equal 8, report.dig("wayto", "total")
      assert_equal 1, report.dig("wayto", "invalid_destination_keys")
      assert_equal 1, report.dig("wayto", "value_shapes", "single_word")
      assert_equal 1, report.dig("wayto", "value_shapes", "go_phrase")
      assert_equal 1, report.dig("wayto", "value_shapes", "climb_phrase")
      assert_equal 1, report.dig("wayto", "value_shapes", "null")
      assert_equal 2, report.dig("wayto", "value_shapes", "compound")
      assert_equal 2, report.dig("wayto", "value_shapes", "unclassified_residual")

      assert_equal 2, report.dig("wayto", "compound", "count")
      assert_equal 2, report.dig("wayto", "compound", "segment_count_histogram", "3")
      assert_equal 1, report.dig("wayto", "compound", "segment_shapes", "quoted_dialogue")
      assert_equal 1, report.dig("wayto", "compound", "segment_shapes", "wait_with_duration")
      assert_equal 2, report.dig("wayto", "compound", "segment_shapes", "single_word")
      assert_equal 1, report.dig("wayto", "compound", "segment_shapes", "wait")
      assert_equal 1, report.dig("wayto", "compound", "segment_shapes", "go_phrase")

      assert_equal 5, report.dig("timeto", "total")
      assert_equal 3, report.dig("timeto", "value_shapes", "numeric")
      assert_equal 1, report.dig("timeto", "value_shapes", "string")
      assert_equal 1, report.dig("timeto", "value_shapes", "null")

      json = JSON.generate(report)
      refute_includes json, "wooden gate"
      refute_includes json, "hello"
      refute_includes json, "###weird###"
    end
  end

  def test_directory_selects_latest_source
    Dir.mktmpdir("gray-engine-map-action-inventory") do |root|
      File.write(File.join(root, "map-1.json"), JSON.generate(fixture_rooms.first(1)))
      File.write(File.join(root, "map-2.json"), JSON.generate(fixture_rooms))
      assert_equal "map-2.json",
                   GrayEngine::MapActionInventory.new(root).run.dig("source", "basename")
    end
  end

  def test_classifies_observed_climb_abbreviations
    inventory = GrayEngine::MapActionInventory.new(__FILE__)
    assert_equal "climb_phrase", inventory.send(:classify_segment, "cli cliff")
    assert_equal "climb_phrase", inventory.send(:classify_segment, "clim ladder")
    assert_equal "climb_phrase", inventory.send(:classify_segment, "climb wall")
  end

  def test_schema_drift_fails_closed
    Dir.mktmpdir("gray-engine-map-action-inventory") do |root|
      bad = fixture_rooms
      bad.first["surprise"] = true
      source = File.join(root, "bad.json")
      File.write(source, JSON.generate(bad))
      error = assert_raises(GrayEngine::MapActionInventory::ValidationError) do
        GrayEngine::MapActionInventory.new(source).run
      end
      assert_includes error.message, "unknown map fields"
    end
  end

  def test_missing_required_field_fails_closed
    Dir.mktmpdir("gray-engine-map-action-inventory") do |root|
      bad = fixture_rooms
      bad.first.delete("timeto")
      source = File.join(root, "bad.json")
      File.write(source, JSON.generate(bad))
      error = assert_raises(GrayEngine::MapActionInventory::ValidationError) do
        GrayEngine::MapActionInventory.new(source).run
      end
      assert_includes error.message, "missing required map fields"
    end
  end

  def test_non_object_wayto_fails_closed
    Dir.mktmpdir("gray-engine-map-action-inventory") do |root|
      bad = fixture_rooms
      bad.first["wayto"] = []
      source = File.join(root, "bad.json")
      File.write(source, JSON.generate(bad))
      error = assert_raises(GrayEngine::MapActionInventory::ValidationError) do
        GrayEngine::MapActionInventory.new(source).run
      end
      assert_includes error.message, "wayto and timeto must be objects"
    end
  end

  def test_non_string_wayto_value_fails_closed
    Dir.mktmpdir("gray-engine-map-action-inventory") do |root|
      bad = fixture_rooms
      bad.first["wayto"] = { "2" => 5 }
      source = File.join(root, "bad.json")
      File.write(source, JSON.generate(bad))
      error = assert_raises(GrayEngine::MapActionInventory::ValidationError) do
        GrayEngine::MapActionInventory.new(source).run
      end
      assert_includes error.message, "wayto value must be a string or null"
    end
  end

  def test_cli_writes_parseable_json
    Dir.mktmpdir("gray-engine-map-action-inventory") do |root|
      source = File.join(root, "map-1.json")
      output = File.join(root, "report.json")
      File.write(source, JSON.generate(fixture_rooms))
      stdout, stderr, status = Open3.capture3(
        RbConfig.ruby, File.expand_path("map_action_inventory.rb", __dir__),
        "--output", output, source
      )
      assert status.success?, "stdout=#{stdout}\nstderr=#{stderr}"
      assert_equal 8, JSON.parse(File.read(output)).dig("wayto", "total")
    end
  end
end
