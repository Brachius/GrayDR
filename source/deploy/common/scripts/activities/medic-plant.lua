-- medic-plant -- maintain and fully drain an Empath's bonded vela'tohr plant.

local context = ... or {}
local support = dr.activity_support
local EV = "Embrace of the Vela'Tohr"
local PASSIVE_POLL_MS = 5000
local PASSIVE_TIMEOUT_SECONDS = 120
local FOC_COOLDOWN_SECONDS = 60
local MAX_RECAST_RETRIES = 3
local DISPOSE_SUCCESS = "(?i)^You drop|^You put"
  .. "|^You spread .* on the ground|smashing it to bits"
  .. "|^As you open your hand to release the"
  .. "|^You toss .* at the domesticated gelapod"
  .. "|^You feed .* to the domesticated gelapod"
local DISPOSE_FAILURE = "(?i)^What were you referring to|^I could not find"
  .. "|aren't holding that|should be holding that first|No littering"
  .. "|^Where do you want to put that|^You can't put that there"
  .. "|^The domesticated gelapod glances warily at"
  .. "|^You should empty it out, first\\."
local DISPOSE_RETRY = "(?i)^If you still wish to drop it|would damage it"
  .. "|^Something appears different about|perhaps try doing that again"
local TRASHCAN_VERB = "(?i)^You drum your fingers|^You pull a lever"
  .. "|^You poke your finger around"

local PORTED = {
  Alaint = {
    guild = "Empath",
    room = 2014200, healing_room = 2034108,
    patients = { "Jang", "Brachius", "Tirax", "Dehaka", "Braxa" },
    plant_waggle_set = "medic_plant",
    healing_waggle_set = "medic_check",
    recovery_waggle_set = "medic_recovery", plant_recast_roisaen = 20,
    plant_max_health_score = 250, plant_resume_health_score = 100,
    plant_foc_health_score = 250, plant_min_vitality_percent = 70,
    mana_threshold = 40,
    cast = {
      cambrinth = "cambrinth prism", cambrinth_cap = 108,
      stored_cambrinth = false, cambrinth_invoke_exact_amount = true,
      waggle_force_cambrinth = true,
    },
  },
}

local PORTED_HEALME = {
  Alaint = {
    health_threshold = 60,
    severity_threshold = 0,
    max_wounds_to_tend_while_prep_spells = 1,
    max_wounds_to_heal_between_perceives = 3,
    spells = {
      ["Heal Wounds"] = { name = "Heal Wounds", mana = 50,
        cambrinth = { 49 } },
      ["Heal Scars"] = { name = "Heal Scars", mana = 50,
        cambrinth = { 49 } },
      ["Vitality Healing"] = { name = "Vitality Healing", mana = 50,
        cambrinth = { 49 } },
    },
    cast = {
      cambrinth = "cambrinth prism", cambrinth_cap = 108,
      stored_cambrinth = false, cambrinth_invoke_exact_amount = true,
      waggle_force_cambrinth = true,
    },
  },
}

local function usage()
  dr.log("SCRIPT SUMMARY: Maintain and fully drain the Empath's medic-room vela'tohr plant.")
  dr.log("  medic-plant [room=<uid>] [set=<name>] [healing-set=<name>]")
  dr.log("              [recovery-set=<name>] [recast=<n>] [max-score=<n>]")
  dr.log("              [resume-score=<n>] [foc-score=<n>] [min-vitality=<n>]")
  dr.log("              [keep-regen] [once] [debug]")
end

local function parse_arguments()
  local parsed = { once = false, debug = false, keep_regen = false }
  local names = {
    room = "room", set = "set", ["healing-set"] = "healing_set",
    ["recovery-set"] = "recovery_set", recast = "recast",
    ["max-score"] = "max_score", ["resume-score"] = "resume_score",
    ["foc-score"] = "foc_score", ["min-vitality"] = "min_vitality",
  }
  for _, raw in ipairs(support.argv(context)) do
    local value = tostring(raw)
    local lower = string.lower(value)
    if lower == "once" then
      parsed.once = true
    elseif lower == "debug" then
      parsed.debug = true
    elseif lower == "keep-regen" then
      parsed.keep_regen = true
    elseif lower == "help" or lower == "h" or lower == "?" then
      usage()
      return nil, true
    else
      local pair = dr.captures("^([A-Za-z-]+)=([A-Za-z0-9_-]+)$", value)
      local field = pair and names[string.lower(pair[2])] or nil
      if not field or parsed[field] ~= nil then
        dr.log("***ERROR*** Invalid medic-plant argument: " .. value)
        usage()
        return nil, true
      end
      parsed[field] = pair[3]
    end
  end
  return parsed, false
end

local arguments, help_only = parse_arguments()
if help_only then return { ok = true, status = "help" } end

local character = dr.character()
local raw_config = dr.configuration.activity("activities.medic_check", PORTED)
local healme_config = dr.configuration.activity(
  "activities.healme", PORTED_HEALME)
local buff_config = select(1, dr.configuration.buff_configuration())
if not raw_config or not healme_config or not buff_config then
  return { ok = false, status = "not_configured",
           error = "no medic-plant configuration for " .. tostring(character) }
end
if type(raw_config.cast) ~= "table" or type(healme_config.spells) ~= "table"
    or type(healme_config.cast) ~= "table" then
  error("medic-plant requires Medic cast and Healme spell/cast configuration", 0)
end
if type(buff_config.sets) ~= "table" then
  error("magic.buff_configuration.sets must be a configuration object", 0)
end

