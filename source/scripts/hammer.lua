-- hammer: endurance loop for movement testing (2026-08-14).
-- Shard -> Therenborough -> Shard -> Boar Clan -> Shard, forever.
-- Same retry policy as go2; logs each leg's outcome and duration so a
-- watcher can spot problems without reading the whole transcript.

-- Fixed room ids, resolved 2026-08-14 (resolve-probe.lua from Shard):
-- Shard East Bridge 2021011, Therenborough Town Gate 1029020,
-- Boar Clan Bridge 4533012.
local LEGS = {
  -- Widened circuit (2026-08-15): exercises the Gyfford's Bridge road
  -- in both directions plus the original corridors. Langenfirth Wharf
  -- 1411201, Riverhaven River Road East 1010014 (walked tonight).
  { name = "Therenborough", room = 1029020 },
  { name = "Langenfirth", room = 1411201 },
  { name = "Riverhaven", room = 1010014 },
  { name = "Shard", room = 2021011 },
  { name = "Boar Clan", room = 4533012 },
  { name = "Shard", room = 2021011 },
}

local function walk(destination)
  local began, why = dr.travel.start({ room_id = destination })
  if not began then return false, "travel unavailable: " .. tostring(why) end
  if not began.started then
    if began.reason == "already_there" then return true, nil end
    return false, "cannot start: " .. tostring(began.reason)
        .. " (" .. tostring(began.diagnostic) .. ")"
  end
  dr.log(string.format("hammer: %d steps to %d", began.step_count or -1,
                       destination))
  local retries = 0
  while true do
    local status = dr.travel.status()
    if not status.active then
      if status.reason == "arrived" then return true, nil end
      if (status.reason == "crossing_unavailable"
          or status.reason == "command_failure"
          or status.reason == "wrong_room"
          or status.reason == "timeout") and retries < 8 then
        retries = retries + 1
        dr.log("hammer: retry " .. retries .. " after " .. tostring(status.reason)
               .. " (" .. tostring(status.diagnostic) .. ")")
        dr.wait_ms(2000)
        local retry = dr.travel.start({ room_id = destination })
        if not (retry and retry.started) then
          return false, "no route on retry: "
              .. tostring(retry and retry.reason or "unavailable")
        end
      else
        return false, tostring(status.reason)
            .. " (" .. tostring(status.diagnostic) .. ")"
      end
    end
    dr.wait_ms(500)
  end
end

-- Standing rule (user, 2026-08-15): never keep walking while bleeding —
-- untreated bleeders infect and kill fast regardless of health. The
-- check is PRESENCE-based: only an affirmative "no significant
-- injuries" clears the gate. Absence-based checks false-cleared twice
-- live (an NPC's chatter once swallowed the whole health response).
local function injured()
  -- Right after an arrival the dispatcher can complete the health
  -- command against a stray leftover prompt before the real output
  -- lands (live 02:2x) — so an inconclusive answer retries after a
  -- settle instead of stopping the loop. Only a definite Bleeding
  -- match, or three inconclusive reads in a row, count as injured.
  for _ = 1, 3 do
    local result = dr.command("health", {
      "You have no significant injuries",
      "Bleeding",
    })
    if result and result.pattern_index == 1 then return false end
    if result and result.pattern_index == 2 then return true end
    dr.wait_ms(1500)
  end
  return true
end

local lap = 0
while true do
  lap = lap + 1
  for _, leg in ipairs(LEGS) do
    if injured() then
      dr.log("hammer: STOPPING - injuries need treatment before any "
             .. "more walking")
      return
    end
    local destination = leg.room
    dr.log(string.format("hammer: lap %d leg -> %s (%d)", lap, leg.name,
                         destination))
    local startedAt = os.time()
    local ok, reason = walk(destination)
    local took = os.time() - startedAt
    if ok then
      dr.log(string.format("hammer: ARRIVED %s in %d min %d sec", leg.name,
                           math.floor(took / 60), took % 60))
    else
      dr.log("hammer: STOPPING at leg " .. leg.name .. ": " .. reason)
      return
    end
    dr.wait_ms(3000)
  end
  dr.log(string.format("hammer: lap %d complete", lap))
end
