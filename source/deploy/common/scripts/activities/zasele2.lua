-- zasele2 -- zasele with no repairs (Brachius 2026-11-02): nothing goes to
-- Catrox and no tickets are picked up; the tools just wear. Everything
-- else is zasele as it was when copied (commit 2f04954).
--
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
-- at the Crossing dock; Jang (running this same script) sells it at the
-- gem shop and goes back to his own tasks. Spares are bought the way
-- sell-loot buys them when the case runs low.
--
-- Andreshlew is not on the travel map: the island walk is the fixed move
-- loop from zastask (a closed cycle that ends back at the South Dock),
-- checking for Zasele after every move. Rooms on the Crossing side are
-- GrayDR room numbers converted from the Lich ids in the old scripts.
--
-- Data: C:\LUAScriptEngine\data\zasele.yaml (keep list). Every game line
-- is in this file; if the event wording changes, fix it here.
--
--   .zasele2         run the loop (stop with .gka or .ka)
--   .zasele2 help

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
  -- Tirax 2026-11-02, Lithralia Street: in a room full of junk the game
  -- cuts its room list short ("...and some other stuff.") and Zasele can
  -- be past the cut; only the room text has everything. One LOOK, only in
  -- such a room, and her name must sit between "You also see" and the
  -- exits.
  if not has(tostring(room.objects or ""), "and some other stuff") then return false end
  local looked = dr.command("look", {}, { complete_on_prompt = true, timeout_ms = 15000,
                                          maximum_buffer_characters = 32768, maximum_diagnostic_lines = 200 })
  local text = table.concat(looked.lines or {}, " ")
  local from = string.find(text, "You also see", 1, true)
  if not from then return false end
  local to = string.find(text, "Obvious ", from, true) or #text
  return has(string.sub(text, from, to), "Seamstress Zasele")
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
local function block(command, timeout_ms)
  local result = dr.command(command, {}, { complete_on_prompt = true, timeout_ms = timeout_ms or 15000,
                                            maximum_buffer_characters = 32768, maximum_diagnostic_lines = 200 })
  return result.lines or {}, result
