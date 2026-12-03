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
local settings = {
  skinning = {}, thanatology = {}, loot_delay = 0,
  loot_bodies = true, custom_loot_type = "treasure",
  dump_junk = false, last_rites = false,
}

dr.settings.get = function(id) return settings[id] end
dr.char_info = function()
  return { observed = true, guild = "Ranger" }
end
dr.character = function() return "Brachius" end

local creatures = {
  {
    id = "101", display_name = "a void-black umbral moth", noun = "moth",
    target_name = "void-black umbral moth", room_uid = "42",
    observation_generation = 7, identity_known = true, flags = {},
  },
}
dr.creatures = function() return creatures end
dr.state = function()
  return {
    room = {
      number = "42",
      npc_roster = { { display_name = "a void-black umbral moth", dead = false } },
      object_roster = {},
    },
  }
end

-- Solo hunt: every claim acquires uncontended.
local next_token = 1
dr.workflow.acquire = function()
  local token = next_token
  next_token = next_token + 1
  return { reason = "acquired", fencing_token = token }
end
dr.workflow.renew = function() return { renewed = true } end
dr.workflow.release = function() return { released = true } end

local state = dr.combat_state.new()
state:update_room_npcs()
assert(not state.creature_contention)
assert(state:target_reference() == "#101")

state.target_face_confirmed = true
state.loaded = true
local attack = setmetatable({
  firing_check = 0, firing_delay = 0, firing_timer = os.time(),
}, dr.combat_processes.AttackProcess)

-- The moth already holds melee (Brachius, live 2026-08-26): exact AIM draws
-- the retreat-first refusal. Solo has no buddy contention, so
-- ensure_target_face deliberately skips FACE and exact-facing recovery can
-- never clear the refusal. The contract answer is the FACE/ENGAGE
-- retreat-required policy: switch to the implicit current-opponent fallback
-- and aim bare -- never "aim moth", and never the fatal safety stop.
assert(attack:aim(state))
assert(state.implicit_target_fallback,
       "blocked solo AIM did not enter the implicit fallback")
assert(state.loaded)
assert(attack.aim_pending == false)

-- Bare AIM at the current opponent refused again (still locked to melee):
-- abandon this aim quietly like Lich's unmatched-arm else branch. The
-- weapon's physical load is untouched, nothing fatal is raised, and
-- keep_away's ct-engaged retreat restores range before the loop re-aims.
assert(not attack:aim(state))
assert(state.loaded == false,
       "abandoned AIM must clear the aim-ready belief for the re-aim loop")
assert(attack.firing_check == 0)
assert(attack.aim_pending == false)

-- Advance-latch status clear (same live incident, second failure shape):
-- Brachius engaged a moth that then blinked to melee without ever printing
-- the player's own "You close to melee range" receipt (the CREATURE did
-- the closing), so the latch's text receipts never fired and attacks
-- stayed gated until the moth died. The selected creature dropping its
-- crtrStatus "disengaged" flag is the contracted ID-backed engagement
-- receipt and must clear the latch.
state.implicit_target_fallback = false
state.current_creature = nil
creatures[1].flags = { hostile = true, disengaged = true }
state:update_room_npcs()
assert(state:target_reference() == "#101")
state:mark_advancing()
assert(state:is_advancing())
creatures[1].flags = { hostile = true }
state:update_room_npcs()
assert(not state:is_advancing(),
       "disengaged-to-engaged status transition did not clear the latch")
-- Baseline guard: a target that was never disengaged when the advance
-- began must NOT instant-clear (that would churn ENGAGE on a buddy's
-- opponent); the latch holds for the text receipts or a target change.
state:mark_advancing()
assert(state:is_advancing(),
       "latch must hold without a disengaged mark-time baseline")
state:clear_advancing()

dr.log("combat-solo-aim-blocked-probe: ok")
