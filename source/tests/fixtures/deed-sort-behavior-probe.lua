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
-- Offline replay of deed-sort tidy (activities/deed-sort.lua) on Alaint's
-- cloth register from the 2026-09-23 paste: two loose fine electroweave
-- deeds (399 and 100 yards) and one full heavy electroweave deed. The tidy
-- reclaims the two, one at a time, cuts the 399 to 300 so 300 + 100 fills a bolt,
-- deeds the 400 with "400/400" written on its page, deeds the 99 left over
-- with no note, and leaves the full deed alone.
assert(dr.activities.exists("deed-sort"), "deed-sort activity is not registered")
local support = dr.activity_support
local real_log = dr.log
dr.log = function() end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.send = function() end
dr.character = function() return "Alaint" end
dr.settings.get = function(id)
  if id == "crafting.crafting_container" then return "backpack" end
  return nil, "unknown_setting"
end
dr.yaml.load = function() return { keep = {}, keepers = { cloth = "Alaint", metal = "Brachius" } } end
dr.crafting.belt = function() return nil end
dr.crafting.bag = function() return "backpack" end
support.empty_hands = function() return true end
dr.state = function() return { room = { number = 2026001, title = "Shard Forging Society, Maker's Mark Shop", players = "" } } end
dr.hands = function() return { left = { empty = true }, right = { empty = true } } end
local watches = {}
dr.watch.add = function(name) watches[name] = false end
dr.watch.reset = function(name) watches[name] = false end
dr.watch.get = function(name) return watches[name] and { reason = "match" } or { reason = "pending" } end

