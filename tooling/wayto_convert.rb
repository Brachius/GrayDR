#!/usr/bin/env ruby
# frozen_string_literal: true

# wayto_convert.rb — decode the community map's embedded-script waytos
# into native GrayDR edge overrides (2026-08-14, part of the
# resolve-all-movement campaign).
#
# The Lich map wires hundreds of passages as tiny Ruby scripts. The
# mechanically simple families are pure movement:
#   - single move:        ;e move('sw'); waitrt?
#   - move sequences:     ;e move 'n'; move 'n'; move 'n'
#   - fput sequences:     ;e fput 'go poplar'; waitrt?; fput 'stand'
#   - fput + waitfor:     ;e fput 'climb step';waitfor 'You reach...'
# All of these become plain (possibly compound "a;b;c") edge actions:
# the engine confirms each step by room observation, and the recovery
# engine (busy-wait resend, stand, retreat...) supplies the pacing the
# scripts did with waitrt/pause. waitfor texts are dropped — arrival is
# room evidence, not prose.
#
# Deliberately NOT converted (reported instead): meeting portals
# (access-gated), bescort/escort transports (wired by hand as crossing
# procedures), password doors, state-conditional scripts, debug echoes.
#
# Output:
#   <project>/data/travel-edge-overrides-auto.json   (all "optional": true)
#   <build-tree>/wayto-conversion-report.txt
# The engine_lab_tool merges auto + hand overrides at map-pack build
# time; hand entries win, stale auto entries are skipped by the builder.

require "json"

project_root = File.expand_path(File.join(__dir__, "..", "..", ".."))
map_path = Dir.glob(File.join(project_root, "Lich reference", "data", "DR",
                              "map-*.json")).max
abort "no community map found" unless map_path
out_path = File.join(project_root, "data", "travel-edge-overrides-auto.json")
report_path = ARGV[0] ||
              File.join(project_root, "Codex", "work",
                        "graydr-engine-lab-build", "dev",
                        "wayto-conversion-report.txt")

ABBREVIATIONS = {
  "n" => "north", "s" => "south", "e" => "east", "w" => "west",
  "ne" => "northeast", "nw" => "northwest", "se" => "southeast",
  "sw" => "southwest", "u" => "up", "d" => "down", "o" => "out"
}.freeze

def expand(command)
  command = command.strip
  ABBREVIATIONS.fetch(command.downcase, command)
end

