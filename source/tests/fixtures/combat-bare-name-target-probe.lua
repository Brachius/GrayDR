-- Bare-name target mode (Ratti 2026-09-22, rock trolls): after "You are too
-- closely engaged" the hunt targets the game's own opponent by bare noun.
-- Three things must hold from that day's log:
--   1. an engage answered "is already quite dead" LEAVES bare-name mode
--      (it kept re-seating "troll" and engaging the corpse for 19 s);
--   2. a bare-name target has no ID and must never latch the advance wait
--      (tostring(nil) == "nil" matched itself: two silent minutes);
--   3. "You have lost sight of your target, so you stop advancing." ends an
--      advance.
local combat_state = dr.combat_state

local settings = {}
dr.settings.get = function(id) return settings[id] end
dr.char_info = function() return { observed = true, guild = "Thief" } end
dr.character = function() return "Ratti" end
dr.active_spells = function() return {} end
local original_status = dr.status
dr.status = function(name)
  if name == "IconSTANDING" then return "y" end
  return original_status(name)
end

local state = combat_state.new()

-- 2. No ID: latch by NAME, ended by the game's lines (Croflux 2026-09-22:
--    "no latch" jabbed/engaged every tick until melee).
local flags = dr.combat_state.flags
state.implicit_target_fallback = true
state.current_creature = {
  target_name = "troll", noun = "troll", identity_known = false,
}
state:mark_advancing()
assert(state.advancing_target_id == "name:troll",
       "bare-name target must latch by name, got " .. tostring(state.advancing_target_id))
assert(state:is_advancing(), "the name latch must hold while advancing")
flags.set("ct-advance-stopped", true)
assert(not state:is_advancing(), "the stop line must end the name latch")
flags.reset("ct-advance-stopped")
state:mark_advancing()
assert(state:is_advancing(), "re-latched by name")
flags.set("ct-advance-melee", true)
assert(not state:is_advancing(), "reaching melee must end the name latch")
flags.reset("ct-advance-melee")
-- A different target ends it too.
state:mark_advancing()
state.current_creature = { target_name = "jackal", noun = "jackal", identity_known = false }
assert(not state:is_advancing(), "a new target must end the old name latch")
state.current_creature = { target_name = "troll", noun = "troll", identity_known = false }

-- 1. A dead engage answer leaves bare-name mode.
local sent = {}
dr.command = function(text, _arms, _options)
  sent[#sent + 1] = text
  return { reason = "match", match = "is already quite dead", pattern_index = 4 }
end
state.can_engage = function() return true end
state.stomp = function() return false end
state.pounce = function() return false end
state.rush = function() return false end
local refreshed = 0
state.update_room_npcs = function() refreshed = refreshed + 1 end

state:engage()
assert(sent[1] == "engage troll", "expected 'engage troll', sent " .. tostring(sent[1]))
assert(state.implicit_target_fallback == false, "bare-name mode survived a dead answer")
assert(state.current_creature == nil, "the dead bare-name target was kept")
assert(refreshed == 1, "the roster was not re-read after leaving bare-name mode")

-- A live answer must not leave the mode.
state.implicit_target_fallback = true
state.current_creature = { target_name = "troll", noun = "troll", identity_known = false }
dr.command = function(text)
  sent[#sent + 1] = text
  return { reason = "match", match = "You begin to stealthily advance", pattern_index = 1 }
end
state:engage()
assert(state.implicit_target_fallback == true, "a live answer left bare-name mode")
assert(state:is_advancing(), "a bare-name advance must latch by name")
state:clear_advancing()

-- 3. The lost-sight line ends an advance.
local line = "You have lost sight of your target, so you stop advancing."
local hit = false
for _, pattern in ipairs(combat_state.ADVANCE_STOPPED_PATTERNS) do
  if dr.match(pattern, line) then hit = true end
end
assert(hit, "the lost-sight line does not end an advance")

print("combat-bare-name-target-probe: ok")
