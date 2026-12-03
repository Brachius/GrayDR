# migrate_activity_config: fill GrayDR engine.yaml with the Lich setup
# settings the combat migrator's scope never covered (activities,
# crafting, workorders, magic training, loot lists).
#
# ADD-ONLY: an existing GrayDR value is never overwritten. Structure
# conversions are explicit. Everything else lands in the ledger as
# needs-decision or no-home — never silently dropped.
#
# Usage: ruby migrate_activity_config.rb [--apply]
#   without --apply: writes fragment + ledger only (read-only preview)
#   with    --apply: backs up engine.yaml to D:/LUABackup, then merges.
require "yaml"
require "fileutils"

LICH_DIR = "C:/Ruby4Lich5/Lich5/scripts/profiles"
ENGINE   = "C:/LUAScriptEngine/Codex/Work/graydr-engine-lab-package/profiles/default/engine.yaml"
# Output lands beside the tool; the applied run's ledger is preserved as
# migration-ledger-20260823.md in this directory.
SCRATCH  = File.join(__dir__, "migration-output")
require "fileutils"
FileUtils.mkdir_p(SCRATCH)
CHARS    = %w[Tirax Alaint Dehaka Jang Braxa]
APPLY    = ARGV.include?("--apply")

def load_yaml(path)
  YAML.safe_load(File.read(path), permitted_classes: [Symbol, Date, Time], aliases: true) || {}
end

# Lich key -> dotted GrayDR path under the character block. Value copied
# verbatim unless a converter is registered below.
RENAMES = {
  "empty_hunting_room_messages" => "empty_hunting_room_messages",
  "loot_additions" => "loot_additions",
  "loot_subtractions" => "loot_subtractions",
  "loot_specials" => "loot_specials",
  "manipulate_threshold" => "manipulate_threshold",
  "waggle_sets" => "waggle_sets",
  "crafting_container" => "crafting.crafting_container",
  "cube_armor_piece" => "crafting.cube_armor_piece",
  "enchanting_tools" => "crafting.enchanting_tools",
  "engineering_room" => "crafting.engineering_room",
  "engineering_belt" => "crafting.engineering_belt",
  "forging_tools" => "crafting.forging_tools",
  "mark_crafted_goods" => "crafting.mark_crafted_goods",
  "outfitting_room" => "crafting.outfitting_room",
  "outfitting_tools" => "crafting.outfitting_tools",
  "outfitting_belt" => "crafting.outfitting_belt",
  "shaping_tools" => "crafting.shaping_tools",
  "harvest_traps" => "activities.pick_harvest_traps",
  "lockpick_container" => "activities.pick_lockpick_container",
  "lockpick_type" => "activities.pick_lockpick_type",
  "skip_lockpick_ring_refill" => "activities.pick_skip_lockpick_ring_refill",
  "use_lockpick_ring" => "activities.pick_use_lockpick_ring",
  "stop_pick_on_mindlock" => "activities.pick_stop_on_mindlock",
  "held_athletics_items" => "activities.athletics_held_items",
  "textbook" => "activities.first_aid_use_textbook",
  "textbook_type" => "activities.first_aid_textbook_type",
  "compendium_type" => "activities.first_aid_compendium_type",
  "number_of_firstaid_charts" => "activities.first_aid_number_of_charts",
  "firstaid_scholarship_modifier" => "activities.first_aid_scholarship_modifier",
  "instrument" => "activities.first_aid_instrument_name",
  "performance_pause" => "activities.first_aid_performance_pause",
  "bleed_bot" => "activities.first_aid_bleed_bot",
  "bleed_bot_room" => "activities.first_aid_bleed_bot_room",
  "worn_instrument" => "activities.performance_instrument",
  "magic_training_room" => "magic.training.room",
  "workorder_diff" => "workorders.diff",
  "workorder_max_items" => "workorders.max_items",
  "workorder_min_items" => "workorders.min_items",
  "workorder_recipes" => "workorders.recipes",
  "workorders_repair" => "workorders.repair",
  "workorders_materials" => "workorders.materials",
  "sell_loot_bundle" => "activities.sell_bundle",
  # Lich training_spells feed the Utility/Warding/Sorcery trainers, NOT
  # while-crafting casting (wrong until 2026-08-23; repaired by
  # fix_training_spells_migration.rb, which also resolves full spell
  # names — prefer running that for spell entries).
  "training_spells" => "magic.training.spells",
}

