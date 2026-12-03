-- medic-check -- Master Train's embedded Empath patient/plant routine.

local support = dr.activity_support

local PORTED = {
  Alaint = {
    guild = "Empath", room = 2014200, healing_room = 2034108,
    patients = { "Jang", "Brachius", "Tirax", "Dehaka", "Braxa" },
    healing_waggle_set = "medic_check",
    recovery_waggle_set = "medic_recovery",
    plant_waggle_set = "medic_plant", plant_recast_roisaen = 20,
    plant_max_health_score = 250, plant_resume_health_score = 100,
    plant_foc_health_score = 250, plant_min_vitality_percent = 70,
    mana_threshold = 40,
    cast = { cambrinth = "cambrinth prism", cambrinth_cap = 108,
             stored_cambrinth = false,
             cambrinth_invoke_exact_amount = true,
             waggle_force_cambrinth = true },
  },
}

local raw_config = dr.configuration.activity("activities.medic_check", PORTED)
local buff_config = select(1, dr.configuration.buff_configuration())
if not raw_config or not buff_config then
  return { ok = false, status = "not_configured",
           error = "no medic-check configuration for " .. tostring(dr.character()) }
end
if type(buff_config.sets) ~= "table" then
  error("magic.buff_configuration.sets must be a configuration object", 0)
end

local function integer(value, label)
  local result = tonumber(value)
  if result == nil or result % 1 ~= 0 then
    error(label .. " must be an integer", 0)
  end
  return result
end

local patients = {}
if type(raw_config.patients) == "table" then
  for index, value in ipairs(raw_config.patients) do
    local name = dr.configuration.text(value)
    if name == "" then
      error("activities.medic_check.patients[" .. index .. "] cannot be blank", 0)
    end
    patients[#patients + 1] = name
  end
end
if #patients == 0 then
  error("activities.medic_check.patients must be a non-empty ordered list", 0)
end
if type(raw_config.cast) ~= "table" then
  error("activities.medic_check.cast must be a configuration object", 0)
end
-- The plant room is the Healing page's "Empath plant room" (shared with
-- hospital-heal and medic-plant; Brachius 2026-10-11, one field instead of
-- two with the same name). A number or a named room. The old
-- activities.medic_check.room still answers when the shared field is blank.
local function plant_room()
  local text = tostring(support.setting("activities.empath_plant_room", "") or "")
  if dr.match("^\\s*$", text) then
    return integer(raw_config.room, "activities.medic_check.room")
  end
  local room, why = support.resolve_room(text)
  if not room then
    error("Empath plant room '" .. text .. "' does not resolve: " .. tostring(why), 0)
  end
  return room
end
local config = {
  guild = dr.configuration.text(raw_config.guild),
  room = plant_room(),
  safe_room = integer(raw_config.healing_room,
    "activities.medic_check.healing_room"),
  patients = patients,
  healing_set = dr.configuration.text(raw_config.healing_waggle_set),
  recovery_set = dr.configuration.text(raw_config.recovery_waggle_set),
  plant_set = dr.configuration.text(raw_config.plant_waggle_set),
  plant_recast = integer(raw_config.plant_recast_roisaen or 5,
    "activities.medic_check.plant_recast_roisaen"),
  plant_max_score = integer(raw_config.plant_max_health_score or 250,
    "activities.medic_check.plant_max_health_score"),
  plant_resume_score = integer(raw_config.plant_resume_health_score or 100,
    "activities.medic_check.plant_resume_health_score"),
  plant_foc_score = integer(raw_config.plant_foc_health_score or 250,
    "activities.medic_check.plant_foc_health_score"),
  plant_min_vitality = integer(raw_config.plant_min_vitality_percent or 70,
    "activities.medic_check.plant_min_vitality_percent"),
  mana_threshold = integer(raw_config.mana_threshold or 40,
    "activities.medic_check.mana_threshold"),
  cast = dr.configuration.apply_magic_cast_settings(raw_config.cast),
}
if config.guild ~= "Empath" then error("medic-check requires an Empath.", 0) end
if config.room <= 0 or config.safe_room <= 0 then
  error("activities.medic_check rooms must be positive GrayDR room UIDs", 0)
