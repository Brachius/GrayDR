-- Braxa 2026-10-15 00:30: the 600 s round ran out at "nearly locked"; the
-- restart "play concerto masterful on my zills" was answered by "You finish
-- playing ..." with mind lock, then "You begin a masterful concerto". The
-- step reported runtime_limit and master-train stopped with "performance
-- could not run (runtime_limit)". The goal is the outcome.
local values = {
  ["activities.performance_instrument"] = "zills",
  ["activities.performance_held_instrument"] = "",
  ["activities.performance_cleaning_cloth"] = "chamois cloth",
  ["activities.performance_hand_armor"] = "",
  ["activities.performance_goal"] = 34,
}
dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end

local mindstate = 32
dr.skills.get = function(name)
  return { name = name, rank = 1280, percent = 75,
           mindstate = name == "Performance" and mindstate or 0,
           mindstate_name = "" }
end
dr.inventory_contains = function(reference) return reference == "zills" end

local clock = 1000
os.time = function() return clock end

local songs = 0
dr.performance.play_song = function()
  songs = songs + 1
  -- The second song is the restart after the round ran out; its answer
  -- carries the mind lock.
  if songs == 2 then mindstate = 34 end
  return true
end

-- The round: Performance rises to 33, then 601 quiet seconds pass.
dr.wait_regex = function()
  mindstate = 33
  clock = clock + 601
  return { reason = "timeout" }
end

local commands = {}
dr.activity_support.command = function(command)
  commands[#commands + 1] = command
  return { reason = "match", pattern_index = 1, match = "ok", lines = {} }
end

local result = dr.activities.run("performance",
                                 { coordinator = "master-train" })
assert(result.ok, "performance did not return ok")
assert(result.status == "goal",
       "status was " .. tostring(result.status) .. ", expected goal")
assert(result.mindstate == 34)
assert(songs == 2, "songs started: " .. tostring(songs))
assert(#commands == 1 and commands[1] == "stop play",
       "commands: " .. table.concat(commands, " | "))
