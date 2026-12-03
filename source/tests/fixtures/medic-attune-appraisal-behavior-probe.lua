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
for _, name in ipairs({ "medic-plant", "attune-train", "appraisal-train" }) do
  assert(dr.activities.exists(name), name .. " is not registered")
  assert(loadfile(dr.paths.scripts .. "/" .. name .. ".lua", "t"))
  assert(loadfile(dr.paths.scripts .. "/activities/" .. name .. ".lua", "t"))
end

local perceived = dr.health.parse_perceived_lines({
  "She has 72% vitality remaining.",
  "Wounds to the left arm:",
  "Fresh External:  light scratches -- negligible",
  "Scars Internal:  painful nerves -- very severe",
  "Wounds to the chest:",
  "Fresh Internal:  deep bruising -- harmful",
})
assert(perceived.vitality == 72 and #perceived.wounds == 3)
assert(perceived.wounds[1].body_part == "left arm"
       and perceived.wounds[1].severity == 2
       and not perceived.wounds[1].internal
       and not perceived.wounds[1].scar)
assert(perceived.wounds[2].severity == 10
       and perceived.wounds[2].internal and perceived.wounds[2].scar)
assert(perceived.wounds[3].body_part == "chest"
       and perceived.wounds[3].severity == 5
       and perceived.wounds[3].internal)
assert(perceived.score == 129)

dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.wait_prep = function() end
local projected_settings = {}
dr.settings.get = function(id)
  if projected_settings[id] ~= nil then return projected_settings[id], nil end
  return nil, "unknown_setting"
end
dr.skills.ensure = function() return true end

local function run_attune(options)
  options = options or {}
  local mindstate = options.initial_mindstate or 0
  local concentrations = 0
  local moves = {}
  local walks = {}
  local logs = {}

  dr.log = function(text) logs[#logs + 1] = tostring(text) end
  dr.activity_support.walk = function(room) walks[#walks + 1] = room end
  dr.activity_support.mindstate = function() return mindstate end
  dr.activity_support.command = function(command)
    assert(command == "concentrate")
    concentrations = concentrations + 1
    if options.magic_missing_once and concentrations == 1 then
      return { reason = "match", pattern_index = 2,
               match = "That magic didn't exist." }
    end
    if options.lock_at and concentrations >= options.lock_at then
      mindstate = 34
    end
    return { reason = "match", pattern_index = 1, match = "Roundtime: 3 sec." }
  end
  dr.command = function(command)
    moves[#moves + 1] = command
    return { reason = "room" }
  end
  dr.character = function() return "Alaint" end
  dr.tarantula.run_workflow = function(name)
    assert(name == "attune-train")
    local outcome = options.sacrifice_result
      or { ok = true, status = "success", mindstate_after = 0 }
    if outcome.ok then mindstate = options.after_sacrifice_mindstate or 0 end
    return outcome
  end

  local result = dr.activities.run("attune-train", {
    argv = options.sacrifice and { "sacrifice" } or {},
    sacrifice = options.master_sacrifice == true,
  })
  return { result = result, moves = moves, walks = walks,
           concentrations = concentrations, logs = logs }
end

local scenario = run_attune({ lock_at = 2, magic_missing_once = true })
assert(scenario.result.ok and not scenario.result.sacrificed)
assert(scenario.concentrations == 2 and #scenario.moves == 0)
assert(scenario.walks[1] == 2107147)

scenario = run_attune({ lock_at = 2, sacrifice = true })
assert(scenario.result.ok and scenario.result.sacrificed)
assert(scenario.moves[1] == "ne" and scenario.moves[2] == "e",
       "the post-sacrifice pass did not continue with the next room")

scenario = run_attune({ lock_at = 1, master_sacrifice = true,
  sacrifice_result = { ok = false, status = "same_skillset" } })
assert(scenario.result.ok and scenario.result.status == "sacrifice_skipped")
local joined_logs = table.concat(scenario.logs, "\n")
assert(string.find(joined_logs, "same Magic skillset", 1, true))
assert(string.find(joined_logs, "***MASTER-TRAIN-TARANTULA-SKIP***", 1, true))

scenario = run_attune({ lock_at = 1, sacrifice = true,
  after_sacrifice_mindstate = 34 })
assert(scenario.result.ok and scenario.result.status == "sacrifice_skipped"
       and scenario.result.sacrifice_status == "not_consumed")

local exact_route = {
  "ne", "e", "ne", "e", "se", "ne", "ne", "e",
  "e", "se", "ne", "ne", "e", "e", "se", "ne",
  "e", "e", "e", "e", "e", "se", "ne", "e",
  "e", "se", "e", "se", "se", "s", "sw", "s",
}
scenario = run_attune({ lock_at = 34 })
assert(#scenario.moves == #exact_route)
for index, direction in ipairs(exact_route) do
  assert(scenario.moves[index] == direction,
         "route mismatch at " .. index .. ": " .. tostring(scenario.moves[index]))
end
assert(#scenario.walks == 2 and scenario.walks[2] == 2107147,
       "route exhaustion did not restart from the configured start room")

local function empty_hand()
  return { empty = true, id = "", noun = "", text = "" }
end

local function fiddle_hand()
  return { empty = false, id = "fiddle-1", noun = "fiddle",
           text = "a dark maple fiddle" }
end

local function run_appraisal(options)
  options = options or {}
  local right = empty_hand()
  local mindstate = 0
  local get_count = 0
  local assess_count = 0
  local stows = 0
  local walks = {}
  local logs = {}

  dr.log = function(text) logs[#logs + 1] = tostring(text) end
  dr.activity_support.walk = function(room) walks[#walks + 1] = room end
  dr.activity_support.mindstate = function() return mindstate end
  dr.hands = function() return { right = right, left = empty_hand() } end
  dr.items.restore = function(_, id)
    assert(id == "fiddle-1")
    stows = stows + 1
    right = empty_hand()
    return options.stow_failure ~= true
  end
  dr.command = function(command)
    assert(command == "get my fiddle")
    get_count = get_count + 1
    if options.missing then
      return { reason = "match", pattern_index = 4,
               match = "What were you referring to?" }
    end
    if options.get_wait and get_count == 1 then
      return { reason = "match", pattern_index = 3, match = "...wait" }
    end
    right = fiddle_hand()
    return { reason = "match", pattern_index = 1, match = "You get a fiddle." }
  end
  dr.activity_support.command = function(command)
    assert(command == "assess my fiddle")
    assess_count = assess_count + 1
    if options.assess_failure then return { reason = "timeout" } end
    if options.assess_wait and assess_count == 1 then
      return { reason = "match", pattern_index = 2, match = "...wait" }
    end
    mindstate = 34
    return { reason = "match", pattern_index = 1, match = "Roundtime: 5 sec." }
  end

-- The zills play while appraising, from this script (Brachius 2026-09-25):
-- the first song starts before the fiddle is out and the music is
-- stopped on every exit; no performance script is started.
local songs_played, music_stops = 0, 0
local play_before, stop_before = dr.performance.play_song, dr.performance.stop
local inventory_before = dr.inventory_contains
local watch_add_before, watch_get_before = dr.watch.add, dr.watch.get
local watch_reset_before, watch_remove_before = dr.watch.reset, dr.watch.remove
dr.inventory_contains = function(name) return name == "zills" end
dr.performance.play_song = function(settings)
  assert(settings.instrument == "zills" and settings.worn == true)
  assert(right.empty, "the zills start before the fiddle is out")
  songs_played = songs_played + 1
  return true
end
dr.performance.stop = function() music_stops = music_stops + 1 end
dr.watch.add = function() end
dr.watch.remove = function() end
dr.watch.reset = function() end
dr.watch.get = function() return { reason = "pending" } end
dr.scripts.start = function(name) error("a second script was started: " .. tostring(name)) end
local result = dr.activities.run("appraisal-train", {
  argv = { "ignored-like-lich" },
})
dr.performance.play_song, dr.performance.stop = play_before, stop_before
dr.inventory_contains = inventory_before
dr.watch.add, dr.watch.get = watch_add_before, watch_get_before
dr.watch.reset, dr.watch.remove = watch_reset_before, watch_remove_before
assert(songs_played == 1 and music_stops == 1,
       "one opening song, stopped on exit: songs=" .. songs_played .. " stops=" .. music_stops)
  return { result = result, get_count = get_count,
           assess_count = assess_count, stows = stows,
           walks = walks, logs = logs, right = right }
end

scenario = run_appraisal({ get_wait = true, assess_wait = true })
assert(scenario.result.ok and scenario.result.status == "complete",
       tostring(scenario.result.status) .. ": "
         .. tostring(scenario.result.error))
assert(scenario.walks[1] == 2102042 and scenario.get_count == 2
       and scenario.assess_count == 2 and scenario.stows == 1
       and scenario.right.empty)

scenario = run_appraisal({ missing = true })
assert(scenario.result.ok and scenario.result.status == "missing_fiddle"
       and scenario.stows == 0)

scenario = run_appraisal({ assess_failure = true })
assert(not scenario.result.ok and scenario.result.status == "failed"
       and scenario.stows == 1 and scenario.right.empty,
       "appraisal failure did not restore the fiddle")

local function healthy(score, bleeders)
  return { wounds = {}, bleeders = bleeders or {}, parasites = {}, lodged = {},
           poisoned = false, diseased = false, score = score or 0 }
end

local function run_medic(options)
  options = options or {}
  projected_settings = options.projected_settings or {}
  local active = {}
  for name, value in pairs(options.active or {}) do active[name] = value end
  local duration = options.duration
  local commands = {}
  local casts = {}
  local walks = {}
  local waits = {}
  local logs = {}
  local variables = {}
  local health_index = 0
  local hug_index = 0
  local returned_from_safe_room = false

  dr.character = function() return options.character or "Alaint" end
  dr.log = function(text) logs[#logs + 1] = tostring(text) end
  dr.vital = function(name)
    if name == "mana" then return "100" end
    return "100"
  end
  dr.vars.get = function(name) return variables[name] end
  dr.vars.set = function(name, value) variables[name] = value return true end
  dr.spells.active = function() return active end
  dr.spells.wait_for_resources = function() end
  dr.spells.cast = function(definition, cast_config)
    casts[#casts + 1] = definition.name
    if cast_config.cast_lifecycle then
      cast_config.cast_lifecycle("post-prep", definition, cast_config)
      cast_config.cast_lifecycle("pre-cast", definition, cast_config)
    end
    if definition.name == "Embrace of the Vela'Tohr" then
      if options.activate_ev ~= false then active[definition.name] = 100 end
      duration = options.ev_after_cast or 100
    else
      active[definition.name] = 10
    end
    return true
  end
  dr.activity_support.empty_hands = function() return true end
  dr.activity_support.walk = function(room)
    walks[#walks + 1] = room
    if room == 2034108 then returned_from_safe_room = false end
    if room == 2014200 and #walks > 1 then returned_from_safe_room = true end
  end
  dr.state = function()
    return { room = { title = "A Healerium",
      objects = options.room_objects or "a vela'tohr plant" } }
  end
  dr.hands = function()
    return { right = empty_hand(), left = empty_hand() }
  end
  dr.health.check = function()
    health_index = health_index + 1
    if returned_from_safe_room then return healthy() end
    local values = options.health or { healthy() }
    return values[health_index] or values[#values]
  end
  dr.health.perceive_self = function()
    return options.perceived or healthy()
  end
  dr.activity_support.skill = function()
    return { rank = 1000, mindstate = 0 }
  end
  dr.wait_ms = function(amount) waits[#waits + 1] = amount end
  dr.wait_roundtime = function() end
  dr.wait_prep = function() end
  dr.send = function(command)
    commands[#commands + 1] = command
    if command == "release regenerate" then active.Regenerate = nil end
    return #commands
  end
  dr.command = function(command)
    commands[#commands + 1] = command
    if command == "look" then return { reason = "prompt" } end
    if command == "concentration" then
      if duration == nil then
        return { reason = "match", pattern_index = 2, match = "Roundtime:" }
      end
      return { reason = "match", pattern_index = 1,
        match = "You sense the spell.",
        captures = { false, "about " .. tostring(duration) .. " roisaen" } }
    end
    error("unexpected medic direct command: " .. tostring(command))
  end
  dr.activity_support.command = function(command)
    assert(string.sub(command, 1, 4) == "hug ", command)
    hug_index = hug_index + 1
    local pattern_index = (options.hugs or { 2 })[hug_index] or 2
    return { reason = "match", pattern_index = pattern_index,
             match = pattern_index == 1 and "Roundtime: 3 sec."
               or "The plant has no need of healing." }
  end

  local result = dr.activities.run("medic-plant", {
    argv = options.argv or {}, coordinator = "master-train",
  })
  projected_settings = {}
  return { result = result, casts = casts, commands = commands,
           walks = walks, waits = waits, logs = logs,
           variables = variables, hugs = hug_index,
           health_checks = health_index }
end

local EV = "Embrace of the Vela'Tohr"
scenario = run_medic({ active = { [EV] = 0 }, duration = 100 })
assert(scenario.result.ok and scenario.result.hugs == 0
       and #scenario.casts == 0,
       "a clean plant cast healing spells or transferred wounds")

local synthetic_medic = {
  guild = "Empath", room = 123456, healing_room = 123457,
  patients = { "Patient One" },
  healing_waggle_set = "synthetic_healing",
  recovery_waggle_set = "synthetic_recovery",
  plant_waggle_set = "synthetic_plant",
  plant_recast_roisaen = 5,
  plant_max_health_score = 250,
  plant_resume_health_score = 100,
  plant_foc_health_score = 250,
  plant_min_vitality_percent = 70,
  mana_threshold = 40,
  cast = {},
}
local synthetic_healme = {
  health_threshold = 60,
  severity_threshold = 0,
  max_wounds_to_tend_while_prep_spells = 1,
  max_wounds_to_heal_between_perceives = 3,
  spells = {
    ["Heal Wounds"] = { name = "Heal Wounds", mana = 10 },
    ["Heal Scars"] = { name = "Heal Scars", mana = 10 },
    ["Vitality Healing"] = { name = "Vitality Healing", mana = 10 },
  },
  cast = {},
}
local synthetic_buffs = {
  guild = "Empath",
  sets = {
    synthetic_healing = {
      { name = "Heal", mana = 10 },
      { name = "Regenerate", mana = 10 },
    },
    synthetic_recovery = {
      { name = "Fountain of Creation", mana = 10 },
    },
    synthetic_plant = {
      { name = EV, mana = 10 },
    },
  },
}
scenario = run_medic({ character = "Nobody",
  active = { [EV] = 0 }, duration = 100,
  projected_settings = {
    ["activities.medic_check"] = synthetic_medic,
    ["activities.healme"] = synthetic_healme,
    ["magic.buff_configuration"] = synthetic_buffs,
  },
})
assert(scenario.result.ok and scenario.walks[1] == 123456,
       "a synthetic Medic Plant configuration was not accepted")

scenario = run_medic({ active = { [EV] = 50 }, duration = 100,
  hugs = { 1 }, argv = { "once" },
  health = { healthy(), healthy() } })
assert(scenario.result.ok and scenario.result.hugs == 1)
assert(table.concat(scenario.casts, ",") == "Heal,Regenerate")
assert(scenario.commands[#scenario.commands] == "release regenerate")

scenario = run_medic({ active = { [EV] = 50, Heal = 10, Regenerate = 10 },
  duration = 100, hugs = { 1, 2 },
  health = { healthy(), healthy(200), healthy(), healthy() } })
assert(scenario.result.ok and scenario.result.hugs == 1 and scenario.hugs == 2)
for _, amount in ipairs(scenario.waits) do
  assert(amount ~= 5000,
         "safe health below max-score incorrectly waited for resume-score")
end

scenario = run_medic({ active = { [EV] = 5 }, duration = 5,
  ev_after_cast = 100 })
assert(scenario.result.ok and scenario.casts[1] == EV,
       "proactive EV renewal did not force a fresh cast")

scenario = run_medic({ active = { [EV] = 50 }, duration = 100,
  hugs = { 3, 2 }, ev_after_cast = 100 })
local relocated = false
for _, name in ipairs(scenario.casts) do
  if name == EV then relocated = true end
end
assert(scenario.result.ok and relocated and scenario.hugs == 2,
       "no-bond HUG did not relocate EV and retry")

scenario = run_medic({ active = {}, duration = nil, activate_ev = false })
assert(not scenario.result.ok
       and string.find(scenario.result.error, "Maximum EV relocation retries", 1, true))
assert(#scenario.casts == 3 and scenario.casts[1] == EV)

scenario = run_medic({ active = { [EV] = 50 }, duration = 100,
  hugs = { 1 }, argv = { "once" },
  health = { healthy(), healthy(300), healthy(100), healthy() } })
assert(scenario.result.ok)
assert(type(scenario.variables.medic_foc_last_cast) == "number")
assert(table.concat(scenario.casts, ",")
       == "Heal,Regenerate,Fountain of Creation")

scenario = run_medic({ active = { [EV] = 50 }, duration = 100,
  hugs = { 1 }, argv = { "once", "foc-score=999" },
  health = { healthy(), healthy(100) },
  perceived = healthy(0, {
    { kind = "bleeder", body_part = "left arm", rate = "(tended)" },
  }) })
assert(scenario.result.ok)
assert(scenario.walks[1] == 2014200
       and scenario.walks[2] == 2034108
       and scenario.walks[3] == 2014200,
       "120-second passive timeout did not run healme in the safe room")

scenario = run_medic({ active = { [EV] = 0 }, duration = 100,
  argv = { "max-score=0" } })
assert(not scenario.result.ok
       and string.find(scenario.result.error, "max_health_score", 1, true))

local workflow = dr.tarantula.workflow("attune-train")
assert(workflow.skill == "Attunement" and workflow.skillset == "Magic"
       and workflow.retrain and workflow.minimum_mindstate == 17)

print("medic-attune-appraisal-behavior-probe: PASS")
