#!/usr/bin/env ruby
# frozen_string_literal: true

# studio_field_usage.rb - which Configuration Studio fields are actually in
# use (Brachius 2026-10-04). Reads every declared field (manifests + the engine's
# built-in schema) and the saved settings, and reports per field which
# characters hold a real value, a blank, or the default. Read-only except
# `hide-empty --apply`.
#   ruby studio_field_usage.rb summary           fields per source, how many used
#   ruby studio_field_usage.rb detail [regex]    one line per field
#   ruby studio_field_usage.rb value <field id>  the saved value on every character
#   ruby studio_field_usage.rb orphans           saved keys with no declared field
#   ruby studio_field_usage.rb hide-empty [--apply] [extra ids...]
#       the boxes that are empty for every character AND have no default
#       (a field that works through a default is never hidden - Brachius
#       2026-10-04), plus any extra ids. Without --apply it only lists them.
#       --apply adds them to the all-characters hidden lists in
#       profiles\default\studio-layout.json (backup first in
#       D:\LUABackup\studio-layout). Hidden fields still work and come back
#       through the Studio's search ("Hidden - Show") or Organize fields.
# Run from C:\LUAScriptEngine (the permission gate blocks ruby started inside
# the source or package folders). Structured pages (gear, hunts, master_train)
# show up under orphans; they have their own editors.

require "yaml"
require "json"

work = File.expand_path(File.join(__dir__, ".."))
source = File.join(work, "graydr-engine-lab-source")
scripts = File.join(source, "deploy", "common", "scripts")
root = File.join(work, "graydr-engine-lab-package", "profiles", "default")
doc = YAML.safe_load(File.read(File.join(root, "engine.yaml"), encoding: "UTF-8"), aliases: true)
chars = doc["characters"]
global = doc["global"] || {}

Field = Struct.new(:id, :label, :type, :scope, :default, :advanced, :guilds, :owner, :section, :props,
                   :section_id, :required)
fields = []
# A manifest's fields are the entries of its top-level `fields` list. The
# Studio page is the entry's own `section`, else the script's, else the
# script id (engine/userconfigurationschema.cpp appendMetadataFields).
Dir.glob(File.join(scripts, "**", "*.manifest.yaml")).sort.each do |path|
  m = YAML.safe_load(File.read(path, encoding: "UTF-8"), aliases: true) rescue (warn "bad #{path}"; next)
  owner = path.sub("#{scripts}/", "").sub(".manifest.yaml", "")
  script = m["script"].is_a?(Hash) ? m["script"] : {}
  s = (script["section_label"] || script["label"]).to_s
  Array(m["fields"]).each do |node|
    next unless node.is_a?(Hash) && node["id"].is_a?(String)
    fields << Field.new(node["id"], node["label"].to_s, node["type"].to_s, node["scope"].to_s,
                        node["default"], node["advanced"] == true, node["guilds"] || script["guilds"],
                        owner, s, node["properties"].is_a?(Hash) ? node["properties"].keys : nil,
                        (node["section"] || script["section"] || script["id"]).to_s,
                        node["required"] == true)
  end
