-- dr.tarantula -- shared Tarantula sacrifice capability.
--
-- There is no standalone loop here. Explicit training workflows call
-- run_workflow() at their known boundary. Combat and other long-running
-- actors expose safe dr.ambient checkpoints and pass their ambient config.

dr.tarantula = dr.tarantula or {}

local patterns = dr_tarantula_patterns
local STATE_KEY = "tarantula_state"
local COOLDOWN_SECONDS = 600
local PASSIVE_DELAY_SECONDS = 20

local SKILLSETS = {
  Armor = {
    "Shield Usage", "Light Armor", "Chain Armor", "Brigandine",
    "Plate Armor", "Defending", "Conviction",
  },
  Weapon = {
    "Parry Ability", "Small Edged", "Large Edged", "Twohanded Edged",
    "Small Blunt", "Large Blunt", "Twohanded Blunt", "Slings", "Bow",
    "Crossbow", "Staves", "Polearms", "Light Thrown", "Heavy Thrown",
    "Brawling", "Offhand Weapon", "Melee Mastery", "Missile Mastery",
    "Expertise",
  },
  Magic = {
    "Lunar Magic", "Holy Magic", "Life Magic", "Elemental Magic",
    "Arcane Magic", "Inner Magic", "Inner Fire", "Attunement", "Arcana",
    "Targeted Magic", "Augmentation", "Debilitation", "Utility", "Warding",
    "Sorcery", "Astrology", "Summoning", "Theurgy",
  },
  Survival = {
    "Evasion", "Athletics", "Perception", "Instinct", "Stealth",
    "Locksmithing", "Thievery", "First Aid", "Outdoorsmanship", "Skinning",
    "Backstab", "Thanatology",
  },
  Lore = {
    "Forging", "Engineering", "Outfitting", "Alchemy", "Enchanting",
    "Scholarship", "Appraisal", "Bardic Lore", "Trading", "Performance",
    "Tactics", "Empathy",
  },
}

local WORKFLOWS = {
  athletics = {
    skill = "Athletics", skillset = "Survival", retrain = true,
    minimum_mindstate = 17,
  },
  ["ward-train"] = {
    skill = "Arcana", skillset = "Magic", retrain = false,
    minimum_mindstate = 17,
  },
  ["utility-train"] = {
    skill = "Arcana", skillset = "Magic", retrain = false,
    minimum_mindstate = 17,
  },
  ["attune-train"] = {
    skill = "Attunement", skillset = "Magic", retrain = true,
    minimum_mindstate = 17,
  },
  performance = {
    skill = "Performance", skillset = "Lore", retrain = true,
    minimum_mindstate = 17,
  },
}

local GENERIC_MAGIC_TURN = {
  ["Lunar Magic"] = true,
  ["Holy Magic"] = true,
  ["Life Magic"] = true,
  ["Elemental Magic"] = true,
  ["Arcane Magic"] = true,
  ["Inner Magic"] = true,
  ["Inner Fire"] = true,
}

local function copy_table(source)
  local target = {}
  for key, value in pairs(source or {}) do target[key] = value end
  return target
end

local function log(text)
  dr.log("[tarantula] " .. text)
end

local function persisted_state()
  local state = dr.vars.get(STATE_KEY)
  return type(state) == "table" and state or {}
end

local function save_state(state)
  local saved, error = dr.vars.set(STATE_KEY, state)
  if not saved then log("WARNING: state was not saved: " .. tostring(error)) end
  return saved == true
end

local function result(status, fields)
  local out = fields or {}
  out.ok = status == "success"
  out.status = status
  return out
end

local function exchange(command, definitions, tries)
  local matchers = {}
  for index, definition in ipairs(definitions) do
    matchers[index] = definition.pattern
  end
  dr.wait_roundtime()
  local response = dr.command(command, matchers, {
    scope = "line", case_insensitive = true, complete_on_prompt = false,
    timeout_ms = 15000,
  })
  if response.reason == "blocked" then
    error("FATAL: '" .. command .. "' " .. tostring(response.error), 0)
  end
  if response.reason == "match" then
    return definitions[response.pattern_index].key, response
  elseif response.reason == "timeout" then
    return "timeout", response
  end
  return "error", response
end

local function refresh_skill(skill, before)
  -- Lich clears and locally re-injects the EXP component; it does not send a
  -- visible SKILL command. GrayDR has no script-level mutator for the shared
  -- projection, so report the proven post-sacrifice mindstate locally and let
  -- the next ordinary EXP component update shared state.
  local refreshed = copy_table(before)
  refreshed.name = refreshed.name or skill
  refreshed.mindstate = 0
  return refreshed, before and before.mindstate ~= 0, "local_clear"
end

