-- The hunt's ritual path (dr.combat_arcana.ritual -> dr.spells.ritual):
-- the Magic page's one Ritual focus (magic.ritual_focus, Brachius 2026-10-06)
-- is normalized to the one item string the ceremony steps take, a focus
-- left on the spell entry is ignored, and a failed acquisition stops
-- before INVOKE/STOW and releases the prepared spell and mana.
local arcana = dr.combat_arcana
local spells = dr.spells
local equipment = dr.equipment

local saved = {
  settings_get = dr.settings.get,
  log = dr.log,
  release_invisibility = spells.release_invisibility,
  retreat = equipment.retreat,
  set_stance = arcana.set_stance,
  prepare = spells.prepare,
  find_focus = spells.find_focus,
  invoke = spells.invoke,
  stow_focus = spells.stow_focus,
  cast = spells.cast_prepared_spell,
  release_prepared = spells.release_prepared,
  release_mana = spells.release_mana,
  wait_prep = dr.wait_prep,
}

local warnings = {}
dr.log = function(text)
  if tostring(text):find("***WARNING***", 1, true) then
    warnings[#warnings + 1] = tostring(text)
  end
end
local ritual_focus = { adjective = "life", noun = "dragon" }
dr.settings.get = function(id)
  if id == "ignored_npcs" then return { "cat", "crow", "dog" } end
  if id == "magic.ritual_focus" then return ritual_focus end
  return nil
end
spells.release_invisibility = function() end
equipment.retreat = function(ignored)
  assert(type(ignored) == "table" and ignored[1] == "cat")
  return true
end
arcana.set_stance = function() end
spells.prepare = function() return true, "prepared" end
spells.cast_prepared_spell = function() return true end
dr.wait_prep = function() end

local ceremony = {}
spells.find_focus = function(item, stored)
  ceremony.find = item
  ceremony.find_stored = stored
  return true
end
spells.invoke = function(item)
  ceremony.invoke = item
  return true
end
spells.stow_focus = function(item, stored)
  ceremony.stow = item
  ceremony.stow_stored = stored
  return true
end

assert(arcana.ritual({
  abbrev = "blood", mana = 650, prep_time = 0,
  focus = { adjective = "bone", noun = "wand", worn = false },  -- ignored
}) == true)
assert(ceremony.find == "life dragon" and ceremony.find_stored == false)
assert(ceremony.invoke == "life dragon")
assert(ceremony.stow == "life dragon" and ceremony.stow_stored == false)
assert(#warnings == 0, "valid ignored_npcs table produced a warning")

-- Stored in a container: the ceremony is told so (get / stow).
ritual_focus = { adjective = "life", noun = "dragon", stored = true }
ceremony = {}
assert(arcana.ritual({ abbrev = "blood", mana = 650, prep_time = 0, skip_retreat = true }) == true)
assert(ceremony.find_stored == true and ceremony.stow_stored == true)
ritual_focus = { adjective = "life", noun = "dragon" }

-- No adjective: the noun alone. No noun: cast without a ceremony.
ritual_focus = { noun = "triquetra" }
ceremony = {}
assert(arcana.ritual({ abbrev = "pom", mana = 700, prep_time = 0, skip_retreat = true }) == true)
assert(ceremony.find == "triquetra" and ceremony.stow == "triquetra")
ritual_focus = { noun = "" }
ceremony = {}
assert(arcana.ritual({ abbrev = "blood", mana = 650, prep_time = 0, skip_retreat = true }) == true)
assert(ceremony.find == nil, "no focus set: no ceremony")
ritual_focus = { adjective = "life", noun = "dragon" }

-- A failed acquisition must stop before INVOKE/STOW and release the prepared
-- spell/mana instead of sending table garbage or continuing the ceremony.
local invoked_after_failure = false
local released = {}
spells.find_focus = function() return false end
spells.invoke = function()
  invoked_after_failure = true
  return true
end
spells.stow_focus = function()
  error("stow_focus ran after acquisition failure")
end
spells.release_prepared = function()
  released[#released + 1] = "release spell"
  return "answered", "released"
end
spells.release_mana = function()
  released[#released + 1] = "release mana"
  return "answered", "released"
end
assert(arcana.ritual({
  abbrev = "blood", mana = 650, prep_time = 0, skip_retreat = true,
}) == false)
assert(not invoked_after_failure)
assert(released[1] == "release spell" and released[2] == "release mana")

-- Alaint 2026-10-04: a graceful stop arrived in the invoke roundtime; the
-- stop check in front of "wear my platinum owl" ended the buff step and the
-- wind-down stowed the worn owl in the backpack. The stop may not land
-- while the focus is off: the put-back runs, then the next send stops.
local support = dr.activity_support
local saved_graceful = dr.graceful_requested
local stop_asked = false
dr.graceful_requested = function() return stop_asked and "full" or nil end
local order = {}
spells.find_focus = function()
  support.graceful_checkpoint()  -- the stop check in front of "remove my ..."
  order[#order + 1] = "remove"
  return true
end
spells.invoke = function()
  order[#order + 1] = "invoke"
  stop_asked = true              -- typed during the invoke roundtime
  return true
end
spells.stow_focus = function()
  support.graceful_checkpoint()  -- the stop check in front of "wear my ..."
  order[#order + 1] = "wear"
  return true
end
spells.cast_prepared_spell = function()
  support.graceful_checkpoint()  -- the first send after the ceremony
  order[#order + 1] = "cast"
  return true
end
ritual_focus = { adjective = "platinum", noun = "owl" }
local ran, why = pcall(arcana.ritual, {
  abbrev = "pop", mana = 650, prep_time = 0, skip_retreat = true,
})
assert(table.concat(order, ",") == "remove,invoke,wear",
       "focus ceremony was split by the stop: " .. table.concat(order, ","))
assert(not ran and support.graceful_stop_error(why),
       "the stop did not land after the focus was back on: " .. tostring(why))

dr.graceful_requested = saved_graceful
dr.settings.get = saved.settings_get
dr.log = saved.log
spells.release_invisibility = saved.release_invisibility
equipment.retreat = saved.retreat
arcana.set_stance = saved.set_stance
spells.prepare = saved.prepare
spells.find_focus = saved.find_focus
spells.invoke = saved.invoke
spells.stow_focus = saved.stow_focus
spells.cast_prepared_spell = saved.cast
spells.release_prepared = saved.release_prepared
spells.release_mana = saved.release_mana
dr.wait_prep = saved.wait_prep

dr.log("combat-ritual-focus-probe: ok")
