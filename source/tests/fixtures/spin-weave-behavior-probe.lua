local support = dr.activity_support
local crafting = dr.crafting

assert(dr.activities.exists("spin"), "spin activity is not registered")
assert(dr.activities.exists("weave-cloth"),
       "weave-cloth activity is not registered")

local commands = {}
local responses = {}
local hand_item = nil
local money_amount = nil
local orders = {}
local wheel_searches = 0
local loom_searches = 0

local function enqueue(command, pattern_count, pattern_index, options)
  responses[#responses + 1] = {
    command=command,
    pattern_count=pattern_count,
    pattern_index=pattern_index,
    reason=options and options.reason or "match",
    captures=options and options.captures or nil,
    hand=options and options.hand or nil,
  }
end

local blind_command
support.command = function(command, patterns)
  if patterns == nil then return blind_command(command) end
  commands[#commands + 1] = command
  local response = table.remove(responses, 1)
  assert(response, "unexpected command: " .. command)
  assert(response.command == command,
         "expected " .. response.command .. ", got " .. command)
  assert(#patterns == response.pattern_count,
         command .. " pattern count: " .. tostring(#patterns))
  if response.hand then hand_item = response.hand end
  return {
    reason=response.reason,
    pattern_index=response.pattern_index,
    captures=response.captures,
    match="matched",
  }
end

blind_command = function(command)
  commands[#commands + 1] = command
  if command == "get my thread" then
    hand_item = "jute thread"
  elseif command == "put my thread on loom"
      or command == "put fiber on wheel" then
    hand_item = nil
  elseif command == "stow my cloth"
      or string.sub(command, 1, 8) == "stow my " then
    hand_item = nil
  end
  return { reason = "match", kind = "success" }
end

dr.wait_ms = function() end
dr.items.waitrt = function() end

crafting.right_hand = function() return hand_item end
crafting.left_hand = function() return nil end
crafting.town = function() return "Shard" end
crafting.town_info = function(discipline)
  assert(discipline == "tailoring")
  return { ["stock-room"]=2026204 }
end
crafting.belt = function(id)
  assert(id == "crafting.outfitting_belt")
  return { name="tailor's belt", items={"scissors"} }
end
crafting.ensure_copper_on_hand = function(amount)
  money_amount = amount
  commands[#commands + 1] = "wealth dokoras"
  return true
end
crafting.order_item = function(room, number)
  assert(room == 2026204)
  orders[#orders + 1] = number
  commands[#commands + 1] = "order " .. tostring(number)
  commands[#commands + 1] = "order " .. tostring(number)
  return true
end
crafting.get_crafting_item = function(name, belt)
  assert(name == "scissors" and belt.name == "tailor's belt")
  commands[#commands + 1] = "untie my scissors from my tailor's belt"
  return true
end
crafting.stow_crafting_item = function(name, belt)
  assert(name == "scissors" and belt.name == "tailor's belt")
  commands[#commands + 1] = "tie my scissors to my tailor's belt"
  return true
end
crafting.find_wheel = function()
  wheel_searches = wheel_searches + 1
  return true
end
crafting.find_loom_room = function(override)
  assert(override == nil)
  loom_searches = loom_searches + 1
  return true
end

local function reset()
  commands = {}
  responses = {}
  hand_item = nil
  money_amount = nil
  orders = {}
end

local function run_activity(name, argv)
  local path = dr.paths.scripts .. "/activities/" .. name .. ".lua"
  local chunk = assert(loadfile(path, "t"))
  return chunk({ argv=argv or {} })
end

local function find_command(command)
  for _, value in ipairs(commands) do
    if value == command then return true end
  end
  return false
end

-- Ordinary Burlap path: four purchases/combinations, all wheel correction
-- families, and the actual held thread reference used by the final STOW.
reset()
enqueue("spin wheel", 6, 5)
enqueue("spin wheel", 6, 1)
-- Each correction is now awaited on its own reply (2026-09-13: a
-- fire-and-forget push let the next spin claim the push's roundtime).
enqueue("clean wheel", 4, 3)
enqueue("spin wheel", 6, 2)
enqueue("turn wheel", 4, 2)
enqueue("spin wheel", 6, 3)
enqueue("push wheel", 4, 1)
enqueue("spin wheel", 6, 4)
enqueue("push wheel", 4, 1)
enqueue("spin wheel", 6, 5, {hand="jute thread"})
local result = run_activity("spin", {"burlap", "heavy"})
assert(result.ok and result.status == "complete")
assert(result.material == "burlap" and result.weight == "heavy")
assert(result.thread == "jute thread")
assert(money_amount == 804 and #orders == 4)
for _, number in ipairs(orders) do assert(number == 5) end
assert(wheel_searches == 1)
assert(find_command("clean wheel"))
assert(find_command("turn wheel"))
local pushes = 0
for _, command in ipairs(commands) do
  if command == "push wheel" then pushes = pushes + 1 end
end
assert(pushes == 2)
assert(commands[#commands] == "stow my jute thread")

-- Weight defaults to heavy.  Silk preserves the first-batch mark/cut/tool
-- branch, then combines each of the remaining thirteen purchases. The game
-- now stows the cut's remainder itself (Jang 2026-09-13: "...and place the
-- excess in your hitman's backpack"), so Lich's drop/get hand shuffle is
-- skipped — it cost two 15 s timeouts against nothing in hand.
reset()
dr.crafting.bag = function() return "backpack" end
enqueue("mark my fibers at 10", 1, 1)
enqueue("cut my fibers with my scissors", 2, 1)
enqueue("spin wheel", 6, 5, {hand="silk thread"})
-- End of run: the stowed remainder comes back out of the bag and is dropped,
-- the state Lich's drop always left.
enqueue("get my fibers from my backpack", 2, 1)
enqueue("drop my fibers", 1, 1)
result = run_activity("spin", {"silk"})
assert(result.ok and result.thread == "silk thread")
assert(result.weight == "heavy" and money_amount == 2618)
assert(#orders == 14)
for _, number in ipairs(orders) do assert(number == 1) end
assert(find_command("mark my fibers at 10"))
assert(find_command("untie my scissors from my tailor's belt"))
assert(find_command("cut my fibers with my scissors"))
assert(find_command("tie my scissors to my tailor's belt"))
assert(not find_command("drop my other fibers"), "no shuffle when the excess was stowed")
assert(not find_command("get my fibers"), "no shuffle when the excess was stowed")
local combines = 0
for _, command in ipairs(commands) do
  if command == "combine my fiber" then combines = combines + 1 end
end
assert(combines == 13)
assert(commands[#commands - 2] == "stow my silk thread")
assert(commands[#commands - 1] == "get my fibers from my backpack")
assert(commands[#commands] == "drop my fibers", "the stowed excess is dropped last")

-- The older cut reply (remainder left in hand) keeps the drop/get shuffle,
-- continuing through its two observed matcher timeouts.
reset()
enqueue("mark my fibers at 10", 1, 1)
enqueue("cut my fibers with my scissors", 2, 2)
enqueue("drop my other fibers", 1, nil, {reason="timeout"})
enqueue("get my fibers", 1, nil, {reason="timeout"})
enqueue("spin wheel", 6, 5, {hand="silk thread"})
result = run_activity("spin", {"silk"})
assert(result.ok and result.thread == "silk thread")
assert(find_command("drop my other fibers"))
assert(find_command("get my fibers"))

-- A preloaded loom is drained one thread at a time.  The work loop schedules
-- TURN, CLEAN, and PUSH as the next command exactly as weave-cloth.lic does.
reset()
enqueue("look on loom", 3, 2)
enqueue("pull loom", 2, 1, {captures={"whole", "cotton"}})
enqueue("drop my cotton thread", 1, 1)
enqueue("pull loom", 2, 1, {captures={"whole", "linen"}})
enqueue("drop my linen thread", 1, 1)
enqueue("pull loom", 2, 2)
enqueue("weave loom", 6, 3)
enqueue("turn loom", 6, 6)
enqueue("weave loom", 6, 1)
enqueue("clean loom", 6, 6)
enqueue("weave loom", 6, 2)
enqueue("push loom", 6, 6, {hand="jute cloth"})
result = run_activity("weave-cloth", {})
assert(result.ok and result.status == "complete")
assert(result.cloth == "jute cloth" and loom_searches == 1)
assert(find_command("drop my cotton thread"))
assert(find_command("drop my linen thread"))
local gets, puts = 0, 0
for _, command in ipairs(commands) do
  if command == "get my thread" then gets = gets + 1 end
  if command == "put my thread on loom" then puts = puts + 1 end
end
assert(gets == 2 and puts == 2)
assert(commands[#commands] == "stow my cloth")

-- Invalid arguments fail before money, travel, or item commands.
reset()
local ok = pcall(run_activity, "spin", {"denim"})
assert(not ok and #commands == 0)
ok = pcall(run_activity, "spin", {"burlap", "featherweight"})
assert(not ok and #commands == 0)

-- Standalone wrappers delegate through the canonical runtime-discovered
-- activities and retain the structured success outcome.
reset()
enqueue("spin wheel", 6, 5, {hand="jute thread"})
script_args = {"burlap", "heavy"}
local wrapper = assert(loadfile(dr.paths.scripts .. "/spin.lua", "t"))
result = wrapper()
script_args = nil
assert(result.ok and result.thread == "jute thread")

reset()
enqueue("look on loom", 3, 3)
enqueue("weave loom", 6, 6, {hand="jute cloth"})
script_args = {}
wrapper = assert(loadfile(dr.paths.scripts .. "/weave-cloth.lua", "t"))
result = wrapper()
script_args = nil
assert(result.ok and result.cloth == "jute cloth")

dr.log("spin-weave-behavior-probe: ok")
