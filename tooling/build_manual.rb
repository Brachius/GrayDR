#!/usr/bin/env ruby
# frozen_string_literal: true

# build_manual.rb - build the GrayDR user manual (Brachius 2026-10-10).
#
# The manual is markdown for GitHub (https://github.com/Brachius/GrayDRmanual).
# Everything that GrayDR itself declares is generated from the same files
# GrayDR reads, so a new field or script can never be missing:
#
#   * every script settings sheet (deploy/common/scripts/**/*.manifest.yaml)
#   * the built-in Configuration Studio fields (engine/userconfigurationschema.cpp)
#   * every top-level script (deploy/common/scripts/*.lua)
#
# The plain-English chapters and the per-script / per-section introductions
# are hand-written in manual/ beside this file and copied or inlined.
#
#   ruby build_manual.rb [--out DIR] [--push] [--source DIR]
#
# --push commits and pushes the output repository when anything changed.
# The Engine Lab Tool runs this as `build-manual` and at the end of every
# `finalize-package`.

require "fileutils"
require "json"
require "open3"
require "yaml"

class ManualBuilder
  DEFAULT_SOURCE = "C:/LUAScriptEngine/Codex/Work/graydr-engine-lab-source"
  DEFAULT_OUT = "C:/GrayDRmanual"
  TEXT_ROOT = File.join(__dir__, "manual")

  Field = Struct.new(:id, :label, :help, :type, :scope, :default, :minimum,
                     :maximum, :choices, :section_id, :section_label,
                     :section_order, :field_order, :properties, :items,
                     :values, :advanced, :guilds, :refers, :required,
                     :script_id, keyword_init: true)

  Script = Struct.new(:id, :file, :label, :description, :section_id,
                      :section_label, :section_order, :argument_help,
                      :argument_example, :argument_choices, :custom_prompt,
                      :fields, :aliases, :has_sheet, :activity_label,
                      keyword_init: true)

  def initialize(source: DEFAULT_SOURCE, out: DEFAULT_OUT, push: false)
    @source = source
    @out = out
    @push = push
    @scripts_root = File.join(@source, "deploy", "common", "scripts")
    @warnings = []
  end

  def run
    fields = built_in_fields + manifest_fields
    scripts = collect_scripts
    sections = group_sections(fields)
    FileUtils.mkdir_p(@out)
    # scripts/ and studio/ are generated in full: a renamed or removed
    # script must not leave its old page behind.
    %w[scripts studio].each { |name| FileUtils.rm_rf(File.join(@out, name)) }
    write_chapters
    write_studio(sections, scripts)
    write_scripts(scripts, fields, sections)
    write_sidebar(sections, scripts)
    anchor_links
    write_search_index(sections, scripts)
    @warnings.each { |line| warn "build-manual|warning|#{line}" }
    puts "build-manual|out=#{@out}|scripts=#{scripts.size}|sections=#{sections.size}|fields=#{fields.size}"
    publish if @push
  end

  # ---------------------------------------------------------------- inputs

  # The built-in Studio fields live in C++. The shapes are regular (one
  # block per field, or one of three helper lambdas) so they are read here
  # rather than retyped. The count check makes a changed shape fail loudly.
  def built_in_fields
    path = File.join(@source, "engine", "userconfigurationschema.cpp")
    text = File.read(path, encoding: "UTF-8")
    start = text.index("builtInUserConfigurationSchema() {")
    abort "build-manual: builtInUserConfigurationSchema not found in #{path}" unless start
    body = text[start..]
    fields = []

    # Pattern A: named ConfigurationFieldSchema blocks.
    blocks = body.split(/(?=^\s*ConfigurationFieldSchema \w+;\s*$)/)
    blocks.each do |block|
      name = block[/\A\s*ConfigurationFieldSchema (\w+);/, 1]
      next unless name
      id = block[/#{name}\.id =\s*QStringLiteral\("([^"]+)"\)/, 1]
      next unless id
      field = Field.new(id: id, scope: "character", choices: [])
      field.label = literal(block, "#{name}.label")
      field.help = literal(block, "#{name}.helpText")
      field.section_id = block[/#{name}\.sectionId = QStringLiteral\("([^"]+)"\)/, 1]
      field.section_label = block[/#{name}\.sectionLabel = QStringLiteral\("([^"]+)"\)/, 1]
      field.section_order = block[/#{name}\.sectionOrder = (\d+)/, 1].to_i
      field.field_order = block[/#{name}\.fieldOrder = (\d+)/, 1].to_i
      field.type = cpp_type(block[/#{name}\.type = ConfigurationFieldType::(\w+)/, 1])
      field.scope = cpp_scope(block[/#{name}\.scope = ConfigurationFieldScope::(\w+)/, 1])
      field.default = cpp_default(block[/#{name}\.defaultValue = ([^;]+);/, 1])
      field.minimum = block[/#{name}\.minimum = (\d+)/, 1]&.to_i
      field.maximum = block[/#{name}\.maximum = (\d+)/, 1]&.to_i
      if (pairs = block[/#{name}\.choices = \{(.*?)\};/m, 1])
        field.choices = pairs.scan(/\{QStringLiteral\("([^"]*)"\), QStringLiteral\("([^"]*)"\)\}/)
                             .map { |value, label| { "value" => value, "label" => label } }
      elsif (list = block[/const QStringList \w+ = \{(.*?)\};/m, 1])
        field.choices = list.scan(/QStringLiteral\("([^"]*)"\)/).flatten
                            .map { |value| { "value" => value, "label" => value.empty? ? "Not set" : value } }
      end
      fields << field
    end

    # Pattern B: the textField / booleanField / integerField helpers.
    f2p_start = body.index("QList<ConfigurationFieldSchema> f2pFields = {") || body.size
    helper = /(textField|booleanField|integerField)\(\s*QStringLiteral\("([^"]+)"\),\s*(\d+),\s*(QStringLiteral\((?:\s*"(?:[^"\\]|\\.)*"\s*)+\)),\s*(QStringLiteral\((?:\s*"(?:[^"\\]|\\.)*"\s*)+\))(.*?)\)\s*[,}]/m
    body.scan(helper) do |kind, id, order, label_literal, help_literal, rest|
      offset = Regexp.last_match.begin(0)
      field = Field.new(id: id, field_order: order.to_i, choices: [],
                        section_id: "activities", section_label: "Training Activities",
                        section_order: 40, scope: "character")
      field.label = join_literal(label_literal)
      field.help = join_literal(help_literal)
      tail = rest.to_s.strip.sub(/\A,\s*/, "")
      case kind
      when "textField"
        field.type = "text"
        field.default = tail.empty? ? "" : (tail[/QStringLiteral\("([^"]*)"\)/, 1] || "")
      when "booleanField"
        field.type = "boolean"
        field.default = tail.start_with?("true")
      when "integerField"
        field.type = "integer"
        numbers = tail.scan(/-?\d+/).map(&:to_i)
        field.default, field.minimum, field.maximum = numbers[0, 3]
      end
      if offset > f2p_start
        field.section_id = "f2p-banking"
        field.section_label = "F2P Banking"
        field.section_order = 125
      end
      fields << field
    end

    # placeFields(&activityFields, {ids...}, "section", "Label", order)
    body.scan(/placeFields\(&activityFields, \{(.*?)\},\s*QStringLiteral\("([^"]+)"\), QStringLiteral\("([^"]+)"\), (\d+)\)/m) do |ids, section_id, label, order|
      wanted = ids.scan(/QStringLiteral\("([^"]+)"\)/).flatten
      fields.each do |field|
        next unless wanted.include?(field.id)
        field.section_id = section_id
        field.section_label = label
        field.section_order = order.to_i
      end
    end
    # The two prefix rules the C++ computes rather than lists.
    fields.each do |field|
      if field.id.start_with?("activities.burgle_")
        field.section_id, field.section_label, field.section_order = "burgle", "Burgle", 150
      elsif field.id.start_with?("activities.pick_") && field.id != "activities.pick_box_pouch_adjective"
        field.section_id, field.section_label, field.section_order = "locksmithing", "Locksmithing", 140
      end
      field.refers = "room" if field.id == "safe_room"
    end

    expected = body.scan(/\.id =\s*QStringLiteral\(/).size + body.scan(/\b(?:textField|booleanField|integerField)\(\s*QStringLiteral/).size
    if fields.size != expected
      abort "build-manual: read #{fields.size} built-in fields but the C++ declares #{expected}; the parser in build_manual.rb needs updating"
    end
    fields
  end

  def manifest_fields
    fields = []
    manifest_paths.each do |path|
      manifest = YAML.safe_load(File.read(path, encoding: "UTF-8"))
      script = manifest["script"] || {}
      (manifest["fields"] || []).each do |raw|
        field = yaml_field(raw, script)
        field.script_id = script["id"]
        fields << field
      end
    end
    fields
  end

  def manifest_paths
    Dir.glob(File.join(@scripts_root, "{*,activities/*}.manifest.yaml")).sort
  end

  def yaml_field(raw, script)
    Field.new(
      id: raw["id"], label: raw["label"], help: raw["help"].to_s,
      type: normalize_type(raw["type"]), scope: raw["scope"] || "both",
      default: raw.key?("default") ? raw["default"] : nil,
      minimum: raw["minimum"], maximum: raw["maximum"],
      choices: normalize_choices(raw["choices"]),
      section_id: raw["section"] || script["section"] || script["id"],
      section_label: raw["section_label"] || script["section_label"] || script["label"],
      section_order: raw["section_order"] || script["section_order"] || 500,
      field_order: raw["field_order"] || raw["order"] || 0,
      properties: raw["properties"], items: raw["items"], values: raw["values"],
      advanced: raw["advanced"] == true, guilds: raw["guilds"],
      refers: raw["refers"], required: raw["required"] == true
    )
  end

  def collect_scripts
    manifests = {}
    manifest_paths.each do |path|
      manifest = YAML.safe_load(File.read(path, encoding: "UTF-8"))
      script = manifest["script"] || {}
      manifests[script["id"]] = [script, manifest["activity"] || {}]
    end
    aliases = activity_aliases
    scripts = {}
    lua_files = Dir.glob(File.join(@scripts_root, "*.lua")).sort
    names = lua_files.map { |path| File.basename(path, ".lua") }
    lua_files.each do |path|
      name = File.basename(path, ".lua")
      body = File.read(path, encoding: "UTF-8")
      target = body[/dr\.activities\.(?:run|main)\("([^"]+)"/, 1]
      target = aliases.fetch(target, target) if target
      # A two-line starter that only runs another script's activity is a
      # second name for that script, not a script of its own.
      if target && target != name && names.include?(target)
        (scripts[target] ||= Script.new(id: target, aliases: [], fields: [])).aliases << name
        next
      end
      script = scripts[name] ||= Script.new(id: name, aliases: [], fields: [])
      script.file = path
      sheet, activity = manifests[name]
      script.has_sheet = !sheet.nil?
      if sheet
        script.label = sheet["label"]
        script.activity_label = activity["label"]
        script.description = sheet["description"] || activity["description"]
        script.section_id = sheet["section"]
        script.section_label = sheet["section_label"]
        script.section_order = sheet["section_order"] || 500
        script.argument_help = activity["argument_help"]
        script.argument_example = activity["argument_example"]
        script.argument_choices = activity["argument_choices"]
        script.custom_prompt = activity["custom_argument_prompt"]
      else
        script.label = name
      end
    end
    # Sheets whose script is started another way (shared settings) still
    # need a Studio page but are not scripts; they are left out here.
    scripts.values.each do |script|
      next if script.file
      @warnings << "#{script.id} is named as a target but has no script file"
    end
    scripts.values.select(&:file).sort_by { |s| s.id.downcase }
  end

  # The alias table in lib/56-activities.lua (Lich names -> GrayDR names).
  def activity_aliases
    path = File.join(@scripts_root, "lib", "56-activities.lua")
    text = File.read(path, encoding: "UTF-8")
    block = text[/local aliases = \{(.*?)\n\}/m, 1].to_s
    block.scan(/(?:\["([^"]+)"\]|(\w+))\s*=\s*"([^"]+)"/).each_with_object({}) do |(quoted, bare, target), map|
      map[quoted || bare] = target
    end
  end

  # -------------------------------------------------------------- grouping

  Section = Struct.new(:id, :label, :order, :fields, keyword_init: true)

  def group_sections(fields)
    by_id = {}
    fields.each do |field|
      section = by_id[field.section_id] ||= Section.new(id: field.section_id,
                                                          label: field.section_label,
                                                          order: field.section_order, fields: [])
      section.order = [section.order, field.section_order].min
      section.fields << field
    end
    by_id.values.sort_by { |s| [s.order, s.label.to_s.downcase] }
  end

  # The Studio's own sub-grouping of the Crafting page.
  def crafting_group(field)
    id = field.id.downcase
    return [10, "Crafting Belts"] if id.include?("belt")
    return [70, "Workorder Settings"] if id.start_with?("workorders.")
    return [40, "Forging Settings"] if id.include?("forge") || id.include?("forging") || id.include?("smith")
    return [30, "Outfitting Settings"] if id.include?("sew") || id.include?("outfitting") || id.include?("tailor")
    return [50, "Shaping Settings"] if id.include?("shape") || id.include?("carv")
    return [60, "Engineering Settings"] if id.include?("engineering")
    return [20, "Shared Crafting Settings"] if id.start_with?("crafting.")
    [80, "Other Crafting Settings"]
  end

  # --------------------------------------------------------------- outputs

  def write_chapters
    Dir.glob(File.join(TEXT_ROOT, "chapters", "*.md")).sort.each do |path|
      FileUtils.cp(path, File.join(@out, File.basename(path)))
    end
    # The website shell (the page with the sidebar and the search box) and
    # the marker that keeps GitHub Pages from hiding the _sidebar file.
    Dir.glob(File.join(TEXT_ROOT, "site", "{*,.*}")).each do |path|
      FileUtils.cp(path, File.join(@out, File.basename(path))) if File.file?(path)
    end
    assets = File.join(TEXT_ROOT, "images")
    if Dir.exist?(assets)
      FileUtils.mkdir_p(File.join(@out, "images"))
      Dir.glob(File.join(assets, "*")).each { |p| FileUtils.cp(p, File.join(@out, "images")) }
    end
  end

  def write_studio(sections, scripts)
    dir = File.join(@out, "studio")
    FileUtils.mkdir_p(dir)
    index = +"# Configuration Studio pages\n\n"
    index << "Every page in the Configuration Studio's left-hand list, in the order the "
    index << "Studio shows them. [How the Studio works](../studio.md) explains the Global "
    index << "and Character groups, hunts, search, and saving.\n\n"
    index << "Two pages are built differently and have their own chapters: "
    index << "[Gear](../studio.md#the-gear-page) and [Master Train](../studio.md#the-master-train-page).\n\n"
    index << "| Page | What is on it | Settings |\n|---|---|---|\n"
    sections.each do |section|
      intro = hand_text("studio", section.id)
      summary = intro ? first_sentence(intro) : "Settings for #{section.label}."
      index << "| [#{section.label}](#{section_file(section)}) | #{cell(summary)} | #{count_fields(section.fields)} |\n"
      File.write(File.join(dir, section_file(section)), section_page(section, scripts, intro))
    end
    File.write(File.join(dir, "README.md"), index)
  end

  def section_page(section, scripts, intro)
    page = +"# #{section.label}\n\n"
    page << "Configuration Studio page **#{section.label}**. "
    page << "Open it from the left-hand list; type part of a setting's name in the search box to find it.\n\n"
    page << intro.strip << "\n\n" if intro
    owners = scripts.select { |s| section.fields.any? { |f| f.script_id == s.id } }
    unless owners.empty?
      page << "Scripts that read these settings: " << owners.map { |s| "[#{s.label}](../scripts/#{s.id}.md)" }.join(", ") << ".\n\n"
    end
    if section.id == "crafting"
      groups = section.fields.group_by { |f| crafting_group(f) }.sort_by { |(order, _), _| order }
      groups.each do |(_, label), fields|
        page << "## #{label}\n\n" << field_table(fields)
      end
    else
      page << field_table(section.fields)
    end
    page
  end

  def field_table(fields)
    table = +"| Setting | What it does | Default | Applies to |\n|---|---|---|---|\n"
    fields.sort_by { |f| [f.field_order.to_i, f.label.to_s.downcase] }.each do |field|
      table << field_rows(field)
    end
    table << "\n"
  end

  def field_rows(field, prefix = "")
    label = "#{prefix}**#{field.label}**"
    notes = []
    notes << "required" if field.required
    notes << "advanced" if field.advanced
    notes << "#{Array(field.guilds).join(', ')} only" if field.guilds && !Array(field.guilds).empty?
    label << " _(#{notes.join(', ')})_" unless notes.empty?
    # The empty span gives the row an address the search can jump to.
    rows = "| <span id=\"#{setting_anchor(field)}\"></span>#{cell(label)} | #{cell(describe(field))} | #{cell(default_text(field))} | #{scope_text(field.scope)} |\n"
    if field.type == "object" && field.properties.is_a?(Hash)
      field.properties.sort_by { |_, v| (v.is_a?(Hash) && (v["order"] || v["field_order"])) || 0 }.each do |key, raw|
        next unless raw.is_a?(Hash)
        child = yaml_field(raw.merge("id" => "#{field.id}.#{key}", "label" => raw["label"] || key), {})
        child.scope = field.scope
        rows << field_rows(child, "#{prefix}&nbsp;&nbsp;&nbsp;&nbsp;↳ ")
      end
    end
    rows
  end

  def describe(field)
    text = field.help.to_s.strip
    extra = []
    case field.type
    when "enum", "choice"
      labels = field.choices.map { |c| c.is_a?(Hash) ? c["label"] : c.to_s }.reject(&:empty?)
      extra << "Choices: #{labels.join(', ')}." unless labels.empty?
    when "array"
      extra << "A list" + (field.items.is_a?(Hash) && field.items["refers"] ? " of #{field.items['refers'].to_s.tr('_', ' ')} names" : "") + "."
    when "map"
      extra << "A table of name and value pairs" + (field.values.is_a?(Hash) && field.values["label"] ? " (value: #{field.values['label']})" : "") + "."
    when "integer", "number"
      range = []
      range << "at least #{field.minimum}" if field.minimum
      range << "at most #{field.maximum}" if field.maximum
      extra << "A number, #{range.join(', ')}." unless range.empty?
    when "boolean"
      extra << "Yes or No."
    end
    extra << "Must be a room on the map." if field.refers == "room"
    extra << "Must be a spell the Data Editor's Spells tab knows." if field.refers == "spell"
    [text, *extra].reject(&:empty?).join(" ")
  end

  def default_text(field)
    value = field.default
    case value
    when nil then field.type == "object" ? "" : "(not set)"
    when true then "Yes"
    when false then "No"
    when "" then "(blank)"
    when Array then value.empty? ? "(empty list)" : value.join(", ")
    when Hash then "(see rows)"
    else
      if %w[enum choice].include?(field.type)
        match = field.choices.find { |c| c.is_a?(Hash) && c["value"].to_s == value.to_s }
        match ? match["label"].to_s : value.to_s
      else
        value.to_s
      end
    end
  end

  def scope_text(scope)
    case scope.to_s
    when "global" then "Global"
    when "character" then "Each character"
    else "Global, or each character"
    end
  end

  def write_scripts(scripts, fields, sections)
    dir = File.join(@out, "scripts")
    FileUtils.mkdir_p(dir)
    by_script = fields.group_by(&:script_id)
    section_of = {}
    sections.each { |s| s.fields.each { |f| section_of[f] = s } }

    scripts.each do |script|
      text = hand_text("scripts", script.id)
      group = text && text[/\AGroup:\s*(.+)$/, 1]
      sheet_label = script.section_label.to_s.strip
      script.section_label = group&.strip || (sheet_label.empty? ? nil : sheet_label) || "Other scripts"
      File.write(File.join(dir, "#{script.id}.md"),
                 script_page(script, by_script[script.id] || [], section_of, text))
    end

    index = +"# Scripts\n\n"
    index << "Every script, grouped the way the Configuration Studio groups their settings. "
    index << "Start a script by typing its name after a dot in the game window, for example `.workorders tailoring`. "
    index << "[Typed commands](../commands.md) covers starting, stopping and listing scripts.\n\n"
    scripts.group_by(&:section_label).sort_by { |label, list| [label == "Other scripts" ? 9999 : list.map { |s| s.section_order || 900 }.min, label] }.each do |label, list|
      index << "## #{label}\n\n| Script | Start with | What it does |\n|---|---|---|\n"
      list.sort_by { |s| s.id.downcase }.each do |script|
        index << "| [#{script.label}](#{script.id}.md) | `.#{script.id}` | #{cell(first_sentence(script_summary(script)))} |\n"
      end
      index << "\n"
    end
    File.write(File.join(dir, "README.md"), index)
  end

  # The left-hand list of the website: every chapter, every script by group,
  # every Studio page. The site's search reads this list to know what to index.
  # Root-anchored links: the site resolves page links against the page
  # being read (so ../studio/x.md inside scripts/ works) and leaves a link
  # that starts with / alone (2026-10-10).
  def write_sidebar(sections, scripts)
    side = +"- [GrayDR manual](/README.md)\n"
    side << "- [Getting started](/getting-started.md)\n"
    side << "- [The GrayDR window](/client.md)\n"
    side << "- [Typed commands](/commands.md)\n"
    side << "- [Configuration Studio](/studio.md)\n"
    side << "  - [Gear page](/studio.md#the-gear-page)\n"
    side << "  - [Master Train page](/studio.md#the-master-train-page)\n"
    side << "  - [Every settings page](/studio/README.md)\n"
    sections.each do |section|
      side << "    - [#{section.label}](/studio/#{section_file(section)})\n"
    end
    side << "- [Data Editor](/data-editor.md)\n"
    side << "  - [Map tab](/data-editor.md#map)\n"
    side << "  - [Mapping a new area](/data-editor.md#mapping-a-new-area)\n"
    side << "- [Account Board](/account-board.md)\n"
    side << "- [Scripts](/scripts/README.md)\n"
    scripts.group_by(&:section_label).sort_by { |label, list| [label == "Other scripts" ? 9999 : list.map { |s| s.section_order || 900 }.min, label] }.each do |label, list|
      side << "  - #{label}\n"
      list.sort_by { |s| s.id.downcase }.each do |script|
        side << "    - [#{script.label}](/scripts/#{script.id}.md)\n"
      end
    end
    File.write(File.join(@out, "_sidebar.md"), side)
  end

  def script_summary(script)
    hand = hand_text("scripts", script.id)
    if hand
      body = hand.sub(/\AGroup:.*\n/, "").strip
      return body unless body.empty?
    end
    script.description.to_s.empty? ? "No description yet." : script.description.to_s
  end

  def script_page(script, fields, section_of, hand)
    title = script.label.to_s.empty? ? script.id : script.label
    page = +"# #{title}\n\n"
    page << "Script name: `#{script.id}`"
    page << " (also starts as #{script.aliases.sort.map { |a| "`#{a}`" }.join(', ')})" unless script.aliases.empty?
    page << "\n\n"
    body = hand ? hand.sub(/\AGroup:.*\n/, "").strip : ""
    description = script.description.to_s.strip
    if !body.empty?
      page << body << "\n\n"
    elsif !description.empty?
      page << safe(description) << "\n\n"
    else
      page << "_No description yet._\n\n"
    end
    page << "## How to start it\n\n"
    # A hand page that shows the typing itself (a code block) says it
    # better than the sheet's one-line argument help.
    page << start_text(script, body.include?("```"))
    page << "## Settings\n\n"
    if fields.empty?
      page << "This script has no settings of its own. "
      page << "Shared pages such as [Character](../studio/character.md), [Magic](../studio/magic.md) and [Crafting](../studio/crafting.md) may still apply.\n"
    else
      fields.group_by { |f| section_of[f] }.sort_by { |s, _| s.order }.each do |section, list|
        page << "On the Configuration Studio page [#{section.label}](../studio/#{section_file(section)}):\n\n"
        page << field_table(list)
      end
    end
    page
  end

  def start_text(script, typing_shown = false)
    text = +""
    if typing_shown
      text << "Type `.#{script.id}` with the words shown above.\n\n"
      unless script.argument_choices.nil? || script.argument_choices.empty?
        text << "Words it understands: " << script.argument_choices.map { |c| "`#{c}`" }.join(", ") << ".\n\n"
      end
    elsif script.argument_help.to_s.strip.empty? && script.argument_choices.nil?
      text << "Type `.#{script.id}` in the game window.\n\n"
    else
      text << "Type `.#{script.id}` followed by the words it takes.\n\n"
      text << "#{safe(script.argument_help.strip)}\n\n" unless script.argument_help.to_s.strip.empty?
      unless script.argument_choices.nil? || script.argument_choices.empty?
        text << "Words it understands: " << script.argument_choices.map { |c| "`#{c}`" }.join(", ") << ".\n\n"
      end
    end
    unless typing_shown || script.argument_example.to_s.strip.empty?
      text << "Example:\n\n```\n.#{script.id} #{script.argument_example}\n```\n\n"
    end
    text << "In Master Train, pick **#{script.activity_label || script.label}** as the activity and put the same words in its Arguments box.\n\n" if script.has_sheet
    text
  end

  # Every page link becomes root-anchored (/studio/crafting.md). The website
  # resolves a relative link against the page being read and breaks on
  # ../ from a folder; GitHub and the site both honour a link from the root.
  def anchor_links
    Dir.glob(File.join(@out, "**", "*.md")).each do |path|
      next if File.basename(path) == "_sidebar.md"
      dir = File.dirname(path)
      text = File.read(path, encoding: "UTF-8")
      fixed = text.gsub(/\]\(([^)\s]+)\)/) do |whole|
        target = Regexp.last_match(1)
        next whole if target.start_with?("http", "#", "/", "mailto:")
        file, fragment = target.split("#", 2)
        absolute = File.expand_path(file, dir)
        relative = absolute.sub(/\A#{Regexp.escape(File.expand_path(@out))}/, "")
        "](#{relative}#{fragment ? '#' + fragment : ''})"
      end
      File.write(path, fixed) if fixed != text
    end
  end

  # ------------------------------------------------------------ search index
  #
  # The website's search reads search-index.json: one entry per setting (by
  # its label, landing on its table row), per script, and per heading of
  # every page. The stock search matched single words anywhere and could
  # only land on headings (Brachius 2026-10-10: "completely worthless").
  def write_search_index(sections, scripts)
    entries = []
    sections.each do |section|
      section.fields.each do |field|
        group = section.id == "crafting" ? crafting_group(field).last : nil
        crumb = ["Configuration Studio", section.label, group].compact.join(" › ")
        add_setting_entries(entries, field, "/studio/#{section_file(section)}", crumb)
      end
    end
    scripts.each do |script|
      names = [script.id, *script.aliases].map { |n| ".#{n}" }.join(" ")
      entries << { "kind" => "Script", "title" => script.label.to_s.empty? ? script.id : script.label,
                   "text" => "#{names}. #{plain(script_summary(script))} #{script.argument_help}".strip,
                   "path" => "/scripts/#{script.id}", "id" => "", "crumb" => "Scripts › #{script.section_label}" }
    end
    Dir.glob(File.join(@out, "**", "*.md")).sort.each do |path|
      next if File.basename(path) == "_sidebar.md"
      relative = path.sub(/\A#{Regexp.escape(File.expand_path(@out))}/, "").sub(/\.md\z/, "").sub(%r{/README\z}, "/")
      generated = relative.start_with?("/studio/", "/scripts/")
      page_title = nil
      heading = nil
      text = +""
      flush = lambda do
        next unless heading
        body = text.strip
        unless body.empty? && generated
          entries << { "kind" => page_title == heading ? "Page" : "Section", "title" => heading,
                       "text" => body[0, 400], "path" => relative,
                       "id" => page_title == heading ? "" : slug(heading),
                       "crumb" => page_title == heading ? "" : page_title.to_s }
        end
      end
      File.read(path, encoding: "UTF-8").each_line do |line|
        if (match = line.match(/\A(#+)\s+(.+?)\s*\z/))
          flush.call
          heading = plain(match[2])
          page_title ||= heading
          text = +""
        elsif line.start_with?("|")
          next if generated || line =~ /\A\|\s*-/
          text << plain(line.gsub("|", " ")) << " "
        else
          text << plain(line) << " "
        end
      end
      flush.call
    end
    File.write(File.join(@out, "search-index.json"), JSON.generate(entries))
  end

  def add_setting_entries(entries, field, path, crumb)
    entries << { "kind" => "Setting", "title" => field.label.to_s,
                 "text" => plain(describe(field))[0, 400], "path" => path,
                 "id" => setting_anchor(field), "crumb" => crumb }
    return unless field.type == "object" && field.properties.is_a?(Hash)
    field.properties.each do |key, raw|
      next unless raw.is_a?(Hash)
      child = yaml_field(raw.merge("id" => "#{field.id}.#{key}", "label" => raw["label"] || key), {})
      add_setting_entries(entries, child, path, "#{crumb} › #{field.label}")
    end
  end

  def setting_anchor(field)
    "setting-" + field.id.to_s.downcase.gsub(/[^a-z0-9]+/, "-")
  end

  # The website's own heading id rule, so a search result lands on it.
  def slug(text)
    text.to_s.downcase.strip.gsub(/[ -⁯⸀-⹿\\'!"#$%&()*+,.\/:;<=>?@\[\]^`{|}~]/, "").gsub(/\s/, "-")
  end

  def plain(text)
    text.to_s.gsub(/<[^>]+>/, "").gsub(/\[([^\]]+)\]\([^)]*\)/, '\1')
        .gsub(/[*_`]/, "").gsub("&lt;", "<").gsub("&gt;", ">").gsub("&nbsp;", " ")
        .gsub(/\s+/, " ").strip
  end

  # --------------------------------------------------------------- helpers

  def hand_text(kind, id)
    path = File.join(TEXT_ROOT, kind, "#{id}.md")
    File.exist?(path) ? File.read(path, encoding: "UTF-8") : nil
  end

  def section_file(section)
    "#{section.id.to_s.downcase.gsub(/[^a-z0-9]+/, '-')}.md"
  end

  def count_fields(fields)
    fields.sum { |f| 1 + (f.properties.is_a?(Hash) ? f.properties.size : 0) }
  end

  def first_sentence(text)
    sentence = text.to_s.strip.split(/(?<=[.!?])\s+/).first.to_s
    sentence.gsub(/\[([^\]]+)\]\([^)]*\)/, '\1')
  end

  def cell(text)
    safe(text).gsub(/\r?\n+/, " ").gsub("|", "\\|").strip
  end

  # GitHub strips anything that looks like a tag, so "<name>" in help text
  # would vanish from the page.
  def safe(text)
    text.to_s.gsub("<", "&lt;").gsub(">", "&gt;")
  end

  def normalize_type(type)
    case type.to_s
    when "list" then "array"
    when "string" then "text"
    when "choice" then "enum"
    when "" then "text"
    else type.to_s
    end
  end

  def normalize_choices(raw)
    Array(raw).map do |choice|
      choice.is_a?(Hash) ? { "value" => choice["value"].to_s, "label" => (choice["label"] || choice["value"]).to_s }
                         : { "value" => choice.to_s, "label" => choice.to_s }
    end
  end

  def cpp_type(name)
    { "Text" => "text", "Boolean" => "boolean", "Integer" => "integer",
      "Choice" => "enum", "Number" => "number" }.fetch(name.to_s, "text")
  end

  def cpp_scope(name)
    { "GlobalOnly" => "global", "CharacterOnly" => "character" }.fetch(name.to_s, "both")
  end

  def cpp_default(expression)
    expression = expression.to_s.strip
    return nil if expression.empty?
    return true if expression == "true"
    return false if expression == "false"
    return "" if expression == "QString()"
    return expression[/QStringLiteral\("([^"]*)"\)/, 1] if expression.include?("QStringLiteral")
    expression.sub(/\Aqint64\(/, "")[/-?\d+/]
  end

  # `name.member = QStringLiteral("a" "b");` with the literal possibly split
  # over several lines.
  def literal(block, member)
    match = block[/#{Regexp.escape(member)} =\s*(QStringLiteral\((?:\s*"(?:[^"\\]|\\.)*"\s*)+\))/m, 1]
    match ? join_literal(match) : nil
  end

  def join_literal(expression)
    expression.scan(/"((?:[^"\\]|\\.)*)"/).flatten.join.gsub('\\"', '"').gsub("\\n", " ")
  end

  # -------------------------------------------------------------- publish

  def publish
    unless Dir.exist?(File.join(@out, ".git"))
      puts "build-manual|push skipped|#{@out} is not a git repository"
      return
    end
    status, = Open3.capture2("git", "-C", @out, "status", "--porcelain")
    if status.strip.empty?
      puts "build-manual|push skipped|nothing changed"
      return
    end
    source_commit, = Open3.capture2("git", "-C", @source, "rev-parse", "--short", "HEAD")
    system("git", "-C", @out, "add", "-A") or abort "build-manual: git add failed"
    message = "Manual rebuilt from GrayDR #{source_commit.strip}"
    system("git", "-C", @out, "commit", "-q", "-m", message) or abort "build-manual: git commit failed"
    output, status = Open3.capture2e("git", "-C", @out, "push", "-q", "origin", "HEAD")
    if status.success?
      puts "build-manual|pushed|#{message}"
    else
      puts "build-manual|push failed|#{output.strip.lines.last.to_s.strip}|run `git push` in #{@out} once by hand"
    end
  end
end

if $PROGRAM_NAME == __FILE__
  options = { push: false }
  arguments = ARGV.dup
  until arguments.empty?
    case (word = arguments.shift)
    when "--out" then options[:out] = arguments.shift
    when "--source" then options[:source] = arguments.shift
    when "--push" then options[:push] = true
    else abort "build_manual.rb: unknown argument #{word.inspect}"
    end
  end
  ManualBuilder.new(**options).run
end
