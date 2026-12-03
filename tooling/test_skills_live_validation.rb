require "base64"
require "json"
require "minitest/autorun"
require "tmpdir"

require_relative "skills_live_validation"

class SkillsCaptureAnalyzerTest < Minitest::Test
  def test_extracts_split_full_and_brief_protocol_without_retaining_skill_names
    Dir.mktmpdir do |directory|
      path = File.join(directory, "Luxur.private.jsonl")
      write_capture(path, [
        event("inbound", "<clearStream id='experience'/><component id='exp Climb"),
        event("inbound", "ing' future='DO-NOT-RETAIN'>Climbing: 222 53% cogitating</component>"),
        event("outbound", "<c>exp all 0\r\n", command_id: 7),
        event("inbound", "Athletics: 542 37% analyzing\r\n" \
                         "Light Crossbow: 394 62% clear\r\n" \
                         "<component id=\"exp Light Crossbow\"><d cmd='skill light crossbow'>LX</d>: 394 62% [14/34]</component><prompt>&gt;</prompt>")
      ])

      result = SkillsLiveValidation::CaptureAnalyzer.new.analyze(
        path, character: "Luxur"
      )

      assert_equal 1, result.fetch("experience_clear_count")
      assert_equal 2, result.fetch("experience_component_count")
      assert_equal 1, result.fetch("full_component_count")
      assert_equal 1, result.fetch("brief_component_count")
      assert_equal 1, result.fetch("prompt_count")
      assert_equal ["d"], result.fetch("child_tags")
      assert_equal({ "d" => ["cmd"] }, result.fetch("child_attribute_names"))
      assert_includes result.fetch("mindstate_names"), "cogitating"
      assert_equal({ "named_full" => 1, "numeric_brief" => 1 },
                   result.fetch("value_formats"))
      assert_equal 1,
                   result.fetch("normalized_value_shapes").fetch("W: N N% [N/N]")
      assert result.fetch("exp_command_seen")
      assert_equal 2,
                   result.dig("post_command", "named_skill_value_count")
      assert_equal 0,
                   result.dig("post_command", "numeric_skill_value_count")
      serialized = JSON.generate(result)
      refute_includes serialized, "Climbing"
      refute_includes serialized, "Light Crossbow"
      refute_includes serialized, "light crossbow"
      refute_includes serialized, "DO-NOT-RETAIN"
      assert_includes serialized, "SKILL"
      assert_includes serialized, "[MINDSTATE/34]"
    end
  end


  def test_classifies_numeric_brief_without_legacy_d_child_and_normalizes_nbsp
    Dir.mktmpdir do |directory|
      path = File.join(directory, "Matza.private.jsonl")
      write_capture(path, [
        event("inbound", "<component id='exp Scholarship'>Scholarship:&nbsp;14&nbsp;7%&nbsp;[3/34]</component>")
      ])

      result = SkillsLiveValidation::CaptureAnalyzer.new.analyze(
        path, character: "Matza"
      )

      assert_equal({ "numeric_brief" => 1 }, result.fetch("value_formats"))
      assert_equal({ "W: N N% [N/N]" => 1 },
                   result.fetch("normalized_value_shapes"))
      refute_includes JSON.generate(result), "Scholarship"
    end
  end

  def test_rejects_authentication_secret_or_oversized_capture
    Dir.mktmpdir do |directory|
      secret = File.join(directory, "secret.jsonl")
      write_capture(secret, [
        event("outbound", "SESSION-SECRET", contains_authentication_secret: true)
      ])
      error = assert_raises(SkillsLiveValidation::ValidationError) do
        SkillsLiveValidation::CaptureAnalyzer.new.analyze(secret, character: "Luxur")
      end
      assert_includes error.message, "authentication-secret"

      large = File.join(directory, "large.jsonl")
      write_capture(large, [event("inbound", "x" * 64)])
      error = assert_raises(SkillsLiveValidation::ValidationError) do
        SkillsLiveValidation::CaptureAnalyzer.new(max_bytes: 32).analyze(
          large, character: "Luxur"
        )
      end
      assert_includes error.message, "capture byte limit"
    end
  end

  private

  def write_capture(path, events)
    header = {
      "format" => "graydr-transport-capture-v1",
      "provenance" => "unverified-recorded",
      "sanitized" => false,
      "description" => "private live skills capture",
      "source_kind" => "transport-ledger"
    }
    File.open(path, "wb") do |file|
      file.puts(JSON.generate(header))
      events.each { |entry| file.puts(JSON.generate(entry)) }
    end
  end

  def event(direction, payload, extra = {})
    {
      "offset_ms" => 0,
      "direction" => direction,
      "payload_base64" => Base64.strict_encode64(payload)
    }.merge(extra)
  end
