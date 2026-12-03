-- healme -- Empath self-healing parity activity.

local support = dr.activity_support
local context = ... or {}

local PORTED = {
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
    cast = { cambrinth = "cambrinth prism", cambrinth_cap = 108,
      stored_cambrinth = false, cambrinth_invoke_exact_amount = true,
      waggle_force_cambrinth = true },
  },
}

local config, config_source = dr.configuration.activity(
  "activities.healme", PORTED)
if not config then
  return { ok = false, status = "not_configured",
           error = "healme is not configured for " .. tostring(dr.character()) }
end
if type(config.spells) ~= "table" or type(config.cast) ~= "table" then
  error("activities.healme requires spells and cast configuration objects", 0)
end
config.cast = dr.configuration.apply_magic_cast_settings(config.cast)

local debug_mode = false
local severity_threshold = 0
local keep_text = {}
for _, raw in ipairs(support.argv(context)) do
  local value = tostring(raw)
  if string.lower(value) == "debug" then
    debug_mode = true
  elseif tonumber(value) then
    severity_threshold = math.floor(tonumber(value))
  else
    keep_text[#keep_text + 1] = value
  end
end
if config.severity_threshold ~= nil then
  severity_threshold = tonumber(config.severity_threshold)
    or error("activities.healme.severity_threshold must be numeric", 0)
end
local max_tend_during_prep = math.floor(tonumber(
  config.max_wounds_to_tend_while_prep_spells) or 1)
local max_heal_between = math.floor(tonumber(
  config.max_wounds_to_heal_between_perceives) or 3)
local health_threshold = math.floor(tonumber(config.health_threshold) or 60)
if severity_threshold < 0 or max_tend_during_prep < 0
    or max_heal_between < 1 or health_threshold < 0
    or health_threshold > 100 then
  error("activities.healme thresholds are outside their allowed ranges", 0)
end
debug_mode = debug_mode or config.debug == true

local keep = {}
local combined = table.concat(keep_text, " ")
local cursor = 1
while cursor <= #combined do
  local comma = string.find(combined, ",", cursor, true)
  local raw = comma and string.sub(combined, cursor, comma - 1)
    or string.sub(combined, cursor)
  local trimmed = dr.captures("^\\s*(.*?)\\s*$", raw)
  if trimmed and trimmed[2] ~= "" then
    keep[string.lower(trimmed[2])] = true
  end
  if not comma then break end
  cursor = comma + 1
end

local function debug(text)
  if debug_mode then dr.log("[healme debug] " .. tostring(text)) end
end

local function active()
  return dr.spells.active()
end

local function copy(value)
  local result = {}
  for key, child in pairs(value or {}) do
    if type(child) == "table" then
      local list = {}
      for index, item in ipairs(child) do list[index] = item end
      result[key] = list
    else
      result[key] = child
    end
  end
  return result
end

local configured = config.spells
if config_source == "compatibility" then
  local buff_config, buff_source = dr.configuration.buff_configuration()
  local healing = buff_config and buff_config.sets
    and buff_config.sets.healing
  if buff_source == "settings" and type(healing) == "table"
      and #healing > 0 then
    configured = healing
  end
end
local spells = {}
local spell_count = 0
if #configured > 0 then
  for _, spell in ipairs(configured) do
    if type(spell) ~= "table" then
      error("activities.healme.spells entries must be objects", 0)
    end
    local definition = copy(spell)
    local name = dr.configuration.text(definition.name)
    if name == "" then error("a Healme spell name cannot be blank", 0) end
    definition.name = name
    spells[name] = definition
    spell_count = spell_count + 1
  end
else
  for key, spell in pairs(configured) do
    if type(spell) ~= "table" then
      error("activities.healme.spells entries must be objects", 0)
    end
    local definition = copy(spell)
    local name = dr.configuration.text(definition.name or key)
    if name == "" then error("a Healme spell name cannot be blank", 0) end
    definition.name = name
    spells[name] = definition
    spell_count = spell_count + 1
  end
end
if spell_count == 0 then error("activities.healme.spells cannot be empty", 0) end

local healed = {}
local tended = {}
local health_data = nil
local diseased = false
local poisoned = false
local WATCHES = { "healme-healed", "healme-bandages",
  "healme-disease", "healme-poison" }

dr.activities.set_stop_handler(function()
  for _, name in ipairs(WATCHES) do pcall(dr.watch.remove, name) end
  -- A kill inside a cast lifecycle hook can strand a prepared spell or
  -- harnessed mana. Release only what the game state shows (junk-command
  -- audit 2026-09-27: 63% of blind releases drew "You aren't preparing").
  local prepared = dr.prepared_spell()
  if prepared and prepared ~= "None" and prepared ~= "" then dr.send("release spell") end
  if dr.spells.harnessing_enabled() then dr.send("release mana") end
end)

local function wound_key(wound)
  return tostring(wound.body_part or "") .. "|"
    .. (wound.internal and "internal" or "external") .. "|"
    .. (wound.scar and "scar" or "wound")
end

local function literal_body_parts(text)
  local normalized = tostring(text or "")
  local values = {}
  local cursor_at = 1
  while true do
    local first, last = string.find(normalized, " and ", cursor_at, true)
    local piece = first and string.sub(normalized, cursor_at, first - 1)
      or string.sub(normalized, cursor_at)
    local part_cursor = 1
    while true do
      local comma = string.find(piece, ",", part_cursor, true)
      local raw = comma and string.sub(piece, part_cursor, comma - 1)
        or string.sub(piece, part_cursor)
      local trimmed = dr.captures("^\\s*(.*?)\\s*$", raw)
      if trimmed and trimmed[2] ~= "" then
        values[#values + 1] = string.lower(trimmed[2])
      end
      if not comma then break end
      part_cursor = comma + 1
    end
    if not first then break end
    cursor_at = last + 1
  end
  return values
end

local function reset_watches()
  healed = {}
  tended = {}
  dr.watch.add("healme-healed", {
    { pattern = "The (?<location>internal|external) (?<type>wounds|scars) (?:on|to) your (?<body_parts>.*) (?:are fully healed|appear completely healed)" },
  })
  dr.watch.add("healme-bandages", {
    { pattern = "The bandages (?:binding|compressing) your (?<body_parts>.*) become useless and fall apart\\." },
  })
  dr.watch.add("healme-disease", {
    { pattern = "You feel completely cured of all disease" },
  })
  dr.watch.add("healme-poison", {
    { pattern = "your spell flushes all poison from your body" },
  })
end

local function process_watches()
  local value = dr.watch.get("healme-healed")
  if value and value.reason == "match" then
    for _, part in ipairs(literal_body_parts(value.named.body_parts)) do
      local wound = { body_part = part,
        internal = string.lower(value.named.location) == "internal",
        scar = string.lower(value.named.type) == "scars" }
      healed[wound_key(wound)] = true
      if not wound.internal and not wound.scar then tended[part] = true end
    end
    dr.watch.reset("healme-healed")
  end
  value = dr.watch.get("healme-bandages")
  if value and value.reason == "match" then
    for _, part in ipairs(literal_body_parts(value.named.body_parts)) do
      tended[part] = false
    end
    dr.watch.reset("healme-bandages")
  end
  value = dr.watch.get("healme-disease")
  if value and value.reason == "match" then
    diseased = false
    dr.watch.reset("healme-disease")
  end
  value = dr.watch.get("healme-poison")
  if value and value.reason == "match" then
    poisoned = false
    dr.watch.reset("healme-poison")
  end
end

local function prioritized(wounds)
  local keyed = {}
  for _, wound in ipairs(wounds or {}) do keyed[wound_key(wound)] = wound end
  local values = {}
  for index, wound in ipairs(wounds or {}) do
    local priority = tonumber(wound.severity) or 0
    if wound.scar then
      local other = keyed[tostring(wound.body_part or "") .. "|"
        .. (wound.internal and "internal" or "external") .. "|wound"]
      if other and priority + (tonumber(other.severity) or 0) > 10 then
        priority = math.max(priority, (tonumber(other.severity) or 0) + 1)
      end
    end
    values[#values + 1] = { wound = wound, priority = priority, index = index }
  end
  table.sort(values, function(left, right)
    if left.priority ~= right.priority then return left.priority > right.priority end
    return left.index < right.index
  end)
  local result = {}
  for _, value in ipairs(values) do result[#result + 1] = value.wound end
  return result
end

local function should_keep(wound)
  if (tonumber(wound.severity) or 0) <= severity_threshold then return true end
  if not wound.internal and not wound.scar
      and keep[string.lower(tostring(wound.body_part or ""))] then return true end
  return tostring(wound.rate or "") == "(tended)"
end

local function filtered(values)
  local result = {}
  for _, wound in ipairs(values or {}) do
    if not should_keep(wound) then result[#result + 1] = wound end
  end
  return result
end

local function vitality()
  return tonumber(dr.vital("health")) or 100
end

local function tendable(wound)
  if wound.kind == "parasite" or wound.kind == "lodged" then return true end
  if string.find(tostring(wound.body_part or ""), "skin", 1, true) then return false end
  local rate = tostring(wound.rate or "")
  if rate == "" or string.find(rate, "tended", 1, true)
      or string.find(rate, "clotted", 1, true) then return false end
  return support.skill("First Aid").rank >= (tonumber(wound.skill_to_tend) or 99999)
end

local function tend_one(wound)
  local part = tostring(wound.body_part or "")
  if part == "" or tended[part] or not tendable(wound) then return false end
  local result = support.command("tend my " .. part, {
    "(?i)^You work|^You carefully|^You begin|^You tend|Roundtime",
    "(?i)^You .* remove (?:a|the|some) (.+) from",
    "(?i)not bleeding|cannot tend|too difficult|already tended|Tend what",
  })
  dr.wait_roundtime()
  if result.reason == "match" and result.pattern_index == 2 then
    local item = result.captures and result.captures[2] or nil
    if item and item ~= "" then dr.activity_support.command("drop " .. item) end
    return tend_one(wound)
  end
  tended[part] = result.reason == "match" and result.pattern_index == 1
  return tended[part]
end

local function target(wound)
  if not wound then return "cast skin" end
  local location = wound.internal and " reverse" or ""
  if keep[string.lower(tostring(wound.body_part or ""))] then
    location = wound.internal and " internal" or " external"
  end
  return "cast " .. wound.body_part .. location
end

local function cast_spell(name)
  if active()[name] then
    debug("skipping active " .. name)
    return true
  end
  local definition = spells[name]
  if not definition then return false end
  definition = copy(definition)
  local lifecycle = function(phase, spell)
    process_watches()
    if phase == "post-prep" then
      local current = dr.health.check()
      local choices = {}
      for _, group in ipairs({ current.lodged, current.parasites, current.bleeders }) do
        for _, wound in ipairs(group or {}) do
          if not tended[wound.body_part] and tendable(wound) then
            choices[#choices + 1] = wound
          end
        end
      end
      table.sort(choices, function(a, b)
        return (tonumber(a.severity) or 0) > (tonumber(b.severity) or 0)
      end)
      for index = 1, math.min(#choices, max_tend_during_prep) do
        tend_one(choices[index])
      end
    elseif phase == "pre-cast" and (name == "Heal Wounds" or name == "Heal Scars") then
      local scar = name == "Heal Scars"
      local selected = nil
      for _, wound in ipairs(prioritized(health_data.wounds)) do
        if wound.scar == scar and not healed[wound_key(wound)] then
          selected = wound
          break
        end
      end
      spell.cast = target(selected)
    end
  end
  local cast_config = copy(config.cast)
  cast_config.cast_lifecycle = lifecycle
  dr.spells.wait_for_resources(40, 80)
  local ok, why = dr.spells.cast(definition, cast_config)
  if not ok then debug(name .. " failed: " .. tostring(why)) end
  return ok
end

local function cast_or_warn(name, message)
  if spells[name] then return cast_spell(name) end
  if message then dr.log(message) end
  dr.log("The spell '" .. name
         .. "' is not among healme's spells (Healing page, Empath self-healing, or a Buffs set named healing)")
  dr.log("You may need to seek the help from another healer or remedy")
  return false
end

local function bleeding(health)
  for _, wound in ipairs(health.bleeders or {}) do
    if tostring(wound.rate or "") ~= "(tended)" then return true end
  end
  return false
end

local function attend_vitals()
  process_watches()
  if vitality() < math.max(50, health_threshold) then
    cast_or_warn("Vitality Healing", "You're vitality is low!")
  end
  if bleeding(health_data) then cast_or_warn("Blood Staunching", "You're bleeding!") end
  if next(keep) == nil and #(health_data.wounds or {}) > 0 then
    if spells.Regenerate then cast_spell("Regenerate") end
    if spells.Heal then cast_spell("Heal") end
  end
  if diseased then cast_or_warn("Cure Disease", "You're diseased!") end
  if poisoned then cast_or_warn("Flush Poisons", "You're poisoned!") end
end

local function wounds_present()
  return #(health_data.wounds or {}) > 0 or #(health_data.bleeders or {}) > 0
    or #(health_data.parasites or {}) > 0 or #(health_data.lodged or {}) > 0
    or poisoned or diseased or vitality() < 100
end

local function heal_wounds(values)
  local count = 0
  for _, wound in ipairs(prioritized(values)) do
    if not healed[wound_key(wound)] then
      cast_or_warn(wound.scar and "Heal Scars" or "Heal Wounds")
      attend_vitals()
      count = count + 1
      if count >= max_heal_between then break end
    end
  end
end

local function tend_wounds(values)
  local count = 0
  for _, wound in ipairs(prioritized(values)) do
    if tend_one(wound) then
      attend_vitals()
      count = count + 1
      if count >= max_heal_between then break end
    end
  end
end

local ok, result = pcall(function()
  while true do
    reset_watches()
    health_data = dr.health.perceive_self()
    if not health_data then error("healme could not perceive health", 0) end
    health_data.wounds = filtered(health_data.wounds)
    health_data.bleeders = filtered(health_data.bleeders)
    diseased = health_data.diseased == true
    poisoned = health_data.poisoned == true
    if not wounds_present() then break end
    attend_vitals()
    if #(health_data.bleeders or {}) > 0 then
      heal_wounds(health_data.bleeders)
    elseif #(health_data.lodged or {}) > 0 then
      tend_wounds(health_data.lodged)
    elseif #(health_data.parasites or {}) > 0 then
      tend_wounds(health_data.parasites)
    elseif #(health_data.wounds or {}) > 0 then
      heal_wounds(health_data.wounds)
    elseif vitality() < 100 then
      cast_or_warn("Vitality Healing", "You're vitality is low!")
    end
  end
  return { ok = true, status = "complete" }
end)

for _, name in ipairs(WATCHES) do
  dr.watch.remove(name)
end
if ok then return result end
return { ok = false, status = "failed", error = tostring(result) }
