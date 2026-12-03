# explore_report.rb — the world expedition's findings as a plain report
# for Brachius (one sentence per finding, in game words).
#
#   ruby explore_report.rb [--out "C:/.../report.txt"]
#
# Reads C:/LUAScriptEngine/logs/explore/<Name>/findings.jsonl for every
# character, drops repeats, and writes the report (default: the Proposed
# changes and fixes folder).

require 'json'
require 'time'

out = 'C:/LUAScriptEngine/Proposed changes and fixes/World expedition findings 2026-10-12.txt'
if (i = ARGV.index('--out'))
  out = ARGV[i + 1]
end

root = 'C:/LUAScriptEngine/logs/explore'
findings = []
Dir.glob(File.join(root, '*', 'findings.jsonl')).sort.each do |path|
  character = File.basename(File.dirname(path))
  File.foreach(path) do |line|
    data = JSON.parse(line) rescue next
    data['character'] = character
    findings << data
  end
end

# One line per distinct finding (the time and the finder do not count).
seen = {}
findings.each do |f|
  key = f.reject { |k, _| %w[at character].include?(k) }.to_a.sort.to_s
  seen[key] ||= f
end
findings = seen.values.reject { |f| f['kind'] == 'move_roundtime' && f['seconds'].to_i < 2 }   # 1 s is clock noise

def room(id, title = nil)
  title.to_s.empty? ? "room #{id}" : "#{title} (#{id})"
end

