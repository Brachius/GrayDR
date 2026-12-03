-- Offline probe for lib/42-skill-gains.lua. No game commands.

-- The shipped rules file loads and carries the First Aid hunt rule.
local rules = dr.skill_gains.rules("hunt")
assert(#rules >= 1, "no hunt rules in " .. tostring(dr.skill_gains.path()))
local first_aid = nil
for _, rule in ipairs(rules) do
  if rule.skill == "First Aid" then first_aid = rule end
end
assert(first_aid and first_aid.floor == 1 and first_aid.skip_from == 33,
       "First Aid hunt rule: floor 1, skip from 33")
assert(#dr.skill_gains.rules("nowhere") == 0)

-- A stand-in for the engine's gain record.
local recorded = {}
local real_gains = dr.skills.gains
dr.skills.gains = function(since)
  since = since or 0
  local found = {}
  for _, gain in ipairs(recorded) do
    if gain.serial > since then found[#found + 1] = gain end
  end
  return { serial = #recorded, gains = found }
end
local function gained(skill, change, from)
  recorded[#recorded + 1] = { serial = #recorded + 1, skill = skill,
    change = change, from = from, to = from + change }
end

-- Gains recorded before the watch opened are not its business.
gained("First Aid", 1, 4)
local watch = dr.skill_gains.watch("hunt")
assert(#dr.skill_gains.check(watch) == 0, "old gains must not warn")

-- A healthy gain, another skill's low gain, and a low gain that started
-- at 33 stay quiet.
gained("First Aid", 2, 10)
gained("Small Edged", 1, 3)
gained("First Aid", 1, 33)
assert(#dr.skill_gains.check(watch) == 0, "nothing here is a warning")

-- A gain of 1 from below 33 warns, once for the whole watch.
gained("First Aid", 1, 12)
gained("First Aid", 1, 13)
local lines = dr.skill_gains.check(watch)
assert(#lines == 1, "one warning, got " .. #lines)
assert(string.find(lines[1], "***WARNING*** First Aid gained only 1 mind state:", 1, true),
       lines[1])
gained("First Aid", 1, 14)
assert(#dr.skill_gains.check(watch) == 0, "the rule warns once per watch")

-- The next watch (the next hunt) warns again.
local second = dr.skill_gains.watch("hunt")
gained("first aid", 1, 20)
assert(#dr.skill_gains.check(second) == 1, "a new watch warns again")

-- An engine without the gain record gives a watch that never warns.
dr.skills.gains = nil
local inert = dr.skill_gains.watch("hunt")
assert(#dr.skill_gains.check(inert) == 0)
dr.skills.gains = real_gains

dr.log("skill-gains offline probe passed")
