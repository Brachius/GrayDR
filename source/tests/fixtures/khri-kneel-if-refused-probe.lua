-- A buff's "Kneel if the khri is refused" (Brachius 2026-10-16). Ratti's live
-- refusal standing and Brachius's live Sagacity start line. The fake dr.command
-- answers each send with the next game line queued for it, matched through
-- the script's own patterns.
local REFUSAL = "Your mind and body are willing, but you feel you lack the skill to begin that khri."
local STARTED = "You carefully relax your mind through your expert training, allowing you to focus on your survival even under the most dire threats."

local answers, sent, retreats, health, standing
local function reset(queue)
  answers, sent, retreats, health, standing = queue, {}, 0, 100, true
end

dr.command = function(command, patterns)
  sent[#sent + 1] = command
  local queue = answers[command] or {}
  local line = table.remove(queue, 1)
  if command == "kneel" then standing = false; line = "You kneel." end
  if command == "stand" then standing = true; line = "You stand back up." end
  if line == nil then return { reason = "timeout" } end
  for index, pattern in ipairs(patterns or {}) do
    if pattern ~= "" and dr.match("(?i)" .. pattern, line) then
      return { reason = "match", pattern_index = index, text = line,
               match = line }
    end
  end
  return { reason = "timeout" }
end
dr.wait_roundtime = function() end
dr.wait_ms = function() end
dr.spells.active = function() return {} end
dr.equipment.retreat = function() retreats = retreats + 1 end
dr.vital = function(name)
  if name == "health" then return health end
  return 100
end
dr.status = function(name)
  if name == "IconSTANDING" then return standing and "y" or "n" end
  return "n"
end

local function sends() return table.concat(sent, " | ") end

-- Ticked, refused standing: retreat, kneel, the khri again, stand.
reset({ ["Khri Sagacity"] = { REFUSAL, STARTED } })
local ok, why, refused_kneeling = dr.spells.activate_khri(
  "Khri Sagacity", { kneel_if_refused = true })
assert(ok, "ticked khri did not start kneeling: " .. tostring(why))
assert(sends() == "Khri Sagacity | kneel | Khri Sagacity | stand",
       "ticked sends: " .. sends())
assert(retreats == 1, "retreats: " .. retreats)

-- Not ticked: refused once, nothing else sent.
reset({ ["Khri Sagacity"] = { REFUSAL } })
ok, why, refused_kneeling = dr.spells.activate_khri("Khri Sagacity", {})
assert(not ok and not refused_kneeling, "unticked result")
assert(sends() == "Khri Sagacity", "unticked sends: " .. sends())
assert(retreats == 0)

-- Ticked and refused again while kneeling: stands, reports refused_kneeling
-- (combat then stops trying it for the hunt).
reset({ ["Khri Sagacity"] = { REFUSAL, REFUSAL } })
ok, why, refused_kneeling = dr.spells.activate_khri(
  "Khri Sagacity", { kneel_if_refused = true })
assert(not ok and refused_kneeling == true, "refused kneeling result")
assert(sends() == "Khri Sagacity | kneel | Khri Sagacity | stand",
       "refused kneeling sends: " .. sends())

-- Ticked but under 75% health: no retreat, no kneel.
reset({ ["Khri Sagacity"] = { REFUSAL } })
health = 60
ok, why, refused_kneeling = dr.spells.activate_khri(
  "Khri Sagacity", { kneel_if_refused = true })
assert(not ok and not refused_kneeling, "low health result")
assert(sends() == "Khri Sagacity", "low health sends: " .. sends())
assert(retreats == 0)

-- Ticked, a different refusal (cooldown): no kneel.
reset({ ["Khri Sagacity"] = { "You have not recovered from your previous use of the Sagacity meditation." } })
ok = dr.spells.activate_khri("Khri Sagacity", { kneel_if_refused = true })
assert(not ok and sends() == "Khri Sagacity", "cooldown sends: " .. sends())
