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
  skinning = {},
  thanatology = {},
  loot_delay = 0,
  loot_bodies = true,
  custom_loot_type = "treasure",
  dump_junk = false,
  last_rites = false,
}

dr.settings.get = function(id)
  return settings[id]
end
dr.char_info = function()
  return { observed = true, guild = "Warrior Mage" }
end

local creatures = {
  {
    id = "101", display_name = "a void-black umbral moth", noun = "moth",
    room_uid = "42", observation_generation = 7, identity_known = true,
    flags = {},
  },
  {
    id = "202", display_name = "a void-black umbral moth", noun = "moth",
    room_uid = "42", observation_generation = 7, identity_known = true,
    flags = {},
  },
}
dr.creatures = function() return creatures end
dr.state = function()
  return { room = { number = "42", npc_roster = {}, object_roster = {} } }
end

-- Shared-lease stub: the processed-corpse flag is the ONLY cross-character
-- corpse coordination left (user decision 2026-08-27; the claims/
-- participation/loot-rights system was deleted — the engine cannot know
-- who killed a creature, the game referees skinning via refusals).
local claimed_resources = {}
local next_token = 1
local current_character = "Jang"
dr.character = function() return current_character end
dr.workflow.acquire = function(resource)
  if claimed_resources[resource] then
    return {
      reason = "busy",
      blocking_owner = { character_id = claimed_resources[resource].owner },
    }
  end
  local token = next_token
  next_token = next_token + 1
  claimed_resources[resource] = { token = token, owner = current_character }
  return { reason = "acquired", fencing_token = token }
end
dr.workflow.renew = function() return { renewed = true } end
dr.workflow.release = function(token)
  for resource, claim in pairs(claimed_resources) do
    if claim.token == token then claimed_resources[resource] = nil end
  end
  return { released = true }
end

-- Target selection needs no coordination: the game's own engagement
-- mechanics distribute creatures, exactly as under native Lich. Both
-- hunters may select the same first creature.
local hunter_one = dr.combat_state.new()
current_character = "Dehaka"
local hunter_two = dr.combat_state.new()
current_character = "Jang"
hunter_one:update_room_npcs()
current_character = "Dehaka"
hunter_two:update_room_npcs()
assert(hunter_one:target_reference() == "#101")
assert(hunter_two:target_reference() == "#101")
-- No leases are taken for live targets.
assert(next(claimed_resources) == nil)

creatures[1].flags.dead = true
creatures[2].flags.dead = true
current_character = "Jang"
hunter_one:update_room_npcs()
current_character = "Dehaka"
hunter_two:update_room_npcs()

-- Free-for-all: BOTH hunters queue BOTH corpses; the game will referee
-- actual ownership with instant refusals.
local loot_one = dr.combat_processes.new_loot()
local first_one = loot_one:next_corpse(hunter_one)
assert(first_one and first_one.corpse.id == "101")
assert(loot_one.corpse_states["202"] ~= nil
  and loot_one.corpse_states["202"].state == "queued")
local loot_two = dr.combat_processes.new_loot()
local first_two = loot_two:next_corpse(hunter_two)
assert(first_two and first_two.corpse.id == "101")

-- The probe must not leave the flag lease held after a miss.
assert(hunter_one:corpse_processed_elsewhere("101") == false)
assert(next(claimed_resources) == nil)

-- Hunter one SUCCEEDS on #101 and sets the shared flag; a fresh loot
-- process for hunter two now sees the corpse as processed at sight.
current_character = "Jang"
hunter_one:mark_corpse_processed("101")
assert(next(claimed_resources) ~= nil)
current_character = "Dehaka"
assert(hunter_two:corpse_processed_elsewhere("101") == true)
local loot_two_late = dr.combat_processes.new_loot()
loot_two_late:refresh_corpses(hunter_two)
assert(loot_two_late.corpse_states["101"].state == "processed")
assert(loot_two_late.corpse_states["202"].state == "queued")

-- Terminal classification is unchanged: success AND every
-- game-authoritative refusal ("not yours", decayed) close a corpse
-- locally with a single attempt.
local loot = dr.combat_processes.new_loot()
assert(loot:corpse_loot_command("#101") == "loot treasure #101")
assert(loot:corpse_result_terminal("You search"))
assert(loot:corpse_result_terminal(
  "I could not find what you were referring to"))
assert(loot:corpse_result_terminal("The moth is not yours"))
assert(loot:corpse_result_terminal("The moth rapidly decays away"))
assert(not loot:corpse_result_terminal(""))

-- Looting goes off the game's "was carrying" line and the configured
-- autolooter, never off a ground scan (user decision 2026-09-08).
local parsed = dr.combat_processes.parse_loot_line(
  "The slayer was carrying 9 copper coins (Lirums), 2 bronze coins "
  .. "(Kronars), 7 silver coins (Lirums), and a tiny blue moonstone!")
