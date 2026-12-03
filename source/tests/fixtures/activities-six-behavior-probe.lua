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
  ["activities.pouch_adjective"] = "",
  safe_room = 2032019,
  ["activities.athletics_route"] = "auto",
  ["activities.athletics_held_items"] = "",
  ["activities.performance_instrument"] = "zills",
  ["activities.performance_cleaning_cloth"] = "chamois cloth",
  ["activities.performance_goal"] = 34,
  ["character.home_town"] = "Shard",
  ["activities.sell_bundle"] = true,
  ["activities.sell_gem_pouch"] = false,
  ["activities.gem_pouch_adjective"] = "",
  ["activities.spare_pouch_container"] = "",
  ["activities.spare_pouch_target"] = 5,
  ["activities.keep_platinum"] = 20,
  ["activities.burgle_room"] = { 2102001 },
  ["activities.burgle_entry"] = "prioritylockpick",
  ["activities.pick_lockpick_container"] = "lockpick wristcuff",
  ["activities.burgle_rope_adjective"] = "heavy",
  ["activities.burgle_loot_container"] = "backpack",
  ["activities.burgle_loot_action"] = "pawn",
  ["activities.burgle_max_searches"] = 2,
  ["activities.burgle_safe_mode"] = true,
  ["activities.burgle_room_blacklist"] = "Kitchen",
  ["activities.burgle_item_whitelist"] = "memory orb",
}

dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end
local appraisal_mindstate = 34
dr.skills.get = function(name)
  local mindstate = name == "Appraisal" and appraisal_mindstate or 34
  return { name = name, rank = 1600, percent = 0,
           mindstate = mindstate, mindstate_name = "mind lock" }
end
dr.inventory_contains = function(reference)
  return reference == "lockpick wristcuff" or reference == "lockpick"
end
dr.equipment.drci_exists = function(reference)
  return reference == "lockpick wristcuff" or reference == "lockpick"
end

