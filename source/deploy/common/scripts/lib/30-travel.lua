-- 30-travel.lua — shared walking helper with go2's persistence.
-- A failed walk re-plans from wherever the character actually stands
-- and tries again after a settle pause, instead of ending the script
-- (Lich behavior reference: go2 restarts itself on failure). The
-- retryable reasons and the 2-second settle wait mirror go2.lua, the
-- battle-tested spec: when a burst aborts, the game still owes answers
-- to queued commands; an instant retry claims those stale answers as
-- its own and false-fails.
--
-- Usage: local ok, why = dr.travel.walk_to(room_id, "the bank")
-- Returns true on arrival; false plus a plain reason when travel
-- cannot start at all, a non-retryable stop happens (dead, cancelled,
-- interrupted...), or the retry cap runs out.

local RETRY_CAP = 8
local SETTLE_MS = 2000
local ARRIVAL_STATE_TIMEOUT_MS = 5000
local ARRIVAL_STATE_POLL_MS = 25

-- Reasons where re-planning from the current room genuinely helps: the
-- engine benches the failed way, so each retry takes a new route.
local RETRYABLE = {
  crossing_unavailable = true,
  command_failure = true,
  wrong_room = true,
  timeout = true,
}

if not dr.travel then return end  -- session without travel wired

-- TravelSession observes the parser's completed room push directly, while
-- dr.state() is updated through the shared state projection.  The former can
-- finish a few event-loop turns before the latter catches up.  Returning in
-- that gap lets callers save the room they left as their return destination
-- (Dehaka's forging consumable check live-hit this and walked back outdoors).
-- A successful walk therefore includes state convergence, matching Lich's
-- `pause 0.1 until room_id == Room.current.id` contract.
local function confirm_arrival(room_id)
  local expected = tonumber(room_id)
  local waited = 0
  while waited <= ARRIVAL_STATE_TIMEOUT_MS do
    local observed = tonumber((dr.field("room") or {}).number)
    if observed == expected then return true end
    if waited == ARRIVAL_STATE_TIMEOUT_MS then
      return false, "travel reached room " .. tostring(expected)
        .. " but shared room state still reports " .. tostring(observed)
    end
    local slice = math.min(ARRIVAL_STATE_POLL_MS,
                           ARRIVAL_STATE_TIMEOUT_MS - waited)
    dr.wait_ms(slice)
    waited = waited + slice
  end
end

local settling_fares = false

-- Fares first (2026-09-16, Segoltha ferry): when the planned route to
-- room_id boards a crossing that charges, settle the money before the
-- first step. ONE door for every traveler - the shared walk below AND
-- the typed go2 (missed on the first cut: go2 starts travel itself). The
-- money step walks to a changer/bank through walk_to; the guard keeps
-- that inner walk from re-entering this check.
-- Returns true when the trip may start, else false + reason.
function dr.travel.settle_fares(room_id, label)
  label = label or ("room " .. tostring(room_id))
  if settling_fares or not (dr.money and dr.money.ensure_fares) then return true end
  local here = tonumber((dr.field("room") or {}).number)
  local target = tonumber(room_id)
  if not here or not target or here == target then return true end
  local plan = dr.travel.route({ from = here, to = target })
  if type(plan) ~= "table" or not plan.ok or type(plan.fares) ~= "table"
      or #plan.fares == 0 then
    return true
  end
  settling_fares = true
  local ok, why = dr.money.ensure_fares(plan.fares)
  settling_fares = false
  if not ok then
    return false, "fare for " .. label .. " could not be settled: " .. tostring(why)
  end
  return true
end

function dr.travel.walk_to(room_id, label)
  label = label or ("room " .. tostring(room_id))
  -- Route conditions such as Athletics must use observed ranks. Waiting
  -- here prevents an early walk from consulting a temporary configured
  -- skill fact before the connection's automatic snapshot has completed.
  if dr.skills and dr.skills.ensure then
    local ready, why = dr.skills.ensure()
    if not ready then
      return false, "skill snapshot unavailable: " .. tostring(why)
    end
  end
  local settled, fare_why = dr.travel.settle_fares(room_id, label)
  if not settled then return false, fare_why end
  local retries = 0
  while true do
    local began, why = dr.travel.start({ room_id = room_id })
    if not began then
      return false, "travel unavailable: " .. tostring(why)
    end
    if not began.started then
      if began.reason == "already_there" then
        return confirm_arrival(room_id)
      end
      local reason = tostring(began.reason)
      if began.diagnostic and began.diagnostic ~= "" then
        reason = reason .. " (" .. tostring(began.diagnostic) .. ")"
      end
      return false, reason
    end
    while true do
      local status = dr.travel.status()
      if not status.active then
        if status.reason == "arrived" then
          return confirm_arrival(room_id)
        end
        local reason = tostring(status.reason)
        if RETRYABLE[reason] and retries < RETRY_CAP then
          retries = retries + 1
          dr.log("walk to " .. label .. " hit a snag (" .. reason
                 .. "); re-planning from here (try " .. retries .. " of "
                 .. RETRY_CAP .. ")")
          dr.wait_ms(SETTLE_MS)
          break  -- back to dr.travel.start for a fresh plan
        end
        if status.diagnostic and status.diagnostic ~= "" then
          reason = reason .. " (" .. tostring(status.diagnostic) .. ")"
        end
        return false, reason
      end
      dr.wait_ms(500)
    end
  end
end
