-- om -- create and load Osrel Meraud using one exact deity favor orb.
-- Faithful native counterpart of Lich om.lic.  It never uses the ambiguous
-- `get my orb`, which can select an unrelated memory orb.

local support = dr.activity_support
local equipment = dr.equipment

local function valid_outcome(name, outcome)
  if type(outcome) ~= "table" or outcome.ok ~= true then
    local detail = type(outcome) == "table"
      and (outcome.error or outcome.status) or "no result"
    error(name .. " did not complete successfully: " .. tostring(detail), 0)
  end
  if type(outcome.failures) == "table" and #outcome.failures > 0 then
    error(name .. " failed: " .. table.concat(outcome.failures, ", "), 0)
  end
  return outcome
end

local function has_spell(set, wanted)
  for _, spell in ipairs(type(set) == "table" and set or {}) do
    if type(spell) == "table" and spell.name == wanted then return true end
  end
  return false
end

local function run()
  local character_info = type(dr.char_info) == "function"
    and (dr.char_info() or {}) or {}
  if tostring(character_info.guild or "") ~= "Cleric" then
    error("om requires a Cleric", 0)
  end
  if dr.spells.active()["Osrel Meraud"] then
    return { ok=true, status="already_active" }
  end

  local config, why = dr.configuration.buff_configuration()
  if type(config) ~= "table" or type(config.sets) ~= "table" then
    error("Osrel Meraud requires magic.buff_configuration: "
          .. tostring(why or "not configured"), 0)
  end
  if not has_spell(config.sets.create_om, "Osrel Meraud") then
    error("create_om must explicitly contain Osrel Meraud", 0)
  end
  if type(config.sets.buff_om) ~= "table" then
    error("buff_om must be configured for Osrel Meraud", 0)
  end
  if not dr.activities.exists("buffs") then
    error("buffs activity is unavailable; cannot create Osrel Meraud", 0)
  end

  local god = dr.configuration.text(config.osrel_favor_god
    or support.setting("osrel_favor_god", ""))
  if god == "" then error("osrel_favor_god is not configured", 0) end
  local safe_room = tonumber(support.setting("safe_room", 0)) or 0
  if safe_room <= 0 then
    error("a positive safe room is required for Osrel Meraud creation", 0)
  end

  local orb = god .. " orb"
  -- Lich's DRCI.exists? is an active TAP query, not a lookup in the shallow
  -- inventory projection.  Favor stows the new orb inside a container, so
  -- preserve that recursive parser behavior here.
  if not equipment.drci_exists(orb) then
    if not dr.activities.exists("favor") then
      error("favor activity is unavailable; cannot obtain the " .. orb, 0)
    end
    valid_outcome("favor", dr.activities.run("favor", {
      coordinator="om", arguments=god, argv={god},
    }))
  end
  if not equipment.drci_exists(orb) then
    error("Unable to obtain the configured " .. orb, 0)
  end

  support.walk(safe_room, "the safe room for Osrel Meraud")
  local got = support.command("get my " .. orb, {
    "(?i)You get|already holding", "(?i)What were|I could not find",
  })
  if got.reason ~= "match" or got.pattern_index ~= 1 then
    error("Unable to hold the configured " .. orb, 0)
  end
  local active = dr.spells.active()
  for _ = 1, 6 do
    valid_outcome("create_om", dr.activities.run("buffs", {
      coordinator="om", arguments="create_om",
    }))
    dr.wait_ms(5000)
    active = dr.spells.active()
    if active["Osrel Meraud"] then break end
  end
  if not active["Osrel Meraud"] then
    error("Osrel Meraud creation failed after 6 attempts; lower its mana", 0)
  end

  valid_outcome("buff_om", dr.activities.run("buffs", {
    coordinator="om", arguments="buff_om",
  }))
  active = dr.spells.active()
  local missing = {}
  for _, spell in ipairs(config.sets.buff_om) do
    if type(spell) == "table" and not active[spell.name] then
      missing[#missing + 1] = spell.name
    end
  end
  if #missing > 0 then
    error("Osrel Meraud is missing link(s): "
          .. table.concat(missing, ", "), 0)
  end
  return { ok=true, status="created", favor_god=god }
end

local ok, outcome = pcall(run)
if ok then return outcome end
return { ok=false, status="failed", error=tostring(outcome) }
