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
-- workorders `continue` (workorders.lic 1.0.1 resume_work_order): a
-- restarted workorders reads the discipline logbook and carries on with
-- the order it is already tracking, through the SAME crafting and turn-in
-- code the fresh path uses, without asking the NPC for a new order.
assert(dr.activities.exists("workorders"), "workorders activity is not registered")
assert(loadfile(dr.paths.scripts .. "/activities/workorders.lua", "t"),
       "workorders activity does not compile")

local support = dr.activity_support
local crafting = dr.crafting

local values = {
  ["character.home_town"] = "Shard",
  ["workorders.materials"] = { fabric_type = "burlap" },
}
-- The tools come from the Gear page (rows typed Tool), nowhere else.
local gear_items = {}
dr.gear = dr.gear or {}
dr.gear.list = function() return { items = gear_items, belts = {} } end
dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end
dr.skills.get = function(name)
  return { name = name, rank = 100, percent = 0, mindstate = 0,
           mindstate_name = "clear" }
end
dr.skills.ensure = function() return true end
dr.hands = function()
  return { right = { empty = true, id = "", noun = "", text = "Empty" },
           left = { empty = true, id = "", noun = "", text = "Empty" } }
end
dr.items.hands_empty = function() return true end
dr.items.dispose_trash = function() return true end
dr.send = function() end
dr.wait_ms = function() end
dr.spells.release_invisibility = function() end
dr.handoff.pending = function() return false end
dr.state = function()
  return { room = { number = "2026203", title = "Outfitting Society",
    npc_roster = { { display_name = "Outfitting Society Master Jakke",
                     noun = "Jakke", dead = false } } } }
end
dr.game_data = dr.game_data or {}
dr.game_data.find_recipes = function()
  return { recipes = { { name = "cloth duffel bag", noun = "bag",
    type = "tailoring", chapter = 2, volume = 5, work_order = true } } }
end

crafting.register_graceful_restore = function() end
crafting.belt = function() return nil end
crafting.bag = function() return "backpack" end
crafting.ensure_copper_on_hand = function() return true end
crafting.order_item = function() return true end
crafting.find_sewing_room = function() return true end
crafting.get_crafting_item = function() return true end
crafting.stow_crafting_item = function() return true end
crafting.right_hand = function() return nil end
crafting.left_hand = function() return nil end

-- Scenario state: what the logbook says and how many items are left.
local logbook_state = "tracking" -- tracking | complete | none | expired
local remaining = 2
local commands = {}
local sews = {}

local function remaining_reply()
  if remaining > 0 then
    return { reason = "match", pattern_index = 2,
             match = "You must bundle and deliver " .. remaining .. " more",
             captures = { "You must bundle and deliver " .. remaining .. " more",
                          tostring(remaining) } }
  end
  return { reason = "match", pattern_index = 1,
           match = "This work order appears to be complete." }
end