function dr.tarantula.skillset(skill)
  for skillset, skills in pairs(SKILLSETS) do
    for _, candidate in ipairs(skills) do
      if candidate == skill then return skillset end
    end
  end
  return nil
end

function dr.tarantula.workflow(name)
  if type(name) ~= "string" then return nil end
  local key = string.lower(name)
  if key == "ward_train" then key = "ward-train" end
  if key == "utility_train" then key = "utility-train" end
  if key == "attune_train" then key = "attune-train" end
  local workflow = WORKFLOWS[key]
  return workflow and copy_table(workflow) or nil
end

function dr.tarantula.workflow_names()
  return { "athletics", "ward-train", "utility-train", "attune-train",
           "performance" }
end

function dr.tarantula.cooldown_remaining(now, state)
  now = now or os.time()
  state = state or persisted_state()
  local last = tonumber(state.last_use_epoch) or (now - COOLDOWN_SECONDS)
  return math.max(0, last + COOLDOWN_SECONDS - now)
end

function dr.tarantula.study(noun)
  if type(noun) ~= "string" or noun == "" then
    return result("not_configured", { error = "tarantula noun is required" })
  end
  -- tarantula.lic deliberately does not qualify STUDY with "my".
  local status, response = exchange("study " .. noun, patterns.study)
  if status == "skillset" then
    local skillset = response.captures and response.captures[2] or ""
    if string.sub(skillset, -1) == "s" then
      skillset = string.sub(skillset, 1, -2)
    end
    local state = persisted_state()
    state.last_skillset = skillset
    save_state(state)
    return result("success", { skillset = skillset, text = response.match })
  end
  return result(status, {
    error = response.error or response.match or response.reason,
    text = response.match,
  })
end

function dr.tarantula.ensure_last_skillset(noun)
  local state = persisted_state()
  if state.last_skillset then return state.last_skillset end
  local observed = dr.tarantula.study(noun)
  return observed.skillset
end

-- Executes exactly one explicit sacrifice. It never retrains; callers use the
-- returned workflow.retrain flag only after result.ok is true.
function dr.tarantula.sacrifice(skill, options)
  options = options or {}
  local noun = options.noun
  if type(noun) ~= "string" or noun == "" then
    return result("not_configured", { skill = skill,
      error = "tarantula noun is required" })
  end

  local resolved_skillset = dr.tarantula.skillset(skill)
  local skillset = options.skillset or resolved_skillset
  if not skillset then
    return result("unknown_skill", { skill = skill,
      error = "skillset is unknown" })
  end

  if dr.skills.ensure then
    local ready, skill_error = dr.skills.ensure()
    if not ready then
      return result("skill_unavailable", { skill = skill, error = skill_error })
    end
  end
  local before, skill_error = dr.skills.get(skill)
  if not before then
    return result("skill_unavailable", { skill = skill, error = skill_error })
  end
  local minimum = tonumber(options.minimum_mindstate)
  if minimum and before.mindstate < minimum then
    return result("below_threshold", {
      skill = skill, skillset = skillset, mindstate = before.mindstate,
      required_mindstate = minimum,
    })
  end

  local turn_target = GENERIC_MAGIC_TURN[skill] and "Magic" or skill
  local turn_status, turn_response = exchange(
    "turn my " .. noun .. " to " .. turn_target, patterns.turn)
  if turn_status ~= "success" then
    local fields = {
      skill = skill, skillset = skillset,
      error = turn_response.error or turn_response.match or turn_response.reason,
      text = turn_response.match,
    }
    if turn_status == "same_skillset" then
      local observed = dr.tarantula.study(noun)
      fields.last_skillset = observed.skillset
    end
    return result(turn_status, fields)
  end

  local rub_status, rub_response = exchange("rub my " .. noun, patterns.rub)
  if rub_status == "success" then
    local state = persisted_state()
    state.last_use_epoch = os.time()
    state.last_skillset = resolved_skillset or skillset
    local saved = save_state(state)
    local refreshed, changed, refresh_reason = refresh_skill(skill, before)
    return result("success", {
      skill = skill, skillset = skillset, mindstate_before = before.mindstate,
      mindstate_after = refreshed and refreshed.mindstate or nil,
      refreshed = changed, refresh_reason = refresh_reason,
      persisted = saved, text = rub_response.match,
    })
  end

  if rub_status == "cooldown" then
    local minutes = tonumber(rub_response.captures and rub_response.captures[2]) or 0
    local state = persisted_state()
    -- Preserve the Lich adjustment exactly: the next local eligibility check
    -- lands about 40 seconds after the server's rounded estimate expires.
    state.last_use_epoch = os.time() - ((10 - minutes) * 60) + 40
    save_state(state)
    return result("cooldown", {
      skill = skill, skillset = skillset, minutes_remaining = minutes,
      text = rub_response.match,
    })
  end

  if rub_status == "no_experience" then
    local refreshed = refresh_skill(skill, before)
    return result("no_experience", {
      skill = skill, skillset = skillset,
      mindstate_after = refreshed and refreshed.mindstate or nil,
      text = rub_response.match,
    })
  end

  return result(rub_status, {
    skill = skill, skillset = skillset,
    error = rub_response.error or rub_response.match or rub_response.reason,
    text = rub_response.match,
  })
