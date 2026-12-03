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
-- THE CRAFTING RECORD as the crafting scripts write it (Brachius 2026-09-20,
-- resumechanges.txt). Forge and shape are driven through scripted game
-- replies; every dr.vars write is captured so the record's timeline can
-- be checked against the sends:
--   forge: nothing before the ingot is on the anvil; the record exists
--          BEFORE the first pound is sent; where = hand after "get ...
--          from anvil"; finished + the full name at the finishing line;
--          "You cannot figure out how to do that" is a FATAL.
--   shape: the record exists BEFORE the first scrape; finished + the full
--          name at the finishing line; the bundle names the RECORDED piece;
--          the record is cleared only after the logbook stow reply.
--   Without context.record neither script writes anything.
assert(dr.activities.exists("forge"), "forge activity is not registered")
assert(dr.activities.exists("shape"), "shape activity is not registered")

local support = dr.activity_support
local crafting = dr.crafting

local values = {
  ["character.home_town"] = "Shard",
  ["crafting.crafting_container"] = "backpack",
  ["crafting.mark_crafted_goods"] = false,
}
dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end
dr.skills.get = function(name)
  return { name = name, rank = 100, percent = 0, mindstate = 0,
           mindstate_name = "clear" }
end
dr.skills.ensure = function() return true end
dr.items.waitrt = function() end
dr.items.dispose_trash = function() return true end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.send = function() end
dr.gear = dr.gear or {}
-- The tools come from the Gear page (rows typed Tool), nowhere else.
dr.gear.list = function()
  return { belts = {}, items = {
    { adjective = "forging", noun = "hammer", category = "tool", belt = "" },
    { adjective = "", noun = "tongs", category = "tool", belt = "" },
    { adjective = "wood", noun = "shaper", category = "tool", belt = "" },
    { adjective = "carving", noun = "knife", category = "tool", belt = "" },
    { adjective = "", noun = "drawknife", category = "tool", belt = "" },
  } }
end
dr.state = function()
  return { room = { number = "2026016", title = "Forge", players = "",
                    npc_roster = {} } }
end
crafting.register_graceful_restore = function() end
crafting.magic_routine = function() end
crafting.magic_cleanup = function() end
crafting.check_consumables = function() end
crafting.find_recipe = function() end
crafting.find_anvil = function() return true end
crafting.find_grindstone = function() return true end

-- Hands: get/stow stubs move named items in and out.
local hands = { left = nil, right = nil }
local function hand(text)
  if text == nil then return { empty = true, id = "", noun = "", text = "Empty" } end
  local noun = dr.captures("([a-z'-]+)\\s*$", text)
  return { empty = false, id = "1", noun = noun and noun[2] or text, text = text }
end
dr.hands = function() return { left = hand(hands.left), right = hand(hands.right) } end
dr.items.hands_empty = function() return hands.left == nil and hands.right == nil end
local HELD_NAMES = {
  ["forging hammer"] = "forging hammer", tongs = "tongs", oil = "oil",
  ["bronze ingot"] = "bronze ingot", ["blacksmithing book"] = "blacksmithing book",
  ["shaping book"] = "shaping book", drawknife = "drawknife",
  shaper = "wood shaper", ["maple lumber"] = "maple lumber",
  ["engineering logbook"] = "logbook", stamp = "stamp",
}
crafting.get_crafting_item = function(name)
  local text = HELD_NAMES[name] or name
  if hands.right == nil then hands.right = text
  elseif hands.left == nil then hands.left = text
  else error("probe: both hands full getting " .. tostring(name)) end
  return true
