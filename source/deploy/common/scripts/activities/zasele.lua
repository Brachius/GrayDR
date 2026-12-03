-- zasele -- the Hollow Eve task loop (Seamstress Zasele on Andreshlew).
--
-- Brachius's StormFront scripts (oldSFscripts: zastask, taskzcloth, taskzleather,
-- taskzknit, testsackauto) ported as ONE loop, 2026-09-23:
--
--   (zastask's order, kept on purpose) tools to Catrox for repair -> dolphin
--   to Andreshlew, find Zasele, hand the pieces over until the woven sack
--   comes -> loop to the dock, one room west to the barrel: coins out, gems
--   into the hunt pouch, a kept material deeded into the duffel bag,
--   everything else in the barrel (Zasele's cooldown runs meanwhile) ->
--   find Zasele, ask for the next task (asking every 5 s until she gives
--   one) -> loop to the dock, GO CORRAL -> tickets back from Catrox (he
--   repaired while we were away) -> bank, buy the burlap / rat-pelt leather
--   / yarn, lighthouse -> make the pieces (cloth and leather the short way
--   from the socks log: study, one cut, push with the needle until
--   "Applying the final touches"; knit the four-step way) -> again.
--
-- A full gem pouch is swapped for a spare from the case and handed to Jang
-- in the zasele handoff at the Crossing dock (its own channel, never the
-- Master Train handoff); Jang (running this same script) casts Finesse in
-- the crafting room, sells the pouches in his backpack at the gem shop and
-- goes back to his own tasks. Spares are bought the way sell-loot buys
-- them when the case runs low.
--
-- Andreshlew is not on the travel map: the island walk is the fixed move
-- loop from zastask (a closed cycle that ends back at the South Dock),
-- checking for Zasele after every move. Rooms on the Crossing side are
-- GrayDR room numbers converted from the Lich ids in the old scripts.
--
-- Data: C:\LUAScriptEngine\data\zasele.yaml (keep list). Every game line
-- is in this file; if the event wording changes, fix it here.
--
--   .zasele          run the loop (stop with .gka or .ka; .gkaz [cascade]
--                    stops it after this loop, tools back from Catrox)
--   .zasele repair   drop the outfitting tools at Catrox (tickets are
--                    picked up by the loop on its next pass)
--   .zasele help

local context = ... or {}
local support = dr.activity_support
local crafting = dr.crafting
local equipment = dr.equipment

local function log(text) dr.log("[zasele] " .. text) end
local function setting(id, default) return support.setting(id, default) end
local function lower(s) return string.lower(tostring(s or "")) end
local function has(text, word) return string.find(lower(text), lower(word), 1, true) ~= nil end

---------------------------------------------------------------------------
-- Rooms (GrayDR numbers; the Lich ids from the old scripts in brackets).
---------------------------------------------------------------------------
local ROOMS = {
  crossing_dock = 10190,   -- The Crossing Docks, South End [937]: whistle / corral
  bank_teller = 19104,     -- Provincial Bank, Teller [1900]
  money_changer = 19103,   -- Provincial Bank, Money-changer [1902]
  catrox = 13020,          -- Catrox's Forge, Entryway [19093]
  materials_shop = 44205,  -- Crossing Outfitting Society, Materials Shop [16667]
  tool_shop = 44204,       -- Crossing Outfitting Society, Tool Shop [16668]
  craft_room = 204102,     -- E'erglim Lighthouse, Cape of Storms [719]
  -- Andreshlew sends no room numbers; GrayDR names its rooms (h = Hollow
  -- Eve, data/event-rooms.json) and knows them by title + description.
  south_dock = "h249",     -- Andreshlew, South Dock: corral / barrel side
}
local ORDER = { cloth = 8, leather = 14, yarn = 13, thread = 6 }
local MATERIAL = {          -- what to GET from the backpack
  cloth = "burlap cloth", leather = "rat-pelt leather", yarn = "yarn",
}
local TASKS = {
  { line = "reinforced cloth netting", item = "netting", material = "cloth", craft = "sew" },
  -- finished = the words for a FINISHED piece in the pack, for counting
  -- and handing in: "a coil of burlap reinforced rope"; bare "rope" also
  -- answers to other ropes ("some bundling rope", Brachius 2026-11-01).
  { line = "reinforced cloth rope",    item = "rope",    material = "cloth", craft = "sew",
    finished = "reinforced rope" },
  { line = "wide leather straps",      item = "strap",   material = "leather", craft = "sew" },
  { line = "knitted outfit",           item = "outfit",  material = "yarn", craft = "knit" },
}
-- The sack material's form (the noun to GET out of the sack).
local FORMS = { "shard", "stack", "leather", "cloth", "nugget", "fragment",
                "lump", "bar", "tear", "ingot", "deed" }
-- zastask MOVE1..MOVE24 + PATHEND: one closed loop from the South Dock.
local ISLAND_LOOP = {
  "go gate", "north", "west", "east", "north", "nw", "ne", "sw", "se", "s",
  "e", "n", "nw", "nw", "nw", "n", "ne", "se", "e", "s", "w", "sw", "se",
  "se", "s", "e", "ne", "se", "e",
  "west", "nw", "sw", "w", "w", "s", "s",
}
local SOUTH_DOCK = "Andreshlew, South Dock"
local DOCK_EXTENSION = "Andreshlew, Dock Extension"
local CROSSING_DOCK = "The Crossing Docks, South End"

---------------------------------------------------------------------------
-- Settings.
---------------------------------------------------------------------------
local me = tostring(dr.character() or "")
local belt = crafting.belt()
-- Where everything lives: the character's crafting bag (Studio, Crafting
-- page), not a fixed "backpack" (Dehaka carries a carryall, 2026-11-01).
local bag = crafting.bag()
local deed_container = setting("activities.zasele_deed_container", "duffel bag")
local meeting_room = tonumber(setting("activities.zasele_meeting_room", ROOMS.crossing_dock)) or ROOMS.crossing_dock
local jang = setting("activities.zasele_pouch_seller", "Jang")
local pouch_adjective = setting("gem_pouch_adjective", "")
local pouch_noun = setting("gem_pouch_noun", "pouch")
local full_container = setting("full_pouch_container", "")
local spare_container = setting("spare_gem_pouch_container", "")
local spare_target = tonumber(setting("activities.spare_pouch_target", 5)) or 5
local pouch = (pouch_adjective ~= "" and (pouch_adjective .. " ") or "") .. pouch_noun

---------------------------------------------------------------------------
-- Keep and trash lists (data/zasele.yaml).
---------------------------------------------------------------------------
-- A flat list, or grouped by family (metal, wood, ...); a family left
-- empty holds nothing of that kind (Brachius 2026-09-24).
local function material_words(source)
  local words = {}
  local function add(word)
    local w = lower(word)
    if w ~= "" then words[#words + 1] = w end
  end
  source = type(source) == "table" and source or {}
  if #source > 0 then
    for _, word in ipairs(source) do add(word) end
  else
    for _, family in pairs(source) do
      for _, word in ipairs(type(family) == "table" and family or {}) do add(word) end
    end
  end
  return words
end

local function load_material_lists()
  local scripts = tostring(dr.paths and dr.paths.scripts or "")
  local candidates = {
    scripts .. "/../../../../../data/zasele.yaml",
    scripts .. "/../../../../../../data/zasele.yaml",
    scripts .. "/../game-data/zasele.yaml",
  }
  for _, path in ipairs(candidates) do
    local doc = dr.yaml.load(path)
    if type(doc) == "table" then
      local keep, trash = material_words(doc.keep), material_words(doc.trash)
      if #keep == 0 then error("zasele: the keep list in " .. path .. " is empty", 0) end
      log("keep list: " .. #keep .. " materials, trash list: " .. #trash .. " materials, from " .. path)
      return keep, trash
    end
  end
  error("zasele: data/zasele.yaml not found (looked beside the scripts and in game-data)", 0)
end

---------------------------------------------------------------------------
-- Small helpers.
---------------------------------------------------------------------------
local function room_title()
  return tostring((dr.field("room") or {}).title or "")
end
local function room_players()
  return tostring((dr.field("room") or {}).players or "")
end
local function zasele_here()
  local room = dr.field("room") or {}
  for _, npc in ipairs(room.npc_roster or {}) do
    if has(npc.display_name or "", "zasele") or has(npc.noun or "", "zasele") then return true end
  end
  return false
end
local function player_here(name)
  return has(room_players(), name)
end

-- .gka (Brachius 2026-11-01): zasele never stops mid-piece or mid-errand; the
-- graceful check is held for the whole run and let through only here, at
-- safe points (between pieces, at the Crossing dock, after the sacks).
local GKA_PREFIX = "ZASELE_GKA:"
local function gka_point(where)
  local ok, err = pcall(support.with_graceful_checkpoints, support.graceful_checkpoint)
  if not ok and support.graceful_stop_error(err) then error(GKA_PREFIX .. where, 0) end
  if not ok then error(err, 0) end
end

-- support.command with the index of the matched pattern, or nil on no match.
local function ask(command, patterns, timeout_ms)
  local result = support.command(command, patterns, { timeout_ms = timeout_ms or 15000 })
  if result.reason ~= "match" then return nil, result end
  return result.pattern_index, result
end
local function stop(what, result)
  local seen = {}
  for _, line in ipairs((result and result.lines) or {}) do seen[#seen + 1] = "  | " .. tostring(line) end
  error("zasele: " .. what .. " got no known answer (" .. tostring(result and result.reason)
        .. "). Lines seen:\n" .. table.concat(seen, "\n"), 0)
end
-- A teardrinker bursting nearby can put a shard in hand ("You reflexively
-- grab one of the shards that were hurtling right at your face", Brachius
-- 2026-11-07); it filled the right hand and the leather order stopped. A
-- shard is dropped; nothing else in hand is touched (Brachius 2026-11-09).
local function drop_shards()
  local hands = dr.hands() or {}
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side] or {}
    if not hand.empty and lower(hand.noun) == "shard" then
      local index, result = ask("drop my shard", { "(?i)You drop", "(?i)What were you referring" })
      if index ~= 1 then stop("drop my shard", result) end
      log("a shard was in hand: dropped " .. tostring(hand.text or "it"))
    end
  end
end
-- The shared read every script uses (dr.commands.read): line by line, it
-- ends on the prompt AFTER the character's own first line, so another
-- player's line and prompt first never end it (Jang and Brachius
-- 2026-11-02), and no known line in 15 s is a loud stop with the lines.
local function read_own(command, start)
  local result = dr.commands.read(command, start, { maximum_diagnostic_lines = 200 })
  return result.lines or {}, result
end

---------------------------------------------------------------------------
-- The lighthouse class (Brachius 2026-10-11; lib/71-zasele-teaching.lua): the
-- Teacher invites the students present, the first listener opens the
-- class, everyone else listens on the "class open" note. Notes between
-- the scripts (pouches to Jang, students to the teacher, class open and
-- closed) all arrive through one mailbox, read here and routed.
---------------------------------------------------------------------------
local function at_lighthouse()
  return tonumber((dr.field("room") or {}).number) == ROOMS.craft_room
end
local teaching = dr.zasele_teaching.new({
  me = me,
  teacher = tostring(setting("activities.zasele_teacher", "Brachius") or ""),
  skills = setting("activities.zasele_teach_skill", { "Locksmithing" }),
  ask = ask, player_here = player_here, at_lighthouse = at_lighthouse,
  send = function(name, text)
    local sent = dr.workflow.send(name, text, { ttl_ms = 600000, script = "zasele" })
    return type(sent) == "table" and sent.sent == true
  end,
  log = log, stop = stop,
})
-- Jang's record of zasele handoff notes, per giver (the Master Train
-- handoff's start/ready pair): who sent it is the note's sender.
local handoff_flags = {}
local function handoff_note(message, text)
  local giver = tostring((message.source_owner or {}).character_id or "")
  if giver == "" or not dr.match("^[A-Za-z][A-Za-z'-]*$", giver) then return end
  if text == "zasele handoff start" then
    handoff_flags[giver] = { start = true, ready = false }
  elseif text == "zasele handoff ready" then
    handoff_flags[giver] = handoff_flags[giver] or { start = true }
    handoff_flags[giver].ready = true
  elseif text == "zasele handoff off" then
    handoff_flags[giver] = nil
  end
end
local function route_note(message)
  local text = tostring(message.text or "")
  if not teaching:note(text) then handoff_note(message, text) end
end
local function read_notes()
  for _, message in ipairs(dr.workflow.drain() or {}) do route_note(message) end
end
-- Jang waiting in the handoff room: the next note, or up to `ms` of quiet.
local function wait_note(ms)
  local message = dr.workflow.receive({ timeout_ms = ms })
  if type(message) == "table" and message.reason == "message" then route_note(message) end
end
-- The pouch handoff point (set with the pouch code further down).
local pouch_point
-- At every gap between this script's own commands.
local function teach_tick()
  teaching:news()
  read_notes()
  teaching:act()
end
-- Every trip ends by reading the class news (Brachius 2026-11-06): the class can
-- end with the teacher out on an errand, and the students should hear it then,
-- not when he is back at the lighthouse. No game command goes out here.
local function walk(room, label)
  support.walk(room, label)
  drop_shards()
  teaching:news()
  read_notes()
end

-- A move on the island (not on the travel map): one direction, then wait
-- for the new room to arrive; a refusal line ends it early.
local function step(direction)
  dr.wait_roundtime()
  local result = dr.command(direction, { "(?i)You can't go there|^What were you referring" },
                            { complete_on_room = true, timeout_ms = 20000 })
  if result.reason == "match" then
    error("zasele: '" .. direction .. "' is not a way out of [" .. room_title() .. "]", 0)
  elseif result.reason ~= "room" then
    stop("move '" .. direction .. "'", result)
  end
  dr.wait_roundtime()
end

-- A move of the search for Zasele, Brachius's own MOVE labels (2026-11-04): one
-- wait on the room text itself, her name or the end of the room. A line about
-- someone arriving has neither word and cannot end it. True when she is here.
local function search_step(direction)
  dr.wait_roundtime()
  local result = dr.command(direction, { "Seamstress Zasele", "Obvious paths:", "Obvious exits:",
                                         "(?i)You can't go there|^What were you referring" },
                            { scope = "line", timeout_ms = 20000, maximum_diagnostic_lines = 200 })
  if result.reason ~= "match" then stop("move '" .. direction .. "'", result) end
  if result.pattern_index == 4 then
    error("zasele: '" .. direction .. "' is not a way out of [" .. room_title() .. "]", 0)
  end
  dr.wait_roundtime()
  return result.pattern_index == 1
end

---------------------------------------------------------------------------
-- Crossing side: bank, shops, tickets.
---------------------------------------------------------------------------
local function bank(platinum)
  walk(ROOMS.money_changer, "the money-changer")
  support.command("exchange all lirums for kronars")
  support.command("exchange all dokoras for kronars")
  walk(ROOMS.bank_teller, "the bank teller")
  dr.money.top_up_platinum(platinum)
end

---------------------------------------------------------------------------
-- Two tool sets (Brachius 2026-11-16): the first set where it is configured
-- (tied to its belt, or in the crafting bag), the second in the second
-- cycle tool container (Events tab). Tools are never bare-stowed: a belt
-- tool ties back to its belt, every other tool is put in its own set's
-- container by name. An empty field = one set, as before.
-- Six loops on the first set (Brachius 2026-11-24: the duffel tools are slower,
-- and damage changes nothing until a tool is nearly destroyed; Brachius
-- 2026-11-25: ten was too many, Braxa's sewing needles were "far too
-- damaged" on the last strap of the tenth loop): each tool is the first
-- set's unless the first set's copy is at Catrox. After six loops worked
-- with the first set, its tools go to Catrox and the duffel set works
-- until they are back. Every Catrox stop hands in the waiting tickets; one
-- Catrox has not finished is kept for the next stop, never waited on. The
-- stop where the first set comes home leaves the duffel's tools, which
-- have the next loops to be ready. The first set never goes in while the
-- duffel's tickets are still out, so one copy of every tool is always home
-- and the tickets are only ever one set's. A first-set tool the game calls
-- far too damaged goes back mid-piece, the duffel's copy takes over, and
-- the next stop leaves the first set at Catrox whatever the loop count.
-- After a start the script does not know which first-set tools are at
-- Catrox until a stop settles it: a tool comes from the first set when it
-- is there, from the second container when not, and a tool already in hand
-- is the first set's when a ticket is in the second container or the
-- second container has its own copy. A start counts the six loops afresh.
---------------------------------------------------------------------------
local second_container = tostring(setting("activities.zasele_second_tool_container", "duffel bag") or "")
local REPAIR_TOOLS = { "sewing needles", "knitting needles", "scissors" }
local CRAFT_TOOLS = { sew = { "sewing needles", "scissors" }, knit = { "knitting needles" } }
local FIRST_SET_LOOPS = 6
local in_use = {}        -- tool -> true (second set) / false (first set) for this task
local away_first = {}    -- first-set tools at Catrox
local stops_known = false -- false until a stop settles which first-set tools are away
local first_loops = 0    -- loops worked with the first set since it came home
local worn_first = false -- a first-set tool was far too damaged: it goes in at the next stop

local function tool_container(second) return second and second_container or bag end

local function has_ticket(container)
  local command = "tap catrox ticket in my " .. container
  local index, result = ask(command, { "(?i)You tap", "(?i)I could not find|What were you referring" })
  if index == nil then stop(command, result) end
  return index == 1
end

local function set_name(second) return second and ("tools in the " .. second_container) or "first tool set" end

local function choose_set(task)
  if second_container == "" then return end
  local tools = CRAFT_TOOLS[task.craft] or {}
  if not stops_known then
    log("working with the first tool set where it is home (not yet known which tools are at Catrox)")
    return
  end
  for _, tool in ipairs(tools) do in_use[tool] = away_first[tool] == true end
  log("working with the " .. set_name(in_use[tools[1]] == true))
end

-- A tool in hand after a start: which set it belongs to.
local function resolve_in_hand(tool)
  local second
  if has_ticket(second_container) then
    second = false
  else
    local command = "tap my " .. tool .. " in my " .. second_container
    local index, result = ask(command, { "(?i)You tap", "(?i)I could not find|What were you referring" })
    if index == nil then stop(command, result) end
    second = index ~= 1
  end
  in_use[tool] = second
  log("the " .. tool .. " in hand belong to the " .. set_name(second))
  return second
end

local get_tool_from
-- skip_missing: false back when the tool is not there (the Catrox drop-off);
-- otherwise a missing tool stops loudly, naming where it was looked for.
local function get_tool(tool, skip_missing, second)
  if second == nil and second_container ~= "" then
    second = in_use[tool]
    if second == nil then
      if crafting.in_hands(tool) then resolve_in_hand(tool); return true end
      -- First this run: the first set's copy when it is home.
      if get_tool_from(tool, true, false) then
        in_use[tool] = false
        return true
      end
      in_use[tool] = true
      log("the first set's " .. tool .. " are not home: working with the ones in the " .. second_container)
      return get_tool_from(tool, skip_missing, true)
    end
  end
  return get_tool_from(tool, skip_missing, second == true)
end

get_tool_from = function(tool, skip_missing, second)
  if crafting.in_hands(tool) then return true end
  local belt_name = (not second) and crafting.belt_for_tool(tool) or nil
  local command = belt_name and ("untie my " .. tool .. " from my " .. belt_name)
    or ("get my " .. tool .. " from my " .. tool_container(second))
  local index, result = ask(command, {
    "(?i)^You (?:get|remove|untie|pick up)|^You are already", "(?i)What were you referring|^Untie what|I could not find",
  })
  if index == 1 then return true end
  if index == 2 and skip_missing then return false end
  if index == 2 then
    error("zasele: no " .. tool .. " " .. (belt_name and ("on the " .. belt_name) or ("in the " .. tool_container(second)))
          .. " ('" .. command .. "')", 0)
  end
  stop(command, result)
end

local function put_tool(tool, second)
  if second == nil and second_container ~= "" then
    second = in_use[tool]
    if second == nil then second = resolve_in_hand(tool) end
  end
  second = second == true
  if not second and crafting.belt_for_tool(tool) then return crafting.stow_crafting_item(tool, belt) end
  local command = "put my " .. tool .. " in my " .. tool_container(second)
  local index, result = ask(command, { "(?i)You put|You tuck", "(?i)What were you referring" })
  if index == nil then stop(command, result) end
  return true
end

-- The game's answer when a tool in hand is worn out (Braxa 2026-11-25:
-- "The sewing needles is far too damaged to be used for that.").
local WORN = "(?i)^The .+ (?:is|are) far too damaged to be used"

-- A tool in hand the game called far too damaged. With two sets, a
-- first-set tool goes back to its place, the second container's copy is
-- taken in hand for the rest of the task, and the next stop leaves the
-- first set at Catrox. A second-set tool, or one set only, stops loudly.
local function swap_worn(tool, result)
  local said = tostring(result and result.text or "")
  if second_container ~= "" and in_use[tool] == nil then resolve_in_hand(tool) end
  if second_container == "" or in_use[tool] == true then
    error("zasele: the " .. tool .. " are far too damaged to use; take them to Catrox (" .. said .. ")", 0)
  end
  put_tool(tool)
  in_use[tool] = true
  worn_first = true
  log("the first set's " .. tool .. " are far too damaged: working with the ones in the " .. second_container
      .. "; the first set goes to Catrox at the next stop")
  get_tool(tool)
end

-- Buying, taskz* step for step. ORDER N twice is one purchase (the first
-- shows the price; crafting.order_item sends both), so "put order 8" x4 +
-- combine = two pieces into one pile, then one purchase and a combine each
-- time until the total for the task count. Counts outside 5..8 have no
-- buying step in taskz*, so they stop here.
local PURCHASES = {
  rope    = { [5] = 2, [6] = 3, [7] = 3, [8] = 4 },   -- taskzcloth FIVEROPE..EIGHTROPE
  -- One purchase = one "order 8" pair (price, then buy): FIVENETTING has
  -- five pairs. The first port counted one short (Brachius 2026-11-01: six
  -- netting ran out on the sixth piece).
  netting = { [5] = 5, [6] = 6, [7] = 7, [8] = 8 },   -- taskzcloth FIVENETTING..EIGHTNETTING
  strap   = { [5] = 3, [6] = 3, [7] = 4, [8] = 4 },   -- taskzleather FIVESTRAP..EIGHTSTRAP
}
local function buy_pile(material, purchases, combine_command, stow_command)
  walk(ROOMS.materials_shop, "the outfitting materials shop")
  local function purchase()
    if not crafting.order_item(ROOMS.materials_shop, ORDER[material]) then
      error("zasele: could not buy " .. MATERIAL[material] .. " (order " .. ORDER[material] .. ")", 0)
    end
  end
  local function combine()
    local index, result = ask(combine_command, { "(?i)You combine", "(?i)What were|must be holding|too large|already" })
    if index ~= 1 then stop(combine_command, result) end
  end
  purchase(); purchase(); combine()
  for _ = 3, purchases do purchase(); combine() end
  support.command(stow_command, { "(?i)You put", "(?i)What were|closed" })
end

-- taskz* GETCRAFTGOLD + the count label: once, when the task starts.
local function buy_task_material(task)
  local purchases = (PURCHASES[task.item] or {})[task.count]
  if not purchases then
    error("zasele: taskz* has no buying step for " .. task.count .. " x " .. task.item, 0)
  end
  bank(5)
  buy_pile(task.material, purchases,
           "combine my " .. task.material .. " with my " .. task.material,
           "put my " .. MATERIAL[task.material] .. " in my " .. bag)
end

-- Crafting at Zasele (Brachius 2026-11-01): when the instructions run out, the
-- rest are made where she stands. A buy from there crosses to the Crossing
-- first and comes back to her, not to the lighthouse. The island helpers
-- fill `away` in once they exist.
local at_zasele = false
local away = {}
local function before_buying() if at_zasele then away.leave() end end
local function back_to_work()
  if at_zasele then away.back() else walk(ROOMS.craft_room, "the lighthouse") end
end

-- taskzknit NOYARN: both hands stowed, four purchases, back to the lighthouse.
local function buy_yarn()
  if crafting.in_hands("knitting needles") then put_tool("knitting needles") end
  support.empty_hands()
  before_buying()
  buy_pile("yarn", 4, "combine", "stow my yarn")
  back_to_work()
end

-- Before a knitting task's pieces (Brachius 2026-11-02): an outfit takes 12
-- yards (a pile is four purchases of 100 yards, and it made 33 outfits
-- for Tirax and Alaint). Too little for what is still to make, or none:
-- the old yarn is dropped and a fresh pile bought.
local YARDS_PER_OUTFIT = 12
local function check_yarn(pieces)
  if pieces <= 0 then return end
  local got = ask("get yarn from my " .. bag, { "(?i)You get", "(?i)What were you referring" })
  if got == 1 then
    local index, result = ask("count my yarn", { "(?i)You count out \\d+ yards" })
    if index == nil then stop("count my yarn", result) end
    local caps = dr.captures("(?i)You count out (\\d+) yards", tostring(result.text or ""))
    local yards = tonumber(caps and caps[2]) or 0
    if yards >= YARDS_PER_OUTFIT * pieces then
      support.command("put my yarn in my " .. bag, { "(?i)You put", "(?i)What were" })
      return
    end
    log(yards .. " yards of yarn will not make " .. pieces .. " outfits (" .. YARDS_PER_OUTFIT .. " each): dropping it for a fresh pile")
    support.command("drop my yarn", { "(?i)You drop", "(?i)What were" })
  else
    log("no yarn in the " .. bag .. ": buying a pile")
  end
  buy_yarn()
end

-- A fresh sewing task, at the shop after the cloth (Brachius 2026-11-02): a
-- spare thread in the bag, or one bought (item 6, 100 yards).
local function check_thread()
  local index, result = ask("tap thread in my " .. bag, { "(?i)You tap", "(?i)I could not find|What were you referring" })
  if index == 1 then return end
  if index == nil then stop("tap thread in my " .. bag, result) end
  log("no spare thread in the " .. bag .. ": buying one")
  walk(ROOMS.materials_shop, "the outfitting materials shop")
  if not crafting.order_item(ROOMS.materials_shop, ORDER.thread) then
    error("zasele: could not buy thread (order " .. ORDER.thread .. ")", 0)
  end
  support.command("put my thread in my " .. bag, { "(?i)You put", "(?i)What were" })
end

-- taskz* BUYTHREAD: the cloth stowed, the needles on the belt, four
-- purchases, back to the lighthouse, the needles back in hand.
local function buy_thread(noun)
  support.command("stow " .. noun, { "(?i)You put|You pick up", "(?i)What were|I could not find|^Stow what" })
  put_tool("sewing needles")
  before_buying()
  buy_pile("thread", 4, "combine my thread with my thread", "stow my thread")
  back_to_work()
  get_tool("sewing needles")
end

-- What Catrox handed back, by the hand's own words.
local function returned_tool(text)
  if has(text, "knitting") then return "knitting needles" end
  if has(text, "sewing") then return "sewing needles" end
  if has(text, "scissors") then return "scissors" end
  return nil
end

-- The tickets in one set's container: each tool comes back to that set.
-- no_wait (the loop's two-set stop): a ticket Catrox has not finished goes
-- back in the container for the next stop. Returns "none" (no tickets),
-- "all" (every one collected) or "pending" (some still at Catrox).
local function collect_tickets(second, no_wait)
  local container = tool_container(second)
  local first = ask("get catrox ticket from my " .. container, { "(?i)You get", "(?i)What were you referring" })
  if first ~= 1 then return "none" end
  walk(ROOMS.catrox, "Catrox's forge")
  for _ = 1, 60 do
    local command = "give my ticket to catrox"
    local index, result = ask(command, {
      "(?i)handed back", "(?i)almost done|isn't gonna be done", "(?i)What were you referring|Give what",
      "(?i)You don't need to specify the object",
    })
    if index == 4 then
      -- Brachius 2026-11-07: the game sometimes refuses the named give; the
      -- ticket is still in the right hand, and "give catrox" hands it over.
      command = "give catrox"
      index, result = ask(command, {
        "(?i)handed back", "(?i)almost done|isn't gonna be done", "(?i)What were you referring|Give what",
      })
    end
    if index == 1 then
      local text = tostring(result.text or "")
      local hands = dr.hands()
      for _, side in ipairs({ "left", "right" }) do
        local hand = hands[side]
        if not hand.empty and lower(hand.noun) ~= "ticket" then
          local tool = returned_tool(hand.text or "") or returned_tool(text)
          if tool then
            put_tool(tool, second)
          else
            support.command("put my " .. tostring(hand.noun) .. " in my " .. container, { "(?i)You put", "(?i)What were" })
          end
        end
      end
      if ask("get catrox ticket from my " .. container, { "(?i)You get", "(?i)What were you referring" }) ~= 1 then return "all" end
    elseif index == 2 and no_wait then
      support.command("put my ticket in my " .. container, { "(?i)You put", "(?i)What were" })
      log("the " .. set_name(second) .. " at Catrox are not ready yet; the ticket waits for the next stop")
      return "pending"
    elseif index == 2 then
      dr.wait_ms(5000)
    else
      stop(command, result)
    end
  end
  error("zasele: Catrox never finished the repairs (60 tries)", 0)
end

-- The three tools the short sewing and the knitting actually wear go to
-- Catrox (zastask TOREPAIR minus the awl, yardstick and slickstone, which
-- are never used now; Brachius 2026-09-23). Tools he won't take ("isn't
-- broken") go straight back.
-- Every ticket in both containers (startup, .gkaz, and the one-set loop).
local function pickup_tickets()
  collect_tickets(false)
  if second_container ~= "" then collect_tickets(true) end
end

-- One tool handed to Catrox from one set: true when he kept it (its ticket
-- goes in that set's container), false when it needed nothing or was not there.
local function drop_tool(tool, second)
  if not get_tool(tool, true, second) then return false end
  local index = ask("give catrox", {
    "(?i)Just give it to me again|will cost", "(?i)isn't broken|not repair|isn't a scratch", "(?i)Give what|What were",
  })
  if index == 1 then
    local ticket = ask("give catrox", { "(?i)repair ticket", "(?i)Give what|don't have enough" })
    if ticket ~= 1 then error("zasele: Catrox did not take the " .. tool, 0) end
    support.command("put my ticket in my " .. tool_container(second), { "(?i)You put", "(?i)What were" })
    return true
  end
  put_tool(tool, second)
  return false
end

-- One set's three tools to Catrox; the names of those he kept.
local function drop_set(second)
  local kept = {}
  for _, tool in ipairs(REPAIR_TOOLS) do
    if drop_tool(tool, second) then kept[#kept + 1] = tool end
  end
  return kept
end

-- The Catrox stop before the island. One set: every tool is left there.
-- Two sets: the waiting tickets are handed in (an unfinished one waits for
-- the next stop), then the first set goes in after six loops on it (or
-- after one of its tools was far too damaged), or the duffel's tools go in
-- when the first set has just come home. By hand
-- (.zasele repair): the tickets, then the first set goes in.
local function repair_tools(by_hand)
  support.empty_hands()
  bank(3)
  walk(ROOMS.catrox, "Catrox's forge")
  if second_container == "" then
    for _, tool in ipairs(REPAIR_TOOLS) do drop_tool(tool, false) end
    log("tools dropped at Catrox; the loop picks the tickets up on its next pass")
    return
  end
  local first_back = collect_tickets(false, true)
  local second_back = collect_tickets(true, true)
  if first_back ~= "pending" then
    away_first = {}
    stops_known = true
  end
  local worked_first = false
  for _, second in pairs(in_use) do if second == false then worked_first = true end end
  if worked_first then first_loops = first_loops + 1 end
  in_use = {}
  local first_home = stops_known
  for _ in pairs(away_first) do first_home = false end
  if first_back == "all" then
    first_loops = 0
    local kept = drop_set(true)
    log("the first tool set is home; left at Catrox from the " .. second_container .. ": "
        .. (#kept > 0 and table.concat(kept, ", ") or "nothing (none needed it)"))
  elseif first_home and second_back ~= "pending" and (by_hand or worn_first or first_loops >= FIRST_SET_LOOPS) then
    first_loops = 0
    worn_first = false
    local kept = drop_set(false)
    for _, tool in ipairs(kept) do away_first[tool] = true end
    log("the first tool set left at Catrox: " .. (#kept > 0 and table.concat(kept, ", ") or "nothing (none needed it)")
        .. "; the tools in the " .. second_container .. " work until it is back")
  elseif first_home then
    log("loops on the first tool set: " .. first_loops .. " of " .. FIRST_SET_LOOPS
        .. (second_back == "pending" and ("; the " .. second_container .. "'s tools are still at Catrox") or ""))
  else
    log("the first tool set is still at Catrox; the tools in the " .. second_container .. " work another loop")
  end
end

---------------------------------------------------------------------------
-- TASK: what Zasele wants and how many.
---------------------------------------------------------------------------
-- The journal's own first line starts the read, so another player's
-- line and its prompt never end it early (Alaint 2026-11-01: "Larasa
-- works her way into..." arrived first and read as "no task").
local TASK_START = "^(?:You look in your task journal|You are not currently on a task)"
local function read_task()
  local result = dr.commands.read("task", TASK_START)
  local task, count, started, returned = nil, nil, false, nil
  for _, line in ipairs(result.lines or {}) do
    started = started or dr.match(TASK_START, tostring(line))
    if started then
      for _, candidate in ipairs(TASKS) do
        if has(line, candidate.line) then task = candidate end
      end
      local caps = dr.captures("(\\d+) would suffice", tostring(line))
      if caps then count = tonumber(caps[2]) end
      -- A turn-in that stopped partway: "So far, you have returned 3".
      local back = dr.captures("you have returned (\\d+)", tostring(line))
      if back then returned = tonumber(back[2]) end
    end
  end
  if not task then return nil end
  return { item = task.item, finished = task.finished or task.item, material = task.material,
           craft = task.craft, count = count or 1, returned = returned or 0 }
end

local ORDINALS = { "first", "second", "third", "fourth", "fifth", "sixth",
                   "seventh", "eighth", "ninth", "tenth", "eleventh", "twelfth" }
-- Finished pieces in the bag, and the ordinal of an UNFINISHED one ("You
-- tap some unfinished burlap reinforced netting", a stop mid-piece that
-- stowed it, Brachius 2026-11-01): never counted as made, finished first.
local function count_made(item)
  local made, unfinished = 0, nil
  for _, ordinal in ipairs(ORDINALS) do
    local index = ask("tap " .. ordinal .. " " .. item .. " in my " .. bag,
      { "(?i)You tap .*unfinished", "(?i)You tap", "(?i)What were you referring|I could not find" })
    if index == 1 then unfinished = unfinished or ordinal
    elseif index == 2 then made = made + 1
    else break end
  end
  return made, unfinished
end

---------------------------------------------------------------------------
-- Making one piece.
---------------------------------------------------------------------------
-- taskz* STARTBOOK..TOUCHBRACER. No instructions in the backpack is
-- TASKDONE (back to the task loop); returns false for that.
local cube = tostring(setting("crafting.cube_armor_piece", "") or "")
-- The last item of a task gets no cube touch (Brachius 2026-11-24): the boost
-- would run on into the trip between tasks; the next task's first item
-- takes it instead.
local last_item = false
local function study_instructions()
  local index, result = ask("get instructions from my " .. bag, { "(?i)You get", "(?i)What were you referring" })
  if index ~= 1 then return false end
  for _ = 1, 3 do
    index, result = ask("study my instructions", { "(?i)Roundtime", "(?i)proceed\\.\\]|Study them again", "(?i)What were" })
    if index == 1 then break end
    if index == nil then stop("study my instructions", result) end
  end
  dr.wait_roundtime()
  support.command("put my instructions in my " .. bag, { "(?i)You put", "(?i)What were" })
  if cube ~= "" and not last_item then
    support.command("touch my " .. cube, {
      "^Warm vapor swirls around your head in a misty halo",
      "^A thin cloud of vapor manifests with no particular effect\\.",
      "^Touch what",
      "^You reach out and touch",
    })
    dr.wait_roundtime()
  end
  return true
end

-- True when either hand holds something whose name has `words`.
local function holding(words)
  local hands = dr.hands() or {}
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side] or {}
    if not hand.empty and has(hand.text or "", words) then return true end
  end
  return false
end

local function get_material(material)
  local index = ask("get " .. MATERIAL[material] .. " from my " .. bag, { "(?i)You get", "(?i)What were you referring" })
  if index ~= 1 then
    -- Short only after a restart mid-task (a half-made piece took this
    -- piece's share, Brachius 2026-11-01): two more lots, back, carry on.
    -- A fresh task still buys its full taskz* count up front.
    log("no " .. MATERIAL[material] .. " left in the " .. bag .. " (a restart mid-task): buying two more lots")
    before_buying()
    bank(5)
    buy_pile(material, 2, "combine my " .. material .. " with my " .. material,
             "put my " .. MATERIAL[material] .. " in my " .. bag)
    back_to_work()
    index = ask("get " .. MATERIAL[material] .. " from my " .. bag, { "(?i)You get", "(?i)What were you referring" })
    if index ~= 1 then
      error("zasele: still no " .. material .. " after buying more", 0)
    end
  end
end

-- resume = the piece is already cut and in hand (a restart mid-piece,
-- Brachius 2026-11-01): straight to the needles.
local function sew_one(task, resume)
  local noun = task.material
  if not resume then
    if not study_instructions() then return false end
    get_material(task.material)
    get_tool("scissors")
    local index, result
    for _ = 1, 2 do
      index, result = ask("cut my " .. noun .. " with my scissors", {
        "(?i)Roundtime", "(?i)need a larger amount", "(?i)must be holding|What were", WORN,
      })
      if index ~= 4 then break end
      swap_worn("scissors", result)
    end
    if index == 2 then
      -- taskz* MORECLOTH: the buying step is wrong; the leather one ties the
      -- scissors back first.
      if noun == "leather" then put_tool("scissors") end
      error("zasele: didn't buy enough " .. noun .. " (taskz* MORECLOTH: the buying step is wrong, fix the script)", 0)
    elseif index ~= 1 then
      stop("cut my " .. noun, result)
    end
    dr.wait_roundtime()
    put_tool("scissors")
  elseif holding("scissors") then
    put_tool("scissors")
  end
  if not holding("sewing needles") then get_tool("sewing needles") end
  -- taskzcloth PUSHNEEDLE, line for line: the result line always arrives
  -- before Roundtime (Brachius 2026-09-24), so the list alone decides.
  for _ = 1, 80 do
    teach_tick()
    local index, result = ask("push my " .. task.item .. " with my needles", {
      "(?i)Applying the final touches",
      "(?i)need to have thread|needles need to have thread",
      "(?i)You cannot figure out how to do that|cannot be repaired|not damaged enough",
      "(?i)Roundtime",
      "(?i)must be holding|What were you referring",
      WORN,
    })
    if index == 1 or index == 3 then break end
    if index == 6 then
      swap_worn("sewing needles", result)
    elseif index == 2 then
      -- taskz* GRETHREAD..GRETHREAD5: the piece down, thread from the
      -- backpack (BUYTHREAD when there is none), thread on, the piece back.
      support.command("stow my " .. task.item, { "(?i)You put", "(?i)What were" })
      local got = ask("get thread from my " .. bag, { "(?i)You get", "(?i)What were you referring" })
      if got ~= 1 then
        buy_thread(noun)
        if ask("get thread from my " .. bag, { "(?i)You get", "(?i)What were" }) ~= 1 then error("zasele: no thread after buying", 0) end
      end
      support.command("put my thread on my needle", { "(?i)carefully thread", "(?i)What were|already" })
      support.command("get " .. task.item .. " from my " .. bag, { "(?i)You get", "(?i)What were" })
    elseif index == 4 then
      dr.wait_roundtime()
    elseif index == nil then
      stop("push my " .. task.item, result)
    else
      error("zasele: the needles are not in hand: " .. tostring(result.text), 0)
    end
  end
  dr.wait_roundtime()
  put_tool("sewing needles")
  support.command("stow " .. noun, { "(?i)You put|You pick up", "(?i)What were|I could not find|^Stow what" })
  support.command("stow my " .. task.item, { "(?i)You put", "(?i)What were" })
  return true
end

-- Once per .zasele launch, knitting tasks only (Brachius 2026-11-01): a stop
-- mid-outfit can leave the work on needles stowed in the bag, where no tap
-- finds it, and the restart studied the last instructions away on a new
-- outfit (Tirax). One analyze: "both the needles and an unfinished" = work
-- on them, "must be cast to finish" = cast now. Empty needles go back.
-- Returns nil, "knit" or "cast".
local function needles_work()
  if not holding("knitting needles") then get_tool("knitting needles") end
  local index, result = ask("analyze my knitting needles", { "(?i)Roundtime" })
  if index == nil then stop("analyze my knitting needles", result) end
  dr.wait_roundtime()
  local text = table.concat(result.lines or {}, "\n")
  if not has(text, "You analyze both the needles and an unfinished") then
    put_tool("knitting needles")
    return nil
  end
  if has(text, "must be cast to finish") then return "cast" end
  return "knit"
end

-- resume = the knitting needles, work on them, are already in hand (a
-- restart mid-piece, Brachius 2026-11-01): yarn away, straight to the rows.
-- next_step "cast" = the start check said cast now.
local function knit_one(task, resume, next_step)
  if resume then
    if holding("yarn") then support.command("put my yarn in my " .. bag, { "(?i)You put", "(?i)What were" }) end
  elseif not study_instructions() then
    return false
  end
  local started = resume
  for _ = 1, resume and 0 or 3 do
    get_tool("knitting needles")
    local got = ask("get yarn from my " .. bag, { "(?i)You get", "(?i)What were you referring" })
    if got ~= 1 then
      -- NOYARN: buy, back, the cube touch, needles and yarn again.
      buy_yarn()
      if cube ~= "" then
        support.command("touch my " .. cube, {
          "^Warm vapor swirls around your head in a misty halo",
          "^A thin cloud of vapor manifests with no particular effect\\.",
          "^Touch what", "^You reach out and touch",
        })
        dr.wait_roundtime()
      end
      get_tool("knitting needles")
      if ask("get yarn from my " .. bag, { "(?i)You get", "(?i)What were you referring" }) ~= 1 then
        error("zasele: no yarn in the " .. bag .. " after buying", 0)
      end
    end
    local index, result = ask("knit my yarn with my needles", { "(?i)Roundtime", "(?i)larger amount", "(?i)must be holding|What were",
      "(?i)already knitting" })
    if index == 1 then started = true; break end
    if index == 4 then
      -- Tirax 2026-11-01: "You are already knitting an unfinished knitted
      -- wool outfit": the half-made one is on the needles; yarn back,
      -- straight to the rows.
      support.command("put my yarn in my " .. bag, { "(?i)You put", "(?i)What were" })
      started, resume = true, true
      break
    end
    if index == 2 then
      -- NOYARN2: the scrap dropped one room south, both hands stowed, buy,
      -- back, and round again from the needles.
      dr.wait_ms(1000)
      step("s")
      support.command("drop my yarn", { "(?i)You drop", "(?i)What were" })
      buy_yarn()
      if cube ~= "" then
        support.command("touch my " .. cube, {
          "^Warm vapor swirls around your head in a misty halo",
          "^A thin cloud of vapor manifests with no particular effect\\.",
          "^Touch what", "^You reach out and touch",
        })
        dr.wait_roundtime()
      end
    else
      stop("knit my yarn", result)
    end
  end
  if not started then error("zasele: knitting never started", 0) end
  dr.wait_roundtime()
  if not resume then support.command("put my yarn in my " .. bag, { "(?i)You put", "(?i)What were" }) end
  -- KNIT, THEN CAST (Brachius 2026-11-01): quality does not matter, so the
  -- turn and push suggestions are ignored; knit until the game says to
  -- cast off, cast once, done. The old loop switched to "push my needles"
  -- on a suggestion and kept pushing ("The needles doesn't appear
  -- suitable..."). Anything unknown stops. A knit refused with "doesn't
  -- appear suitable" (Tirax 2026-11-01, the outfit wanted casting) casts;
  -- a refused cast stops.
  local command, finished = next_step == "cast" and "cast my needles" or "knit my needles", false
  for _ = 1, 80 do
    teach_tick()
    local index, result = ask(command, {
      "(?i)Applying the final touches",
      "(?i)nearly complete and now must be cast off|needles must be cast to finish",
      "(?i)Roundtime",
      "(?i)must be holding|What were you referring",
      "(?i)doesn't appear suitable for working on",
      WORN,
    })
    -- The outfit is on the needles, so worn knitting needles cannot be
    -- swapped mid-piece: a loud stop.
    if index == 6 then
      error("zasele: the knitting needles are far too damaged to use, with the outfit on them; take them to Catrox ("
            .. tostring(result.text) .. ")", 0)
    end
    if index == 1 then finished = true; break
    elseif index == 2 then dr.wait_roundtime(); command = "cast my needles"
    elseif index == 3 then
      dr.wait_roundtime()
      if command == "cast my needles" then finished = true; break end
    elseif index == 5 then
      if command == "cast my needles" then stop(command, result) end
      command = "cast my needles"
    elseif index == nil then stop(command, result)
    else error("zasele: the knitting needles are not in hand: " .. tostring(result.text), 0) end
  end
  if not finished then error("zasele: eighty knits and the outfit is still not finished", 0) end
  dr.wait_roundtime()
  support.command("put my " .. task.item .. " in my " .. bag, { "(?i)You put", "(?i)What were" })
  put_tool("knitting needles")
  return true
end

-- Returns "done" when the pieces are made, or "handed" plus Zasele's loop
-- position when the instructions ran out and the rest were made at her
-- and handed in (Brachius 2026-11-01; the old "no instructions = task done"
-- went to the turn-in short).
-- needed = pieces still to hand in (the task's count less what was
-- already returned, Brachius 2026-11-01).
-- check_needles = the first round of this launch (Brachius 2026-11-01: once,
-- never again unless .zasele starts over).
local finish_at_zasele
local function make_pieces(task, made, needed, check_needles)
  needed = needed or task.count
  if made >= needed then return "done" end
  choose_set(task)
  local in_hand = (task.craft == "knit" and holding("knitting needles"))
    or (task.craft ~= "knit" and holding(task.finished))
  -- A full pile only for a fresh task; with pieces already handed in,
  -- get_material buys two lots if the bag runs short. A half-made piece in
  -- hand or in the bag means the pile was already bought (Jang 2026-11-16:
  -- the restart walked to the bank with the needles and netting in hand).
  if made == 0 and (task.returned or 0) == 0 and task.craft == "sew"
      and not in_hand and not task.unfinished then
    buy_task_material(task)
    check_thread()
  end
  if task.craft == "knit" then check_yarn(needed - made - (in_hand and 1 or 0)) end
  walk(ROOMS.craft_room, "the lighthouse")
  read_notes()
  teaching:arrived()
  local next_step
  if check_needles and task.craft == "knit" then
    next_step = needles_work()
    in_hand = next_step ~= nil
  end
  -- A restart mid-piece (Brachius 2026-11-01): the stop leaves the hands as
  -- they were, so the half-made piece is finished first, not abandoned.
  -- One stowed in the bag (an older stop) is taken back out by the
  -- ordinal its tap had.
  if not in_hand and task.unfinished and task.craft ~= "knit" then
    local got = ask("get " .. task.unfinished .. " " .. task.finished .. " from my " .. bag,
      { "(?i)You get", "(?i)What were you referring" })
    in_hand = got == 1 and holding(task.finished)
  end
  if in_hand then
    log("resuming the " .. task.item .. " in hand")
    if task.craft == "knit" then knit_one(task, true, next_step) else sew_one(task, true) end
    made = made + 1
    gka_point("after a finished " .. task.item)
  end
  while made < needed do
    teach_tick()
    log("making " .. task.item .. " " .. (made + 1) .. " of " .. needed)
    local piece
    last_item = made + 1 == needed
    if task.craft == "knit" then piece = knit_one(task) else piece = sew_one(task) end
    last_item = false
    if not piece then
      support.command("stow " .. task.material, { "(?i)You put|You pick up", "(?i)What were|I could not find|^Stow what" })
      log("no instructions left with " .. (needed - made) .. " " .. task.item .. " still to make: new ones from Zasele, the rest made at her")
      return "handed", finish_at_zasele(task, needed - made)
    end
    made = made + 1
    -- .gka stops here, between pieces, with everything put away.
    gka_point("after a finished " .. task.item)
    -- The pouch handoff too (Brachius 2026-11-02): between pieces, hands empty;
    -- back to the lighthouse after.
    if made < needed and pouch_point() then
      walk(ROOMS.craft_room, "the lighthouse")
      read_notes()
      teaching:arrived()
    end
  end
  return "done"
end

---------------------------------------------------------------------------
-- Andreshlew.
---------------------------------------------------------------------------
local function to_island()
  if has(room_title(), SOUTH_DOCK) then return end
  walk(ROOMS.crossing_dock, "the Crossing docks")
  local index, result = ask("whistle for dolphin transport", { "(?i)" .. SOUTH_DOCK, "(?i)What were|nothing happens|no dolphin" }, 90000)
  if index ~= 1 then stop("whistle for dolphin transport", result) end
  dr.wait_roundtime()
end

-- Travel to the South Dock: GrayDR knows the island rooms by title +
-- description (h-names, Brachius 2026-11-01). False, with the reason logged,
-- when travel cannot (a room it does not recognize).
local function walk_to_south_dock()
  local ok, why = pcall(walk, ROOMS.south_dock, "the South Dock")
  if ok and has(room_title(), SOUTH_DOCK) then return true end
  log("travel to the South Dock did not work from [" .. room_title() .. "]: " .. tostring(why))
  return false
end

local function to_crossing()
  if not has(room_title(), "Andreshlew") then return end
  if not has(room_title(), SOUTH_DOCK) and not walk_to_south_dock() then
    error("zasele: on Andreshlew but not at the South Dock ([" .. room_title() .. "]); walk there by hand and restart", 0)
  end
  local index, result = ask("go corral", { "(?i)" .. CROSSING_DOCK, "(?i)What were|You can't" }, 60000)
  if index ~= 1 then stop("go corral", result) end
  dr.wait_roundtime()
end

-- Walks the island loop until Zasele is in the room, starting after loop
-- position `from` (0 = the South Dock). Returns the position she was found
-- at so the walk can be finished from there.
local function find_zasele(from)
  if zasele_here() then return from or 0 end
  local position = from or 0
  if position == 0 and not has(room_title(), SOUTH_DOCK) then
    error("zasele: the search starts at the South Dock, not [" .. room_title() .. "]", 0)
  end
  for cycle = 1, 4 do
    for index = position + 1, #ISLAND_LOOP do
      if search_step(ISLAND_LOOP[index]) then return index end
    end
    if not has(room_title(), SOUTH_DOCK) then
      error("zasele: the island loop did not end at the South Dock but at [" .. room_title() .. "]", 0)
    end
    position = 0
    log("Zasele not found on loop " .. cycle .. "; going round again")
  end
  error("zasele: could not find Seamstress Zasele in four loops of the island", 0)
end

-- Back to the South Dock: the shortest way by travel; when travel cannot,
-- the rest of the loop from `position`, as before.
local function back_to_dock(position)
  if has(room_title(), SOUTH_DOCK) then return end
  local before = tostring((dr.field("room") or {}).description or "")
  if walk_to_south_dock() then return end
  -- The loop's moves only fit the room it left; a walk that failed partway
  -- has moved us off it.
  if tostring((dr.field("room") or {}).description or "") ~= before then
    error("zasele: travel to the South Dock stopped partway at [" .. room_title() .. "]; walk there by hand and restart", 0)
  end
  for index = position + 1, #ISLAND_LOOP do step(ISLAND_LOOP[index]) end
  if not has(room_title(), SOUTH_DOCK) then
    error("zasele: the island loop did not end at the South Dock but at [" .. room_title() .. "]", 0)
  end
end

local function get_task()
  for attempt = 1, 2000 do
    local index, result = ask("ask zasele for task", {
      "(?i)typing ACCEPT TASK", "(?i)I am sorry, you must wait", "(?i)if you agree",
      "(?i)To whom are you speaking|What were you referring",
      "(?i)You are already on a task",
      "(?i)You cannot do that while focusing on combat",
    }, 15000)
    if index == 6 then
      return "combat"
    elseif index == 5 then
      -- Alaint 2026-11-01: a task we missed. Back to the docks to make it.
      log("Zasele says we already have a task: back to make it")
      return
    elseif index == 1 then
      local accepted, second = ask("accept task", {
        "(?i)You can check your progress", "(?i)You have no offers", "(?i)don't have that much",
      })
      if accepted == 1 then
        support.command("put my instructions in my " .. bag, { "(?i)You put", "(?i)What were" })
        return
      elseif accepted == 2 then
        return "gone"
      elseif accepted == 3 then
        -- zastask BROKE goes to the island bank for 5 gold; Andreshlew is
        -- not on our map, so this stops instead.
        error("zasele: not enough coin to accept the task (zastask BROKE); withdraw 5 gold and restart", 0)
      elseif accepted == nil then
        stop("accept task", second)
      end
    elseif index == 3 then
      -- zastask ASK: "if you agree" asks again.
    elseif index == 2 then
      if attempt == 1 then log("Zasele's cooldown: asking again every 5 seconds") end
      dr.wait_ms(5000)
    elseif index == 4 then
      return "gone"
    else
      stop("ask zasele for task", result)
    end
  end
  error("zasele: Zasele never gave a task", 0)
end

-- Asks Zasele until she gives a task; returns where she was found. A
-- creature in melee blocks the ask ("You cannot do that while focusing on
-- combat!", Brachius 2026-11-09): back to the South Dock, 5 seconds there, then
-- find her and ask again. She wandered off: back to the dock, find her.
local function task_from_zasele(position)
  while true do
    local outcome = get_task()
    if outcome == "combat" then
      log("in combat at Zasele: back to the South Dock, 5 seconds, then ask again")
      back_to_dock(position)
      dr.wait_ms(5000)
      position = find_zasele(0)
    elseif outcome == "gone" then
      back_to_dock(position)
      position = find_zasele(0)
    else
      return position
    end
  end
end

local function turn_in(task)
  for _ = 1, 20 do
    drop_shards()
    local got = ask("get " .. task.finished .. " from my " .. bag, { "(?i)You get", "(?i)What were you referring" })
    if got ~= 1 then error("zasele: no " .. task.finished .. " left to hand in and no sack came", 0) end
    local command = "give my " .. task.finished .. " to zasele"
    local index, result = ask(command, {
      "(?i)hands you a woven sack", "(?i)more (?:are|is) needed", "(?i)trying to give|To whom|What were",
      "(?i)You don't need to specify the object",
    })
    if index == 4 then
      -- Dehaka 2026-11-02: the game refused the named give; the piece is
      -- still in the right hand, and "give zasele" hands it over.
      command = "give zasele"
      index, result = ask(command, {
        "(?i)hands you a woven sack", "(?i)more (?:are|is) needed", "(?i)trying to give|To whom|What were",
      })
    end
    if index == 1 then
      support.command("put my sack in my " .. bag, { "(?i)You put", "(?i)What were" })
      return true
    elseif index == 3 then
      support.empty_hands()
      return false
    elseif index == nil then
      stop(command, result)
    end
  end
  error("zasele: twenty pieces handed over and still no sack", 0)
end

-- A buy while crafting at Zasele: over to the Crossing, and back to her.
local zasele_position = 0
away.leave = to_crossing
away.back = function()
  to_island()
  zasele_position = find_zasele(0)
end

-- Out of instructions with pieces still to make (Brachius, Braxa, Dehaka
-- 2026-11-01: crashed restarts had studied uses away). Brachius: new
-- instructions from Zasele, the rest made standing at her, then handed
-- in; if she has moved on meanwhile, back to the South Dock and find her
-- again. Returns her loop position for the walk back to the dock.
finish_at_zasele = function(task, left)
  support.empty_hands()
  to_island()
  zasele_position = find_zasele(0)
  local given = false
  for _ = 1, 20 do
    local index, result = ask("ask zasele for instructions", {
      "(?i)handing you some .*instructions", "(?i)To whom are you speaking|What were you referring",
    })
    if index == 1 then given = true; break end
    if index == nil then stop("ask zasele for instructions", result) end
    back_to_dock(zasele_position)
    zasele_position = find_zasele(0)
  end
  if not given then error("zasele: Zasele kept moving off before she could be asked for instructions", 0) end
  support.command("put my instructions in my " .. bag, { "(?i)You put", "(?i)What were" })
  at_zasele = true
  for piece = 1, left do
    log("making " .. task.item .. " " .. piece .. " of " .. left .. " at Zasele")
    local made
    last_item = piece == left
    if task.craft == "knit" then made = knit_one(task) else made = sew_one(task) end
    last_item = false
    if not made then error("zasele: Zasele's new instructions are not in the " .. bag, 0) end
  end
  at_zasele = false
  while not turn_in(task) do back_to_dock(zasele_position); zasele_position = find_zasele(0) end
  return zasele_position
end

---------------------------------------------------------------------------
-- The sack: coins, gems, the material.
---------------------------------------------------------------------------
local keep_list, trash_list
local pouch_full_pending = false
local packet_gone = false

-- No deed packet in the bag, or the last one ran out (Brachius 2026-11-02):
-- the kept material stays in hand; over to the Crossing, 4 platinum from
-- the teller, a packet at 44003 (order 15), back to the Dock Extension.
local PACKET_SHOP, PACKET_ORDER = 44003, 15
local function buy_packet()
  log("no deed packet: buying one (room " .. PACKET_SHOP .. ", order " .. PACKET_ORDER .. ")")
  step("e")
  to_crossing()
  walk(ROOMS.bank_teller, "the bank teller")
  local drew, text = dr.money.withdraw("4 platinum")
  if not drew then error("zasele: could not withdraw 4 platinum for a deed packet: " .. tostring(text), 0) end
  walk(PACKET_SHOP, "the deed packet shop")
  if not crafting.order_item(PACKET_SHOP, PACKET_ORDER) then
    error("zasele: could not buy a deed packet (room " .. PACKET_SHOP .. ", order " .. PACKET_ORDER .. ")", 0)
  end
  to_island()
  step("w")
  if not has(room_title(), DOCK_EXTENSION) then
    error("zasele: west of the South Dock should be the Dock Extension, not [" .. room_title() .. "]", 0)
  end
  packet_gone = false
end

-- zastask NOGEMPOUCH: the case is empty, so back to the South Dock, corral
-- over, two pouches from the shop that sells the hunt pouch's color (the
-- Studio color, never the one in the old script), one into the case, one
-- in hand, whistle back, one west again to the sack.
local function buy_two_pouches()
  local shop, why = dr.services.pouch_shop_for(pouch_adjective, { town = "Crossing" })
  if not shop then error("zasele: no shop sells " .. pouch_adjective .. " pouches: " .. tostring(why), 0) end
  local clerk = shop.npc or (shop.npcs or {})[1] or "appraiser"
  local order = "ask " .. clerk .. " for " .. shop.ask .. " pouch"
  step("e")
  to_crossing()
  walk(shop.room, "the gem shop for " .. pouch_adjective .. " pouches")
  for round = 1, 2 do
    local bought, result = ask(order, { "(?i)hands you", "(?i)I could not find|Ask whom|not here|don't have enough" })
    if bought ~= 1 then stop(order, result) end
    if round == 1 then
      local stored, put = ask("put my " .. pouch .. " in my " .. spare_container, { "(?i)You put", "(?i)What were|closed|no room|too full" })
      if stored ~= 1 then stop("put my " .. pouch .. " in my " .. spare_container, put) end
    end
  end
  to_island()
  step("w")
end

-- zastask FULLGEMPOUCH..GOTGEMPOUCH: the full pouch off and into its
-- container, a spare out of the case (bought when the case is empty), the
-- new one worn; the sack loop then fills it and ties it.
-- The worn pouch is tied after the first gem of each run (it may be a
-- fresh untied one) and after every swap.
local tie_new_pouch = true
local function swap_full_pouch()
  if full_container == "" or spare_container == "" then
    error("zasele: the hunt gem pouch is full and the full/spare pouch containers are not set in the Studio", 0)
  end
  local removed, result = ask("remove my " .. pouch, { "(?i)^\\s*You remove", "(?i)What were|Remove what" })
  if removed ~= 1 then stop("remove my " .. pouch, result) end
  local stored, put = ask("put my " .. pouch .. " in my " .. full_container, { "(?i)^\\s*You put", "(?i)What were|closed|no room|too full" })
  if stored ~= 1 then stop("put my " .. pouch .. " in my " .. full_container, put) end
  local got, spare = ask("get " .. pouch .. " from my " .. spare_container, { "(?i)^\\s*You get", "(?i)^\\s*What were you referring" })
  if got == nil then stop("get " .. pouch .. " from my " .. spare_container, spare) end
  if got == 2 then buy_two_pouches() end
  local worn, wear = ask("wear my " .. pouch, { "(?i)^\\s*You attach", "(?i)What were|can't wear|Wear what" })
  if worn ~= 1 then stop("wear my " .. pouch, wear) end
  tie_new_pouch = true
  pouch_full_pending = true
  log("gem pouch full: a fresh " .. pouch .. " on, the full one "
      .. (me == jang and "is sold at the next handoff point" or ("goes to " .. jang)))
end

-- The material's own name: "In the woven sack you see a silversteel
-- nugget." -> "silversteel". The lists match that name exactly, case-free,
-- so "steel" never matches "silversteel" or the other way (Brachius 2026-11-01).
local function material_name(line)
  local shapes = {}
  for _, form in ipairs(FORMS) do shapes[#shapes + 1] = form .. "s?" end
  -- Size and shape words in front of the material are not part of its
  -- name ("some heavy felt cloth", "a huge orichalcum bar", "a log willow
  -- deed", "a large nickel nugget"), so one "felt" covers them all (Brachius
  -- 2026-11-01). Seen in sacks, plus Elanthipedia's size tables (metal
  -- tiny..colossal, stone pebble..boulder, wood stick..thick log, bone
  -- small/average/large). Up to two are skipped ("a small rock alabaster
  -- deed", "a thick log oak deed"); add new ones as the game shows them.
  local skipped = { "heavy", "fine", "thin", "average", "thick", "huge", "log", "large", "rock",
                    "boulder", "pebble", "limb", "branch",
                    "tiny", "small", "medium", "massive", "enormous", "immense", "gargantuan",
                    "gigantic", "colossal", "stone", "stick" }
  local size = "(?: (?:" .. table.concat(skipped, "|") .. "))?"
  local caps = dr.captures("(?i)you see (?:an?|some)" .. size .. size .. " (.+?) (?:" .. table.concat(shapes, "|")
                           .. ")\\.?\\s*$", tostring(line or ""))
  local name = caps and caps[2]
  if not name or name == "" then return nil end
  return lower(name)
end
-- One name, however the game spells it (Brachius 2026-11-05): a hyphen is a space,
-- skin, pelt and hide are one word, grey is gray. "black leucro" is
-- "black-leucro", "rat-pelt" is "rat-skin", "gray-scale" is "grey-scale". The
-- whole name must still match: "steel" never takes "blacksteel".
local SAME_WORD = { pelt = "skin", hide = "skin", grey = "gray" }
local function spelling(name)
  local text = lower(name)
  local words, start = {}, 1
  for index = 1, #text + 1 do
    local letter = string.sub(text, index, index)
    if letter == "" or letter == " " or letter == "-" then
      if index > start then
        local word = string.sub(text, start, index - 1)
        words[#words + 1] = SAME_WORD[word] or word
      end
      start = index + 1
    end
  end
  return table.concat(words, " ")
end
local function listed_material(list, name)
  local wanted = spelling(name)
  for _, word in ipairs(list) do
    if spelling(word) == wanted then return word end
  end
  return nil
end
local function form_of(line)
  for _, form in ipairs(FORMS) do
    if dr.match("(?i)\\b" .. form .. "s?\\b", line) then return form end
  end
  return nil
end

-- testsackauto GETMAT/DEED: after the material is out, "look in my sack"
-- must say "There is nothing in there." before the sack goes in the
-- barrel. Brachius's safeguard for the expensive materials: anything else stops.
local function sack_must_be_empty()
  local index, result = ask("look in my sack", { "(?i)^\\s*There is nothing in there", "(?i)^\\s*In the .* you see" })
  if index ~= 1 then
    error("zasele: the sack still holds something, not going in the barrel: " .. tostring(result and result.text), 0)
  end
end

-- The sack goes in the barrel only on the game's own "You drop ... in a
-- wide barrel"; anything else stops with the sack in hand.
local function sack_to_barrel()
  local index, result = ask("put my sack in wide barrel", { "(?i)^\\s*You (?:drop|put)", "(?i)What were|Put what" })
  if index ~= 1 then stop("put my sack in wide barrel", result) end
end

local function open_one_sack()
  -- "You pick up 9 bronze Dokoras." per pile, then "What were you
  -- referring to?" when none are left (every live sack, 2026-11-02). Up
  -- to twelve piles (four metals, three currencies); no answer = stop,
  -- never a sack with coins in it going on to the barrel.
  for _ = 1, 15 do
    local index, result = ask("get coin from my sack", { "(?i)^\\s*You (?:pick up|get)", "(?i)^\\s*What were you referring" })
    if index == nil then stop("get coin from my sack", result) end
    if index == 2 then break end
  end
  -- True when gems went into the pouch. The whole answer is read to its
  -- prompt: a pouch can fill up partway through a sack, and then "quickly
  -- fill it with 1 gem" is followed by "The pouch is too full to fit any
  -- more, and will need to be sold" with gems still in the sack; that
  -- pouch is swapped and the fill goes again (Dehaka 2026-11-02). A pouch
  -- already full says "too full to fit any more gems" alone. Only the
  -- character's own lines count, read from its own first line on, never
  -- another player's fill (Jang 2026-11-02). The game's answers, word for
  -- word from the live logs:
  --   "You open your black gem pouch and quickly fill it with 2 gems from
  --    your woven sack, closing it quickly."
  --   "You fill your purple gem pouch with 3 gems from your woven sack."
  --   "The pouch is too full to fit any more, and will need to be sold
  --    before using it again." (after a fill line, gems left in the sack)
  --   "The purple gem pouch is too full to fit any more gems!" (Braxa: a
  --    pouch already full, nothing went in)
  --   "There aren't any gems in the woven sack."
  local FULL = "(?i)^\\s*(?:Your .+|The .*pouch is) too full to fit any more"
  local function fill_pouch()
    local filled = false
    for _ = 1, 3 do
      local command = "fill my " .. pouch .. " with my sack"
      local lines, result = read_own(command,
        "(?i)^\\s*(?:You open your|You fill your|Your .+ too full to fit|The .*pouch is too full to fit"
        .. "|There aren't any gems|What were you referring)")
      local got, full, none = false, false, false
      for _, line in ipairs(lines) do
        line = tostring(line)
        if dr.match("(?i)^\\s*(?:You open your .+ quickly fill it|You fill your)", line) then got = true end
        if dr.match(FULL, line) then full = true end
        if dr.match("(?i)^\\s*There aren't any gems", line) then none = true end
      end
      if full then
        if got then filled = true end
        swap_full_pouch()
      elseif got then
        return true
      elseif none then
        return filled
      else
        stop(command, result)
      end
    end
    return filled
  end
  -- An untied pouch takes 60 or 70 gems before "too valuable to leave
  -- untied" (Brachius 2026-11-04), so that line is never waited for: ALWAYS tie
  -- the worn pouch after its first fill (first sack of a run, and every
  -- fresh pouch), then fill again for the rest (Brachius 2026-11-01). A sack
  -- with no gems leaves the tie for the next one.
  if fill_pouch() and tie_new_pouch then
    tie_new_pouch = false
    local tied, result = ask("tie my " .. pouch, { "(?i)^\\s*You tie up", "(?i)^\\s*The .+ has already been tied", "(?i)^\\s*What were",
                                                   "(?i)^\\s*Tie it off when it's empty" })
    if tied == 4 then
      -- The sack's last gems filled the old pouch and the fresh one is still
      -- empty: it is tied after its first gem, from the next sack.
      tie_new_pouch = true
    else
      if tied ~= 1 and tied ~= 2 then stop("tie my " .. pouch, result) end
      fill_pouch()
    end
  end
  -- Read from the character's own sack line on: a stranger's line and
  -- prompt first must never read as an empty sack and send a keep
  -- material to the barrel unopened (Jang 2026-11-02).
  local lines = read_own("look in my sack", "(?i)^\\s*(?:In the .*sack you see|There is nothing in there)")
  local contents = ""
  for _, line in ipairs(lines) do
    if dr.match("(?i)^\\s*In the .*sack you see", tostring(line)) then contents = tostring(line) end
  end
  -- A name not read, or on neither list = stop with the sack in hand
  -- (Brachius 2026-11-01).
  -- Dye of any colour ("some rust dye") goes in the barrel, no list
  -- needed (Brachius 2026-11-01).
  local dye = contents ~= "" and dr.match("(?i)you see (?:an?|some) .+ dyes?\\.?\\s*$", contents)
  local name = contents ~= "" and not dye and material_name(contents) or nil
  if contents ~= "" and not dye and not name then
    error("zasele: could not read the material name in the sack: " .. contents
          .. " Paste this line so the script can learn it.", 0)
  end
  local kept = name and listed_material(keep_list, name) or nil
  if name and not kept and not listed_material(trash_list, name) then
    error("zasele: unknown material in the sack: " .. name .. " (" .. contents
          .. ") Add it to keep or trash in data/zasele.yaml and restart.", 0)
  end
  local form = kept and form_of(contents) or nil
  if kept and form then
    log("keeping " .. kept .. " (" .. form .. ")")
    if form ~= "deed" then
      local out, taken = ask("get " .. form .. " from my woven sack", { "(?i)^\\s*You get", "(?i)What were" })
      if out ~= 1 then stop("get " .. form .. " from my woven sack", taken) end
      sack_must_be_empty()
      sack_to_barrel()
      local packet, packet_result = 2, nil
      if not packet_gone then
        packet, packet_result = ask("get packet from my " .. bag, { "(?i)^\\s*You get", "(?i)^\\s*What were you referring" })
        if packet == nil then stop("get packet from my " .. bag, packet_result) end
      end
      if packet ~= 1 then buy_packet() end
      dr.watch.reset("zasele-packet")
      local pushed, result = ask("push my " .. form .. " with my packet", { "(?i)You push", "(?i)I don't think pushing|What were" })
      if pushed ~= 1 then stop("push my " .. form .. " with my packet", result) end
      local watch = dr.watch.get("zasele-packet")
      if watch and watch.reason == "match" then
        packet_gone = true
        log("the deed packet is used up; buy a new one before the next kept sack")
      else
        local back, put = ask("put my packet in my " .. bag, { "(?i)^\\s*You put", "(?i)What were|closed|no room|too full" })
        if back ~= 1 then stop("put my packet in my " .. bag, put) end
      end
    else
      local out, taken = ask("get deed from my sack", { "(?i)^\\s*You get", "(?i)What were" })
      if out ~= 1 then stop("get deed from my sack", taken) end
      sack_must_be_empty()
      sack_to_barrel()
    end
    local stored = ask("put my deed in my " .. deed_container, { "(?i)You put", "(?i)closed", "(?i)What were|no room|too full" })
    if stored == 2 then error("zasele: the " .. deed_container .. " is closed; open it and restart", 0) end
    if stored ~= 1 then error("zasele: could not put the deed in the " .. deed_container, 0) end
  else
    if contents ~= "" then log("barrel: " .. contents) end
    sack_to_barrel()
  end
end

local function process_sacks()
  step("w")
  if not has(room_title(), DOCK_EXTENSION) then
    error("zasele: west of the South Dock should be the Dock Extension, not [" .. room_title() .. "]", 0)
  end
  -- Leftovers from this task (zastask DUMP*): instructions and spare
  -- material, FIRST, so a sack that stops the script can never leave old
  -- instructions for the next task to pick up (Alaint 2026-11-01).
  for _, junk in ipairs({ "instructions", "burlap cloth", "rat-pelt leather" }) do
    for _ = 1, 10 do
      local index = ask("get " .. junk .. " from my " .. bag, { "(?i)You get", "(?i)What were you referring" })
      if index ~= 1 then break end
      support.command("put my " .. junk .. " in wide barrel", { "(?i)You put|You drop", "(?i)What were" })
    end
  end
  dr.watch.add("zasele-packet", { { pattern = "The deed packet appears out of deeds" } })
  for _ = 1, 30 do
    local index = ask("get woven sack from my " .. bag, { "(?i)You get", "(?i)What were you referring" })
    if index ~= 1 then break end
    open_one_sack()
  end
  step("e")
end

---------------------------------------------------------------------------
-- Full pouches (Brachius 2026-11-02): the giver hands them to Jang in the
-- zasele handoff at the Crossing dock; Jang sells every pouch in his
-- backpack whose color is on his Trading page list (trading-train's list;
-- his suede training pouches are not on it).
---------------------------------------------------------------------------
local function count_spares()
  if spare_container == "" then return spare_target end
  local listing = support.command("rummage /C pouch in my " .. spare_container, {
    "(?i)^You rummage .*", "(?i)That would accomplish nothing|What were",
  })
  -- No answer at all is a stop, never "no spares" and a shopping trip.
  if listing.reason ~= "match" then stop("rummage /C pouch in my " .. spare_container, listing) end
  if listing.pattern_index ~= 1 then return 0 end
  return equipment.count_gem_pouches(listing.text or listing.match or "", pouch_adjective)
end

local function restock_spares()
  local current = count_spares()
  if current >= spare_target then return end
  local shop, why = dr.services.pouch_shop_for(pouch_adjective, { town = "Crossing" })
  if not shop then error("zasele: no shop sells " .. pouch_adjective .. " pouches: " .. tostring(why), 0) end
  support.empty_hands()
  walk(shop.room, "the gem shop for spare pouches")
  local clerk = shop.npc or (shop.npcs or {})[1] or "appraiser"
  for _ = current + 1, spare_target do
    local bought = ask("ask " .. clerk .. " for " .. shop.ask .. " pouch", {
      "(?i)hands you|gives you|You accept|You take", "(?i)I could not find|Ask whom|not here|don't have enough",
    })
    if bought ~= 1 then error("zasele: could not buy a spare pouch from " .. clerk, 0) end
    local stored, put = ask("put my pouch in my " .. spare_container, { "(?i)^\\s*You put", "(?i)no room|too full|What were|closed" })
    if stored ~= 1 then stop("put my pouch in my " .. spare_container, put) end
  end
  log("spare pouches restocked to " .. spare_target)
end

-- The zasele handoff: the Master Train handoff's steps (lib/69-handoff.lua)
-- on a channel of its own, so the two never mix (Brachius 2026-11-02): the
-- notes go to Jang's zasele script, never his Master Train, the room is
-- the zasele meeting room in the Crossing, only pouches change hands (no
-- coins). The giver sends "start", walks to the room and sends "ready" as
-- the last thing before waiting; Jang, at his next handoff point, walks
-- there, waits for the ready, and nods; the giver hands each full pouch
-- over (GIVE JANG, Jang accepts and puts it in his backpack) and nods when
-- done. Nobody offers before the other side said so, so Jang passing the
-- dock on a dolphin trip is never taken for Jang waiting (Alaint
-- 2026-11-02: three offers ran out while Jang whistled).
local HANDOFF_START, HANDOFF_READY, HANDOFF_OFF = "zasele handoff start", "zasele handoff ready", "zasele handoff off"
-- The Master Train handoff's waits: the giver for Jang's nod, Jang for a
-- giver's ready, one giver's whole exchange.
local GIVER_WAIT, RENDEZVOUS_WAIT, EXCHANGE_WAIT = 6 * 60, 4 * 60, 2 * 60

-- Every note logs GrayDR's answer and which of Jang's scripts took it
-- (Dehaka 2026-11-16: six notes came back delivered with no zasele running
-- on Jang, and nothing recorded why).
local function send_jang(text)
  local sent = dr.workflow.send(jang, text, { ttl_ms = 600000, script = "zasele" })
  local delivered = type(sent) == "table" and sent.sent == true
  local owner = type(sent) == "table" and type(sent.target_owner) == "table" and sent.target_owner or {}
  log("note '" .. text .. "' to " .. jang .. ": " .. (delivered and "delivered" or "not delivered")
      .. " (reason " .. tostring(type(sent) == "table" and sent.reason or sent)
      .. ", " .. jang .. "'s script " .. tostring(owner.script_name or "?") .. " #" .. tostring(owner.script_id or "?") .. ")")
  return delivered
end

-- A game line, line by line, for up to `seconds` (the handoff's wait).
local function wait_line(patterns, seconds)
  local deadline = os.time() + seconds
  while os.time() < deadline do
    local event = dr.wait_regex(patterns, { scope = "line", timeout_ms = 1000, complete_on_prompt = false,
                                            maximum_buffer_characters = 8192, maximum_diagnostic_lines = 50 })
    if event.reason == "match" then return event.pattern_index end
    if event.reason ~= "timeout" then error("zasele: the pouch handoff wait ended: " .. tostring(event.reason), 0) end
  end
  return nil
end

-- Giver: at a handoff point, with a full pouch in the full-pouch container.
-- One try per task (Brachius 2026-11-16, Dehaka waited at the dock after every
-- strap, six times): after a no-show the pouch is kept and the next try is
-- at the start of the next round.
local handoff_missed = false
local function give_full_pouches()
  if not pouch_full_pending or me == jang or handoff_missed then return end
  if not send_jang(HANDOFF_START) then
    log(jang .. " is not running zasele; keeping the full pouch for later")
    return
  end
  log("handing full pouches to " .. jang .. " at the pouch handoff room")
  support.empty_hands()
  walk(meeting_room, "the pouch handoff room")
  -- The ready note is the last thing before the wait: it is what makes
  -- Jang nod.
  if not send_jang(HANDOFF_READY) then
    log(jang .. " is not running zasele; keeping the full pouch for later")
    return
  end
  if wait_line({ "(?i)^" .. jang .. " nods to you\\b" }, GIVER_WAIT) == nil then
    send_jang(HANDOFF_OFF)
    handoff_missed = true
    log(jang .. " did not come to the handoff room; keeping the full pouch, next try at the start of the next round")
    return
  end
  local given = 0
  for _ = 1, 20 do
    local got, result = ask("get my " .. pouch .. " from my " .. full_container, { "(?i)^\\s*You get", "(?i)^\\s*What were you referring" })
    if got == nil then stop("get my " .. pouch .. " from my " .. full_container, result) end
    if got == 2 then break end
    local index, answer = ask("give " .. jang, {
      "(?i)^" .. jang .. " puts (?:his|her) pouch in",
      "(?i)^" .. jang .. " declines|^Your offer to " .. jang .. " has expired|isn't here|I could not find",
    }, 45000)
    if index ~= 1 then
      local back, put = ask("put my " .. pouch .. " in my " .. full_container, { "(?i)^\\s*You put", "(?i)What were|closed|no room|too full" })
      if back ~= 1 then stop("put my " .. pouch .. " in my " .. full_container, put) end
      stop("give " .. jang .. " (a full " .. pouch .. ")", answer)
    end
    given = given + 1
  end
  local nodded, nod = ask("nod " .. jang, { "(?i)^\\s*You nod" })
  if nodded ~= 1 then stop("nod " .. jang, nod) end
  log(given .. " full pouch(es) handed to " .. jang)
  pouch_full_pending = false
  restock_spares()
end

-- Jang's Finesse: the spell on his Trading page (trading-train's), cast in
-- the crafting room before the walk to the gem shop (Brachius 2026-11-02).
local function copy(value)
  if type(value) ~= "table" then return value end
  local result = {}
  for key, child in pairs(value) do result[key] = copy(child) end
  return result
end
local function trading_settings()
  local raw = dr.settings.get("activities.trading_train")
  if type(raw) ~= "table" then error("zasele: " .. me .. " has no Trading page (activities.trading_train): no Finesse, no pouch colors", 0) end
  return raw
end
local function ensure_finesse(raw)
  if type(raw.finesse_spell) ~= "table" then error("zasele: the Trading page has no Finesse spell", 0) end
  local name = dr.configuration.text(raw.finesse_spell.name)
  if name == "" then error("zasele: the Trading page's Finesse spell has no name", 0) end
  if dr.spells.active()[name] then return end
  local ok, why = dr.spells.cast(copy(raw.finesse_spell), dr.configuration.apply_magic_cast_settings(copy(raw.cast or {})))
  if not ok then error("zasele: could not cast " .. name .. ": " .. tostring(why), 0) end
end

-- trading-train's look: the container's own line, items split by ", " and
-- the list's last " and a/an/some/the ", and how many items carry the
-- color and "pouch" ("a black cloak and a suede gem pouch" is no black
-- pouch).
local function contents_line(lines)
  for _, line in ipairs(lines or {}) do
    if dr.match("(?i)^\\s*In the .+ you see ", line) then return lower(line) end
  end
  return ""
end
local function contents_items(contents)
  local at = string.find(contents, " you see ", 1, true)
  if not at then return {} end
  local body, items, cursor = string.sub(contents, at + 9), {}, 1
  while cursor <= #body do
    local comma = string.find(body, ", ", cursor, true)
    items[#items + 1] = string.sub(body, cursor, (comma or (#body + 1)) - 1)
    cursor = comma and (comma + 2) or (#body + 1)
  end
  local last = items[#items]
  if last then
    local split
    for _, joiner in ipairs({ " and a ", " and an ", " and some ", " and the " }) do
      local j = string.find(last, joiner, 1, true)
      if j and (split == nil or j < split) then split = j end
    end
    if split then
      items[#items] = string.sub(last, 1, split - 1)
      items[#items + 1] = string.sub(last, split + 5)
    end
  end
  return items
end
local function count_colored_pouches(items, color)
  local n = 0
  for _, item in ipairs(items) do
    if dr.match("(?i)\\b\\Q" .. color .. "\\E\\b.*\\bpouch\\b", item) then n = n + 1 end
  end
  return n
end

-- Jang: every pouch in his backpack whose color is on the Trading page
-- list, the full ones handed over and his own full green ones alike.
-- Nothing is tracked: one look says what is there (Brachius 2026-11-02).
local sale_due = me == jang
local function sell_pouches()
  -- Due after a handoff that took pouches, after his own swap, and once at
  -- the start (pouches already in the backpack sell too).
  if me ~= jang or not (sale_due or pouch_full_pending) then return end
  local raw = trading_settings()
  local colors = {}
  for _, entry in ipairs(type(raw.profit_pouch_adjectives) == "table" and raw.profit_pouch_adjectives or {}) do
    local color = dr.configuration.text(entry)
    if color ~= "" then colors[#colors + 1] = color end
  end
  if #colors == 0 then error("zasele: the Trading page lists no pouch colors to sell", 0) end
  local result = dr.commands.read("look in my " .. full_container, "(?i)^\\s*(?:In the .+ you see|There is nothing in there)", {
    failure = "(?i)I could not find what you were referring to|What were you referring to",
    maximum_diagnostic_lines = 200,
  })
  local items = contents_items(contents_line(result.lines))
  local wanted, total = {}, 0
  for _, color in ipairs(colors) do
    local n = count_colored_pouches(items, color)
    if n > 0 then wanted[#wanted + 1] = { color = color, count = n }; total = total + n end
  end
  sale_due = false
  if total == 0 then pouch_full_pending = false; return end
  log(total .. " pouch(es) to sell from the " .. full_container)
  support.empty_hands()
  walk(ROOMS.craft_room, "the lighthouse for Finesse")
  ensure_finesse(raw)
  local shop = dr.services.normal_gemshop({ town = "Crossing" })
  if not shop then error("zasele: no Crossing gem shop in the town data", 0) end
  walk(shop.room, "the gem shop")
  for _, want in ipairs(wanted) do
    local name = want.color .. " pouch"
    for _ = 1, want.count do
      local got, taken = ask("get my " .. name .. " from my " .. full_container, { "(?i)^\\s*You get", "(?i)^\\s*What were you referring" })
      if got == nil then stop("get my " .. name .. " from my " .. full_container, taken) end
      if got == 2 then break end
      -- trading-train's sale: the payout line is the one that matters;
      -- a refusal or silence is a stop.
      local sold, sale = ask("sell my " .. name, {
        "(?i)\\bhands you \\d+ \\w+",
        "(?i)^\\s*What were you referring|worthless|not interested|Sell to whom|I could not find",
      }, 20000)
      if sold ~= 1 then stop("sell my " .. name, sale) end
      dr.wait_roundtime()
      local dropped, drop = ask("drop my " .. name, { "(?i)^\\s*You (?:drop|let go)", "(?i)What were you referring|aren't holding" })
      if dropped ~= 1 then stop("drop my " .. name, drop) end
    end
  end
  pouch_full_pending = false
  -- Jang tops his spares up to the target too (Brachius 2026-11-02).
  restock_spares()
end

-- Jang: answer zasele handoff notes at his handoff points.
local function handoff_wanted()
  for _, flags in pairs(handoff_flags) do
    if flags.start then return true end
  end
  return false
end
local function take_from(giver)
  local nodded, nod = ask("nod " .. giver, { "(?i)^\\s*You nod" })
  if nodded ~= 1 then stop("nod " .. giver, nod) end
  local deadline = os.time() + EXCHANGE_WAIT
  local taken = 0
  while true do
    local event = wait_line({ "(?i)^" .. giver .. " offers you", "(?i)^" .. giver .. " nods to you\\b" },
                            math.max(1, deadline - os.time()))
    if event == nil then log("the handoff with " .. giver .. " timed out after " .. taken .. " pouch(es)"); break end
    if event == 2 then break end
    local accepted, offer = ask("accept", { "(?i)^\\s*You accept", "(?i)not being offered|no one is offering|You have no offers" })
    if accepted ~= 1 then stop("accept (" .. giver .. "'s pouch)", offer) end
    local stored, put = ask("put my pouch in my " .. full_container, { "(?i)^\\s*You put", "(?i)What were|closed|no room|too full" })
    if stored ~= 1 then stop("put my pouch in my " .. full_container, put) end
    taken = taken + 1
    sale_due = true
  end
  log(taken .. " full pouch(es) from " .. giver)
end
local function jang_service()
  if me ~= jang then return end
  read_notes()
  if handoff_wanted() then
    support.empty_hands()
    walk(meeting_room, "the pouch handoff room")
    local deadline = os.time() + RENDEZVOUS_WAIT
    while handoff_wanted() and os.time() < deadline do
      read_notes()
      local served = false
      for giver, flags in pairs(handoff_flags) do
        if flags.start and flags.ready then
          take_from(giver)
          handoff_flags[giver] = nil
          served = true
        end
      end
      if not served and handoff_wanted() then wait_note(1000) end
    end
    for giver in pairs(handoff_flags) do log(giver .. " never sent ready at the handoff room") end
    handoff_flags = {}
  end
  sell_pouches()
end

-- A handoff point (the start of a round, between pieces): true when it
-- walked away, so the caller walks back.
pouch_point = function()
  local before = tonumber((dr.field("room") or {}).number)
  jang_service()
  give_full_pouches()
  return tonumber((dr.field("room") or {}).number) ~= before
end

---------------------------------------------------------------------------
-- The loop.
---------------------------------------------------------------------------
local argv = support.argv(context)
local mode = lower(argv[1] or "run")
if mode == "help" then
  for _, line in ipairs({
    ".zasele          the Hollow Eve task loop (Zasele on Andreshlew); stop with .gka",
    ".zasele repair   drop the outfitting tools at Catrox (with two tool sets: hand in the tickets, drop the first set)",
    "Two tool sets: the second lives in the 'Second cycle tool container' (Events tab); empty = one set.",
    "  The first set works " .. FIRST_SET_LOOPS .. " loops, then goes to Catrox; the second works until it is back.",
    ".gkaz [cascade]  stop after this loop: hand in, process the sack, tools back from Catrox, end",
    "Keep list: zasele.yaml (the game-data folder). Deeds go in the duffel bag.",
    "Full gem pouches go to " .. jang .. " in the zasele handoff (Crossing dock); " .. jang .. " sells them.",
  }) do dr.log(line) end
  return { ok = true, status = "help" }
end
if mode == "repair" then
  -- By hand, outside the loop (the loop does this itself before every trip).
  repair_tools(true)
  return { ok = true, status = "complete", mode = "repair" }
end
if pouch_adjective == "" then
  error("zasele: the hunt gem pouch adjective (Gem Pouches page) is not set", 0)
end

if bag == "" then
  error("zasele: no crafting bag is set for " .. me .. " (Studio, Crafting page: the bag the instructions, cloth and sacks live in)", 0)
end
keep_list, trash_list = load_material_lists()
-- RESUME (Brachius 2026-11-01): a stop (or a dropped connection) leaves the
-- hands exactly as they were, so a restart, or the reconnect's restart,
-- picks the work up from them: a half-made piece is finished, a sack or a
-- deed is put where the loop expects it. .gka is held for the whole run
-- and let through only at gka_point().
dr.activities.set_stop_handler(function() end)
support.suppress_graceful_checkpoint(true)
-- .gkaz (Brachius 2026-11-03): gkaz saves this flag for the character to stop
-- at the end of this loop. It belongs to one run: a new run clears any left
-- by an earlier one.
local END_LOOP_FLAG = "zasele_end_loop"
dr.vars.set(END_LOOP_FLAG, nil)
local function end_loop_asked() return dr.vars.get(END_LOOP_FLAG) == true end

local function tidy_hands()
  local hands = dr.hands() or {}
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side] or {}
    local text = lower(hand.text or "")
    if not hand.empty and text ~= "" then
      if has(text, "woven sack") then
        -- Opened at the next barrel, like every sack in the bag.
        support.command("put my sack in my " .. bag, { "(?i)You put", "(?i)What were" })
      elseif has(text, "deed") then
        support.command("put my deed in my " .. deed_container, { "(?i)You put", "(?i)What were" })
      elseif has(text, "instructions") then
        support.command("put my instructions in my " .. bag, { "(?i)You put", "(?i)What were" })
      elseif has(text, "ticket") then
        support.command("put my ticket in my " .. bag, { "(?i)You put", "(?i)What were" })
      else
        local name = material_name("you see " .. text .. ".")
        if name and listed_material(keep_list, name) then
          -- A kept material out of its sack, not yet deeded: never lost.
          support.command("put my " .. tostring(form_of(text)) .. " in my " .. bag, { "(?i)You put", "(?i)What were" })
          log("***WARNING*** a kept " .. name .. " was in hand undeeded after a stop; it is in the " .. bag .. ": deed it by hand")
        end
      end
    end
  end
end

if belt == nil then log("no outfitting belt configured; tools come from the crafting bag") end
drop_shards()
tidy_hands()
-- A giver started with full pouches already put away (Alaint 2026-11-02:
-- one waiting after three missed handoffs): they go to Jang at the first
-- handoff point. Jang's own are found by his first sale look.
if me ~= jang and full_container ~= "" then
  local listing = support.command("rummage /C pouch in my " .. full_container, {
    "(?i)^You rummage .*", "(?i)That would accomplish nothing|What were",
  })
  if listing.reason ~= "match" then stop("rummage /C pouch in my " .. full_container, listing) end
  if listing.pattern_index == 1
      and equipment.count_gem_pouches(listing.text or listing.match or "", pouch_adjective) > 0 then
    pouch_full_pending = true
  end
end
to_crossing()
-- Jang 2026-11-01: tools left at Catrox for repair before a stop come back
-- first, or the next piece has no needles. Two sets: a copy of every tool is
-- always home, and the next Catrox stop collects what waits there.
if second_container == "" then pickup_tickets() end
-- zastask's order, every loop (Brachius 2026-09-23: "all that ordering was
-- purposeful"): tools to Catrox BEFORE the island trip so he repairs them
-- while we are away; hand in; the sack at the dock while Zasele's cooldown
-- runs; then the next task; corral; tickets back on the way to craft.
-- .gkaz stops here (Brachius 2026-11-03): the sack is done and no new task is
-- taken; the dolphin back, the tools from Catrox, then the end.
local function end_loop_point()
  if not end_loop_asked() then return end
  to_crossing()
  pickup_tickets()
  error(GKA_PREFIX .. "at the end of the loop (.gkaz)", 0)
end
-- A try at burgle after the sacks, before the next task (Brachius 2026-11-05).
-- Asked from the South Dock so a cooldown costs no dolphin ride; off cooldown
-- the ride to the Crossing, the whole burgle (closest room, pawn), and back.
-- A character with no burgle room skips it. .gka and .gkaz stop at the
-- Crossing on the way back, like the other safe points there.
local function try_burgle()
  local rooms = support.setting("activities.burgle_room", {})
  if type(rooms) ~= "table" or #rooms == 0 then return end
  local waiting, recall = support.burgle_on_cooldown()
  if waiting == nil then stop("burgle recall", recall) end
  if waiting then
    log("burgle is on cooldown; on to the next task")
    return
  end
  to_crossing()
  dr.activities.run("burgle", { argv = { "start" }, cooldown_checked = true })
  gka_point("after burgle")
  end_loop_point()
  to_island()
end
local cycles = 0
local loop_ok, loop_err = pcall(function()
while true do
  cycles = cycles + 1
  -- .gka stops here: start of a round, everything put away.
  gka_point("at the start of a round")
  -- A missed handoff gets its one new try here, at the start of a round.
  handoff_missed = false
  pouch_point()
  local task = read_task()
  if task == nil then
    if end_loop_asked() then error(GKA_PREFIX .. "at the start of a round, no task (.gkaz)", 0) end
    log("no task: going to Zasele for one")
    to_island()
    local position = task_from_zasele(find_zasele(0))
    back_to_dock(position)
    to_crossing()
    if second_container == "" then pickup_tickets() end
  else
    local made, unfinished = count_made(task.finished)
    task.unfinished = unfinished
    -- Pieces already handed in before a stop do not need making again.
    local needed = task.count - (task.returned or 0)
    log("task: " .. task.count .. " x " .. task.item .. " (" .. task.material .. "), "
        .. (task.returned or 0) .. " handed in, " .. made .. " made")
    -- One count per task, here: pieces just made go straight to the
    -- turn-in, never recounted (Brachius 2026-11-01).
    local outcome, position
    if made < needed or unfinished or holding(task.finished) or (task.craft == "knit" and holding("knitting needles")) then
      outcome, position = make_pieces(task, made, needed, cycles == 1)
    end
    do
      -- "handed": the last pieces were made at Zasele and handed in there.
      if outcome ~= "handed" then
        support.empty_hands()
        repair_tools()
        to_island()
        position = find_zasele(0)
        -- zastask RESTARTFIND: she wandered off mid hand-over; back to the
        -- dock and round the loop from the top.
        while not turn_in(task) do back_to_dock(position); position = find_zasele(0) end
      end
      back_to_dock(position)
      process_sacks()
      gka_point("after the sacks, at the South Dock")
      end_loop_point()
      try_burgle()
      position = task_from_zasele(find_zasele(0))
      back_to_dock(position)
      to_crossing()
      -- Two sets: what waited at Catrox came home at the drop-off; what
      -- was left there stays until the next one.
      if second_container == "" then pickup_tickets() end
    end
  end
end
end)
if not loop_ok then
  local text = tostring(loop_err)
  local at = string.find(text, GKA_PREFIX, 1, true)
  if at then
    log("graceful stop " .. string.sub(text, at + #GKA_PREFIX))
    return { ok = true, status = "graceful_stop" }
  end
  error(loop_err, 0)
end
