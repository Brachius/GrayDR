-- Offline contract probe for the shared Tarantula and ambient libraries.

local athletics = dr.tarantula.workflow("athletics")
assert(athletics.skill == "Athletics")
assert(athletics.skillset == "Survival")
assert(athletics.retrain == true)
assert(athletics.minimum_mindstate == 34)

local ward = dr.tarantula.workflow("ward-train")
assert(ward.skill == "Arcana")
assert(ward.skillset == "Magic")
assert(ward.retrain == false)

local utility = dr.tarantula.workflow("utility-train")
assert(utility.skill == "Arcana")
assert(utility.skillset == "Magic")
assert(utility.retrain == false)

local attune = dr.tarantula.workflow("attune-train")
assert(attune.skill == "Attunement")
assert(attune.skillset == "Magic")
assert(attune.retrain == true)
assert(attune.minimum_mindstate == 34)

local performance = dr.tarantula.workflow("performance")
assert(performance.skill == "Performance")
assert(performance.skillset == "Lore")
assert(performance.retrain == true)
assert(performance.minimum_mindstate == 34)

assert(dr.tarantula.workflow("missing") == nil)
assert(dr.tarantula.skillset("Tactics") == "Lore")
assert(dr.tarantula.skillset("Arcana") == "Magic")
assert(dr.tarantula.cooldown_remaining(1000, {last_use_epoch = 700}) == 300)
assert(dr.tarantula.cooldown_remaining(1000, {last_use_epoch = 300}) == 0)

-- Returned workflow data is a copy; one caller cannot rewrite the registry.
athletics.skill = "Wrong"
assert(dr.tarantula.workflow("athletics").skill == "Athletics")

-- dr.command matches decoded script/display text, not raw protocol. Anchors
-- therefore match the displayed line and intentionally reject a raw prefix.
local turn_same = dr_tarantula_patterns.turn[2].pattern
assert(dr.match(turn_same, "[You need to vary which skillset you sacrifice.]"))
assert(not dr.match(turn_same,
  "<pushStream id='combat'/>[You need to vary which skillset you sacrifice.]"))
local rub_success = dr_tarantula_patterns.rub[1].pattern
assert(dr.match(rub_success, "The harvester spider comes alive in your hand."))
local cooldown = dr.captures(dr_tarantula_patterns.rub[2].pattern,
  "You must wait 7 roisaen to generate enough venom.")
assert(cooldown and cooldown[2] == "7")

local records = {
  ["Shield Usage"] = {rank = 500, mindstate = 28},
  Athletics = {rank = 600, mindstate = 34},
  Performance = {rank = 600, mindstate = 34},
}
local function skill_get(name) return records[name], "not_found" end
local config = {
  enabled = true,
  noun = "harvester spider",
  skillsets = {
    Armor = {combat = {"Shield Usage"}},
    Survival = {combat = {"Athletics"}},
  },
  excluded_skills = {"Athletics"},
  skip_alternate = true,
}
local plan = dr.tarantula.plan_ambient(config, "combat", {
  now = 1000,
  state = {last_use_epoch = 0, last_skillset = "Lore"},
  skill_get = skill_get,
  random = function(_) return 1 end,
})
assert(plan.skill == "Shield Usage")
assert(plan.skillset == "Armor")
assert(plan.alternate == false)

local blocked, why = dr.tarantula.plan_ambient(config, "combat", {
  now = 1000,
  state = {last_use_epoch = 900, last_skillset = "Lore"},
  skill_get = skill_get,
})
assert(blocked == nil and why == "cooldown")

local names = dr.ambient.names()
assert(#names == 1 and names[1] == "tarantula")
dr.log("tarantula-library-probe: PASS")
