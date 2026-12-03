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
assert(dr.activities.exists("hospital-heal"),
       "hospital-heal activity is not registered")
assert(loadfile(dr.paths.scripts .. "/hospital-heal.lua", "t"),
       "standalone hospital-heal wrapper does not compile")
assert(loadfile(dr.paths.scripts .. "/activities/hospital-heal.lua", "t"),
       "hospital-heal activity does not compile")

local engine_log = dr.log

local completion_pattern = "(?i)^The last of your wounds knit shut\\b"
  .. "|^You sit up\\.$"
  .. "|^Alaint whispers,\\s*\"done!?\"\\s*$"
assert(dr.match(completion_pattern,
  "The last of your wounds knit shut, a cool wave of relief washing over you."))
assert(dr.match(completion_pattern, "You sit up."))
assert(dr.match(completion_pattern, 'Alaint whispers, "done"'))
assert(dr.match(completion_pattern, 'Alaint whispers, "Done!"'))
assert(not dr.match(completion_pattern, 'Quartho whispers, "done"'))

local parsed = dr.health.parse_lines({
  "Your body feels at full strength.",
  "You have minor abrasions to the left arm, light scratches to the right arm, tiny scratches to the left leg, minor abrasions to the right leg, light scratches to the chest, minor abrasions to the abdomen.",
})
assert(#parsed.wounds == 6)
for _, wound in ipairs(parsed.wounds) do
  assert((wound.severity == 1 or wound.severity == 2) and not wound.scar)
end

parsed = dr.health.parse_lines({
  "You have some tiny scars across the left arm, cuts and bruises about the right arm.",
  "Bleeding", "Area Rate", "left arm slight",
  "You have a small black blood mite on your left leg.",
  "You have a bolt lodged shallowly into your right leg.",
  "You have a dormant infection.",
  "You have a poison coursing through your veins.",
})
local saw_scar = false
local saw_serious = false
for _, wound in ipairs(parsed.wounds) do
  if wound.scar then saw_scar = true end
  if not wound.scar and wound.severity >= 3 then saw_serious = true end
end
assert(saw_scar and saw_serious)
assert(#parsed.bleeders == 1 and parsed.bleeders[1].rate == "slight")
assert(#parsed.parasites == 1)
assert(#parsed.lodged == 1)
assert(parsed.diseased and parsed.poisoned)

local captured_health_options = nil
dr.command = function(command, patterns, options)
  assert(command == "health" and #patterns == 0)
  captured_health_options = options
  return {
    reason = "prompt",
    lines = { "You have cuts and bruises about the left arm." },
  }
end
parsed = dr.health.check()
assert(parsed.wounds[1].severity == 3)
-- HEALTH ends on the prompt AFTER "Your body feels" (Lich check_health's
-- issue_command start line), never on an earlier prompt (2026-09-17).
assert(captured_health_options.prompt_after == "^Your body feels\\b"
       and captured_health_options.maximum_diagnostic_lines == 120)

local values = {
  safe_room = 900001,
}
dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end

local healthy = {
  wounds = {}, bleeders = {}, parasites = {}, lodged = {},
  poisoned = false, diseased = false,
}
local serious = {
  wounds = { { severity = 3, scar = false } },
  bleeders = {}, parasites = {}, lodged = {},
  poisoned = false, diseased = false,
}

local function run_scenario(options)
  options = options or {}
  local health_index = 0
  local look_count = 0
  local commands = {}
  local walks = {}
  local logs = {}
  local players = options.players or ""
  local objects = options.objects or ""
  local completion_ready = false
  local completion_watch = nil
  local waited_for_completion = false
  local waited_at_plant = false
  local plant_failure_reported = false

  dr.log = function(text)
    text = tostring(text)
    logs[#logs + 1] = text
    if text == "Waiting for healing to finish." then
      waited_for_completion = true
    end
    if text == "Waiting for the plant to finish healing." then
      waited_at_plant = true
    end
  end
  dr.health.check = function()
    health_index = health_index + 1
    return options.health[health_index] or options.health[#options.health]
  end
  dr.state = function()
    return { room = { players = players, objects = objects } }
  end
  dr.character = function() return options.character or "Tirax" end
  dr.send = function(command)
    commands[#commands + 1] = command
    if command == "look" then
      look_count = look_count + 1
      if options.clear_queue_on_look == look_count then players = "" end
      if options.completion_on_look == look_count then completion_ready = true end
    end
    return #commands
  end
  dr.wait_ms = function()
    if waited_for_completion
        or (waited_at_plant and not options.plant_fails) then
      completion_ready = true
    end
  end
  dr.wait_roundtime = function() end
  dr.wait_prep = function() end
  dr.watch.add = function(name, patterns)
    assert(name == "hospital-heal-complete" and #patterns == 1)
    local pattern = patterns[1].pattern
    assert(string.find(pattern, "The last of your wounds knit shut", 1, true))
    assert(string.find(pattern, "You sit up", 1, true))
    assert(string.find(pattern, "Alaint whispers", 1, true))
    completion_watch = name
  end
  dr.watch.get = function(name)
    assert(name == completion_watch)
    if options.plant_fails and waited_at_plant and not plant_failure_reported then
      plant_failure_reported = true
      return { reason = "match", match = options.plant_failure_text
        or "An ethereal vela'tohr plant wilts and fades." }
    end
    if not completion_ready then return { reason = "pending" } end
    return { reason = "match", match = options.completion_text
      or "The last of your wounds knit shut." }
  end
  dr.watch.remove = function(name)
    assert(name == completion_watch)
    completion_watch = nil
  end
  dr.activity_support.walk = function(room)
    walks[#walks + 1] = room
    if options.fail_hospital and room == 2014200 then
      error("unable to reach Quentin's hospital: no route", 0)
    end
    if options.fail_safe and room == 900001 then
      error("unable to reach safe room: no route", 0)
    end
  end
  dr.activity_support.command = function(command)
    commands[#commands + 1] = command
    if command == "look" or command == "stand" then
      dr.send(command) -- the probe counts looks on the bare-send stand-in
      return { reason = "match", kind = "success" }
    end
    if string.sub(command, 1, 6) == "touch " then
      if options.touch_refused then
        return { reason = "match", pattern_index = 2,
                 match = "You should wait a moment." }
      end
      return { reason = "match", pattern_index = 1,
               match = "You reach out to touch it." }
    end
    if command == "lie" then
      return { reason = "match", pattern_index = options.lie_pattern or 1,
               match = options.lie_pattern == 3
                 and "You should stand up first" or "You lie down" }
    end
    error("unexpected hospital probe command: " .. command)
  end
  dr.activity_support.fix_standing = function()
    commands[#commands + 1] = "stand"
    return true
  end

  local activity_context = {}
  if options.arguments ~= nil then
    activity_context.arguments = options.arguments
  else
    activity_context.argv = options.argv or {}
  end
  local result = dr.activities.run("hospital-heal", activity_context)
  return {
    result = result, commands = commands, walks = walks, logs = logs,
    health_checks = health_index,
    waited_for_completion = waited_for_completion,
  }
end

local scenario = run_scenario({ health = { healthy } })
assert(scenario.result.ok and scenario.result.status == "not_needed")
assert(#scenario.walks == 0)

-- User rule 2026-09-02: ANY wound sends the character to the hospital.
-- (Lich only went past five minor wounds or at one serious wound.)
local one_minor = {
  wounds = { { severity = 1, scar = false } },
  bleeders = {}, parasites = {}, lodged = {},
  poisoned = false, diseased = false,
}
scenario = run_scenario({ health = { one_minor } })
assert(scenario.result.ok and scenario.walks[1] == 2014200,
       "a single minor wound must send the character to the hospital")

local six_minors = {
  wounds = {}, bleeders = {}, parasites = {}, lodged = {},
  poisoned = false, diseased = false,
}
for _ = 1, 6 do
  six_minors.wounds[#six_minors.wounds + 1] = {
    severity = 1, scar = false,
  }
end
scenario = run_scenario({ health = { six_minors } })
assert(scenario.result.ok and scenario.walks[1] == 2014200)

local serious_scars = {
  wounds = { { severity = 8, scar = true } },
  bleeders = {}, parasites = {}, lodged = {},
  poisoned = false, diseased = false,
}
scenario = run_scenario({ health = { serious_scars } })
assert(scenario.result.ok and scenario.walks[1] == 2014200,
       "port did not preserve Lich's observable scar-counting behavior")

scenario = run_scenario({
  health = { serious, serious },
  players = "Also here: Stranger who is lying down, Tirax who is lying down and Alaint who is lying down.",
  objects = "You also see a swaying thornbush.",
  clear_queue_on_look = 2,
})
assert(scenario.result.ok and scenario.result.status == "complete")
assert(scenario.walks[1] == 2014200 and scenario.walks[2] == 900001)
assert(scenario.waited_for_completion)
local touches = 0
local lies = 0
for _, command in ipairs(scenario.commands) do
  if string.sub(command, 1, 6) == "touch " then touches = touches + 1 end
  if command == "lie" then lies = lies + 1 end
end
assert(touches == 1 and lies == 1)
local queue_message = false
for _, line in ipairs(scenario.logs) do
  if line == "Waiting for: Stranger." then queue_message = true end
end
assert(queue_message, "courtesy queue did not exclude own characters")

scenario = run_scenario({
  health = { healthy }, arguments = "force", lie_pattern = 3,
  players = "Also here: Stranger who is lying down.",
  clear_queue_on_look = 2,
  completion_text = 'Alaint whispers, "done"',
})
assert(scenario.result.ok and scenario.waited_for_completion)
assert(scenario.walks[1] == 2014200 and scenario.walks[2] == 900001)
assert(scenario.health_checks == 1,
       "hospital wait consulted incomplete visible HEALTH data")

scenario = run_scenario({
  health = { serious, healthy },
  players = "Also here: Stranger who is lying down.",
  clear_queue_on_look = 3,
})
assert(scenario.result.ok and scenario.waited_for_completion)
assert(scenario.health_checks == 1,
       "minor visible wounds incorrectly ended full hospital healing")

scenario = run_scenario({
  health = { serious },
  players = "Also here: Stranger who is lying down.",
  objects = "You also see an ethereal vela'tohr thicket.",
  completion_on_look = 2,
})
assert(scenario.result.ok and not scenario.waited_for_completion)
assert(scenario.health_checks == 1)
local courtesy_lies = 0
for _, command in ipairs(scenario.commands) do
  if command == "lie" then courtesy_lies = courtesy_lies + 1 end
end
assert(courtesy_lies == 0,
       "tree completion during courtesy wait still started NPC healing")

values["activities.healing_plant_adjectives"] = "radiant"
values["activities.healing_plant_nouns"] = "flower"
scenario = run_scenario({
  health = { serious }, objects = "You also see a radiant flower.",
})
local touched_custom = false
for _, command in ipairs(scenario.commands) do
  if command == "touch flower" then touched_custom = true end
end
assert(touched_custom)
values["activities.healing_plant_adjectives"] = nil
values["activities.healing_plant_nouns"] = nil

scenario = run_scenario({ health = { serious }, fail_hospital = true })
assert(not scenario.result.ok and scenario.result.status == "failed")
local stopped = false
for _, line in ipairs(scenario.logs) do
  if string.find(line, "*** HOSPITAL-HEAL STOPPED:", 1, true) then
    stopped = true
  end
end
assert(stopped)

scenario = run_scenario({ health = { serious }, fail_safe = true })
assert(not scenario.result.ok and scenario.walks[1] == 2014200
       and scenario.walks[2] == 900001)

scenario = run_scenario({ health = { serious }, argv = { "bogus" } })
assert(scenario.result.ok and scenario.result.status == "help")
assert(#scenario.walks == 0)

-- Brachius 2026-09-21: wounds or bleeders only. Poison, disease, parasites and
-- lodged items alone are not a reason to go (Quentin brushes those off).
for _, only in ipairs({
    { poisoned = true }, { diseased = true },
    { parasites = { { kind = "parasite" } } },
    { lodged = { { kind = "lodged" } } } }) do
  scenario = run_scenario({ health = { {
    wounds = {}, bleeders = {},
    parasites = only.parasites or {}, lodged = only.lodged or {},
    poisoned = only.poisoned == true, diseased = only.diseased == true,
  } } })
  assert(scenario.result.ok and scenario.result.status == "not_needed"
         and #scenario.walks == 0,
         "poison/disease/parasite/lodged alone sent the character to the hospital")
end
scenario = run_scenario({ health = { {
  wounds = {}, bleeders = { { rate = "slight" } }, parasites = {}, lodged = {},
  poisoned = false, diseased = false,
} } })
assert(scenario.result.ok and scenario.walks[1] == 2014200,
       "a bleeder alone must still send the character to the hospital")

-- The plant's give-up lines (from the logs) versus lines about other people.
local plant_failure = "(?i)^The vela'tohr \\w+ recoils from you\\b"
  .. "|vela'tohr .* wilts and fades\\.$"
assert(dr.match(plant_failure,
  "The vela'tohr briar recoils from you, raising several bruised and oozing leaves in a protective barrier. You sense that this particular plant has healed all that it can."))
assert(dr.match(plant_failure, "An ethereal vela'tohr plant wilts and fades."))
assert(dr.match(plant_failure,
  "A twisted vela'tohr briar emanating a viridescent hazy mist wilts and fades."))
assert(not dr.match(plant_failure,
  "A vela'tohr briar recoils from Draegoth, raising several bruised and oozing leaves in a protective barrier."))
assert(not dr.match(plant_failure,
  "An ethereal vela'tohr thicket wilts and fades slightly, a lone plant remaining."))

local function tally(commands)
  local touches, lies = 0, 0
  for _, command in ipairs(commands) do
    if string.sub(command, 1, 6) == "touch " then touches = touches + 1 end
    if command == "lie" then lies = lies + 1 end
  end
  return touches, lies
end
local function logged(logs, wanted)
  for _, line in ipairs(logs) do if line == wanted then return true end end
  return false
end

-- Empath plant room configured (Brachius 2026-09-21): plant there, touch
-- connects, wait standing, finish line -> safe room. Quentin never visited.
values["activities.empath_plant_room"] = 900002
scenario = run_scenario({
  health = { serious },
  objects = "You also see an ethereal vela'tohr plant.",
})
assert(scenario.result.ok and scenario.result.status == "complete"
       and scenario.result.healed_by == "plant",
       tostring(scenario.result.status) .. ": " .. tostring(scenario.result.error))
assert(#scenario.walks == 2 and scenario.walks[1] == 900002
       and scenario.walks[2] == 900001, "the plant room heal went to Quentin")
local touches, lies = tally(scenario.commands)
assert(touches == 1 and lies == 0, "lay down at the plant or touched twice")
assert(logged(scenario.logs, "Waiting for the plant to finish healing."))

-- The plant gives up mid-heal (recoil or fade): on to Quentin, old sequence.
for _, failure in ipairs({
    "An ethereal vela'tohr plant wilts and fades.",
    "The vela'tohr plant recoils from you, raising several bruised and oozing leaves in a protective barrier. You sense that this particular plant has healed all that it can.",
  }) do
  scenario = run_scenario({
    health = { serious }, plant_fails = true, plant_failure_text = failure,
    objects = "You also see an ethereal vela'tohr plant.",
  })
  assert(scenario.result.ok and scenario.result.healed_by == "hospital",
         tostring(scenario.result.error))
  assert(#scenario.walks == 3 and scenario.walks[1] == 900002
         and scenario.walks[2] == 2014200 and scenario.walks[3] == 900001,
         "plant failure did not fall back to Quentin")
  touches, lies = tally(scenario.commands)
  assert(touches == 2 and lies == 1,
         "Quentin sequence after a plant failure: touches=" .. touches .. " lies=" .. lies)
  assert(logged(scenario.logs, "The plant could not finish healing; going to Quentin."))
end

-- No plant in the plant room: straight on to Quentin.
scenario = run_scenario({ health = { serious }, objects = "" })
assert(scenario.result.ok and #scenario.walks == 3 and scenario.walks[1] == 900002
       and scenario.walks[2] == 2014200 and scenario.walks[3] == 900001)
touches, lies = tally(scenario.commands)
assert(touches == 0 and lies == 1)
assert(logged(scenario.logs, "No usable vela'tohr plant here; going to Quentin."))

-- The touch is refused at the plant: Quentin.
scenario = run_scenario({
  health = { serious }, touch_refused = true,
  objects = "You also see an ethereal vela'tohr plant.",
})
assert(scenario.result.ok and #scenario.walks == 3 and scenario.walks[2] == 2014200)
touches, lies = tally(scenario.commands)
assert(touches == 2 and lies == 1)

-- A room name resolves through Room Aliases; a bad one is a loud stop.
values["activities.empath_plant_room"] = "plant room"
values.room_aliases = { ["plant room"] = 900002 }
scenario = run_scenario({
  health = { serious }, objects = "You also see an ethereal vela'tohr plant.",
})
assert(scenario.result.ok and scenario.walks[1] == 900002,
       "the plant room alias did not resolve")
values["activities.empath_plant_room"] = "nowhere"
scenario = run_scenario({ health = { serious } })
assert(not scenario.result.ok and #scenario.walks == 0,
       "an unresolvable plant room did not stop")
values["activities.empath_plant_room"] = nil
values.room_aliases = nil

-- Blank keeps today's behavior: straight to Quentin.
values["activities.empath_plant_room"] = "   "
scenario = run_scenario({ health = { serious } })
assert(scenario.result.ok and scenario.walks[1] == 2014200)
values["activities.empath_plant_room"] = nil

engine_log("hospital-heal-behavior-probe: ok")