end
cpp = File.read(File.join(source, "engine", "userconfigurationschema.cpp"), encoding: "UTF-8")
cpp.scan(/(\w+)\.id = QStringLiteral\("([^"]+)"\)/).each do |var, id|
  label = cpp[/#{Regexp.escape(var)}\.label = QStringLiteral\("([^"]*)"\)/, 1].to_s
  fields << Field.new(id, label, "", "", nil, false, nil, "engine built-in", "built-in", nil)
end
cpp.scan(/(?:text|integer|boolean)Field\(QStringLiteral\("([^"]+)"\),\s*\d+,\s*QStringLiteral\("([^"]*)"\)/m).each do |id, label|
  fields << Field.new(id, label, "", "", nil, false, nil, "engine built-in (activity)", "built-in", nil)
end
fields.uniq! { |f| [f.id, f.owner] }


def dig(h, id)
  return [true, h[id]] if h.is_a?(Hash) && h.key?(id)
  cur = h
  id.split(".").each do |part|
    return [false, nil] unless cur.is_a?(Hash) && cur.key?(part)
    cur = cur[part]
  end
  [true, cur]
end
def empty?(v)
  v.nil? || v == "" || v == [] || v == {} || (v.is_a?(Hash) && v.values.all? { |x| empty?(x) })
end

rows = fields.map do |f|
  set = [] ; blank = [] ; same = []
  chars.each do |name, c|
    has, v = dig(c, f.id)
    next unless has
    if empty?(v) then blank << name
    elsif !f.default.nil? && v == f.default then same << name
    else set << name end
  end
  ghas, gv = dig(global, f.id)
  g = !ghas ? "-" : (empty?(gv) ? "blank" : "set")
  [f, set, blank, same, g]
end

mode = ARGV[0] || "summary"
if mode == "summary"
  by = rows.group_by { |r| r[0].owner }
  puts "owner | fields | used by >=1 char | blank-only | never set anywhere | global only"
  tot = [0, 0, 0, 0, 0]
  by.sort_by { |o, rs| -rs.size }.each do |owner, rs|
    used = rs.count { |r| !r[1].empty? }
    blank = rs.count { |r| r[1].empty? && !(r[2].empty? && r[3].empty?) }
    never = rs.count { |r| r[1].empty? && r[2].empty? && r[3].empty? && r[4] != "set" }
    gonly = rs.count { |r| r[1].empty? && r[2].empty? && r[3].empty? && r[4] == "set" }
    [rs.size, used, blank, never, gonly].each_with_index { |n, i| tot[i] += n }
    puts "#{owner} | #{rs.size} | #{used} | #{blank} | #{never} | #{gonly}"
  end
  puts "TOTAL | #{tot.join(' | ')}"
elsif mode == "detail"
  pat = ARGV[1] ? Regexp.new(ARGV[1]) : //
  rows.select { |r| r[0].owner =~ pat || r[0].id =~ pat }.each do |f, set, blank, same, g|
    puts "#{f.id} | #{f.label} | #{f.owner} | type=#{f.type}#{f.advanced ? ' adv' : ''}#{f.guilds ? ' guilds=' + f.guilds.join('/') : ''} | set=#{set.join(',')} | blank=#{blank.join(',')} | default=#{same.join(',')} | global=#{g}"
  end
elsif mode == "value"
  id = ARGV[1]
  chars.each do |name, c|
    has, v = dig(c, id)
    puts "#{name}: #{JSON.generate(v)[0, 300]}" if has
  end
  has, v = dig(global, id)
  puts "GLOBAL: #{JSON.generate(v)[0, 300]}" if has
elsif mode == "hide-empty"
  apply = ARGV.include?("--apply")
  extra = ARGV[1..].reject { |a| a.start_with?("--") }
  never = rows.select { |r| r[1].empty? && r[2].empty? && r[3].empty? && r[4] != "set" }
  picked = never.map(&:first).reject do |f|
    f.owner.start_with?("engine built-in") || !f.default.nil? || f.required || f.section_id.empty?
  end
  extra.each do |id|
    f = fields.find { |x| x.id == id } or abort "hide-empty: no field #{id}"
    abort "hide-empty: #{id} has no page" if f.section_id.to_s.empty?
    picked << f unless picked.include?(f)
  end
  layout_path = File.join(root, "studio-layout.json")
  layout = File.exist?(layout_path) ? JSON.parse(File.read(layout_path, encoding: "UTF-8")) : {}
  added = 0
  picked.group_by(&:section_id).sort.each do |section, list|
    key = "character:#{section}"
    hidden = Array((layout[key] ||= {})["hidden"])
    list.each do |f|
      already = hidden.include?(f.id)
      puts "#{already ? 'already hidden' : 'hide'} | #{section} | #{f.label} | #{f.id}"
      next if already
      hidden << f.id
      added += 1
    end
    layout[key]["hidden"] = hidden
  end
  puts "hide-empty|fields=#{picked.size}|newly_hidden=#{added}|apply=#{apply}"
  if apply && added.positive?
    backup_dir = "D:/LUABackup/studio-layout"
    require "fileutils"
    FileUtils.mkdir_p(backup_dir)
    if File.exist?(layout_path)
      FileUtils.cp(layout_path, File.join(backup_dir, "studio-layout-#{Time.now.strftime('%Y%m%d-%H%M%S')}.json"))
    end
    File.write(layout_path, JSON.pretty_generate(layout, indent: "    ") + "\n")
    puts "hide-empty|written=#{layout_path}"
  end
elsif mode == "orphans"
  ids = fields.map(&:id)
  known = lambda do |path|
    ids.any? { |i| i == path || i.start_with?(path + ".") || path.start_with?(i + ".") }
  end
  seen = Hash.new { |h, k| h[k] = [] }
  scan = lambda do |h, prefix, who|
    h.each do |k, v|
      path = prefix.empty? ? k.to_s : "#{prefix}.#{k}"
      if ids.include?(path) then next
      elsif v.is_a?(Hash) && ids.any? { |i| i.start_with?(path + ".") } then scan.call(v, path, who)
      elsif !known.call(path) then seen[path] << who
      end
    end
  end
  chars.each { |name, c| scan.call(c, "", name) }
  scan.call(global, "", "GLOBAL")
  seen.sort.each { |path, who| puts "#{path} | #{who.join(',')}" }
end
