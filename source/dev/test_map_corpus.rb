#!/usr/bin/env ruby

require "json"
require "minitest/autorun"
require "open3"
require "tmpdir"

require_relative "map_corpus"

class MapCorpusTest < Minitest::Test
  def fixture_rooms
    [
      {
        "id" => 1, "title" => ["[One]"], "description" => ["First room"],
        "paths" => ["Obvious exits: east."], "location" => "Test",
        "wayto" => { "2" => "east", "9" => "go portal" },
        "timeto" => { "2" => 0.2, "9" => "5" }, "tags" => ["bank"],
        "uid" => [101]
      },
      {
        "id" => 2, "title" => ["[Two]"], "description" => ["Second room"],
        "paths" => [], "wayto" => { "4" => nil }, "timeto" => {},
        "tags" => ["bank", "shop"], "uid" => [102, 999]
      },
      {
        "id" => 4, "title" => ["[Four]"], "description" => ["Fourth room"],
        "paths" => [], "wayto" => {}, "timeto" => { "2" => nil },
        "uid" => [999]
      }
    ]
  end

  def test_reports_value_free_graph_and_text_bounds
    Dir.mktmpdir("gray-engine-map-corpus") do |root|
      source = File.join(root, "map-2.json")
      File.write(source, JSON.generate(fixture_rooms))
      report = GrayEngine::MapCorpus.new(source).run

      assert_equal "ok", report.fetch("status")
      assert_equal "map-2.json", report.dig("source", "basename")
      assert_match(/\A[0-9a-f]{64}\z/, report.dig("source", "sha256"))
      assert_equal 3, report.dig("rooms", "count")
      assert_equal 1, report.dig("rooms", "minimum_id")
      assert_equal 4, report.dig("rooms", "maximum_id")
      assert_equal 1, report.dig("rooms", "id_gaps")
      assert_equal 3, report.dig("graph", "edges")
      assert_equal 3, report.dig("graph", "timing_edges")
      assert_equal 2, report.dig("graph", "maximum_out_degree")
      assert_equal 1, report.dig("graph", "missing_destination_edges")
      assert_equal 1, report.dig("graph", "wayto_without_timeto")
      assert_equal 1, report.dig("graph", "timeto_without_wayto")
      assert_equal 2, report.dig("graph", "wayto_value_types", "string")
      assert_equal 1, report.dig("graph", "wayto_value_types", "null")
      assert_equal 1, report.dig("graph", "timeto_value_types", "number")
      assert_equal 1, report.dig("graph", "timeto_value_types", "string")
      assert_equal 4, report.dig("text", "uid_value_types", "number")
      assert_equal 3, report.dig("text", "title_variants")
      assert_equal 3, report.dig("text", "tag_assignments")
      assert_equal 2, report.dig("text", "unique_tags")
      assert_equal 4, report.dig("text", "uid_assignments")
      assert_equal 3, report.dig("text", "unique_uids")
      refute_includes JSON.generate(report), "go portal"
      refute_includes JSON.generate(report), "First room"
    end
  end

  def test_directory_selects_latest_and_schema_drift_fails_closed
    Dir.mktmpdir("gray-engine-map-corpus") do |root|
      File.write(File.join(root, "map-1.json"), JSON.generate(fixture_rooms.first(1)))
      File.write(File.join(root, "map-2.json"), JSON.generate(fixture_rooms))
      assert_equal "map-2.json",
                   GrayEngine::MapCorpus.new(root).run.dig("source", "basename")

      bad = fixture_rooms
      bad.first["surprise"] = true
      source = File.join(root, "bad.json")
      File.write(source, JSON.generate(bad))
      error = assert_raises(GrayEngine::MapCorpus::ValidationError) do
        GrayEngine::MapCorpus.new(source).run
      end
      assert_includes error.message, "unknown map fields"
    end
  end

  def test_accepts_zero_room_id_and_zero_destination_key
    Dir.mktmpdir("gray-engine-map-corpus") do |root|
      rooms = [
        fixture_rooms.first.merge(
          "id" => 0,
          "wayto" => { "1" => "east" },
          "timeto" => { "1" => 0.2 }
        ),
        fixture_rooms[1].merge(
          "id" => 1,
          "wayto" => { "0" => "west" },
          "timeto" => { "0" => 0.2 }
        )
      ]
      source = File.join(root, "map-1.json")
      File.write(source, JSON.generate(rooms))
      report = GrayEngine::MapCorpus.new(source).run

      assert_equal 0, report.dig("rooms", "minimum_id")
      assert_equal 1, report.dig("rooms", "maximum_id")
      assert_equal 2, report.dig("graph", "edges")
      assert_equal 0, report.dig("graph", "missing_destination_edges")
    end
  end

  def test_accepts_null_path_placeholder_and_rejects_string_uid
    Dir.mktmpdir("gray-engine-map-corpus") do |root|
      rooms = fixture_rooms
      rooms.first["paths"] = [nil]
      source = File.join(root, "map-1.json")
      File.write(source, JSON.generate(rooms))
      report = GrayEngine::MapCorpus.new(source).run
      assert_equal 1, report.dig("text", "path_value_types", "null")

      rooms.first["uid"] = ["not-a-numeric-uid"]
      File.write(source, JSON.generate(rooms))
      error = assert_raises(GrayEngine::MapCorpus::ValidationError) do
        GrayEngine::MapCorpus.new(source).run
      end
      assert_includes error.message, "uid must be an array of Integer values"
    end
  end

  def test_cli_writes_parseable_json
    Dir.mktmpdir("gray-engine-map-corpus") do |root|
      source = File.join(root, "map-1.json")
      output = File.join(root, "report.json")
      File.write(source, JSON.generate(fixture_rooms))
      stdout, stderr, status = Open3.capture3(
        RbConfig.ruby, File.expand_path("map_corpus.rb", __dir__),
        "--output", output, source
      )
      assert status.success?, "stdout=#{stdout}\nstderr=#{stderr}"
      assert_equal 3, JSON.parse(File.read(output)).dig("rooms", "count")
    end
  end
end
