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
-- makesteel + smelt (makesteel.lic / smelt.lic ports, 2026-09-12): one
-- high-carbon ingot with refine, driven through a fake game. Checks the
-- order sequence, crucible loading order (all coal, then iron), the smelt
-- work loop (stir -> clumps -> turn -> fuel -> bellows -> done), the flux
-- purchase, and the refine pass.
assert(dr.activities.exists("makesteel"), "makesteel activity is not registered")
assert(dr.activities.exists("smelt"), "smelt activity is not registered")
assert(loadfile(dr.paths.scripts .. "/makesteel.lua", "t"),
       "standalone makesteel wrapper does not compile")
assert(loadfile(dr.paths.scripts .. "/smelt.lua", "t"),
       "standalone smelt wrapper does not compile")

local values = {
  ["character.home_town"] = "Crossing",
  ["crafting.crafting_container"] = "backpack",
  ["crafting.crafting_items_in_container"] = {},
}
dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end
dr.gear.list = function()
  return { adjustable_tongs = false, belts = {}, items = {
    { adjective = "forging", noun = "hammer", category = "tool", belt = "" },
    { adjective = "stirring", noun = "rod", category = "tool", belt = "" },
    { adjective = "", noun = "bellows", category = "tool", belt = "" },
    { adjective = "", noun = "shovel", category = "tool", belt = "" },
  } }
end
dr.state = function() return { room = { number = "44009", players = "" } } end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.items.waitrt = function() end
local original_log = dr.log
dr.log = function() end

local held = nil
dr.hands = function()
  return {
    right = held and { empty = false, id = "1", noun = held, text = held }
                 or { empty = true, id = "", noun = "", text = "" },
    left = { empty = true, id = "", noun = "", text = "" },
  }
end

-- Crafting hand check = DRC::Item#short_regex: "pair pliers" (the
-- command-shortened name) must find the hand's "pair of pliers".
held = "pair of pliers"
assert(dr.crafting.in_hands("pair pliers"), "first.*last must match across 'of'")
assert(dr.crafting.in_hands("pliers"), "single word must match")
assert(not dr.crafting.in_hands("hammer"), "unrelated tool must not match")
assert(not dr.crafting.in_hands("pliers pair"), "word order matters")
held = "forger's belt"
assert(dr.crafting.in_hands("forger's belt"), "apostrophe must be escaped, not fatal")
held = nil

local sequence = {}
local coal_in_crucible, iron_in_crucible = 0, 0
local stir_count = 0
local smelt_done = false
local flux_owned = false

dr.watch.add = function() end
dr.watch.remove = function() end
dr.watch.reset = function() end
dr.watch.get = function(name)
  assert(name == "smelt-done")
  return smelt_done and { reason = "match" } or { reason = "pending" }
end

