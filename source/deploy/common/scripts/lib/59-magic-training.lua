-- dr.magic_training -- persistent Utility/Warding/Sorcery mana tuners.
--
-- Observable behavior is ported from the user's custom utility-train.lic,
-- ward-train.lic, and sorcery-train.lic. Lich room ids are converted here to
-- stable DragonRealms room UIDs; gameplay policy and tuning thresholds are
-- unchanged. This Lua data mirrors the currently configured character YAML
-- until Configuration Studio can project training_spells directly.

dr.magic_training = dr.magic_training or {}

local support = dr.activity_support
local NORMAL_CAST_TARGET = 5000
local TESTING_CAST_TARGET = 100
local MINIMUM_MANA = 1

dr_magic_training_config = {
  Alaint = {
    room = 2034108,
    cambrinth = "cambrinth prism", cambrinth_cap = 108,
    stored_cambrinth = false, cambrinth_invoke_exact_amount = true,
    tarantula_noun = "harvester spider",
    spells = {
      Utility = { name = "Heal", abbrev = "heal", mana = 32,
        use_auto_mana = false, symbiosis = true, cambrinth = { 32, 32 } },
      Warding = { name = "Iron Constitution", abbrev = "IC", mana = 31,
        use_auto_mana = false, symbiosis = true, cambrinth = { 31, 31 } },
      Sorcery = { name = "Aura of Tongues", abbrev = "AOT", mana = 16,
        use_auto_mana = false, symbiosis = true, cambrinth = { 17, 17 } },
    },
  },
  Brachius = {
    room = 2030017,
    cambrinth = "belt buckle", cambrinth_cap = 100,
    stored_cambrinth = false, cambrinth_invoke_exact_amount = true,
    tarantula_noun = "harvester spider",
    spells = {
      Utility = { name = "Blend", abbrev = "blend", mana = 30,
        use_auto_mana = false, symbiosis = true, cambrinth = { 30, 30 } },
      Warding = { name = "Essence of Yew", abbrev = "ey", mana = 33,
        use_auto_mana = false, symbiosis = true, cambrinth = { 33, 33 } },
      Sorcery = { name = "Eillie's Cry", abbrev = "ecry", mana = 23,
        use_auto_mana = false, symbiosis = true, cambrinth = { 24, 23 } },
    },
  },
  Braxa = {
    room = 2032019,
    cambrinth = "cambrinth prism", cambrinth_cap = 108,
    stored_cambrinth = false, cambrinth_invoke_exact_amount = true,
    tarantula_noun = "harvester spider",
    spells = {
      Utility = { name = "Divine Armor", abbrev = "DA", mana = 28,
        use_auto_mana = false, symbiosis = true, cambrinth = { 28, 28 } },
      Warding = { name = "Soldier's Prayer", abbrev = "SP", mana = 25,
        use_auto_mana = false, symbiosis = true, cambrinth = { 26, 26 } },
      Sorcery = { name = "Clear Vision", abbrev = "CV", mana = 18,
        use_auto_mana = false, symbiosis = true, cambrinth = { 19, 18 } },
    },
  },
  Jang = {
    room = 2032019,
    cambrinth = "cambrinth prism", cambrinth_cap = 108,
    stored_cambrinth = false, cambrinth_invoke_exact_amount = true,
    tarantula_noun = "harvester spider",
    spells = {
      Utility = { name = "Noumena", abbrev = "nou", mana = 25,
        use_auto_mana = false, symbiosis = true,
        cambrinth = { 25, 25, 25 } },
      Warding = { name = "Nonchalance", abbrev = "non", mana = 22,
        use_auto_mana = false, symbiosis = true,
        cambrinth = { 23, 23, 22 } },
      Sorcery = { name = "Bless", abbrev = "bless", mana = 12,
        use_auto_mana = false, symbiosis = true, cambrinth = { 13 } },
    },
  },
  Tirax = {
    room = 2032019,
    cambrinth = "cambrinth prism", cambrinth_cap = 108,
    stored_cambrinth = false, cambrinth_invoke_exact_amount = true,
    tarantula_noun = "harvester spider",
    spells = {
      Utility = { name = "Mass Rejuvenation", abbrev = "MRE", mana = 16,
        use_auto_mana = false, symbiosis = true,
        cambrinth = { 16, 16, 16, 16 } },
      Warding = { name = "Sanyu Lyba", abbrev = "SL", mana = 30,
        use_auto_mana = false, symbiosis = true, cambrinth = { 55 } },
      Sorcery = { name = "Shadows", abbrev = "shadows", tattoo = true,
        use_auto_mana = false, mana = 30, symbiosis = true,
        cambrinth = { 50 } },
    },
  },
}

local STOP = {}

local function display_number(value)
  local number = tonumber(value)
  if number ~= nil and number == math.floor(number) then
    return string.format("%.0f", number)
  end
  return tostring(value)
end

local function stop_with_message(...)
  error({ marker = STOP, messages = { ... } }, 0)
end

