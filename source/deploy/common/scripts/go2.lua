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
-- Event-island rooms the game gives no number carry our own names
-- ("go2 h249", Hollow Eve; Brachius 2026-11-01).
local named = not numeric and dr.travel.room_key and dr.travel.room_key(text) or nil
local function label(id) return dr.travel.room_name and dr.travel.room_name(id) or tostring(id) end
if numeric then
  -- Numbers are GAME room numbers (the ids GrayDR displays), never
  -- Lich map ids.
  destination = numeric
elseif named then
  destination = named
else
  -- Lich's go2 walks to the NEAREST room carrying a community tag,
  -- ignoring description matches. So: any reachable tag match wins
  -- (candidates come back nearest-first), and a plural typed for a
  -- singular tag ("thieves" for thief, 2026-09-13) is retried singular.
  local function nearest_reachable_tag(result)
    for _, candidate in ipairs(result.candidates) do
      if candidate.matched == "tag" and candidate.reachable then
        return candidate
      end
    end
    return nil
  end
  local function singular_forms(word)
    local forms = {}
    local n = #word
    if n > 3 and string.sub(word, -3) == "ves" then
      forms[#forms + 1] = string.sub(word, 1, n - 3) .. "f"
    end
    if n > 3 and string.sub(word, -3) == "ies" then
      forms[#forms + 1] = string.sub(word, 1, n - 3) .. "y"
    end
    if n > 2 and string.sub(word, -2) == "es" then
      forms[#forms + 1] = string.sub(word, 1, n - 2)
    end
    if n > 1 and string.sub(word, -1) == "s" then
      forms[#forms + 1] = string.sub(word, 1, n - 1)
    end
    return forms
  end

  local found, whySearch = dr.travel.search({ text = text, limit = 25 })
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
  -- Say what the search saw, every time (user 2026-09-17: a wrong pick
  -- for "warmage" left no trace of why). Top three, nearest first.
  do
    local seen = {}
    for index = 1, math.min(#found.candidates, 3) do
      local candidate = found.candidates[index]
      seen[#seen + 1] = string.format("%s (%s, %s, %s)",
        candidate.title, label(candidate.room_id),
        candidate.reachable and (tostring(candidate.step_count) .. " steps") or "unreachable",
        candidate.matched)
    end
    dr.log(string.format("go2: '%s' matched %d: %s", text, found.total_match_count,
                         table.concat(seen, "; ")))
  end
  local tagged = nearest_reachable_tag(found)
  if not tagged then
    for _, form in ipairs(singular_forms(string.lower(text))) do
      local retry = dr.travel.search({ text = form, limit = 25 })
      if retry and retry.ok then
        tagged = nearest_reachable_tag(retry)
        if tagged then break end
      end
    end
  end
  local best = found.candidates[1]
  if tagged then
    destination = tagged.room_id
  elseif found.total_match_count == 1 then
    -- A unique result: walk now.
    destination = best.room_id
  else
    dr.log(string.format("go2: %d matches for '%s':",
                         found.total_match_count, text))
    local shown = math.min(#found.candidates, 10)
    for index = 1, shown do
      local candidate = found.candidates[index]
      local where
      if candidate.reachable then
        where = string.format("%d steps", candidate.step_count)
      else
        where = "unreachable"
      end
      dr.log(string.format("  %d: %s  (%s, %s, by %s)", index,
                           candidate.title, label(candidate.room_id), where,
                           candidate.matched))
    end
    if found.total_match_count > shown then
      dr.log(string.format("  ...and %d more not shown",
                           found.total_match_count - shown))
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

-- Fares before the first step (2026-09-16): go2 starts travel itself, so
-- it must ask the same door the shared walk uses. The guard keeps this
-- script usable on a window whose library predates the function.
local function settle_fares()
  if type(dr.travel.settle_fares) ~= "function" then return true end
  local settled, why = dr.travel.settle_fares(destination, "go2 destination")
  if not settled then
    dr.log("go2: " .. tostring(why))
    return false
  end
  return true
end

if not settle_fares() then return end
-- Lich's go2 prints the trip's length on arrival, re-plans included
-- (Brachius 2026-10-06). Scripts read the clock in whole seconds.
local started_at = os.time()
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
dr.log(string.format("go2: %d steps to %s", began.step_count or -1,
                     label(destination)))

-- Killing the SCRIPT does not stop the ENGINE walk (afk's stop_go2 has
-- to cancel both); make every stop path cancel the travel session.
dr.on_stop(function() dr.travel.cancel() end)

local crossingRetries = 0
while true do
  -- Honor a graceful kill mid-trip: stop the walk where we stand. The
  -- next go2/walk_to re-plans from here, so position is never lost.
  if dr.graceful_requested and dr.graceful_requested() == "full" then
    dr.travel.cancel()
    dr.log("go2: graceful stop requested; trip cancelled")
    return
  end
  local status = dr.travel.status()
  if not status.active then
    if status.reason == "arrived" then
      dr.log("go2: arrived")
      local seconds = os.time() - started_at
      dr.log(string.format("go2: travel time: %d:%02d:%02d", seconds // 3600,
                           (seconds // 60) % 60, seconds % 60))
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
        dr.log(string.format("go2: %d steps to %s",
                             retry.step_count or -1, label(destination)))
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
