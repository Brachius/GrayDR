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
-- reconnect-recovery: stand, stow feet, unload a held bow, empty the hands
-- through the gear routing, re-wear the standard set; in combat stop after
-- the hand cleanup; hands that cannot be emptied are a hard stop.
assert(dr.activities.exists("reconnect-recovery"),
       "reconnect-recovery activity is not registered")
assert(loadfile(dr.paths.scripts .. "/reconnect-recovery.lua", "t"),
       "standalone reconnect-recovery wrapper does not compile")
assert(loadfile(dr.paths.scripts .. "/activities/reconnect-recovery.lua", "t"),
       "reconnect-recovery activity does not compile")

local equipment = dr.equipment

local values = {
  gear = { items = {
    { noun = "longbow", adjective = "stout", worn = true },
    { noun = "helm", adjective = "leather", worn = true },
  } },
  gear_sets = { standard = { "stout longbow", "leather helm" } },
  ignored_npcs = { "goose" },
}
dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end

local hands = { left = nil, right = nil }
local function hand(text)
  if text == nil then return { empty = true, id = "", noun = "", text = "Empty" } end
  local noun = dr.captures("([a-z'-]+)\\s*$", text)
  return { empty = false, id = "1", noun = noun and noun[2] or text, text = text }
end
dr.hands = function() return { left = hand(hands.left), right = hand(hands.right) } end
dr.items.hands_empty = function() return hands.left == nil and hands.right == nil end

local standing = "n"
dr.status = function(id)
  if id == "IconSTANDING" then return standing end
  return "n"
end
local roster = {}
dr.state = function()
  return { room = { number = "1", title = "", npc_roster = roster, objects = "" } }
end
dr.wait_roundtime = function() end
dr.wait_ms = function() end
dr.send = function() end

local commands = {}

