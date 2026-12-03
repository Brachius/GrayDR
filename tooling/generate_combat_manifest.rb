# frozen_string_literal: true

# Generates Configuration Studio presentation for the exact configuration
# surface consumed by the GrayDR combat port. Lich's base-help.yaml is the
# primary explanation source; adjacent base.yaml comments are the fallback.

require "yaml"

root = File.expand_path("../graydr-engine-lab-source", __dir__)
scripts_root = File.join(root, "deploy", "common", "scripts")
combat_runtime = File.read(
  File.join(scripts_root, "lib", "64-combat-processes.lua"),
)
ability_match = combat_runtime.match(
  /processes\.TRAINING_ABILITY_NAMES\s*=\s*\{(.*?)^\}/m,
)
abort("TRAINING_ABILITY_NAMES not found") unless ability_match
training_ability_names = ability_match[1].scan(/"([^"]+)"/).flatten
abort("TRAINING_ABILITY_NAMES is empty") if training_ability_names.empty?
lich = ENV.fetch("GRAYDR_LICH_ROOT", "C:/Ruby4Lich5/Lich5")
migration = File.read(File.join(__dir__, "migrate_combat_config.rb"))
keys_match = migration.match(/COMBAT_KEYS = %w\[(.*?)\]/m)
abort("COMBAT_KEYS not found") unless keys_match
keys = keys_match[1].split
# A setting already owned by a more focused manifest keeps that manifest's
# editor and help. The combat catalog must not register a duplicate field.
owned_elsewhere = Dir.glob(File.join(scripts_root, "**", "*.manifest.yaml"))
  .reject { |path| File.basename(path) == "combat-trainer.manifest.yaml" }
  .flat_map do |path|
    document = YAML.unsafe_load_file(path) || {}
    Array(document["fields"]).filter_map do |field|
      field["id"] if field.is_a?(Hash)
    end
  end
keys -= owned_elsewhere
# Gear owns a dedicated Studio page and built-in nested schema. Registering
# the old combat `gear` root would overlap those nested field paths.
keys -= ["gear"]
profiles = File.join(lich, "scripts", "profiles")
base_path = File.join(profiles, "base.yaml")
help_path = File.join(lich, "scripts", "data", "base-help.yaml")
base = YAML.unsafe_load_file(base_path) || {}
base_empty_path = File.join(profiles, "base-empty.yaml")
base_empty = File.exist?(base_empty_path) ? YAML.unsafe_load_file(base_empty_path) : {}
if base_empty.is_a?(Hash)
  base_empty = base_empty["empty_values"] || base_empty["global"] || base_empty
end
help_data = YAML.unsafe_load_file(help_path) || {}
help_overrides_path = File.join(__dir__, "combat-help.yaml")
help_overrides = File.exist?(help_overrides_path) ? (YAML.safe_load(File.read(help_overrides_path, encoding: "UTF-8")) || {}) : {}
character_data = Dir.glob(File.join(profiles, "*-setup.yaml")).map do |path|
  YAML.unsafe_load_file(path) || {}
end