end

class SkillsStateValidatorTest < Minitest::Test
  def test_accepts_complete_bounded_typed_state_and_returns_only_aggregate_evidence
    state = {
      "prompt_visible" => true,
      "structured_state" => {
        "skills" => {
          "schema_version" => 1,
          "source_sequence" => 88,
          "provenance" => "legacy-recorded-reference",
          "complete" => true,
          "skills" => [
            skill("Athletics", 542, 37, 18, "analyzing"),
            skill("Appraisal", 559, 26, 16, "intrigued")
          ]
        }
      }
    }

    result = SkillsLiveValidation::StateValidator.validate(
      state, character: "Luxur"
    )

    assert_equal 2, result.fetch("skill_count")
    assert_equal true, result.fetch("complete")
    assert_equal 88, result.fetch("source_sequence")
    serialized = JSON.generate(result)
    refute_includes serialized, "Athletics"
    refute_includes serialized, "Appraisal"
  end

  def test_rejects_incomplete_duplicate_or_out_of_range_records
    base = {
      "prompt_visible" => true,
      "structured_state" => {
        "skills" => {
          "complete" => false,
          "source_sequence" => 1,
          "skills" => [skill("Athletics", 1, 2, 3, "learning")]
        }
      }
    }
    error = assert_raises(SkillsLiveValidation::ValidationError) do
      SkillsLiveValidation::StateValidator.validate(base, character: "Luxur")
    end
    assert_includes error.message, "incomplete"

    base["structured_state"]["skills"]["complete"] = true
    base["structured_state"]["skills"]["skills"] <<
      skill("athletics", 100_001, 101, 35, "invalid")
    error = assert_raises(SkillsLiveValidation::ValidationError) do
      SkillsLiveValidation::StateValidator.validate(base, character: "Luxur")
    end
    assert_match(/duplicate|rank|percent|mindstate/, error.message)
  end

  def test_state_evidence_retains_a_bounded_failure_instead_of_aborting_diagnostics
    result = SkillsLiveValidation.state_evidence(
      {
        "prompt_visible" => true,
        "structured_state" => {
          "skills" => { "complete" => true, "skills" => [] }
        }
      },
      character: "Luxur"
    )

    assert_equal false, result.fetch("ok")
    assert_includes result.fetch("error"), "outside 1..256"
    assert_equal %w[error ok], result.keys.sort
  end

  private

  def skill(name, rank, percent, mindstate, mindstate_name)
    {
      "name" => name,
      "rank" => rank,
      "percent" => percent,
      "mindstate" => mindstate,
      "mindstate_name" => mindstate_name
    }
  end
end

class SkillsLiveCommandTest < Minitest::Test
  def test_host_command_enables_only_post_handshake_private_capture
    command = SkillsLiveValidation.host_command(
      stage: "C:/stage", log_path: "C:/stage/host.log",
      capture_directory: "C:/stage/private", port: 17_911,
      characters: %w[Luxur croflux]
    )

    assert_equal "C:/stage/EngineHost.exe", command.first.tr("\\", "/")
    assert_includes command, "--private-capture-after-handshake"
    assert_includes command, "--acknowledge-private-capture"
    assert_includes command, "C:/stage/private"
    assert_equal 2, command.count("--character")
  end

  def test_probe_source_checks_snapshot_and_case_insensitive_get_without_logging_names
    source = SkillsLiveValidation.lua_probe_source

    assert_includes source, "dr.skills.snapshot()"
    assert_includes source, "dr.skills.get(string.upper(first.name))"
    assert_includes source, "LIVE|skills|ok"
    refute_match(/Athletics|Appraisal|Climbing/, source)
  end

  def test_options_require_separate_live_and_private_capture_acknowledgements
    arguments = %w[
      --package C:/package --profile C:/profile/client.ini
      --character Luxur --character croflux
    ]
    options = SkillsLiveValidation.parse_options(arguments.dup)
    assert_equal false, options[:ack_live]
    assert_equal false, options[:ack_private_capture]

    error = assert_raises(SkillsLiveValidation::ValidationError) do
      SkillsLiveValidation::Runner.new(options)
    end
    assert_includes error.message, "--ack-live"

    options[:ack_live] = true
    error = assert_raises(SkillsLiveValidation::ValidationError) do
      SkillsLiveValidation::Runner.new(options)
    end
    assert_includes error.message, "--ack-private-capture"
  end
end