-- INV COMBAT: the worn combat gear the game reports (wear_equipment_set).
-- LOOK MY YLONO TICKET: the repair-ticket gate before the gear set.
local worn = { "a stout longbow" }
local ticket_held = false
dr.items.waitrt = dr.items.waitrt or function() end
dr.command = function(command)
  commands[#commands + 1] = command
  if command == "look my ylono ticket" then
    if ticket_held then
      return { reason = "match", pattern_index = 1,
               match = "Looking at the Ylono ticket, you see the repair number." }
    end
    return { reason = "match", pattern_index = 2,
             match = "I could not find what you were referring to." }
  end
  assert(command == "inv combat", "unexpected dr.command: " .. tostring(command))
  local lines = { "All of your worn combat equipment:" }
  for _, item in ipairs(worn) do lines[#lines + 1] = "  " .. item end
  lines[#lines + 1] = "[Use INVENTORY HELP for more options]"
  return { reason = "match", match = "Use INVENTORY HELP for more options",
           lines = lines }
end
local feet = {}
local stow_ok = true
local unload_reply = "You unload your longbow."
-- One reply table drives every bput; the arm index is found the way the
-- real matcher would find it, so the activity sees realistic results.
local function reply_for(command)
  if command == "stand" then
    standing = "y"
    return "You stand back up."
  elseif command == "stow feet" then
    if #feet > 0 then
      local item = table.remove(feet, 1)
      return "You pick up " .. item .. " and put it in your backpack."
    end
    return "Stow what?"
  elseif string.find(command, "unload my ", 1, true) == 1 then
    return unload_reply
  elseif command == "wear my stout.longbow" then
    if hands.right and string.find(hands.right, "longbow", 1, true) then hands.right = nil end
    if hands.left and string.find(hands.left, "longbow", 1, true) then hands.left = nil end
    worn = { "a stout longbow" }
    return "You sling your longbow over your shoulder."
  elseif command == "get my leather.helm" then
    hands.right = "leather helm"
    return "You get a leather helm from inside your backpack."
  elseif command == "wear my leather.helm" then
    hands.right = nil
    worn[#worn + 1] = "a leather helm"
    return "You put on your leather helm."
  elseif command == "stow left" or command == "stow right" then
    local side = command == "stow left" and "left" or "right"
    if not stow_ok then return "You can't do that while you are working on it." end
    hands[side] = nil
    return "You put your item in your backpack."
  end
  error("unexpected command: " .. tostring(command))
end

-- Every other send comes through the one door (dr.command); the two
-- reads above keep their own stand-in.
local read_command = dr.command
dr.command = function(command, arms, options)
  if command == "inv combat" or command == "look my ylono ticket" then
    return read_command(command, arms, options)
  end
  commands[#commands + 1] = command
  local text = reply_for(command)
  for index, arm in ipairs(arms or {}) do
    if dr.match(arm, text) then
      local captured = dr.captures(arm, text)
      return { reason = "match", pattern_index = index,
               match = captured and captured[1] or text, captures = captured }
    end
  end
  return { reason = "timeout", match = "" }
end

local function count(prefix)
  local total = 0
  for _, command in ipairs(commands) do
    if string.find(command, prefix, 1, true) == 1 then total = total + 1 end
  end
  return total
end

-- 1. Sitting, a dagger at the feet, a loaded longbow (a standard-set item)
--    in the right hand, the helm not worn, a goose in the room (ignored).
hands = { left = nil, right = "stout longbow" }
feet = { "a dagger" }
roster = { { display_name = "a goose", noun = "goose", dead = false } }
assert(equipment.right_hand() == "stout longbow",
       "hand stub: " .. tostring(equipment.right_hand()))
assert(equipment.item_by_desc("stout longbow"), "gear list stub did not load")
assert(equipment.gear_set("standard") and #equipment.gear_set("standard") == 2,
       "standard set stub did not load")
local result = dr.activities.run("reconnect-recovery", {})
assert(type(result) == "table" and result.ok == true, "recovery must succeed")
assert(result.status == "complete", "status was " .. tostring(result.status))
assert(result.standing == true and standing == "y")
assert(commands[1] == "stand", "stand must come first")
assert(result.feet_items == 1 and count("stow feet") == 2,
       "stow feet loops until 'Stow what'")
assert(count("unload my stout.longbow") == 1,
       "the held bow is unloaded exactly once (by the gear routing); commands: "
       .. table.concat(commands, " | "))
assert(count("wear my stout.longbow") == 1, "held gear goes back to its home")
assert(hands.left == nil and hands.right == nil, "hands must end empty")
assert(count("get my leather.helm") == 1 and count("wear my leather.helm") == 1,
       "the missing standard item is worn")
assert(result.gear_set == "repaired", "gear set was " .. tostring(result.gear_set))
assert(count("retreat") == 0 and count("attack") == 0)

-- 2. In combat: hand cleanup only, then in_combat; the gear set is not
--    touched and nothing fights or retreats.
commands = {}
hands = { left = nil, right = "stout longbow" }
feet = {}
worn = {}
roster = { { display_name = "a rock troll", noun = "troll", dead = false } }
result = dr.activities.run("reconnect-recovery", {})
assert(result.ok == true and result.status == "in_combat",
       "status was " .. tostring(result.status))
assert(result.creatures[1] == "troll")
assert(count("unload my stout.longbow") == 1 and count("wear my stout.longbow") == 1)
assert(hands.right == nil, "hands are still emptied in combat")
assert(count("get my leather.helm") == 0, "no gear-set work in combat")
assert(count("retreat") == 0 and count("attack") == 0 and count("engage") == 0)

-- 3. An unlisted ranged weapon in hand is unloaded once (step 3) and then
--    stowed by the gear routing (it has no home).
commands = {}
hands = { left = "yew crossbow", right = nil }
roster = {}
worn = { "a stout longbow", "a leather helm" }
result = dr.activities.run("reconnect-recovery", {})
assert(result.ok == true and result.status == "complete")
assert(count("unload my yew.crossbow") == 1, "unlisted crossbow unloaded once")
assert(count("stow left") == 1 and hands.left == nil)
assert(result.gear_set == "already complete", "gear set was " .. tostring(result.gear_set))

-- 4. A half-worked crafting item the game refuses to stow: a hard stop
--    that names the hand contents; nothing after it runs.
commands = {}
hands = { left = "half-finished shirt", right = nil }
stow_ok = false
local ok, err = pcall(dr.activities.run, "reconnect-recovery", {})
assert(not ok, "unstowable hands must stop the recovery")
assert(string.find(tostring(err), "hands could not be emptied", 1, true)
       and string.find(tostring(err), "half-finished shirt", 1, true),
       "unexpected error: " .. tostring(err))
assert(count("get my leather.helm") == 0, "no gear-set work after the stop")
assert(count("look my ylono ticket") == 0, "no ticket look after the stop")

-- 5. A Ylono repair ticket is held (Matza 2026-09-16: dropped mid-hunt with
--    the armor at the shop): the ticket look runs once, the standard set is
--    skipped instead of failing, and the recovery still completes so
--    master-train restarts.
commands = {}
hands = { left = nil, right = nil }
stow_ok = true
worn = {}
ticket_held = true
result = dr.activities.run("reconnect-recovery", {})
assert(result.ok == true and result.status == "complete",
       "ticket held must still complete: " .. tostring(result and result.status))
assert(count("look my ylono ticket") == 1, "one ticket look before the gear set")
assert(count("get my leather.helm") == 0 and count("wear my leather.helm") == 0,
       "gear at the shop must not be fetched or worn")
assert(string.find(tostring(result.gear_set), "skipped: repair ticket held", 1, true),
       "gear set was " .. tostring(result.gear_set))
ticket_held = false

-- The same look in scenario 1 answered "no ticket" and the set was worn.
commands = {}
hands = { left = nil, right = nil }
worn = { "a stout longbow" }
result = dr.activities.run("reconnect-recovery", {})
assert(count("look my ylono ticket") == 1 and count("wear my leather.helm") == 1,
       "no ticket: the set is worn after the look")

-- 6. A crafting record (Brachius 2026-09-20, resumechanges.txt): a piece was
--    in progress when the drop hit. Sitting, the piece in one hand and the
--    oil in the other, a scrap at the feet: the recovery stands and stops.
--    Nothing at the feet is stowed, no hand is emptied, no gear-set work -
--    the workorders check at master-train startup owns all of that.
local persisted = { craft_in_progress = { activity = "workorders",
  discipline = "blacksmithing", noun = "scratcher", piece = "back scratcher",
  where = "hand", finished = false } }
dr.vars = {
  get = function(key) return persisted[key] end,
  set = function(key, value) persisted[key] = value return true end,
}
commands = {}
standing = "n"
hands = { left = "back scratcher", right = "oil" }
feet = { "some lumber" }
worn = { "a stout longbow" }
result = dr.activities.run("reconnect-recovery", {})
assert(result.ok == true and result.status == "crafting_record",
       "status was " .. tostring(result.status))
assert(commands[1] == "stand" and #commands == 1,
       "stand only with a record: " .. table.concat(commands, " | "))
assert(hands.left == "back scratcher" and hands.right == "oil",
       "hands untouched with a record")
assert(#feet == 1, "the feet untouched with a record")
assert(result.hands_emptied == false
       and string.find(tostring(result.gear_set), "crafting record", 1, true))
persisted.craft_in_progress = nil

-- With the record gone the same start cleans up as in scenario 1.
commands = {}
standing = "n"
hands = { left = nil, right = nil }
feet = { "some lumber" }
result = dr.activities.run("reconnect-recovery", {})
assert(result.status == "complete" and result.feet_items == 1,
       "no record: the normal recovery runs")

-- weargear was slow (Brachius 2026-10-04): for a piece that is not on, the
-- fetch tried "remove my leather.helm", the game said "Remove what?", and
-- the fetch then watched the hands for half a second before the "get".
-- A refusal now moves on at once, and a caller that has just read the
-- worn list (weargear) skips the remove altogether.
do
  local saved_command, saved_wait = dr.command, dr.wait_ms
  local sent, waits, waits_at_get = {}, 0, nil
  dr.wait_ms = function() waits = waits + 1 end
  hands = { left = nil, right = nil }
  dr.command = function(command, arms)
    sent[#sent + 1] = command
    local text
    if command == "remove my leather.helm" then
      text = "Remove what?"
    elseif command == "get my leather.helm" then
      waits_at_get = waits
      hands.right = "leather helm"
      text = "You get a leather helm from inside your backpack."
    elseif command == "wear my leather.helm" then
      hands.right = nil
      text = "You put on your leather helm."
    else
      error("unexpected command: " .. tostring(command))
    end
    for index, arm in ipairs(arms or {}) do
      if dr.match(arm, text) then
        return { reason = "match", pattern_index = index, match = text }
      end
    end
    return { reason = "timeout" }
  end
  local helm = equipment.item_by_desc("leather helm")
  assert(helm, "the leather helm is not in the gear list")
  assert(equipment.wear_item(helm) == true)
  assert(table.concat(sent, " | ")
           == "remove my leather.helm | get my leather.helm | wear my leather.helm",
         table.concat(sent, " | "))
  assert(waits_at_get == 0,
         "waited " .. tostring(waits_at_get) .. " times after 'Remove what?'")

  sent = {}
  assert(equipment.wear_item(helm, { not_worn = true }) == true)
  assert(table.concat(sent, " | ") == "get my leather.helm | wear my leather.helm",
         "a piece known not to be worn was still sent a remove: "
           .. table.concat(sent, " | "))
  dr.command, dr.wait_ms = saved_command, saved_wait
end

-- The teller's glare (Braxa 2026-10-05): the withdraw is sent again after
-- 15 seconds, 10 tries at most, then the usual failure.
do
  local saved_command, saved_wait, saved_log = dr.command, dr.wait_ms, dr.log
  local glare = "The clerk glares at you.  \"I don't know what you think "
    .. "you're doing Braxa, but I don't like it much.\""
  local sends, waited, glares_left = 0, {}, 2
  dr.log = function() end
  dr.wait_ms = function(ms) waited[#waited + 1] = ms end
  dr.command = function(command, arms)
    assert(command == "withdraw 20 platinum", "unexpected command: " .. command)
    sends = sends + 1
    local text = "The clerk counts out 20 platinum Dokoras and hands them over."
    if glares_left > 0 then
      glares_left = glares_left - 1
      text = glare
    end
    for index, arm in ipairs(arms or {}) do
      local found = dr.captures("(" .. arm .. ")", text)
      if found then
        return { reason = "match", pattern_index = index, match = found[2], text = text }
      end
    end
    return { reason = "timeout" }
  end
  local ok = dr.money.withdraw("20 platinum")
  assert(ok == true and sends == 3, "two glares then a payout: sends=" .. sends)
  assert(#waited == 2 and waited[1] == 15000 and waited[2] == 15000,
         "waits: " .. table.concat(waited, ","))

  sends, waited, glares_left = 0, {}, 1000
  local refused, why = dr.money.withdraw("20 platinum")
  assert(refused == false and sends == 10, "a clerk who never pays: sends=" .. sends)
  assert(#waited == 9, "waits after the last try: " .. #waited)
  assert(dr.match("(?i)clerk glares", tostring(why)), tostring(why))
  dr.command, dr.wait_ms, dr.log = saved_command, saved_wait, saved_log
end

dr.log("reconnect-recovery-probe: ok")