end
local stows = {}
crafting.stow_crafting_item = function(name)
  if name == nil or name == "" then return true end
  stows[#stows + 1] = name
  for _, side in ipairs({ "right", "left" }) do
    local held = hands[side]
    if held and (held == name or string.find(held, name, 1, true)
                 or string.find(name, held, 1, true)) then
      hands[side] = nil
      return true
    end
  end
  return true
end

-- dr.vars: every write is logged with the sends that preceded it.
local persisted = {}
local commands = {}
local writes = {}
dr.vars = {
  get = function(key) return persisted[key] end,
  set = function(key, value)
    persisted[key] = value
    local copy = nil
    if type(value) == "table" then
      copy = {}
      for k, v in pairs(value) do copy[k] = v end
    end
    writes[#writes + 1] = { key = key, value = copy, after = #commands }
    return true
  end,
}

-- Watches: the done watch answers when the probe says so.
local watch_done = nil
dr.watch = {
  add = function() end, reset = function() end, remove = function() end,
  set = function() end,
  get = function(name)
    if watch_done and (name == "forge-work-done" or name == "shape-done") then
      return watch_done
    end
    return { reason = "pending" }
  end,
}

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

-- The scripted game: command -> reply text (and hand effects).
local script = {}
support.command = function(command, patterns)
  commands[#commands + 1] = command
  local entry = script[command]
  if entry == nil then
    error("probe: unscripted command '" .. tostring(command) .. "' after "
      .. table.concat(commands, " | "))
  end
  local text = entry
  if type(entry) == "function" then text = entry() end
  return reply(text, patterns)
end

local real_run = dr.activities.run
dr.activities.run = function(name, context)
  if name == "buffs" then return { ok = true } end
  return real_run(name, context)
end

local function count(prefix)
  local total = 0
  for _, command in ipairs(commands) do
    if string.find(command, prefix, 1, true) == 1 then total = total + 1 end
  end
  return total
end

local function index_of(command)
  for index, sent in ipairs(commands) do
    if sent == command then return index end
  end
  return nil
end

local function reset()
  commands, writes, stows = {}, {}, {}
  hands = { left = nil, right = nil }
  persisted = {}
  watch_done = nil
end

-- ---- FORGE ---------------------------------------------------------------
local FINISH_LINE = "Applying the final touches, you complete working on"
  .. " a trapezoidal wire sieve."
local pounds = 0
script = {
  ["put my ingot on anvil"] = function()
    if hands.left == "bronze ingot" then hands.left = nil
    elseif hands.right == "bronze ingot" then hands.right = nil end
    return "You put your ingot on the iron anvil."
  end,
  ["pound ingot on anvil with my forging hammer"] = "Roundtime: 12 sec.",
  ["pound sieve on anvil with my forging hammer"] = function()
    pounds = pounds + 1
    if pounds == 1 then return "Roundtime: 11 sec." end
    return "The sieve is ready for grinding away of the excess metal."
  end,
  ["get sieve from anvil"] = function()
    hands.left = "wire sieve"
    return "You get a trapezoidal unfinished wire sieve from the anvil."
  end,
  ["turn grind"] = "You give the grindstone a few kicks, keeping it spinning fast.",
  ["push grindstone with my sieve"] = "The sieve is in need of some oil to preserve it.",
  ["pour my oil on my sieve"] = FINISH_LINE,
  ["analyze my sieve"] = "You cannot figure out how to do that. Perhaps finding"
    .. " suitable ingredients and studying some instructions would help.",
}
local record = { activity = "workorders", discipline = "blacksmithing",
  craft = "forge", recipe = "a trapezoidal wire sieve", noun = "sieve",
  logbook = "forging" }

-- F1. A workorders forge run (from smith): the record timeline.
reset()
pounds = 0
local result = dr.activities.run("forge", {
  argv = { "blacksmithing", "3", "a trapezoidal wire sieve", "bronze", "sieve" },
  from_smith = true, record = record,
})
assert(type(result) == "table" and result.ok == true,
       "forge must complete: " .. tostring(result and result.status))
local first_pound = index_of("pound ingot on anvil with my forging hammer")
assert(first_pound, "the first pound was sent: " .. table.concat(commands, " | "))
assert(#writes >= 1 and writes[1].key == "craft_in_progress",
       "the first write is the crafting record")
assert(writes[1].after < first_pound and writes[1].after >= index_of("put my ingot on anvil"),
       "the record is written after the ingot is on the anvil and BEFORE"
       .. " the first pound (write after send #" .. writes[1].after
       .. ", pound is send #" .. first_pound .. ")")
assert(writes[1].value.room == 2026016
       and writes[1].value.recipe == "a trapezoidal wire sieve"
       and writes[1].value.noun == "sieve" and writes[1].value.craft == "forge"
       and writes[1].value.discipline == "blacksmithing",
       "the record: who owns the piece and the room it started in")
assert(writes[1].value.where == nil and writes[1].value.finished == nil
       and writes[1].value.piece == nil,
       "NO progress is ever recorded (Brachius 2026-09-21): the game says where"
       .. " the piece is and whether it is finished")
assert(#writes == 1, "one write at the start and nothing after; got " .. #writes)
assert(persisted.craft_in_progress ~= nil,
       "forge (hold finish) leaves the record for workorders' bundle")
assert(count("pour my oil on my sieve") == 1)

-- F1b. ingot_on_anvil (the check's "first pound never happened" branch):
--     the book is studied, no ingot is fetched or put on the anvil, the
--     pound starts from the ingot already there; the record is written
--     before that pound.
reset()
pounds = 0
result = dr.activities.run("forge", {
  argv = { "blacksmithing", "3", "a trapezoidal wire sieve", "bronze", "sieve" },
  record = record, ingot_on_anvil = true,
})
assert(result.ok == true, "forge from the ingot on the anvil must complete")
assert(count("put my ingot on anvil") == 0, "the ingot is already on the anvil")
local pound_at = index_of("pound ingot on anvil with my forging hammer")
assert(pound_at and #writes == 1 and writes[1].after < pound_at,
       "the record is written before the pound: " .. table.concat(commands, " | "))
assert(count("pour my oil on my sieve") == 1, "the piece is finished from the ingot")

-- F2. Without context.record nothing is written.
reset()
pounds = 0
result = dr.activities.run("forge", {
  argv = { "blacksmithing", "3", "a trapezoidal wire sieve", "bronze", "sieve" },
  from_smith = true,
})
assert(result.ok == true)
assert(#writes == 0, "a hand-run forge writes no record")

-- F3. "You cannot figure out how to do that" (working a finished piece) is
--    a FATAL, never a silent timeout.
reset()
hands = { left = "wire sieve", right = nil }
local resumed, resume_error = pcall(dr.activities.run, "forge", {
  argv = { "resume", "blacksmithing", "sieve" }, from_smith = true,
  record = record,
})
assert(not resumed, "a finished piece under the tools must stop")
assert(string.find(tostring(resume_error), "FATAL", 1, true)
       and string.find(tostring(resume_error), "cannot figure out", 1, true),
       "unexpected error: " .. tostring(resume_error))
assert(not string.find(string.lower(tostring(resume_error)), "timeout", 1, true),
       "the stop must not read as a lag timeout")

-- ---- SHAPE ---------------------------------------------------------------
local SHAPE_FINISH = "Applying the final touches, you complete working on a maple comb."
local shapes = 0
local logbook_stowed_at = nil
script = {
  ["scrape my lumber with my drawknife"] = "Roundtime: 8 sec.",
  ["shape my comb with my shaper"] = function()
    shapes = shapes + 1
    if shapes == 1 then return "Roundtime: 9 sec." end
    watch_done = { reason = "match", captures = { SHAPE_FINISH, "a maple comb" } }
    hands.left = "maple comb"
    return "Roundtime: 7 sec."
  end,
  ["bundle my comb with my logbook"] =
    "You notate the comb in the logbook then bundle it up for delivery.",
  ["stow feet"] = "Stow what?",
}
-- shape's swap_tool compares the right hand NOUN with the tool name, so
-- the shaper must be held as "shaper".
HELD_NAMES.shaper = "shaper"
local real_stow = crafting.stow_crafting_item
crafting.stow_crafting_item = function(name)
  local ok = real_stow(name)
  if name == "engineering logbook" then logbook_stowed_at = #commands end
  return ok
end
dr.state = function()
  return { room = { number = "2032020", title = "Workshop", players = "",
                    npc_roster = {} } }
end

-- S1. A workorders shape run (log finish): the record timeline, the bundle
--    by the recorded name, the clear after the logbook stow.
reset()
shapes = 0
logbook_stowed_at = nil
result = dr.activities.run("shape", {
  argv = { "log", "3", "a maple comb", "maple", "comb" },
  record = { activity = "workorders", discipline = "shaping", craft = "shape",
             recipe = "a maple comb", noun = "comb", logbook = "engineering" },
})
assert(type(result) == "table" and result.ok == true,
       "shape must complete: " .. tostring(result and result.status))
local first_scrape = index_of("scrape my lumber with my drawknife")
assert(first_scrape and writes[1].key == "craft_in_progress"
       and writes[1].after < first_scrape,
       "the record is written BEFORE the first scrape")
assert(writes[1].value.room == 2032020 and writes[1].value.where == nil
       and writes[1].value.finished == nil and writes[1].value.piece == nil,
       "the record says who owns the piece; no progress")
assert(#writes == 2, "one write at the start, one clear at the end; got " .. #writes)
assert(count("bundle my comb with my logbook") == 1,
       "the bundle names the recipe noun: " .. table.concat(commands, " | "))
local clear_write = writes[#writes]
assert(clear_write.value == nil, "the last write clears the record")
assert(logbook_stowed_at and clear_write.after >= logbook_stowed_at
       and clear_write.after >= index_of("bundle my comb with my logbook"),
       "the clear comes after the bundle and the logbook stow")
assert(persisted.craft_in_progress == nil)

-- S2. Without context.record: no writes, the same bundle.
reset()
shapes = 0
result = dr.activities.run("shape", {
  argv = { "log", "3", "a maple comb", "maple", "comb" },
})
assert(result.ok == true and #writes == 0, "a hand-run shape writes no record")
assert(count("bundle my comb with my logbook") == 1)

dr.activities.run = real_run
dr.log("craft-record-probe: ok")
