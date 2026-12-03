-- Focused offline parity probes for the Lich-derived Athletics/Performance
-- behavior.  No live game commands are sent.

local values = {
  safe_room = 0,
  ["activities.performance_instrument"] = "zills",
  ["activities.performance_held_instrument"] = "",
  ["activities.performance_hand_armor"] = "",
  ["activities.performance_cleaning_cloth"] = "chamois cloth",
  ["activities.performance_goal"] = 31,
  ["activities.athletics_route"] = "wyvern",
  ["activities.athletics_held_items"] = "rocks; arrows",
  ["character.home_town"] = "Shard",
}
dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end

local skills = {
  Athletics = { name = "Athletics", rank = 1600, mindstate = 32 },
  Performance = { name = "Performance", rank = 1000, mindstate = 31 },
  Outdoorsmanship = { name = "Outdoorsmanship", rank = 1000, mindstate = 0 },
  Stealth = { name = "Stealth", rank = 1000, mindstate = 0 },
}
dr.skills.get = function(name)
  local record = skills[name]
  if not record then return nil, "not_observed" end
  return record
end
dr.skills.snapshot = function() return { complete = true } end

local vars = {}
dr.vars.get = function(name) return vars[name] end
dr.vars.set = function(name, value) vars[name] = value return true end
dr.inventory_contains = function(text)
  return text == "zills" or text == "climbing rope"
end
dr.active_spells = function() return {} end
dr.creatures = function() return {} end
dr.status = function() return "n" end
dr.wait_ms = function() end
dr.wait_roundtime = function() end

local commands = {}
local function record(command, pattern_index, match)
  commands[#commands + 1] = command
  return { reason = "match", pattern_index = pattern_index or 1,
           match = match or "ok", captures = {} }
end

-- noclean accepts the dirt warning immediately; it must not issue a second
-- PLAY command or enter the cleaning routine.
commands = {}
dr.activity_support.command = function(command)
  assert(string.sub(command, 1, 5) == "play ")
  return record(command, 2, "dirtiness may affect your performance")
end
assert(dr.performance.play_song({ instrument = "zills", worn = true,
  cloth = "chamois cloth", safe_room = 0 }, { skip_clean = true }))
assert(#commands == 1)

-- Lich cleans until complete rather than silently stopping after eight
-- attempts.  Force nine wet/dirty passes and prove the tenth completes.
commands = {}
local wipes, cleans = 0, 0
dr.items.acquire = function(item)
  if item.noun == "chamois cloth" then return { id = "cloth", noun = item.noun } end
  return { id = "zills", noun = item.noun }
end
dr.items.restore = function() return true end
dr.items.held = function() return nil end
dr.activity_support.command = function(command)
  if string.sub(command, 1, 5) == "stop " then return record(command, 1) end
  if string.sub(command, 1, 5) == "wipe " then
    wipes = wipes + 1
    return record(command, wipes <= 9 and 1 or 2)
  end
  if string.sub(command, 1, 6) == "wring " then return record(command, 1) end
  if string.sub(command, 1, 6) == "clean " then
    cleans = cleans + 1
    return record(command, cleans <= 9 and 1 or 2)
  end
  error("unexpected clean command: " .. command)
end
assert(dr.performance.clean({ instrument = "zills", worn = true,
  cloth = "chamois cloth", safe_room = 0 }, false))
assert(wipes == 10 and cleans == 10)

-- Tuning likewise continues beyond eight adjustments and preserves the
-- game's flat->sharp correction direction.
commands = {}
local tunes = 0
dr.items.hands_empty = function() return true end
dr.activity_support.command = function(command)
  if string.sub(command, 1, 5) == "stop " then return record(command, 1) end
  if string.sub(command, 1, 5) == "tune " then
    tunes = tunes + 1
    if tunes <= 9 then
      if tunes > 1 then assert(string.sub(command, -5) == "sharp") end
      return record(command, 2)
    end
    return record(command, 4)
  end
  error("unexpected tune command: " .. command)
end
assert(dr.performance.tune({ instrument = "zills", worn = true,
  cloth = "chamois cloth", safe_room = 0 }, false))
assert(tunes == 10)

-- The activity itself reaches its goal from maintained experience events and
-- never asks the game to print SKILL PERFORMANCE.
commands = {}
skills.Performance.mindstate = 31
local equipment_acquire_calls = 0
local prior_acquire = dr.items.acquire
dr.items.acquire = function()
  equipment_acquire_calls = equipment_acquire_calls + 1
  error("worn Performance instrument must not be removed or acquired")
end
dr.activity_support.command = function(command)
  if string.sub(command, 1, 5) == "play " then return record(command, 3) end
  if string.sub(command, 1, 5) == "stop " then return record(command, 1) end
  error("unexpected Performance activity command: " .. command)
end
dr.wait_regex = function()
  skills.Performance.mindstate = 32
  return { reason = "match", pattern_index = 2 }
end
local performance = dr.activities.run("performance", {
  argv = { "32" }, coordinator = "test"
})
assert(performance.ok and performance.goal == 32
       and performance.mindstate == 32)
assert(equipment_acquire_calls == 0)
dr.items.acquire = prior_acquire
for _, command in ipairs(commands) do assert(command ~= "skill performance") end

-- Athletics max is 32, held-item misses are nonfatal, and a high-rank
-- explicit wyvern run starts at the translated native UID without SKILL.
commands = {}
skills.Athletics.mindstate = 31
local walked = {}
dr.activity_support.command = function(command)
  if string.sub(command, 1, 7) == "get my " then return record(command, 2) end
  if string.sub(command, 1, 8) == "stow my " then return record(command, 2) end
  return record(command, 1)
end
dr.activity_support.walk = function(room)
  walked[#walked + 1] = room
  skills.Athletics.mindstate = 32
end
local athletics = dr.activities.run("athletics", {
  argv = { "max", "wyvern" }, coordinator = "test"
})
assert(athletics.ok and athletics.goal == 32)
assert(#walked == 1 and walked[1] == 2280070)
for _, command in ipairs(commands) do
  assert(command ~= "skill athletics" and command ~= "skill performance")
end

-- Below 540 modified ranks, undergondola selects hidden branch practice rather
-- than the high-rank travel loop.
commands = {}
walked = {}
skills.Athletics.rank = 500
skills.Athletics.mindstate = 28
values["activities.athletics_held_items"] = ""
values["activities.athletics_route"] = "auto"
dr.status = function(name)
  if name == "IconHIDDEN" then return "y" end
  return "n"
end
dr.activity_support.walk = function(room) walked[#walked + 1] = room end
dr.activity_support.command = function(command)
  if string.sub(command, 1, 15) == "climb practice " then
    return record(command, 1)
  end
  return record(command, 1)
end
dr.wait_regex = function()
  skills.Athletics.mindstate = 29
  return { reason = "match", pattern_index = 1 }
end
athletics = dr.activities.run("athletics", {
  argv = { "undergondola" }, coordinator = "test"
})
assert(athletics.ok and athletics.goal == 29)
assert(#walked == 1 and walked[1] == 2029006)

dr.log("athletics-performance-parity-probe: ok")