def sentence(f)
  case f['kind']
  when 'missing_exit'
    where = f['known_room'] ? '' : ' (a room the map does not have at all)'
    "From #{room(f['from'])}, typing \"#{f['via']}\" leads to #{room(f['to'], f['to_title'])}#{where}; the map has no such link."
  when 'area_budget'
    "#{f['area']}: #{f['moves']} moves there brought no new room and no finding (last at #{room(f['room'])}); the area was left alone for the rest of that run."
  when 'maze'
    "#{f['area']} shifts its ways: \"#{f['command']}\" from #{room(f['from'])} brought #{room(f['got'])} after bringing #{room(f['before'])} earlier; the area was left alone for the rest of that run."
  when 'title_mismatch'
    "#{room(f['room'], f['title'])} is called \"#{f['pack_title']}\" on the map; the game calls it \"#{f['title']}\" (obvious paths #{f['exits']}): one of the map's numbers is wrong."
  when 'new_room'
    exits = f['exits'].to_s.empty? ? 'no obvious paths' : "obvious paths #{f['exits']}"
    "#{room(f['room'], f['title'])} is not on the map (#{exits})."
  when 'uid_learned'
    via = f['via'] ? ", reached from #{room(f['from'])} by \"#{f['via']}\"" : ''
    "The map had a made-up room for #{f['title']}; it is really room #{f['room']}#{via}."
  when 'number_suspect'
    "#{room(f['room'], f['title'])} is not on the map, but the map's room #{f['map_room']} has the same name; the map's number may be wrong."
  when 'mismatch'
    "From #{room(f['from'])}, \"#{f['command']}\" is supposed to reach #{room(f['expected'], f['expected_title'])} but reached #{room(f['got'], f['got_title'])}."
  when 'move_refused'
    why = f['answer'].to_s.empty? ? '' : " The game said: #{f['answer']}"
    need = f['needs'] ? " (needs #{f['needs']})" : ''
    "From #{room(f['from'])}, the map says \"#{f['command']}\" leads to #{room(f['expected'])}; the game refused it#{need}.#{why}"
  when 'closed_now'
    "From #{room(f['from'])}, \"#{f['via']}\" was closed at that hour: #{f['answer']}"
  when 'way_costs'
    "From #{room(f['from'])}, \"#{f['via']}\" costs coin at the gate (never taken again): #{f['answer']}"
  when 'way_needs'
    "From #{room(f['from'])}, \"#{f['via']}\" needs #{f['needs']}: #{f['answer']}"
  when 'dark_room'
    "#{room(f['room'], f['title'])} is dark (needs a light); reached from #{room(f['from'])} by \"#{f['via']}\"."
  when 'dark_unlit'
    "Going \"#{f['via']}\" from #{room(f['from'])} leads into darkness; no light was at hand, so that room is still unknown#{f['expected'] ? " (the map says it is #{f['expected']})" : ''}."
  when 'move_roundtime'
    tries = f['rolls'].to_i > 1 ? " and took #{f['rolls']} tries (a skill roll)" : ''
    "From #{room(f['from'])}, \"#{f['command']}\" to #{room(f['to'])} carries a roundtime of #{f['seconds']} seconds#{tries} (the planner must not burst through it)."
  when 'crossing_skipped'
    "The crossing from #{room(f['from'])} to #{room(f['to'], f['to_title'])} could not be made by the planner."
  when 'danger'
    "#{f['character']} took damage in #{room(f['room'], f['title'])} (health #{f['health']}%) and stopped."
  else
    f.to_json
  end
end

order = %w[missing_exit new_room number_suspect title_mismatch uid_learned mismatch maze area_budget move_refused way_needs way_costs closed_now dark_room dark_unlit move_roundtime crossing_skipped danger]
headings = {
  'missing_exit' => 'Ways the map lacks (the game lists them, the map does not)',
  'new_room' => 'Rooms the map does not have',
  'title_mismatch' => 'Rooms the map names differently from the game',
  'maze' => 'Areas whose ways shift (mazes)',
  'area_budget' => 'Areas left alone after sixty fruitless moves',
  'number_suspect' => 'Room numbers that may be wrong',
  'uid_learned' => 'Made-up map rooms that turned out to be real rooms',
  'mismatch' => 'Links that lead somewhere else than the map says',
  'move_refused' => 'Links the game refused',
  'way_needs' => 'Ways that need a guild, citizenship or a premium account',
  'closed_now' => 'Ways closed at that hour (shops, night gates)',
  'dark_room' => 'Dark rooms (need a light)',
  'dark_unlit' => 'Dark ways not yet seen into',
  'move_roundtime' => 'Moves that carry a roundtime (no bursting)',
  'crossing_skipped' => 'Crossings the planner could not make',
  'danger' => 'Damage taken'
}

visited = File.exist?(File.join(root, 'shared-visited.txt')) ? File.readlines(File.join(root, 'shared-visited.txt')).map(&:strip).reject(&:empty?).uniq.size : 0
marks_path = 'C:/LUAScriptEngine/Codex/Work/graydr-engine-lab-package/logs/map-room-marks.json'
marks = File.exist?(marks_path) ? (JSON.parse(File.read(marks_path)) rescue {}) : {}

lines = []
lines << "World expedition findings (Brachius and Braxa), #{Time.now.strftime('%Y-%m-%d %H:%M')}"
lines << ''
lines << "Rooms walked so far: #{visited}. Distinct findings: #{findings.size}."
lines << "Water rooms learned from the game's wade/swim lines: #{(marks['water'] || []).size}; dark rooms learned: #{(marks['dark'] || []).size}."
lines << ''
order.each do |kind|
  group = findings.select { |f| f['kind'] == kind }
  next if group.empty?
  lines << "#{headings[kind]} (#{group.size})"
  group.sort_by { |f| [f['from'] || f['room'] || 0, f['via'].to_s, f['command'].to_s] }.each do |f|
    lines << "- #{sentence(f)}"
  end
  lines << ''
end
unknown = findings.reject { |f| order.include?(f['kind']) }
unless unknown.empty?
  lines << "Other (#{unknown.size})"
  unknown.each { |f| lines << "- #{f.to_json}" }
  lines << ''
end
water = (marks['water'] || []).sort
unless water.empty?
  lines << "Water rooms (learned live): #{water.join(', ')}"
  lines << ''
end
File.write(out, lines.join("\n") + "\n")
puts "wrote #{out} (#{findings.size} findings)"
