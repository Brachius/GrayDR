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
local room = 222
local drained = false
local events = { 1, 2 }
local event_index = 0
local commands = {}

dr.character = function() return "Jang" end
dr.state = function() return { room = { number = tostring(room) } } end
dr.config.get = function(key)
  if key == "handoff_participants" then return { "Alaint" } end
  return nil, "unknown_setting"
end
dr.master_train.take_control = function() return nil end
dr.workflow.drain = function()
  if drained then return {} end
  drained = true
  return {
    { reason = "message", text = "handoff start test",
      source_owner = { character_id = "Alaint" } },
    { reason = "message", text = "handoff ready",
      source_owner = { character_id = "Alaint" } },
  }
end
dr.workflow.receive = function() return { reason = "timeout" } end
dr.travel.walk_to = function(target) room = tonumber(target); return true end
dr.wait_roundtime = function() end
dr.wait_ms = function() end
dr.wait_regex = function()
  event_index = event_index + 1
  return { reason = "match", pattern_index = events[event_index] }
end
dr.equipment.empty_hands = function() return true end
dr.equipment.open_container = function() return true end
dr.equipment.right_hand = function() return "blue pouch" end
dr.equipment.left_hand = function() return nil end
dr.activity_support.command = function(text)
  commands[#commands + 1] = text
  return { reason = "match", pattern_index = 1 }
end

assert(dr.handoff.pending())
assert(dr.handoff.checkpoint("fixture"))
assert(commands[1] == "nod Alaint")
assert(commands[2] == "accept")
assert(commands[3] == "put my pouch in my backpack")
assert(commands[4] == "close my thigh bag")
assert(room == 222)
assert(not dr.handoff.pending())
