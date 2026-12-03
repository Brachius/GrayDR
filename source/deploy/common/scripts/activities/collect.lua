-- collect -- the custom fixed-room Outdoorsmanship trainer. Collects until
-- BOTH Outdoorsmanship and Perception are done learning: mind locked, or
-- at the rank cap (the game reports a capped skill as "clear (0/34)"
-- forever; Brachius's Perception, Brachius 2026-09-30).

local support = dr.activity_support
local TARGET_ROOM = 2030017 -- Lich room 2824.
local MIND_LOCK = 34

local ready, why = dr.skills.ensure()
if not ready then return { ok = false, status = "failed", error = tostring(why) } end
support.walk(TARGET_ROOM, "the collect-rock training room")

while not (support.learning_done("Outdoorsmanship")
           and support.learning_done("Perception")) do
  local result = support.command("collect rock practice", {
    "(?i)Roundtime", "(?i)\\.\\.\\.wait",
  })
  if result.reason ~= "match" then
    return { ok = false, status = "failed",
             error = "collect rock practice failed: " .. tostring(result.reason) }
  end
  if result.pattern_index == 1 then dr.wait_roundtime() end
end

dr.log("***STATUS*** Outdoorsmanship and Perception are done learning.")
return { ok = true, status = "complete", mindstate = MIND_LOCK }