local function numeric(value, fallback)
  local result = tonumber(value)
  return result ~= nil and math.floor(result) or fallback
end

local healme_spells = {}
local configured_healme_spells = healme_config.spells
if #configured_healme_spells > 0 then
  for _, definition in ipairs(configured_healme_spells) do
    if type(definition) ~= "table" then
      error("activities.healme.spells entries must be objects", 0)
    end
    local name = dr.configuration.text(definition.name)
    if name == "" then error("a Healme spell name cannot be blank", 0) end
    healme_spells[name] = definition
  end
else
  for key, definition in pairs(configured_healme_spells) do
    if type(definition) ~= "table" then
      error("activities.healme.spells entries must be objects", 0)
    end
    local name = dr.configuration.text(definition.name or key)
    if name == "" then error("a Healme spell name cannot be blank", 0) end
    healme_spells[name] = definition
  end
end
if next(healme_spells) == nil then
  error("activities.healme.spells cannot be empty", 0)
end

local healme = {
  health_threshold = numeric(healme_config.health_threshold, 60),
  max_tend_during_prep = numeric(
    healme_config.max_wounds_to_tend_while_prep_spells, 1),
  max_heal_between_perceives = numeric(
    healme_config.max_wounds_to_heal_between_perceives, 3),
  spells = healme_spells,
  cast = dr.configuration.apply_magic_cast_settings(healme_config.cast),
}
if healme.health_threshold < 0 or healme.health_threshold > 100
    or healme.max_tend_during_prep < 0
    or healme.max_heal_between_perceives < 1 then
  error("activities.healme thresholds are outside their allowed ranges", 0)
end

-- The plant room: the room= word, else the Healing page's "Empath plant
-- room" (shared with medic-check and hospital-heal; Brachius 2026-10-11), else
-- the old activities.medic_check.room.
local function shared_plant_room()
  local text = tostring(support.setting("activities.empath_plant_room", "") or "")
  if dr.match("^\\s*$", text) then return nil end
  local room, why = support.resolve_room(text)
  if not room then
    error("Empath plant room '" .. text .. "' does not resolve: " .. tostring(why), 0)
  end
  return room
end
local config = {
  guild = dr.configuration.text(raw_config.guild),
  room = numeric(arguments.room, shared_plant_room() or numeric(raw_config.room, nil)),
  healing_room = numeric(raw_config.healing_room, nil),
  plant_set = arguments.set
    or dr.configuration.text(raw_config.plant_waggle_set),
  healing_set = arguments.healing_set
    or dr.configuration.text(raw_config.healing_waggle_set),
  recovery_set = arguments.recovery_set
    or dr.configuration.text(raw_config.recovery_waggle_set),
  recast = numeric(arguments.recast,
    numeric(raw_config.plant_recast_roisaen, 5)),
  max_score = numeric(arguments.max_score,
    numeric(raw_config.plant_max_health_score, 250)),
  resume_score = numeric(arguments.resume_score,
    numeric(raw_config.plant_resume_health_score, 100)),
  foc_score = numeric(arguments.foc_score,
    numeric(raw_config.plant_foc_health_score, 250)),
  min_vitality = numeric(arguments.min_vitality,
    numeric(raw_config.plant_min_vitality_percent, 70)),
  mana_threshold = numeric(raw_config.mana_threshold, 40),
  cast = dr.configuration.apply_magic_cast_settings(raw_config.cast),
  healme = healme,
  once = arguments.once, debug = arguments.debug,
  keep_regen = arguments.keep_regen,
  worn_trashcan = tostring(support.setting(
    "character.trash_container",
    support.setting("activities.tendme_worn_trashcan", "")) or ""),
  worn_trashcan_verb = tostring(support.setting(
    "character.trash_container_verb",
    support.setting("activities.tendme_worn_trashcan_verb", "")) or ""),
}
if config.worn_trashcan == "" then
  config.worn_trashcan = tostring(support.setting(
    "activities.tendme_worn_trashcan", "") or "")
end
if config.worn_trashcan_verb == "" then
  config.worn_trashcan_verb = tostring(support.setting(
    "activities.tendme_worn_trashcan_verb", "") or "")
end
config.plant_waggle = buff_config.sets[config.plant_set]
config.healing_waggle = buff_config.sets[config.healing_set]
config.recovery_waggle = buff_config.sets[config.recovery_set]

local runtime = {
  regenerate_active_at_start = dr.spells.active()["Regenerate"] ~= nil,
  cleaned = false, last_foc_attempt = nil, hug_count = 0,
  recast_count = 0, plant_noun = nil,
  ev_duration = nil, ev_observed_at = nil,
}

local function debug(text)
  if config.debug then dr.log("[medic-plant debug] " .. tostring(text)) end
end

local function set_has(set, wanted)
  for _, entry in ipairs(set or {}) do
    if type(entry) == "table" and entry.name == wanted then return true end
  end
  return false
end

