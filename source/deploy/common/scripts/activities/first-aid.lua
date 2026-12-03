-- first-aid -- faithful native port of Lich first-aid.lic.

local support = dr.activity_support
local context = ... or {}
local MIND_LOCK = 32

local function trim(text)
  local capture = dr.captures("^\\s*(.*?)\\s*$", tostring(text or ""))
  return capture and capture[2] or tostring(text or "")
end

local function configured_text(id, fallback)
  local value = support.setting(id, nil)
  if value == nil or value == "" then value = fallback end
  if type(value) ~= "string" or value == "" then
    error(id .. " must be configured as nonempty text", 0)
  end
  return value
end

local function canonical_script_name(value)
  local name = string.lower(tostring(value or ""))
  local capture = dr.captures(
    "(?i)(?:^|[\\\\/])([^\\\\/]+?)(?:\\.lua)?$", name)
  return capture and string.lower(capture[2]) or name
end

local function script_running(wanted)
  wanted = canonical_script_name(wanted)
  for _, script in ipairs(dr.scripts.list()) do
    if canonical_script_name(script.name) == wanted then return true end
  end
  return false
end

local focus = "First Aid"
for _, value in ipairs(support.argv(context)) do
  local lower = string.lower(tostring(value))
  if lower == "scholarship" then focus = "Scholarship"
  elseif lower == "both" then focus = "both" end
end
dr.log("[first-aid] Skill focus is: " .. focus)

local use_textbook = support.setting("activities.first_aid_use_textbook", nil)
if use_textbook == nil then
  use_textbook = true
elseif type(use_textbook) ~= "boolean" then
  error("activities.first_aid_use_textbook must be configured as a boolean", 0)
end

local book
if use_textbook then
  local textbook_type = support.setting(
    "activities.first_aid_textbook_type", nil)
  if textbook_type == nil or textbook_type == "" then
    textbook_type = "textbook"
  end
  if type(textbook_type) ~= "string" then
    error("activities.first_aid_textbook_type must be configured as text", 0)
  end
  book = textbook_type
else
  book = configured_text(
    "activities.first_aid_compendium_type", "compendium")
end

local number_of_charts = tonumber(support.setting(
  "activities.first_aid_number_of_charts", 25))
if number_of_charts == nil or number_of_charts < 0
    or number_of_charts ~= math.floor(number_of_charts) then
  error("activities.first_aid_number_of_charts must be a nonnegative integer", 0)
end
local scholarship_modifier = support.setting(
  "activities.first_aid_scholarship_modifier", nil)
if scholarship_modifier ~= nil then
  scholarship_modifier = tonumber(scholarship_modifier)
  if scholarship_modifier == nil then
    error("activities.first_aid_scholarship_modifier must be numeric", 0)
  end
end

local instrument = support.setting("activities.first_aid_instrument_name", nil)
local suppress_performance = instrument ~= nil and instrument ~= false
  and tostring(instrument) ~= ""
local bleed_bot = support.setting("activities.first_aid_bleed_bot", nil)
if bleed_bot == false then bleed_bot = nil end
if bleed_bot ~= nil then bleed_bot = trim(bleed_bot) end
local bleed_bot_room = support.setting(
  "activities.first_aid_bleed_bot_room", nil)

local cleaned = false

