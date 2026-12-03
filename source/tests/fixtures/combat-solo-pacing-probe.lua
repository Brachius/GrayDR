local settings = {}
dr.settings.get = function(id) return settings[id] end
dr.char_info = function()
  return { observed = true, guild = "Barbarian" }
end
dr.character = function() return "Dehaka" end
dr.active_spells = function() return {} end

local original_status = dr.status
dr.status = function(name)
  if name == "IconSTANDING" then return "y" end
  return original_status(name)
end

local state = dr.combat_state.new()

-- "Already enraged" confirms that this exact Berserk is active. Exercise the
-- full caller contract: AbilityProcess must clear the expired flag, record its
-- cooldown, and skip the same command on the immediately following pass.
local flags = dr.combat_state.flags
flags.add("ap-Tornado-expired", "(?i)the tornado expires")
flags.set("ap-Tornado-expired", true)
dr.combat_state.mana = function() return 100 end
dr.combat_state.spell_active = function() return false end
local abilities = setmetatable({
  buffs = {}, khri = {}, khri_adaptation = nil,
  barb_buffs = { "Tornado" }, barb_buffs_inner_fire_threshold = 0,
  meditation_pause_timer = 0,
}, dr.combat_processes.AbilityProcess)
abilities:check_nonspell_buffs(state)
assert(not flags.active("ap-Tornado-expired"),
       "already-enraged response did not clear the expired flag")
assert(state.cooldown_timers.Tornado ~= nil,
       "already-enraged response did not record the buff cooldown")
abilities:check_nonspell_buffs(state)

local creature = {
  id = "202", noun = "wyvern", target_name = "juvenile wyvern",
  flags = { hostile = true, disengaged = true },
}
state.target_creature = function() return creature end
state.target_reference = function() return "#202" end
state.can_face = function() return true end
state.is_retreating = function() return false end
state.stomp = function() return false end
state.pounce = function() return false end
state.rush = function() return false end

local confirmed = state:engage()
assert(confirmed, "begin-advance response did not confirm the exact target")
assert(state:is_advancing(), "begin-advance response did not latch pacing state")
assert(not state:can_engage(), "ENGAGE remained available while already advancing")

-- Creature hostile/disengaged flags describe the creature, not the player's
-- current range.  Live buddy combat showed them set while the player was still
-- advancing, so they must not release the player advancement latch.
creature.flags.disengaged = false
assert(state:is_advancing(),
       "creature flags falsely released player advancement latch")
creature.flags.disengaged = true

-- This execute occurs before the harness delivers the later melee-arrival
-- message.  It must produce no attack and no second ENGAGE command.
local attack = setmetatable({}, dr.combat_processes.AttackProcess)
attack:execute(state)

assert(not state:is_advancing(), "explicit stop-advance receipt did not clear pacing state")
assert(state:can_engage(), "engagement did not reopen after stop-advance receipt")
state:engage()

-- Standalone combat-trainer has no outer hunting-buddy callback. A safety
-- stop must still request the trainer stop instead of crashing on nil.
local stopped_for_safety = false
dr.combat_processes.safety.stop_hunting = nil
dr.combat_processes.safety.stop_combat = function()
  stopped_for_safety = true
end
dr.status = function(name)
  if name == "IconBLEEDING" or name == "IconSTANDING" then return "y" end
  return original_status(name)
end
local safety = dr.combat_processes.new_safety()
safety.stop_on_bleeding = true
safety.safety_untendable_threshold = 1
safety.untendable_counter = 1
safety:execute(state)
assert(stopped_for_safety,
       "standalone safety exit did not stop combat-trainer")

dr.log("combat-solo-pacing-probe: ok")
