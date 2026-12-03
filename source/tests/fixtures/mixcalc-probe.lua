-- mixcalc: the Forging guide's magic-ingot arithmetic, checked against
-- the article's own examples (user 2026-09-14).
local logged = {}
local original_log = dr.log
dr.log = function(text) logged[#logged + 1] = tostring(text) end

local function run(argv)
  logged = {}
  local outcome = dr.activities.run("mixcalc", { argv = argv })
  assert(type(outcome) == "table" and outcome.ok == true, "mixcalc failed")
  return outcome
end

-- 20 needed: 14 pure + 7 magic = 21
local out = run({ "20" })
assert(out.pure == 14 and out.magic == 7 and out.total == 21,
       "20 -> " .. tostring(out.pure) .. "/" .. tostring(out.magic) .. "/" .. tostring(out.total))
assert(logged[1] == "Pure: 14 - Magic: 7", logged[1])
assert(logged[2] == "Total volume: 21", logged[2])

-- 4 needed with 1 leftover: 2 pure + 1 magic + 1 = 4
out = run({ "4", "1" })
assert(out.pure == 2 and out.magic == 1 and out.leftover == 1 and out.total == 4)
assert(logged[1] == "Pure: 2 - Magic: 1 - Leftover 67/33: 1", logged[1])
assert(logged[2] == "Total volume: 4", logged[2])

-- 8 needed with the 2-volume ingot: 4 pure + 2 magic + 2 = 8
out = run({ "8", "2" })
assert(out.pure == 4 and out.magic == 2 and out.total == 8)

-- exact multiple of three, no rounding
out = run({ "6" })
assert(out.pure == 4 and out.magic == 2 and out.total == 6)

-- leftover already covers the need
out = run({ "3", "5" })
assert(out.pure == 0 and out.magic == 0 and out.total == 5)

-- bad input prints help
out = run({ "zero" })
assert(out.status == "help")
assert(logged[1] and logged[1]:find("mixcalc", 1, true), logged[1])

-- the arithmetic behind every answer: 2 pure + 1 magic is exactly 67%
for batch = 3, 99, 3 do
  local pure, magic = batch * 2 / 3, batch / 3
  local glaes = pure + magic * 0.01
  local share = math.floor(glaes / batch * 10000 + 0.5) / 100
  assert(share == 67, "batch " .. batch .. " -> " .. share)
end

dr.log = original_log
dr.log("mixcalc-probe: ok")
