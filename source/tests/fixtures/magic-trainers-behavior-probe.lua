for _, name in ipairs({ "utility-train", "ward-train", "sorcery-train", "aug-train" }) do
  assert(dr.activities.exists(name), name .. " is not registered")
  assert(loadfile(dr.paths.scripts .. "/" .. name .. ".lua", "t"))
  assert(loadfile(dr.paths.scripts .. "/activities/" .. name .. ".lua", "t"))
end

local expected = {
  Alaint = { room = 2034108, cambrinth = "cambrinth prism",
    Utility = { "heal", 32, 32, 32 },
    Warding = { "IC", 31, 31, 31 },
    Sorcery = { "AOT", 16, 17, 17 } },
  Brachius = { room = 2030017, cambrinth = "belt buckle",
    Utility = { "blend", 30, 30, 30 },
    Warding = { "ey", 33, 33, 33 },
    Sorcery = { "ecry", 23, 24, 23 } },
  Braxa = { room = 2032019, cambrinth = "cambrinth prism",
    Utility = { "DA", 28, 28, 28 },
    Warding = { "SP", 25, 26, 26 },
    Sorcery = { "CV", 18, 19, 18 } },
  Jang = { room = 2032019, cambrinth = "cambrinth prism",
    Utility = { "nou", 25, 25, 25, 25 },
    Warding = { "non", 22, 23, 23, 22 },
    Sorcery = { "bless", 12, 13 } },
  Tirax = { room = 2032019, cambrinth = "cambrinth prism",
    Utility = { "MRE", 16, 16, 16, 16, 16 },
    Warding = { "SL", 30, 55 },
    Sorcery = { "shadows", 30, 50 } },
}

for character, values in pairs(expected) do
  local config = assert(dr_magic_training_config[character])
  assert(config.room == values.room and config.cambrinth == values.cambrinth)
  assert(config.cambrinth_invoke_exact_amount == true)
  for _, skill in ipairs({ "Utility", "Warding", "Sorcery" }) do
    local spell = config.spells[skill]
    local wanted = values[skill]
    assert(spell.abbrev == wanted[1] and spell.mana == wanted[2])
    for index, amount in ipairs(spell.cambrinth) do
      assert(amount == wanted[index + 2])
    end
  end
end
assert(dr_magic_training_config.Tirax.spells.Sorcery.tattoo == true)

