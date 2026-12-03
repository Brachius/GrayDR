#!/usr/bin/env ruby
# frozen_string_literal: true

# map_learn_promote.rb — turn live-observed room transitions into map
# data (user design 2026-08-14: the map grows from play; crossings'
# interiors and the community map's blind spots become real rooms with
# real edges after the FIRST walk-through, so stopping mid-passage
# never strands anyone off the map again).
#
# Reads the shared logs/map-learned.jsonl capture and emits
# data/travel-map-supplement.json ({rooms, edges}); the engine_lab_tool
# embeds it in the merged overrides document as "supplement", and the
# pack builder adds rooms only when absent and edges only when NO
# from->to edge exists — lowest priority, never overriding real data.
# Idempotent; run after any walking session (pairs with
# map_issues_promote.rb).

require "json"

project_root = File.expand_path(File.join(__dir__, "..", "..", ".."))
learned_path = File.join(project_root, "Codex", "work",
                         "graydr-engine-lab-package", "logs",
                         "map-learned.jsonl")
out_path = File.join(project_root, "data", "travel-map-supplement.json")

abort "no learned file at #{learned_path}" unless File.file?(learned_path)

rooms = {}
edges = {}
MAZE_TITLES = [/AZaulfung, Swampz/, /AZaulfung, Trackless Swampz/, /AZaulfung, Chickeez/,
               /APokekehekepi/, /APeltaph'staho/, /AEhhrsk Highway/, /AForest of Night, Murky Woods/,
               /AObsidian Spire, (?:Stairwell|Landing|Roof)z/, /AThe Sewers, /,
               /AAbandoned Mine, Stony Labyrinthz/].freeze
if (i = ARGV.index("--skip-title")) && ARGV[i + 1]
  MAZE_TITLES << Regexp.new(ARGV[i + 1], Regexp::IGNORECASE)
end
def maze?(title)
  t = title.to_s.gsub(/A[+|]+z/, '')
  !t.empty? && MAZE_TITLES.any? { |m| t =~ m }
end
# --fresh: rebuild from the captures alone, forgetting what an earlier run
# wrote (a corrected finding changes an edge's action; a kept edge wins).
if File.file?(out_path) && !ARGV.include?("--fresh")
  existing = JSON.parse(File.read(out_path))
  (existing["rooms"] || []).each { |room| rooms[room["key"]] = room }
  (existing["edges"] || []).each { |edge| edges[[edge["from"], edge["to"]]] = edge }
end

added_rooms = 0
added_edges = 0
# Pass 1: every room ever ENTERED by an interior transition is an
# interior room. An interior edge STARTING anywhere else is a passage
# BOARDING point (dock -> ferry cabin, bank -> river) — those entries
# belong to crossing procedures, never to the routable graph: promoting
# one let the planner "walk" onto an undocked ferry (live 2026-08-15).
interior_rooms = {}
File.readlines(learned_path).each do |line|
  entry = JSON.parse(line) rescue next
  interior_rooms[entry["to"]] = true if entry["interior"]
end
# Rooms whose outbound passage is procedure-owned (ferry docks, swim
# banks, gates): learning must never add a parallel plain edge out of
# them — the ferry cabin was learned as a 3s "go ferry" that outbid the
# real 4-minute crossing and boarded ferries that weren't there
# (live 2026-08-15).
procedure_from = {}
benched_pairs = {}
overrides_path = File.join(project_root, "data",
                           "travel-edge-overrides.json")
if File.file?(overrides_path)
  (JSON.parse(File.read(overrides_path))["edges"] || []).each do |entry|
    procedure_from[entry["from"]] = true if entry["procedure"]
    benched_pairs[[entry["from"], entry["to"]]] = true if entry["benched"]
  end
end
(edges.values.select { |edge| edge["conditions"] }).each do |edge|
  interior_rooms[edge["to"]] = true
end

