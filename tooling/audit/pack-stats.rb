# Efficiency-audit tool: row/size census of a GrayDR game-data pack (sqlite3).
# Reports per-table row counts and average row bytes so the runtime memory
# footprint of the in-process TravelGraph can be derived.
require 'sqlite3'
path = ARGV[0] or abort "usage: pack-stats.rb PACK.sqlite3"
db = SQLite3::Database.new(path, readonly: true)
puts "file=#{path} bytes=#{File.size(path)}"
db.execute("SELECT name FROM sqlite_master WHERE type='table' ORDER BY name").each do |(t)|
  n = db.get_first_value("SELECT COUNT(*) FROM #{t}")
  cols = db.execute("PRAGMA table_info(#{t})").map { |r| r[1] }
  puts format("%-24s rows=%-8d cols=%s", t, n, cols.join(","))
end
