-- buffs: cast a named buff set once (the Lich buff.lic niche).
--   .buffs             cast the "default" set
--   .buffs SET         cast the named set (see lib/50-buff-sets.lua)
--   .buffs list        show this character's sets
--   .buffs [SET] force recast everything even if active
--   .buffs [SET] strict keep going until every buff sticks
--   .buffs set=NAME    list spells in one set (Lich buff.lic syntax)
-- Buff sets live in lib/50-buff-sets.lua — edit, then just re-run.

local context = ... or {}
local support = dr.activity_support
local args = support.argv(context)

local function message(text)
  dr.log("buffs: " .. text)
end

local character = dr.character()
local config = select(1, dr.configuration.buff_configuration())
if not config or type(config.sets) ~= "table" then
  message("no buff sets are defined for " .. (character ~= "" and character
          or "this character")
          .. " — configure magic.buff_configuration in engine.yaml")
  return { ok = true, status = "not-configured" }
end

-- Argument parsing: flags in any order; the first non-flag word is the
-- set name.
local set_name = "default"
local show_set = nil
local force = false
local strict = false
local list_only = false
for _, arg in ipairs(args) do
  local word = string.lower(arg)
  if word == "force" then force = true
  elseif word == "strict" then strict = true
  elseif word == "list" then list_only = true
  elseif string.sub(word, 1, 4) == "set=" then show_set = string.sub(arg, 5)
  else set_name = arg end
end

if show_set then
  local shown = config.sets[show_set]
  if not shown then
    message("no set named '" .. show_set .. "'")
    return { ok = false, status = "set-not-found" }
  end
  message("spells under set '" .. show_set .. "':")
  for _, entry in ipairs(shown) do
    message("  - " .. (type(entry) == "table" and entry.name or entry))
  end
  return { ok = true, status = "listed" }
end

if list_only then
  for name, set in pairs(config.sets) do
    message("set '" .. name .. "':")
    for _, entry in ipairs(set) do
      message("  - " .. (type(entry) == "table" and entry.name or entry))
    end
  end
  return { ok = true, status = "listed" }
end

local set = config.sets[set_name]
if not set then
  message("no set named '" .. set_name .. "' — try: .buffs list")
  return { ok = false, status = "set-not-found" }
end

