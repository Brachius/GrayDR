-- The hunt's autocast wind-down when the target dies under a targeted
-- spell (Croflux 2026-09-25): "Your target pattern dissipates because the
-- granite gargoyle is dead, but the main spell remains intact." The game
-- keeps the spell prepared and never fires it; the hunt must release it and
-- end the cast as failed at once, not hold every send 2 s until the 70 s
-- timer. No second cast, no re-target.
local settings = {}
dr.settings.get = function(id)
  if settings[id] == nil then return nil, "unknown_setting" end
  return settings[id]
end
dr.char_info = function() return { observed = true, guild = "Warrior Mage" } end
dr.character = function() return "Croflux" end
dr.active_spells = function() return {} end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.roundtime = function() return 0 end
dr.prep_remaining = function() return 0 end

local commands = {}
dr.command = function(command, patterns)
  commands[#commands + 1] = command
  if command == "release spell" then
    return { reason = "match", pattern_index = 1,
             match = "You let your concentration lapse and feel the spell's energies dissipate." }
  end
  return { reason = "match", pattern_index = 1, match = "" }
end

local prepared = "Fire Shards"
dr.prepared_spell = function() return prepared end

local lost_line = "Your target pattern dissipates because the granite gargoyle is dead, but the main spell remains intact."
local spec = dr.spells.lookup("Fire Shards")
assert(spec.targeted == true, "Fire Shards is a targeted spell in the registry")
local arms = dr.spells.cast_arms_for(spec)
local lost_index = nil
for index, pattern in ipairs(arms.patterns) do
  if dr.match(pattern, lost_line) then lost_index = index; break end
end
assert(lost_index and arms:kind_of(lost_index) == "target_lost",
       "the lost-target line is a target_lost arm of the outcome watch")

local watch_result = nil
dr.watch.get = function(name)
  if name == "spells-autocast" then return watch_result end
  return nil
end
local removed = 0
dr.watch.remove = function() removed = removed + 1; return true end

local function new_cast()
  local game_state = dr.combat_state.new()
  game_state.casting = true
  game_state.cast_timer = os.time()
  local spell = dr.combat_processes.new_spell()
  spell.autocast = true
  spell.autocast_arms = arms
  spell.abbrev = "fs"
  spell.autocast_started = os.time()
  spell.prepared_spell = { name = "Fire Shards", abbrev = "fs" }
  dr.spells.set_autocast_pending(true)
  return spell, game_state
end

-- 1. Slot full, the watch holds the lost-target line: one "release spell",
--    the cast is over, nothing is pending any more.
local spell, game_state = new_cast()
watch_result = { reason = "match", pattern_index = lost_index, text = lost_line }
spell:check_current(game_state)
local releases = 0
for _, command in ipairs(commands) do
  if command == "release spell" then releases = releases + 1 end
  assert(command ~= "cast", "no cast is sent for a dead target: " .. table.concat(commands, " | "))
end
assert(releases == 1, "one release spell: " .. table.concat(commands, " | "))
assert(game_state.casting == false, "the cast is over")
assert(spell.autocast == false and spell.prepared_spell == nil, "the spell process is wound down")
assert(dr.spells.autocast_pending() == false, "no hold on the next combat send")

-- 2. Slot full, the watch holds nothing (or a line that is not a lost
--    target): the spell stays prepared, no release.
commands = {}
spell, game_state = new_cast()
watch_result = nil
spell:check_current(game_state)
assert(#commands == 0, "nothing sent while the game may still fire it: " .. table.concat(commands, " | "))
assert(game_state.casting == true, "still in flight")
dr.spells.set_autocast_pending(false)

-- 3. Slot empties on its own: the usual finish, no release.
commands = {}
spell, game_state = new_cast()
spell.autocast_seen_prepared = true
prepared = "None"
watch_result = { reason = "match", pattern_index = lost_index, text = lost_line }
spell:check_current(game_state)
assert(#commands == 0, "an emptied slot needs no release: " .. table.concat(commands, " | "))
assert(game_state.casting == false, "the cast is over")

-- 4. A cast_only_to_train spell released for a dead target was never cast:
--    it must not count as a no-gain training cast. Four in a row used to
--    pass magic_gain_check (3) and suppress the whole skill for the hunt
--    (Draegoth's Dinazen Olkar, 7 times on 2026-09-25).
prepared = "Fire Shards"
commands = {}
spell, game_state = new_cast()
local training_spell = { name = "Fire Shards", abbrev = "fs",
                         skill = "Targeted Magic", cast_only_to_train = true }
spell.magic_gain_check = 3
spell.magic_no_gain_list = {}
spell.offensive_spells = { training_spell }
for _ = 1, 4 do
  spell.magic_last_spell = training_spell
  spell.magic_last_exp = 5          -- above any mindstate read here: no gain
  spell.autocast = true
  spell.autocast_arms = arms
  spell.abbrev = "fs"
  spell.autocast_started = os.time()
  spell.prepared_spell = { name = "Fire Shards", abbrev = "fs" }
  game_state.casting = true
  dr.spells.set_autocast_pending(true)
  watch_result = { reason = "match", pattern_index = lost_index, text = lost_line }
  spell:check_current(game_state)
  assert(game_state.casting == false, "each dead-target release ends the cast")
end
assert(#spell.offensive_spells == 1,
       "dead-target releases never suppress the skill")
assert((spell.magic_no_gain_list["Targeted Magic"] or 0) == 0,
       "dead-target releases are not counted as no-gain casts")

-- 5. Swirling Winds' hunt_suppress line (Croflux, croc sewer 2026-09-26):
--    "Bubbles form all around you, but nothing else happens." ends the cast
--    and drops the spell from this hunt's buffs at once; other buffs stay.
local sw_spec = dr.spells.lookup("Swirling Winds")
local sw_arms = dr.spells.cast_arms_for(sw_spec)
local bubbles = "Bubbles form all around you, but nothing else happens."
local bubbles_index = nil
for index, pattern in ipairs(sw_arms.patterns) do
  if dr.match(pattern, bubbles) then bubbles_index = index; break end
end
assert(bubbles_index and sw_arms:kind_of(bubbles_index) == "hunt_suppress",
       "the bubbles line is Swirling Winds' hunt_suppress arm")
commands = {}
spell, game_state = new_cast()
spell.autocast_arms = sw_arms
spell.abbrev = "SW"
spell.prepared_spell = { name = "Swirling Winds", abbrev = "SW" }
spell.buff_spells = { ["Swirling Winds"] = { name = "Swirling Winds", abbrev = "SW" },
                      ["Sure Footing"] = { name = "Sure Footing", abbrev = "SUF" } }
spell.autocast_seen_prepared = true
prepared = "None"
watch_result = { reason = "match", pattern_index = bubbles_index, text = bubbles }
spell:check_current(game_state)
assert(game_state.casting == false, "the fizzled cast is over")
assert(spell.buff_spells["Swirling Winds"] == nil,
       "Swirling Winds is not cast again this hunt")
assert(spell.buff_spells["Sure Footing"] ~= nil, "other buffs stay")

dr.log("combat-autocast-target-lost-probe: ok")
