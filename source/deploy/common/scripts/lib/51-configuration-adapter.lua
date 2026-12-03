-- Shared activity configuration adapter. User-owned projected settings are
-- authoritative; the checked-in per-character tables remain temporary
-- compatibility defaults while existing profiles move into engine.yaml.

dr.configuration = dr.configuration or {}
local configuration = dr.configuration
local WHITESPACE = { [" "] = true, ["\t"] = true, ["\r"] = true, ["\n"] = true }

local function deep_copy(value, seen)
  if type(value) ~= "table" then return value end
  seen = seen or {}
  if seen[value] then return seen[value] end
  local copy = {}
  seen[value] = copy
  for key, child in pairs(value) do
    copy[key] = deep_copy(child, seen)
  end
  return copy
end

local function is_sequence(value)
  if type(value) ~= "table" then
    return false
  end
  for key in pairs(value) do
    if type(key) ~= "number" or key < 1 or key % 1 ~= 0 then
      return false
    end
  end
  return next(value) ~= nil
end

local function deep_overlay(base, override)
  local result = deep_copy(base or {})
  for key, value in pairs(override or {}) do
    if type(value) == "table" and type(result[key]) == "table"
        and not is_sequence(value) and not is_sequence(result[key]) then
      result[key] = deep_overlay(result[key], value)
    else
      result[key] = deep_copy(value)
    end
  end
  return result
end

local function projected_table(path)
  local value, why = dr.settings.get(path)
  if value == nil then
    if why == "unknown_setting" or why == "unavailable" then
      return nil, why
    end
    error("unable to read " .. path .. ": " .. tostring(why), 0)
  end
  if type(value) ~= "table" then
    error(path .. " must be a configuration object", 0)
  end
  return deep_copy(value), "settings"
end

local function compatibility_table(values)
  if type(values) ~= "table" then return nil end
  local value = values[dr.character()]
  if type(value) ~= "table" then return nil end
  return deep_copy(value)
end

function configuration.activity(path, compatibility_values)
  local value, source = projected_table(path)
  if value then return value, source end
  value = compatibility_table(compatibility_values)
  if value then return value, "compatibility" end
  return nil, source
end

function configuration.text(value)
  local result = tostring(value or "")
  local first, last = 1, #result
  while first <= last and WHITESPACE[string.sub(result, first, first)] do
    first = first + 1
  end
  while last >= first and WHITESPACE[string.sub(result, last, last)] do
    last = last - 1
  end
  return string.sub(result, first, last)
end

local function setting(path)
  local value, why = dr.settings.get(path)
  if value == nil and why ~= "unknown_setting" and why ~= "unavailable" then
    error("unable to read " .. path .. ": " .. tostring(why), 0)
  end
  return value
end

-- One character-level cambrinth configuration is shared by every casting
-- consumer. Activity profiles still own spell-specific charge amounts, but
-- never the identity or capacity of the physical cambrinth item.
function configuration.apply_magic_cast_settings(value)
  value = deep_copy(value or {})
  local cambrinth = configuration.text(setting("magic.cambrinth"))
  local cap = tonumber(setting("magic.cambrinth_cap"))
  local exact = setting("magic.cambrinth_invoke_exact_amount")
  if cambrinth ~= "" then value.cambrinth = cambrinth end
  if cap ~= nil then value.cambrinth_cap = cap end
  if exact ~= nil then value.cambrinth_invoke_exact_amount = exact == true end
  value.tarantula_noun = configuration.text(
    setting("activities.tarantula_noun"))
  if value.tarantula_noun == "" then
    value.tarantula_noun = "harvester spider"
  end
  value.trash_container = configuration.text(
    setting("character.trash_container"))
  if value.trash_container == "" then value.trash_container = nil end
  value.cambrinth_items = nil
  -- stored_cambrinth is a real user flag (restored 2026-08-22: future
  -- characters keep cambrinth in a container). One key; combat-state
  -- reads the same name. Default false = worn.
  value.stored_cambrinth = setting("stored_cambrinth") == true
  -- One runestone home (user 2026-08-23): magic.runestone_storage is the
  -- single setting for every casting path; the per-activity copies were
  -- removed from the schemas.
  local runestones = configuration.text(setting("magic.runestone_storage"))
  if runestones ~= "" then value.runestone_storage = runestones end
  return value