support.command = function(command, patterns)
  commands[#commands + 1] = command
  if command == "read my outfitting logbook" then
    if #patterns == 5 then -- RESUME_LOGBOOK_PATTERNS
      if logbook_state == "tracking" then
        local line = "This logbook is tracking a work order requiring you"
          .. " to craft cloth duffel bag from any Outfitting Society."
        return { reason = "match", pattern_index = 1, match = line,
                 captures = { line, "cloth duffel bag" } }
      elseif logbook_state == "expired" then
        return { reason = "match", pattern_index = 4,
                 match = "has expired" }
      elseif logbook_state == "complete" then
        return { reason = "match", pattern_index = 2,
                 match = "This work order appears to be complete." }
      end
      return { reason = "match", pattern_index = 3,
               match = "is not currently tracking" }
    end
    return remaining_reply()
  elseif string.find(command, "ask ", 1, true) == 1 then
    -- The fresh path: the NPC hands out an order.
    local line = "I have an order for cloth duffel bag. I need 2 of them."
    return { reason = "match", pattern_index = 3, match = line,
             captures = { line, "cloth duffel bag", "2" } }
  elseif command == "get burlap cloth from my backpack" then
    return { reason = "match", pattern_index = 1, match = "What were" }
  elseif command == "get my burlap cloth from my backpack" then
    return { reason = "match", pattern_index = 2, match = "You get" }
  end
  return { reason = "match", pattern_index = 1,
           match = patterns and patterns[1] or "" }
end

local real_run = dr.activities.run
dr.activities.run = function(name, run_context)
  if name == "sew" then
    sews[#sews + 1] = run_context.argv
    remaining = remaining - 1
    return { ok = true, status = "complete" }
  end
  return real_run(name, run_context)
end

local function count(prefix)
  local total = 0
  for _, command in ipairs(commands) do
    if string.find(command, prefix, 1, true) == 1 then total = total + 1 end
  end
  return total
end

-- 1. continue with two items left: no ask, the tracked recipe is sewn
--    twice, then the logbook is turned in.
local result = dr.activities.run("workorders", { argv = { "tailoring", "continue" } })
assert(type(result) == "table" and result.ok == true, "continue must succeed")
assert(result.status == "complete", "status was " .. tostring(result.status))
assert(result.item == "cloth duffel bag", "item was " .. tostring(result.item))
assert(result.quantity == 2, "quantity was " .. tostring(result.quantity))
assert(result.continued == true)
assert(count("ask ") == 0, "continue must never ask the NPC for work")
assert(#sews == 2, "expected two sew runs, got " .. #sews)
assert(sews[1][2] == "sewing" and sews[1][4] == "cloth duffel bag",
       "sew must receive the logbook's recipe")
assert(count("give logbook to Jakke") == 1, "the order must be turned in")
assert(count("read my outfitting logbook") == 4,
       "resume read + remaining read + one read per item")

-- 2. continue when the logbook already says complete: straight to turn-in.
commands, sews = {}, {}
logbook_state = "complete"
remaining = 0
result = dr.activities.run("workorders", { argv = { "tailoring", "continue" } })
assert(result.ok == true and result.quantity == 0 and result.continued == true,
       "a complete logbook is turned in with nothing crafted")
assert(#sews == 0 and count("ask ") == 0)
assert(count("give logbook to Jakke") == 1)

-- 3. continue with nothing tracked: a loud stop, no ask, no turn-in.
commands, sews = {}, {}
logbook_state = "none"
local ok, err = pcall(dr.activities.run, "workorders", { argv = { "tailoring", "continue" } })
assert(not ok, "an untracked logbook must stop the run")
assert(string.find(tostring(err), "no in-progress work order", 1, true),
       "unexpected error: " .. tostring(err))
assert(count("ask ") == 0 and count("give logbook") == 0 and #sews == 0)

-- 4. control: with nothing tracked, the plain path asks the NPC and crafts
--    the same way.
commands, sews = {}, {}
logbook_state = "none"
remaining = 2
result = dr.activities.run("workorders", { argv = { "tailoring" } })
assert(result.ok == true and result.quantity == 2 and result.continued == false)
assert(count("ask Jakke for challenging tailoring work") == 1,
       "the fresh path must ask for work")
assert(#sews == 2 and count("give logbook to Jakke") == 1)

-- 5. Automatic resume (user 2026-09-15): a plain run -- what master-train
--    issues after a graceful stop, a crash, or a relaunch -- finds the
--    logbook still tracking an order and continues it. No `continue` word,
--    no ask, same crafting and turn-in as scenario 1.
commands, sews = {}, {}
logbook_state = "tracking"
remaining = 2
result = dr.activities.run("workorders", { argv = { "tailoring" } })
assert(result.ok == true and result.status == "complete",
       "a tracked order must resume on a plain run")
assert(result.continued == true, "the plain run must report continued")
assert(result.quantity == 2 and result.item == "cloth duffel bag")
assert(count("ask ") == 0, "a tracked order must never ask the NPC")
assert(#sews == 2 and count("give logbook to Jakke") == 1)
assert(sews[1][2] == "sewing", "no loose piece in the bag: fresh sews only")

-- 6. An expired order is not resumable: the plain run asks for a fresh one.
commands, sews = {}, {}
logbook_state = "expired"
remaining = 2
result = dr.activities.run("workorders", { argv = { "tailoring" } })
assert(result.ok == true and result.continued == false,
       "an expired logbook must take the fresh path")
assert(count("ask Jakke for challenging tailoring work") == 1,
       "an expired order asks for work")

-- 7. THE BAG PROBE IS GONE (Brachius 2026-09-20, resumechanges.txt): a plain
--    run never guesses at a piece by noun - it neither pulls anything out
--    of the pack nor treats a held item as the unfinished piece. The
--    record (below) is the only way a piece is resumed. Every sew run
--    receives the record context it needs to write that record.
commands, sews = {}, {}
logbook_state = "tracking"
remaining = 2
crafting.left_hand = function() return "unfinished burlap duffel bag" end
local sew_records = {}
dr.activities.run = function(name, run_context)
  if name == "sew" then
    sews[#sews + 1] = run_context.argv
    sew_records[#sew_records + 1] = run_context.record
    remaining = remaining - 1
    return { ok = true, status = "complete" }
  end
  return real_run(name, run_context)
end
result = dr.activities.run("workorders", { argv = { "tailoring" } })
assert(result.ok == true and result.continued == true)
assert(count("get my bag from my backpack") == 0
       and count("get my bag") == 0, "nothing probes the pack for a piece")
assert(#sews == 2 and sews[1][1] == "log" and sews[2][1] == "log",
       "no record: fresh sews only, never a resume")
assert(type(sew_records[1]) == "table"
       and sew_records[1].activity == "workorders"
       and sew_records[1].discipline == "tailoring"
       and sew_records[1].craft == "sew"
       and sew_records[1].recipe == "cloth duffel bag"
       and sew_records[1].noun == "bag"
       and sew_records[1].logbook == "outfitting"
       and sew_records[1].mode == "sewing",
       "sew must receive the record context to write the crafting record")
crafting.left_hand = function() return nil end

-- ---- THE CRAFTING RECORD: `workorders resume` (the check) --------------
-- master-train runs this at startup when dr.vars holds craft_in_progress.
-- The record says only WHICH piece; the game says where it is and whether
-- it is finished, through the names it prints (glance, look on anvil,
-- stow feet). "unfinished" in the name = not finished.
local persisted = {}
dr.vars = {
  get = function(key) return persisted[key] end,
  set = function(key, value) persisted[key] = value return true end,
}
-- The forging and shaping disciplines require their crafting activities
-- to be registered; only workorders is, in this harness.
dr.activities.exists = function() return true end

-- Hands carry the game's FULL names; the hand slot shows the short form.
local hands = { left = nil, right = nil }
-- Plain split (the sandbox rejects Lua pattern syntax).
local function split_words(text)
  local words, cursor = {}, 1
  while cursor <= #text do
    local space = string.find(text, " ", cursor, true)
    local word
    if space then word = string.sub(text, cursor, space - 1) cursor = space + 1
    else word = string.sub(text, cursor) cursor = #text + 1 end
    if word ~= "" then words[#words + 1] = word end
  end
  return words
end
local function short_of(full)
  local words = split_words(full)
  if #words <= 2 then return full end
  return words[#words - 1] .. " " .. words[#words]
end
local function hand(full)
  if full == nil then return { empty = true, id = "", noun = "", text = "Empty" } end
  local noun = dr.captures("([a-z'-]+)\\s*$", full)
  return { empty = false, id = "1", noun = noun and noun[2] or full, text = short_of(full) }
end
dr.hands = function() return { left = hand(hands.left), right = hand(hands.right) } end
dr.items.hands_empty = function() return hands.left == nil and hands.right == nil end
dr.status = function() return "y" end
-- The real store hands numbers back as floats; travel takes integers only
-- (live 2026-09-21: "dr.travel.start requires integer option room_id").
dr.travel.walk_to = function(room)
  assert(math.type(room) == "integer",
         "walk_to must receive an integer room, got " .. tostring(room))
  return true
end
crafting.right_hand = function() return hands.right and short_of(hands.right) or nil end
crafting.left_hand = function() return hands.left and short_of(hands.left) or nil end
crafting.find_shaping_room = function() return true end
local stowed = {}
local function hand_matches(full, name)
  if not full then return false end
  local lower = string.lower(full)
  for _, word in ipairs(split_words(string.lower(name))) do
    if not string.find(lower, word, 1, true) then return false end
  end
  return true
end
crafting.stow_crafting_item = function(name)
  stowed[#stowed + 1] = name
  if hand_matches(hands.right, name) then hands.right = nil
  elseif hand_matches(hands.left, name) then hands.left = nil end
  return true
end
crafting.get_crafting_item = function(name)
  if name == "stamp" then hands.right = "a basic haralun stamp" end
  return true
end
dr.command = function(command)
  commands[#commands + 1] = command
  if command == "stow right" then hands.right = nil end
  if command == "stow left" then hands.left = nil end
  return { reason = "match", pattern_index = 1, match = "You put" }
end
local players = ""
dr.state = function()
  return { room = { number = "2026012", title = "Forge", players = players,
    npc_roster = {} } }
end
gear_items = {
  { adjective = "forging", noun = "hammer", category = "tool", belt = "" },
  { adjective = "", noun = "tongs", category = "tool", belt = "" },
  { adjective = "knitting", noun = "needles", category = "tool", belt = "" },
  { adjective = "", noun = "scissors", category = "tool", belt = "" },
  { adjective = "wood", noun = "shaper", category = "tool", belt = "" },
  { adjective = "carving", noun = "knife", category = "tool", belt = "" },
}
values["crafting.crafting_container"] = "backpack"
values["crafting.mark_crafted_goods"] = false
values["workorders.materials"] = { fabric_type = "burlap", metal_type = "steel",
                                  wood_type = "maple" }

-- Scenario knobs.
local anvil = "clean"        -- "clean" | "absent" | a full name
local feet = {}              -- pickup names, in order
local in_pack = nil          -- the full name the pack answers "You get" for
local craft_runs = {}
local bundle_refused = false
local FINISHED = "an oblong steel wire sieve"
local UNFINISHED = "a trapezoidal unfinished steel wire sieve"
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
local base_command = support.command
support.command = function(command, patterns)
  if command == "glance" then
    commands[#commands + 1] = command
    return reply("You glance down to see " .. (hands.right or "nothing")
      .. " in your right hand and " .. (hands.left or "nothing")
      .. " in your left hand.", patterns)
  elseif command == "look on anvil" then
    commands[#commands + 1] = command
    if anvil == "clean" then
      return reply("The anvil's surface looks clean and ready for forging.", patterns)
    elseif anvil == "absent" then
      return reply("I could not find what you were referring to.", patterns)
    end
    return reply("On the iron anvil you see " .. anvil .. ".", patterns)
  elseif command == "stow feet" then
    commands[#commands + 1] = command
    if #feet > 0 then
      local item = table.remove(feet, 1)
      return reply("You pick up " .. item .. " lying at your feet.", patterns)
    end
    return reply("Stow what?", patterns)
  elseif string.find(command, "get my ", 1, true) == 1
      and string.find(command, " from my backpack", 1, true) then
    commands[#commands + 1] = command
    if in_pack then
      hands.left = in_pack
      return reply("You get " .. in_pack .. " from inside your backpack.", patterns)
    end
    return reply("What were you referring to?", patterns)
  elseif string.find(command, "get my ", 1, true) == 1
      and string.find(command, " from anvil", 1, true) then
    commands[#commands + 1] = command
    hands.left = FINISHED
    return reply("You get " .. FINISHED .. " from the anvil.", patterns)
  elseif string.find(command, " logbook", 1, true)
      and string.find(command, "get my ", 1, true) == 1 then
    commands[#commands + 1] = command
    if hands.right == "a forging work order logbook" then
      return reply("You are already holding that.", patterns)
    end
    hands.right = "a forging work order logbook"
    return reply("You get a forging work order logbook.", patterns)
  elseif string.find(command, "bundle my ", 1, true) == 1 then
    commands[#commands + 1] = command
    if bundle_refused then
      return reply("That's not going to work.  Type BUNDLE HELP for details.", patterns)
    end
    hands.left = nil
    return reply("You notate the piece in the logbook then bundle it up for delivery.", patterns)
  end
  return base_command(command, patterns)
end
dr.activities.run = function(name, run_context)
  if name == "forge" or name == "sew" or name == "shape" then
    craft_runs[#craft_runs + 1] = { name = name, argv = run_context.argv,
                                    ingot_on_anvil = run_context.ingot_on_anvil }
    if name == "forge" then
      -- forge hands the finished piece back for the bundle here.
      hands.left = FINISHED
      hands.right = nil
    else
      -- sew and shape bundle inside their finish and clear the record.
      persisted.craft_in_progress = nil
      hands.left, hands.right = nil, nil
    end
    return { ok = true, status = "complete" }
  end
  return real_run(name, run_context)
end
local function reset(record)
  commands, stowed, craft_runs, feet = {}, {}, {}, {}
  hands = { left = nil, right = nil }
  players, anvil, in_pack = "", "clean", nil
  bundle_refused = false
  persisted.craft_in_progress = record
end
local function index_of(command)
  for index, sent in ipairs(commands) do
    if sent == command then return index end
  end
  return nil
end
local function forge_record(fields)
  local record = { activity = "workorders", discipline = "blacksmithing",
    craft = "forge", recipe = "an oblong wire sieve", noun = "sieve",
    chapter = 5, material = "steel", logbook = "forging", room = 2026012.0 }
  for key, value in pairs(fields or {}) do record[key] = value end
  return record
end

-- R1. No record: nothing to do, no commands.
reset(nil)
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true and result.status == "not_needed",
       "no record must be a no-op: " .. tostring(result.status))
assert(#commands == 0, "no record sends nothing: " .. table.concat(commands, " | "))

-- R2. Anvil clean; the finished piece in the left hand (no "unfinished"
--    in its name), the oil still in the right (the forge tail, the drop
--    right after the oil): the look comes FIRST, then the glance; the oil
--    goes away; the bundle uses the bare noun; hands emptied; cleared.
reset(forge_record())
hands = { left = FINISHED, right = "a flask of oil" }
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true and result.resumed == true)
assert(count("look on anvil") == 1 and count("glance") == 1
       and index_of("look on anvil") < index_of("glance"),
       "anvil first, then the hands: " .. table.concat(commands, " | "))
assert(#stowed == 1 and string.find(stowed[1], "oil", 1, true),
       "the oil is put away: " .. table.concat(stowed, " | "))
assert(count("bundle my sieve with my logbook") == 1,
       "the bundle uses the bare noun: " .. table.concat(commands, " | "))
assert(count("mark my") == 0, "no stamp anywhere in the check")
assert(count("stow feet") == 0 and #craft_runs == 0)
assert(persisted.craft_in_progress == nil, "the record is cleared after the bundle")
assert(hands.left == nil and hands.right == nil, "hands end empty")

-- R3. Anvil clean; unfinished piece in hand with the tongs: tongs away,
--    forge resume, bundle, clear.
reset(forge_record())
hands = { left = UNFINISHED, right = "some articulated agonite tongs" }
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true)
assert(#stowed == 1 and string.find(stowed[1], "tongs", 1, true))
assert(#craft_runs == 1 and craft_runs[1].name == "forge"
       and craft_runs[1].argv[1] == "resume"
       and craft_runs[1].argv[2] == "blacksmithing"
       and craft_runs[1].argv[3] == "sieve", "forge resume with the recorded noun")
assert(count("bundle my sieve with my logbook") == 1)
assert(persisted.craft_in_progress == nil)

-- R4. Our piece on the anvil (always unfinished there), the hammer and
--    tongs in hand: tools away, forge resume, bundle, clear. The hands
--    are never classified: the anvil decided.
reset(forge_record())
anvil = "an unfinished steel wire sieve"
hands = { left = "some articulated agonite tongs", right = "a silversteel forging mallet" }
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true and count("look on anvil") == 1)
assert(#stowed == 2, "both tools away before the resume: " .. table.concat(stowed, " | "))
assert(#craft_runs == 1 and craft_runs[1].name == "forge" and craft_runs[1].argv[1] == "resume")
assert(count("bundle my sieve with my logbook") == 1)
assert(persisted.craft_in_progress == nil)

-- R5. A stranger in the anvil room: never look, never craft, cleared.
reset(forge_record())
anvil = "an unfinished steel wire sieve"
players = "Somebody"
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true)
assert(count("look on anvil") == 0 and count("glance") == 0,
       "never look, never glance with a stranger in the room")
assert(#craft_runs == 0 and count("bundle my") == 0 and count("stow feet") == 0)
assert(persisted.craft_in_progress == nil, "gone: the record is cleared")

-- R6. Anvil clean, only tools in hand, the piece lying at the feet under
--    a scrap: tools away, the feet stowed until empty, the piece taken
--    back by MATERIAL and noun, glanced, found unfinished: resume, bundle.
reset(forge_record())
hands = { left = nil, right = "a silversteel forging mallet" }
feet = { "the lumber", "the sieve" }
in_pack = UNFINISHED
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true)
assert(count("stow feet") == 3, "stow feet until 'Stow what': " .. table.concat(commands, " | "))
assert(count("get my steel sieve from my backpack") == 1,
       "back out of the pack by material and noun: " .. table.concat(commands, " | "))
assert(#craft_runs == 1 and craft_runs[1].name == "forge")
assert(count("bundle my sieve with my logbook") == 1)
assert(persisted.craft_in_progress == nil)

-- R7. Anvil clean, hands empty: bundled and put away already. Cleared with
--    nothing more sent (no glance, no feet).
reset(forge_record())
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true)
assert(count("look on anvil") == 1 and count("glance") == 0 and count("stow feet") == 0,
       "empty hands after a clean anvil = done: " .. table.concat(commands, " | "))
assert(count("bundle my") == 0 and #craft_runs == 0)
assert(persisted.craft_in_progress == nil)

-- R8. No anvil in the recorded room: a FATAL, the record stays.
reset(forge_record())
anvil = "absent"
local resumed_ok, resume_error = pcall(dr.activities.run, "workorders",
                                       { argv = { "resume" } })
assert(not resumed_ok and string.find(tostring(resume_error), "no anvil", 1, true),
       "unexpected error: " .. tostring(resume_error))
assert(persisted.craft_in_progress ~= nil, "the record stays for the diagnosis")

-- R9. Matza's case: a SHAPING order for knitting needles (no anvil). The
--    finished "some maple knitting needles" in hand with the wood shaper:
--    the shaper goes away, the bundle names the bare noun.
reset({ activity = "workorders", discipline = "shaping", craft = "shape",
        recipe = "knitting needles", noun = "needles", material = "maple",
        chapter = 3, logbook = "engineering", room = 2032020 })
hands = { left = "some maple knitting needles", right = "a curved wood shaper" }
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true and count("look on anvil") == 0)
assert(#stowed == 1 and string.find(stowed[1], "shaper", 1, true),
       "the shaper goes away, the needles (the piece) stay: " .. table.concat(stowed, " | "))
assert(count("bundle my needles with my logbook") == 1,
       "bundled by the bare noun: " .. table.concat(commands, " | "))
assert(persisted.craft_in_progress == nil)

-- R10. A knitting order cut short: the tool needles carry the work, so
--     they are the unfinished piece; they stay in hand and sew's resume
--     takes over; sew bundles and clears the record itself.
reset({ activity = "workorders", discipline = "tailoring", craft = "sew",
        recipe = "knitted wool scarf", noun = "scarf", material = "wool",
        chapter = 5, mode = "knitting", logbook = "outfitting", room = 2026203 })
hands = { left = nil, right = "some polished steel knitting needles" }
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true)
assert(#stowed == 0, "the knitting needles carry the work and stay in hand: "
       .. table.concat(stowed, " | "))
assert(#craft_runs == 1 and craft_runs[1].name == "sew"
       and craft_runs[1].argv[1] == "resume" and craft_runs[1].argv[2] == "scarf"
       and craft_runs[1].argv[3] == "log", "sew resume with the logbook finish")
assert(persisted.craft_in_progress == nil)

-- R11. The finished piece and the logbook both in hand (the drop landed on
--     the bundle send and the server ignored it): nothing is put away, the
--     logbook is used from the hand, bundle, logbook away, clear.
reset(forge_record())
hands = { left = FINISHED, right = "a forging work order logbook" }
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true)
assert(#stowed == 0, "nothing is put away first: " .. table.concat(stowed, " | "))
assert(count("bundle my sieve with my logbook") == 1 and count("mark my") == 0)
assert(count("stow right") == 1, "the logbook goes away after the bundle")
assert(persisted.craft_in_progress == nil)

-- R12. Only the logbook in hand (the drop landed on the logbook stow): it
--     was bundled. The logbook goes away, nothing else is sent, cleared.
reset(forge_record())
hands = { left = nil, right = "a forging work order logbook" }
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true)
assert(#stowed == 1 and string.find(stowed[1], "logbook", 1, true),
       "the logbook goes away: " .. table.concat(stowed, " | "))
assert(count("bundle my") == 0 and count("stow feet") == 0 and #craft_runs == 0)
assert(persisted.craft_in_progress == nil, "bundled already: cleared")

-- R13. The first pound never happened: the INGOT is on the recorded anvil
--     and nobody else is there. Forge starts from that ingot (a normal
--     start with the recipe, chapter, metal and noun, told the ingot is
--     already on the anvil), then the bundle, then the clear.
reset(forge_record())
anvil = "a steel ingot"
hands = { left = "some articulated agonite tongs", right = "a silversteel forging mallet" }
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true and count("look on anvil") == 1)
assert(#craft_runs == 1 and craft_runs[1].name == "forge"
       and craft_runs[1].argv[1] == "blacksmithing"
       and craft_runs[1].argv[2] == "5"
       and craft_runs[1].argv[3] == "an oblong wire sieve"
       and craft_runs[1].argv[4] == "steel"
       and craft_runs[1].argv[5] == "sieve"
       and craft_runs[1].ingot_on_anvil == true,
       "forge starts from the ingot on the anvil with the recorded recipe")
assert(#stowed == 2, "the tools go away before the forge: " .. table.concat(stowed, " | "))
assert(count("get my steel sieve from my backpack") == 0 and count("stow feet") == 0)
assert(count("bundle my sieve with my logbook") == 1)
assert(persisted.craft_in_progress == nil)

-- R14. The game refuses the bundle: a FATAL; the piece is NOT stowed and
--     the record stays (Braxa's sieve went loose into the pack on this
--     reply, live 2026-09-21).
reset(forge_record())
hands = { left = FINISHED, right = nil }
bundle_refused = true
resumed_ok, resume_error = pcall(dr.activities.run, "workorders", { argv = { "resume" } })
assert(not resumed_ok and string.find(tostring(resume_error), "refused to bundle", 1, true),
       "unexpected error: " .. tostring(resume_error))
assert(count("stow left") == 0 and hands.left == FINISHED, "the piece stays in hand")
assert(persisted.craft_in_progress ~= nil, "the record stays")

-- R15. Anvil clean, tools only in hand, nothing at the feet: the piece is
--     gone. Tools away, one feet check, cleared.
reset(forge_record())
hands = { left = "some articulated agonite tongs", right = nil }
result = dr.activities.run("workorders", { argv = { "resume" } })
assert(result.ok == true)
assert(#stowed == 1 and count("stow feet") == 1 and count("bundle my") == 0
       and #craft_runs == 0)
assert(persisted.craft_in_progress == nil)

-- ---- STOCK KEPT BETWEEN ORDERS (Brachius 2026-09-30) -------------------------
-- A fresh blacksmithing order: an ingot already in the pack is counted
-- (COUNT, no roundtime) and used first; a stub too small for the next
-- piece is junked right before the replacement is bought; whatever is
-- left at the end of the order is kept, never junked.
logbook_state = "none"
dr.state = function()
  return { room = { number = "2026006", title = "Shard Forging Society",
    npc_roster = { { display_name = "Serric", noun = "Serric", dead = false } } } }
end
dr.game_data.find_recipes = function()
  return { recipes = { { name = "an oblong wire sieve", noun = "sieve",
    type = "blacksmithing", chapter = 5, volume = 4, work_order = true } } }
end
local pack_ingot = nil           -- volume of the steel ingot in the pack, or nil
local orders, junked = {}, {}
local order_rooms = {}
crafting.order_item = function(room, number)
  orders[#orders + 1] = tostring(number)
  order_rooms[#order_rooms + 1] = room
  return true
end
dr.items.dispose_trash = function(noun)
  junked[#junked + 1] = noun
  return true
end
local forge_command = support.command
support.command = function(command, patterns)
  if command == "get my steel ingot" then
    commands[#commands + 1] = command
    if pack_ingot then
      hands.right = "a steel ingot"
      return reply("You get a steel ingot.", patterns)
    end
    return reply("What were you referring to?", patterns)
  elseif command == "count my steel ingot" then
    commands[#commands + 1] = command
    return reply("About " .. tostring(pack_ingot) .. " volumes of material make up the steel ingot.", patterns)
  elseif command == "read my forging logbook" then
    commands[#commands + 1] = command
    if #patterns == 5 then
      return reply("This logbook is not currently tracking a work order.", patterns)
    end
    return remaining_reply()
  elseif string.find(command, "ask ", 1, true) == 1 then
    commands[#commands + 1] = command
    return reply("I have an order for an oblong wire sieve. I need 2 of them.", patterns)
  end
  return forge_command(command, patterns)
end
local smith_run = dr.activities.run
dr.activities.run = function(name, run_context)
  if name == "smith" then
    craft_runs[#craft_runs + 1] = { name = name, argv = run_context.argv }
    persisted.craft_in_progress = forge_record()
    hands.left, hands.right = FINISHED, nil
    remaining = remaining - 1
    return { ok = true, status = "complete" }
  end
  return smith_run(name, run_context)
end

-- S1. A 6-volume ingot in the pack, two 4-volume pieces from 10-volume
--     stock: piece 1 from the pack ingot (2 left), then junk + buy, piece
--     2 (6 left) -- kept.
reset(nil)
remaining, pack_ingot, orders, junked = 2, 6, {}, {}
result = dr.activities.run("workorders", { argv = { "blacksmithing" } })
assert(result.ok == true and result.quantity == 2, tostring(result.error))
assert(count("get my steel ingot") == 1 and count("count my steel ingot") == 1,
       "the pack ingot is fetched and counted once")
assert(#craft_runs == 2, "two pieces, got " .. #craft_runs)
assert(#orders == 1 and orders[1] == "9", "one 10-volume purchase: " .. table.concat(orders, ","))
assert(#junked == 1 and junked[1] == "steel ingot",
       "only the too-small stub is junked: " .. table.concat(junked, ","))

-- S2. Nothing in the pack: buy, two pieces (2 left) -- kept, never junked.
reset(nil)
remaining, pack_ingot, orders, junked = 2, nil, {}, {}
result = dr.activities.run("workorders", { argv = { "blacksmithing" } })
assert(result.ok == true and result.quantity == 2, tostring(result.error))
assert(count("get my steel ingot") == 1 and count("count my steel ingot") == 0,
       "nothing to count when the pack has no ingot")
assert(#craft_runs == 2 and #orders == 1 and #junked == 0,
       "orders " .. #orders .. " junked " .. #junked)

-- S3. A 2-volume stub in the pack: junked before the first purchase; the
--     fresh ingot covers both pieces (2 left) -- kept.
reset(nil)
remaining, pack_ingot, orders, junked = 2, 2, {}, {}
result = dr.activities.run("workorders", { argv = { "blacksmithing" } })
assert(result.ok == true and #craft_runs == 2)
assert(#orders == 1 and #junked == 1, "stub junked once, one purchase")

-- S4. A big ingot in the pack covers the whole order: no purchase, no junk.
reset(nil)
remaining, pack_ingot, orders, junked = 2, 50, {}, {}
result = dr.activities.run("workorders", { argv = { "blacksmithing" } })
assert(result.ok == true and #craft_runs == 2)
assert(#orders == 0 and #junked == 0, "a 50-volume ingot needs no stock and loses nothing")

-- S5. Bulk stock (steel50 = an immense steel ingot, catalog 13) is bought
--     at the society's Bulk Materials room (Shard 2026019), never at the
--     stock stand (Jang 2026-09-30: "we only have 13 items for sale here").
values["workorders.materials"].metal_type = "steel50"
reset(nil)
remaining, pack_ingot, orders, junked, order_rooms = 2, nil, {}, {}, {}
result = dr.activities.run("workorders", { argv = { "blacksmithing" } })
assert(result.ok == true and #craft_runs == 2, tostring(result.error))
assert(#orders == 1 and orders[1] == "13" and order_rooms[1] == 2026019,
       "bulk steel goes to the Bulk Materials room: " .. tostring(order_rooms[1]))
-- The ordinary stock (steel = 10 volumes, catalog 9) still uses the stand.
values["workorders.materials"].metal_type = "steel"
reset(nil)
remaining, pack_ingot, orders, junked, order_rooms = 2, nil, {}, {}, {}
result = dr.activities.run("workorders", { argv = { "blacksmithing" } })
assert(result.ok == true and orders[1] == "9" and order_rooms[1] == 2026003,
       "plain steel goes to the stock stand: " .. tostring(order_rooms[1]))

dr.activities.run = real_run
dr.log("workorders-continue-probe: ok")
