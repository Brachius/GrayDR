# frozen_string_literal: true

require 'minitest/autorun'
require_relative 'command_transcript_diff'

class CommandTranscriptDiffTest < Minitest::Test
  LICH_LOG = <<~LOG
    12:00:01.100|sew|get my pins from my backpack
    12:00:02.200|sew|count my pins
    12:00:03.300|client|look
    12:00:04.400|sew|put my pins in my backpack
    12:00:05.500|buffs|prepare 5
  LOG

  GRAYDR_LOG = <<~LOG
    [2026-08-18T12:00:01.000] OUTBOUND 29 bytes; command=1; source=2; purpose=script; owner=sew:7
    get my pins from my backpack
    [2026-08-18T12:00:01.500] OUTBOUND 10 bytes; command=2; source=2; purpose=script; owner=sew:7
    exp all 0
    [2026-08-18T12:00:02.000] OUTBOUND 14 bytes; command=3; source=2; purpose=script; owner=sew:7
    count my pins
    [2026-08-18T12:00:03.000] OUTBOUND 33 bytes; command=4; source=1; purpose=login; owner=; authentication-secret=true
    [REDACTED AUTHENTICATION PAYLOAD]
    [2026-08-18T12:00:04.000] OUTBOUND 27 bytes; command=5; source=2; purpose=script; owner=sew:7
    put my pins in my backpack
  LOG

  def test_finds_extra_and_missing_commands
    lich = CommandTranscriptDiff.parse_lich(LICH_LOG.lines, ['sew'])
    graydr = CommandTranscriptDiff.parse_graydr(GRAYDR_LOG.lines, ['sew'])
    assert_equal 3, lich.length # client + buffs filtered out
    assert_equal 4, graydr.length # redacted auth filtered out

    entries = CommandTranscriptDiff.diff(lich, graydr)
    extra = entries.select { |kind, _| kind == :graydr_only }.map(&:last)
    missing = entries.select { |kind, _| kind == :lich_only }.map(&:last)
    assert_equal ['exp all 0'], extra
    assert_empty missing

    report = CommandTranscriptDiff.report(entries)
    assert_includes report.last, 'DIFFERENCES FOUND'
  end

  def test_matching_streams_pass
    lich = CommandTranscriptDiff.parse_lich(
      "12:00:01.000|sew|cut my cloth with my scissors\n".lines, ['sew'])
    graydr = CommandTranscriptDiff.parse_graydr(<<~LOG.lines, ['sew'])
      [t] OUTBOUND 30 bytes; command=1; source=2; purpose=script; owner=sew:1
      cut my cloth with my scissors
    LOG
    report = CommandTranscriptDiff.report(
      CommandTranscriptDiff.diff(lich, graydr))
    assert_includes report.last, 'streams match'
  end

  def test_strips_dr_client_prefix
    lich = CommandTranscriptDiff.parse_lich(
      "12:00:01.000|sew|<c>look\n".lines, ['sew'])
    assert_equal 'look', lich.first[:command]
  end
end
