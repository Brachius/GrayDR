-- Ordered master-train coordinator. Configuration order is gameplay order:
-- Before activities, the main activity, then After activities.

dr.master_train = dr.master_train or {}

local STATE_KEY = "master_train_state"

local VALID_SKIP_STATUS = {
  already_trained = true, cooldown = true, mindstate = true,
  no_boxes = true, song_checked = true,
}

-- The ONLY statuses a step may end with and still count as done (user law
-- 2026-09-16: a training section is never skipped unless the skill is
-- already trained or the activity had, by its own definition, nothing to
-- do). Everything else - "stopped", "help", a missing item, an unknown
-- word - halts the plan with the activity's message. The old blocklist let
-- the magic trainer's "stopped" pass for weeks (Draegoth's Warding).
local ACCEPTED_STATUS = {
  complete = true, completed = true,
  -- trained or locked
  already_trained = true, already_mind_locked = true, mindstate = true,
  ["already-finished"] = true, ["already-prepared"] = true,
  already_at_sell_target = true, song_checked = true,
  -- done by the activity's own definition
  repaired = true, refilled = true, not_needed = true, npc_healed = true,
  pc_empath = true, divine_charm = true, handoff = true, created = true,
  already_active = true, audit = true, sell_target = true,
  goal = true, goal_cleanup = true,          -- performance reached its mindstate
  sacrifice_skipped = true,                  -- tarantula: same skillset as last time (warning only)
  altar_favor = true, puzzle_favor = true,   -- favor
  bleed_bot = true,                          -- first-aid handed to the bleed bot
  ["craft-only"] = true,                     -- alchemy asked to craft only
  banker_not_configured = true,              -- F2P sell-loot: coins consolidated, no banker set (Ratti)
  combat_abort = true,                       -- trading-train: combat in the forage room (warning only)
  -- yiamura cycle results
  already_raised = true, distracted = true, invoked = true, no_claim = true,
  observed = true, point_cooldown = true, pointed = true, raise_cooldown = true,
  raised = true,
  -- game timers
  cooldown = true, no_boxes = true, skipped_ticket_pending = true,
}

local HUNT_RESULT_REASONS = {
  already_trained = true, high_skills = true, low_skills = true,
  duration = true, burgle_time = true, bleeding = true, low_vitality = true,
  boxes_full = true,
  no_moons = true, manual_stop = true, familiar_drag = true,
  encumbrance = true, default = true,
}

local WORKORDER_SKILLS = {
  blacksmithing = "Forging", armorsmithing = "Forging",
  weaponsmithing = "Forging",
  tailoring = "Outfitting", shaping = "Engineering",
  carving = "Engineering", remedies = "Alchemy",
  artificing = "Enchanting",
}

local PORTED_OSREL_PROFILE = {
  Tirax = { amount = 50, harness = false },
}

local function log(text)
  dr.log("[master-train] " .. text)
end

local function save(state)
  local ok, why = dr.vars.set(STATE_KEY, state)
  if ok ~= true then
    error("unable to save master-train position: " .. tostring(why), 0)
  end
end

