-- yiamura -- native port of Lich yiamura.lic.

local support = dr.activity_support
local context = ... or {}
local STATE_KEY = "ct_yiamura"
local TWO_HOURS = 7200
-- The observer gathers for this long before departing (hunting-buddy's hold
-- window, hb.lic 516-549; matched live on Brachius 2026-08-25 at 599.6s).
local OBSERVER_SECONDS = 600

local MONTHS = {
  Jan = 1, Feb = 2, Mar = 3, Apr = 4, May = 5, Jun = 6,
  Jul = 7, Aug = 8, Sep = 9, Oct = 10, Nov = 11, Dec = 12,
}

-- Gregorian civil date to days since 1970-01-01, independent of the host's
-- local timezone and Windows daylight-saving configuration.
local function civil_days(year, month, day)
  if month <= 2 then year = year - 1 end
  local era = math.floor(year / 400)
  local year_of_era = year - era * 400
  local shifted_month = month + (month > 2 and -3 or 9)
  local day_of_year = math.floor((153 * shifted_month + 2) / 5) + day - 1
  local day_of_era = year_of_era * 365 + math.floor(year_of_era / 4)
    - math.floor(year_of_era / 100) + day_of_year
  return era * 146097 + day_of_era - 719468
end

local function load_state()
  local value = dr.vars.get(STATE_KEY)
  return type(value) == "table" and value or {}
end

local function save_state(value)
  local saved, why = dr.vars.set(STATE_KEY, value)
  if saved ~= true then
    error("could not save yiamura state: " .. tostring(why), 0)
  end
end

local function format_time(value)
  local epoch = tonumber(value)
  if not epoch then return "never" end
  return os.date("%Y-%m-%d %H:%M:%S %Z", epoch)
end

local function current_room_number()
  local room = dr.field("room")
  local number = room and room.number or nil
  if number == nil or tostring(number) == "" then
    error("cannot raise the yiamura without a current game-room number", 0)
  end
  return tonumber(number) or tostring(number)
end

-- Preserve yiamura.lic's timestamp contract: its DateTime parser explicitly
-- replaces the game's "ET" label with a fixed -0500 offset.
local function eastern_epoch(text)
  local captures = dr.captures(
    "(?i)\\b(Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)\\b"
      .. "\\s+(\\d+)\\s+(\\d+):(\\d+):(\\d+)\\s+ET\\s+(\\d+)",
    tostring(text or ""))
  if not captures then return nil end
  local month_name = captures[2]
  month_name = string.upper(string.sub(month_name, 1, 1))
    .. string.lower(string.sub(month_name, 2))
  local month = MONTHS[month_name]
  local day = tonumber(captures[3])
  local hour = tonumber(captures[4])
  local minute = tonumber(captures[5])
  local second = tonumber(captures[6])
  local year = tonumber(captures[7])
  if not (month and day and hour and minute and second and year) then
    return nil
  end

  local as_utc = civil_days(year, month, day) * 86400
    + hour * 3600 + minute * 60 + second
  return as_utc + 5 * 3600
end

local function matched(command, patterns)
  local result = support.command(command, patterns)
  if result.reason ~= "match" then
    error(command .. " failed: " .. tostring(result.reason)
          .. " " .. tostring(result.error or ""), 0)
  end
  return result
end

local function status()
  local state = load_state()
  dr.log("Yiamura raised: " .. format_time(state.last_raised))
  dr.log("Yiamura pointed: " .. format_time(state.last_pointed))
  dr.log("Yiamura last observed: " .. format_time(state.last_observed))
  dr.log("Yiamura last invoked: " .. format_time(state.last_invoked))
  dr.log("Yiamura last raised room: "
         .. tostring(state.last_raised_room_id or "never"))
  local pending = state.last_raised ~= nil
    and state.observe_done_for ~= state.last_raised
  dr.log("Yiamura claim pending: " .. (pending and "yes" or "no"))
  return { ok=true, status="status", state=state }
end