local commands = {}
local prepared_state = "None"
-- The offline stand-in for dr.command: scripted answer lines per command,
-- matched against the caller's patterns in ARRIVAL order exactly as the
-- engine does (the first line that matches any pattern wins; no match =
-- the engine's timeout). The casting library judges a cast by the spell's
-- own success line from data/spell-messages.yaml (positive verdict,
-- 2026-09-17), so each cast answer below is that spell's real line.
local EILLIES_CRY = "The spell leaves you oddly moved, as though a sublime utterance is within your grasp, yet not easily expressed."
local SHADOWS = "There is a subtle change in the lighting around you.  You should find it easier to skulk in the shadows now."
local cast_response_lines = { EILLIES_CRY }
local function answer_lines(command)
  if string.find(command, "release mana", 1, true) then
    return { "You aren't harnessing any mana." }
  elseif string.find(command, "release spell", 1, true) then
    return { "You aren't preparing a spell." }
  elseif string.find(command, "release symbiosis", 1, true) then
    return { "You release the symbiosis." }
  elseif string.find(command, "prepare symbiosis", 1, true) then
    return { "You recall the exact details of the symbiosis." }
  elseif string.find(command, "invoke tattoo", 1, true) then
    return { "Closing your eyes, you carefully bend some mana streams through the tattoo on your arm." }
  elseif string.find(command, "charge my", 1, true) then
    return { "The cambrinth absorbs all of the energy." }
  elseif string.find(command, "invoke my", 1, true) then
    return { "You reach for its center and invoke the cambrinth." }
  elseif string.find(command, "prepare ", 1, true) then
    return { "You trace an angular sigil in the air, shaping the pattern of the spell." }
  elseif command == "cast" then
    prepared_state = "None"
    return cast_response_lines
  end
  return { "You gesture." }
end
dr.command = function(command, patterns, options)
  commands[#commands + 1] = command
  local lines = answer_lines(command)
  if type(patterns) ~= "table" or #patterns == 0 then
    return { reason = "prompt", lines = lines }
  end
  for _, line in ipairs(lines) do
    for index, pattern in ipairs(patterns) do
      if dr.match(pattern, line) then
        return { reason = "match", pattern_index = index, match = line, lines = lines }
      end
    end
  end
  return { reason = "timeout", lines = lines }
end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.wait_prep = function() end
dr.prepared_spell = function() return prepared_state end
-- AUTOCAST (2026-09-24): the trainers never send cast; the game fires the
-- prepared spell and the library waits for its outcome. The stand-in
-- answers that wait with cast_response_lines and empties the slot.
dr.wait_regex = function(patterns, options)
  for _, line in ipairs(cast_response_lines) do
    for index, pattern in ipairs(patterns) do
      if dr.match(pattern, line) then
        prepared_state = "None"
        return { reason = "match", pattern_index = index, match = line, text = line }
      end
    end
  end
  -- No known line: the game cast (slot empties) and the next prompt came.
  prepared_state = "None"
  return { reason = "prompt" }
end
dr.watch = { add = function() return true end, get = function() return nil end,
             remove = function() return true end, reset = function() return true end,
             set = function() return true end }
dr.hands = function()
  return { right = { empty = true, text = "", id = "" },
           left = { empty = true, text = "", id = "" } }
end
dr.skills.get = function(name)
  if name == "Arcana" then return { rank = 1000, mindstate = 0 } end
  return { rank = 500, mindstate = 0 }
end

commands = {}
local integral_cast_ok = dr.spells.cast({
  name = "Eillie's Cry", abbrev = "ecry", mana = 33.0,
  symbiosis = true, cast = "cast",
}, {})
assert(integral_cast_ok)
local integral_commands = table.concat(commands, "\n")
assert(string.find(integral_commands, "prepare ecry 33", 1, true))
assert(not string.find(integral_commands, "prepare ecry 33.0", 1, true),
       "normal casting leaked a decimal mana amount")

-- The cast verdict belongs to the complete command response, not its generic
-- first line.  This is the exact ordering seen in game when cambrinth-assisted
-- Symbiosis casts backfire.
commands = {}
cast_response_lines = {
  "You gesture.",
  "Your cambrinth prism emits a loud *snap* as it discharges all its power to aid your spell.",
  "Your spell barely backfires.",
}
local backfire_ok, backfire_reason = dr.spells.cast({
  name = "Divine Armor", abbrev = "DA", mana = 28,
  symbiosis = true, cambrinth = { 28, 28 }, cast = "cast",
}, {
  cambrinth = "cambrinth prism", cambrinth_cap = 108,
  stored_cambrinth = false, cambrinth_invoke_exact_amount = true,
})
assert(backfire_ok == false
       and backfire_reason == "BACKFIRE: Your spell barely backfires.",
       tostring(backfire_reason))
local backfire_commands = table.concat(commands, "\n")
assert(string.find(backfire_commands, "release symbiosis", 1, true),
       "backfire did not release the prepared Symbiosis")

-- The cast that lands as the prep finishes (Croflux ETF, 2026-09-16): the
-- first line back is "You feel fully prepared", the openers follow, and
-- the verdict is the backfire further down. No opener ends the wait.
commands = {}
cast_response_lines = {
  "You feel fully prepared to cast your spell.",
  "You roll your hands in an elliptical pattern in front of you.",
  "A spinning ball of vivid blue aether appears within the pattern your hands define.",
  "Your cambrinth armband emits a loud *snap* as it discharges as much power as necessary, leaving a large amount left for future use.",
  "Your spell backfires somewhat.",
}
local late_ok, late_reason = dr.spells.cast({
  name = "Ethereal Fissure", abbrev = "ETF", mana = 10, cast = "cast",
}, {})
assert(late_ok == false
       and string.find(tostring(late_reason), "BACKFIRE: Your spell backfires", 1, true) == 1,
       tostring(late_reason))

-- Same shape, clean cast: only the spell's own success line is the verdict.
cast_response_lines = {
  "You feel fully prepared to cast your spell.",
  "You roll your hands in an elliptical pattern in front of you.",
  "A spinning ball of vivid blue aether appears within the pattern your hands define.",
  "The spherical ellipse of vivid blue aether flattens and expands. A fine mist covers the ellipse, which clears on a gust of wind leaving a fissure in its place.",
}
commands = {}
local late_clean = dr.spells.cast({
  name = "Ethereal Fissure", abbrev = "ETF", mana = 10, cast = "cast",
}, {})
assert(late_clean == true, "a clean late answer is a success")

-- Openers alone are NOT a success any more: silence after the cast is a
-- hard stop naming the registry (user law 2026-09-17).
cast_response_lines = {
  "You roll your hands in an elliptical pattern in front of you.",
  "A spinning ball of vivid blue aether appears within the pattern your hands define.",
}
local silent_ok, silent_error = pcall(dr.spells.cast, {
  name = "Ethereal Fissure", abbrev = "ETF", mana = 10, cast = "cast",
}, {})
assert(not silent_ok and string.find(tostring(silent_error), "FATAL", 1, true)
       and string.find(tostring(silent_error), "no answer", 1, true),
       tostring(silent_error))

cast_response_lines = { SHADOWS }
local lifecycle_phases = {}
local cast_ok = dr.spells.cast({
  name = "Shadows", abbrev = "tattoo", prep = "invoke",
  omit_mana = true, cambrinth = { 50 }, cast = "cast",
}, {
  cambrinth = "cambrinth prism", cambrinth_cap = 108,
  stored_cambrinth = false, cambrinth_invoke_exact_amount = true,
  cast_lifecycle = function(phase)
    lifecycle_phases[#lifecycle_phases + 1] = phase
  end,
})
assert(cast_ok)
assert(table.concat(lifecycle_phases, ",")
       == "pre-prep,post-prep,pre-cast,post-cast")
local joined = table.concat(commands, "\n")
assert(string.find(joined, "invoke tattoo\n", 1, true),
       "tattoo prep unexpectedly included a mana argument")
assert(string.find(joined, "charge my cambrinth prism 50", 1, true))
assert(string.find(joined, "invoke my cambrinth prism 50", 1, true))

commands = {}
prepared_state = "Shadows"
dr.spells.cleanup_training({ cambrinth = { 50 }, cast = "cast" }, {
  cambrinth = "cambrinth prism", cambrinth_cap = 108,
  stored_cambrinth = false, cambrinth_invoke_exact_amount = true,
})
joined = table.concat(commands, "\n")
assert(string.find(joined, "invoke my cambrinth prism\n", 1, true),
       "cleanup did not invoke the partial charge without an amount")
assert(not string.find(joined, "invoke my cambrinth prism 50", 1, true))
assert(string.find(joined, "cast", 1, true))
assert(not string.find(joined, "release mana", 1, true), "harnessing off (2026-09-24): the cleanup never releases mana")
prepared_state = "None"

commands = {}
local multi_ok = dr.spells.charge_cambrinth({ { 10, 11 }, { 20 } }, {
  cambrinth_items = {
    { name = "first focus", cap = 30, stored = false },
    { name = "second focus", cap = 30, stored = false },
  },
  cambrinth_invoke_exact_amount = true,
})
assert(multi_ok)
joined = table.concat(commands, "\n")
assert(string.find(joined, "invoke my first focus 21", 1, true))
assert(string.find(joined, "invoke my second focus 20", 1, true))

commands = {}
local restored_number_ok = dr.spells.charge_cambrinth({ 22.0, 22.0 }, {
  cambrinth = "belt buckle", cambrinth_cap = 100,
  stored_cambrinth = false, cambrinth_invoke_exact_amount = true,
})
assert(restored_number_ok)
joined = table.concat(commands, "\n")
assert(string.find(joined, "charge my belt buckle 22", 1, true))
assert(string.find(joined, "invoke my belt buckle 44", 1, true))
assert(not string.find(joined, "22.0", 1, true))
assert(not string.find(joined, "44.0", 1, true))

local variables = {}
local logs = {}
local sends = {}
local walks = {}
local cleanup_calls = {}
local mindstates = { Utility = 34, Warding = 34, Sorcery = 34,
                     Outdoorsmanship = 34, Perception = 34 }
local character = "Braxa"
local cast_results = {}
local cast_index = 0
local active = {}
local sacrifice_result = { ok = false, status = "cooldown" }

dr.character = function() return character end
dr.log = function(text) logs[#logs + 1] = tostring(text) end
dr.send = function(command) sends[#sends + 1] = command return #sends end
dr.vars.get = function(name) return variables[name] end
dr.vars.set = function(name, value) variables[name] = value return true end
dr.skills.ensure = function() return true end
dr.activity_support.walk = function(room) walks[#walks + 1] = room end
dr.activity_support.mindstate = function(skill) return mindstates[skill] or 0 end
dr.spells.active = function() return active end
dr.spells.wait_for_resources = function(mana, concentration)
  assert(mana == 40 and concentration == 80)
end
dr.spells.cast = function(def, cfg)
  cast_index = cast_index + 1
  if cfg.cast_lifecycle then cfg.cast_lifecycle("post-prep", def, cfg) end
  local value = cast_results[cast_index] or { true, nil }
  mindstates.Utility = 34
  mindstates.Warding = 34
  mindstates.Sorcery = 34
  return value[1], value[2]
end
dr.spells.cleanup_training = function(def, cfg, active_name)
  cleanup_calls[#cleanup_calls + 1] = {
    def = def, cfg = cfg, active_name = active_name,
  }
end
dr.spells.release_prepared = function() return "answered", "released" end
dr.tarantula.run_workflow = function(name)
  assert(name == "utility-train" or name == "ward-train")
  return sacrifice_result
end
dr.activity_support.command = function(command)
  assert(command == "collect rock practice")
  return { reason = "match", pattern_index = 1, match = "Roundtime: 3 sec." }
end

-- A character absent from every checked-in table must reach both existing
-- activity paths using projected configuration alone.
local settings_get = dr.settings.get
local synthetic_buff_configuration = {
  guild = "Synthetic Guild",
  sets = {
    default = {
      { name = "Synthetic Ward", mana = 5 },
    },
  },
}
local synthetic_training_configuration = {
  room = 999001,
  spells = {
    Utility = {
      name = "Synthetic Ward", abbrev = "syn", mana = 5,
    },
  },
}
dr.settings.get = function(id)
  if id == "magic.buff_configuration" then
    return synthetic_buff_configuration
  elseif id == "magic.training" then
    return synthetic_training_configuration
  end
  return nil, "unknown_setting"
end
character = "SyntheticUnknown"
assert(dr_buff_config[character] == nil
       and dr_magic_training_config[character] == nil)
local projected, source = dr.configuration.buff_configuration()
assert(source == "settings" and projected.guild == "Synthetic Guild")
projected.guild = "mutated local copy"
assert(select(1, dr.configuration.buff_configuration()).guild
       == "Synthetic Guild")
local projected_settings_get = dr.settings.get
dr.settings.get = function(id)
  if id == "magic.buff_configuration" then return "not an object" end
  return projected_settings_get(id)
end
local invalid_ok, invalid_error = pcall(dr.configuration.buff_configuration)
assert(not invalid_ok and string.find(tostring(invalid_error),
  "magic.buff_configuration must be a configuration object", 1, true))
dr.settings.get = projected_settings_get
local result = dr.activities.run("buffs", { argv = { "list" } })
assert(result.ok and result.status == "listed")
result = dr.activities.run("utility-train", { argv = { "reset" } })
assert(result.ok and result.status == "reset")
assert(variables.utility_train_tuning_state.spells.syn.prep_mana == 5)

-- A compact GUI override may configure only one trainer, use a named room,
-- omit the derived abbreviation, and rely on canonical shared item settings.
character = "Brachius"
dr.settings.get = function(id)
  if id == "magic.training" then
    return {
      room = "safe_room",
      spells = {
        Warding = {
          name = "Essence of Yew", mana = 33,
          use_auto_mana = false, symbiosis = true,
          cambrinth = { 33, 33 },
        },
      },
    }
  elseif id == "safe_room" then
    return 2030017
  elseif id == "activities.tarantula_noun" then
    return "clockwork spider"
  elseif id == "character.trash_container" then
    return "wicker bucket"
  end
  return nil, "unknown_setting"
end
local compact = select(1, dr.configuration.magic_training())
assert(compact.spells.Utility.name == "Blend",
       "partial trainer override discarded compatibility trainers")
assert(compact.tarantula_noun == "clockwork spider")
assert(compact.trash_container == "wicker bucket")
result = dr.activities.run("ward-train", { argv = { "reset" } })
assert(result.ok and result.status == "reset")
assert(variables.ward_train_tuning_state.spells.ey.prep_mana == 33,
       "full spell name did not derive the packaged abbreviation")

dr.settings.get = settings_get
character = "Braxa"
local compatibility, compatibility_source =
  dr.configuration.buff_configuration()
assert(compatibility_source == "compatibility"
       and compatibility.guild == "Paladin")

result = dr.activities.run("utility-train", { argv = { "reset" } })
assert(result.ok and result.status == "reset",
       tostring(result.status) .. ": " .. tostring(result.error))
local state = variables.utility_train_tuning_state.spells.da
assert(state.prep_mana == 28 and state.mode == "normal"
       and state.clean_casts == 0)
assert(#walks == 0 and #cleanup_calls == 0)

result = dr.activities.run("utility-train", { argv = { "status" } })
assert(result.ok and result.status == "status")
assert(#walks == 0 and #cleanup_calls == 0)

mindstates.Utility = 0
mindstates.Outdoorsmanship = 0
cast_results = { { true, nil } }
cast_index = 0
result = dr.activities.run("utility-train", {})
assert(result.ok and result.status == "complete")
assert(walks[#walks] == 2032019)
state = variables.utility_train_tuning_state.spells.da
assert(state.clean_casts == 1 and state.lifetime_successful_casts == 1)
assert(cleanup_calls[#cleanup_calls].active_name == "Divine Armor")

variables.utility_train_tuning_state.spells.da.clean_casts = 4999
variables.utility_train_tuning_state.spells.da.mode = "normal"
mindstates.Utility = 0
cast_index = 0
result = dr.activities.run("utility-train", {})
state = variables.utility_train_tuning_state.spells.da
assert(state.prep_mana == 29 and state.clean_casts == 0
       and state.mode == "testing")

variables.utility_train_tuning_state.spells.da.clean_casts = 99
variables.utility_train_tuning_state.spells.da.mode = "testing"
mindstates.Utility = 0
cast_index = 0
result = dr.activities.run("utility-train", {})
state = variables.utility_train_tuning_state.spells.da
assert(state.prep_mana == 29 and state.cambrinth[1] == 29
       and state.cambrinth[2] == 28 and state.mode == "testing")

result = dr.activities.run("utility-train", { argv = { "reset" } })
mindstates.Utility = 0
cast_results = { { false, "BACKFIRE: Your spell pattern backfires" } }
cast_index = 0
result = dr.activities.run("utility-train", {})
state = variables.utility_train_tuning_state.spells.da
assert(state.prep_mana == 27 and state.cambrinth[1] == 28
       and state.lifetime_backfires == 1 and state.mode == "normal")
assert(variables.utilitybackfire == "yes")

character = "Tirax"
result = dr.activities.run("sorcery-train", { argv = { "reset" } })
mindstates.Sorcery = 0
cast_results = { { false, "BACKFIRE: Your spell barely backfires" } }
cast_index = 0
result = dr.activities.run("sorcery-train", {})
state = variables.sorcery_train_tuning_state.spells.shadows
assert(state.prep_mana == 30 and state.cambrinth[1] == 49,
       "tattoo backfire changed its fixed base instead of cambrinth")

character = "Brachius"
variables.sorcery_train_tuning_state = nil
mindstates.Sorcery = 0
-- User law 2026-09-17: a spell the character cannot cast is a FATAL stop
-- (configuration error), never a quiet "unknown_spell" status the
-- rotation steps past (Croflux: a Bard spell refused 360 times unnoticed).
-- Since 2026-09-29 there is no knowledge probe before the run: the first
-- real prepare raises the library's FATAL (as the stub does here). The
-- trainer's runner catches the raised error and returns a FAILED result
-- carrying the FATAL text; master-train halts on any status outside its
-- allowlist, so the plan stops loudly at this step.
local real_cast = dr.spells.cast
local sent_before_fatal = #commands
dr.spells.cast = function()
  error("FATAL: the game says this character cannot cast 'ecry' "
        .. "(\"You have no idea how to cast that spell\"). Remove it from "
        .. "this character's spell configuration.", 0)
end
cast_index = 0
local fatal_result = dr.activities.run("sorcery-train", {})
dr.spells.cast = real_cast
assert(fatal_result.ok == false and fatal_result.status == "failed",
       "unknown spell must fail the step, got " .. tostring(fatal_result.status))
assert(string.find(tostring(fatal_result.error), "FATAL", 1, true)
       and string.find(tostring(fatal_result.error), "cannot cast", 1, true),
       tostring(fatal_result.error))
for index = sent_before_fatal + 1, #commands do
  assert(not string.find(commands[index], "prepare", 1, true)
         and not string.find(commands[index], "release spell", 1, true),
         "no knowledge probe before the run: " .. commands[index])
end

-- A terminal non-backfire casting failure must stop on the first attempt. It
-- must never spin while the skill remains below mind lock.
variables.sorcery_train_tuning_state = nil
mindstates.Sorcery = 0
cast_results = { { false,
  "cast failed: You have no idea how to cast that spell" } }
cast_index = 0
local terminal_result = dr.activities.run("sorcery-train", {})
assert(not terminal_result.ok and terminal_result.status == "failed")
assert(cast_index == 1)
assert(string.find(tostring(terminal_result.error),
                   "refusing to retry", 1, true))

character = "Brachius"
active = { Blend = 10 }
mindstates.Warding = 34
result = dr.activities.run("ward-train", { argv = { "reset" } })
result = dr.activities.run("ward-train", {})
assert(result.ok and result.status == "complete")
assert(commands[#commands] == "release blend", tostring(commands[#commands]))
assert(cleanup_calls[#cleanup_calls].active_name == "Essence of Yew")

character = "Braxa"
active = {}
mindstates.Utility = 34
sacrifice_result = { ok = false, status = "cooldown", error = "7 roisaen" }
result = dr.activities.run("utility-train", {
  coordinator = "master-train", sacrifice_arcana = true,
})
assert(result.ok and result.status == "complete" and not result.sacrificed)

local original = dr_magic_training_config.Braxa.spells.Utility.use_auto_mana
dr_magic_training_config.Braxa.spells.Utility.use_auto_mana = true
result = dr.activities.run("utility-train", {})
assert(result.ok and result.status == "stopped")
dr_magic_training_config.Braxa.spells.Utility.use_auto_mana = original

variables.utility_train_tuning_state = "damaged"
result = dr.activities.run("utility-train", { argv = { "status" } })
assert(result.ok and result.status == "stopped")
result = dr.activities.run("utility-train", { argv = { "reset" } })
assert(result.ok and result.status == "reset")

-- .master-train automana (Brachius 2026-09-21): raise by one BEFORE every cast
-- (the current level is known good), stop at the first backfire, lower by
-- one, save, mode normal. Mind lock is ignored. Braxa DA starts at prep 28,
-- cambrinth [28, 28]: +1 goes to the smallest bucket, ties to the lowest
-- index (prep), so 29/[28,28] -> 29/[29,28] -> 29/[29,29] backfires ->
-- -1 from the largest bucket, ties to the lowest index -> 28/[29,29].
character = "Braxa"
active = {}
variables.utility_train_tuning_state = nil
result = dr.activities.run("utility-train", { argv = { "reset" } })
mindstates.Utility = 34
mindstates.Outdoorsmanship = 34
cast_results = { { true, nil }, { true, nil },
                 { false, "BACKFIRE: Your spell pattern backfires" } }
cast_index = 0
result = dr.activities.run("utility-train", { automana = true })
assert(result.ok and result.status == "calibrated",
       tostring(result.status) .. ": " .. tostring(result.error))
assert(cast_index == 3, "automana cast count: " .. cast_index)
state = variables.utility_train_tuning_state.spells.da
assert(state.prep_mana == 28 and state.cambrinth[1] == 29
       and state.cambrinth[2] == 29,
       "automana settled at prep " .. tostring(state.prep_mana)
         .. " cambrinth [" .. table.concat(state.cambrinth, ",") .. "]")
assert(state.mode == "normal" and state.clean_casts == 0
       and state.lifetime_backfires == 1)
assert(result.backfire_prep == 29 and result.backfire_cambrinth[2] == 29)
assert(result.prep_mana == 28 and result.cambrinth[1] == 29)
assert(walks[#walks] == 2032019)
assert(cleanup_calls[#cleanup_calls].active_name == "Divine Armor",
       "automana skipped the trainer's normal cleanup")

-- The resist line is not a backfire: cast again at the same level.
variables.utility_train_tuning_state = nil
result = dr.activities.run("utility-train", { argv = { "reset" } })
cast_results = {
  { false, "The spell pattern resists the influx of mana and collapses." },
  { true, nil },
  { false, "BACKFIRE: Your spell barely backfires" },
}
cast_index = 0
result = dr.activities.run("utility-train", { automana = true })
assert(result.ok and result.status == "calibrated" and cast_index == 3)
state = variables.utility_train_tuning_state.spells.da
assert(state.prep_mana == 28 and state.cambrinth[1] == 29
       and state.cambrinth[2] == 28,
       "resist must not raise: prep " .. tostring(state.prep_mana)
         .. " cambrinth [" .. table.concat(state.cambrinth, ",") .. "]")

-- A terminal cast failure stops automana on the first attempt.
variables.utility_train_tuning_state = nil
result = dr.activities.run("utility-train", { argv = { "reset" } })
cast_results = { { false, "cast failed: You have no idea how to cast that spell" } }
cast_index = 0
result = dr.activities.run("utility-train", { automana = true })
assert(not result.ok and result.status == "failed" and cast_index == 1)
assert(string.find(tostring(result.error), "refusing to retry", 1, true))

-- Nothing can go higher: a tattoo spell (fixed base) with its cambrinth
-- already at the cap. Left as is, reported, zero casts.
character = "Tirax"
local tirax_cap = dr_magic_training_config.Tirax.cambrinth_cap
dr_magic_training_config.Tirax.cambrinth_cap = 50
variables.sorcery_train_tuning_state = nil
result = dr.activities.run("sorcery-train", { argv = { "reset" } })
mindstates.Sorcery = 34
cast_results = {}
cast_index = 0
result = dr.activities.run("sorcery-train", { automana = true })
assert(result.ok and result.status == "capped" and cast_index == 0,
       tostring(result.status) .. ": " .. tostring(result.error))
state = variables.sorcery_train_tuning_state.spells.shadows
assert(state.prep_mana == 30 and state.cambrinth[1] == 50
       and state.mode == "normal")
dr_magic_training_config.Tirax.cambrinth_cap = tirax_cap
character = "Braxa"

-- "Cast before" + "Release buff set after" (Brachius 2026-09-30): the set a
-- trainer is listed on is cast at the start, in the training room; the ONE
-- trainer named on the Magic page releases the set's active spells when it
-- finishes; the others leave them up. A spell not in Active Spells (the
-- fissure) is never released.
do
  local release_settings_get = dr.settings.get
  dr.settings.get = function(id)
    if id == "magic.training" then
      return { room = 2032019, release_buffs_after = "Utility",
        spells = { Utility = { name = "Divine Armor", mana = 5, cambrinth = { 5 } },
                   Warding = { name = "Divine Armor", mana = 5, cambrinth = { 5 } } } }
    elseif id == "magic.buff_configuration" then
      return { sets = {
        matza_buffs = {
          cast_before = { "utility_train", "ward_train" },
          buffs = { { name = "Aura of the Tortoise", mana = 10 },
                    { name = "Ethereal Fissure", mana = 15, cast = "cast fire" } },
        },
        -- Cast by sorcery-train only; still a magic-training set, so the
        -- releasing trainer releases it too (Matza's Blessing of the Fae).
        sorcery_only = {
          cast_before = { "sorcery_train" },
          buffs = { { name = "Blessing of the Fae", mana = 5, cyclic = true } },
        },
        -- The hunt's set: no trainer listed, never touched here.
        default = { buffs = { { name = "Athleticism", mana = 20 } } },
      } }
    elseif id == "magic.cambrinth" then return "armband"
    elseif id == "magic.cambrinth_invoke_exact_amount" then return true
    end
    return release_settings_get(id)
  end
  -- The set release obeys each spell's "Release after training" switch
  -- (Brachius 2026-10-07, commit b18140f): these two are marked, the fissure
  -- and the hunt's Athleticism are not.
  local release_spells_find = dr.spells.find
  dr.spells.find = function(name)
    if name == "Aura of the Tortoise" or name == "Blessing of the Fae" then
      return { name = name, release_after_training = true }
    end
    return release_spells_find(name)
  end
  local buff_runs, released = {}, {}
  local trainer_real_run = dr.activities.run
  dr.activities.run = function(name, context)
    if name == "buffs" then
      buff_runs[#buff_runs + 1] = context.argv[1]
      return { ok = true, status = "complete" }
    end
    return trainer_real_run(name, context)
  end
  dr.spells.release = function(name) released[#released + 1] = name end
  active = { ["Aura of the Tortoise"] = 20, ["Blessing of the Fae"] = 30,
             ["Athleticism"] = 12 }

  variables.utility_train_tuning_state = nil
  result = trainer_real_run("utility-train", { argv = { "reset" } })
  mindstates.Utility = 0
  cast_results = { { true, nil } }
  cast_index = 0
  result = trainer_real_run("utility-train", {})
  assert(result.ok and result.status == "complete", tostring(result.error))
  assert(#buff_runs == 1 and buff_runs[1] == "matza_buffs",
         "the set is cast before training: " .. table.concat(buff_runs, ","))
  table.sort(released)
  assert(#released == 2 and released[1] == "Aura of the Tortoise"
         and released[2] == "Blessing of the Fae",
         "every magic-training set's active buff is released, never the fissure"
         .. " and never the hunt's default set: " .. table.concat(released, ","))

  -- Warding is listed too, but it is not the releasing trainer.
  buff_runs, released = {}, {}
  variables.ward_train_tuning_state = nil
  result = trainer_real_run("ward-train", { argv = { "reset" } })
  mindstates.Warding = 0
  cast_index = 0
  result = trainer_real_run("ward-train", {})
  assert(result.ok and result.status == "complete", tostring(result.error))
  assert(#buff_runs == 1 and buff_runs[1] == "matza_buffs")
  assert(#released == 0, "ward-train must leave the set up")

  dr.activities.run = trainer_real_run
  dr.settings.get = release_settings_get
  dr.spells.find = release_spells_find
  active = {}
end

-- "Release before training" (Brachius 2026-10-09): every trainer releases the
-- listed spells that Active Spells shows, before its first cast; a listed
-- spell that is not up draws no command.
do
  local before_settings_get = dr.settings.get
  dr.settings.get = function(id)
    if id == "magic.training" then
      return { room = 2032019, release_before = { "Manifestation", "Ethereal Shield" },
        spells = { Warding = { name = "Divine Armor", mana = 5, cambrinth = { 5 } } } }
    elseif id == "magic.cambrinth" then return "armband"
    elseif id == "magic.cambrinth_invoke_exact_amount" then return true
    end
    return before_settings_get(id)
  end
  local before_spells_find = dr.spells.find
  dr.spells.find = function(name)
    if name == "Manifestation" or name == "Ethereal Shield" then return { name = name } end
    return before_spells_find(name)
  end
  local released, released_at_cast = {}, {}
  local before_release = dr.spells.release
  dr.spells.release = function(name)
    released[#released + 1] = name
    released_at_cast[#released_at_cast + 1] = cast_index
  end
  active = { ["Manifestation"] = 9, ["Athleticism"] = 12 }
  variables.ward_train_tuning_state = nil
  result = dr.activities.run("ward-train", { argv = { "reset" } })
  mindstates.Warding = 0
  cast_results = { { true, nil } }
  cast_index = 0
  result = dr.activities.run("ward-train", {})
  assert(result.ok and result.status == "complete", tostring(result.error))
  assert(#released == 1 and released[1] == "Manifestation" and released_at_cast[1] == 0,
         "only the listed spell that is up is released, before the first cast: "
         .. table.concat(released, ","))
  dr.spells.release = before_release
  dr.spells.find = before_spells_find
  dr.settings.get = before_settings_get
  active = {}
end

-- Invoke cambrinth with SPELL (Brachius 2026-10-14): only the trainers send
-- INVOKE <item> SPELL with no amount, even with Invoke exact amount Yes.
do
  local spell_settings_get = dr.settings.get
  local spell_mode = true
  dr.settings.get = function(id)
    if id == "magic.training" then
      return { room = 2032019, invoke_spell = spell_mode,
        spells = { Warding = { name = "Divine Armor", mana = 5, cambrinth = { 5 } } } }
    elseif id == "magic.cambrinth" then return "armband"
    elseif id == "magic.cambrinth_invoke_exact_amount" then return true
    end
    return spell_settings_get(id)
  end
  local spell_cast = dr.spells.cast
  local seen = {}
  dr.spells.cast = function(def, cfg)
    seen[#seen + 1] = cfg
    return spell_cast(def, cfg)
  end
  variables.ward_train_tuning_state = nil
  result = dr.activities.run("ward-train", { argv = { "reset" } })
  mindstates.Warding = 0
  cast_results = { { true, nil } }
  cast_index = 0
  result = dr.activities.run("ward-train", {})
  assert(result.ok and result.status == "complete", tostring(result.error))
  assert(#seen == 1 and seen[1].cambrinth_invoke_exact_amount == false
         and seen[1].dedicated_camb_use == "spell",
         "SPELL mode: exact=" .. tostring(seen[1] and seen[1].cambrinth_invoke_exact_amount)
         .. " use=" .. tostring(seen[1] and seen[1].dedicated_camb_use))
  -- The spells library then sends exactly INVOKE <item> SPELL.
  commands = {}
  assert(dr.spells.charge_cambrinth({ 5 }, seen[1]))
  local sent = table.concat(commands, "\n")
  assert(string.find(sent, "invoke my armband spell", 1, true)
         and not string.find(sent, "invoke my armband 5", 1, true), sent)

  -- Switch off: exact amount as before.
  spell_mode, seen = false, {}
  mindstates.Warding = 0
  cast_index = 0
  result = dr.activities.run("ward-train", {})
  assert(result.ok and #seen == 1 and seen[1].cambrinth_invoke_exact_amount == true
         and seen[1].dedicated_camb_use ~= "spell", tostring(result.error))
  dr.spells.cast = spell_cast
  dr.settings.get = spell_settings_get
end

local utility_workflow = dr.tarantula.workflow("utility-train")
assert(utility_workflow.skill == "Arcana"
       and utility_workflow.skillset == "Magic"
       and utility_workflow.retrain == false)

dr.log("magic-trainers-behavior-probe: ok")
