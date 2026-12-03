-- summoning — faithful port of summoning.lic (Warrior Mage Summoning
-- trainer, 2026-09-11). Loop until the target mind state: summon a
-- weapon, break it, then burn the leftover elemental charge with
-- "pathway focus damage" (circle 4+).
--
-- Settings (Magic page):
--   activities.summoning_target_increment  mind states to gain per run (17)
--   activities.summoning_max_threshold     never train past this (28)
-- Summoned weapon element/ingot come from the Combat page settings and
-- may stay blank: the weapon is broken seconds later.

local context = ... or {}
local support = dr.activity_support

local function usage()
  dr.log("SCRIPT SUMMARY: Trains Summoning by summoning and breaking weapons, then focusing the pathway.")
  dr.log("  summoning")
end

for _, value in ipairs(support.argv(context)) do
  local argument = string.lower(tostring(value))
  if argument == "help" or argument == "h" or argument == "?" then
    usage()
    return { ok = true, status = "help" }
  else
    dr.log("***ERROR*** Invalid summoning argument: " .. tostring(value))
    usage()
    return { ok = true, status = "help" }
  end
end

local ready, skill_error = dr.skills.ensure()
if not ready then error(tostring(skill_error), 0) end

local char_info = dr.char_info and dr.char_info() or {}
if string.lower(tostring(char_info.guild or "")) ~= "warrior mage" then
  error("summoning trains Warrior Mage Summoning only", 0)
end
local circle = tonumber(char_info.circle) or 0

local max_threshold = tonumber(support.setting(
  "activities.summoning_max_threshold", 28)) or 28
local target_increment = tonumber(support.setting(
  "activities.summoning_target_increment", 17)) or 17
local element = tostring(support.setting("summoned_weapons_element", "") or "")
local ingot = tostring(support.setting("summoned_weapons_ingot", "") or "")

-- Lich get_target_mindstate: start + min(increment, max(threshold - start, 0)).
local start = support.mindstate("Summoning")
local goal = start + math.min(target_increment, math.max(max_threshold - start, 0))

local function done()
  return support.mindstate("Summoning") >= goal
end

-- To break a summoned weapon it must be held in one hand with the other
-- hand empty, so start with nothing in hand.
if not support.empty_hands() then error("summoning requires empty hands", 0) end

-- A summoned weapon is never stowed, it is broken. A graceful stop (.gka)
-- can land between the summon and the break (live 2026-10-07: master-train
-- stowed a stone scimitar in the haversack). The hands were empty at the
-- start, so whatever is in hand at the stop is the summoned weapon.
local function held_weapon()
  return dr.equipment.right_hand() or dr.equipment.left_hand()
end
dr.activities.set_restore_handler(function()
  local held = held_weapon()
  if not held then return end
  dr.log("[summoning] stop: breaking the summoned " .. tostring(held))
  dr.summoning.break_summoned_weapon(held)
end)
-- External stop (command-only cover): same verb, best effort.
dr.activities.set_stop_handler(function()
  local held = held_weapon()
  if held then dr.send("break my " .. tostring(held)) end
end)

local cycles = 0
while not done() do
  support.graceful_checkpoint()
  dr.summoning.summon_weapon(nil, element ~= "" and element or nil,
                             ingot ~= "" and ingot or nil, nil)
  dr.summoning.break_summoned_weapon(dr.equipment.right_hand())
  -- Use any remaining elemental charge to train Summoning.
  if circle >= 4 then support.command("pathway focus damage") end
  dr.wait_roundtime()
  cycles = cycles + 1
end

support.empty_hands()
return { ok = true, status = "complete", goal = goal, cycles = cycles,
         mindstate = support.mindstate("Summoning") }
