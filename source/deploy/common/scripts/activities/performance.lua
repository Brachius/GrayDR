local support = dr.activity_support
local context = ... or {}

local function text_setting(id, fallback)
  local value = support.setting(id, fallback)
  if type(value) ~= "string" then
    error(id .. " must be configured as text", 0)
  end
  return value
end

local worn_instrument = text_setting(
  "activities.performance_instrument", "zills")
local held_instrument = text_setting(
  "activities.performance_held_instrument", "")
local cloth = text_setting(
  "activities.performance_cleaning_cloth", "chamois cloth")
local hand_armor = text_setting(
  "activities.performance_hand_armor", "")
local goal = support.numeric_arg(context)
  or support.setting("activities.performance_goal", 31)
goal = tonumber(goal) or 31

local skip_clean = support.has_arg(context, "noclean")
local check_song_only = support.has_arg(context, "checksong")
local instrument = held_instrument ~= "" and held_instrument or worn_instrument
if instrument == "" then
  error("Performance requires a worn or held instrument", 0)
end
if held_instrument ~= "" and hand_armor == "" then
  error("Performance held instrument requires configured hand armor", 0)
end
local settings = {
  instrument = instrument,
  worn = held_instrument == "",
  cloth = cloth,
}

dr.activities.set_stop_handler(function() dr.send("stop play") end)

-- Lich validates the configured worn instrument even when a separate held
-- instrument is selected.
if worn_instrument ~= "" and not dr.inventory_contains(worn_instrument) then
  dr.log("[performance] Could not find " .. worn_instrument)
  dr.activity_support.command("stop play")
  return { ok = true, status = "instrument_missing", goal = goal,
           sacrificed = false,
           mindstate = support.mindstate("Performance") }
end
if instrument == "" or not dr.inventory_contains(instrument) then
  dr.log("[performance] Could not find " .. tostring(instrument))
  dr.activity_support.command("stop play")
  return { ok = true, status = "instrument_missing", goal = goal,
           sacrificed = false,
           mindstate = support.mindstate("Performance") }
end

local instrument_out = nil
local armor_removed = false

local function prepare_held_instrument()
  if settings.worn then return true end
  local armor, armor_why = dr.items.acquire({ noun = hand_armor, worn = true })
  if not armor then
    dr.log("[performance] Could not remove or stow " .. hand_armor
           .. ", exiting: " .. tostring(armor_why))
    return false
  end
  local stowed, stow_why = dr.items.restore({}, armor.id)
  if not stowed then
    dr.log("[performance] Could not remove or stow " .. hand_armor
           .. ", exiting: " .. tostring(stow_why))
    return false
  end
  armor_removed = true

  local held, held_why = dr.items.acquire({ noun = instrument })
  if not held then
    dr.log("[performance] Could not get " .. instrument
           .. ", exiting: " .. tostring(held_why))
    return false
  end
  instrument_out = held
  return true
end

local function restore_held_instrument()
  if instrument_out then
    dr.items.restore({}, instrument_out.id)
    instrument_out = nil
  end
  if armor_removed then
    local armor, why = dr.items.acquire({ noun = hand_armor })
    if armor then dr.items.restore({ worn = true }, armor.id)
    else dr.log("[performance] Could not restore " .. hand_armor
                .. ": " .. tostring(why)) end
    armor_removed = false
  end
end

-- Graceful kill in held-instrument mode: return the instrument to its
-- home and RE-WEAR the hand armor — the one thing the generic wind-down
-- can never do. Failures here are LOUD: better a halt in place than
-- walking to the safe room with the hand armor off.
dr.activities.set_restore_handler(function()
  dr.wait_roundtime()
  dr.activity_support.command("stop play")
  if instrument_out then
    dr.items.restore({}, instrument_out.id)
    instrument_out = nil
  end
  if armor_removed then
    local armor, why = dr.items.acquire({ noun = hand_armor })
    if not armor then
      error("performance: could not retrieve hand armor " .. hand_armor
            .. ": " .. tostring(why), 0)
    end
    local worn, worn_why = dr.items.restore({ worn = true }, armor.id)
    if not worn then
      error("performance: could not re-wear hand armor " .. hand_armor
            .. ": " .. tostring(worn_why), 0)
    end
    armor_removed = false
  end
end)

if not prepare_held_instrument() then
  dr.activity_support.command("stop play")
  return { ok = true, status = "equipment_failed", goal = goal,
           sacrificed = false,
           mindstate = support.mindstate("Performance") }
end

local function begin_song()
  return dr.performance.play_song(settings, { skip_clean = skip_clean })
end

if not begin_song() then
  dr.activity_support.command("stop play")
  return { ok = true, status = "unable_to_play", goal = goal,
           sacrificed = false,
           mindstate = support.mindstate("Performance") }
