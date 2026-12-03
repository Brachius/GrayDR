-- quentin-heal: take the character to Shard's NPC hospital grove
-- (Almalne Alolan, uid 2034108; healer Quentin) and get healed. Per the
-- user (2026-08-15): touch the thicket/tree there to heal, or lie down
-- and Quentin tends you. Leaves when no bleeding remains.

local HOSPITAL = 2034108

local function bleeding()
  dr.send("health")
  local hit = dr.wait_text("Bleeding", 3000)
  return hit and true or false
end

local began, why = dr.travel.start({ room_id = HOSPITAL })
if not began or not began.started then
  dr.log("quentin: cannot start travel: "
         .. tostring(began and began.reason or why))
  return
end
dr.log("quentin: heading to the hospital grove")
local retries = 0
while true do
  local status = dr.travel.status()
  if not status.active then
    if status.reason == "arrived" then break end
    if retries < 8 then
      retries = retries + 1
      dr.wait_ms(2000)
      local retry = dr.travel.start({ room_id = HOSPITAL })
      if not (retry and retry.started) then
        dr.log("quentin: no route on retry; stopping here")
        return
      end
    else
      dr.log("quentin: stopped: " .. tostring(status.reason))
      return
    end
  end
  dr.wait_ms(500)
end

dr.log("quentin: at the grove; seeking healing")
dr.send("touch thicket")
dr.wait_ms(2000)
dr.send("touch tree")
dr.wait_ms(2000)
if bleeding() then
  dr.log("quentin: lying down for the healer")
  dr.send("lie")
  dr.wait_ms(3000)
end
local waited = 0
while bleeding() and waited < 120000 do
  dr.wait_ms(10000)
  waited = waited + 10000
end
-- Untreated bleeding infects and kills FAST regardless of health (user,
-- 2026-08-15). If the grove hasn't closed the wounds, TEND them — a
-- Ranger's First Aid is more than enough for slight bleeders.
if bleeding() then
  dr.log("quentin: still bleeding; tending the wounds directly")
  for _, spot in ipairs({ "right arm", "left leg", "right leg",
                          "left arm", "chest", "back", "abdomen" }) do
    dr.send("tend my " .. spot)
    dr.wait_ms(9000)
  end
end
dr.send("stand")
dr.wait_ms(2000)
if bleeding() then
  dr.log("quentin: STILL BLEEDING after grove and tending - do not "
         .. "leave him; a live look is needed NOW")
else
  dr.log("quentin: healed and standing; bleeding is gone")
end
