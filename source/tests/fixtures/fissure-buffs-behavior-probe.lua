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
-- Ethereal Fissure module + the Buff users table (Brachius 2026-09-30).
assert(loadfile(dr.paths.scripts .. "/activities/buffs.lua", "t"))
assert(dr.activities.exists("buffs"))
assert(type(dr.fissure) == "table" and type(dr.buffs) == "table")

local fissure = dr.fissure
local support = dr.activity_support

-- Number words as CONC prints them.
assert(fissure.number("thirty-four") == 34)
assert(fissure.number("twenty-five") == 25)
assert(fissure.number("eight") == 8)
assert(fissure.number("ten") == 10)
assert(fissure.number("forty") == 40)
assert(fissure.number("12") == 12)
assert(fissure.number("umpteen") == nil)

-- CONC stub: the block read hands back the lines Brachius captured.
local conc_lines = {}
local reads = {}
dr.commands.read = function(text, known_start)
  reads[#reads + 1] = text
  assert(text == "conc" and known_start == "You reach out with your senses")
  return { reason = "prompt", lines = conc_lines }
end
local function conc(size, duration)
  conc_lines = {
    "You reach out with your senses and see fulgent (16/21) streams of roiling Elemental mana coursing through the area.",
    "Letting your senses extend further, you feel there is glowing (11/21) mana to the west, and pulsating (10/21) mana to the east.",
    "You sense the Athleticism spell upon you, which will last for about sixteen roisaen.",
  }
  if size then
    conc_lines[#conc_lines + 1] = "You sense an Ethereal Fissure spell matrix infusing the available mana streams with a "
      .. size .. " amount of extra elemental energy."
    conc_lines[#conc_lines + 1] = "The Ethereal Fissure should last for approximately " .. duration .. " roisaen."
  end
  conc_lines[#conc_lines + 1] = "Roundtime: 3 sec."
end

conc(nil)
local state = fissure.read()
assert(state.present == false, "no fissure lines = absent")
conc("staggering", "thirty-four")
state = fissure.read()
assert(state.present and state.size == "staggering" and state.roisaen == 34)
conc("very large", "twenty-five")
state = fissure.read()
assert(state.size == "very large" and state.roisaen == 25)
conc("colossal", "ten")
local ok, err = pcall(fissure.read)
assert(not ok and string.find(tostring(err), "size this script does not know", 1, true),
       tostring(err))
conc("large", "umpteen")
ok, err = pcall(fissure.read)
assert(not ok and string.find(tostring(err), "cannot read", 1, true), tostring(err))

-- The decision, with casts and the close recorded.
local casts, closes = {}, 0
dr.spells.cast = function(def, config)
  casts[#casts + 1] = { name = def.name, mana = def.mana, cast = def.cast }
  return true
end
dr.spells.wait_for_resources = function() end
dr.command = function(text, patterns)
  if text == "close fissure" then
    closes = closes + 1
    return { reason = "match", pattern_index = 1,
             match = "The fiery fissure collapses in on itself, winking out of existence." }
  end
  error("unexpected send: " .. text)
end
local ETF = { name = "Ethereal Fissure", mana = 44, cast = "cast fire" }
local function run(size, duration, def)
  casts, closes = {}, 0
  conc(size, duration)
  return fissure.ensure(def or ETF, {})
end

-- No fissure: two casts, no close.
assert(run(nil) == true and #casts == 2 and closes == 0)
assert(casts[1].mana == 44 and casts[1].cast == "cast fire")
-- Large and 20 roisaen: kept.
assert(run("large", "twenty") == true and #casts == 0 and closes == 0)
-- Staggering and 15: kept (both floors are "at least").
assert(run("staggering", "fifteen") == true and #casts == 0 and closes == 0)
-- Good and 20: too small -> close, two casts.
assert(run("good", "twenty") == true and closes == 1 and #casts == 2)
-- Large but 10 roisaen: too short -> close, two casts.
assert(run("large", "ten") == true and closes == 1 and #casts == 2)
-- Per-entry knobs: 1 cast, keep at "good", 5 roisaen.
local custom = { name = "Ethereal Fissure", mana = 30, cast = "cast fire",
                 casts = 1, fissure_min_size = "good", fissure_min_roisaen = 5 }
assert(run("good", "six", custom) == true and closes == 0 and #casts == 0)
assert(run("decent", "six", custom) == true and closes == 1 and #casts == 1)
-- A refused cast ("too unstable") is FATAL.
dr.spells.cast = function() return false, "The fissure's spell matrix looks too unstable to attempt stacking another Ethereal Fissure spell on top of it." end
conc(nil)
ok, err = pcall(fissure.ensure, ETF, {})
assert(not ok and string.find(tostring(err), "FATAL: Ethereal Fissure cast 1 of 2 failed", 1, true),
       tostring(err))
-- A close that finds nothing is FATAL (CONC just said there was one).
dr.command = function(text)
  return { reason = "match", pattern_index = 2, match = "What were you referring to?" }
end
conc("small", "eight")
ok, err = pcall(fissure.ensure, ETF, {})
assert(not ok and string.find(tostring(err), "did not close", 1, true), tostring(err))

-- ---- "Cast before" on the sets ------------------------------------------
-- The adapter unwraps the Studio shape { cast_before, buffs } into
-- sets[name] = buffs and cast_before[name] = scripts.
local raw_sets = nil
local real_projected = dr.settings.get
dr.settings.get = function(id)
  if id == "magic.buff_configuration" then
    if raw_sets == nil then return nil, "unknown_setting" end
    return { sets = raw_sets }
  end
  return real_projected(id)
end
dr.char_info = function() return { guild = "Warrior Mage" } end
-- Nothing configured: hunt is still "default"; nobody else casts.
raw_sets = nil
assert(dr.buffs.set_for("hunt") == "default")
assert(dr.buffs.set_for("astrology") == nil)
assert(dr.buffs.set_for("utility_train") == nil)
assert(dr.buffs.TRAINER_KEYS.Warding == "ward_train")
ok, err = pcall(dr.buffs.set_for, "om")
assert(not ok and string.find(tostring(err), "not a script", 1, true))
-- Old bare-list sets (pre-migration YAML) still read: a set named
-- Astrology is astrology's by name; smith casts nothing.
raw_sets = { default = { { name = "Athleticism" } }, Astrology = { { name = "Clear Vision" } } }
local config = select(1, dr.configuration.buff_configuration())
assert(config.sets.default[1].name == "Athleticism" and type(config.cast_before) == "table")
assert(dr.buffs.set_for("astrology") == "Astrology")
assert(dr.buffs.set_for("smith") == nil)
-- Studio shape: cast_before decides.
raw_sets = {
  default = { buffs = { { name = "Athleticism" } } },
  magic_training = { cast_before = { "utility_train", "ward_train" },
                     buffs = { { name = "Ethereal Fissure", mana = 44, cast = "cast fire" } } },
  forging_buffs = { cast_before = { "smith" }, buffs = { { name = "Athleticism" } } },
}
config = select(1, dr.configuration.buff_configuration())
assert(config.sets.magic_training[1].name == "Ethereal Fissure", "buffs unwrapped")
assert(config.cast_before.magic_training[2] == "ward_train")
assert(dr.buffs.set_for("utility_train") == "magic_training")
assert(dr.buffs.set_for("ward_train") == "magic_training")
assert(dr.buffs.set_for("aug_train") == nil)
assert(dr.buffs.set_for("smith") == "forging_buffs")
assert(dr.buffs.set_for("hunt") == "default")
-- The same script on two sets is a loud stop.
raw_sets.forging_buffs.cast_before = { "smith", "utility_train" }
ok, err = pcall(dr.buffs.set_for, "utility_train")
assert(not ok and string.find(tostring(err), "two buff sets", 1, true), tostring(err))
raw_sets.forging_buffs.cast_before = { "smith" }
-- run_for: nothing listed never touches the activity; listed runs buffs.
local ran = {}
local real_run = dr.activities.run
dr.activities.run = function(name, context)
  ran[#ran + 1] = name .. ":" .. table.concat(context.argv or {}, " ")
  return { ok = true, status = "complete" }
end
local outcome = dr.buffs.run_for("aug_train")
assert(outcome.ok == true and outcome.status == "off" and #ran == 0)
outcome = dr.buffs.run_for("smith", { "force" })
assert(outcome.ok == true and ran[1] == "buffs:forging_buffs force", tostring(ran[1]))
dr.activities.run = real_run

-- ---- The buffs activity routes Ethereal Fissure through the module ----
dr.character = function() return "Croflux" end
dr.configuration.buff_configuration = function()
  return { sets = { magic_training = {
    { name = "Ethereal Fissure", mana = 44, cast = "cast fire" },
  } }, cast_before = {}, guild = "Warrior Mage" }
end
dr.spells.kind = function(name) return "spell" end
dr.spells.active = function() return {} end
dr.state = function() return { world = { daylight = true } } end
dr.handoff.checkpoint = function() end
support.graceful_checkpoint = function() end
local ensured = {}
fissure.ensure = function(def, config)
  ensured[#ensured + 1] = def.name .. "/" .. tostring(def.cast)
  return true
end
dr.spells.cast = function() error("the plain cast path must not run for the fissure") end
local result = real_run("buffs", { argv = { "magic_training" } })
assert(result.ok == true and result.status == "complete", tostring(result.error))
assert(#ensured == 1 and ensured[1] == "Ethereal Fissure/cast fire", tostring(ensured[1]))
-- strict mode does not wait on a spell that never shows in Active Spells
result = real_run("buffs", { argv = { "magic_training", "strict" } })
assert(result.ok == true and #ensured == 2)

dr.log("fissure-buffs-behavior-probe: ok")
