-- DRCS (common-summoning.rb) — Warrior Mage summoned weapons. Ported
-- 2026-09-11 for the Summoning trainer (summoning.lic). Command texts and
-- response arms are verbatim Lich; the moon-mage branch and shaping are
-- NOT ported yet (they need DRCMM.hold_moon_weapon and
-- identify_summoned_weapon) and raise a clear error, exactly the seam
-- 63-combat-state already guarded.

dr.summoning = dr.summoning or {}
local summoning = dr.summoning

local LACK_CHARGE = "You lack the elemental charge"

local SUMMON_WEAPON_RESPONSES = { LACK_CHARGE, "you draw out" }

local BREAK_WEAPON_RESPONSES = {
  "Focusing your will", "disrupting its matrix", "You can't break",
  "Break what",
}

local SUMMON_ADMITTANCE_RESPONSES = {
  "You align yourself to it", "further increasing your proximity",
  "Going any further while in this plane would be fatal",
  "Summon allows Warrior Mages to draw", "You are a bit too distracted",
}

local function support() return dr.activity_support end
local function equipment() return dr.equipment end

local function guild()
  local info = dr.char_info and dr.char_info() or {}
  return string.lower(tostring(info.guild or ""))
end

local function message(text)
  dr.log("DRCS: " .. text)
end

-- DRC.bput semantics via the shared command helper: returns the matched
-- arm text (or nil).
local function exchange(command, arms, timeout_ms)
  local result = support().command(command, arms,
                                   { timeout_ms = timeout_ms or 15000 })
  if result.reason ~= "match" then return nil end
  return arms[result.pattern_index]
end

local function settle()
  dr.wait_ms(1000)
  dr.wait_roundtime()
  support().fix_standing()
end

-- DRCS.summon_admittance: loop until aligned; "too distracted" retreats
-- first (combat), exactly like Lich.
function summoning.summon_admittance()
  while true do
    local result = exchange("summon admittance", SUMMON_ADMITTANCE_RESPONSES)
    if result == "You are a bit too distracted" then
      equipment().retreat()
    else
      break
    end
  end
  settle()
end

-- DRCS.get_ingot / stow_ingot: an ingot is optional; without one the
-- weapon is plain, which is all the trainer needs.
local function get_ingot(ingot, swap)
  if not ingot or ingot == "" then return true end
  if not equipment().drci_get_item(tostring(ingot) .. " ingot") then
    message("Could not get " .. tostring(ingot) .. " ingot")
    return false
  end
  if swap then exchange("swap", { "You move" }) end
  return true
end

local function stow_ingot(ingot)
  if not ingot or ingot == "" then return true end
  if not equipment().drci_put_away_item(tostring(ingot) .. " ingot") then
    message("Could not stow " .. tostring(ingot) .. " ingot")
    return false
  end
  return true
end

-- DRCS.summon_weapon(moon, element, ingot, skill). Returns true when the
-- game drew a weapon out.
function summoning.summon_weapon(_moon, element, ingot, skill)
  local who = guild()
  if who == "moon mage" then
    error("dr.summoning: the moon-mage weapon path (DRCMM.hold_moon_weapon)"
          .. " is not ported", 0)
  elseif who ~= "warrior mage" then
    message("Unable to summon weapons as a " .. tostring(who))
    return false
  end
  if not get_ingot(ingot, true) then return false end
  local command = "summon weapon"
  if element and element ~= "" then command = command .. " " .. element end
  if skill and skill ~= "" then command = command .. " " .. skill end
  local result = exchange(command, SUMMON_WEAPON_RESPONSES)
  if result == LACK_CHARGE then
    summoning.summon_admittance()
    result = exchange(command, SUMMON_WEAPON_RESPONSES)
  end
  stow_ingot(ingot)
  settle()
  return result == "you draw out"
end

-- DRCS.break_summoned_weapon(item): the weapon is held in one hand and
-- the other hand is empty (the trainer stows hands first).
function summoning.break_summoned_weapon(item)
  if item == nil or item == "" then return nil end
  return exchange("break my " .. tostring(item), BREAK_WEAPON_RESPONSES)
end

function summoning.shape_summoned_weapon()
  error("dr.summoning: shape_summoned_weapon (identify_summoned_weapon /"
        .. " WM_SHAPE_FAILURES) is not ported", 0)
end
