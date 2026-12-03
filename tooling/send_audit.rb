# send_audit.rb - every game send in the GrayDR Lua scripts, the answers it
# matches, and how the script handles the result (Brachius 2026-10-07: "if a
# script doesn't know the response and just carries on, that's in violation
# of our design").
#
#   ruby send_audit.rb [scripts_root] [output.md]
#
# Classification of each send (heuristic, read the flagged lines):
#   REGISTRY   no answer list: dr.command checks the command registry and an
#              unknown answer is a hard stop - follows the rule.
#   EXPECT     support.expect: anything but a listed answer is a hard stop.
#   CHECKED    result kept and its reason/pattern_index read, with a no-match
#              path (reason ~= "match", "timeout", error) nearby.
#   PARTIAL    result kept and read, but no no-match path found nearby: a
#              15 s timeout probably falls through as if it were fine.
#   IGNORED    answer list given, result never read: the script carries on
#              whatever the game said (or did not say). VIOLATION.
#   RETURNED   result handed to the caller (the caller decides).
#   WRAPPER    a file-local helper (exchange/ask/...): read its definition.
require "set"

ROOT = ARGV[0] || File.expand_path("../graydr-engine-lab-source/deploy/common/scripts", __dir__)
OUT = ARGV[1] || "C:/LUAScriptEngine/Proposed changes and fixes/send-audit-2026-10-07.txt"

