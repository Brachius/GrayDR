-- summoning (summoning.lic port, 2026-09-11): summon, break, pathway,
-- repeat until the target mind state; stops at the max threshold.
assert(dr.activities.exists("summoning"), "summoning activity is not registered")
assert(loadfile(dr.paths.scripts .. "/summoning.lua", "t"),
       "standalone summoning wrapper does not compile")
assert(loadfile(dr.paths.scripts .. "/activities/summoning.lua", "t"),
       "summoning activity does not compile")
assert(type(dr.summoning) == "table"
       and type(dr.summoning.summon_weapon) == "function"
       and type(dr.summoning.break_summoned_weapon) == "function",
       "dr.summoning (DRCS port) is missing")

local values = {
  ["activities.summoning_target_increment"] = 17,
  ["activities.summoning_max_threshold"] = 28,
  summoned_weapons_element = "",
  summoned_weapons_ingot = "",
}
dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end
dr.char_info = function() return { guild = "Warrior Mage", circle = 30 } end
dr.skills.ensure = function() return true end
local summoning_mindstate = 26
dr.skills.get = function(name)
  return { name = name, rank = 300, percent = 0,
           mindstate = name == "Summoning" and summoning_mindstate or 0,
           mindstate_name = "clear" }
end
dr.status = function() return "y" end
local held = nil
dr.hands = function()
  return {
    right = held and { empty = false, id = "1", noun = "sword", text = held }
                 or { empty = true, id = "", noun = "", text = "Empty" },
    left = { empty = true, id = "", noun = "", text = "Empty" },
  }
end
dr.items.hands_empty = function() return held == nil end
dr.send = function() end
dr.wait_roundtime = function() end
dr.wait_ms = function() end

local commands = {}
local blind = {}
local blind_command = function(command)
  blind[#blind + 1] = command
  return { reason = "match", kind = "success" }
end
dr.activity_support.command = function(command, patterns)
  if patterns == nil then return blind_command(command) end
  commands[#commands + 1] = command
  if command == "summon weapon" then
    held = "electric sword"
    return { reason = "match", pattern_index = 2, match = "you draw out" }
  elseif command == "break my electric sword" then
    held = nil
    -- Each break pulses one mind state.
    summoning_mindstate = summoning_mindstate + 1
    return { reason = "match", pattern_index = 1, match = "Focusing your will" }
  end
  return { reason = "match", pattern_index = 1, match = patterns and patterns[1] or "" }
end

local result = dr.activities.run("summoning", {})
assert(result.ok and result.status == "complete", tostring(result.status))
-- Start 26, increment 17, max 28 -> goal 28: exactly two cycles.
assert(result.goal == 28, "goal was " .. tostring(result.goal))
assert(result.cycles == 2, "cycles was " .. tostring(result.cycles))
assert(result.mindstate == 28)
local summons, breaks = 0, 0
for _, command in ipairs(commands) do
  if command == "summon weapon" then summons = summons + 1 end
  if command == "break my electric sword" then breaks = breaks + 1 end
end
assert(summons == 2 and breaks == 2, "summon/break counts " .. summons .. "/" .. breaks)
assert(#blind == 2 and blind[1] == "pathway focus damage",
       "pathway focus must follow every break")

-- Already at the max threshold: nothing is sent.
commands = {}
blind = {}
summoning_mindstate = 30
result = dr.activities.run("summoning", {})
assert(result.ok and result.cycles == 0 and #commands == 0 and #blind == 0,
       "at the threshold the trainer must not summon")

-- The trainer is Warrior Mage only.
dr.char_info = function() return { guild = "Bard", circle = 30 } end
local ok, err = pcall(dr.activities.run, "summoning", {})
assert(not ok or (type(err) == "table" and err.ok ~= true),
       "a non-Warrior-Mage must be refused")

dr.log("summoning-behavior-probe: ok")
