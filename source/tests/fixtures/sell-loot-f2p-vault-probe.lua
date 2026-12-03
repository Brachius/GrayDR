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
local values = {
  ["activities.f2p_vault_clients"] = "Matza; Croflux",
  ["activities.f2p_banker_room"] = 2015401,
  ["activities.f2p_return_platinum"] = 10,
  ["activities.f2p_idle_outdoorsmanship"] = false,
}
dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end
dr.state = function()
  return { room = { players = "Also here: Matza." } }
end

local variables = {}
dr.vars.get = function(name) return variables[name] end
dr.vars.set = function(name, value) variables[name] = value end

local inbound = {
  "SLF2P2|probe-1|PREFLIGHT|10",
  "SLF2P2|probe-1|DEPOSIT|1000|10",
  "SLF2P2|probe-1|TIP_OFFERED|1000",
}
local inbound_index = 0
dr.workflow.receive = function()
  inbound_index = inbound_index + 1
  if not inbound[inbound_index] then error("vault-probe-complete") end
  return { reason = "message", text = inbound[inbound_index],
           source_owner = { character_id = "Matza",
                            script_name = "master-train" } }
end

local outbound = {}
dr.workflow.send = function(target, text)
  outbound[#outbound + 1] = target .. ":" .. text
  return { reason = "sent", sent = true,
           target_owner = { character_id = target,
                            script_name = "master-train" } }
end

local commands = {}
local support = dr.activity_support
support.walk = function() end
support.fix_standing = function() return true end
support.command = function(command)
  commands[#commands + 1] = command
  if command == "tip Matza 1 dokoras" then
    return { reason = "match", pattern_index = 1,
             match = "You offer Matza a tip of 1 Dokora." }
  elseif command == "cancel tip" then
    return { reason = "match", pattern_index = 1,
             match = "You cancel your offer to Matza." }
  elseif command == "accept tip" then
    return { reason = "match", pattern_index = 1,
             match = "You accept Matza's tip and slip it away." }
  elseif command == "give Matza 10 platinum dokoras" then
    return { reason = "match", pattern_index = 1,
             match = "You give 10 platinum Dokoras to Matza." }
  end
  error("unexpected vault probe command: " .. command)
end

local module = assert(loadfile(
  dr.paths.scripts .. "/activities/sell-loot-f2p.lua", "t"))()
local ok, why = pcall(module.run_vault, support)
assert(not ok and string.find(tostring(why), "vault-probe-complete", 1, true))
assert(variables.sell_loot_f2p_last_served == "Matza")
assert(#outbound == 3)
assert(string.find(outbound[1], "PREFLIGHT_READY", 1, true))
assert(string.find(outbound[2], "|READY|", 1, true))
assert(string.find(outbound[3], "|DONE|", 1, true))
assert(commands[1] == "tip Matza 1 dokoras")
assert(commands[2] == "cancel tip")
assert(commands[3] == "accept tip")
assert(commands[4] == "give Matza 10 platinum dokoras")
dr.log("sell-loot-f2p-vault-probe: ok")
