local values = {
  ["activities.burgle_room"] = { 2102001 },
  ["activities.burgle_entry"] = "cycle",
  ["activities.pick_lockpick_container"] = "lockpick wristcuff",
  ["activities.burgle_use_lockpick_ring"] = true,
  ["activities.burgle_rope_adjective"] = "heavy",
  ["activities.burgle_loot_container"] = "backpack",
  ["activities.burgle_loot_action"] = "keep",
  ["activities.burgle_max_searches"] = 0,
  ["activities.burgle_max_priority_mindstate"] = 26,
  ["activities.burgle_safe_mode"] = true,
  ["activities.burgle_room_blacklist"] = "Kitchen",
  ["activities.burgle_item_whitelist"] = "memory orb",
}
local available = { ["heavy rope"] = true, ["lockpick wristcuff"] = true }
local skills = {
  Athletics = { rank = 100, mindstate = 10 },
  Locksmithing = { rank = 200, mindstate = 10 },
}
local commands = {}

dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end
dr.inventory_contains = function(reference)
  error("Burgle entry checks must not use cached inventory for "
        .. tostring(reference))
end
dr.equipment.drci_exists = function(reference)
  return available[reference] == true
end
dr.skills.get = function(name)
  return { name = name, rank = skills[name].rank,
           mindstate = skills[name].mindstate }
end
dr.status = function(name)
  if name == "IconHIDDEN" or name == "IconSTANDING" then return "y" end
  return "n"
end
dr.hands = function()
  return {
    right = { empty = true, id = "", noun = "", text = "" },
    left = { empty = true, id = "", noun = "", text = "" },
  }
end
dr.watch.add = function() end
dr.watch.remove = function() end
dr.watch.get = function() return { reason = "pending" } end
dr.wait_ms = function() end
dr.send = function() return 1 end
dr.scripts.list = function() return {} end
dr.spells.release_invisibility = function() end
dr.activity_support.empty_hands = function() return true end
dr.activity_support.walk = function() end
dr.activity_support.command = function(command)
  commands[#commands + 1] = command
  if command == "burgle recall" then
    return { reason = "match", pattern_index = 1,
             match = "The heat has died down from your last caper" }
  end
  return { reason = "match", pattern_index = 1, match = "ok" }
end

local function ran(command)
  for _, value in ipairs(commands) do
    if value == command then return true end
  end
  return false
end

-- Equal cycle mindstates use rank as the tie breaker, exactly as Lich does.
local result = dr.activities.run("burgle", { coordinator = "master-train" })
assert(result.ok and ran("get my heavy rope"))

-- Prioritylockpick honors the configurable threshold and uses the worn ring.
commands = {}
values["activities.burgle_entry"] = "prioritylockpick"
skills.Athletics.mindstate = 5
skills.Locksmithing.mindstate = 26
result = dr.activities.run("burgle", { coordinator = "master-train" })
assert(result.ok and not ran("get my heavy rope") and not ran("get my lockpick"))

-- Flexible modes fall back when their preferred entry item is unavailable.
commands = {}
values["activities.burgle_entry"] = "cycle"
skills.Athletics.mindstate = 1
skills.Locksmithing.mindstate = 20
available["heavy rope"] = false
result = dr.activities.run("burgle", { coordinator = "master-train" })
assert(result.ok and not ran("get my heavy rope") and not ran("get my lockpick"))

-- Explicit entry modes do not silently switch to another method.
commands = {}
values["activities.burgle_entry"] = "rope"
local ok, failure = pcall(function()
  dr.activities.run("burgle", { coordinator = "master-train" })
end)
assert(not ok and tostring(failure):find("heavy rope", 1, true))

-- Direct use still requires the safety word; Master Train does not.
values["activities.burgle_entry"] = "lockpick"
ok, failure = pcall(function() dr.activities.run("burgle", {}) end)
assert(not ok and tostring(failure):find(".burgle start", 1, true))
result = dr.activities.run("burgle", { argv = { "start" } })
assert(result.ok)

dr.log("burgle-entry-probe: ok")
