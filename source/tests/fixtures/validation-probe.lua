-- Configuration validator probe (dr.validation): a broken configuration
-- must produce exactly the expected findings, and a clean one none.
-- File-based only: skill names, the spell registry and hunting zones come
-- from the project's data files; the map and master-train are faked.

local root = dr.paths.scripts
assert(loadfile(root .. "/validate.lua", "t"), "validate.lua does not compile")

-- Real activity names, so activity checks match the shipped folder.
for _, name in ipairs({ "hunt", "workorders", "medic-check", "burgle",
                        "pouch-appraisal", "repair-dropoff", "sell-loot",
                        "buffs", "tarantula" }) do
  dr.activities.register(name, { file = name .. ".lua" })
end

local original_log = dr.log
dr.log = function() end
dr.character = function() return "Probe" end

-- Fake map: two rooms exist.
dr.travel = dr.travel or {}
dr.travel.room = function(id)
  if id == 2034108 or id == 2032019 then return { room_id = id, title = "room" } end
  return nil, "unknown_room"
end

-- The metadata dr.settings.fields() would hand back, with refers tags.
dr.validation.fields_override = {
  { id = "combat_teaching_skill", section_label = "Combat",
    label = "Combat teaching skill", type = "text", refers = "skill_loose" },
  { id = "priority_defense", section_label = "Combat",
    label = "Priority defense", type = "text", refers = "defense_skill" },
  { id = "safe_room", section_label = "Character", label = "Safe room",
    type = "integer", refers = "room" },
  { id = "activities.buffing_room", section_label = "Buffs",
    label = "Buffing room", type = "text", refers = "room" },
  { id = "weapon_training", section_label = "Combat", label = "Weapon training",
    type = "map", schema = { type = "map", keys_refer = "weapon_skill",
                             values = { type = "any", refers = "gear_item" } } },
  { id = "gear_sets", section_label = "Gear Sets", label = "Named gear sets",
    type = "map", schema = { type = "map",
                             values = { type = "array",
                                        items = { type = "string", refers = "gear_item" } } } },
  { id = "offensive_spells", section_label = "Combat", label = "Offensive spells",
    type = "array", schema = { type = "array",
      items = { type = "object", label = "Offensive spell", properties = {
        name = { type = "string", label = "Spell name", refers = "spell" },
        skill = { type = "string", label = "Skill", refers = "magic_skill" } } } } },
  { id = "hunting_info", section_label = "Combat", label = "Hunting info",
    type = "array", schema = { type = "array",
      items = { type = "object", label = "Hunt entry", properties = {
        zone = { type = "any", label = "Zone(s)", refers = "hunt_zone" },
        stop_on = { type = "array", label = "Stop on (skills at mindlock)",
                    items = { type = "string", label = "Skill", refers = "skill" } },
        after = { type = "array", label = "After this hunt",
                  items = { type = "string", label = "Activity", refers = "activity" } } } } } },
}

local settings = {}
dr.settings.get = function(id)
  if settings[id] ~= nil then return settings[id] end
  return nil, "unknown_setting"
end
dr.settings.hunts = function() return {} end

local plan = {}
dr.master_train = dr.master_train or {}
dr.master_train.configuration = function() return { plan = plan } end

local function reset()
  settings = {
    combat_teaching_skill = "evasion",
    priority_defense = "Evasion",
    safe_room = 2034108,
    ["activities.buffing_room"] = "safe_room",
    weapon_training = { Bow = "nisha shortbow", ["Small Edged"] = "thrusting blade",
                        Brawling = "" },
    gear = { items = {
      { noun = "shortbow", adjective = "nisha", worn = false },
      { noun = "blade", adjective = "thrusting", worn = false },
      { noun = "helm", adjective = "scale", worn = true },
      { noun = "hammer", adjective = "forging", category = "tool",
        description = "forging hammer" },
      { noun = "tongs", adjective = "articulated", category = "tool" },
      { noun = "bellows", adjective = "leather", category = "tool" },
      { noun = "needles", adjective = "sewing", category = "tool" },
      { noun = "yardstick", category = "tool" },
      { noun = "slickstone", category = "tool" },
      { noun = "scissors", category = "tool" },
    } },
    gear_sets = { standard = { "scale helm" } },
    offensive_spells = { { name = "Paralysis", skill = "Targeted Magic", mana = 10 } },
    hunting_info = { { zone = "adult_wyverns", duration = 42,
                       stop_on = { "Bow", "Small Edged" }, after = { "sell-loot" } } },
  }
  plan = {
    { activity = "workorders", args = "weaponsmithing", before = { "medic-check" } },
    { activity = "hunt", args = "", tarantula_stop = { skills = { "Bow" }, threshold = 30 },
      require_gear_set = "standard", room = "safe_room" },
  }
  dr.master_train.configuration = function() return { plan = plan } end