end
-- A read that ends on the prompt AFTER the character's own answer:
-- another player's line and prompt can arrive first (Jang 2026-11-02:
-- Braxa's fill and prompt came before Jang's own fill line).
local function block_after(command, start, timeout_ms)
  local result = dr.command(command, {}, { complete_on_prompt = true, prompt_after = start,
                                            timeout_ms = timeout_ms or 15000,
                                            maximum_buffer_characters = 32768, maximum_diagnostic_lines = 200 })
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
  skill = tostring(setting("activities.zasele_teach_skill", "Locksmithing") or ""),
  ask = ask, player_here = player_here, at_lighthouse = at_lighthouse,
  send = function(name, text)
    local sent = dr.workflow.send(name, text, { ttl_ms = 600000, script = "zasele" })
    return type(sent) == "table" and sent.sent == true
  end,
  log = log, stop = stop,
})
local pouch_givers = {}
local function read_notes()
  for _, message in ipairs(dr.workflow.drain() or {}) do
    local text = tostring(message.text or "")
    if not teaching:note(text) then
      local caps = dr.captures("^zasele pouch (\\S+)", text)
      if caps then pouch_givers[#pouch_givers + 1] = caps[2] end
    end
  end
end
-- At every gap between this script's own commands.
local function teach_tick()
  read_notes()
  teaching:tick()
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

---------------------------------------------------------------------------
-- Crossing side: bank, shops, tickets.
---------------------------------------------------------------------------
local function bank(platinum)
  support.walk(ROOMS.money_changer, "the money-changer")
  support.command("exchange all lirums for kronars")
  support.command("exchange all dokoras for kronars")
  support.walk(ROOMS.bank_teller, "the bank teller")
  dr.money.top_up_platinum(platinum)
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
  support.walk(ROOMS.materials_shop, "the outfitting materials shop")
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
  if at_zasele then away.back() else support.walk(ROOMS.craft_room, "the lighthouse") end
end

-- taskzknit NOYARN: both hands stowed, four purchases, back to the lighthouse.
local function buy_yarn()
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
  support.walk(ROOMS.materials_shop, "the outfitting materials shop")
  if not crafting.order_item(ROOMS.materials_shop, ORDER.thread) then
    error("zasele: could not buy thread (order " .. ORDER.thread .. ")", 0)
  end
  support.command("put my thread in my " .. bag, { "(?i)You put", "(?i)What were" })
end

-- taskz* BUYTHREAD: the cloth stowed, the needles on the belt, four
-- purchases, back to the lighthouse, the needles back in hand.
local function buy_thread(noun)
  support.command("stow " .. noun, { "(?i)You put|You pick up", "(?i)What were|I could not find|^Stow what" })
  crafting.stow_crafting_item("sewing needles", belt)
  before_buying()
  buy_pile("thread", 4, "combine my thread with my thread", "stow my thread")
  back_to_work()
  crafting.get_crafting_item("sewing needles", belt)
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
  if cube ~= "" then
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
    crafting.get_crafting_item("scissors", belt)
    local index, result = ask("cut my " .. noun .. " with my scissors", {
      "(?i)Roundtime", "(?i)need a larger amount", "(?i)must be holding|What were",
    })
    if index == 2 then
      -- taskz* MORECLOTH: the buying step is wrong; the leather one ties the
      -- scissors back first.
      if noun == "leather" then crafting.stow_crafting_item("scissors", belt) end
      error("zasele: didn't buy enough " .. noun .. " (taskz* MORECLOTH: the buying step is wrong, fix the script)", 0)
    elseif index ~= 1 then
      stop("cut my " .. noun, result)
    end
    dr.wait_roundtime()
    crafting.stow_crafting_item("scissors", belt)
  elseif holding("scissors") then
    crafting.stow_crafting_item("scissors", belt)
  end
  if not holding("sewing needles") then crafting.get_crafting_item("sewing needles", belt) end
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
    })
    if index == 1 or index == 3 then break end
    if index == 2 then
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
  crafting.stow_crafting_item("sewing needles", belt)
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
  if not holding("knitting needles") then crafting.get_crafting_item("knitting needles", belt) end
  local index, result = ask("analyze my knitting needles", { "(?i)Roundtime" })
  if index == nil then stop("analyze my knitting needles", result) end
  dr.wait_roundtime()
  local text = table.concat(result.lines or {}, "\n")
  if not has(text, "You analyze both the needles and an unfinished") then
    crafting.stow_crafting_item("knitting needles", belt)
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
    crafting.get_crafting_item("knitting needles", belt)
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
      crafting.get_crafting_item("knitting needles", belt)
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
    })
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
  crafting.stow_crafting_item("knitting needles", belt)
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
  local in_hand = (task.craft == "knit" and holding("knitting needles"))
    or (task.craft ~= "knit" and holding(task.finished))
  -- A full pile only for a fresh task; with pieces already handed in,
  -- get_material buys two lots if the bag runs short.
  if made == 0 and (task.returned or 0) == 0 and task.craft == "sew" then
    buy_task_material(task)
    check_thread()
  end
  if task.craft == "knit" then check_yarn(needed - made - (in_hand and 1 or 0)) end
  support.walk(ROOMS.craft_room, "the lighthouse")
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
    if task.craft == "knit" then piece = knit_one(task) else piece = sew_one(task) end
    if not piece then
      support.command("stow " .. task.material, { "(?i)You put|You pick up", "(?i)What were|I could not find|^Stow what" })
      log("no instructions left with " .. (needed - made) .. " " .. task.item .. " still to make: new ones from Zasele, the rest made at her")
      return "handed", finish_at_zasele(task, needed - made)
    end
    made = made + 1
    -- .gka stops here, between pieces, with everything put away.
    gka_point("after a finished " .. task.item)
  end
  return "done"
end

---------------------------------------------------------------------------
-- Andreshlew.
---------------------------------------------------------------------------
local function to_island()
  if has(room_title(), SOUTH_DOCK) then return end
  support.walk(ROOMS.crossing_dock, "the Crossing docks")
  local index, result = ask("whistle for dolphin transport", { "(?i)" .. SOUTH_DOCK, "(?i)What were|nothing happens|no dolphin" }, 90000)
  if index ~= 1 then stop("whistle for dolphin transport", result) end
  dr.wait_roundtime()
end

-- Travel to the South Dock: GrayDR knows the island rooms by title +
-- description (h-names, Brachius 2026-11-01). False, with the reason logged,
-- when travel cannot (a room it does not recognize).
local function walk_to_south_dock()
  local ok, why = pcall(support.walk, ROOMS.south_dock, "the South Dock")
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
      step(ISLAND_LOOP[index])
      if zasele_here() then return index end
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
    }, 15000)
    if index == 5 then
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

