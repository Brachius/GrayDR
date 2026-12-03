local support = dr.activity_support
local context = ... or {}

local data_path = dr.paths.scripts .. "/activities/athletics-data.lua"
local data_chunk, data_error = loadfile(data_path, "t")
if not data_chunk then error("unable to load Athletics data: "
                             .. tostring(data_error), 0) end
local data = data_chunk()

local function prefixed_arg(prefix)
  prefix = string.lower(prefix)
  for _, value in ipairs(support.argv(context)) do
    value = string.lower(tostring(value))
    if string.sub(value, 1, #prefix) == prefix then return true end
  end
  return false
end

local args = {
  wyvern = prefixed_arg("wy"),
  undergondola = prefixed_arg("un"),
  xalas = prefixed_arg("xala"),
  stationary = prefixed_arg("stat"),
  cliffs = prefixed_arg("cliff"),
  maximum = prefixed_arg("max"),
  skip_magic = support.has_arg(context, "skip_magic"),
}

local configured_route = string.lower(tostring(support.setting(
  "activities.athletics_route", "auto")))
local climbing_target = tostring(support.setting(
  "activities.athletics_climbing_target", ""))
if climbing_target == "" and configured_route ~= "auto" then
  climbing_target = configured_route
end
local swimming_target = tostring(support.setting(
  "activities.athletics_swimming_target", ""))
local have_climbing_rope = support.setting(
  "activities.athletics_have_climbing_rope", false)
local rope_adjective = tostring(support.setting(
  "activities.athletics_climbing_rope_adjective", "climbing"))
local outdoors_rooms = support.split(support.setting(
  "activities.athletics_outdoorsmanship_rooms", ""))
local held_items = support.split(support.setting(
  "activities.athletics_held_items", ""))
local avoid_justice = support.setting(
  "activities.athletics_avoid_justice", false)
local athletics_town = tostring(support.setting(
  "activities.athletics_town", ""))
if athletics_town == "" then
  athletics_town = tostring(support.setting("character.home_town", ""))
end

local playing_for_climbing = false
-- True only after the game said "You begin to practice" in this run
-- (climb practice / rope practice). Route climbers (wyvern, cliffs, ...)
-- never practice, so the end-of-run and stop-handler "stop climb" are
-- sent only when this is set (Brachius 2026-09-27: 1,843 sends, never once
-- "You stop practicing").
local practicing_climb = false
local passes = 0
local goal = 0

local function rank(name)
  return support.skill(name).rank
end

-- GrayDR does not yet expose Lich's active-skill modifier table.  Until the
-- pending client surface exists, an unmodified rank is the only honest value.
local function modified_athletics_rank()
  return rank("Athletics")
end

local function done()
  return support.mindstate("Athletics") >= goal
end

local function get_training_items()
  for _, item in ipairs(held_items) do
    -- Lich deliberately treats both success and "What were you referring
    -- to?" as nonfatal and continues the activity.
    support.command("get my " .. item, {
      "(?i)You get|already holding", "(?i)What were|could not find"
    })
  end
end

local function stow_training_items()
  for _, item in ipairs(held_items) do
    support.command("stow my " .. item, {
      "(?i)You put|You stow|You tuck|You sling",
      "(?i)Stow what|What were"
    })
  end
end

local function athletics_checkpoint(context_name, items_are_stowed)
  if not dr.handoff.pending() then return false end
  if not items_are_stowed then stow_training_items() end
  dr.handoff.checkpoint(context_name)
  if not items_are_stowed then get_training_items() end
  return true
end

dr.activities.set_stop_handler(function()
  if playing_for_climbing then dr.send("stop play") end
  if practicing_climb then dr.send("stop climb") end
  if dr.status("IconHIDDEN") == "y" then dr.send("unhide") end
  for _, name in ipairs({ "athletics-rope-finished", "athletics-rope-hard",
                          "athletics-rope-easy", "athletics-rope-dead",
                          "athletics-rope-live" }) do
    pcall(dr.watch.remove, name)
  end
end)

local function move(command)
  dr.wait_roundtime()
  -- A "...wait N" rebuff is re-sent by the engine's send layer, which
  -- holds this wait open until the re-send's room arrives.
  local result = dr.command(command, {}, {
    scope = "line", timeout_ms = 20000, complete_on_prompt = false,
    complete_on_room = true,
  })
  if result.reason == "room" then return true end
  error("Athletics movement failed for '" .. command .. "': "
        .. tostring(result.reason), 0)
end

-- One waypoint of a route pass. A pass is walked in FULL; "done training?"
-- is asked only between passes, exactly like athletics.lic (climb_wyvern:
-- eight walk_to calls, then `break if done_training?`). The old per-
-- waypoint check quit the run at whichever waypoint mindlock landed on —
-- live 2026-09-02 that was the Wyvern Mountain Ascent cliff, and the next
-- step's before-actions (a 12 s Tenacity meditation) ran there among bone
-- wyverns: stunned, bleeding, afk emergency exit. Never stop mid-pass.
-- The graceful checkpoint between waypoints stays, so .gka still lands.
local function walk(room)
  support.walk(room, "the Athletics route")
  athletics_checkpoint("after completing an Athletics travel run", false)
  return true
end

local function retreat()
  if #dr.creatures() == 0 then return true end
  for _ = 1, 20 do
    local result = support.command("retreat", {
      "(?i)You retreat|already as far away|You try to back away|You sneak back",
      "(?i)You are unable to retreat|You must stand|You should stand"
    })
    if result.reason ~= "match" or result.pattern_index == 1 then return true end
    support.fix_standing()
  end
  return false
end

local function start_climbing_performance(skip_clean)
  local instrument = tostring(support.setting(
    "activities.performance_instrument", "zills"))
  if instrument == "" or not dr.inventory_contains(instrument) then return false end
  local settings = {
    instrument = instrument,
    worn = true,
    cloth = tostring(support.setting(
      "activities.performance_cleaning_cloth", "chamois cloth")),
    safe_room = tonumber(support.setting("safe_room", 0)) or 0,
  }
  local ok = dr.performance.play_song(settings, {
    skip_clean = skip_clean == true,
  })
  playing_for_climbing = ok == true
  return ok
end

local function hide_once()
  if dr.status("IconHIDDEN") == "y" then return true end
  local result = support.command("hide", {
    "(?i)Roundtime",
    "(?i)too busy performing",
    "(?i)can't see any place to hide|find no place to hide",
    "(?i)haven't had enough time"
  })
  if result.reason ~= "match" then return false end
  if result.pattern_index == 2 then
    dr.performance.stop()
    playing_for_climbing = false
    return hide_once()
  elseif result.pattern_index == 4 then
    dr.wait_ms(1000)
    return hide_once()
  end
  dr.wait_ms(1000)
  dr.wait_roundtime()
  return dr.status("IconHIDDEN") == "y" or result.pattern_index == 1
end

local function climb_practice(definition)
  if not definition or not definition.target then return end
  support.walk(definition.room, "the Athletics climb-practice target")
  while not done() do
    retreat()
    if definition.hide then
      local hidden = false
      for _ = 1, 5 do
        if hide_once() then hidden = true break end
      end
      if not hidden then return end
    else
      if not playing_for_climbing then start_climbing_performance(false) end
    end

    local begun = support.command("climb practice " .. definition.target, {
      "(?i)You begin to practice"
    })
    if begun.reason ~= "match" then error("could not begin climb practice", 0) end
    practicing_climb = true

    while true do
      if done() then break end
      local event = dr.wait_regex({
        "(?i)You finish practicing your climbing",
        "(?i)You are engaged in combat",
        "(?i)You finish .*perform"
      }, { scope = "line", timeout_ms = 1000,
           complete_on_prompt = false })
      if event.reason == "match" and event.pattern_index == 1 then break end
      if event.reason == "match" and event.pattern_index == 2 then return end
      if event.reason == "match" and event.pattern_index == 3
          and not definition.hide then
        start_climbing_performance(false)
      elseif event.reason ~= "match" and event.reason ~= "timeout" then
        error("climb-practice wait ended: " .. tostring(event.reason), 0)
      end
    end
    support.command("stop climb", {
      "(?i)You stop practicing your climbing skills",
      "(?i)weren't practicing your climbing skills"
    })
    practicing_climb = false
    athletics_checkpoint("after completing a climb-practice run", false)
  end
  if definition.hide then
    support.command("unhide", {
      "(?i)You come out of hiding|You slip out of hiding|But you are not"
    })
  end
end

local function swim_loop(rooms)
  if not rooms then return end
  -- Full pass, then the done check (athletics.lic swim_loop:
  -- `rooms.each { walk_to } until done_training?`).
  while not done() do
    for _, room in ipairs(rooms) do
      support.walk(room, "the Athletics swimming route")
    end
    athletics_checkpoint("after completing an Athletics swimming run", false)
  end
end

local function city_npc_count()
  -- dr.creatures is the closest current Lua projection.  The pending client
  -- file records that exact DRRoom.npcs parity needs the full room NPC roster.
  return #dr.creatures()
end

local function climb_city(room, targets)
  for _, target in ipairs(targets) do
    support.walk(room, "the city Athletics route")
    if city_npc_count() >= 3 then return true end
    support.command("climb " .. target, { ".+" })
    dr.wait_ms(1000)
    dr.wait_roundtime()
    if done() then return false end
  end
  return true
end

local function city_loop(entries)
  while not done() do
    for _, entry in ipairs(entries) do
      if not (avoid_justice and entry.justice) then
        if not climb_city(entry.room, entry.targets) then return end
      end
    end
    athletics_checkpoint("after completing a city Athletics run", false)
  end
end

local function dispose_rock()
  local held = dr.items.held("rock", 0)
  if not held then return end
  local worn_trashcan = tostring(support.setting(
    "character.trash_container", ""))
  if worn_trashcan == "" then
    worn_trashcan = tostring(support.setting(
      "activities.outdoorsmanship_worn_trashcan", ""))
  end
  local worn_verb = tostring(support.setting(
    "character.trash_container_verb", ""))
  if worn_verb == "" then
    worn_verb = tostring(support.setting(
      "activities.outdoorsmanship_worn_trashcan_verb", ""))
  end
  if worn_trashcan ~= "" then
    support.command("put #" .. held.id .. " in my " .. worn_trashcan, {
      "(?i)You put|You drop|You feed", "(?i)can't|cannot|What were"
    })
    if worn_verb ~= "" then
      for _ = 1, 2 do support.command(worn_verb .. " my " .. worn_trashcan,
        { "(?i).+" }) end
    end
  else
    support.command("drop #" .. held.id, {
      "(?i)You drop|You discard", "(?i)can't|cannot"
    })
  end
end

local function outdoorsmanship(number)
  local outdoor_rank = rank("Outdoorsmanship")
  local start = support.mindstate("Outdoorsmanship")
  local target = math.min(start + number, 34)
  if start >= target then return end

  if not args.skip_magic then
    dr.buffs.run_for("outdoorsmanship")
  end
  local forage_item = outdoor_rank < 20 and "rock" or "rock"
  local method = outdoor_rank < 20 and "forage" or "collect"

  for _ = 1, number do
    if support.mindstate("Outdoorsmanship") >= target then break end
    retreat()
    if method == "forage" then
      support.command("forage " .. forage_item, {
        "(?i)Roundtime",
        "(?i)room is too cluttered|foraging efforts would be futile|hand free"
      })
      dr.wait_roundtime()
      dispose_rock()
    else
      support.command("collect " .. forage_item .. " practice", {
        "(?i)Roundtime",
        "(?i)room is too cluttered|cannot collect|can't collect|no rocks"
      })
      dr.wait_roundtime()
    end
  end

  -- Current profiles have no crafting_training_spells.  Release cleanup is
  -- only observable when that future configuration is nonempty.
end

local function outdoorsmanship_wait(number)
  local started = os.time()
  if #outdoors_rooms > 0 then
    local room = tonumber(outdoors_rooms[math.random(#outdoors_rooms)])
    if room then support.walk(room, "an Athletics Outdoorsmanship room") end
  end
  stow_training_items()
  outdoorsmanship(number)
  local remaining = number * 15 - (os.time() - started)
  while remaining > 0 do
    athletics_checkpoint("during the Athletics cooldown", true)
    dr.wait_ms(math.min(remaining, 1) * 1000)
    remaining = number * 15 - (os.time() - started)
  end
  get_training_items()
end

local function climb_branch()
  if modified_athletics_rank() < 540 then
    climb_practice(data.practice.undergondola_branch)
    return
  end
  if modified_athletics_rank() > 850 then
    dr.log("[athletics] Warning: undergondola is not the best option above 850 Athletics; consider wyvern.")
  end
  support.walk(2280054, "the undergondola route")
  support.walk(2280078, "the undergondola route")
  while not done() do
    for _, room in ipairs({ 2029006, 2280054, 2280085, 2280078 }) do
      if not walk(room) then return end
    end
    if not done() then outdoorsmanship_wait(4) end
    passes = passes + 1
  end
end

local function climb_cliffs()
  while not done() do
    for _, room in ipairs({ 2280025, 2280084, 2280054, 2030001 }) do
      if not walk(room) then return end
    end
    if not done() then outdoorsmanship_wait(4) end
    passes = passes + 1
  end
end

local function climb_wyvern()
  support.walk(2280070, "the wyvern route")
  while not done() do
    local rooms = {}
    if modified_athletics_rank() > 540 then rooms[#rooms + 1] = 2029006 end
    for _, room in ipairs({ 2280054, 2280085, 2280070, 2114263,
                            2114257, 2114201, 2107105 }) do
      rooms[#rooms + 1] = room
    end
    for _, room in ipairs(rooms) do if not walk(room) then return end end
    if not done() then outdoorsmanship_wait(3) end
    passes = passes + 1
  end
end

local function climb_xalas()
  support.walk(224006, "the Xalas route")
  while not done() do
    if not walk(176910) then return end
    if not walk(224006) then return end
    if not done() then outdoorsmanship_wait(4) end
    passes = passes + 1
  end
end

local function check_rope()
  dr.watch.reset("athletics-rope-dead")
  dr.watch.reset("athletics-rope-live")
  support.command("study " .. rope_adjective .. " rope", {
    "(?i)You're certain you can"
  })
  dr.wait_ms(1000)
  local dead = dr.watch.get("athletics-rope-dead")
  local live = dr.watch.get("athletics-rope-live")
  if dead and dead.reason == "match" and (not live or live.reason ~= "match") then
    dr.log("[athletics] Your rope is dead tired!")
    return false
  end
  return true
end

local function train_with_rope(stationary)
  if not dr.inventory_contains(rope_adjective .. " rope") then return end
  local instrument = tostring(support.setting(
    "activities.performance_instrument", "zills"))
  if instrument == "" or not dr.inventory_contains(instrument) then return end

  dr.watch.add("athletics-rope-finished", {
    "You finish practicing your climbing",
    "The rope's will quickly fades away",
    "Your focus diverts away from the rope",
  })
  dr.watch.add("athletics-rope-hard", "This climb is too difficult")
  dr.watch.add("athletics-rope-easy",
               "This climb is no challenge at all, so you stop practicing")
  dr.watch.add("athletics-rope-dead",
               "^You believe you can use it for \\d+ minutes per day\\.")
  dr.watch.add("athletics-rope-live",
               "^You believe you haven't yet used it today")

  support.empty_hands()
  local performance_settings = {
    instrument = instrument, worn = true,
    cloth = tostring(support.setting(
      "activities.performance_cleaning_cloth", "chamois cloth")),
    safe_room = tonumber(support.setting("safe_room", 0)) or 0,
  }
  -- Clean the zills now, while both hands are free: the cloth needs one
  -- and the rope takes it next. The song restarts inside the loop keep
  -- skip_clean only because the rope is in hand then (Brachius 2026-09-20).
  if not dr.performance.clean(performance_settings, false) then
    dr.log("[athletics] the zills could not be cleaned before the rope; playing them as they are")
  end
  if not stationary then
    support.walk(tonumber(support.setting("safe_room", 0)),
                 "the safe room for rope Athletics")
  end
  local rope = support.command("get " .. rope_adjective .. " rope", {
    "(?i)already holding|You get|What were you",
    "(?i)But that is already"
  })
  if rope.reason == "match" and rope.pattern_index == 2 then
    support.command("remove my " .. rope_adjective .. " rope", {
      "(?i)You remove"
    })
  end

  local initial_song = dr.performance.pick_climbing_song(rank("Athletics"))
  local rope_live = check_rope()
  while not done() and rope_live do
    support.fix_standing()
    dr.watch.reset("athletics-rope-finished")
    dr.performance.stop()
    if not dr.performance.play_song(performance_settings, {
      climbing = true, skip_clean = true,
      initial_climbing_song = initial_song,
    }) then break end
    playing_for_climbing = true

    local result = support.command("climb practice " .. rope_adjective
                                   .. " rope", {
      "(?i)You begin to practice",
      "(?i)you mime a convincing climb while pulling the rope hand over hand",
      "(?i)Directing your attention toward your rope|You should stop practicing",
      "(?i)Allows you to climb various things like a tree",
      "(?i)But you aren't holding"
    })
    if result.reason ~= "match" then break end
    if result.pattern_index == 1 or result.pattern_index == 3 then
      practicing_climb = true
    end
    if result.pattern_index == 2 then
      rope_live = check_rope()
      if rope_live then
        rope_live = dr.performance.play_song(performance_settings, {
          climbing = true, skip_clean = true,
          initial_climbing_song = initial_song,
        })
      end
    elseif result.pattern_index == 3 then
      while true do
        dr.wait_ms(1000)
        local finished = dr.watch.get("athletics-rope-finished")
        if finished and finished.reason == "match" then break end
        local hard = dr.watch.get("athletics-rope-hard")
        local easy = dr.watch.get("athletics-rope-easy")
        local dead = dr.watch.get("athletics-rope-dead")
        if hard and hard.reason == "match" then
          dr.watch.reset("athletics-rope-hard")
          dr.performance.stop()
          dr.performance.offset_climbing_song(performance_settings, -1)
          break
        elseif easy and easy.reason == "match" then
          dr.watch.reset("athletics-rope-easy")
          dr.performance.stop()
          dr.performance.offset_climbing_song(performance_settings, 1)
          break
        elseif dead and dead.reason == "match" then
          rope_live = check_rope()
          if rope_live then
            rope_live = dr.performance.play_song(performance_settings, {
              climbing = true, skip_clean = true,
              initial_climbing_song = initial_song,
            })
          end
          if not rope_live then break end
        end
      end
    elseif result.pattern_index == 4 then
      dr.log("[athletics] Waiting for rope to become climbable again")
      dr.wait_ms(20000)
    elseif result.pattern_index == 5 then
      support.command("get " .. rope_adjective .. " rope", {
        "(?i)already holding|You get|What were you"
      })
    end
  end

  support.command("stop climb", {
    "(?i)You stop practicing your climbing skills",
    "(?i)weren't practicing your climbing skills"
  })
  practicing_climb = false
  dr.performance.stop()
  playing_for_climbing = false
  support.fix_standing()
  support.empty_hands()
  for _, name in ipairs({ "athletics-rope-finished", "athletics-rope-hard",
                          "athletics-rope-easy", "athletics-rope-dead",
                          "athletics-rope-live" }) do dr.watch.remove(name) end
end

local function crossing_athletics()
  local modrank = modified_athletics_rank()
  if modrank <= 50 then
    swim_loop(data.swimming.arthe_dale)
  elseif modrank < 290 then
    dr.wait_roundtime()
    if not playing_for_climbing then start_climbing_performance(false) end
    city_loop(data.city.crossing)
  elseif modrank < 450 then
    climb_practice(data.practice.segoltha_bank)
  else
    if modrank > 650 then
      dr.log("[athletics] Xalas will train faster above 650 Athletics; it is potentially dangerous.")
    end
    climb_practice(data.practice.arthelun_rocks)
    if modrank > 650 then
      dr.log("[athletics] Xalas will train faster above 650 Athletics; it is potentially dangerous.")
    end
  end
end

local function riverhaven_athletics()
  while not done() do
    if modified_athletics_rank() > 300 then
      crossing_athletics()
      return
    end
    support.walk(1580008, "Riverhaven Athletics")
    move("climb stair"); move("climb stair")
    for _, room in ipairs({ 1420002, 1017004, 1018035, 1019100,
                            1019113, 1010024 }) do
      support.walk(room, "Riverhaven Athletics")
    end
    move("climb ladder"); move("climb ladder")
    if modified_athletics_rank() >= 10 then
      support.walk(1233025, "Riverhaven Athletics")
      support.walk(1222011, "Riverhaven Athletics")
      move("climb tree"); move("climb trunk")
      support.walk(1215043, "Riverhaven Athletics")
    end
    for _, room in ipairs({ 1215101, 1215030, 1302090, 1245007 }) do
      support.walk(room, "Riverhaven Athletics")
    end
    move("climb bank"); move("climb bank")
    if done() then return end
    support.walk(1012054, "Riverhaven Athletics")
    support.walk(1012051, "Riverhaven Athletics")
    if done() then return end
    if modified_athletics_rank() >= 140 then
      support.walk(1270015, "Riverhaven Athletics")
      support.walk(1400099, "Riverhaven Athletics")
    end
    athletics_checkpoint("after completing a Riverhaven Athletics run", false)
  end
end

local function shard_athletics()
  while not done() do
    local modrank = modified_athletics_rank()
    if modrank < 240 then
      -- The walls, ladders and embrasures: zills up first, like Crossing's
      -- city loop (Brachius 2026-09-20).
      dr.wait_roundtime()
      if not playing_for_climbing then start_climbing_performance(false) end
      city_loop(data.city.shard)
    elseif modrank < 540 then climb_cliffs()
    elseif modrank < 850 then climb_branch()
    else climb_wyvern() end
  end
end

local function hib_athletics()
  support.walk(4204033, "Liirewsag Athletics")
  move("nw")
  while not done() do
    move("climb bank")
    for _ = 1, 3 do move("south"); dr.wait_roundtime() end
    support.walk(4204033, "Liirewsag Athletics")
    move("nw")
    athletics_checkpoint("after completing a Liirewsag Athletics run", false)
  end
  move("climb bank")
  dr.wait_roundtime()
end

local function ratha_athletics()
  while not done() do
    if rank("Athletics") <= 185 then
      climb_practice(data.practice.ratha_rock_gorge)
    elseif rank("Stealth") >= 130 then
      climb_practice(data.practice.ratha_deep_crack)
    else
      dr.log("[athletics] You need at least 130 Stealth for current Ratha climbing.")
      return
    end
  end
end

local function selected_behavior()
  if args.wyvern or climbing_target == "wyvern" then return climb_wyvern end
  if args.undergondola or climbing_target == "undergondola" then return climb_branch end
  if args.xalas or climbing_target == "xalas" then return climb_xalas end
  if args.cliffs or climbing_target == "cliffs" then return climb_cliffs end
  if have_climbing_rope then return function() train_with_rope(args.stationary) end end
  if swimming_target ~= "" and data.swimming[swimming_target] then
    return function() swim_loop(data.swimming[swimming_target]) end
  end
  if climbing_target ~= "" and data.practice[climbing_target] then
    return function() climb_practice(data.practice[climbing_target]) end
  end
  if athletics_town == "Crossing" then return crossing_athletics end
  if athletics_town == "Riverhaven" then return riverhaven_athletics end
  if athletics_town == "Shard" then return shard_athletics end
  if athletics_town == "Hibarnhvidar" then return hib_athletics end
  if athletics_town == "Ratha" then return ratha_athletics end
  return function() end
end

local function train_cycle()
  get_training_items()
  local start = support.mindstate("Athletics")
  goal = args.maximum and 32 or math.min(start + 15, 29)
  if not args.skip_magic then
    dr.buffs.run_for("athletics")
  end
  selected_behavior()()
  stow_training_items()
end

train_cycle()

local sacrificed = false
if context.sacrifice == true then
  local outcome = dr.tarantula.run_workflow("athletics", {
    noun = support.setting("activities.tarantula_noun", "harvester spider")
  })
  if outcome.ok then
    sacrificed = true
    train_cycle()
  else
    dr.log("[athletics] Tarantula skipped: " .. tostring(outcome.status)
           .. " " .. tostring(outcome.error or ""))
  end
end

if playing_for_climbing then dr.activity_support.command("stop play") end
if practicing_climb then dr.activity_support.command("stop climb") end

return { ok = true, status = "complete", goal = goal, passes = passes,
         sacrificed = sacrificed,
         mindstate = support.mindstate("Athletics") }
