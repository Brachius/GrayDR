-- scholarship-train -- custom Tome + tailoring-book page trainer.

local support = dr.activity_support
local MIND_LOCK = 34
-- Music runs alongside the studying the way Lich's background performance
-- script did (user 2026-09-16): a new song starts whenever one finishes,
-- until Performance itself is mind-locked. The trainer cannot block on the
-- song like the standalone performance activity, so a watch catches the
-- song's end between pages.
local PERFORMANCE_LOCK = 34
local SONG_WATCH = "scholarship-song"
local PORTED = {
  Brachius = { tome = "tel'athi treatise" },
  Dehaka = { tome = "mikkhalbamar manuscript" },
  Braxa = { tome = "tel'athi treatise" },
  Tirax = { tome = "treatise" },
}

-- The Tome of Lore is optional (user 2026-09-11, Matza has none): with no
-- tome configured the trainer studies the book alone. A character with
-- neither a saved block nor a ported entry simply uses the defaults.
local raw_config = dr.configuration.activity("activities.scholarship_train", PORTED)
  or {}
local safe_room = tonumber(support.setting("safe_room", 0)) or 0
local tome = dr.configuration.text(raw_config.tome)
local book = dr.configuration.text(raw_config.book)
if book == "" then book = "tailoring book" end
local chapter_number = raw_config.chapter
if chapter_number == nil then chapter_number = 2 end
if type(chapter_number) ~= "number" or chapter_number < 1
    or chapter_number % 1 ~= 0 then
  error("activities.scholarship_train.chapter must be a positive integer", 0)
end
local chapter_command = "turn my " .. book .. " to chapter " .. chapter_number
local held_tome = nil
local held_book = nil
local started_music = false
local music_settings = nil
local song_watch_added = false
local cleaned = false

local function stop_music()
  if started_music then
    dr.activity_support.command("stop play")
    started_music = false
  end
end

local function restore(item, hand, label)
  if not hand then return nil end
  local ok, why = dr.items.restore({}, hand.id)
  if not ok then dr.log("***WARNING*** Could not stow the " .. label
                        .. ": " .. tostring(why)) end
  return nil
end

local function cleanup()
  if cleaned then return end
  stop_music()
  if song_watch_added then
    pcall(dr.watch.remove, SONG_WATCH)
    song_watch_added = false
  end
  dr.wait_roundtime()
  held_book = restore(book, held_book, book)
  if tome ~= "" then held_tome = restore(tome, held_tome, tome) end
  cleaned = true
end

dr.activities.set_stop_handler(function()
  if cleaned then return end
  if started_music then dr.send("stop play") end
  if held_book then dr.send("stow my " .. book) end
  if held_tome and tome ~= "" then dr.send("stow my " .. tome) end
end)

local function performance_locked()
  return support.mindstate("Performance") >= PERFORMANCE_LOCK
end

-- The song's end, and the two game answers that end it for good, are
-- caught by a watch so the page loop can react without blocking.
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

local function start_music()
  if performance_locked() then
    dr.log("Performance is already mind-locked; studying without music.")
    return
  end
  local instrument = tostring(support.setting(
    "activities.performance_instrument", "zills"))
  if instrument == "" or not dr.inventory_contains(instrument) then
    dr.log("***WARNING*** ;performance stopped before it began playing. Continuing with Scholarship training without music.")
    return
  end
  music_settings = {
    instrument = instrument, worn = true,
    cloth = tostring(support.setting(
      "activities.performance_cleaning_cloth", "chamois cloth")),
  }
  arm_song_watch()
  if dr.performance.play_song(music_settings, {}) then
    started_music = true
  else
    dr.log("***WARNING*** ;performance timed out before it began playing. Continuing with Scholarship training without music.")
  end
end