-- The last report, kept so the running activity can add its own detail to
-- the `.master-train status` line (the hunt's "waiting on" text).
local last_report = nil

local function report(phase, state, plan, activity, detail)
  last_report = { phase = phase, index = state.index or 0, total = #plan,
                  activity = activity or "", cycle = state.cycle or 1 }
  dr.master_train.report(phase, last_report.index, last_report.total,
                         last_report.activity, last_report.cycle, detail or "")
end

-- Called by the running activity. Does nothing outside a master-train run.
function dr.master_train.detail(text)
  if last_report == nil or last_report.phase ~= "running" then return end
  dr.master_train.report(last_report.phase, last_report.index,
                         last_report.total, last_report.activity,
                         last_report.cycle, tostring(text or ""))
end

local function invocation(value)
  if type(value) == "string" then return { activity = value } end
  if type(value) == "table" and value.activity == nil
      and (value.script ~= nil or value.routine ~= nil) then
    local normalized = {}
    for key, item in pairs(value) do normalized[key] = item end
    normalized.activity = value.script or value.routine
    normalized.script = nil
    normalized.routine = nil
    if type(normalized.args) == "table" then
      local arguments = {}
      for _, argument in ipairs(normalized.args) do
        arguments[#arguments + 1] = tostring(argument)
      end
      normalized.args = table.concat(arguments, " ")
    end
    return normalized
  end
  return value
end

local function validate_invocation(value, label)
  value = invocation(value)
  if type(value) ~= "table" or type(value.activity) ~= "string"
      or value.activity == "" then
    error(label .. " is not a valid activity", 0)
  end
  if not dr.activities.exists(value.activity) then
    error(label .. " uses unavailable activity: " .. value.activity, 0)
  end
  if value.args ~= nil and type(value.args) ~= "string" then
    error(label .. " arguments must be text", 0)
  end
end

-- Named hunts (user decision 2026-09-08): a `hunt` step's argument is the
-- name of one of the character's hunts from Configuration Studio. That
-- hunt's settings layer (any field: zones, skinning, weak attacks...) is
-- active for the WHOLE step — before/after activities and hunt results
-- included. A bare `hunt` is the main hunt with the character's settings.
local function hunt_name_of(row)
  if dr.activities.canonical_name(row.activity) ~= "hunt" then return nil end
  -- Plain trim: the sandbox rejects Lua pattern syntax.
  local name = tostring(row.args or "")
  local first, last = 1, #name
  while first <= last and string.byte(name, first) <= 32 do first = first + 1 end
  while last >= first and string.byte(name, last) <= 32 do last = last - 1 end
  name = string.sub(name, first, last)
  if name == "" then return nil end
  return name
end

local function known_hunts()
  if type(dr.settings) ~= "table" or type(dr.settings.hunts) ~= "function" then
    return {}
  end
  return dr.settings.hunts() or {}
end

local function validate_hunt_name(row, label)
  local name = hunt_name_of(row)
  if name == nil then return end
  if string.find(name, " ", 1, true) then
    error(label .. " hunt takes one hunt name, not '" .. name .. "'", 0)
  end
  local hunts = known_hunts()
  for _, hunt in ipairs(hunts) do
    if hunt == name then return end
  end
  if #hunts == 0 then
    error(label .. " names hunt '" .. name .. "' but this character has "
          .. "no hunts defined in Configuration Studio", 0)
  end
  error(label .. " names unknown hunt '" .. name .. "' (this character's "
        .. "hunts: " .. table.concat(hunts, ", ") .. ")", 0)
end

local function validate(config)
  if type(config) ~= "table" then
    error("master-train configuration is missing", 0)
  end
  if type(config.plan) ~= "table" or #config.plan == 0 then
    error("master-train plan is empty; configure it in Configuration Studio", 0)
  end
  for index, row in ipairs(config.plan) do
    if type(row) ~= "table" or type(row.activity) ~= "string" then
      error("master-train step " .. index .. " is invalid", 0)
    end
    validate_invocation(row, "master-train step " .. index)
    local activity = dr.activities.canonical_name(row.activity)
    if row.args ~= nil and type(row.args) ~= "string" then
      error("master-train step " .. index .. " arguments must be text", 0)
    end
    validate_hunt_name(row, "master-train step " .. index)
    if row.before ~= nil and type(row.before) ~= "table" then
      error("master-train step " .. index .. " Before must be a list", 0)
    end
    if row.after ~= nil and type(row.after) ~= "table" then
      error("master-train step " .. index .. " After must be a list", 0)
    end
    for hook_index, value in ipairs(row.before or {}) do
      validate_invocation(value, "master-train step " .. index
                          .. " Before " .. hook_index)
    end
    for hook_index, value in ipairs(row.after or {}) do
      validate_invocation(value, "master-train step " .. index
                          .. " After " .. hook_index)
    end
    if row.sacrifice ~= nil and type(row.sacrifice) ~= "boolean" then
      error("master-train step " .. index .. " sacrifice must be true or false", 0)
    end
    if row.sacrifice_arcana ~= nil
        and type(row.sacrifice_arcana) ~= "boolean" then
      error("master-train step " .. index
            .. " sacrifice_arcana must be true or false", 0)
    end
    if row.tarantula ~= nil and type(row.tarantula) ~= "boolean" then
      error("master-train step " .. index
            .. " tarantula must be true or false", 0)
    end
    if row.tarantula_stop ~= nil then
      if type(row.tarantula_stop) ~= "table" then
        error("master-train step " .. index
              .. " tarantula_stop must be a table", 0)
      end
      local threshold = row.tarantula_stop.threshold
      if threshold ~= nil and (type(threshold) ~= "number"
          or threshold < 0 or threshold > 34
          or threshold ~= math.floor(threshold)) then
        error("master-train step " .. index
              .. " tarantula_stop.threshold must be an integer from 0 to 34", 0)
      end
      local skills = row.tarantula_stop.skills
      if skills ~= nil and type(skills) ~= "table" then
        error("master-train step " .. index
              .. " tarantula_stop.skills must be a list", 0)
      end
      for skill_index, skill in ipairs(skills or {}) do
        if type(skill) ~= "string" or skill == "" then
          error("master-train step " .. index
                .. " tarantula_stop.skills " .. skill_index
                .. " must name a skill", 0)
        end
      end
    end
    if row.hunt_results ~= nil and type(row.hunt_results) ~= "table" then
      error("master-train step " .. index .. " hunt_results must be a table", 0)
    end
    for reason, handler in pairs(row.hunt_results or {}) do
      if not HUNT_RESULT_REASONS[reason] then
        error("master-train step " .. index .. " has invalid hunt result: "
              .. tostring(reason), 0)
      end
      if type(handler) ~= "table" then
        error("master-train step " .. index .. " hunt result " .. reason
              .. " must be a table", 0)
      end
      if handler.hunt_again ~= nil and type(handler.hunt_again) ~= "boolean" then
        error("hunt_results." .. reason .. ".hunt_again must be true or false", 0)
      end
      if reason == "already_trained" and handler.hunt_again == true then
        error("hunt_results.already_trained can never hunt again", 0)
      end
      if handler.quit_game ~= nil and type(handler.quit_game) ~= "boolean" then
        error("hunt_results." .. reason .. ".quit_game must be true or false", 0)
      end
      local actions = handler.actions or handler.scripts or {}
      if type(actions) ~= "table" then
        error("hunt_results." .. reason .. ".actions must be a list", 0)
      end
      for action_index, action in ipairs(actions) do
        validate_invocation(action, "hunt_results." .. reason .. ".actions "
                            .. action_index)
      end
    end
    if row.require_gear_set ~= nil
        and type(row.require_gear_set) ~= "string" then
      error("master-train step " .. index
            .. " require_gear_set must name a gear set", 0)
    end
    if row.sacrifice == true and activity == "performance"
        and string.find(string.lower(tostring(row.args or "")),
                        "checksong", 1, true) then
      error("Performance cannot use checksong with sacrifice enabled", 0)
    end
    if row.sacrifice_arcana == true
        and activity ~= "ward-train"
        and activity ~= "utility-train" then
      error("sacrifice_arcana is valid only on ward-train or utility-train", 0)
    end
  end
end

local function new_state()
  return { index = 1, cycle = 1, status = "ready" }
end

local function load_state(config, force_fresh)
  if force_fresh or config.resume ~= true then return new_state() end
  local state = dr.vars.get(STATE_KEY)
  if type(state) ~= "table" or state.complete == true
      or type(state.index) ~= "number" or state.index < 1
      or state.index > #config.plan then
    return new_state()
  end
  state.cycle = tonumber(state.cycle) or 1
  return state
end

local function validate_outcome(name, outcome)
  if type(outcome) ~= "table" or outcome.ok ~= true then
    local detail = nil
    if type(outcome) == "table" then
      if type(outcome.failures) == "table" and #outcome.failures > 0 then
        detail = table.concat(outcome.failures, ", ")
      else
        detail = outcome.error or outcome.status
      end
    end
    error(name .. " did not complete successfully"
      .. (detail and ": " .. tostring(detail) or ""), 0)
  end
  local status = tostring(outcome.status or "complete")
  if not ACCEPTED_STATUS[status] then
    error(name .. " could not run (" .. status .. ")"
      .. (outcome.error and ": " .. tostring(outcome.error) or ""), 0)
  end
  if type(outcome.failures) == "table" and #outcome.failures > 0 then
    error(name .. " failed: " .. table.concat(outcome.failures, ", "), 0)
  end
  return outcome
end

-- Active Scripts row: Master Train's current activity, one updating row
-- owned by this actor (list_issues.md; window named by user 2026-08-22).
local function publish_activity(name, position, state_name)
  if type(dr.status_publish) ~= "function" then return end
  dr.status_publish({ id = "activity",
                      label = "Current activity: " .. name,
                      state = state_name, detail = position })
end

local function run_activity(value, position, extra)
  -- Lich freshness contract (user, 2026-08-29): in Lich every activity
  -- was its own script start and loaded settings fresh, so master-train
  -- never needed a restart for a settings change. Our activities are
  -- in-process calls, so refresh at the same boundary instead. The plan
  -- itself was copied at run start and deliberately stays fixed.
  if type(dr.settings.refresh) == "function" then dr.settings.refresh() end
  value = invocation(value)
  local name = dr.activities.canonical_name(value.activity)
  log(position .. ": " .. name)
  -- The args go on their own line with no colon: the Account Board reads
  -- the step line above and wants nothing after the activity name.
  -- No Lua patterns here: GrayDR disables them (string.find plain only).
  local shown_args = tostring(value.args or "")
  local colon = string.find(shown_args, ":", 1, true)
  while colon do
    shown_args = string.sub(shown_args, 1, colon - 1) .. " " .. string.sub(shown_args, colon + 1)
    colon = string.find(shown_args, ":", 1, true)
  end
  if dr.match("\\S", shown_args) then
    log("  " .. name .. " runs with args " .. shown_args)
  end
  publish_activity(name, position, "active")
  local context = {
    coordinator = "master-train", arguments = value.args or "",
    room = value.room, position = position,
  }
  -- Activity-specific YAML options pass through untouched. Adding a new
  -- option is a Lua/data change, not an engine or frontend ABI change.
  for key, item in pairs(value) do
    if key ~= "activity" and key ~= "before" and key ~= "after" then
      context[key] = item
    end
  end
  for key, item in pairs(extra or {}) do context[key] = item end
  if position ~= "main" and value.room ~= nil
      and tostring(value.room) ~= "" then
    local room, source = dr.activity_support.resolve_room(value.room)
    if not room then
      error(position .. " activity room could not be resolved: "
            .. tostring(source or value.room), 0)
    end
    dr.activity_support.walk(room, position .. " activity room")
  end
  local outcome = validate_outcome(name, dr.activities.run(name, context))
  publish_activity(name, position, "idle")
  -- A handoff usually runs HERE, right after the activity. The hunt
  -- restart decision below needs to know that (live 2026-09-08: Jang's
  -- handoff ran at this checkpoint, the later one found nothing pending,
  -- and the hunt was wrongly not restarted).
  outcome.handoff_performed_after =
    dr.handoff.checkpoint("after " .. name) == true
  return outcome
end

local function control_requested()
  local control = dr.handoff.take_control()
  dr.handoff.checkpoint("Master Train safe boundary")
  return control
end

-- Graceful stop (.gk/.gka 2026-08-30). "boundary" (.gk master-train):
-- the current activity plays out fully, then the plan halts in place —
-- no advance, no extra movement. "full" (.gka): the activity's own
-- checkpoints already cut it short (combat finishes its current kill and
-- returns to its safe room natively); afterwards secure hands and walk
-- to the configured safe room. Failures here are LOUD by user law —
-- never swallowed, never escalated to a hard kill.
local function graceful_requested()
  return dr.graceful_requested and dr.graceful_requested() or nil
end

local function graceful_stow_hand(which)
  local function held()
    return which == "right" and dr.equipment.right_hand()
      or which == "left" and dr.equipment.left_hand() or nil
  end
  if not held() then return true end
  -- The game's own STOW verb is the universal put-away — it handles
  -- items empty_hands gives up on (live 2026-08-30: a staged appraisal
  -- gem pouch). Verdict by hand state, DRCI-style, never by response
  -- text.
  dr.activity_support.command("stow " .. which)
  for _ = 1, 20 do
    if not held() then return true end
    dr.wait_ms(100)
  end
  return not held()
end

local function graceful_wind_down()
  log("graceful stop: securing hands")
  -- The handoff's proven clean_hands recipe VERBATIM: wait out roundtime
  -- BEFORE touching hands — a stow issued during roundtime is eaten by
  -- the game (live 2026-08-30: .gka during an appraise's 8s roundtime
  -- walked to the safe room with the gem pouch still in hand).
  dr.wait_roundtime()
  -- Best effort first (ties tools back to belts); its verdict is known
  -- to be unreliable for arbitrary held items, so the real gate is the
  -- hand-state check below.
  dr.equipment.empty_hands()
  graceful_stow_hand("right")
  graceful_stow_hand("left")
  -- Never walk while holding anything; fail loudly instead.
  local right = dr.equipment.right_hand()
  local left = dr.equipment.left_hand()
  if right or left then
    error("graceful stop: hands still hold "
          .. tostring(right or left) .. "; not moving", 0)
  end
  local safe = dr.activity_support.setting("safe_room", "")
  if safe == nil or tostring(safe) == "" then
    log("graceful stop: no safe_room configured; staying put")
    return
  end
  local room, source = dr.activity_support.resolve_room(safe)
  if not room then
    error("graceful stop: unable to resolve safe room '"
          .. tostring(safe) .. "': " .. tostring(source), 0)
  end
  local ok, why = dr.travel.walk_to(room, "graceful stop safe room")
  if not ok then
    error("graceful stop travel failed: " .. tostring(why), 0)
  end
  log("graceful stop: at safe room " .. tostring(room))
end

local function graceful_halt(state, plan, mode, where)
  log("graceful stop (" .. tostring(mode) .. "): halting " .. where
      .. " at step " .. tostring(state.index) .. "; not advancing")
  -- Latch first: the wind-down itself issues commands and must not trip
  -- the command-boundary checkpoint it is cleaning up after.
  dr.activity_support.latch_graceful()
  -- Both modes wind down (user spec 2026-08-30): hands secured and safe
  -- room reached unless the activity already did it (hunt's native stop
  -- ends stowed at the safe room, so both steps no-op there).
  graceful_wind_down()
  state.status = "stopped"
  state.activity = nil
  save(state)
  report("stopped", state, plan, "", "graceful stop")
  return { ok = true, status = "graceful_stop" }
end

local function advance(state, config)
  state.index = state.index + 1
  state.status = "ready"
  state.last_error = nil
  if state.index <= #config.plan then save(state); return true end
  if config.loop == true then
    state.index = 1
    state.cycle = state.cycle + 1
    save(state)
    -- Loop marker (Brachius 2026-09-28): Log-Status -Loop N reads one loop.
    log(string.format("loop %d starting (%d steps)", state.cycle, #config.plan))
    return true
  end
  state.index = 1
  state.complete = true
  state.status = "complete"
  save(state)
  return false
end

local function first_word(text)
  local capture = dr.captures("^\\s*([^\\s]+)", tostring(text or ""))
  return capture and string.lower(capture[2]) or ""
end

local function workorder_already_trained(row)
  if dr.activities.canonical_name(row.activity) ~= "workorders" then
    return false
  end
  local discipline = first_word(row.args)
  local skill = WORKORDER_SKILLS[discipline]
  if not skill then return false end
  local mindstate = dr.activity_support.mindstate(skill)
  if mindstate < 30 then return false end
  log("skipping " .. discipline .. " workorders because " .. skill
      .. " is " .. mindstate .. "/34")
  return true
end

local function verify_required_gear(row, activity)
  -- Hunt is guarded unconditionally at both combat boundaries.  This field
  -- remains available only to noncombat activities that explicitly request a
  -- set for their own work.
  if activity == "hunt" then return end
  local required = tostring(row.require_gear_set or "")
  if required == "" then return end
  if type(dr.equipment) ~= "table"
      or type(dr.equipment.ensure_combat_gear_set) ~= "function" then
    error("master-train requires gear set '" .. required
          .. "', but GrayDR has not projected the equipment manager yet", 0)
  end
  log("ensuring gear set '" .. required .. "' is worn before activity")
  dr.equipment.ensure_combat_gear_set(required)
end

local function osrel_config()
  local config = select(1, dr.configuration.buff_configuration())
  local ported = PORTED_OSREL_PROFILE[dr.character()] or {}
  local amount = config and (config.osrel_amount
    or dr.activity_support.setting("osrel_amount", ported.amount)) or nil
  local create_om = type(config) == "table" and type(config.sets) == "table"
    and config.sets.create_om or nil
  local has_osrel = false
  if type(create_om) == "table" then
    for _, spell in ipairs(create_om) do
      if type(spell) == "table" and spell.name == "Osrel Meraud" then
        has_osrel = true
        break
      end
    end
  end
  if not has_osrel
      or type(config.sets.buff_om) ~= "table"
      or not tonumber(amount) or tonumber(amount) <= 0 then
    return nil
  end
  config.osrel_amount = tonumber(amount)
  if config.osrel_harness == nil then
    config.osrel_harness = not dr.activity_support.setting(
      "osrel_no_harness", ported.harness ~= true)
  end
  local god = dr.configuration.text(config.osrel_favor_god
    or dr.activity_support.setting("osrel_favor_god", ""))
  if god == "" then
    error("Osrel Meraud is configured, but osrel_favor_god is empty", 0)
  end
  config.osrel_favor_god = god
  return config
end

local function missing_osrel_links(config)
  local active = dr.spells.active()
  local missing = {}
  for _, spell in ipairs(config.sets.buff_om) do
    if not active[spell.name] then missing[#missing + 1] = spell.name end
  end
  return missing
end

local function require_osrel_safe_room(operation)
  local safe_room = dr.activity_support.setting("safe_room", 0)
  if not tonumber(safe_room) or tonumber(safe_room) <= 0 then
    error("a positive safe room is required for " .. operation, 0)
  end
  dr.activity_support.walk(tonumber(safe_room), operation)
end

local function require_osrel_links(config)
  local missing = missing_osrel_links(config)
  if #missing > 0 then
    error("Osrel Meraud is missing link(s): "
          .. table.concat(missing, ", "), 0)
  end
end

local function startup_osrel()
  local config = osrel_config()
  if not config then return end
  local room = dr.field("room") or {}
  local starting_room = tonumber(room.number)
  if not dr.spells.active()["Osrel Meraud"] then
    require_osrel_safe_room("the safe room for Osrel Meraud creation")
  end
  run_activity({ activity = "om" }, "Osrel startup")
  if not dr.spells.active()["Osrel Meraud"] then
    error("Osrel Meraud startup could not activate OM", 0)
  end
  -- This second load is intentional and matches the Lich coordinator: om
  -- loads buff_om when creating the reservoir, then startup restores the set
  -- again so an already-active reservoir cannot retain missing links.
  require_osrel_safe_room("the safe room for Osrel Meraud links")
  run_activity({ activity = "buffs", args = "buff_om" },
               "Osrel startup links")
  require_osrel_links(config)
  if starting_room and starting_room > 0 then
    dr.activity_support.walk(starting_room,
                             "the pre-start room after Osrel Meraud")
  end
  -- The Osrel startup casts ONLY the orb links (Brachius 2026-09-25). The Lich
  -- coordinator ran the default buff set here as well; that put Shield of
  -- Light up out of combat (a shield in the hand when none is worn). The
  -- default set belongs to the buffs steps of the plan and to the hunt.
end

-- The Trader kiosk (Brachius 2026-09-20): up at startup, refreshed between
-- steps when it is close to expiring. Enabled per character in the
-- Studio under Trading Training -> Trader kiosk.
local function kiosk_enabled()
  local raw = dr.settings.get("activities.trading_train")
  return type(raw) == "table" and raw.kiosk_enabled == true
    and dr.activities.exists("kiosk")
end

local function startup_kiosk()
  if not kiosk_enabled() then return end
  local room = dr.field("room") or {}
  local starting_room = tonumber(room.number)
  local outcome = run_activity({ activity = "kiosk", args = "summon" }, "kiosk startup")
  if type(outcome) ~= "table" or outcome.ok ~= true then
    error("kiosk startup could not put the kiosk up: "
          .. tostring(type(outcome) == "table" and (outcome.error or outcome.status) or "no result"), 0)
  end
  if starting_room and starting_room > 0 then
    dr.activity_support.walk(starting_room, "the pre-start room after the kiosk")
  end
end

local function maintain_kiosk(operation)
  if not kiosk_enabled() then return end
  local outcome = run_activity({ activity = "kiosk", args = "maintain" }, operation)
  if type(outcome) ~= "table" or outcome.ok ~= true then
    error("kiosk maintenance failed between master-train steps: "
          .. tostring(type(outcome) == "table" and (outcome.error or outcome.status) or "no result"), 0)
  end
end

local function maintain_osrel(operation)
  local config = osrel_config()
  if not config then return end
  local active = dr.spells.active()
  if not active["Osrel Meraud"] then
    require_osrel_safe_room("the safe room for Osrel Meraud creation")
    run_activity({ activity = "om" }, operation)
    if not dr.spells.active()["Osrel Meraud"] then
      error("Unable to restore Osrel Meraud between master-train steps", 0)
    end
    require_osrel_links(config)
    return
  end
  local missing = missing_osrel_links(config)
  if #missing > 0 then
    require_osrel_safe_room("the safe room for Osrel Meraud links")
    run_activity({ activity = "buffs", args = "buff_om" }, operation)
    require_osrel_links(config)
    return
  end
  if tonumber(active["Osrel Meraud"]) < 90 then
    local ok, why = dr.spells.infuse_om(config.osrel_harness == true,
                                        config.osrel_amount)
    if ok == false then
      error("Osrel Meraud infusion failed: " .. tostring(why), 0)
    end
  end
end

local function hunt_handler(row, outcome, state)
  local reason = tostring(outcome.reason or outcome.status or "default")
  -- Safety invariant: a Hunt skipped because its skills are already trained
  -- must advance Master Train. It may never fall through to a repeating
  -- default handler and create an endless no-op hunt loop.
  if reason == "already_trained" then return false end
  -- Same invariant for a graceful stop: the hunt ended because the user
  -- asked everything to wind down — never re-run it via a default
  -- hunt_again handler. The plan-boundary check right after this halts.
  if reason == "graceful" then return false end
  -- A handoff interrupt never dispatches hunt_results (Ruby raises
  -- RestartCurrentStep before its reason handlers run); the checkpoint
  -- in run_main performs the handoff and the step then restarts whole.
  if reason == "handoff" then return false end
  local handlers = row.hunt_results
  if type(handlers) ~= "table" then return nil end
  local handler = handlers[reason] or handlers.default
  if type(handler) ~= "table" then return nil end
  for _, action in ipairs(handler.actions or handler.scripts or {}) do
    run_activity(action, "hunt-result", {
      tarantula_disabled = state.tarantula_disabled_cycle == state.cycle,
    })
  end
  if handler.quit_game == true then
    dr.send("quit")
    error("hunt result requested emergency logout (" .. reason .. ")", 0)
  end
  return handler.hunt_again == true
end

-- A lag timeout is a game hiccup, not a plan defect: the failed step is
-- abandoned and the plan continues (user directive 2026-08-27).
local function recoverable_failure(failure)
  local text = string.lower(tostring(failure or ""))
  return string.find(text, "timeout", 1, true) ~= nil
      or string.find(text, "timed out", 1, true) ~= nil
      or string.find(text, "no match", 1, true) ~= nil
end

local function run_main(row, name, state)
  while true do
    if name == "hunt" and state.tarantula_disabled_cycle ~= nil
        and state.tarantula_disabled_cycle < state.cycle then
      state.tarantula_disabled_cycle = nil
      save(state)
    end
    verify_required_gear(row, name)
    -- Pass the complete row so per-Hunt and future script-owned options such
    -- as boxes survive the Studio -> Master Train -> activity boundary.
    local outcome = run_activity(row, "main", {
      sacrifice = row.sacrifice == true,
      sacrifice_arcana = row.sacrifice_arcana == true,
      tarantula_disabled = name == "hunt"
        and state.tarantula_disabled_cycle == state.cycle,
    })
    if name == "hunt" and outcome.tarantula_disabled == true
        and state.tarantula_disabled_cycle ~= state.cycle then
      state.tarantula_disabled_cycle = state.cycle
      save(state)
    end
    if not hunt_handler(row, outcome, state) then
      if name == "hunt" then
        -- .gka (user rule 2026-09-01): a graceful stop ENDS the run; it
        -- never starts a pouch handoff. Live on every character: a hunt
        -- wound down by .gka with the pouch count at the threshold walked
        -- to the safe room and then summoned Jang ("Pouch threshold
        -- reached after graceful; handoff requested..."). A handoff already
        -- requested before the .gka still completes at the checkpoint.
        local stop_reason = tostring(outcome.reason or outcome.status
          or "completed hunt")
        if stop_reason == "graceful" or graceful_requested() then
          log("graceful stop: skipping the pouch threshold check")
        else
          dr.handoff.check_threshold_after_completed_hunt(stop_reason)
        end
        local performed = dr.handoff.checkpoint(
          "after completed hunt and result actions") == true
          or outcome.handoff_performed_after == true
          or outcome.handoff_performed == true
        -- Ruby port gap closed 2026-08-31: a hunt stopped FOR a handoff
        -- re-runs in full once the handoff is done (master-train.lic:2396
        -- RestartCurrentStep -> retry). Restart ONLY when the checkpoint
        -- actually PERFORMED an exchange — the reason string alone is
        -- not proof (live 2026-08-31: a stale reason plus this restart
        -- looped all night at 4 laps/second and ended in a crash).
        if tostring(outcome.reason or "") == "handoff" then
          if performed == true then
            outcome.restart_step = true
          else
            log("***WARNING*** hunt reported a handoff stop but no "
              .. "handoff was performed; NOT restarting the step "
              .. "(stale request cleared by the next hunt run)")
          end
        end
      end
      return outcome
    end
    -- Between hunt runs (Brachius 2026-09-21): the pouch check used to run
    -- only when the chain of hunts ended, so a day of "hunt again" runs
    -- never checked once and full pouches piled up. Now every completed
    -- hunt counts: threshold reached -> request -> the handoff happens
    -- right here -> the next hunt starts as the result asked. A graceful
    -- stop still skips it (user rule 2026-09-01).
    if name == "hunt" then
      local stop_reason = tostring(outcome.reason or outcome.status
        or "completed hunt")
      if stop_reason == "graceful" or graceful_requested() then
        log("graceful stop: skipping the pouch threshold check between hunts")
      else
        dr.handoff.check_threshold_after_completed_hunt(stop_reason)
        dr.handoff.checkpoint("between hunt runs")
        -- The kiosk check too (Brachius 2026-09-23): three "hunt again" runs
        -- in a row went 85 minutes without a CONC and the kiosk nearly
        -- lapsed; the between-steps check never sees a re-run.
        maintain_kiosk("kiosk between hunt runs")
      end
    end
    log("hunt result requested another " .. name .. " run")
  end
end

function dr.master_train.status()
  local state = dr.vars.get(STATE_KEY)
  return type(state) == "table" and state or new_state()
end

-- The activity of plan step `index` ("" when the plan cannot be read or
-- the index is off the plan). The status line names the step master-train
-- is ON, never the last one that finished (Brachius 2026-09-23: a halt during
-- ward-train's pouch appraisal read "repair-dropoff").
function dr.master_train.step_name(index)
  local config = dr.master_train.configuration()
  if type(config) ~= "table" or type(config.plan) ~= "table" then return "" end
  local row = config.plan[tonumber(index) or 0]
  if type(row) ~= "table" then return "" end
  return dr.activities.canonical_name(row.activity)
end

function dr.master_train.reset()
  local state = new_state()
  save(state)
  return state
end

function dr.master_train.help()
  return {
    ".master-train run     Resume the saved ordered plan.",
    ".master-train fresh   Start the ordered plan at step 1.",
    ".master-train list    List every configured step and its position.",
    ".master-train <n>     Start at step n, then continue normally.",
    ".master-train status  Show the active or saved position.",
    ".master-train skip    Skip the active step at the next safe boundary.",
    ".master-train handoff-test  Giver-only test using one full or spare pouch.",
    ".master-train automana  Raise each plan trainer's spell mana until it backfires, settle one below, exit.",
    ".master-train automana aug ward  Only the named trainers (aug, ward, utility, sorcery; full names too).",
    ".master-train stop    Stop the active coordinator.",
    ".master-train reset   Reset the saved position to step 1.",
    ".master-train help    Show this help.",
  }
end

function dr.master_train.list()
  local config, config_error = dr.master_train.configuration()
  if not config then error(config_error, 0) end
  validate(config)
  local lines = {}
  for index, row in ipairs(config.plan) do
    local name = dr.activities.canonical_name(row.activity)
    local arguments = tostring(row.args or "")
    lines[#lines + 1] = tostring(index) .. ". " .. name
      .. (arguments ~= "" and " " .. arguments or "")
  end
  return lines
end

-- .master-train automana (Brachius 2026-09-21): for every magic trainer in
-- THIS plan (plan order, each once), run its spell's calibration (lib/59
-- automana_loop) and exit. The plan position is never touched; the
-- character stays where the last trainer left it.
local AUTOMANA_TRAINERS = {
  ["utility-train"] = true, ["aug-train"] = true,
  ["ward-train"] = true, ["sorcery-train"] = true,
}

-- .master-train automana ward / aug sorcery / aug, ward, utility (Brachius
-- 2026-10-13): each word names one trainer by the skill's full name or
-- any start of it three letters or longer. Commas and spaces separate.
local AUTOMANA_WORDS = {
  { skill = "augmentation", trainer = "aug-train" },
  { skill = "warding", trainer = "ward-train" },
  { skill = "utility", trainer = "utility-train" },
  { skill = "sorcery", trainer = "sorcery-train" },
}

local function automana_selection(words)
  local text = string.lower(table.concat(words or {}, " "))
  local comma = string.find(text, ",", 1, true)
  while comma do
    text = string.sub(text, 1, comma - 1) .. " " .. string.sub(text, comma + 1)
    comma = string.find(text, ",", 1, true)
  end
  local chosen, any = {}, false
  local start = 1
  while start <= #text do
    local space = string.find(text, " ", start, true) or (#text + 1)
    local word = string.sub(text, start, space - 1)
    start = space + 1
    if word ~= "" then
      local trainer
      if #word >= 3 then
        for _, entry in ipairs(AUTOMANA_WORDS) do
          if string.sub(entry.skill, 1, #word) == word then trainer = entry.trainer end
        end
      end
      if not trainer then
        error("automana: '" .. word .. "' is not a magic trainer; use augmentation,"
              .. " warding, utility or sorcery (or their first three letters)", 0)
      end
      chosen[trainer] = true
      any = true
    end
  end
  return any and chosen or nil
end

local function automana_summary(results)
  for _, result in ipairs(results) do
    local levels = "prep " .. tostring(result.prep_mana) .. ", cambrinth ["
      .. table.concat(result.cambrinth or {}, ", ") .. "]"
    if result.status == "capped" then
      log("automana: " .. string.upper(tostring(result.spell)) .. " left at "
          .. levels .. " (nothing could go higher)")
    else
      log("automana: " .. string.upper(tostring(result.spell)) .. " settled at "
          .. levels .. " (backfired at prep " .. tostring(result.backfire_prep)
          .. ", cambrinth [" .. table.concat(result.backfire_cambrinth or {}, ", ")
          .. "])")
    end
  end
end

function dr.master_train.automana(words)
  local chosen = automana_selection(words)
  local config, config_error = dr.master_train.configuration()
  if not config then error(config_error, 0) end
  validate(config)
  local trainers, seen = {}, {}
  for _, row in ipairs(config.plan) do
    local name = dr.activities.canonical_name(row.activity)
    if AUTOMANA_TRAINERS[name] and not seen[name]
        and (chosen == nil or chosen[name]) then
      seen[name] = true
      trainers[#trainers + 1] = name
    end
  end
  if chosen then
    for _, entry in ipairs(AUTOMANA_WORDS) do
      if chosen[entry.trainer] and not seen[entry.trainer] then
        error("automana: " .. entry.trainer .. " is not in this character's plan", 0)
      end
    end
  end
  if not dr.items.hands_empty() then
    error("empty both hands before starting master-train automana", 0)
  end
  if #trainers == 0 then
    log("automana: no magic trainer in this plan; nothing to calibrate")
    return { ok = true, status = "automana", results = {} }
  end
  log("automana: calibrating " .. table.concat(trainers, ", ") .. " in plan order")
  local results = {}
  for _, name in ipairs(trainers) do
    log("automana: " .. name)
    local ok, result = pcall(dr.activities.run, name, {
      argv = {}, automana = true, coordinator = "master-train",
    })
    if not ok then
      if dr.activity_support.graceful_stop_error(result) then
        log("automana: graceful stop during " .. name
            .. "; levels saved so far stay")
        automana_summary(results)
        return { ok = true, status = "graceful_stop", results = results }
      end
      error(result, 0)
    end
    if type(result) ~= "table" or result.ok ~= true then
      error("automana: " .. name .. " failed: "
            .. tostring(type(result) == "table" and result.error or result), 0)
    end
    if result.status ~= "calibrated" and result.status ~= "capped" then
      error("automana: " .. name .. " ended with status "
            .. tostring(result.status) .. " instead of a calibration", 0)
    end
    results[#results + 1] = result
  end
  automana_summary(results)
  log("automana: done; " .. #results .. " spell(s) calibrated")
  return { ok = true, status = "automana", results = results }
end

function dr.master_train.run(options)
  options = options or {}
  local config, config_error = dr.master_train.configuration()
  if not config then error(config_error, 0) end
  validate(config)
  local start_index = options.start_index
  if start_index ~= nil and (type(start_index) ~= "number"
      or start_index ~= math.floor(start_index)
      or start_index < 1 or start_index > #config.plan) then
    error("master-train position must be an integer from 1 to "
          .. tostring(#config.plan), 0)
  end
  -- THE RECONNECT LAUNCH (Brachius 2026-09-20, resumechanges.txt): a crafting
  -- record means a work piece was cut short by a drop, a crash or a kill.
  -- Before the hand gate, before the handoff checkpoint, Osrel, the kiosk
  -- or any travel, the owning activity's `resume` entry runs the check
  -- (tools away, piece found, resumed or bundled, record cleared). No
  -- record = today's startup, unchanged. Every start goes through here,
  -- so a relaunch by hand after a crash resumes too.
  local crafting_record = dr.vars.get("craft_in_progress")
  if type(crafting_record) == "table" then
    local owner = tostring(crafting_record.activity or "workorders")
    log("crafting record found (" .. tostring(crafting_record.discipline)
        .. " " .. tostring(crafting_record.piece or crafting_record.noun)
        .. "): running " .. owner .. " resume before startup")
    if not dr.activities.exists(owner) then
      error("FATAL: the crafting record names activity '" .. owner
            .. "', which is not registered", 0)
    end
    run_activity({ activity = owner, args = "resume" }, "crafting resume")
    if type(dr.vars.get("craft_in_progress")) == "table" then
      error("FATAL: the crafting record is still present after " .. owner
            .. " resume; not starting the plan over it", 0)
    end
  end

  if not dr.items.hands_empty() then
    error("empty both hands before starting master-train", 0)
  end

  dr.handoff.checkpoint("Master Train startup")

  -- .gka during startup (Tirax 2026-09-21, the buffs after Osrel): the
  -- startup runs before the step loop, so its graceful marker climbed out
  -- as a plain failure - no hands secured, no safe room, state "failed".
  -- Same handling as a step: catch the marker, wind down, report a
  -- graceful stop. Any other error stays loud.
  local startup_ok, startup_error = pcall(function()
    startup_osrel()
    startup_kiosk()
  end)
  if not startup_ok then
    if dr.activity_support.graceful_stop_error(startup_error) then
      return graceful_halt(load_state(config, false), config.plan,
                           graceful_requested() or "full", "during startup")
    end
    error(startup_error, 0)
  end

  local state = load_state(config, options.fresh == true or start_index ~= nil)
  if start_index ~= nil then state.index = start_index end
  state.complete = nil
  save(state)
  -- Loop marker (Brachius 2026-09-28): one line per loop so Log-Status -Loop N
  -- can read a single loop of the debug log; advance() prints the next ones.
  log(string.format("loop %d starting (%d steps, at step %d)",
                    state.cycle, #config.plan, state.index))

  local restart_streak = 0
  while true do
    local graceful = graceful_requested()
    if graceful then
      return graceful_halt(state, config.plan, graceful, "before next step")
    end
    local row = config.plan[state.index]
    local name = dr.activities.canonical_name(row.activity)
    state.status = "running"
    state.activity = name
    state.last_error = nil
    save(state)
    report("running", state, config.plan, name)

    local skipped = workorder_already_trained(row)
    local restart_step_requested = false
    local hunt_name = hunt_name_of(row)
    local step_ok, step_error = pcall(function()
      if hunt_name ~= nil then
        -- The named hunt's settings apply to everything in this step.
        local activated, why = dr.settings.activate_hunt(hunt_name)
        if activated ~= true then
          error("hunt '" .. hunt_name .. "' could not be selected: "
                .. tostring(why), 0)
        end
        log("hunt '" .. hunt_name .. "': using its settings for this step")
      end
      if not skipped then
        for _, before in ipairs(row.before or {}) do
          run_activity(before, "before")
          if control_requested() == "skip" then skipped = true; break end
        end
      end

      local room_reference = row.room
      if name == "buffs"
          and (room_reference == nil or tostring(room_reference) == "") then
        room_reference = dr.activity_support.setting(
          "activities.buffing_room", "")
      end
      if not skipped and room_reference ~= nil
          and tostring(room_reference) ~= "" then
        local room, room_source = dr.activity_support.resolve_room(room_reference)
        if not room then
          error("unable to resolve room '" .. tostring(room_reference) .. "' for "
                .. name .. ": " .. tostring(room_source), 0)
        end
        log("resolved room '" .. tostring(room_reference) .. "' to "
            .. tostring(room) .. " (" .. tostring(room_source) .. ")")
        local ok, why = dr.travel.walk_to(room, "master-train " .. name)
        if not ok then
          error("unable to reach room " .. room .. " for " .. name
                .. ": " .. tostring(why), 0)
        end
      end

      -- dr.workflow now supplies the replacement lease/message/handoff
      -- mechanism. Activity-specific participants and policy remain unwired at
      -- this safe boundary until those rules are approved together; when wired,
      -- a pending handoff must suppress a requested sacrifice.
      if not skipped then
        local outcome = run_main(row, name, state)
        if outcome and outcome.restart_step == true then
          -- The aborted attempt's after-routines never run (Ruby's
          -- exception skipped them); the retried step runs them fresh.
          restart_step_requested = true
          return
        end
        if VALID_SKIP_STATUS[tostring(outcome.status)] then
          log(name .. " validly skipped (" .. tostring(outcome.status) .. ")")
        end
        if control_requested() == "skip" then skipped = true end
      end

      if not skipped then
        for _, after in ipairs(row.after or {}) do
          run_activity(after, "after")
          if control_requested() == "skip" then skipped = true; break end
        end
      end
    end)
    -- Back to the character's own settings on every exit: normal end,
    -- error, timeout, graceful stop.
    if hunt_name ~= nil and type(dr.settings.deactivate_hunt) == "function" then
      dr.settings.deactivate_hunt()
    end
    if not step_ok then
      if dr.activity_support.graceful_stop_error(step_error) then
        return graceful_halt(state, config.plan,
                             graceful_requested() or "full",
                             "during " .. name)
      end
      if not recoverable_failure(step_error) then error(step_error, 0) end
      log("step " .. state.index .. " (" .. name .. ") hit a timeout: "
          .. tostring(step_error) .. "; abandoning the step and continuing")
      state.last_error = tostring(step_error)
      publish_activity(name, "main", "idle")
      pcall(function() dr.equipment.empty_hands() end)
      skipped = true
    end

    if skipped then log("skipping the rest of step " .. state.index) end
    state.last_activity = name
    state.activity = nil
    local graceful_after = graceful_requested()
    if graceful_after then
      return graceful_halt(state, config.plan, graceful_after,
                           "after " .. name)
    end
    if step_ok and restart_step_requested then
      -- Ruby's `retry`, ported: no advance — the loop re-enters this
      -- same step from the top (before routines, travel, hunt). The
      -- streak cap is the last line of defense against ANY restart
      -- loop (2026-08-31 incident): several real handoffs back to back
      -- are legitimate; more than five without the step ever finishing
      -- is not.
      restart_streak = restart_streak + 1
      if restart_streak > 5 then
        error("master-train restarted the same hunting step "
          .. restart_streak .. " times without completing it; "
          .. "stopping LOUDLY instead of looping", 0)
      end
      log("Restarting the complete hunting step after a pouch handoff.")
    else
      restart_streak = 0
      maintain_osrel("Osrel between steps")
      maintain_kiosk("kiosk between steps")
      if not advance(state, config) then
        report("complete", state, config.plan, "")
        log("plan complete")
        return { ok = true, status = "complete", cycle = state.cycle }
      end
    end
  end
end
