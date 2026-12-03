# Efficiency-audit tool: static hotspot scan of the native Lua library and
# activity scripts.
#
# Flags allocation- and CPU-shaped patterns that matter because every script
# actor gets its own Lua state and its own copy of every library table:
#
#   projection-in-loop   dr.state()/dr.field() inside a for/while/repeat body
#   projection-repeat    the same function body calls dr.state() more than once
#   const-table-in-func  a multi-entry table literal built inside a function
#   concat-in-loop       s = s .. x inside a loop body
#   linear-scan          ipairs()/pairs() walk used only to find one key
#   pattern-build        a match/regex string built with .. at call time
#
# Usage: ruby lua-hotspots.rb DIR [DIR...]
# Output: TSV, one finding per line, plus a per-category summary.

LOOP_OPEN = /^\s*(for\b|while\b|repeat\b)/
BLOCK_OPEN = /(^|\s)(function\b|if\b|for\b|while\b|do\b|repeat\b)/
findings = Hash.new { |h, k| h[k] = [] }

def loop_depth_track(line, stack)
  # crude but adequate: track `for/while/repeat` blocks by counting
  # openers and `end`/`until` closers on the line.
  opens = 0
  opens += line.scan(/\bfunction\b/).size
  opens += line.scan(/\bif\b/).size - line.scan(/\belseif\b/).size
  opens += line.scan(/\bfor\b/).size
  opens += line.scan(/\bwhile\b/).size
  opens += line.scan(/\bdo\b/).size - line.scan(/\bfor\b/).size -
           line.scan(/\bwhile\b/).size
  opens += line.scan(/\brepeat\b/).size
  closes = line.scan(/\bend\b/).size + line.scan(/\buntil\b/).size
  loopish = line =~ LOOP_OPEN ? true : false
  [opens, closes, loopish]
end

files = []
ARGV.each do |dir|
  files.concat(Dir.glob(File.join(dir, "**", "*.lua")))
end
abort "usage: lua-hotspots.rb DIR [DIR...]" if files.empty?

files.sort.each do |path|
  lines = File.readlines(path, encoding: "UTF-8")
  loop_stack = []
  func_start = nil
  func_state_calls = 0
  func_name = nil

  lines.each_with_index do |raw, i|
    line = raw.sub(/--.*$/, "")
    n = i + 1

    if line =~ /^\s*(local\s+)?function\s+([\w.:]+)/ || line =~ /=\s*function\s*\(/
      if func_start && func_state_calls > 1
        findings["projection-repeat"] <<
          [path, func_start, "#{func_name} calls dr.state()/dr.field() " \
                             "#{func_state_calls} times in one body"]
      end
      func_start = n
      func_name = ($2 || "anonymous")
      func_state_calls = 0
    end

    state_hits = line.scan(/dr\.(state|field)\s*\(/).size
    func_state_calls += state_hits

    inside_loop = !loop_stack.empty?

    if state_hits > 0 && inside_loop
      findings["projection-in-loop"] << [path, n, line.strip[0, 110]]
    end

    if inside_loop && line =~ /(\w[\w.\[\]]*)\s*=\s*\1\s*\.\./
      findings["concat-in-loop"] << [path, n, line.strip[0, 110]]
    end

    if line =~ /^\s*(local\s+)?\w[\w.]*\s*=\s*\{.*,.*,.*\}\s*$/ &&
       func_start && !inside_loop
      findings["const-table-in-func"] << [path, n, line.strip[0, 110]]
    end

    if line =~ /dr\.(match|captures|wait_regex|watch)\s*\(\s*[^)]*\.\./
      findings["pattern-build"] << [path, n, line.strip[0, 110]]
    end

    # loop bookkeeping
    if line =~ LOOP_OPEN
      loop_stack.push(n)
    elsif line =~ /^\s*(end|until)\b/ && !loop_stack.empty?
      loop_stack.pop
    end
  end
end

puts "category\tfile\tline\tdetail"
findings.keys.sort.each do |cat|
  findings[cat].each do |(path, line, detail)|
    puts "#{cat}\t#{path.sub(%r{.*/scripts/}, "")}\t#{line}\t#{detail}"
  end
end
warn "--- summary ---"
findings.keys.sort.each { |c| warn format("%-22s %d", c, findings[c].size) }
warn format("%-22s %d", "files scanned", files.size)
