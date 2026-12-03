local activities = {
  "barb-magic", "medic-check", "memory-orbs", "first-aid", "tendother",
  "scholarship-train", "theurgy", "trading-train", "crystal-arcana",
  "collect", "locksmithing", "healme", "safe-room", "favor", "om", "tithe",
  "carve-bead",
}
for _, name in ipairs(activities) do
  assert(dr.activities.exists(name), name .. " is not registered")
  assert(loadfile(dr.paths.scripts .. "/activities/" .. name .. ".lua", "t"),
    name .. " activity does not compile")
  assert(loadfile(dr.paths.scripts .. "/" .. name .. ".lua", "t"),
    name .. " wrapper does not compile")
end
assert(dr.activities.canonical_name("Barb_Magic") == "barb-magic")
assert(dr.activities.canonical_name("medic_check") == "medic-check")
assert(dr.activities.canonical_name("orbs") == "memory-orbs")
assert(dr.activities.canonical_name("sell_loot") == "sell-loot")
assert(loadfile(dr.paths.scripts .. "/Barb_Magic.lua", "t"))
assert(loadfile(dr.paths.scripts .. "/medic_check.lua", "t"))
assert(loadfile(dr.paths.scripts .. "/orbs.lua", "t"))

local charts = assert(loadfile(
  dr.paths.scripts .. "/activities/first-aid-data.lua", "t"))()