# Returns the ordered command list when the body is pure movement,
# nil when it is anything else.
def decode_commands(body)
  commands = []
  rest = body.dup
  until rest.strip.empty?
    rest = rest.strip.sub(/\A;+\s*/, "")
    break if rest.empty?
    case rest
    when /\Amove\s*\(?\s*['"]([^'"]+)['"]\s*\)?/
      commands << expand(Regexp.last_match(1))
      rest = Regexp.last_match.post_match
    when /\Afput\s*\(?\s*['"]([^'"]+)['"]\s*\)?/
      commands << expand(Regexp.last_match(1))
      rest = Regexp.last_match.post_match
    when /\Amultifput\s*\(([^)]*)\)/
      arguments = Regexp.last_match(1)
      rest = Regexp.last_match.post_match
      decoded = []
      until arguments.strip.empty?
        argument = /\A\s*(['"])([^'"]+)\1\s*(?:,|\z)/.match(arguments)
        return nil unless argument

        decoded << expand(argument[2])
        arguments = argument.post_match
      end
      return nil if decoded.empty?

      commands.concat(decoded)
    when /\Awaitrt\??/, /\Apause(\s+[\d.]+)?/,
         /\Awaitfor\s*\(?\s*['"][^'"]*['"]\s*\)?/
      rest = Regexp.last_match.post_match
    else
      return nil
    end
  end
  commands.empty? ? nil : commands
end

# Skill/guild gates live in the map's TIMETO field as tiny Ruby
# conditions, e.g.
#   ;e unless DRSkill.getmodrank('Athletics') >= 255 then nil else 0.2 end
#   ;e (DRStats.guild == 'Thief' && DRSkill.getmodrank('Athletics') >= 25) ? 0.2 : nil
# Until 2026-09-10 the converter never read them, so every gated climb
# came across open to everyone and the few hand-entered thresholds were
# guesses (the Shard walls carried 100; Lich says 255 — Matza, 203
# Athletics, was routed up the wall and refused twice). Returns
# [conditions, cost_seconds] or nil when the text holds anything the
# engine cannot express (bescort transports, UserVars, portals...).
def decode_conditions(timeto)
  return nil unless timeto.is_a?(String)
  text = timeto.sub(/\A;e\s*/, "")
  return nil if text =~ /bescort|start_script|UserVars|premium|Room\.current|GameObj/
  conditions = []
  text.scan(/DRSkill\.getmodrank\(\s*['"]([^'"]+)['"]\s*\)\s*(>=|>)\s*(\d+)/) do |skill, op, value|
    threshold = value.to_i + (op == ">" ? 1 : 0)
    conditions << { "kind" => "at_least",
                    "key" => skill.downcase.tr(" ", "_"),
                    "value" => threshold.to_s }
  end
  text.scan(/DRStats\.guild\s*==\s*['"]([^'"]+)['"]/) do |guild|
    conditions << { "kind" => "equals", "key" => "guild", "value" => guild.first }
  end
  return nil if conditions.empty?
  # Anything left after the recognised clauses besides the wrapper
  # (unless/then/else, ternary, numbers) is a condition we do not model.
  residue = text.gsub(/DRSkill\.getmodrank\(\s*['"][^'"]+['"]\s*\)\s*(>=|>)\s*\d+/, "")
                .gsub(/DRStats\.guild\s*==\s*['"][^'"]+['"]/, "")
                .gsub(/\b(unless|then|nil|else|end)\b|&&|\?|:|\(|\)|[\d.]+|\s+/, "")
  return nil unless residue.empty?
  cost = text[/(?:else|:)\s*([\d.]+)/, 1]
  [conditions, cost ? cost.to_f : nil]
end

# User decision 2026-09-10: the Segoltha crossings are hand-tuned
# (athletics 1000 on the swims and the shortcut) and stay exactly as
# they are; the converter emits nothing that touches them.
def segoltha?(room)
  ((room || {})["title"] || []).any? { |title| title =~ /Segoltha/i }
end

map = JSON.parse(File.read(map_path))
by_id = {}
map.each { |room| by_id[room["id"]] = room }

edges = []
skipped = Hash.new(0)
skipped_samples = Hash.new { |h, k| h[k] = [] }
no_uid = 0

map.each do |room|
  (room["wayto"] || {}).each do |dest, way|
    next unless way.is_a?(String) && way.start_with?(";e")
    body = way[2..].strip
    reason =
      case body
      when /meeting portal|premiumPortal/ then "meeting-portal"
      when /start_script\s*\(\s*['"]bescort['"]/ then "bescort-transport"
      when /start_script/ then "other-script"
      when /UserVars|unless|Room\.current|GameObj|checkpcs|dothistimeout/
        "conditional-or-stateful"
      end
    if reason
      skipped[reason] += 1
      skipped_samples[reason] << body[0, 110] if skipped_samples[reason].size < 3
      next
    end
    commands = decode_commands(body)
    unless commands
      skipped["undecodable"] += 1
      skipped_samples["undecodable"] << body[0, 110] if skipped_samples["undecodable"].size < 5
      next
    end
    from_uid = (room["uid"] || []).first
    to_uid = ((by_id[dest.to_i] || {})["uid"] || []).first
    unless from_uid && to_uid
      no_uid += 1
      next
    end
    timeto = (room["timeto"] || {})[dest]
    gate = decode_conditions(timeto)
    if gate && (segoltha?(room) || segoltha?(by_id[dest.to_i]))
      skipped["segoltha-hand-tuned"] += 1
      next
    end
    timeto = gate[1] if gate
    # Floor at 1000ms — ABOVE the 400ms burst ceiling. These passages
    # were scripts precisely because they carry roundtime (wading,
    # climbing); bursting into them stalls the walk on "...wait"
    # rebuffs (live-captured by map-issues.jsonl within minutes of the
    # capture system going live, 2026-08-14).
    cost_ms =
      if timeto.is_a?(Numeric) && timeto.positive?
        [(timeto * 1000).round, 1000].max
      else
        [5000, commands.size * 4000].max
      end
    edge = {
      "from" => from_uid,
      "to" => to_uid,
      "action" => commands.join(";"),
      "cost_ms" => cost_ms,
      "optional" => true
    }
    edge["conditions"] = gate[0] if gate
    edges << edge
  end
end

# Plain movements whose TIMETO carries a skill/guild gate ("climb city
# wall" with Athletics >= 255): the base map edge already exists, so this
# override only adds the condition (and Lich's time as the cost).
gated_plain = 0
map.each do |room|
  (room["wayto"] || {}).each do |dest, way|
    next unless way.is_a?(String) && !way.start_with?(";e")
    timeto = (room["timeto"] || {})[dest]
    next unless timeto.is_a?(String)
    gate = decode_conditions(timeto)
    unless gate
      skipped["gated-unmodelled"] += 1
      skipped_samples["gated-unmodelled"] << timeto[0, 110] if skipped_samples["gated-unmodelled"].size < 3
      next
    end
    if segoltha?(room) || segoltha?(by_id[dest.to_i])
      skipped["segoltha-hand-tuned"] += 1
      next
    end
    from_uid = (room["uid"] || []).first
    to_uid = ((by_id[dest.to_i] || {})["uid"] || []).first
    unless from_uid && to_uid
      no_uid += 1
      next
    end
    cost_ms = gate[1] && gate[1].positive? ? [(gate[1] * 1000).round, 1000].max : 1000
    edges << {
      "from" => from_uid,
      "to" => to_uid,
      "action" => expand(way),
      "cost_ms" => cost_ms,
      "conditions" => gate[0],
      "optional" => true
    }
    gated_plain += 1
  end
end

# Deterministic output, deduplicated on (from,to) keeping the first.
seen = {}
edges = edges.reject { |edge| key = [edge["from"], edge["to"]]; seen.key?(key).tap { seen[key] = true } }
edges.sort_by! { |edge| [edge["from"], edge["to"]] }

File.write(out_path, JSON.pretty_generate(
  "_readme" => [
    "MACHINE-GENERATED by wayto_convert.rb - do not hand-edit; put",
    "hand fixes in travel-edge-overrides.json (it wins on conflicts).",
    "Every entry is optional: stale ones are skipped at build, never fatal."
  ],
  "edges" => edges
))

report = []
report << "wayto conversion: #{edges.size} edges generated -> #{out_path}"
report << "skill/guild-gated plain movements carried over: #{gated_plain}"
report << "rooms without uids (unaddressable): #{no_uid}"
report << "skipped families:"
skipped.sort_by { |_k, v| -v }.each do |kind, count|
  report << format("  %5d  %s", count, kind)
  skipped_samples[kind].each { |sample| report << "         e.g. #{sample}" }
end
File.write(report_path, report.join("\n") + "\n")
puts report.join("\n")
