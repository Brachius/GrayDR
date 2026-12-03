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
local room = 111
local sent, commands, gets = {}, {}, 0

dr.character = function() return "Alaint" end
dr.state = function() return { room = { number = tostring(room) } } end
dr.config.get = function(key)
  local values = {
    handoff_pouch_threshold = 1,
    handoff_give_platinum = true,
    handoff_keep_platinum = 20,
    full_pouch_container = "backpack",
    spare_gem_pouch_container = "haversack",
    gem_pouch_adjective = "blue",
    ["activities.pick_box_pouch_adjective"] = "canvas",
  }
  if values[key] == nil then return nil, "unknown_setting" end
  return values[key]
end
dr.workflow.send = function(target, text)
  sent[#sent + 1] = target .. ":" .. text
  return { reason = "sent", sent = true }
end
dr.workflow.drain = function() return {} end
local control = "handoff-test"
dr.master_train.take_control = function()
  local value = control
  control = nil
  return value
end
dr.travel.walk_to = function(target)
  room = tonumber(target)
  return true
end
dr.wait_roundtime = function() end
dr.wait_ms = function() end
dr.wait_regex = function() return { reason = "match", pattern_index = 2 } end
dr.command = function(text)
  if text == "rummage /C pouch in my backpack" then
    return { reason = "prompt", lines = { "There is nothing like that." } }
  end
  if text == "rummage /C pouch in my haversack" then
    return { reason = "prompt", lines = { "You see a canvas gem pouch." } }
  end
  if text == "wealth" then
    return { reason = "prompt", lines = {
      "Wealth:",
      "  24 silver, 72 bronze, and 75 copper Kronars (3195 copper Kronars).",
      "  43 platinum, 10 gold, 63 silver, 360 bronze, and 281 copper Dokoras (450181 copper Dokoras).",
    } }
  end
  return { reason = "prompt", lines = {} }
end
dr.equipment.empty_hands = function() return true end
dr.equipment.drci_get_item = function(ref, container)
  gets = gets + 1
  return ref == "canvas pouch" and container == "haversack" and gets >= 2
end
dr.equipment.drci_stow_item = function() return true end
dr.activity_support.command = function(text)
  commands[#commands + 1] = text
  return { reason = "match", pattern_index = 1 }
end

assert(dr.handoff.pending())
assert(sent[1] == "Jang:handoff start test")
assert(dr.handoff.checkpoint("fixture"))
assert(sent[2] == "Jang:handoff ready")
assert(commands[1] == "give Jang")
-- F2P banking (Brachius 2026-09-22): 43 platinum Dokoras on hand, keep 20 ->
-- one give of 23, dokoras only, before the nod.
assert(commands[2] == "give Jang 23 platinum dokoras",
       "expected the platinum give, got " .. tostring(commands[2]))
assert(commands[3] == "nod Jang")
assert(room == 111)
assert(not dr.handoff.pending())