local function turn_in(task)
  for _ = 1, 20 do
    local got = ask("get " .. task.finished .. " from my " .. bag, { "(?i)You get", "(?i)What were you referring" })
    if got ~= 1 then error("zasele: no " .. task.finished .. " left to hand in and no sack came", 0) end
    local index, result = ask("give my " .. task.finished .. " to zasele", {
      "(?i)hands you a woven sack", "(?i)more (?:are|is) needed", "(?i)trying to give|To whom|What were",
    })
    if index == 1 then
      support.command("put my sack in my " .. bag, { "(?i)You put", "(?i)What were" })
      return true
    elseif index == 3 then
      support.empty_hands()
      return false
    elseif index == nil then
      stop("give my " .. task.finished .. " to zasele", result)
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
    if task.craft == "knit" then made = knit_one(task) else made = sew_one(task) end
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
  support.walk(ROOMS.bank_teller, "the bank teller")
  local drew, text = dr.money.withdraw("4 platinum")
  if not drew then error("zasele: could not withdraw 4 platinum for a deed packet: " .. tostring(text), 0) end
  support.walk(PACKET_SHOP, "the deed packet shop")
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
  support.walk(shop.room, "the gem shop for " .. pouch_adjective .. " pouches")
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
  local removed, result = ask("remove my " .. pouch, { "(?i)You remove", "(?i)What were|Remove what" })
  if removed ~= 1 then stop("remove my " .. pouch, result) end
  local stored, put = ask("put my " .. pouch .. " in my " .. full_container, { "(?i)You put", "(?i)What were|closed|no room|too full" })
  if stored ~= 1 then stop("put my " .. pouch .. " in my " .. full_container, put) end
  local got = ask("get " .. pouch .. " from my " .. spare_container, { "(?i)You get", "(?i)What were you referring" })
  if got ~= 1 then buy_two_pouches() end
  local worn, wear = ask("wear my " .. pouch, { "(?i)You attach", "(?i)What were|can't wear|Wear what" })
  if worn ~= 1 then stop("wear my " .. pouch, wear) end
  tie_new_pouch = true
  pouch_full_pending = true
  log("gem pouch full: a fresh " .. pouch .. " on, the full one goes to " .. jang)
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
local function listed_material(list, name)
  for _, word in ipairs(list) do
    if word == name then return word end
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
  local index, result = ask("look in my sack", { "(?i)There is nothing in there", "(?i)sack you see|(?i)In the .* you see" })
  if index ~= 1 then
    error("zasele: the sack still holds something, not going in the barrel: " .. tostring(result and result.text), 0)
  end
end