end

local function run()
  local findings = dr.validation.run()
  local lines = {}
  for _, finding in ipairs(findings) do lines[#lines + 1] = dr.validation.format(finding) end
  return findings, lines
end

local function has(lines, fragment)
  for _, line in ipairs(lines) do
    if string.find(line, fragment, 1, true) then return true end
  end
  return false
end

local function dump(lines)
  return "\n" .. table.concat(lines, "\n")
end

-- 1. A clean configuration is silent.
reset()
local findings, lines = run()
assert(#findings == 0, "clean configuration reported:" .. dump(lines))

-- 2. The incident: a misspelled Tarantula cutoff skill is loud.
reset()
plan[2].tarantula_stop.skills = { "Twohhanded Edged", "Bow" }
findings, lines = run()
assert(has(lines, "Master Train > Step 2 (hunt) > Tarantula cutoff > 1: \"Twohhanded Edged\" is not a skill"),
       "cutoff typo missed:" .. dump(lines))
assert(#findings == 1, "cutoff typo: extra findings:" .. dump(lines))

-- 3. Wrong capitals: loose where the game accepts it, exact where scripts match.
reset()
settings.hunting_info[1].stop_on = { "evasion" }
findings, lines = run()
assert(has(lines, "Stop on (skills at mindlock) > Skill 1: \"evasion\" is written"),
       "stop_on capitals missed:" .. dump(lines))
assert(not has(lines, "Combat teaching skill"), "teaching skill wrongly flagged:" .. dump(lines))
assert(#findings == 1, "capitals: extra findings:" .. dump(lines))

-- 4. A weapon-trained skill in Stop on with no Weapon training entry.
reset()
settings.hunting_info[1].stop_on = { "Crossbow" }
findings, lines = run()
assert(has(lines, "Stop on (skills at mindlock) > 1: \"Crossbow\" is trained with a weapon, but Weapon training has no weapon for it, so it never locks and this hunt can never end early on skills"),
       "missing weapon training missed:" .. dump(lines))
assert(#findings == 1, "weapon training: extra findings:" .. dump(lines))

-- 4b. A stop-list skill with no weapon is a PROBLEM (the hunt never ends
--     early), never a warning.
assert(lines[1] and string.find(lines[1], "warning: ", 1, true) == nil, "wrongly a warning:" .. dump(lines))
local problems, warnings = dr.validation.count(findings)
assert(problems == 1 and warnings == 0, "count: " .. problems .. "/" .. warnings)
reset()
plan[2].tarantula_stop.skills = { "Crossbow" }
findings, lines = run()
assert(has(lines, "Tarantula cutoff > 1: \"Crossbow\" is trained with a weapon, but Weapon training has no weapon for it, so it never locks and the Tarantula cutoff is never reached"),
       "cutoff weapon missed:" .. dump(lines))
assert(#findings == 1 and findings[1].level == "problem", "cutoff weapon: " .. dump(lines))

-- 4c. The dance skill always needs a weapon: an empty room dances whatever
--     the threshold (Draegoth 2026-09-30, threshold 0, attacked empty-handed).
--     A problem, at threshold 0 and above alike.
reset()
settings.dance_skill = "Crossbow"
settings.dance_threshold = 0
findings, lines = run()
assert(has(lines, "Combat > Dance skill: \"Crossbow\" has no weapon in Weapon training"),
       "dance at threshold 0 missed:" .. dump(lines))
assert(#findings == 1 and findings[1].level == "problem", "dance: " .. dump(lines))
settings.dance_threshold = 2
findings, lines = run()
assert(#findings == 1 and findings[1].level == "problem", "dance at 2: " .. dump(lines))
settings.dynamic_dance_skill = true
findings, lines = run()
assert(#findings == 0, "dynamic dance reported:" .. dump(lines))
settings.dynamic_dance_skill = nil
settings.dance_skill = "Bow" -- listed with a weapon: fine
findings, lines = run()
assert(#findings == 0, "a listed dance weapon reported:" .. dump(lines))

-- 5. Unknown hunting zone, unknown spell, wrong magic skill, unknown activity.
reset()
settings.hunting_info[1].zone = { "adult_wyverns", "no_such_zone" }
settings.hunting_info[1].after = { "release cyclic" }
settings.offensive_spells[1].name = "Paralysiss"
settings.offensive_spells[1].skill = "Bow"
findings, lines = run()
assert(has(lines, "Zone(s) > 2: \"no_such_zone\" is not a hunting zone"), "zone missed:" .. dump(lines))
assert(has(lines, "After this hunt > Activity 1: \"release cyclic\" names no activity"), "after hook missed:" .. dump(lines))
assert(has(lines, "Offensive spell 1 > Spell name: \"Paralysiss\" is not in the spell registry"), "spell missed:" .. dump(lines))
assert(has(lines, "Offensive spell 1 > Skill: \"Bow\" is not a magic skill"), "magic skill missed:" .. dump(lines))
assert(#findings == 4, "kinds: extra findings:" .. dump(lines))

-- 6. Gear: a set item and a training weapon that are not in the gear list;
--    a blank weapon is fine; a non-weapon skill as a Weapon training key.
reset()
settings.gear_sets.standard = { "scale helm", "ring greaves" }
settings.weapon_training.Bow = "longbow"
settings.weapon_training.Evasion = "thrusting blade"
findings, lines = run()
assert(has(lines, "Named gear sets > standard > item 2: \"ring greaves\" is not in the gear list"), "set item missed:" .. dump(lines))
assert(has(lines, "Weapon training > Bow: \"longbow\" is not in the gear list"), "training weapon missed:" .. dump(lines))
assert(has(lines, "Weapon training > Evasion: \"Evasion\" is not a weapon skill"), "training key missed:" .. dump(lines))
assert(#findings == 3, "gear: extra findings:" .. dump(lines))

-- 7. Rooms: a number off the map, a name that resolves to nothing, and a
--    master-train room name that resolves through a setting.
reset()
settings.safe_room = 999999999
settings["activities.buffing_room"] = "buff_room"
findings, lines = run()
assert(has(lines, "Character > Safe room: \"999999999\" is not a room on the map"), "room number missed:" .. dump(lines))
assert(has(lines, "Buffs > Buffing room: \"buff_room\" no configured room named 'buff_room'"), "room name missed:" .. dump(lines))
-- The master-train Room "safe_room" resolves to 999999999 now, so it is off the map too.
assert(has(lines, "Master Train > Step 2 (hunt) > Room: \"safe_room\" is not a room on the map"), "plan room missed:" .. dump(lines))
assert(#findings == 3, "rooms: extra findings:" .. dump(lines))

-- 8. Work orders: a tool the script uses that is not on the Gear page as a
--    tool (repair-dropoff would never repair it), and an unknown discipline.
--    The Forging/Outfitting tool lists play no part.
reset()
table.remove(settings.gear.items, 4)   -- the forging hammer leaves the Gear page
plan[#plan + 1] = { activity = "workorders", args = "tailoring" }
plan[#plan + 1] = { activity = "workorders", args = "pottery" }
for index, item in ipairs(settings.gear.items) do
  if item.noun == "scissors" then table.remove(settings.gear.items, index) end
end
findings, lines = run()
assert(has(lines, "warning: Master Train > Step 1 (workorders): \"weaponsmithing\" uses a hammer or mallet that is not on the Gear page as a tool"), "hammer missed:" .. dump(lines))
assert(has(lines, "warning: Master Train > Step 3 (workorders): \"tailoring\" uses a scissors that is not on the Gear page as a tool, so repair-dropoff never repairs it (sewing orders, chapters 2 to 4, use these; knitting orders only need knitting needles)"), "scissors missed:" .. dump(lines))
assert(has(lines, "Step 4 (workorders) > Arguments: \"pottery\" is not a work order discipline"), "discipline missed:" .. dump(lines))
assert(#findings == 3, "workorders: extra findings:" .. dump(lines))
-- The problem sorts before the warnings.
assert(string.find(lines[1], "pottery", 1, true), "problem not first:" .. dump(lines))
-- A warnings-only report says so.
table.remove(plan, 4)
local printed_warnings = {}
dr.validation.report(dr.validation.run(), function(line) printed_warnings[#printed_warnings + 1] = line end)
assert(printed_warnings[1] == "***CONFIG*** no problems, 2 warnings in Probe's configuration:", printed_warnings[1])

-- 9. Master train: unknown activity in a hook, a gear set that does not
--    exist, a hunt name the character does not have, a bad threshold.
reset()
plan[1].before = { "medic_check", "no-such-thing" }
plan[2].require_gear_set = "naked"
plan[2].args = "wyverns"
plan[2].tarantula_stop.threshold = 40
findings, lines = run()
assert(has(lines, "Step 1 (workorders) > Before 2: \"no-such-thing\" is not an activity"), "hook missed:" .. dump(lines))
assert(not has(lines, "medic_check"), "alias wrongly flagged:" .. dump(lines))
assert(has(lines, "Step 2 (hunt) > Require gear set: \"naked\" names no gear set"), "gear set missed:" .. dump(lines))
assert(has(lines, "Step 2 (hunt) > Arguments: \"wyverns\" names no hunt"), "hunt name missed:" .. dump(lines))
assert(has(lines, "Tarantula cutoff > Threshold: \"40\" must be a mindstate"), "threshold missed:" .. dump(lines))
assert(#findings == 4, "master train: extra findings:" .. dump(lines))

-- 10. A hunt entry with no zone and no way to end; a wrong-shaped value.
reset()
settings.hunting_info[1] = { stop_on = {} }
settings.priority_defense = "Bow"
findings, lines = run()
assert(has(lines, "Hunt entry 1 > Zone(s): is empty"), "zone empty missed:" .. dump(lines))
assert(has(lines, "Hunt entry 1: has no Duration and no Stop on"), "never ends missed:" .. dump(lines))
assert(has(lines, "Priority defense: \"Bow\" is not a defense"), "defense missed:" .. dump(lines))
assert(#findings == 3, "hunt entry: extra findings:" .. dump(lines))

-- 11. Report shape.
reset()
plan[2].tarantula_stop.skills = { "Twohhanded Edged" }
local printed = {}
dr.validation.report(dr.validation.run(), function(line) printed[#printed + 1] = line end)
assert(printed[1] == "***CONFIG*** 1 problem in Probe's configuration:", printed[1])
assert(string.find(printed[2], "***CONFIG*** Master Train", 1, true) == 1, printed[2])
printed = {}
reset()
dr.validation.report(dr.validation.run(), function(line) printed[#printed + 1] = line end)
assert(printed[1] == "***CONFIG*** Probe's configuration: no problems found.", printed[1])

-- 12. The Tarantula cutoff itself stops loud on an unknown skill name.
local ok, why = pcall(dr.tarantula.config_from_settings, {
  enabled = true, hunt_stop_threshold = 30,
  hunt_stop_skills = { "Bow", "Twohhanded Edged" },
})
assert(not ok and string.find(tostring(why), "Twohhanded Edged", 1, true),
       "tarantula cutoff accepted an unknown skill: " .. tostring(why))
assert(pcall(dr.tarantula.config_from_settings, {
  enabled = true, hunt_stop_threshold = 30, hunt_stop_skills = { "Bow" },
}))

dr.log = original_log
dr.log("validation-probe: ok")