assert(#parsed == 4, "parsed " .. #parsed)
assert(parsed[1] == "9 copper coins" and parsed[2] == "2 bronze coins")
assert(parsed[3] == "7 silver coins" and parsed[4] == "a tiny blue moonstone")
local two = dr.combat_processes.parse_loot_line(
  "The slayer was carrying a small steel bar and a tiny moss-green tsavorite!")
assert(#two == 2 and two[1] == "a small steel bar"
       and two[2] == "a tiny moss-green tsavorite")
local one = dr.combat_processes.parse_loot_line(
  "The slayer was carrying a reinforced ironwood crate!")
assert(#one == 1 and one[1] == "a reinforced ironwood crate")
assert(#dr.combat_processes.parse_loot_line("You find nothing of interest.") == 0)
-- A corpse with something lodged in it (Croflux 2026-10-02).
local also = dr.combat_processes.parse_loot_line("You also find 6 bronze coins (Lirums)!")
assert(#also == 1 and also[1] == "6 bronze coins", "also-find parsed " .. #also)
assert(#dr.combat_processes.parse_loot_line(
  "Lodged into it was a jagged stone fragment and a jagged stone fragment.") == 0)

assert(loot:loot_category("coins") == "COINS")
assert(loot:loot_category("moonstone") == "GEMS")
assert(loot:loot_category("crate") == "BOXES")
assert(loot:loot_category("nugget") == "METALS")
assert(loot:loot_category("hairbrush") == "ITEMS")

loot.autoloot = false
loot.autoloot_items = { "GEMS" }
assert(not loot:autolooted("GEMS"))
loot.autoloot = true
assert(loot:autolooted("GEMS") and not loot:autolooted("BOXES"))
loot.autoloot_items = { "ALL" }
assert(loot:autolooted("BOXES") and loot:autolooted("ITEMS"))

-- Disappearance removes bounded room-local history.
creatures = {}
loot_one:refresh_corpses(hunter_one)
assert(next(loot_one.corpse_states) == nil)

-- The skin step's ownership point (Matza/Croflux gargoyles, 2026-09-21):
-- the engine hands back the matched text AS PRINTED ("Roundtime", "Skin
-- what?"), and the branch compared it to lowercase, so a successful skin
-- never set the shared mark; the loot set it two seconds later, after
-- the skin's roundtime, and a buddy checking inside that window still
-- sent his own skin. Now the skin reply itself sets the mark.
do
  local saved_command, saved_wait = dr.command, dr.wait_roundtime
  local saved_wait_ms = dr.wait_ms
  local reply = "Roundtime"
  dr.wait_roundtime = function() end
  dr.wait_ms = function() end -- the post-skin settle would yield the harness
  dr.command = function(command, patterns)
    local text = reply
    if string.sub(command, 1, 4) == "tap " then
      text = "You tap a tight bundle" -- the bundle is fine, no tying
    else
      assert(string.sub(command, 1, 5) == "skin ", "unexpected command: " .. command)
    end
    local index = 1
    for position, pattern in ipairs(patterns or {}) do
      if dr.match(pattern, text) then index = position; break end
    end
    return { reason = "match", pattern_index = index, match = text }
  end
  current_character = "Jang"
  assert(hunter_one:corpse_processed_elsewhere("202") == false)
  local ok, verdict = pcall(loot_one.check_skinning, loot_one, "moth", "#202", hunter_one)
  assert(ok, "check_skinning raised: " .. tostring(verdict))
  current_character = "Dehaka"
  assert(hunter_two:corpse_processed_elsewhere("202") == true,
         "a successful skin ('Roundtime' as printed) did not set the shared mark")

  -- The bare "Skin what?" reply, as printed, is someone else's corpse.
  reply = "Skin what"
  current_character = "Jang"
  ok, verdict = pcall(loot_one.check_skinning, loot_one, "moth", "#303", hunter_one)
  assert(ok and verdict == "foreign",
         "'Skin what?' as printed was not read as foreign: " .. tostring(verdict))
  dr.command, dr.wait_roundtime, dr.wait_ms = saved_command, saved_wait, saved_wait_ms
end

-- Frost trolls die into "a snow drift" that cannot be dissected (Brachius
-- 2026-10-04). The answer was not in the dissect list, so every kill sat
-- out the 15-second wait and the next kill tried again. Now the answer is
-- read at once and that creature is not dissected again this hunt.
do
  local saved_command, saved_wait = dr.command, dr.wait_roundtime
  local saved_xp = dr.combat_state.skill_xp
  dr.wait_roundtime = function() end
  dr.combat_state.skill_xp = function() return 0 end
  local sends = 0
  dr.command = function(command, patterns)
    assert(command == "dissect #404", "unexpected command: " .. command)
    sends = sends + 1
    local text = "The snow drift seems unsuitable to dissection."
    for position, pattern in ipairs(patterns or {}) do
      if dr.match(pattern, text) then
        return { reason = "match", pattern_index = position,
                 match = "seems unsuitable to dissection" }
      end
    end
    return { reason = "timeout" }
  end
  loot_one.dissect = true
  assert(hunter_one:dissectable("troll"))
  assert(loot_one:dissected("troll", "#404", hunter_one) == false)
  assert(sends == 1)
  assert(not hunter_one:dissectable("troll"),
         "the snow drift answer did not stop further troll dissects")
  assert(loot_one.dissect == true and hunter_one:dissectable("moth"),
         "the snow drift answer switched dissecting off for other creatures")
  assert(loot_one:dissected("troll", "#404", hunter_one) == nil and sends == 1,
         "a second troll was sent a dissect")
  dr.command, dr.wait_roundtime = saved_command, saved_wait
  dr.combat_state.skill_xp = saved_xp
end

dr.log("combat-creature-id-behavior-probe: ok")