-- Music (Brachius 2026-09-25): the zills play from THIS script; no second
-- script runs beside it. (The performance script's cleaning collided with
-- the textbook on Alaint: cloth out, "remove my zills" -> "You need a free
-- hand for that".) The first song starts with the hands still empty, so a
-- needed clean runs in full; a watch catches each song's end and the next
-- song starts between charts until Performance is mind-locked
-- (scholarship-train's shape).
local PERFORMANCE_LOCK = 34
local SONG_WATCH = "first-aid-song"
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

-- Before the book, hands empty.
local function start_music()
  if suppress_performance then return end
  if performance_locked() then
    dr.log("Performance is already mind-locked; studying without music.")
    return
  end
  local zills = tostring(support.setting("activities.performance_instrument", "zills"))
  if zills == "" or not dr.inventory_contains(zills) then
    dr.log("***WARNING*** no " .. zills .. " to play; studying without music.")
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
    dr.log("***WARNING*** the " .. zills .. " would not start; studying without music.")
  end
end

-- Between charts: a finished song is followed by the next one while
-- Performance still learns. The book is in hand here, so a needed clean
-- (cloth + instrument = both hands) waits for the next start.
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

local function cleanup()
  if cleaned then return true end
  local music_ok, music_error = pcall(stop_music)
  local hands_ok, hands_result = pcall(support.empty_hands)
  if script_running("tendother") then dr.scripts.stop("tendother") end
  cleaned = true
  if not music_ok then error(music_error, 0) end
  if not hands_ok then error(hands_result, 0) end
  if hands_result ~= true then error("could not empty hands", 0) end
  return true
end

dr.activities.set_stop_handler(function()
  if cleaned then return end
  local hands = dr.hands()
  if not hands.right.empty then dr.send("stow right") end
  if not hands.left.empty then dr.send("stow left") end
  if started_music then dr.send("stop play") end
  -- Bleed-bot mode starts tendother; never leave it running while the
  -- wind-down walks this character away.
  if script_running("tendother") then dr.scripts.stop("tendother") end
end)

local function goal_reached()
  if focus == "both" then
    return support.mindstate("First Aid") >= MIND_LOCK
      and support.mindstate("Scholarship") >= MIND_LOCK
  end
  return support.mindstate(focus) >= MIND_LOCK
end

local function effective_scholarship()
  local skill = support.skill("Scholarship")
  local rank = skill and tonumber(skill.rank) or nil
  if rank == nil then error("Scholarship rank is unavailable", 0) end
  if scholarship_modifier ~= nil then return rank - scholarship_modifier end
  if rank <= 100 then return rank end
  return rank / 1.6
end

local function load_charts()
  local path = dr.paths.scripts .. "/activities/first-aid-data.lua"
  local chunk, why = loadfile(path, "t")
  if not chunk then error("unable to load anatomy charts: " .. tostring(why), 0) end
  local values = chunk()
  if type(values) ~= "table" then error("anatomy chart data is invalid", 0) end
  return values
end

local function selected_charts(charts, available)
  local eligible = {}
  local scholarship = effective_scholarship()
  for source_index, chart in ipairs(charts) do
    if chart[3] <= scholarship and (available == nil or available[chart[1]]) then
      eligible[#eligible + 1] = { chart = chart, source_index = source_index }
    end
  end
  -- Ruby sort_by is stable, then reverse reverses equal-rank source order.
  table.sort(eligible, function(left, right)
    if left.chart[3] ~= right.chart[3] then
      return left.chart[3] > right.chart[3]
    end
    return left.source_index > right.source_index
  end)
  local selected = {}
  for index = 1, math.min(number_of_charts, #eligible) do
    selected[index] = eligible[index].chart
  end
  return selected
end

local function study_charts(charts)
  for _, chart in ipairs(charts) do
    keep_music_going()
    local turned = support.command("turn my " .. book .. " to " .. chart[2], {
      "(?i)You turn",
      "(?i)That section does not exist",
      "(?i)Turn what\\?",
      "(?i)almost impossible to do",
    })
    if turned.reason == "match" and turned.pattern_index == 1 then
      local result = support.command("study my " .. book, {
        "(?i)You attempt to study",
        "(?i)find it almost impossible to do",
        "(?i)gradually absorbing",
        "(?i)difficult time comprehending the advanced text",
        "(?i)suddenly makes sense to you",
        "(?i)^Why ",
        "(?i)You need to be holding",
        "(?i)discerned all you can",
      })
      if result.reason == "match" and result.pattern_index == 3 then
        for _ = 1, 3 do
          local again = support.command("study my " .. book, {
            "Roundtime", "makes sense", "discerned all you can",
          })
          if again.reason == "match"
              and (again.pattern_index == 2 or again.pattern_index == 3) then
            break
          end
        end
      elseif result.reason == "match" and result.pattern_index == 7 then
        support.command("get my " .. book, {
          "(?i)You get", "(?i)You are already holding",
        })
      end
      dr.wait_roundtime()
      if goal_reached() then break end
    end
  end
end

local function available_compendium_charts()
  -- The full prompt-bounded transaction is the native equivalent of Lich's
  -- bput(opener), pause, reget(40): it keeps this LOOK's lines together while
  -- preserving the same single outgoing command.
  dr.items.waitrt()
  local looked = dr.commands.read("look my " .. book,
    "^The \\w+ lies open to the section on .* physiology", {
      failure = "(?i)What were you referring to|But you're not holding it|I could not find what you were referring to",
    })
  local available = {}
  local after_opener = false
  local captured = 0
  for _, line in ipairs(looked.lines or {}) do
    if not after_opener and dr.match(
        "^The \\w+ lies open to the section on .* physiology", line) then
      after_opener = true
    elseif after_opener and captured < 40 then
      captured = captured + 1
      if dr.match("^   .+$", line) then available[trim(line)] = true end
    end
  end
  return available
end

local function run()
  if bleed_bot ~= nil and bleed_bot ~= "" then
    if bleed_bot_room == nil then
      error("First Aid bleed-bot mode requires a configured room", 0)
    end
    support.walk(bleed_bot_room, "the First Aid bleed bot")
    local started, why = dr.scripts.start("tendother", { bleed_bot })
    if not started then error("could not start Tendother: " .. tostring(why), 0) end
    dr.wait_ms(10000)
    dr.scripts.stop("tendother")
    return { ok = true, status = "bleed_bot", target = bleed_bot }
  end

  local ready, why = dr.skills.ensure()
  if not ready then error(tostring(why), 0) end
  start_music()

  local held, held_why = dr.items.acquire({ noun = book })
  if not held then
    dr.log("Could not get " .. book .. ", exiting.")
    return { ok = false, status = "missing_book", error = tostring(held_why) }
  end

  local available = nil
  if use_textbook then
    -- Lich deliberately continues even if OPEN returns an unrecognized line.
    support.command("open my " .. book, {
      "(?i)You open your", "(?i)That is already open",
    })
  else
    available = available_compendium_charts()
  end

  study_charts(selected_charts(load_charts(), available))
  return {
    ok = true,
    status = "complete",
    first_aid = support.mindstate("First Aid"),
    scholarship = support.mindstate("Scholarship"),
  }
end

local ok, outcome = pcall(run)
local cleanup_ok, cleanup_error = pcall(cleanup)
if not cleanup_ok then
  dr.log("***WARNING*** First Aid cleanup failed: " .. tostring(cleanup_error))
  if ok then
    return { ok = false, status = "cleanup_failed", error = tostring(cleanup_error) }
  end
end
if ok then return outcome end
return { ok = false, status = "failed", error = tostring(outcome) }
