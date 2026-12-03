-- Test haul: walk to the Crossing south ferry dock (2014100), riding
-- Alfren's Ferry southbound->north. Same recovery loop as go2.lua.
local DEST = 2014100
local began, whyStart = dr.travel.start({ room_id = DEST })
if not began then
  dr.log("haul: travel is unavailable: " .. tostring(whyStart))
  return
end
if not began.started then
  dr.log("haul: cannot start: " .. tostring(began.reason)
         .. " (" .. tostring(began.diagnostic) .. ")")
  return
end
dr.log(string.format("haul: %d steps to %d", began.step_count or -1, DEST))
local retries = 0
while true do
  local status = dr.travel.status()
  if not status.active then
    if status.reason == "arrived" then
      dr.log("haul: arrived at " .. DEST)
      return
    end
    if (status.reason == "crossing_unavailable"
        or status.reason == "command_failure"
        or status.reason == "wrong_room"
        or status.reason == "timeout")
        and retries < 8 then
      retries = retries + 1
      dr.log("haul: retry " .. retries .. " ("
             .. tostring(status.diagnostic) .. ")")
      -- Settle: stale answers to burst commands still queued at the
      -- game arrive within ~1s and would be claimed by an instant
      -- retry (live 2026-08-14).
      dr.wait_ms(2000)
      local retry = dr.travel.start({ room_id = DEST })
      if not (retry and retry.started) then
        dr.log("haul: no other route: "
               .. tostring(retry and retry.reason))
        return
      end
      dr.log(string.format("haul: %d steps to %d",
                           retry.step_count or -1, DEST))
    else
      dr.log("haul: stopped: " .. tostring(status.reason)
             .. " (" .. tostring(status.diagnostic) .. ")")
      return
    end
  end
  dr.wait_ms(500)
end
