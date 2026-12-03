-- go2: distance-ranked destination travel (accepted design 2026-08-13).
-- Typed as a bare command: `go2 bank`, `go2 10028`, `go2 town green`.
-- Exact tag matches walk immediately to the nearest match; ambiguous
-- text shows a nearest-first chooser answered by typing a bare number.
-- Policy lives here in the script; the engine supplies typed evidence.

local args = script_args or {}
local text = table.concat(args, " ")
if text == "" then
  dr.log("go2: usage: go2 <destination>  (room number, map tag, or text)")
  return
end

local destination
local numeric = tonumber(text)
if numeric then
  -- Numbers are GAME room numbers (the ids GrayDR displays), never
  -- Lich map ids.
  destination = numeric
else
  local found, whySearch = dr.travel.search({ text = text, limit = 10 })
  if not found then
    dr.log("go2: travel is unavailable: " .. tostring(whySearch))
    return
  end
  if not found.ok then
    if found.reason == "no_matches" then
      dr.log("go2: no matching rooms found")
    elseif found.reason == "no_observed_room" then
      dr.log("go2: current room is not known yet")
    else
      dr.log("go2: search failed: " .. tostring(found.reason))
    end
    return
  end
  local best = found.candidates[1]
  if best.matched == "tag" or found.total_match_count == 1 then
    -- Exact community tag (nearest match) or a unique result: walk now.
    destination = best.room_id
  else
    dr.log(string.format("go2: %d matches for '%s':",
                         found.total_match_count, text))
    for index, candidate in ipairs(found.candidates) do
      local where
      if candidate.reachable then
        where = string.format("%d steps", candidate.step_count)
      else
        where = "unreachable"
      end
      dr.log(string.format("  %d: %s  (%d, %s, by %s)", index,
                           candidate.title, candidate.room_id, where,
                           candidate.matched))
    end
    if found.total_match_count > #found.candidates then
      dr.log(string.format("  ...and %d more not shown",
                           found.total_match_count - #found.candidates))
    end
    local answer = dr.wait_input("^[0-9]{1,2}$", 30000,
                                 "go2: type a number to choose")
    if not answer then
      dr.log("go2: cancelled")
      return
    end
    local choice = found.candidates[tonumber(answer)]
    if not choice then
      dr.log("go2: no choice " .. answer)
      return
    end
    destination = choice.room_id
  end
end

local began, whyStart = dr.travel.start({ room_id = destination })
if not began then
  dr.log("go2: travel is unavailable: " .. tostring(whyStart))
  return
end
if not began.started then
  -- Plain words for the person typing (user request 2026-08-14); the
  -- typed reason stays in parentheses for scripts and bug reports.
  local plain = {
    no_route = "there's no known way to get there from here - a "
      .. "passage on the way may be closed to this character or not "
      .. "mapped yet",
    unknown_location = "I don't know what room you're in yet - move "
      .. "one room and try again",
    dead = "you are dead - travel refuses to move a corpse",
    already_there = "you're already there",
    ambiguous_destination = "that matches more than one place - be "
      .. "more specific",
    unresolved = "I don't recognize that destination",
    busy = "a trip is already running - stop it first",
    unavailable = "travel isn't available right now",
  }
  local why = plain[tostring(began.reason)] or tostring(began.reason)
  if began.diagnostic and began.diagnostic ~= "" then
    why = why .. " [" .. tostring(began.reason) .. ": "
      .. tostring(began.diagnostic) .. "]"
  else
    why = why .. " [" .. tostring(began.reason) .. "]"
  end
  dr.log("go2: " .. why)
  return
end
dr.log(string.format("go2: %d steps to %d", began.step_count or -1,
                     destination))

local crossingRetries = 0
while true do
  local status = dr.travel.status()
  if not status.active then
    if status.reason == "arrived" then
      dr.log("go2: arrived")
      return
    end
    -- A gate/ferry refused this character (night non-citizen, empty
    -- purse). The engine remembers every refusal and routes around it,
    -- so each retry takes a genuinely new way; retries end when no
    -- route remains. Live-proven need (2026-08-14): Shard has THREE
    -- night-guarded gates, so one retry strands a non-citizen at the
    -- second gate. The cap only guards against surprises.
    -- command_failure marks a broken map way (the engine has already
    -- benched that edge for this session); wrong_room means a room
    -- announcement was lost mid-walk (the game replays its login
    -- banner entering some doorways and swallows a push, live-hit
    -- 2026-08-14). Both recover the same way Lich's go2 does: re-plan
    -- from wherever the character truly stands.
    if (status.reason == "crossing_unavailable"
        or status.reason == "command_failure"
        or status.reason == "wrong_room"
        or status.reason == "timeout")
        and crossingRetries < 8 then
      crossingRetries = crossingRetries + 1
      dr.log("go2: that way is closed to this character ("
             .. tostring(status.diagnostic) .. "); trying another route")
      -- Settle before re-planning (live 2026-08-14): when a burst
      -- aborts, the game still owes answers to the commands left in
      -- its queue; an instant retry claims those stale answers as its
      -- own and false-fails. Two seconds drains them and lets the
      -- observed room settle to where the character truly stands.
      dr.wait_ms(2000)
      local retry, whyRetry = dr.travel.start({ room_id = destination })
      if retry and retry.started then
        dr.log(string.format("go2: %d steps to %d",
                             retry.step_count or -1, destination))
      else
        local reason = retry and retry.reason or whyRetry
        dr.log("go2: no other route: " .. tostring(reason))
        return
      end
    else
      local plainStop = {
        interrupted = "stopped for safety",
        timeout = "stopped - the game stopped answering on this route",
        disconnected = "stopped - the connection dropped",
        cancelled = "stopped - the trip was cancelled",
      }
      local why = plainStop[tostring(status.reason)]
        or ("stopped: " .. tostring(status.reason))
      if status.diagnostic and status.diagnostic ~= "" then
        why = why .. " (" .. tostring(status.diagnostic) .. ")"
      end
      dr.log("go2: " .. why)
      return
    end
  end
  dr.wait_ms(500)
end
