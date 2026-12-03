-- barb-magic -- Master Train's embedded Barb_Magic routine.

local support = dr.activity_support
local character = dr.character()

local PORTED = {
  Dehaka = {
    abilities = { "Avalanche", "Wildfire", "Tenacity" },
    sit_to_meditate = false,
  },
}

local raw_config = dr.configuration.activity("activities.barb_magic", PORTED)
if not raw_config then
  return { ok = false, status = "not_configured",
           error = "no Barb_Magic configuration for " .. tostring(character) }
end

if type(raw_config.abilities) ~= "table" or #raw_config.abilities == 0 then
  error("activities.barb_magic.abilities must be a non-empty ordered list", 0)
end
local abilities = {}
for index, value in ipairs(raw_config.abilities) do
  local name = dr.configuration.text(value)
  if name == "" then
    error("activities.barb_magic.abilities[" .. index .. "] cannot be blank", 0)
  end
  if not dr.spells.ability(name) then
    error("activities.barb_magic contains an ability that is not under"
          .. " abilities: in data/spell-messages.yaml: " .. name, 0)
  end
  abilities[#abilities + 1] = name
end
local sit_to_meditate = raw_config.sit_to_meditate
if sit_to_meditate == nil then sit_to_meditate = false end
if type(sit_to_meditate) ~= "boolean" then
  error("activities.barb_magic.sit_to_meditate must be true or false", 0)
end
local config = {
  abilities = abilities,
  sit_to_meditate = sit_to_meditate,
}

local function retreat()
  support.command("retreat", {
    "(?i)You retreat|already as far away|You try to back away|You sneak back",
    "(?i)You are unable to retreat|You must stand|You should stand",
  }, { timeout_ms = 6000 })
end

-- A kill while seated for meditation must not leave the character
-- sitting; the wind-down walk would fail.
local seated = false
dr.activities.set_stop_handler(function()
  if seated then dr.send("stand") end
end)

local function sit()
  local result = support.command("sit", {
    "(?i)You sit|You are already|You rise", "(?i)While swimming",
  }, { timeout_ms = 6000 })
  if result.reason == "match" and result.pattern_index == 1 then
    seated = true
    return true
  end
  return false
end

local function activate(name, retries)
  if retries <= 0 then
    dr.log("[Barb_Magic] exhausted retries for " .. name .. "; continuing.")
    return false
  end
  local ability = dr.spells.ability(name)
  if not ability then
    dr.log("[Barb_Magic] unknown configured ability " .. name .. "; continuing.")
    return false
  end

  dr.wait_roundtime()
  if ability.kind == "meditation" and config.sit_to_meditate then
    retreat()
    if not sit() then
      dr.log("[Barb_Magic] cannot sit in the current water depth for "
             .. name .. "; continuing.")
      support.fix_standing(); seated = false
      return false
    end
  end

  local result = support.command(ability.start, {
    ability.activated,
    "(?i)You have not been trained|But you are already|But you are currently"
      .. "|You are already|You're already|Your inner fire lacks"
      .. "|find yourself lacking the inner fire",
    "(?i)You should stand", "(?i)You must be sitting",
    "(?i)You must be unengaged", "(?i)While swimming",
  })

  local success = false
  if result.reason ~= "match" then
    dr.log("[Barb_Magic] " .. ability.start .. " failed: "
           .. tostring(result.reason))
  elseif result.pattern_index == 5 then
    retreat()
    success = activate(name, retries - 1)
  elseif result.pattern_index == 4 then
    retreat()
    if sit() then
      success = activate(name, retries - 1)
    else
      dr.log("[Barb_Magic] cannot sit in the current water depth for "
             .. name .. "; continuing.")
    end
  elseif result.pattern_index == 3 then
    support.fix_standing(); seated = false
    success = activate(name, retries - 1)
  elseif result.pattern_index == 2 then
    success = dr.match("(?i)already|currently starting a meditation",
                       tostring(result.match or ""))
  elseif result.pattern_index == 1 then
    -- The user's original routine: type it, wait out the roundtime, move
    -- on. master-train.lic's extra meditation_pause_timer sleep was a
    -- combat-trainer graft they never used (removed 2026-08-22).
    dr.wait_roundtime()
    dr.log("[Barb_Magic] activated or renewed " .. name .. ".")
    success = true
  else
    dr.log("[Barb_Magic] " .. ability.start .. " was not ready: "
           .. tostring(result.match or result.reason))
  end
  support.fix_standing(); seated = false
  return success
end

dr.log("[Barb_Magic] activating configured abilities in order: "
       .. table.concat(config.abilities, ", ") .. ".")
local activated = 0
for _, name in ipairs(config.abilities) do
  if activate(name, 3) then activated = activated + 1 end
end
dr.log("[Barb_Magic] completed its configured ability pass.")
return { ok = true, status = "complete", activated = activated,
         attempted = #config.abilities }
