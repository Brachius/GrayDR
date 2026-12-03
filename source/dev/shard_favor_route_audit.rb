#!/usr/bin/env ruby
# frozen_string_literal: true

require "json"
require "optparse"
require "set"
require "sqlite3"
require "yaml"

options = {}
OptionParser.new do |parser|
  parser.on("--pack PATH") { |value| options[:pack] = value }
  parser.on("--crossings PATH") { |value| options[:crossings] = value }
end.parse!

abort "--pack is required" unless options[:pack] && File.file?(options[:pack])
abort "--crossings is required" unless options[:crossings] && File.file?(options[:crossings])

catalog = YAML.safe_load(File.read(options[:crossings]), aliases: false) || {}
procedures = Set.new(Array(catalog["procedures"]).filter_map { |entry| entry["name"] })
facts = { "guild" => "Cleric", "account" => "standard" }

eligible = lambda do |encoded|
  Array(encoded.nil? || encoded.empty? ? [] : JSON.parse(encoded)).all? do |condition|
    actual = facts[condition.fetch("key")]
    case condition.fetch("kind")
    when "equals"
      !actual.nil? && actual.casecmp?(condition.fetch("value").to_s)
    when "at_least"
      !actual.nil? && actual.to_f >= condition.fetch("value").to_f
    else
      false
    end
  end
end

database = SQLite3::Database.new("file:#{File.expand_path(options[:pack])}?immutable=1",
                                 uri: true, readonly: true)
adjacency = Hash.new { |hash, key| hash[key] = [] }
rooms = Set.new(database.execute("SELECT room_key FROM rooms").flatten.map(&:to_i))
missing_procedures = Set.new
database.execute("SELECT from_key,to_key,action_kind,action_payload,conditions FROM edges") do |row|
  from, to, kind, payload, conditions = row
  next if kind == "unsupported" || !eligible.call(conditions.to_s)
  if kind == "procedure"
    name = JSON.parse(payload).fetch("text")
    unless procedures.include?(name)
      missing_procedures << name
      next
    end
  end
  adjacency[from.to_i] << to.to_i
end

search_rooms = [
  2014015, 2010200, 2010659, 2010658, 2010657, 2010656, 2010655,
  2010110, 2010654, 2010653, 2010652, 2010651, 2010650, 2010300, 2010604,
  2010603, 2010602, 2010601, 2010600, 2010001, 2010002, 2010003, 2010004,
  2010005, 2010006, 2010007, 2010008, 2010009, 2010010, 2010501, 2010500,
  2010309, 2010308, 2010307, 2010305, 2010304, 2010303, 2010302, 2010301,
  2010507, 2010506, 2010100, 2010101, 2010102, 2010103, 2010104, 2010105,
  2010106, 2010107, 2010108, 2010109, 2010350, 2010351, 2010352, 2010353,
  2010355, 2010505, 2010504, 2010209, 2010208, 2010207, 2010206, 2010205,
  2010204, 2010203, 2010202, 2010201, 2010155, 2010154, 2010153, 2010152,
  2010151, 2010150, 2010055, 2010054, 2010053, 2010052, 2010051, 2010050,
  2010607, 2010606, 2010605, 2010608, 2010609, 2010502, 2010503, 2010255,
  2010254, 2010253, 2010252, 2010251, 2010250, 2010673, 2010672, 2010671,
  2010670
].freeze
altars = [2102048, 2107165, 2220005, 2040063, 2110111].freeze
start = 2010657
bank = 2014101
water = 2012106
safe_room = 2032019

obligations = []
add = lambda { |from, to, label| obligations << [from, to, label] }
add.call(start, bank, "start-to-bank")
add.call(bank, search_rooms.first, "bank-to-search")
add.call(start, water, "start-to-water")
add.call(start, safe_room, "start-to-safe-room")
search_rooms.each_with_index do |room, index|
  add.call(room, search_rooms[(index + 1) % search_rooms.length], "theurgist-search-hop")
  add.call(room, water, "seller-to-water")
  altars.each { |altar| add.call(room, altar, "seller-to-altar") }
end
altars.each do |altar|
  add.call(start, altar, "start-to-altar")
  add.call(water, altar, "water-to-altar")
  add.call(altar, water, "altar-to-water")
  add.call(altar, safe_room, "altar-to-safe-room")
end

reachable_cache = {}
reachable = lambda do |origin|
  reachable_cache[origin] ||= begin
    seen = Set[origin]
    queue = [origin]
    until queue.empty?
      adjacency[queue.shift].each do |destination|
        next unless seen.add?(destination)
        queue << destination
      end
    end
    seen
  end
end

failures = []
obligations.each do |from, to, label|
  failures << "#{label}:#{from}->#{to}:missing-room" unless rooms.include?(from) && rooms.include?(to)
  failures << "#{label}:#{from}->#{to}:no-route" unless reachable.call(from).include?(to)
end
missing_procedures.each { |name| failures << "missing-procedure:#{name}" }

expected_edges = {
  [2107162, 2107165] => "compound",
  [2107165, 2107164] => "unsupported",
  [2107165, 2107162] => "procedure",
  [2030045, 2270102] => "procedure",
  [2270103, 2270131] => "procedure",
  [2270133, 2220001] => "procedure"
}
expected_edges.each do |(from, to), kind|
  actual = database.get_first_value(
    "SELECT action_kind FROM edges WHERE from_key = ? AND to_key = ?", from, to)
  failures << "edge:#{from}->#{to}:expected-#{kind}-got-#{actual || 'missing'}" unless actual == kind
end

result = {
  "status" => failures.empty? ? "ok" : "failed",
  "obligations" => obligations.length,
  "origins" => reachable_cache.length,
  "altars" => altars.length,
  "theurgist_search_rooms" => search_rooms.length,
  "failures" => failures
}
puts JSON.generate(result)
exit(failures.empty? ? 0 : 1)
