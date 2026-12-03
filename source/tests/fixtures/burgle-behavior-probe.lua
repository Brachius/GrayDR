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
local values = {
  ["activities.burgle_room"] = { 2102001 },
  ["activities.burgle_entry"] = "lockpick",
  ["activities.pick_lockpick_container"] = "lockpick wristcuff",
  ["activities.burgle_use_lockpick_ring"] = true,
  ["activities.burgle_rope_adjective"] = "heavy",
  ["activities.burgle_loot_container"] = "backpack",
  ["activities.burgle_loot_action"] = "keep",
  ["activities.burgle_max_searches"] = 2,
  ["activities.burgle_max_priority_mindstate"] = 26,
  ["activities.burgle_safe_mode"] = true,
  ["activities.burgle_retry"] = false,
  ["activities.burgle_stealth_inside"] = true,
  ["activities.burgle_room_blacklist"] = "Kitchen",
  ["activities.burgle_item_whitelist"] = "memory orb",
  ["activities.burgle_prioritize_rooms"] = "",
  ["activities.burgle_room_priority_type"] = "any",
}

dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end
dr.inventory_contains = function(reference)
  return reference == "lockpick wristcuff"
end
dr.equipment.drci_exists = function(reference)
  return reference == "lockpick wristcuff"
end
dr.skills.get = function(name)
  return { name = name, rank = 1000, mindstate = 10 }
end

local graph = {
  Kitchen = { southeast = "Bedroom" },
  Bedroom = { northwest = "Kitchen", southeast = "Library" },
  Library = { northwest = "Bedroom" },
}
local current = "Outside"
local hidden = false
local search_bed_times_out = false
local warning = false
-- Containers are never opened to recover (Brachius 2026-09-20): the backpack
-- is open, and any "open my backpack" is counted as a defect.
local container_open = true
local open_count = 0
local right_hand = { empty = true, id = "", noun = "", text = "" }
local left_hand = { empty = true, id = "", noun = "", text = "" }
local commands = {}
local watch_names = {}