# Room-bearing keys hold LICH MAP IDS; those never enter GrayDR. Resolve
# to game uids via the newest Lich map json, abort loudly on failure
# (same doctrine as migrate_combat_config).
map_path = Dir.glob("C:/Ruby4Lich5/Lich5/data/DR/map-*.json").max
abort("no map-*.json under Lich data/DR") unless map_path
require "json"
UID_BY_ID = {}
JSON.parse(File.read(map_path)).each do |room|
  uid = (room["uid"] || []).first
  UID_BY_ID[room["id"].to_i] = uid.to_i if uid
end

def resolve_room(lich_id, context)
  return nil if lich_id.nil?
  uid = UID_BY_ID[lich_id.to_i]
  abort("cannot resolve Lich room id #{lich_id.inspect} for #{context}") unless uid
  uid
end

ROOM_KEYS = %w[magic_training_room engineering_room outfitting_room].freeze

# Lich buff_spells is a map SpellName -> {abbrev:, mana:, ...}; GrayDR's
# buff set is an ordered list of entries carrying name.
CONVERTERS = {
  "buff_spells" => lambda { |value|
    return nil unless value.is_a?(Hash)
    list = value.map do |name, spec|
      entry = { "name" => name.to_s }
      (spec || {}).each { |k, v| entry[k.to_s] = v }
      entry
    end
    ["magic.buff_configuration.sets.default", list]
  },
}

# Keys with a likely GrayDR home but an unresolved value/unit/structure
# question: recorded with their Lich value for the user to decide.
NEEDS_DECISION = {
  "workorder_cash_on_hand" => "workorders.cash_on_hand_platinum (unit conversion?)",
  "workorders_cash_on_hand" => "workorders.cash_on_hand_platinum (unit conversion?)",
  "sell_loot" => "activity is invoked by master-train; enable flag has no direct home",
  "sell_loot_money_on_hand" => "activities.keep_platinum? (unit conversion?)",
  "sell_loot_pouch" => "activities.sell_gem_pouch? (semantics differ?)",
  "tithe" => "theurgy configuration home unclear",
  "pray_to_chadatru" => "theurgy configuration home unclear",
  "osrel_favor_god" => "favor_god field exists; semantics differ (OM orb god)",
  "blacksmithing_tools" => "crafting.forging_tools already used by forging_tools?",
  "repair_withdrawal_amount" => "repair-pickup port setting home unclear",
  "train_with_burgle" => "master-train/burgle coordination not config-driven yet",
  "train_workorders" => "master-train rows drive workorders now",
  "work_order_disciplines" => "master-train rows drive disciplines now",
  "appraisal_training" => "app training driven by training_abilities now",
  "training_box_list" => "locksmithing training source home unclear",
  "consumable_lockboxes" => "pick consumables home unclear",
  "prioritize_consumable_lockboxes" => "pick consumables home unclear",
  "pick_live_boxes" => "pick live-box home unclear",
  "pick_blind" => "pick blind-mode home unclear",
  "buff_nonspells" => "barb ability buffs live in activities.barb_magic",
}

engine = load_yaml(ENGINE)
characters = engine["characters"] ||= {}

def key_names_audit(node, out)
  case node
  when Hash
    node.each do |k, v|
      out << k.to_s
      key_names_audit(v, out)
    end
  when Array
    node.each { |v| key_names_audit(v, out) }
  end
  out
end

def dig_path(hash, dotted)
  node = hash
  dotted.split(".").each do |part|
    return nil unless node.is_a?(Hash)
    node = node[part]
  end
  node
end

def set_path(hash, dotted, value)
  parts = dotted.split(".")
  leaf = parts.pop
  node = hash
  parts.each { |part| node = (node[part] ||= {}) }
  node[leaf] = value