assert(#charts == 132)
assert(charts[1][1] == "Rat" and charts[1][2] == "Rat" and charts[1][3] == 0)
assert(charts[132][1] == "Xala'shar" and charts[132][3] == 1050)

local perceived = dr.health.parse_perceived_lines({
  "Jang has a dormant infection.",
  "Jang has a cyanide poison coursing through his veins.",
  "A large black blood mite is attached on his left arm.",
  "Wounds to the chest:",
  "Fresh Internal: deep bruising -- harmful",
})
assert(perceived.diseased and perceived.poisoned)
assert(#perceived.parasites == 1 and perceived.parasites[1].body_part == "left arm")
assert(#perceived.wounds == 1 and perceived.wounds[1].severity == 5)

dr.command = function(command)
  assert(command == "wealth")
  return { reason="prompt", lines={
    "  Dokoras: 1 silver, 2 bronze, 3 copper (123 copper Dokoras)",
  } }
end
local copper = dr.money.wealth_copper("Dokoras")
assert(copper == 123)

dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.wait_prep = function() end
local projected_settings = {}
dr.settings.get = function(id)
  if projected_settings[id] ~= nil then return projected_settings[id], nil end
  if id == "safe_room" then return 2030017 end
  return nil, "unknown_setting"
end
dr.skills.ensure = function() return true end

-- Collect preserves the fixed room and repeats until BOTH Outdoorsmanship
-- and Perception are done learning: mind locked, or at the rank cap
-- (2026-09-30; a capped skill reads "clear 0/34" forever).
local mindstates = { Outdoorsmanship = 0, Perception = 0 }
local ranks = { Outdoorsmanship = 500, Perception = 500 }
local collect_commands, walks = 0, {}
dr.activity_support.mindstate = function(name) return mindstates[name] or 0 end
dr.activity_support.skill = function(name)
  return { name = name, rank = ranks[name] or 0, mindstate = mindstates[name] or 0 }
end
dr.activity_support.walk = function(room) walks[#walks + 1] = room end
dr.activity_support.command = function(command)
  assert(command == "collect rock practice")
  collect_commands = collect_commands + 1
  if collect_commands == 2 then mindstates.Outdoorsmanship = 34 end
  if collect_commands == 3 then mindstates.Perception = 34 end
  return { reason = "match", pattern_index = 1, match = "Roundtime" }
end
local result = dr.activities.run("collect", {})
assert(result.ok and result.status == "complete" and collect_commands == 3,
       "collects until both lock, got " .. collect_commands)
assert(walks[1] == 2030017)
-- Perception at the 1750 cap counts as locked: Outdoorsmanship alone ends it.
mindstates.Outdoorsmanship, mindstates.Perception = 0, 0
ranks.Perception = 1750
collect_commands = 0
result = dr.activities.run("collect", {})
assert(result.ok and collect_commands == 2, "cap = locked, got " .. collect_commands)
ranks.Perception = 500

-- Crystal success waits for the full enlightenment event; concentration is a skip.
dr.activity_support.command = function(command)
  assert(command == "gaze my san crystal")
  return { reason = "match", pattern_index = 1, match = "soft light blossoms" }
end
dr.wait_regex = function(pattern, options)
  assert(string.find(pattern, "quite enlightened", 1, true))
  assert(options.timeout_ms == 0)
  return { reason = "match", pattern_index = 1 }
end
result = dr.activities.run("crystal-arcana", {})
assert(result.ok and result.status == "complete")
dr.activity_support.command = function()
  return { reason = "match", pattern_index = 2, match = "lack the concentration" }
end
result = dr.activities.run("crystal-arcana", {})
assert(result.ok and result.status == "cooldown")

-- Barbarian abilities retain configured order, one retreat retry, and standing repair.
dr.character = function() return "Dehaka" end
local commands, fixed, first = {}, 0, true
dr.activity_support.fix_standing = function() fixed = fixed + 1 return true end
dr.activity_support.command = function(command)
  commands[#commands + 1] = command
  if first and command ~= "retreat" then
    first = false
    return { reason = "match", pattern_index = 5, match = "You must be unengaged" }
  end
  if command == "retreat" then
    return { reason = "match", pattern_index = 1, match = "You retreat" }
  end
  return { reason = "match", pattern_index = 1, match = "activated" }
end
result = dr.activities.run("barb-magic", {})
assert(result.ok and result.attempted == 3 and result.activated == 3)
assert(commands[2] == "retreat" and fixed >= 3)

-- Projected Barbarian settings work for a character with no checked-in table.
dr.character = function() return "Nobody" end
projected_settings["activities.barb_magic"] = {
  abilities = { "Tenacity" }, sit_to_meditate = true,
  meditation_pause_timer = 7,
}
commands, fixed = {}, 0
local pauses = {}
dr.wait_ms = function(milliseconds) pauses[#pauses + 1] = milliseconds end
dr.activity_support.command = function(command)
  commands[#commands + 1] = command
  return { reason = "match", pattern_index = 1, match = "activated" }
end
result = dr.activities.run("barb-magic", {})
assert(result.ok and result.attempted == 1 and result.activated == 1)
assert(commands[1] == "retreat" and commands[2] == "sit"
  and commands[3] == "meditate tenacity")
assert(pauses[1] == 7000)
projected_settings["activities.barb_magic"] = nil
dr.wait_ms = function() end

-- Memory orbs preserve consumed-orb handling and source/processed restoration.
dr.character = function() return "Brachius" end
local orb_held, source_count, processed_count = false, 1, 0
dr.hands = function()
  local hand = orb_held
    and { empty=false, id="orb-1", noun="orb", text="a memory orb" }
    or { empty=true, id="", noun="", text="" }
  return { right=hand, left={ empty=true, id="", noun="", text="" } }
end
dr.activity_support.command = function(command)
  if command == "get my memory orb from my backpack" then
    if source_count == 0 then return { reason="match", pattern_index=2, match="not found" } end
    source_count = source_count - 1; orb_held = true
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "invoke my orb" then
    orb_held = false
    return { reason="match", pattern_index=1, match="pops like a soap bubble" }
  elseif command == "get my memory orb from my case" then
    if processed_count == 0 then return { reason="match", pattern_index=2, match="not found" } end
    processed_count = processed_count - 1; orb_held = true
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "put my memory orb in my backpack" then
    source_count = source_count + 1; orb_held = false
    return { reason="match", pattern_index=1, match="You put" }
  end
  error("unexpected orb command: " .. command)
end
result = dr.activities.run("memory-orbs", {})
assert(result.ok and result.handled == 1 and result.consumed == 1)

-- Projected orb settings likewise remove the character-name gate.
dr.character = function() return "Nobody" end
projected_settings["activities.memory_orbs"] = {
  item = "memory orb", source_container = "satchel",
  processed_container = "locker",
}
orb_held, source_count, processed_count = false, 1, 0
dr.activity_support.command = function(command)
  if command == "get my memory orb from my satchel" then
    if source_count == 0 then return { reason="match", pattern_index=2, match="not found" } end
    source_count = source_count - 1; orb_held = true
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "invoke my orb" then
    orb_held = false
    return { reason="match", pattern_index=1, match="pops like a soap bubble" }
  elseif command == "get my memory orb from my locker" then
    return { reason="match", pattern_index=2, match="not found" }
  end
  error("unexpected projected orb command: " .. command)
end
result = dr.activities.run("memory-orbs", {})
assert(result.ok and result.handled == 1 and result.consumed == 1)
projected_settings["activities.memory_orbs"] = nil

-- Character gates are explicit for profile-specific ports, never silent no-ops.
dr.character = function() return "Nobody" end
for _, name in ipairs({ "barb-magic", "medic-check", "memory-orbs",
                         "scholarship-train", "trading-train", "locksmithing",
                         "healme", "theurgy" }) do
  result = dr.activities.run(name, {})
  assert(not result.ok and result.status == "not_configured", name)
end

dr.log("remaining-activities-parity-probe: ok")