end
if config.healing_set == "" or config.recovery_set == ""
    or config.plant_set == "" then
  error("activities.medic_check waggle set names are required", 0)
end
if config.plant_recast <= 0 or config.plant_max_score <= 0
    or config.plant_resume_score < 0
    or config.plant_resume_score > config.plant_max_score
    or config.plant_foc_score <= 0
    or config.plant_min_vitality < 1 or config.plant_min_vitality > 100
    or config.mana_threshold < 0 or config.mana_threshold > 100 then
  error("activities.medic_check thresholds are outside their allowed ranges", 0)
end

local healing = buff_config.sets[config.healing_set]
local recovery = buff_config.sets[config.recovery_set]
if type(healing) ~= "table" or type(recovery) ~= "table" then
  return { ok = false, status = "not_configured",
           error = "medic-check waggle sets are unavailable" }
end

local pending = nil
local cleaned = false

local function active(name)
  return dr.spells.active()[name] ~= nil
end

local function wait_for_mana(blocking)
  if (tonumber(dr.vital("mana")) or 100) >= config.mana_threshold then
    return true
  end
  if not blocking then return false end
  while (tonumber(dr.vital("mana")) or 100) < config.mana_threshold do
    dr.log("[medic-check] waiting on mana over " .. config.mana_threshold
           .. "; concentration is ignored.")
    dr.wait_ms(5000)
  end
  return true
end

local function cast_pending()
  if not pending then return false end
  local ok, why = dr.spells.cast_prepared(pending, config.cast)
  local name = pending.name
  pending = nil
  if ok then
    dr.wait_ms(500)
    dr.log("[medic-check] Cast " .. name .. " during patient work.")
  else
    dr.log("***WARNING*** medic-check could not cast pending " .. name
           .. ": " .. tostring(why))
  end
  return ok
end

local function start_healing_spell()
  if pending or tostring(dr.prepared_spell() or "") ~= "" then return false end
  if not wait_for_mana(false) then return false end
  local wanted = nil
  for _, name in ipairs({ "Heal", "Regenerate" }) do
    if not active(name) then
      for _, spell in ipairs(healing) do
        if spell.name == name then wanted = spell; break end
      end
    end
    if wanted then break end
  end
  if not wanted then return false end
  local ok, why = dr.spells.prepare_only(wanted, config.cast)
  if not ok then
    dr.log("***WARNING*** medic-check could not prepare " .. wanted.name
           .. ": " .. tostring(why))
    return false
  end
  pending = wanted
  dr.log("[medic-check] Preparing " .. wanted.name
         .. " while continuing patient work.")
  return true
end

local function advance_healing()
  if pending then return cast_pending() end
  return start_healing_spell()
end

local function finish_pending()
  if pending then cast_pending() end
end

local function cast_set(set, force)
  for _, spell in ipairs(set or {}) do
    if force or not active(spell.name) then
      wait_for_mana(true)
      local ok, why = dr.spells.cast(spell, config.cast)
      if not ok then
        error("medic-check could not cast " .. spell.name .. ": "
              .. tostring(why), 0)
      end
    end
  end
end

local function finish_healing_spells()
  finish_pending()
  cast_set(healing, false)
end

local function release_regenerate()
  if not active("Regenerate") then return end
  dr.wait_roundtime()
  dr.wait_prep()
  -- Through the library so the later cyclic sweep knows it is gone.
  dr.spells.release_cyclic("Regenerate")
  dr.log("[medic-check] Released Regenerate after medic check.")
end

-- LOOK ends on its own last line, "Obvious paths:" or "Obvious exits:"
-- (user 2026-09-17, battle-tested): never on a prompt, which a stray
-- refresh can supply before the room has painted.
local function refresh_people()
  dr.command("look", { "(?i)Obvious (paths|exits):" }, { timeout_ms = 12000 })
  dr.wait_ms(500)