local function validate()
  if config.guild ~= "Empath" then error("medic-plant requires an Empath.", 0) end
  if not config.room or config.room <= 0 then
    error("Set activities.medic_check.room to a positive GrayDR room UID.", 0)
  end
  if not config.healing_room or config.healing_room <= 0 then
    error("Set activities.medic_check.healing_room to a positive GrayDR room UID.", 0)
  end
  if type(config.plant_set) ~= "string" or config.plant_set == "" then
    error("Set activities.medic_check.plant_waggle_set.", 0)
  end
  if type(config.healing_set) ~= "string" or config.healing_set == "" then
    error("Set activities.medic_check.healing_waggle_set.", 0)
  end
  if type(config.recovery_set) ~= "string" or config.recovery_set == "" then
    error("Set activities.medic_check.recovery_waggle_set.", 0)
  end
  if config.recast <= 0 then
    error("plant_recast_roisaen must be a positive integer.", 0)
  end
  if config.max_score <= 0 then
    error("plant_max_health_score must be a positive integer.", 0)
  end
  if config.resume_score < 0 or config.resume_score > config.max_score then
    error("plant_resume_health_score must be between zero and plant_max_health_score.", 0)
  end
  if config.foc_score <= 0 then
    error("plant_foc_health_score must be positive.", 0)
  end
  if config.min_vitality < 1 or config.min_vitality > 100 then
    error("plant_min_vitality_percent must be between 1 and 100.", 0)
  end
  if config.mana_threshold < 0 or config.mana_threshold > 100 then
    error("mana_threshold must be between 0 and 100.", 0)
  end
  if type(config.plant_waggle) ~= "table" then
    error("Waggle set '" .. config.plant_set .. "' does not exist.", 0)
  end
  if type(config.healing_waggle) ~= "table" then
    error("Waggle set '" .. config.healing_set .. "' does not exist.", 0)
  end
  if type(config.recovery_waggle) ~= "table" then
    error("Waggle set '" .. config.recovery_set .. "' does not exist.", 0)
  end
  if not set_has(config.plant_waggle, EV) then
    error("Waggle set '" .. config.plant_set .. "' must contain '" .. EV .. "'.", 0)
  end
  for _, name in ipairs({ "Heal", "Regenerate" }) do
    if not set_has(config.healing_waggle, name) then
      error("Waggle set '" .. config.healing_set .. "' is missing: " .. name .. ".", 0)
    end
  end
  if not set_has(config.recovery_waggle, "Fountain of Creation") then
    error("Waggle set '" .. config.recovery_set
          .. "' must contain Fountain of Creation.", 0)
  end
end

local function vitality()
  return tonumber(dr.vital("health")) or 100
end

local function health_score(health)
  return tonumber((health or dr.health.check()).score) or 0
end

local function bleeding(health)
  for _, wound in ipairs((health or {}).bleeders or {}) do
    local rate = tostring(wound.rate or "")
    -- DRCH::Wound#bleeding? treats every observed rate except the exact
    -- fully-tended marker as active bleeding, including clotted wounds.
    if rate ~= "" and rate ~= "(tended)" then return true end
  end
  return false
end

local function active()
  return dr.spells.active()
end

local function wait_for_medic_mana()
  while (tonumber(dr.vital("mana")) or 100) < config.mana_threshold do
    debug("waiting on mana over " .. config.mana_threshold
          .. "; medic casting ignores concentration")
    dr.wait_ms(5000)
  end
end

local function cast_set(set, force)
  for _, spell in ipairs(set) do
    if force or active()[spell.name] == nil then
      wait_for_medic_mana()
      local ok, why = dr.spells.cast(spell, config.cast)
      if not ok then debug(spell.name .. " did not cast: " .. tostring(why)) end
    end
  end
end

local function ensure_healing_spells()
  if active()["Heal"] and active()["Regenerate"] then return end
  debug("maintaining healing spells without the global concentration gate")
  cast_set(config.healing_waggle, false)
end

local function copy_spell(spell)
  local result = {}
  for key, value in pairs(spell or {}) do
    if type(value) == "table" then
      local list = {}
      for index, child in ipairs(value) do list[index] = child end
      result[key] = list
    else
      result[key] = value
    end
  end
  return result
end

local function wound_key(wound)
  return tostring(wound.body_part or "") .. "|"
    .. (wound.internal and "internal" or "external") .. "|"
    .. (wound.scar and "scar" or "wound")
end