local function open_one_sack()
  for _ = 1, 6 do
    local index = ask("get coin from my sack", { "(?i)You get|You pick up", "(?i)What were|no coins|nothing" })
    if index ~= 1 then break end
  end
  -- True when gems went into the pouch. The whole answer is read to its
  -- prompt: a pouch can fill up partway through a sack, and then "quickly
  -- fill it with 1 gem" is followed by "The pouch is too full to fit any
  -- more, and will need to be sold" with gems still in the sack; that
  -- pouch is swapped and the fill goes again (Dehaka 2026-11-02). A pouch
  -- already full says "too full to fit any more gems" alone. Only the
  -- character's own lines count, read from its own first line on, never
  -- another player's fill (Jang 2026-11-02).
  local function fill_pouch()
    local filled = false
    for _ = 1, 3 do
      local command = "fill my " .. pouch .. " with my sack"
      local lines, result = block_after(command,
        "(?i)^\\s*(?:You open your|You fill your|Your .+ too full to fit|There aren't any gems|What were you referring)")
      if result.reason ~= "prompt" then stop(command, result) end
      local got, full, none = false, false, false
      for _, line in ipairs(lines) do
        line = tostring(line)
        if dr.match("(?i)^\\s*(?:You open your .+ quickly fill it|You fill your)", line) then got = true end
        if dr.match("(?i)^\\s*(?:Your .+|The pouch is) too full to fit any more", line) then full = true end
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
  -- A new pouch takes ONE gem untied, then "too valuable to leave
  -- untied": ALWAYS tie the worn pouch after its first gem (first sack of
  -- a run, and every fresh pouch), then fill again for the rest (Brachius
  -- 2026-11-01). A sack with no gems leaves the tie for the next one.
  if fill_pouch() and tie_new_pouch then
    tie_new_pouch = false
    local tied, result = ask("tie my " .. pouch, { "(?i)You tie up", "(?i)already been tied", "(?i)What were" })
    if tied ~= 1 and tied ~= 2 then stop("tie my " .. pouch, result) end
    fill_pouch()
  end
  -- Read from the character's own sack line on: a stranger's line and
  -- prompt first must never read as an empty sack and send a keep
  -- material to the barrel unopened (Jang 2026-11-02).
  local lines, looked = block_after("look in my sack", "(?i)^\\s*(?:In the .*sack you see|There is nothing in there)")
  if looked.reason ~= "prompt" then stop("look in my sack", looked) end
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
      support.command("get " .. form .. " from my woven sack", { "(?i)You get", "(?i)What were" })
      sack_must_be_empty()
      support.command("put my sack in wide barrel", { "(?i)You put|You drop", "(?i)What were" })
      local packet = 2
      if not packet_gone then packet = ask("get packet from my " .. bag, { "(?i)You get", "(?i)What were you referring" }) end
      if packet ~= 1 then buy_packet() end
      dr.watch.reset("zasele-packet")
      local pushed, result = ask("push my " .. form .. " with my packet", { "(?i)You push", "(?i)I don't think pushing|What were" })
      if pushed ~= 1 then stop("push my " .. form .. " with my packet", result) end
      local watch = dr.watch.get("zasele-packet")
      if watch and watch.reason == "match" then
        packet_gone = true
        log("the deed packet is used up; buy a new one before the next kept sack")
      else
        support.command("put my packet in my " .. bag, { "(?i)You put", "(?i)What were" })
      end
    else
      support.command("get deed from my sack", { "(?i)You get", "(?i)What were" })
      sack_must_be_empty()
      support.command("put my sack in wide barrel", { "(?i)You put|You drop", "(?i)What were" })
    end
    local stored = ask("put my deed in my " .. deed_container, { "(?i)You put", "(?i)closed", "(?i)What were|no room|too full" })
    if stored == 2 then error("zasele: the " .. deed_container .. " is closed; open it and restart", 0) end
    if stored ~= 1 then error("zasele: could not put the deed in the " .. deed_container, 0) end
  else
    if contents ~= "" then log("barrel: " .. contents) end
    support.command("put my sack in wide barrel", { "(?i)You put|You drop", "(?i)What were" })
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
-- Full pouches: the giver hands them to Jang at the Crossing dock; Jang
-- (in his own loop) sells them at the gem shop.
---------------------------------------------------------------------------
local function count_spares()
  if spare_container == "" then return spare_target end
  local listing = support.command("rummage /C pouch in my " .. spare_container, {
    "(?i)^You rummage .*", "(?i)That would accomplish nothing|What were",
  })
  if listing.reason ~= "match" or listing.pattern_index ~= 1 then return 0 end
  return equipment.count_gem_pouches(listing.text or listing.match or "", pouch_adjective)
end

local function restock_spares()
  local current = count_spares()
  if current >= spare_target then return end
  local shop, why = dr.services.pouch_shop_for(pouch_adjective, { town = "Crossing" })
  if not shop then error("zasele: no shop sells " .. pouch_adjective .. " pouches: " .. tostring(why), 0) end
  support.empty_hands()
  support.walk(shop.room, "the gem shop for spare pouches")
  local clerk = shop.npc or (shop.npcs or {})[1] or "appraiser"
  for _ = current + 1, spare_target do
    local bought = ask("ask " .. clerk .. " for " .. shop.ask .. " pouch", {
      "(?i)hands you|gives you|You accept|You take", "(?i)I could not find|Ask whom|not here|don't have enough",
    })
    if bought ~= 1 then error("zasele: could not buy a spare pouch from " .. clerk, 0) end
    support.command("put my pouch in my " .. spare_container, { "(?i)You put|You drop", "(?i)no room|too full|What were|closed" })
  end
  log("spare pouches restocked to " .. spare_target)
end

local function sell_pouches_here(container)
  local shop = dr.services.normal_gemshop({ town = "Crossing" })
  if not shop then error("zasele: no Crossing gem shop in the town data", 0) end
  support.walk(shop.room, "the gem shop")
  local clerk = (shop.npcs or {})[1] or "appraiser"
  for _ = 1, 20 do
    local got = ask("get my gem pouch from my " .. container, { "(?i)You get", "(?i)What were you referring" })
    if got ~= 1 then break end
    local lines = block("sell my gem pouch", 20000)
    local sold = false
    for _, line in ipairs(lines) do
      if has(line, "hands you") or has(line, "You sell") or has(line, "gives you") then sold = true end
    end
    if not sold then error("zasele: " .. clerk .. " did not buy the gem pouch: " .. table.concat(lines, " | "), 0) end
    dr.wait_roundtime()
    if dr.items.held("pouch", 1000) then
      support.command("drop my pouch", { "(?i)You drop", "(?i)What were" })
    end
  end
end