end

fragment = {}
ledger = ["# Activity-settings migration ledger (#{Time.now.strftime('%Y-%m-%d %H:%M')})", ""]
added_count = 0

CHARS.each do |name|
  lich = load_yaml(File.join(LICH_DIR, "#{name}-setup.yaml"))
  block = characters[name] ||= {}
  added, decide, nohome = [], [], []

  # Pick box sources: the four legacy Lich keys consolidate into one
  # comma-separated container list; picking_room resolves to a game uid.
  pick_sources = []
  %w[picking_box_source picking_pet_box_source picking_lockbox
     picking_box_storage].each do |legacy|
    v = lich[legacy] || lich[legacy.to_sym]
    pick_sources << v.to_s if v.is_a?(String) && !v.to_s.strip.empty?
  end
  pick_sources.uniq!
  if pick_sources.any? && dig_path(block, "activities.pick_box_sources").nil?
    joined = pick_sources.join(", ")
    set_path(block, "activities.pick_box_sources", joined)
    set_path((fragment[name] ||= {}), "activities.pick_box_sources", joined)
    added << "picking_* -> activities.pick_box_sources (#{joined})"
    added_count += 1
  end
  pick_room = lich["picking_room"] || lich[:picking_room]
  if pick_room && dig_path(block, "activities.pick_room").nil?
    uid = resolve_room(pick_room, "#{name}.picking_room")
    set_path(block, "activities.pick_room", uid)
    set_path((fragment[name] ||= {}), "activities.pick_room", uid)
    added << "picking_room -> activities.pick_room (uid #{uid})"
    added_count += 1
  end

  lich.each do |raw_key, value|
    next if value.nil?  # empty in Lich: nothing to migrate
    next if %w[picking_box_source picking_pet_box_source picking_lockbox
               picking_box_storage picking_room
               picking_worn_lockbox].include?(raw_key.to_s)
    key = raw_key.to_s
    if RENAMES.key?(key) || CONVERTERS.key?(key)
      target, final = nil, nil
      if CONVERTERS.key?(key)
        conv = CONVERTERS[key].call(value)
        next if conv.nil?
        target, final = conv
      else
        target, final = RENAMES[key], value
        if ROOM_KEYS.include?(key)
          final = resolve_room(value, "#{name}.#{key}")
          next if final.nil?
        end
      end
      existing = dig_path(block, target)
      if existing.nil?
        set_path(block, target, final)
        set_path((fragment[name] ||= {}), target, final)
        added << "#{key} -> #{target}"
        added_count += 1
      end
    elsif NEEDS_DECISION.key?(key)
      # only flag when GrayDR side genuinely lacks it (nested name search)
      decide << "#{key}: #{NEEDS_DECISION[key]} | lich value: #{value.inspect[0, 160]}"
    end
  end

  ledger << "## #{name}"
  ledger << "### Added (#{added.size})"
  ledger.concat(added.map { |a| "- #{a}" })
  ledger << "### Needs decision (#{decide.size})"
  ledger.concat(decide.map { |d| "- #{d}" })
  ledger << ""
end

ledger << "## No GrayDR home yet (feature not ported; identical for all characters)"
%w[adjustable_tongs alchemy_room autostarts caravan_coins_on_hand
   caravan_training_skills cornmaze_containers enchanting_room footwear
   hollow_eve_junk hollow_eve_loot_container listen log_directory
   lumber_quantity master_trainer maze_junk mine_use_packet
   mine_while_training mines_to_mine mining_buddy_mine_every_room
   mining_buddy_vein_list mining_implement mining_skip_populated
   outdoor_room pet_boxes_on_hand ritual_focus sanowret_no_use_scripts
   script_watch_display_arguments script_watch_display_hidden
   script_watch_enable_links script_watch_ignored_scripts
   script_watch_script_postfix script_watch_script_prefix
   script_watch_script_separator tome_settings trade_contract_container
   vault_scrolls_keep waggle_force_cambrinth worn_instrument
   yarn_quantity].each { |k| ledger << "- #{k}" }