local function prioritized_wounds(wounds)
  local ordered = {}
  for index, wound in ipairs(wounds or {}) do
    local priority = tonumber(wound.severity) or 0
    if wound.scar then
      for _, other in ipairs(wounds or {}) do
        if not other.scar and other.body_part == wound.body_part
            and other.internal == wound.internal
            and priority + (tonumber(other.severity) or 0) > 10 then
          priority = math.max(priority, (tonumber(other.severity) or 0) + 1)
        end
      end
    end
    ordered[#ordered + 1] = { wound = wound, priority = priority, index = index }
  end
  table.sort(ordered, function(left, right)
    if left.priority ~= right.priority then return left.priority > right.priority end
    return left.index < right.index
  end)
  local result = {}
  for _, entry in ipairs(ordered) do result[#result + 1] = entry.wound end
  return result
end

local function split_body_parts(text)
  local normalized = tostring(text or "")
  local pieces = {}
  local cursor = 1
  while true do
    local first, last = string.find(normalized, " and ", cursor, true)
    if not first then
      pieces[#pieces + 1] = string.sub(normalized, cursor)
      break
    end
    pieces[#pieces + 1] = string.sub(normalized, cursor, first - 1)
    cursor = last + 1
  end
  local result = {}
  for _, piece in ipairs(pieces) do
    local part_cursor = 1
    while true do
      local comma = string.find(piece, ",", part_cursor, true)
      local raw = comma and string.sub(piece, part_cursor, comma - 1)
        or string.sub(piece, part_cursor)
      local trimmed = dr.captures("^\\s*(.*?)\\s*$", raw)
      if trimmed and trimmed[2] ~= "" then
        result[#result + 1] = string.lower(trimmed[2])
      end
      if not comma then break end
      part_cursor = comma + 1
    end
  end
  return result
end

local function current_hands_by_id()
  local values = {}
  local hands = dr.hands()
  if not hands.right.empty then values[hands.right.id] = true end
  if not hands.left.empty then values[hands.left.id] = true end
  return values
end

local function newly_held(before)
  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side]
    if not hand.empty and not before[hand.id] then return hand end
  end
  return nil
end

local function hand_has_id(id)
  if not id or id == "" then return false end
  local hands = dr.hands()
  return hands.right.id == id or hands.left.id == id
end

local function dispose_exchange(command, hand_id)
  for _ = 1, 3 do
    local result = support.command(command, {
      DISPOSE_SUCCESS, DISPOSE_FAILURE, DISPOSE_RETRY,
    })
    dr.wait_ms(250)
    if not hand_has_id(hand_id) then return true end
    if result.reason ~= "match" or result.pattern_index ~= 3 then
      return false
    end
  end
  return not hand_has_id(hand_id)
end

local function room_disposal_commands(hand_id)
  local room = dr.field("room") or {}
  local objects = tostring(room.objects or "")
  local lower_objects = string.lower(objects)
  local title = tostring(room.title or "")
  local commands = {}
  local seen = {}

  local function add(key, command)
    if not seen[key] then
      seen[key] = true
      commands[#commands + 1] = command
    end
  end

  if string.find(lower_objects, "domesticated gelapod", 1, true) then
    add("gelapod", "feed #" .. hand_id .. " to gelapod")
  end
  if string.find(lower_objects, "bucket of viscous gloop", 1, true) then
    add("gloop", "put #" .. hand_id .. " in bucket")
  end
  if string.find(lower_objects,
                 "small bubbling cauldron of viscous gloop", 1, true) then
    add("gloop", "put #" .. hand_id .. " in cauldron")
  end
  if string.find(lower_objects, "sturdy bucket", 1, true) then
    add("bucket", "put #" .. hand_id .. " in sturdy bucket")
  end
  if string.find(lower_objects, "waste basket", 1, true) then
    add("basket", "put #" .. hand_id .. " in waste basket")
  end
  if string.find(lower_objects, "waste bin", 1, true) then
    add("bin", "put #" .. hand_id .. " in waste bin")
  end
  if string.find(lower_objects,
                 "small bin concealed with some nearby brush", 1, true) then
    add("bin", "put #" .. hand_id .. " in small bin")
  end
  if string.find(lower_objects, "birdbath", 1, true) then
    add("birdbath", "put #" .. hand_id .. " in alabaster birdbath")
  end
  if string.find(lower_objects, "turtle", 1, true) then
    add("turtle", "put #" .. hand_id .. " in stone turtle")
  end
  if string.find(lower_objects,
                 "dead tree with a darkened hollow near its base", 1, true) then
    add("tree", "put #" .. hand_id .. " in hollow")
  end
  if string.find(lower_objects, "hollow stone basin", 1, true) then
    add("basin", "put #" .. hand_id .. " in stone basin")
  end
  if string.find(lower_objects,
                 "tangle of thick roots forming a dark gap", 1, true) then
    add("tangle", "put #" .. hand_id .. " in dark gap")
  end
  if string.find(title, "A Junk Yard", 1, true) then
    add("bin", "put #" .. hand_id .. " in bin")
  end

  local nouns = {
    "arms", "barrel", "basin", "basket", "bin", "birdbath", "bucket",
    "chamberpot", "gloop", "hole", "log", "puddle", "statue", "stump",
    "tangle", "tree", "turtle", "urn",
  }
  for _, noun in ipairs(nouns) do
    local rejected_azure_tree = noun == "tree"
      and dr.match("(?i)azure \\w+ tree", objects)
    if not rejected_azure_tree
        and dr.match("(?i)(?:^|\\b)" .. noun .. "(?:\\b|$)", objects) then
      add(noun, "put #" .. hand_id .. " in "
          .. (noun == "arms" and "statue" or noun))
    end
  end
  return commands
end

local function dispose_dislodged(hand)
  if not hand then return end
  if config.worn_trashcan ~= "" then
    if dispose_exchange("put #" .. hand.id .. " in my "
                        .. config.worn_trashcan, hand.id) then
      if config.worn_trashcan_verb ~= "" then
        for _ = 1, 2 do
          support.command(config.worn_trashcan_verb .. " my "
                          .. config.worn_trashcan, { TRASHCAN_VERB })
        end
      end
      return
    end
  end
  local commands = room_disposal_commands(hand.id)
  commands[#commands + 1] = "drop #" .. hand.id
  for _, command in ipairs(commands) do
    if dispose_exchange(command, hand.id) then return end
  end
end

local function tendable(wound)
  if wound.kind == "parasite" or wound.kind == "lodged" then return true end
  if wound.kind ~= "bleeder" then return false end
  if string.find(tostring(wound.body_part or ""), "skin", 1, true) then
    return false
  end
  local rate = tostring(wound.rate or "")
  if rate == "" or string.find(rate, "tended", 1, true)
      or string.find(rate, "clotted", 1, true) then return false end
  local needed = tonumber(wound.skill_to_tend)
  return needed ~= nil and tonumber(support.skill("First Aid").rank) >= needed
end

local function tend_one(wound, tended)
  if not wound or tended[wound.body_part] or not tendable(wound) then return false end
  local before = current_hands_by_id()
  local result = support.command("tend my " .. wound.body_part, {
    "(?i)You work carefully at tending|You work carefully at binding|already been tended|not bleeding",
    "(?i)You fumble|too injured|TEND allows|must have a hand free",
    "(?i)^You \\w+ remove (?:a|the|some) (.*) from|^As you reach for the clay fragment",
  })
  dr.wait_ms(300)
  dr.wait_roundtime()
  if result.reason == "match" and result.pattern_index == 3 then
    -- A dislodged parasite is in hand until disposal finishes; a
    -- graceful kill must not land in between (the wind-down would stow
    -- a live parasite).
    support.suppress_graceful_checkpoint(true)
    local dispose_ok, dispose_error = pcall(function()
      dispose_dislodged(newly_held(before))
    end)
    support.suppress_graceful_checkpoint(false)
    if not dispose_ok then error(dispose_error, 0) end
    return tend_one(wound, tended)
  end
  if result.reason == "match" and result.pattern_index == 2 then return false end
  tended[wound.body_part] = true
  return true
end

local function tendables(health)
  local values = {}
  local index = 0
  for _, list in ipairs({ health.lodged or {}, health.parasites or {},
                          health.bleeders or {} }) do
    for _, wound in ipairs(list) do
      index = index + 1
      if tendable(wound) then
        values[#values + 1] = { wound = wound, index = index }
      end
    end
  end
  table.sort(values, function(left, right)
    local left_severity = tonumber(left.wound.severity) or 0
    local right_severity = tonumber(right.wound.severity) or 0
    if left_severity ~= right_severity then return left_severity > right_severity end
    return left.index < right.index
  end)
  local result = {}
  for _, entry in ipairs(values) do result[#result + 1] = entry.wound end
  return result
end

local function run_healme_fallback()
  local healme = config.healme
  local health_data = nil
  local healed = {}
  local tended = {}

  local function reset_watches()
    healed = {}
    tended = {}
    dr.watch.add("medic-healme-healed", {
      { pattern = "The (?<location>internal|external) (?<type>wounds|scars) (?:on|to) your (?<body_parts>.*) (?:are fully healed|appear completely healed)" },
    })
    dr.watch.add("medic-healme-bandages", {
      { pattern = "The bandages (?:binding|compressing) your (?<body_parts>.*) become useless and fall apart\\." },
    })
  end

  local function process_watches()
    local value = dr.watch.get("medic-healme-healed")
    if value and value.reason == "match" then
      for _, body_part in ipairs(split_body_parts(value.named.body_parts)) do
        local wound = {
          body_part = body_part,
          internal = string.lower(value.named.location) == "internal",
          scar = string.lower(value.named.type) == "scars",
        }
        healed[wound_key(wound)] = true
        if not wound.internal and not wound.scar then tended[body_part] = true end
      end
      dr.watch.reset("medic-healme-healed")
    end
    value = dr.watch.get("medic-healme-bandages")
    if value and value.reason == "match" then
      for _, body_part in ipairs(split_body_parts(value.named.body_parts)) do
        tended[body_part] = false
      end
      dr.watch.reset("medic-healme-bandages")
    end
  end

  local function spell_for_wound(wound)
    return wound.scar and "Heal Scars" or "Heal Wounds"
  end

  local function target_for_wound(wound)
    if not wound then return "cast skin" end
    return "cast " .. wound.body_part .. (wound.internal and " reverse" or "")
  end

  local function cast_healing_spell(name)
    local configured = healme.spells[name]
    if not configured then
      dr.log("The spell '" .. name
             .. "' is not among the configured healing spells (Buffs page, the Medic Check healing set)")
      dr.log("You may need to seek the help from another healer or remedy")
      return false
    end
    if active()[name] then
      debug("healme skipped active " .. name)
      return true
    end

    local definition = copy_spell(configured)
    local lifecycle = function(phase, spell)
      process_watches()
      if phase == "post-prep" then
        local current = dr.health.check()
        local choices = tendables(current)
        for index = 1, math.min(#choices, healme.max_tend_during_prep) do
          tend_one(choices[index], tended)
        end
      elseif phase == "pre-cast" and (name == "Heal Wounds" or name == "Heal Scars") then
        local wanted_scar = name == "Heal Scars"
        local selected = nil
        for _, wound in ipairs(prioritized_wounds(health_data.wounds)) do
          if wound.scar == wanted_scar and not healed[wound_key(wound)] then
            selected = wound
            break
          end
        end
        spell.cast = target_for_wound(selected)
      end
    end
    local cast_config = copy_spell(healme.cast)
    cast_config.cast_lifecycle = lifecycle
    dr.spells.wait_for_resources(40, 80)
    local ok, why = dr.spells.cast(definition, cast_config)
    if not ok then debug("healme " .. name .. " failed: " .. tostring(why)) end
    return ok
  end

  local function warn_or_cast(name, message)
    if healme.spells[name] then return cast_healing_spell(name) end
    if message then dr.log(message) end
    dr.log("The spell '" .. name
           .. "' is not among the configured healing spells (Buffs page, the Medic Check healing set)")
    dr.log("You may need to seek the help from another healer or remedy")
    return false
  end

  local function wounds_present(health)
    return #(health.wounds or {}) > 0 or #(health.bleeders or {}) > 0
      or #(health.parasites or {}) > 0 or #(health.lodged or {}) > 0
      or health.poisoned or health.diseased or vitality() < 100
  end

  local function remove_wounds_to_keep(health)
    -- No-argument healme has no body-part exclusions and a severity threshold
    -- of zero. Its one remaining filter is the exact fully-tended bleed marker;
    -- the native helper deliberately does not treat other rate text as equal.
    local bleeders = {}
    for _, wound in ipairs(health.bleeders or {}) do
      if tostring(wound.rate or "") ~= "(tended)" then
        bleeders[#bleeders + 1] = wound
      end
    end
    health.bleeders = bleeders
    return health
  end

  local function attend_vitals()
    if vitality() < math.max(50, healme.health_threshold) then
      warn_or_cast("Vitality Healing", "You're vitality is low!")
    end
    if bleeding(health_data) then
      warn_or_cast("Blood Staunching", "You're bleeding!")
    end
    if #(health_data.wounds or {}) > 0 then
      if healme.spells["Regenerate"] then cast_healing_spell("Regenerate") end
      if healme.spells["Heal"] then cast_healing_spell("Heal") end
    end
    if health_data.diseased then
      warn_or_cast("Cure Disease", "You're diseased!")
    end
    if health_data.poisoned then
      warn_or_cast("Flush Poisons", "You're poisoned!")
    end
  end

  local function heal_wounds(wounds, maximum)
    local count = 0
    for _, wound in ipairs(prioritized_wounds(wounds)) do
      if not healed[wound_key(wound)] then
        local name = spell_for_wound(wound)
        local definition = healme.spells[name]
        if definition then definition.cast = target_for_wound(wound) end
        warn_or_cast(name)
        attend_vitals()
        count = count + 1
        if count >= maximum then break end
      end
    end
  end

  local function tend_wounds(wounds, maximum)
    local count = 0
    local ordered = {}
    for _, wound in ipairs(wounds or {}) do ordered[#ordered + 1] = wound end
    table.sort(ordered, function(left, right)
      return (tonumber(left.severity) or 0) > (tonumber(right.severity) or 0)
    end)
    for _, wound in ipairs(ordered) do
      if tend_one(wound, tended) then
        attend_vitals()
        count = count + 1
        if count >= maximum then break end
      end
    end
  end

  local ok, result = pcall(function()
    while true do
      reset_watches()
      health_data = dr.health.perceive_self()
      if not health_data then error("healme could not perceive the Empath's health", 0) end
      health_data = remove_wounds_to_keep(health_data)
      if not wounds_present(health_data) then return true end

      attend_vitals()
      if #(health_data.bleeders or {}) > 0 then
        heal_wounds(health_data.bleeders, healme.max_heal_between_perceives)
      elseif #(health_data.lodged or {}) > 0 then
        tend_wounds(health_data.lodged, healme.max_heal_between_perceives)
      elseif #(health_data.parasites or {}) > 0 then
        tend_wounds(health_data.parasites, healme.max_heal_between_perceives)
      elseif #(health_data.wounds or {}) > 0 then
        heal_wounds(health_data.wounds, healme.max_heal_between_perceives)
      elseif vitality() < 100 then
        warn_or_cast("Vitality Healing", "You're vitality is low!")
      end
    end
  end)
  dr.watch.remove("medic-healme-healed")
  dr.watch.remove("medic-healme-bandages")
  if not ok then error(result, 0) end
  return result
end

local function foc_ready()
  local last = tonumber(dr.vars.get("medic_foc_last_cast"))
  local recent = tonumber(runtime.last_foc_attempt)
  local newest = math.max(last or 0, recent or 0)
  return newest == 0 or os.time() - newest >= FOC_COOLDOWN_SECONDS
end

local function attempt_foc(health)
  if not foc_ready() then
    debug("FOC remains on its shared medic cooldown; using Heal and Regenerate")
    return
  end
  runtime.last_foc_attempt = os.time()
  local before = health_score(health)
  debug("attempting FOC recovery at health score " .. before)
  cast_set(config.recovery_waggle, false)
  dr.wait_roundtime()
  dr.wait_prep()
  local after = health_score()
  if after < before then
    local saved, why = dr.vars.set("medic_foc_last_cast", os.time())
    if saved ~= true then error("could not save medic FOC cooldown: " .. tostring(why), 0) end
    debug("FOC improved health score from " .. before .. " to " .. after
          .. "; cooldown recorded")
  else
    debug("FOC did not improve health score " .. before
          .. "; continuing passive recovery")
  end
end

local function recovered(health, score_limit)
  return not bleeding(health) and health_score(health) <= score_limit
    and vitality() >= config.min_vitality
end

local function safe_to_hug(health)
  return not bleeding(health) and health_score(health) <= config.max_score
    and vitality() >= config.min_vitality
end

local function recover(score_limit, full)
  local health = dr.health.check()
  local ready = full
    and health_score(health) == 0 and vitality() >= config.min_vitality
    or (not full and recovered(health, score_limit))
  if ready then return end

  ensure_healing_spells()
  if health_score(health) >= config.foc_score then attempt_foc(health) end
  local elapsed = 0
  while true do
    health = dr.health.check()
    ready = full
      and health_score(health) == 0 and vitality() >= config.min_vitality
      or (not full and recovered(health, score_limit))
    if ready then return end
    if elapsed >= PASSIVE_TIMEOUT_SECONDS then
      debug("passive healing timed out; using healme in room "
            .. config.healing_room)
      support.walk(config.healing_room, "medic-plant healing room")
      run_healme_fallback()
      support.walk(config.room, "medic-plant room")
      health = dr.health.check()
      ready = full
        and health_score(health) == 0 and vitality() >= config.min_vitality
        or (not full and recovered(health, score_limit))
      if not ready then
        error(full and "healme completed but the Empath is not fully recovered."
          or "healme completed but HUG safety limits are not restored.", 0)
      end
      return
    end
    debug("recovering; score=" .. health_score(health)
          .. " bleeding=" .. tostring(bleeding(health))
          .. " vitality=" .. vitality() .. "% elapsed=" .. elapsed .. "s")
    dr.wait_ms(PASSIVE_POLL_MS)
    elapsed = elapsed + 5
  end
end

local function recover_for_next_hug()
  local health = dr.health.check()
  if safe_to_hug(health) then return end
  recover(config.resume_score, false)
end

local function refresh_plant_noun()
  -- LOOK ends on "Obvious paths:"/"Obvious exits:", its last line (user
  -- 2026-09-17); a bare prompt-completed LOOK could read the room
  -- objects before the room painted.
  dr.command("look", { "(?i)Obvious (paths|exits):" }, { timeout_ms = 12000 })
  dr.wait_ms(500)
  local objects = tostring((dr.field("room") or {}).objects or "")
  local match = dr.captures("(?i)vela'tohr (plant|thicket|bush|briar|shrub|thornbush)", objects)
  runtime.plant_noun = match and string.lower(match[2]) or nil
  return runtime.plant_noun
end

local NUMBER_WORDS = {
  zero = 0, one = 1, two = 2, three = 3, four = 4, five = 5,
  six = 6, seven = 7, eight = 8, nine = 9, ten = 10,
  eleven = 11, twelve = 12, thirteen = 13, fourteen = 14,
  fifteen = 15, sixteen = 16, seventeen = 17, eighteen = 18,
  nineteen = 19, twenty = 20, thirty = 30, forty = 40, fifty = 50,
  sixty = 60, seventy = 70, eighty = 80, ninety = 90,
}

local function text_number(text)
  local trimmed = dr.captures("^\\s*(.*?)\\s*$", tostring(text or ""))
  local direct = tonumber(trimmed and trimmed[2] or text)
  if direct ~= nil then return direct end
  local tokens = {}
  local word = ""
  local lower = string.lower(tostring(text or ""))
  for index = 1, #lower do
    local byte = string.byte(lower, index)
    if byte >= 97 and byte <= 122 then
      word = word .. string.char(byte)
    elseif word ~= "" then
      tokens[#tokens + 1] = word
      word = ""
    end
  end
  if word ~= "" then tokens[#tokens + 1] = word end
  local total = 0
  local current = 0
  local found = false
  for _, token in ipairs(tokens) do
    if NUMBER_WORDS[token] ~= nil then
      current = current + NUMBER_WORDS[token]
      found = true
    elseif token == "hundred" then
      current = math.max(current, 1) * 100
      found = true
    elseif token == "thousand" then
      total = total + math.max(current, 1) * 1000
      current = 0
      found = true
    end
  end
  return found and total + current or nil
end

local function observe_ev_duration()
  dr.wait_roundtime()
  dr.wait_prep()
  local result = dr.command("concentration", {
    "(?i)You sense the Embrace of the Vela'Tohr spell upon you, which will last for (.+?)\\.",
    "(?i)Roundtime:",
  }, { scope = "line", timeout_ms = 5000, complete_on_prompt = false })
  dr.wait_roundtime()
  local duration = nil
  if result.reason == "match" and result.pattern_index == 1 then
    local estimate = result.captures and result.captures[2] or ""
    if dr.match("(?i)^less than (?:one|a) roisae?n$", estimate) then
      duration = 0
    else
      local about = dr.captures("(?i)^about (.+?) roisae?n$", estimate)
      duration = about and text_number(about[2]) or nil
    end
  end
  runtime.ev_duration = duration
  runtime.ev_observed_at = duration ~= nil and os.time() or nil
  return duration
end

local function estimated_ev_duration()
  if runtime.ev_duration == nil or runtime.ev_observed_at == nil then return nil end
  return math.max(runtime.ev_duration
    - (os.time() - runtime.ev_observed_at) / 60, 0)
end

local function renewal_due()
  local remaining = estimated_ev_duration()
  if remaining == nil or remaining > config.recast then return false end
  dr.log("EV has about " .. math.ceil(remaining)
         .. " roisaen remaining; renewing it at the " .. config.recast
         .. "-roisaen threshold.")
  return true
end

local function renew_ev()
  if runtime.recast_count >= MAX_RECAST_RETRIES then
    error("Maximum EV relocation retries reached.", 0)
  end
  runtime.recast_count = runtime.recast_count + 1
  local was_active = active()[EV] ~= nil
  local previous = estimated_ev_duration()
  debug("direct EV cast attempt " .. runtime.recast_count .. "/"
        .. MAX_RECAST_RETRIES .. "; active=" .. tostring(was_active))
  cast_set(config.plant_waggle, was_active)
  local duration = observe_ev_duration()
  local success = active()[EV] ~= nil and duration ~= nil
  if previous ~= nil and previous <= config.recast then
    success = success and duration > previous
  end
  if success then return end
  debug("EV cast did not produce a verifiable duration refresh; retrying")
  return renew_ev()
end

local function establish_ev_and_plant()
  if active()[EV] then
    observe_ev_duration()
    if renewal_due() then renew_ev() end
  else
    debug("EV is inactive; casting the configured plant waggle set here")
    renew_ev()
  end
  if refresh_plant_noun() then return runtime.plant_noun end
  debug("EV is active but no plant is visible here; relocating the bonded plant")
  renew_ev()
  return refresh_plant_noun()
end

local function maintain_ev()
  if not active()[EV] then
    debug("EV expired during plant recovery; recasting immediately")
    renew_ev()
    refresh_plant_noun()
  end
  if renewal_due() then
    renew_ev()
    refresh_plant_noun()
  end
  if runtime.plant_noun then return runtime.plant_noun end
  if refresh_plant_noun() then return runtime.plant_noun end
  debug("the bonded plant disappeared during recovery; relocating it")
  renew_ev()
  return refresh_plant_noun()
end

local function plant_wound_percent()
  return tonumber(active()[EV]) or 0
end

local function drain_plant()
  runtime.plant_noun = establish_ev_and_plant()
  if not runtime.plant_noun then
    error("No vela'tohr plant is visible in room " .. config.room
          .. " after EV maintenance.", 0)
  end
  while true do
    if runtime.hug_count > 0 then recover_for_next_hug() end
    local noun = maintain_ev()
    if not noun then
      error("No vela'tohr plant is visible in room " .. config.room
            .. " after EV maintenance.", 0)
    end
    local wound_percent = plant_wound_percent()
    if runtime.hug_count == 0 and wound_percent > 0 then
      debug("own plant is " .. wound_percent
            .. "% wounded; pre-casting medic healing spells")
      ensure_healing_spells()
    elseif runtime.hug_count == 0 then
      debug("own plant reports 0% wounds; probing it without casting medic healing spells")
    end
    local health = dr.health.check()
    debug("hugging " .. noun .. "; hugs=" .. runtime.hug_count
          .. " plant_wounds=" .. wound_percent .. "% health_score="
          .. health_score(health) .. " vitality=" .. vitality() .. "%")
    local result = support.command("hug " .. noun, {
      "(?i)Roundtime", "(?i)has no need of healing\\.",
      "(?i)you have no empathic bond", "(?i)Hug what\\?",
      "(?i)appreciates the sentiment", "(?i)You should wait",
    })
    if result.reason ~= "match" then
      error("Unexpected HUG response: " .. tostring(result.reason), 0)
    elseif result.pattern_index == 2 then
      if runtime.hug_count > 0 then recover(0, true) end
      dr.log("The medic-room vela'tohr " .. noun .. " is fully healed after "
             .. runtime.hug_count .. " wound-transfer hug(s).")
      return
    elseif result.pattern_index == 3 or result.pattern_index == 5 then
      debug("the visible " .. noun
            .. " did not resolve to the bonded plant; relocating the caster's EV")
      renew_ev()
      refresh_plant_noun()
    elseif result.pattern_index == 4 then
      debug("the plant noun changed before HUG; refreshing and retrying")
      refresh_plant_noun()
    elseif result.pattern_index == 6 then
      dr.wait_roundtime()
    elseif result.pattern_index == 1 then
      runtime.hug_count = runtime.hug_count + 1
      dr.log("Medic-plant wound-transfer hug " .. runtime.hug_count .. " complete.")
      -- Post-hug this Empath deliberately carries the plant's wounds;
      -- Heal/Regenerate must be back up before a graceful kill may land.
      support.suppress_graceful_checkpoint(true)
      local heal_ok, heal_error = pcall(function()
        dr.wait_roundtime()
        ensure_healing_spells()
      end)
      support.suppress_graceful_checkpoint(false)
      if not heal_ok then error(heal_error, 0) end
      if config.once then
        recover(0, true)
        dr.log("medic-plant once mode complete; the plant may still have wounds.")
        return
      end
    end
  end
end

local function release_regenerate()
  if config.keep_regen or runtime.regenerate_active_at_start
      or active()["Regenerate"] == nil then return end
  dr.wait_roundtime()
  dr.wait_prep()
  -- Through the library so the later cyclic sweep knows it is gone.
  dr.spells.release_cyclic("Regenerate")
  debug("released Regenerate during medic-plant cleanup")
end

dr.activities.set_stop_handler(function()
  if runtime.cleaned then return end
  -- A kill inside a cast lifecycle hook can strand a prepared spell or
  -- harnessed mana. Release only what the game state shows (junk-command
  -- audit 2026-09-27).
  local prepared = dr.prepared_spell()
  if prepared and prepared ~= "None" and prepared ~= "" then dr.send("release spell") end
  if dr.spells.harnessing_enabled() then dr.send("release mana") end
  if not config.keep_regen and not runtime.regenerate_active_at_start
      and active()["Regenerate"] ~= nil then
    dr.send("release regenerate")
  end
end)

local function run()
  validate()
  debug("room=" .. config.room .. " healing_room=" .. config.healing_room
        .. " plant_set=" .. config.plant_set .. " healing_set="
        .. config.healing_set .. " recovery_set=" .. config.recovery_set
        .. " recast=" .. config.recast .. "roisaen max_score="
        .. config.max_score .. " resume_score=" .. config.resume_score
        .. " foc_score=" .. config.foc_score .. " min_vitality="
        .. config.min_vitality .. "% once=" .. tostring(config.once)
        .. " keep_regen=" .. tostring(config.keep_regen))
  if not support.empty_hands() then error("medic-plant could not stow both hands", 0) end
  support.walk(config.room, "medic-plant room")
  drain_plant()
  return { ok = true, status = "complete", hugs = runtime.hug_count }
end

local ok, outcome = pcall(run)
local cleaned, cleanup_error = pcall(release_regenerate)
runtime.cleaned = true
if not cleaned then
  dr.log("***WARNING*** medic-plant could not release Regenerate: "
         .. tostring(cleanup_error))
end
if ok then return outcome end
return { ok = false, status = "failed", error = tostring(outcome) }