-- Between pages: a finished song is followed by the next one while
-- Performance still learns; once it is locked the music simply ends.
local function keep_music_going()
  if not started_music or not song_ended() then return end
  dr.watch.reset(SONG_WATCH)
  if performance_locked() then
    dr.log("Performance mind-locked; letting the music end.")
    started_music = false
    return
  end
  if not dr.performance.play_song(music_settings, {}) then
    dr.log("***WARNING*** could not start the next song; continuing without music.")
    started_music = false
  end
end

local ok, outcome = pcall(function()
  if safe_room <= 0 then error("Set the safe room to a positive GrayDR room UID.", 0) end
  support.walk(safe_room, "the Scholarship training room")
  start_music()

  if tome ~= "" then
    held_tome = dr.items.acquire({ noun = tome })
    if not held_tome then error("Could not get the Tome of Lore item.", 0) end
    local tome_study = dr.command("study my " .. tome, {}, {
      timeout_ms = 12000, complete_on_prompt = true,
    })
    if tome_study.reason ~= "prompt" and tome_study.reason ~= "match" then
      error("Could not study the Tome of Lore item.", 0)
    end
  end

  local function open_book()
    held_book = dr.items.acquire({ noun = book })
    if not held_book then error("Could not get the tailoring book.", 0) end
    local chapter = support.command(chapter_command, {
      "(?i)^You turn", "(?i)^The .* is already turned to chapter|already open",
      "(?i)^But you're not holding it|^What were you referring to",
    })
    if chapter.reason ~= "match" or chapter.pattern_index == 3 then
      error("Could not turn the " .. book .. " to chapter " .. chapter_number .. ": "
            .. tostring(chapter.match or chapter.reason), 0)
    end
  end

  -- A waiting handoff is served after every page, the way work orders
  -- serves one after every piece (Jang 2026-10-23: Braxa gave up after 6
  -- minutes while this studied for 13 without looking). The handoff needs
  -- empty hands: the book and tome go away first, and the book comes back
  -- turned to the chapter in the training room.
  local function handoff_between_pages()
    if not dr.handoff.pending() then return end
    dr.wait_roundtime()
    held_book = restore(book, held_book, book)
    if tome ~= "" then held_tome = restore(tome, held_tome, tome) end
    dr.handoff.checkpoint("between Scholarship pages")
    support.walk(safe_room, "the Scholarship training room")
    open_book()
  end

  open_book()

  local ready, why = dr.skills.ensure()
  if not ready then error(tostring(why), 0) end
  local page = 1
  while support.mindstate("Scholarship") < MIND_LOCK do
    local turned = support.command("turn my " .. book .. " to page " .. page, {
      "(?i)^You turn", "(?i)already open", "(?i)chapter does not",
      "(?i)^But you're not holding it",
    })
    if turned.reason ~= "match" then
        error("Could not turn the " .. book .. " to page " .. page .. ": "
            .. tostring(turned.reason), 0)
    elseif turned.pattern_index == 3 then
      page = 1
    elseif turned.pattern_index == 4 then
      error("Could not turn the tailoring book to page " .. page .. ": "
            .. tostring(turned.match), 0)
    else
      local studied = support.command("study my " .. book, {
        "(?i)Roundtime", "(?i)^But you're not holding it|^What were you referring to",
      })
      if studied.reason ~= "match" or studied.pattern_index ~= 1 then
        error("Could not study the " .. book .. ": "
              .. tostring(studied.match or studied.reason), 0)
      end
      dr.wait_roundtime()
      keep_music_going()
      page = page + 1
      handoff_between_pages()
    end
  end
  return { ok = true, status = "complete", mindstate = MIND_LOCK }
end)

local cleanup_ok, cleanup_error = pcall(cleanup)
if not cleanup_ok then
  dr.log("***WARNING*** Scholarship cleanup failed: " .. tostring(cleanup_error))
end
if ok then
  dr.log("***STATUS*** Scholarship is mind locked.")
  return outcome
end
return { ok = false, status = "failed", error = tostring(outcome) }
