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
-- Offline behavioral probe for lib/60-master-train.lua. No game commands.

local entry, entry_error = loadfile(dr.paths.scripts .. "/master-train.lua", "t")
assert(entry, entry_error)
local buffs, buffs_error = loadfile(
    dr.paths.scripts .. "/activities/buffs.lua", "t")
assert(buffs, buffs_error)

local persisted = {}
dr.vars = {
  get = function(key) return persisted[key] end,
  set = function(key, value) persisted[key] = value return true end,
}

local events = {}
dr.activities.exists = function() return true end
dr.activities.canonical_name = function(name) return name end
dr.activities.run = function(name, context)
  events[#events + 1] = name .. ":" .. tostring(context.arguments or "")
  return { ok = true }
end
dr.master_train.report = function() end
dr.master_train.take_control = function() return nil end
dr.master_train.configuration = function()
  return {
    loop = false,
    resume = true,
    plan = {
      { activity = "main-one",
        before = { { activity = "before-one", args = "vault" },
                   { activity = "before-two", args = "max" } },
        after = { { activity = "after-one", args = "34" } },
        args = "main-args", room = "" },
      { activity = "main-two", before = {}, after = {}, args = "", room = "" },
    },
  }
end

local result = dr.master_train.run({ fresh = true })
assert(result.ok == true and result.status == "complete")
assert(table.concat(events, ",") ==
       "before-one:vault,before-two:max,main-one:main-args,after-one:34,main-two:")

local listed = dr.master_train.list()
assert(table.concat(listed, "|") == "1. main-one main-args|2. main-two")

-- The running activity can add its own detail to the status line (the
-- hunt's "waiting on" text, Brachius 2026-09-29); outside a running step the
-- call does nothing.
do
  local reports = {}
  local saved_report, saved_run = dr.master_train.report, dr.activities.run
  dr.master_train.report = function(phase, index, total, activity, cycle, detail)
    reports[#reports + 1] = table.concat({ tostring(phase), tostring(index),
      tostring(total), tostring(activity), tostring(detail) }, "/")
  end
  dr.activities.run = function(name)
    if name == "main-two" then dr.master_train.detail("3 minutes left") end
    return { ok = true }
  end
  persisted.master_train_state = nil
  dr.master_train.run({ fresh = true })
  local seen = false
  for _, line in ipairs(reports) do
    if line == "running/2/2/main-two/3 minutes left" then seen = true end
  end
  assert(seen, "activity detail reached the status report: "
         .. table.concat(reports, " ; "))
  local count = #reports
  dr.master_train.detail("late")
  assert(#reports == count, "detail after the run must do nothing")
  dr.master_train.report, dr.activities.run = saved_report, saved_run
  persisted.master_train_state = nil
end

-- The status line names the step master-train is ON (Brachius 2026-09-23): a
-- stopped run at step 2 says main-two, not the last activity that finished.
do
  local logged = {}
  local real_log = dr.log
  dr.log = function(text) logged[#logged + 1] = tostring(text) end
  persisted.master_train_state = { index = 2, cycle = 4, status = "stopped", last_activity = "main-one" }
  script_args = { "status" }
  entry()
  script_args = nil
  dr.log = real_log
  assert(#logged == 1 and string.find(logged[1], "stopped | step 2 | cycle 4 | main-two", 1, true),
         "status names the current step: " .. tostring(logged[1]))
  assert(dr.master_train.step_name(99) == "", "off-plan index reads as empty")
end

-- An explicit position overrides resume state and continues forward from the
-- selected top-level row; it does not restart at step one.
persisted.master_train_state = { index = 1, cycle = 9, status = "running" }
events = {}
dr.master_train.run({ start_index = 2 })
assert(table.concat(events, ",") == "main-two:")
local valid_position, position_error = pcall(function()
  dr.master_train.run({ start_index = 3 })
end)
assert(not valid_position)
assert(string.find(tostring(position_error),
                   "integer from 1 to 2", 1, true))

-- Resume repeats the saved current top-level step, never a half-step.
persisted.master_train_state = { index = 2, cycle = 4, status = "running" }
events = {}
dr.master_train.run()
assert(table.concat(events, ",") == "main-two:")

-- Skip is consumed only after an activity returns, then advances the whole
-- top-level step without running its remaining before/main/after work.
persisted.master_train_state = nil
events = {}
local controls = 0
dr.master_train.take_control = function()
  controls = controls + 1
  return controls == 1 and "skip" or nil
end
dr.master_train.run({ fresh = true })
assert(table.concat(events, ",") == "before-one:vault,main-two:")

-- Room rows accept reusable names as well as raw UIDs. Built-in names read
-- the same effective character settings as their activities, while users can
-- add arbitrary aliases without repeating numbers throughout the plan.
local original_configuration = dr.master_train.configuration
local original_settings_get = dr.settings.get
local original_magic_training = dr.configuration.magic_training
local original_walk_to = dr.travel.walk_to
local walked = {}
dr.settings.get = function(id)
  if id == "room_aliases" then return { enchanting_room = 2042003 } end
  if id == "safe_room" then return 2032019 end
  if id == "crafting.engineering_room" then return 2032020 end
  return nil, "unknown_setting"
end
-- Jang keeps the magic room DRY by pointing it at safe_room. The built-in
-- magic_training_room name must follow that configured reference instead of
-- accepting only a numeric magic.training.room value.
dr.configuration.magic_training = function() return { room = "safe_room" } end
dr.travel.walk_to = function(room)
  walked[#walked + 1] = room
  return true
end
dr.master_train.configuration = function()
  return {
    loop = false, resume = true,
    plan = {
      { activity = "safe", room = "safe room" },
      { activity = "magic", room = "magic_room" },
      { activity = "engineering", room = "engineering_room" },
      { activity = "enchanting", room = "enchanting_room" },
      { activity = "numeric", room = "205004" },
    },
  }
end
persisted.master_train_state = nil
events = {}
dr.master_train.take_control = function() return nil end
dr.master_train.run({ fresh = true })
assert(table.concat(walked, ",") ==
       "2032019,2032019,2032020,2042003,205004")
dr.master_train.configuration = original_configuration
dr.settings.get = original_settings_get
dr.configuration.magic_training = original_magic_training
dr.travel.walk_to = original_walk_to

-- A main Buffs row uses the shared buffing-room setting. The Buffs activity
-- itself remains location-neutral so crafting and direct calls stay put.
local buff_room_sequence = {}
local buff_room_activity_run = dr.activities.run
local buff_room_configuration = dr.configuration.buff_configuration
dr.settings.get = function(id)
  if id == "activities.buffing_room" then return "safe room" end
  if id == "safe_room" then return 2030017 end
  return nil, "unknown_setting"
end
dr.configuration.buff_configuration = function()
  return { guild="Barbarian", sets={default={}} }
end
dr.travel.walk_to = function(room)
  buff_room_sequence[#buff_room_sequence + 1] = "walk:" .. tostring(room)
  return true
end
dr.activities.run = function(name)
  buff_room_sequence[#buff_room_sequence + 1] = "run:" .. tostring(name)
  return {ok=true}
end
dr.master_train.configuration = function()
  return {loop=false, resume=true, plan={{activity="buffs"}}}
end
persisted.master_train_state = nil
dr.master_train.run({fresh=true})
assert(table.concat(buff_room_sequence, ",") == "walk:2030017,run:buffs",
       "main Buffs room sequence: " .. table.concat(buff_room_sequence, ","))
dr.settings.get = original_settings_get
dr.configuration.buff_configuration = buff_room_configuration
dr.travel.walk_to = original_walk_to
dr.activities.run = buff_room_activity_run
dr.master_train.configuration = original_configuration

-- Hunt-result activities honor their own room before they run.
persisted.master_train_state = nil
local result_rooms = {}
dr.travel.walk_to = function(room)
  result_rooms[#result_rooms + 1] = room
  return true
end
dr.activities.run = function(name, context)
  events[#events + 1] = name
  if name == "hunt" then return {ok=true, reason="duration"} end
  return {ok=true}
end
dr.master_train.configuration = function()
  return {loop=false, resume=true, plan={{activity="hunt", hunt_results={
    duration={actions={{activity="cleanup", room="2032019"}},
              hunt_again=false},
  }}}}
end
events = {}
dr.master_train.run({fresh=true})
assert(table.concat(events, ",") == "hunt,cleanup")
assert(#result_rooms == 1 and result_rooms[1] == 2032019)
dr.travel.walk_to = original_walk_to

-- Tarantula's cutoff disables only Tarantula, persists across hunt-result
-- actions and repeated hunts in the same complete Master Train cycle, and
-- clears only when the full list loops and reaches Hunt again.
persisted.master_train_state = nil
local hunt_runs = 0
local tarantula_contexts = {}
dr.activities.run = function(name, context)
  if name == "hunt" then
    hunt_runs = hunt_runs + 1
    tarantula_contexts[#tarantula_contexts + 1] = {
      disabled = context.tarantula_disabled == true,
      enabled = context.tarantula == true,
      threshold = context.tarantula_stop and context.tarantula_stop.threshold,
      skill = context.tarantula_stop and context.tarantula_stop.skills[1],
    }
    if hunt_runs == 1 then
      return { ok=true, reason="duration", tarantula_disabled=true }
    end
    if hunt_runs == 2 then return { ok=true, reason="default" } end
    error("next-cycle-hunt-observed", 0)
  end
  events[#events + 1] = name
  return { ok=true }
end
dr.master_train.configuration = function()
  return {
    loop=true, resume=true,
    plan={
      { activity="hunt", tarantula=true,
        tarantula_stop={threshold=30, skills={"Bow"}}, hunt_results={
          duration={actions={{activity="cleanup"}}, hunt_again=true},
          default={hunt_again=false},
        } },
      { activity="town-work" },
    },
  }
end
events = {}
local cycled, cycle_error = pcall(function()
  dr.master_train.run({ fresh=true })
end)
assert(not cycled and string.find(tostring(cycle_error),
                                  "next-cycle-hunt-observed", 1, true))
assert(#tarantula_contexts == 3)
assert(tarantula_contexts[1].disabled == false)
assert(tarantula_contexts[2].disabled == true)
assert(tarantula_contexts[3].disabled == false)
for _, context in ipairs(tarantula_contexts) do
  assert(context.enabled == true and context.threshold == 30
         and context.skill == "Bow")
end
assert(table.concat(events, ",") == "cleanup,town-work")

-- already_trained is a hardwired advance condition. Even a repeating Default
-- handler cannot turn an already-trained skip into an endless Hunt loop.
persisted.master_train_state = nil
events = {}
local already_hunts = 0
dr.activities.run = function(name, context)
  events[#events + 1] = name
  if name == "hunt" then
    already_hunts = already_hunts + 1
    return {ok=true, reason="already_trained"}
  end
  return {ok=true}
end
dr.master_train.configuration = function()
  return {loop=false, resume=true, plan={
    {activity="hunt", hunt_results={default={hunt_again=true}}},
    {activity="town-work"},
  }}
end
local already_result = dr.master_train.run({fresh=true})
assert(already_result.ok == true and already_hunts == 1)
assert(table.concat(events, ",") == "hunt,town-work")

-- Tarantula is not a Hunt completion reason.
dr.master_train.configuration = function()
  return {loop=false, resume=true, plan={{activity="hunt", hunt_results={
    tarantula_complete={hunt_again=false},
  }}}}
end
local valid_tarantula_reason, reason_error = pcall(function()
  dr.master_train.run({fresh=true})
end)
assert(not valid_tarantula_reason)
assert(string.find(tostring(reason_error), "invalid hunt result", 1, true))

-- Named hunts (2026-09-08): `hunt <name>` selects that hunt's settings
-- layer for the whole step (before, main, hunt results, after) and
-- releases it afterwards on every exit, including a failure.
local real_hunts = dr.settings.hunts
local real_activate = dr.settings.activate_hunt
local real_deactivate = dr.settings.deactivate_hunt
local hunt_layer = {}
dr.settings.hunts = function() return { "first-aid", "boxes" } end
dr.settings.activate_hunt = function(name)
  if name ~= "first-aid" and name ~= "boxes" then return nil, "unknown_hunt" end
  hunt_layer[#hunt_layer + 1] = "on:" .. name
  return true
end
dr.settings.deactivate_hunt = function()
  hunt_layer[#hunt_layer + 1] = "off"
  return true
end
events = {}
dr.activities.run = function(name, context)
  events[#events + 1] = name .. ":" .. tostring(context.arguments or "")
  if name == "hunt" then return { ok = true, reason = "duration" } end
  return { ok = true }
end
dr.master_train.configuration = function()
  return { loop = false, resume = true, plan = {
    { activity = "hunt", args = "first-aid",
      before = { { activity = "pouch-appraisal" } },
      after = { { activity = "sell-loot" } },
      hunt_results = { duration = { actions = { { activity = "pick" } } } } },
    { activity = "hunt" },
  } }
end
persisted.master_train_state = nil
local named = dr.master_train.run({ fresh = true })
assert(named.ok == true)
assert(table.concat(events, ",") ==
       "pouch-appraisal:,hunt:first-aid,pick:,sell-loot:,hunt:")
assert(table.concat(hunt_layer, ",") == "on:first-aid,off")

hunt_layer = {}
dr.activities.run = function(name)
  if name == "hunt" then error("hunt blew up", 0) end
  return { ok = true }
end
dr.master_train.configuration = function()
  return { loop = false, resume = true,
           plan = { { activity = "hunt", args = "boxes" } } }
end
persisted.master_train_state = nil
local failed_ok, failed_error = pcall(function()
  dr.master_train.run({ fresh = true })
end)
assert(not failed_ok
       and string.find(tostring(failed_error), "hunt blew up", 1, true))
assert(table.concat(hunt_layer, ",") == "on:boxes,off")

dr.master_train.configuration = function()
  return { loop = false, resume = true,
           plan = { { activity = "hunt", args = "nope" } } }
end
local unknown_ok, unknown_error = pcall(function()
  dr.master_train.run({ fresh = true })
end)
assert(not unknown_ok)
assert(string.find(tostring(unknown_error), "unknown hunt 'nope'", 1, true))
assert(string.find(tostring(unknown_error), "first-aid, boxes", 1, true))
dr.settings.hunts = real_hunts
dr.settings.activate_hunt = real_activate
dr.settings.deactivate_hunt = real_deactivate

dr.activities.run = function(name, context)
  events[#events + 1] = name .. ":" .. tostring(context.arguments or "")
  return { ok = true }
end
dr.master_train.configuration = original_configuration

-- A genuine unknown Sorcery spell is not successful completion and must leave
-- the durable cursor on the failed row instead of advancing silently.
persisted.master_train_state = nil
dr.master_train.configuration = function()
  return { loop=false, resume=true, plan={
    {activity="sorcery-train"}, {activity="repair-pickup"},
  }}
end
dr.activities.run = function(name)
  if name == "sorcery-train" then
    return {ok=true, status="unknown_spell"}
  end
  error("advanced past unknown spell", 0)
end
local accepted_unknown, unknown_error = pcall(function()
  dr.master_train.run({fresh=true})
end)
assert(not accepted_unknown)
assert(string.find(tostring(unknown_error),
                   "unknown_spell", 1, true))
assert(persisted.master_train_state.index == 1)

-- User law 2026-09-16: a step passes ONLY with "complete" or a
-- trained/nothing-to-do status. The magic trainer's "stopped" (Draegoth's
-- Warding refused on a missing setting) and an activity's "help" (bad
-- arguments) halt the plan on that row; "already_trained" advances.
for _, quiet in ipairs({ "stopped", "help", "missing_fiddle", "no_route", "hands_full" }) do
  persisted.master_train_state = nil
  dr.master_train.configuration = function()
    return { loop=false, resume=true, plan={
      {activity="ward-train"}, {activity="repair-pickup"},
    }}
  end
  dr.activities.run = function(name)
    if name == "ward-train" then return {ok=true, status=quiet} end
    error("advanced past a " .. quiet .. " step", 0)
  end
  local accepted, why = pcall(function() dr.master_train.run({fresh=true}) end)
  assert(not accepted, quiet .. " must halt the plan")
  assert(string.find(tostring(why), "ward-train could not run (" .. quiet .. ")", 1, true),
         tostring(why))
  assert(persisted.master_train_state.index == 1, quiet .. " left the cursor on its row")
end

-- By-design results still advance: trained/locked, the tarantula's
-- same-skillset skip (a warning, never a halt - user 2026-09-16), and
-- performance reaching its goal.
for _, fine in ipairs({ "already_trained", "sacrifice_skipped", "goal", "goal_cleanup", "mindstate" }) do
  persisted.master_train_state = nil
  local advanced = {}
  dr.activities.run = function(name)
    advanced[#advanced + 1] = name
    if name == "ward-train" then return {ok=true, status=fine} end
    return {ok=true}
  end
  dr.master_train.run({fresh=true})
  assert(advanced[1] == "ward-train" and advanced[2] == "repair-pickup",
         fine .. " advances: " .. table.concat(advanced, ","))
end

dr.activities.run = function(name, context)
  events[#events + 1] = name .. ":" .. tostring(context.arguments or "")
  return { ok = true }
end
dr.master_train.configuration = original_configuration

-- Merely having buff data or an OM-shaped set name must not activate OM.
-- The create set must explicitly contain Osrel Meraud.
local original_buff_configuration = dr.configuration.buff_configuration
local original_active = dr.spells.active
local original_infuse_om = dr.spells.infuse_om
local original_state = dr.state
local original_command = dr.activity_support.command
local original_setting = dr.activity_support.setting
local original_walk = dr.activity_support.walk
local original_wait_ms = dr.wait_ms

-- Lich buff.lic never travels. In particular, an optional missing crafting
-- set must be rejected before any configured buff-room movement can strand a
-- smith away from the anvil.
local buff_walks = 0
dr.configuration.buff_configuration = function()
  return { guild = "Barbarian", sets = { default = {} } }
end
dr.activity_support.setting = function(name, fallback)
  if name == "activities.buffing_room" then return "safe room" end
  if name == "safe_room" then return 2032019 end
  return fallback
end
dr.activity_support.walk = function()
  buff_walks = buff_walks + 1
end
local missing_craft_set = buffs({ argv = { "forge" } })
assert(missing_craft_set.ok == false
       and missing_craft_set.status == "set-not-found")
local empty_default_set = buffs({ argv = { "default" } })
assert(empty_default_set.ok == true
       and empty_default_set.status == "complete")
assert(buff_walks == 0)

-- A backfire is a game roll, not a script failure: Lich buff.lic exits
-- normally and the next pass recasts. The pass must report ok so
-- master-train keeps going (Croflux, Swirling Winds, 2026-09-11).
local original_cast = dr.spells.cast
local original_needs = dr.spells.needs
local original_wait_for_resources = dr.spells.wait_for_resources
local original_backfire_active = dr.spells.active
dr.configuration.buff_configuration = function()
  return { guild = "Warrior Mage", sets = { default = {
    { name = "Swirling Winds", abbrev = "SW", mana = 13 },
    { name = "Tailwind", abbrev = "TW", mana = 13 },
  } } }
end
dr.spells.active = function() return {} end
dr.spells.needs = function() return true end
dr.spells.wait_for_resources = function() end
dr.spells.cast = function(def)
  if def.name == "Swirling Winds" then
    return false, "BACKFIRE: Your spell barely backfires."
  end
  return true
end
local backfire_pass = buffs({ argv = { "default" } })
assert(backfire_pass.ok == true and backfire_pass.status == "complete",
       "a backfire must not fail the buffs pass")
assert(#backfire_pass.failures == 0
       and #backfire_pass.unfinished == 1
       and backfire_pass.unfinished[1] == "Swirling Winds",
       "backfired spell must be reported as unfinished, not failed")
dr.spells.cast = original_cast
dr.spells.needs = original_needs
dr.spells.wait_for_resources = original_wait_for_resources
dr.spells.active = original_backfire_active

-- Hunting Buddy mirrors Lich by reaching the configured buffing room before
-- starting its pre-hunt Buffs pass.
local prehunt_sequence = {}
local prehunt_travel_walk = dr.travel.walk_to
local prehunt_activity_run = dr.activities.run
local prehunt_settings_get = dr.settings.get
dr.settings.get = function(name)
  if name == "activities.buffing_room" then return "safe room" end
  if name == "safe_room" then return 2032019 end
  return nil, "unknown_setting"
end
dr.travel.walk_to = function(room)
  prehunt_sequence[#prehunt_sequence + 1] = "walk:" .. tostring(room)
  return true
end
dr.activities.run = function(name)
  prehunt_sequence[#prehunt_sequence + 1] = "run:" .. tostring(name)
  return {ok=true}
end
dr.combat_hunt.check_prehunt_buffs()
assert(table.concat(prehunt_sequence, ",") == "walk:2032019,run:buffs",
       "prehunt Buffs room sequence: " .. table.concat(prehunt_sequence, ","))
dr.settings.get = prehunt_settings_get
dr.travel.walk_to = prehunt_travel_walk
dr.activities.run = prehunt_activity_run

dr.configuration.buff_configuration = function()
  return {
    guild = "Cleric", osrel_amount = 10,
    sets = { create_om = { { name = "Centering" } }, buff_om = {} },
  }
end
dr.spells.active = function()
  error("OM state was queried without an explicit Osrel Meraud configuration")
end
events = {}
dr.master_train.take_control = function() return nil end
dr.master_train.run({ fresh = true })
assert(table.concat(events, ",") ==
       "before-one:vault,before-two:max,main-one:main-args,after-one:34,main-two:")

-- An explicit OM configuration activates maintenance regardless of guild.
local infusions = 0
dr.configuration.buff_configuration = function()
  return {
    guild = "Synthetic Non-Cleric", osrel_amount = 10,
    osrel_favor_god = "Kerenhappuch",
    sets = { create_om = { { name = "Osrel Meraud" } }, buff_om = {} },
  }
end
dr.spells.active = function() return { ["Osrel Meraud"] = 1000 } end
dr.spells.infuse_om = function()
  infusions = infusions + 1
  return true
end
dr.state = function() return { room = { number=2032019 } } end
dr.activity_support.setting = function(name, fallback)
  if name == "safe_room" then return 2032019 end
  return fallback
end
dr.activity_support.walk = function() return true end
events = {}
dr.master_train.run({ fresh = true })
assert(infusions == 0)
assert(table.concat(events, ",") ==
       "om:,buffs:buff_om,before-one:vault,before-two:max," ..
       "main-one:main-args,after-one:34,main-two:")

-- A missing OM reservoir delegates the complete creation chain to the native
-- OM activity, exactly as Lich Master Train delegates to om.lic. The dedicated
-- OM probe verifies its exact-deity-orb and Favor replacement behavior.
local om_active = false
local recovery_commands = {}
local recovery_activities = {}
dr.configuration.buff_configuration = function()
  return {
    osrel_amount = 10, osrel_favor_god = "Kerenhappuch",
    sets = {
      create_om = { { name = "Osrel Meraud" } },
      buff_om = {},
    },
  }
end
dr.spells.active = function()
  return om_active and { ["Osrel Meraud"] = 1000 } or {}
end
dr.activity_support.setting = function(name, fallback)
  if name == "safe_room" then return 2032019 end
  return fallback
end
dr.activity_support.walk = function() return true end
dr.activity_support.command = function(command)
  recovery_commands[#recovery_commands + 1] = command
  error("Master Train bypassed the OM activity: " .. command)
end
dr.activities.run = function(name, context)
  recovery_activities[#recovery_activities + 1] =
    name .. ":" .. tostring(context.arguments or "")
  if name == "om" then
    om_active = true
  end
  return { ok = true }
end
dr.wait_ms = function() end
dr.master_train.run({ fresh = true })
assert(#recovery_commands == 0)
assert(recovery_activities[1] == "om:")
assert(recovery_activities[2] == "buffs:buff_om")
for _, ran in ipairs(recovery_activities) do
  assert(ran ~= "buffs:default",
         "the Osrel startup casts only the orb links, never the default set (Brachius 2026-09-25): "
         .. table.concat(recovery_activities, ","))
end
assert(om_active)

dr.master_train.configuration = original_configuration

dr.activity_support.command = original_command
dr.activity_support.setting = original_setting
dr.activity_support.walk = original_walk
dr.wait_ms = original_wait_ms

dr.configuration.buff_configuration = original_buff_configuration
dr.spells.active = original_active
dr.spells.infuse_om = original_infuse_om
dr.state = original_state

-- The shared combat boundary always requires `standard`, independent of any
-- Master Train card option.
local original_equipment = dr.equipment
local original_guard_settings_get = dr.settings.get
dr.settings.get = function(id)
  if id == "gear" then
    return { items = {
      { adjective = "battle-worn", noun = "shield", is_worn = true },
    } }
  end
  if id == "gear_sets" then
    return { standard = { "battle-worn shield" } }
  end
  return original_guard_settings_get(id)
end
original_equipment.reload()
local supplied_snapshot = { "a battle-worn shield" }
local set_ok, set_error, set_changed, returned_snapshot =
  original_equipment.wear_equipment_set("standard", supplied_snapshot)
assert(set_ok, tostring(set_error))
assert(set_changed == false)
assert(returned_snapshot == supplied_snapshot)
dr.settings.get = original_guard_settings_get
original_equipment.reload()

local requested_gear_set = nil
local original_wear = original_equipment.wear_equipment_set
original_equipment.wear_equipment_set = function(name)
  requested_gear_set = name
  return false, "gear set 'standard' has unresolved configured item(s): shield"
end
local safe, safety_error = pcall(
  original_equipment.ensure_standard_combat_gear)
assert(not safe)
assert(string.find(tostring(safety_error),
                   "could not be matched exactly", 1, true))
assert(requested_gear_set == "standard")
original_equipment.wear_equipment_set = original_wear

local original_gear_set = original_equipment.gear_set
local original_desc_to_items = original_equipment.desc_to_items
local original_worn_items = original_equipment.worn_items
local missing_shield = { short_name = function() return "shield" end }
original_equipment.wear_equipment_set = function(name)
  requested_gear_set = name
  return true
end
original_equipment.gear_set = function() return { "battle-worn shield" } end
original_equipment.desc_to_items = function() return { missing_shield } end
original_equipment.worn_items = function() return {} end
local complete, incomplete_error = pcall(
  original_equipment.ensure_standard_combat_gear)
assert(not complete)
assert(string.find(tostring(incomplete_error), "is incomplete", 1, true))
assert(string.find(tostring(incomplete_error), "shield", 1, true))
assert(requested_gear_set == "standard")
original_equipment.wear_equipment_set = original_wear
original_equipment.gear_set = original_gear_set
original_equipment.desc_to_items = original_desc_to_items
original_equipment.worn_items = original_worn_items

-- A complete set is verified from wear_equipment_set's authoritative initial
-- snapshot. Only a real repair requires worn_items() to request a fresh one.
local standard_item = { short_name = function() return "shield" end }
local post_repair_queries = 0
original_equipment.gear_set = function() return { "battle-worn shield" } end
original_equipment.desc_to_items = function() return { standard_item } end
original_equipment.worn_items = function()
  post_repair_queries = post_repair_queries + 1
  return { standard_item }
end
original_equipment.wear_equipment_set = function()
  return true, nil, false, { "battle-worn shield" }
end
assert(pcall(original_equipment.ensure_standard_combat_gear))
assert(post_repair_queries == 0)
original_equipment.wear_equipment_set = function()
  return true, nil, true, { "stale snapshot" }
end
assert(pcall(original_equipment.ensure_standard_combat_gear))
assert(post_repair_queries == 1)
original_equipment.wear_equipment_set = original_wear
original_equipment.gear_set = original_gear_set
original_equipment.desc_to_items = original_desc_to_items
original_equipment.worn_items = original_worn_items

-- A hunting-room route failure is fatal immediately. It must not be ignored
-- and followed by an unbounded wait for a room the character never reached.
local original_travel_walk = dr.travel.walk_to
local original_hunt_state = dr.state
local hunt_walk_calls = 0
dr.travel.walk_to = function(room_id)
  hunt_walk_calls = hunt_walk_calls + 1
  assert(room_id == 55114)
  return false, "no_route"
end
dr.state = function() return { room = { number = 2032019 } } end
local room_search_safe, room_search_error = pcall(function()
  dr.combat_hunt.find_empty_room({ 55114 }, nil, nil, 0, false, 30, false)
end)
assert(not room_search_safe)
assert(hunt_walk_calls == 1)
assert(string.find(tostring(room_search_error),
                   "hunting room 55114 failed: no_route", 1, true))
dr.travel.walk_to = original_travel_walk
dr.state = original_hunt_state

local original_standard_guard = original_equipment.ensure_standard_combat_gear
local boundary_calls = 0
original_equipment.ensure_standard_combat_gear = function()
  boundary_calls = boundary_calls + 1
  error("blocked before combat", 0)
end
-- Gear recovery (Matza live 2026-09-25): a failed hunt boundary runs
-- repair-pickup once, in gear-recovery mode; that run is the hard stop.
local gear_activity_run = dr.activities.run
local recovery_runs = {}
dr.activities.run = function(name, context)
  recovery_runs[#recovery_runs + 1] =
    { name = name, recovery = context and context.gear_recovery }
  error("repair-pickup stopped: gear recovery: still not worn", 0)
end
local hunt_safe, hunt_error = pcall(function() dr.combat_hunt.run({}) end)
local trainer_safe = pcall(function() dr.combat_engine.run({}) end)
assert(not hunt_safe)
assert(string.find(tostring(hunt_error), "gear recovery: still not worn", 1, true))
assert(#recovery_runs == 1)
assert(recovery_runs[1].name == "repair-pickup")
assert(recovery_runs[1].recovery == true)
assert(not trainer_safe)
assert(boundary_calls == 2)

-- A recovery that puts the gear back on lets the hunt go on past the
-- boundary (initialize is its next step). Own guard stub: the counting one
-- above belongs to the boundary_calls assertions below.
local counting_guard = original_equipment.ensure_standard_combat_gear
original_equipment.ensure_standard_combat_gear = function()
  error("gear set 'standard' is incomplete", 0)
end
dr.activities.run = function(name, context)
  recovery_runs[#recovery_runs + 1] =
    { name = name, recovery = context and context.gear_recovery }
  return { ok = true }
end
-- Stop the hunt at its first step after the boundary (the teardown
-- registration, or initialize if it is already registered) so no stop hook
-- is left behind to print after the probe's final line.
local original_hunt_initialize = dr.combat_hunt.initialize
local original_on_stop = dr.on_stop
dr.on_stop = function() error("reached past the gear boundary", 0) end
dr.combat_hunt.initialize = function()
  error("reached past the gear boundary", 0)
end
local continued_safe, continued_error =
  pcall(function() dr.combat_hunt.run({}) end)
assert(not continued_safe)
assert(string.find(tostring(continued_error),
                   "reached past the gear boundary", 1, true))
assert(#recovery_runs == 2)
dr.on_stop = original_on_stop
dr.combat_hunt.initialize = original_hunt_initialize
dr.activities.run = gear_activity_run

-- repair-pickup checks the gear at its end ONLY in gear-recovery mode.
local pickup_chunk = assert(loadfile(
  dr.paths.scripts .. "/activities/repair-pickup.lua", "t"))
dr.gear = dr.gear or {}
dr.travel = dr.travel or {}
local pickup_saved = {
  gear_list = dr.gear.list, gear_rules = dr.gear.rules,
  active_spells = dr.active_spells, hands_empty = dr.items.hands_empty,
  walk_to = dr.travel.walk_to, waitrt = dr.items.waitrt,
  command = dr.command, held = dr.items.held,
}
dr.gear.list = function() return {} end
dr.gear.rules = function() return {} end
dr.active_spells = function() return {} end
dr.items.hands_empty = function() return true end
dr.travel.walk_to = function() return true end
dr.items.waitrt = function() end
dr.command = function()
  return { reason = "match", text = "What were you referring to?" }
end
dr.items.held = function() return nil end  -- no tickets left
local pickup_gear_checks = 0
original_equipment.ensure_standard_combat_gear = function()
  pickup_gear_checks = pickup_gear_checks + 1
  error("gear set 'standard' is incomplete", 0)
end
assert(pcall(pickup_chunk, {}))
assert(pickup_gear_checks == 0)
local recovery_ok, recovery_error = pcall(pickup_chunk, { gear_recovery = true })
assert(not recovery_ok)
assert(string.find(tostring(recovery_error),
                   "combat gear is still not worn", 1, true))
assert(pickup_gear_checks == 1)
original_equipment.ensure_standard_combat_gear = function()
  pickup_gear_checks = pickup_gear_checks + 1
  return true
end
assert(pcall(pickup_chunk, { gear_recovery = true }))
assert(pickup_gear_checks == 2)
dr.gear.list = pickup_saved.gear_list
dr.gear.rules = pickup_saved.gear_rules
dr.active_spells = pickup_saved.active_spells
dr.items.hands_empty = pickup_saved.hands_empty
dr.travel.walk_to = pickup_saved.walk_to
dr.items.waitrt = pickup_saved.waitrt
dr.command = pickup_saved.command
dr.items.held = pickup_saved.held
original_equipment.ensure_standard_combat_gear = counting_guard

-- Hunt supplies this marker only after its own guard succeeds. The embedded
-- combat engine must trust that single boundary rather than issue another.
local original_initialize = dr.combat_engine.initialize
local original_start_combat = dr.combat_engine.start_combat
local original_teardown = dr.combat_engine.teardown
dr.combat_engine.initialize = function() end
dr.combat_engine.start_combat = function() end
dr.combat_engine.teardown = function() end
assert(pcall(function()
  dr.combat_engine.run({ standard_gear_verified = true })
end))
assert(boundary_calls == 2)
dr.combat_engine.initialize = original_initialize
dr.combat_engine.start_combat = original_start_combat
dr.combat_engine.teardown = original_teardown
original_equipment.ensure_standard_combat_gear = original_standard_guard

-- Crafting room success is the anvil verdict. A missing crucible is normal
-- in some valid forge rooms and must not turn successful anvil arrival into a
-- false result. Conversely, a failed room search must remain fatal upstream.
local original_crafting_command = dr.activity_support.command
local original_find_sorted = dr.crafting.find_sorted_empty_room
local original_empty_crucible = dr.crafting.empty_crucible
local original_town_info = dr.crafting.town_info
local original_crafting_bag = dr.crafting.bag
local original_bag_items = dr.crafting.bag_items
local original_items_waitrt = dr.items.waitrt
dr.activity_support.command = function(command)
  assert(command == "tap anvil")
  return { reason="match", pattern_index=2 }
end
dr.crafting.town_info = function()
  return { anvils={2026012}, ["idle-room"]=2026008 }
end
dr.crafting.find_sorted_empty_room = function() return true end
dr.crafting.empty_crucible = function() return false end
assert(dr.crafting.find_anvil() == true)
dr.crafting.find_sorted_empty_room = function() return false end
assert(dr.crafting.find_anvil() == false)

-- A full-hands response is terminal for this acquisition attempt. It must be
-- recognized immediately, without the two 15-second fallback timeouts seen
-- on Dehaka and Jang, and success must never be reported without the tool.
local untie_attempts = 0
dr.items.waitrt = function() end
dr.crafting.bag = function() return "backpack" end
dr.crafting.bag_items = function() return {} end
dr.activity_support.command = function(command)
  untie_attempts = untie_attempts + 1
  assert(command == "untie my tongs from my armorsmith toolbelt")
  return { reason="match", pattern_index=5 }
end
local belt = { name="armorsmith toolbelt", items={"clockwork tongs"} }
assert(dr.crafting.get_crafting_item("tongs", belt, true) == false)
assert(untie_attempts == 1)
local no_free_hand = pcall(function()
  dr.crafting.get_crafting_item("tongs", belt, false)
end)
assert(not no_free_hand and untie_attempts == 2)

dr.activity_support.command = original_crafting_command
dr.crafting.find_sorted_empty_room = original_find_sorted
dr.crafting.empty_crucible = original_empty_crucible
dr.crafting.town_info = original_town_info
dr.crafting.bag = original_crafting_bag
dr.crafting.bag_items = original_bag_items
dr.items.waitrt = original_items_waitrt

-- Repair pickup/dropoff tie a tool back to the belt its Gear row names
-- (Brachius 2026-10-04: the Gear page is the only tool and belt list). The
-- belt's own row gives the two words typed for it; a row without typed
-- words is named as it stands; a tool whose row names no belt is never
-- tied.
local repair_gear_list = dr.gear.list
dr.gear.list = function()
  return {
    items = {
      { adjective="tapered", noun="rasp", category="tool",
        belt="white bourde carpenter's belt" },
      { adjective="leather", noun="bellows", category="tool",
        belt="forger's belt" },
      { adjective="forked", noun="rod", category="tool", belt="" },
    },
    belts = {
      { name="white bourde carpenter's belt", adjective="carp", noun="belt",
        reference="carp belt" },
      { name="forger's belt", adjective="", noun="", reference="forger's belt" },
    },
  }
end
local repair_gear = dr.gear.list()
local rasp_belt = dr.crafting.belt_for_item(repair_gear.items[1])
assert(rasp_belt == "carp belt", tostring(rasp_belt))
assert(dr.crafting.belt_for_item(repair_gear.items[2]) == "forger's belt")
assert(dr.crafting.belt_for_item(repair_gear.items[3]) == nil)
-- The same lookup by the name a script asks for, and the tool lists the
-- crafts read: Gear rows typed Tool that match data/crafting-tools.yaml.
assert(dr.crafting.belt_for_tool("rasp") == "carp belt")
assert(dr.crafting.belt_for_tool("leather bellows") == "forger's belt")
assert(dr.crafting.belt_for_tool("rod") == nil)
local shaping_tools = dr.crafting.tools("shaping")
assert(#shaping_tools == 1 and shaping_tools[1] == "tapered rasp",
  table.concat(shaping_tools, ","))
local forging_tools = dr.crafting.tools("blacksmithing")
assert(#forging_tools == 1 and forging_tools[1] == "leather bellows",
  table.concat(forging_tools, ","))
-- "stirring rod" needs the word stirring on the row; a forked rod is not it.
assert(#dr.crafting.tools("smelting") == 0)
-- The crafting scripts' fetch and put-away use the same rows: a tied tool
-- is untied from and tied back to ITS belt, by the belt's typed words.
local tool_belts = dr.crafting.belt()
assert(#tool_belts.tied == 2 and tool_belts.tied[1].tool == "tapered rasp"
  and tool_belts.tied[1].belt == "carp belt")
local tool_commands = {}
local tool_support_command = dr.activity_support.command
local tool_waitrt = dr.items.waitrt
dr.items.waitrt = function() end
dr.activity_support.command = function(command)
  tool_commands[#tool_commands + 1] = command
  return { reason = "match", pattern_index = 1 }
end
assert(dr.crafting.get_crafting_item("rasp", tool_belts, true) == true)
assert(tool_commands[1] == "untie my rasp from my carp belt",
  tostring(tool_commands[1]))
assert(dr.crafting.stow_crafting_item("leather bellows", tool_belts) == true)
assert(tool_commands[2] == "tie my leather bellows to my forger's belt",
  tostring(tool_commands[2]))
dr.activity_support.command = tool_support_command
dr.items.waitrt = tool_waitrt

local repair_command = dr.items.command
local repair_hands = dr.hands
local tie_command = nil
dr.items.command = function(command)
  tie_command = command
  return "success", "tied"
end
dr.hands = function()
  return { right={empty=true,id=""}, left={empty=true,id=""} }
end
assert(dr.items.restore({
  tied=true, belt_noun=rasp_belt,
}, "91416584") == true)
assert(tie_command == "tie #91416584 to my carp belt")
dr.items.command = repair_command
dr.hands = repair_hands
dr.gear.list = repair_gear_list

for _, activity in ipairs({"repair-pickup.lua", "repair-dropoff.lua"}) do
  local path = dr.paths.scripts .. "/activities/" .. activity
  local chunk, load_error = loadfile(path, "t")
  assert(chunk, load_error)
  local file = assert(io.open(path, "rb"))
  local source = file:read("*a")
  file:close()
  assert(string.find(source, "dr.crafting.belt_for_item", 1, true))
  assert(not string.find(source, "gear_belt_name", 1, true))
  assert(not string.find(source, "master_train_repair_state", 1, true))
  assert(not string.find(source, "tickets_received", 1, true))
  assert(not string.find(source, "tickets_processed", 1, true))
  assert(not string.find(source, "dr.captures(\"(\\\\S+)$\"", 1, true))
end

local master_train_file = assert(io.open(
  dr.paths.scripts .. "/lib/60-master-train.lua", "rb"))
local master_train_source = master_train_file:read("*a")
master_train_file:close()
assert(not string.find(master_train_source,
                       "master_train_repair_state", 1, true))
assert(not string.find(master_train_source, "repair_pending", 1, true))

-- The pouch check runs after EVERY completed hunt, including the ones a
-- hunt result re-runs (Brachius 2026-09-21), and the handoff checkpoint runs
-- right there; a graceful stop still skips it.
do
  local threshold_checks, checkpoints = {}, {}
  local real_threshold = dr.handoff.check_threshold_after_completed_hunt
  local real_checkpoint = dr.handoff.checkpoint
  dr.handoff.check_threshold_after_completed_hunt = function(reason)
    threshold_checks[#threshold_checks + 1] = tostring(reason)
    return false
  end
  dr.handoff.checkpoint = function(label)
    checkpoints[#checkpoints + 1] = tostring(label)
    return false
  end
  local runs, kiosk_runs = 0, 0
  local real_settings_get = dr.settings.get
  dr.settings.get = function(name)
    if name == "activities.trading_train" then return { kiosk_enabled = true } end
    return real_settings_get(name)
  end
  dr.activities.run = function(name, context)
    events[#events + 1] = name
    if name == "hunt" then
      runs = runs + 1
      if runs < 3 then return { ok = true, reason = "duration" } end
      return { ok = true, reason = "default" }
    end
    if name == "kiosk" then kiosk_runs = kiosk_runs + 1 end
    return { ok = true }
  end
  dr.master_train.configuration = function()
    return { loop = false, resume = true, plan = { { activity = "hunt",
      hunt_results = { duration = { hunt_again = true }, default = { hunt_again = false } },
    } } }
  end
  persisted.master_train_state = nil
  events = {}
  dr.master_train.run({ fresh = true })
  assert(runs == 3, "three hunt runs: " .. runs)
  assert(#threshold_checks == 3,
         "one pouch check per completed hunt, including the re-runs: "
         .. table.concat(threshold_checks, ","))
  assert(threshold_checks[1] == "duration" and threshold_checks[3] == "default")
  local between = 0
  for _, label in ipairs(checkpoints) do
    if label == "between hunt runs" then between = between + 1 end
  end
  assert(between == 2, "the handoff checkpoint runs between the re-runs: "
         .. table.concat(checkpoints, ","))
  -- The kiosk check runs between the re-runs too (Brachius 2026-09-23): the
  -- startup summon, two between the three hunts, one between steps.
  assert(kiosk_runs == 4, "kiosk maintenance between hunt re-runs: " .. kiosk_runs
         .. " (" .. table.concat(events, ",") .. ")")
  dr.settings.get = real_settings_get
  dr.handoff.check_threshold_after_completed_hunt = real_threshold
  dr.handoff.checkpoint = real_checkpoint
end

-- A hunt stopped FOR a handoff whose exchange ran inside the hunt
-- activity (hunt.lua's own checkpoint, flagged handoff_performed) is
-- restarted; master-train's later checkpoints find nothing and must not
-- call it "no handoff was performed" (Jang with Tirax, 2026-09-30).
do
  local real_threshold = dr.handoff.check_threshold_after_completed_hunt
  local real_checkpoint = dr.handoff.checkpoint
  dr.handoff.check_threshold_after_completed_hunt = function() return false end
  dr.handoff.checkpoint = function() return false end
  local logs = {}
  local real_log = dr.log
  dr.log = function(text) logs[#logs + 1] = tostring(text) end
  local runs = 0
  dr.activities.run = function(name, context)
    events[#events + 1] = name
    if name == "hunt" then
      runs = runs + 1
      if runs == 1 then
        return { ok = true, reason = "handoff", handoff_performed = true }
      end
      return { ok = true, reason = "default" }
    end
    return { ok = true }
  end
  dr.master_train.configuration = function()
    return { loop = false, resume = true, plan = { { activity = "hunt",
      hunt_results = { default = { hunt_again = false } },
    } } }
  end
  persisted.master_train_state = nil
  events = {}
  dr.master_train.run({ fresh = true })
  assert(runs == 2, "the hunt restarts after the handoff it stopped for: " .. runs)
  local warned = false
  for _, line in ipairs(logs) do
    if string.find(tostring(line), "no handoff was performed", 1, true) then warned = true end
  end
  assert(not warned, "a performed handoff must not be reported as missing")
  -- The same stop with NO exchange anywhere stays a warning, no restart.
  runs, events = 0, {}
  dr.activities.run = function(name, context)
    events[#events + 1] = name
    if name == "hunt" then
      runs = runs + 1
      if runs == 1 then return { ok = true, reason = "handoff" } end
      return { ok = true, reason = "default" }
    end
    return { ok = true }
  end
  persisted.master_train_state = nil
  dr.master_train.run({ fresh = true })
  assert(runs == 1, "a handoff stop with no exchange is not restarted: " .. runs)
  dr.log = real_log
  dr.handoff.check_threshold_after_completed_hunt = real_threshold
  dr.handoff.checkpoint = real_checkpoint
end

-- THE RECONNECT LAUNCH (Brachius 2026-09-20, resumechanges.txt): a crafting
-- record in dr.vars makes master-train run the owning activity's `resume`
-- BEFORE anything else - before the hand gate, the handoff checkpoint,
-- Osrel, the kiosk and the plan. No record = unchanged startup.
dr.activities.exists = function() return true end
dr.activities.canonical_name = function(name) return name end
dr.master_train.take_control = function() return nil end
dr.master_train.configuration = function()
  return { loop = false, resume = true,
           plan = { { activity = "main-one", before = {}, after = {} } } }
end
local hands_gate_seen = nil
dr.items.hands_empty = function()
  -- The gate runs AFTER the resume: the record must be gone by then.
  hands_gate_seen = persisted.craft_in_progress == nil
  return true
end
persisted.master_train_state = nil
persisted.craft_in_progress = { activity = "workorders",
  discipline = "blacksmithing", noun = "scratcher", where = "hand" }
events = {}
dr.activities.run = function(name, context)
  events[#events + 1] = name .. ":" .. tostring(context.arguments or "")
  if name == "workorders" and context.arguments == "resume" then
    persisted.craft_in_progress = nil
  end
  return { ok = true }
end
local launch = dr.master_train.run({ fresh = true })
assert(launch.ok == true and launch.status == "complete")
assert(events[1] == "workorders:resume",
       "the resume runs first: " .. table.concat(events, ","))
assert(events[2] == "main-one:" and #events == 2,
       "then the plan: " .. table.concat(events, ","))
assert(hands_gate_seen == true, "the hand gate runs after the resume")

-- A record still present after the resume is a FATAL: the plan never
-- starts over an unresolved piece.
persisted.master_train_state = nil
persisted.craft_in_progress = { activity = "workorders",
  discipline = "blacksmithing", noun = "scratcher", where = "hand" }
events = {}
dr.activities.run = function(name, context)
  events[#events + 1] = name .. ":" .. tostring(context.arguments or "")
  return { ok = true }
end
local launched, launch_error = pcall(dr.master_train.run, { fresh = true })
assert(not launched, "an unresolved record must stop the start")
assert(string.find(tostring(launch_error), "still present", 1, true),
       "unexpected error: " .. tostring(launch_error))
assert(#events == 1 and events[1] == "workorders:resume",
       "nothing after the failed resume: " .. table.concat(events, ","))

-- No record: the plan starts as before, no resume call.
persisted.master_train_state = nil
persisted.craft_in_progress = nil
events = {}
dr.master_train.run({ fresh = true })
assert(#events == 1 and events[1] == "main-one:",
       "no record = unchanged startup: " .. table.concat(events, ","))

-- .gka during the pre-hunt buffs (Alaint 2026-09-21): hunt.run keeps the
-- command-boundary checkpoint suppressed for its whole run, so the buffs
-- activity's between-cast checkpoints never fired. check_prehunt_buffs
-- now lifts the suppression around the buffs pass only: the marker climbs
-- out, and the suppression is back in place afterwards. Runs last: the
-- checkpoint latch it trips stays set for the rest of this probe.
do
  local support = dr.activity_support
  local saved_get, saved_walk, saved_run = dr.settings.get, dr.travel.walk_to, dr.activities.run
  local saved_graceful = dr.graceful_requested
  local saved_buff_configuration = dr.configuration.buff_configuration
  dr.configuration.buff_configuration = function()
    return { guild = "Barbarian", sets = { default = {} } }
  end
  dr.settings.get = function(name)
    if name == "activities.buffing_room" then return "safe room" end
    if name == "safe_room" then return 2032019 end
    return nil, "unknown_setting"
  end
  dr.travel.walk_to = function() return true end
  dr.graceful_requested = function() return "full" end

  -- Pass A: the buffs stub raises the marker itself (nothing latches).
  -- Afterwards the hunt's suppression must be back in place: a real
  -- checkpoint stays silent even though the request is "full".
  dr.activities.run = function(name)
    assert(name == "buffs", name)
    error("GRACEFUL_STOP_REQUESTED", 0)
  end
  support.suppress_graceful_checkpoint(true) -- as hunt.run does
  local ok, err = pcall(dr.combat_hunt.check_prehunt_buffs)
  assert(not ok and support.graceful_stop_error(err),
         "graceful marker did not climb out of the pre-hunt buffs: " .. tostring(err))
  assert(pcall(support.graceful_checkpoint),
         "suppression was not restored after the pre-hunt buffs")

  -- Pass B: the stub runs the REAL checkpoint. It fires only when the
  -- count inside the pass is zero, which proves exactly the hunt's one
  -- level was lifted (a stale extra level would keep it silent). This
  -- trips the latch, so it is the last checkpoint the probe can watch.
  local checkpoint_fired = false
  local extra_levels = nil
  dr.activities.run = function(name)
    assert(name == "buffs", name)
    local inner_ok, inner_err = pcall(support.graceful_checkpoint)
    checkpoint_fired = not inner_ok and support.graceful_stop_error(inner_err)
    if not checkpoint_fired then
      -- Diagnose: how many stale suppression levels sit above the hunt's
      -- one (nil = the latch is already tripped, nothing fires).
      for lifted = 1, 10 do
        support.suppress_graceful_checkpoint(false)
        local again_ok, again_err = pcall(support.graceful_checkpoint)
        if not again_ok and support.graceful_stop_error(again_err) then
          extra_levels = lifted
          break
        end
      end
    end
    if not inner_ok then error(inner_err, 0) end
    return { ok = true }
  end
  ok, err = pcall(dr.combat_hunt.check_prehunt_buffs)
  assert(checkpoint_fired,
         "the buffs checkpoint stayed suppressed under the hunt: "
           .. (extra_levels and ("stale suppression levels=" .. extra_levels)
               or "latch already tripped"))
  assert(not ok and support.graceful_stop_error(err),
         "buffs checkpoint marker did not climb out: " .. tostring(err))
  support.suppress_graceful_checkpoint(false)
  dr.settings.get, dr.travel.walk_to, dr.activities.run = saved_get, saved_walk, saved_run
  dr.graceful_requested = saved_graceful
  dr.configuration.buff_configuration = saved_buff_configuration
end

-- .master-train automana (Brachius 2026-09-21): every magic trainer in THIS
-- plan, plan order, each once, with the automana flag; other steps are
-- never run; the plan position is untouched; a non-calibration status is
-- a loud stop.
do
  local saved_configuration = dr.master_train.configuration
  local saved_run = dr.activities.run
  local saved_state = persisted.master_train_state
  dr.master_train.configuration = function()
    return { loop = false, resume = true, plan = {
      { activity = "hunt" }, { activity = "ward-train" },
      { activity = "utility-train" }, { activity = "ward-train" },
      { activity = "buffs" },
    } }
  end
  local ran = {}
  dr.activities.run = function(name, context)
    ran[#ran + 1] = name .. (context and context.automana == true and ":automana" or "")
    return { ok = true, status = name == "ward-train" and "capped" or "calibrated",
             spell = name, prep_mana = 30, cambrinth = { 30 },
             backfire_prep = 31, backfire_cambrinth = { 30 } }
  end
  local result = dr.master_train.automana()
  assert(result.ok and result.status == "automana" and #result.results == 2,
         "automana result: " .. tostring(result.status))
  assert(table.concat(ran, ",") == "ward-train:automana,utility-train:automana",
         "automana ran: " .. table.concat(ran, ","))
  assert(persisted.master_train_state == saved_state,
         "automana touched the saved plan position")

  -- Named trainers only (Brachius 2026-10-13): full names or three-letter
  -- starts, commas or spaces, run in plan order whatever order typed.
  ran = {}
  result = dr.master_train.automana({ "utility,", "warding" })
  assert(table.concat(ran, ",") == "ward-train:automana,utility-train:automana",
         "automana named ran: " .. table.concat(ran, ","))
  ran = {}
  result = dr.master_train.automana({ "UTI" })
  assert(table.concat(ran, ",") == "utility-train:automana",
         "automana uti ran: " .. table.concat(ran, ","))
  ran = {}
  local bad_ok, bad_err = pcall(dr.master_train.automana, { "wa" })
  assert(not bad_ok and string.find(tostring(bad_err), "'wa' is not a magic trainer", 1, true)
         and #ran == 0, tostring(bad_err))
  bad_ok, bad_err = pcall(dr.master_train.automana, { "sorc" })
  assert(not bad_ok and string.find(tostring(bad_err),
         "sorcery-train is not in this character's plan", 1, true) and #ran == 0,
         tostring(bad_err))

  -- A trainer that stopped on a configuration problem is a loud stop.
  dr.activities.run = function(name)
    return { ok = true, status = "stopped" }
  end
  local ok, err = pcall(dr.master_train.automana)
  assert(not ok and string.find(tostring(err), "instead of a calibration", 1, true),
         tostring(err))

  -- No trainer in the plan: nothing to do, no error.
  dr.master_train.configuration = function()
    return { loop = false, resume = true, plan = { { activity = "hunt" } } }
  end
  result = dr.master_train.automana()
  assert(result.ok and #result.results == 0)

  dr.master_train.configuration = saved_configuration
  dr.activities.run = saved_run
end

-- .gka during STARTUP (Tirax 2026-09-21: the buffs after Osrel): the
-- startup runs before the step loop and its graceful marker escaped as a
-- plain failure with no wind-down. Now it halts like a step: graceful_stop
-- result, hands secured, safe room, saved state "stopped" with the index
-- untouched. The kiosk startup stands in for any startup activity.
do
  local support = dr.activity_support
  local saved_get, saved_run = dr.settings.get, dr.activities.run
  local saved_configuration = dr.master_train.configuration
  local saved_walk, saved_graceful = dr.travel.walk_to, dr.graceful_requested
  dr.settings.get = function(name)
    if name == "activities.trading_train" then return { kiosk_enabled = true } end
    if name == "safe_room" then return 2032019 end
    return saved_get(name)
  end
  dr.master_train.configuration = function()
    return { loop = false, resume = true, plan = {
      { activity = "hunt" }, { activity = "hunt" }, { activity = "hunt" },
      { activity = "hunt" }, { activity = "hunt" },
    } }
  end
  local ran, walks = {}, {}
  dr.activities.run = function(name)
    ran[#ran + 1] = name
    if name == "kiosk" then error("GRACEFUL_STOP_REQUESTED", 0) end
    return { ok = true }
  end
  dr.travel.walk_to = function(room) walks[#walks + 1] = room; return true end
  dr.graceful_requested = function() return "full" end
  persisted.master_train_state = { index = 4, cycle = 2, status = "stopped" }
  local ok, result = pcall(dr.master_train.run, {})
  assert(ok, "startup graceful stop escaped as an error: " .. tostring(result))
  assert(type(result) == "table" and result.status == "graceful_stop",
         "startup graceful stop result: " .. tostring(type(result) == "table" and result.status or result))
  assert(table.concat(ran, ",") == "kiosk", "the plan ran after a startup stop: " .. table.concat(ran, ","))
  assert(walks[#walks] == 2032019, "no safe-room walk after the startup stop")
  assert(persisted.master_train_state.status == "stopped"
         and persisted.master_train_state.index == 4,
         "saved position changed by the startup stop")
  dr.settings.get, dr.activities.run = saved_get, saved_run
  dr.master_train.configuration = saved_configuration
  dr.travel.walk_to, dr.graceful_requested = saved_walk, saved_graceful
end

dr.log("master-train offline probe passed")
