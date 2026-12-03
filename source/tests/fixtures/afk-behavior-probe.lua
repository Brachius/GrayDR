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
-- The afk lane rule (Brachius 2026-09-22, after Matza died): afk never sends
-- beside another script. When it must act it stops the other scripts first
-- and acts alone; while a Hunt with its own vitality stop is running it
-- leaves low vitality to the hunt; the idle nudge only fires when alone.
local settings = {
  ["activities.afk_health_threshold"] = 30,
  ["activities.afk_justice_threshold"] = 4,
  ["activities.afk_depart_on_death"] = false,
  ["activities.afk_depart_type"] = "item",
}
dr.settings.get = function(id) return settings[id] end
dr.character = function() return "Matza" end
dr.graceful_requested = function() return false end
dr.status = function() return "n" end
dr.state = function() return { room = { number = 1, title = "Somewhere" } } end

local vitals = { health = 100, spirit = 100 }
dr.vital = function(id) return vitals[id] end

local watches = {}
dr.watch = {
  add = function(name) watches[name] = "pending" end,
  get = function(name) return { reason = watches[name] or "pending" } end,
  reset = function(name) watches[name] = "pending" end,
}

local running = {}
local stops, commands, sends, cancels = {}, {}, {}, 0
dr.scripts.list = function()
  local list = {}
  for _, name in ipairs(running) do
    list[#list + 1] = { name = "C:/GrayDR/scripts/" .. name .. ".lua" }
  end
  return list
end
dr.scripts.stop = function(name)
  stops[#stops + 1] = name
  for i = #running, 1, -1 do
    if running[i] == name then table.remove(running, i) end
  end
  return 1
end
dr.travel = dr.travel or {}
dr.travel.cancel = function() cancels = cancels + 1 end
dr.send = function(text) sends[#sends + 1] = text end
dr.activity_support.command = function(text)
  commands[#commands + 1] = text
  return { reason = "prompt", kind = "silent" }
end

local hunt_busy = false
dr.workflow = dr.workflow or {}
dr.workflow.acquire = function(resource, _options)
  assert(resource == "hunt-active:Matza", "lease resource: " .. tostring(resource))
  if hunt_busy then return { reason = "busy" } end
  return { reason = "acquired", fencing_token = "token" }
end
local releases = 0
dr.workflow.release = function() releases = releases + 1 end

-- The clock: every wait is one tick; the scenario script runs on ticks.
local tick = 0
local script = nil
dr.wait_ms = function()
  tick = tick + 1
  if tick > 400 then error("afk did not finish within 400 ticks", 0) end
  if script then script(tick) end
end

local function run_afk()
  tick = 0
  local chunk = assert(loadfile(dr.paths.scripts .. "/activities/afk.lua", "t"))
  return chunk({})
end

local function has(list, value)
  for _, item in ipairs(list) do if item == value then return true end end
  return false
end

-- 1. Low vitality during a hunt that owns it: afk waits; when the hunt is
--    over it stops master-train, prints the record lines, sends the exit.
running = { "master-train" }
hunt_busy = true
script = function(t)
  if t == 5 then vitals.health = 20 end
  if t == 40 then hunt_busy = false end
end
local result = run_afk()
assert(result.status == "exited", "afk did not exit: " .. tostring(result.status))
assert(#stops == 1 and stops[1] == "master-train",
       "expected master-train stopped once, got " .. table.concat(stops, ","))
assert(#running == 0, "master-train still listed")
assert(has(commands, "health") and has(commands, "avoid all"),
       "record lines missing: " .. table.concat(commands, ","))
assert(#sends == 1 and sends[1] == "exit", "exit not sent: " .. table.concat(sends, ","))
assert(cancels >= 1, "travel not cancelled on take-over")
assert(releases >= 1, "the lease probe must release what it acquired")
-- The hunt was busy from tick 5 to tick 40: nothing may have gone out then.
assert(tick > 40, "afk acted before the hunt was over (tick " .. tick .. ")")

-- 2. Alone (the engine's background service beside afk does not count,
--    Ratti 2026-09-22): the idle nudge goes out; low vitality logs out with
--    no stops - the service is never stopped either.
stops, commands, sends = {}, {}, {}
running = { "profit-tracker-service" }
hunt_busy = false
vitals.health = 100
script = function(t)
  if t == 5 then watches["afk-idle"] = "match" end
  if t == 12 then vitals.health = 20 end
end
result = run_afk()
assert(result.status == "exited", "afk did not exit when alone")
assert(#stops == 0, "nothing to stop when alone, got " .. table.concat(stops, ","))
local nudged = false
for _, command in ipairs(commands) do
  if command == "tdp" or command == "time" or command == "age" then nudged = true end
end
assert(nudged, "idle nudge not sent when alone: " .. table.concat(commands, ","))
assert(#sends == 1 and sends[1] == "exit", "exit not sent when alone")

-- 3. Beside a running script the idle nudge stays in: the script owns the lane.
stops, commands, sends = {}, {}, {}
running = { "utility-train" }
vitals.health = 100
script = function(t)
  if t == 5 then watches["afk-idle"] = "match" end
  if t == 12 then vitals.health = 20 end
end
result = run_afk()
assert(result.status == "exited", "afk did not exit beside utility-train")
for _, command in ipairs(commands) do
  assert(command ~= "tdp" and command ~= "time" and command ~= "age",
         "idle nudge sent beside a running script")
end
assert(#stops == 1 and stops[1] == "utility-train",
       "utility-train must be stopped before the logout")

print("afk-behavior-probe: ok")