end

function dr.tarantula.run_workflow(name, options)
  local workflow = dr.tarantula.workflow(name)
  if not workflow then
    return result("unknown_workflow", { workflow = name, retrain = false })
  end
  options = copy_table(options)
  options.skillset = workflow.skillset
  options.minimum_mindstate = workflow.minimum_mindstate
  local outcome = dr.tarantula.sacrifice(workflow.skill, options)
  outcome.workflow = string.lower(name)
  outcome.retrain = outcome.ok and workflow.retrain or false
  return outcome
end

local function excluded_set(values)
  local set = {}
  for _, value in ipairs(values or {}) do set[value] = true end
  return set
end

local function eligible(skill, minimum, excluded, skill_get)
  if excluded[skill] then return false end
  local record = skill_get(skill)
  -- Preserve the source's exact sentinel checks. Ranks above the historical
  -- cap are not the same value as the capped-at-1750 condition.
  return record ~= nil and record.rank ~= 0 and record.rank ~= 1750
         and record.mindstate >= minimum
end

local function canonical_script_name(value)
  local name = string.lower(tostring(value or ""))
  local capture = dr.captures("(?i)(?:^|[\\\\/])([^\\\\/]+?)(?:\\.lua)?$", name)
  name = capture and string.lower(capture[2]) or name
  if name == "hunting-buddy" then return "hunt" end
  return name
end

local function script_running(wanted)
  wanted = canonical_script_name(wanted)
  for _, script in ipairs(dr.scripts.list()) do
    if canonical_script_name(script.name) == wanted then return true end
  end
  return false
end

local function blocked_by_script(config)
  for _, name in ipairs(config.no_use_scripts or {}) do
    if script_running(name) then return tostring(name) end
  end
  return nil
end

function dr.tarantula.config_from_settings(options)
  options = options or {}
  local function setting(name, default)
    local value = dr.settings.get("activities." .. name)
    if value == nil then return default end
    return value
  end
  -- A cutoff skill the game does not know can never reach the threshold,
  -- so Tarantula would silently run forever (Alaint, "Twohhanded Edged",
  -- weeks). Loud stop at the start instead, against data/skills.yaml.
  for _, skill in ipairs(options.hunt_stop_skills or {}) do
    if not dr.skill_names.is_skill(skill) then
      local exact = dr.skill_names.canonical(skill)
      error("FATAL: Tarantula hunt cutoff names a skill the game does not know: '"
            .. tostring(skill) .. "'"
            .. (exact and (" (the game prints it '" .. exact .. "')") or "")
            .. ". Fix the Master Train step's Tarantula cutoff list.", 0)
    end
  end
  return {
    enabled = options.enabled == true or options.force_enabled == true,
    noun = setting("tarantula_noun", "harvester spider"),
    startup_delay = tonumber(setting("tarantula_startup_delay", 15)) or 15,
    hunt_stop_threshold = tonumber(options.hunt_stop_threshold) or 30,
    hunt_stop_skills = options.hunt_stop_skills or {},
    skillsets = setting("tarantula_skillsets", {}) or {},
    excluded_skills = setting("tarantula_excluded_skills", {}) or {},
    skip_alternate = setting("tarantula_skip_alternate", false) == true,
    no_use_scripts = setting("tarantula_no_use_scripts", {}) or {},
  }
end

-- Hunt owns the Tarantula lifecycle. Once every explicitly configured cutoff
-- skill reaches the threshold, Hunt should clean up instead of selecting
-- another sacrifice. An empty list disables the cutoff.
function dr.tarantula.hunt_stop_reached(config, options)
  config = config or {}
  options = options or {}
  local threshold = tonumber(config.hunt_stop_threshold)
  local skills = config.hunt_stop_skills
  if not threshold or threshold < 0 or threshold > 34
      or type(skills) ~= "table" or #skills == 0 then
    return false
  end

  local skill_get = options.skill_get or dr.skills.get
  for _, skill in ipairs(skills) do
    local record = skill_get(skill)
    if type(record) ~= "table"
        or (tonumber(record.mindstate) or -1) < threshold then
      return false
    end
  end
  return true
end