File.readlines(learned_path).each do |line|
  entry = JSON.parse(line) rescue next
  from = entry["from"]
  to = entry["to"]
  command = entry["command"].to_s
  next unless from.is_a?(Numeric) && to.is_a?(Numeric)
  next if from <= 0 || to <= 0 || command.empty?
  title = entry["title"].to_s
  next if maze?(title)
  unless rooms.key?(to)
    rooms[to] = { "key" => to, "title" => title }
    added_rooms += 1
  end
  rooms[to]["title"] = title if rooms[to]["title"].to_s.empty? && !title.empty?
  unless rooms.key?(from)
    rooms[from] = { "key" => from, "title" => "" }
    added_rooms += 1
  end
  # Moves recorded inside the Mistwood lost-path procedure look like
  # plain directions but the game silently eats them outside the
  # procedure (clearing 1400020, live 05:1x retry-loop stall). Never
  # promote them.
  next if [[1400020, 1400022], [1400022, 1400026]].include?([from, to])
  # Never promote a transport boarding: riding one teaches the map a
  # cheap "go barge"-style door that bypasses the honest timetable
  # procedure (Riverhaven pier, live 2026-08-15; ferry cabins before).
  next if command =~ /\b(barge|ferry|gondola|skiff|galley|currach|dirigible|coffin)\b/i
  key = [from, to]
  unless edges.key?(key)
    edge = { "from" => from, "to" => to, "action" => command,
             "cost_ms" => 3000 }
    # Passage interiors (recorded inside a crossing) keep the
    # crossing's capability gate — never public streets.
    if entry["interior"]
      next unless interior_rooms.key?(from) # boarding edges never promote
      edge["cost_ms"] = 8000
      edge["conditions"] = [
        { "kind" => "at_least", "key" => "athletics", "value" => "1000" }
      ]
    end
    edges[key] = edge
    added_edges += 1
  end
end

# Pass 3: hand-walked moves from the ".automap" recorder (Brachius
# 2026-10-10; the world expedition 2026-10-12). The engine's learner
# above records only moves made during travel; a probe or a walk by
# hand is known only here, one row per arrival: {from, to, commands,
# exits, title, dark_steps}. The commands are what was typed between
# the two rooms. A row with ONE move is a step we are sure of; a row
# with several is either refused tries before the one that worked or a
# go2 burst written to its first arrival (122012 -> 122013 carries seven
# wests and two northwests, live 2026-10-12) and the row cannot say
# which: counted, not promoted. An opener before the move (search,
# open, knock...) makes the way a procedure, which this file cannot
# express: counted, not promoted. A move made in the dark is not
# trusted either. The driver's own findings (below) carry the refused
# tries' outcome exactly.
automap_path = File.join(project_root, "Codex", "work",
                         "graydr-engine-lab-package", "logs",
                         "map-automap.jsonl")
compass = %w[north south east west northeast northwest southeast southwest up down out]
automap_rooms = 0
automap_edges = 0
automap_bursts = 0
automap_openers = 0
if File.file?(automap_path)
  File.readlines(automap_path).each do |line|
    entry = JSON.parse(line) rescue next
    from = entry["from"]
    to = entry["to"]
    commands = entry["commands"]
    next unless from.is_a?(Integer) && to.is_a?(Integer) && from > 0 && to > 0 && from != to
    next unless commands.is_a?(Array) && !commands.empty?
    next if entry["dark_steps"].to_i > 0
    commands = commands.map { |c| c.to_s.strip.downcase }.reject(&:empty?)
    next if commands.empty? || commands.any? { |c| c.start_with?(".") || c.size > 40 }
    move = lambda { |c| compass.include?(c) || c =~ /\A(?:go|climb|swim|dive|jump|crawl)\b/ }
    moves = commands.select { |c| move.call(c) }
    next if moves.empty?
    if moves.size > 1
      automap_bursts += 1
      next
    end
    if commands.any? { |c| c =~ /\A(?:search|open|knock|pull|push|turn|unlock|dig|kneel|sit)\b/ }
      automap_openers += 1
      next
    end
    command = moves.first
    next if [[1400020, 1400022], [1400022, 1400026]].include?([from, to])
    next if command =~ /\b(barge|ferry|gondola|skiff|galley|currach|dirigible|coffin)\b/i
    title = entry["title"].to_s
    next if maze?(title)
    unless rooms.key?(to)
      rooms[to] = { "key" => to, "title" => title }
      automap_rooms += 1
    end
    rooms[to]["title"] = title if rooms[to]["title"].to_s.empty? && !title.empty?
    unless rooms.key?(from)
      rooms[from] = { "key" => from, "title" => "" }
      automap_rooms += 1
    end
    key = [from, to]
    next if edges.key?(key)
    edges[key] = { "from" => from, "to" => to, "action" => command, "cost_ms" => 3000 }
    automap_edges += 1
  end
end

