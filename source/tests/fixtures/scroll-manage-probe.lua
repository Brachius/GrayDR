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
-- scroll-manage (port of Brachius's custom scroll-manage.lic, 2026-09-20):
-- walk to the sorting room, take scrolls from the backpack then the chest,
-- read each by its id, keep-list spells go in the white folio and then the
-- black one when the white is full, everything else goes in the bucket.
-- The backpack is never opened; a closed chest is a FATAL; an empty or
-- unknown keep list refuses before any command.
assert(dr.activities.exists("scroll-manage"), "scroll-manage is not registered")
assert(loadfile(dr.paths.scripts .. "/scroll-manage.lua", "t"),
       "the typed scroll-manage entry does not compile")

local support = dr.activity_support

local keep = { "Shadows", "ES" }
dr.settings.get = function(id)
  if id == "activities.scroll_manage_keep" then return keep end
  return nil, "unknown_setting"
end
local SPELLS = {
  ["ethereal shield"] = "Ethereal Shield", es = "Ethereal Shield",
  shadows = "Shadows", sha = "Shadows",
  ["fire ball"] = "Fire Ball", fb = "Fire Ball",
}
dr.spells.find = function(term)
  local name = SPELLS[string.lower(tostring(term or ""))]
  return name and { name = name } or nil
end
local walked = {}
dr.travel.walk_to = function(room) walked[#walked + 1] = room return true end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.items.waitrt = function() end
dr.state = function() return { room = { number = "2026011" } } end

-- Hands: id-bearing items, as the game reports them.
local hands = { left = nil, right = nil }
local function hand(item)
  if item == nil then return { empty = true, id = "", noun = "", text = "Empty" } end
  return { empty = false, id = item.id, noun = item.noun, text = item.text }
end
dr.hands = function() return { left = hand(hands.left), right = hand(hands.right) } end
dr.items.hands_empty = function() return hands.left == nil and hands.right == nil end
dr.command = function(command)
  if command == "stow right" then hands.right = nil end
  if command == "stow left" then hands.left = nil end
  return { reason = "match", pattern_index = 1 }
end

-- The scripted game.
local commands = {}
local sources = {}          -- source -> noun -> queue of items
local folio_order = { "white", "black" }  -- the first folio in the pack
local white_full = false
local chest_closed = false
local held_folio = nil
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
local function take(source, noun)
  local queue = sources[source] and sources[source][noun]
  if queue and #queue > 0 then return table.remove(queue, 1) end
  return nil
end
local function held(id)
  for _, side in ipairs({ "right", "left" }) do
    if hands[side] and hands[side].id == id then return side end
  end
  return nil
end
support.command = function(command, patterns)
  commands[#commands + 1] = command
  local get_source = nil
  for _, source in ipairs({ "backpack", "chest in my backpack" }) do
    local prefix = "get "
    local suffix = " from my " .. source
    if string.sub(command, 1, #prefix) == prefix
        and string.sub(command, -#suffix) == suffix
        and not string.find(command, "folio", 1, true) then
      get_source = source
    end
  end
  if get_source then
    if get_source == "chest in my backpack" and chest_closed then
      return reply("While it's closed, you can't do that.", patterns)
    end
    local noun = string.sub(command, 5, #command - #(" from my " .. get_source))
    local item = take(get_source, noun)
    if not item then return reply("What were you referring to?", patterns) end
    hands.right = item
    return reply("You get " .. item.text .. ".", patterns)
  elseif command == "open my chest in my backpack" then
    return reply("You open your chest.", patterns)
  elseif string.sub(command, 1, 6) == "read #" then
    local id = string.sub(command, 7)
    local side = held(id)
    assert(side, "read of an item not in hand: " .. command)
    local item = hands[side]
    if item.labeled then
      return reply("You read the " .. item.noun .. ". It is labeled \"" .. item.spell .. "\".", patterns)
    end
    return reply("The " .. item.noun .. " contains a complete description of the "
      .. item.spell .. " spell.", patterns)
  elseif command == "tap my folio in my backpack" then
    return reply("You tap a " .. folio_order[1] .. " leather scroll folio.", patterns)
  elseif command == "get my folio from my backpack"
      or command == "get my second folio from my backpack" then
    local color = command == "get my folio from my backpack"
      and folio_order[1] or folio_order[2]
    held_folio = { id = "9" .. color, noun = "folio", text = color .. " leather scroll folio", color = color }
    hands.left = held_folio
    return reply("You get a " .. color .. " leather scroll folio.", patterns)
  elseif command == "open my folio" then
    return reply("You open your folio.", patterns)
  elseif string.sub(command, 1, 20) == "push my folio with #" then
    local id = string.sub(command, 21)
    assert(held(id), "push of an item not in hand: " .. command)
    assert(held_folio, "push with no folio in hand")
    if held_folio.color == "white" and white_full then
      return reply("Flipping through the folio, you realize there's no more room.", patterns)
    end
    hands[held(id)] = nil
    return reply("Not finding a matching section, you start a new one and slip the scroll in.", patterns)
  elseif command == "put my folio in my backpack" then
    assert(held_folio, "put back with no folio in hand")
    hands.left = nil
    held_folio = nil
    return reply("You put your folio in your backpack.", patterns)
  elseif string.sub(command, 1, 5) == "put #" and string.find(command, " in bucket", 1, true) then
    local id = string.sub(command, 6, string.find(command, " in bucket", 1, true) - 1)
    local side = held(id)
    assert(side, "bucket put of an item not in hand: " .. command)
    hands[side] = nil
    return reply("You drop the scroll in the bucket.", patterns)
  elseif string.sub(command, 1, 5) == "put #" and string.find(command, " in my chest", 1, true) then
    local id = string.sub(command, 6, string.find(command, " in my chest", 1, true) - 1)
    local side = held(id)
    if side then hands[side] = nil end
    return reply("You put your scroll in the chest.", patterns)
  end
  error("probe: unscripted command '" .. command .. "' after " .. table.concat(commands, " | "))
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
  commands, walked = {}, {}
  hands = { left = nil, right = nil }
  held_folio = nil
  white_full = false
  chest_closed = false
  sources = {
    backpack = { ostracon = { { id = "101", noun = "ostracon", text = "a clay ostracon", spell = "Shadows" } } },
    ["chest in my backpack"] = {
      scroll = { { id = "201", noun = "scroll", text = "a fine scroll", spell = "Ethereal Shield", labeled = true } },
      tablet = { { id = "202", noun = "tablet", text = "a wax tablet", spell = "Fire Ball" } },
    },
  }
end

-- 1. The full pass: backpack first, then the chest; kept spells to the
--    white folio, the unwanted tablet to the bucket; the backpack is never
--    opened; the chest is; everything by id.
reset()
local result = dr.activities.run("scroll-manage", {})
assert(type(result) == "table" and result.ok == true,
       "must complete: " .. tostring(result and result.status))
assert(walked[1] == 2026011, "walks to the sorting room first: " .. tostring(walked[1]))
assert(count("open my backpack") == 0, "the backpack is never opened")
assert(count("open my chest in my backpack") == 1, "the chest is opened once")
assert(index_of("get ostracon from my backpack") < index_of("get scroll from my chest in my backpack"),
       "backpack before chest: " .. table.concat(commands, " | "))
assert(count("read #101") == 1 and count("read #201") == 1 and count("read #202") == 1,
       "every scroll is read by its id")
assert(count("push my folio with #101") == 1 and count("push my folio with #201") == 1,
       "kept spells are pushed into the folio")
assert(count("get my folio from my backpack") == 2 and count("get my second folio") == 0,
       "white first, and the white one is the first folio")
assert(count("put my folio in my backpack") == 2, "the folio goes back every time")
assert(count("put #202 in bucket") == 1, "the unwanted tablet goes in the bucket")
assert(result.processed == 3 and result.white == 2 and result.black == 0
       and result.trashed == 1, "stats: " .. tostring(result.processed) .. "/"
       .. tostring(result.white) .. "/" .. tostring(result.black) .. "/"
       .. tostring(result.trashed))
assert(hands.left == nil and hands.right == nil, "hands end empty")
-- The scroll nouns are probed in the Lich order, each until "What were".
assert(count("get scroll from my backpack") == 1 and count("get manuscript from my chest") == 1)

-- 2. The white folio is full: the black one takes it, via "second folio"
--    because the white one is the first in the pack.
reset()
white_full = true
result = dr.activities.run("scroll-manage", {})
assert(result.ok == true and result.white == 0 and result.black == 2,
       "black folio stacks when the white is full: " .. tostring(result.black))
assert(count("get my second folio from my backpack") == 2,
       "the black folio is the second one: " .. table.concat(commands, " | "))
assert(count("put my folio in my backpack") == 4,
       "white put back after its refusal, black after the push")

-- 3. The black folio is first in the pack: the white one is "second folio".
reset()
folio_order = { "black", "white" }
result = dr.activities.run("scroll-manage", {})
assert(result.ok == true and result.white == 2)
assert(count("get my second folio from my backpack") == 2
       and count("get my folio from my backpack") == 0,
       "the white folio is fetched as the second folio")
folio_order = { "white", "black" }

-- 4. An empty keep list refuses before any command.
reset()
keep = {}
local ok, err = pcall(dr.activities.run, "scroll-manage", {})
assert(not ok and string.find(tostring(err), "empty or missing", 1, true),
       "unexpected error: " .. tostring(err))
assert(#commands == 0 and #walked == 0, "nothing is sent with an empty keep list")

-- 5. An unknown keep name refuses, naming it.
reset()
keep = { "Shadows", "Not A Spell" }
ok, err = pcall(dr.activities.run, "scroll-manage", {})
assert(not ok and string.find(tostring(err), "Not A Spell", 1, true),
       "unexpected error: " .. tostring(err))
assert(#commands == 0)
keep = { "Shadows", "ES" }

-- 6. A closed chest is a FATAL naming the chest, never an open-and-retry.
reset()
chest_closed = true
ok, err = pcall(dr.activities.run, "scroll-manage", {})
assert(not ok and string.find(tostring(err), "FATAL", 1, true)
       and string.find(tostring(err), "chest in my backpack", 1, true),
       "unexpected error: " .. tostring(err))
assert(count("open my chest") == 1, "the one open at the start; no retry after the refusal: "
       .. table.concat(commands, " | "))

-- 7. `help` prints usage and sends nothing; any other word is a refusal.
reset()
result = dr.activities.run("scroll-manage", { argv = { "help" } })
assert(result.ok == true and result.status == "help" and #commands == 0)
ok, err = pcall(dr.activities.run, "scroll-manage", { argv = { "chest" } })
assert(not ok and string.find(tostring(err), "only sorts incoming scrolls", 1, true))

dr.log("scroll-manage-probe: ok")