dr.money.ensure_copper_on_hand = function(amount)
  sequence[#sequence + 1] = "copper:" .. tostring(amount)
  return true
end
dr.activity_support.walk = function(room)
  sequence[#sequence + 1] = "walk:" .. tostring(room)
end
local blind_command = function(command)
  sequence[#sequence + 1] = command
  return { reason = "match", kind = "success" }
end
dr.equipment.empty_hands = function() held = nil return true end
dr.equipment.drci_stow_item = function(text)
  sequence[#sequence + 1] = "stow " .. tostring(text)
  held = nil
  return true
end
dr.equipment.drci_exists = function(text)
  sequence[#sequence + 1] = "exists " .. tostring(text)
  return flux_owned
end

local order_sends = 0
dr.activity_support.command = function(command, patterns)
  if patterns == nil then return blind_command(command) end
  sequence[#sequence + 1] = command
  local function hit(index)
    return { reason = "match", pattern_index = index, match = patterns[index] }
  end
  if command == "order 7" or command == "order 2" or command == "order 9" then
    if command == "order 9" then flux_owned = true end
    -- First ORDER answers "Just order it again", the second takes coins
    -- (order_item reads which one came, Jang 2026-11-16).
    order_sends = order_sends + 1
    if order_sends % 2 == 0 then return hit(3) end
    return hit(1)
  end
  if command == "tap crucible" then return hit(1) end
  if command == "look in cruc" then return hit(1) end
  if command == "get my coal nugget" then held = "coal nugget" return hit(1) end
  if command == "get my iron nugget" then held = "iron nugget" return hit(1) end
  if command == "put my nugget in crucible" then
    assert(held == "coal nugget", "coal must go in before iron")
    coal_in_crucible = coal_in_crucible + 1
    held = nil
    return hit(1)
  end
  if command == "put my nugget in cruc" then
    assert(held == "iron nugget")
    assert(coal_in_crucible == 3, "all coal must be loaded before iron")
    iron_in_crucible = iron_in_crucible + 1
    held = nil
    return hit(1)
  end
  if command == "get my stirring rod" then held = "stirring rod" return hit(1) end
  if command == "get my bellows" then held = "bellows" return hit(1) end
  if command == "get my shovel" then held = "shovel" return hit(1) end
  if command == "get my flux" then held = "flux" return hit(1) end
  if command == "get my steel ingot" then held = "steel ingot" return hit(1) end
  if command == "put my steel ingot in crucible" then held = nil return hit(1) end
  if string.sub(command, 1, 5) == "stow " or string.sub(command, 1, 4) == "tie "
      or (string.sub(command, 1, 7) == "put my " and string.find(command, " in my backpack", 1, true)) then
    held = nil
    return hit(1)
  end
  if command == "stir crucible with my stirring rod" then
    stir_count = stir_count + 1
    if stir_count == 1 then return hit(3) end      -- clumps -> turn
    if stir_count == 2 then return hit(5) end      -- needs fuel -> shovel
    if stir_count == 3 then return hit(4) end      -- flickers -> bellows
    smelt_done = true
    return hit(7)                                  -- roundtime, then done
  end
  if command == "turn crucible with my stirring rod" then return hit(7) end
  if command == "push fuel with my shovel" then return hit(7) end
  if command == "push my bellows" then return hit(7) end
  if command == "pour my flux in crucible" then
    smelt_done = true
    return hit(7)
  end
  error("unexpected makesteel probe command: " .. command)
end

local result = dr.activities.run("makesteel", { argv = { "1", "h", "refine" } })
assert(result.ok and result.status == "complete", tostring(result.status))
assert(result.count == 1 and result.carbon == "h" and result.refined == true)
assert(coal_in_crucible == 3 and iron_in_crucible == 1,
       "coal " .. coal_in_crucible .. " iron " .. iron_in_crucible)

local function count(entry)
  local total = 0
  for _, value in ipairs(sequence) do
    if value == entry then total = total + 1 end
  end
  return total
end
local function position(entry)
  for index, value in ipairs(sequence) do
    if value == entry then return index end
  end
  error("missing from sequence: " .. entry .. " in " .. table.concat(sequence, ","))
end
-- High carbon: one iron (7) and three coal (2) orders, each sent twice.
assert(count("order 7") == 2, "iron orders: " .. count("order 7"))
assert(count("order 2") == 6, "coal orders: " .. count("order 2"))
assert(count("stow nugget") == 4)
assert(position("copper:2000") < position("order 7"))
-- Smelt loop reacted to every reply, then stowed the rod and the ingot.
assert(position("turn crucible with my stirring rod") < position("push fuel with my shovel")
       and position("push fuel with my shovel") < position("push my bellows"))
assert(count("stow ingot") == 2, "ingot stows: " .. count("stow ingot"))
-- Refine: flux bought at the finisher room, poured over the steel ingot.
assert(position("exists flux") < position("order 9")
       and position("order 9") < position("put my steel ingot in crucible")
       and position("put my steel ingot in crucible") < position("pour my flux in crucible"),
       table.concat(sequence, ","))

-- Argument validation: 0, 22, and an unknown word are usage errors.
for _, bad in ipairs({ { "0" }, { "22" }, { "1", "x" } }) do
  local ok, why = pcall(dr.activities.run, "makesteel", { argv = bad })
  local failed = not ok or (type(why) == "table" and why.ok ~= true)
  assert(failed, "bad arguments accepted: " .. table.concat(bad, " "))
end

dr.log = original_log
dr.log("makesteel-behavior-probe: ok")
