-- data/hunting-zones.yaml (user 2026-09-13): the user's own hunting zones,
-- read by the hunt from game-data/. Both line forms, comments, blank
-- lines, and an empty zone are covered; a missing file is an empty set.
local hunt = dr.combat_hunt
assert(type(hunt.parse_hunting_zone_lines) == "function")
assert(type(hunt.load_hunting_zone_file) == "function")
assert(type(hunt.reset_hunting_zone_cache) == "function")

local zones = hunt.parse_hunting_zone_lines({
  "# Your own hunting zones.",
  "",
  "back_alley: 225120, 225121,225130   # trailing comment",
  "cliffs:",
  "  - 218001",
  "  - 218002",
  "  # a note between rooms",
  "  - 218003",
  "rock_trolls: 1, 2",
  "empty_zone:",
  "not a zone line",
})
assert(zones.back_alley and #zones.back_alley == 3
       and zones.back_alley[1] == 225120 and zones.back_alley[3] == 225130,
       "inline zone parsed wrong")
assert(zones.cliffs and #zones.cliffs == 3 and zones.cliffs[2] == 218002,
       "block zone parsed wrong")
assert(zones.rock_trolls and zones.rock_trolls[2] == 2, "override zone missing")
assert(zones.empty_zone == nil, "an empty zone must be dropped")
assert(zones["not a zone line"] == nil)

local missing = hunt.load_hunting_zone_file(
  tostring(dr.paths.scripts) .. "/../game-data/does-not-exist.yaml")
assert(type(missing) == "table" and next(missing) == nil,
       "a missing file must read as no zones")

dr.log("hunting-zones-probe: ok")