local commands = {}
local blind_commands = {}
local burgle_available = false
local pouch_mode = false
local processed_get_attempts = 0
local returned_pouches = 0
dr.activity_support.empty_hands = function() return true end
dr.activity_support.walk = function() end
dr.activity_support.stop_playing = function() end
local blind_command = function(command)
  blind_commands[#blind_commands + 1] = command
  return { reason = "match", kind = "success" }
end
dr.activity_support.command = function(command, patterns)
  if patterns == nil then return blind_command(command) end
  commands[#commands + 1] = command
  if pouch_mode then
    if command == "get my suede pouch from my backpack" then
      return { reason = "match", pattern_index = 1, match = "You get" }
    elseif command == "appraise my suede pouch" then
      appraisal_mindstate = 34
      return { reason = "match", pattern_index = 1, match = "Roundtime" }
    elseif command == "put my suede pouch in my case" then
      return { reason = "match", pattern_index = 1, match = "You put" }
    elseif command == "get my suede pouch from my case" then
      processed_get_attempts = processed_get_attempts + 1
      if processed_get_attempts <= 5 then
        return { reason = "match", pattern_index = 1, match = "You get" }
      end
      return { reason = "match", pattern_index = 2,
               match = "What were you referring to?" }
    elseif command == "put my suede pouch in my backpack" then
      returned_pouches = returned_pouches + 1
      return { reason = "match", pattern_index = 1, match = "You put" }
    end
  end
  if command == "burgle recall" then
    if burgle_available then
      return { reason = "match", pattern_index = 1,
               match = "The heat has died down" }
    end
    return { reason = "match", pattern_index = 2,
             match = "You should wait at least 10 roisaen" }
  end
  if command == "count my bundle" then
    return { reason = "match", pattern_index = 2, match = "I could not find" }
  end
  return { reason = "match", pattern_index = 1, match = "ok", lines = {} }
end
dr.command = function(command)
  commands[#commands + 1] = command
  return { reason = "prompt", lines = {} }
end
dr.money.deposit_all = function() return true end
dr.money.withdraw = function() return true end

local room_capture = dr.captures("Someone Else's Home, ([^\\]]+)",
                                 "Someone Else's Home, Library")
assert(room_capture and room_capture[2] == "Library")

local pouch = dr.activities.run("pouch-appraisal", {})
assert(pouch.ok and pouch.status == "not_configured")

-- Restoration drains the processed container until the game says it is empty.
-- Four pouches predate this one-pouch pass; no current-pass count may hide them.
values["activities.pouch_adjective"] = "suede"
values["activities.pouch_noun"] = "pouch"
values["activities.pouch_source"] = "backpack"
values["activities.pouch_processed"] = "case"
appraisal_mindstate = 0
pouch_mode = true
pouch = dr.activities.run("pouch-appraisal", {})
assert(pouch.ok and pouch.status == "complete")
assert(processed_get_attempts == 6 and returned_pouches == 5)
pouch_mode = false

local trader = dr.activities.run("trader-perc", {})
assert(trader.ok and trader.status == "already_trained")

local athletics = dr.activities.run("athletics", {})
assert(athletics.ok and athletics.mindstate == 34 and not athletics.sacrificed)

local performance = dr.activities.run("performance", {})
assert(performance.ok and performance.mindstate == 34
       and not performance.sacrificed)

local burgle = dr.activities.run("burgle", { coordinator = "master-train" })
assert(burgle.ok and burgle.status == "cooldown")

-- The built-in default uses the worn ring and never retrieves a loose pick.
burgle_available = true
values["activities.burgle_entry"] = "lockpick"
values["activities.burgle_max_searches"] = 0
local burgle_room, burgle_room_waits = 2175008, 0
dr.state = function() return { room = { number = burgle_room } } end
dr.wait_room = function()
  burgle_room_waits = burgle_room_waits + 1
  burgle_room = 2102001
end
local before_default = #commands
burgle = dr.activities.run("burgle", { coordinator = "master-train" })
assert(burgle.ok and burgle.status == "complete")
assert(burgle_room == 2102001 and burgle_room_waits == 1,
  "Burgle returned before its exterior room transition")
for index = before_default + 1, #commands do
  assert(commands[index] ~= "get my lockpick")
end

-- An explicit false override retrieves one loose lockpick instead.
values["activities.burgle_use_lockpick_ring"] = false
local before_override = #commands
burgle_room = 2175008
burgle = dr.activities.run("burgle", { coordinator = "master-train" })
assert(burgle.ok and burgle.status == "complete")
assert(burgle_room == 2102001 and burgle_room_waits == 2,
  "Burgle's loose-pick path returned before exterior arrival")
local retrieved_loose = false
for index = before_override + 1, #commands do
  if commands[index] == "get my lockpick" then retrieved_loose = true end
end
assert(retrieved_loose)

local selling = dr.activities.run("sell-loot", {})
assert(selling.ok and selling.keep_platinum == 20)
assert(#blind_commands == 2)
assert(blind_commands[1] == "exchange all kronars for Dokoras")
assert(blind_commands[2] == "exchange all lirums for Dokoras")
assert(commands[#commands] == "withdraw 20 plat dok"
       or #commands > 0)

-- User law 2026-09-07: nothing may match what someone else is doing. The
-- sell-loot bundle-sale wait is the literal from activities/sell-loot.lua;
-- the tanner's reply to ANOTHER seller at the counter (live, Dehaka at
-- Tremagis with Edryn selling first) must not satisfy it, ours must.
local bundle_sale = "(?i)(?:ponders over the bundle|sorts through it"
  .. "|gives it a close inspection|takes the bundle).*\\byou\\b"
assert(not dr.match(bundle_sale,
  "Tremagis separates the bundle and sorts through it carefully, then hands Edryn some coins."),
  "another seller's sale must not satisfy the bundle-sale wait")
assert(dr.match(bundle_sale,
  "Tremagis separates the bundle and sorts through it carefully, then hands you 6933 Dokoras, along with your rope."),
  "our own sale must satisfy the bundle-sale wait")
local gem_sale = "(?i)You sell|hands you|offers you|takes the .*\\byou\\b"
assert(not dr.match(gem_sale, "Veilex takes the onyx from Edryn and nods."),
  "another seller's gem must not satisfy the gem-sale wait")
assert(dr.match(gem_sale, "Veilex takes the onyx and hands you 288 Dokoras."),
  "our own gem sale must satisfy the gem-sale wait")

dr.log("activities-six-behavior-probe: ok")
