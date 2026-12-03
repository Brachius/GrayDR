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
-- Offline replay of the deed-sort party (activities/deed-sort.lua) as
-- Alaint with Brachius, Dehaka and Braxa in the room and Tirax away.
-- Name order puts Alaint first: she gives (one agonite deed to Brachius,
-- two demonscale deeds to Dehaka, the anjisis deed stays because Tirax is
-- not here, her own cloth stays), nods to Brachius, then accepts one
-- offered deed into the bag until Dehaka, the last giver, nods to her.
assert(dr.activities.exists("deed-sort"), "deed-sort activity is not registered")
local support = dr.activity_support
local real_log = dr.log
local logs = {}
dr.log = function(text) logs[#logs + 1] = tostring(text) end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.send = function() end
dr.character = function() return "Alaint" end
dr.settings.get = function(id)
  if id == "crafting.crafting_container" then return "backpack" end
  return nil, "unknown_setting"
end
dr.yaml.load = function()
  return {
    keep = {},
    keepers = { metal = "Brachius", cloth = "Alaint", leather = "Dehaka", stone = "Tirax", wood = "Braxa" },
    deeds = { metal = { "agonite", "lumium" }, leather = { "demonscale" }, cloth = { "electroweave" },
              stone = { "anjisis" }, wood = { "ironwood" } },
  }
end
dr.crafting.belt = function() return nil end
dr.crafting.bag = function() return "backpack" end
support.empty_hands = function() return true end
-- The stored room list says nobody (Brachius 2026-11-15: started by cascade
-- right after login, only "Jang just arrived." lines, no room shown yet); the
-- party must come from a fresh LOOK's "Also here:" line, not from this.
dr.state = function() return { room = { number = 10190, title = "The Crossing Docks, South End", players = "" } } end
dr.hands = function() return { left = { empty = true }, right = { empty = true } } end

local polls = 0
dr.watch.add = function() end
dr.watch.reset = function() end
dr.watch.get = function(name)
  -- One offer on the first poll, Dehaka's nod on the third.
  if name == "deed-offer" then polls = polls + 1; return polls == 1 and { reason = "match" } or { reason = "pending" } end
  if name == "deed-turn" then return polls >= 3 and { reason = "match" } or { reason = "pending" } end
  return { reason = "pending" }
end

local sent = {}
local queues = {
  ["get agonite deed from my duffel bag"] = { "You get a deed for some agonite ingots from inside your duffel bag.",
                                            "You get a deed for some agonite ingots from inside your duffel bag." },
  ["get demonscale deed from my duffel bag"] = { "You get a deed for some demonscale hide from inside your duffel bag.",
                                                "You get a deed for some demonscale hide from inside your duffel bag." },
}
-- The bag (Brachius 2026-11-03): only the deeds listed are asked for. A full
-- bag's look stops at "and a lot of other stuff" (Brachius 2026-12-01: the
-- deeds past it were never given), so the rummage that follows lists them
-- all by full name: a second agonite deed is hidden past the look.
dr.commands.read = function(command)
  sent[#sent + 1] = command
  if command == "rummage my duffel bag" then
    return { ok = true, lines = { "You rummage through a heavy burlap duffel bag and see a deed for some agonite ingots, "
      .. "a deed for some demonscale hide, a deed for some demonscale hide, a deed for a large anjisis boulder, "
      .. "a deed for some fine electroweave cloth and a deed for some agonite ingots." } }
  end
  assert(command == "look in my duffel bag", "the party reads only the bag: " .. command)
  -- A bag lists deeds by their short names (Brachius's look, 2026-11-03:
  -- "a ingot selatila deed").
  return { ok = true, lines = { "In the duffel bag you see a ingot agonite deed, a hide demonscale deed, "
    .. "a hide demonscale deed, a boulder anjisis deed, a cloth electroweave deed and a lot of other stuff." } }
end
local function answer_for(command)
  local queue = queues[command]
  if queue then return table.remove(queue, 1) or "What were you referring to?" end
  if command == "give my deed to Brachius" then return "Brachius puts his deed in his backpack." end
  if command == "give my deed to Dehaka" then return "Dehaka puts his deed in his carryall." end
  if command == "nod Brachius" then return "You nod to Brachius." end
  if command == "accept" then return "You accept Braxa's offer and are now holding a deed for some fine electroweave cloth." end
  if command == "put my deed in my duffel bag" then return "You put your deed in your duffel bag." end
  error("the probe has no answer for: " .. command)
end
local LOOK = {
  "[The Crossing Docks, South End]",
  "A cacophony of smells erupt from this bustling area.",
  "Also here: Archaic Warrior Brachius, Maniac Dehaka and Skullcrusher Braxa.",
  "Obvious paths: out.",
}
support.command = function(command, patterns)
  sent[#sent + 1] = command
  if command == "look" then
    for index, pattern in ipairs(patterns or {}) do
      if dr.match(pattern, LOOK[#LOOK]) then
        return { reason = "match", pattern_index = index, match = LOOK[#LOOK], text = LOOK[#LOOK], lines = LOOK }
      end
    end
    return { reason = "timeout", lines = LOOK }
  end
  local text = answer_for(command)
  for index, pattern in ipairs(patterns or {}) do
    if dr.match(pattern, text) then
      return { reason = "match", pattern_index = index, match = text, text = text, lines = { text } }
    end
  end
  return { reason = "timeout", lines = { text } }
end
dr.command = function(command) error("the party sends nothing bare: " .. command) end

local result = dr.activities.run("deed-sort", { argv = {} })
assert(type(result) == "table" and result.ok == true, "the party run should finish: " .. tostring(result and result.error))

local function count(command)
  local n = 0
  for _, c in ipairs(sent) do if c == command then n = n + 1 end end
  return n
end
local function index_of(command, after)
  for i = (after or 0) + 1, #sent do if sent[i] == command then return i end end
  return nil
end
assert(count("give my deed to Brachius") == 2, "both agonite deeds to Brachius, the one past the look too: " .. count("give my deed to Brachius"))
assert(count("rummage my duffel bag") == 1, "the rummage lists what the look cut off")
assert(count("give my deed to Dehaka") == 2, "two demonscale deeds to Dehaka")
assert(count("get anjisis deed from my duffel bag") == 0, "Tirax is not here, so the stone deeds are not touched")
assert(count("get electroweave deed from my duffel bag") == 0, "own family stays")
assert(count("look in my duffel bag") == 1, "one look in the bag")
assert(count("look") == 1 and index_of("look") < index_of("look in my duffel bag"),
       "one LOOK at the room first, and the party comes from its Also here line")
assert(count("get agonite deed from my duffel bag") == 2 and count("get demonscale deed from my duffel bag") == 2,
       "each listed deed is asked for once, with no miss after the last")
assert(count("get ironwood deed from my duffel bag") == 0 and count("get lumium deed from my duffel bag") == 0,
       "a deed word not in the bag is never asked for")
assert(count("nod Brachius") == 1 and index_of("nod Brachius") > index_of("give my deed to Dehaka", index_of("give my deed to Dehaka")),
       "the nod to the next name comes after the last give")
assert(count("accept") == 1 and index_of("accept") > index_of("nod Brachius"), "one offer accepted after the turn was passed")
assert(count("put my deed in my duffel bag") == 1, "the accepted deed goes in the bag")
assert(count("nod Dehaka") == 0 and count("nod Braxa") == 0, "only the last giver nods to everyone")
assert(result.given == 4 and result.taken == 1, "4 given, 1 taken: " .. tostring(result.given) .. "/" .. tostring(result.taken))
local order_logged = false
for _, line in ipairs(logs) do if string.find(line, "party: Alaint, Brachius, Braxa, Dehaka; turn 1 of 4", 1, true) then order_logged = true end end
assert(order_logged, "the party order is logged in name order")
real_log("deed-sort-party-probe: ok")
