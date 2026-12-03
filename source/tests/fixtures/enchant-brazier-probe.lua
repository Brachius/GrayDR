-- Offline replay of Tirax's enchanting stop (2026-12-02). Calahaan was in
-- the Copper Workroom (2026407) enchanting at its only brazier; workorders'
-- room search took the room anyway, "clean brazier" answered "Calahaan is
-- actively working on that!" (no wait knew it: 15 s), the script tried to
-- take his fount and totem, and enchant died "place-failed".
--   A. The room search: the taken brazier makes the room unsuitable, the
--      search goes on to the next room, nothing of his is touched, and the
--      search logs the players it read in each room.
--   B. enchant itself, in that room: "You must first clean off the brazier",
--      then Calahaan's answer to the clean, is a hard stop naming him.
assert(dr.activities.exists("enchant"), "enchant activity is not registered")
local support = dr.activity_support
local crafting = dr.crafting
local real_log = dr.log
local logged = {}
dr.log = function(text) logged[#logged + 1] = tostring(text) end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.items.waitrt = function() end
dr.send = function() end

local WORKING = "Calahaan is actively working on that!  Best not to interfere with his work."
local HIS_THINGS = "On the enchanter's brazier you see a fragile mana fount and a plain bone totem."

local current = "2026401"
local rooms = {
  ["2026401"] = { number = "2026401", players = "", objects = "You also see a large sign." },
  -- The field read empty here although the game said "Also here: Calahaan."
  -- (the cause is what the new log line is for); the brazier answer alone
  -- must keep us out.
  ["2026407"] = { number = "2026407", players = "",
                  objects = "You also see a waste bin, a copper door and an enchanter's brazier with a couple of things on it." },
  ["2026408"] = { number = "2026408", players = "",
                  objects = "You also see a waste bin, a bronze door and an enchanter's brazier." },
}
dr.field = function(path)
  if path == "room" then return rooms[current] end
  if path == "room.objects" then return rooms[current].objects end
  return nil
end
dr.travel.route = function(query)
  return { ok = true, step_count = (tostring(query.to) == "2026407") and 3 or 4 }
end
support.walk = function(room) current = tostring(room); return true end

local sent = {}
local answers = {}
local function reply(text, patterns)
  for index, arm in ipairs(patterns or {}) do
    if dr.match(arm, text) then
      local captured = dr.captures(arm, text)
      return { reason = "match", pattern_index = index, input = text,
               match = captured and captured[1] or text, captures = captured }
    end
  end
  return { reason = "timeout", match = "", input = text }
end
support.command = function(command, patterns)
  sent[#sent + 1] = command
  local key = current .. "|" .. command
  local entry = answers[key]
  if type(entry) == "table" then
    local text = table.remove(entry, 1)
    if text == nil then error("probe: no more answers for '" .. key .. "'") end
    return reply(text, patterns)
  end
  if entry == nil then error("probe: unscripted command '" .. key .. "' after " .. table.concat(sent, " | ")) end
  return reply(entry, patterns)
end
local stowed = {}
crafting.stow_crafting_item = function(name) stowed[#stowed + 1] = tostring(name); return true end
local function count_sent(prefix)
  local n = 0
  for _, c in ipairs(sent) do if string.sub(c, 1, #prefix) == prefix then n = n + 1 end end
  return n
end
local function was_logged(fragment)
  for _, line in ipairs(logged) do if string.find(line, fragment, 1, true) then return true end end
  return false
end

-- A. The room search, with workorders' own predicate.
answers = {
  ["2026407|look on brazier"] = HIS_THINGS,
  ["2026407|clean brazier"] = WORKING,
  ["2026408|look on brazier"] = "There is nothing on there.",
}
local found = crafting.find_sorted_empty_room({ 2026407, 2026408 }, nil, function()
  if tostring((dr.field("room") or {}).players or "") ~= "" then return false end
  return crafting.brazier_clean(nil)
end)
assert(found == true, "the search found no room: " .. table.concat(sent, " | "))
assert(current == "2026408", "the search stopped in " .. current .. " (Calahaan's room is 2026407)")
assert(count_sent("get my ") == 0, "the search tried to take Calahaan's things: " .. table.concat(sent, " | "))
assert(#stowed == 0, "the search stowed something: " .. table.concat(stowed, ", "))
assert(was_logged("Calahaan is working at this brazier"), "the taken brazier was not logged:\n" .. table.concat(logged, "\n"))
assert(was_logged("room search at 2026407 (wanted 2026407), players read: ''"),
  "the search did not log what it read in 2026407:\n" .. table.concat(logged, "\n"))
assert(was_logged("room search at 2026408 (wanted 2026408), players read: ''"),
  "the search did not log what it read in 2026408:\n" .. table.concat(logged, "\n"))

-- A2. An occupied room the field does show: skipped before any brazier command.
sent, logged = {}, {}
current = "2026401"
rooms["2026407"].players = "Also here: Calahaan."
found = crafting.find_sorted_empty_room({ 2026407, 2026408 }, nil, function()
  if tostring((dr.field("room") or {}).players or "") ~= "" then return false end
  return crafting.brazier_clean(nil)
end)
assert(found == true and current == "2026408", "the occupied-room search ended in " .. current)
for _, c in ipairs(sent) do
  assert(c == "look on brazier", "unexpected command " .. c)
end
assert(#sent == 1, "the occupied room drew brazier commands: " .. table.concat(sent, " | "))
assert(was_logged("players read: 'Also here: Calahaan.'"), "the read players were not logged")
rooms["2026407"].players = ""

-- B. enchant, standing at Calahaan's brazier (what happened next).
current = "2026407"
sent, logged, stowed = {}, {}, {}
dr.settings.get = function(id)
  if id == "crafting.crafting_container" then return "backpack" end
  return nil, "unknown_setting"
end
crafting.belt = function() return nil end
crafting.bag = function() return "backpack" end
crafting.tools = function() return { "simple burin", "augmenting loop", "imbuement rod" } end
crafting.register_graceful_restore = function() end
crafting.find_recipe = function() end
crafting.get_crafting_item = function() return true end
crafting.right_hand = function() return nil end
crafting.left_hand = function() return nil end
support.empty_hands = function() return true end
dr.buffs.run_for = function() return true end
local saved_add, saved_remove = dr.watch.add, dr.watch.remove
dr.watch.add = function() return true end
dr.watch.remove = function() return true end
answers = {
  ["2026407|get my small sphere from my backpack"] = "You get a pine small sphere from inside your icesteel-plated backpack.",
  ["2026407|put my small sphere on enchanter's brazier"] = {
    "You glance down at the smoking brazier and reconsider if you wish to begin enchanting.",
    "You must first clean off the brazier.",
  },
  ["2026407|clean enchanter's brazier"] = WORKING,
}
local ran, outcome = pcall(dr.activities.run, "enchant",
  { argv = { "4", "ultra rare material major fount", "small sphere" } })
dr.watch.add, dr.watch.remove = saved_add, saved_remove
local why = tostring(type(outcome) == "table" and (outcome.error or outcome.status) or outcome)
assert(not (ran and type(outcome) == "table" and outcome.ok == true), "enchant went on at Calahaan's brazier")
assert(string.find(why, "Calahaan is working at the enchanter's brazier", 1, true),
  "enchant did not stop naming Calahaan: " .. why .. " | sent: " .. table.concat(sent, " | "))
assert(count_sent("get my fount") == 0 and count_sent("get my totem") == 0,
  "enchant tried to take Calahaan's things: " .. table.concat(sent, " | "))
assert(count_sent("look on enchanter's brazier") == 0, "enchant looked to empty his brazier: " .. table.concat(sent, " | "))
assert(sent[#sent] == "clean enchanter's brazier", "enchant sent more after the answer: " .. table.concat(sent, " | "))

dr.log = real_log
dr.log("enchant-brazier-probe: ok")