# Pass 4: the expedition driver's findings (logs/explore/<Character>/
# findings.jsonl, explore_world.rb 2026-10-12): "missing_exit" is one
# typed move from one room to another that the driver watched succeed
# (the refused tries before it are not in the finding), "new_room" and
# "number_suspect" carry a room's title as the game shows it.
findings_rooms = 0
findings_edges = 0
Dir.glob(File.join(project_root, "logs", "explore", "*", "findings.jsonl")).sort.each do |path|
  File.readlines(path).each do |line|
    entry = JSON.parse(line) rescue next
    case entry["kind"]
    when "missing_exit"
      from = entry["from"]
      to = entry["to"]
      command = entry["via"].to_s.strip.downcase
      next unless from.is_a?(Integer) && to.is_a?(Integer) && from > 0 && to > 0 && from != to
      next if command.empty? || command.size > 40
      next if command =~ /\b(barge|ferry|gondola|skiff|galley|currach|dirigible|coffin)\b/i
      title = entry["to_title"].to_s
      next if maze?(title)
      title = "[#{title}]" unless title.empty? || title.start_with?("[")
      unless rooms.key?(to)
        rooms[to] = { "key" => to, "title" => title }
        findings_rooms += 1
      end
      rooms[to]["title"] = title if rooms[to]["title"].to_s.empty? && !title.empty?
      unless rooms.key?(from)
        rooms[from] = { "key" => from, "title" => "" }
        findings_rooms += 1
      end
      key = [from, to]
      next if edges.key?(key)
      edges[key] = { "from" => from, "to" => to, "action" => command, "cost_ms" => 3000 }
      findings_edges += 1
    when "new_room", "number_suspect"
      room = entry["room"]
      next unless room.is_a?(Integer) && room > 0
      title = entry["title"].to_s
      next if maze?(title)
      title = "[#{title}]" unless title.empty? || title.start_with?("[")
      unless rooms.key?(room)
        rooms[room] = { "key" => room, "title" => title }
        findings_rooms += 1
      end
      rooms[room]["title"] = title if rooms[room]["title"].to_s.empty? && !title.empty?
    end
  end
end

# Retroactive cleanup: strip previously-promoted boarding edges, both
# flavors — interior-gated ones starting outside a passage, and plain
# ones leaving a procedure-owned room.
# Transport boardings are identified by their ACTION (vessel noun), not
# by leaving a procedure-owned room: the room-based rule deleted the
# Riverhaven "go bridge" Faldesu access because 1012035 owns the
# faldesu-swim procedures, severing the northbound crossing and forcing
# the barge (live 2026-08-15 04:4x).
edges.delete_if do |(from, _to), edge|
  (edge["conditions"] && !interior_rooms.key?(from)) ||
    edge["action"].to_s =~ /\b(barge|ferry|gondola|skiff|galley|currach|dirigible|coffin)\b/i
end

benched_edges = edges.keys.select { |key| benched_pairs[key] }
benched_edges.each { |key| edges.delete(key) }
puts "benched: #{benched_edges.size} learned links benched by hand left out" if benched_edges.any?

maze_rooms = rooms.select { |_, room| maze?(room["title"]) }.keys
maze_edges = edges.select { |(from, to), _| maze_rooms.include?(from) || maze_rooms.include?(to) }.keys
maze_edges.each { |key| edges.delete(key) }
maze_rooms.each { |key| rooms.delete(key) }
puts "mazes: #{maze_rooms.size} rooms and #{maze_edges.size} edges inside shifting mazes left out" if maze_rooms.any? || maze_edges.any?

if ARGV.include?("--dry-run")
  puts "dry run: travel walks +#{added_rooms} rooms +#{added_edges} edges; hand walks " \
       "+#{automap_rooms} rooms +#{automap_edges} edges (#{automap_bursts} rows with several moves and " \
       "#{automap_openers} rows with an opener skipped); findings +#{findings_rooms} rooms " \
       "+#{findings_edges} edges; #{rooms.size} rooms, #{edges.size} edges in all; nothing written"
  exit
end
File.write(out_path, JSON.pretty_generate(
  "_readme" => [
    "MACHINE-GENERATED by map_learn_promote.rb from live walking",
    "(logs/map-learned.jsonl), hand walks (logs/map-automap.jsonl) and the",
    "expedition's findings (logs/explore/*/findings.jsonl).",
    "Merged into the pack at the LOWEST",
    "priority: rooms only when absent, edges only when nothing links",
    "from->to yet. Costs default 3000ms (never burstable)."
  ],
  "rooms" => rooms.values.sort_by { |room| room["key"] },
  "edges" => edges.values.sort_by { |edge| [edge["from"], edge["to"]] }
))
puts "learned map: +#{added_rooms} rooms, +#{added_edges} edges from travel; " \
     "+#{automap_rooms} rooms, +#{automap_edges} edges from hand walks " \
     "(#{automap_bursts} several-move rows, #{automap_openers} opener rows skipped); " \
     "+#{findings_rooms} rooms, +#{findings_edges} edges from the expedition's findings; " \
     "#{rooms.size} rooms, #{edges.size} edges total -> #{out_path}"