PRIMITIVES = %w[support.command dr.command dr.items.command support.expect].freeze
CALL_RE = /(support\.expect|support\.command|dr\.items\.command|dr\.command|(?<![\w.])(?:simple_exchange|exchange|ask))\s*\(/

def balanced_call(text, open_index)
  depth = 0
  in_string = nil
  i = open_index
  while i < text.length
    ch = text[i]
    if in_string
      if ch == "\\" then i += 2; next end
      in_string = nil if ch == in_string
    elsif ch == '"' || ch == "'"
      in_string = ch
    elsif text[i, 2] == "--" && !in_string
      nl = text.index("\n", i) || text.length
      i = nl; next
    elsif ch == "("
      depth += 1
    elsif ch == ")"
      depth -= 1
      return i if depth.zero?
    end
    i += 1
  end
  text.length - 1
end

def split_args(args)
  parts = []
  depth = 0
  in_string = nil
  current = +""
  i = 0
  while i < args.length
    ch = args[i]
    if in_string
      current << ch
      if ch == "\\" then current << args[i + 1].to_s; i += 2; next end
      in_string = nil if ch == in_string
    elsif ch == '"' || ch == "'"
      in_string = ch; current << ch
    elsif "({[".include?(ch)
      depth += 1; current << ch
    elsif ")}]".include?(ch)
      depth -= 1; current << ch
    elsif ch == "," && depth.zero?
      parts << current.strip; current = +""
    else
      current << ch
    end
    i += 1
  end
  parts << current.strip unless current.strip.empty?
  parts
end

def squash(text, limit = 160)
  t = text.gsub(/\s+/, " ").strip
  t.length > limit ? t[0, limit - 3] + "..." : t
end

rows = []
Dir.glob(File.join(ROOT, "**", "*.lua")).sort.each do |path|
  rel = path.sub(ROOT + "/", "").tr("/", "\\")
  text = File.read(path, encoding: "UTF-8")
  lines = text.lines
  line_starts = [0]
  text.each_char.with_index { |c, i| line_starts << i + 1 if c == "\n" }
  line_of = ->(idx) { (line_starts.bsearch_index { |s| s > idx } || line_starts.length) }
  text.to_enum(:scan, CALL_RE).each do
    m = Regexp.last_match
    start = m.begin(0)
    line_no = line_of.call(start)
    line_text = lines[line_no - 1].to_s
    next if line_text.strip.start_with?("--")
    next if line_text =~ /function\s+[\w.:]*#{Regexp.escape(m[1])}\s*\(/
    open = m.end(0) - 1
    close = balanced_call(text, open)
    args = split_args(text[(open + 1)...close])
    fn = m[1]
    command = squash(args[0].to_s, 90)
    patterns = args[1]
    prefix = text[line_starts[line_no - 1]...start]
    window = lines[line_no, 40].to_a.join
    kind =
      if fn == "support.expect" then "EXPECT"
      elsif (patterns.nil? || patterns == "nil" || patterns == "{}") && !%w[exchange simple_exchange ask].include?(fn) then "REGISTRY"
      elsif (patterns.nil? || patterns == "nil") then "REGISTRY"
      elsif prefix =~ /\breturn\s*$/ then "RETURNED"
      elsif prefix =~ /(?:local\s+)?([\w.]+)\s*(?:,\s*[\w.]+\s*)*=\s*$/
        var = Regexp.last_match(1)
        used = window =~ /\b#{Regexp.escape(var)}\b/
        if !used then "IGNORED"
        elsif window =~ /#{Regexp.escape(var)}\.reason\s*~=\s*"match"|#{Regexp.escape(var)}\.reason\s*==\s*"timeout"|not\s+#{Regexp.escape(var)}\b|#{Regexp.escape(var)}\.reason\s*~=|error\(/
          "CHECKED"
        else "PARTIAL"
        end
      elsif prefix =~ /\b(if|elseif|while|until|and|or|not)\b.*$|[=(,]\s*$/ then "INLINE"
      else "IGNORED"
      end
    rows << { file: rel, line: line_no, fn: fn, command: command,
              patterns: patterns ? squash(patterns, 220) : "", kind: kind }
  end
end

# File-local wrappers (exchange, ask, ...) that sit on top of the primitives.
wrappers = Hash.new { |h, k| h[k] = [] }
Dir.glob(File.join(ROOT, "**", "*.lua")).sort.each do |path|
  rel = path.sub(ROOT + "/", "").tr("/", "\\")
  File.read(path, encoding: "UTF-8").each_line.with_index(1) do |l, n|
    if l =~ /^\s*(?:local\s+)?function\s+([\w.:]+)\s*\(/ && Regexp.last_match(1) =~ /exchange|ask|bput|fput|send|command|try|attempt/i
      wrappers[rel] << "#{Regexp.last_match(1)} (line #{n})"
    end
  end
end

NAMES = {
  "64-combat-processes" => "hunt", "63-combat-state" => "hunt", "65-combat-arcana" => "hunt",
  "66-combat-engine" => "hunt", "67-combat-hunt" => "hunt", "61-crafting" => "crafting (shared)",
  "62-equipment" => "gear handling (shared)", "45-spells" => "spellcasting (shared)",
  "10-items" => "item handling (shared)", "20-money" => "bank (shared)",
  "57-activity-support" => "shared helpers", "62-moonmage" => "moon mage (shared)",
  "62-summoning" => "summoning (shared)", "68-theurgy" => "theurgy", "55-tarantula" => "tarantula",
  "43-health" => "health check", "69-handoff" => "handoff", "60-master-train" => "master-train",
  "05-command-door" => "send door", "58-performance-support" => "performance",
  "59-magic-training" => "magic training", "46-fissure" => "ethereal fissure"
}.freeze

def script_name(file)
  base = File.basename(file, ".lua")
  NAMES[base] || base
end

def plain_pattern(text)
  t = text.dup
  t.gsub!("(?i)", "")
  t.gsub!(/\(\\d\+\)|\\d\+|\[\\d,\]\+/, "<number>")
  t.gsub!(/\\w\+|\(\\w\+\)/, "<word>")
  t.gsub!(/\.\*\??|\.\+\??/, "...")
  t.gsub!("\\s+", " ")
  t.gsub!("(?:", "(")
  t.gsub!(/[\\^$]/, "")
  t.strip
end

def plain_answers(source)
  return "(none listed)" if source.nil? || source.empty?
  if source.start_with?("{")
    strings = source.scan(/"((?:[^"\\]|\\.)*)"|'((?:[^'\\]|\\.)*)'/).map { |a, b| plain_pattern(a || b) }
    return "(answers built in code)" if strings.empty?
    strings.map { |s| "\"#{s}\"" }.join(", ")
  else
    "(the list `#{source}`)"
  end
end

def plain_command(expr)
  parts = expr.split(/\s*\.\.\s*/)
  parts.map do |p|
    if p =~ /\A"(.*)"\z/ || p =~ /\A'(.*)'\z/ then Regexp.last_match(1)
    else
      name = p.sub(/\Atostring\((.*)\)\z/, '\1').sub(/\Ainterp\((.*)\)\z/, '\1')
      name = name.sub(/.*\[\s*"([^"]+)"\s*\]\z/, '\1').sub(/\A.*[.:]/, "").sub(/\(\)\z/, "")
      "<" + name.tr("_-", "  ").strip + ">"
    end
  end.join
end

bad = rows.select { |r| %w[IGNORED PARTIAL].include?(r[:kind]) }
fine = rows.size - bad.size
groups = bad.group_by { |r| script_name(r[:file]) }
File.open(OUT, "w:UTF-8") do |f|
  f.puts "COMMANDS THAT CARRY ON WITHOUT KNOWING THE ANSWER"
  f.puts "Made #{Time.now.strftime('%Y-%m-%d %H:%M')} by send_audit.rb."
  f.puts
  f.puts "The rule: every command waits for the game's answer, and each answer, good or bad, has its own"
  f.puts "next step. Any other answer, or no answer at all, stops loudly."
  f.puts
  f.puts "Two kinds of problem:"
  f.puts "  NO MATTER WHAT  - the script sends the command and never looks at what the game said."
  f.puts "  AFTER SILENCE   - the script looks at the answer, but if the game says nothing it knows"
  f.puts "                    (or nothing at all) it goes on as if the command worked. Found by a scanner;"
  f.puts "                    a few may turn out fine when read by hand."
  f.puts
  f.puts "#{bad.size} of #{rows.size} commands have one of these problems. The other #{fine} are fine."
  f.puts
  f.puts "SUMMARY"
  f.puts format("  %-28s %16s %15s", "Script", "No matter what", "After silence")
  sorted = groups.sort_by { |name, list| [-list.size, name] }
  sorted.each do |name, list|
    f.puts format("  %-28s %16d %15d", name, list.count { |r| r[:kind] == "IGNORED" },
                  list.count { |r| r[:kind] == "PARTIAL" })
  end
  sorted.each do |name, list|
    f.puts
    f.puts "=" * 78
    f.puts name.upcase
    f.puts "=" * 78
    list.sort_by { |r| [r[:file], r[:line]] }.each do |r|
      what = r[:kind] == "IGNORED" ? "NO MATTER WHAT" : "AFTER SILENCE"
      f.puts
      f.puts "  #{plain_command(r[:command])}"
      f.puts "      waits for: #{plain_answers(r[:patterns])}"
      f.puts "      problem:   #{what}   (#{File.basename(r[:file])} line #{r[:line]})"
    end
  end
end
puts "send-audit|sends=#{rows.size}|problems=#{bad.size}|out=#{OUT}"
