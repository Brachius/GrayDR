-- One-shot: walk to the middle of the Frozen Segoltha ice road
-- (4401508) to stage the crash-recovery test (2026-08-15). EngineCtl
-- cannot pass script args, hence the hardcoded room.
local DESTINATION = 4533012

local began, why = dr.travel.start({ room_id = DESTINATION })
if not began then
  dr.log("go2-boar: travel unavailable: " .. tostring(why))
  return
end
if not began.started then
  if began.reason == "already_there" then
    dr.log("go2-boar: already there")
    return
  end
  dr.log("go2-boar: cannot start: " .. tostring(began.reason)
         .. " (" .. tostring(began.diagnostic) .. ")")
  return
end
dr.log(string.format("go2-boar: %d steps to %d", began.step_count or -1,
                     DESTINATION))
while true do
  local status = dr.travel.status()
  if not status.active then
    dr.log("go2-boar: finished: " .. tostring(status.reason)
           .. " (" .. tostring(status.diagnostic) .. ")")
    return
  end
  dr.wait_ms(500)
end