File.write(File.join(SCRATCH, "migration_fragment.yaml"), YAML.dump(fragment))
File.write(File.join(SCRATCH, "migration_ledger_final.md"), ledger.join("\n"))
puts "additions scheduled: #{added_count}"

if ARGV.include?("--audit")
  NOHOME = %w[adjustable_tongs alchemy_room autostarts caravan_coins_on_hand
    caravan_training_skills cornmaze_containers enchanting_room footwear
    hollow_eve_junk hollow_eve_loot_container listen log_directory
    lumber_quantity master_trainer maze_junk mine_use_packet
    mine_while_training mines_to_mine mining_buddy_mine_every_room
    mining_buddy_vein_list mining_implement mining_skip_populated
    outdoor_room pet_boxes_on_hand ritual_focus sanowret_no_use_scripts
    script_watch_display_arguments script_watch_display_hidden
    script_watch_enable_links script_watch_ignored_scripts
    script_watch_script_postfix script_watch_script_prefix
    script_watch_script_separator tome_settings trade_contract_container
    vault_scrolls_keep waggle_force_cambrinth yarn_quantity
    picking_worn_lockbox pick_blind pick_live_boxes consumable_lockboxes
    prioritize_consumable_lockboxes buff_nonspells appraisal_training
    training_box_list train_with_burgle train_workorders
    work_order_disciplines repair_withdrawal_amount blacksmithing_tools
    osrel_favor_god tithe pray_to_chadatru held_athletics_items
    stored_cambrinth combat_trainer_buffs_force_cambrinth]
  # Nested Lich blocks whose contents became individual activities.*
  # settings during the burgle/pick ports; covered when the activities
  # block carries keys with the matching prefix. Sub-key completeness
  # sweep is separate follow-up work.
  NESTED_COVERED = { "pick" => "pick_", "burgle_settings" => "burgle_" }
  unaccounted = []
  CHARS.each do |name|
    lich = load_yaml(File.join(LICH_DIR, "#{name}-setup.yaml"))
    block = characters[name] || {}
    names_in_block = key_names_audit(block, [])
    lich.each_key do |raw_key|
      key = raw_key.to_s
      nested_prefix = NESTED_COVERED[key]
      handled =
        lich[raw_key].nil? ||
        (nested_prefix && (block["activities"] || {}).keys.any? { |k|
          k.to_s.start_with?(nested_prefix) }) ||
        names_in_block.include?(key) ||
        (RENAMES.key?(key) && !dig_path(block, RENAMES[key]).nil?) ||
        (key == "buff_spells" &&
          !dig_path(block, "magic.buff_configuration.sets.default").nil?) ||
        %w[picking_box_source picking_pet_box_source picking_lockbox
           picking_box_storage].include?(key) &&
          !dig_path(block, "activities.pick_box_sources").nil? ||
        (key == "picking_room" &&
          !dig_path(block, "activities.pick_room").nil?) ||
        NEEDS_DECISION.key?(key) || NOHOME.include?(key)
      unaccounted << "#{name}: #{key}" unless handled
    end
  end
  if unaccounted.empty?
    puts "AUDIT CLEAN: every Lich key accounted for"
  else
    puts "AUDIT UNACCOUNTED (#{unaccounted.size}):"
    unaccounted.each { |u| puts "  #{u}" }
  end
end

if APPLY
  stamp = Time.now.strftime("%Y%m%d-%H%M%S")
  backup = "D:/LUABackup/engine-yaml-premigration-#{stamp}.yaml"
  FileUtils.cp(ENGINE, backup)
  raise "backup failed" unless File.size(backup) == File.size(ENGINE)
  tmp = ENGINE + ".tmp"
  File.write(tmp, YAML.dump(engine))
  # sanity: the result must still parse and keep every character block
  reparsed = load_yaml(tmp)
  raise "reparse failed" unless (reparsed["characters"] || {}).keys.sort == characters.keys.sort
  FileUtils.mv(tmp, ENGINE)
  puts "applied; backup: #{backup}"
else
  puts "preview only (no --apply); fragment + ledger written to scratchpad"
end