end

-- Guild comes from the engine's INFO bootstrap, never configuration
-- (user directive 2026-08-22: the game already tells us; an unset
-- character.guild sent a Barbarian down the caster branch live).
local function live_guild()
  if dr.char_info == nil then return "" end
  local info = dr.char_info()
  if type(info) ~= "table" then return "" end
  return configuration.text(info.guild)
end

-- Ability-guild entries (Barbarian berserks/meditations, Thief khri) were
-- plain strings for their entire Lich and GrayDR history, and every
-- consumer — buffs.lua's guild branches, combat's setup_barb_buff_flags,
-- activate_khri — was written against that shape. The 2026-08-29 Studio
-- schema migration stores them as name-only OBJECTS in the YAML so the
-- typed editor can exist. Restore the legacy runtime shape HERE, once,
-- instead of chasing string assumptions through every consumer (two were
-- missed live that day: buffs.lua:87 and 64-combat-processes:5923).
-- Entries with more than a name (spell defs) pass through untouched, and
-- caster guilds are left alone entirely: their branch indexes entries as
-- tables, and a name-only spell added in the Studio must stay one.
local function restore_ability_strings(value)
  if value.guild ~= "Barbarian" and value.guild ~= "Thief" then return end
  for _, set in pairs(value.sets or {}) do
    if type(set) == "table" then
      for index, entry in ipairs(set) do
        if type(entry) == "table" and type(entry.name) == "string" then
          -- A switch saved as No is no option at all (a khri's "Kneel
          -- if the khri is refused" = No stays a plain name).
          local keys = 0
          for _, option in pairs(entry) do
            if option ~= false then keys = keys + 1 end
          end
          if keys == 1 then set[index] = entry.name end
        end
      end
    end
  end
end

-- A buff set in the YAML is an object { cast_before = {scripts}, buffs =
-- {entries} } (Studio shape since 2026-09-30; the engine migrates the old
-- bare list on load). Every consumer was written against the bare list,
-- so the runtime shape stays: value.sets[name] is the entry list and the
-- scripts a set is cast before live in value.cast_before[name].
local function unwrap_set_objects(value)
  value.cast_before = value.cast_before or {}
  for name, set in pairs(value.sets or {}) do
    if type(set) == "table" and set[1] == nil
        and (set.buffs ~= nil or set.cast_before ~= nil) then
      value.cast_before[name] = set.cast_before or {}
      value.sets[name] = set.buffs or {}
    end
  end
end

function configuration.buff_configuration()
  local value, source = projected_table("magic.buff_configuration")
  if value then
    value = configuration.apply_magic_cast_settings(value)
    local guild = live_guild()
    if guild ~= "" then value.guild = guild end
    unwrap_set_objects(value)
    restore_ability_strings(value)
    return value, source
  end
  value = compatibility_table(dr_buff_config)
  if value then
    value = configuration.apply_magic_cast_settings(value)
    local guild = live_guild()
    if guild ~= "" then value.guild = guild end
    unwrap_set_objects(value)
    restore_ability_strings(value)
    return value, "compatibility"
  end
  return nil, source
end

-- Cast gating thresholds are configuration (magic.training advanced
-- fields, user 2026-08-23); 40/80 here mirrors the manifest defaults
-- for unset values and must stay in sync with them.
local function apply_training_thresholds(value)
  value.mana_threshold = tonumber(value.mana_threshold) or 40
  value.concentration_threshold =
    tonumber(value.concentration_threshold) or 80
  return value
end

function configuration.magic_training()
  local value, source = projected_table("magic.training")
  local compatibility = compatibility_table(dr_magic_training_config)
  if value then
    value = deep_overlay(compatibility, value)
    if configuration.text(value.room) == "" and compatibility then
      value.room = compatibility.room
    end
    return apply_training_thresholds(
      configuration.apply_magic_cast_settings(value)), source
  end
  if compatibility then
    return apply_training_thresholds(
      configuration.apply_magic_cast_settings(compatibility)), "compatibility"
  end
  return nil, source
end
