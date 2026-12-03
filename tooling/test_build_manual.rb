#!/usr/bin/env ruby
# frozen_string_literal: true

require "minitest/autorun"
require "tmpdir"

require_relative "build_manual"

# The manual is generated from the real source tree, so these tests read it.
# They guard the two places a silent miss is possible: the C++ parser for the
# built-in Studio fields, and the script collector.
class BuildManualTest < Minitest::Test
  def setup
    @out = Dir.mktmpdir("graydr-manual")
    builder = ManualBuilder.new(out: @out, push: false)
    @fields = builder.built_in_fields + builder.manifest_fields
    @scripts = builder.collect_scripts
    builder.run
  end

  def teardown
    FileUtils.rm_rf(@out)
  end

  def test_built_in_fields_land_on_their_studio_pages
    expected = {
      "character.trash_bin_room" => "Character",
      "safe_room" => "Character",
      "commands.promoted" => "Commands",
      "logging.debug_enabled" => "Logging",
      "memory_diagnostics.deep_trace_enabled" => "Memory diagnostics",
      "activities.burgle_item_whitelist" => "Burgle",
      "activities.pick_lockpick_container" => "Locksmithing",
      "activities.pick_box_pouch_adjective" => "Gem Pouches",
      "activities.keep_platinum" => "Loot",
      "activities.sell_bundle" => "Skinning",
      "activities.athletics_route" => "Athletics",
      "activities.performance_goal" => "Performance",
      "activities.f2p_banker_name" => "F2P Banking"
    }
    expected.each do |id, section|
      field = @fields.find { |f| f.id == id }
      refute_nil field, "#{id} was not read from userconfigurationschema.cpp"
      assert_equal section, field.section_label, id
    end
  end

  def test_built_in_defaults_and_help_are_read
    grace = @fields.find { |f| f.id == "connection.reconnect_grace_seconds" }
    assert_equal "45", grace.default.to_s
    assert_equal 3600, grace.maximum
    assert_includes grace.help, "Seconds to wait before the first reconnect attempt"
    tier = @fields.find { |f| f.id == "character.subscription_tier" }
    assert_equal %w[F2P Standard Premium], tier.choices.map { |c| c["label"] }
    assert_equal "standard", tier.default
  end

  def test_every_script_file_has_a_page_and_aliases_fold_in
    barb = @scripts.find { |s| s.id == "barb-magic" }
    assert_includes barb.aliases, "Barb_Magic"
    refute @scripts.any? { |s| s.id == "Barb_Magic" }
    assert File.exist?(File.join(@out, "scripts", "go2.md"))
    assert File.exist?(File.join(@out, "scripts", "workorders.md"))
    page = File.read(File.join(@out, "scripts", "workorders.md"), encoding: "UTF-8")
    assert_includes page, "Accepted recipes per discipline"
    assert_includes page, "`armorsmithing`"
  end

  def test_chapters_and_indexes_are_written
    %w[README.md getting-started.md client.md commands.md studio.md data-editor.md account-board.md].each do |name|
      assert File.exist?(File.join(@out, name)), name
    end
    assert File.exist?(File.join(@out, "studio", "README.md"))
    assert File.exist?(File.join(@out, "scripts", "README.md"))
    character = File.read(File.join(@out, "studio", "character.md"), encoding: "UTF-8")
    assert_includes character, "**Trash bin room**"
  end
end
