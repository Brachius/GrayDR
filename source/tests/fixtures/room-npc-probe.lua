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
-- support.room_has_npc is Lich's DRRoom.npcs.include?: exact NPC noun.
-- Live 2026-09-11 (Matza): a word search for "Master" matched "Outfitting
-- Society Master Jakke" and workorders asked the wrong master 60 times.
local support = dr.activity_support
local roster = {}
dr.state = function() return { room = { npc_roster = roster, objects = "" } } end

roster = { { display_name = "Outfitting Society Master Jakke", noun = "Jakke", dead = false } }
assert(support.room_has_npc("Jakke"), "Jakke must be found by noun")
assert(not support.room_has_npc("Master"),
       "'Master' must NOT match 'Outfitting Society Master Jakke'")
assert(not support.room_has_npc("Society"), "a middle word must not match")

roster = { { display_name = "an Engineering Master", noun = "Master", dead = false } }
assert(support.room_has_npc("Master"), "the unnamed Engineering Master is 'Master'")
assert(support.room_has_npc("master"), "the match is case-insensitive")

-- A record without a noun falls back to the last word of the display name.
roster = { { display_name = "Forging Society Master Serric", dead = false } }
assert(support.room_has_npc("Serric"))

-- Dead NPCs are not in the room list, exactly like Lich.
roster = { { display_name = "a rock troll", noun = "troll", dead = true } }
assert(not support.room_has_npc("troll"))
assert(#support.room_npc_nouns() == 0)

-- The old word search on the room text is still there for player rosters.
assert(support.roster_has("Also here: Animal Alaint and Con Artist Jang.", "Jang"))

dr.log("room-npc-probe: ok")