local function give_full_pouches()
  if not pouch_full_pending then return end
  if me == jang or full_container == "" then
    sell_pouches_here(full_container)
    pouch_full_pending = false
    -- Jang tops his spares up to the target too (Brachius 2026-11-02).
    restock_spares()
    return
  end
  local sent = dr.workflow.send(jang, "zasele pouch " .. me, { ttl_ms = 600000, script = "zasele" })
  if type(sent) ~= "table" or sent.sent ~= true then
    log(jang .. " is not running zasele; keeping the full pouch for later")
    return
  end
  support.walk(meeting_room, "the pouch handoff room")
  local arrived = false
  for _ = 1, 60 do
    if player_here(jang) then arrived = true; break end
    dr.wait_ms(5000)
  end
  if not arrived then log(jang .. " never came; keeping the full pouch for later"); return end
  for _ = 1, 20 do
    local got = ask("get my " .. pouch .. " from my " .. full_container, { "(?i)You get", "(?i)What were you referring" })
    if got ~= 1 then break end
    local index = ask("give my pouch to " .. jang, { "(?i)has accepted", "(?i)declines|You cancel|Give what|isn't here" }, 45000)
    if index ~= 1 then
      support.command("put my pouch in my " .. full_container, { "(?i)You put", "(?i)What were" })
      log(jang .. " did not take the pouch; keeping it for later")
      return
    end
  end
  pouch_full_pending = false
  restock_spares()
end

-- Jang: answer pouch notices between his own tasks.
local function jang_service()
  if me ~= jang then return end
  read_notes()
  local givers = pouch_givers
  pouch_givers = {}
  if #givers == 0 then return end
  dr.watch.add("zasele-offer", { { pattern = "offers you" } })
  support.walk(meeting_room, "the pouch handoff room")
  for _, giver in ipairs(givers) do
    log("taking full pouches from " .. giver)
    local waited = 0
    while not player_here(giver) and waited < 300000 do dr.wait_ms(5000); waited = waited + 5000 end
    if player_here(giver) then
      local quiet = 0
      dr.watch.reset("zasele-offer")
      while quiet < 45000 do
        local watch = dr.watch.get("zasele-offer")
        if watch and watch.reason == "match" then
          dr.watch.reset("zasele-offer")
          local index = ask("accept", { "(?i)You accept|now holding", "(?i)no offers|You have no" })
          if index == 1 then
            support.command("put my pouch in my " .. full_container, { "(?i)You put", "(?i)What were|closed" })
          end
          quiet = 0
        else
          dr.wait_ms(2000)
          quiet = quiet + 2000
        end
      end
    else
      log(giver .. " never showed up at the handoff room")
    end
  end
  sell_pouches_here(full_container)
end

---------------------------------------------------------------------------
-- The loop.
---------------------------------------------------------------------------
local argv = support.argv(context)
local mode = lower(argv[1] or "run")
if mode == "help" then
  for _, line in ipairs({
    ".zasele2         the Hollow Eve task loop (Zasele on Andreshlew), no repairs; stop with .gka",
    "Keep list: C:\\LUAScriptEngine\\data\\zasele.yaml. Deeds go in the duffel bag.",
    "Full gem pouches go to " .. jang .. " at the Crossing dock; " .. jang .. " sells them.",
  }) do dr.log(line) end
  return { ok = true, status = "help" }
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
tidy_hands()
to_crossing()
-- zastask's order, every loop (Brachius 2026-09-23: "all that ordering was
-- purposeful"), minus the Catrox stops: hand in; the sack at the dock
-- while Zasele's cooldown runs; then the next task; corral; craft.
local cycles = 0
local loop_ok, loop_err = pcall(function()
while true do
  cycles = cycles + 1
  -- .gka stops here: start of a round, everything put away.
  gka_point("at the start of a round")
  jang_service()
  give_full_pouches()
  local task = read_task()
  if task == nil then
    log("no task: going to Zasele for one")
    to_island()
    local position = find_zasele(0)
    while get_task() == "gone" do back_to_dock(position); position = find_zasele(0) end
    back_to_dock(position)
    to_crossing()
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
        to_island()
        position = find_zasele(0)
        -- zastask RESTARTFIND: she wandered off mid hand-over; back to the
        -- dock and round the loop from the top.
        while not turn_in(task) do back_to_dock(position); position = find_zasele(0) end
      end
      back_to_dock(position)
      process_sacks()
      gka_point("after the sacks, at the South Dock")
      position = find_zasele(0)
      while get_task() == "gone" do back_to_dock(position); position = find_zasele(0) end
      back_to_dock(position)
      to_crossing()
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
