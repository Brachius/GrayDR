# frozen_string_literal: true

# command_transcript_diff: compare the command stream a Lich script sent
# (captured by commandtap.lic on the Lich machine) against the command
# stream a GrayDR port sent (from the engine's debug session log).
#
# The Lich transcript is the acceptance spec for a port: given the same
# game situation, the port must send the same commands. Every line of
# difference must be explained before a port is considered done
# (porting workflow, 2026-08-18).
#
# Usage:
#   ruby command_transcript_diff.rb --lich commandtap-....log \
#                                   --graydr session-debug....log \
#                                   [--source sew[,buffs,...]] \
#                                   [--owner sew[,...]]
#
#   --source filters Lich lines to those script names (default: every
#     script line, excluding 'client' typed input).
#   --owner filters GrayDR OUTBOUND records to owners containing one of
#     the given names (default: every script-owned command).

require 'optparse'

module CommandTranscriptDiff
  module_function

  # commandtap format: HH:MM:SS.mmm|source|command
  def parse_lich(lines, sources)
    commands = []
    lines.each do |line|
      time, source, command = line.chomp.split('|', 3)
      next if command.nil? || source.nil?
      next if source == 'client' && sources.empty?
      next unless sources.empty? || sources.include?(source)

      command = command.sub(/\A<c>/, '') # DR client command prefix
      commands << { time: time, source: source, command: command }
    end
    commands
  end

  # Engine debug log format:
  #   [ISO] OUTBOUND N bytes; command=..; source=..; purpose=..; owner=OWNER
  #   PAYLOAD
  def parse_graydr(lines, owners)
    commands = []
    pending = nil
    lines.each do |line|
      line = line.chomp
      if (match = line.match(/\A\[(?<time>[^\]]+)\]\s+OUTBOUND\s.*owner=(?<owner>.*)\z/))
        redacted = line.include?('authentication-secret=true')
        pending = redacted ? nil : { time: match[:time], owner: match[:owner].strip }
      elsif pending
        owner = pending[:owner]
        wanted = owners.empty? ? !owner.empty? : owners.any? { |name| owner.include?(name) }
        if wanted
          commands << { time: pending[:time], source: owner,
                        command: line.strip }
        end
        pending = nil
      end
    end
    commands
  end

  def lcs_table(left, right)
    table = Array.new(left.length + 1) { Array.new(right.length + 1, 0) }
    left.each_index do |i|
      right.each_index do |j|
        table[i + 1][j + 1] =
          if left[i] == right[j]
            table[i][j] + 1
          else
            [table[i][j + 1], table[i + 1][j]].max
          end
      end
    end
    table
  end

  # Returns [[:same|:lich_only|:graydr_only, text], ...]
  def diff(lich, graydr)
    left = lich.map { |c| c[:command] }
    right = graydr.map { |c| c[:command] }
    table = lcs_table(left, right)
    result = []
    i = left.length
    j = right.length
    while i.positive? || j.positive?
      if i.positive? && j.positive? && left[i - 1] == right[j - 1]
        result << [:same, left[i - 1]]
        i -= 1
        j -= 1
      elsif j.positive? && (i.zero? || table[i][j - 1] >= table[i - 1][j])
        result << [:graydr_only, right[j - 1]]
        j -= 1
      else
        result << [:lich_only, left[i - 1]]
        i -= 1
      end
    end
    result.reverse
  end

  def report(entries)
    lich_only = entries.count { |kind, _| kind == :lich_only }
    graydr_only = entries.count { |kind, _| kind == :graydr_only }
    same = entries.count { |kind, _| kind == :same }
    lines = []
    entries.each do |kind, text|
      case kind
      when :same then lines << "  #{text}"
      when :lich_only then lines << "- #{text}      << Lich sent this; the port did not"
      when :graydr_only then lines << "+ #{text}      << the port sent this; Lich did not"
      end
    end
    lines << ''
    lines << "matched=#{same} lich_only=#{lich_only} graydr_only=#{graydr_only}"
    lines << (lich_only.zero? && graydr_only.zero? ?
      'VERDICT: command streams match' :
      'VERDICT: DIFFERENCES FOUND - every - and + line must be explained')
    lines
  end
end

if $PROGRAM_NAME == __FILE__
  options = { sources: [], owners: [] }
  OptionParser.new do |parser|
    parser.on('--lich PATH') { |v| options[:lich] = v }
    parser.on('--graydr PATH') { |v| options[:graydr] = v }
    parser.on('--source NAMES') { |v| options[:sources] = v.split(',') }
    parser.on('--owner NAMES') { |v| options[:owners] = v.split(',') }
  end.parse!
  abort 'need --lich and --graydr' unless options[:lich] && options[:graydr]

  lich = CommandTranscriptDiff.parse_lich(
    File.readlines(options[:lich], encoding: 'UTF-8'), options[:sources])
  graydr = CommandTranscriptDiff.parse_graydr(
    File.readlines(options[:graydr], encoding: 'UTF-8'), options[:owners])
  puts "lich commands: #{lich.length}   graydr commands: #{graydr.length}"
  puts CommandTranscriptDiff.report(
    CommandTranscriptDiff.diff(lich, graydr))
end