-- The Osrel Meraud sets know what they are (user rule 2026-09-07: "what
-- scenario would you ever uncheck it?"). Every spell in the orb set is
-- TOUCHED into the orb, and the orb-creation set casts on the orb; no
-- per-spell cast command is needed or read for them. Lich's profile
-- carried `cast: touch orb` on each orb entry by hand; two spells added
-- in the Studio without it were cast normally and never linked.
local ORB_SET_CAST = { buff_om = "touch orb", create_om = "cast my orb" }
if ORB_SET_CAST[set_name] then
  local linked = {}
  for index, entry in ipairs(set) do
    if type(entry) == "table" then
      local copy = {}
      for key, value in pairs(entry) do copy[key] = value end
      copy.cast = ORB_SET_CAST[set_name]
      linked[index] = copy
    else
      linked[index] = entry
    end
  end
  set = linked
end

message("casting set '" .. set_name .. "' for " .. character)

local osrel_amount = config.osrel_amount
  or dr.activity_support.setting("osrel_amount", nil)
if osrel_amount then
  local harness = config.osrel_harness
  if harness == nil then
    harness = not dr.activity_support.setting("osrel_no_harness", false)
  end
  dr.spells.infuse_om(harness == true, osrel_amount)
end

-- Each entry is routed by WHICH REGISTRY its name is in (user decision
-- 2026-09-17): a spell casts, a Barbarian ability activates, a Thief's
-- khri (the game's own mechanism, no registry) activates; a name in no
-- registry is a loud stop, never a guess.
local function entry_name(entry)
  -- Entries were bare strings until the 2026-08-29 migration to
  -- name-only objects; accept both shapes like every other consumer.
  return type(entry) == "table" and entry.name or entry
end

local function route(entry)
  local name = entry_name(entry)
  local kind = dr.spells.kind(name)
  if kind then return kind end
  if config.guild == "Thief" then return "khri" end
  error("FATAL: '" .. tostring(name) .. "' is in this character's buff set but"
        .. " not in the spell registry (data/spell-messages.yaml): not a spell,"
        .. " not a Barbarian ability. Add it there or remove it from the set.", 0)
end

local function activate_ability(name, failures)
  local inner_fire = tonumber(dr.vital("mana")) or 100
  local floor = config.inner_fire_threshold or 0
  if inner_fire < floor then
    message("holding: inner fire " .. inner_fire .. " is under " .. floor)
    return false
  end
  local active = dr.spells.active()
  if force or not active[name] then
    local ok, why = dr.spells.activate_barb(name, config)
    if ok then message(name .. ": on")
    else
      message(name .. ": FAILED (" .. tostring(why) .. ")")
      failures[#failures + 1] = name
    end
    dr.handoff.checkpoint("after completing a buff ability")
  end
  return true
end

-- The buff's "Kneel if the khri is refused" rides on its entry.
local function activate_khri(entry, failures)
  local kneel = type(entry) == "table" and entry.kneel_if_refused == true
  entry = entry_name(entry)
  local ok, why = dr.spells.activate_khri(entry, { kneel_if_refused = kneel })
  if ok then message(entry .. ": on")
  else
    message(entry .. ": FAILED (" .. tostring(why) .. ")")
    failures[#failures + 1] = entry
  end
  dr.handoff.checkpoint("after completing a Khri activation")
end

local function activate_round(missing_only)
  local failures = {}
  -- The cast/activate exchanges themselves are checkpoint-free (atomic
  -- under a graceful kill), so give each round an explicit boundary.
  support.graceful_checkpoint()
  local active = dr.spells.active()
  local daylight = (dr.field("world") or {}).daylight
  local time_checked = daylight ~= nil
  for _, entry in ipairs(set) do
    support.graceful_checkpoint()
    local kind = route(entry)
    if type(entry) == "table" and type(entry.pet_type) == "string"
        and entry.pet_type ~= "" then
      -- A pet buff (Studio "Pet") is the hunt's alone: cast while the pet
      -- is in the room, never here (Brachius 2026-10-07, Vigor on the Guardian
      -- Spirit warrior; a pre-hunt pass sent "cast warrior" with no warrior).
      message(entry_name(entry) .. " on the " .. entry.pet_type
              .. ": skipped here; the hunt casts it while the pet is out")
    elseif kind == "ability" then
      if not activate_ability(entry_name(entry), failures) then
        return { "inner fire too low" }
      end
    elseif kind == "khri" then
      activate_khri(entry, failures)
    elseif dr.fissure and entry_name(entry) == dr.fissure.SPELL then
      -- Ethereal Fissure is not in the Active Spells window; the fissure
      -- module reads CONC and decides (keep / close and recast / cast).
      local def = type(entry) == "table" and entry or { name = entry }
      dr.fissure.ensure(def, config)
      dr.handoff.checkpoint("after completing a buff cast")
    else
      local def = type(entry) == "table" and entry or { name = entry }
      if (def.day or def.night) and not time_checked then
        dr.command("time")
        daylight = (dr.field("world") or {}).daylight
        time_checked = true
      end
      local allowed = (not def.day or daylight == true)
        and (not def.night or daylight == false)
      if not allowed then
        message(def.name .. ": skipped for current day/night state")
      end
      local due = force or dr.spells.needs(def.name, def, active)
      due = due and allowed
      if missing_only then due = allowed and active[def.name] == nil end
      if allowed and not due then
        message(def.name .. ": already active ("
                .. tostring(active[def.name]) .. " min left)")
      end
      if due then
        dr.spells.wait_for_resources(config.mana_threshold or 40,
                                     config.concentration_threshold or 80)
        message("casting " .. def.name)
        local ok, why = dr.spells.cast(def, config)
        if ok then
          message(def.name .. ": cast")
        else
          message(def.name .. ": FAILED (" .. tostring(why) .. ")")
          failures[#failures + 1] = def.name
        end
        dr.handoff.checkpoint("after completing a buff cast")
        active = dr.spells.active()
      end
    end
  end
  return failures
end

local failures = activate_round(false)

if strict then
  -- Lich buff.lic intentionally has no attempt cap in strict mode.
  local round = 2
  while true do
    local active = dr.spells.active()
    local missing = {}
    for _, entry in ipairs(set) do
      local name = entry_name(entry)
      if type(entry) == "table" and type(entry.pet_type) == "string"
          and entry.pet_type ~= "" then
        -- a pet buff is never cast here (above), so never waited for
      elseif route(entry) == "khri" then
        -- khri entries can hold several abilities; recheck via activate
        missing[#missing + 1] = entry
      elseif dr.fissure and name == dr.fissure.SPELL then
        -- never in the Active Spells window; the module already settled it
      elseif not active[name] then
        missing[#missing + 1] = name
      end
    end
    if #missing == 0 then break end
    message("strict round " .. round .. ": " .. #missing .. " not active yet")
    failures = activate_round(true)
    round = round + 1
  end
end

if failures and #failures > 0 then
  message("done, with failures: " .. table.concat(failures, ", "))
else
  message("done — all buffs handled")
end

-- Lich buff.lic exits normally after its pass whether or not every cast
-- landed; a backfire is a game roll the next pass recasts. Reporting it as
-- a failure made master-train stop the whole plan (Croflux, Swirling Winds
-- "barely backfires", 2026-09-11). The names stay in `unfinished` for
-- callers that want them; `failures` is the fatal channel and stays empty.
return { ok = true, status = "complete", failures = {},
         unfinished = failures or {} }