local function raise_yiamura()
  local room = current_room_number()
  local result = matched("raise my yiamura", {
    "(?i)but nothing happens",
    "(?i)The air takes on a noticeable chill",
    "(?i)What were you referring to",
  })
  if result.pattern_index == 1 then
    -- The refusal block can carry the game's own schedule on its second
    -- line: "[You cannot use RAISE until <Day> <Mon> <D> HH:MM:SS ET <Y>.]"
    -- (live 2026-08-25). With that line this is a cooldown refusal and no
    -- observer is out; without it an observer is genuinely active.
    local history = dr.history({ maximum_lines = 10,
      patterns = { "(?i)You cannot use RAISE until" } })
    local available = nil
    for _, line in ipairs(history and history.lines or {}) do
      -- Re-check the marker locally: POINT prints the same date shape.
      if dr.match("(?i)You cannot use RAISE until", tostring(line)) then
        available = eastern_epoch(line) or available
      end
    end
    local state = load_state()
    if available then
      -- eastern_epoch keeps yiamura.lic's fixed -0500 reading of "ET";
      -- during daylight saving that lands up to an hour late, which only
      -- delays a lost-state recovery raise, never a normal cycle.
      state.raise_available = available
      save_state(state)
      dr.log("Yiamura raise on cooldown.")
      return { ok=true, status="raise_cooldown", raise_available=available }
    end
    -- An observer is out. When the saved record disagrees (absent or older
    -- than a full observer window), adopt this moment so lifecycle callers
    -- stop re-raising and can still claim. A fresh record stays untouched.
    local last = tonumber(state.last_raised)
    if not last or (os.time() - last) > OBSERVER_SECONDS then
      state.last_raised = os.time()
      state.last_raised_room_id = room
      save_state(state)
    end
    dr.log("Yiamura already raised.")
    return { ok=true, status="already_raised", last_raised=state.last_raised }
  end
  if result.pattern_index == 3 then
    return { ok=false, status="missing_item", error="yiamura is not present" }
  end
  local state = load_state()
  state.last_raised = os.time()
  state.last_raised_room_id = room
  state.raise_available = nil
  save_state(state)
  dr.log("Yiamura raised.")
  return { ok=true, status="raised", room=room,
           last_raised=state.last_raised }
end

local function point_yiamura()
  local result = matched("point my yiamura", {
    "(?i)You grab the yiamura and direct it",
    "(?i)You cannot use POINT until .+",
    "(?i)What were you referring to",
  })
  if result.pattern_index == 3 then
    return { ok=false, status="missing_item", error="yiamura is not present" }
  end
  local state = load_state()
  if result.pattern_index == 1 then
    state.last_pointed = os.time()
    save_state(state)
    return { ok=true, status="pointed", last_pointed=state.last_pointed }
  end
  local available = eastern_epoch(result.match)
  if available then
    state.last_pointed = available - TWO_HOURS
    save_state(state)
  end
  return { ok=true, status="point_cooldown", next_available=available,
           last_pointed=state.last_pointed }
end

local function observe_yiamura()
  local result = support.command("observe my yiamura", {
    "(?i)but nothing happens",
    "(?i)but fail to glean any new knowledge from it",
    -- The head word follows the amount claimed: "aches" (18 skills) and
    -- "spins" (7 skills) live on Alaint 2026-12-05, "reels" from Lich.
    -- Any word counts, so an unseen amount never stops master-train.
    "(?i)Very quickly, your head \\w+ as knowledge fills your mind",
    "(?i)What were you referring to",
    "(?i)too distracted to be observing",
    "(?i)You observe .* with fascination",
  })
  if result.reason ~= "match" then
    -- Report an unknown response instead of erroring so callers can log
    -- the game's lines (yiamura-claim then stops loudly).
    return { ok=false, status="unmatched", error=tostring(result.reason) }
  end
  if result.pattern_index == 4 then
    return { ok=false, status="missing_item", error="yiamura is not present" }
  end
  if result.pattern_index == 5 then
    -- DR blocks OBSERVE while engaged; retreating clears it until something
    -- advances again (user-verified live 2026-08-25).
    return { ok=true, status="distracted" }
  end
  if result.pattern_index == 6 then
    -- Plain examine response: the device had nothing to hand over. Stored
    -- knowledge does not outlive the observer (live 2026-08-25), so this is
    -- a normal empty outcome, not a settled claim.
    return { ok=true, status="no_claim" }
  end
  -- The Lich-complete outcomes settle the current raise cycle so lifecycle
  -- callers never re-send it; only real knowledge records last_observed.
  local state = load_state()
  state.observe_done_for = state.last_raised
  if result.pattern_index == 3 then
    state.last_observed = os.time()
  end
  save_state(state)
  if result.pattern_index ~= 3 then
    return { ok=true, status=result.pattern_index == 1
      and "observer_inactive" or "no_observer_knowledge" }
  end
  return { ok=true, status="observed", last_observed=state.last_observed }
end

local function invoke_yiamura()
  local result = matched("invoke my yiamura", {
    "(?i)but otherwise fails to respond",
    "(?i)As you make contact with a ",
    "(?i)What were you referring to",
  })
  if result.pattern_index == 3 then
    return { ok=false, status="missing_item", error="yiamura is not present" }
  end
  if result.pattern_index == 1 then
    return { ok=true, status="no_harvester_knowledge" }
  end
  local state = load_state()
  state.last_invoked = os.time()
  save_state(state)
  return { ok=true, status="invoked", last_invoked=state.last_invoked }
end

local argv = support.argv(context)
if #argv == 0 then return status() end
if #argv ~= 1 then error("usage: yiamura [raise|point|observe|invoke|reset]", 0) end
local option = string.lower(tostring(argv[1]))
if option == "raise" then return raise_yiamura() end
if option == "point" then return point_yiamura() end
if option == "observe" then return observe_yiamura() end
if option == "invoke" then return invoke_yiamura() end
if option == "reset" then
  save_state({})
  return { ok=true, status="reset" }
end
error("usage: yiamura [raise|point|observe|invoke|reset]", 0)