local function deep_copy(value)
  if type(value) ~= "table" then return value end
  local copy = {}
  for key, child in pairs(value) do copy[key] = deep_copy(child) end
  return copy
end

local function tattoo_spell(spell)
  return spell.tattoo == true
end

local function spell_source(spell)
  return tattoo_spell(spell) and "tattoo" or "prepared"
end

local function cambrinth_groups(cambrinth)
  if type(cambrinth) ~= "table" or #cambrinth == 0 then return {} end
  if type(cambrinth[1]) == "table" then return cambrinth end
  return { cambrinth }
end

local function flatten_cambrinth(cambrinth)
  local values = {}
  for _, group in ipairs(cambrinth_groups(cambrinth)) do
    for _, value in ipairs(group) do values[#values + 1] = value end
  end
  return values
end

local function rebuild_cambrinth(template, flat_values)
  if template == nil then return nil end
  local value_index = 0
  local function rebuild(node)
    if type(node) == "table" then
      local result = {}
      for index, child in ipairs(node) do result[index] = rebuild(child) end
      return result
    end
    if type(node) == "number" then
      value_index = value_index + 1
      return flat_values[value_index]
    end
    return node
  end
  local result = rebuild(template)
  if value_index ~= #flat_values then
    error("Cambrinth charge count changed: expected " .. value_index
          .. ", saved " .. #flat_values, 0)
  end
  return result
end

local function configured_cambrinth_items(config)
  local items = {}
  for _, item in ipairs(config.cambrinth_items or {}) do
    if type(item) == "table" and item.name and item.name ~= "" then
      items[#items + 1] = item
    end
  end
  if #items == 0 and type(config.cambrinth) == "string"
      and config.cambrinth ~= "" then
    items[1] = {
      name = config.cambrinth,
      cap = config.cambrinth_cap,
      stored = config.stored_cambrinth,
    }
  end
  return items
end

local function integer(value)
  return type(value) == "number" and value == math.floor(value)
end

local function validate_character_settings(config, spell, skill)
  local supports_tattoo = skill ~= "Warding" and tattoo_spell(spell)
  if not integer(config.room) or config.room <= 0 then
    stop_with_message("Set magic_training_room to a valid GrayDR room number.")
  end

  if not integer(spell.mana) or spell.mana <= 0 then
    if supports_tattoo then
      stop_with_message("For a tattoo, " .. skill
        .. " mana must be the tattoo fixed base mana.")
    end
    stop_with_message(skill
      .. " mana must be a positive integer in training_spells.")
  end

  if spell.use_auto_mana then
    stop_with_message("Set " .. skill .. " use_auto_mana: false.",
      "The persistent tuner, rather than discern, controls the working mana.")
  end

  local groups = cambrinth_groups(spell.cambrinth)
  if #groups == 0 then
    if supports_tattoo then
      stop_with_message("A tattoo spell needs at least one cambrinth charge in "
        .. skill .. ".",
        "The tattoo base mana is fixed, so cambrinth is the only mana the tuner can adjust.")
    end
    return { group_indexes = {}, caps = {}, tattoo = false }
  end

  for _, value in ipairs(flatten_cambrinth(spell.cambrinth)) do
    if not integer(value) or value <= 0 then
      stop_with_message("Every " .. skill
        .. " cambrinth charge must be a positive integer.")
    end
  end

  -- Invoke cambrinth with SPELL (Brachius 2026-10-14) stands in for the exact
  -- amount: the feat's INVOKE <item> SPELL takes no number.
  if config.cambrinth_invoke_exact_amount ~= true and config.invoke_spell ~= true then
    stop_with_message("Add cambrinth_invoke_exact_amount: true to this character configuration.",
      "Exact invocation is required so the tuner controls the mana used.")
  end
  -- Lich's waggle_force_cambrinth is gone (user 2026-09-17): configured
  -- cambrinth is used, full stop. Nobody sets it false; they remove the
  -- cambrinth instead. Its absence had been refusing Draegoth's Warding
  -- and silently skipping every trainer's rock collecting.

  local items = configured_cambrinth_items(config)
  if #items ~= #groups then
    stop_with_message(skill .. " defines " .. #groups
      .. " cambrinth charge group(s), but the configuration defines "
      .. #items .. " cambrinth item(s).",
      "Use a flat cambrinth list for one item, or one nested list per cambrinth item.")
  end

  local caps = {}
  local group_indexes = {}
  for index, group in ipairs(groups) do
    local item = items[index]
    if type(item.name) ~= "string" or item.name == "" then
      stop_with_message("Cambrinth item " .. index .. " has no name.")
    end
    if not integer(item.cap) or item.cap <= 0 then
      stop_with_message("Cambrinth item " .. item.name
        .. " needs a positive integer cap.")
    end
    local total = 0
    for _ = 1, #group do group_indexes[#group_indexes + 1] = index end
    for _, value in ipairs(group) do total = total + value end
    if total > item.cap then
      stop_with_message("Configured charges exceed " .. item.name
        .. "'s cap of " .. item.cap .. ".")
    end
    caps[index] = item.cap
  end

  return { group_indexes = group_indexes, caps = caps,
           tattoo = supports_tattoo }
end

local function state_key(skill)
  if skill == "Utility" then return "utility_train_tuning_state" end
  if skill == "Warding" then return "ward_train_tuning_state" end
  -- aug-train.lic: UserVars.augmentation_train_tuning_state (port 2026-09-10).
  if skill == "Augmentation" then return "augmentation_train_tuning_state" end
  return "sorcery_train_tuning_state"
end

local function legacy_backfire_key(skill)
  if skill == "Utility" then return "utilitybackfire" end
  if skill == "Warding" then return "wardbackfire" end
  if skill == "Augmentation" then return "augmentationbackfire" end
  return "sorcerybackfire"
end

local function initial_spell_state(spell, skill)
  local state = {
    prep_mana = spell.mana,
    cambrinth = flatten_cambrinth(spell.cambrinth),
    mode = "normal", clean_casts = 0,
    lifetime_successful_casts = 0, lifetime_backfires = 0,
    last_adjustment_at = nil, last_adjustment_reason = nil,
    previous_prep_mana = nil, previous_cambrinth = nil,
  }
  if skill ~= "Warding" then state.source = spell_source(spell) end
  return state
end

local function load_all_states(skill, allow_invalid)
  local raw = dr.vars.get(state_key(skill))
  if raw == nil then return { version = 1, spells = {} } end
  if type(raw) ~= "table" or type(raw.spells) ~= "table" then
    if allow_invalid then return { version = 1, spells = {} } end
    stop_with_message(string.lower(skill)
      .. "-train could not read its saved tuning state.",
      "Use ;" .. string.lower(skill)
      .. "-train reset to replace the damaged saved state.")
  end
  raw.version = raw.version or 1
  return raw
end

local function save_all_states(skill, states)
  local ok, why = dr.vars.set(state_key(skill), states)
  if ok ~= true then
    error("could not save " .. string.lower(skill)
          .. " tuning state: " .. tostring(why), 0)
  end
end

local function cambrinth_group_totals(charges, layout)
  local totals = {}
  for index = 1, #layout.caps do totals[index] = 0 end
  for index, value in ipairs(charges) do
    local group = layout.group_indexes[index]
    totals[group] = totals[group] + (tonumber(value) or 0)
  end
  return totals
end

local function validate_saved_state(state, spell, layout, skill)
  if skill ~= "Warding" then
    local expected = spell_source(spell)
    if state.source ~= expected then
      stop_with_message("The saved " .. skill .. " source is "
        .. tostring(state.source) .. ", but the configuration now specifies "
        .. expected .. ".",
        "Run ;" .. string.lower(skill)
        .. "-train reset to intentionally restart tuning from the current configuration.")
    end
    if tattoo_spell(spell) and tonumber(state.prep_mana) ~= spell.mana then
      stop_with_message("The tattoo fixed base mana in the configuration has changed.",
        "Saved base: " .. display_number(state.prep_mana)
        .. "; configured base: " .. spell.mana .. ".",
        "Run ;" .. string.lower(skill)
        .. "-train reset after changing or dialing the tattoo.")
    end
  end

  local configured_count = #flatten_cambrinth(spell.cambrinth)
  local saved = type(state.cambrinth) == "table" and state.cambrinth or {}
  if configured_count ~= #saved then
    stop_with_message("The number of " .. skill
      .. " cambrinth charges in the configuration has changed.",
      "Saved charges: " .. #saved .. "; configured charges: "
      .. configured_count .. ".",
      "Run ;" .. string.lower(skill)
      .. "-train reset to intentionally restart tuning from the configuration.")
  end

  for index, total in ipairs(cambrinth_group_totals(saved, layout)) do
    if total > layout.caps[index] then
      stop_with_message("Saved cambrinth total " .. total .. " exceeds item "
        .. index .. "'s current cap of " .. layout.caps[index] .. ".",
        "Correct the cap or run ;" .. string.lower(skill) .. "-train reset.")
    end
  end
end

local function adjustment_target_index(state, direction, layout)
  local buckets = { tonumber(state.prep_mana) or 0 }
  for _, value in ipairs(state.cambrinth or {}) do
    buckets[#buckets + 1] = tonumber(value) or 0
  end

  local candidates = {}
  if direction > 0 then
    if not layout.tattoo then candidates[#candidates + 1] = 1 end
    local totals = cambrinth_group_totals(state.cambrinth or {}, layout)
    for bucket_index = 2, #buckets do
      local group = layout.group_indexes[bucket_index - 1]
      if totals[group] < layout.caps[group] then
        candidates[#candidates + 1] = bucket_index
      end
    end
  else
    local first = layout.tattoo and 2 or 1
    for index = first, #buckets do candidates[#candidates + 1] = index end
  end
  if #candidates == 0 then return nil end

  local selected = candidates[1]
  for _, index in ipairs(candidates) do
    if direction > 0 then
      if buckets[index] < buckets[selected]
          or (buckets[index] == buckets[selected] and index < selected) then
        selected = index
      end
    elseif buckets[index] > buckets[selected]
        or (buckets[index] == buckets[selected] and index < selected) then
      selected = index
    end
  end
  return selected, buckets
end

local function adjust_mana(state, direction, reason, layout)
  local target, buckets = adjustment_target_index(state, direction, layout)
  if not target then
    if layout.tattoo then
      dr.log("*** Tattoo mana cannot be adjusted further with the configured cambrinth.")
    else
      dr.log("*** No eligible mana bucket is available for adjustment.")
    end
    return false
  end
  if direction < 0 and buckets[target] <= MINIMUM_MANA then
    dr.log("*** Mana cannot be lowered below " .. MINIMUM_MANA .. ".")
    return false
  end

  state.previous_prep_mana = state.prep_mana
  state.previous_cambrinth = deep_copy(state.cambrinth or {})
  buckets[target] = buckets[target] + direction
  state.prep_mana = table.remove(buckets, 1)
  state.cambrinth = buckets
  state.last_adjustment_at = os.date("%Y-%m-%dT%H:%M:%S%z")
  state.last_adjustment_reason = reason
  return true
end

local function current_cast_target(state)
  return state.mode == "testing" and TESTING_CAST_TARGET
    or NORMAL_CAST_TARGET
end

local function list_text(values)
  local text = {}
  for _, value in ipairs(values or {}) do
    text[#text + 1] = display_number(value)
  end
  return "[" .. table.concat(text, ", ") .. "]"
end

local function display_status(spell_key, state, room)
  local target = current_cast_target(state)
  local remaining = math.max(target - (tonumber(state.clean_casts) or 0), 0)
  dr.log("Mana tuner for " .. string.upper(spell_key) .. ":")
  dr.log("  Magic-training room: " .. room)
  if state.source == "tattoo" then
    dr.log("  Tattoo base mana (fixed): " .. display_number(state.prep_mana))
  else
    dr.log("  Preparation mana: " .. display_number(state.prep_mana))
  end
  dr.log("  Cambrinth charges: " .. list_text(state.cambrinth))
  dr.log("  Mode: " .. tostring(state.mode))
  dr.log("  Clean casts in this stage: " .. display_number(state.clean_casts)
    .. " / " .. display_number(target))
  dr.log("  Casts remaining before next increase: " .. display_number(remaining))
  dr.log("  Lifetime successful casts: "
    .. tostring(state.lifetime_successful_casts))
  dr.log("  Lifetime backfires: " .. tostring(state.lifetime_backfires))
  if state.last_adjustment_at then
    dr.log("  Last adjustment: " .. tostring(state.last_adjustment_at)
      .. " (" .. tostring(state.last_adjustment_reason) .. ")")
    dr.log("  Previous mana: prep " .. display_number(state.previous_prep_mana)
      .. ", cambrinth " .. list_text(state.previous_cambrinth))
  else
    dr.log("  Last adjustment: none")
  end
end

local function build_working_spell(base_spell, state, skill)
  local working = deep_copy(base_spell)
  if skill ~= "Warding" and tattoo_spell(base_spell) then
    working.prep = "invoke"
    working.prep_type = nil
    working.abbrev = "tattoo"
    working.mana = nil
    working.omit_mana = true
  else
    working.mana = tonumber(state.prep_mana)
  end
  working.cambrinth = rebuild_cambrinth(
    base_spell.cambrinth, state.cambrinth or {})
  return working
end

local function usage(skill)
  local script = string.lower(skill) .. "-train"
  dr.log(" SCRIPT SUMMARY: Trains " .. skill
    .. " and persistently tunes spell mana from backfire results. ")
  dr.log("  " .. script .. " [status|reset]"
    .. (skill ~= "Sorcery" and " [sacrifice_arcana]" or ""))
end

local function parse_arguments(skill, context)
  local action = nil
  local sacrifice = false
  for _, value in ipairs(support.argv(context)) do
    local lower = string.lower(tostring(value))
    if lower == "status" or lower == "reset" then
      if action then return nil, false, true end
      action = lower
    elseif lower == "sacrifice_arcana" and skill ~= "Sorcery" then
      sacrifice = true
    elseif lower == "help" or lower == "h" or lower == "?" then
      usage(skill)
      return nil, false, true
    else
      dr.log("***INVALID ARGUMENTS DON'T MATCH ANY PATTERN***")
      usage(skill)
      return nil, false, true
    end
  end
  return action, sacrifice, false
end

local function casting_config(config, lifecycle)
  -- Invoke cambrinth with SPELL (magic.training, Brachius 2026-10-14): only
  -- these trainers send INVOKE <item> SPELL, never with an amount.
  local invoke_spell = config.invoke_spell == true
  return {
    cambrinth = config.cambrinth,
    cambrinth_cap = config.cambrinth_cap,
    stored_cambrinth = config.stored_cambrinth,
    cambrinth_items = config.cambrinth_items,
    cambrinth_invoke_exact_amount = not invoke_spell
      and config.cambrinth_invoke_exact_amount or false,
    dedicated_camb_use = invoke_spell and "spell" or config.dedicated_camb_use,
    use_harness_when_arcana_locked = config.use_harness_when_arcana_locked,
    custom_spell_prep = config.custom_spell_prep,
    runestone_storage = config.runestone_storage,
    trash_container = config.trash_container,
    cyclic_no_release = config.cyclic_no_release,
    cast_lifecycle = lifecycle,
  }
end

local function outdoorsmanship_hook(config)
  return function(phase, spell)
    -- Rocks are collected until BOTH Outdoorsmanship and Perception are
    -- done learning (mind locked, or at the rank cap), Brachius 2026-09-30.
    if phase ~= "post-prep"
        or #flatten_cambrinth(spell.cambrinth) == 0
        or (support.learning_done("Outdoorsmanship")
            and support.learning_done("Perception")) then
      return
    end
    -- This hook runs POST-PREP — between prepare/charge and cast. A
    -- graceful kill must not split that pair (it would strand a
    -- prepared spell with charged cambrinth); suppress so the kill
    -- lands at the next training-loop boundary instead.
    support.suppress_graceful_checkpoint(true)
    local hook_ok, hook_error = pcall(function()
      local result = support.command("collect rock practice", { "Roundtime" })
      if result.reason ~= "match" then
        error("collect rock practice failed: " .. tostring(result.reason), 0)
      end
      dr.wait_ms(300)
      dr.wait_roundtime()
    end)
    support.suppress_graceful_checkpoint(false)
    if not hook_ok then error(hook_error, 0) end
  end
end

local function emergency_cleanup(working, config, active_name, state)
  if state.cleaned or state.enabled == false then return end
  local prepared = dr.prepared_spell()
  if working and prepared ~= "" and prepared ~= "None" then
    if #flatten_cambrinth(working.cambrinth) > 0 then
      for _, item in ipairs(configured_cambrinth_items(config)) do
        dr.command("invoke my " .. item.name
          .. (config.invoke_spell == true and " spell" or ""))
      end
    end
    dr.command(working.cast or "cast")
  end
  if dr.spells.harnessing_enabled() then dr.command("release mana") end
  local spec = active_name and dr.spells.find(active_name) or nil
  if active_name and spec and spec.release_after_training then
    local wanted = string.lower(active_name)
    for name in pairs(dr.spells.active()) do
      if string.lower(name) == wanted then
        dr.spells.release(name)
        break
      end
    end
  end
end

-- .master-train automana (Brachius 2026-09-21): the current level is known
-- good, so raise by one FIRST, cast, and repeat until the first backfire;
-- then lower by one, save that, and stop. Raise/lower are the tuner's own
-- spread (adjust_mana). Everything else is the trainer's normal cast:
-- symbiosis, charge count, harness rules, waits, checkpoints. Mind lock is
-- ignored. Nothing can go up (a tattoo spell at its cambrinth cap): leave
-- it where it is and report "capped". The trainer's own re-raise is held
-- off afterwards (mode normal = 5,000 clean casts before it tries again).
local function automana_loop(skill, spell, spell_key, state, states, layout,
                             config, cast_config, runtime)
  local start_prep = state.prep_mana
  local start_cambrinth = deep_copy(state.cambrinth or {})
  dr.log("*** AUTOMANA " .. string.upper(spell_key) .. ": known good at prep "
    .. display_number(start_prep) .. ", cambrinth " .. list_text(start_cambrinth)
    .. "; raising until the first backfire")
  local outcome = nil
  local backfire_prep, backfire_cambrinth = nil, nil
  local raise = true
  local casts = 0
  while outcome == nil do
    support.graceful_checkpoint()
    if raise and not adjust_mana(state, 1, "automana increase", layout) then
      outcome = "capped"
      break
    end
    raise = true
    dr.spells.wait_for_resources(
      config.mana_threshold, config.concentration_threshold)
    local working = build_working_spell(spell, state, skill)
    runtime.working = working
    local cast_ok, cast_reason = dr.spells.cast(working, cast_config)
    casts = casts + 1
    dr.wait_roundtime()
    dr.handoff.checkpoint("after completing an automana " .. skill .. " cast")

    if cast_ok == true then
      state.lifetime_successful_casts =
        (tonumber(state.lifetime_successful_casts) or 0) + 1
      dr.log("*** AUTOMANA " .. string.upper(spell_key) .. ": clean at prep "
        .. display_number(state.prep_mana) .. ", cambrinth "
        .. list_text(state.cambrinth) .. "; raising again")
      -- Saved only once proven: a drop between the raise and the verdict
      -- leaves the last clean level on disk.
      save_all_states(skill, states)
    elseif cast_ok == false
        and dr.match("^BACKFIRE:", tostring(cast_reason or "")) then
      backfire_prep = state.prep_mana
      backfire_cambrinth = deep_copy(state.cambrinth or {})
      state.lifetime_backfires = (tonumber(state.lifetime_backfires) or 0) + 1
      dr.vars.set(legacy_backfire_key(skill), "yes")
      if not adjust_mana(state, -1, "automana backfire decrease", layout) then
        error("automana: " .. spell_key
              .. " backfired but the mana could not be lowered", 0)
      end
      outcome = "calibrated"
    elseif cast_ok == false
        and dr.match("The spell pattern resists the influx of", tostring(cast_reason or "")) then
      -- Same as the trainer: not a backfire, cast again at this level.
      dr.log("*** AUTOMANA " .. string.upper(spell_key)
        .. ": the pattern resisted the mana; casting again at this level")
      raise = false
    else
      error(skill .. " automana cast failed; refusing to retry: "
            .. tostring(cast_reason or "unknown cast failure"), 0)
    end
  end
  state.mode = "normal"
  state.clean_casts = 0
  save_all_states(skill, states)
  if outcome == "capped" then
    dr.log("*** AUTOMANA " .. string.upper(spell_key)
      .. ": nothing can go higher (cambrinth at its cap); left at prep "
      .. display_number(state.prep_mana) .. ", cambrinth "
      .. list_text(state.cambrinth) .. " after " .. casts .. " cast(s)")
  else
    dr.log("*** AUTOMANA " .. string.upper(spell_key) .. ": backfired at prep "
      .. display_number(backfire_prep) .. ", cambrinth "
      .. list_text(backfire_cambrinth) .. "; settled at prep "
      .. display_number(state.prep_mana) .. ", cambrinth "
      .. list_text(state.cambrinth) .. " after " .. casts .. " cast(s)")
  end
  display_status(spell_key, state, config.room)
  return { ok = true, status = outcome, skill = skill, spell = spell_key,
           casts = casts, prep_mana = state.prep_mana,
           cambrinth = deep_copy(state.cambrinth or {}),
           backfire_prep = backfire_prep, backfire_cambrinth = backfire_cambrinth }
end

local function run_training(skill, context, runtime)
  local action, sacrifice, help_only = parse_arguments(skill, context)
  if help_only then return { ok = true, status = "help" } end
  if skill ~= "Sorcery" and context.sacrifice_arcana == true then
    sacrifice = true
  end

  local config = select(1, dr.configuration.magic_training())
  if type(config) ~= "table" then
    stop_with_message("No magic-training configuration was found for "
      .. tostring(dr.character()) .. ".")
  end
  local spell = config.spells and config.spells[skill]
  if type(spell) ~= "table" then
    stop_with_message("No " .. skill
      .. " entry was found under training_spells in this character configuration.")
  end
  local spell_info = dr.spells.info(spell.name)
  if tostring(spell.abbrev or "") == "" then
    spell.abbrev = spell_info.abbrev
  end
  local spell_key = string.lower(tostring(spell.abbrev or ""))
  if spell_key == "" then
    stop_with_message("No abbreviation was found for the configured " .. skill
      .. " spell. Choose a valid full spell name or set Custom abbreviation under Advanced options.")
  end

  -- A caller may name the training room (autofavor away from home,
  -- 2026-09-30); the configured magic_training_room stays the default.
  if context.room ~= nil and context.room ~= "" then config.room = context.room end
  local room, room_error = support.resolve_room(config.room)
  if not room then
    stop_with_message("The " .. skill .. " training room could not be resolved: "
      .. tostring(room_error))
  end
  config.room = room

  local layout = validate_character_settings(config, spell, skill)
  local states = load_all_states(skill, action == "reset")
  if action == "reset" then
    states.spells[spell_key] = initial_spell_state(spell, skill)
    save_all_states(skill, states)
    dr.log("Reset " .. string.upper(spell_key)
      .. " mana tuning to configured values.")
    display_status(spell_key, states.spells[spell_key], config.room)
    return { ok = true, status = "reset" }
  end

  local state = states.spells[spell_key]
  if type(state) ~= "table" then
    state = initial_spell_state(spell, skill)
    states.spells[spell_key] = state
    save_all_states(skill, states)
  end
  if skill ~= "Warding" and state.source == nil then
    state.source = spell_source(spell)
    save_all_states(skill, states)
  end
  validate_saved_state(state, spell, layout, skill)
  if action == "status" then
    display_status(spell_key, state, config.room)
    return { ok = true, status = "status" }
  end

  local skills_ready, why = dr.skills.ensure()
  if not skills_ready then error(tostring(why), 0) end

  -- Every skill's training spell is a candidate; the registry's
  -- release_after_training flag decides (Brachius 2026-09-22). Sorcery used
  -- to be exempt outright, which kept Shadows up for good.
  local active_name = dr.spells.canonical_name(spell.abbrev)
  local working = nil
  runtime.started = true
  runtime.enabled = true
  runtime.cleaned = false
  runtime.config = config
  runtime.spell = spell
  runtime.active_name = active_name
  dr.activities.set_stop_handler(function()
    emergency_cleanup(runtime.working, config, active_name, runtime)
  end)

  if skill == "Warding" and dr.spells.active()["Blend"] then
    dr.log("*** Blend is active; releasing it before Warding training.")
    dr.command("release blend")
  end

  support.walk(config.room, string.lower(skill) .. " training room")

  -- "Release before training" (Brachius 2026-10-09): the listed spells come
  -- down at the start of EVERY trainer when Active Spells shows them, before
  -- the buffs and the first cast (Croflux live: two wards were up and
  -- Ethereal Shield answered "unable to attain coherence due to too many
  -- other spells of the same type"). A listed spell that is not up is
  -- skipped without a command.
  local release_before = config.release_before
  if type(release_before) == "table" and #release_before > 0 then
    local active = dr.spells.active()
    for _, listed in ipairs(release_before) do
      local name = dr.spells.canonical_name(tostring(listed))
      if active[name] ~= nil then
        dr.log("***STATUS*** releasing " .. name .. " before " .. skill
          .. " training (Release before training).")
        dr.spells.release(name)
      end
    end
  end

  -- Buffs before training (Brachius 2026-09-30): the Buff users row for this
  -- trainer (off by default) names the set — Ethereal Fissure and the
  -- other room-mana buffs — cast here in the training room, once, before
  -- the first training cast. Never re-checked mid-run.
  if dr.buffs and dr.buffs.TRAINER_KEYS[skill] then
    local outcome = dr.buffs.run_for(dr.buffs.TRAINER_KEYS[skill])
    if type(outcome) ~= "table" or outcome.ok ~= true then
      error(skill .. " training buffs did not complete: "
        .. tostring(type(outcome) == "table" and outcome.error or outcome), 0)
    end
  end

  -- No knowledge probe before a sorcery run (Brachius 2026-09-29): the first
  -- real prepare already stops hard on "You have no idea how to cast that
  -- spell" (the spell library's fatal lines, 2026-09-17), so Lich's
  -- prepare-and-release check only cost a prepare and a release per run.

  dr.log("Starting " .. string.upper(spell_key) .. " in room " .. config.room
    .. ": prep " .. display_number(state.prep_mana)
    .. ", cambrinth " .. list_text(state.cambrinth)
    .. ", mode " .. tostring(state.mode)
    .. ", count " .. display_number(state.clean_casts)
    .. "/" .. display_number(current_cast_target(state)))

  local lifecycle = outdoorsmanship_hook(config)
  local cast_config = casting_config(config, lifecycle)
  if context.automana == true then
    return automana_loop(skill, spell, spell_key, state, states, layout,
                         config, cast_config, runtime)
  end
  while support.mindstate(skill) < 34 do
    -- Graceful boundary per CAST, not per mind lock (live 2026-08-31:
    -- a .gka cascade waited out Jang's and Tirax's entire ward-train
    -- runs because nothing in this loop passed a checkpoint). Fires
    -- BEFORE any prepare, so nothing is ever in flight; the run
    -- wrapper's cleanup then releases spell/mana/cambrinth as usual.
    support.graceful_checkpoint()
    dr.spells.wait_for_resources(
      config.mana_threshold, config.concentration_threshold)
    working = build_working_spell(spell, state, skill)
    runtime.working = working
    local cast_ok, cast_reason = dr.spells.cast(working, cast_config)
    dr.wait_roundtime()
    dr.handoff.checkpoint("after completing a " .. skill .. " cast")

    if cast_ok == true then
      state.clean_casts = (tonumber(state.clean_casts) or 0) + 1
      state.lifetime_successful_casts =
        (tonumber(state.lifetime_successful_casts) or 0) + 1
      if state.clean_casts >= current_cast_target(state) then
        local old_prep = state.prep_mana
        local old_cambrinth = deep_copy(state.cambrinth or {})
        local reason = state.mode == "testing"
          and "100-cast testing increase" or "5000-cast normal increase"
        if adjust_mana(state, 1, reason, layout) then
          state.clean_casts = 0
          state.mode = "testing"
          dr.log("*** " .. string.upper(spell_key)
            .. " mana increased: prep " .. display_number(old_prep) .. " -> "
            .. display_number(state.prep_mana) .. ", cambrinth "
            .. list_text(old_cambrinth)
            .. " -> " .. list_text(state.cambrinth))
        elseif skill ~= "Warding" then
          state.clean_casts = 0
          state.mode = "normal"
          dr.log("*** Tuning remains in normal mode and will reconsider after 5,000 clean casts.")
        end
      end
      save_all_states(skill, states)
    elseif cast_ok == false
        and dr.match("^BACKFIRE:", tostring(cast_reason or "")) then
      local old_prep = state.prep_mana
      local old_cambrinth = deep_copy(state.cambrinth or {})
      state.lifetime_backfires = (tonumber(state.lifetime_backfires) or 0) + 1
      state.clean_casts = 0
      state.mode = "normal"
      dr.vars.set(legacy_backfire_key(skill), "yes")
      if adjust_mana(state, -1, "backfire decrease", layout) then
        dr.log("*** " .. string.upper(spell_key)
          .. " backfired; mana lowered immediately: prep "
          .. display_number(old_prep)
          .. " -> " .. display_number(state.prep_mana) .. ", cambrinth "
          .. list_text(old_cambrinth) .. " -> " .. list_text(state.cambrinth))
      end
      save_all_states(skill, states)
    elseif cast_ok == false
        and dr.match("The spell pattern resists the influx of", tostring(cast_reason or "")) then
      -- The pattern resisted the mana and the spell is gone (Brachius ECRY
      -- with Avoid symbiosis, live 2026-09-17; cause unknown). Brachius: just
      -- cast again. Not a backfire, so the mana tuning is untouched.
      dr.log("*** " .. string.upper(spell_key) .. " resisted the mana; casting again.")
    else
      error(skill .. " training cast failed; refusing to retry: "
            .. tostring(cast_reason or "unknown cast failure"), 0)
    end
  end

  display_status(spell_key, state, config.room)

  -- Release buff set after (Brachius 2026-09-30): exactly one trainer, chosen
  -- on the Magic page, releases the magic-training buffs when it finishes;
  -- the others leave them up for the next trainer. A magic-training set is
  -- any set whose "Cast before" names one of the four trainers (the set
  -- may be cast by sorcery-train and released after ward-train). Only
  -- spells the Active Spells window shows are released (a fissure never is).
  if tostring(config.release_buffs_after or "") == skill and dr.buffs then
    local buff_config = select(1, dr.configuration.buff_configuration())
    local trainer_keys = {}
    for _, key in pairs(dr.buffs.TRAINER_KEYS) do trainer_keys[key] = true end
    local active = dr.spells.active()
    for set_name, scripts in pairs((buff_config and buff_config.cast_before) or {}) do
      local magic_set = false
      for _, listed in ipairs(type(scripts) == "table" and scripts or {}) do
        if trainer_keys[tostring(listed)] then magic_set = true end
      end
      if magic_set then
        for _, entry in ipairs((buff_config.sets or {})[set_name] or {}) do
          local name = type(entry) == "table" and entry.name or entry
          if type(name) == "string" and active[name] ~= nil then
            -- The spell data's "Release after training" switch decides
            -- WHICH spells go; this setting only decides WHICH trainer
            -- does it (Brachius 2026-10-07: Draegoth's Shadowling, marked
            -- keep, was released with the rest of the set).
            local spec = dr.spells.find(name)
            if spec and spec.release_after_training then
              dr.log("***STATUS*** " .. skill .. " training done; releasing " .. name
                .. " from the '" .. set_name .. "' set.")
              dr.spells.release(name)
            else
              dr.log("***STATUS*** " .. skill .. " training done; keeping " .. name
                .. " up (not marked 'Release after training').")
            end
          end
        end
      end
    end
  end

  local sacrificed = false
  if sacrifice then
    dr.log("***STATUS*** " .. skill
      .. " is mind locked; attempting Arcana Tarantula sacrifice.")
    local outcome = dr.tarantula.run_workflow(string.lower(skill) .. "-train", {
      noun = config.tarantula_noun,
    })
    if outcome.ok then
      sacrificed = true
      dr.log("***STATUS*** Sacrificed "
        .. tostring(outcome.mindstate_before or 34)
        .. "/34 Arcana after " .. skill .. " training.")
    else
      local detail = tostring(outcome.error or outcome.text
        or outcome.minutes_remaining or "")
      local warning = "Tarantula could not sacrifice Arcana: "
        .. tostring(outcome.status) .. (detail ~= "" and " " .. detail or "")
      dr.log("***WARNING*** " .. warning)
      dr.log("***MASTER-TRAIN-TARANTULA-SKIP*** " .. warning)
    end
  end
  return { ok = true, status = "complete", skill = skill,
           spell = spell_key, sacrificed = sacrificed,
           mindstate = support.mindstate(skill) }
end

function dr.magic_training.run(skill, context)
  local runtime = { started = false, enabled = false, cleaned = false }
  local original_cleanup = dr.spells.cleanup_training
  local ok, result = pcall(run_training, skill, context or {}, runtime)

  -- run_training installs the precise cleanup state in its stop handler. For
  -- ordinary completion/error, reconstruct the current spell/state and run the
  -- same yielding cleanup here. Status/reset/help return before any preparation.
  if runtime.started and runtime.enabled then
    local cleaned, cleanup_error = pcall(original_cleanup, runtime.working,
      casting_config(runtime.config, nil), runtime.active_name)
    runtime.cleaned = true
    if not cleaned then
      dr.log("***WARNING*** Magic cleanup could not release all spell state: "
        .. tostring(cleanup_error))
    end
  end

  if ok then return result end
  if type(result) == "table" and result.marker == STOP then
    for _, message in ipairs(result.messages or {}) do dr.log("*** " .. message) end
    return { ok = true, status = "stopped" }
  end
  -- Campaign convention (2026-08-31): a graceful kill re-raises the
  -- marker AFTER cleanup so the coordinator halts as a graceful stop
  -- instead of logging a spurious step failure.
  if support.graceful_stop_error(result) then error(result, 0) end
  return { ok = false, status = "failed", error = tostring(result) }
end
