-- Test shim (2026-10-14): scripts read dr.field("room") etc.; when this
-- probe fakes dr.state, dr.field answers from the fake.
do
  local native_state, native_field = dr.state, dr.field
  dr.field = function(path)
    if dr.state == native_state then return native_field(path) end
    local value, rest = dr.state(), tostring(path)
    while value ~= nil and rest ~= "" do
      if type(value) ~= "table" then return nil end
      local dot = string.find(rest, ".", 1, true)
      local key = dot and string.sub(rest, 1, dot - 1) or rest
      rest = dot and string.sub(rest, dot + 1) or ""
      value = value[key]
    end
    return value
  end
end
local run_activity = dr.activities.run
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.wait_prep = function() end
dr.log = function() end
dr.skills.ensure = function() return true end
local projected_settings = {}
dr.settings.get = function(id)
  if projected_settings[id] ~= nil then return projected_settings[id], nil end
  if id == "safe_room" then return 2032019 end
  return nil, "unknown_setting"
end

local empty = { empty=true, id="", noun="", text="" }
dr.hands = function() return { right=empty, left=empty } end
dr.activity_support.empty_hands = function() return true end
dr.activity_support.walk = function() end
dr.activity_support.fix_standing = function() return true end

-- First Aid textbook: reproduce Brachius's captured chart order and the
-- repeat-study branch, while proving Performance is a separate child script.
local original_scripts_list = dr.scripts.list
local original_scripts_start = dr.scripts.start
local original_scripts_stop = dr.scripts.stop
local original_empty_hands = dr.activity_support.empty_hands
local original_wait_ms = dr.wait_ms
local original_command = dr.command

-- Brachius has no first-aid profile block.  Textbook mode and the textbook
-- noun must therefore work from native defaults; an unused bad compendium
-- value must not interfere with this path.
projected_settings["activities.first_aid_compendium_type"] = false
projected_settings["activities.first_aid_number_of_charts"] = 25
projected_settings["activities.first_aid_performance_pause"] = 3

local fa_mind, scholarship_mind = 0, 0
local running_scripts, script_starts, script_stops = {}, {}, {}
local pauses, empty_hands_calls = {}, 0
local turn_order, study_counts = {}, {}
local current_chart = nil
local repeated = {
  Alfar=true, Sprite=true, Fendryad=true, Dryad=true, Gelapod=true,
  Wasp=true, Warklin=true, Dolomar=true, ["Horse Fly"]=true,
  Silverfish=true, Spider=true, Celpeze=true, Angiswaerd=true, Mammoth=true,
}

dr.character = function() return "Brachius" end
dr.activity_support.skill = function(name)
  return { name=name, rank=name == "Scholarship" and 1184 or 500,
    mindstate=name == "First Aid" and fa_mind or scholarship_mind }
end
dr.activity_support.mindstate = function(name)
  return name == "First Aid" and fa_mind or scholarship_mind
end
dr.items.acquire = function(item)
  assert(item.noun == "textbook")
  return { empty=false, id="book-1", noun=item.noun, text=item.noun }
