#!/usr/bin/env ruby

require "fileutils"
require "json"
require "minitest/autorun"
require "open3"
require "tmpdir"

require_relative "configuration_corpus"

class ConfigurationCorpusTest < Minitest::Test
  def with_roots
    Dir.mktmpdir("gray-engine-configuration-corpus") do |root|
      profiles = File.join(root, "profiles")
      data = File.join(root, "data")
      FileUtils.mkdir_p([profiles, File.join(data, "custom")])
      yield profiles, data
    end
  end

  def write(path, content)
    File.write(path, content)
  end

  def test_reports_shape_alias_and_include_metrics_without_values
    with_roots do |profiles, data|
      write(File.join(profiles, "base.yaml"), <<~YAML)
        union_keys:
          - training
        defaults: &defaults
          room: 1
          enabled: true
        copied:
          <<: *defaults
      YAML
      write(File.join(profiles, "base-empty.yaml"), "empty_values: {}\n")
      write(File.join(profiles, "include-shared.yaml"), <<~YAML)
        include:
          - nested
        training:
          - athletics
      YAML
      write(File.join(profiles, "include-nested.yaml"), "safe_room: 42\n")
      write(File.join(profiles, "Alice-setup.yaml"), <<~YAML)
        include:
          - shared
        hometown: Crossing
      YAML
      write(File.join(data, "base-town.yaml"), <<~YAML)
        towns:
          Crossing:
            id: 1
      YAML

      report = GrayEngine::ConfigurationCorpus.new(profiles, data).run

      assert_equal "ok", report.fetch("status")
      assert_equal 5, report.dig("profiles", "file_count")
      assert_equal 1, report.dig("data", "file_count")
      assert_operator report.dig("profiles", "total_bytes"), :>, 0
      assert_operator report.dig("profiles", "maximum_depth"), :>=, 3
      assert_operator report.dig("profiles", "maximum_nodes"), :>=, 10
      assert_equal 1, report.dig("profiles", "anchors")
      assert_equal 1, report.dig("profiles", "aliases")
      assert_equal 1, report.dig("profiles", "merge_keys")
      assert_equal 2, report.dig("include_graph", "maximum_depth")
      assert_equal 2, report.dig("include_graph", "edge_count")
      assert_empty report.dig("issues", "parse_failures")
      assert_empty report.dig("issues", "duplicate_keys")
      assert_empty report.dig("issues", "missing_includes")
      assert_empty report.dig("issues", "include_cycles")
      refute_includes JSON.generate(report), "Crossing"
      refute_includes JSON.generate(report), "athletics"
    end
  end

  def test_invalid_findings_are_explicit_and_bounded
    with_roots do |profiles, data|
      write(File.join(profiles, "base.yaml"), "duplicate: one\nduplicate: two\n")
      write(File.join(profiles, "base-empty.yaml"), "empty_values: {}\n")
      write(File.join(profiles, "Alice-setup.yaml"), <<~YAML)
        include:
          - missing
          - cycle-a
      YAML
      write(File.join(profiles, "include-cycle-a.yaml"), <<~YAML)
        include:
          - cycle-b
      YAML
      write(File.join(profiles, "include-cycle-b.yaml"), <<~YAML)
        include:
          - cycle-a
      YAML
      write(File.join(profiles, "bad.yaml"), "broken: [\n")
      write(File.join(data, "base-town.yaml"), "? [complex, key]\n: value\n")

      report = GrayEngine::ConfigurationCorpus.new(profiles, data).run

      assert_equal "invalid", report.fetch("status")
      assert_equal 1, report.dig("issues", "parse_failures").length
      assert_equal 1, report.dig("issues", "duplicate_keys").length
      assert_equal 1, report.dig("issues", "missing_includes").length
      assert_equal 1, report.dig("issues", "include_cycles").length
      assert_equal 1, report.dig("issues", "non_scalar_keys").length
      assert_operator JSON.generate(report).bytesize, :<, 100_000
    end
  end

  def test_cli_writes_json_and_fails_closed_for_invalid_corpus
    with_roots do |profiles, data|
      write(File.join(profiles, "base.yaml"), "one: 1\n")
      write(File.join(profiles, "base-empty.yaml"), "empty_values: {}\n")
      write(File.join(profiles, "Alice-setup.yaml"), "hometown: Crossing\n")
      write(File.join(data, "base-town.yaml"), "towns: {}\n")
      output = File.join(File.dirname(profiles), "report.json")

      stdout, stderr, status = Open3.capture3(
        RbConfig.ruby, File.expand_path("configuration_corpus.rb", __dir__),
        "--output", output, "--profiles", profiles, "--data", data
      )
      assert status.success?, "stdout=#{stdout}\nstderr=#{stderr}"
      assert_equal "ok", JSON.parse(File.read(output)).fetch("status")

      write(File.join(profiles, "broken.yaml"), "broken: [\n")
      _stdout, _stderr, invalid_status = Open3.capture3(
        RbConfig.ruby, File.expand_path("configuration_corpus.rb", __dir__),
        "--output", output, "--profiles", profiles, "--data", data
      )
      refute invalid_status.success?
      assert_equal "invalid", JSON.parse(File.read(output)).fetch("status")
    end
  end

  def test_issue_caps_report_exact_truncation_instead_of_hiding_findings
    with_roots do |profiles, data|
      duplicates = Array.new(150) { |index| "duplicate: #{index}" }.join("\n") + "\n"
      write(File.join(profiles, "base.yaml"), duplicates)
      write(File.join(data, "base-town.yaml"), "towns: {}\n")

      report = GrayEngine::ConfigurationCorpus.new(profiles, data).run

      assert_equal 149, report.dig("issue_totals", "duplicate_keys")
      assert_equal 100, report.dig("issues", "duplicate_keys").length
      assert_equal 49, report.dig("issues_truncated", "duplicate_keys")
      assert_operator JSON.generate(report).bytesize, :<, 100_000
    end
  end
end