comments = {}
pending = []
File.foreach(base_path) do |line|
  if line =~ /^#\s?(.*)$/
    text = Regexp.last_match(1).strip
    pending << text unless text.empty?
    next
  end
  if line.strip.empty?
    pending = [] if pending.length > 12
    next
  end
  if line =~ /^([A-Za-z_][\w]*):(?:.*?)(?:\s+#\s*(.*))?$/
    key = Regexp.last_match(1)
    inline = Regexp.last_match(2).to_s.strip
    useful = pending.reject do |text|
      text.start_with?("==", "http", "See http", "see http")
    end
    useful << inline unless inline.empty?
    comments[key] = useful.join(" ").gsub(/\s+/, " ").strip
    pending = []
  else
    pending = [] unless line.start_with?(" ")
  end
end

guilds = lambda do |key|
  case key
  when "aura_frequency", "avtalia_array", "tessera_mindstates" then ["Trader"]
  when "pounce_on_cooldown", "pounce_to_engage" then ["Ranger"]
  when "khri_adaptation", "kneel_khri", "backstab", "backstab_past_mindlock" then ["Thief"]
  when /\A(?:barb_|flame_)/, "use_barb_combos", "war_stomp_on_cooldown",
       "stomp_to_engage", "warhorn", "warhorn_cooldown", "roar_helm_noun"
    ["Barbarian"]
  when "battle_cries", "battle_cry_cycle", "battle_cry_cooldown"
    ["Barbarian", "Bard"]
  when /\Apaladin_/ then ["Paladin"]
  when /\A(?:empath_|manipulate_)/, "permashocked" then ["Empath"]
  when /\Anecro_/, "necromancer_healing", "thanatology", "dissect_and_butcher",
       "zombie", "bonebug" then ["Necromancer"]
  when "astrology_prediction_skills", "have_telescope", /\Atelescope_/,
       "tk_ammo", "sliver_recast_delay" then ["Moon Mage"]
  when "theurgy_supply_container", "prayer_mat", "prayer_mat_container",
       "last_rites" then ["Cleric"]
  else []
  end
end

shape = lambda do |value|
  case value
  when TrueClass, FalseClass then { "type" => "boolean" }
  when Integer then { "type" => "integer" }
  when Float then { "type" => "number" }
  when Array then { "type" => "array", "items" => { "type" => "any" } }
  when Hash then { "type" => "map", "values" => { "type" => "any" } }
  else { "type" => "text" }
  end
end

type_overrides = {
  # Nil in Lich's base profile, but the setting is explicitly a number of
  # seconds when enabled (base.yaml comment).
  "aura_frequency" => { "type" => "integer" },
  "training_abilities" => {
    "type" => "array",
    "items" => {
      "type" => "object",
      "properties" => {
        "name" => {
          "type" => "enum", "label" => "Ability", "required" => true,
          "choices" => training_ability_names,
        },
        "cooldown" => {
          "type" => "integer", "label" => "Cooldown seconds", "minimum" => 0,
        },
        "check" => { "type" => "any", "label" => "Training skill check" },
      },
    },
  },
}

fields = keys.each_with_index.map do |key, index|
  value = ([base[key], base_empty[key]] + character_data.map { |data| data[key] })
          .find { |candidate| !candidate.nil? }
  help_entry = help_data[key]
  help_text = help_entry.is_a?(Hash) ? help_entry["description"].to_s.strip : ""
  help_text = comments[key].to_s if help_text.empty?
  if key == "training_abilities"
    help_text = "Ordered in-combat training abilities. Choose the exact runtime ability name, then keep its cooldown and optional skill check on the same row."
  end
  label = key.tr("_", " ").sub(/\A./) { |letter| letter.upcase }
  help_text = "Controls #{label.downcase} behavior in Combat Trainer." if help_text.empty?
  # Plain-language help written for the Studio and the manual wins over
  # Lich's yaml comments (combat-help.yaml, Brachius 2026-10-10).
  help_text = help_overrides[key] if help_overrides.key?(key)
  field = {
    "id" => key,
    "label" => label,
    "help" => help_text,
    "scope" => "both",
    "field_order" => index + 1,
  }.merge(type_overrides.fetch(key, shape.call(value)))
  applicable = guilds.call(key)
  field["guilds"] = applicable unless applicable.empty?
  field
end

document = {
  "manifest_version" => 1,
  "script" => {
    "id" => "combat-trainer",
    "label" => "Combat Trainer",
    "description" => "Lich combat-trainer port — weapon, armor, magic, and hunting training in combat.",
    "section" => "combat",
    "section_label" => "Combat",
    "section_order" => 70,
  },
  "fields" => fields,
}

target = File.join(scripts_root, "combat-trainer.manifest.yaml")
File.write(target, <<~HEADER + YAML.dump(document).sub(/\A---\s*\n/, ""))
  # Generated by graydr-engine-lab-tooling/generate_combat_manifest.rb.
  # Lich base-help.yaml and base.yaml comments are presentation evidence;
  # runtime behavior remains in the native Lua combat port.
HEADER
puts "combat-manifest|fields=#{fields.size}|described=#{fields.count { |f| !f['help'].start_with?('Controls ') }}|target=#{target}"
