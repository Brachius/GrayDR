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
assert(dr.activities.exists("tendme"), "tendme activity is not registered")
assert(loadfile(dr.paths.scripts .. "/tendme.lua", "t"),
       "standalone tendme wrapper does not compile")
assert(loadfile(dr.paths.scripts .. "/activities/tendme.lua", "t"),
       "tendme activity does not compile")

local parsed = dr.health.parse_lines({
  "Your body feels battered.",
  "Bleeding", "Area Rate",
  "inside l. arm slight",
  "right leg death awaits",
  "skin slight",
  "You have a small red blood mite on your left hand.",
  "You have a bolt lodged deeply into your right eye.",
})
assert(#parsed.bleeders == 3)
assert(parsed.bleeders[1].body_part == "left arm"
       and parsed.bleeders[1].internal
       and parsed.bleeders[1].severity == 3
       and parsed.bleeders[1].skill_to_tend == 600)
assert(parsed.bleeders[2].body_part == "right leg"
       and parsed.bleeders[2].severity == 22
       and parsed.bleeders[2].skill_to_tend == 700,
       tostring(parsed.bleeders[2].body_part) .. "|"
         .. tostring(parsed.bleeders[2].severity) .. "|"
         .. tostring(parsed.bleeders[2].skill_to_tend))
assert(parsed.bleeders[3].body_part == "skin")
assert(parsed.parasites[1].body_part == "left hand"
       and parsed.parasites[1].severity == 1)
assert(parsed.lodged[1].body_part == "right eye"
       and parsed.lodged[1].severity == 4)

-- Monitor patterns are intentionally unanchored because watches consume the
-- normalized displayed/script line. A visible prelude cannot suppress them.
local watch_examples = {
  { "lodges .* in your .*!", "A bolt lodges shallowly in your left arm!" },
  { "You feel a slight pain from the (?<item>.*) lodged in your (?<body_part>.*)\\.",
    "You feel a slight pain from the bolt lodged in your left arm." },
  { "The bandages (?:binding|compressing) your (?<body_part>.*) (?:become|come|soak)",
    "The bandages binding your chest become soaked with blood." },
  { "You feel like now might be a good time to change the (?:bandages|bindings) on your (?<body_part>.*)\\.",
    "You feel like now might be a good time to change the bandages on your chest." },
}
for _, example in ipairs(watch_examples) do
  assert(dr.match(example[1], example[2]))
  assert(dr.match(example[1], "protocol prelude " .. example[2]))
end

dr.settings.get = function() return nil, "unknown_setting" end

local function empty_hand()
  return { empty = true, id = "", noun = "", text = "" }
end

local function held(id, noun, text)
  return { empty = false, id = id, noun = noun, text = text or noun }
end

local function healthy()
  return { wounds = {}, bleeders = {}, parasites = {}, lodged = {},
           poisoned = false, diseased = false, score = 0 }
end

local function command_list_has(commands, wanted)
  for _, command in ipairs(commands) do
    if command == wanted then return true end
  end
  return false
end

local function run_one_shot(options)
  options = options or {}
  local commands = {}
  local health_index = 0
  local left = options.left or empty_hand()
  local right = options.right or empty_hand()
  local tend_counts = {}

  dr.hands = function() return { left = left, right = right } end
  dr.state = function()
    return { room = { title = options.room_title or "",
                      objects = options.room_objects or "" } }
  end
  dr.health.check = function()
    health_index = health_index + 1
    return options.health[health_index] or options.health[#options.health]
  end
  dr.activity_support.skill = function()
    return { rank = options.first_aid_rank or 100, mindstate = 10 }
  end
  dr.activity_support.mindstate = function() return 10 end
  dr.activity_support.fix_standing = function()
    commands[#commands + 1] = "fix-standing"
    return true
  end
  dr.spells.release_invisibility = function()
    commands[#commands + 1] = "release-invisibility"
  end
  dr.wait_ms = function() end
  dr.wait_roundtime = function() end
  dr.status = function() return "n" end
  dr.send = function(command) commands[#commands + 1] = command; return #commands end
  dr.command = function(command)
    commands[#commands + 1] = command
    if command == "lower ground left" then
      left = empty_hand()
      return { reason = "match", pattern_index = 1, text = "You lower it." }
    end
    if string.sub(command, 1, 8) == "tend my " then
      local body = string.sub(command, 9)
      tend_counts[body] = (tend_counts[body] or 0) + 1
      local response = options.tend and options.tend(body, tend_counts[body], {
        set_left = function(value) left = value end,
        set_right = function(value) right = value end,
      }) or { reason = "match", pattern_index = 1,
              text = "You work carefully at tending." }
      return response
    end
    if command == "put #bolt-1 in waste bin" then
      left = empty_hand()
      return { reason = "match", pattern_index = 1,
               text = "You put a bolt in a waste bin." }
    end
    if command == "lift sword" then
      left = held("sword-1", "sword", "a steel sword")
      return { reason = "match", pattern_index = 1,
               text = "You pick up a steel sword." }
    end
    if string.sub(command, 1, 5) == "drop "
        or string.sub(command, 1, 5) == "put #"
        or string.sub(command, 1, 6) == "feed #" then
      return { reason = "match", pattern_index = 2,
               text = "No littering." }
    end
    error("unexpected tendme probe command: " .. command)
  end

  local result = dr.activities.run("tendme", {
    argv = options.argv or {}, coordinator = options.coordinator,
  })
  return { result = result, commands = commands,
           health_checks = health_index, tend_counts = tend_counts }
end

local first_health = healthy()
first_health.lodged = {
  { kind = "lodged", body_part = "left arm", severity = 2 },
}
first_health.parasites = {
  { kind = "parasite", body_part = "right leg", severity = 1 },
}
first_health.bleeders = {
  { kind = "bleeder", body_part = "chest", severity = 8,
    rate = "heavy", skill_to_tend = 90 },
  { kind = "bleeder", body_part = "left arm", severity = 3,
    rate = "slight", skill_to_tend = 30 },
  { kind = "bleeder", body_part = "left hand", severity = 3,
    rate = "slight", internal = true, skill_to_tend = 600 },
  { kind = "bleeder", body_part = "skin", severity = 3,
    rate = "slight", skill_to_tend = 30 },
  { kind = "bleeder", body_part = "right arm", severity = 4,
    rate = "slight(tended)" },
  { kind = "bleeder", body_part = "back", severity = 2,
    rate = "clotted" },
}

local scenario = run_one_shot({
  health = { first_health, healthy() },
  left = held("sword-1", "sword", "a steel sword"),
  right = held("shield-1", "shield", "a steel shield"),
  room_objects = "You also see a large waste bin.",
  coordinator = "master-train",
  tend = function(body, count, hands)
    if body == "left arm" and count == 1 then
      hands.set_left(held("bolt-1", "bolt", "a crossbow bolt"))
      return { reason = "match", pattern_index = 3,
               text = "You carefully remove a crossbow bolt from your left arm." }
    end
    if body == "right leg" then
      return { reason = "match", pattern_index = 2,
               text = "You fumble with the bandages." }
    end
    return { reason = "match", pattern_index = 1,
             text = "You work carefully at tending." }
  end,
})
assert(scenario.result.ok and scenario.result.status == "complete"
       and scenario.result.tended == 2)
assert(scenario.health_checks == 2)
assert(scenario.tend_counts.chest == 1)
assert(scenario.tend_counts["left arm"] == 2)
assert(scenario.tend_counts["right leg"] == 1)
assert(scenario.tend_counts["left hand"] == nil)
assert(scenario.tend_counts.skin == nil)
assert(scenario.tend_counts["right arm"] == nil)
assert(scenario.tend_counts.back == nil)
assert(command_list_has(scenario.commands, "put #bolt-1 in waste bin"))
local lowers, lifts = 0, 0
for _, command in ipairs(scenario.commands) do
  if command == "lower ground left" then lowers = lowers + 1 end
  if command == "lift sword" then lifts = lifts + 1 end
end
assert(lowers == 2 and lifts == 2,
       "both-hand lowering/lifting did not bracket each HEALTH pass")

-- The custom source's critical guard: a dislodge message without a newly
-- held object must never trigger a blind get/drop of like-named ammunition.
local lodged_only = healthy()
lodged_only.lodged = {
  { kind = "lodged", body_part = "left arm", severity = 2 },
}
scenario = run_one_shot({
  health = { lodged_only, healthy() },
  tend = function(_, count)
    if count == 1 then
      return { reason = "match", pattern_index = 3,
               text = "You carefully remove a crossbow bolt from your left arm." }
    end
    return { reason = "match", pattern_index = 1,
             text = "That area is not bleeding." }
  end,
})
for _, command in ipairs(scenario.commands) do
  assert(string.sub(command, 1, 5) ~= "drop "
         and string.sub(command, 1, 5) ~= "put #"
         and string.sub(command, 1, 6) ~= "feed #",
         "missing-hand dislodge tried to dispose another item")
end

-- Preserve DRC.bput's observable timeout fallthrough: an unclassified timeout
-- counts as success, causing one fresh HEALTH pass rather than a hard stop.
local slight = healthy()
slight.bleeders = {
  { kind = "bleeder", body_part = "chest", severity = 3,
    rate = "slight", skill_to_tend = 30 },
}
scenario = run_one_shot({
  health = { slight, healthy() },
  tend = function() return { reason = "timeout", text = "" } end,
})
assert(scenario.result.tended == 1 and scenario.health_checks == 2)

scenario = run_one_shot({ health = { slight }, first_aid_rank = 29 })
assert(scenario.result.tended == 0 and scenario.tend_counts.chest == nil)

scenario = run_one_shot({
  health = { slight, healthy() },
  tend = function(_, count)
    local recoveries = {
      { reason = "match", pattern_index = 4, captures = { "wait", "0" } },
      { reason = "match", pattern_index = 5 },
      { reason = "match", pattern_index = 6 },
      { reason = "match", pattern_index = 7 },
      { reason = "match", pattern_index = 8 },
      { reason = "match", pattern_index = 9 },
      { reason = "match", pattern_index = 10 },
      { reason = "match", pattern_index = 11 },
      { reason = "match", pattern_index = 12 },
    }
    return recoveries[count] or {
      reason = "match", pattern_index = 1,
      text = "You work carefully at tending.",
    }
  end,
})
assert(scenario.tend_counts.chest == 10)
assert(command_list_has(scenario.commands, "wake"))
assert(command_list_has(scenario.commands, "stop play"))
assert(command_list_has(scenario.commands, "release-invisibility"))
assert(command_list_has(scenario.commands, "unhide"))
assert(command_list_has(scenario.commands, "fix-standing"))

local help_health_checks = 0
dr.health.check = function() help_health_checks = help_health_checks + 1; return healthy() end
dr.log = function() end
local help = dr.activities.run("tendme", { argv = { "bogus" } })
assert(help.ok and help.status == "help" and help_health_checks == 0)
script_args = { "bogus" }
local entry_help = assert(loadfile(dr.paths.scripts .. "/tendme.lua", "t"))()
script_args = nil
assert(entry_help.ok and entry_help.status == "help"
       and help_health_checks == 0)

local function run_monitor(first_aid_mindstate, trigger)
  trigger = trigger or "tendme-rewrap-wound"
  local commands = {}
  local resets = {}
  local watch_patterns = {}
  local loop_waits = 0
  local trigger_pending = false
  local health_checks = 0

  dr.hands = function() return { left = empty_hand(), right = empty_hand() } end
  dr.state = function() return { room = { title = "", objects = "" } } end
  dr.health.check = function()
    health_checks = health_checks + 1
    if health_checks == 1 then return healthy() end
    return slight
  end
  dr.activity_support.skill = function()
    return { rank = 100, mindstate = first_aid_mindstate }
  end
  dr.activity_support.mindstate = function() return first_aid_mindstate end
  dr.activity_support.fix_standing = function() return true end
  dr.status = function() return "n" end
  dr.send = function(command) commands[#commands + 1] = command; return #commands end
  dr.command = function(command)
    commands[#commands + 1] = command
    if string.sub(command, 1, 10) == "unwrap my " then
      return { reason = "match", pattern_index = 1,
               text = "You unwrap some bandages." }
    end
    if string.sub(command, 1, 8) == "tend my " then
      return { reason = "match", pattern_index = 1,
               text = "You work carefully at tending." }
    end
    error("unexpected monitor command: " .. command)
  end
  dr.watch.add = function(name, definitions)
    watch_patterns[name] = definitions[1].pattern
  end
  dr.watch.get = function(name)
    if name == trigger and not trigger_pending then
      return { reason = "match", named = { body_part = "chest" } }
    end
    return { reason = "pending" }
  end
  dr.watch.reset = function(name)
    resets[#resets + 1] = name
    if name == trigger then trigger_pending = true end
    return true
  end
  dr.wait_roundtime = function() end
  dr.wait_ms = function(milliseconds)
    if milliseconds == 500 then
      loop_waits = loop_waits + 1
      if loop_waits == 2 then error("monitor-probe-stop", 0) end
    end
  end

  local ok, message = pcall(function()
    dr.activities.run("tendme", { argv = { "train", "monitor" } })
  end)
  assert(not ok and string.find(tostring(message), "monitor-probe-stop", 1, true))
  return { commands = commands, resets = resets, patterns = watch_patterns,
           health_checks = health_checks }
end

local monitor = run_monitor(29, "tendme-rewrap-wound")
assert(command_list_has(monitor.commands, "unwrap my chest"))
assert(command_list_has(monitor.commands, "tend my chest"))
assert(monitor.resets[1] == "tendme-rewrap-wound")
for _, name in ipairs({ "tendme-new-lodge", "tendme-bind-lodged",
                        "tendme-bind-wound", "tendme-rewrap-wound" }) do
  assert(type(monitor.patterns[name]) == "string")
end

monitor = run_monitor(30, "tendme-rewrap-wound")
assert(not command_list_has(monitor.commands, "unwrap my chest"))
assert(#monitor.resets == 0,
       "native rewrap watch must remain pending while First Aid is 30/34")

monitor = run_monitor(30, "tendme-bind-wound")
assert(command_list_has(monitor.commands, "tend my chest"))
assert(monitor.resets[1] == "tendme-bind-wound")

monitor = run_monitor(30, "tendme-bind-lodged")
assert(command_list_has(monitor.commands, "tend my chest"))
assert(command_list_has(monitor.resets, "tendme-bind-lodged")
       and command_list_has(monitor.resets, "tendme-new-lodge"))

monitor = run_monitor(30, "tendme-new-lodge")
assert(command_list_has(monitor.commands, "tend my chest"))
assert(command_list_has(monitor.resets, "tendme-bind-lodged")
       and command_list_has(monitor.resets, "tendme-new-lodge"))

dr.log("tendme-behavior-probe: ok")