end
dr.scripts.list = function()
  local result = {}
  for name in pairs(running_scripts) do result[#result + 1] = { name=name } end
  return result
end
dr.scripts.start = function(name, arguments)
  script_starts[#script_starts + 1] = name .. ":" .. table.concat(arguments, ",")
  running_scripts[name] = true
  return true
end
dr.scripts.stop = function(name)
  script_stops[#script_stops + 1] = name
  running_scripts[name] = nil
  return 1
end
dr.wait_ms = function(milliseconds) pauses[#pauses + 1] = milliseconds end
dr.activity_support.empty_hands = function()
  empty_hands_calls = empty_hands_calls + 1
  return true
end
dr.activity_support.command = function(command)
  if command == "open my textbook" then
    return { reason="match", pattern_index=2, match="That is already open" }
  end
  local turned = dr.captures("^turn my textbook to (.+)$", command)
  if turned then
    current_chart = turned[2]
    turn_order[#turn_order + 1] = current_chart
    return { reason="match", pattern_index=1, match="You turn" }
  end
  if command == "study my textbook" then
    assert(current_chart ~= nil)
    study_counts[current_chart] = (study_counts[current_chart] or 0) + 1
    if repeated[current_chart] and study_counts[current_chart] == 1 then
      return { reason="match", pattern_index=3, match="gradually absorbing" }
    end
    if current_chart == "Mammoth" then fa_mind = 32 end
    return { reason="match",
      pattern_index=repeated[current_chart] and 2 or 5,
      match=repeated[current_chart] and "makes sense" or "suddenly makes sense" }
  end
  error("unexpected first-aid command: " .. command)
end

-- Music from first-aid itself (Brachius 2026-09-25): no performance script;
-- the first song starts before the book (a needed clean runs there), the
-- next song starts between charts when one finishes, cleaning skipped
-- with the book in hand; the music is stopped at cleanup.
local inventory_before_fa = dr.inventory_contains
local play_before_fa, stop_before_fa = dr.performance.play_song, dr.performance.stop
local fa_watch_add, fa_watch_get = dr.watch.add, dr.watch.get
local fa_watch_reset, fa_watch_remove = dr.watch.reset, dr.watch.remove
local songs_played, music_stops, fa_watches, finished_polls = 0, 0, {}, 0
dr.inventory_contains = function(name) return name == "zills" end
dr.performance.play_song = function(settings, options)
  assert(settings.instrument == "zills" and settings.worn == true)
  songs_played = songs_played + 1
  if songs_played == 1 then
    assert(not (options or {}).skip_clean, "the first song cleans when needed")
  else
    assert((options or {}).skip_clean == true, "a song with the book in hand never cleans")
  end
  return true
end
dr.performance.stop = function() music_stops = music_stops + 1 end
dr.watch.add = function(name, patterns) fa_watches[name] = patterns end
dr.watch.remove = function(name) fa_watches[name] = nil end
dr.watch.reset = function() end
dr.watch.get = function(name)
  if fa_watches[name] == nil then return nil end
  finished_polls = finished_polls + 1
  if finished_polls <= 2 then return { reason = "match", match = "You finish playing" } end
  return { reason = "pending" }
end

local result = run_activity("first-aid", {})
local expected_order = {
  "Alfar", "Sprite", "Fendryad", "Dryad", "Gelapod", "Wasp",
  "Warklin", "Dolomar", "Horse Fly", "Westanuryn", "Crab",
  "Silverfish", "Spider", "Celpeze", "Elsralael", "Toad",
  "Angiswaerd", "Manatee", "La'heke", "Shark", "Floratroll",
  "Armadillo", "Hawk", "Penguin", "Mammoth",
}
assert(result.ok and result.status == "complete" and result.first_aid == 32,
  tostring(result.status) .. ": " .. tostring(result.error))
assert(table.concat(turn_order, "|") == table.concat(expected_order, "|"))
for _, chart in ipairs(expected_order) do
  assert(study_counts[chart] == (repeated[chart] and 2 or 1), chart)
end
-- Zills without a second script and without the startup pause.
assert(#script_starts == 0 and #script_stops == 0, "no performance script: " .. table.concat(script_starts, ","))
assert(songs_played == 3 and music_stops == 1, "opening song + one after each of two finished songs, stopped once: " .. songs_played .. "/" .. music_stops)
assert(fa_watches["first-aid-song"] == nil, "the song watch is removed at cleanup")
assert(#pauses == 0 and empty_hands_calls == 1, "no startup pause: " .. tostring(pauses[1]))

-- Missing textbook is a fail-closed result, but still performs both cleanup
-- duties that Lich's before_dying block owns.
fa_mind, running_scripts, script_starts, script_stops = 0, {}, {}, {}
empty_hands_calls, songs_played, music_stops = 0, 0, 0
dr.items.acquire = function() return nil, "not found" end
result = run_activity("first-aid", {})
assert(not result.ok and result.status == "missing_book")
assert(#script_starts == 0, "no performance script")
assert(songs_played == 1 and music_stops == 1 and empty_hands_calls == 1, "the music started before the book and was stopped at cleanup")

-- Bleed-bot mode starts Tendother independently, waits ten seconds, then
-- stops it; it must not call the Tendother activity synchronously.
projected_settings["activities.first_aid_bleed_bot"] = "Jang"
projected_settings["activities.first_aid_bleed_bot_room"] = 765432
running_scripts, script_starts, script_stops, pauses = {}, {}, {}, {}
local bleed_walks = {}
dr.activity_support.walk = function(room) bleed_walks[#bleed_walks + 1] = room end
result = run_activity("first-aid", {})
assert(result.ok and result.status == "bleed_bot")
assert(bleed_walks[1] == 765432 and script_starts[1] == "tendother:Jang")
assert(pauses[1] == 10000 and script_stops[1] == "tendother")

projected_settings["activities.first_aid_use_textbook"] = nil
projected_settings["activities.first_aid_textbook_type"] = nil
projected_settings["activities.first_aid_compendium_type"] = nil
projected_settings["activities.first_aid_number_of_charts"] = nil
projected_settings["activities.first_aid_performance_pause"] = nil
projected_settings["activities.first_aid_bleed_bot"] = nil
projected_settings["activities.first_aid_bleed_bot_room"] = nil
dr.scripts.list = original_scripts_list
dr.scripts.start = original_scripts_start
dr.scripts.stop = original_scripts_stop
dr.activity_support.empty_hands = original_empty_hands
dr.wait_ms = original_wait_ms
dr.command = original_command
dr.activity_support.walk = function() end
dr.inventory_contains = inventory_before_fa
dr.performance.play_song, dr.performance.stop = play_before_fa, stop_before_fa
dr.watch.add, dr.watch.get = fa_watch_add, fa_watch_get
dr.watch.reset, dr.watch.remove = fa_watch_reset, fa_watch_remove

if FIRST_AID_ONLY == true then
  dr.log("first-aid-behavior-probe: ok")
  return
end

-- Scholarship: Tome study reaches a prompt, then chapter/page study locks.
local scholarship, acquired = 0, {}
local expected_tome, expected_book, expected_chapter =
  "tel'athi treatise", "tailoring book", 2
dr.activity_support.mindstate = function() return scholarship end
dr.items.acquire = function(item)
  acquired[#acquired + 1] = item.noun
  return { empty=false, id="item-" .. #acquired, noun=item.noun, text=item.noun }
end
dr.command = function(command)
  assert(command == "study my " .. expected_tome)
  return { reason="prompt", lines={} }
end
dr.activity_support.command = function(command)
  if command == "turn my " .. expected_book .. " to chapter " .. expected_chapter
      or string.find(command, "turn my " .. expected_book .. " to page", 1, true) then
    return { reason="match", pattern_index=1, match="You turn" }
  elseif command == "study my " .. expected_book then
    scholarship = 34
    return { reason="match", pattern_index=1, match="Roundtime" }
  end
  error("unexpected scholarship command: " .. command)
end
result = run_activity("scholarship-train", {})
assert(result.ok and result.mindstate == 34 and #acquired == 2)

-- A synthetic character can configure the tome, book, and chapter directly.
dr.character = function() return "Nobody" end
projected_settings["activities.scholarship_train"] = {
  tome = "field guide", book = "engineering book", chapter = 3,
}
scholarship, acquired = 0, {}
expected_tome, expected_book, expected_chapter = "field guide", "engineering book", 3
result = run_activity("scholarship-train", {})
assert(result.ok and result.mindstate == 34 and #acquired == 2)
assert(acquired[1] == "field guide" and acquired[2] == "engineering book")

-- No Tome of Lore (user 2026-09-11, Matza): the book alone is studied and
-- no tome is ever fetched. A character with no block at all gets defaults.
projected_settings["activities.scholarship_train"] = nil
dr.character = function() return "Matza" end
scholarship, acquired = 0, {}
expected_tome, expected_book, expected_chapter = nil, "tailoring book", 2
dr.command = function(command)
  error("no tome must be studied without one configured: " .. command)
end
result = run_activity("scholarship-train", {})
assert(result.ok and result.mindstate == 34,
       tostring(result.status) .. ": " .. tostring(result.error))
assert(#acquired == 1 and acquired[1] == "tailoring book")
projected_settings["activities.scholarship_train"] = nil

-- Music keeps going (user 2026-09-16): with the zills in inventory a song
-- starts, and each time a song finishes between pages the next one starts,
-- until Performance is mind-locked; then the music is simply left to end.
local perf_mind, songs_played, finished_songs, watches = 0, 0, 0, {}
dr.activity_support.mindstate = function(name)
  if name == "Performance" then return perf_mind end
  return scholarship
end
local inventory_before = dr.inventory_contains
dr.inventory_contains = function(name) return name == "zills" end
local play_before = dr.performance.play_song
dr.performance.play_song = function(settings, options)
  assert(settings.instrument == "zills" and settings.worn == true)
  songs_played = songs_played + 1
  return true
end
local watch_add_before, watch_get_before = dr.watch.add, dr.watch.get
local watch_reset_before, watch_remove_before = dr.watch.reset, dr.watch.remove
dr.watch.add = function(name, patterns) watches[name] = patterns end
dr.watch.remove = function(name) watches[name] = nil end
dr.watch.reset = function() end
dr.watch.get = function(name)
  -- every page finishes a song while the watch is armed
  if watches[name] == nil then return nil end
  finished_songs = finished_songs + 1
  return { reason = "match", match = "You finish playing" }
end
local pages = 0
dr.activity_support.command = function(command)
  if command == "turn my " .. expected_book .. " to chapter " .. expected_chapter
      or string.find(command, "turn my " .. expected_book .. " to page", 1, true) then
    return { reason="match", pattern_index=1, match="You turn" }
  elseif command == "study my " .. expected_book then
    pages = pages + 1
    if pages == 3 then perf_mind = 34 end   -- Performance locks during page 3
    if pages == 5 then scholarship = 34 end -- Scholarship locks at page 5
    return { reason="match", pattern_index=1, match="Roundtime" }
  end
  error("unexpected scholarship command: " .. command)
end
scholarship, acquired = 0, {}
result = run_activity("scholarship-train", {})
assert(result.ok and result.mindstate == 34, tostring(result.status) .. ": " .. tostring(result.error))
-- opening song + a new one after pages 1 and 2; page 3's finish sees the
-- lock and stops; pages 4 and 5 play nothing.
assert(songs_played == 3, "songs played: " .. tostring(songs_played))
assert(watches["scholarship-song"] == nil, "the song watch is removed at cleanup")

-- Performance already locked at the start: no music at all.
perf_mind, songs_played, scholarship, acquired, pages = 34, 0, 0, {}, 0
result = run_activity("scholarship-train", {})
assert(result.ok and songs_played == 0, "locked performance must not play")

-- A handoff waiting between pages (Jang 2026-10-23: Braxa gave up while
-- Scholarship studied 13 minutes without looking): after page 2 the book
-- and tome are put away, the handoff runs, and the book comes back turned
-- to the chapter before page 3.
local pending_before, checkpoint_before = dr.handoff.pending, dr.handoff.checkpoint
local handoff_waiting, handoffs, chapter_turns, page_turns = false, {}, 0, {}
local stows, command_before = {}, dr.command
dr.command = function(command)
  if string.find(command, "stow #", 1, true) == 1 then
    stows[#stows + 1] = command
    return { reason="match", pattern_index=1, match="You put", lines={} }
  end
  error("unexpected direct command: " .. command)
end
dr.handoff.pending = function() return handoff_waiting end
dr.handoff.checkpoint = function(reason)
  handoffs[#handoffs + 1] = { reason = reason, pages = pages, stows = #stows }
  handoff_waiting = false
end
dr.activity_support.command = function(command)
  if command == "turn my " .. expected_book .. " to chapter " .. expected_chapter then
    chapter_turns = chapter_turns + 1
    return { reason="match", pattern_index=1, match="You turn" }
  elseif string.find(command, "turn my " .. expected_book .. " to page", 1, true) then
    page_turns[#page_turns + 1] = command
    return { reason="match", pattern_index=1, match="You turn" }
  elseif command == "study my " .. expected_book then
    pages = pages + 1
    if pages == 2 then handoff_waiting = true end
    if pages == 4 then scholarship = 34 end
    return { reason="match", pattern_index=1, match="Roundtime" }
  end
  error("unexpected scholarship command: " .. command)
end
perf_mind, songs_played, scholarship, acquired, pages = 34, 0, 0, {}, 0
result = run_activity("scholarship-train", {})
assert(result.ok and result.mindstate == 34, tostring(result.status) .. ": " .. tostring(result.error))
assert(#handoffs == 1 and handoffs[1].pages == 2,
       "one handoff after page 2, got " .. #handoffs)
assert(handoffs[1].stows == 1, "the book is put away before the handoff")
assert(chapter_turns == 2, "the chapter is turned again after the handoff")
assert(#acquired == 2 and acquired[1] == "tailoring book" and acquired[2] == "tailoring book",
       "the book is fetched again after the handoff")
assert(page_turns[3] == "turn my " .. expected_book .. " to page 3",
       "studying resumes on page 3")
dr.handoff.pending, dr.handoff.checkpoint = pending_before, checkpoint_before
dr.command = command_before

dr.inventory_contains = inventory_before
dr.performance.play_song = play_before
dr.watch.add, dr.watch.get = watch_add_before, watch_get_before
dr.watch.reset, dr.watch.remove = watch_reset_before, watch_remove_before
dr.activity_support.mindstate = function() return scholarship end

-- Locksmithing: prioritized jewelry trainer is picked repeatedly until warm.
dr.character = function() return "Braxa" end
local lock_mind, box_held, jewelry_gets, picks = 0, false, 0, 0
local lock_commands = {}
dr.activity_support.mindstate = function() return lock_mind end
dr.performance.play_song = function() return false end
dr.hands = function()
  local right = box_held
    and { empty=false, id="box-1", noun="box", text="a jewelry box" }
    or empty
  return { right=right, left=empty }
end
dr.activity_support.command = function(command)
  lock_commands[#lock_commands + 1] = command
  if command == "get my jewelry box from my hunting pack" then
    jewelry_gets = jewelry_gets + 1; box_held = true
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "pick my box" then
    picks = picks + 1
    if picks == 1 then return { reason="match", pattern_index=3, match="it opens" } end
    lock_mind = 34
    return { reason="match", pattern_index=4, match="The lock feels warm" }
  elseif command == "close my box" or command == "lock my box" then
    return { reason="match", pattern_index=1, match="ok" }
  elseif command == "put my jewelry box in my hunting pack" then
    box_held = false
    return { reason="match", pattern_index=1, match="You put" }
  end
  return { reason="match", pattern_index=1, match="ok" }
end
local original_exists = dr.activities.exists
dr.activities.exists = function(name) return name == "sell-loot" or original_exists(name) end
local nested_sell = 0
dr.activities.run = function(name, context)
  if name == "sell-loot" then nested_sell = nested_sell + 1
    return { ok=true, status="complete" } end
  return run_activity(name, context)
end
result = run_activity("locksmithing", {})
assert(result.ok and jewelry_gets == 1 and picks == 2 and nested_sell == 1,
  tostring(result.ok) .. "/" .. tostring(result.status) .. "/" .. tostring(result.error) .. " gets=" .. jewelry_gets .. " picks=" .. picks
    .. " sell=" .. nested_sell .. " cmds=" .. table.concat(lock_commands, "|") .. " exists=" .. tostring(dr.activities.exists("sell-loot")) .. " names=" .. table.concat(dr.activities.names(), ","))
dr.activities.run = run_activity
dr.activities.exists = original_exists

-- A synthetic character can configure daily Locksmithing trainers directly.
dr.character = function() return "Nobody" end
projected_settings["activities.locksmithing"] = {
  training_box_list = { "synthetic box" },
  consumable_lockboxes = {},
  prioritize_consumable_lockboxes = false,
  pick_live_boxes = false,
  picking_worn_lockbox = false,
  use_lockpick_ring = true,
  lockpick_container = "lockpick case",
  sell_loot = false,
  safe_room = 0,
  loot_container = "satchel",
}
lock_mind, box_held, picks = 0, false, 0
dr.activity_support.command = function(command)
  if command == "get my first synthetic box" then
    box_held = true
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "pick my box" then
    picks = picks + 1
    if picks == 1 then return { reason="match", pattern_index=3, match="it opens" } end
    lock_mind = 34
    return { reason="match", pattern_index=4, match="The lock feels warm" }
  elseif command == "close my box" or command == "lock my box" then
    return { reason="match", pattern_index=1, match="ok" }
  elseif command == "put my synthetic box in my satchel" then
    box_held = false
    return { reason="match", pattern_index=1, match="You put" }
  end
  return { reason="match", pattern_index=1, match="ok" }
end
-- Locksmithing walks to the Picking room setting before it trains (a
-- Before row has no room of its own, Brachius 2026-09-29).
projected_settings["activities.pick_room"] = 2032018
local lock_walks = {}
local lock_walk_before = dr.activity_support.walk
dr.activity_support.walk = function(room) lock_walks[#lock_walks + 1] = room end
result = run_activity("locksmithing", {})
assert(result.ok and picks == 2, tostring(result.error))
assert(#lock_walks == 1 and lock_walks[1] == 2032018,
  "locksmithing did not walk to the picking room: " .. table.concat(lock_walks, ","))
-- No picking room set: no walk.
projected_settings["activities.pick_room"] = nil
lock_mind, box_held, picks, lock_walks = 0, false, 0, {}
result = run_activity("locksmithing", {})
assert(result.ok and #lock_walks == 0, "walked without a picking room")
dr.activity_support.walk = lock_walk_before

-- Two training boxes listed (Brachius 2026-10-06): both are tried every run,
-- even when the first is already used up for the day, before any keepsake
-- or jewelry box; with one listed there is never a "second".
projected_settings["activities.locksmithing"].training_box_list =
  { "synthetic box", "synthetic box" }
projected_settings["activities.locksmithing"].consumable_lockboxes = { "keepsake box" }
lock_mind, box_held, picks = 0, false, 0
local two_commands = {}
dr.activity_support.command = function(command)
  two_commands[#two_commands + 1] = command
  if command == "get my first synthetic box" or command == "get my second synthetic box" then
    box_held = true
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "pick my box" then
    picks = picks + 1
    -- The first box is already spent today: "too hot" at once.
    if picks == 1 then return { reason="match", pattern_index=4, match="The lock feels warm" } end
    if picks == 2 then return { reason="match", pattern_index=3, match="it opens" } end
    lock_mind = 34
    return { reason="match", pattern_index=4, match="The lock feels warm" }
  elseif command == "close my box" or command == "lock my box" then
    return { reason="match", pattern_index=1, match="ok" }
  elseif command == "put my synthetic box in my satchel" then
    box_held = false
    return { reason="match", pattern_index=1, match="You put" }
  elseif command == "get my keepsake box from my satchel" then
    error("a keepsake box came out before the second training box: "
      .. table.concat(two_commands, "|"))
  end
  return { reason="match", pattern_index=1, match="ok" }
end
result = run_activity("locksmithing", {})
assert(result.ok and picks == 3, tostring(result.error) .. " picks=" .. picks)
local order = table.concat(two_commands, "|")
local first_at = string.find(order, "get my first synthetic box", 1, true)
local second_at = string.find(order, "get my second synthetic box", 1, true)
assert(first_at and second_at and first_at < second_at, order)
assert(not string.find(order, "get my third synthetic box", 1, true), order)
projected_settings["activities.locksmithing"].training_box_list = { "synthetic box" }
projected_settings["activities.locksmithing"].consumable_lockboxes = {}
lock_mind, box_held, picks, two_commands = 0, false, 0, {}
result = run_activity("locksmithing", {})
assert(result.ok and not string.find(table.concat(two_commands, "|"),
  "get my second synthetic box", 1, true), "one listed box asked for a second")

-- A run that ends in the middle of a pick (a graceful stop) puts the box
-- back in its own container before master-train's plain STOW can send it
-- to the backpack (Braxa 2026-09-25).
lock_mind, box_held, picks = 0, false, 0
local stop_commands = {}
dr.activity_support.command = function(command)
  stop_commands[#stop_commands + 1] = command
  if command == "get my first synthetic box" then
    box_held = true
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "pick my box" then
    picks = picks + 1
    if picks == 2 then error("GRACEFUL_STOP_REQUESTED", 0) end
    return { reason="match", pattern_index=3, match="it opens" }
  elseif command == "put my synthetic box in my satchel" then
    box_held = false
    return { reason="match", pattern_index=1, match="You put" }
  end
  return { reason="match", pattern_index=1, match="ok" }
end
pcall(run_activity, "locksmithing", {})
assert(picks == 2 and box_held == false
  and stop_commands[#stop_commands] == "put my synthetic box in my satchel",
  "box not put back after an early end: " .. table.concat(stop_commands, "|"))
projected_settings["activities.locksmithing"] = nil

-- Trading's already-at-target branch still opens and closes both loot bags.
dr.character = function() return "Jang" end
local trade_commands = {}
dr.activity_support.mindstate = function() return 34 end
dr.activity_support.command = function(command)
  trade_commands[#trade_commands + 1] = command
  return { reason="match", pattern_index=1, match="ok" }
end
result = run_activity("trading-train", {})
assert(result.ok and result.status == "already_at_sell_target")
assert(trade_commands[1] == "open my thigh bag"
  and trade_commands[2] == "open my duffel bag")

-- A synthetic Trader finds an exact cached pouch before walking or casting.
dr.character = function() return "Nobody" end
projected_settings["activities.trading_train"] = {
  guild = "Trader",
  profit_pouch_adjectives = { "black" },
  profit_pouch_containers = { "profit bag" },
  bags_to_open_and_close = { "profit bag" },
  gem_buyer_room = 700001, gem_buyer_entry = "go arch",
  mags_name = "trainer", mags_room = 700002,
  forage_room = 700003, combat_abort_room = 700004,
  task_container = "task pack",
  training_pouch = "practice pouch",
  training_pouch_source = "task pack",
  training_pouch_processed = "used bag",
  finesse_spell = { name="Finesse", abbrev="fin", mana=20,
    cambrinth={20} },
  cast = { cambrinth="cambrinth orb", cambrinth_cap=20,
    stored_cambrinth=false, cambrinth_invoke_exact_amount=true },
}
local trade_mind, pouch_held, finesse_casts = 0, false, 0
dr.activity_support.mindstate = function() return trade_mind end
dr.spells.active = function() return {} end
dr.spells.cast = function() finesse_casts = finesse_casts + 1 return true end
dr.hands = function()
  local right = pouch_held
    and { empty=false, id="pouch-1", noun="pouch", text="a black gem pouch" }
    or empty
  return { right=right, left=empty }
end
dr.state = function()
  return { inventory={ complete=true, items={
    { display_name="a profit bag", observed_id="profit-1", depth=0 },
    { display_name="a black gem pouch", observed_id="pouch-1",
      parent_observed_id="profit-1", depth=1 },
  } } }
end
-- A complete cache never LOOKs: any read through dr.command here is the
-- old discovery path and fails the probe. The sale itself is a patterned
-- send (2026-09-27): the buyer's payout line is the success arm.
local direct_commands, sales = {}, {}
dr.command = function(command)
  direct_commands[#direct_commands + 1] = command
  error("cached pouch discovery unexpectedly used a read: " .. command)
end
dr.activity_support.command = function(command)
  if command == "open my profit bag" or command == "close my profit bag"
      or command == "go arch" then
    return { reason="match", pattern_index=1, match="ok" }
  elseif command == "sell my black pouch" then
    sales[#sales + 1] = command
    trade_mind = 34
    return { reason="match", pattern_index=1,
             match="Veilex scrutinizes the contents of the black gem pouch carefully, then hands you 288721 Dokoras." }
  elseif command == "get my black pouch from my profit bag" then
    pouch_held = true
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "drop my black pouch" then
    pouch_held = false
    return { reason="match", pattern_index=1, match="You drop" }
  end
  error("unexpected cached-pouch Trading command: " .. command)
end
local trading_walks = {}
dr.activity_support.walk = function(room) trading_walks[#trading_walks + 1] = room end
result = run_activity("trading-train", {})
assert(result.ok and result.status == "sell_target", tostring(result.error))
assert(finesse_casts == 1 and trading_walks[1] == 700001 and #trading_walks == 1)
assert(#sales == 1 and sales[1] == "sell my black pouch", "the cached pouch was not sold")
assert(#direct_commands == 0, "cached pouch discovery unexpectedly used LOOK")

-- A complete cache with no pouch skips the buyer and Finesse, then uses the
-- same snapshot contract for the nuloe-stem task count.
trade_mind, pouch_held, finesse_casts = 0, false, 0
local stems_given = 0
direct_commands, trading_walks = {}, {}
dr.hands = function() return { right=empty, left=empty } end
dr.state = function()
  return { inventory={ complete=true, items={
    { display_name="a profit bag", observed_id="profit-1", depth=0 },
    { display_name="a task pack", observed_id="pack-1", depth=0 },
    { display_name="a nuloe stem", observed_id="stem-1",
      parent_observed_id="pack-1", quantity=1, depth=1 },
    { display_name="a nuloe stem", observed_id="stem-2",
      parent_observed_id="pack-1", quantity=1, depth=1 },
    { display_name="a nuloe stem", observed_id="stem-3",
      parent_observed_id="pack-1", quantity=1, depth=1 },
  } } }
end
dr.command = function(command)
  direct_commands[#direct_commands + 1] = command
  error("unexpected no-pouch Trading command: " .. command)
end
dr.activity_support.command = function(command)
  if command == "open my profit bag" or command == "close my profit bag"
      or command == "open my task pack" then
    return { reason="match", pattern_index=1, match="ok" }
  elseif command == "ask trainer for task" then
    return { reason="match", pattern_index=2, match="already on a task" }
  elseif command == "task" then
    return { reason="match", pattern_index=1,
      match="retrieve 3 nuloe stems", captures={ false, "3" } }
  elseif command == "get my nuloe stem from my task pack" then
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "give my nuloe stem to trainer" then
    stems_given = stems_given + 1
    if stems_given == 3 then
      trade_mind = 32
      return { reason="match", pattern_index=2,
        match="thank you so much for your help" }
    end
    return { reason="match", pattern_index=1, match="more" }
  end
  error("unexpected projected Trading command: " .. command)
end
dr.activity_support.walk = function(room) trading_walks[#trading_walks + 1] = room end
result = run_activity("trading-train", {})
assert(result.ok and result.status == "complete" and stems_given == 3,
  tostring(result.error))
assert(finesse_casts == 0 and trading_walks[1] == 700002
    and trading_walks[2] == 700002 and #trading_walks == 2,
  "no-pouch preflight cast=" .. finesse_casts .. " walks="
    .. table.concat(trading_walks, ","))
assert(#direct_commands == 0,
  "complete structured inventory unexpectedly fell back to LOOK")

-- Combat in the forage room (Jang, invasion 2026-10-20): retreat, walk to
-- the combat-abort room, and end with a warning status Master Train
-- accepts, never an error that stops the plan.
trade_mind, stems_given, trading_walks = 0, 0, {}
local combat_commands = {}
dr.activity_support.command = function(command)
  combat_commands[#combat_commands + 1] = command
  if command == "open my profit bag" or command == "close my profit bag"
      or command == "open my task pack" then
    return { reason="match", pattern_index=1, match="ok" }
  elseif command == "ask trainer for task" then
    return { reason="match", pattern_index=2, match="already on a task" }
  elseif command == "task" then
    return { reason="match", pattern_index=1,
      match="retrieve 5 nuloe stems", captures={ false, "5" } }
  elseif command == "forage nuloe stem" then
    return { reason="match", pattern_index=2, match="while in combat" }
  elseif command == "retreat" then
    return { reason="match", pattern_index=1, match="You retreat" }
  end
  error("unexpected combat-abort Trading command: " .. command)
end
result = run_activity("trading-train", {})
assert(result.ok and result.status == "combat_abort", tostring(result.error))
assert(trading_walks[1] == 700002 and trading_walks[2] == 700003
    and trading_walks[3] == 700004 and #trading_walks == 3,
  "combat-abort walks=" .. table.concat(trading_walks, ","))
assert(stems_given == 0, "combat abort still turned in stems")

-- A cluttered forage room (Jang 2026-10-31): walk to room 225001 and
-- forage there for the rest of the run; no DUMP JUNK, no janitor wait.
trade_mind, stems_given, trading_walks = 0, 0, {}
local clutter_forages, clutter_sends = 0, {}
dr.activity_support.command = function(command)
  clutter_sends[#clutter_sends + 1] = command
  if command == "open my profit bag" or command == "close my profit bag"
      or command == "open my task pack"
      or command == "put my nuloe stem in my task pack"
      or command == "get my nuloe stem from my task pack" then
    return { reason="match", pattern_index=1, match="ok" }
  elseif command == "ask trainer for task" then
    return { reason="match", pattern_index=2, match="already on a task" }
  elseif command == "task" then
    return { reason="match", pattern_index=1,
      match="retrieve 5 nuloe stems", captures={ false, "5" } }
  elseif command == "forage nuloe stem" then
    clutter_forages = clutter_forages + 1
    if clutter_forages == 1 then
      return { reason="match", pattern_index=3,
        match="The room is too cluttered to find anything here!" }
    end
    return { reason="match", pattern_index=1, match="Roundtime: 4 sec." }
  elseif command == "give my nuloe stem to trainer" then
    stems_given = stems_given + 1
    if stems_given == 5 then
      trade_mind = 32
      return { reason="match", pattern_index=2,
        match="thank you so much for your help" }
    end
    return { reason="match", pattern_index=1, match="more" }
  end
  error("unexpected cluttered-room Trading command: " .. command)
end
result = run_activity("trading-train", {})
assert(result.ok and result.status == "complete" and stems_given == 5,
  tostring(result.error))
assert(trading_walks[1] == 700002 and trading_walks[2] == 700003
    and trading_walks[3] == 225001 and trading_walks[4] == 700002
    and #trading_walks == 4,
  "cluttered-room walks=" .. table.concat(trading_walks, ","))
assert(clutter_forages == 3, "cluttered-room forages=" .. clutter_forages)
assert(#direct_commands == 0, "cluttered room sent " .. tostring(direct_commands[1]))
projected_settings["activities.trading_train"] = nil
dr.activity_support.walk = function() end

-- Healme and Safe Room retain healthy/no-work exits.
dr.character = function() return "Alaint" end
dr.health.perceive_self = function()
  return { wounds={}, bleeders={}, parasites={}, lodged={},
    poisoned=false, diseased=false, score=0 }
end
dr.vital = function() return 100 end
result = run_activity("healme", {})
assert(result.ok and result.status == "complete", tostring(result.error))

-- A synthetic Empath can configure Healme without a compatibility profile.
dr.character = function() return "Nobody" end
projected_settings["activities.healme"] = {
  health_threshold = 60,
  severity_threshold = 0,
  max_wounds_to_tend_while_prep_spells = 1,
  max_wounds_to_heal_between_perceives = 3,
  spells = {
    ["Heal Wounds"] = { name = "Heal Wounds", mana = 10 },
    ["Heal Scars"] = { name = "Heal Scars", mana = 10 },
    ["Vitality Healing"] = { name = "Vitality Healing", mana = 10 },
  },
  cast = {},
}
result = run_activity("healme", {})
assert(result.ok and result.status == "complete", tostring(result.error))
projected_settings["activities.healme"] = nil

dr.character = function() return "Braxa" end
dr.health.check = function()
  return { wounds={}, bleeders={}, parasites={}, lodged={},
    poisoned=false, diseased=false, score=0 }
end
result = run_activity("safe-room", {})
assert(result.ok and result.status == "not_needed")

-- A synthetic Empath routes to Healme from projected guild configuration.
dr.character = function() return "Nobody" end
projected_settings.safe_room = 765432
projected_settings["activities.safe_room_healing"] = {
  guild = "Empath", health_threshold = 7,
  pc_room = 765433, pc_empath = "Healer",
  give_items = {}, take_items = {},
  use_divine_charm = false, force_necromancer = false,
  use_devour = false, withdraw_amount = 4000,
}
local safe_health_checks = 0
dr.health.check = function()
  safe_health_checks = safe_health_checks + 1
  if safe_health_checks >= 3 then
    return { wounds={}, bleeders={}, parasites={}, lodged={},
      poisoned=false, diseased=false, score=0 }
  end
  return { wounds={{ severity=3 }}, bleeders={}, parasites={}, lodged={},
    poisoned=false, diseased=false, score=9 }
end
dr.spells.active = function() return {} end
local safe_walks, nested_healme = {}, 0
dr.activity_support.walk = function(room) safe_walks[#safe_walks + 1] = room end
dr.state = function()
  return { room={ complete=true, players="",
    player_roster={{ display_name="Healer" }}, object_roster={} } }
end
local safe_commands = {}
dr.command = function(command)
  safe_commands[#safe_commands + 1] = command
  return { reason="prompt", lines={} }
end
dr.watch.get = function(name)
  if name == "safe-pc-done" then return { reason="match" } end
  return nil
end
dr.activities.run = function(name, activity_context)
  if name == "healme" then
    nested_healme = nested_healme + 1
    return { ok=true, status="complete" }
  end
  return run_activity(name, activity_context)
end
result = run_activity("safe-room", {})
assert(result.ok and result.status == "pc_empath" and nested_healme == 0,
  tostring(result.error))
assert(safe_walks[1] == 765433 and safe_commands[1] == "whisper Healer heal")

-- The same projected guild selects Empath self-healing without a PC route.
projected_settings["activities.safe_room_healing"].pc_room = 0
projected_settings["activities.safe_room_healing"].pc_empath = ""
safe_health_checks, safe_walks = 0, {}
dr.health.check = function()
  return { wounds={{ severity=3 }}, bleeders={}, parasites={}, lodged={},
    poisoned=false, diseased=false, score=9 }
end
result = run_activity("safe-room", {})
assert(result.ok and nested_healme == 1 and safe_walks[1] == 765432,
  tostring(result.error))

-- A projected Necromancer without an enabled route does not visit the NPC healer.
projected_settings["activities.safe_room_healing"] = {
  guild = "Necromancer", health_threshold = 7,
  pc_room = 0, give_items = {}, take_items = {},
  use_divine_charm = false, force_necromancer = false,
  use_devour = false, withdraw_amount = 4000,
}
dr.money.ensure_copper_on_hand = function()
  error("Necromancer incorrectly entered the NPC-healing route")
end
result = run_activity("safe-room", {})
assert(result.ok and result.status == "no_route", tostring(result.error))
dr.activities.run = run_activity
dr.activity_support.walk = function() end
projected_settings.safe_room = nil
projected_settings["activities.safe_room_healing"] = nil

-- Tendother performs the initial wound scan/bind and owns its short monitor.
local tended = {}
dr.command = function(command)
  assert(command == "look Jang wound")
  return { reason="prompt", lines={ "Jang is bleeding badly from the left arm." } }
end
dr.activity_support.command = function(command)
  tended[#tended + 1] = command
  return { reason="match", pattern_index=1, match="Roundtime" }
end
dr.watch.get = function() return nil end
result = run_activity("tendother", { argv={"Jang"}, duration_seconds=0 })
assert(result.ok and tended[1] == "tend Jang left arm")

-- Medic Check no-patient path still runs the exact full medic-plant drain.
dr.character = function() return "Alaint" end
dr.state = function() return { room={ players="" } } end
dr.spells.active = function() return {} end
dr.prepared_spell = function() return "" end
-- The patient pass runs twice (Brachius 2026-09-21): LOOK on arrival and
-- LOOK again after the plant work, before leaving the plant room.
local medic_looks = 0
dr.command = function(command)
  if command == "look" then medic_looks = medic_looks + 1 end
  return { reason="prompt", lines={} }
end
local plant_context = nil
dr.activities.run = function(name, context)
  if name == "medic-plant" then plant_context = context
    assert(medic_looks == 1, "the plant work ran before the arrival LOOK")
    return { ok=true, status="complete" } end
  return run_activity(name, context)
end
result = run_activity("medic-check", {})
assert(result.ok and not result.transferred and plant_context)
assert(string.find(plant_context.arguments, "keep-regen", 1, true))
assert(medic_looks == 2, "no second patient LOOK after the plant work: " .. medic_looks)
dr.activities.run = run_activity

-- A synthetic Empath can configure Medic Check and its waggle sets directly.
dr.character = function() return "Nobody" end
projected_settings["activities.medic_check"] = {
  guild = "Empath", room = 123456, healing_room = 123457,
  patients = { "Patient One", "Patient Two" },
  healing_waggle_set = "synthetic_healing",
  recovery_waggle_set = "synthetic_recovery",
  plant_waggle_set = "synthetic_plant",
  plant_recast_roisaen = 5,
  plant_max_health_score = 250,
  plant_resume_health_score = 100,
  plant_foc_health_score = 250,
  plant_min_vitality_percent = 70,
  mana_threshold = 40,
  cast = {},
}
projected_settings["magic.buff_configuration"] = {
  guild = "Empath",
  sets = {
    synthetic_healing = {
      { name = "Heal", mana = 10 },
      { name = "Regenerate", mana = 10 },
    },
    synthetic_recovery = {
      { name = "Fountain of Creation", mana = 10 },
    },
    synthetic_plant = {
      { name = "Embrace of the Vela'Tohr", mana = 10 },
    },
  },
}
local medic_walks = {}
dr.activity_support.walk = function(room) medic_walks[#medic_walks + 1] = room end
plant_context = nil
dr.activities.run = function(name, context)
  if name == "medic-plant" then plant_context = context
    return { ok=true, status="complete" } end
  return run_activity(name, context)
end
result = run_activity("medic-check", {})
assert(result.ok and not result.transferred and plant_context)
assert(medic_walks[1] == 123456)
assert(string.find(plant_context.arguments, "room=123456", 1, true))
assert(string.find(plant_context.arguments, "set=synthetic_plant", 1, true))

-- A patient with nothing left to heal walks off before the "done" whisper
-- (Brachius 2026-10-04: the plant had healed him). "Whisper what to who?"
-- is not a failure; the run goes on.
do
  projected_settings["activities.medic_check"].patients = { "Brachius" }
  local saved_state, saved_perceive = dr.state, dr.health.perceive_other
  local saved_support_command, saved_log = dr.activity_support.command, dr.log
  local players = "Also here: Archaic Warrior Brachius."
  dr.state = function() return { room = { players = players } } end
  dr.health.perceive_other = function() return { score = 0 } end
  local whispers, medic_log = 0, {}
  dr.log = function(text) medic_log[#medic_log + 1] = tostring(text) end
  dr.activity_support.command = function(command, patterns)
    assert(command == "whisper Brachius done", "unexpected command: " .. command)
    whispers = whispers + 1
    players = ""  -- he has already left
    local text = "Whisper what to who?"
    for index, pattern in ipairs(patterns or {}) do
      if dr.match(pattern, text) then
        return { reason = "match", pattern_index = index, match = "Whisper what to who" }
      end
    end
    return { reason = "timeout", lines = { text } }
  end
  result = run_activity("medic-check", {})
  dr.log = saved_log
  assert(result.ok and not result.transferred,
         "a patient leaving before the whisper failed the run: " .. tostring(result.error))
  assert(whispers == 1, "whispers sent: " .. whispers)
  local said = false
  for _, line in ipairs(medic_log) do
    if string.find(line, "Brachius left before the whisper", 1, true) then said = true end
  end
  assert(said, table.concat(medic_log, " | "))
  dr.state, dr.health.perceive_other = saved_state, saved_perceive
  dr.activity_support.command = saved_support_command
end

-- The same patient leaving one step earlier (Brachius 2026-10-04): the touch
-- answers "Touch what?" and the take "What do you want to get?". Neither
-- fails the run, and no whisper is sent to someone who is gone.
do
  local saved_state, saved_perceive = dr.state, dr.health.perceive_other
  local saved_support_command, saved_command = dr.activity_support.command, dr.command
  local saved_log, saved_wait_ms = dr.log, dr.wait_ms
  dr.wait_ms = function() end
  dr.state = function()
    return { room = { players = "Also here: Archaic Warrior Brachius." } }
  end
  local sent, medic_log = {}, {}
  local function left_logged()
    for _, line in ipairs(medic_log) do
      if string.find(line, "Brachius left before the work was done", 1, true) then
        return true
      end
    end
    return false
  end

  -- The real touch routine reads "Touch what?" as an absent patient.
  dr.command = function(command, patterns)
    if command == "look" then return { reason = "prompt", lines = {} } end
    assert(command == "touch Brachius", "unexpected command: " .. command)
    sent[#sent + 1] = command
    for index, pattern in ipairs(patterns or {}) do
      if dr.match(pattern, "Touch what?") then
        return { reason = "match", pattern_index = index, match = "Touch what?",
                 lines = { "Touch what?" } }
      end
    end
    return { reason = "timeout", lines = { "Touch what?" } }
  end
  dr.activity_support.command = function(command)
    error("nothing may be sent to a patient who is gone: " .. command)
  end
  dr.log = function(text) medic_log[#medic_log + 1] = tostring(text) end
  result = run_activity("medic-check", {})
  dr.log = saved_log
  assert(result.ok and not result.transferred,
         "'Touch what?' failed the run: " .. tostring(result.error))
  assert(#sent == 2 and left_logged(), table.concat(medic_log, " | "))

  -- The take answering "What do you want to get?".
  sent, medic_log = {}, {}
  dr.health.perceive_other = function() return { score = 1 } end
  dr.command = function(command)
    assert(command == "look", "unexpected command: " .. command)
    return { reason = "prompt", lines = {} }
  end
  dr.activity_support.command = function(command, patterns)
    assert(command == "take Brachius all", "unexpected command: " .. command)
    sent[#sent + 1] = command
    for index, pattern in ipairs(patterns or {}) do
      if dr.match(pattern, "What do you want to get?") then
        return { reason = "match", pattern_index = index,
                 match = "What do you want to get" }
      end
    end
    return { reason = "timeout", lines = { "What do you want to get?" } }
  end
  dr.log = function(text) medic_log[#medic_log + 1] = tostring(text) end
  result = run_activity("medic-check", {})
  dr.log = saved_log
  assert(result.ok and not result.transferred,
         "'What do you want to get?' failed the run: " .. tostring(result.error))
  assert(#sent == 2 and left_logged(), table.concat(medic_log, " | "))

  dr.state, dr.health.perceive_other = saved_state, saved_perceive
  dr.activity_support.command, dr.command = saved_support_command, saved_command
  dr.wait_ms = saved_wait_ms
end
dr.activities.run = run_activity
dr.activity_support.walk = function() end
projected_settings["activities.medic_check"] = nil
projected_settings["magic.buff_configuration"] = nil

-- Tirax Theurgy candidate plan remains available; full behavior has a dedicated probe.
dr.character = function() return "Tirax" end
local theurgy_char_info, theurgy_read = dr.char_info, dr.commands.read
dr.char_info = function() return { observed=true, guild="Cleric", circle=200 } end
-- Known spells come from one ABILITY read of the game (2026-09-27); these
-- are Tirax's real lines (login 2026-09-25 22:56).
local ability_reads = 0
dr.commands.read = function(text, known_start)
  assert(text == "ability", "unexpected theurgy read: " .. tostring(text))
  assert(string.find(known_start, "You recall the spells", 1, true))
  ability_reads = ability_reads + 1
  return { reason="prompt", lines={
    "You recall the spells you have learned from your training.",
    "",
    'In the chapter entitled "Holy Defense", you have notes on the Protection from Evil [pfe], Visage, Shield of Light [sol], Benediction, Starry Waters [staw], and Sanyu Lyba [sl] spells.',
    'In the chapter entitled "Holy Evocations", you have notes on the Bless, Harm Evil [he], Divine Radiance [dr], Malediction, Horn of the Black Unicorn [horn], Fists of Faenella [ff], and Hydra Hex [hyh] spells.',
    'In the chapter entitled "Divine Intervention", you have notes on the Aesrela Everild [ae], Resurrection [rezz], Glythtide\'s Gift [gg], and Fire of Ushnish [fou] spells.',
    'In the chapter entitled "Analogous Patterns", you have notes on the Manifest Force [maf] and Gauge Flow [gaf] spells.',
    "You have temporarily memorized the Tailwind [tw] spell.",
    "You recall proficiency with the magic feats of Sorcerous Patterns, Faster Matrices and Physical Matrices.",
    "You have 24 spell slots available.",
    "You can use SPELL STANCE [HELP] to view or modify your spellcasting preferences.",
  } }
end
dr.activity_support.skill = function(name)
  return { name=name, rank=200, mindstate=0 }
end
result = run_activity("theurgy", { audit_only=true })
assert(result.ok and result.status == "audit" and result.hometown == "Shard", tostring(result.ok) .. "/" .. tostring(result.status) .. "/" .. tostring(result.hometown) .. "/" .. tostring(result.error))
assert(ability_reads == 1, "theurgy must read ABILITY exactly once, read " .. ability_reads)
local known = result.config.known_spells
assert(known["Glythtide's Gift"] == true, "Glythtide's Gift not parsed from the game's list")
assert(known["Bless"] == true and known["Visage"] == true and known["Hydra Hex"] == true
  and known["Sanyu Lyba"] == true and known["Fire of Ushnish"] == true
  and known["Gauge Flow"] == true and known["Tailwind"] == true,
  "spell names not parsed from the chapter lines")
assert(known["Sorcerous Patterns"] == nil, "feats must not count as spells")
-- With the spell known, Truffenyi needs no berries: the commune is listed
-- with nothing to shop for.
assert(string.find(table.concat(result.communes, ","), "commune_truffenyi", 1, true),
  "Truffenyi commune missing: " .. table.concat(result.communes, ","))
dr.char_info, dr.commands.read = theurgy_char_info, theurgy_read

-- Favor altar route keeps primer/water/clean/pray/orb ordering.
local favor_original_state = dr.state
dr.state = function()
  return { room={ number=2014015, npc_roster={
    { display_name="Sister Imadrail the theurgist", noun="theurgist" },
  } } }
end
dr.money.ensure_copper_on_hand = function(amount)
  assert(amount == 750) return true
end
local favor_commands = {}
dr.activity_support.command = function(command)
  favor_commands[#favor_commands + 1] = command
  if string.find(command, "clean pine altar", 1, true) then
    return { reason="match", pattern_index=1, match="perfectly clean" }
  end
  return { reason="match", pattern_index=1, match="ok" }
end
dr.wait_regex = function(pattern)
  assert(string.find(pattern, "contentment", 1, true))
  return { reason="match", match="An overwhelming sense of contentment" }
end
result = run_activity("favor", { argv={"Kerenhappuch"} })
assert(result.ok and result.status == "altar_favor", tostring(result.ok) .. "/" .. tostring(result.status) .. "/" .. tostring(result.error) .. " last=" .. tostring(favor_commands[#favor_commands]))
assert(favor_commands[#favor_commands] == "get orb from pine altar", table.concat(favor_commands, "|"))
-- Primer purchases keep favor.lic's catalog-number order (the dedicated
-- favor-om probe is the spec; this section once asserted the reverse and
-- never ran until the send door made this probe run to its end, 2026-09-19).
local number_ordered = false
for _, command in ipairs(favor_commands) do
  if command == "order 303 from theurgist" then number_ordered = true end
  assert(command ~= "order parchment shrew primer from theurgist", command)
end
assert(number_ordered, table.concat(favor_commands, "|"))

-- A current-shop full-name rejection is terminal immediately and includes
-- the actual catalog response instead of waiting for a generic timeout.
local original_inventory_contains = dr.inventory_contains
local original_inside = dr.equipment.drci_inside
dr.inventory_contains = function(name)
  return name ~= "shrew primer"
end
dr.equipment.drci_inside = function() return true end
dr.activity_support.command = function(command)
  if command == "order 303 from theurgist" then
    return { reason="match", pattern_index=3,
      match="Decide what you want and then order it by its full name." }
  end
  return { reason="match", pattern_index=1, match="ok" }
end
result = run_activity("favor", { argv={"Kerenhappuch"} })
assert(not result.ok and result.status == "failed")
assert(string.find(result.error, "order it by its full name", 1, true))
dr.inventory_contains = original_inventory_contains
dr.equipment.drci_inside = original_inside
dr.state = favor_original_state

-- The OM dependency chain is specified by fixtures/favor-om-behavior-probe.lua.
-- The copy that lived here contradicted it (two orb gets, no drci_exists) and
-- never ran: until the send door (2026-09-19) an old fput reached the engine
-- early in this file and yielded, so everything after it was never executed.

-- Memory orbs (Brachius 2026-10-04): an orb that cannot be used is studied,
-- put back, and named by skill in ONE warning the Account Board keeps.
-- Three orbs: one pops, two answer "nothing seems to happen".
do
  projected_settings["activities.memory_orbs"] = {
    item = "memory orb", source_container = "backpack",
    processed_container = "case",
  }
  local orb_log = {}
  local orb_original_log = dr.log
  dr.log = function(text) orb_log[#orb_log + 1] = tostring(text) end
  local source_count, processed_count, held = 3, 0, false
  local invoke_answers = { "nothing", "pop", "nothing" }
  local study_answers = {
    "You believe you could INVOKE the memory orb for a little enlightenment on Thievery.",
    "You believe you could INVOKE the memory orb for a little enlightenment on Athletics.",
  }
  local invoked, studied = 0, 0
  dr.hands = function()
    if held then
      return { right = { empty=false, id="1", noun="orb", text="memory orb" },
               left = empty }
    end
    return { right=empty, left=empty }
  end
  dr.activity_support.command = function(command)
    if command == "get my memory orb from my backpack" then
      if source_count == 0 then
        return { reason="match", pattern_index=2, match="I could not find" }
      end
      source_count = source_count - 1; held = true
      return { reason="match", pattern_index=1, match="You get" }
    elseif command == "invoke my orb" then
      invoked = invoked + 1
      if invoke_answers[invoked] == "pop" then
        held = false
        return { reason="match", pattern_index=1, match="pops like a soap bubble" }
      end
      return { reason="match", pattern_index=2, match="nothing seems to happen" }
    elseif command == "study my orb" then
      studied = studied + 1
      return { reason="match", pattern_index=1, match=study_answers[studied] }
    elseif command == "put my orb in my case" then
      processed_count = processed_count + 1; held = false
      return { reason="match", pattern_index=1, match="You put" }
    elseif command == "get my memory orb from my case" then
      if processed_count == 0 then
        return { reason="match", pattern_index=2, match="I could not find" }
      end
      processed_count = processed_count - 1; held = true
      return { reason="match", pattern_index=1, match="You get" }
    elseif command == "put my memory orb in my backpack" then
      source_count = source_count + 1; held = false
      return { reason="match", pattern_index=1, match="You put" }
    end
    error("unexpected orb command: " .. command)
  end
  local orb_result = run_activity("memory-orbs", {})
  assert(orb_result.ok and orb_result.handled == 3 and orb_result.consumed == 1,
    tostring(orb_result.error))
  assert(source_count == 2 and processed_count == 0)
  local warnings = {}
  for _, line in ipairs(orb_log) do
    if string.find(line, "***WARNING***", 1, true) then
      warnings[#warnings + 1] = line
    end
  end
  assert(#warnings == 1, table.concat(orb_log, " | "))
  assert(warnings[1] == "***WARNING*** [orbs] 2 memory orbs could not be used"
    .. " and were put back in the backpack: Thievery, Athletics.", warnings[1])

  -- Trash bin (Brachius 2026-10-05): with the Character page's trash bin room
  -- and name set, the unused orbs are walked to the bin and thrown away,
  -- and nothing goes back in the backpack.
  projected_settings["character.trash_bin_room"] = 2026011
  projected_settings["character.trash_bin_name"] = "bucket"
  source_count, processed_count, held = 3, 0, false
  invoked, studied = 0, 0
  orb_log = {}
  local orb_walks, orb_sent, binned = {}, {}, 0
  local orb_original_walk = dr.activity_support.walk
  dr.activity_support.walk = function(room) orb_walks[#orb_walks + 1] = room end
  local without_bin = dr.activity_support.command
  dr.activity_support.command = function(command, patterns)
    orb_sent[#orb_sent + 1] = command
    if command == "put my orb in bucket" then
      assert(#orb_walks == 1, "an orb went in the bin before the walk there")
      binned = binned + 1; held = false
      return { reason="match", pattern_index=1, match="You drop" }
    end
    assert(command ~= "put my memory orb in my backpack",
           "an unused orb went back in the backpack with a trash bin set")
    return without_bin(command, patterns)
  end
  orb_result = run_activity("memory-orbs", {})
  assert(orb_result.ok and orb_result.handled == 3 and orb_result.consumed == 1
         and orb_result.trashed == 2, tostring(orb_result.error))
  assert(#orb_walks == 1 and orb_walks[1] == 2026011, "walks: " .. #orb_walks)
  assert(binned == 2 and source_count == 0 and processed_count == 0 and not held)
  warnings = {}
  for _, line in ipairs(orb_log) do
    if string.find(line, "***WARNING***", 1, true) then
      warnings[#warnings + 1] = line
    end
  end
  -- Thrown away is no warning (Brachius 2026-10-05): one plain line.
  assert(#warnings == 0, table.concat(warnings, " | "))
  local said_thrown = false
  for _, line in ipairs(orb_log) do
    if line == "[orbs] Threw away 2 unused memory orbs in the bucket: Thievery, Athletics." then
      said_thrown = true
    end
  end
  assert(said_thrown, table.concat(orb_log, " | "))

  -- The bin refuses: a loud stop, and the orbs are back in the backpack.
  source_count, processed_count, held = 3, 0, false
  invoked, studied = 0, 0
  orb_walks = {}
  dr.activity_support.command = function(command, patterns)
    if command == "put my orb in bucket" then
      return { reason="match", pattern_index=2, match="What were you referring to" }
    elseif command == "put my orb in my backpack" then
      source_count = source_count + 1; held = false
      return { reason="match", pattern_index=1, match="You put" }
    end
    return without_bin(command, patterns)
  end
  orb_result = run_activity("memory-orbs", {})
  assert(not orb_result.ok and string.find(tostring(orb_result.error),
    "Could not put memory orb in the bucket in room 2026011", 1, true),
    tostring(orb_result.error))
  assert(source_count == 2 and processed_count == 0 and not held,
    "orbs after a refused bin: " .. source_count .. "/" .. processed_count)

  -- A room without a name (or a name without a room) is said at once.
  projected_settings["character.trash_bin_name"] = nil
  source_count, processed_count, held = 3, 0, false
  dr.activity_support.command = function(command)
    error("an orb moved with half a trash bin setup: " .. command)
  end
  local half_ok, half_why = pcall(run_activity, "memory-orbs", {})
  local half_text = tostring(half_ok and (half_why and half_why.error) or half_why)
  assert(string.find(half_text, "Trash bin room and Trash bin name must both be set", 1, true),
         half_text)
  projected_settings["character.trash_bin_room"] = nil
  dr.activity_support.walk = orb_original_walk
  dr.log = orb_original_log
  dr.hands = function() return { right=empty, left=empty } end
  projected_settings["activities.memory_orbs"] = nil
end

dr.activities.run = run_activity
dr.log("remaining-activities-behavior-probe: ok")
