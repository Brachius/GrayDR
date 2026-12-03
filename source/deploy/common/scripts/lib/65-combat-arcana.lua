-- dr.combat_arcana — the combat-only DRCA helpers that are NOT casting
-- steps (common-arcana.rb parity, 2026-08-19 combat port; slimmed at the
-- 2026-09-17 casting-library cut-over). Every casting step — prepare,
-- cast, symbiosis, cambrinth charge/invoke, harness, ritual focus,
-- runestones, Osrel Meraud infusion, cyclic release, Barbarian abilities
-- — lives in dr.spells (lib/45-spells.lua), the ONE casting library. What
-- stays here reads combat state or settings the hunt owns:
--
--   set_stance, parse_regalia / shatter_regalia / perc_aura (Trader),
--   check_discern / calculate_mana / check_to_harness (auto-mana),
--   normalize_cambrinth_items / charge_cambrinth_items (settings-shaped
--   cambrinth plumbing over dr.spells.charge/invoke), cast_spell and
--   ritual (adapters that turn a Lich spell-data entry plus the hunt's
--   settings into a dr.spells.cast / dr.spells.ritual call), avtalia
--   (dormant), check_elemental_charge, perc_mana.
--
-- Load order: after 63-combat-state (flags mirror) and 62-equipment.

dr.combat_arcana = dr.combat_arcana or {}
local arcana = dr.combat_arcana

local equipment = dr.equipment
local combat_state = dr.combat_state
local flags = dr.combat_state.flags

local function debug_enabled()
  return dr.combat_arcana.debug == true or dr.combat_state.debug == true
end

local function debug(text)
  local line = "[combat-arcana] " .. text
  dr.combat_state.debug_log(line)
  if debug_enabled() then dr.log(line) end
end

local function message(text)
  dr.log(text)
end

-- The one door (lib/05-command-door.lua). With arms: the caller's own
-- patterns, the matched SUBSTRING back, '' on timeout (DRC.bput's
-- contract, chunked under the engine cap). Without arms: a registry
-- send — data/command-messages.yaml supplies the answers and a missing
-- one is a FATAL stop.
local function exchange(command, arms, opts)
  opts = opts or {}
  dr.spells.hold_for_autocast()
  if arms == nil then
    local result = dr.command(command)
    return result.match or ""
end
dr.wait_roundtime()
local result = dr.command(command, equipment.chunk_arms(arms), {
  scope = "line", case_insensitive = true, complete_on_prompt = false,
  timeout_ms = math.floor((opts.timeout_seconds or 15) * 1000 + 0.5),
})
if result.reason == "match" then
  return result.match or ""
elseif result.reason == "timeout" and not opts.suppress_no_match then
  dr.log("No match was found after " .. tostring(opts.timeout_seconds or 15)
         .. " seconds for command '" .. command .. "'")
elseif result.reason == "blocked" then
  error("FATAL: '" .. command .. "' " .. tostring(result.error), 0)
end
return ""
end

