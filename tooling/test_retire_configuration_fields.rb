# frozen_string_literal: true

require "fileutils"
require "minitest/autorun"
require "open3"
require "rbconfig"
require "tmpdir"
require "yaml"

class RetireConfigurationFieldsTest < Minitest::Test
  def test_migrates_once_and_preserves_inherited_cast_semantics
    Dir.mktmpdir("graydr-retirement-test-") do |root|
      profile = File.join(root, "engine.yaml")
      backup_root = File.join(root, "backups")
      File.write(profile, {
        "schema_version" => 1,
        "global" => {
          "runestone_storage" => "backpack",
          "cast_only_to_train" => true,
          "offensive_spells" => [{ "name" => "Global Bolt" }],
          "activities" => { "pick_pick_quick_threshold" => 2 },
          "workorders" => { "diff" => { "shaping" => "hard" } },
          "training_abilities" => { "Hunt" => "80" },
        },
        "characters" => {
          "Inherited" => {},
          "Disabled" => { "cast_only_to_train" => false },
          "Own" => {
            "cast_only_to_train" => true,
            "offensive_spells" => [{ "name" => "Own Bolt" }],
            "training_abilities" => { "Charged Maneuver" => "60" },
          },
        },
      }.to_yaml)

      check_stdout, check_stderr, check_status = run_migration(
        profile, backup_root
      )
      assert_equal 2, check_status.exitstatus, check_stderr
      assert_includes check_stdout, "migration|pending="

      apply_stdout, apply_stderr, apply_status = run_migration(
        profile, backup_root, "--apply"
      )
      assert apply_status.success?, apply_stderr
      assert_includes apply_stdout, "migration|applied="

      clean_stdout, clean_stderr, clean_status = run_migration(
        profile, backup_root
      )
      assert clean_status.success?, clean_stderr
      assert_includes clean_stdout, "migration|clean|"

      document = YAML.load_file(profile, aliases: true)
      global = document.fetch("global")
      refute global.key?("runestone_storage")
      refute global.key?("cast_only_to_train")
      assert_equal "backpack", global.dig("magic", "runestone_storage")
      assert_equal "challenging", global.dig("workorders", "diff", "default")
      assert_equal "hard", global.dig("workorders", "diff", "shaping")
      assert_equal [{ "name" => "Hunt", "cooldown" => 80 }],
                   global.fetch("training_abilities")
      assert_equal true,
                   global.dig("offensive_spells", 0, "cast_only_to_train")
      refute global.fetch("activities", {})
                   .key?("pick_pick_quick_threshold")

      disabled = document.dig("characters", "Disabled")
      refute disabled.key?("cast_only_to_train")
      assert_equal "Global Bolt", disabled.dig("offensive_spells", 0, "name")
      refute disabled.dig("offensive_spells", 0)
                      .key?("cast_only_to_train")

      own = document.dig("characters", "Own")
      assert_equal true,
                   own.dig("offensive_spells", 0, "cast_only_to_train")
      assert_equal 60, own.dig("training_abilities", 0, "cooldown")
      assert_equal 1, Dir.glob(File.join(backup_root, "*.yaml")).size
    end
  end

  private

  def run_migration(profile, backup_root, *extra)
    Open3.capture3(
      RbConfig.ruby,
      File.join(__dir__, "retire_configuration_fields.rb"),
      "--profile", profile,
      "--source", File.expand_path("../graydr-engine-lab-source", __dir__),
      "--backup-root", backup_root,
      *extra,
    )
  end
end