function dr.tarantula.exists(noun)
  if type(noun) ~= "string" or noun == "" then return false end
  return dr.equipment.drci_exists(noun) == true
end

-- Read-only ambient plan. config:
-- {enabled=true, noun=, skillsets={Armor={combat={},non_combat={}},...},
--  excluded_skills={}, skip_alternate=false}. Test callers may supply
-- options={state=, now=, skill_get=, random=}.
function dr.tarantula.plan_ambient(config, mode, options)
  config = config or {}
  options = options or {}
  if config.enabled ~= true then return nil, "disabled" end
  if type(config.noun) ~= "string" or config.noun == "" then
    return nil, "not_configured"
  end
  local blocker = blocked_by_script(config)
  if blocker then return nil, "blocked_by_script", blocker end
  local state = options.state or persisted_state()
  local now = options.now or os.time()
  local remaining = dr.tarantula.cooldown_remaining(now, state)
  if remaining > 0 then return nil, "cooldown", remaining end

  mode = mode == "combat" and "combat" or "non_combat"
  local excluded = excluded_set(config.excluded_skills)
  local no_exclusions = {}
  local skill_get = options.skill_get or dr.skills.get
  local candidates = {}
  for skillset, entries in pairs(config.skillsets or {}) do
    if skillset ~= state.last_skillset then
      for _, skill in ipairs(entries[mode] or {}) do
        -- tarantula_excluded_skills applies only to the fallback pool in the
        -- Ruby source. Preferred skills remain eligible even when the same
        -- skill appears in that exclusion list (Brachius does this).
        if eligible(skill, 27, no_exclusions, skill_get) then
          candidates[#candidates + 1] = { skill = skill, skillset = skillset }
        end
      end
    end
  end

  local alternate = false
  if #candidates == 0 and config.skip_alternate ~= true then
    alternate = true
    for skillset, skills in pairs(SKILLSETS) do
      if skillset ~= state.last_skillset then
        for _, skill in ipairs(skills) do
          if eligible(skill, 30, excluded, skill_get) then
            candidates[#candidates + 1] = { skill = skill, skillset = skillset }
          end
        end
      end
    end
  end
  if #candidates == 0 then return nil, "no_candidate" end

  local random = options.random or math.random
  local chosen = candidates[random(#candidates)]
  chosen.noun = config.noun
  chosen.mode = mode
  chosen.alternate = alternate
  return chosen
end

function dr.tarantula.run_ambient(config, mode)
  local plan, why, detail = dr.tarantula.plan_ambient(config, mode)
  if not plan then
    local fields = {}
    if why == "cooldown" then fields.seconds_remaining = detail end
    if why == "blocked_by_script" then fields.blocking_script = detail end
    return result(why, fields)
  end
  return dr.tarantula.sacrifice(plan.skill, {
    noun = plan.noun, skillset = plan.skillset,
  })
end

-- Standalone entry. When combat-trainer/hunt is running, that actor owns the
-- command stream and services Tarantula from its combat-tick checkpoint. The
-- standalone loop remains alive but does not race the combat actor.
function dr.tarantula.run(config)
  config = config or dr.tarantula.config_from_settings({ force_enabled = true })
  config.enabled = true
  local initialized = false
  while true do
    -- The standalone loop never issues checkpointed commands, so honor
    -- a graceful kill here (afk's pattern): no held state to restore.
    if dr.graceful_requested and dr.graceful_requested() then
      log("graceful stop requested; exiting cleanly")
      return result("graceful_stop", { noun = config.noun })
    end
    local combat_owned = script_running("hunt")
      or script_running("combat-trainer")
    if not combat_owned and not initialized then
      if not dr.tarantula.exists(config.noun) then
        log(tostring(config.noun) .. " not found, exiting")
        return result("not_found", { noun = config.noun })
      end
      dr.tarantula.ensure_last_skillset(config.noun)
      dr.wait_ms(math.max(0, math.floor(config.startup_delay * 1000)))
      initialized = true
      combat_owned = script_running("hunt")
        or script_running("combat-trainer")
    end
    if not combat_owned and initialized then
      dr.tarantula.run_ambient(config, "non_combat")
    end
    dr.wait_ms(PASSIVE_DELAY_SECONDS * 1000)
  end
end

dr.ambient.register("tarantula", {
  pending = function(context)
    local plan = dr.tarantula.plan_ambient(
      context.tarantula, context.mode or "non_combat")
    return plan
  end,
  run = function(_, plan)
    -- Execute the exact plan that caused the cooperative interruption;
    -- do not roll the candidate table a second time after the actor pauses.
    return dr.tarantula.sacrifice(plan.skill, {
      noun = plan.noun, skillset = plan.skillset,
    })
  end,
})
