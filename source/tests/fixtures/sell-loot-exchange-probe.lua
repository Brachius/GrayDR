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
-- Sell-loot's currency exchange choice (Brachius 2026-09-22): "Exchange all
-- currencies" is the old behavior and wins over the three boxes; off, only
-- the checked currencies are exchanged; the town's own never is.
dr.activities.register("sell-loot", { file = "sell-loot.lua" })

local settings = {
  ["character.home_town"] = "Shard",
  ["activities.sell_bundle"] = false,
  ["activities.sell_gem_pouch"] = false,
  ["activities.sell_skip_bank"] = true,
  ["activities.sell_skip_exchange"] = false,
  ["activities.keep_platinum"] = 20,
  ["activities.sell_exchange_all"] = false,
  ["activities.sell_exchange_kronars"] = true,
  ["activities.sell_exchange_lirums"] = false,
  ["activities.sell_exchange_dokoras"] = true,
}
dr.settings.get = function(id)
  if settings[id] == nil then return nil, "unknown_setting" end
  return settings[id]
end
dr.log = function() end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.spells.release_invisibility = function() end
dr.money.deposit_all = function() return true end
dr.money.withdraw = function() return true end
dr.state = function() return { room = { number = 2030017, players = "" } } end
local empty = { empty = true, id = "", noun = "", text = "" }
dr.hands = function() return { right = empty, left = empty } end
dr.items.hands_empty = function() return true end
dr.activity_support.walk = function() end

local sent = {}
dr.activity_support.command = function(command)
  sent[#sent + 1] = command
  return { reason = "match", kind = "success", pattern_index = 1 }
end
dr.command = function(command)
  sent[#sent + 1] = command
  return { reason = "prompt", lines = {} }
end

local function exchanges()
  local found = {}
  for _, command in ipairs(sent) do
    if string.find(command, "exchange all ", 1, true) == 1 then found[#found + 1] = command end
  end
  return found
end

-- Boxes choose: Kronars checked, Lirums not, Dokoras checked but local.
sent = {}
local result = dr.activities.run("sell-loot", {})
assert(type(result) == "table" and result.ok, "sell-loot did not complete")
local done = exchanges()
assert(#done == 1 and done[1] == "exchange all kronars for dokoras",
       "expected only the kronar exchange, got: " .. table.concat(done, " | "))

-- "All" wins over the boxes.
settings["activities.sell_exchange_all"] = true
settings["activities.sell_exchange_kronars"] = false
sent = {}
dr.activities.run("sell-loot", {})
done = exchanges()
assert(#done == 2, "expected both foreign exchanges, got: " .. table.concat(done, " | "))

-- Nothing checked and "all" off: no exchange at all.
settings["activities.sell_exchange_all"] = false
settings["activities.sell_exchange_dokoras"] = true
sent = {}
dr.activities.run("sell-loot", {})
assert(#exchanges() == 0, "exchanged with nothing chosen: " .. table.concat(exchanges(), " | "))

print("sell-loot-exchange-probe: ok")
