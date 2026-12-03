-- Focused offline Tarantula selection/configuration probe. No game commands.

local root = dr.paths.scripts
for _, path in ipairs({
  "/lib/42-tarantula-patterns.lua", "/lib/55-tarantula.lua",
  "/activities/tarantula.lua", "/tarantula.lua",
}) do
  assert(loadfile(root .. path, "t"), path .. " does not compile")
end
assert(dr.activities.exists("tarantula"))

local settings = {
  ["activities.tarantula_noun"] = "harvester spider",
  ["activities.tarantula_startup_delay"] = 15,
  ["activities.tarantula_skip_alternate"] = true,
  ["activities.tarantula_skillsets"] = {
    Armor = { combat = { "Defending" } },
    Magic = { combat = { "Debilitation" } },
    Lore = { combat = { "Tactics" } },
  },
  ["activities.tarantula_excluded_skills"] = { "Defending", "Evasion" },
  ["activities.tarantula_no_use_scripts"] = { "workorders" },
}
dr.settings.get = function(id)
  if settings[id] == nil then return nil, "unknown_setting" end
  return settings[id]
end

local config = dr.tarantula.config_from_settings({
  enabled = true,
  hunt_stop_threshold = 30,
  hunt_stop_skills = { "Bow", "Small Edged" },
})
assert(config.enabled and config.noun == "harvester spider")
assert(config.startup_delay == 15 and config.skip_alternate)
assert(config.skillsets.Magic.combat[1] == "Debilitation")
assert(not dr.tarantula.hunt_stop_reached(config, {
  skill_get = function(skill)
    return { mindstate = skill == "Bow" and 30 or 29 }
  end,
}))
assert(dr.tarantula.hunt_stop_reached(config, {
  skill_get = function() return { mindstate = 30 } end,
}))
assert(not dr.tarantula.hunt_stop_reached({
  hunt_stop_threshold = 30, hunt_stop_skills = {},
}, { skill_get = function() return { mindstate = 34 } end }))

local records = {
  Defending = { rank = 1750, mindstate = 34 },
  Debilitation = { rank = 1751, mindstate = 27 },
  Tactics = { rank = 800, mindstate = 26 },
}
local state = { last_use_epoch = 0, last_skillset = "Armor" }
local plan = assert(dr.tarantula.plan_ambient(config, "combat", {
  state = state, now = 1000,
  skill_get = function(skill) return records[skill] end,
  random = function() return 1 end,
}))
assert(plan.skill == "Debilitation" and plan.skillset == "Magic")

-- Exclusions govern only alternates. A configured preferred skill remains
-- valid even when it is also excluded from the fallback pool.
records.Defending.rank = 900
state.last_skillset = "Magic"
plan = assert(dr.tarantula.plan_ambient(config, "combat", {
  state = state, now = 1000,
  skill_get = function(skill) return records[skill] end,
  random = function() return 1 end,
}))
assert(plan.skill == "Defending" and plan.skillset == "Armor")
state.last_skillset = "Armor"

-- The source rejects exactly rank 1750, not every future rank above it.
records.Debilitation.rank = 1750
local none, why = dr.tarantula.plan_ambient(config, "combat", {
  state = state, now = 1000,
  skill_get = function(skill) return records[skill] end,
  random = function() return 1 end,
})
assert(none == nil and why == "no_candidate")

local original_list = dr.scripts.list
dr.scripts.list = function() return { { name = "workorders.lua" } } end
none, why = dr.tarantula.plan_ambient(config, "combat", {
  state = state, now = 1000,
  skill_get = function(skill) return records[skill] end,
})
assert(none == nil and why == "blocked_by_script")
dr.scripts.list = original_list

dr.log("tarantula-behavior-probe: ok")
