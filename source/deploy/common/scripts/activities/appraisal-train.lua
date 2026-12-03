-- appraisal-train -- assess a fiddle in The Broken Blade hallway to mind lock.

local support = dr.activity_support
local TARGET_ROOM = 2102042 -- Lich room 13733.
local MIND_LOCK = 34
local ASSESS_SETTLE_MS = 800
local runtime = { fiddle_out = false, cleaned = false }

-- The zills play while appraising, from THIS script (Brachius 2026-09-25: no
-- second script beside it; the performance script's cleaning collided
-- with the held item). The first song starts with the hands still empty,
-- so a needed clean runs in full; then the fiddle comes out. A watch
-- catches each song's end and the next song starts between assesses
-- until Performance is mind-locked. Stopped on every exit.
local PERFORMANCE_LOCK = 34
local SONG_WATCH = "appraisal-song"
local music_settings, started_music, song_watch_added = nil, false, false

local function performance_locked()
  return support.mindstate("Performance") >= PERFORMANCE_LOCK
end

local function arm_song_watch()
  pcall(dr.watch.remove, SONG_WATCH)
  dr.watch.add(SONG_WATCH, {
    "(?i)^You finish ",
    "(?i)somewhere drier",
  })
  song_watch_added = true
end

local function song_ended()
  if not song_watch_added then return false end
  local result = dr.watch.get(SONG_WATCH)
  if result == true then return true end
  return type(result) == "table" and (result.reason == "match" or result.reason == "set")
end

local function stop_music()
  if song_watch_added then
    pcall(dr.watch.remove, SONG_WATCH)
    song_watch_added = false
  end
  if started_music then
    started_music = false
    dr.performance.stop()
  end
end

local function start_music()
  if performance_locked() then
    dr.log("Performance is already mind-locked; appraising without music.")
    return
  end
  local zills = tostring(support.setting("activities.performance_instrument", "zills"))
  if zills == "" or not dr.inventory_contains(zills) then
    dr.log("***WARNING*** no " .. zills .. " to play; appraising without music.")
    return
  end
  music_settings = {
    instrument = zills, worn = true,
    cloth = tostring(support.setting("activities.performance_cleaning_cloth", "chamois cloth")),
  }
  arm_song_watch()
  if dr.performance.play_song(music_settings, {}) then
    started_music = true
  else
    dr.log("***WARNING*** the " .. zills .. " would not start; appraising without music.")
  end
end

-- Between assesses: the fiddle is in hand, so a needed clean waits for
-- the next start.
local function keep_music_going()
  if not started_music or not song_ended() then return end
  dr.watch.reset(SONG_WATCH)
  if performance_locked() then
    dr.log("Performance mind-locked; letting the music end.")
    started_music = false
    return
  end
  if not dr.performance.play_song(music_settings, { skip_clean = true }) then
    dr.log("***WARNING*** could not start the next song; continuing without music.")
    started_music = false
  end
end

local function held_fiddle()
  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side]
    if not hand.empty
        and string.find(string.lower(tostring(hand.text or "")),
                        "fiddle", 1, true) then
      return hand
    end
  end
  return nil
end

local function fiddle_held()
  return held_fiddle() ~= nil
end

local function stow_fiddle()
  dr.wait_roundtime()
  local hand = held_fiddle()
  if not hand then return true end
  return dr.items.restore({ worn = false, tied = false }, hand.id)
end

dr.activities.set_stop_handler(function()
  if runtime.cleaned then return end
  if runtime.fiddle_out or fiddle_held() then dr.send("stow my fiddle") end
  if started_music then dr.send("stop play") end
end)

local function run()
  local ready, why = dr.skills.ensure()
  if not ready then error(tostring(why), 0) end
  support.walk(TARGET_ROOM, "The Broken Blade hallway")
  start_music()

  local get_result
  while true do
    dr.wait_roundtime()
    get_result = dr.command("get my fiddle", {
      "(?i)You get", "(?i)You are already holding",
      "(?i)\\.\\.\\.wait", "(?i)What were you referring to",
      "(?i)Could not find",
    }, { scope = "line", timeout_ms = 12000, complete_on_prompt = false })
    if get_result.reason == "match" and get_result.pattern_index == 3 then
      dr.wait_ms(500)
    else
      break
    end
  end

  if get_result.reason ~= "match" or get_result.pattern_index > 2 then
    dr.log("***ERROR*** Could not retrieve the fiddle: "
           .. tostring(get_result.match or get_result.reason))
    return { ok = true, status = "missing_fiddle" }
  end
  runtime.fiddle_out = true

  while support.mindstate("Appraisal") < MIND_LOCK do
    keep_music_going()
    -- No "...wait" arm (Brachius 2026-09-25): the send layer owns the rebuff
    -- and resends; the old arm was this script resending on its own.
    local result = support.command("assess my fiddle", { "(?i)Roundtime:" })
    if result.reason ~= "match" then
      error("Assessing the fiddle failed: " .. tostring(result.reason), 0)
    end
    dr.wait_roundtime()
    -- ASSESS applies its roundtime a second time after its "few moments"
    -- pause, up to ~0.76 s past the printed count (measured on Jang,
    -- 2026-09-20: 14 of 14 clean at an 800 ms pause, a rebuff still at 750).
    -- The settle keeps the loop rebuff-free; only assess needs it.
    dr.wait_ms(ASSESS_SETTLE_MS)
  end

  if not stow_fiddle() then
    dr.log("***WARNING*** Appraisal cleanup could not stow the fiddle.")
  end
  runtime.fiddle_out = false
  dr.log("***STATUS*** Appraisal is mind locked.")
  return { ok = true, status = "complete", mindstate = 34 }
end

local ok, outcome = pcall(run)
if (runtime.fiddle_out or fiddle_held()) and not stow_fiddle() then
  dr.log("***WARNING*** Appraisal cleanup could not stow the fiddle.")
end
local stopped, stop_why = pcall(stop_music)
if not stopped then dr.log("***WARNING*** Appraisal cleanup could not stop the music: " .. tostring(stop_why)) end
runtime.cleaned = true
if ok then return outcome end
return { ok = false, status = "failed", error = tostring(outcome) }