dr.state = function()
  local exits = {}
  for direction in pairs(graph[current] or {}) do exits[#exits + 1] = direction end
  table.sort(exits)
  return {
    room = {
      title = current == "Outside" and "Steelclaw Clan, Bailey"
        or "Someone Else's Home, " .. current,
      number = current == "Outside" and "2102001" or "2175000",
      description = current,
      exit_directions = exits,
    },
  }
end
dr.status = function(name)
  if name == "IconHIDDEN" then return hidden and "y" or "n" end
  if name == "IconINVISIBLE" then return "n" end
  if name == "IconSTANDING" then return "y" end
  return "n"
end
dr.hands = function()
  return {
    right = right_hand,
    left = left_hand,
  }
end
dr.wait_roundtime = function() end
dr.wait_ms = function() end
dr.send = function(command) commands[#commands + 1] = command; return 1 end
dr.watch.add = function(name) watch_names[#watch_names + 1] = name end
dr.watch.remove = function() end
dr.watch.get = function(name)
  if name == "burgle-footsteps" and warning then return { reason = "match" } end
  return { reason = "pending" }
end
dr.scripts.list = function() return {} end
local release_invisibility_calls = 0
dr.spells.release_invisibility = function()
  release_invisibility_calls = release_invisibility_calls + 1
end

local real_empty_hands = dr.activity_support.empty_hands
dr.activity_support.empty_hands = function() return true end
dr.activity_support.walk = function() current = "Outside" end
local real_support_command = dr.activity_support.command
dr.activity_support.command = function(command)
  commands[#commands + 1] = command
  if command == "burgle recall" then
    return { reason = "match", pattern_index = 1,
             match = "The heat has died down from your last caper" }
  elseif command == "hide" then
    hidden = true
    return { reason = "match", pattern_index = 1, match = "You melt into" }
  elseif command == "burgle" then
    assert(current == "Outside")
    current = "Kitchen"
    hidden = true
    return { reason = "match", pattern_index = 1,
             match = "Someone Else's Home" }
  elseif command == "search bed" and search_bed_times_out then
    assert(current == "Bedroom")
    return { reason = "timeout" }
  elseif command == "search bed" then
    assert(current == "Bedroom")
    assert(hidden, "Bedroom search was not preceded by hide")
    hidden = false
    right_hand = { empty = false, id = "loot-1", noun = "bracelet",
                   text = "silver bracelet" }
    left_hand = { empty = false, id = "loot-2", noun = "memory orb",
                  text = "memory orb" }
    return { reason = "match", pattern_index = 1, match = "It looks valuable" }
  elseif command == "put #loot-1 in my backpack" then
    if not container_open then
      return { reason = "match", pattern_index = 3,
               match = "But that's closed" }
    end
    right_hand = { empty = true, id = "", noun = "", text = "" }
    return { reason = "match", pattern_index = 1, match = "You put" }
  elseif command == "put #loot-2 in my backpack" then
    assert(container_open, "second item was stored before the container opened")
    left_hand = { empty = true, id = "", noun = "", text = "" }
    return { reason = "match", pattern_index = 1, match = "You put" }
  elseif command == "get #loot-1 from my backpack" then
    return { reason = "match", pattern_index = 1, match = "You get" }
  elseif command == "sell #loot-1" then
    return { reason = "match", pattern_index = 1, match = "You sell your" }
  elseif command == "open my backpack" then
    open_count = open_count + 1
    container_open = true
    return { reason = "match", pattern_index = 1, match = "You open" }
  elseif command == "search bookshelf" then
    assert(current == "Library")
    assert(hidden, "Library search was not preceded by hide")
    hidden = false
    warning = true
    return { reason = "match", pattern_index = 2, match = "Roundtime" }
  elseif command == "go window" then
    assert(current == "Kitchen",
           "go window was attempted before unwinding to the entry room")
    current = "Outside"
    return { reason = "match", pattern_index = 1,
             match = "You take a moment to reflect on the caper" }
  end

  local sneak = dr.captures("^sneak (.+)$", command)
  local direction = sneak and sneak[2] or command
  local destination = graph[current] and graph[current][direction]
  assert(destination, "unexpected Burgle movement: " .. command
         .. " from " .. current)
  assert(not warning or not sneak,
         "Burgle attempted to sneak instead of directly retreating after footsteps")
  current = destination
  return { reason = "match", pattern_index = 1,
           match = "Someone Else's Home" }
end

local result = dr.activities.run("burgle", { coordinator = "master-train" })
assert(result.ok and result.status == "complete" and result.searches == 2)
assert(current == "Outside")

local expected_tail = {
  "search bookshelf", "northwest", "northwest", "go window",
}
for offset, command in ipairs(expected_tail) do
  assert(commands[#commands - #expected_tail + offset] == command,
         "unexpected retreat sequence at " .. offset .. ": "
         .. tostring(commands[#commands - #expected_tail + offset]))
end
assert(commands[1] == "burgle recall",
       "Burgle touched the loot container before it needed to store loot")
assert(open_count == 0, "Burgle opened the loot container (never opened to recover, 2026-09-20)")
assert(release_invisibility_calls == 1,
       "Burgle did not use the native-style invisibility release helper")
for _, command in ipairs(commands) do
  assert(command ~= "release invis", "Burgle sent the invented release invis command")
  assert(command ~= "stop play", "Burgle stopped Performance when it was not running")
  assert(command ~= "stand", "Burgle stood despite IconSTANDING already being set")
end
for _, name in ipairs(watch_names) do
  assert(name ~= "burgle-arrest", "Burgle installed an invented arrest watcher")
end

-- Ratti 2026-09-25: the sneak refusals are anchored to the line start
-- (support.command matches case-free), so "Lacking the knowledge to throw
-- your voice, you can't whisper from the shadows." is not a refused sneak,
-- and a plain move the game refuses is read at once, not after 15 s.
assert(not dr.match("(?i)^Sneaking is an|^You can't|^In YOUR condition",
                    "Lacking the knowledge to throw your voice, you can't whisper from the shadows."))
assert(dr.match("(?i)^Sneaking is an|^You can't|^In YOUR condition", "You can't go there."))
assert(dr.match("(?i)^You can't go there", "You can't go there."))

-- A failure inside the house walks the recorded path back to the entry
-- room and out of the window BEFORE the error leaves the activity: the
-- next master-train step never runs from a bedroom (Ratti's hand).
current = "Outside"
hidden = false
warning = false
commands = {}
search_bed_times_out = true
local failed_ok, failed_error = pcall(dr.activities.run, "burgle", { coordinator = "master-train" })
assert(not failed_ok and string.find(tostring(failed_error), "Burgle search failed: timeout", 1, true),
       tostring(failed_error))
assert(current == "Outside", "the failure left the character in " .. current)
local failure_tail = { "sneak southeast", "search bed", "northwest", "go window" }
for offset, command in ipairs(failure_tail) do
  assert(commands[#commands - #failure_tail + offset] == command,
         "unexpected escape sequence at " .. offset .. ": "
         .. tostring(commands[#commands - #failure_tail + offset]))
end
search_bed_times_out = false

-- Several burgle rooms (Brachius 2026-11-05): the run goes to the closest room it
-- can reach, and the loot to the closest pawnshop, measured to the shop itself.
do
  local saved_route, saved_walk = dr.travel.route, dr.activity_support.walk
  local unreachable = {}
  local walked = {}
  local costs = { [2102001] = 90000, [2175008] = 30000, [3011030] = 5000 }
  dr.travel.route = function(query)
    if unreachable[query.to] then return { ok = false } end
    return { ok = true, total_cost_ms = costs[query.to] or 900000 }
  end
  dr.activity_support.walk = function(room) walked[#walked + 1] = room; current = "Outside" end
  values["activities.burgle_room"] = { 2102001, 2175008 }
  values["activities.burgle_loot_action"] = "pawn"
  local function caper()
    current, hidden, warning, commands, walked = "Outside", false, false, {}, {}
    return dr.activities.run("burgle", { coordinator = "master-train" })
  end
  local picked = caper()
  assert(picked.ok and walked[1] == 2175008, "the closer room: " .. tostring(walked[1]))
  assert(walked[2] == 3011030, "the closest pawnshop: " .. tostring(walked[2]))
  unreachable[2175008] = true
  picked = caper()
  assert(picked.ok and walked[1] == 2102001, "the room it can reach: " .. tostring(walked[1]))
  unreachable[2102001] = true
  local none_ok, none_error = pcall(caper)
  assert(not none_ok and string.find(tostring(none_error), "no configured burgle room can be reached", 1, true),
         tostring(none_error))
  -- zasele asks at the dock first: no second recall.
  values["activities.burgle_loot_action"] = "keep"
  unreachable = {}
  values["activities.burgle_room"] = { 2102001 }
  current, hidden, warning, commands = "Outside", false, false, {}
  picked = dr.activities.run("burgle", { argv = { "start" }, cooldown_checked = true })
  assert(picked.ok, "the caper after zasele's recall")
  for _, command in ipairs(commands) do assert(command ~= "burgle recall", "a second recall") end
  dr.travel.route, dr.activity_support.walk = saved_route, saved_walk
  values["activities.burgle_room"] = { 2102001 }
  values["activities.burgle_loot_action"] = "keep"
  current, hidden, warning, commands = "Outside", false, false, {}
end

-- Shield of Light (Tirax at burgle, live 2026-09-21): the conjured tower
-- shield cannot be stowed (it fades and re-manifests), so the shared
-- empty-hands step releases the spell first, and only when the Active
-- Spells window shows it. No stow is sent for the hand the release freed.
do
  local support = dr.activity_support
  local saved_active, saved_hands, saved_command = dr.spells.active, dr.hands, dr.command
  local saved_hands_empty, saved_wait = dr.items.hands_empty, dr.wait_ms
  local active = { ["Shield of Light"] = 12 }
  local left_full = true
  local sent = {}
  dr.spells.active = function() return active end
  dr.hands = function()
    return { left = { empty = not left_full, noun = left_full and "shield" or nil },
             right = { empty = true } }
  end
  dr.items.hands_empty = function() return not left_full end
  dr.command = function(command)
    sent[#sent + 1] = command
    if command == "release sol" then left_full = false; active = {} end
    return { reason = "match", pattern_index = 1 }
  end
  dr.wait_ms = function() end

  assert(real_empty_hands() == true, "empty_hands failed with Shield of Light up")
  assert(table.concat(sent, ",") == "release sol",
         "expected only 'release sol', sent: " .. table.concat(sent, ","))

  -- Spell not up: nothing is released, the hand is stowed as before.
  left_full = true
  sent = {}
  dr.command = function(command)
    sent[#sent + 1] = command
    if command == "stow left" then left_full = false end
    return { reason = "match", pattern_index = 1 }
  end
  assert(real_empty_hands() == true)
  assert(table.concat(sent, ",") == "stow left",
         "blind release: sent " .. table.concat(sent, ","))

  dr.spells.active, dr.hands, dr.command = saved_active, saved_hands, saved_command
  dr.items.hands_empty, dr.wait_ms = saved_hands_empty, saved_wait
end

-- A graceful stop typed DURING a roundtime wait (Tirax first-aid, 20 s
-- study roundtime, 2026-09-21) lands before the next send: the activity
-- door checks again after dr.wait_roundtime. Last case in this probe: it
-- trips the checkpoint latch for the rest of the run.
do
  local support = dr.activity_support
  local saved_wait, saved_graceful, saved_command =
    dr.wait_roundtime, dr.graceful_requested, dr.command
  local mode = nil
  dr.graceful_requested = function() return mode end
  dr.wait_roundtime = function() mode = "full" end -- the stop lands mid-wait
  local sent = false
  dr.command = function() sent = true; return { reason = "match", pattern_index = 1 } end
  local ok, err = pcall(real_support_command, "study my textbook", { "(?i)Roundtime" })
  assert(not ok and support.graceful_stop_error(err),
         "a stop typed during the roundtime wait did not fire before the send: " .. tostring(err))
  assert(not sent, "the command went out after the stop request")
  dr.wait_roundtime, dr.graceful_requested, dr.command =
    saved_wait, saved_graceful, saved_command
end

dr.log("burgle-behavior-probe: ok")