local CONTENTS = {
  "Stored Deeds:",
  "   Page -- [Type]       Deed",
  "     23 -- [Fabric]     a deed for some fine electroweave cloth",
  "     24 -- [Fabric]     a deed for some fine electroweave cloth",
  "     26 -- [Fabric]     a deed for some heavy electroweave cloth (400/400 --Alaint)",
  "Currently stored:  3",
  "Maximum:  80",
}
-- The register: the contents list, what ADJUST leaves it as, and the card
-- each page shows once turned to.
local FINAL = {
  "Stored Deeds:",
  "      1 -- [Fabric]     a deed for some fine electroweave cloth",
  "      2 -- [Fabric]     a deed for some fine electroweave cloth",
  "      3 -- [Fabric]     a deed for some heavy electroweave cloth (400/400 --Alaint)",
}
local CARDS = {
  [1] = { "      --=== Fabric Properties ===--", "        Yards:       400", "   Durability:      45 (decent durability)" },
  [2] = { "      --=== Fabric Properties ===--", "        Yards:       99", "   Durability:      45 (decent durability)" },
  [23] = { "      --=== Fabric Properties ===--", "        Yards:       399" },
  [24] = { "      --=== Fabric Properties ===--", "        Yards:       100" },
}
-- Register reads go through the real shared read (it waits for the answer's
-- own first line); the bag stubs below only fake the bag and the crucible.
local real_commands_read = dr.commands.read
local open_page = nil
local sent = {}
-- The crucible (Brachius 2026-11-09): what each get names is what goes in.
-- wrong_piece makes a get answer with another metal ("get silver ingot"
-- giving a silversteel one).
local crucible, last_piece, wrong_piece, held_deed = {}, nil, nil, nil
local queues = {
  ["count my cloth"] = { "You count out 399 yards of material there.", "You count out 399 yards of material there." },
  ["count my second cloth"] = { "You count out 100 yards of material there." },
  ["get deed from my duffel bag"] = { "What were you referring to?" },
  ["tap my deed"] = { "You pick up the cloth.", "The cloth rests safely at your feet." },
}
local function answer_for(command)
  local queue = queues[command]
  if queue then
    local text = table.remove(queue, 1)
    if text then return text end
    return "What were you referring to?"
  end
  if command == "pull my register" then return "You remove a deed for some fine electroweave cloth from your deed register." end
  if string.find(command, "turn my register to page", 1, true) == 1 then return "You flip your deed register to page 23." end
  if command == "turn my register to contents" then return "You flip your deed register to the contents page." end
  if command == "put my deed in my register" then return "You place your electroweave deed inside a demonscale-covered deed register inlaid with palladium sigils." end
  if string.find(command, "write ", 1, true) == 1 then return "You write \"400/400\" on page 23 of your deed register with your seagull quill." end
  if command == "adjust my register" then return "Taking a few moments, you shuffle through the deed register and attempt to bring the pages of documentation into some kind of order." end
  if command == "mark my cloth at 300" then return "You count out 300 yards of the cloth and mark it for cutting." end
  if command == "cut my cloth with my scissors" then return "You carefully cut off 300 pieces from some fine electroweave cloth and place the excess in your backpack." end
  if command == "combine" then return "You combine the bolts of cloth together." end
  if command == "push my cloth with my packet" then return "You push the cloth to the side and tear off a claim notice from your packet.  After affixing the form securely to the cloth, you record it on a deed for your records." end
  if command == "push my ingot with my packet" then return "You push the ingot to the side and tear off a claim notice from your packet.  After affixing the form securely to the ingot, you record it on a deed for your records." end
  if command == "get cloth" then return "You pick up the cloth lying at your feet." end
  local piece = dr.captures("^get (\\S+) (ingot|lump|bar|nugget|fragment|shard|tear) from my duffel bag$", command)
  if piece then
    last_piece = (wrong_piece and wrong_piece[piece[2]]) or piece[2]
    last_piece = last_piece .. " " .. piece[3]
    return "You get a " .. last_piece .. " from inside your duffel bag."
  end
  -- The cut piece is the second ingot (ingot cutter, 2026-11-03).
  if command == "put my second ingot in crucible" then
    crucible[#crucible + 1] = "a " .. tostring(last_piece)
    return "You put your ingot in the crucible."
  end
  local into = dr.captures("^put my (\\S+) in crucible$", command)
  if into then
    crucible[#crucible + 1] = "a " .. tostring(last_piece)
    return "You put your " .. into[2] .. " in the crucible."
  end
  -- Every ingot out of the bag is analyzed (Brachius 2026-12-01); these are pure.
  if command == "analyze my ingot" then
    local metal = dr.captures("^(\\S+)", tostring(last_piece))
    return "The metal appears to be composed of: 100.00% " .. tostring(metal and metal[2]) .. "."
  end
  if string.find(command, "get ", 1, true) == 1 then return "You get it." end
  if string.find(command, "put ", 1, true) == 1 then return "You put it away." end
  error("the probe has no answer for: " .. command)
end
support.command = function(command, patterns)
  sent[#sent + 1] = command
  local turned = dr.captures("^turn my register to page (\\d+)$", command)
  if turned then open_page = tonumber(turned[2]) end
  if command == "turn my register to contents" then open_page = nil end
  if command == "adjust my register" then CONTENTS = FINAL end
  local text = answer_for(command)
  -- A tapped piece goes straight to the crucible (2026-12-01): it is named
  -- after the deed in hand, from its get line or its register page.
  local got_deed = dr.captures("(?i)^You get an? deed for (?:an? |some )?(.+?) from inside", text)
  if got_deed then held_deed = got_deed[2] end
  if command == "pull my register" and open_page then
    for _, line in ipairs(CONTENTS) do
      local entry = dr.captures("^\\s*" .. open_page .. " -- \\[\\w+\\]\\s+a deed for (?:an? |some )?(.+?)\\s*(?:\\(.*\\))?$", line)
      if entry then held_deed = entry[2] end
    end
  end
  if command == "tap my deed" and held_deed then
    local piece = dr.captures("(?:(?:medium|large|huge|massive) )?(\\S+) (ingot|lump|bar|nugget|fragment|shard|tear)$", held_deed)
    if piece then last_piece = piece[2] .. " " .. piece[3] end
  end
  if patterns == nil or #patterns == 0 then return { reason = "match", kind = "success", text = text } end
  for index, pattern in ipairs(patterns) do
    if dr.match(pattern, text) then
      return { reason = "match", pattern_index = index, match = text, text = text, captures = dr.captures(pattern, text), lines = { text } }
    end
  end
  return { reason = "timeout", lines = { text } }
end
-- The cloth run's look for loose metal: nothing loose in the bag.
dr.commands.read = function(command, start, options)
  if command == "read my register" then return real_commands_read(command, start, options) end
  sent[#sent + 1] = command
  assert(command == "look in my duffel bag", "tidy reads only the bag: " .. command)
  return { ok = true, lines = { "There is nothing in there." } }
end
dr.command = function(command, patterns, options)
  sent[#sent + 1] = command
  assert(options and options.complete_on_prompt == true, "block reads wait on the prompt: " .. command)
  if command == "read my register" then
    -- Brachius 2026-11-09: the page turn's prompt arrives late; a read that
    -- does not wait for its own first line ends on it and sees only ">".
    if not options.prompt_after then return { reason = "prompt", lines = { ">" } } end
    return { reason = "prompt", lines = open_page and CARDS[open_page] or CONTENTS }
  end
  if command == "look" then return { reason = "prompt", lines = { "[Shard Forging Society, Maker's Mark Shop]" } } end
  error("the probe has no block answer for: " .. command)
end

local result = dr.activities.run("deed-sort", { argv = { "tidy" }, arguments = "tidy" })
assert(result.ok and result.status == "complete", tostring(result.error or result.status))
assert(result.rebuilt == 1, "one material rebuilt: " .. tostring(result.rebuilt))
local function count(command)
  local n = 0
  for _, c in ipairs(sent) do if c == command then n = n + 1 end end
  return n
end
assert(count("turn my register to page 23") == 2 and count("turn my register to page 24") == 2, "both short pages read, then pulled")
assert(count("pull my register") == 2, "both short pages pulled")
assert(count("turn my register to page 26") == 0, "the full deed is left alone")
assert(count("tap my deed") == 2 and count("get cloth") == 1, "two reclaims, one from the feet")
assert(count("mark my cloth at 300") == 1 and count("cut my cloth with my scissors") == 1, "the bag's pile is cut to what fills the other")
assert(count("get electroweave cloth from my duffel bag") == 3, "cloth is asked for by name: " .. count("get electroweave cloth from my duffel bag"))
assert(count("get cloth from my duffel bag") == 0, "never by the bare word")
assert(count("get electroweave cloth from my backpack") == 1, "the cut's excess is fetched back from where it landed")
assert(count("combine") == 1, "one combine after the cut")
assert(count("push my cloth with my packet") == 2, "a 400 deed and a 99 deed")
assert(count("write 400/400") == 1 and count("write 99/400") == 1, "both new deeds are written up from their cards")
assert(count("get my quill from my backpack") == 1 and count("put my quill in my backpack") == 1, "the quill comes out once")
assert(count("adjust my register") == 1, "the register is sorted at the end")
local function first(command)
  for i, c in ipairs(sent) do if c == command then return i end end
  return nil
end
assert(first("adjust my register") < first("write 400/400"), "the write-up comes after ADJUST, which moves the pages")
assert(first("turn my register to page 1") < first("write 400/400") and first("turn my register to page 2") < first("write 99/400"),
       "each write follows the turn to its page")
assert(count("turn my register to page 3") == 0, "a noted deed is not read or written again")

-- Brachius's metal register (2026-11-03): large, huge and massive selatila
-- shards are one metal, and the pieces are asked for by name from one look
-- in the bag, never by guessing ingot, lump, bar... in turn.
CONTENTS = {
  "Stored Deeds:",
  "      1 -- [Metal]      a deed for a selatila ingot (12/210 --Brachius)",
  "      2 -- [Metal]      a deed for a large platinum nugget",
  "      3 -- [Metal]      a deed for a massive selatila shard",
  "      4 -- [Metal]      a deed for a huge selatila shard",
  "Currently stored:  4",
}
FINAL = {
  "Stored Deeds:",
  "     11 -- [Metal]      a deed for a kertig ingot",
  "     12 -- [Metal]      a deed for a selatila ingot",
  "     13 -- [Metal]      a deed for a large platinum nugget",
  "     14 -- [Stone]      a deed for a large anjisis boulder",
}
-- A metal card as the register shows it: every pure one Brachius read on
-- 2026-12-01 says "certified pure by the MAMAS Company".
local PURE = "This ingot is certified pure by the MAMAS Company."
local function pure_card(volume, extra)
  local card = { "   --=== Metallurgical Properties ===--" }
  if extra then card[#card + 1] = extra end
  card[#card + 1] = "       Volume:       " .. volume
  card[#card + 1] = PURE
  return card
end
CARDS = {
  -- Each short selatila deed is read before it is pulled (Brachius 2026-12-01).
  [1] = pure_card(12),
  [3] = pure_card(9),
  [4] = pure_card(6),
  [11] = pure_card(40, "      Quality:       69 (of above average purity)"),
  [12] = pure_card(27),
  [13] = pure_card(5),
}
open_page = nil
sent = {}
queues = {
  ["get deed from my duffel bag"] = { "What were you referring to?" },
  ["tap my deed"] = { "You pick up the ingot.", "You pick up the shard.", "You pick up the shard." },
  ["count my shard"] = { "About 9 volumes of material make up the selatila shard.",
                         "About 6 volumes of material make up the selatila shard." },
  ["count my ingot"] = { "About 12 volumes of material make up the selatila ingot.",
                         "About 27 volumes of material make up the selatila ingot." },
}
-- The bag as each look finds it: empty at the start (loose metal there is a
-- stop, Brachius 2026-12-01) and empty when the selatila melt starts (nothing
-- left from a first round).
local looks = 0
local BAG = {
  "There is nothing in there.",
  "There is nothing in there.",
}
-- "read my deed" in hand: a pure card unless a run queues others.
local held_cards = {}
local function held_read()
  return { ok = true, lines = table.remove(held_cards, 1) or pure_card(30) }
end
local crucible_start = nil   -- what a crucible look shows before anything went in
local function crucible_look()
  local items = {}
  for _, item in ipairs(crucible_start or {}) do items[#items + 1] = item end
  for _, item in ipairs(crucible) do items[#items + 1] = item end
  if #items == 0 then return { ok = true, lines = { "There is nothing in there." } } end
  local line = items[#items]
  if #items > 1 then line = table.concat(items, ", ", 1, #items - 1) .. " and " .. line end
  return { ok = true, lines = { "In the crucible you see " .. line .. "." } }
end
local crucible_looks = 0
dr.commands.read = function(command, start, options)
  if command == "read my register" then return real_commands_read(command, start, options) end
  sent[#sent + 1] = command
  if command == "look in crucible" then crucible_looks = crucible_looks + 1; return crucible_look() end
  if command == "read my deed" then return held_read() end
  -- The rummage that follows a look lists the same bag by full names (these
  -- bags hold only metal pieces and short-named deeds; the rummage form of a
  -- deed is given in each run's bag line as it would be).
  if command == "rummage my duffel bag" then
    local line = BAG[looks] or BAG[#BAG]
    return { ok = true, lines = { "You rummage through a heavy burlap duffel bag and see " .. string.sub(line, #"In the duffel bag you see " + 1) } }
  end
  assert(command == "look in my duffel bag", "tidy reads only the bag and the crucible: " .. command)
  looks = looks + 1
  return { ok = true, lines = { BAG[looks] or BAG[#BAG] } }
end
local real_run = dr.activities.run
local smelts, smelted = 0, {}
dr.activities.run = function(name, options)
  if name == "smelt" then
    smelts = smelts + 1
    smelted[#smelted + 1] = table.concat(crucible, ", ")
    crucible = {}
    return { ok = true, status = "complete" }
  end
  return real_run(name, options)
end
local old_command = dr.command
dr.command = function(command, patterns, options)
  if command == "look" then
    sent[#sent + 1] = command
    return { reason = "prompt", lines = { "[Shard Forging Society, Crucible]", "You also see an ingot cutter, a pile of fuel and a large waste bucket." } }
  end
  return old_command(command, patterns, options)
end
local metal = dr.activities.run("deed-sort", { argv = { "tidy" }, arguments = "tidy" })
assert(metal.ok and metal.status == "complete", tostring(metal.error or metal.status))
assert(count("turn my register to page 1") == 3 and count("turn my register to page 3") == 3 and count("turn my register to page 4") == 3,
       "every short selatila deed is read, read again right before its pull, then pulled; a 12/210 note is not full")
assert(count("write 40/210") == 1 and count("write 27/210") == 1 and count("write 5/210") == 1, "metal is written from each card's Volume")
assert(count("turn my register to page 14") == 0, "a stone deed has no max here and stays blank")
assert(count("turn my register to page 2") == 0, "a single platinum deed is left alone")
assert(looks == 3, "one look at the start, one when the selatila melt starts, one for the last sweep of the bag: " .. looks)
assert(count("get platinum nugget from my duffel bag") == 0, "a metal with one deed and no loose pieces is left alone")
-- Each tapped piece goes straight to the crucible (2026-12-01), except the
-- first, which waits in the bag until something comes to melt with it.
assert(count("put my ingot in my duffel bag") == 1 and count("put my shard in my duffel bag") == 0,
       "the first piece waits in the bag by its own form; the shards go straight to the crucible")
assert(count("get selatila ingot from my duffel bag") == 1 and count("get selatila shard from my duffel bag") == 0,
       "the waiting piece asked for by name")
for _, form in ipairs({ "ingot", "lump", "bar", "nugget", "fragment", "shard", "tear" }) do
  assert(count("get " .. form .. " from my duffel bag") == 0, "no guessing at " .. form)
end
assert(count("get platinum nugget from my duffel bag") == 0, "the platinum stays out of the selatila melt")
assert(count("put my ingot in crucible") == 1 and count("put my shard in crucible") == 2 and smelts == 1,
       "selatila: the ingot and both shards in one melt")
-- Brachius 2026-11-09: never anything but the one metal in the crucible. The
-- melt held only its own metal, and the crucible was looked at before the
-- first piece and again before the stir.
assert(smelted[1] == "a selatila shard, a selatila ingot, a selatila shard", "the selatila melt: " .. tostring(smelted[1]))
assert(crucible_looks == 3, "an empty look before any tap, before the first piece, and a full look for the melt: " .. crucible_looks)
assert(count("put my deed in my register") == 1 and count("put my deed in my duffel bag") == 0,
       "the new ingot deed goes straight into the register, never through the bag")

-- The crucible guards. Each run is two pure kertig tear deeds in the register
-- (loose pieces in the bag are a stop now, Brachius 2026-12-01), tapped and melted.
local function metal_run(options)
  CONTENTS = options.contents or { "Stored Deeds:",
                                   "      1 -- [Metal]      a deed for a huge kertig tear",
                                   "      2 -- [Metal]      a deed for a huge kertig tear" }
  FINAL = { "Stored Deeds:" }
  CARDS, open_page, sent, looks, smelts, smelted, crucible, crucible_looks =
    options.cards or (options.contents == nil and { [1] = pure_card(20), [2] = pure_card(20) }) or {}, nil, {}, 0, 0, {}, {}, 0
  crucible_start, wrong_piece = options.crucible_start, options.wrong_piece
  held_cards = options.held_cards or {}
  BAG = options.bag or { "There is nothing in there." }
  queues = options.queues or {
    ["get deed from my duffel bag"] = { "What were you referring to?" },
    ["tap my deed"] = { "You pick up the tear.", "You pick up the tear." },
    ["count my tear"] = { "About 20 volumes of material make up the kertig tear.",
                          "About 20 volumes of material make up the kertig tear." },
    ["count my ingot"] = { "About 40 volumes of material make up the kertig ingot." },
  }
  local ran, outcome = pcall(dr.activities.run, "deed-sort", { argv = { "tidy" }, arguments = "tidy" })
  crucible_start, wrong_piece = nil, nil
  return ran, outcome
end
-- A get that answers with another metal: back in the bag, a stop, nothing in.
local ran, outcome = metal_run({ wrong_piece = { kertig = "kertigsteel" } })
local why = tostring(type(outcome) == "table" and outcome.error or outcome)
assert(not ran or outcome.ok ~= true, "a wrong piece stops the run")
assert(string.find(why, "asked for kertig tear and the game gave 'a kertigsteel tear'", 1, true), why)
-- The first tear waits in the bag, the second goes straight in; asked back
-- for the melt, the bag gives another metal.
assert(count("put my tear in crucible") == 1 and smelts == 0, "only the second kertig tear went in, nothing was smelted")
assert(count("put my tear in my duffel bag") == 2, "the first tear waited in the bag, then the wrong piece went back in it")
-- A crucible with something already in it: a stop before the first piece.
ran, outcome = metal_run({ crucible_start = { "a copper nugget" } })
why = tostring(type(outcome) == "table" and outcome.error or outcome)
assert(not ran or outcome.ok ~= true, "a crucible that is not empty stops the run")
assert(string.find(why, "the crucible is not empty (a copper nugget)", 1, true), why)
assert(count("put my tear in crucible") == 0 and smelts == 0, "nothing went in")
-- A run that stopped mid-melt leaves pieces in the crucible: the next run
-- stops before a single deed comes out on top of them.
assert(count("tap my deed") == 0 and count("pull my register") == 0, "nothing tapped or pulled over a crucible that is not empty")
-- Something foreign turns up between the first look and the stir: a stop
-- before the smelt.
local foreign = false
local saved_read = dr.commands.read
dr.commands.read = function(command, start, options)
  if command == "read my register" then return real_commands_read(command, start, options) end
  if command == "look in crucible" and #crucible > 0 and not foreign then
    foreign = true
    crucible_start = { "a copper nugget" }
  end
  return saved_read(command)
end
ran, outcome = metal_run({})
dr.commands.read = saved_read
why = tostring(type(outcome) == "table" and outcome.error or outcome)
assert(not ran or outcome.ok ~= true, "a foreign piece stops the run")
assert(string.find(why, "STOPPED BEFORE SMELTING: the crucible holds a copper nugget, which is not kertig", 1, true), why)
assert(smelts == 0, "no smelt with a foreign piece in the crucible")
-- Brachius's own example (2026-11-09): a short tyrium deed in the register, a
-- tyrium deed and two platinum deeds in the duffel bag. Tyrium first: the
-- register deed and the bag deed are reclaimed and melted together and that
-- deed filed; then platinum, melted on its own. Nothing filed to work from.
ran, outcome = metal_run({
  contents = { "Stored Deeds:", "      1 -- [Metal]      a deed for a tyrium ingot" },
  cards = { [1] = pure_card(30) },
  -- Full names, as the rummage gives them (tidy reads deeds only from it).
  bag = {
    -- At the start, when the tyrium melt starts, when the platinum melt
    -- starts: pieces go straight to the crucible, so only deeds are listed.
    "In the duffel bag you see a deed for a tyrium ingot, a deed for a large platinum nugget and a deed for a platinum nugget",
    "In the duffel bag you see a deed for a tyrium ingot, a deed for a large platinum nugget and a deed for a platinum nugget",
    "In the duffel bag you see a deed for a large platinum nugget and a deed for a platinum nugget.",
  },
  queues = {
    ["get deed from my duffel bag"] = { "What were you referring to?" },
    -- Each metal's bag deeds are got twice: once to be read (and set aside),
    -- then again to be read in hand and tapped (Brachius 2026-12-01).
    ["get tyrium deed from my duffel bag"] = { "You get a deed for a tyrium ingot from inside your duffel bag.",
                                               "What were you referring to?",
                                               "You get a deed for a tyrium ingot from inside your duffel bag.",
                                               "What were you referring to?" },
    ["get platinum deed from my duffel bag"] = { "You get a deed for a large platinum nugget from inside your duffel bag.",
                                                 "You get a deed for a platinum nugget from inside your duffel bag.",
                                                 "What were you referring to?",
                                                 "You get a deed for a large platinum nugget from inside your duffel bag.",
                                                 "You get a deed for a platinum nugget from inside your duffel bag.",
                                                 "What were you referring to?" },
    ["tap my deed"] = { "You pick up the ingot.", "You pick up the ingot.", "You pick up the nugget.", "You pick up the nugget." },
    ["count my ingot"] = { "About 30 volumes of material make up the tyrium ingot.",
                           "About 50 volumes of material make up the tyrium ingot.",
                           "About 80 volumes of material make up the tyrium ingot.",
                           "About 14 volumes of material make up the platinum ingot." },
    ["count my nugget"] = { "About 6 volumes of material make up the platinum nugget.",
                            "About 8 volumes of material make up the platinum nugget." },
  },
})
why = tostring(type(outcome) == "table" and outcome.error or outcome)
assert(ran and outcome.ok, why)
assert(smelted[1] == "a tyrium ingot, a tyrium ingot", "tyrium melted alone: " .. tostring(smelted[1]))
assert(smelted[2] == "a platinum nugget, a platinum nugget", "platinum melted alone: " .. tostring(smelted[2]))
assert(count("put my deed in my register") == 2, "two finished deeds filed: " .. count("put my deed in my register"))
assert(first("put my deed in my register") > first("tap my deed"), "nothing filed before the work starts")
assert(first("put my deed in my register") < first("get platinum deed from my duffel bag"),
       "tyrium is finished and filed before platinum is touched")
-- Brachius's platinum (2026-11-15): nuggets filled the crucible to 208, that
-- ingot was deeded, and the rest became a second deed of 72. Now the 208
-- ingot goes back to the bag, the rest melts, and the cutter takes 138 off
-- the 208 to pour a full 210; the 70 left is the last and is deeded as it is,
-- never smelted alone.
ran, outcome = metal_run({
  contents = { "Stored Deeds:",
               "      1 -- [Metal]      a deed for a platinum nugget",
               "      2 -- [Metal]      a deed for a platinum nugget",
               "      3 -- [Metal]      a deed for a platinum nugget" },
  cards = { [1] = pure_card(100), [2] = pure_card(108), [3] = pure_card(72) },
  bag = { "There is nothing in there." },
  queues = {
    ["get deed from my duffel bag"] = { "What were you referring to?" },
    ["tap my deed"] = { "You pick up the nugget.", "You pick up the nugget.", "You pick up the nugget." },
    ["count my nugget"] = { "About 100 volumes of material make up the platinum nugget.",
                            "About 108 volumes of material make up the platinum nugget.",
                            "About 72 volumes of material make up the platinum nugget.",
                            "About 72 volumes of material make up the platinum nugget." },
    ["count my ingot"] = { "About 208 volumes of material make up the platinum ingot.",
                           "About 208 volumes of material make up the platinum ingot.",
                           "About 210 volumes of material make up the platinum ingot.",
                           "About 70 volumes of material make up the platinum ingot." },
    ["turn cutter to 138"] = { "You dial the device to 138 and ready it for cutting." },
    ["push my ingot with cutter"] = { "The ingot cutter cuts the ingot into two pieces." },
  },
})
why = tostring(type(outcome) == "table" and outcome.error or outcome)
assert(ran and outcome.ok, why)
assert(smelts == 2, "two melts: " .. smelts)
assert(smelted[1] == "a platinum nugget, a platinum nugget", "the first melt stops at 208: " .. tostring(smelted[1]))
assert(smelted[2] == "a platinum nugget, a platinum ingot", "the 72 and 138 cut off the 208: " .. tostring(smelted[2]))
assert(count("turn cutter to 138") == 1 and count("push my ingot with cutter") == 1, "the cutter tops the melt up to 210")
assert(count("push my ingot with my packet") == 2 and count("put my deed in my register") == 2,
       "two deeds: the 210 and the 70 left")
assert(first("push my ingot with my packet") > first("turn cutter to 138"), "the short 208 is never deeded")
-- Brachius 2026-12-01: deeds back from the vault have no notes. Every damite deed
-- is read first; the 210 stays on its page, never tapped (a reclaimed 210
-- cannot go straight back on a deed). The 209 and the 30 are pulled, 1 is cut
-- off the 30 to pour a full 210, and the 29 left is deeded as it is.
ran, outcome = metal_run({
  contents = { "Stored Deeds:",
               "      1 -- [Metal]      a deed for a damite ingot",
               "      2 -- [Metal]      a deed for a damite ingot",
               "      3 -- [Metal]      a deed for a damite ingot" },
  cards = { [1] = pure_card(210), [2] = pure_card(209), [3] = pure_card(30) },
  bag = { "There is nothing in there." },
  queues = {
    ["get deed from my duffel bag"] = { "What were you referring to?" },
    ["tap my deed"] = { "You pick up the ingot.", "You pick up the ingot." },
    ["count my ingot"] = { "About 209 volumes of material make up the damite ingot.",
                           "About 30 volumes of material make up the damite ingot.",
                           "About 210 volumes of material make up the damite ingot.",
                           "About 29 volumes of material make up the damite ingot." },
    ["turn cutter to 1"] = { "You dial the device to 1 and ready it for cutting." },
    ["push my ingot with cutter"] = { "The ingot cutter cuts the ingot into two pieces." },
  },
})
why = tostring(type(outcome) == "table" and outcome.error or outcome)
assert(ran and outcome.ok, why)
assert(count("turn my register to page 1") == 1, "the 210 is read and never turned to again: " .. count("turn my register to page 1"))
assert(count("pull my register") == 2 and count("tap my deed") == 2, "only the 209 and the 30 are pulled and tapped")
assert(smelts == 1 and smelted[1] == "a damite ingot, a damite ingot", "one melt, the 209 and the 1 cut off: " .. tostring(smelted[1]))
assert(count("turn cutter to 1") == 1 and count("push my ingot with my packet") == 2, "a 210 and the 29 left are deeded")
-- Brachius's register once rebuilt (2026-11-03): nothing to rebuild, and the
-- write-up still runs; the page he wrote by hand is skipped.
local function tidy_on(contents, cards)
  CONTENTS, FINAL, CARDS, open_page = contents, contents, cards, nil
  sent = {}
  queues = { ["get deed from my duffel bag"] = { "What were you referring to?" } }
  dr.commands.read = function(command, start, options)
    if command == "read my register" then return real_commands_read(command, start, options) end
    return { ok = true, lines = { "There is nothing in there." } }
  end
  return pcall(real_run, "deed-sort", { argv = { "tidy" }, arguments = "tidy" })
end
local ok, written = tidy_on({
  "Stored Deeds:",
  "      1 -- [Metal]      a deed for a medium agonite bar (3/210 --Brachius)",
  "      2 -- [Metal]      a deed for a huge audrualm shard",
  "      3 -- [Metal]      a deed for a damite ingot",
}, {
  [1] = pure_card(3),
  [2] = pure_card(6),
  [3] = pure_card(50),
})
assert(ok and written.ok and written.rebuilt == 0, tostring(type(written) == "table" and written.error or written))
assert(count("write 6/210") == 1 and count("write 50/210") == 1, "the blank pages are written with nothing to rebuild")
-- Every metal page is read at the write-up (an old "3/210" may be on a mixed
-- deed, Brachius 2026-12-01); a pure one already written is not written again.
assert(count("write 3/210") == 0 and count("turn my register to page 1") == 1, "the page already written is read, not rewritten")
assert(count("pull my register") == 0, "nothing is pulled")
-- A card with no amount is a stop that shows the card, never a guess.
local carded, stopped = tidy_on({ "Stored Deeds:", "      1 -- [Metal]      a deed for a huge audrualm shard" },
                                { [1] = { "   --=== Metallurgical Properties ===--" } })
assert(not carded or stopped.ok ~= true, "a card with no amount stops the run")
assert(count("write 6/210") == 0, "no write without an amount")

-- MIXED METAL (Brachius 2026-12-01: "if it mixes a mixed ingot with a pure one
-- that would be catastrophic and could erase years of work"). A small model
-- of Brachius's register and duffel bag, with the cards he read that day:
-- every deed is an object, so the checks are on what really happened to
-- each one (pulled, tapped, melted), not on command counts.
local function mixed_model(setup)
  local m = { pages = {}, bag = {}, parked = {}, tapped = {}, pulled = {}, melts = {}, crucible = {}, sent = {}, held = nil, open = nil,
              second = nil, cut = nil, bag_metal_max = 0, deeded = {} }
  -- The metal in the bag, by volume (Brachius 2026-12-01: 318 platinum went
  -- in, a 151 ingot on top was "too heavy").
  local function bag_metal()
    local total = 0
    for _, item in ipairs(m.bag) do if not item.text then total = total + item.volume end end
    return total
  end
  for page, entry in pairs(setup.pages or {}) do m.pages[page] = { deed = entry.deed, note = entry.note or "" } end
  for _, item in ipairs(setup.bag or {}) do m.bag[#m.bag + 1] = item end
  local function card(deed, note)
    local lines = { "A" .. string.sub(deed.text, 2) .. " reads:", "   --=== Metallurgical Properties ===--",
                    "       Volume:       " .. deed.volume }
    if deed.mix then lines[#lines + 1] = "The metal appears to be composed of: " .. deed.mix .. "."
    elseif not deed.uncertified then lines[#lines + 1] = PURE end
    if deed.fresh then
      lines[#lines + 1] = "You think it will still take another 9 roisaen before the item is ready for reclaiming in any Society Hall."
    else
      lines[#lines + 1] = "You think the item is ready for reclaiming in any Society Hall by now."
    end
    if note and note ~= "" then lines[#lines + 1] = note end
    return lines
  end
  local function name_of(item) return item.deed_text or ("a " .. item.metal .. " " .. item.form) end
  local function contents()
    local lines, stored = { "Stored Deeds:", "   Page -- [Type]       Deed" }, 0
    for page = 1, 100 do
      local entry = m.pages[page]
      if entry then
        stored = stored + 1
        lines[#lines + 1] = string.format("%7d -- [Metal]      %s%s", page, entry.deed.text,
                                          entry.note ~= "" and (" (" .. entry.note .. ")") or "")
      end
    end
    lines[#lines + 1] = "Currently stored:  " .. stored
    return lines
  end
  local function listing(items, prefix)
    if #items == 0 then return "There is nothing in there." end
    local names = {}
    for _, item in ipairs(items) do names[#names + 1] = item.text or name_of(item) end
    local line = names[#names]
    if #names > 1 then line = table.concat(names, ", ", 1, #names - 1) .. " and " .. line end
    return prefix .. line .. "."
  end
  local function take(list, word, nth)
    local seen = 0
    for i, item in ipairs(list) do
      if item.text and string.find(item.text, word, 1, true) then
        seen = seen + 1
        if seen == nth then return table.remove(list, i) end
      end
    end
    return nil
  end
  local ORDINAL = { first = 1, second = 2, third = 3, fourth = 4, fifth = 5 }
  local function answer(command)
    if command == "get my register from my backpack" then return "You get a snakeskin deed register from inside your backpack." end
    if command == "put my register in my backpack" then return "You put your register in your backpack." end
    if command == "turn my register to contents" then m.open = nil; return "You flip your deed register to the contents page." end
    local turned = dr.captures("^turn my register to page (\\d+)$", command)
    if turned then m.open = tonumber(turned[2]); return "You flip your deed register to page " .. turned[2] .. "." end
    if command == "pull my register" then
      local entry = m.pages[m.open]
      if not entry then return "There is nothing on that page." end
      m.pages[m.open] = nil
      m.held = entry.deed
      m.pulled[#m.pulled + 1] = entry.deed
      return "You remove " .. entry.deed.text .. " from your deed register."
    end
    if command == "put my deed in my register" then
      for page = 1, 100 do
        if not m.pages[page] then m.pages[page] = { deed = m.held, note = "" }; break end
      end
      m.held = nil
      return "You place your deed inside a snakeskin deed register embossed with a crafting Human."
    end
    local written = dr.captures("^write (.+)$", command)
    if written then
      m.pages[m.open].note = written[2] .. " --Brachius"
      return "You write \"" .. written[2] .. "\" on page " .. m.open .. " of your deed register with your seagull quill."
    end
    -- The game's own answers (Brachius 2026-12-01, page 5).
    if command == "rub my register" then
      local entry = m.pages[m.open]
      if not entry or entry.note == "" then return "You rub a snakeskin deed register embossed with a crafting Human." end
      local words = entry.note
      if not setup.rub_fails then entry.note = "" end
      return "You rub away the words \"" .. words .. "\" from page " .. m.open .. " of your deed register."
    end
    if command == "adjust my register" then return "Taking a few moments, you shuffle through the deed register and attempt to bring the pages of documentation into some kind of order." end
    if command == "get deed from my duffel bag" then
      for i, item in ipairs(m.bag) do
        if item.text then m.held = table.remove(m.bag, i); return "You get " .. m.held.text .. " from inside your duffel bag." end
      end
      return "What were you referring to?"
    end
    local got = dr.captures("^get (?:(first|second|third|fourth|fifth) )?(\\S+) deed from my (duffel bag|backpack)$", command)
    if got then
      local nth = ORDINAL[got[2] or ""] or 1
      local deed = take(got[4] == "backpack" and m.parked or m.bag, got[3], nth)
      if not deed then return "What were you referring to?" end
      m.held = deed
      return "You get " .. deed.text .. " from inside your " .. got[4] .. "."
    end
    if command == "put my deed in my backpack" then m.parked[#m.parked + 1] = m.held; m.held = nil; return "You put your deed in your backpack." end
    if command == "put my deed in my duffel bag" then m.bag[#m.bag + 1] = m.held; m.held = nil; return "You put your deed in your duffel bag." end
    if command == "tap my deed" then
      local deed = m.held
      if deed.fresh then return "The worker explains that item won't be available in the Society's depot for another 9 roisaen." end
      m.tapped[#m.tapped + 1] = deed
      m.held = { metal = deed.metal, form = deed.form, volume = deed.volume, mixed = deed.mix ~= nil or deed.uncertified == true }
      -- An ingot is dragged over on a sled; a nugget is handed over.
      if deed.form == "ingot" then
        m.floor = m.held; m.held = nil
        return "An attendant arrives, takes your deed and motions to two burly workers.  The workers carefully load a " .. deed.metal .. " ingot onto a sled and drag it over in front of you.  The ingot rests safely at your feet."
      end
      return "An attendant arrives, takes your deed and motions to two burly workers.  The workers carefully load a " .. deed.metal .. " " .. deed.form .. " onto a sled and drag it over in front of you.  You pick up the " .. deed.form .. "."
    end
    if command == "get ingot" and m.floor then m.held = m.floor; m.floor = nil; return "You pick up the ingot lying at your feet." end
    local stowed = dr.captures("^put my (\\S+) in my duffel bag$", command)
    if stowed and m.held and m.held.metal and not m.held.text then
      if setup.bag_limit and bag_metal() + m.held.volume > setup.bag_limit then return "That's too heavy to go in there!" end
      m.bag[#m.bag + 1] = m.held; m.held = nil
      if bag_metal() > m.bag_metal_max then m.bag_metal_max = bag_metal() end
      return "You put your " .. stowed[2] .. " in your duffel bag."
    end
    -- The ingot cutter: the cut piece is "my second ingot", the rest "my ingot".
    local dial = dr.captures("^turn cutter to (\\d+)$", command)
    if dial then m.cut = tonumber(dial[2]); return "You dial the device to " .. dial[2] .. " and ready it for cutting." end
    if command == "push my ingot with cutter" then
      assert(m.held and m.held.form == "ingot" and m.cut and m.cut < m.held.volume, "a cut that cannot be made")
      m.second = { metal = m.held.metal, form = "ingot", volume = m.cut, mixed = m.held.mixed }
      m.held.volume = m.held.volume - m.cut
      return "The ingot cutter cuts the ingot into two pieces."
    end
    -- The crucible: 22 pieces or 210 volume at most ("would be dangerous").
    local into = dr.captures("^put my (second )?(\\S+) in crucible$", command)
    if into then
      local second = into[2] ~= nil and into[2] ~= ""
      local item = second and m.second or m.held
      assert(item and item.metal and not item.text, "put in the crucible: no piece in hand")
      local total = 0
      for _, piece in ipairs(m.crucible) do total = total + piece.volume end
      if #m.crucible + 1 > 22 or total + item.volume > 210 then return "Smelting such a volume would be dangerous." end
      m.crucible[#m.crucible + 1] = item
      if second then m.second = nil else m.held = nil end
      return "You put your " .. into[3] .. " in the crucible."
    end
    local piece = dr.captures("^get (\\S+) (ingot|lump|bar|nugget|fragment|shard|tear) from my duffel bag$", command)
    if piece then
      for i, item in ipairs(m.bag) do
        if not item.text and item.metal == piece[2] and item.form == piece[3] then
          m.held = table.remove(m.bag, i)
          return "You get " .. name_of(m.held) .. " from inside your duffel bag."
        end
      end
      return "What were you referring to?"
    end
    -- ANALYZE, as Brachius's 151 ingot answered (2026-12-01).
    if command == "analyze my ingot" then
      local piece = m.held
      assert(piece and piece.form == "ingot" and not piece.text, "analyze: no ingot in hand")
      m.analyzed = (m.analyzed or 0) + 1
      local mix = piece.mixed and (piece.mix or "67.00% glaes, and 32.99% oravir") or ("100.00% " .. piece.metal)
      return "The metal appears to be composed of: " .. mix .. "."
    end
    local counted = dr.captures("^count my (\\S+)$", command)
    if counted then return "About " .. m.held.volume .. " volumes of material make up the " .. m.held.metal .. " " .. counted[2] .. "." end
    local pushed = dr.captures("^push my (\\S+) with my packet$", command)
    if pushed then
      local piece = m.held
      assert(piece and piece.form == pushed[2], "push with the packet: not in hand")
      -- A new deed cannot be tapped for 9 roisaen, and its card shows the
      -- piece's mix when it has one.
      m.held = { text = "a deed for a " .. piece.metal .. " " .. piece.form, metal = piece.metal, form = piece.form, volume = piece.volume,
                 fresh = true, mix = piece.mixed and (piece.mix or "67.00% glaes, and 32.99% oravir") or nil }
      m.deeded[#m.deeded + 1] = piece.volume
      if piece.mixed then m.mixed_deeded = (m.mixed_deeded or 0) + 1 end
      return "You push the " .. pushed[2] .. " to the side and tear off a claim notice from your packet.  After affixing the form securely to the " .. pushed[2] .. ", you record it on a deed for your records."
    end
    if string.find(command, "get my ", 1, true) == 1 then return "You get it from inside your backpack." end
    if string.find(command, "put my ", 1, true) == 1 then return "You put it in your backpack." end
    error("the mixed-metal model has no answer for: " .. command, 0)
  end
  local saved_command, saved_block, saved_read, saved_run, saved_wait = support.command, dr.command, dr.commands.read, dr.activities.run, dr.wait_ms
  local saved_hands = dr.hands
  -- A piece in hand at the start (a run that died holding it).
  m.held = setup.held
  dr.hands = function()
    local right = { empty = true }
    if m.held then right = { empty = false, noun = m.held.text and "deed" or m.held.form } end
    return { right = right, left = { empty = true } }
  end
  -- The 9 roisaen wait: every fresh deed becomes ready.
  dr.wait_ms = function(ms)
    if ms >= 60000 then
      m.waited = (m.waited or 0) + 1
      m.melts_before_wait = m.melts_before_wait or #m.melts
      for _, entry in pairs(m.pages) do entry.deed.fresh = nil end
      for _, list in ipairs({ m.bag, m.parked }) do for _, item in ipairs(list) do item.fresh = nil end end
      if m.held then m.held.fresh = nil end
    end
  end
  support.command = function(command, patterns)
    m.sent[#m.sent + 1] = command
    local text = answer(command)
    for index, pattern in ipairs(patterns or {}) do
      if dr.match(pattern, text) then
        return { reason = "match", pattern_index = index, match = text, text = text, captures = dr.captures(pattern, text), lines = { text } }
      end
    end
    return { reason = "timeout", lines = { text } }
  end
  dr.command = function(command, _, options)
    m.sent[#m.sent + 1] = command
    if command == "look" then
      return { reason = "prompt", lines = { "[Shard Forging Society, Crucible]", "You also see an ingot cutter, a pile of fuel and a large waste bucket." } }
    end
    assert(command == "read my register", "only the register and the room are read: " .. command)
    if not (options and options.prompt_after) then return { reason = "prompt", lines = { ">" } } end
    if m.open then
      local entry = m.pages[m.open]
      if not entry then return { reason = "prompt", lines = { "That page is blank." } } end
      return { reason = "prompt", lines = card(entry.deed, entry.note) }
    end
    return { reason = "prompt", lines = contents() }
  end
  dr.commands.read = function(command, start, options)
    if command == "read my register" then return real_commands_read(command, start, options) end
    m.sent[#m.sent + 1] = command
    if command == "read my deed" then
      assert(m.held and m.held.text, "read my deed with no deed in hand")
      return { ok = true, lines = card(m.held) }
    end
    if command == "look in crucible" then return { ok = true, lines = { listing(m.crucible, "In the crucible you see ") } } end
    if command == "rummage my duffel bag" then
      return { ok = true, lines = { listing(m.bag, "You rummage through a heavy burlap duffel bag and see ") } }
    end
    assert(command == "look in my duffel bag", "tidy reads only the bag, the crucible and deeds: " .. command)
    return { ok = true, lines = { listing(m.bag, "In the duffel bag you see ") } }
  end
  dr.activities.run = function(name, options)
    if name ~= "smelt" then return saved_run(name, options) end
    local total, mixed = 0, false
    for _, item in ipairs(m.crucible) do
      total = total + item.volume
      if item.mixed then mixed = true end
    end
    m.melts[#m.melts + 1] = m.crucible
    m.held = { metal = m.crucible[1].metal, form = "ingot", volume = total, mixed = mixed }
    m.crucible = {}
    return { ok = true, status = "complete" }
  end
  local ran, outcome = pcall(real_run, "deed-sort", { argv = { "tidy" }, arguments = "tidy" })
  support.command, dr.command, dr.commands.read, dr.activities.run, dr.wait_ms = saved_command, saved_block, saved_read, saved_run, saved_wait
  dr.hands = saved_hands
  m.ran, m.outcome = ran, outcome
  m.why = tostring(type(outcome) == "table" and outcome.error or outcome)
  return m
end
local function glaes(volume, mix, extra)
  local deed = { text = "a deed for a glaes ingot", metal = "glaes", form = "ingot", volume = volume, mix = mix }
  for key, value in pairs(extra or {}) do deed[key] = value end
  return deed
end
local GLAES_MIX = "67.00% glaes, and 32.99% oravir"          -- Brachius's page 25 card
local DAMITE_MIX = "67.07% damite, 1.90% platinum, and 31.01% gold"
local reg_pure = glaes(65)                                    -- his page 6: 65/210, certified pure
local reg_mixed = glaes(2, GLAES_MIX)                         -- his page 25, his own note, no volume
local reg_unknown = glaes(40, nil, { uncertified = true })    -- a card with neither line
local reg_damite = { text = "a deed for a damite ingot", metal = "damite", form = "ingot", volume = 88, mix = DAMITE_MIX }
local bag_mixed = glaes(2, GLAES_MIX)                         -- his second vault deed
local bag_pure = glaes(112)                                   -- his first vault deed, certified pure
local m = mixed_model({
  pages = {
    [1] = { deed = reg_pure, note = "65/210 --Brachius" },
    [2] = { deed = reg_mixed, note = "67% glaes 32.99% oravir --Brachius" },
    [3] = { deed = reg_damite },
    [5] = { deed = reg_unknown },
  },
  bag = { bag_mixed, bag_pure },
})
assert(m.ran and m.outcome.ok, "the mixed-metal run: " .. m.why)
for _, deed in ipairs(m.tapped) do
  assert(deed.mix == nil and not deed.uncertified, "a deed that is not certified pure was tapped: " .. deed.text .. " " .. tostring(deed.mix))
end
assert(#m.tapped == 2 and m.tapped[1] == bag_pure and m.tapped[2] == reg_pure, "only the two certified-pure glaes deeds were tapped: " .. #m.tapped)
for _, deed in ipairs(m.pulled) do
  assert(deed == reg_pure, "a register deed other than the pure 65 was pulled: " .. tostring(deed.volume))
end
assert(#m.melts == 1 and #m.melts[1] == 2, "one melt of two pieces: " .. #m.melts)
for _, piece in ipairs(m.melts[1]) do assert(not piece.mixed, "a mixed piece reached the crucible") end
assert(m.melts[1][1].volume + m.melts[1][2].volume == 177, "the 112 and the 65 melted together")
local function page_of(deed)
  for page, entry in pairs(m.pages) do if entry.deed == deed then return page, entry.note end end
  return nil
end
local _, note = page_of(reg_mixed)
assert(note == "2/210 mixed 67% glaes 32.99% oravir --Brachius", "page 25's note rubbed and rewritten with its volume: " .. tostring(note))
_, note = page_of(bag_mixed)
assert(note == "2/210 mixed 67% glaes 32.99% oravir --Brachius", "the bag's mixed deed filed untouched and noted: " .. tostring(note))
_, note = page_of(reg_damite)
assert(note == "88/210 mixed 67.07% damite 1.90% platinum 31.01% gold --Brachius", "the mixed damite noted: " .. tostring(note))
_, note = page_of(reg_unknown)
assert(note == "", "a card with neither line is left as it is: " .. tostring(note))
local new_deed_note
for _, entry in pairs(m.pages) do
  if entry.deed.volume == 177 then new_deed_note = entry.note end
end
assert(new_deed_note == "177/210 --Brachius", "the new pure 177 deed is in the register and noted: " .. tostring(new_deed_note))
assert(#m.bag == 0 and m.held == nil, "nothing left in the bag or in hand")
-- Loose metal in the bag (Brachius 2026-12-01: "only ingots can be mixed"): a
-- loose mixed glaes ingot beside a loose pure ingot and a loose shard. Every
-- ingot out of the bag is analyzed; the mixed one goes on a deed into the
-- register untouched and is noted, the pure ingot and the shard (never
-- analyzed) melt with the two register deeds.
local loose_mixed = { metal = "glaes", form = "ingot", volume = 2, mixed = true, mix = GLAES_MIX }
m = mixed_model({
  pages = { [1] = { deed = glaes(30) }, [2] = { deed = glaes(40) } },
  bag = { loose_mixed, { metal = "glaes", form = "ingot", volume = 50 }, { metal = "glaes", form = "shard", volume = 9 } },
})
assert(m.ran and m.outcome.ok, "the loose-metal run: " .. m.why)
for _, melt in ipairs(m.melts) do
  for _, piece in ipairs(melt) do assert(piece ~= loose_mixed and not piece.mixed, "the loose mixed ingot reached the crucible") end
end
assert(m.analyzed == 2, "both loose ingots analyzed, the shard never: " .. tostring(m.analyzed))
assert(m.mixed_deeded == 1, "the mixed ingot went on a deed: " .. tostring(m.mixed_deeded))
local mixed_note_found, pure_note_found = nil, nil
for _, entry in pairs(m.pages) do
  if entry.deed.volume == 2 then mixed_note_found = entry.note end
  if entry.deed.volume == 129 then pure_note_found = entry.note end
end
assert(mixed_note_found == "2/210 mixed 67% glaes 32.99% oravir --Brachius", "the mixed ingot's deed noted: " .. tostring(mixed_note_found))
assert(pure_note_found == "129/210 --Brachius", "30 + 40 + 50 + 9 melted into one deed: " .. tostring(pure_note_found))
assert(#m.bag == 0 and m.held == nil and #m.crucible == 0, "loose run: nothing left anywhere")
-- Two mixed deeds alone: nothing is tapped or melted, both are noted.
m = mixed_model({
  pages = { [1] = { deed = glaes(2, GLAES_MIX) } },
  bag = { glaes(5, GLAES_MIX) },
})
assert(m.ran and m.outcome.ok, "the mixed-only run: " .. m.why)
assert(#m.tapped == 0 and #m.pulled == 0 and #m.melts == 0, "mixed deeds are never tapped, pulled or melted")
-- A rub that leaves the note: a stop, and nothing is written over it.
m = mixed_model({
  pages = { [1] = { deed = glaes(2, GLAES_MIX), note = "67% glaes 32.99% oravir --Brachius" } },
  rub_fails = true,
})
assert(not m.ran or m.outcome.ok ~= true, "a rub that leaves the note stops the run")
assert(string.find(m.why, "is still there after 'rub my register'", 1, true), m.why)
for _, command in ipairs(m.sent) do assert(string.find(command, "write ", 1, true) ~= 1, "a note was written after a failed rub: " .. command) end
-- Brachius's platinum (2026-12-01): a 183 ingot deed and 25 nugget deeds in
-- the duffel bag, read and tapped one by one into the bag (318 volume), then
-- page 16's 151 ingot was "too heavy to go in there!" and the run died. Now
-- each piece goes straight to the crucible and every 210 is poured at once:
-- the bag here refuses anything past the 318 it really took, and the 469
-- becomes 210, 210 and the 49 left. Page 17's 210 is never touched.
local function platinum(size, volume)
  return { text = "a deed for a " .. (size and (size .. " ") or "") .. "platinum " .. (size and "nugget" or "ingot"),
           metal = "platinum", form = size and "nugget" or "ingot", volume = volume }
end
local plat_bag = { platinum(nil, 183) }
for _, pair in ipairs({ { "large", 4 }, { "huge", 5 }, { "huge", 5 }, { "huge", 5 }, { "huge", 5 }, { "large", 4 },
                        { "massive", 10 }, { "huge", 5 }, { "huge", 5 }, { "medium", 3 }, { "massive", 10 },
                        { "massive", 10 }, { "large", 4 }, { "huge", 5 }, { "huge", 5 }, { "huge", 5 }, { "large", 4 },
                        { "huge", 5 }, { "massive", 10 }, { "huge", 5 }, { "large", 4 }, { "large", 4 }, { "huge", 5 },
                        { "medium", 3 }, { "huge", 5 } }) do
  plat_bag[#plat_bag + 1] = platinum(pair[1], pair[2])
end
local page16, page17 = platinum(nil, 151), platinum(nil, 210)
-- His magic ingots, pages 30-32, noted by hand: mixed, never touched.
local magic30, magic31, magic32 = platinum(nil, 100), platinum(nil, 60), platinum(nil, 5)
magic30.mix = "99.00% platinum, and 1.00% quelium"
magic31.mix = "1.00% tyrium, and 99.00% platinum"
magic32.mix = "1.00% tyrium, and 99.00% platinum"
m = mixed_model({
  pages = { [16] = { deed = page16, note = "151/210 --Brachius" }, [17] = { deed = page17, note = "210/210 --Brachius" },
            [30] = { deed = magic30, note = "magic ingot 99% platinum 1% quelium --Brachius" },
            [31] = { deed = magic31, note = "magic - 1% tyrium 99% platinum --Brachius" },
            [32] = { deed = magic32, note = "magic - 1% tyrium 99% platinum only 5 volumes --Brachius" } },
  bag = plat_bag,
  bag_limit = 318,
})
assert(m.ran and m.outcome.ok, "Brachius's platinum: " .. m.why)
assert(#m.tapped == 27, "all 26 bag deeds and page 16 tapped: " .. #m.tapped)
assert(#m.pulled == 1 and m.pulled[1] == page16, "only page 16 pulled")
for _, deed in ipairs(m.tapped) do assert(deed.mix == nil, "a magic ingot was tapped") end
for _, magic in ipairs({ magic30, magic31, magic32 }) do
  local _, magic_note = page_of(magic)
  assert(magic_note and string.find(magic_note, "mixed", 1, true), "a magic ingot stays on its page, noted mixed: " .. tostring(magic_note))
end
local total_deeded = 0
for _, volume in ipairs(m.deeded) do total_deeded = total_deeded + volume end
assert(total_deeded == 469, "every volume deeded again: " .. total_deeded)
table.sort(m.deeded)
assert(#m.deeded == 3 and m.deeded[1] == 49 and m.deeded[2] == 210 and m.deeded[3] == 210,
       "210, 210 and the 49 left: " .. table.concat(m.deeded, ", "))
for _, melt in ipairs(m.melts) do
  for _, piece in ipairs(melt) do assert(piece.metal == "platinum" and not piece.mixed, "only pure platinum in the crucible") end
end
assert(m.bag_metal_max <= 318, "the bag never held more than it really took: " .. m.bag_metal_max)
assert(m.bag_metal_max < 230, "the bag holds leftovers only, never the whole metal: " .. m.bag_metal_max)
assert(#m.bag == 0 and m.held == nil and m.floor == nil and #m.crucible == 0, "nothing left in the bag, in hand, on the floor or in the crucible")
local _, page17_note = page_of(page17)
assert(page17_note == "210/210 --Brachius", "page 17's 210 is left on its page: " .. tostring(page17_note))
-- Brachius exactly as the dead run left him (2026-12-01): the 183 ingot and
-- the 25 nuggets loose in the bag (318), page 16 pulled and its 151 ingot in
-- hand. The bag refuses the 151, so it goes on a deed (fresh for 9 roisaen);
-- the loose pieces melt (the 183 analyzed, the nuggets not), and after the
-- wait the 151 deed tops up the short pour: 210, 210 and 49 again.
local dead_bag = {}
local nugget_sizes = { 4, 5, 5, 5, 5, 4, 10, 5, 5, 3, 10, 10, 4, 5, 5, 5, 4, 5, 10, 5, 4, 4, 5, 3, 5 }
dead_bag[1] = { metal = "platinum", form = "ingot", volume = 183 }
for _, volume in ipairs(nugget_sizes) do dead_bag[#dead_bag + 1] = { metal = "platinum", form = "nugget", volume = volume } end
m = mixed_model({
  pages = { [17] = { deed = platinum(nil, 210), note = "210/210 --Brachius" } },
  bag = dead_bag,
  held = { metal = "platinum", form = "ingot", volume = 151 },
  bag_limit = 318,
})
assert(m.ran and m.outcome.ok, "Brachius as the dead run left him: " .. m.why)
assert(m.waited == 1, "one wait for the 151's new deed: " .. tostring(m.waited))
total_deeded = 0
for _, volume in ipairs(m.deeded) do total_deeded = total_deeded + volume end
-- The 151 is deeded once on the way (fresh), then melted: 469 + 151.
assert(total_deeded == 469 + 151, "every volume deeded: " .. total_deeded)
local finished = {}
for _, entry in pairs(m.pages) do finished[#finished + 1] = entry.deed.volume end
table.sort(finished)
assert(table.concat(finished, ",") == "49,210,210,210", "the register ends with 210, 210, 49 and page 17's 210: " .. table.concat(finished, ","))
assert(m.analyzed >= 1, "the loose 183 ingot was analyzed")
assert(m.bag_metal_max <= 318, "the bag never went past 318: " .. m.bag_metal_max)
assert(#m.bag == 0 and m.held == nil and m.floor == nil and #m.crucible == 0, "dead-run state: nothing left anywhere")
-- His quelium (the same rummage): 4 ingot deeds and 26 lump deeds, more
-- pieces than the crucible takes (22). Short pours wait in the bag and are
-- topped up; nothing is lost and nothing is left over.
local function quelium(size, form, volume)
  return { text = "a deed for a " .. (size and (size .. " ") or "") .. "quelium " .. form, metal = "quelium", form = form, volume = volume }
end
local quel_bag = { quelium(nil, "ingot", 120), quelium(nil, "ingot", 90), quelium(nil, "ingot", 60), quelium(nil, "ingot", 33) }
local LUMP = { L = { "large", 4 }, M = { "massive", 10 }, H = { "huge", 5 }, D = { "medium", 3 } }
for _, letter in ipairs({ "L", "M", "H", "L", "H", "H", "M", "L", "D", "H", "M", "L", "H", "M", "D", "H", "L", "L", "H",
                          "H", "L", "H", "D", "H", "M", "H" }) do
  quel_bag[#quel_bag + 1] = quelium(LUMP[letter][1], "lump", LUMP[letter][2])
end
local quel19 = quelium(nil, "ingot", 25)
m = mixed_model({
  pages = { [18] = { deed = quelium(nil, "ingot", 210), note = "210/210 --Brachius" }, [19] = { deed = quel19, note = "25/210 --Brachius" } },
  bag = quel_bag,
  bag_limit = 318,
})
assert(m.ran and m.outcome.ok, "Brachius's quelium: " .. m.why)
assert(#m.tapped == 31, "30 bag deeds and page 19 tapped: " .. #m.tapped)
total_deeded = 0
for _, volume in ipairs(m.deeded) do total_deeded = total_deeded + volume end
assert(total_deeded == 470, "every quelium volume deeded again: " .. total_deeded)
table.sort(m.deeded)
assert(#m.deeded == 3 and m.deeded[1] == 50 and m.deeded[2] == 210 and m.deeded[3] == 210,
       "210, 210 and the 50 left: " .. table.concat(m.deeded, ", "))
for _, melt in ipairs(m.melts) do assert(#melt <= 22, "a melt of more than 22 pieces") end
assert(m.bag_metal_max < 230, "quelium: the bag holds leftovers only: " .. m.bag_metal_max)
assert(#m.bag == 0 and m.held == nil and m.floor == nil and #m.crucible == 0, "quelium: nothing left anywhere")
-- A fresh deed among them: the first round empties the crucible and the
-- short pour waits in the bag; after the wait the fresh deed tops it up.
local fresh50 = glaes(50, nil, { fresh = true })
m = mixed_model({
  pages = { [1] = { deed = glaes(70) } },
  bag = { glaes(100), fresh50 },
})
assert(m.ran and m.outcome.ok, "the fresh-deed run: " .. m.why)
assert(m.waited == 1, "one wait for the fresh deed: " .. tostring(m.waited))
assert(m.melts_before_wait == 1 and #m.melts[1] == 2, "the 100 and the 70 melted before the wait")
assert(m.tapped[#m.tapped] == fresh50, "the fresh deed tapped after the wait")
table.sort(m.deeded)
assert(#m.deeded == 2 and m.deeded[1] == 10 and m.deeded[2] == 210, "the 170 topped up to 210, the 10 left deeded: " .. table.concat(m.deeded, ", "))
assert(#m.bag == 0 and m.held == nil and #m.crucible == 0, "fresh run: nothing left anywhere")
-- Other keepers' deeds (Brachius 2026-12-01: Brachius's tidy filed the fabric,
-- leather and wood deeds the party had missed). Brachius keeps metal: his
-- titanese and punka deeds stay in the duffel bag for the next party, the
-- bourde deed in his register is never pulled, and his glaes is tidied.
local saved_yaml, saved_character = dr.yaml.load, dr.character
dr.yaml.load = function()
  return { keep = {}, keepers = { metal = "Brachius", cloth = "Alaint", leather = "Dehaka", wood = "Braxa" },
           deeds = { metal = { "glaes" }, cloth = { "titanese", "bourde" }, leather = { "punka" }, wood = { "greenheart" } } }
end
dr.character = function() return "Brachius" end
local titanese = { text = "a deed for some titanese cloth", volume = 100 }
local punka = { text = "a deed for some punka leather", volume = 50 }
local bourde = { text = "a deed for some heavy bourde cloth", volume = 120 }
m = mixed_model({
  pages = { [1] = { deed = glaes(30) }, [2] = { deed = bourde } },
  bag = { titanese, glaes(40), punka },
})
dr.yaml.load, dr.character = saved_yaml, saved_character
assert(m.ran and m.outcome.ok, "the keepers run: " .. m.why)
assert(#m.bag == 2 and m.bag[1] == titanese and m.bag[2] == punka, "the titanese and punka deeds stay in the bag: " .. #m.bag)
for _, deed in ipairs(m.pulled) do assert(deed ~= bourde, "Alaint's bourde deed was pulled from the register") end
local glaes_note
for _, entry in pairs(m.pages) do if entry.deed.volume == 70 then glaes_note = entry.note end end
assert(glaes_note == "70/210 --Brachius", "his own glaes is still tidied: " .. tostring(glaes_note))

-- Lumber, leather and cloth, played against a small model of the game built
-- from the live runs of 2026-11-03 and 04: with two piles in hand "my X" is
-- the one picked up last and "my second X" the older one; two full hands
-- cannot take the scissors; the bag refuses a fourth pile; a deed made in
-- this run cannot be tapped until the 9 roisaen wait; a cut keeps the marked
-- amount in hand and the excess lands at the feet or in the carryall.
local function tidy_run(register, bag, settings)
  settings = settings or {}
  local stack = settings.noun or "lumber"
  local hands, held_deed, floor_pile, open, pulled = {}, nil, nil, nil, {}
  local carryall, marked, scissors = {}, nil, false
  local state = { pulled = pulled, bag = bag, register = register, carryall = carryall, peak = 0, waited = 0, reasons = {},
                  taps = {}, mixed = false }
  -- Bag deeds (Brachius 2026-11-09) are { deed = true, ... } in the same bag list,
  -- and parked ones wait in the backpack.
  local parked = {}
  state.parked_peak = 0
  local function piles_in_bag()
    local n = 0
    for _, item in ipairs(bag) do if not item.deed then n = n + 1 end end
    return n
  end
  -- The game, as the live logs show it (Alaint 2026-11-09): a bag lists a
  -- deed without its grade ("a cloth ruazin wool deed" for thick, thin, heavy
  -- or plain), and a get answers to a word of the material's name but never
  -- to "wool" ("get wool deed", "get wool cloth": nothing).
  local GRADES = { thin = true, thick = true, fine = true, heavy = true }
  local function short_name(wood)
    local caps = dr.captures("^(\\S+) (.+)$", wood)
    if caps and GRADES[caps[2]] then return caps[3] end
    return wood
  end
  -- Words the game does not know these deeds by ("weave": Alaint 2026-11-15).
  local FORMS = { wool = true, weave = true, skin = true, pelt = true, hide = true, fur = true, leather = true }
  local function answers_to(wood, word)
    if FORMS[word] then return false end
    return dr.match("(?:^| )\\Q" .. word .. "\\E(?: |$)", wood) and true or false
  end
  local function last_word(text) local w = dr.captures("(\\S+)$", text); return w and w[2] or text end
  local function put_pile(index)
    if settings.heavy or piles_in_bag() >= 3 then return "That's too heavy to go in there!" end
    local pile = table.remove(hands, index)
    if pile then bag[#bag + 1] = pile end
    return "You put your " .. stack .. " in your duffel bag."
  end
  local function contents()
    local lines = { "Stored Deeds:", "   Page -- [Type]       Deed" }
    for page = 1, 60 do
      local deed = register[page]
      if deed then
        local text = deed.noun == stack and ("a deed for some " .. deed.wood .. " " .. stack)
          or ("a deed for a " .. deed.wood .. " " .. deed.noun)
        lines[#lines + 1] = string.format("  %5d -- [Wood]       %s%s", page, text, deed.note and (" (" .. deed.note .. ")") or "")
      end
    end
    return lines
  end
  local function deed_text(deed) return "a deed for some " .. deed.wood .. " " .. (deed.noun or stack) end
  local function answer(command)
    -- "get [ordinal] <word> deed": the Nth deed answering to the word, in the
    -- bag's order.
    local ORDINAL = { first = 1, second = 2, third = 3, fourth = 4, fifth = 5, sixth = 6, seventh = 7, eighth = 8 }
    local by_word = dr.captures("^get (?:(first|second|third|fourth|fifth|sixth|seventh|eighth) )?(\\S+) deed from my duffel bag$", command)
    if by_word then
      local want, seen = ORDINAL[by_word[2] or ""] or 1, 0
      if by_word[2] then state.ordinals = (state.ordinals or 0) + 1 end
      for index, item in ipairs(bag) do
        if item.deed and answers_to(item.wood, by_word[3]) then
          seen = seen + 1
          if seen == want then
            held_deed = table.remove(bag, index)
            return "You get " .. deed_text(held_deed) .. " from inside your duffel bag."
          end
        end
      end
      return "What were you referring to?"
    end
    if command == "get deed from my duffel bag" then
      for index, item in ipairs(bag) do
        if item.deed then
          held_deed = table.remove(bag, index)
          return "You get " .. deed_text(held_deed) .. " from inside your duffel bag."
        end
      end
      return "What were you referring to?"
    end
    if command == "put my deed in my backpack" then
      parked[#parked + 1], held_deed = held_deed, nil
      if #parked > state.parked_peak then state.parked_peak = #parked end
      return "You put your deed in your backpack."
    end
    local unpark = dr.captures("^get (\\S+) deed from my backpack$", command)
    if unpark then
      for index, item in ipairs(parked) do
        if answers_to(item.wood, unpark[2]) then
          held_deed = table.remove(parked, index)
          return "You get " .. deed_text(held_deed) .. " from inside your backpack."
        end
      end
      return "What were you referring to?"
    end
    if command == "put my deed in my duffel bag" then
      held_deed.deed = true
      bag[#bag + 1], held_deed = held_deed, nil
      return "You put your deed in your duffel bag."
    end
    local wanted = dr.captures("^get (\\S+) (\\S+) from my duffel bag$", command)
    if wanted and wanted[3] ~= nil and wanted[2] ~= "my" then
      for index, pile in ipairs(bag) do
        if not pile.deed and answers_to(pile.wood, wanted[2]) and (pile.noun or stack) == wanted[3] then
          hands[#hands + 1] = table.remove(bag, index)
          return "You get some " .. wanted[2] .. " " .. wanted[3] .. " from inside your duffel bag."
        end
      end
      return "What were you referring to?"
    end
    local spare = dr.captures("^get (\\S+) (\\S+) from my carryall$", command)
    if spare then
      for index, pile in ipairs(carryall) do
        if pile.wood == spare[2] then
          hands[#hands + 1] = table.remove(carryall, index)
          return "You get some " .. spare[2] .. " " .. spare[3] .. " from inside your leather carryall."
        end
      end
      return "What were you referring to?"
    end
    local page = dr.captures("^turn my register to page (\\d+)$", command)
    if page then
      if open == tonumber(page[2]) then return "But you're already on page " .. page[2] .. "!" end
      open = tonumber(page[2])
      return "You flip your deed register to page " .. page[2] .. "."
    end
    local note = dr.captures("^write (\\d+/\\d+)$", command)
    if note then
      register[open].note = note[2] .. " --Braxa"
      return "You write \"" .. note[2] .. "\" on page " .. open .. " of your deed register with your seagull quill."
    end
    local mark = dr.captures("^mark my \\S+ at (\\d+)$", command)
    if mark then
      marked = tonumber(mark[2])
      -- Lumber as Braxa's game gave it (2026-11-15).
      if stack == "lumber" then
        return "You count out " .. mark[2] .. " lengths of lumber and mark two portions of string for repackaging it with."
      end
      return "You count out " .. mark[2] .. " yards of the " .. stack .. " and mark it for cutting."
    end
    if command == "get " .. stack .. " from my duffel bag" then error("a pile is never asked for by the bare word", 0) end
    if command == "count my " .. stack then return "You count out " .. hands[#hands].n .. " yards of material there." end
    if command == "count my second " .. stack then return "You count out " .. hands[1].n .. " yards of material there." end
    if command == "combine" then
      if settings.on_combine then settings.on_combine() end
      if settings.fumble or hands[1].wood ~= hands[2].wood then
        state.mixed = true
        return "You fumble around with the " .. stack .. "s, but are unable to combine them.  Perhaps if they were the same type of material you could do better."
      end
      hands[1].n = hands[1].n + table.remove(hands, 2).n
      return "You combine the stacks of " .. stack .. " together."
    end
    if command == "put my " .. stack .. " in my duffel bag" then return put_pile(#hands) end
    if command == "put my second " .. stack .. " in my duffel bag" then return put_pile(1) end
    if command == "get my scissors from my backpack" then
      if #hands > 1 then return "You need a free hand to pick that up." end
      scissors = true
      return "You get some glaes serrated scissors from inside your backpack."
    end
    if command == "put my scissors in my backpack" then scissors = false; return "You put your scissors in your backpack." end
    if command == "cut my " .. stack .. " with my scissors" then
      assert(scissors and #hands == 1, "a cut takes the scissors and one pile")
      local pile = hands[1]
      state.cuts = (state.cuts or 0) + 1
      local excess = { wood = pile.wood, n = pile.n - marked, noun = pile.noun }
      pile.n = marked
      if settings.excess == "feet" then
        floor_pile = excess
        return "You carefully cut off the excess material and set it at your feet."
      end
      carryall[#carryall + 1] = excess
      if stack == "lumber" then
        return "You carefully cut apart " .. marked .. " length from the lumber pile and place the excess in your leather carryall."
      end
      return "You carefully cut off " .. marked .. " pieces from some " .. pile.wood .. " " .. stack .. " and place the excess in your leather carryall."
    end
    if command == "push my " .. stack .. " with my packet" or command == "push my hide with my packet" then
      local pile = table.remove(hands, #hands)
      held_deed = { wood = pile.wood, n = pile.n, noun = pile.noun or stack, fresh = true }
      return "You push the " .. stack .. " to the side and tear off a claim notice from your packet.  After affixing the form securely to the " .. stack .. ", you record it on a deed for your records."
    end
    if command == "turn my register to contents" then open = nil; return "You flip your deed register to the contents page." end
    if command == "pull my register" then
      held_deed, register[open] = register[open], nil
      pulled[#pulled + 1] = open
      return "You remove a deed for some " .. held_deed.wood .. " " .. stack .. " from your deed register."
    end
    if command == "tap my deed" then
      if held_deed.fresh then return "The worker explains that item won't be available in the Society's depot for another 9 roisaen." end
      if (held_deed.soon or 0) > 0 then
        held_deed.soon = held_deed.soon - 1
        return "The worker explains that item should be available in the Society's depot any moment now."
      end
      local deed = held_deed
      held_deed = nil
      deed.deed = nil
      state.taps[#state.taps + 1] = deed.wood
      if deed.noun ~= stack then
        hands[#hands + 1] = deed
        return "An attendant arrives, takes your deed and motions to two burly workers.  You pick up the " .. deed.noun .. "."
      end
      floor_pile = deed
      return "An attendant arrives, takes your deed and motions to two burly workers.  The " .. stack .. " rests safely at your feet."
    end
    if command == "get " .. stack then
      hands[#hands + 1] = floor_pile
      floor_pile = nil
      return "You pick up the " .. stack .. " lying at your feet."
    end
    if command == "put my deed in my register" then
      local empty = 1
      while register[empty] do empty = empty + 1 end
      register[empty], held_deed = held_deed, nil
      return "You place your deed inside a deed register."
    end
    -- A log, branch or limb is sawn and scraped into lumber the same way
    -- (Brachius 2026-11-15).
    local sawn = dr.captures("^cut my (log|branch|limb) with my saw$", command)
    if sawn then
      assert(hands[#hands] and hands[#hands].noun == sawn[2], "the saw goes to the " .. sawn[2] .. " in hand")
      state.sawn = state.sawn or {}
      state.sawn[#state.sawn + 1] = sawn[2]
      return "Finally you complete sawing through the " .. sawn[2] .. ", sending the jagged stub tumbling away."
    end
    local scraped = dr.captures("^scrape my (log|branch|limb) with my drawknife$", command)
    if scraped then
      hands[#hands].noun = "lumber"
      return "At last your work completes and the " .. scraped[2] .. " is ready to be stacked with other lumber."
    end
    if command == "adjust my register" then return "Taking a few moments, you shuffle through the deed register and attempt to bring the pages of documentation into some kind of order." end
    if string.find(command, "get ", 1, true) == 1 then return "You get it." end
    if string.find(command, "put ", 1, true) == 1 then return "You put it away." end
    error("the probe has no answer for: " .. command, 0)
  end
  local saved_command, saved_block, saved_read, saved_wait = support.command, dr.command, dr.commands.read, dr.wait_ms
  support.command = function(command, patterns)
    sent[#sent + 1] = command
    local text = answer(command)
    if #pulled > 0 and #bag > state.peak then state.peak = #bag end
    state.reasons[command] = "timeout"
    for index, pattern in ipairs(patterns or {}) do
      if dr.match(pattern, text) then
        state.reasons[command] = "match"
        return { reason = "match", pattern_index = index, match = text, text = text, captures = dr.captures(pattern, text), lines = { text } }
      end
    end
    return { reason = "timeout", lines = { text } }
  end
  dr.command = function(command, _, options)
    sent[#sent + 1] = command
    assert(command == "read my register", "only the register is read: " .. command)
    if not (options and options.prompt_after) then return { reason = "prompt", lines = { ">" } } end
    if open then
      local card = { "                Amount:      " .. register[open].n }
      if register[open].fresh then
        card[2] = "You think it will still take another 9 roisaen before the item is ready for reclaiming in any Society Hall."
      end
      return { reason = "prompt", lines = card }
    end
    return { reason = "prompt", lines = contents() }
  end
  dr.commands.read = function(command, start, options)
  if command == "read my register" then return real_commands_read(command, start, options) end
    sent[#sent + 1] = command
    local rummage = command == "rummage my duffel bag"
    assert(rummage or command == "look in my duffel bag", "tidy reads only the bag: " .. command)
    local items = {}
    for _, pile in ipairs(bag) do
      if pile.deed then
        -- A look lists a deed by its short name (no grade); the rummage by
        -- its full name (Alaint 2026-11-09).
        items[#items + 1] = rummage and deed_text(pile)
          or ("a " .. (pile.noun or stack) .. " " .. short_name(pile.wood) .. " deed")
      else
        items[#items + 1] = pile.noun == "hide" and ("a " .. pile.wood .. " hide") or ("some " .. pile.wood .. " " .. stack)
      end
    end
    if #items == 0 then return { ok = true, lines = { "There is nothing in there." } } end
    local line = items[#items]
    if #items > 1 then
      line = table.concat(items, ", ", 1, #items - 1) .. " and " .. line
    end
    if rummage then return { ok = true, lines = { "You rummage through a heavy burlap duffel bag and see " .. line .. "." } } end
    return { ok = true, lines = { "In the duffel bag you see " .. line .. "." } }
  end
  dr.wait_ms = function(ms)
    if ms > 60000 then
      state.waited = state.waited + 1
      for _, deed in pairs(register) do deed.fresh = nil end
      for _, item in ipairs(bag) do item.fresh = nil end
    end
  end
  sent = {}
  local ran, result = pcall(real_run, "deed-sort", { argv = { "tidy" }, arguments = "tidy" })
  support.command, dr.command, dr.commands.read, dr.wait_ms = saved_command, saved_block, saved_read, saved_wait
  state.ran, state.result = ran, result
  return state
end
local function pile_deed(wood, n, note, noun) return { wood = wood, n = n, noun = noun or "lumber", note = note } end
local function was_pulled(state, page)
  for _, pulled in ipairs(state.pulled) do if pulled == page then return true end end
  return false
end
local function failure_of(state)
  return tostring(type(state.result) == "table" and state.result.error or state.result)
end
local function deeds_of(state, wood)
  local found = {}
  for _, deed in pairs(state.register) do
    if deed.wood == wood then found[#found + 1] = deed.n end
  end
  table.sort(found)
  return table.concat(found, ",")
end

-- Braxa's register (2026-11-04): a pile with nothing to merge is deeded first,
-- a pile with deeds to merge goes with them and is deeded once, full deeds are
-- left alone, one pile in the bag at a time; lumber is cut to fill 75 (2026-11-15).
local wood = tidy_run({
  [6] = pile_deed("copperwood", 4),
  [10] = pile_deed("darkspine", 75, "75/75 --Braxa"),
  [16] = pile_deed("lelori", 75, "75/75 --Braxa"),
  [17] = pile_deed("lelori", 75, "75 --Braxa"),
  [19] = pile_deed("lelori", 20),
  [21] = pile_deed("ironwood", 30),
  [22] = pile_deed("rosewood", 75),
  [23] = pile_deed("rosewood", 75),
  [24] = pile_deed("redwood", 30),
  [25] = pile_deed("redwood", 60),
  [29] = pile_deed("copperwood", 4, nil, "log"),
  -- A limb of a wood with nothing else (aformosia): sawn into lumber alone
  -- (Brachius 2026-11-15); it was bloodwood before, which now would merge with the
  -- bloodwood piles and change what this case checks.
  [33] = pile_deed("aformosia", 1, nil, "limb"),
}, { { wood = "copperwood", n = 8 }, { wood = "bloodwood", n = 40 }, { wood = "bloodwood", n = 20 } })
assert(wood.ran and wood.result.ok, failure_of(wood))
local first_pull = first("pull my register")
local bag_pushes = 0
for i = 1, first_pull do if sent[i] == "push my lumber with my packet" then bag_pushes = bag_pushes + 1 end end
assert(bag_pushes == 1, "only the bloodwood, with nothing to merge, is deeded before a deed is pulled: " .. bag_pushes)
assert(#wood.bag == 0, "the bag ends empty: " .. #wood.bag)
assert(wood.peak <= 1, "one pile in the bag at a time while deeds are pulled: " .. wood.peak)
assert(not was_pulled(wood, 17), "the deed noted 75 is full by its card")
assert(not was_pulled(wood, 22) and not was_pulled(wood, 23), "blank deeds full by their cards")
assert(not was_pulled(wood, 10) and not was_pulled(wood, 16), "deeds noted 75/75")
assert(not was_pulled(wood, 19) and not was_pulled(wood, 21), "a single short deed of a type stays put")
-- Lumber cuts like cloth (Braxa 2026-11-15): 30 and 60 become 75 and 15.
assert(was_pulled(wood, 24) and was_pulled(wood, 25), "30 and 60 are pulled to make a full 75")
assert(was_pulled(wood, 33), "a limb is sawn into lumber like a log (Brachius 2026-11-15)")
assert(count("cut my lumber with my scissors") == 1, "the redwood is cut to fill 75")
local redwood = deeds_of(wood, "redwood")
assert(redwood == "75,15" or redwood == "15,75", "redwood: one full 75 and the 15 left: " .. redwood)
assert(wood.waited == 0, "nothing is deeded and then wanted back: " .. wood.waited)
assert(deeds_of(wood, "copperwood") == "16", "the copperwood ends as one deed: " .. deeds_of(wood, "copperwood"))
assert(string.find(deeds_of(wood, "bloodwood"), "60", 1, true), "the bloodwood piles are one deed: " .. deeds_of(wood, "bloodwood"))
assert(deeds_of(wood, "aformosia") == "1", "the limb is now a lumber deed: " .. deeds_of(wood, "aformosia"))
assert(count("write 16/75") == 1 and count("write 60/75") == 1 and count("write 30/75") == 1 and count("write 20/75") == 1
       and count("write 75/75") == 3 and count("write 15/75") == 1 and count("write 1/75") == 1,
       "every blank deed is written from its card, the full ones too")
assert(wood.register[17].note == "75 --Braxa", "the hand note on the full deed stays")

-- Braxa's register (2026-11-15): 40 branch and limb deeds beside the lumber
-- deeds of their woods, all skipped in silence. A branch or limb is sawn and
-- scraped into lumber like a log (Brachius 2026-11-15) and joins its wood's
-- lumber; a deed tidy does not know is left as it is and named in the log.
local tidy_logs = {}
local quiet_log = dr.log
dr.log = function(text) tidy_logs[#tidy_logs + 1] = tostring(text) end
local limbs = tidy_run({
  [49] = pile_deed("mistwood", 1, nil, "limb"),
  [50] = pile_deed("mistwood", 1, nil, "branch"),
  [53] = pile_deed("mistwood", 52),
  [57] = pile_deed("mistwood", 1, nil, "branch"),
  [60] = { wood = "strange", n = 1, noun = "widget" },
}, {})
dr.log = quiet_log
assert(limbs.ran and limbs.result.ok, failure_of(limbs))
assert(was_pulled(limbs, 49) and was_pulled(limbs, 50) and was_pulled(limbs, 57), "every branch and limb is pulled")
assert(#(limbs.sawn or {}) == 3, "each is sawn once: " .. #(limbs.sawn or {}))
assert(count("cut my branch with my saw") == 2 and count("cut my limb with my saw") == 1, "sawn by its own name")
assert(count("scrape my branch with my drawknife") == 2 and count("scrape my limb with my drawknife") == 1, "scraped by its own name")
assert(deeds_of(limbs, "mistwood") == "55", "one mistwood lumber deed: " .. deeds_of(limbs, "mistwood"))
assert(not was_pulled(limbs, 60), "the unknown deed is not touched")
local named = false
for _, line in ipairs(tidy_logs) do
  if string.find(line, "a deed for a strange widget", 1, true) and string.find(line, "page 60", 1, true) then named = true end
end
assert(named, "the unknown deed is named in the log")

-- Dehaka's register as it stood (2026-11-04): korograth full but unnoted,
-- puffy-white one leather deed and one fresh hide, shadowleaf 73 and 20. The
-- run took puffy-white with a bare "get leather" and cut the shadowleaf.
local leather = { noun = "leather" }
local dehaka = tidy_run({
  [18] = pile_deed("korograth-hide", 100, "100/100 --Dehaka", "leather"),
  [19] = pile_deed("korograth-hide", 100, nil, "leather"),
  [20] = pile_deed("korograth-hide", 100, nil, "leather"),
  [36] = pile_deed("puffy-white", 93, nil, "leather"),
  [40] = { wood = "puffy-white", n = 1, noun = "hide", fresh = true },
  [47] = pile_deed("shadowleaf", 73, nil, "leather"),
  [51] = pile_deed("shadowleaf", 20, nil, "leather"),
}, {}, leather)
assert(dehaka.ran and dehaka.result.ok, failure_of(dehaka))
assert(not was_pulled(dehaka, 19) and not was_pulled(dehaka, 20), "the full korograth deeds are read, not tapped")
assert(not was_pulled(dehaka, 36) and not was_pulled(dehaka, 40), "one leather deed and a hide are not a rebuild")
assert(was_pulled(dehaka, 47) and was_pulled(dehaka, 51), "the two short shadowleaf deeds are")
assert(count("cut my leather with my scissors") == 0, "73 and 20 fit together: nothing is cut")
assert(deeds_of(dehaka, "shadowleaf") == "93", "one shadowleaf deed of 93: " .. deeds_of(dehaka, "shadowleaf"))
assert(not dehaka.mixed, "two materials never meet at a combine")
assert(count("write 93/100") == 2 and count("write 100/100") == 2, "the blank deeds are written up")
assert(dehaka.register[40].note == nil, "a hide stays blank")

-- Braxa's run (2026-11-04): 49 ghostspine loose in the bag and two log deeds.
-- It was deeded, refused at the tap as fresh, and waited 9 minutes for. Now
-- the logs join the pile and one deed is made at the end, with no wait.
local ghostspine = tidy_run({
  [27] = pile_deed("ghostspine", 4, nil, "log"),
  [30] = pile_deed("ghostspine", 4, nil, "log"),
}, { { wood = "ghostspine", n = 49 } })
assert(ghostspine.ran and ghostspine.result.ok, failure_of(ghostspine))
assert(deeds_of(ghostspine, "ghostspine") == "57", "one deed: " .. deeds_of(ghostspine, "ghostspine"))
assert(count("push my lumber with my packet") == 1, "deeded once: " .. count("push my lumber with my packet"))
assert(count("tap my deed") == 2 and ghostspine.waited == 0, "two taps and no wait")
assert(first("tap my deed") < first("push my lumber with my packet"), "the deed comes last")
-- A fresh deed is read, not pulled: the other deed's pile waits in the bag for
-- it, and the one wait ends in one deed. Nothing is deeded and tapped again.
local waited = tidy_run({
  [9] = { wood = "ghostspine", n = 49, noun = "lumber", fresh = true },
  [12] = pile_deed("ghostspine", 10),
}, {})
assert(waited.ran and waited.result.ok, failure_of(waited))
assert(waited.pulled[1] == 12, "the deed that can be tapped goes first: " .. tostring(waited.pulled[1]))
assert(waited.waited == 1, "one wait: " .. waited.waited)
assert(count("tap my deed") == 2, "no refused tap: " .. count("tap my deed"))
assert(count("push my lumber with my packet") == 1 and deeds_of(waited, "ghostspine") == "59",
       "one deed at the end: " .. deeds_of(waited, "ghostspine"))
-- A fresh deed with nothing to merge is left alone and nobody waits.
local alone = tidy_run({ [9] = { wood = "ghostspine", n = 49, noun = "lumber", fresh = true } }, {})
assert(alone.ran and alone.result.ok, failure_of(alone))
assert(#alone.pulled == 0 and alone.waited == 0, "nothing pulled, no wait")

-- Braxa's page 14 (2026-11-04): under a roisan left, "any moment now". The
-- deed stays in hand and is tapped again until it comes.
local soon = tidy_run({
  [9] = pile_deed("ghostspine", 49),
  [14] = { wood = "ghostspine", n = 10, noun = "lumber", soon = 2 },
}, {})
assert(soon.ran and soon.result.ok, failure_of(soon))
assert(soon.reasons["tap my deed"] == "match", "any moment now is a known answer")
assert(count("tap my deed") == 4 and #soon.pulled == 2, "tapped again without being pulled again: " .. count("tap my deed"))
assert(deeds_of(soon, "ghostspine") == "59" and soon.waited == 0, "one deed and no long wait: " .. deeds_of(soon, "ghostspine"))
-- It never comes: the deed goes back in the register, the rest is deeded, and
-- the run ends instead of tapping for ever.
local never = tidy_run({
  [9] = pile_deed("ghostspine", 49),
  [14] = { wood = "ghostspine", n = 10, noun = "lumber", soon = 1000 },
}, {})
assert(never.ran and never.result.ok, failure_of(never))
assert(deeds_of(never, "ghostspine") == "10,49", "both amounts stay on deeds: " .. deeds_of(never, "ghostspine"))
assert(#never.bag == 0, "nothing left in the bag")

-- Braxa's ghostspine (2026-11-04): the card is read and the same page is the
-- first one pulled, so the turn answers "But you're already on page 9!".
local same_page = tidy_run({
  [9] = pile_deed("ghostspine", 49),
  [27] = pile_deed("ghostspine", 4, nil, "log"),
}, {})
assert(same_page.ran and same_page.result.ok, failure_of(same_page))
assert(count("turn my register to page 9") >= 2, "the page is read, then turned to again")
assert(same_page.reasons["turn my register to page 9"] == "match", "already on the page is a known answer")
assert(deeds_of(same_page, "ghostspine") == "53", "one ghostspine deed: " .. deeds_of(same_page, "ghostspine"))

-- The dead run's piles (40 in the bag, 33 and 20 moved from the carryall, and
-- puffy-white between them) are put back together, each type alone.
local recovered = tidy_run({}, { { wood = "shadowleaf", n = 40 }, { wood = "puffy-white", n = 93 }, { wood = "shadowleaf", n = 33 } }, leather)
assert(recovered.ran and recovered.result.ok, failure_of(recovered))
assert(deeds_of(recovered, "shadowleaf") == "73", "the shadowleaf is one deed: " .. deeds_of(recovered, "shadowleaf"))
assert(deeds_of(recovered, "puffy-white") == "93", "the puffy-white is its own: " .. deeds_of(recovered, "puffy-white"))
assert(not recovered.mixed and #recovered.bag == 0, "nothing crossed and the bag is empty")

-- Over the max: one pile goes down before the scissors, the cut fills a full
-- deed and the excess comes back, from the carryall or from the feet.
for _, landing in ipairs({ "carryall", "feet" }) do
  local cut_run = tidy_run({
    [1] = pile_deed("punka", 95, nil, "leather"),
    [2] = pile_deed("punka", 55, nil, "leather"),
  }, {}, { noun = "leather", excess = landing })
  assert(cut_run.ran and cut_run.result.ok, landing .. ": " .. failure_of(cut_run))
  assert(deeds_of(cut_run, "punka") == "50,100", landing .. ": a full deed and the rest: " .. deeds_of(cut_run, "punka"))
  assert(cut_run.cuts == 1, landing .. ": one cut: " .. tostring(cut_run.cuts))
  assert(#cut_run.bag == 0 and #cut_run.carryall == 0, landing .. ": nothing left behind")
  local scissors_at = first("get my scissors from my backpack")
  assert(sent[scissors_at - 1] == "put my second leather in my duffel bag", landing .. ": a pile goes down before the scissors")
end

-- The refusals are known answers: at once, not a 15 second wait for nothing.
local two_piles = function() return { { wood = "bloodwood", n = 40 }, { wood = "bloodwood", n = 20 } } end
local fumbled = tidy_run({}, two_piles(), { fumble = true })
assert(not fumbled.ran or fumbled.result.ok ~= true, "a refused combine stops the run")
assert(fumbled.reasons["combine"] == "match", "the fumble line is recognized")
assert(string.find(failure_of(fumbled), "combine refused with 20 + 40 lumber", 1, true), failure_of(fumbled))
-- A dead run leaves nothing in the crafting bag: material and deeds to the
-- deed bag, tools to the crafting bag, anything else stowed as ever.
local saved_hands, saved_send = dr.hands, dr.send
local holding, stop_sends = false, {}
dr.hands = function()
  if not holding then return saved_hands() end
  return { right = { empty = false, noun = "lumber", text = "some bloodwood lumber" },
           left = { empty = false, noun = "scissors", text = "some steel scissors" } }
end
dr.send = function(command) stop_sends[#stop_sends + 1] = command end
local died = tidy_run({}, two_piles(), { fumble = true, on_combine = function() holding = true end })
assert(not died.ran or died.result.ok ~= true, "the run dies with lumber in hand")
assert(table.concat(stop_sends, " | ") == "put my lumber in my duffel bag | put my scissors in my backpack",
       "a dead run puts things where they belong: " .. table.concat(stop_sends, " | "))
holding, stop_sends = false, {}
dr.hands = function()
  if not holding then return saved_hands() end
  return { right = { empty = false, noun = "sword", text = "a steel sword" }, left = { empty = true } }
end
died = tidy_run({}, two_piles(), { fumble = true, on_combine = function() holding = true end })
assert(table.concat(stop_sends, " | ") == "stow right", "what is not ours is stowed as ever: " .. table.concat(stop_sends, " | "))
-- A new run starts by putting a dead run's lumber in the bag, never stowing it.
holding, stop_sends = true, {}
dr.hands = function()
  if not holding then return saved_hands() end
  holding = false
  return { right = { empty = false, noun = "lumber", text = "some bloodwood lumber" }, left = { empty = true } }
end
tidy_run({}, {})
assert(count("put my lumber in my duffel bag") == 1, "the held lumber goes in the bag")
dr.hands, dr.send = saved_hands, saved_send
local heavy = tidy_run({}, two_piles(), { heavy = true })
assert(not heavy.ran or heavy.result.ok ~= true, "too heavy stops the run")
assert(heavy.reasons["put my lumber in my duffel bag"] == "match", "too heavy is recognized")
assert(string.find(failure_of(heavy), "too heavy to go in the duffel bag", 1, true), failure_of(heavy))

-- Brachius 2026-11-09: one material at a time, and the register only ever gets a
-- finished deed. A short lelori deed in the register, a lelori deed and two
-- rosewood deeds in the bag: lelori is pulled, its bag deed tapped and the two
-- mixed, and only then does a deed go in the register; then rosewood. Nothing
-- from the bag is filed to work from.
local function bag_deed(wood, n, extra)
  local deed = { deed = true, wood = wood, n = n, noun = "lumber" }
  for key, value in pairs(extra or {}) do deed[key] = value end
  return deed
end
local one_at_a_time = tidy_run({ [5] = pile_deed("lelori", 20) },
                               { bag_deed("lelori", 30), bag_deed("rosewood", 40), bag_deed("rosewood", 20) })
assert(one_at_a_time.ran and one_at_a_time.result.ok, failure_of(one_at_a_time))
assert(first("put my deed in my register") > first("tap my deed"), "nothing is filed before the work starts")
assert(first("put my deed in my register") < first("get rosewood deed from my duffel bag"),
       "lelori is finished and filed before rosewood is touched")
assert(deeds_of(one_at_a_time, "lelori") == "50", "one lelori deed: " .. deeds_of(one_at_a_time, "lelori"))
assert(deeds_of(one_at_a_time, "rosewood") == "60", "one rosewood deed: " .. deeds_of(one_at_a_time, "rosewood"))
assert(count("put my deed in my register") == 2, "two finished deeds filed: " .. count("put my deed in my register"))
assert(#one_at_a_time.bag == 0 and not one_at_a_time.mixed, "the bag ends empty and nothing crossed")
-- The short name drops words ("a lumber lelori deed" is fine lelori or plain
-- lelori): the get line is read, and a deed of another material waits in the
-- backpack, goes back, and is filed as it is at the end, never tapped.
local other = tidy_run({ [3] = pile_deed("fine lelori", 20) }, { bag_deed("lelori", 30) })
assert(other.ran and other.result.ok, failure_of(other))
-- The rummage names each deed in full, so the lelori deed is its own
-- material from the start: nothing parked, nothing tapped.
assert(other.parked_peak == 0 and count("put my deed in my backpack") == 0, "nothing parked")
assert(count("rummage my duffel bag") >= 1, "the bag is rummaged for full names")
assert(#other.taps == 0 and #other.pulled == 0, "nothing to mix: the fine lelori deed is not pulled")
assert(deeds_of(other, "lelori") == "30" and deeds_of(other, "fine lelori") == "20", "both stay their own")
assert(#other.bag == 0 and not other.mixed, "filed at the end, nothing crossed")
-- A bag deed too fresh to tap waits in the backpack, goes back to the bag, and
-- after the one wait is tapped and mixed into one deed.
local fresh_bag = tidy_run({ [4] = pile_deed("ghostspine", 10) }, { bag_deed("ghostspine", 49, { fresh = true }) })
assert(fresh_bag.ran and fresh_bag.result.ok, failure_of(fresh_bag))
assert(fresh_bag.waited == 1, "one wait: " .. fresh_bag.waited)
assert(deeds_of(fresh_bag, "ghostspine") == "59", "one deed after the wait: " .. deeds_of(fresh_bag, "ghostspine"))
assert(#fresh_bag.bag == 0, "nothing left in the bag")
-- Alaint's ruazin wool (2026-11-09): "get wool deed" and "get wool cloth" find
-- nothing; the material's own name, "ruazin", is asked for. The thin one that
-- answers to it too waits in the backpack and is filed as it is.
local cloth = { noun = "cloth" }
local ruazin = tidy_run({ [11] = pile_deed("thick ruazin wool", 100, nil, "cloth") },
                        { bag_deed("thick ruazin wool", 50, { noun = "cloth" }), bag_deed("thin ruazin wool", 30, { noun = "cloth" }) },
                        cloth)
assert(ruazin.ran and ruazin.result.ok, failure_of(ruazin))
assert(count("get wool deed from my duffel bag") == 0 and count("get wool cloth from my duffel bag") == 0, "never 'wool'")
assert(count("get ruazin cloth from my duffel bag") >= 1, "the pile is asked for as ruazin cloth")
assert(deeds_of(ruazin, "thick ruazin wool") == "150", "thick: one deed: " .. deeds_of(ruazin, "thick ruazin wool"))
assert(deeds_of(ruazin, "thin ruazin wool") == "30", "thin: filed as it is: " .. deeds_of(ruazin, "thin ruazin wool"))
assert(#ruazin.bag == 0 and not ruazin.mixed, "nothing left, nothing crossed")
-- Alaint's Imperial weave (2026-11-15): "get weave deed" found nothing twice
-- and both thick deeds were filed apart; "get imperial deed" is what the game
-- answers to (Braxa and Dehaka in the same party). The two thick deeds become
-- one; the thin is filed as it is.
local imperial = tidy_run({ [1] = pile_deed("thick imperial weave", 8, nil, "cloth") },
                          { bag_deed("thick imperial weave", 12, { noun = "cloth" }), bag_deed("thin imperial weave", 8, { noun = "cloth" }) },
                          cloth)
assert(imperial.ran and imperial.result.ok, failure_of(imperial))
assert(count("get weave deed from my duffel bag") == 0 and count("get weave cloth from my duffel bag") == 0, "never 'weave'")
assert(count("get imperial deed from my duffel bag") >= 1, "asked for as imperial")
assert(deeds_of(imperial, "thick imperial weave") == "20", "thick: one deed: " .. deeds_of(imperial, "thick imperial weave"))
assert(deeds_of(imperial, "thin imperial weave") == "8", "thin: filed as it is: " .. deeds_of(imperial, "thin imperial weave"))
assert(#imperial.bag == 0 and not imperial.mixed, "nothing left, nothing crossed")
-- Leather by its material's name, never "skin" or "leather" (Brachius 2026-11-09).
local skin = tidy_run({ [2] = pile_deed("black bear skin", 40, nil, "leather") },
                      { bag_deed("black bear skin", 30, { noun = "leather" }) }, leather)
assert(skin.ran and skin.result.ok, failure_of(skin))
assert(count("get bear deed from my duffel bag") >= 1 and count("get bear leather from my duffel bag") >= 1, "asked for as bear")
assert(count("get skin deed from my duffel bag") == 0 and count("get skin leather from my duffel bag") == 0, "never 'skin'")
assert(deeds_of(skin, "black bear skin") == "70", "one deed: " .. deeds_of(skin, "black bear skin"))
-- Alaint's farandine (2026-11-09): a heavy deed in the register and only
-- other grades in the bag. The register deed is not pulled and deeded back
-- alone; the bag deeds are filed as they are.
local grades = tidy_run({ [4] = pile_deed("heavy farandine", 16, nil, "cloth") },
                        { bag_deed("farandine", 20, { noun = "cloth" }), bag_deed("fine farandine", 10, { noun = "cloth" }) },
                        cloth)
assert(grades.ran and grades.result.ok, failure_of(grades))
assert(#grades.pulled == 0 and #grades.taps == 0, "nothing pulled or tapped: " .. #grades.pulled .. " pulled")
assert(deeds_of(grades, "heavy farandine") == "16" and deeds_of(grades, "farandine") == "20" and deeds_of(grades, "fine farandine") == "10",
       "every deed as it was, now in the register")
assert(#grades.bag == 0, "the bag ends empty")
-- Grades mixed in the bag (cloth only has weights): the thick deeds are asked
-- for by their place among the farandine deeds, never shuffled through the
-- backpack, and only thick goes with thick.
local placed = tidy_run({ [6] = pile_deed("thick farandine", 30, nil, "cloth") },
                        { bag_deed("farandine", 20, { noun = "cloth" }), bag_deed("thick farandine", 10, { noun = "cloth" }),
                          bag_deed("fine farandine", 5, { noun = "cloth" }), bag_deed("thick farandine", 15, { noun = "cloth" }) },
                        cloth)
assert(placed.ran and placed.result.ok, failure_of(placed))
assert(count("get second farandine deed from my duffel bag") == 1 and count("get third farandine deed from my duffel bag") == 1,
       "the thick ones by their places")
assert(placed.parked_peak == 0, "nothing parked")
assert(deeds_of(placed, "thick farandine") == "55", "thick: one deed: " .. deeds_of(placed, "thick farandine"))
assert(deeds_of(placed, "farandine") == "20" and deeds_of(placed, "fine farandine") == "5", "the others as they were")
assert(not placed.mixed and #placed.bag == 0, "nothing crossed, nothing left")
-- Alaint's restart (2026-11-09): the run died with 100 yards of thick ruazin
-- wool loose in the bag beside ruazin deeds of other grades and a thick one.
-- The pile goes with the thick deed into one deed; the thin is filed as is.
local restart = tidy_run({}, { { wood = "thick ruazin wool", n = 100, noun = "cloth" },
                               bag_deed("thin ruazin wool", 30, { noun = "cloth" }),
                               bag_deed("thick ruazin wool", 50, { noun = "cloth" }) }, cloth)
assert(restart.ran and restart.result.ok, failure_of(restart))
assert(deeds_of(restart, "thick ruazin wool") == "150", "pile and deed: one deed: " .. deeds_of(restart, "thick ruazin wool"))
assert(deeds_of(restart, "thin ruazin wool") == "30", "thin as it was: " .. deeds_of(restart, "thin ruazin wool"))
assert(count("get second ruazin deed from my duffel bag") == 1, "the thick deed by its place")
assert(not restart.mixed and #restart.bag == 0, "nothing crossed, nothing left")
dr.activities.run = real_run
dr.log = real_log
dr.log("deed-sort-behavior-probe: ok")