-- Ruby interpolation: nil renders as "" (NilClass#to_s), never "nil".
local function interp(value)
  if value == nil then return "" end
  return tostring(value)
end

local function flatten(...)
  local arms = {}
  for _, family in ipairs({ ... }) do
    if type(family) == "table" then
      for _, pattern in ipairs(family) do arms[#arms + 1] = pattern end
    else
      arms[#arms + 1] = family
    end
  end
  return arms
end

-- Ruby String bput arms compile /i.
local function ci_arms(list)
  local encoded = {}
  for _, arm in ipairs(list or {}) do encoded[#encoded + 1] = "(?i)" .. arm end
  return encoded
end

local function setting(key)
  local canonical = {
    cambrinth = "magic.cambrinth",
    cambrinth_cap = "magic.cambrinth_cap",
    cambrinth_invoke_exact_amount = "magic.cambrinth_invoke_exact_amount",
  }
  -- The Magic page's cambrinth fields are the only ones (Brachius 2026-10-04:
  -- the old top-level copies were duplicates and are gone).
  local source = canonical[key] or key
  -- One reader (63): a value the running GrayDR rejects is a hard stop.
  local value = combat_state.read_setting(source)
  if type(value) == "table" and canonical[key] ~= nil then
    local parts = {}
    for k, v in pairs(value) do
      parts[#parts + 1] = tostring(k) .. "=" .. tostring(v)
      if #parts >= 8 then break end
    end
    dr.log("***WARNING*** [arcana] setting('" .. key .. "' via '" .. source
           .. "') returned a table {" .. table.concat(parts, ", ") .. "}")
  end
  return value
end

local function spell_active(name)
  return dr.spells.active_entry(name) ~= nil
end

local STARLIGHT_MESSAGES = {
  "The smallest hint of starlight flickers within your aura",
  "A bare flicker of starlight plays within your aura",
  "A faint amount of starlight illuminates your aura",
  "Your aura pulses slowly with starlight",
  "A steady pulse of starlight runs through your aura",
  "Starlight dances vividly across the confines of your aura",
  "Strong pulses of starlight flare within your aura",
  "Your aura seethes with brilliant starlight",
  "Your aura is blinding",
  "The power contained in your aura",
}

local CHARGE_LEVELS = {
  "^You sense nothing out of the ordinary.  Only magic could detect the useless trace of .* still in your system.$",
  "^A small charge lingers within your body, just above the threshold of perception.$",
  "^A small charge lingers within your body.$",
  "^A charge dances through your body.$",
  "^A charge dances just below the threshold of discomfort.$",
  "^A charge circulates through your body, causing a low hum to vibrate through your bones.$",
  "^Elemental essence floats freely within your body, leaving little untouched.$",
  "^Elemental essence has infused every inch of your body.  While you could contain more, you'd do so at the risk of your health.$",
  "^Extraplanar power crackles within your body, leaving you feeling mildly feverish.$",
  "^Extraplanar power crackles within your body, leaving you feeling acutely ill.$",
  "^Your body sings and crackles with a barely contained charge, destroying what little cenesthesia you had left.$",
  "^You have reached the limits of your body's capacity to store a charge.  The laws of the Elemental Plane of .* scream demands upon your physiology, threatening your life.$",
}

---------------------------------------------------------------------------
-- Spell data adapter: the registry row in Lich's key shape.
---------------------------------------------------------------------------

function arcana.lich_spell_data(name)
  return dr.spells.lich_row(name)
end

---------------------------------------------------------------------------
-- Stance.
---------------------------------------------------------------------------

-- DRC.set_stance (common.rb:995-1020).
function arcana.set_stance(skill)
  local guild = combat_state.guild()
  local div
  if guild == "Paladin" then
    div = 50
  elseif guild == "Barbarian" or guild == "Ranger" or guild == "Trader"
      or guild == "Commoner" then
    div = 60
  else
    div = 70
  end

  local points = 80 + math.floor(combat_state.skill_rank("Defending") / div)
  local secondary = points > 100 and 100 or points
  local tertiary = points > 100 and (points - 100) or 0

  local stance
  local lowered = string.lower(interp(skill))
  if lowered == "evasion" then
    stance = "100 " .. secondary .. " " .. tertiary
  elseif lowered == "parry" then
    stance = secondary .. " 100 " .. tertiary
  elseif lowered == "shield" then
    stance = secondary .. " " .. tertiary .. " 100"
  else
    stance = "100 " .. secondary .. " " .. tertiary
  end

  exchange("stance set " .. stance, { "Setting your" })
end

---------------------------------------------------------------------------
-- Casting adapters: hunt settings + a Lich-shaped entry -> dr.spells.
---------------------------------------------------------------------------

local function casting_cfg()
  return {
    cambrinth = setting("cambrinth"),
    cambrinth_cap = setting("cambrinth_cap"),
    stored_cambrinth = setting("stored_cambrinth"),
    cambrinth_items = setting("cambrinth_items"),
    cambrinth_invoke_exact_amount = setting("cambrinth_invoke_exact_amount"),
    dedicated_camb_use = setting("dedicated_camb_use"),
    custom_spell_prep = setting("custom_spell_prep"),
    runestone_storage = setting("magic.runestone_storage"),
    ignored_npcs = setting("ignored_npcs"),
    cyclic_no_release = setting("cyclic_no_release"),
  }
end

function arcana.ritual(data)
  return dr.spells.ritual(data, casting_cfg())
end

-- Module-local mutable mirror of Lich's settings.cambrinth_items /
-- cambrinth_num_charges mutations (engine settings are read-only).
local camb_state = nil
local camb_num_charges = nil

local function normalize_cambrinth_items()
  if camb_state then return camb_state end
  local items = setting("cambrinth_items")
  local copied = {}
  if type(items) == "table" and items[1] ~= nil
      and type(items[1]) == "table" and items[1]["name"] then
    for index, item in ipairs(items) do
      copied[index] = { name = item.name, cap = item.cap,
                        stored = item.stored }
    end
  else
    copied = { { name = setting("cambrinth"), cap = setting("cambrinth_cap"),
                 stored = setting("stored_cambrinth") } }
  end
  camb_state = copied
  return camb_state
end
arcana.normalize_cambrinth_items = normalize_cambrinth_items

local function cambrinth_num_charges()
  if camb_num_charges == nil then
    camb_num_charges = setting("cambrinth") and 1 or 0
    if camb_num_charges == 0 then camb_state = {} end
  end
  return camb_num_charges
end

-- Charges every configured cambrinth item for `data` (nested charge
-- lists = one per item; a flat list = the same charges on each item).
function arcana.charge_cambrinth_items(data)
  local items = normalize_cambrinth_items()
  local exact = setting("cambrinth_invoke_exact_amount")
  local dedicated = setting("dedicated_camb_use")
  for index, item in ipairs(items) do
    local first = data.cambrinth and data.cambrinth[1] or nil
    local charges = nil
    if type(first) == "table" then
      charges = data.cambrinth[index]
    elseif type(first) == "number" then
      charges = data.cambrinth
    end
    if charges and #charges > 0 and item.name then
      dr.spells.find_cambrinth(item.name, item.stored, item.cap)
      for _, mana in ipairs(charges) do
        if not dr.spells.charge(item.name, mana) then break end
      end
      local amount = nil
      if exact then
        amount = 0
        for _, mana in ipairs(charges) do amount = amount + (tonumber(mana) or 0) end
      end
      dr.spells.invoke(item.name, dedicated, amount)
      dr.spells.stow_cambrinth(item.name, item.stored, item.cap)
    end
  end
end

-- DRCA.cast_spell: the full pipeline for a Lich-shaped entry using the
-- hunt's settings (astrology, Moon Mage slivers).
function arcana.cast_spell(data, force_cambrinth)
  if not data then return end

  -- DRCMM.update_astral_data touches only moon/stats spells; plain spells
  -- pass through unchanged. Loud seam only when astral data is present.
  if data.moon or data.stats then
    if dr.moonmagic == nil then
      error("combat-arcana: dr.moonmagic (DRCMM.update_astral_data) is not"
            .. " ported", 0)
    end
    data = dr.moonmagic.update_astral_data(data)
  end
  if not data then return end

  if dr.match("(?i)locat", interp(data.abbrev))
      and not spell_active("Clear Vision") then
    arcana.cast_spell({ name = "Clear Vision", abbrev = "cv", mana = 1, prep_time = 5 })
  end

  if data.ritual then
    return arcana.ritual(data)
  end

  local command = "prep"
  if data.prep then command = data.prep end
  if data.prep_type then command = data.prep_type end
  if command == "segue" then
    if dr.spells.segue(data.abbrev, data.mana) then return true end
    command = "prep"
  end

  local def = {}
  for key, value in pairs(data) do def[key] = value end
  def.prep = command
  def.prep_type = nil
  normalize_cambrinth_items()
  if arcana.check_to_harness(setting("use_harness_when_arcana_locked"))
      and not force_cambrinth then
    def.harness = flatten(data.cambrinth or {})
    def.cambrinth = nil
  end
  local ok = dr.spells.cast(def, casting_cfg())
  return ok
end

---------------------------------------------------------------------------
-- Trader regalia and aura.
---------------------------------------------------------------------------

function arcana.parse_regalia()
  if not combat_state.trader() then return nil end

  local nouns = {}
  for _, item in ipairs(equipment.get_combat_items()) do
    if item:find("rough-cut crystal", 1, true)
        or item:find("faceted crystal", 1, true)
        or item:find("resplendent crystal", 1, true) then
      nouns[#nouns + 1] = equipment.get_noun(item)
    end
  end
  return nouns
end

function arcana.shatter_regalia(worn_regalia)
  if not combat_state.trader() then return false end

  worn_regalia = worn_regalia or arcana.parse_regalia()
  if not worn_regalia or #worn_regalia == 0 then return false end

  for _, item in ipairs(worn_regalia) do
    exchange("remove my " .. interp(item), {
      "(?i)into motes of silvery", "(?i)Remove what?",
      "(?i)You .*" .. interp(item),
    })
  end
  return true
end

function arcana.perc_aura()
  if not combat_state.trader() then return nil end

  flags.delete("aura-level")
  flags.delete("aura-capped?")
  flags.delete("aura-growing?")
  flags.add("aura-level", table.unpack(ci_arms(STARLIGHT_MESSAGES)))
  flags.add("aura-capped?",
    "(?i)Your aura contains as much starlight as you can safely handle")
  flags.add("aura-growing?",
    "(?i)Local conditions permit optimal growth of your aura",
    "(?i)Local conditions are hindering the growth of your aura")
  local aura = {}
  exchange("perceive aura", { "(?i)Roundtime" })
  local level_hit = flags.active("aura-level")
  aura.level = 0
  if level_hit and type(level_hit) == "table" then
    for index, msg in ipairs(STARLIGHT_MESSAGES) do
      if level_hit.match == msg then
        aura.level = index - 1
        break
      end
    end
  end
  aura.capped = flags.active("aura-capped?") and true or false
  aura.growing = flags.active("aura-growing?") and true or false
  flags.delete("aura-level")
  flags.delete("aura-capped?")
  flags.delete("aura-growing?")
  return aura
end

---------------------------------------------------------------------------
-- Discern auto-mana.
---------------------------------------------------------------------------

local function load_discerns()
  return dr.vars.get("ct_discerns") or {}
end

local function save_discerns(discerns)
  dr.vars.set("ct_discerns", discerns)
end

function arcana.check_discern(data, spell_is_sorcery, more_override)
  local discerns = load_discerns()
  local discern_data = discerns[data.abbrev] or {}
  local function dd_empty()
    for _ in pairs(discern_data) do return false end
    return true
  end
  if data.symbiosis or spell_is_sorcery then
    if dd_empty() or discern_data.min == nil or more_override then
      equipment.retreat()
      local discern_result = exchange("discern " .. interp(data.abbrev),
        { "(?i)requires at minimum \\d+ mana streams" })
      local match = dr.captures("requires at minimum (\\d+) mana streams",
                                discern_result)
      if match then
        discern_data.mana = tonumber(match[2])
        discern_data.cambrinth = nil
        discern_data.min = tonumber(match[2])
        discern_data.more = more_override or 0
      end
    end
    arcana.calculate_mana(discern_data.min, discern_data.more, discern_data,
                          false)
  elseif dd_empty() or discern_data.time_stamp == nil
      or os.time() - discern_data.time_stamp
         > (tonumber(setting("check_discern_timer_in_hours")) or 0) * 60 * 60
      or discern_data.more ~= nil then
    discern_data.time_stamp = os.time()
    equipment.retreat()
    local discern = exchange("discern " .. interp(data.abbrev), {
      "(?i)The spell requires at minimum \\d+ mana streams and you think you can reinforce it with \\d+ more",
      "(?i)You don't think you are able to cast this spell",
      "(?i)You have no idea how to cast that spell",
      "(?i)You don't seem to be able to move to do that",
    })
    if discern == "You have no idea how to cast that spell" then
      -- Unknown spell = configuration error: HARD STOP (user law
      -- 2026-09-17), never a silent mana=1 fallback that casts anyway.
      error("FATAL: the game says this character cannot cast '"
            .. interp(data.abbrev) .. "' (discern: \"" .. discern
            .. "\"). Remove it from this character's spell configuration.", 0)
    elseif dr.match("(?i)you don't think you are able", discern)
        or discern == "You don't seem to be able to move to do that" then
      discern_data.mana = 1
      discern_data.cambrinth = nil
    else
      local match = dr.captures(
        "(?i)minimum (\\d+) mana streams and you think you can reinforce it with (\\d+) more",
        discern)
      if match then
        arcana.calculate_mana(tonumber(match[2]), tonumber(match[3]),
                              discern_data, data.cyclic or data.ritual)
      end
    end
  end
  dr.wait_roundtime()
  discerns[data.abbrev] = discern_data
  save_discerns(discerns)
  data.mana = discern_data.mana
  data.cambrinth = discern_data.cambrinth
  return data
end

function arcana.calculate_mana(min, more, discern_data, cyclic_or_ritual)
  local total = (min or 0) + (more or 0)
  total = math.floor(total * (tonumber(setting("prep_scaling_factor")) or 0))
  discern_data.mana = math.max(math.ceil(total / 5.0), min or 0)
  local remaining = total - discern_data.mana
  local items = normalize_cambrinth_items()
  local num_charges = cambrinth_num_charges()
  items = camb_state -- num_charges==0 empties the mirror (Lich ||= 0 path)
  local total_cambrinth_cap = 0
  for _, item in ipairs(items) do
    total_cambrinth_cap = total_cambrinth_cap + (tonumber(item.cap) or 0)
  end
  local charges_count_floor =
    remaining >= num_charges and num_charges or 1
  for _, item in ipairs(items) do
    item.charges = math.ceil(((tonumber(item.cap) or 0) / total_cambrinth_cap)
                             * charges_count_floor)
  end
  local total_cambrinth_charges = 0
  for _, item in ipairs(items) do
    total_cambrinth_charges = total_cambrinth_charges + (item.charges or 0)
  end
  if remaining > total_cambrinth_cap then
    discern_data.mana = discern_data.mana + (remaining - total_cambrinth_cap)
    remaining = total - discern_data.mana
  end
  if cyclic_or_ritual or total_cambrinth_charges == 0 then
    discern_data.cambrinth = nil
    discern_data.mana = discern_data.mana + remaining
  elseif remaining > 0 then
    local total_cambrinth_mana = math.min(remaining, total_cambrinth_cap)
    for index, item in ipairs(items) do
      discern_data.cambrinth = discern_data.cambrinth or {}
      -- Ruby Integer division.
      local charge_amount =
        math.floor(total_cambrinth_mana / total_cambrinth_charges)
        * (item.charges or 0)
      discern_data.cambrinth[index] = {}
      local slots = discern_data.cambrinth[index]
      for i = 0, charge_amount - 1 do
        local slot = (i % (item.charges or 1)) + 1
        slots[slot] = (slots[slot] or 0) + 1
      end
    end
  else
    discern_data.cambrinth = nil
  end
end

function arcana.check_to_harness(should_harness)
  if not should_harness then return false end
  if not dr.spells.harnessing_enabled() then return false end
  if combat_state.skill_xp("Attunement") > combat_state.skill_xp("Arcana") then
    return false
  end
  return true
end

---------------------------------------------------------------------------
-- Avtalia (dormant: no avtalia trader in the roster; the companion
-- script does not exist in GrayDR — Script.running?('avtalia') is
-- constant false, so invoke_avtalia early-returns faithfully).
---------------------------------------------------------------------------

local AVTALIA_SCRIPT_RUNNING = false

local function load_avtalia()
  return dr.vars.get("ct_avtalia") or {}
end

function arcana.update_avtalia()
  exchange("focus cambrinth", {
    "^The .+ pulses? .+ (\\d+)",
    "(?i)dim, almost magically null",
    "(?i)^You let your magical senses wander",
  })
  dr.wait_roundtime()
end

function arcana.invoke_avtalia(cambrinth, dedicated_camb_use, invoke_amount)
  if not cambrinth then return end
  if not AVTALIA_SCRIPT_RUNNING then return end

  dr.spells.invoke(cambrinth, dedicated_camb_use, invoke_amount)
  local avtalia = load_avtalia()
  local entry = avtalia[cambrinth] or {}
  entry.mana = (entry.mana or 0)
    - math.min(combat_state.mana(), invoke_amount or 0)
  avtalia[cambrinth] = entry
  dr.vars.set("ct_avtalia", avtalia)
end

-- Ruby Hash#max_by PAIR: { name, {mana=, cap=, time_seen=} } or nil.
function arcana.choose_avtalia(charge_needed, mana_percentage)
  local best = nil
  for camb, data in pairs(load_avtalia()) do
    if data.time_seen and data.cap and data.mana
        and os.time() - data.time_seen < 600.0
        and (data.mana / data.cap) * 100 >= (mana_percentage or 0)
        and data.mana > (charge_needed or 0) / 10 then
      if best == nil or data.mana > best[2].mana then
        best = { camb, data }
      end
    end
  end
  return best
end

---------------------------------------------------------------------------
-- Warrior Mage elemental charge, perceive mana.
---------------------------------------------------------------------------

-- 0 (none) to 11 (max); 0 for non-WM. Consumed by
-- GameState:can_use_barrage_attack.
function arcana.check_elemental_charge()
  if not combat_state.warrior_mage() then return 0 end

  local result = exchange("pathway sense", CHARGE_LEVELS)
  for index, pattern in ipairs(CHARGE_LEVELS) do
    if dr.match(pattern, result) then return index - 1 end
  end
  return nil
end

-- DRCA.perc_mana (common-arcana.rb:704-734): DRCT.find_empty_room's mana
-- gate consumes it for non-Moon-Mage non-Trader characters.
-- MANA_MAP (drvariables.rb:334-339), verbatim tiers.
local MANA_MAP = {
  weak = { "dim", "glowing", "bright" },
  developing = { "faint", "muted", "glowing", "luminous", "bright" },
  improving = { "faint", "hazy", "flickering", "shimmering", "glowing",
                "lambent", "shining", "fulgent", "glaring" },
  good = { "faint", "dim", "hazy", "dull", "muted", "dusky", "pale",
           "flickering", "shimmering", "pulsating", "glowing", "lambent",
           "shining", "luminous", "radiant", "fulgent", "brilliant",
           "flaring", "glaring", "blazing", "blinding" },
}

-- parse_mana_message: the tier keyword picks the list ('good' is the
-- fallback, not a keyword); value = 1-based index of the LAST word;
-- unknown adjective silently reads as 1 (Ruby nil.to_i + 1).
function arcana.parse_mana_message(mana_message)
  local text = tostring(mana_message or "")
  local levels
  if string.find(text, "weak", 1, true) then
    levels = MANA_MAP.weak
  elseif string.find(text, "developing", 1, true) then
    levels = MANA_MAP.developing
  elseif string.find(text, "improving", 1, true) then
    levels = MANA_MAP.improving
  else
    levels = MANA_MAP.good
  end
  local adjective = nil
  for _, word in ipairs(equipment.split_words(text)) do adjective = word end
  for index, level in ipairs(levels) do
    if level == adjective then return index end
  end
  return 1
end

-- nil for Barbarian/Thief/Trader/Commoner (callers' `nil >= n`
-- nil-flows falsy under the NilClass patch — mirror at call sites).
function arcana.perc_mana()
  if combat_state.barbarian() or combat_state.thief()
      or combat_state.trader() or combat_state.guild() == "Commoner" then
    return nil
  end
  local mana_message =
    exchange("perc", { "(?i)^You reach out with your .* and (see|hear) \\w+" })
  return arcana.parse_mana_message(mana_message)
end

return arcana