end

if check_song_only then
  dr.activity_support.command("stop play")
  return { ok = true, status = "song_checked", goal = goal,
           sacrificed = false,
           mindstate = support.mindstate("Performance") }
end

-- One invocation of native performance.lic runs for at most 600 seconds.
-- It tests elapsed time and current mindstate whenever downstream text
-- arrives, so the catch-all response below intentionally models `get`.
local function train_chunk()
  local started = os.time()
  while true do
    -- .gka while a song is playing: stop play and exit right away, never
    -- wait for the song to finish (user directive 2026-09-08; Brachius sat
    -- through a whole concerto). The checkpoint raises the graceful
    -- marker; the restore handler below sends "stop play" on the unwind.
    support.graceful_checkpoint()
    if os.time() - started > 600 then return "runtime_limit" end
    if support.mindstate("Performance") >= goal then return "goal" end

    -- Wait at most 5 s per pass so the checkpoint above gets a turn even
    -- in a silent room; the 600 s chunk limit is still enforced by the
    -- elapsed-time test at the top of the loop.
    local remaining = math.max(1, 601 - (os.time() - started))
    local event = dr.wait_regex({
      "(?i)muster the strength to perform",
      "(?i)You begin |You continue |You find yourself relaxing |You concentrate on your sense of rhythm |You cannot use the",
      "(?i)You finish ",
      "(?i)Perhaps you should find somewhere drier",
      ".+"
    }, { scope = "line", timeout_ms = math.min(remaining, 5) * 1000,
         complete_on_prompt = false })

    if event.reason == "timeout" then
      -- Quiet 5 s: loop back to the checkpoint and the chunk-limit test.
      if os.time() - started > 600 then return "runtime_limit" end
    elseif event.reason ~= "match" then
      error("Performance wait ended: " .. tostring(event.reason), 0)
    elseif event.pattern_index == 1 then
      dr.wait_ms(30000)
    elseif event.pattern_index == 2 then
      if support.mindstate("Performance") >= goal then
        restore_held_instrument()
        return "goal_cleanup"
      end
    elseif event.pattern_index == 3 then
      if support.mindstate("Performance") >= goal then
        restore_held_instrument()
        return "goal_cleanup"
      end
      if not begin_song() then return "unable_to_play" end
    elseif event.pattern_index == 4 then
      restore_held_instrument()
      return "too_wet"
    end
  end
end

local function train_to_goal(repeat_chunks)
  local result = "goal"
  while support.mindstate("Performance") < goal do
    local before = support.mindstate("Performance")
    result = train_chunk()
    if result ~= "runtime_limit" or not repeat_chunks then break end
    local after = support.mindstate("Performance")
    -- The chunk limit can land on the same tick the goal is reached: the
    -- goal is the outcome, not the limit, and no fresh song is started
    -- (live 2026-09-08: "could not run (runtime_limit)" after a new song).
    if after >= goal then return "goal" end
    if after <= before then
      error("Performance exited at " .. after .. "/34 without increasing from "
            .. before .. "/34", 0)
    end
    if not begin_song() then return "unable_to_play" end
  end
  -- The goal can also arrive in the restarted song's own answer ("You
  -- finish playing" + mind lock, then "You begin"): the goal is still the
  -- outcome (Braxa 2026-10-15 00:30, "could not run (runtime_limit)").
  if result == "runtime_limit"
      and support.mindstate("Performance") >= goal then
    return "goal"
  end
  return result
end

local repeat_chunks = context.coordinator == "master-train" or context.sacrifice == true
local status = train_to_goal(repeat_chunks)

-- Lich's before_dying stops play on ordinary return/runtime-limit paths; its
-- held-equipment restoration occurs only on the explicit goal/wet messages.
dr.activity_support.command("stop play")

local sacrificed = false
if context.sacrifice == true
    and support.mindstate("Performance") >= goal then
  local outcome = dr.tarantula.run_workflow("performance", {
    noun = support.setting("activities.tarantula_noun", "harvester spider")
  })
  if outcome.ok then
    sacrificed = true
    if not prepare_held_instrument() then
      error("could not prepare held instrument after Performance sacrifice", 0)
    end
    if not begin_song() then
      error("could not restart Performance after sacrifice", 0)
    end
    status = train_to_goal(true)
    dr.activity_support.command("stop play")
  else
    dr.log("[performance] Tarantula skipped: " .. tostring(outcome.status)
           .. " " .. tostring(outcome.error or ""))
  end
end

return { ok = true, status = status, goal = goal,
         sacrificed = sacrificed,
         mindstate = support.mindstate("Performance") }