end

local function patient_present(name)
  return support.roster_has(tostring((dr.field("room") or {}).players or ""), name)
end

local function patient_injured(health)
  return health and ((tonumber(health.score) or 0) > 0
    or health.poisoned == true or health.diseased == true
    or #(health.parasites or {}) > 0)
end

local function heal_patient(name)
  local transferred = false
  -- The patient can walk off at any step (Brachius 2026-10-04: the plant
  -- heals them and they leave). The game then answers the touch with
  -- "Touch what?" and the take with "What do you want to get?". Neither
  -- is a failure: stop working on this patient and move on.
  local left = false
  while patient_present(name) do
    dr.wait_roundtime()
    local health, why = dr.health.perceive_other(name)
    if why == "absent" then left = true break end
    if not patient_present(name) or not patient_injured(health) then break end
    dr.wait_roundtime()
    -- A TAKE moves the patient's wounds onto this Empath; the healing
    -- step that follows must never be split off by a graceful kill, or
    -- the wind-down walks a wounded Empath to the safe room.
    support.suppress_graceful_checkpoint(true)
    local step_ok, step_error = pcall(function()
      -- Every answer the game gives a take that did its job (Brachius
      -- 2026-09-27/28): a fresh transfer; "already have an active
      -- transfer" while the previous take still runs (the loop re-takes
      -- on purpose to confirm the patient is still here); the transfer
      -- finishing all at once ("You sense that Ratti's ... wounds are
      -- fully healed"); and "is not wounded in that location" when the
      -- last wound closed between the touch and the take. Anything else
      -- stops. (2026-09-28 regression: the last two were missing and
      -- medic-check died on a healed patient.)
      local taken = support.command("take " .. name .. " all", {
        "(?i)^You feel the transfer beginning|already have an active transfer with"
        .. "|^You sense that .* (?:wounds|scars) are fully healed"
        .. "|is not wounded in that location"
        .. "|^What do you want to get",
      })
      if taken.reason ~= "match" then
        error("FATAL: no known answer to 'take " .. name .. " all': "
              .. tostring((taken.lines or {})[#(taken.lines or {})] or taken.reason), 0)
      end
      if dr.match("(?i)^What do you want to get", tostring(taken.match or "")) then
        left = true
        return
      end
      transferred = true
      advance_healing()
    end)
    support.suppress_graceful_checkpoint(false)
    if not step_ok then error(step_error, 0) end
    if left then break end
    dr.wait_ms(2000)
  end
  if left then
    dr.log("[medic-check] " .. name .. " left before the work was done; moving on.")
  elseif patient_present(name) then
    dr.wait_roundtime()
    -- The patient can walk off between the last touch and this whisper
    -- (Brachius 2026-10-04: the plant had already healed him and he left;
    -- the game answered "Whisper what to who?"). Not a failure: there was
    -- nothing left to tell him.
    local told = support.command("whisper " .. name .. " done", {
      "^You whisper to", "^Whisper what to who",
    })
    if told.reason ~= "match" then
      error("FATAL: no known answer to 'whisper " .. name .. " done': "
            .. tostring((told.lines or {})[#(told.lines or {})] or told.reason), 0)
    end
    if dr.match("(?i)^Whisper what to who", tostring(told.match or "")) then
      dr.log("[medic-check] " .. name .. " left before the whisper; moving on.")
    else
      dr.log("[medic-check] " .. name
             .. " has no remaining transferable injuries; moving on.")
    end
  end
  return transferred
end

local function injured(health)
  return health and ((tonumber(health.score) or 0) > 0
    or #(health.bleeders or {}) > 0 or #(health.parasites or {}) > 0
    or #(health.lodged or {}) > 0 or health.poisoned or health.diseased
    or (tonumber(dr.vital("health")) or 100) < 100)
end

local function recover()
  local health = dr.health.check()
  if not injured(health) then return end
  local last = tonumber(dr.vars.get("medic_foc_last_cast"))
  if last and os.time() - last < 60 then
    dr.log("[medic-check] FOC remains on cooldown; running healme.")
    local result = dr.activities.run("healme", { coordinator = "medic-check" })
    if not result.ok then error(result.error or "healme failed", 0) end
    return
  end
  dr.log("[medic-check] Still injured after patient healing; casting FOC.")
  local before = tonumber(health.score) or 0
  cast_set(recovery, false)
  dr.wait_roundtime()
  dr.wait_prep()
  for _ = 1, 6 do
    health = dr.health.check()
    if health and (tonumber(health.score) or 0) < before then
      local saved, why = dr.vars.set("medic_foc_last_cast", os.time())
      if saved ~= true then error("could not save medic FOC cooldown: "
                                  .. tostring(why), 0) end
    end
    if not injured(health) then return end
    dr.wait_ms(5000)
  end
  dr.log("[medic-check] FOC did not finish self-healing; running healme.")
  local result = dr.activities.run("healme", { coordinator = "medic-check" })
  if not result.ok then error(result.error or "healme failed", 0) end
end

dr.activities.set_stop_handler(function()
  if cleaned then return end
  if pending and tostring(dr.prepared_spell() or "") ~= "" then dr.send("cast") end
  if dr.spells.harnessing_enabled() then dr.send("release mana") end
  if active("Regenerate") then dr.send("release regenerate") end
end)

-- One pass over the patient list: LOOK, heal every listed patient in the
-- room. Run on arrival and again after the plant work (Brachius 2026-09-21),
-- so anyone who came for healing while Alaint tended the plant is caught
-- before he leaves the plant room.
local function heal_present_patients(label)
  refresh_people()
  local present = false
  local transferred = false
  for _, name in ipairs(config.patients) do
    if patient_present(name) then
      present = true
      dr.log("[medic-check] Healing patient " .. name .. ".")
      if heal_patient(name) then transferred = true end
      refresh_people()
    end
  end
  if not present then
    dr.log("[medic-check] No configured patients found " .. label
           .. "; skipping patient work.")
  end
  if transferred then finish_healing_spells() end
  return transferred
end

local ok, result = pcall(function()
  support.walk(config.room, "medic-check room")
  local transferred = heal_present_patients("on arrival")

  local plant_args = {
    "room=" .. config.room, "set=" .. config.plant_set,
    "healing-set=" .. config.healing_set,
    "recovery-set=" .. config.recovery_set,
    "recast=" .. config.plant_recast,
    "max-score=" .. config.plant_max_score,
    "resume-score=" .. config.plant_resume_score,
    "foc-score=" .. config.plant_foc_score,
    "min-vitality=" .. config.plant_min_vitality, "keep-regen",
  }
  local plant = dr.activities.run("medic-plant", {
    coordinator = "medic-check", argv = plant_args,
    arguments = table.concat(plant_args, " "),
  })
  if not plant.ok then error(plant.error or "medic-plant failed", 0) end

  if heal_present_patients("after the plant work") then transferred = true end

  if not transferred then
    dr.log("[medic-check] No patient wounds were transferred; skipping recovery.")
    return { ok = true, status = "complete", transferred = false }
  end
  support.walk(config.safe_room, "medic-check recovery room")
  recover()
  return { ok = true, status = "complete", transferred = true }
end)

local pending_ok, pending_error = pcall(finish_pending)
local release_ok, release_error = pcall(release_regenerate)
cleaned = true
if not pending_ok then
  dr.log("***WARNING*** medic-check pending-spell cleanup failed: "
         .. tostring(pending_error))
end
if not release_ok then
  dr.log("***WARNING*** medic-check Regenerate cleanup failed: "
         .. tostring(release_error))
end
if ok then return result end
return { ok = false, status = "failed", error = tostring(result) }
