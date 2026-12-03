# Efficiency-audit tool: wasted-command census from GrayDR session logs.
#
# Counts commands the client sent (echoed as ">command") against the game's
# rejection/backoff replies, so the share of round trips that produced no
# progress can be measured, plus the wall time lost to each "...wait N".
#
# Usage: ruby command-waste.rb LOG [LOG...]

REBUFFS = {
  "typeahead"      => /Sorry, you may only type ahead/i,
  "wait_n_seconds" => /\.\.\.wait (\d+) seconds?\./i,
  "please_wait"    => /Please wait/i,
  "still_stunned"  => /You are still stunned/i,
  "already_prep"   => /You are already (preparing|in the process)/i,
  "cant_do_that"   => /You can't do that (?:right now|while)/i,
  "roundtime"      => /^Roundtime: (\d+) sec\./,
}

totals = Hash.new(0)
per_file = {}

ARGV.each do |path|
  counts = Hash.new(0)
  wait_seconds = 0
  File.foreach(path) do |raw|
    line = raw.sub(/^\[[0-9:.]+\]\s?/, "").rstrip
    counts["commands_sent"] += 1 if line.start_with?(">")
    counts["lines"] += 1
    REBUFFS.each do |name, re|
      next unless (m = line.match(re))
      counts[name] += 1
      wait_seconds += m[1].to_i if name == "wait_n_seconds"
    end
  end
  counts["wait_seconds_total"] = wait_seconds
  per_file[path] = counts
  counts.each { |k, v| totals[k] += v }
end

per_file.each do |path, c|
  next if c["commands_sent"].zero?
  waste = c["typeahead"] + c["wait_n_seconds"] + c["please_wait"]
  printf("%-52s cmds=%-5d waste=%-4d (%.1f%%) wait_s=%d\n",
         File.basename(path), c["commands_sent"], waste,
         100.0 * waste / c["commands_sent"], c["wait_seconds_total"])
end

puts "-" * 72
cmds = totals["commands_sent"]
waste = totals["typeahead"] + totals["wait_n_seconds"] + totals["please_wait"]
printf("TOTAL lines=%d commands_sent=%d rejected=%d (%.2f%%) wait_seconds=%d\n",
       totals["lines"], cmds, waste,
       cmds.zero? ? 0 : 100.0 * waste / cmds, totals["wait_seconds_total"])
REBUFFS.each_key { |k| printf("  %-16s %d\n", k, totals[k]) }
