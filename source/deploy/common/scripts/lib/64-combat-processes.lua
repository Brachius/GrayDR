-- dr.combat_processes — the combat-trainer per-tick processes.
-- Port of combat-trainer.lic process classes (2026-08-19 combat port),
-- one process per sitting. This file accumulates them; currently:
--   SetupProcess (.lic 17-446), AttackProcess, SafetyProcess,
--   LootProcess (.lic 448-1328).
--
-- FIDELITY CONTRACT: same rules as 62-equipment/63-combat-state — branch
-- for branch in source order; classification re-matches bput's returned
-- substring; Ruby String arms carry (?i) and String case arms are ==;
-- simplicity is intentional (no invented guards/retries/timeouts).
-- ct_safe_eval (.lic 10-15, Ruby eval of YAML conditional strings) is NOT
-- here: the native design for YAML conditionals is a SpellProcess/config
-- sitting decision (PORT FLAG in ct-ledger top-level section).
--
-- Seams (same as 63): dr.combat_arcana (parse_regalia/shatter_regalia —
-- regalia cycling is dormant for the roster), dr.summoning, dr.moonmagic.
-- Flags go through dr.combat_state.flags; 'last-stance' and
-- 'ct-regalia-expired' are registered by the orchestrator module (the
-- verbatim registrations are in the KB combat-port-contracts §C).
--
-- Load order: after 63-combat-state.

dr.combat_processes = dr.combat_processes or {}
local processes = dr.combat_processes

local equipment = dr.equipment
local combat_state = dr.combat_state
local flags = dr.combat_state.flags

local function debug_enabled()
  return dr.combat_processes.debug == true or dr.combat_state.debug == true
end

local function debug(text)
  local line = "[combat-processes] " .. text
  dr.combat_state.debug_log(line)
  if debug_enabled() then dr.log(line) end
end

local function message(text)
  dr.log(text)
end

-- The one door (lib/05-command-door.lua). With arms: the caller's own
-- patterns, the matched SUBSTRING back, '' on timeout (DRC.bput's
-- contract, chunked under the engine cap). Without arms: a registry
-- send — data/command-messages.yaml supplies the answers and a missing
-- one is a FATAL stop.
local function exchange(command, arms, opts)
  opts = opts or {}
  dr.spells.hold_for_autocast()
  if arms == nil then
    local result = dr.command(command)
    return result.match or ""
end
dr.wait_roundtime()
local result = dr.command(command, arms, {
  scope = "line", case_insensitive = true, complete_on_prompt = false,
  timeout_ms = math.floor((opts.timeout_seconds or 15) * 1000 + 0.5),
})
if result.reason == "match" then
  return result.match or ""
elseif result.reason == "timeout" and not opts.suppress_no_match then
  dr.log("No match was found after " .. tostring(opts.timeout_seconds or 15)
         .. " seconds for command '" .. command .. "'")
elseif result.reason == "blocked" then
  error("FATAL: '" .. command .. "' " .. tostring(result.error), 0)
end
return ""
end

local function setting(key)
  local canonical = {
    cambrinth = "magic.cambrinth",
    cambrinth_cap = "magic.cambrinth_cap",
    cambrinth_invoke_exact_amount = "magic.cambrinth_invoke_exact_amount",
  }
  -- The Magic page's cambrinth fields are the only ones (Brachius 2026-10-04:
  -- the old top-level copies were duplicates and are gone).
  local source = canonical[key] or key
  -- One reader (63): a value the running GrayDR rejects is a hard stop.
  local value = combat_state.read_setting(source)
  -- Diagnostic (live 2026-08-23: "invoke my table: 0x..." reached the
  -- game): name any table read where a scalar casting setting is expected.
  if type(value) == "table" and canonical[key] ~= nil then
    local parts = {}
    for k, v in pairs(value) do
      parts[#parts + 1] = tostring(k) .. "=" .. tostring(v)
      if #parts >= 8 then break end
    end
    dr.log("***WARNING*** [combat] setting('" .. key .. "' via '" .. source
           .. "') returned a table {" .. table.concat(parts, ", ") .. "}")
  end
  return value
end

local function inspect(value, depth)
  depth = depth or 0
  if depth > 3 then return "..." end
  if type(value) ~= "table" then return tostring(value) end
  local parts = {}
  if #value > 0 then
    for index = 1, #value do
      local entry = value[index]
      if type(entry) == "string" then
        parts[#parts + 1] = '"' .. entry .. '"'
      else
        parts[#parts + 1] = inspect(entry, depth + 1)
      end
    end
    return "[" .. table.concat(parts, ", ") .. "]"
  end
  for key, entry in pairs(value) do
    parts[#parts + 1] = '"' .. tostring(key) .. '"=>' .. inspect(entry, depth + 1)
  end
  return "{" .. table.concat(parts, ", ") .. "}"
end

local function dbg(label, value)
  if debug_enabled() then debug(label .. inspect(value)) end
end

local function arcana()
  if dr.combat_arcana == nil then
    error("combat-processes: dr.combat_arcana is not loaded — built at the"
          .. " SpellProcess sitting", 0)
  end
  return dr.combat_arcana
end

local function array_includes(list, value)
  for _, entry in ipairs(list or {}) do
    if entry == value then return true end
  end
  return false
end

-- (live-caught 2026-08-19: flatten had 12 call sites and match_any 10,
-- both with zero definitions in this file — their first callers sit on
-- live-only paths (Slings ammo load / bonded-weapon retrieve), so every
-- constructor probe and audit missed them. The static helper scan in
-- the KB failure ledger now guards this class.)
local function match_any(patterns, text)
  if text == nil or text == "" then return false end
  for _, pattern in ipairs(patterns or {}) do
    if dr.match(pattern, text) then return true end
  end
  return false
end

local function flatten(...)
  local arms = {}
  for _, family in ipairs({ ... }) do
    if type(family) == "table" then
      for _, pattern in ipairs(family) do arms[#arms + 1] = pattern end
    else
      arms[#arms + 1] = family
    end
  end
  return arms
end

local function map_keys(map)
  local keys = {}
  for key in pairs(map or {}) do keys[#keys + 1] = key end
  return keys
end

---------------------------------------------------------------------------
-- SetupProcess (.lic 17-446).
---------------------------------------------------------------------------

local SetupProcess = {}
SetupProcess.__index = SetupProcess
processes.SetupProcess = SetupProcess

function processes.new_setup()
  local self = setmetatable({}, SetupProcess)
  debug("New SetupProcess")

  self.stance_override = setting("stance_override")
  dbg("  @stance_override: ", self.stance_override)
  self.priority_defense = setting("priority_defense")
  dbg("  @priority_defense: ", self.priority_defense)
  self.priority_weapons = setting("priority_weapons")
  dbg("  @priority_weapons: ", self.priority_weapons)
  self.cycle_armors = setting("cycle_armors")
  dbg("  @cycle_armors: ", self.cycle_armors)
  self.cycle_armors_time = tonumber(setting("cycle_armors_time"))
  dbg("  @cycle_armors_time: ", self.cycle_armors_time)
  -- field named apart from the armor_hysteresis() method (Lua single
  -- namespace; Ruby @armor_hysteresis vs armor_hysteresis? did not clash)
  self.armor_hysteresis_setting = setting("cycle_armors_hysteresis")
  dbg("  @armor_hysteresis: ", self.armor_hysteresis_setting)
  -- Time.now - @cycle_armors_time: first swap is allowed immediately.
  -- A nil cycle_armors_time crashes here exactly as Ruby's Time - nil
  -- would (base.yaml supplies the default; config-migration sitting).
  self.last_cycle_time = os.time() - self.cycle_armors_time
  self.combat_training_abilities_target =
    tonumber(setting("combat_training_abilities_target")) or 0
  dbg("  @combat_training_abilities_target: ", self.combat_training_abilities_target)
  self.cycle_regalia = setting("cycle_armors_regalia")
  dbg("  @cycle_regalia: ", self.cycle_regalia)
  self.default_armor = setting("default_armor_type")
  dbg("  @default_armor: ", self.default_armor)
  self.ignore_weapon_mindstate = setting("combat_trainer_ignore_weapon_mindstate")
  dbg("  @ignore_weapon_mindstate: ", self.ignore_weapon_mindstate)
  self.gearsets = setting("gear_sets")

  self.offhand_trainables = setting("combat_trainer_offhand_trainables")
  dbg("  @offhand_trainables: ", self.offhand_trainables)

  self:validate_regalia()
  return self
end

function SetupProcess:execute(game_state)
  dr.wait_roundtime()
  if game_state:done_cleaning_up() then return true end

  if game_state:stowing() then
    debug("SetupProcess::clean_up")
    equipment.retreat()
    if game_state:summoned_info(game_state:weapon_skill()) then
      if combat_state.moon_mage() then
        if dr.moonmagic == nil then
          error("combat-processes: dr.moonmagic (DRCMM) is not ported", 0)
        end
        dr.moonmagic.wear_moon_weapon()
      else
        if dr.summoning == nil then
          error("combat-processes: dr.summoning (DRCS) is not ported", 0)
        end
        dr.summoning.break_summoned_weapon(game_state:weapon_name())
      end
    else
      equipment.stow_weapon(game_state:weapon_name())
      game_state:sheath_whirlwind_offhand()
    end
    game_state:next_clean_up_step()
    return true
  end

  local was_retreating = game_state:is_retreating()
  game_state:update_room_npcs()
  if game_state:is_dancing() then
    game_state:dance()
  elseif game_state:is_retreating() then
    self:determine_next_to_train(game_state, game_state:retreat_weapons(), false)
  else
    self:determine_next_to_train(game_state, game_state:weapon_training(),
                                 was_retreating)
  end

  if game_state.parrying then
    -- Keep a weapon in hand to parry with while stanced to parry.
    self:check_stance(game_state)
    self:check_weapon(game_state)
  else
    -- Weapon first so the chosen stance respects weapon-stance overrides.
    self:check_weapon(game_state)
    self:check_stance(game_state)
  end

  if self.cycle_regalia then
    self:check_regalia_swap(game_state)
  else
    self:check_armor_swap(game_state)
  end
  return false
end

function SetupProcess:armor_hysteresis(game_state)
  if not self.armor_hysteresis_setting then return false end
  for _, skill in ipairs(map_keys(self.cycle_armors)) do
    if combat_state.skill_xp(skill) < 25 then return false end
  end

  local all_swap_pieces = {}
  for _, pieces in pairs(self.cycle_armors or {}) do
    for _, piece in ipairs(pieces) do
      all_swap_pieces[#all_swap_pieces + 1] = piece
    end
  end
  local all_above = true
  for _, skill in ipairs(map_keys(self.cycle_armors)) do
    if not (combat_state.skill_xp(skill) > 32) then all_above = false end
  end
  if all_above then
    if self.last_worn_type ~= self.default_armor
        and self.cycle_armors[self.default_armor] ~= nil then
      game_state:sheath_whirlwind_offhand()
      for _, item in ipairs(equipment.worn_items(all_swap_pieces)) do
        equipment.remove_item(item)
      end
      equipment.wear_items(equipment.desc_to_items(self.cycle_armors[self.default_armor]))
      self.last_worn_type = self.default_armor
      game_state:wield_whirlwind_offhand()
    end
  end
  return true
end

-- The .lic reads the same @armor_hysteresis setting for both armor and
-- regalia hysteresis.
function SetupProcess:regalia_hysteresis(game_state)
  if not self.armor_hysteresis_setting then return false end
  -- Override hysteresis if regalia is about to expire.
  local any_low = false
  for _, skill in ipairs(self.cycle_regalia or {}) do
    if combat_state.skill_xp(skill) < 22 then any_low = true end
  end
  if any_low or game_state.last_regalia_type == nil
      or flags.active("ct-regalia-expired") then
    return false
  end

  local all_above = true
  for _, skill in ipairs(self.cycle_regalia or {}) do
    if not (combat_state.skill_xp(skill) > 24) then all_above = false end
  end
  if all_above and game_state.last_regalia_type ~= self.default_armor then
    if os.time() - self.last_cycle_time < self.cycle_armors_time then
      return false
    end
    if array_includes(self.cycle_regalia, self.default_armor) then
      game_state.swap_regalia_type = self.default_armor
    else
      -- No default type declared: go by the highest rank.
      local best, best_rank = nil, -1
      for _, skill in ipairs(self.cycle_regalia or {}) do
        local rank = combat_state.skill_rank(skill)
        if rank > best_rank then best, best_rank = skill, rank end
      end
      game_state.swap_regalia_type = best
    end
  end
  return true
end

function SetupProcess:check_armor_swap(game_state)
  if self:armor_hysteresis(game_state) then return end
  if os.time() - self.last_cycle_time < self.cycle_armors_time then return end
  if game_state.loaded then return end

  local armor_types = map_keys(self.cycle_armors)
  local next_armor_type = game_state:sort_by_rate_then_rank(armor_types)[1]
  if next_armor_type == self.last_worn_type then return end
  if combat_state.skill_xp(next_armor_type) >= self.combat_training_abilities_target then
    return
  end

  self.last_cycle_time = os.time()

  game_state:sheath_whirlwind_offhand()

  if self.last_worn_type then
    for _, item in ipairs(equipment.desc_to_items(self.cycle_armors[self.last_worn_type])) do
      equipment.remove_item(item)
    end
  else
    local all_swap_pieces = {}
    for _, pieces in pairs(self.cycle_armors or {}) do
      for _, piece in ipairs(pieces) do
        all_swap_pieces[#all_swap_pieces + 1] = piece
      end
    end
    for _, item in ipairs(equipment.worn_items(all_swap_pieces)) do
      equipment.remove_item(item)
    end
  end

  equipment.wear_items(equipment.desc_to_items(self.cycle_armors[next_armor_type]))

  self.last_worn_type = next_armor_type

  game_state:wield_whirlwind_offhand()
end

function SetupProcess:check_regalia_swap(game_state)
  if self:regalia_hysteresis(game_state) then return end
  if os.time() - self.last_cycle_time < self.cycle_armors_time
      and not flags.active("ct-regalia-expired") then
    return
  end

  -- If CT is done with regalia (usually starlight depleted), wait for
  -- natural expiry then close it down.
  if game_state.regalia_cancel then
    if flags.active("ct-regalia-expired") then
      self:regalia_shutdown(game_state)
    end
    return
  end
  local armor_types = self.cycle_regalia
  local next_armor_type = game_state:sort_by_rate_then_rank(armor_types)[1]
  if not (flags.active("ct-regalia-expired")
          or next_armor_type ~= self.last_worn_type) then
    return
  end
  if not (flags.active("ct-regalia-expired")
          or game_state.last_regalia_type == nil
          or combat_state.skill_xp(next_armor_type) < self.combat_training_abilities_target) then
    return
  end

  self.last_cycle_time = os.time()
  game_state.swap_regalia_type = next_armor_type -- SpellProcess casts it
end

function SetupProcess:determine_next_to_train(game_state, weapon_training, ending_ranged)
  -- No weapons configured: dance-only mode, one-time warning.
  if weapon_training == nil or next(weapon_training) == nil then
    if not self.no_weapons_warned then
      self.no_weapons_warned = true
      message("*** combat-trainer: No weapons configured in weapon_training.")
      message("*** combat-trainer: Attacks are disabled. Only defensive dance"
              .. " actions (bob/weave/circle) will be used.")
      message("*** combat-trainer: Add entries to weapon_training in your YAML"
              .. " if you want to train weapon skills.")
    end
    return
  end

  if not (game_state:skill_done()
          or weapon_training[game_state:weapon_skill()] == nil
          or ending_ranged) then
    return
  end

  local weapon_count = 0
  for _ in pairs(weapon_training) do weapon_count = weapon_count + 1 end
  local function all_mindlocked()
    for skill in pairs(weapon_training) do
      if combat_state.skill_xp(skill) ~= 34 then return false end
    end
    return true
  end
  local function locked_skills_joined()
    return table.concat(map_keys(weapon_training), ", ")
  end

  -- skip_all_weapon_max_check is a kludge for the transient condition of
  -- blacklisting a skill with all remaining skills at 34.
  if not (self.ignore_weapon_mindstate or game_state.skip_all_weapon_max_check) then
    if all_mindlocked() then
      if game_state:weapon_skill() then
        if not self.all_locked_warned then
          self.all_locked_warned = true
          message("*** combat-trainer: All weapon_training skills mindlocked ("
                  .. weapon_count .. "): " .. locked_skills_joined())
          if weapon_count > 1 then
            message("*** combat-trainer: Set"
                    .. " combat_trainer_ignore_weapon_mindstate: true to cycle"
                    .. " weapons by action count instead.")
          end
        end
        return
      else
        if not self.all_locked_selecting_warned then
          self.all_locked_selecting_warned = true
          message("*** combat-trainer: All weapon_training skills mindlocked ("
                  .. weapon_count .. "): " .. locked_skills_joined())
          message("*** combat-trainer: Selecting initial weapon to begin attacking.")
          if weapon_count > 1 then
            message("*** combat-trainer: Set"
                    .. " combat_trainer_ignore_weapon_mindstate: true to cycle"
                    .. " weapons by action count instead.")
          end
        end
      end
    end
  end

  -- With ignore_weapon_mindstate, notify once when everything hits 34.
  if self.ignore_weapon_mindstate and not self.ignore_mindstate_warned then
    if all_mindlocked() then
      self.ignore_mindstate_warned = true
      message("*** combat-trainer: All weapon_training skills mindlocked ("
              .. weapon_count .. "): " .. locked_skills_joined()
              .. " -- ignore_weapon_mindstate is active.")
      message("*** combat-trainer: Cycling weapons by"
              .. " combat_trainer_action_count only.")
    end
  end
  game_state.skip_all_weapon_max_check = false

  debug("new skill needed for training")

  -- Reset skill_done? counters after the decision to switch.
  game_state:reset_action_count()
  game_state.last_exp = -1
  game_state.last_action_count = 0

  -- Moon mage without a moonblade yet: skip summoned skills this pass.
  if combat_state.moon_mage() and #(game_state.summoned_weapons or {}) > 0 then
    if dr.moonmagic == nil then
      error("combat-processes: dr.moonmagic (DRCMM) is not ported", 0)
    end
    if dr.moonmagic.moon_used_to_summon_weapon() == nil then
      debug("skipping summoned weapons because no moonblade available")
      local filtered = {}
      for skill, weapon in pairs(weapon_training) do
        if game_state:summoned_info(skill) == nil then
          filtered[skill] = weapon
        end
      end
      weapon_training = filtered
    end
  end

  -- Exclude the current skill so a new one is selected.
  local new_weapon_skills = {}
  for skill in pairs(weapon_training) do
    if skill ~= game_state:weapon_skill() then
      new_weapon_skills[#new_weapon_skills + 1] = skill
    end
  end

  local groups = combat_state.groups
  local new_weapon_skill
  -- offhand_trainables + focus mode: preference bows, then mainhand, then
  -- aiming_trainables in mainhand, so aiming skills end up trained
  -- offhand instead of pushing out mainhand-only weapons. Thresholds are
  -- the .lic's magic number 30.
  if self.offhand_trainables and game_state.focus_threshold_active then
    local mainhand_skills = {}
    for _, skill in ipairs(groups.melee_skills) do mainhand_skills[#mainhand_skills + 1] = skill end
    for _, skill in ipairs(groups.thrown_skills) do mainhand_skills[#mainhand_skills + 1] = skill end
    for _, skill in ipairs(groups.martial_skills) do mainhand_skills[#mainhand_skills + 1] = skill end
    mainhand_skills = combat_state.array_minus(mainhand_skills, game_state.aiming_trainables)
    local offhand_skills = {}
    for _, skill in ipairs(game_state.aiming_trainables) do offhand_skills[#offhand_skills + 1] = skill end
    offhand_skills[#offhand_skills + 1] = "Offhand Weapon"

    local bow_selection_pool, mainhand_selection_pool, offhand_selection_pool = {}, {}, {}
    for _, skill in ipairs(new_weapon_skills) do
      local xp = combat_state.skill_xp(skill)
      if array_includes(groups.aim_skills, skill) and xp < 30 then
        bow_selection_pool[#bow_selection_pool + 1] = skill
      end
      if array_includes(mainhand_skills, skill) and xp < 30 then
        mainhand_selection_pool[#mainhand_selection_pool + 1] = skill
      end
      if array_includes(offhand_skills, skill) and xp < 30 then
        offhand_selection_pool[#offhand_selection_pool + 1] = skill
      end
    end

    dbg("bow_selection_pool ", bow_selection_pool)
    dbg("mainhand_selection_pool ", mainhand_selection_pool)
    dbg("offhand_selection_pool ", offhand_selection_pool)

    if #bow_selection_pool > 0 then
      new_weapon_skill = game_state:sort_by_rate_then_rank(bow_selection_pool)[1]
    elseif #mainhand_selection_pool > 0 then
      new_weapon_skill = game_state:sort_by_rate_then_rank(mainhand_selection_pool)[1]
    elseif #offhand_selection_pool > 0 then
      new_weapon_skill = game_state:sort_by_rate_then_rank(offhand_selection_pool)[1]
    else
      new_weapon_skill =
        game_state:sort_by_rate_then_rank(new_weapon_skills, self.priority_weapons)[1]
    end
  else
    new_weapon_skill =
      game_state:sort_by_rate_then_rank(new_weapon_skills, self.priority_weapons)[1]
  end

  -- Update weapon skill to train next, if a new one was chosen.
  if new_weapon_skill then game_state:update_weapon_info(new_weapon_skill) end
  game_state:update_target_weapon_skill()
end

-- 'last-stance' flag: dr.watch does not expose named captures, so the
-- four numbers are re-extracted from the matched text (the registered
-- pattern's full match spans all of them — KB contracts §C).
local LAST_STANCE_EXTRACT = "Setting your Evasion stance to (\\d+)%,.*"
  .. "your Parry stance to (\\d+)%,.*your Shield stance to (\\d+)%"
  .. ".*?You have (\\d+) stance points left"

function SetupProcess:last_stance()
  local zeros = { EVASION = 0, PARRY = 0, SHIELD = 0, SPARE = 0 }
  local ok, result = pcall(dr.watch.get, "last-stance")
  if not ok or type(result) ~= "table" or result.reason ~= "match"
      or result.match == nil then
    return zeros
  end
  local capture = dr.captures(LAST_STANCE_EXTRACT, tostring(result.match))
  if capture == nil then return zeros end
  return {
    EVASION = tonumber(capture[2]) or 0,
    PARRY = tonumber(capture[3]) or 0,
    SHIELD = tonumber(capture[4]) or 0,
    SPARE = tonumber(capture[5]) or 0,
  }
end

local function build_stance_string(vals)
  return "stance set " .. vals.EVASION .. " " .. vals.PARRY .. " " .. vals.SHIELD
end

function SetupProcess:check_stance(game_state, override)
  if self.override_done and not game_state.reset_stance then return end

  if self.stance_override then
    game_state.reset_stance = false
    dr.wait_roundtime()
    exchange("stance set " .. tostring(self.stance_override), { "(?i)Setting your" })
    self.override_done = true
    return
  end
  local vals = { EVASION = 0, PARRY = 0, SHIELD = 0, SPARE = 0 }
  local skill_map = { ["Parry Ability"] = "Parry", ["Shield Usage"] = "Shield" }
  local previous = self:last_stance()
  local points = override
    or (previous.EVASION + previous.PARRY + previous.SHIELD + previous.SPARE)

  local priority
  if game_state:current_weapon_stance() then
    if game_state:strict_weapon_stance() then
      -- Strict adherence to the configured weapon stance.
      priority = game_state:current_weapon_stance()
    else
      -- First two stances dynamically prioritized, last kept last.
      local stance = game_state:current_weapon_stance()
      priority = game_state:sort_by_rate_then_rank({ stance[1], stance[2] })
      priority[#priority + 1] = stance[#stance]
    end
  elseif self.priority_defense then
    -- Preferred defense always 100%.
    local rest = combat_state.array_minus(
      { "Evasion", "Parry Ability", "Shield Usage" }, { self.priority_defense })
    priority = { self.priority_defense }
    for _, skill in ipairs(game_state:sort_by_rate_then_rank(rest)) do
      priority[#priority + 1] = skill
    end
  else
    -- Dynamically prioritize the lowest learning rates/ranks.
    priority = game_state:sort_by_rate_then_rank(
      { "Evasion", "Parry Ability", "Shield Usage" })
  end

  local parry_index = nil
  for index, skill in ipairs(priority) do
    if skill == "Parry Ability" then parry_index = index end
  end
  game_state.parrying = parry_index ~= nil and parry_index <= 2

  for _, skill in ipairs(priority) do
    local key = skill_map[skill] or skill
    key = string.upper(key)
    if points >= 100 then vals[key] = 100 else vals[key] = points end
    points = points - vals[key]
  end

  if vals.EVASION == previous.EVASION and vals.PARRY == previous.PARRY
      and vals.SHIELD == previous.SHIELD and vals.SPARE == previous.SPARE then
    return
  end
  local response = exchange(build_stance_string(vals), {
    "(?i)Setting your Evasion stance to",
    "(?i)is above your maximum number of points \\(\\d+",
  })
  local capped = dr.captures("maximum number of points \\((\\d+)", response)
  if capped == nil then return end
  return self:check_stance(game_state, tonumber(capped[2]))
end

function SetupProcess:check_weapon(game_state)
  if self.last_seen_weapon_skill == game_state:weapon_skill() then return end

  self.last_seen_weapon_skill = game_state:weapon_skill()

  debug("checking weapons as " .. tostring(game_state.last_weapon_skill)
        .. "!=" .. tostring(game_state:weapon_skill()))

  local last_summoned = game_state:summoned_info(game_state.last_weapon_skill)
  local next_summoned = game_state:summoned_info(game_state:weapon_skill())

  -- Clean up the previous weapon.
  if not last_summoned then
    equipment.stow_weapon(game_state:last_weapon_name())
    game_state:sheath_whirlwind_offhand()
  elseif not next_summoned and not combat_state.moon_mage() then
    if dr.summoning == nil then
      error("combat-processes: dr.summoning (DRCS) is not ported", 0)
    end
    dr.summoning.break_summoned_weapon(game_state:last_weapon_name())
  elseif not next_summoned and combat_state.moon_mage() then
    if dr.moonmagic == nil then
      error("combat-processes: dr.moonmagic (DRCMM) is not ported", 0)
    end
    dr.moonmagic.wear_moon_weapon()
  end

  -- Reset weapon-specific state (e.g. a "loaded" flag from a prior
  -- ranged weapon must not leak onto the next one).
  game_state.loaded = false
  self.firing_check = 0

  -- Prepare the next weapon.
  if next_summoned then
    game_state:prepare_summoned_weapon(last_summoned)
  else
    if game_state:aimed_skill() then
      exchange("aim stop", { "(?i)But you're not aiming",
                         "(?i)You stop concentrating", "(?i)You are already" })
    end
    game_state:wield_weapon()
    if game_state:whirlwind_trainable() then
      game_state.currently_whirlwinding = true
      self:determine_whirlwind_weapon(game_state)
      debug("Combat-Trainer:: Whirlwinding with -=== MAIN: "
            .. tostring(game_state:weapon_skill()) .. "  OFF: "
            .. tostring(game_state:whirlwind_offhand_skill()) .. " ===-")
    else
      game_state.currently_whirlwinding = false
    end
  end

  -- Invoke Focus (Targeted Magic training weapon).
  if not (game_state:weapon_skill() == "Targeted Magic"
          and game_state:weapon_name()) then
    return
  end
  if not equipment.drci_get_item(game_state:weapon_name()) then return end

  exchange("invoke " .. tostring(game_state:weapon_name()), { "(?i)You" })
  dr.wait_roundtime()
end

function SetupProcess:determine_whirlwind_weapon(game_state)
  if game_state:twohanded_weapon_skill() then return end

  local offhand_skill = game_state:determine_whirlwind_weapon_skill()
  game_state:update_whirlwind_weapon_info(offhand_skill)
  game_state:wield_whirlwind_offhand()
end

function SetupProcess:validate_regalia()
  if not self.cycle_regalia then return end

  if self.cycle_armors then
    message("ERROR - Regalia cycling and armorswap cycling at the same time"
            .. " not currently supported!  Removing Regalia from"
            .. " combat-training!")
    self.cycle_regalia = nil
  end

  -- .lic checks `.empty? || .nil?` in that order; the NilClass patch
  -- makes nil.empty? flow nil, so both orders reach the message. Ported
  -- as a single nil-or-empty test.
  local regalia_set = (self.gearsets or {})["regalia"]
  if regalia_set == nil or #regalia_set == 0 then
    message("ERROR - Regalia cycling requires a gear_set named 'regalia' that"
            .. " will be worn immediately before casting. Removing Regalia"
            .. " from combat-training!")
    self.cycle_regalia = nil
  end
  -- Reset the swap clock if CT starts with a regalia already worn.
  -- Ruby runs this even when the validation errors above just niled
  -- @cycle_regalia (second-read fix: no cycle_regalia guard here).
  if #(arcana().parse_regalia() or {}) > 0 then
    self.last_cycle_time = os.time()
  end
end

function SetupProcess:regalia_shutdown(game_state)
  arcana().shatter_regalia()
  game_state.last_regalia_type = nil
  game_state.swap_regalia_type = nil
  game_state.regalia_cancel = nil
  self.cycle_regalia = nil
  flags.reset("ct-regalia-expired")
  equipment.wear_equipment_set("standard")
  -- The set change puts away worn weapons; re-wield if the standard set
  -- includes the training weapon.
  if array_includes((self.gearsets or {})["standard"], game_state:weapon_name()) then
    equipment.wield_weapon(game_state:weapon_name(), game_state:weapon_skill())
  end
end

---------------------------------------------------------------------------
-- AttackProcess (.lic 3999-4577).
---------------------------------------------------------------------------

-- Lich reget: last-N stripped lines filtered /i; nil when nothing hit.
local function reget(count, ...)
  local patterns = {}
  for _, pattern in ipairs({ ... }) do
    patterns[#patterns + 1] = "(?i)" .. pattern
  end
  local result = dr.history({
    maximum_lines = count, case_insensitive = true,
    patterns = (#patterns > 0) and patterns or nil,
  })
  if type(result) ~= "table" or type(result.lines) ~= "table"
      or #result.lines == 0 then
    return nil -- nil when empty, matching Lich's truthiness
  end
  return result.lines
end

-- DRC.hide? (common.rb 615-632, verbatim arms; 'stop play' here has TWO
-- arms — deliberately fewer than DRC.stop_playing's three).
local hiding_status = function()
  return dr.status("IconHIDDEN") == "y"
end
processes.hiding = hiding_status

function processes.hide(hide_type)
  hide_type = hide_type or "hide"
  if not hiding_status() then
    local response = exchange(hide_type, {
      "(?i)Roundtime", "(?i)too busy performing",
      "(?i)can't see any place to hide yourself", "(?i)Stalk what",
      "(?i)You're already stalking", "(?i)Stalking is an inherently stealthy",
      "(?i)You haven't had enough time",
      "(?i)You search but find no place to hide",
    })
    if response == "too busy performing" then
      exchange("stop play", { "(?i)You stop playing", "(?i)In the name of" })
      return processes.hide(hide_type)
    elseif response == "You're already stalking" then
      dr.command("stop stalk") -- Ruby bare put
      return processes.hide(hide_type)
    elseif response == "You haven't had enough time" then
      dr.wait_ms(1000)
      return processes.hide(hide_type)
    end
    dr.wait_ms(1000) -- Ruby bare pause
    dr.wait_roundtime()
  end
  return hiding_status()
end

-- Ammo alternation (.lic 4039, verbatim order — 'stone shard' must
-- precede 'shard' and 'stone'). Non-ammo groups are non-capturing so the
-- ammo is always capture [2] on extraction.
-- dr.watch caps each pattern at 256 UTF-8 bytes, so the full ammo
-- alternation cannot ride in ONE flag pattern (live kill 2026-08-19:
-- both ammo flags silently failed to register and fired ammo was never
-- stowed). The alternation is kept in order-preserving chunks; each
-- flag registers one pattern per chunk (any match sets the flag), and
-- the big single-pattern strings below stay intact for dr.captures
-- re-extraction, which has the larger native-matcher budget.
local AMMO_CHUNKS = {
  "arrow|bolt|stone shard|shard|rock|sphere|clump|coral|fist|holder"
    .. "|lump|patella|pellet|pulzone|quadrello|quarrel",
  "quill|stone|stopper|verretto|blowgun dart|crumb|spine|mantrap spike"
    .. "|tiny dragon|icicle|fang|scale|grey-black spike|bacon strip|page",
  "naga|thorn|fragment|talon|cork|button|core|pebble|geode|stub|pit"
    .. "|thimble|doorknob|cone|bell|hunk|piece|present|sleighbell|sprig",
  "star|toy|spiral|tile|marble",
}
local AMMO_ALTERNATION = table.concat(AMMO_CHUNKS, "|")

local RANGED_AMMO_PATTERN = "(?i)(?:you (?:fire|poach|snipe) an?|your)"
  .. " (?:[^\\.!]*? )?(" .. AMMO_ALTERNATION .. ")s?(?:.*)?(?: [^\\.!]*?)??"
  .. " (?:at|passes through)"
local POWERSHOT_AMMO_PATTERN =
  "(?i)With a loud twang, you let fly your (" .. AMMO_ALTERNATION .. ")s?!"

-- Named-capture read: dr.watch has no captures, so re-extract from the
-- flag's matched text (same approach as last_stance).
local function flag_ammo(name, extract_pattern)
  local ok, result = pcall(dr.watch.get, name)
  if not ok or type(result) ~= "table" or result.reason ~= "match"
      or result.match == nil then
    return nil
  end
  local capture = dr.captures(extract_pattern, tostring(result.match))
  return capture and capture[2] or nil
end

local function uniq(list)
  local seen, out = {}, {}
  for _, value in ipairs(list or {}) do
    if not seen[value] then
      seen[value] = true
      out[#out + 1] = value
    end
  end
  return out
end

local AttackProcess = {}
AttackProcess.__index = AttackProcess
processes.AttackProcess = AttackProcess

function processes.new_attack()
  local self = setmetatable({}, AttackProcess)
  debug("New AttackProcess")

  self.fatigue_regen_action = setting("fatigue_regen_action")
  dbg("  @fatigue_regen_action: ", self.fatigue_regen_action)
  self.stealth_attack_aimed_action = setting("stealth_attack_aimed_action")
  dbg("  @stealth_attack_aimed_action: ", self.stealth_attack_aimed_action)
  self.hide_type = setting("hide_type")
  dbg("  @hide_type: ", self.hide_type)
  self.offhand_thrown = setting("offhand_thrown")
  dbg("  @offhand_thrown: ", self.offhand_thrown)
  self.ambush_location = setting("ambush_location")
  dbg("  @ambush_location: ", self.ambush_location)
  self.get_actions = { "get", "wield" }
  dbg("  @get_actions: ", self.get_actions)
  self.rt_actions = { "gouge", "attack", "jab", "feint", "draw", "lunge",
                      "slice", "lob", "throw", "bob", "weave", "circle" }
  dbg("  @rt_actions: ", self.rt_actions)
  self.stow_actions = { "stow", "sheath", "put" }
  dbg("  @stow_actions: ", self.stow_actions)
  self.use_overrides_for_aiming_trainables =
    setting("use_overrides_for_aiming_trainables")
  dbg(" @use_overrides_for_aiming_trainables: ",
      self.use_overrides_for_aiming_trainables) -- one space, as in the .lic
  self.firing_delay = tonumber(setting("firing_delay")) or 0
  dbg(" @firing_delay: ", self.firing_delay) -- one space, as in the .lic
  self.firing_timer = os.time()
  dbg("@firing_timer: ", self.firing_timer) -- no leading spaces, as in the .lic
  self.firing_check = 0
  self.aim_pending = false
  self.aimed_reference = nil

  -- Flag registrations (.lic 4040-4050; Ruby String args -> (?i), Regexp
  -- args keep their own case flags). The ammo flags register one
  -- pattern per AMMO_CHUNKS entry to stay under the 256-byte dr.watch
  -- pattern cap (see AMMO_CHUNKS).
  local ranged_ammo_patterns = {}
  local powershot_ammo_patterns = {}
  for index, chunk in ipairs(AMMO_CHUNKS) do
    ranged_ammo_patterns[index] =
      "(?i)(you (fire|poach|snipe) an?|your) ([^\\.!]*? )?("
      .. chunk .. ")s?(.*)?( [^\\.!]*?)?? (at|passes through)"
    powershot_ammo_patterns[index] =
      "(?i)With a loud twang, you let fly your (" .. chunk .. ")s?!"
  end
  flags.add("ct-ranged-ammo", table.unpack(ranged_ammo_patterns))
  flags.add("ct-powershot-ammo", table.unpack(powershot_ammo_patterns))
  flags.add("ct-ranged-loaded", "(?i)You reach into", "(?i)You load",
    "(?i)You carefully load", "(?i)already loaded", "(?i)in your hand")
  flags.add("ct-using-repeating-crossbow",
    "(?i)Your repeating crossbow", "(?i)Your repeating arbalest",
    "(?i)Your marksman's arbalest", "(?i)Your assassin's crossbow",
    "(?i)Your riot crossbow",
    "You .* ammunition (chamber|store)", -- case-sensitive Regexp upstream
    "already loaded with as much ammunition as it can hold",
    "You realize readying more than one")
  flags.add("ct-aim-failed", "(?i)you stop aiming",
    "(?i)stop concentrating on aiming")
  flags.add("ct-ranged-ready",
    "(?i)You think you have your best shot possible now.")
  flags.add("ct-face-what", "(?i)Face what")
  flags.add("war-stomp-ready",
    "(?i)You feel ready to perform another War Stomp")
  flags.set("war-stomp-ready", true)
  flags.add("pounce-ready",
    "(?i)You think you have the strength to pounce upon prey once again.")
  flags.set("pounce-ready", true)
  flags.add("ct-maneuver-cooldown-reduced",
    "(?i)With expert skill you end the attack and maneuver into a better position")
  flags.add("ct-attack-out-of-range", "(?i)You aren't close enough to attack")
  return self
end

function AttackProcess:execute(game_state)
  dr.wait_roundtime()
  if game_state:is_advancing() then
    -- Advancement completes asynchronously. Let the game drive the next
    -- attack from its melee-arrival message instead of sending another
    -- guaranteed out-of-range attack/ENGAGE pair every process pass.
    -- Say so ONCE per latch: a quiet exit hid two silent minutes (Ratti
    -- 2026-09-22).
    if self.quiet_exit ~= "advancing" then
      debug("attack pass waiting: advancing on "
        .. tostring(game_state.advancing_target_id))
      self.quiet_exit = "advancing"
    end
    dr.wait_ms(250)
    return false
  end
  self.quiet_exit = nil
  self:check_face(game_state)
  local unique_npcs = uniq(game_state:npcs())
  if #unique_npcs == 1 and not game_state:stabbable(unique_npcs[1]) then
    game_state.no_stab_current_mob = true
  elseif game_state.mob_died and game_state.no_stab_current_mob then
    game_state.no_stab_current_mob = false
  end

  if game_state:is_dancing() or game_state:weapon_skill() == nil
      or game_state:weapon_skill() == "Targeted Magic"
      or not game_state:is_offense_allowed() then
    local why = game_state:is_dancing() and "dancing"
      or game_state:weapon_skill() == nil and "no weapon skill to train"
      or game_state:weapon_skill() == "Targeted Magic" and "targeted magic"
      or "offense not allowed"
    if self.quiet_exit ~= why then
      debug("attack pass not attacking: " .. why)
      self.quiet_exit = why
    end
    if game_state:finish_killing() then
      debug("AttackProcess::clean_up")
      game_state:next_clean_up_step()
    else
      self:dance(game_state)
    end
    return false
  end

  if game_state:fatigue_low() then
    -- Never throw what is not configured to be thrown (user 2026-09-14).
    if combat_state.throwing_verb(self.fatigue_regen_action) then
      local ok, held = game_state:hand_holds_configured_thrown()
      if not ok then
        dr.log("REFUSED fatigue action '" .. tostring(self.fatigue_regen_action)
               .. "': " .. held .. " in hand is not a configured thrown weapon")
        return false
      end
    end
    exchange(self.fatigue_regen_action)
    return false
  end

  local charged_maneuver = game_state:determine_charged_maneuver()

  game_state:reset_barb_whirlwind_flags_if_needed()

  if game_state:thrown_skill() then
    game_state.loaded = false
    self.firing_check = 0
    self:attack_thrown(game_state)
  elseif game_state:aimed_skill() then
    self:attack_aimed(charged_maneuver, game_state)
  else
    game_state.loaded = false
    self.firing_check = 0
    self:attack_melee(charged_maneuver, game_state)
  end
  return false
end

function AttackProcess:check_face(game_state)
  if not flags.active("ct-face-what") then return end
  game_state:engage()
  flags.reset("ct-face-what")
end

local MELEE_ATTACK_ARMS = {
  "(?i)Wouldn't it be better if you used a melee weapon\\?",
  "(?i)You need two hands to wield this weapon", "(?i)You turn to face",
  "(?i)Face What\\?", "(?i)Roundtime",
  "(?i)You aren't close enough to attack",
  "(?i)It would help if you were closer",
  "(?i)There is nothing else to face!", "(?i)You must be hidden",
  "(?i)flying too high for you to attack", "(?i)You can't coldcock",
  "(?i)while it is flying", "(?i)Novel idea, but it's a ghost!",
  "(?i)Bumbling, you slip", "(?i)You can not slam with that",
  "(?i)You must be hidden or invisible to ambush",
  "(?i)You don't have enough focus",
  "(?i)You don't think you have enough focus",
  "(?i)You can't backstab that", "(?i)is already out cold",
}

function AttackProcess:attack_melee(charged_maneuver, game_state)
  dr.wait_roundtime()
  if not game_state:ensure_target_face() then return end

  local maneuver_success = false
  local skill = nil
  if charged_maneuver then
    -- Doublestrike with an empty left hand: temporarily wield offhand.
    local offhand_weapon_name = nil
    if string.lower(tostring(charged_maneuver)) == "doublestrike"
        and equipment.left_hand() == nil then
      skill = game_state:determine_doublestrike_skill()
      if skill then
        debug("attack_melee::maneuver_doublestrike:skill: " .. tostring(skill))
        offhand_weapon_name = game_state:wield_offhand_weapon(skill)
      end
    end

    maneuver_success = game_state:use_charged_maneuver(charged_maneuver)

    if offhand_weapon_name then game_state:sheath_offhand_weapon(skill) end
  end

  -- No maneuver (or it failed): fall back to a normal attack.
  if not maneuver_success then
    if game_state:is_backstab() or game_state:use_stealth_attack()
        or game_state:is_ambush() or game_state:ambush_stun_training()
        or game_state:ambush_choke_training() then
      processes.hide(self.hide_type)
    end

    local verb = game_state:melee_attack_verb()
    local command = game_state:offhand() and (verb .. " left") or verb

    if (game_state:is_backstab() or game_state:is_ambush()
        or game_state:ambush_stun_training()
        or game_state:ambush_choke_training()) and hiding_status() then
      if (game_state:is_backstab() and game_state.no_stab_current_mob)
          or (game_state:is_ambush() and not game_state:is_backstab()) then
        command = command .. " " .. tostring(self.ambush_location)
      elseif game_state:ambush_stun_training() then
        local at = command:find(verb, 1, true)
        if at then
          command = command:sub(1, at - 1) .. "ambush stun"
            .. command:sub(at + #verb)
        end
      elseif game_state:ambush_choke_training() then
        local at = command:find(verb, 1, true)
        if at then
          command = command:sub(1, at - 1) .. "ambush choke"
            .. command:sub(at + #verb)
        end
      else
        local at = command:find(verb, 1, true)
        if at then
          command = command:sub(1, at - 1) .. "backstab"
            .. command:sub(at + #verb)
        end
      end
    end

    -- Never throw what is not configured to be thrown (user 2026-09-14).
    if combat_state.throwing_verb(command) then
      local ok, held = game_state:hand_holds_configured_thrown()
      if not ok then
        dr.log("REFUSED '" .. command .. "': " .. held
               .. " in hand is not a configured thrown weapon; attacking instead")
        command = game_state:offhand() and "attack left" or "attack"
      end
    end

  -- "Wouldn't it be better if you used a melee weapon?" (the game's Warrior
  -- Mage BARRAGE refusal; Lich lists it only for barrage casts) has two
  -- faces. Rare one-off: a freshly drawn weapon is refused once (twice at
  -- worst) and the very next swing lands -- 15 cases across a week of
  -- Jang/Matza/Croflux/Tirax logs (thrown weapons AND a Staves crook, with
  -- and without a targeting pattern; trigger unknown). Endless: nothing in
  -- hand can make the attack (Tirax with a slingbow 318x, Croflux
  -- bare-handed 141x, 2026-09-14/18). User 2026-09-18: attack again up to
  -- three times, then hard stop -- every loop is sealed, no one-off kills
  -- a hunt (Tirax's died on the first refusal earlier today).
  local answer = exchange(command, MELEE_ATTACK_ARMS)
  local refused = 0
  while dr.match("(?i)Wouldn't it be better if you used a melee weapon", answer) do
    refused = refused + 1
    if refused >= 3 then
      error("FATAL: the game refused '" .. command .. "' " .. refused .. " times in"
            .. " a row with \"Wouldn't it be better if you used a melee weapon?\":"
            .. " the hunt is attacking with the "
            .. tostring(game_state:weapon_skill()) .. " verb while holding right="
            .. tostring(equipment.right_hand()) .. " left=" .. tostring(equipment.left_hand())
            .. ". Nothing in hand can make that attack; check the hunt weapon list"
            .. " and the dance skill.", 0)
    end
    dr.log("'" .. command .. "' refused (" .. refused .. "): attacking again")
    dr.wait_roundtime()
    -- One second before the retry (Brachius 2026-10-22): back-to-back retries
    -- were refused three times running; the game needs a moment to recover.
    dr.wait_ms(1000)
    answer = exchange(command, MELEE_ATTACK_ARMS)
  end
end

dr.wait_roundtime()

if reget(5, "flying too high for you to attack") then
    -- The selected ID remains authoritative until the next creature snapshot.
    dr.wait_ms(5000)
  end

  if reget(5, "You can't backstab that") then
    local unique_npcs = uniq(game_state:npcs())
    if #unique_npcs == 1 then
      game_state:unstabbable(game_state:npcs()[1])
    else
      game_state.no_stab_current_mob = true
    end
  end

  if reget(5, "You aren't close enough to attack", "It would help if you were closer") then
    game_state:engage()
  else
    game_state:action_taken()
  end
  if not reget(5, "You need two hands") then return end

  local weapon_name = tostring(game_state:weapon_name())
  local left, right = equipment.left_hand(), equipment.right_hand()
  if left and not dr.match("(?i)\\b" .. weapon_name, left) then
    exchange("stow left")
  end
  if right and not dr.match("(?i)\\b" .. weapon_name, right) then
    exchange("stow right")
  end
end

local BONDED_INVOKE_SUCCESS = {
  "reuniting you with your lost belonging",
  "In its place, you are left with your", "returning .* to your",
  "depositing .* back to the rightful owner",
  "Your .* appears within reach", "you are reunited with your",
  "You catch", "A tiny ripplegate gurgles into being near your",
}

function AttackProcess:attack_thrown(game_state)
  if not game_state:ensure_target_face() then return end
  local attack_action = game_state:thrown_attack_verb()
  if game_state:offhand() then attack_action = attack_action .. " left" end
  -- Never throw what is not configured to be thrown (user 2026-09-14).
  local thrown_ok, held = game_state:hand_holds_configured_thrown()
  if not thrown_ok then
    dr.log("REFUSED '" .. attack_action .. "': " .. held
           .. " in hand is not a configured thrown weapon; no throw this pass")
    return
  end
  exchange(attack_action, { "(?i)roundtime", "(?i)What are you trying to" })
  dr.wait_roundtime()
  if attack_action:find("whip", 1, true) then
    return game_state:action_taken()
  end

  if game_state:weapon_name() == "blades" then
    while true do
      local stow = exchange("stow blade", { "(?i)Stow what",
                                        "(?i)You pick up .*blade",
                                        "(?i)You put your" })
      -- Ruby /(Stow what|You put your)/ carries no /i (own-case Regexp).
      if dr.match("Stow what|You put your", stow) then break end
    end
  end

  local retrieve_action = game_state:thrown_retrieve_verb()

  local response = exchange(retrieve_action,
    flatten({ "^You are already holding", "^You pick up", "^You get",
              "^What were you", "^You don't have any bonds to invoke" },
            BONDED_INVOKE_SUCCESS))
  if response == "What were you" then
    -- Game bug workaround: a lobbed unblessed weapon at a noncorporeal
    -- mob lands on the ground and 'my' will not reference it.
    exchange("get " .. tostring(game_state:weapon_name()),
         { "(?i)You pick up", "(?i)You get" })
  elseif match_any(BONDED_INVOKE_SUCCESS, response) then
    if game_state:offhand() then
      exchange("swap", { "(?i)You move", "(?i)You have nothing" })
    end
  end

  game_state:action_taken()
end

local SHOOT_ARMS = {
  "(?i)you (fire|poach|snipe)", "(?i)isn't loaded", "(?i)There is nothing",
  "(?i)But your", "(?i)I could not find",
  "(?i)with no effect and falls (to the ground|to your feet)",
  "(?i)Face what", "(?i)How can you (poach|snipe)",
  "(?i)you don't feel like fighting right now",
  "(?i)That weapon must be in your right hand to fire",
  "(?i)But you don't have a ranged weapon in your hand to fire with",
}

function AttackProcess:shoot_aimed(command, game_state)
  debug("@firing_timer: " .. tostring(self.firing_timer))
  debug("@firing_delay: " .. tostring(self.firing_delay))

  -- The game can bork ordering ("Face what?" before the fire text), so
  -- the ammo detection rides a flag rather than bput's first match.
  flags.reset("ct-ranged-ammo")

  if not game_state:ensure_target_face() then return end
  -- Never fire with anything but the configured weapon for this skill
  -- (user 2026-09-14).
  local weapon_ok, held = game_state:hand_holds_current_weapon()
  if not weapon_ok then
    dr.log("REFUSED '" .. command .. "': " .. held .. " in hand is not the configured "
           .. tostring(game_state:weapon_skill()) .. " weapon; no shot this pass")
    return
  end
  local result = exchange(command, SHOOT_ARMS)
  -- Receipt await only, no resend: shoot's enumerated arms own the
  -- retries, and a blind resend could double-fire.
  combat_state.roundtime_receipt()
  dr.wait_roundtime()

  if dr.match("(?i)How can you (poach|snipe)", result) then
    self:shoot_aimed("shoot", game_state)
  elseif dr.match("(?i)That weapon must be in your right hand to fire", result)
      or dr.match("(?i)But you don't have a ranged weapon in your hand to fire with", result) then
    -- 'swap right' explicitly: bare 'swap' on a swappable weapon (riste)
    -- switches mode instead of hands. Ruby tests fput's returned line.
    if dr.command("swap right").kind == "success" then
      self:shoot_aimed(command, game_state)
    end
  elseif dr.match("(?i)you don't feel like fighting right now", result) then
    dr.wait_ms(1000)
    self:shoot_aimed(command, game_state)
  elseif dr.match("(?i)with no effect and falls (to the ground|to your feet)", result) then
    -- Fired without Bless at incorporeal undead: a miss, still an action.
    game_state:action_taken()
  elseif dr.match("(?i)you (fire|poach|snipe)", result) then
    game_state:action_taken()
  end

  if flags.active("ct-ranged-ammo") then
    local ammo = tostring(flag_ammo("ct-ranged-ammo", RANGED_AMMO_PATTERN) or "")
    self.firing_check = 0
    local quantity = game_state:is_dual_load() and 2 or 1
    self:stow_ammo(ammo, quantity)
    flags.reset("ct-ranged-ammo")
  end
end

local LOAD_WEAPON_SUCCESS = {
  "You reach into", "You load", "You carefully load", "already loaded",
  "in your hand", "A rapid series of clicks", "into firing position",
  "You realize readying", "As you draw back the string",
}

local LOAD_WEAPON_FAILURE = {
  "As you try to reach", "You don't have the proper ammunition",
  "You don't have enough .* to load two at once",
  "What weapon are you trying to load",
  "You can't do that .* because you aren't trained in the ways of magic",
  "you probably need to be more specific on what you are loading",
  "Such a feat would be impossible without the winds to guide",
  "but are unable to draw upon its majesty", "without steadier hands",
  "You can not load .* in your left hand",
  "You need to hold the .* in your right hand to load it",
  "You attempt to ready your", "Push what\\?", "It's best to hold",
  "pushing that would have any effect",
}

function AttackProcess:attack_aimed(charged_maneuver, game_state)
  -- .lic 4265-4280: a commented-out mob_died reload block — deliberate
  -- upstream dead code (the "aim bug"); NOT implemented, matching source.

  if flags.active("ct-aim-failed") then
    game_state.loaded = false
    self.firing_check = 0
    self.aim_pending = false
    self.aimed_reference = nil
    flags.reset("ct-aim-failed")
  end

  -- A target can die while a long filler action or its roundtime is still in
  -- progress.  Refresh immediately before trusting aimed_reference; otherwise
  -- SHOOT auto-faces the next creature and reports that it fired at a different
  -- target even though the stale cached ID still appears internally equal.
  game_state:update_room_npcs()

  -- A facing failure does not unload the weapon. Resume AIM before any
  -- firing-timer branch so a still-loaded weapon can never be shot merely
  -- because the previous AIM did not obtain a receipt.
  if game_state.loaded and self.aim_pending then
    self:aim(game_state)
    flags.reset("ct-ranged-ready")
    return
  end

  -- AIM is a receipt for one exact creature, not for whichever creature the
  -- room parser selects later.  If that ID died or buddy combat changed the
  -- selection, re-aim the still-loaded weapon before any firing branch.
  if game_state.loaded
      and self.aimed_reference ~= game_state:target_reference() then
    debug("loaded ranged target changed: aimed="
      .. tostring(self.aimed_reference) .. " current="
      .. tostring(game_state:target_reference()) .. "; re-aiming")
    self:aim(game_state)
    flags.reset("ct-ranged-ready")
    return
  end

  if game_state.loaded
      and (os.time() >= self.firing_timer or flags.active("ct-ranged-ready")) then
    local command
    if game_state:use_stealth_ranged_attack() and processes.hide(self.hide_type) then
      command = self.stealth_attack_aimed_action
    elseif game_state:use_stealth_attack() and processes.hide(self.hide_type) then
      command = self.stealth_attack_aimed_action
    else
      command = "shoot"
    end
    self:shoot_aimed(command, game_state)
    game_state:clear_aim_queue()
    game_state.loaded = false
    self.aimed_reference = nil
    self.firing_check = 0
    debug("@firing_check reset normal fire: " .. tostring(self.firing_check))
    dr.wait_roundtime()
  elseif game_state.loaded and #game_state.aiming_trainables > 0 then
    local skill = game_state:determine_aiming_skill()
    debug("attack_aimed::aiming_trainables:skill: " .. tostring(skill))
    if not skill then return end

    local weapon_name = game_state:wield_offhand_weapon(skill)

    -- information for offhand_gain_check
    game_state.offhand_last_exp = combat_state.skill_xp(skill)
    game_state.last_offhand_skill = skill

    local atk = nil
    local actions
    if skill == "Tactics" then
      actions = combat_state.groups.tactics_actions
    elseif self.use_overrides_for_aiming_trainables then
      atk = game_state:attack_override(skill)
      actions = { tostring(atk) .. " left", tostring(atk) .. " left",
                  tostring(atk) .. " left" }
    elseif skill:find("Thrown", 1, true) then
      actions = { "lob left", "lob left", "lob left" }
    elseif skill == "Brawling" then
      actions = { "gouge left", "gouge left", "gouge left" }
    else
      actions = { "jab left", "jab left", "jab left" }
    end

    for _, action in ipairs(actions) do
      if not self:execute_aiming_action(action, game_state) then break end
      -- Ruby: `next if atk.include?('whip')` — atk is nil outside the
      -- override branch; the NilClass patch makes nil.include? falsy.
      local skip = atk ~= nil and tostring(atk):find("whip", 1, true) ~= nil
      if not skip then
        if skill:find("Thrown", 1, true) then
          local retrieve_action = "get my " .. tostring(weapon_name)
          if action:find("hurl", 1, true) then retrieve_action = "invoke" end
          local response = exchange(retrieve_action,
            { "(?i)You are already holding", "(?i)You pick up", "(?i)You get",
              "(?i)You catch", "(?i)What were you",
              "(?i)You don't have any bonds to invoke" })
          if response == "What were you" then
            exchange("get " .. tostring(weapon_name),
                 { "(?i)You pick up", "(?i)You get", "(?i)What were" })
          end
        end
      end
    end

    game_state:sheath_offhand_weapon(skill)
  elseif game_state.loaded and os.time() <= self.firing_timer then
    -- Ruby: next_aim_action.split(';') — a nil action nil-flows to no
    -- iterations. Plain-text split (sandbox bans pattern gmatch).
    local queue_action = game_state:next_aim_action()
    local pieces = {}
    if queue_action ~= nil then
      local text = tostring(queue_action)
      local start = 1
      while true do
        local semi = text:find(";", start, true)
        if semi == nil then
          pieces[#pieces + 1] = text:sub(start)
          break
        end
        pieces[#pieces + 1] = text:sub(start, semi - 1)
        start = semi + 1
      end
    end
    for _, action in ipairs(pieces) do
      if action ~= "" then
        local words = equipment.split_words(action)
        local first_word = string.lower(words[1] or "")
        local matches = { "^You " }
        if array_includes(self.get_actions, first_word) then
          matches = { "(?i)You get", "(?i)You draw out", "(?i)You draw your",
                      "(?i)You pick up", "(?i)You're already holding that",
                      "(?i)You are already holding that" }
        end
        if array_includes(self.rt_actions, first_word) then
          matches = { "(?i)Roundtime", "(?i)You aren't close enough to attack",
                      "(?i)You must be closer", "(?i)What are you",
                      "(?i)There is nothing",
                      "(?i)is flying beyond the reach" }
        end
        if array_includes(self.stow_actions, first_word) then
          matches = { "(?i)You put", "(?i)You sheathe", "(?i)Sheathing a",
                      "(?i)Sheathing some" }
        end
        local trimmed = dr.captures("^\\s*(.*?)\\s*$", action)
        local command_text = trimmed and trimmed[2] or action
        -- Declared receipt rule (user directive 2026-08-19): filler and
        -- rt_actions verbs always produce roundtime on success; get and
        -- stow verbs do not. No receipt inside the grace means the game
        -- discarded the command in a roundtime race — send it again,
        -- like the old StormFront `match ATTACK ...wait` looping back
        -- to `put attack`. Capped and loud, never silent.
        local produces_roundtime =
          not array_includes(self.get_actions, first_word)
          and not array_includes(self.stow_actions, first_word)
        -- Never throw what is not configured to be thrown (user 2026-09-14).
        local refused = false
        if combat_state.throwing_verb(command_text) then
          local ok, held = game_state:hand_holds_configured_thrown()
          if not ok then
            dr.log("REFUSED aim filler '" .. command_text .. "': " .. held
                   .. " in hand is not a configured thrown weapon")
            refused = true
          end
        end
        if refused then
          -- nothing sent
        elseif produces_roundtime then
          local received = false
          for _ = 1, 5 do
            local filler_result = exchange(command_text, matches)
            if flags.active("ct-ranged-ready")
                or (filler_result ~= ""
                    and not dr.match("(?i)Roundtime", filler_result)) then
              received = true
              break
            end
            if combat_state.roundtime_receipt() then
              received = true
              break
            end
          end
          if not received then
            message("aim filler '" .. tostring(command_text)
              .. "' produced no roundtime receipt after 5 attempts")
          end
        else
          exchange(command_text, matches)
        end
        dr.wait_roundtime()
      end
    end
  else
    local dual_load = game_state:is_dual_load()

    if dual_load then
      -- Occasionally no game output after loading: two attempts.
      flags.reset("ct-ranged-loaded")
      local load_weapon_result = exchange("load arrows",
        flatten(LOAD_WEAPON_SUCCESS, LOAD_WEAPON_FAILURE),
        { timeout_seconds = 1, suppress_no_match = true })
      if not flags.active("ct-ranged-loaded") then
        load_weapon_result = exchange("load arrows",
          flatten(LOAD_WEAPON_SUCCESS, LOAD_WEAPON_FAILURE))
      end
      if match_any(LOAD_WEAPON_FAILURE, load_weapon_result) then
        dual_load = false -- fallback to single load
        game_state.loaded = false
        self.firing_check = 0
      else
        game_state.loaded = true
      end
    end

    if not dual_load then
      flags.reset("ct-ranged-loaded")
      flags.reset("ct-using-repeating-crossbow")

      local load_command = "load my " .. tostring(game_state:weapon_name())
      local load_weapon_result = exchange(load_command,
        flatten(LOAD_WEAPON_SUCCESS, LOAD_WEAPON_FAILURE),
        { timeout_seconds = 1, suppress_no_match = true })
      if not flags.active("ct-ranged-loaded") then
        load_weapon_result = exchange(load_command,
          flatten(LOAD_WEAPON_SUCCESS, LOAD_WEAPON_FAILURE))
      end
      dr.wait_roundtime()

      if match_any(LOAD_WEAPON_FAILURE, load_weapon_result) then
        self:abort_attack_aimed(game_state)
        return
      elseif match_any(LOAD_WEAPON_SUCCESS, load_weapon_result) then
        -- A repeating crossbow needs its ammo pushed into the chamber.
        if flags.active("ct-using-repeating-crossbow") then
          local push_result = exchange("push my " .. tostring(game_state:weapon_name()),
            flatten(LOAD_WEAPON_SUCCESS, LOAD_WEAPON_FAILURE))
          if match_any(LOAD_WEAPON_FAILURE, push_result) then
            self:abort_attack_aimed(game_state)
            return
          end
        end
        game_state.loaded = true
      end
    end

    dr.wait_roundtime()

    if game_state.loaded then
      -- A successful maneuver counts as the action; else start aiming.
      if charged_maneuver and game_state:use_charged_maneuver(charged_maneuver) then
        -- React to the powershot flag only for an actual powershot.
        if flags.active("ct-powershot-ammo") and charged_maneuver == "powershot" then
          self:stow_ammo(tostring(flag_ammo("ct-powershot-ammo",
                                            POWERSHOT_AMMO_PATTERN) or ""))
          flags.reset("ct-powershot-ammo")
          -- Dual load: powershot fires one arrow; use the other.
          if game_state:is_dual_load() then
            self:shoot_aimed("shoot", game_state)
          end
          game_state.loaded = false
          self.aimed_reference = nil
          self.firing_check = 0
          debug("@firing_check reset on maneuver fire: "
                .. tostring(self.firing_check))
        end
        game_state:action_taken()
      else
        game_state:set_aim_queue()
        self:aim(game_state)
        flags.reset("ct-ranged-ready")
      end
    end
  end
end

function AttackProcess:abort_attack_aimed(game_state)
  message("Unable to load " .. tostring(game_state:weapon_name())
          .. ", you may be out of ammunition, dancing until can switch to"
          .. " next weapon")
  game_state.loaded = false
  self.aimed_reference = nil
  self.firing_check = 0
  game_state:clear_aim_queue()
  self:dance(game_state)
  -- Advance the action count so the script eventually switches skills.
  game_state:action_taken(99)
end

function AttackProcess:execute_aiming_action(action, game_state)
  -- Never throw what is not configured to be thrown (user 2026-09-14).
  if combat_state.throwing_verb(action) then
    local ok, held = game_state:hand_holds_configured_thrown()
    if not ok then
      dr.log("REFUSED aiming action '" .. tostring(action) .. "': " .. held
             .. " in hand is not a configured thrown weapon")
      return false
    end
  end
  if not game_state:ensure_target_face() then return false end
  local result = exchange(action, { "(?i)Roundtime", "(?i)close enough",
                                "(?i)What are you", "(?i)There is nothing",
                                "(?i)must be closer", "(?i)Bumbling, you slip" })
  if result == "close enough" or result == "must be closer" then
    if not game_state:can_engage() then return false end
    game_state:engage()
  elseif result == "What are you" or result == "There is nothing" then
    if not action:find("whip", 1, true) then return false end
    game_state.target_face_confirmed = false
    game_state:ensure_target_face()
    return false
  end
  return true
end

function AttackProcess:check_firing_time()
  self.firing_check = self.firing_check + 1
  debug("@firing_check: " .. tostring(self.firing_check))
  if self.firing_check == 1 then
    self.firing_timer = os.time() + self.firing_delay
  end
  self.firing_timer = self.firing_timer - 1 -- each aim tick shortens by 1s
  debug("Check after test - @firing_timer: " .. tostring(self.firing_timer))
end

local AIM_SUCCESS = {
  "You are already", "You begin to target", "You shift your target",
  "In one electrifying moment", -- Syamelyo Kuniyo spell effect
  "In one frozen moment",       -- Syamelyo Kuniyo spell effect
}
local AIM_UNLOADED = {
  "isn't loaded", "You don't have a ranged weapon to aim with",
}
local AIM_NO_ENEMY = {
  "There is nothing else", "Face what", "is already quite dead",
  -- Live 2026-08-30 (Tirax, adult wyvern): AIM at an exist id whose
  -- creature died and decayed answers this instead of a dead-target
  -- receipt. Lich never saw it (noun aiming); exist-id aiming can.
  -- Same class: target is gone, drop it and let the loop re-acquire.
  "I could not find what you were referring to",
}
local AIM_FACE_BLOCKED = {
  "You are too closely engaged", "unable to aim .* because you cannot face",
}
local AIM_WAIT_RETRY = {
  "Strangely, you don't feel like fighting right now",
  "You don't seem to be able to move to do that",
}

function AttackProcess:aim(game_state, face_retries, timeout_retried)
  face_retries = tonumber(face_retries) or 0
  self.aim_pending = true
  self.aimed_reference = nil
  if not game_state:ensure_target_face() then
    debug("aim target=" .. tostring(game_state:target_reference())
      .. " stopped: exact facing could not be established; loaded="
      .. tostring(game_state.loaded))
    return false
  end
  -- FACE recovery may deliberately fall back from an exact target to
  -- the opponent already holding melee.  In that state, preserve Lich's
  -- proven implicit-current-opponent AIM instead of naming an ambiguous noun
  -- such as "wyvern" when several identical creatures are present.
  local reference = game_state:target_reference()
  local command = game_state.implicit_target_fallback
    and "aim" or ("aim " .. reference)
  local result = exchange(command,
    flatten(AIM_SUCCESS, AIM_UNLOADED, AIM_NO_ENEMY,
            AIM_FACE_BLOCKED, AIM_WAIT_RETRY))
  debug("aim target=" .. tostring(reference)
    .. " face_retry=" .. tostring(face_retries)
    .. " loaded=" .. tostring(game_state.loaded)
    .. " response=" .. tostring(result ~= "" and result or "<no-match>"))
  if match_any(AIM_SUCCESS, result) then
    self.aim_pending = false
    self.aimed_reference = reference
    game_state.loaded = true
    self:check_firing_time()
    return true
  elseif match_any(AIM_UNLOADED, result) then
    self.aim_pending = false
    self.aimed_reference = nil
    game_state.loaded = false
    self.firing_check = 0
    return false
  elseif match_any(AIM_NO_ENEMY, result) then
    self.aim_pending = false
    self.aimed_reference = nil
    game_state.target_face_confirmed = false
    game_state:clear_aim_queue()
    if game_state.implicit_target_fallback then
      -- The noun fallback denotes the opponent the game was already facing.
      -- A dead/absent receipt proves that identity is gone; retaining fallback
      -- here converts the next room record into an ambiguous ordinal such as
      -- "second wyvern" and can direct AIM at a different melee opponent.
      game_state.implicit_target_fallback = false
      game_state.current_creature = nil
      game_state:update_room_npcs()
    else
      game_state:drop_dead_target()
    end
    return false
  elseif match_any(AIM_FACE_BLOCKED, result) then
    game_state.target_face_confirmed = false
    if game_state.implicit_target_fallback then
      -- Even bare AIM at the game's current opponent was refused. Lich's
      -- aim() treats an unhandled refusal as a quiet non-shot (else arm:
      -- loaded=false, firing_check=0, keep going); ct-engaged has already
      -- fired off the creature's own close message, so the next safety
      -- pass retreats to range and the loop re-aims. Never fatal: the
      -- weapon's physical load is preserved and no shot was taken.
      debug("aim blocked in implicit fallback target=" .. tostring(reference)
        .. "; abandoning this aim, keep_away restores range")
      self.aim_pending = false
      self.aimed_reference = nil
      game_state.loaded = false
      self.firing_check = 0
      return false
    end
    -- Live 2026-08-26 (Brachius, umbral moth): the game has proven we
    -- are locked to the opponent already holding melee - the FACE/ENGAGE
    -- retreat-required contract applies: stay with the already-faced
    -- implicit opponent and aim bare, never a noun or ordinal. (The old
    -- buddy-contention retry branch left with the claims system,
    -- 2026-08-27.)
    debug("aim blocked target=" .. tostring(reference)
      .. "; entering implicit current-opponent fallback")
    game_state:use_implicit_target_fallback(game_state:target_creature())
    return self:aim(game_state, face_retries + 1)
  elseif match_any(AIM_WAIT_RETRY, result) then
    error("combat safety stop: AIM is unavailable (" .. tostring(result)
      .. ") for " .. tostring(reference)
      .. "; weapon remains loaded and was not fired", 0)
  else
    -- An unknown/no-match response does not prove that ammunition left the
    -- weapon.  Live 2026-08-31 (Dehaka, wyvern): AIM dispatched cleanly and
    -- the game sent NOTHING for the full 15s (the target died mid-flight).
    -- User directive: retry the aim ONCE — the second attempt usually earns
    -- a classifiable receipt (often the dead/absent one, which drops the
    -- target and lets the loop re-acquire). The timeout_retried flag caps
    -- this at one retry; a second silent timeout still stops LOUDLY with
    -- the physical loaded state intact for manual inspection.
    if not timeout_retried then
      debug("aim timed out unclassified for target=" .. tostring(reference)
        .. "; retrying aim once")
      message("AIM got no response in 15s; retrying once")
      return self:aim(game_state, face_retries, true)
    end
    debug("aim produced no classified result for target=" .. tostring(reference)
      .. " after retry; preserving loaded=" .. tostring(game_state.loaded))
    error("combat safety stop: AIM produced no recognized response for "
      .. tostring(reference)
      .. " (twice, 15s each); weapon remains loaded and was not fired", 0)
  end
end

function AttackProcess:dance(game_state)
  if game_state:can_engage() then
    if not game_state:ensure_target_face() then return end
    dr.wait_roundtime()
    game_state:set_dance_queue()
    local action = tostring(game_state:next_dance_action())
    -- Declared receipt rule (user directive 2026-08-19): dance actions
    -- always produce roundtime on success; the three enumerated
    -- responses are the legitimate no-roundtime outcomes (handled via
    -- engage, as in the .lic). A catch-all match WITHOUT a receipt
    -- means the game discarded the command in a roundtime race — send
    -- it again. The roundtime itself is NOT consumed here: Lich keeps
    -- processing during dance roundtime, and every send waits through
    -- bput's pre-send gate.
    -- Never throw what is not configured to be thrown (user 2026-09-14).
    if combat_state.throwing_verb(action) then
      local ok, held = game_state:hand_holds_configured_thrown()
      if not ok then
        dr.log("REFUSED dance action '" .. action .. "': " .. held
               .. " in hand is not a configured thrown weapon")
        return
      end
    end
    for _ = 1, 5 do
      local result = exchange(action,
        { "(?i)You must be closer", "(?i)There is nothing else",
          "(?i)What are you trying", "(?i)Analyze what",
          "(?i)You fail to find any holes",
          "(?i)Roundtime" })
      if dr.match("(?i)^(?:You must be closer|There is nothing else|What are you trying)",
                  result) then
        game_state:engage()
        return
      end
      if dr.match("(?i)^Analyze what", result) then
        -- A faced creature can die between the cached exact FACE and a bare
        -- tactics action.  Revalidate the selected ID once; FACE WHAT drops the
        -- dead target, while a live ID is restored without five retries.
        game_state.target_face_confirmed = false
        game_state:ensure_target_face()
        return
      end
      -- A failed ANALYZE is still an authoritative receipt.  It produces no
      -- roundtime, so treating only Roundtime as success would wait for the
      -- transaction timeout and then resend a command the game already saw.
      if dr.match("(?i)^You fail to find any holes", result) then return end
      if combat_state.roundtime_receipt() then return end
    end
    message("dance action '" .. action
      .. "' produced no roundtime receipt after 5 attempts")
  elseif not game_state:is_retreating() then
    dr.wait_ms(1000)
  end
end

function AttackProcess:stow_ammo(ammo, quantity)
  quantity = quantity or 1
  debug("Stowing ammo: " .. tostring(ammo) .. ", " .. tostring(quantity))
  if ammo == nil or ammo == "" then return end
  if not (quantity > 0) then return end

  -- Ammo may be 1-3 words; the reference is first + last word.
  local parts = equipment.split_words(tostring(ammo))
  local joined
  if #parts == 0 then
    joined = ammo
  elseif parts[1] == parts[#parts] then
    joined = parts[1]
  else
    joined = parts[1] .. " " .. parts[#parts]
  end
  local result = exchange("stow my " .. joined,
    { "(?i)You pick up", "(?i)You put your", "(?i)Stow what",
      "(?i)needs to be tended to be removed", "(?i)You need a free hand",
      "(?i)As you reach for a glowing" })
  if result == "You pick up" or result == "You put your" then
    return self:stow_ammo(joined, quantity - 1)
  elseif result == "Stow what" then
    -- Burgled-arrows game typo: the fire message adds a trailing 's'.
    if joined:sub(-1) == "s" then
      return self:stow_ammo(joined:sub(1, -2), quantity)
    end
  end
end

---------------------------------------------------------------------------
-- SafetyProcess (.lic 1330-1500). Runs every tick before the others.
--
-- Seams:
--   * processes.safety = {stop_hunting, stop_combat}: the merged hunt
--     injects both (Lich: $HUNTING_BUDDY.stop_hunting / $COMBAT_TRAINER
--     .stop). The standalone runner injects only stop_combat. Safety exits
--     must therefore treat stop_hunting as optional while always stopping
--     combat-trainer cleanly.
--   * processes.tend = {has_tendable_bleeders, run_tendme, tendme_running,
--     bind_wound}: the tend cluster. dr.health has check()/perceive but
--     no tendable predicate and no bind_wound; Lich used the external
--     tendme script. Resolved as one block at the engine-loop sitting
--     (healme's wound machinery is the donor; DRCH.bind_wound verbatim
--     port needed). Unset members error loudly when reached.
--   * Known spells/abilities come from the engine's quiet ABILITY bootstrap.
---------------------------------------------------------------------------

processes.safety = { stop_hunting = nil, stop_combat = nil, stop_hunting_for = nil }
processes.tend = {
  has_tendable_bleeders = nil, run_tendme = nil, tendme_running = nil,
  bind_wound = nil,
}

local function bleeding() return dr.status("IconBLEEDING") == "y" end
local function stunned() return dr.status("IconSTUNNED") == "y" end
local function standing() return dr.status("IconSTANDING") == "y" end
local function health() return tonumber(dr.vital("health")) or 0 end
local function concentration() return tonumber(dr.vital("concentration")) or 0 end

local function stop_for_safety()
  if type(processes.safety.stop_hunting) == "function" then
    processes.safety.stop_hunting()
  end
  if type(processes.safety.stop_combat) ~= "function" then
    error("combat safety stop callback is unavailable", 0)
  end
  processes.safety.stop_combat()
end

-- DRCI.get_item_unsafe(item) with no container: raw ref (no 'my '),
-- failure arms first, verified by the in-hands regex poll. Mirrors the
-- Ruby trailing space of the nil-container interpolation.
local function drci_get_item_unsafe(text)
  if text == nil then return false end
  local noun = equipment.get_noun(tostring(text))
  exchange("get " .. tostring(text) .. " ",
       flatten(equipment.patterns.get_failure, equipment.patterns.get_success))
  for _ = 1, 10 do
    if equipment.in_hands(noun) then break end
    dr.wait_ms(100)
  end
  return equipment.in_hands(noun)
end
processes.drci_get_item_unsafe = drci_get_item_unsafe

-- DRCI.wear_item? takes a text ref through item_ref.
local function drci_wear_item(text)
  local ref = tostring(text)
  if not dr.match("(?i)^(my |#)", ref) then ref = "my " .. ref end
  local response = exchange("wear " .. ref,
    flatten(equipment.patterns.wear_success, equipment.patterns.wear_failure))
  return match_any(equipment.patterns.wear_success, response)
end

local SAFETY_ITEMDROPPED_EXTRACTS = {
  "(?i)^Your (.*) falls to your feet\\.",
  "(?i)^You cannot maintain your grip on the (.*), and it falls to the ground!",
}

local function flag_capture(name, extract_patterns)
  local ok, result = pcall(dr.watch.get, name)
  if not ok or type(result) ~= "table" or result.reason ~= "match"
      or result.match == nil then
    return nil
  end
  for _, pattern in ipairs(extract_patterns) do
    local capture = dr.captures(pattern, tostring(result.match))
    if capture then return capture end
  end
  return nil
end

local SafetyProcess = {}
SafetyProcess.__index = SafetyProcess
processes.SafetyProcess = SafetyProcess

function processes.new_safety()
  local self = setmetatable({}, SafetyProcess)
  debug("New SafetyProcess")
  flags.add("ct-engaged", "(?i)closes to pole weapon range on you",
            "(?i)closes to melee range on you")
  flags.add("ct-lodged", "(?i)from the .* lodged in your (.*)\\.")
  -- Hand-loss drop is "Your X falls..."; a thrown/shot item is "The X
  -- falls..." (normal mechanics, no recovery).
  flags.add("ct-itemdropped", "(?i)^Your (.*) falls to your feet\\.",
            "(?i)^You cannot maintain your grip on the (.*), and it falls to the ground!")
  flags.add("ct-germshieldlost", "(?i)It jerks the.* (\\w+) out of your hands")
  flags.add("active-mitigation",
            "(?i)You believe you could \\b(\\w+) out of the way of the \\b(\\w+)")
  flags.add("ct-parasite", "(?i)blood mite on your (.*)\\.")
  self.health_threshold = tonumber(setting("health_threshold"))
  self.stop_on_bleeding = setting("stop_hunting_if_bleeding")
  -- Upstream dr-scripts PRs #7567/#7569 (adopted 2026-09-01, user
  -- decision): the tend-failure counter is GONE. Bleeding stops the hunt
  -- directly (heal-over-time grace below); the stun exit is its own
  -- setting; in-combat tending survives only as the last fallback for
  -- profiles with bleed-stop off (a relic of pet-bleeder first-aid
  -- training — every profile here has bleed-stop on, so it never runs).
  -- Stop hunting below vitality (Brachius 2026-09-22, after Matza died with
  -- both safeguards down): under this vitality percent the hunt LEAVES -
  -- retreat first, no last kill, then the normal wind-down, the row's
  -- after scripts and the safe room. It replaces the stun exit (the stun
  -- was never the point; the vitality was). 0 = off.
  self.stop_hunting_below_vitality =
    tonumber(setting("stop_hunting_below_vitality")) or 0
  -- Removed: safety_untendable_threshold gated an unreliable tend-failure
  -- counter that never reliably stopped the hunt. It is no longer read --
  -- stop_hunting_if_bleeding now stops on bleeding directly -- so warn
  -- anyone whose profile still carries it. (pcall: the field is gone from
  -- the manifest, so an old profile value may not resolve cleanly.)
  local legacy_ok, legacy_threshold =
    pcall(setting, "safety_untendable_threshold")
  if legacy_ok and legacy_threshold ~= nil then
    message("*** combat-trainer: 'safety_untendable_threshold' has been "
      .. "removed and is ignored -- combat-trainer now stops on bleeding "
      .. "via 'stop_hunting_if_bleeding' (with its heal-over-time grace). "
      .. "Remove it from your profile.")
  end
  self.safety_concentration_minimum =
    tonumber(setting("safety_concentration_minimum"))
  self.safety_escape_health_threshold =
    tonumber(setting("safety_escape_health_threshold"))
  dbg("  @health_threshold: ", self.health_threshold)
  dbg("  @stop_hunting_below_vitality: ", self.stop_hunting_below_vitality)
  dbg("  @safety_concentration_minimum: ", self.safety_concentration_minimum)
  dbg("  @safety_escape_health_threshold: ", self.safety_escape_health_threshold)
  return self
end

-- Heal-over-time spells heal bleeds: Empath Heal/Regenerate, Necromancer
-- Devour. While one is active a bleed alone does not stop the hunt.
local function heal_over_time_active()
  return combat_state.spell_active("Devour")
    or combat_state.spell_active("Heal")
    or combat_state.spell_active("Regenerate")
end

function SafetyProcess:bleed_stop_enabled()
  return self.stop_on_bleeding
end

function SafetyProcess:safety_escape_health_floor()
  return self.safety_escape_health_threshold or 80
end

function SafetyProcess:concentration_too_low()
  return self.safety_concentration_minimum ~= nil
    and concentration() < self.safety_concentration_minimum
end

function SafetyProcess:should_vanish()
  return self.safety_escape_health_threshold ~= nil
    and self:thief_vanish_ready()
    and (bleeding() or stunned()
         or health() < self.safety_escape_health_threshold)
end

function SafetyProcess:vitality_too_low()
  return (self.stop_hunting_below_vitality or 0) > 0
    and health() < self.stop_hunting_below_vitality
end

-- Leave NOW: retreat before anything else, tell the hunt why (so Master
-- Train can pick a hunt result for it), skip the last kill, then the
-- normal stop. Brachius 2026-09-22: "it needs to get the fuck out of there".
function SafetyProcess:leave_hunt_now(game_state, reason, text)
  message(text)
  game_state.skip_last_kill = true
  equipment.retreat()
  if type(processes.safety.stop_hunting_for) == "function" then
    processes.safety.stop_hunting_for(reason)
  end
  self:stop_hunt()
end

-- nil = no bleed stop; otherwise the message to stop with.
function SafetyProcess:bleeding_stop_reason()
  if not (self:bleed_stop_enabled() and bleeding()) then return nil end
  if heal_over_time_active() then
    if not (health() < self:safety_escape_health_floor()) then return nil end
    return "Bleeding with vitality below "
      .. tostring(self:safety_escape_health_floor())
      .. " despite an active heal-over-time. Stopping hunt."
  end
  return "Bleeding. Stopping hunt."
end

function SafetyProcess:tend_bleeders()
  return bleeding() and not processes.tend.tendme_running()
    and not heal_over_time_active()
end

function SafetyProcess:stop_hunt(text)
  if text then message(text) end
  stop_for_safety()
end

function SafetyProcess:vanish_and_stop()
  -- Vanish cannot fire while stunned: say so up front, wait it out.
  if stunned() then
    message("Stunned. Waiting for it to clear, then activating Vanish "
      .. "and stopping hunt.")
  end
  while stunned() do dr.wait_ms(100) end
  if bleeding() then
    message("Bleeding. Activating Vanish and stopping hunt.")
  end
  if health() < self.safety_escape_health_threshold then
    message("Health below " .. tostring(self.safety_escape_health_threshold)
      .. ". Activating Vanish and stopping hunt.")
  end
  dr.spells.activate_khri("Vanish", {})
  self:stop_hunt()
end

-- Lich: DRStats.thief? && DRSpells.known_spells['Vanish'].
function SafetyProcess:thief_vanish_ready()
  if combat_state.guild() ~= "Thief" then return false end
  local known = dr.known_abilities()
  return type(known) == "table" and known.Vanish == true
end

function SafetyProcess:execute(game_state)
  -- The bail-out chain is gated on cleanup (upstream #7569): once the
  -- trainer is winding down, re-running it every tick only re-echoed the
  -- stop and re-fired Vanish. Order is the upstream decision table:
  -- Vanish outranks the concentration halt when a thief is in danger;
  -- tending is the LAST resort and is unreachable while bleed-stop is on.
  if not game_state:cleaning_up() then
    if self:should_vanish() then
      self:vanish_and_stop()
    elseif self:vitality_too_low() then
      self:leave_hunt_now(game_state, "low_vitality", "Vitality below "
        .. tostring(self.stop_hunting_below_vitality) .. ". Leaving the hunt.")
    elseif self:concentration_too_low() then
      self:stop_hunt("Concentration below "
        .. tostring(self.safety_concentration_minimum) .. ". Stopping hunt.")
    else
      local reason = self:bleeding_stop_reason()
      if reason then
        self:stop_hunt(reason)
      elseif self:tend_bleeders() then
        debug("Checking for tendable bleeders...")
        if processes.tend.has_tendable_bleeders() then
          processes.tend.run_tendme()
        end
      end
    end
  end

  -- 'exit' is the game logout — verbatim Lich behavior at low health.
  if self.health_threshold and health() < self.health_threshold then
    exchange("exit")
  end
  if not standing() then equipment.fix_standing() end
  self:check_item_recovery(game_state)
  self:tend_lodged()
  self:tend_parasite()
  self:active_mitigation()
  game_state.danger = self:in_danger(game_state.danger)
  if not game_state.danger and game_state:is_retreating() then
    self:keep_away()
  end
end

function SafetyProcess:check_item_recovery(game_state)
  if flags.active("ct-germshieldlost") then
    local capture = flag_capture("ct-germshieldlost",
      { "(?i)It jerks the.* (\\w+) out of your hands" })
    self:recover_item(game_state, capture and capture[2], "wear")
    flags.reset("ct-germshieldlost")
  end
  if flags.active("ct-itemdropped") then
    -- A hand may be unusable: free the other hand to pick things up.
    local temp_left_item = equipment.left_hand()
    local temp_right_item = equipment.right_hand()
    local temp_item = temp_left_item or temp_right_item
    if temp_item then
      -- Put away per gear config; unknown items just get put away.
      if not equipment.stow_weapon(temp_item) then
        equipment.drci_put_away_item(temp_item)
      end
    end
    local capture = flag_capture("ct-itemdropped", SAFETY_ITEMDROPPED_EXTRACTS)
    self:recover_item(game_state, capture and capture[2], "pickup")
    flags.reset("ct-itemdropped")
    if temp_item then
      if not equipment.wield_weapon(temp_item) then
        equipment.drci_get_item(temp_item)
      end
      if equipment.left_hand() ~= temp_left_item
          and equipment.right_hand() ~= temp_right_item then
        exchange("swap")
      end
    end
  end
end

function SafetyProcess:recover_item(game_state, item, action)
  action = action or "pickup"
  if not item then return end

  message("*** Recovering " .. tostring(item))
  local recovered = false
  game_state:sheath_whirlwind_offhand()
  if drci_get_item_unsafe(item) then
    if action == "pickup" then
      recovered = true
    elseif action == "wear" then
      recovered = drci_wear_item(item)
    elseif action == "stow" then
      recovered = equipment.stow_weapon(item) and true or false
      if not recovered then
        recovered = equipment.drci_put_away_item(item)
      end
    end
  end
  if not recovered then self:warn_failed_item_recovery(item) end
  dr.wait_roundtime()
  game_state:wield_whirlwind_offhand()
end

function SafetyProcess:warn_failed_item_recovery(item)
  -- Lich beeps after each line; no GrayDR bell (recorded gap).
  for _ = 1, 5 do
    message("UNABLE TO RECOVER FROM " .. tostring(item) .. " LOSS!")
  end
end

function SafetyProcess:tend_lodged()
  if not flags.active("ct-lodged") then return end
  local capture = flag_capture("ct-lodged",
    { "(?i)from the .* lodged in your (.*)\\." })
  processes.tend.bind_wound(capture and capture[2])
  flags.reset("ct-lodged")
end

function SafetyProcess:tend_parasite()
  if not flags.active("ct-parasite") then return end
  processes.tend.run_tendme()
  flags.reset("ct-parasite")
end

function SafetyProcess:keep_away()
  if not flags.active("ct-engaged") then return end
  flags.reset("ct-engaged")
  equipment.retreat()
end

function SafetyProcess:active_mitigation()
  if not flags.active("active-mitigation") then return end
  local capture = flag_capture("active-mitigation",
    { "(?i)You believe you could \\b(\\w+) out of the way of the \\b(\\w+)" })
  if capture then
    exchange(tostring(capture[2]) .. " " .. tostring(capture[3]),
         { "(?i)You manage to", "(?i)You've got to", "(?i)Please rephrase",
           "(?i)You jump back", "(?i)You can't do" })
  end
  flags.reset("active-mitigation")
end

function SafetyProcess:in_danger(danger)
  if health() >= 75 then return false end
  if not danger then
    flags.reset("ct-engaged")
    equipment.retreat()
  end
  self:keep_away()
  return true
end

---------------------------------------------------------------------------
-- LootProcess (.lic 448-1328).
--
-- Quirks ported as-is: @worn_trashcan/@worn_trashcan_verb and
-- @dissect_retry_once are read and debug-echoed but never consumed
-- anywhere in the .lic (grep-verified 2026-08-19). DRCI.dispose_trash
-- maps to dr.items.dispose_trash (recorded decision: dr.items owns
-- dispose; the .lic always calls it with the item only, no worn
-- trashcan). gs.wounds holds the ENGINE dr.health.check() wound shape (a
-- flat {severity, scar, text} array), not Ruby's severity-keyed hash —
-- severity reads are adapted at each consumer site (deviation recorded
-- in the KB contracts).
-- rituals data: Lich YAML scalars, listified by convert_combat_data.rb —
-- [1] is THE Ruby string for every key except the real 15-list failures.
---------------------------------------------------------------------------

-- Ruby interpolation: nil renders as "" (NilClass#to_s), never "nil".
local function interp(value)
  if value == nil then return "" end
  return tostring(value)
end

local function trim(text)
  local first = 1
  while first <= #text and text:sub(first, first) == " " do first = first + 1 end
  local last = #text
  while last >= first and text:sub(last, last) == " " do last = last - 1 end
  return text:sub(first, last)
end

local function last_word(text)
  if text == nil then return nil end
  local words = equipment.split_words(tostring(text))
  return words[#words]
end

-- Ruby Array#delete: removes every equal element.
local function array_delete(list, value)
  for index = #list, 1, -1 do
    if list[index] == value then table.remove(list, index) end
  end
end

-- Ruby list.any? { |msg| result.include?(msg) }.
local function any_included(list, text)
  for _, msg in ipairs(list or {}) do
    if text:find(msg, 1, true) then return true end
  end
  return false
end

-- Ruby String bput arms compile /i.
local function ci_arms(list)
  local encoded = {}
  for _, arm in ipairs(list or {}) do encoded[#encoded + 1] = "(?i)" .. arm end
  return encoded
end

-- DRRoom.room_objs / DRRoom.dead_npcs (roster display names, the 63
-- live_room_npcs convention).
local function room_objects()
  local names = {}
  for _, obj in ipairs((dr.field("room") or {}).object_roster or {}) do
    names[#names + 1] = obj.display_name
  end
  return names
end

local function dead_room_npcs()
  -- Same Lich clean_npc_string pipeline as live npcs (63): skin/arrange
  -- targets and arrange_types keys are bare nouns ("skin moth"), never
  -- display names.
  local names = {}
  for _, npc in ipairs((dr.field("room") or {}).npc_roster or {}) do
    if npc.dead then names[#names + 1] = npc.display_name end
  end
  return combat_state.clean_npc_names(names)
end

local function dead_creature_records()
  -- Corpse verbs go by exact "#id" ONLY (upstream dr-scripts #7574
  -- behavior, adopted 2026-09-08). A noun reference binds to whatever the
  -- game resolves first, which can be a LIVE same-noun creature: Dehaka's
  -- bare "skin wyvern" / "loot wyvern" (2026-09-04 and 09-06) hit a living
  -- wyvern ("You should probably wait until an adult wyvern is dead
  -- first") and cost a 15 s stall each. A corpse whose identity is not
  -- known this tick is skipped and picked up once the roster joins; the
  -- old dead-npc noun fallback is gone.
  local corpses = {}
  local skipped = 0
  for _, creature in ipairs(combat_state.creature_records()) do
    if creature.flags.dead then
      if creature.identity_known and creature.id then
        corpses[#corpses + 1] = {
          id = creature.id,
          identity_known = true,
          display_name = creature.display_name,
          noun = creature.noun or creature.target_name,
          target_name = creature.target_name,
          room_uid = creature.room_uid,
          reference = "#" .. creature.id,
        }
      else
        skipped = skipped + 1
      end
    end
  end
  if skipped > 0 then
    debug("corpse: " .. skipped .. " dead creature(s) without a known id"
      .. " skipped this tick (no noun fallback)")
  end
  return corpses
end

-- Matchers for ritual targeting that hit a missing noun or a living
-- creature. Listed before rituals.failures so "on a corpse" wins over the
-- shorter "This ritual may only be performed on" failure substring.
local NECRO_WRONG_CORPSE_MATCHERS = {
  "What were you referring to",
  "I could not find what you were referring to",
  "This ritual may only be performed on a corpse",
}

local function necro_wrong_corpse_target(result)
  if result == nil or result == "" then return false end
  return any_included(NECRO_WRONG_CORPSE_MATCHERS, result)
end

local CORPSE_TERMINAL_MATCHERS = {
  "You search", "I could not find what you were referring to",
  "is not yours", "currently being", "decays away", "rots away",
  "already been arranged", "cannot be skinned", "skin what",
  "What exactly are you trying to dissect", "Arrange what",
  "rendered this corpse unusable", "prevents a meaningful dissection",
  "already been searched",
}

local function corpse_result_terminal(result)
  return result ~= nil and result ~= ""
    and any_included(CORPSE_TERMINAL_MATCHERS, result)
end

-- The 16 arms of "stow <item>" / "stow other <item>" (.lic 726/734).
local STOW_LOOT_ARMS = {
  "(?i)You pick up", "(?i)You put", "(?i)You open", "(?i)You get",
  "(?i)You need a free hand", "(?i)needs to be tended to be removed",
  "(?i)There isn't any more room", "(?i)You just can't",
  "(?i)push you over the item limit",
  "(?i)You stop as you realize the .* is not yours", "(?i)Stow what",
  "(?i)already in your inventory",
  "(?i)The .* is not designed to carry anything", "(?i)rapidly decays away",
  "(?i)cracks and rots away", "(?i)That can't be picked up",
}

local LootProcess = {}
LootProcess.__index = LootProcess
processes.LootProcess = LootProcess

function processes.new_loot()
  local self = setmetatable({}, LootProcess)
  debug("New LootProcess")
  -- Lich's NilClass patch makes missing-map reads flow silently
  -- (nil['key'] -> nil); base.yaml even DEFAULTS thanatology.ritual_type
  -- to nil-empty. Map settings therefore read through `or {}` — the
  -- constructor's real Lich crash is the loot_delay Time-nil arithmetic
  -- below (SetupProcess cycle_armors_time precedent).
  local skinning = setting("skinning") or {}

  self.worn_trashcan = setting("character.trash_container")
  if tostring(self.worn_trashcan or "") == "" then
    self.worn_trashcan = setting("worn_trashcan")
  end
  dbg("  @worn_trashcan: ", self.worn_trashcan)

  self.worn_trashcan_verb = setting("character.trash_container_verb")
  if tostring(self.worn_trashcan_verb or "") == "" then
    self.worn_trashcan_verb = setting("worn_trashcan_verb")
  end
  dbg("  @worn_trashcan_verb: ", self.worn_trashcan_verb)

  self.skin = skinning["skin"] or false
  dbg("  @skin: ", self.skin)

  self.dissect = skinning["dissect"] or false
  dbg("  @dissect: ", self.dissect)

  self.dissect_priority = skinning["dissect_priority"]
  dbg("  @dissect_priority: ", self.dissect_priority)

  self.dissect_for_thanatology = skinning["dissect_for_thanatology"] or false
  dbg("  @dissect_for_thanatology: ", self.dissect_for_thanatology)

  self.dissect_retry_once = skinning["dissect_retry_once"] or false
  dbg("  @dissect_retry_once: ", self.dissect_retry_once)

  self.dissect_cycle_skills = {}
  if self.dissect_for_thanatology then
    self.dissect_cycle_skills[#self.dissect_cycle_skills + 1] = "Thanatology"
  end
  if self.dissect then
    self.dissect_cycle_skills[#self.dissect_cycle_skills + 1] = "First Aid"
  end
  if self.skin then
    self.dissect_cycle_skills[#self.dissect_cycle_skills + 1] = "Skinning"
  end
  dbg("  @dissect_cycle_skills: ", self.dissect_cycle_skills)

  -- Setting to determine whether to always arrange, regardless of skinning
  -- or dissecting. Defaulting to true to keep existing behaviour (.lic).
  if skinning["arrange_for_dissect"] == nil then
    self.arrange_for_dissect = true
  else
    self.arrange_for_dissect = skinning["arrange_for_dissect"]
  end
  dbg("  @arrange_for_dissect: ", self.arrange_for_dissect)

  self.arrange_all = skinning["arrange_all"] or false
  dbg("  @arrange_all: ", self.arrange_all)

  if self.arrange_all then
    self.arrange_count = 1
  else
    self.arrange_count = skinning["arrange_count"] or 0
  end
  dbg("  @arrange_count: ", self.arrange_count)

  self.tie_bundle = skinning["tie_bundle"] or false
  dbg("  @tie_bundle: ", self.tie_bundle)

  self.arrange_types = skinning["arrange_types"] or {}
  dbg("  @arrange_types: ", self.arrange_types)

  -- Transformer phase-3 composed list: settings.lootables is ALWAYS
  -- base items-data lootables + box + gem + scroll nouns
  -- + loot_additions - loot_subtractions (uniq); a raw `lootables:` key
  -- in the profile is overwritten by Lich, so it is ignored here too.
  local composed, seen = {}, {}
  for _, source in ipairs({ dr_combat_data.lootables, dr_combat_data.box_nouns,
                            dr_combat_data.gem_nouns,
                            dr_combat_data.scroll_nouns,
                            setting("loot_additions") or {} }) do
    for _, entry in ipairs(source) do
      if not seen[entry] then
        seen[entry] = true
        composed[#composed + 1] = entry
      end
    end
  end
  for _, entry in ipairs(setting("loot_subtractions") or {}) do
    array_delete(composed, entry)
  end
  self.lootables = composed
  dbg("  @lootables: ", self.lootables)

  local thanatology = setting("thanatology") or {}
  -- Ruby nil.downcase -> nil (NilClass patch); ritual_type nil is the
  -- base.yaml default for every non-necromancer.
  local ritual_type = thanatology["ritual_type"]
  self.ritual_type = ritual_type and string.lower(ritual_type) or nil
  dbg("  @ritual_type: ", self.ritual_type)

  self.cycle_rituals = self.ritual_type == "cycle"
  dbg("  @cycle_rituals: ", self.cycle_rituals)

  self.dissect_and_butcher = setting("dissect_and_butcher")
  dbg("  @dissect_and_butcher: ", self.dissect_and_butcher)

  -- Optional cap on butchers per corpse. nil = butcher until exhausted
  -- ("much too battered..."). Set to 1 for legacy one-butcher-then-dissect
  -- when dissect_and_butcher and ritual_type is not butcher.
  self.butcher_count = thanatology["butcher_count"]
  dbg("  @butcher_count: ", self.butcher_count)

  self.rituals = dr_combat_data.rituals
  dbg("  @rituals: ", self.rituals)

  self.redeemed = setting("necro_redeemed")
  dbg("  @redeemed: ", self.redeemed)

  self.force_rituals = setting("necro_force_rituals")
  dbg("  @force_rituals: ", self.force_rituals)

  self.last_ritual = nil
  dbg("  @last_ritual: ", self.last_ritual)

  -- necro_heal requires CF and/or devour to make it a reality.
  local necromancer_healing = setting("necromancer_healing") or {}
  self.necro_heal = (thanatology["heal"]
    and (necromancer_healing["Consumed Flesh"]
         or necromancer_healing["Devour"]))
    or false
  dbg("  @necro_heal: ", self.necro_heal)

  self.necro_store = thanatology["store"] or false
  dbg("  @necro_store: ", self.necro_store)

  self.necro_container = thanatology["harvest_container"]
  dbg("  @necro_container: ", self.necro_container)

  if self.necro_container then
    self.current_harvest_count =
      #equipment.rummage("C material", self.necro_container)
  end
  dbg("  @current_harvest_count: ", self.current_harvest_count)

  self.necro_count = thanatology["harvest_count"] or 0
  dbg("  @necro_count: ", self.necro_count)

  self.make_zombie = (setting("zombie") or {})["make"]
  dbg("  @make_zombie: ", self.make_zombie)

  self.make_bonebug = (setting("bonebug") or {})["make"]
  dbg("  @make_bonebug: ", self.make_bonebug)

  self.necro_corpse_priority = setting("necro_corpse_priority")
  dbg("  @necro_corpse_priority: ", self.necro_corpse_priority)

  self.wound_level_threshold =
    necromancer_healing["wound_level_threshold"] or 1
  dbg("  @wound_level_threshold: ", self.wound_level_threshold)

  self.gem_nouns = dr_combat_data.gem_nouns
  dbg("  @gem_nouns: ", self.gem_nouns)

  self.tie_pouch = setting("tie_gem_pouches")
  dbg("  @tie_pouch: ", self.tie_pouch)

  self.spare_gem_pouch_container = setting("spare_gem_pouch_container")
  dbg("  @spare_gem_pouch_container: ", self.spare_gem_pouch_container)

  self.full_pouch_container = setting("full_pouch_container")
  dbg("  @full_pouch_container: ", self.full_pouch_container)

  self.gem_pouch_adjective = setting("gem_pouch_adjective")
  dbg("  @gem_pouch_adjective: ", self.gem_pouch_adjective)

  self.gem_pouch_noun = setting("gem_pouch_noun")
  dbg("  @gem_pouch_noun: ", self.gem_pouch_noun)

  self.autoloot_container = setting("autoloot_container")
  dbg("  @autoloot_container: ", self.autoloot_container)

  self.autoloot_gems = setting("autoloot_gems")
  dbg("  @autoloot_gems: ", self.autoloot_gems)

  self.autoloot_fill_gem_pouch_delay =
    setting("autoloot_fill_gem_pouch_delay")
  dbg("  @autoloot_fill_gem_pouch_delay: ",
      self.autoloot_fill_gem_pouch_delay)

  -- Seeded NOW (not expired) — the first autoloot fill waits a full delay.
  self.autoloot_fill_gem_pouch_timer = os.time()
  dbg("  @autoloot_fill_gem_pouch_timer: ",
      self.autoloot_fill_gem_pouch_timer)

  self.loot_delay = setting("loot_delay")
  dbg("  @loot_delay: ", self.loot_delay)

  -- Time.now - @loot_delay: first loot is allowed immediately. A nil
  -- loot_delay crashes exactly as Ruby's Time - nil would.
  self.loot_timer = os.time() - self.loot_delay
  dbg("  @loot_timer: ", self.loot_timer)

  self.loot_bodies = setting("loot_bodies")
  dbg("  @loot_bodies: ", self.loot_bodies)

  self.loot_specials = setting("loot_specials")
  dbg("  @loot_specials: ", self.loot_specials)

  -- Static autoloot knowledge (user decision 2026-09-08, replaces the
  -- ground scan): the Studio says whether an autolooter is worn and which
  -- categories it takes; looting goes off that and the game's "was
  -- carrying" line, never off what lies on the ground.
  self.autoloot = setting("autoloot") == true
  self.autoloot_items = {}
  for _, category in ipairs(setting("autoloot_items") or {}) do
    self.autoloot_items[#self.autoloot_items + 1] =
      string.upper(tostring(category))
  end
  dbg("  @autoloot: ", self.autoloot)
  dbg("  @autoloot_items: ", self.autoloot_items)

  self.custom_loot_type = setting("custom_loot_type")
  dbg("  @custom_loot_type: ", self.custom_loot_type)

  self.dump_junk = setting("dump_junk")
  dbg("  @dump_junk: ", self.dump_junk)
  self.dump_timer = os.time() - 300
  self.dump_item_count = setting("dump_item_count")

  self.last_rites = setting("last_rites")
  dbg("  @last_rites: ", self.last_rites)
  self.last_rites_timer = os.time() - 600

  self.corpse_states = {}
  self.corpse_room_uid = nil

  if setting("box_loot_limit") then
    self.box_nouns = dr_combat_data.box_nouns
    self.box_loot_limit = setting("box_loot_limit")
    self.current_box_count = equipment.count_all_boxes()
    dbg("  @current_box_count: ", self.current_box_count)
    dbg("  @box_loot_limit: ", self.box_loot_limit)
  end

  flags.add("using-corpse", "(?i)begins arranging", "(?i)completes arranging",
    "(?i)kneels down briefly and draws a knife",
    "(?i)cruelly into the body and carving out a chunk",
    "(?i)makes additional cuts, purposeful but seemingly at random")
  flags.add("pouch-full",
    "(?i)You think the .* is too full to fit another gem into")
  flags.add("pouch-needs-tie", "You'd better tie it up before putting")
  flags.add("container-full", "(?i)There isn't any more room")
  flags.add("ct-successful-skin", "(?i)^You carefully fit .* into your bundle")
  -- The corpse's contents, straight from the search output. A corpse
  -- with something lodged in it words its carried items "You also find
  -- 6 bronze coins (Lirums)!" after the "Lodged into it was..." line
  -- (Croflux/Ratti 2026-10-02: those coins were left on the ground).
  flags.add("loot-carrying", "(?i)(?:(?:was|were) carrying|You also find) .+")
  flags.add("loot-nothing", "(?i)find nothing of interest",
    "(?i)nothing of interest", "(?i)nothing to loot")
  return self
end

-- "The slayer was carrying 9 copper coins (Lirums), 2 bronze coins
-- (Kronars), 7 silver coins (Lirums), and a tiny blue moonstone!" ->
-- { "9 copper coins", "2 bronze coins", "7 silver coins",
--   "a tiny blue moonstone" }. Plain token walk (the sandbox rejects Lua
-- pattern syntax): an item ends at a word carrying a trailing comma or
-- at an "and" that starts the next item (followed by an article or a
-- number); parenthesized currency notes are dropped.
local function parse_loot_line(text)
  local capture = dr.captures("(?i)(?:(?:was|were) carrying|You also find) (.+?)[!.]?\\s*$",
                              tostring(text or ""))
  if not capture then return {} end
  local items, current = {}, {}
  local function flush()
    if #current > 0 then
      items[#items + 1] = table.concat(current, " ")
      current = {}
    end
  end
  local words = equipment.split_words(capture[2])
  for index, raw in ipairs(words) do
    local word = raw
    local ends_item = false
    if string.sub(word, -1) == "," then
      word = string.sub(word, 1, -2)
      ends_item = true
    end
    if string.sub(word, 1, 1) == "(" then
      word = ""
    end
    if word == "and" then
      local next_word = string.lower(tostring(words[index + 1] or ""))
      if next_word == "a" or next_word == "an" or next_word == "some"
          or next_word == "the" or tonumber(next_word) ~= nil then
        flush()
        word = ""
      end
    end
    if word ~= "" then current[#current + 1] = word end
    if ends_item then flush() end
  end
  flush()
  return items
end
processes.parse_loot_line = parse_loot_line

-- Category of one looted item, by the noun lists the port already has.
-- Only these five kinds can be told apart from a name; everything else
-- is ITEMS (documented in the Studio help for Autoloot items).
function LootProcess:loot_category(noun)
  noun = string.lower(tostring(noun or ""))
  if noun == "coins" or noun == "coin" then return "COINS" end
  if array_includes(self.gem_nouns or dr_combat_data.gem_nouns or {}, noun) then
    return "GEMS"
  end
  if array_includes(dr_combat_data.box_nouns or {}, noun) then return "BOXES" end
  if array_includes(dr_combat_data.scroll_nouns or {}, noun) then
    return "SCROLLS"
  end
  if noun == "nugget" or noun == "bar" or noun == "ingot" then
    return "METALS"
  end
  return "ITEMS"
end

function LootProcess:autolooted(category)
  if not self.autoloot then return false end
  return array_includes(self.autoloot_items or {}, "ALL")
      or array_includes(self.autoloot_items or {}, category)
end

-- After a successful search: stow the lootable items the game named in
-- its "was carrying" line that the configured autolooter does NOT take.
-- Replaces the Lich ground scan (stow_lootables over DRRoom.room_objs)
-- at the user's direction 2026-09-08: the scan mistook a dropped hauberk
-- "with a large silver dragon upon the chest" for a chest and spammed
-- "stow chest", and with an autolooter on every character it never
-- found anything real. The detail line follows "You search" in the same
-- game response; wait for it briefly rather than reading before it lands.
function LootProcess:stow_loot_from_search(game_state)
  local carrying = nil
  local waited = 0
  while waited <= 500 do
    local ok, result = pcall(dr.watch.get, "loot-carrying")
    if ok and type(result) == "table" and result.reason == "match"
        and result.match ~= nil then
      carrying = tostring(result.match)
      break
    end
    if flags.active("loot-nothing") then break end
    dr.wait_ms(25)
    waited = waited + 25
  end
  if not carrying then return end

  local pair = { equipment.left_hand(), equipment.right_hand() }
  local tried_loot = false
  for _, item_text in ipairs(parse_loot_line(carrying)) do
    local noun = equipment.get_noun(item_text)
    local category = self:loot_category(noun)
    if self:autolooted(category) then
      debug("loot: " .. item_text .. " (" .. category .. ") autolooted")
    elseif category == "GEMS" then
      -- Every gem the search names is one "stow gem" (user decision
      -- 2026-09-09). The named form ("stow crystal") hit the crystal the
      -- character wears, and Lich's "stow gem" fallback then took the
      -- wrong gem off the ground, leaving the crystal and a stray
      -- "stow turquoise" (Brachius, live). The generic noun never
      -- collides with worn gear and the count is bounded by the line.
      tried_loot = true
      debug("loot: " .. item_text .. " (GEMS) -> stow gem")
      game_state:sheath_whirlwind_offhand()
      -- Real noun for drop/tie/bookkeeping; "gem" only in the command.
      self:stow_loot(noun, game_state, "gem")
      game_state:wield_whirlwind_offhand()
    else
      -- Same lootables test as Lich (item words in order, anchored at
      -- the end), applied to the named item instead of the room list.
      local matched = nil
      for _, item in ipairs(self.lootables or {}) do
        if game_state:lootable(item)
            and not (array_includes(self.box_nouns or {}, item)
                     and self.box_loot_limit and self:at_box_limit()) then
          local item_reg = table.concat(equipment.split_words(item), ".*")
          if dr.match("\\b" .. item_reg .. "$", item_text) then
            matched = item
            break
          end
        end
      end
      if matched then
        tried_loot = true
        debug("loot: " .. item_text .. " (" .. category .. ") -> stow "
          .. matched)
        game_state:sheath_whirlwind_offhand()
        self:stow_loot(matched, game_state)
        game_state:wield_whirlwind_offhand()
      else
        debug("loot: " .. item_text .. " (" .. category
          .. ") is not a lootable; left")
      end
    end
  end
  if not tried_loot then return end

  dr.wait_ms(1000)
  if equipment.left_hand() ~= pair[1]
      or equipment.right_hand() ~= pair[2] then
    -- Mitigating a race condition when wand-watcher or another script
    -- pauses combat-trainer while it's looting, then resumes mid-function:
    -- glance to force the hand variables to refresh before we take action
    -- (.lic comment).
    exchange("glance", { "(?i)You glance .*" })
  end
  if equipment.left_hand() ~= pair[1]
      and not equipment.listed_item(equipment.left_hand()) then
    message("Out of room, failed to store: " .. interp(equipment.left_hand()))
    local noun = equipment.left_hand_noun()
    game_state:unlootable(noun and string.lower(noun) or nil)
    dr.items.dispose_trash(equipment.left_hand())
  end
  if equipment.right_hand() ~= pair[2]
      and not equipment.listed_item(equipment.right_hand()) then
    message("Out of room, failed to store: " .. interp(equipment.right_hand()))
    local noun = equipment.right_hand_noun()
    game_state:unlootable(noun and string.lower(noun) or nil)
    dr.items.dispose_trash(equipment.right_hand())
  end
end

function LootProcess:refresh_corpses(game_state)
  local corpses = dead_creature_records()
  local room = dr.field("room") or {}
  local room_uid = tostring((corpses[1] and corpses[1].room_uid)
    or room.number or "")
  if self.corpse_room_uid ~= room_uid then
    self.corpse_states = {}
    self.corpse_room_uid = room_uid
  end

  local present = {}
  for _, corpse in ipairs(corpses) do
    local key = corpse.id or corpse.fallback_key
    present[key] = true
    -- Free-for-all (user decision 2026-08-27): every dead corpse is fair
    -- game — the GAME referees ownership by refusing non-owners (one
    -- instant failure, handled as a terminal below). The only skip is
    -- the shared processed flag another character set after succeeding;
    -- probed once here at first sight, once more before processing.
    if self.corpse_states[key] == nil then
      if game_state:corpse_processed_elsewhere(corpse.id) then
        self.corpse_states[key] = { state = "processed", corpse = corpse }
      else
        self.corpse_states[key] = { state = "queued", corpse = corpse }
      end
    else
      self.corpse_states[key].corpse = corpse
    end
  end
  for key in pairs(self.corpse_states) do
    if not present[key] then self.corpse_states[key] = nil end
  end
end

function LootProcess:next_corpse(game_state)
  self:refresh_corpses(game_state)
  for _, corpse in ipairs(dead_creature_records()) do
    local entry = self.corpse_states[corpse.id or corpse.fallback_key]
    if entry and entry.state == "queued" then return entry end
  end
  return nil
end

function LootProcess:corpse_loot_command(corpse_ref)
  return trim("loot " .. interp(self.custom_loot_type)
    .. " " .. interp(corpse_ref))
end

function LootProcess:corpse_result_terminal(result)
  return corpse_result_terminal(result)
end

function LootProcess:execute(game_state)
  dr.wait_roundtime()
  local room_objs = room_objects()
  -- A "junk" pile lowers the threshold so we dump sooner, but this must be
  -- a per-tick local; mutating @dump_item_count compounded it every tick
  -- (.lic comment).
  local dump_threshold = self.dump_item_count
  if array_includes(room_objs, "junk") then
    -- Ruby nil - 3 -> nil (NilClass patch); the dump_junk gate below
    -- short-circuits before a nil threshold is ever compared.
    dump_threshold = dump_threshold and (dump_threshold - 3) or nil
  end
  if (os.time() - self.dump_timer > 300) and self.dump_junk
      and #room_objs >= dump_threshold then
    exchange("DUMP JUNK")
    self.dump_timer = os.time()
  end

  if self.autoloot_container and self.autoloot_gems then
    self:fill_pouch_with_autolooter(game_state)
  end

  game_state.mob_died = false

  -- Looting stows what the search names (stow_loot_from_search inside
  -- dispose_body); the Lich ground sweeps that used to follow are gone.
  self:dispose_body(game_state)

  if (game_state.mob_died or #game_state:npcs() == 0)
      and game_state:finish_killing() then
    for _ = 1, 15 do
      if not flags.active("using-corpse") then break end
      if #dead_room_npcs() == 0 then break end
      dr.wait_ms(1000)
    end
    debug("LootProcess::clean_up")
    game_state:next_clean_up_step()
  end

  -- Catch that game state thinks you need a bundle, but you've
  -- successfully skinned something: likely a marked bundle already made.
  if game_state.need_bundle and flags.active("ct-successful-skin") then
    if self.tie_bundle then
      local lowered_item = nil
      if equipment.right_hand() and equipment.left_hand() then
        lowered_item = equipment.left_hand()
        equipment.lower_item(lowered_item)
      end
      exchange("tie my bundle", { "(?i)TIE the bundle again",
                              "(?i)But this bundle has already been tied off" })
      local tie_result = exchange("tie my bundle", {
        "(?i)you tie the bundle",
        "(?i)But this bundle has already been tied off",
        "(?i)You don't seem to be able to do that right now",
      })
      -- Ruby: result =~ /you tie the bundle|already been tied off/
      -- (case-SENSITIVE regex over the actual-cased match).
      if tie_result:find("you tie the bundle", 1, true)
          or tie_result:find("already been tied off", 1, true) then
        while true do
          local adjust = exchange("adjust my bundle", {
            "^You adjust your .*", "You'll need a free hand for that",
          })
          if dr.match("You adjust your .* bundle so that you can more easily",
                      adjust) then
            break
          end
          if equipment.right_hand() and equipment.left_hand() then
            equipment.lower_item(equipment.left_hand())
            while true do
              local inner = exchange("adjust my bundle", { "^You adjust your .*" })
              if dr.match(
                  "You adjust your .* bundle so that you can more easily",
                  inner) then
                break
              end
            end
            exchange("lift")
            exchange("bundle")
            break
          end
        end
        game_state.need_bundle = false
      end
      if lowered_item then equipment.drci_get_item(lowered_item) end
    else
      game_state.need_bundle = false
    end
  end

  if game_state:finish_spell_casting() or game_state:stowing() then
    return true
  end
  return false
end

function LootProcess:fill_pouch_with_autolooter(game_state)
  if not ((os.time() - self.autoloot_fill_gem_pouch_timer)
          > self.autoloot_fill_gem_pouch_delay) then
    return
  end
  if not (equipment.left_hand() == nil
          or game_state.currently_whirlwinding) then
    return
  end

  if game_state.currently_whirlwinding then
    game_state:sheath_whirlwind_offhand()
  end

  equipment.drci_fill_gem_pouch_with_container(
    self.gem_pouch_adjective,
    self.gem_pouch_noun,
    self.autoloot_container,
    self.full_pouch_container,
    self.spare_gem_pouch_container,
    self.tie_pouch)

  self.autoloot_fill_gem_pouch_timer = os.time()

  if game_state.currently_whirlwinding then
    game_state:wield_whirlwind_offhand()
  end
end

-- `item` is the real noun the game resolves ("iolite"): it drives the
-- drop on a full pouch, the in-hand check on a tie, and the unlootable
-- bookkeeping. `command_noun` (optional) is only what the STOW command
-- says; the search path passes "gem" so worn gear never collides. Passing
-- "gem" as the item sent "drop my gem" -> "What were you referring to?",
-- the hand stayed full and the pouch swap refused (Alaint 2026-09-12).
-- The gem a hand is ACTUALLY holding. "stow gem" is a ground-pickup verb
-- and lets the GAME choose which gem it grabs, so the gem in hand is
-- routinely not the one the loot loop is tracking. Live 2026-09-15:
-- Alaint held a grey pearl while the script kept asking for the beryl,
-- was refused twice for want of a free hand, and binned the pearl. Every
-- step after the pickup names what is really held (user law: "stow gem"
-- is only for stowing gems off the loot results).
function LootProcess:held_gem_noun()
  local nouns = self.gem_nouns or dr_combat_data.gem_nouns or {}
  local right = equipment.right_hand_noun()
  if right ~= nil and array_includes(nouns, right) then return right end
  local left = equipment.left_hand_noun()
  if left ~= nil and array_includes(nouns, left) then return left end
  return nil
end

function LootProcess:gem_pouch_reference()
  local adjective = self.gem_pouch_adjective
  local noun = self.gem_pouch_noun or "pouch"
  if adjective == nil or adjective == "" then return noun end
  return adjective .. " " .. noun
end

function LootProcess:stow_loot(item, game_state, command_noun)
  flags.reset("pouch-full")
  flags.reset("pouch-needs-tie")
  flags.reset("container-full")

  local special = nil
  for _, entry in ipairs(self.loot_specials or {}) do
    if entry["name"] == item then
      special = entry
      break
    end
  end
  if special and drci_get_item_unsafe(item) then
    if equipment.drci_put_away_item(item, special["bag"]) then return end
  end

  local result = exchange("stow " .. interp(command_noun or item), STOW_LOOT_ARMS)
  if result == "already in your inventory" then
    if array_includes(self.gem_nouns, item) then
      exchange("stow gem", {
        "(?i)You pick up", "(?i)You get", "(?i)You need a free hand",
        "(?i)You just can't", "(?i)push you over the item limit",
        "(?i)You stop as you realize the .* is not yours", "(?i)Stow what",
        "(?i)already in your inventory",
      })
    elseif array_includes(self.box_nouns or {}, item) then
      local item_reg = table.concat(equipment.split_words(item), ".*")
      local matched = nil
      for _, obj in ipairs(room_objects()) do
        if dr.match("\\b" .. item_reg .. "$", obj) then
          matched = obj
          break
        end
      end
      -- Ruby .first.split.last(2).join(' '); a nil grep hit nil-flows
      -- (NilClass) into a bare "stow " resend.
      local shortened = nil
      if matched then
        local words = equipment.split_words(matched)
        if #words >= 2 then
          shortened = words[#words - 1] .. " " .. words[#words]
        else
          shortened = words[#words]
        end
      end
      return self:stow_loot(shortened, game_state)
    else
      exchange("stow other " .. interp(item), STOW_LOOT_ARMS)
    end
  elseif result == "You pick up" or result == "You get" then
    if self.box_loot_limit and array_includes(self.box_nouns or {}, item) then
      self.current_box_count = self.current_box_count + 1
    end
  end
  dr.wait_ms(250)
  if flags.active("container-full") then
    exchange("drop " .. interp(item), { "(?i)You drop" })
    game_state:unlootable(item)
  end

  -- Pouch just needs tying: tie it, then put THAT gem in, named. The
  -- gem is already in a hand (the game picked it up before refusing to
  -- pouch it), so this is a PUT, never a "stow" — stow would go looking
  -- for another gem on the ground and answer "You need a free hand".
  if flags.active("pouch-needs-tie") then
    equipment.drci_tie_gem_pouch(self.gem_pouch_adjective, self.gem_pouch_noun)
    local held = self:held_gem_noun()
    if held == nil then
      -- Nothing gem-like in hand: the pickup never happened, so the
      -- ordinary stow is still the right command.
      exchange("stow " .. interp(item), STOW_LOOT_ARMS)
      return
    end
    exchange("put my " .. held .. " in my " .. self:gem_pouch_reference(), {
      "(?i)You put", "(?i)You open", "(?i)You need a free hand",
      "(?i)You just can't", "(?i)push you over the item limit",
      "(?i)better tie it up before putting", "(?i)What were",
    })
    return
  end

  if not flags.active("pouch-full") then return end

  -- The gem is in a hand and the pouch is full. Free the hand by name,
  -- swap in the new pouch, then pick THAT gem back up and put it in.
  -- Naming it throughout is what stops a battlefield full of other
  -- gems (or a mis-tracked item) from costing us the one we are holding.
  local held_gem = self:held_gem_noun() or (item and last_word(item)) or item
  exchange("drop my " .. interp(held_gem), { "(?i)You drop", "(?i)What were" })
  if not self.spare_gem_pouch_container then
    game_state:unlootable(item)
    return
  end
  if not equipment.drci_swap_out_full_gempouch(
      self.gem_pouch_adjective,
      self.gem_pouch_noun,
      self.full_pouch_container,
      self.spare_gem_pouch_container,
      self.tie_pouch) then
    game_state:unlootable(item)
    return
  end

  -- Pick the SAME gem back up and put it in the fresh pouch.
  if not equipment.drci_get_item(held_gem) then
    message("Could not pick " .. interp(held_gem)
            .. " back up after swapping gem pouches.")
    game_state:unlootable(item)
    return
  end
  exchange("put my " .. held_gem .. " in my " .. self:gem_pouch_reference(), {
    "(?i)You put", "(?i)You open", "(?i)You need a free hand",
    "(?i)You just can't", "(?i)push you over the item limit",
    "(?i)better tie it up before putting", "(?i)What were",
  })
end

function LootProcess:at_box_limit()
  if not self.box_loot_limit then return false end
  return self.current_box_count >= self.box_loot_limit
end

function LootProcess:should_perform_ritual(game_state)
  if not combat_state.necromancer() then return false end
  if not self.ritual_type then return false end
  if game_state:necro_casting() then return false end
  if self.force_rituals then return true end
  if self.ritual_type == "cycle" then return true end
  if self.ritual_type == "butcher"
      and combat_state.skill_xp("Thanatology") < 32 then
    return true
  end
  if self.ritual_type == "dissect"
      and combat_state.skill_xp("First Aid") < 32 then
    return true
  end
  if self.ritual_type == "harvest"
      and combat_state.skill_xp("Skinning") < 32 then
    return true
  end
  if combat_state.skill_xp("Thanatology") < 32 then return true end
  return false
end

function LootProcess:determine_next_ritual()
  if not self.cycle_rituals then return nil end

  local next_ritual
  if combat_state.skill_xp("Skinning") > 31
      and combat_state.skill_xp("First Aid") > 31
      and combat_state.skill_xp("Thanatology") > 31 then
    if self.dissect_and_butcher then
      next_ritual = "butcher"
    else
      next_ritual = "dissect"
    end
  elseif combat_state.skill_xp("Skinning")
      < combat_state.skill_xp("First Aid") then
    next_ritual = "harvest"
  elseif self.dissect_and_butcher then
    next_ritual = "butcher"
  else
    next_ritual = "dissect"
  end
  return next_ritual
end

function LootProcess:check_rituals(game_state, corpse)
  if not combat_state.necromancer() then return true end

  local mob_noun = corpse.noun or corpse.target_name
  local corpse_ref = corpse.reference
  if game_state:is_construct(mob_noun) then return true end

  dbg("  should_perform_ritual? ", self:should_perform_ritual(game_state))
  if self.last_ritual == nil then
    if self.necro_corpse_priority == "pet" then
      debug("Prioritizing pet creation over healing")
      self:check_necro_pet(mob_noun, corpse_ref, game_state)
      self:check_necro_heal(mob_noun, corpse_ref, game_state)
    elseif self.necro_corpse_priority == "heal"
        or not self.necro_corpse_priority then
      debug("Prioritizing healing over pet creation")
      self:check_necro_heal(mob_noun, corpse_ref, game_state)
      self:check_necro_pet(mob_noun, corpse_ref, game_state)
    end
    local ritual
    if self.redeemed then
      ritual = "dissect"
    elseif self.current_harvest_count < self.necro_count then
      ritual = "harvest"
    elseif self.cycle_rituals then
      ritual = self:determine_next_ritual()
    elseif self.ritual_type == "dissect" and self.dissect_and_butcher then
      ritual = "butcher"
    else
      ritual = self.ritual_type
    end
    if self:should_perform_ritual(game_state) then
      self:do_necro_ritual(mob_noun, corpse_ref, ritual, game_state)
    end
  end
  if self.last_ritual == "consume" or self.last_ritual == "harvest"
      or self.last_ritual == "dissect" then
    return false
  end

  return true
end

function LootProcess:check_necro_heal(mob_noun, corpse_ref, game_state)
  if self.necro_heal and not game_state:necro_casting() then
    game_state.wounds = dr.health.check().wounds
    dbg("Severity to Wounds: ", game_state.wounds)
    dbg("wound_level_threshold: ", self.wound_level_threshold)
    if #game_state.wounds > 0 then
      -- Ruby wounds is a severity-keyed Hash (wounds.keys.max); the engine
      -- returns a flat {severity, scar, text} array — take max severity.
      local max_severity = 0
      for _, wound in ipairs(game_state.wounds) do
        if wound.severity > max_severity then max_severity = wound.severity end
      end
      -- If Devour is active, stop a (second) consume from being requested —
      -- previously caused problems downstream with the consume flag set but
      -- no CF/devour cast to clear, blocking looting (.lic comment).
      if self.wound_level_threshold <= max_severity
          and not combat_state.spell_active("Devour") then
        self:do_necro_ritual(mob_noun, corpse_ref, "consume", game_state)
        return false
      end
    end
  end
end

function LootProcess:check_necro_pet(mob_noun, corpse_ref, game_state)
  if self.make_zombie and not game_state:necro_casting()
      and not game_state:cfb_active() then
    debug("Making zombie")
    self:do_necro_ritual(mob_noun, corpse_ref, "arise", game_state)
    return false
  end
  if self.make_bonebug and not game_state:necro_casting()
      and not game_state:cfw_active() then
    debug("Making bone bug")
    self:do_necro_ritual(mob_noun, corpse_ref, "arise", game_state)
    return false
  end
end

function LootProcess:do_necro_ritual(mob_noun, corpse_ref, ritual, game_state)
  if not combat_state.necromancer() then return end
  if not ritual then return end
  if game_state:is_construct(mob_noun) then return end

  debug("Attempting necromancer ritual " .. interp(ritual) .. " on "
        .. interp(mob_noun))

  if ritual == "butcher" then
    self:butcher_corpse(mob_noun, corpse_ref, ritual, game_state)
    debug("Last ritual performed: " .. tostring(self.last_ritual))
    return
  end

  if ritual == "consume" or ritual == "harvest" or ritual == "arise" then
    self:do_necro_ritual(mob_noun, corpse_ref, "preserve", game_state)
  end
  local R = self.rituals
  local result = exchange(
    "perform " .. interp(ritual) .. " on " .. interp(corpse_ref),
    flatten(ci_arms(R.arise), ci_arms(R.preserve), ci_arms(R.dissect),
            ci_arms(R.harvest), ci_arms(R.consume), ci_arms(R.construct),
            ci_arms(NECRO_WRONG_CORPSE_MATCHERS), ci_arms(R.failures)))
  debug(result)
  if result == R.arise[1] then
    debug("Detected arise messaging")
    if self.make_zombie and not game_state:cfb_active() then
      game_state.prepare_nr = true
    end
    if self.make_zombie and not game_state:cfb_active() then
      game_state.prepare_cfb = true
    end
    if self.make_bonebug and not game_state:cfw_active() then
      game_state.prepare_cfw = true
    end
    self.last_ritual = ritual
  elseif result == R.preserve[1] or result == R.dissect[1] then
    debug("Detected preserve or dissect messaging")
    self.last_ritual = ritual
  elseif result == R.consume[1] then
    debug("Detected consume messaging")
    self.last_ritual = ritual
    if self.necro_heal then game_state.prepare_consume = true end
  elseif result == R.harvest[1] then
    debug("Detected harvest messaging")
    self.last_ritual = ritual
    dr.wait_roundtime()
    self:necro_harvest_check()
  elseif result == R.construct[1] then
    debug("Detected an attempt to do ritual on a construct")
    game_state:add_construct(mob_noun)
  elseif array_includes(NECRO_WRONG_CORPSE_MATCHERS, result) then
    message("*** combat-trainer: " .. interp(ritual)
            .. " failed - wrong/missing corpse target (tried '"
            .. interp(mob_noun) .. "')")
  elseif array_includes(R.failures, result) then
    debug("Failure detected")
  end
  debug("Last ritual performed: " .. tostring(self.last_ritual))
end

function LootProcess:butcher_corpse(mob_noun, corpse_ref, ritual, game_state)
  if ritual ~= "butcher" then return end

  debug("Butchering the " .. interp(mob_noun) .. "'s corpse!")
  -- Order: preserve -> butcher until exhausted -> dissect (if
  -- dissect_and_butcher). Natural stop: "much too battered and beat up to
  -- extract any body parts from." Optional thanatology.butcher_count caps
  -- butchers before that. Legacy one-shot only when dissect_and_butcher,
  -- ritual_type != butcher, and butcher_count == 1 (.lic comment).
  local single_butcher = self.dissect_and_butcher
    and self.ritual_type ~= "butcher" and self.butcher_count == 1
  if single_butcher then debug(" Only butchering it once!") end

  -- Butcher-exhausted: stop butchering but the corpse may still accept
  -- dissection.
  local butcher_exhausted = {
    "much too battered and beat up to extract any body parts from",
    "renders it useless for butchering",
  }
  -- Corpse ruined for further rituals - skip dissect.
  local corpse_ruined_for_rituals = {
    "You realize the unfortunate butchery ruins the body for any further attempts at rituals",
    "A failed or completed ritual has rendered this corpse unusable for your purpose",
    "prevents a meaningful dissection",
  }

  equipment.stow_weapon(game_state:weapon_name())

  -- Preserve first - extends part decay and marks the corpse for butchery.
  self:do_necro_ritual(mob_noun, corpse_ref, "preserve", game_state)

  local butchers_done = 0
  local skip_dissect = false
  local R = self.rituals
  while true do
    local result = exchange(
      "perform " .. interp(ritual) .. " on " .. interp(corpse_ref),
      flatten(ci_arms(R.butcher), ci_arms(NECRO_WRONG_CORPSE_MATCHERS),
              ci_arms(R.failures), ci_arms(R.construct)))
    if result:find(R.construct[1], 1, true) then
      game_state:add_construct(mob_noun)
    end
    if result:find(R.butcher[1], 1, true) then
      self.last_ritual = "butcher"
    end

    if result == "" or result:find(R.construct[1], 1, true) then
      skip_dissect = true
      break
    end

    if necro_wrong_corpse_target(result) then
      message("*** combat-trainer: " .. interp(ritual)
              .. " failed - wrong/missing corpse target (tried '"
              .. interp(mob_noun) .. "')")
      skip_dissect = true
      break
    end

    if any_included(butcher_exhausted, result) then
      debug("  Butcher exhausted (" .. result .. "); continuing to dissect")
      break
    end

    if any_included(corpse_ruined_for_rituals, result) then
      debug("  Corpse ruined for rituals (" .. result .. "); skipping dissect")
      skip_dissect = true
      break
    end

    if any_included(R.failures, result) then
      skip_dissect = true
      break
    end

    if equipment.right_hand() then
      -- A still-wielded weapon (stow failed) must never be dropped as a
      -- body part (user 2026-09-14).
      local protected, protected_name = dr.items.is_protected(equipment.right_hand())
      if protected then
        dr.log("REFUSED butcher drop of '" .. tostring(equipment.right_hand())
               .. "': it matches the protected item '" .. tostring(protected_name) .. "'")
        break
      end
      exchange("drop my " .. equipment.right_hand(), {
        "(?i)You drop", "(?i)You discard", "(?i)Please rephrase",
        "(?i)What were you referring to",
      })
    end
    butchers_done = butchers_done + 1
    if single_butcher then break end
    if self.butcher_count and butchers_done >= self.butcher_count then
      break
    end
  end

  -- Dissect last when requested and the corpse is still usable.
  if self.dissect_and_butcher and not skip_dissect then
    self:do_necro_ritual(mob_noun, corpse_ref, "dissect", game_state)
  end
  equipment.wield_weapon(game_state:weapon_name(), game_state:weapon_skill())
end

function LootProcess:necro_harvest_check()
  if not self.necro_store then
    debug("Store material: false, dropping harvested material")
    exchange("drop material", { "(?i)you discard it" })
    return
  end

  local quality = exchange("glance", { "(?i)You glance down.*" })
  -- Ruby quality['great'] is String#[] substring-or-nil.
  if quality:find("great", 1, true) or quality:find("excellent", 1, true)
      or quality:find("perfect", 1, true)
      or quality:find("flawless", 1, true) then
    debug("Harvested high quality material.")
  else
    exchange("drop material", { "(?i)you discard it" })
    debug("Dropped low quality material.")
    return
  end

  debug("Store material: true, checking count of stored material")
  if self.current_harvest_count >= self.necro_count then
    exchange("drop material", { "(?i)you discard it" })
    debug("Already full on stored material, dropping harvested material.")
    return
  end

  local result = exchange("put material in my " .. interp(self.necro_container), {
    "(?i)You put", "(?i)material doesn't seem to fit",
  })
  if dr.match("^You put", result) then
    self.current_harvest_count = self.current_harvest_count + 1
  end
  if dr.match("^material doesn't seem to fit", result) then
    exchange("drop material", { "(?i)you discard it" })
  end
end

function LootProcess:dispose_body(game_state)
  if not self.loot_bodies then return end

  local entry = self:next_corpse(game_state)
  if not entry then
    flags.reset("using-corpse")
    self.last_ritual = nil
    return
  end
  if os.time() - self.loot_timer < self.loot_delay then return end

  game_state.mob_died = true
  dr.wait_roundtime()
  if flags.active("using-corpse") then return end

  entry.state = "processing"
  local corpse = entry.corpse
  local mob_noun = corpse.noun or corpse.target_name
  local corpse_ref = corpse.reference

  if (os.time() - self.last_rites_timer > 600) and self.last_rites
      and game_state.blessed_room then
    exchange("pray " .. interp(corpse_ref), {
      "(?i)You beseech your god for mercy", "(?i)You pray fervently",
      "(?i)You continue praying for guidance",
      "(?i)Quietly touching your lips with the tips of your fingers",
      "(?i)murmur a brief prayer for",
    })
    dr.wait_roundtime()
    exchange("recite Meraud, power the holy fires that unleash my righteous"
      .. " vengeance;Chadatru, guide my sword to swing in justice;Everild,"
      .. " give me the power to conquer my enemies;Truffenyi, let me not"
      .. " lose sight of compassion and mercy;Else, I will become like"
      .. " those I despise;Urrem'tier, receive into your fetid grasp these"
      .. " wicked souls;May the Tamsine's realms never know their evil ways"
      .. " again;May all the Immortals guide your faithful soldier "
      .. dr.character() .. ".")
    dr.wait_roundtime()
    self.last_rites_timer = os.time()
    entry.state = "queued"
    return
  end

  game_state:sheath_whirlwind_offhand()

  debug("Selected corpse is: " .. tostring(corpse_ref) .. " ("
    .. tostring(mob_noun) .. ")")
  -- Second probe of the shared flag right before spending commands: a
  -- buddy may have finished this corpse since it was first sighted.
  if game_state:corpse_processed_elsewhere(corpse.id) then
    entry.state = "processed"
    return
  end
  if self:check_rituals(game_state, corpse) then
    if self:skin_or_dissect(mob_noun, corpse_ref, game_state) == "foreign" then
      -- Another character owns this corpse: close it locally and send
      -- NOTHING further at it - the owner's sequence includes the loot.
      entry.state = "processed"
      game_state:wield_whirlwind_offhand()
      return
    end
  end

  game_state:wield_whirlwind_offhand()

  if not game_state:necro_casting() then
    local loot_command = self:corpse_loot_command(corpse_ref)
    local result = ""
    flags.reset("loot-carrying")
    flags.reset("loot-nothing")
    while true do
      -- "The adult wyvern has already been searched for that!" is the
      -- loot-by-id reply when a buddy searched the corpse first (Dehaka
      -- 2026-09-05, Jang 09-07/09-08, Tirax 09-08 — 15 s stall each while
      -- unmatched; upstream #7584 added the same arm). Terminal: done for
      -- everyone.
      result = exchange(loot_command, {
        "(?i)You search", "(?i)I could not find what you were referring to",
        "(?i)and get ready to search it", "(?i)is not yours",
        "(?i)currently being", "(?i)decays away", "(?i)rots away",
        "(?i)already been searched",
      })
      if result ~= "and get ready to search it" then break end
      dr.wait_ms(1000)
      dr.wait_roundtime()
    end
    self.last_ritual = nil
    if corpse_result_terminal(result) then
      -- Success and every game-authoritative terminal (missing, claimed,
      -- decayed, already processed) close this ID. It cannot be re-enqueued
      -- until it disappears from the room roster.
      entry.state = "processed"
      -- Only a completed search (or a corpse gone for everyone) sets the
      -- SHARED flag; a "not yours" refusal stays local — the actual owner
      -- still needs their turn (user decision 2026-08-27).
      if dr.match("(?i)You search", result)
          or dr.match("(?i)decays away", result)
          or dr.match("(?i)rots away", result)
          or dr.match("(?i)already been searched", result) then
        game_state:mark_corpse_processed(corpse.id)
      end
      if dr.match("(?i)You search", result) then
        self:stow_loot_from_search(game_state)
      end
    else
      entry.state = "queued"
    end
  else
    entry.state = "queued"
  end
  self.loot_timer = os.time()
end

function LootProcess:arrange_mob(mob_noun, corpse_ref, game_state)
  if not (self.skin or self.arrange_for_dissect) then return end
  if not (self.arrange_count > 0) then return end
  if not game_state:skinnable(mob_noun) then return end
  if game_state:necro_casting() then return end

  local arranges = 0
  -- Deviation from Lich (user directive 2026-08-26): with no configured
  -- type, send BARE arrange. The game defaults it to skin, and an
  -- explicit "for skin" is REFUSED on creatures that only produce skins
  -- ("cannot be configured to produce..."). "for <type>" is reserved for
  -- a deliberate part/bone entry in arrange_types.
  local arrange_type = self.arrange_types[mob_noun]
  local type_suffix = arrange_type and (" for " .. arrange_type) or ""
  local arrange_message = self.arrange_all
    and ("arrange " .. corpse_ref .. " all" .. type_suffix)
    or ("arrange " .. corpse_ref .. type_suffix)
  -- Corpse-ownership handshake (live-verified 2026-08-27, no game-side
  -- restrictions exist): the FIRST arrange reply tells us who was first.
  -- "You begin"/"You complete"/"You make a mistake" = this corpse is
  -- OURS - set the shared processed flag so buddies skip it. "You
  -- continue"/"That has already been arranged"/"currently being
  -- arranged" on the first attempt = another character started it -
  -- back off entirely, their sequence includes the loot.
  local ownership_decided = false
  while arranges < self.arrange_count do
    -- .lic: flagged rubocop UselessAssignment, but the 'That creature
    -- cannot' arm RESETS it — the loop exits via break arms or the count.
    arranges = arranges + 1
    -- "already been skinned": arrange-by-id on a corpse somebody already
    -- skinned ("The <mob>'s already been skinned, there's no point." per
    -- upstream #7584's capture; our skin arm knows the "has already been
    -- skinned" form). Unmatched it is a 15 s stall. First reply = another
    -- character's corpse -> foreign; later = nothing left to arrange.
    local result = exchange(arrange_message, {
      "(?i)You begin to arrange", "(?i)You continue arranging",
      "(?i)You make a mistake", "(?i)You complete arranging",
      "(?i)That creature cannot", "(?i)That has already been arranged",
      "(?i)Arrange what", "(?i)cannot be skinned",
      "(?i)You make a serious mistake in the arranging process",
      "(?i)The .* is currently being arranged to produce",
      "(?i)already been skinned",
    })
    if not ownership_decided then
      if result == "You begin to arrange"
          or result == "You complete arranging"
          or result == "You make a mistake" then
        ownership_decided = true
        game_state:mark_corpse_processed(
          (string.gsub(tostring(corpse_ref), "#", "")))
      elseif result == "You continue arranging"
          or result == "That has already been arranged"
          or result == "The .* is currently being arranged to produce"
          or result == "already been skinned" then
        return "foreign"
      end
      -- "That creature cannot" (type retry) and the terminal arms leave
      -- ownership undecided; the loop or caller handles them as before.
    end
    if result == "You complete arranging"
        or result == "That has already been arranged"
        or result == "You make a serious mistake in the arranging process"
        or result == "Arrange what"
        or result == "already been skinned" then
      break
    elseif result == "cannot be skinned" then
      game_state:unskinnable(mob_noun)
      array_delete(self.dissect_cycle_skills, "Skinning")
      self.skin = false
      break
    elseif result == "That creature cannot" then
      arranges = 0
      arrange_message = self.arrange_all
        and ("arrange " .. corpse_ref .. " all")
        or ("arrange " .. corpse_ref)
    end
  end
end

function LootProcess:skin_or_dissect(mob_noun, corpse_ref, game_state)
  if not (game_state:dissectable(mob_noun)
          or game_state:skinnable(mob_noun)) then
    return
  end
  if not (self.dissect or self.skin) then return end

  local already_arranged = false

  -- A "foreign" verdict from any step (another character owns this
  -- corpse) aborts the whole sequence including the loot - the owner's
  -- own sequence ends with the loot (user decision 2026-08-27).
  if self.dissect and game_state:dissectable(mob_noun) then
    if self.arrange_for_dissect then
      if self:arrange_mob(mob_noun, corpse_ref, game_state) == "foreign" then
        return "foreign"
      end
      already_arranged = true
    end

    local skill_to_train
    if game_state:skinnable(mob_noun) then
      skill_to_train = game_state:sort_by_rate_then_rank(
        self.dissect_cycle_skills, self.dissect_priority)[1]
    else
      skill_to_train = "First Aid"
    end

    if skill_to_train == "First Aid" or skill_to_train == "Thanatology" then
      if not self:dissected(mob_noun, corpse_ref, game_state) then
        if not already_arranged then
          if self:arrange_mob(mob_noun, corpse_ref, game_state) == "foreign" then
            return "foreign"
          end
        end
        if self.skin then
          if self:check_skinning(mob_noun, corpse_ref, game_state) == "foreign" then
            return "foreign"
          end
        end
      end
    elseif skill_to_train == "Skinning" then
      if not already_arranged then
        if self:arrange_mob(mob_noun, corpse_ref, game_state) == "foreign" then
          return "foreign"
        end
      end
      if self.skin then
        if self:check_skinning(mob_noun, corpse_ref, game_state) == "foreign" then
          return "foreign"
        end
      end
    end
  elseif self.skin and game_state:skinnable(mob_noun) then
    if not already_arranged then
      if self:arrange_mob(mob_noun, corpse_ref, game_state) == "foreign" then
        return "foreign"
      end
    end
    if self:check_skinning(mob_noun, corpse_ref, game_state) == "foreign" then
      return "foreign"
    end
  else
    return
  end
end

function LootProcess:dissected(mob_noun, corpse_ref, game_state)
  if not game_state:dissectable(mob_noun) then return end

  if self.dissect_for_thanatology then
    if combat_state.skill_xp("Thanatology") == 34
        and combat_state.skill_xp("First Aid") == 34 then
      return false
    end
  else
    if combat_state.skill_xp("First Aid") == 34 then return false end
  end

  -- One match list for both sends (Brachius 2026-09-24: no bare commands; the
  -- retry used to go out with no list and lean on the registry file).
  local DISSECT_ARMS = {
    "You'll gain no insights from this attempt",
    "You succeed in dissecting the corpse",
    "(?i)What exactly are you trying to dissect",
    "(?i)You'll learn nothing",
    "(?i)While likely a fascinating study",
    "(?i)You cannot dissect",
    "(?i)would probably object",
    "(?i)should be left alone.",
    "(?i)That'd be a waste of time.",
    "(?i)A skinned creature is worthless",
    "(?i)You do not yet possess the knowledge",
    "(?i)This ritual may only be performed on a corpse",
    "(?i)You learn something",
    "(?i)A failed or completed ritual has rendered",
    "(?i)You realize after a few seconds",
    "(?i)prevents a meaningful dissection",
    "(?i)With less concern than you'd give a fresh corpse",
    "(?i)Rituals do not work upon constructs",
    -- Frost trolls die into "a snow drift" (Brachius 2026-10-04): "The
    -- snow drift seems unsuitable to dissection."
    "(?i)seems unsuitable to dissection",
  }
  local result = exchange("dissect " .. interp(corpse_ref), DISSECT_ARMS)
  if dr.match("You succeed in dissecting the corpse", result)
      or dr.match("You learn something", result, true)
      or result == "With less concern than you'd give a fresh corpse" then
    -- Dissect took: ownership point for dissect-first configs.
    game_state:mark_corpse_processed(
      (string.gsub(tostring(corpse_ref), "#", "")))
    return true
  elseif dr.match("You'll gain no insights from this attempt", result) then
    -- Once more with the same list; a second "no insights" (or anything
    -- else) means the corpse gave nothing, and the loot pass goes on.
    dr.wait_roundtime()
    local again = exchange("dissect " .. interp(corpse_ref), DISSECT_ARMS)
    if dr.match("You succeed in dissecting the corpse", again)
        or dr.match("You learn something", again, true) then
      game_state:mark_corpse_processed(
        (string.gsub(tostring(corpse_ref), "#", "")))
      return true
    end
    return false
  elseif result == "This ritual may only be performed on a corpse"
      or result == "A failed or completed ritual has rendered"
      or result == "You realize after a few seconds"
      or result == "prevents a meaningful dissection" then
    return false
  elseif result == "Rituals do not work upon constructs" then
    game_state:add_construct(mob_noun)
    game_state:undissectable(mob_noun)
    return false
  elseif dr.match("(?i)seems unsuitable to dissection", result) then
    -- This creature only: no more dissects on it this hunt, every other
    -- creature is still dissected.
    game_state:undissectable(mob_noun)
    return false
  elseif result == "While likely a fascinating study"
      or result == "That'd be a waste of time."
      or result == "You do not yet possess the knowledge" then
    game_state:undissectable(mob_noun)
    array_delete(self.dissect_cycle_skills, "First Aid")
    if self.dissect_for_thanatology then
      array_delete(self.dissect_cycle_skills, "Thanatology")
    end
    self.dissect = false
    return false
  elseif result == "would probably object"
      or result == "should be left alone." then
    -- The exact ID is authoritative; do not fall through to another corpse.
    return false
  end
  return false
end

function LootProcess:check_skinning(mob_noun, corpse_ref, game_state)
  if not game_state:skinnable(mob_noun) then return end

  if game_state.need_bundle then
    local tap = exchange("tap my bundle", {
      "(?i)You tap a \\w+ bundle\\b.*that you are wearing",
      "(?i)I could not find what you were referring to",
      "(?i)You tap a tight bundle inside",
    })
    if dr.match("lumpy", tap) then
      if self.tie_bundle then
        local lowered_item = nil
        if equipment.right_hand() and equipment.left_hand() then
          lowered_item = equipment.left_hand()
          equipment.lower_item(lowered_item)
        end
        exchange("tie my bundle", { "(?i)TIE the bundle again",
                                "(?i)But this bundle has already been tied off" })
        local tie_result = exchange("tie my bundle", {
          "(?i)you tie the bundle",
          "(?i)But this bundle has already been tied off",
          "(?i)You don't seem to be able to do that right now",
        })
        if tie_result:find("you tie the bundle", 1, true)
            or tie_result:find("already been tied off", 1, true) then
          while true do
            local adjust = exchange("adjust my bundle", {
              "^You adjust your .*", "You'll need a free hand for that",
            })
            if dr.match(
                "You adjust your .* bundle so that you can more easily",
                adjust) then
              break
            end
            if equipment.right_hand() and equipment.left_hand() then
              equipment.lower_item(equipment.left_hand())
              while true do
                local inner = exchange("adjust my bundle",
                                   { "^You adjust your .*" })
                if dr.match(
                    "You adjust your .* bundle so that you can more easily",
                    inner) then
                  break
                end
              end
              exchange("lift")
              exchange("bundle")
              break
            end
          end
          game_state.need_bundle = false
        end
        if lowered_item then equipment.drci_get_item(lowered_item) end
      else
        game_state.need_bundle = false
      end
    elseif dr.match("tight", tap) then
      game_state.need_bundle = false
    end
  end

  local snap = { equipment.left_hand(), equipment.right_hand() }
  local result = exchange("skin " .. interp(corpse_ref), {
    "(?i)roundtime", "(?i)skin what", "(?i)cannot be skinned",
    "(?i)carrying far too many items", "(?i)need a more appropriate weapon",
    "(?i)need to have a bladed instrument to skin",
    "(?i)You must have one hand free to skin",
    "(?i)already been skinned",
  })
  -- The matched text comes back as the game printed it ("Roundtime",
  -- "Skin what?"); these arms are matched case-insensitively, so compare
  -- lowercase. Before this (Matza/Croflux gargoyles, 2026-09-21) the
  -- "roundtime" branch never ran: the shared processed mark was only set
  -- by the LOOT two seconds later, after the skin's roundtime, and a buddy
  -- checking inside that window still sent his own skin.
  result = string.lower(tostring(result or ""))
  if result == "roundtime" then
    -- The skin took: this corpse is OURS (skin-first configs never
    -- arranged, so this is their ownership point; live 2026-08-27).
    game_state:mark_corpse_processed(
      (string.gsub(tostring(corpse_ref), "#", "")))
  elseif result == "skin what" or result == "already been skinned" then
    -- Another character skinned it first. "Skin what?" is the bare-skin
    -- reply; "The wyvern has already been skinned." is the skin-by-ID
    -- reply (both live-captured 2026-08-27 — the second one un-matched
    -- cost a 15s stall AND a looted buddy corpse). The arm was widened
    -- from "has already been skinned" to "already been skinned"
    -- 2026-09-08 so the "'s already been skinned, there's no point"
    -- form (upstream #7584 capture) matches too. Back off entirely,
    -- the owner loots.
    return "foreign"
  end
  if result == "you must have one hand free to skin" then
    local temp_item = equipment.left_hand()
    if equipment.lower_item(temp_item) then
      local verdict = self:check_skinning(mob_noun, corpse_ref, game_state)
      equipment.drci_get_item(temp_item)
      if verdict == "foreign" then return "foreign" end
    end
  elseif result == "need a more appropriate weapon"
      or result == "need to have a bladed instrument to skin" then
    message("BUY A SKINNING KNIFE")
    self.skin = false
    return
  elseif result == "cannot be skinned"
      or result == "carrying far too many items" then
    game_state:unskinnable(mob_noun)
    return
  end
  dr.wait_ms(1000)
  dr.wait_roundtime()
  if game_state.need_bundle
      and (snap[1] ~= equipment.left_hand()
           or snap[2] ~= equipment.right_hand()) then
    local stored_moon = false
    local summoned = nil
    local moon_stored = false
    if combat_state.moon_mage() then
      if dr.moonmagic == nil then
        error("combat-processes: dr.moonmagic (DRCMM) is not ported", 0)
      end
      moon_stored = dr.moonmagic.wear_moon_weapon()
    end
    if moon_stored then
      stored_moon = true
    else
      summoned = game_state:summoned_info(game_state:weapon_skill())
      if summoned then
        if dr.summoning == nil then
          error("combat-processes: dr.summoning (DRCS) is not ported", 0)
        end
        dr.summoning.break_summoned_weapon(game_state:weapon_name())
      else
        equipment.stow_weapon(game_state:weapon_name())
      end
    end

    if equipment.drci_get_item_if_not_held("bundling rope") then
      exchange("bundle", { "(?i)You bundle" })
      drci_wear_item("bundle")
      if self.tie_bundle then
        exchange("tie my bundle", { "(?i)TIE the bundle again" })
        exchange("tie my bundle", { "(?i)you tie the bundle" })
        exchange("adjust my bundle", { "(?i)You adjust" })
      end
    else
      if snap[1] ~= equipment.left_hand()
          and not equipment.listed_item(equipment.left_hand()) then
        dr.items.dispose_trash(equipment.left_hand())
      end
      if snap[2] ~= equipment.right_hand()
          and not equipment.listed_item(equipment.right_hand()) then
        dr.items.dispose_trash(equipment.right_hand())
      end
    end
    game_state.need_bundle = false
    if not (stored_moon and dr.moonmagic.hold_moon_weapon()) then
      if summoned then
        game_state:prepare_summoned_weapon(false)
      else
        equipment.wield_weapon(game_state:weapon_name(),
                               game_state:weapon_skill())
      end
    end
  end
  if snap[1] ~= equipment.left_hand()
      and not equipment.listed_item(equipment.left_hand()) then
    dr.items.dispose_trash(equipment.left_hand())
  end
  if snap[2] ~= equipment.right_hand()
      and not equipment.listed_item(equipment.right_hand()) then
    dr.items.dispose_trash(equipment.right_hand())
  end
end

---------------------------------------------------------------------------
-- SpellProcess (.lic 1502-2606).
--
-- Decisions (recorded in PORT-STATE): ct_safe_eval ports as its Ruby
-- rescue path only (message + false — zero conditional expressions exist
-- in any profile); night/day/celestial/moon spell keys go through the
-- dormant dr.moons/dr.moonmagic seams (loud error when a config uses
-- them); UserVars.sun likewise; the necro consume
-- body-part cast errors loudly (engine check() wounds carry no
-- body_part — engine follow-up); Osrel Meraud reads its percent from
-- the active-spell line (om adapter, in 65); checkprep none = "None" or
-- "" (both-form; the .lic 1743 bare truthy check stays dead verbatim).
---------------------------------------------------------------------------

local WEAPON_BUFFS = { "Ignite", "Rutilor's Edge", "Resonance" }

-- SpellProcess-side active-spell helpers (DRSpells.active_spells).
-- Entries go through the shared Lich percWindow parse (45): raw
-- entry.name is the whole line for non-roisaen durations (cyclics show
-- "(Indefinite)"), and parsed .remaining already carries the Lich
-- sentinel values (Indefinite/OM/vague = 1000, Fading = 0, N%/roisaen
-- = N, Stellar anlaen = N*30).
local function active_spell_entry(name)
  for _, entry in ipairs(dr.active_spells() or {}) do
    local parsed = dr.spells.parse_active_entry(entry)
    if parsed and parsed.name == name then return parsed end
  end
  return nil
end

local function lich_spell_remaining(entry)
  if entry.remaining ~= nil then return tonumber(entry.remaining) or 0 end
  if tostring(entry.line or ""):find("Fading", 1, true) then return 0 end
  return 1000
end

local function om_percent()
  local entry = active_spell_entry("Osrel Meraud")
  if not entry then return nil end
  if entry.remaining ~= nil then return tonumber(entry.remaining) end
  local capture = dr.captures("\\((\\d+)%\\)", tostring(entry.line or ""))
  return capture and tonumber(capture[2]) or nil
end

-- Ruby hashes iterate in YAML author order; a Lua table cannot recover
-- that order through the settings service. Deterministic stand-in
-- (recorded deviation): iterate map-shaped spell configs in sorted-name
-- order wherever Ruby's iteration order was observable (buff selection,
-- waggle transform, flag registration).
local function sorted_names(map)
  local names = {}
  for name in pairs(map or {}) do names[#names + 1] = name end
  table.sort(names)
  return names
end

---------------------------------------------------------------------------
-- Lich SettingsTransformer phase-2 mirror (settings_transformer.rb +
-- settings_config.rb — a framework layer the first port MISSED,
-- live-caught 2026-08-19: no profile spell entry carries abbrev/skill;
-- Lich's settings loader merges each entry OVER its base-spells
-- spell_data row and injects the map key as `name`. Without this,
-- prepare had no abbreviation and no buff ever cast.)
---------------------------------------------------------------------------

-- by-name (case-insensitive) with by-abbrev fallback, the transformer's
-- two lookups, against the spell registry (data/spell-messages.yaml);
-- returns a COPY in Lich's key shape with name injected, nil when unknown.
local function spell_data_row(term)
  if term == nil or term == "" then return nil end
  return dr.spells.lich_row(term)
end

-- enrich_block: (spell_data or {}).merge(spell_setting) — data underneath,
-- the user's settings on top. map_key plays inject_spell_names.
local function enrich_spell_entry(entry, map_key)
  if type(entry) ~= "table" then return entry end
  if entry["name"] == nil and map_key ~= nil then entry["name"] = map_key end
  local row = spell_data_row(entry["name"]) or spell_data_row(entry["abbrev"])
  if row == nil then return entry end
  local merged = row
  for key, value in pairs(entry) do merged[key] = value end
  return merged
end

local function enrich_spell_map(map)
  if type(map) ~= "table" then return map end
  for name, entry in pairs(map) do
    map[name] = enrich_spell_entry(entry, name)
  end
  return map
end

-- ct_safe_eval (.lic 10-15): Ruby eval of YAML conditional strings. No
-- conditional expression exists in base.yaml or any profile (verified
-- 2026-08-19), so the port IS the rescue path: loud message + false.
local function ct_safe_eval(expression)
  message("combat-trainer: error evaluating conditional "
          .. interp(expression) .. ": Ruby conditional expressions are not"
          .. " supported in the GrayDR port")
  return false
end

-- UserVars.sun (moonwatch script) — dormant seam: no engine sun/moon
-- state service yet. Loud error when a config actually sets night/day.
local function sun_state()
  if dr.moons == nil then
    error("combat-processes: dr.moons (moonwatch sun/moon state) is not"
          .. " ported — a spell config uses night/day keys", 0)
  end
  return dr.moons.sun()
end

local function moonmagic()
  if dr.moonmagic == nil then
    error("combat-processes: dr.moonmagic (DRCMM) is not ported", 0)
  end
  return dr.moonmagic
end

local SpellProcess = {}
SpellProcess.__index = SpellProcess
processes.SpellProcess = SpellProcess

function processes.new_spell()
  local self = setmetatable({}, SpellProcess)
  debug("New SpellProcess")

  local waggle_sets = setting("waggle_sets") or {}
  -- Transformer waggle_set_keys: every set's spell map is name-injected
  -- and enriched from base-spells spell_data.
  for _, set_spells in pairs(waggle_sets) do
    enrich_spell_map(set_spells)
  end

  self.buff_spells = {}
  local shared_buffs = select(1, dr.configuration.buff_configuration())
  local default_buffs = shared_buffs and shared_buffs.sets
    and shared_buffs.sets.default or {}
  for _, entry in ipairs(default_buffs) do
    if type(entry) == "table" and entry.name then
      -- The same spell may be in the set twice, once on you and once on a
      -- pet (Brachius 2026-10-07: Vigor and Vigor on the Guardian Spirit
      -- warrior); the pet one is kept as "<name> (<pet>)".
      local key = entry.name
      if type(entry.pet_type) == "string" and entry.pet_type ~= "" then
        key = entry.name .. " (" .. entry.pet_type .. ")"
      end
      self.buff_spells[key] = enrich_spell_entry(entry, entry.name)
    end
  end
  dbg("  @buff_spells: ", self.buff_spells)

  self.prioritize_offensive_spells = setting("prioritize_offensive_spells")
  dbg("  @prioritize_offensive_spells: ", self.prioritize_offensive_spells)

  if setting("OST_use_waggle") and waggle_sets[setting("OST_use_waggle")] then
    self.offensive_spells =
      self:OST_waggle_transform(waggle_sets[setting("OST_use_waggle")])
  else
    -- Transformer spell_list_keys: offensive_spells (entries carry name).
    self.offensive_spells = setting("offensive_spells")
    if type(self.offensive_spells) == "table" then
      for index, entry in ipairs(self.offensive_spells) do
        self.offensive_spells[index] = enrich_spell_entry(entry, nil)
      end
    end
  end
  -- Transformer apply_tm_prep_defaults: native TM (or Sorcery whose base
  -- row is TM) defaults prep to 'target'.
  if type(self.offensive_spells) == "table" then
    for _, entry in ipairs(self.offensive_spells) do
      if type(entry) == "table" and entry["prep"] == nil then
        local row = spell_data_row(entry["name"])
        local native_tm = entry["skill"] == "Targeted Magic"
        local sorcery_tm = entry["skill"] == "Sorcery"
          and row ~= nil and row["skill"] == "Targeted Magic"
        if native_tm or sorcery_tm then entry["prep"] = "target" end
      end
    end
  end
  dbg("  @offensive_spells: ", self.offensive_spells)

  -- Transformer spell_map_enrich_data_keys: combat_spell_training
  -- (keys are SKILL names; entries carry their own name/abbrev).
  self.training_spells = setting("combat_spell_training")
  if type(self.training_spells) == "table" then
    for skill, entry in pairs(self.training_spells) do
      self.training_spells[skill] = enrich_spell_entry(entry, nil)
    end
  end
  dbg("  @training_spells: ", self.training_spells)

  self.training_spells_max_threshold =
    setting("combat_spell_training_max_threshold")
  dbg("  @training_spells_max_threshold: ",
      self.training_spells_max_threshold)

  self.training_spells_wait = setting("combat_spell_timer")
  dbg("  @training_spells_wait: ", self.training_spells_wait)

  self.magic_exp_training_max_threshold =
    setting("magic_exp_training_max_threshold") or 32
  dbg("  @magic_exp_training_max_threshold: ",
      self.magic_exp_training_max_threshold)

  self.offensive_spell_cycle = setting("offensive_spell_cycle")
  dbg("  @offensive_spell_cycle: ", self.offensive_spell_cycle)

  self.magic_last_spell = nil
  self.magic_last_exp = -1

  self.magic_gain_check = setting("combat_trainer_magic_gain_check")
  dbg("  @magic_gain_check: ", self.magic_gain_check)

  -- Hash.new(0): missing keys read 0 (see no_gain_get/no_gain_set).
  self.magic_no_gain_list = {}
  for _, spell in ipairs(self.offensive_spells or {}) do
    self.magic_no_gain_list[spell["skill"]] = 0
  end
  dbg("  @magic_no_gain_list: ", self.magic_no_gain_list)

  -- Transformer spell_map_enrich_name_keys: necromancer_healing.
  self.necromancer_healing = enrich_spell_map(setting("necromancer_healing"))
  dbg("  @necromancer_healing: ", self.necromancer_healing)

  self.corpse_healing = waggle_sets["corpse_healing"]
  dbg("  @corpse_healing: ", self.corpse_healing)

  self.necromancer_zombie = waggle_sets["zombie"]
  dbg("  @necromancer_zombie: ", self.necromancer_zombie)

  self.necromancer_bonebug = waggle_sets["bonebug"]
  dbg("  @necromancer_bonebug: ", self.necromancer_bonebug)

  self.osrel_timer = os.time() - 1000
  dbg("  @osrel_timer: ", self.osrel_timer)

  self.osrel_amount = setting("osrel_amount")
  dbg("  @osrel_amount: ", self.osrel_amount)

  self.osrel_no_harness = setting("osrel_no_harness")
  dbg("  @osrel_no_harness: ", self.osrel_no_harness)

  self.osrel_mana_threshold = setting("osrel_mana_threshold")
  dbg("  @osrel_mana_threshold: ", self.osrel_mana_threshold)

  self.osrel_need_mana = false
  dbg("  @osrel_need_mana: ", self.osrel_need_mana)

  self.offensive_spell_mana_threshold =
    setting("offensive_spell_mana_threshold")
  dbg("  @offensive_spell_mana_threshold: ",
      self.offensive_spell_mana_threshold)

  self.training_spell_mana_threshold =
    setting("training_spell_mana_threshold")
  dbg("  @training_spell_mana_threshold: ",
      self.training_spell_mana_threshold)

  self.training_spells_combat_sorcery =
    setting("training_spells_combat_sorcery")
  dbg("  @training_spells_combat_sorcery: ",
      self.training_spells_combat_sorcery)

  self.release_cyclic_on_low_mana = setting("release_cyclic_on_low_mana")
  dbg("  @release_cyclic_on_low_mana: ", self.release_cyclic_on_low_mana)

  self.release_cyclic_threshold = setting("release_cyclic_threshold")
  dbg("  @release_cyclic_threshold: ", self.release_cyclic_threshold)

  self.buff_spell_mana_threshold = setting("buff_spell_mana_threshold")
  dbg("  @buff_spell_mana_threshold: ", self.buff_spell_mana_threshold)

  self.cambrinth = setting("cambrinth")
  dbg("  @cambrinth: ", self.cambrinth)

  self.cambrinth_cap = setting("cambrinth_cap")
  dbg("  @cambrinth_cap: ", self.cambrinth_cap)

  self.dedicated_camb_use = setting("dedicated_camb_use")
  dbg(" @dedicated_camb_use: ", self.dedicated_camb_use)

  self.stored_cambrinth = setting("stored_cambrinth")
  dbg(" @stored_cambrinth: ", self.stored_cambrinth)

  self.cambrinth_invoke_exact_amount =
    setting("cambrinth_invoke_exact_amount")
  dbg("  @cambrinth_invoke_exact_amount: ",
      self.cambrinth_invoke_exact_amount)

  self.harness_for_attunement = setting("use_harness_when_arcana_locked")
  dbg(" @harness_for_attunement: ", self.harness_for_attunement)

  self.siphon_vit_threshold = setting("necro_siphon_vit_threshold")
  dbg(" @siphon_vit_threshold: ", self.siphon_vit_threshold)

  self.ignored_npcs = setting("ignored_npcs")
  dbg(" @ignored_npcs: ", self.ignored_npcs)

  self.hide_type = setting("hide_type")
  dbg("  @hide_type: ", self.hide_type)

  self.buff_force_cambrinth = tostring(setting("cambrinth") or "") ~= ""
  dbg("  @buff_force_cambrinth: ", self.buff_force_cambrinth)

  self.regalia_array = setting("cycle_armors_regalia")
  dbg("  @regalia_array: ", self.regalia_array)

  self.regalia_spell = (waggle_sets["regalia"] or {})["Regalia"]
  dbg("  @regalia_spell: ", self.regalia_spell)

  self.aura_frequency = setting("aura_frequency") or 0
  dbg("  @aura_frequency: ", self.aura_frequency)

  -- Unset means feature off ({}), matching Lich where base.yaml's empty
  -- key resolves to an empty map (live-caught 2026-08-22: nil crashed
  -- check_health_barbarian the first time a real Barbarian ran it).
  self.barb_healing = setting("barb_famine_healing") or {}
  dbg("  @barb_healing: ", self.barb_healing)

  self.runestone_storage = setting("magic.runestone_storage")
  dbg("  @runestone_storage: ", self.runestone_storage)

  self.aura_timer = 0
  self.avtalia_timer = os.time() - 290

  self.symbiosis_learning_threshold =
    setting("symbiosis_learning_threshold")
  dbg(" @symbiosis_learning_threshold: ",
      self.symbiosis_learning_threshold)

  flags.add("ct-spelllost",
    "(?i)Your pattern dissipates with the loss of your target",
    "(?i)Your secondary spell pattern dissipates because your target is dead, but the main spell remains intact",
    "(?i)Your concentration lapses and you lose your targeting pattern")
  flags.add("ct-need-bless", "(?i) passes through the .* with no effect")
  if combat_state.trader() then
    flags.add("ct-starlight-depleted", "(?i)enough starlight")
    flags.add("ct-regalia-expired", "(?i)Your .* glimmers? weakly")
    flags.add("ct-regalia-succeeded",
      "(?i)You cup your palms skyward to bask in")
  end
  flags.add("ct-shock-warning",
    "(?i)You are distinctly aware that completion of this spell pattern may bring you shock")

  for _, spell in ipairs(self.offensive_spells or {}) do
    if spell["expire"] then
      self:add_spell_flag(spell["abbrev"], spell["expire"])
    end
  end
  for _, name in ipairs(sorted_names(self.buff_spells)) do
    local data = self.buff_spells[name]
    if data["expire"] then
      self:add_spell_flag(data["abbrev"], data["expire"])
    end
  end

  self.training_cast_timer = os.time() + 45
  self.training_cyclic_timer = os.time() + 45

  self.spell_timers = {}

  self.tk_ammo = setting("tk_ammo")
  self.tk_spell = nil
  for _, spell in ipairs(self.offensive_spells or {}) do
    if dr.match("(?i)tkt|tks", interp(spell["abbrev"])) then
      self.tk_spell = spell
      break
    end
  end
  self:drop_tkt_ammo()
  flags.add("need-tkt-ammo",
    "(?i)There is nothing here that can be thrown")

  -- Minimum seconds between recreating telekinetic slivers (see
  -- check_slivers). Default 180s; sliver_recast_delay: 0 disables.
  self.sliver_recast_delay = setting("sliver_recast_delay") or 180
  -- Seed so the first check may create slivers immediately.
  self.sliver_timer = os.time() - self.sliver_recast_delay

  self.spell_checks = {}
  local function add_check(name) self.spell_checks[#self.spell_checks + 1] = name end
  if combat_state.moon_mage() and self.tk_spell
      and self.tk_spell["slivers"] then
    add_check("check_slivers")
  end
  if self.regalia_array then add_check("check_regalia") end
  if combat_state.necromancer() then add_check("check_consume") end
  if combat_state.necromancer() then add_check("check_cfw") end
  if combat_state.necromancer() then add_check("heal_corpse") end
  if combat_state.necromancer() then add_check("check_cfb") end
  if (self.buff_spells or {})["Bless"] then add_check("check_bless") end
  if (self.buff_spells or {})["Ignite"] then add_check("check_ignite") end
  if (self.buff_spells or {})["Rutilor's Edge"] then
    add_check("check_rutilors_edge")
  end
  if combat_state.barbarian() then
    add_check("check_health")
  end
  if combat_state.trader() then add_check("check_starlight") end
  if combat_state.trader() and #(setting("avtalia_array") or {}) > 0 then
    add_check("check_avtalia")
  end
  add_check("check_buffs")
  dbg("  @spell_checks: ", self.spell_checks)

  if not (combat_state.trader() and self.regalia_array) then return self end

  -- Trader + regalia init tail: bespoke check.
  if self.regalia_array and self.regalia_spell == nil then
    self.regalia_spell = dr.spells.lich_row("Regalia")
  end
  local prepared = dr.prepared_spell()
  if prepared ~= "None" and prepared ~= "" then
    exchange("release spell", { "(?i)You let your concentration lapse",
                            "(?i)You aren't preparing a spell" })
  end
  self.know_bespoke = exchange("pre bspk", {
    "(?i)Bespoke Regalia", "(?i)You have no idea", "(?i)fully prepared",
    "(?i)already preparing",
  }) == "Bespoke Regalia"
  return self
end

function SpellProcess:drop_tkt_ammo()
  if not self.tk_ammo then return end
  if not self.tk_spell then return end

  exchange("get my " .. interp(self.tk_ammo))
  exchange("drop " .. interp(self.tk_ammo))
end

function SpellProcess:add_spell_flag(name, expire)
  flags.add("ct-" .. interp(name), "(?i)" .. interp(expire))
  flags.set("ct-" .. interp(name), true)
end

function SpellProcess:execute(game_state)
  if game_state:stowing() then return true end
  if game_state:dismiss_pet() then return false end

  self:check_timer(game_state)

  if game_state:finish_spell_casting() then
    debug("SpellProcess::clean_up")
    game_state:next_clean_up_step()
    if combat_state.guild() == "Bard" and setting("segue_spell_on_stop") then
      dr.spells.segue(setting("segue_spell_on_stop"),
                      setting("segue_prep_on_stop"))
    end
    dr.spells.release_cyclics(setting("cyclic_no_release"))

    -- .lic 1743: `unless checkprep` — checkprep returns a String
    -- ('None' when nothing prepared), so this block is DEAD in Lich;
    -- preserved dead (a Lua string is always truthy too).
    if not dr.prepared_spell() then
      exchange("release spell", { "(?i)You let your concentration lapse",
                              "(?i)You aren't preparing a spell" })
      if dr.spells.harnessing_enabled() then
        exchange("release mana", { "(?i)You release all",
                               "(?i)You aren't harnessing any mana" })
      end
      if self.symbiosis then
        exchange("release symb", { "(?i)You release the",
                               "(?i)But you haven't prepared a symbiosis" })
      end
    end

    if self.tk_ammo then
      dr.wait_roundtime()
      exchange("stow " .. interp(self.tk_ammo))
    end
    if self.regalia_array then arcana().shatter_regalia() end
    return true
  end

  if flags.active("ct-spelllost") then
    game_state.casting = false
    flags.reset("ct-spelllost")
  end

  self:check_osrel(game_state)
  if self.osrel_need_mana then
    message("Skipping other spell processes until @osrel_need_mana is false")
    return false
  end

  if game_state.mob_died then
    for _, spell in ipairs(self.offensive_spells or {}) do
      if spell["expire"] and not spell["cyclic"] and not spell["heavy"] then
        flags.set("ct-" .. interp(spell["abbrev"]), true)
      end
    end
  end
  if flags.active("need-tkt-ammo") then
    flags.reset("need-tkt-ammo")
    self:drop_tkt_ammo()
  end

  if game_state.casting then
    self:check_current(game_state)
    return false
  end

  for _, check in ipairs(self.spell_checks) do
    self[check](self, game_state)
  end
  if self.prioritize_offensive_spells then
    self:check_offensive(game_state)
    self:check_training(game_state)
  else
    self:check_training(game_state)
    self:check_offensive(game_state)
  end
  self:check_current(game_state)

  return false
end

-- DRSpells.slivers: the engine does not expose a slivers flag; the
-- recorded engine-gap decision is to parse the Active Spells raw lines
-- ("orbiting sliver", xmlparser /.*orbiting sliver.*/i).
local function slivers_active()
  for _, entry in ipairs(dr.active_spells() or {}) do
    if dr.match("(?i)orbiting sliver", tostring(entry.line or "")) then
      return true
    end
  end
  return false
end

function SpellProcess:check_slivers(game_state)
  local known = dr.known_abilities()
  if type(known) ~= "table" or known.Moonblade ~= true then return end
  if not combat_state.moon_mage() then return end
  if not (self.tk_spell and self.tk_spell["slivers"]) then return end
  if game_state.casting then return end
  if slivers_active() then return end
  if os.time() - self.sliver_timer < self.sliver_recast_delay then return end

  local moons = moonmagic().visible_moons()
  if #moons == 0 then
    if not self.tk_ammo and debug_enabled() then
      message("There are NO moons available and you have NO TK_AMMO set!"
              .. " You need to fix this!")
    end
    return
  end

  -- Committing to an attempt: start the cooldown now.
  self.sliver_timer = os.time()

  local retry_count = 0
  local max_retries = 3
  local created_slivers = false
  local moonblade_spell = dr.spells.lich_row("Moonblade")
  if not moonblade_spell then
    error("FATAL: Moonblade is not in the spell registry (data/spell-messages.yaml)", 0)
  end
  moonblade_spell.mana = 1
  while not created_slivers and retry_count < max_retries do
    if retry_count == 0 then
      local lunar_magic_rank = combat_state.skill_rank("Lunar Magic")
      if lunar_magic_rank >= 400 then
        moonblade_spell.prep_time = 2
      elseif lunar_magic_rank >= 300 then
        moonblade_spell.prep_time = 3
      elseif lunar_magic_rank >= 200 then
        moonblade_spell.prep_time = 4
      end
    end
    -- Only break a moonblade we actually just summoned (.lic comment).
    if arcana().cast_spell(moonblade_spell) then
      created_slivers = exchange("break moonblade", {
        "(?i)The slivers drift about", "(?i)dissipate without any benefit",
        "(?i)Break what?",
      }) == "The slivers drift about"
    end
    retry_count = retry_count + 1
  end
  if not created_slivers then
    message("Failed to create slivers for telekinetic ammo after "
            .. retry_count .. " attempts")
  end
end

function SpellProcess:check_osrel(game_state)
  if game_state.casting then return end
  local om = om_percent()
  if not (self.osrel_amount and om ~= nil) then return end
  if not (os.time() - self.osrel_timer > 300) then return end
  if not (om ~= nil and om < 90) then return end

  if combat_state.mana() <= self.osrel_mana_threshold then
    message("Setting @osrel_need_mana to true until mana over "
            .. interp(self.osrel_mana_threshold) .. ". Current mana: "
            .. interp(combat_state.mana()))
    self.osrel_need_mana = true
    return
  end

  self.osrel_timer = os.time()
  dr.spells.infuse_om(not self.osrel_no_harness, self.osrel_amount)
  if self.osrel_need_mana then
    message("Setting @osrel_need_mana to false")
  end
  self.osrel_need_mana = false
end

function SpellProcess:check_timer(game_state)
  if game_state.cast_timer == nil
      or (os.time() - game_state.cast_timer) <= 70 then
    return
  end

  game_state.cast_timer = nil
  if game_state.casting then
    exchange("release spell", { "(?i)You let your concentration lapse",
                            "(?i)You aren't preparing a spell" })
    if dr.spells.harnessing_enabled() then
      exchange("release mana", { "(?i)You release all",
                             "(?i)You aren't harnessing any mana" })
    end
  end
  game_state.casting = false
end

function SpellProcess:check_avtalia(game_state)
  if #(setting("avtalia_array") or {}) == 0 then return end
  if not (os.time() - self.avtalia_timer > 360) then return end
  if not (combat_state.mana() < 90) then return end
  if game_state.casting then return end

  arcana().update_avtalia()
  self.avtalia_timer = os.time()
end

function SpellProcess:check_regalia(game_state)
  if not self.regalia_array then return end
  if not game_state.swap_regalia_type then return end
  -- Don't swap to the same armor type unless expiring.
  if game_state.swap_regalia_type == game_state.last_regalia_type
      and not flags.active("ct-regalia-expired") then
    return
  end
  if game_state.casting then return end
  if game_state.loaded then return end
  if combat_state.mana() < self.buff_spell_mana_threshold then return end

  local armor_word
  if game_state.swap_regalia_type == "Light Armor" then
    armor_word = "light"
  elseif game_state.swap_regalia_type == "Chain Armor" then
    armor_word = "chain"
  elseif game_state.swap_regalia_type == "Brigandine" then
    armor_word = "brigandine"
  elseif game_state.swap_regalia_type == "Plate Armor" then
    armor_word = "plate"
  end

  self.regalia_spell["cast"] =
    self.know_bespoke and ("cast " .. interp(armor_word) .. " all") or "cast"
  self:prepare_spell(self.regalia_spell, game_state)
end

function SpellProcess:check_bless(game_state)
  if game_state.casting then return end
  if not (self.buff_spells or {})["Bless"] then return end
  if not flags.active("ct-need-bless") then return end

  flags.reset("ct-need-bless")

  if dr.spells.prepare({ abbrev = "Bless", mana = 1, command = "prep" }) then
    dr.spells.cast_prepared_spell("Bless", { cast = "cast "
      .. interp(equipment.right_hand() or equipment.left_hand()) })
  end
end

function SpellProcess:check_ignite(game_state)
  -- Ignite must be released before it can be recast.
  if self.last_seen_weapon_buff_name == game_state:weapon_name() then return end
  if not active_spell_entry("Ignite") then return end

  exchange("release ignite", { "(?i)The warm feeling in your hand goes away",
                           "(?i)Release what" })
  dr.wait_ms(1000)
end

function SpellProcess:check_rutilors_edge(game_state)
  -- Releasing lets the buff logic detect it should be recast.
  if self.last_seen_weapon_buff_name == game_state:weapon_name() then return end
  if not active_spell_entry("Rutilor's Edge") then return end

  exchange("release rue", { "(?i)You sense the Rutilor's Edge spell fade away",
                        "(?i)Release what" })
  dr.wait_ms(1000)
end

function SpellProcess:ready_to_cast(game_state)
  if flags.active("ct-spellcast") then return true end
  return self.prep_time ~= nil
    and (os.time() - game_state.cast_timer) >= self.prep_time
end

function SpellProcess:check_current(game_state)
  if not game_state.casting then return end

  if self.autocast then
    if game_state.casting_cyclic then game_state:avtalia_cyclic(self.mana) end
    local prepared = tostring(dr.prepared_spell() or "")
    local slot_full = prepared ~= "" and prepared ~= "None"
    if slot_full then
      self.autocast_seen_prepared = true
      -- The target died first ("Your target pattern dissipates because the
      -- granite gargoyle is dead, but the main spell remains intact."): the
      -- game keeps the spell prepared and never fires it, and every combat
      -- send then held 2 s for the slot until the 70 s timer released it
      -- (Croflux 2026-09-25). The outcome watch already carries the
      -- lost-target lines: release the spell and wind the cast down as
      -- failed. No second cast, no re-target.
      local caught = dr.watch.get("spells-autocast")
      if type(caught) == "table" and caught.reason == "match" and caught.pattern_index
          and self.autocast_arms
          and self.autocast_arms:kind_of(caught.pattern_index) == "target_lost" then
        message("Releasing " .. interp(self.abbrev) .. ": "
                .. tostring(caught.text or caught.match or "the target is gone"))
        dr.spells.set_autocast_pending(false)
        exchange("release spell", { "(?i)You let your concentration lapse",
                                "(?i)You aren't preparing a spell" })
        -- Released, never cast: not a failed training cast. Forget it before
        -- after_cast's no-gain bookkeeping (blacklist_spells). Counted, runs
        -- of troll deaths suppressed Targeted Magic for whole hunts
        -- (Draegoth, 7 times on 2026-09-25; Brachius: fix the suppression).
        self.magic_last_spell = nil
        self.magic_last_exp = -1
        self:finish_autocast(game_state)
        return
      end
    end
    local elapsed = os.time() - (self.autocast_started or os.time())
    if not slot_full and (self.autocast_seen_prepared or elapsed >= 5) then
      self:finish_autocast(game_state)
    elseif slot_full and elapsed > 120 then
      -- No cast by hand (Brachius 2026-09-25): a spell the game will not fire
      -- is a wrong setting, and a quiet cast would hide it.
      pcall(dr.watch.remove, "spells-autocast")
      dr.spells.set_autocast_pending(false)
      self.autocast = false
      error("FATAL: '" .. interp(self.abbrev) .. "' sat prepared 120 s and the game did"
            .. " not autocast it. Check AUTOCAST on this character (AUTOCAST ON, or"
            .. " AUTOCAST " .. interp(self.abbrev) .. " ON for a spell the general switch"
            .. " skips), or put autocast: false on it in the spell registry.", 0)
    end
    return
  end

  if game_state.casting_cyclic then
    game_state:avtalia_cyclic(self.mana)
  end
  if self.should_invoke then
    if game_state:check_charging() then return end
  end

  if not self:ready_to_cast(game_state) then return end

  if self.should_harness then game_state:check_harness() end
  self:cast_spell(game_state)
end

function SpellProcess:check_invoke(game_state)
  if not self.should_invoke then return end
  -- Ruby: charges_total.zero? — nil.zero? is method_missing nil (NilClass
  -- patch), so only a literal 0 returns here; a nil total proceeds to the
  -- invoke (second-read fix: `or 0` returned where Lich would not).
  if self.cambrinth_invoke_exact_amount and game_state.charges_total == 0 then
    return
  end

  dr.spells.find_cambrinth(self.cambrinth, self.stored_cambrinth,
                           self.cambrinth_cap)
  self.should_invoke = nil
  local invoke_amount = nil
  if self.cambrinth_invoke_exact_amount then
    invoke_amount = game_state.charges_total
  end
  game_state.charges_total = nil
  dr.spells.invoke(self.cambrinth, self.dedicated_camb_use, invoke_amount)
  dr.spells.stow_cambrinth(self.cambrinth, self.stored_cambrinth,
                           self.cambrinth_cap)
end

function SpellProcess:cast_spell(game_state)
  self:check_invoke(game_state)
  if game_state.casting_weapon_buff then
    self.custom_cast = "cast my " .. interp(game_state:weapon_name())
    self.last_seen_weapon_buff_name = game_state:weapon_name()
  end

  if game_state.casting_consume then
    if (self.necromancer_healing or {})["Consume Flesh"] ~= nil
        and (self.necromancer_healing or {})["Devour"] == nil then
      -- Ruby: gs.wounds[gs.wounds.keys.max].first.body_part — the engine
      -- check() wounds carry NO body_part (necromancer-only path).
      error("combat-processes: Consume Flesh body-part cast needs wound"
            .. " body parts the engine dr.health.check() does not expose"
            .. " yet (engine follow-up)", 0)
    end
  end

  if game_state.hide_on_cast and game_state:use_stealth() then
    processes.hide(self.hide_type)
  end

  if game_state.casting_sorcery then
    game_state:stow_or_store_weapon()
  end

  if game_state.casting_regalia then
    local result = arcana().parse_regalia()
    if not result or #result == 0 then
      -- Not wearing regalia: retreat, swap to the regalia set, cast.
      equipment.retreat()
      equipment.wear_equipment_set("regalia")
      if array_includes((setting("gear_sets") or {})["regalia"] or {},
                        game_state:weapon_name()) then
        equipment.wield_weapon(game_state:weapon_name(),
                               game_state:weapon_skill())
      end
    else
      -- Otherwise break what you're already wearing, then cast.
      arcana().shatter_regalia(result)
    end
  end

  -- Warrior Mage's "elemental barrage" attack.
  if self.prep == "target" and self.barrage
      and game_state:can_use_barrage_attack() then
    self.custom_cast = "barrage " .. interp(game_state:melee_attack_verb())
  end

  if game_state:is_offense_allowed() or (self.prepared_spell or {})["harmless"] then
    local snapshot = combat_state.skill_xp(self.skill)
    -- The casting library judges the cast by THIS spell's own success
    -- line (positive verdict, 2026-09-17); failures and target loss come
    -- back false, misconfiguration and silence stop the hunt loudly.
    local prepared = self.prepared_spell or {}
    local success = dr.spells.cast_prepared_spell(
      prepared["name"] or prepared["abbrev"] or self.abbrev,
      { cast = self.custom_cast, symbiosis = self.symbiosis,
        before = self.before,
        -- A pet row's after list waits for the pet (see after_pet_cast).
        after = (not self.pet_type) and self.after or nil })
    if (self.symbiosis or self:spell_is_sorcery(self.prepared_spell))
        and self.use_auto_mana then
      local discerns = dr.vars.get("ct_discerns") or {}
      local entry = discerns[self.abbrev] or {}
      if not success then
        entry.more = math.max((entry.more or 0) - 1, 0)
        self.prepared_spell["failed"] = true
        message("Casting spell " .. interp(self.abbrev)
                .. " failed - will no longer automatically increase")
      elseif combat_state.skill_xp(self.skill) - snapshot
          < self.symbiosis_learning_threshold
          and not self.prepared_spell["failed"] then
        entry.more = (entry.more or 0) + 1
      end
      discerns[self.abbrev] = entry
      dr.vars.set("ct_discerns", discerns)
    end
  else
    message("Dropping spell: Offensive magic is not allowed right now...")
    exchange("release spell", { "(?i)You let your concentration lapse",
                            "(?i)You aren't preparing a spell" })
    if dr.spells.harnessing_enabled() then
      exchange("release mana", { "(?i)You release all",
                             "(?i)You aren't harnessing any mana" })
    end
  end

  self:after_cast(game_state)
end

-- The prepared spell fired by itself (AUTOCAST): read the outcome the watch
-- caught for the auto-mana bookkeeping, then the same wind-up as a sent
-- cast.
function SpellProcess:finish_autocast(game_state)
  local verdict = nil
  local caught = dr.watch.get("spells-autocast")
  if type(caught) == "table" and caught.reason == "match" and caught.pattern_index
      and self.autocast_arms then
    verdict = self.autocast_arms:kind_of(caught.pattern_index)
  end
  pcall(dr.watch.remove, "spells-autocast")
  dr.spells.set_autocast_pending(false)
  debug("autocast: " .. interp(self.abbrev) .. " went out (" .. tostring(verdict or "no line seen") .. ")")
  -- The registry says this outcome means the spell cannot work where the
  -- hunt is (Swirling Winds: "Bubbles form all around you, but nothing
  -- else happens.", Croflux in the croc sewer 2026-09-26). Drop it from
  -- this hunt's buffs at once so the offensive spells get their turn; the
  -- next hunt rebuilds the list. Brachius: suppress it for the rest of the hunt.
  if verdict == "hunt_suppress" and type(self.prepared_spell) == "table" then
    local name = self.prepared_spell["name"]
    if name and self.buff_spells and self.buff_spells[name] then
      self.buff_spells[name] = nil
      message("***STATUS*** " .. tostring(name) .. " fizzled here ("
              .. tostring(caught.text or caught.match or "") .. "); not casting"
              .. " it again this hunt.")
    end
  end
  if (self.symbiosis or self:spell_is_sorcery(self.prepared_spell))
      and self.use_auto_mana and verdict ~= nil then
    local discerns = dr.vars.get("ct_discerns") or {}
    local entry = discerns[self.abbrev] or {}
    if verdict ~= "success" then
      entry.more = math.max((entry.more or 0) - 1, 0)
      self.prepared_spell["failed"] = true
      message("Casting spell " .. interp(self.abbrev)
              .. " failed - will no longer automatically increase")
    end
    discerns[self.abbrev] = entry
    dr.vars.set("ct_discerns", discerns)
  end
  self.autocast = false
  self.autocast_arms = nil
  self:after_cast(game_state)
end

function SpellProcess:after_cast(game_state)
  -- A pet row's "Commands after each cast" were held back from the cast;
  -- they go out at the end of this pass, once the pet is in the room.
  local pet = self.pet_type
  local pet_after = pet and self.after or nil
  self.pet_type = nil
  self.custom_cast = nil
  self.symbiosis = nil
  self.barrage = nil
  self.before = nil
  self.after = nil
  self.skill = nil
  self.abbrev = nil
  self.use_auto_mana = nil
  self.prepared_spell = nil
  game_state.hide_on_cast = false
  game_state.casting = false
  game_state.cast_timer = nil

  game_state.casting_weapon_buff = false
  game_state.casting_consume = false
  game_state.casting_nr = false
  game_state.casting_cfb = false
  game_state.casting_cfw = false
  game_state.casting_cyclic = false

  -- Post-cast mindstate bookkeeping and possible blacklisting.
  self:blacklist_spells(game_state)

  if game_state.casting_sorcery then
    game_state.casting_sorcery = false
    -- Summoned-weapon-aware re-wield (.lic comment).
    game_state:restore_weapon()
  end

  if game_state.casting_moonblade then
    -- Ruby /moon/ carries no /i (own-case Regexp).
    if dr.match("moon", interp(equipment.left_hand()))
        or game_state:brawling() or game_state:offhand() then
      moonmagic().wear_moon_weapon()
    end

    game_state.casting_moonblade = false
  end

  self:check_trader_magic(game_state)

  if self.reset_expire then
    flags.reset("ct-" .. interp(self.reset_expire))
  end

  local after = pet_after
  if not pet or type(after) ~= "table" or #after == 0 then return end

  -- Escape valve in case the spell immediately fails (anti magic?).
  local temp_count = 0
  -- The full room list (Lich DRRoom.npcs): the pet may be on Ignored creatures.
  while not array_includes(combat_state.live_room_npcs(), pet)
      and temp_count <= 20 do
    dr.wait_ms(500)
    temp_count = temp_count + 1
  end

  -- Each line through the command door (its answer must be in the
  -- command list), e.g. "command warrior to behavior aggressive".
  for _, command in ipairs(after) do
    exchange(tostring(command))
  end
  self.after = nil
end

-- One timer per spell, and per pet when the row names one, so Vigor on
-- the warrior and Guardian Spirit (Pet warrior) never share a clock.
local function spell_timer_key(data)
  local key = tostring(data["abbrev"] or data["name"] or "")
  if data["pet_type"] then key = key .. " (" .. tostring(data["pet_type"]) .. ")" end
  return key
end

function SpellProcess:check_spell_timer(data)
  local timer = self.spell_timers[spell_timer_key(data)] or 0
  return os.time() - timer >= data["recast_every"]
end

function SpellProcess:check_buff_conditions(name, game_state)
  if array_includes(WEAPON_BUFFS, name)
      and (game_state:aimed_skill() or game_state:brawling()) then
    return false
  end
  -- Resonance does not show in Active Spells; track the last weapon.
  if name == "Resonance"
      and self.last_seen_weapon_buff_name == game_state:weapon_name() then
    return false
  end

  return true
end

function SpellProcess:check_training(game_state)
  if game_state.casting then return end
  if not self.training_spells then return end
  if self.training_spells_max_threshold
      and #game_state:npcs() > self.training_spells_max_threshold then
    return
  end

  if self.release_cyclic_on_low_mana
      and combat_state.mana() < self.release_cyclic_threshold then
    dr.spells.release_cyclics()
  end
  if combat_state.mana() < self.training_spell_mana_threshold then return end

  local needs_training = {}
  for _, skill in ipairs({ "Warding", "Utility", "Augmentation", "Sorcery",
                           "Debilitation", "Targeted Magic" }) do
    local data = self.training_spells[skill]
    local eligible = data ~= nil
    if eligible then
      eligible = game_state:is_offense_allowed() or data["harmless"]
    end
    if eligible then
      eligible = skill == "Warding" or skill == "Utility"
        or skill == "Augmentation"
        or (not self.training_spells_combat_sorcery and skill == "Sorcery")
        or #game_state:npcs() > 0
    end
    if eligible then
      eligible = combat_state.skill_xp(skill)
        < self.magic_exp_training_max_threshold
    end
    if eligible then
      local timer = data["cyclic"] and self.training_cyclic_timer
        or self.training_cast_timer
      eligible = os.time() > timer
    end
    if eligible and data["night"] then
      eligible = sun_state()["night"]
    end
    if eligible and data["day"] then
      eligible = sun_state()["day"]
    end
    if eligible and data["bright_celestial_object"] then
      eligible = moonmagic().bright_celestial_object()
    end
    if eligible and data["any_celestial_object"] then
      eligible = moonmagic().any_celestial_object()
    end
    if eligible and data["no_bright_celestial_object"] then
      eligible = not moonmagic().bright_celestial_object()
    end
    if eligible and data["no_celestial_object"] then
      eligible = not moonmagic().any_celestial_object()
    end
    if eligible and data["must_be_true"] then
      eligible = ct_safe_eval(data["must_be_true"])
    end
    if eligible then needs_training[#needs_training + 1] = skill end
  end
  if debug_enabled() then
    message("all eligible training spells: " .. inspect(needs_training))
  end
  local chosen = game_state:sort_by_rate_then_rank(needs_training)[1]
  if not chosen then return end

  if debug_enabled() then message("needs_training: " .. interp(chosen)) end

  local data = self.training_spells[chosen]
  self.training_cast_timer = os.time() + self.training_spells_wait
  if data["cyclic"] then
    self.training_cyclic_timer = os.time() + 325
    if debug_enabled() then
      message("@training_cyclic_timer of Time.now + 325: "
              .. interp(self.training_cyclic_timer))
    end
  elseif self.training_cyclic_timer < self.training_cast_timer then
    self.training_cyclic_timer = self.training_cast_timer
    if debug_enabled() then
      message("@training_cyclic_timer less than @training_cast_timer: "
              .. interp(self.training_cyclic_timer))
    end
  end

  if data["use_stealth"] then game_state.hide_on_cast = true end

  if self:spell_is_sorcery(data) then
    debug("Preparing a sorcery spell, held items will be stowed to prevent"
          .. " item loss")
    game_state.casting_sorcery = true
  end

  self:prepare_spell(data, game_state)
  flags.reset("ct-spelllost")
end

function SpellProcess:spell_is_sorcery(spell_data)
  if (spell_data or {})["sorcery"] then return true end
  if not (spell_data or {})["mana_type"] then return false end
  -- Ruby casecmp: nil native_mana nil-flows falsy (NilClass).
  local native = combat_state.guild()
  local native_mana = ({
    ["Necromancer"] = "arcane", ["Moon Mage"] = "lunar",
    ["Trader"] = "lunar", ["Warrior Mage"] = "elemental",
    ["Bard"] = "elemental", ["Cleric"] = "holy", ["Paladin"] = "holy",
    ["Empath"] = "life", ["Ranger"] = "life",
  })[native]
  if native_mana ~= nil
      and string.lower(native_mana)
        == string.lower(interp(spell_data["mana_type"])) then
    return false
  end
  if string.lower(interp(spell_data["mana_type"])) == "ap" then
    return false
  end

  return true
end

function SpellProcess:cast_runestone(data, game_state)
  dr.spells.prepare_to_cast_runestone(data["runestone_name"],
                                      self.runestone_storage)
  if not equipment.in_hands(data["runestone_name"]) then return end

  self:prepare_spell(data, game_state, self.buff_force_cambrinth)
  if not equipment.in_hands(data["runestone_name"]) then return end

  equipment.drci_put_away_item(data["runestone_name"],
                               self.runestone_storage)
end

function SpellProcess:check_buffs(game_state)
  if game_state.casting then return end
  if combat_state.mana() < self.buff_spell_mana_threshold then return end

  local recastable = {}
  for _, name in ipairs(sorted_names(self.buff_spells)) do
    local data = self.buff_spells[name]
    local keep = data["recast"] or data["recast_every"] or data["expire"]
    if keep and data["expire"]
        and not flags.active("ct-" .. interp(data["abbrev"])) then
      keep = false
    end
    if keep then keep = self:check_buff_conditions(name, game_state) end
    if keep and data["night"] then keep = sun_state()["night"] end
    if keep and data["day"] then keep = sun_state()["day"] end
    if keep and data["starlight_threshold"] then
      keep = self:enough_starlight(game_state, data)
    end
    if keep and data["must_be_true"] then
      keep = ct_safe_eval(data["must_be_true"])
    end
    if keep and data["cyclic"] and active_spell_entry(data["name"])
        and not data["recast_every"] then
      keep = false
    end
    if keep then recastable[#recastable + 1] = { name, data } end
  end

  local found_name, found_data = nil, nil
  for _, pair in ipairs(recastable) do
    local name, data = pair[1], pair[2]
    local due
    if data["pet_type"] then
      -- The full room list (Lich DRRoom.npcs): the pet may be on Ignored creatures.
      due = self:check_spell_timer(data)
        and array_includes(combat_state.live_room_npcs(), data["pet_type"])
    elseif data["recast_every"] then
      due = self:check_spell_timer(data)
    elseif data["expire"] then
      due = true
    else
      local entry = active_spell_entry(name)
      due = not entry or lich_spell_remaining(entry) <= data["recast"]
    end
    if due then
      found_name, found_data = name, data
      break
    end
  end
  -- No buff due (all healthy or on timer): nothing to do.
  if not found_data then return end

  if debug_enabled() and found_name then
    message("found buff missing: " .. interp(found_name))
  end
  game_state.casting_weapon_buff = array_includes(WEAPON_BUFFS, found_name)
  if found_data["ritual"] then
    self:cast_ritual(found_data, game_state)
  elseif found_data["runestone_name"] then
    if equipment.drci_inside(found_data["runestone_name"],
                             self.runestone_storage) then
      found_data["runestone_for_combat_exists"] = true
      self:cast_runestone(found_data, game_state)
    else
      -- Setting used only to remove the spell from the list.
      found_data["runestone_for_combat_exists"] = false
      local kept = {}
      for name, data in pairs(self.buff_spells or {}) do
        if data["runestone_for_combat_exists"] ~= false then
          kept[name] = data
        end
      end
      self.buff_spells = kept
      return
    end
  else
    self:prepare_spell(found_data, game_state, self.buff_force_cambrinth)
  end
end

function SpellProcess:check_health(game_state)
  if game_state.casting then return end
  if combat_state.barbarian() then
    return self:check_health_barbarian(game_state)
  end
  -- No in-combat Empath healing: an Empath hunts with Heal or Regenerate
  -- already up (Brachius 2026-10-04; the Lich VH/FOC/HEAL block is removed).
end

function SpellProcess:check_health_barbarian(_game_state)
  -- Ruby !@barb_healing.empty? — empty map means Famine healing is off.
  if next(self.barb_healing or {}) ~= nil then
    if active_spell_entry("Famine") then return end
    if combat_state.health() > self.barb_healing["health_threshold"] then
      return
    end
    if combat_state.mana() < self.barb_healing["inner_fire_threshold"] then
      return
    end

    message("Activating FAMINE as your health has dropped below the"
            .. " threshold of "
            .. interp(self.barb_healing["health_threshold"]))
    dr.spells.activate_barb("Famine")
  end
end

function SpellProcess:check_starlight(game_state)
  if not combat_state.trader() then return end
  if not (self.aura_frequency > 0
          and (os.time() - self.aura_timer) > self.aura_frequency) then
    return
  end

  self.aura_timer = os.time()
  game_state.starlight_values = arcana().perc_aura()
end

function SpellProcess:enough_starlight(game_state, data)
  if not combat_state.trader() then return sun_state()["night"] end
  if not game_state.starlight_values then return true end

  return data["starlight_threshold"] <= game_state.starlight_values.level
end

function SpellProcess:check_trader_magic(game_state)
  if not combat_state.trader() then return end

  if flags.active("ct-starlight-depleted") then
    message("----OUT OF STARLIGHT - DELETING STARLIGHT MAGIC----")
    -- Delete all starlight buffs and offensive spells.
    local kept_buffs = {}
    for name, data in pairs(self.buff_spells or {}) do
      if not ((tonumber(data["starlight_threshold"]) or -1) > -1) then
        kept_buffs[name] = data
      end
    end
    self.buff_spells = kept_buffs
    local kept_offense = {}
    for _, spell in ipairs(self.offensive_spells or {}) do
      if not ((tonumber(spell["starlight_threshold"]) or -1) > -1) then
        kept_offense[#kept_offense + 1] = spell
      end
    end
    self.offensive_spells = kept_offense
    self.aura_frequency = 0
    -- Stop all regalia swaps; clean up next time it expires.
    game_state.regalia_cancel = true
  end
  if game_state.casting_regalia then
    if flags.active("ct-starlight-depleted") then
      -- Regalia can run out of starlight partway through creation.
      arcana().shatter_regalia()
      equipment.wear_equipment_set("standard")
      if array_includes((setting("gear_sets") or {})["standard"] or {},
                        game_state:weapon_name()) then
        equipment.wield_weapon(game_state:weapon_name(),
                               game_state:weapon_skill())
      end
      game_state.last_regalia_type = nil
      game_state.swap_regalia_type = nil
    end
    if flags.active("ct-regalia-succeeded") then
      flags.reset("ct-regalia-expired")
      flags.reset("ct-regalia-succeeded")
      game_state.last_regalia_type = game_state.swap_regalia_type
      game_state.swap_regalia_type = nil
    end
    game_state.casting_regalia = false
  end
  flags.reset("ct-starlight-depleted")
end

function SpellProcess:check_cfb(game_state)
  if not combat_state.necromancer() then return end
  if not (self.necromancer_zombie or {})["Call from Beyond"] then return end
  if game_state.casting then return end
  if not game_state.prepare_cfb then return end

  game_state.casting_cfb = true
  game_state.prepare_cfb = false
  local data = self.necromancer_zombie["Call from Beyond"]
  self:prepare_spell(data, game_state, true)
end

function SpellProcess:check_cfw(game_state)
  if not combat_state.necromancer() then return end
  if not (self.necromancer_bonebug or {})["Call from Within"] then return end
  if game_state.casting then return end
  if not game_state.prepare_cfw then return end

  game_state.casting_cfw = true
  game_state.prepare_cfw = false
  local data = self.necromancer_bonebug["Call from Within"]
  self:prepare_spell(data, game_state, true)
end

function SpellProcess:heal_corpse(game_state)
  if not combat_state.necromancer() then return end
  if not (self.corpse_healing or {})["Necrotic Reconstruction"] then return end
  if game_state.casting then return end
  if not game_state.prepare_nr then return end

  game_state.casting_nr = true
  game_state.prepare_nr = false
  local data = self.corpse_healing["Necrotic Reconstruction"]
  self:prepare_spell(data, game_state, true)
end

function SpellProcess:check_consume(game_state)
  if not combat_state.necromancer() then return end
  if not self.necromancer_healing then return end
  if game_state.casting then return end

  if combat_state.health() <= (tonumber(self.siphon_vit_threshold) or 0)
      and self.necromancer_healing["Siphon Vitality"]
      and #game_state:npcs() > 0 then
    self.necromancer_healing["Siphon Vitality"]["prep"] = "target"
    self:prepare_spell(self.necromancer_healing["Siphon Vitality"],
                       game_state, true)
    return
  end

  if not game_state.prepare_consume then return end
  if self.necromancer_healing["Devour"] ~= nil
      and active_spell_entry("Devour") then
    return
  end

  dbg("@necromancer_healing.key?('Consume Flesh'): ",
      self.necromancer_healing["Consume Flesh"] ~= nil)
  dbg("@necromancer_healing.key?('Devour'): ",
      self.necromancer_healing["Devour"] ~= nil)
  local data = self.necromancer_healing["Devour"]
    or self.necromancer_healing["Consume Flesh"]
  game_state.casting_consume = true
  game_state.prepare_consume = false
  self:prepare_spell(data, game_state, true)
end

-- Waggles (hash of hashes) -> the offensive_spells array-of-hashes form.
function SpellProcess:OST_waggle_transform(waggles)
  local offensive_spells = {}
  for _, name in ipairs(sorted_names(waggles)) do
    local spell_data = waggles[name]
    local offensive_spell = { name = name }
    for key, value in pairs(spell_data) do
      offensive_spell[key] = value
    end
    offensive_spells[#offensive_spells + 1] = offensive_spell
  end
  return offensive_spells
end

function SpellProcess:blacklist_spells(game_state)
  if not ((tonumber(self.magic_gain_check) or 0) > 0) then return end
  if game_state.casting then return end

  debug("Blacklisting non-training spells:")

  -- Ruby nil-flow when @magic_last_spell is nil (EVERY buff/training
  -- cast — magic_gain_check defaults 3): nil['skill'] -> nil,
  -- getxp(nil) -> 0, and the no-gain bookkeeping lands on a harmless
  -- nil key (here the "__none__" sentinel, decision B-3).
  local last = self.magic_last_spell
  local skill = last and last["skill"] or nil
  local key = skill == nil and "__none__" or skill
  local xp = combat_state.skill_xp(skill)
  if xp <= self.magic_last_exp
      and (last and last["cast_only_to_train"])
      and xp < 34 then
    self.magic_no_gain_list[key] = (self.magic_no_gain_list[key] or 0) + 1
  else
    self.magic_no_gain_list[key] = 0
  end

  -- Blacklist the skill by removing it from @offensive_spells when the
  -- threshold is exceeded (side effect: spells without
  -- cast_only_to_train also get hit — discord consensus 28/1/2025).
  if (self.magic_no_gain_list[key] or 0) > self.magic_gain_check then
    message("***STATUS*** Suppressing " .. interp(skill)
            .. " due to cast_only_to_train spells within that skill not"
            .. " gaining mindstates.")
    local kept = {}
    for _, spell in ipairs(self.offensive_spells or {}) do
      if spell["skill"] ~= skill then kept[#kept + 1] = spell end
    end
    self.offensive_spells = kept
  end

  self.magic_last_spell = nil
  self.magic_last_exp = -1
end

function SpellProcess:check_offensive(game_state)
  debug("Checking offensive spells:")
  if game_state.casting then return end
  if #game_state:npcs() == 0 then return end
  if combat_state.mana() < self.offensive_spell_mana_threshold then return end

  debug("Figuring out ready offensive spells...")
  local ready_spells = {}
  for _, spell in ipairs(self.offensive_spells or {}) do
    local keep = true
    if spell["target_enemy"]
        and not array_includes(game_state:npcs(), spell["target_enemy"]) then
      keep = false
    end
    if keep and spell["min_threshold"]
        and #game_state:npcs() < spell["min_threshold"] then
      keep = false
    end
    if keep and spell["max_threshold"]
        and #game_state:npcs() > spell["max_threshold"] then
      keep = false
    end
    if keep and spell["expire"]
        and not flags.active("ct-" .. interp(spell["abbrev"])) then
      keep = false
    end
    if keep
        and not (game_state:is_offense_allowed() or spell["harmless"]) then
      keep = false
    end
    if keep and game_state:is_dancing() and not spell["harmless"] then
      keep = false
    end
    if keep and spell["recast_every"]
        and not self:check_spell_timer(spell) then
      keep = false
    end
    if keep and spell["cast_only_to_train"]
        and combat_state.skill_xp(spell["skill"])
          > self.magic_exp_training_max_threshold then
      keep = false
    end
    if keep and spell["cyclic"] and active_spell_entry(spell["name"]) then
      keep = false
    end
    if keep and spell["night"] then keep = sun_state()["night"] end
    if keep and spell["day"] then keep = sun_state()["day"] end
    if keep and spell["slivers"]
        and not slivers_active() and not self.tk_ammo then
      keep = false
    end
    if keep and spell["starlight_threshold"]
        and not self:enough_starlight(game_state, spell) then
      keep = false
    end
    if keep and spell["bright_celestial_object"] then
      keep = moonmagic().bright_celestial_object()
    end
    if keep and spell["any_celestial_object"] then
      keep = moonmagic().any_celestial_object()
    end
    if keep and spell["no_bright_celestial_object"] then
      keep = not moonmagic().bright_celestial_object()
    end
    if keep and spell["no_celestial_object"] then
      keep = not moonmagic().any_celestial_object()
    end
    if keep and spell["must_be_true"] then
      keep = ct_safe_eval(spell["must_be_true"])
    end
    if keep then ready_spells[#ready_spells + 1] = spell end
  end
  if debug_enabled() then
    message("Ready Spells: " .. inspect(ready_spells))
  end
  -- Always-on trace (port instrumentation, not Lich behavior): every
  -- configured offensive spell with the mindstate its skill reads as, and
  -- which survived the filter. Live 2026-09-15: Alaint kept casting
  -- Paralysis at Targeted Magic 34/34 while Lethargy (Debilitation 12/34)
  -- went uncast; this line names whether Lethargy was even ready.
  do
    local configured = {}
    for _, spell in ipairs(self.offensive_spells or {}) do
      configured[#configured + 1] = string.format("%s[%s=%s]",
        tostring(spell["name"]), tostring(spell["skill"]),
        tostring(combat_state.skill_xp(spell["skill"])))
    end
    local ready = {}
    for _, spell in ipairs(ready_spells) do
      ready[#ready + 1] = tostring(spell["name"])
    end
    debug("Offensive spells configured: " .. table.concat(configured, ", ")
          .. " | ready: " .. table.concat(ready, ", "))
  end

  local data
  if #(self.offensive_spell_cycle or {}) == 0 then
    local skills = {}
    for _, spell in ipairs(ready_spells) do
      skills[#skills + 1] = spell["skill"]
    end
    local skill = game_state:sort_by_rate_then_rank(skills)[1]
    for _, spell in ipairs(ready_spells) do
      if spell["skill"] == skill then
        data = spell
        break
      end
    end
  else
    local found_name = nil
    for _, spell_name in ipairs(self.offensive_spell_cycle) do
      for _, spell in ipairs(ready_spells) do
        if spell["name"] == spell_name then
          found_name = spell_name
          break
        end
      end
      if found_name then break end
    end
    -- Ruby Array#rotate!.
    if #self.offensive_spell_cycle > 1 then
      local first = table.remove(self.offensive_spell_cycle, 1)
      self.offensive_spell_cycle[#self.offensive_spell_cycle + 1] = first
    end
    for _, spell in ipairs(ready_spells) do
      if spell["name"] == found_name then
        data = spell
        break
      end
    end
  end
  debug("Offensive spell chosen: "
        .. (data and tostring(data["name"]) or "none"))
  -- No offensive spell survived the filter this tick: no-op (.lic).
  if not data then return end

  if data["use_stealth"] then game_state.hide_on_cast = true end

  if data["runestone_name"] then
    if equipment.drci_inside(data["runestone_name"],
                             self.runestone_storage) then
      data["runestone_for_combat_exists"] = true
      self:cast_runestone(data, game_state)
    else
      -- Setting used only to remove the spell from the list.
      data["runestone_for_combat_exists"] = false
      local kept = {}
      for _, spell in ipairs(self.offensive_spells or {}) do
        if spell["runestone_for_combat_exists"] ~= false then
          kept[#kept + 1] = spell
        end
      end
      self.offensive_spells = kept
      return
    end
  else
    -- Track last spell for magic_gain_check.
    self.magic_last_spell = data
    self.magic_last_exp = combat_state.skill_xp(data["skill"])

    self:prepare_spell(data, game_state)
  end

  flags.reset("ct-spelllost")
end

function SpellProcess:cast_ritual(data, game_state)
  -- Centralized summoned-aware disposition (.lic comment).
  game_state:stow_or_store_weapon()

  -- DRCMM.update_astral_data touches only spells carrying moon/stats
  -- data; every other ritual passes through unchanged (live-caught
  -- 2026-08-19: Bloodthorns hit the moonmagic seam and killed buffing).
  -- The seam stays loud for real moon/astral spells.
  if data["moon"] or data["stats"] then
    data = moonmagic().update_astral_data(data)
  end
  if data then -- update_astral_data returns nil on failure
    self:check_invoke(game_state)
    arcana().ritual(data)
  end

  game_state:restore_weapon()
  game_state.reset_stance = true
end

function SpellProcess:prepare_spell(data, game_state, force_cambrinth)
  if not data then return end

  if data["use_auto_mana"] then
    data = arcana().check_discern(data, self:spell_is_sorcery(data))
  end
  game_state.cast_timer = os.time()
  self.prep_time = data["prep_time"]
  dbg("prepare spell: ", data)
  if data["target_enemy"] then
    debug("  Target found: " .. interp(data["target_enemy"]))
    local creature = game_state:creature_for_name(data["target_enemy"])
    if creature then
      if not game_state:face_creature(creature) then return end
    else
      exchange("face " .. game_state:reference_for_name(data["target_enemy"]))
    end
  elseif data["skill"] == "Targeted Magic" or data["prep"] == "target" then
    if not game_state:ensure_target_face() then return end
  end

  local command = "prep"
  if data["prep"] then command = data["prep"] end
  if data["prep_type"] then command = data["prep_type"] end

  if command == "segue" then
    if dr.spells.segue(data["abbrev"], data["mana"]) then return end

    command = "prep"
  end

  if data["cyclic"] then
    dr.spells.release_cyclics()
    game_state.casting_cyclic = true
  end

  if data["recast_every"] then
    self.spell_timers[spell_timer_key(data)] = os.time()
  end

  if data["moon"] then
    local mm = moonmagic()
    mm.check_moonwatch()
    local moon = mm.visible_moons()[1]
    if string.lower(interp(data["name"])) == "moonblade" then
      game_state.casting_moonblade = true
      local last_moon = mm.moon_used_to_summon_weapon()
      -- Refresh the current summoned weapon when the last moon stays
      -- visible long enough (.lic comment).
      if mm.hold_moon_weapon()
          and array_includes(mm.visible_moons(), last_moon)
          and mm.moon_timer(last_moon) >= 4 then
        moon = last_moon
        data["cast"] = "cast " .. interp(moon) .. " refresh"
      else
        mm.drop_moon_weapon()
        data["cast"] = "cast " .. interp(moon)
      end
    elseif not moon
        and string.lower(interp(data["name"])) == "cage of light" then
      data["cast"] = "cast ambient"
    elseif not moon then
      debug("No moon available to cast " .. interp(data["abbrev"]))

      if not self.weather then
        self.weather = exchange("weather", {
          "(?i)inside", "(?i)You glance up at the sky.",
          "(?i)You glance outside",
        })
      end
      if dr.match("inside", self.weather) then
        message("*** You're inside and there are no available moons."
                .. " You're going to have a hard time casting "
                .. interp(data["abbrev"]))
      end

      if not mm.visible_moons()[1] then
        debug("Couldn't find any moons to cast " .. interp(data["abbrev"])
              .. " with")
        return
      end
    else
      data["cast"] = "cast " .. interp(moon)
    end
  end

  game_state.casting_regalia =
    string.lower(interp(data["abbrev"])) == string.lower("REGAL")

  flags.reset("ct-shock-warning")
  -- AUTOCAST (Brachius 2026-09-24): a plain cast fires by itself when the prep
  -- ends; the charges and the invoke go out right after the prepare and
  -- the hunt carries on (attacks, perc, whatever the loop wants) until the
  -- prepared slot empties. Anything with a cast argument, a barrage, a
  -- hide before the cast, a regalia or consume cast, a weapon buff, before
  -- actions, or a sorcery cast (the weapon is stowed for it) keeps the
  -- old path: the game is told never for that spell first.
  local spec = dr.spells.find(data["name"]) or dr.spells.find(data["abbrev"])
  local plain = data["cast"] == nil and not data["barrage"] and not data["before"]
    and not game_state.hide_on_cast and not game_state.casting_regalia
    and not game_state.casting_consume and not game_state.casting_weapon_buff
    and not game_state.casting_sorcery
  self.autocast = spec ~= nil and dr.spells.autocast_mode(spec, {
    cast = data["cast"], before = data["before"], manual = not plain,
  }) == "auto"
  self.autocast_arms = nil
  local custom_prep = data["custom_prep"] or setting("custom_spell_prep")
  local prepared, refusal = dr.spells.prepare({
    abbrev = data["abbrev"], mana = data["mana"], symbiosis = data["symbiosis"],
    before_prep = data["before_prep"],
    command = command, tattoo_tm = data["tattoo_tm"],
    runestone_name = data["runestone_name"], runestone_tm = data["runestone_tm"],
    custom_prep = custom_prep,
    target_ref = (data["tattoo_tm"] or data["runestone_tm"])
      and game_state:target_reference() or nil,
  })
  if not prepared then
    -- A refused preparation is NOT a cast in flight. Lich set casting=true
    -- regardless and sat on it for 70 s per attempt with every buff check
    -- suspended (Croflux 2026-09-17); the library's false ends it here.
    message("prepare " .. interp(data["abbrev"]) .. " refused: " .. interp(refusal))
    game_state.casting = false
    game_state.cast_timer = nil
    game_state.casting_cyclic = false
    self.autocast = false
    return
  end
  -- The outcome watch starts once the prepare is answered, never before
  -- (the previous cast's trailing lines would be taken as this one's).
  if self.autocast then self.autocast_arms = dr.spells.autocast_watch_start(spec) end

  if flags.active("ct-shock-warning")
      and not game_state:is_permashocked() then
    message("Dropping spell: Got shock warning.")
    exchange("release spell", { "(?i)You let your concentration lapse",
                            "(?i)You aren't preparing a spell" })
    if dr.spells.harnessing_enabled() then
      exchange("release mana", { "(?i)You release all",
                             "(?i)You aren't harnessing any mana" })
    end
  end

  game_state.casting = true
  game_state:cambrinth_charges(data["cambrinth"])
  if data["cambrinth"] then
    self.should_harness =
      arcana().check_to_harness(self.harness_for_attunement)
      and not force_cambrinth
    if not self.should_harness then
      self.should_invoke = data["cambrinth"]
    end
  end
  self.custom_cast = data["cast"]
  self.symbiosis = data["symbiosis"]
  self.barrage = data["barrage"]
  self.after = data["after"]
  self.skill = data["skill"]
  self.prep = data["prep"]
  self.mana = data["mana"]
  -- A row with a Pet sends its "Commands after each cast" only once the
  -- pet is in the room (Lich's pet `command`, folded into the after list;
  -- Brachius 2026-10-07).
  self.pet_type = data["pet_type"]
  self.prepared_spell = data
  self.reset_expire = data["expire"] and data["abbrev"] or nil
  flags.reset("ct-spellcast")
  self.before = data["before"]

  if self.autocast then
    -- Cambrinth now, back to back, then the invoke; then the hunt goes on.
    if self.should_harness then
      game_state:check_harness()
    else
      while game_state:check_charging() do dr.wait_roundtime() end
      self:check_invoke(game_state)
    end
    self.autocast_started = os.time()
    self.autocast_seen_prepared = false
    dr.spells.set_autocast_pending(true)
    debug("autocast: " .. interp(data["abbrev"]) .. " prepared and charged; the game casts it")
  end
  self.abbrev = data["abbrev"]
  self.use_auto_mana = data["use_auto_mana"]
  if self.skill == "Targeted Magic" or self.prep == "target" then
    if game_state:weapon_skill() == "Targeted Magic" then
      game_state:action_taken()
    end
  end
end

---------------------------------------------------------------------------
-- PetProcess (.lic 2608-2698). Necromancer-only (dormant for the
-- roster; ported faithfully). QUIRK kept as-is: @is_present tracks the
-- ZOMBIE, and dismiss_bonebug is keyed on that same zombie-presence
-- flag.
---------------------------------------------------------------------------

local PetProcess = {}
PetProcess.__index = PetProcess
processes.PetProcess = PetProcess

function processes.new_pet()
  local self = setmetatable({}, PetProcess)
  debug("New Pet Process")

  self.zombie = setting("zombie") or {}
  dbg("  @zombie: ", self.zombie)
  self.bonebug = setting("bonebug") or {}
  dbg("  @bonebug: ", self.bonebug)

  self.is_present = false
  self.current_stance = nil
  self.current_behavior = nil
  return self
end

function PetProcess:execute(game_state)
  self:check_zombie(game_state)
  if game_state:dismiss_pet() then
    self:dismiss_zombie(game_state)
    self:dismiss_bonebug(game_state)
    game_state:next_clean_up_step()
    return true
  end
  return false
end

function PetProcess:summon_zombie(game_state)
  if not game_state:cfb_active() then return end
  if not self.zombie["summon"] then return end
  if self.is_present then return end

  self:command_zombie("come", game_state)
end

function PetProcess:dismiss_zombie(game_state)
  if not self.is_present then return end
  if not game_state:cfb_active() then return end

  self:command_zombie("leave", game_state)
end

function PetProcess:dismiss_bonebug(game_state)
  if not self.is_present then return end
  if not game_state:cfw_active() then return end

  dr.spells.release_cyclics()
end

function PetProcess:update_behavior(game_state)
  if not game_state:cfb_active() then return end
  if not self.zombie["behavior"] then return end
  if self.zombie["behavior"] == self.current_behavior then return end

  self:command_zombie("behavior " .. interp(self.zombie["behavior"]),
                      game_state)
end

function PetProcess:update_stance(game_state)
  if not game_state:cfb_active() then return end
  if not self.zombie["stance"] then return end
  if self.zombie["stance"] == self.current_stance then return end

  self:command_zombie("stance " .. interp(self.zombie["stance"]), game_state)
end

function PetProcess:check_zombie(game_state)
  if not combat_state.necromancer() then return end
  if not game_state:cfb_active() then return end

  self:summon_zombie(game_state)
  self:update_behavior(game_state)
  self:update_stance(game_state)
end

function PetProcess:command_zombie(command, game_state)
  if not game_state:cfb_active() then return end

  local result = exchange("command zombie " .. interp(command), {
    "(?i)willing it to come back to you", "(?i)You have already shifted",
    "(?i)That is not a valid stance", "(?i)is already right beside you",
    "(?i)zombie shambles off with a groan",
    "(?i)You sense a flicker of acknowledgement through the link",
    "(?i)you sense your .+ shift into (a|an) \\w+ stance",
    "(?i)you sense your .+ behavior shift",
  })
  if result == "is already right beside you" then
    debug("  Zombie is present")
    self.is_present = true
  elseif result == "zombie shambles off with a groan" then
    debug("  Zombie is no longer present")
    self.is_present = false
  elseif dr.match("shift into an? \\w+ stance", result) then
    debug("  Zombie stance set to " .. interp(self.zombie["stance"]))
    self.current_stance = self.zombie["stance"]
  elseif dr.match("you sense your .+ behavior shift", result) then
    debug("  Zombie behavior set to " .. interp(self.zombie["behavior"]))
    self.current_behavior = self.zombie["behavior"]
  end
end

---------------------------------------------------------------------------
-- AbilityProcess (.lic 2700-3259). LIVE for Dehaka (barb buffs,
-- warhorn/egg, battle cries, stomp).
--
-- Decisions (recorded in PORT-STATE): the yiamura observer lifecycle is
-- owned by the hunt checkpoint plugin in 67-combat-hunt.lua (user decision
-- 2026-08-25) — AbilityProcess no longer raises it; the CombatTrainer
-- warhorn plugin hooks are the processes.warhorn_hooks seam (decision
-- hook cooldown_active — any non-nil answer overrides the built-in
-- timer — and notification hook applied), injected by the hunt/plugin
-- layer later; room identity is the GAME room number (never a Lich map
-- id); UserVars.warhorn/.yiamura/.paladin_last_badge_use live in
-- dr.vars as ct_warhorn/ct_yiamura/ct_paladin_last_badge_use;
-- activate_khri? maps to dr.spells.activate_khri(entry, {kneel_if_refused=})
-- per the recorded SafetyProcess contract. Lich's kneel_khri setting is
-- gone (Brachius 2026-10-16): each buff's "Kneel if the khri is refused"
-- kneels only after the game refuses the khri standing.
---------------------------------------------------------------------------

-- Plugin-hook seam (CombatTrainer.fire_hook/notify_hook).
processes.warhorn_hooks = { cooldown_active = nil, applied = nil }

-- Ruby String#capitalize: first letter upper, rest lower.
local function capitalize_word(word)
  if word == "" then return word end
  return string.upper(word:sub(1, 1)) .. string.lower(word:sub(2))
end

local AbilityProcess = {}
AbilityProcess.__index = AbilityProcess
processes.AbilityProcess = AbilityProcess

function processes.new_ability()
  local self = setmetatable({}, AbilityProcess)
  debug("New AbilityProcess")

  -- Ruby @buffs.delete('khri')/@buffs.delete('barb_buffs') MUTATE the
  -- settings hash; the port mutates a shallow copy.
  self.buffs = {}
  local shared_buffs = select(1, dr.configuration.buff_configuration())
  local default_buffs = shared_buffs and shared_buffs.sets
    and shared_buffs.sets.default or {}
  if combat_state.barbarian() then
    self.buffs.barb_buffs = default_buffs
  elseif combat_state.thief() then
    self.buffs.khri = default_buffs
  end
  dbg("  @buffs: ", self.buffs)

  self.khri = self.buffs["khri"] or {}
  self.buffs["khri"] = nil
  dbg("  @khri: ", self.khri)
  -- Khri refused even while kneeling: not sent again this hunt (Ratti
  -- 2026-10-16 sent Khri Sagacity 221 times, refused every time).
  self.khri_refused_kneeling = {}

  self.khri_adaptation = setting("khri_adaptation")
  -- .lic label quirk: this echo says @khri but prints @khri_adaptation.
  dbg("  @khri: ", self.khri_adaptation)

  self.battle_cries = setting("battle_cries") or {}
  -- Transformer apply_battle_cries: each entry merged OVER its
  -- base-spells battle_cries row by name (type/command come from data).
  for index, entry in ipairs(self.battle_cries) do
    if type(entry) == "table" and entry["name"] ~= nil
        and dr_combat_data.battle_cries[entry["name"]] ~= nil then
      local merged = {}
      for key, value in pairs(dr_combat_data.battle_cries[entry["name"]]) do
        merged[key] = value
      end
      for key, value in pairs(entry) do merged[key] = value end
      self.battle_cries[index] = merged
    end
  end
  dbg("  @battle_cries: ", self.battle_cries)

  self.battle_cry_cycle = setting("battle_cry_cycle")
  if not self.battle_cry_cycle then
    self.battle_cry_cycle = {}
    for _, battle_cry in ipairs(self.battle_cries) do
      self.battle_cry_cycle[#self.battle_cry_cycle + 1] = battle_cry["name"]
    end
  end
  dbg("  @battle_cry_cycle: ", self.battle_cry_cycle)

  self.battle_cry_cooldown = setting("battle_cry_cooldown")
  dbg("  @battle_cry_cooldown: ", self.battle_cry_cooldown)

  self.roar_helm_noun = setting("roar_helm_noun")
  dbg("  @roar_helm_noun: ", self.roar_helm_noun)

  self.barb_buffs = self.buffs["barb_buffs"] or {}
  self.buffs["barb_buffs"] = nil
  dbg("  @barb_buffs: ", self.barb_buffs)

  self.barb_buffs_inner_fire_threshold =
    setting("barb_buffs_inner_fire_threshold")
  dbg("  @barb_buffs_inner_fire_threshold: ",
      self.barb_buffs_inner_fire_threshold)

  self.meditation_pause_timer = setting("meditation_pause_timer")
  dbg("  @meditation_pause_timer: ", self.meditation_pause_timer)

  self:setup_barb_buff_flags()
  flags.add("ct-battle-cry-not-facing", "(?i)You are not facing an enemy")

  self.paladin_use_badge = setting("paladin_use_badge")
  dbg("  @paladin_use_badge: ", self.paladin_use_badge)

  self.use_mana_glyph = setting("paladin_use_mana_glyph")
  -- .lic quirk: echoes the never-assigned @paladin_glyphs (nil).
  dbg("  @paladin_glyphs: ", nil)

  if self.use_mana_glyph then
    flags.add("glyph-mana-expired",
      "(?i)You sense the holy power return to normal")
    flags.set("glyph-mana-expired", true)
    debug("Added glyph of mana expiration flag.")
  end

  -- Warhorn setting -- string, array of strings, or true/false.
  self.warhorn = setting("warhorn")
  dbg("  @warhorn: ", self.warhorn)
  if type(self.warhorn) == "table" then
    self.warhorn_nouns = self.warhorn
  elseif type(self.warhorn) == "string" then
    self.warhorn_nouns = { self.warhorn }
  elseif self.warhorn == true then
    self.warhorn_nouns = { "warhorn" }
  else
    self.warhorn_nouns = {}
  end
  dbg("  @warhorn_nouns: ", self.warhorn_nouns)

  self.warhorn_cooldown = tonumber(setting("warhorn_cooldown") or 1200) or 0
  dbg("  @warhorn_cooldown: ", self.warhorn_cooldown)

  self.stomp_on_cooldown = setting("war_stomp_on_cooldown")
  dbg("  @stomp_on_cooldown: ", self.stomp_on_cooldown)

  self.pounce_on_cooldown = setting("pounce_on_cooldown")
  dbg("  @pounce_on_cooldown: ", self.pounce_on_cooldown)

  self.can_stomp = combat_state.barbarian() and self.stomp_on_cooldown
  self.can_pounce = combat_state.ranger() and self.pounce_on_cooldown

  -- Egg setting -- integer count or truthy for 1 (eggs share a noun,
  -- so ordinals are used).
  self.egg = setting("egg")
  dbg("  @egg: ", self.egg)
  if type(self.egg) == "number" then
    self.egg_count = self.egg
  elseif self.egg == true or type(self.egg) == "string" then
    self.egg_count = 1
  else
    self.egg_count = 0
  end
  dbg("  @egg_count: ", self.egg_count)

  if not (#self.warhorn_nouns == 0 and self.egg_count < 1) then
    self:set_warhorn_or_egg()
  end

  if not self.paladin_use_badge then return self end

  if equipment.drci_wearing("pilgrim badge") then
    self.paladin_badge_get_verb = "remove"
    self.paladin_badge_store_verb = "wear"
  else
    self.paladin_badge_get_verb = "get"
    self.paladin_badge_store_verb = "stow"
  end

  if not dr.vars.get("ct_paladin_last_badge_use") then
    dr.vars.set("ct_paladin_last_badge_use", os.time())
  end
  self.badge_reuse_cooldown = 1860 -- 31 minutes
  return self
end

function AbilityProcess:execute(game_state)
  dr.wait_roundtime()
  self:check_paladin_skills()
  self:check_nonspell_buffs(game_state)
  self:check_battle_cries(game_state)
  if not (self.warhorn_or_egg == nil or #self.warhorn_or_egg == 0) then
    self:use_warhorn_or_egg(game_state)
  end
  if self.can_stomp and #game_state:npcs() > 0
      and flags.active("war-stomp-ready") then
    game_state:stomp()
  end
  if self.can_pounce and #game_state:npcs() > 0
      and flags.active("pounce-ready") then
    game_state:pounce()
  end
  return false
end

-- Discovers warhorn and egg items by game ID at startup.
function AbilityProcess:set_warhorn_or_egg()
  self.egg_ids = {}
  if self.egg_count >= 1 then
    self:discover_egg("egg")
    if self.egg_count >= 2 then self:discover_egg("second egg") end
  end

  self.warhorn_items = {}
  for _, noun in ipairs(self.warhorn_nouns) do
    self:discover_warhorn(noun)
  end

  self.warhorn_or_egg = {}
  if #self.egg_ids > 0 then
    self.warhorn_or_egg[#self.warhorn_or_egg + 1] = "egg"
  end
  if #self.warhorn_items > 0 then
    self.warhorn_or_egg[#self.warhorn_or_egg + 1] = "warhorn"
  end

  if #self.warhorn_or_egg == 0 then
    message("No eggs or warhorns found in inventory!")
    return
  end

  if #self.egg_ids < self.egg_count then
    message("WARNING: wanted " .. self.egg_count .. " egg(s) but only found "
            .. #self.egg_ids .. "!")
  end
  if #self.warhorn_items < #self.warhorn_nouns then
    message("WARNING: wanted " .. #self.warhorn_nouns
            .. " warhorn(s) but only found " .. #self.warhorn_items .. "!")
  end

  dbg("Rotation: ", self.warhorn_or_egg)
  dbg("Egg IDs: ", self.egg_ids)
  dbg("Warhorn items: ", self.warhorn_items)

  local warhorn_vars = dr.vars.get("ct_warhorn") or {}
  if not warhorn_vars.last_warhorn_or_egg then
    warhorn_vars.last_warhorn_or_egg = os.time() - 600
    dr.vars.set("ct_warhorn", warhorn_vars)
  end
  self.item_cooldowns = {}
end

-- Eggs share the same noun, so ordinals are used.
function AbilityProcess:discover_egg(ordinal)
  if equipment.drci_get_item(ordinal) then
    local id = dr.hands().right.id
    self.egg_ids[#self.egg_ids + 1] = id
    debug("Discovered " .. ordinal .. " #" .. interp(id))
    equipment.drci_stow_item("#" .. interp(id))
  else
    message("Could not find '" .. ordinal .. "' in inventory.")
  end
end

-- Warhorns have distinct adjectives, so each is found by its noun.
function AbilityProcess:discover_warhorn(noun)
  if equipment.drci_remove_item(noun) then
    local id = dr.hands().right.id
    self.warhorn_items[#self.warhorn_items + 1] = { id = id, worn = true }
    debug("Discovered warhorn '" .. noun .. "' #" .. interp(id) .. " (worn)")
    equipment.drci_wear_item("#" .. interp(id))
  elseif equipment.drci_get_item(noun) then
    local id = dr.hands().right.id
    self.warhorn_items[#self.warhorn_items + 1] = { id = id, worn = false }
    debug("Discovered warhorn '" .. noun .. "' #" .. interp(id) .. " (stowed)")
    equipment.drci_stow_item("#" .. interp(id))
  else
    message("Could not find warhorn '" .. noun .. "' in inventory.")
  end
end

-- Rotate through egg/warhorn types and apply the room effect when off
-- cooldown. Room identity is the GAME room number.
function AbilityProcess:use_warhorn_or_egg(game_state)
  local room_id = tonumber((dr.field("room") or {}).number)
  if debug_enabled() then
    local warhorn_vars = dr.vars.get("ct_warhorn") or {}
    message("Time since last room effect: "
            .. ((os.time() - (tonumber(warhorn_vars.last_warhorn_or_egg) or 0))
                / 60) .. " min")
  end

  if self:room_effect_on_cooldown(room_id) then return end

  local kind = self.warhorn_or_egg[1]
  local used = false
  if kind == "egg" then
    used = self:use_egg()
  elseif kind == "warhorn" then
    used = self:use_warhorn(game_state)
  end

  if used then
    if debug_enabled() then message("SUCCESSFUL " .. kind .. " use") end
    self:record_room_effect(room_id, kind)
  end

  -- rotate! always.
  if #self.warhorn_or_egg > 1 then
    local first = table.remove(self.warhorn_or_egg, 1)
    self.warhorn_or_egg[#self.warhorn_or_egg + 1] = first
  end
end

-- Plugin decision hook first (any non-nil answer overrides); else the
-- per-character 600s timer, preserving legacy behavior exactly.
function AbilityProcess:room_effect_on_cooldown(room_id)
  if processes.warhorn_hooks.cooldown_active then
    local override = processes.warhorn_hooks.cooldown_active(room_id)
    if override ~= nil then return override end
  end

  local warhorn_vars = dr.vars.get("ct_warhorn") or {}
  return os.time()
    <= ((tonumber(warhorn_vars.last_warhorn_or_egg) or 0) + 600)
end

function AbilityProcess:record_room_effect(room_id, kind)
  local warhorn_vars = dr.vars.get("ct_warhorn") or {}
  warhorn_vars.last_warhorn_or_egg = os.time()
  dr.vars.set("ct_warhorn", warhorn_vars)
  if processes.warhorn_hooks.applied then
    processes.warhorn_hooks.applied(room_id, kind)
  end
end

function AbilityProcess:use_egg()
  local snapshot = {}
  for index, id in ipairs(self.egg_ids) do snapshot[index] = id end
  for _, id in ipairs(snapshot) do
    local last_used = self.item_cooldowns[id]
    local skip = false
    if last_used and os.time() < (last_used + 900) then
      debug("Egg #" .. interp(id) .. " on cooldown, skipping")
      skip = true
    end
    if not skip then
      local result = exchange("invoke #" .. interp(id), {
        "(?i)light envelops the area briefly",
        "(?i)The red light within the egg is dim and moves about sluggishly",
        "(?i)Something about the area inhibits",
        "(?i)Invoke what?",
        "(?i)You cannot stay hidden while using the egg.",
      })
      if dr.match("light envelops", result) then
        self.item_cooldowns[id] = os.time()
        return true
      elseif dr.match("dim and moves about sluggishly", result) then
        -- Retry in 60s.
        self.item_cooldowns[id] = os.time() - 900 + 60
      elseif dr.match("Something about the area inhibits", result) then
        message("Egg can't be used in this area. Removing from hunt.")
        array_delete(self.warhorn_or_egg, "egg")
        return false
      elseif dr.match("Invoke what", result) then
        message("Can't find egg #" .. interp(id) .. ", removing from list.")
        array_delete(self.egg_ids, id)
      elseif dr.match("You cannot stay hidden", result) then
        return false
      end
    end
  end
  return false
end

function AbilityProcess:use_warhorn(game_state)
  game_state:sheath_whirlwind_offhand()

  local snapshot = {}
  for index, item in ipairs(self.warhorn_items) do snapshot[index] = item end
  for _, item in ipairs(snapshot) do
    local id = item.id

    local last_used = self.item_cooldowns[id]
    local skip = false
    if last_used and os.time() < (last_used + self.warhorn_cooldown) then
      debug("Warhorn #" .. interp(id) .. " on cooldown, skipping")
      skip = true
    end
    if not skip then
      local get_verb = item.worn and "remove" or "get"
      local result = exchange(get_verb .. " #" .. interp(id), {
        "^You get", "^You remove", "^You take",
        "^What were you referring to",
        "^You need a free hand", "^Remove what",
      })

      if dr.match("^You get", result) or dr.match("^You remove", result)
          or dr.match("^You take", result) then
        local activation = exchange("exhale #" .. interp(id) .. " lure", {
          "(?i)Something about the area inhibits",
          "(?i)You sound a series of bursts from the",
          "(?i)Your lungs are tired from having sounded a",
          "(?i)not accomplishing much and looking rather silly",
        })

        if dr.match("Your lungs are tired", activation) then
          self:stow_warhorn_item(item)
          self.item_cooldowns[id] = os.time() - self.warhorn_cooldown + 60
        elseif dr.match("Something about the area inhibits", activation) then
          message("Can't use warhorn in this area. Removing from hunt.")
          self:stow_warhorn_item(item)
          array_delete(self.warhorn_or_egg, "warhorn")
          game_state:wield_whirlwind_offhand()
          return false
        elseif dr.match("not accomplishing much", activation) then
          message("You can't use a warhorn. Removing from hunt.")
          self:stow_warhorn_item(item)
          array_delete(self.warhorn_or_egg, "warhorn")
          game_state:wield_whirlwind_offhand()
          return false
        else
          dr.wait_roundtime()
          self.item_cooldowns[id] = os.time()
          self:stow_warhorn_item(item)
          game_state:wield_whirlwind_offhand()
          return true
        end
      elseif dr.match("^What were you referring to", result) then
        message("Warhorn #" .. interp(id) .. " NOT FOUND! Removing from list.")
        array_delete(self.warhorn_items, item)
      elseif dr.match("^You need a free hand", result)
          or dr.match("^Remove what", result) then
        game_state:wield_whirlwind_offhand()
        return false
      end
    end
  end

  game_state:wield_whirlwind_offhand()
  return false
end

function AbilityProcess:stow_warhorn_item(item)
  -- Keep the warhorn WORN after use (user 2026-08-22). The .lic trusted
  -- its discovery-time worn/stowed snapshot, so a horn discovered in a
  -- bag was stowed back forever even after the user re-wore it. Wear it;
  -- stow only when this horn genuinely can't be worn, and keep the worn
  -- flag current so the next use picks the right remove/get verb.
  local result = exchange("wear #" .. interp(item.id), {
    "(?i)You put", "(?i)You attach", "(?i)You slide", "(?i)You are already",
    "^You can't wear",
  })
  if dr.match("can't wear", result) then
    item.worn = false
    exchange("stow #" .. interp(item.id), { "(?i)You put" })
  else
    item.worn = true
  end
end

function AbilityProcess:check_paladin_skills()
  if not combat_state.paladin() then return end

  self:pray_badge()
  self:check_mana_glyph()
end

function AbilityProcess:pray_badge()
  if not self.paladin_use_badge then return end
  local last_use = tonumber(dr.vars.get("ct_paladin_last_badge_use")) or 0
  if not (os.time() - last_use > self.badge_reuse_cooldown) then return end

  local result = exchange(self.paladin_badge_get_verb .. " my pilgrim badge", {
    "(?i)You take off", "(?i)You get", "(?i)You remove",
    "(?i)What were you referring to", "(?i)You need a free hand",
    "(?i)Remove what",
  })
  if result == "You get" or result == "You remove"
      or result == "You take off" then
    equipment.retreat()
    exchange("pray my pilgrim badge", { "(?i)You think upon the immortals" })
    dr.vars.set("ct_paladin_last_badge_use", os.time())
    dr.wait_roundtime()
    exchange(self.paladin_badge_store_verb .. " my pilgrim badge",
         { "(?i)You put", "(?i)You attach" })
  elseif result == "What were you referring to" then
    message("***PILGRIM BADGE NOT FOUND! REMOVING FROM HUNT.***")
    self.paladin_use_badge = false
    return
  end
end

function AbilityProcess:check_mana_glyph()
  if not self.use_mana_glyph then return end
  if not flags.active("glyph-mana-expired") then return end

  exchange("glyph mana", { "(?i)You trace a glyph", "(?i)You begin to trace" })
  flags.reset("glyph-mana-expired")
  debug("Used Glyph of Mana!")
end

-- Barbarians without Power meditation don't see actives in the spell
-- window; monitor expiry messages instead (.lic comment).
function AbilityProcess:setup_barb_buff_flags()
  for _, name in ipairs(self.barb_buffs) do
    local ability_data = dr.spells.ability(name) or {}
    flags.add("ap-" .. name .. "-expired",
              "(?i)" .. interp(ability_data.expired))
    if not combat_state.spell_active(name) then
      flags.set("ap-" .. name .. "-expired", true)
    end
    if debug_enabled() then
      debug("setup_barb_buff_flags:: adding "
            .. inspect(flags.active("ap-" .. name .. "-expired"))
            .. " flag with an expiration message of: "
            .. interp(ability_data.expired_message))
    end
  end
end

function AbilityProcess:check_nonspell_buffs(game_state)
  for _, action in ipairs(sorted_names(self.buffs)) do
    local blob = self.buffs[action]
    local timer = game_state.cooldown_timers[action]

    -- Split the blob into the OG cooldown and the optional conditional
    -- (a fake && delimiter; conditional wrapped in double quotes).
    local blob_text = interp(blob)
    local sep = blob_text:find(" && ", 1, true)
    local cooldown_text = sep and blob_text:sub(1, sep - 1) or blob_text
    local conditional = sep and blob_text:sub(sep + 4) or nil
    local cooldown = tonumber(cooldown_text) or 0 -- Ruby to_i
    if conditional then conditional = conditional:sub(2, -2) end

    if not timer or (os.time() - timer) > cooldown then
      game_state.cooldown_timers[action] = os.time()

      if conditional == nil or ct_safe_eval(conditional) then
        exchange(action)
        dr.wait_roundtime()
      end
    end
  end

  local adaptation_words = {}
  for _, word in ipairs(equipment.split_words(interp(self.khri_adaptation))) do
    adaptation_words[#adaptation_words + 1] = capitalize_word(word)
  end
  if adaptation_words[1] == "Delay" then
    table.insert(adaptation_words, 2, "Adaptation")
  else
    table.insert(adaptation_words, 1, "Adaptation")
  end
  local adaptation_commands = {}
  if #adaptation_words > 1 then
    adaptation_commands = { "khri " .. table.concat(adaptation_words, " ") }
  end
  for _, command in ipairs(adaptation_commands) do
    local run = true
    if combat_state.spell_active("Khri Adaptation") then run = false end
    if run then
      local timer = game_state.cooldown_timers["Adaptation"]
      if not timer or (os.time() - timer) > 20 then
        if dr.spells.activate_khri(command, {}) then
          game_state.cooldown_timers["Adaptation"] = os.time()
          debug("Activated khri: " .. command)
        else
          debug("Did not activate khri: " .. command)
        end
      end
    end
  end

  for _, khri_entry in ipairs(self.khri) do
    -- A buff entry is a name, or a table when "Kneel if the khri is
    -- refused" is Yes (lib/51-configuration-adapter.lua).
    local entry_table = type(khri_entry) == "table"
    local name = "Khri " .. interp(entry_table and khri_entry.name or khri_entry)
    local kneel = entry_table and khri_entry.kneel_if_refused == true
    if not self.khri_refused_kneeling[name] then
      local timer = game_state.cooldown_timers[name]
      if not timer or (os.time() - timer) > 30 then
        local ok, why, refused_kneeling = dr.spells.activate_khri(
          name, { kneel_if_refused = kneel })
        if ok then
          game_state.cooldown_timers[name] = os.time()
          debug("Activated khri " .. name)
        elseif refused_kneeling then
          self.khri_refused_kneeling[name] = true
          message(name .. " was refused even while kneeling; not trying it"
                  .. " again this hunt (" .. tostring(why) .. ")")
        else
          debug("Did not activate khri " .. name)
        end
      end
    end
  end

  for _, name in ipairs(self.barb_buffs) do
    if flags.active("ap-" .. name .. "-expired")
        and not combat_state.spell_active(name) then
      local timer = game_state.cooldown_timers[name]
      if not timer or (os.time() - timer) > 30 then
        if name == "Tsunami"
            and (not game_state:melee_weapon_skill()
                 or equipment.right_hand() == nil
                 or equipment.right_hand() == "") then
          debug("Not activating barb_buff " .. name .. " because you're not"
                .. " currently wielding a melee weapon. Will retry when"
                .. " you're training melee weapons.")
        elseif combat_state.mana() < self.barb_buffs_inner_fire_threshold then
          debug("Not activating barb_buff " .. name .. " until have at least "
                .. interp(self.barb_buffs_inner_fire_threshold)
                .. " inner fire. You currently have "
                .. interp(combat_state.mana()) .. ".")
        elseif dr.spells.activate_barb(name,
                 { meditation_pause_timer = self.meditation_pause_timer }) then
          flags.reset("ap-" .. name .. "-expired")
          game_state.cooldown_timers[name] = os.time()
          debug("Activated barb_buff " .. name)
        else
          debug("Did not activate barb_buff " .. name)
        end
      end
    end
  end
end

function AbilityProcess:check_battle_cries(game_state, retries)
  retries = retries or 0
  local timer = game_state.cooldown_timers["Battle Cry"]
  if not (not timer or (os.time() - timer) > self.battle_cry_cooldown) then
    return
  end
  if not game_state:can_face() then return end
  if not game_state:ensure_target_face() then return end

  flags.reset("ct-battle-cry-not-facing")

  local battle_cries = {}
  for _, battle_cry in ipairs(self.battle_cries) do
    local keep = true
    if battle_cry["target_enemy"]
        and not array_includes(game_state:npcs(),
                               battle_cry["target_enemy"]) then
      keep = false
    end
    if keep and battle_cry["min_threshold"]
        and #game_state:npcs() < battle_cry["min_threshold"] then
      keep = false
    end
    if keep and battle_cry["max_threshold"]
        and #game_state:npcs() > battle_cry["max_threshold"] then
      keep = false
    end
    if keep then battle_cries[#battle_cries + 1] = battle_cry end
  end

  -- Of the ready cries, the next best per the preferred cycle.
  local battle_cry_name = nil
  for _, next_cry in ipairs(self.battle_cry_cycle) do
    for _, ready_cry in ipairs(battle_cries) do
      if ready_cry["name"] == next_cry then
        battle_cry_name = next_cry
        break
      end
    end
    if battle_cry_name then break end
  end

  local battle_cry_data = nil
  for _, battle_cry in ipairs(battle_cries) do
    if battle_cry["name"] == battle_cry_name then
      battle_cry_data = battle_cry
      break
    end
  end

  if battle_cry_data then
    dbg("Selected battle cry: ", battle_cry_data)
    if self.roar_helm_noun and debug_enabled() then
      debug("Using roar helm: " .. interp(self.roar_helm_noun))
    end

    local command = battle_cry_data["command"]
    local targeted_creature = game_state:target_creature()
    if battle_cry_data["target_enemy"] then
      targeted_creature = game_state:creature_for_name(
        battle_cry_data["target_enemy"])
      command = command .. " at "
        .. game_state:reference_for_name(battle_cry_data["target_enemy"])
    end

    if self.roar_helm_noun then
      exchange("scream " .. interp(self.roar_helm_noun))
    end
    dr.wait_roundtime()

    exchange(command)
    dr.wait_roundtime()
    if flags.active("ct-battle-cry-not-facing") then
      -- Not actually facing an enemy to roar/scream at.
      game_state.target_face_confirmed = false
      if game_state:ensure_target_face() then
        -- Bounded so a long face-next chain can't recurse unboundedly.
        if retries < 5 then
          self:check_battle_cries(game_state, retries + 1)
        end
      else
        return
      end
    else
      game_state.cooldown_timers["Battle Cry"] = os.time()
      if #self.battle_cry_cycle > 1 then
        local first = table.remove(self.battle_cry_cycle, 1)
        self.battle_cry_cycle[#self.battle_cry_cycle + 1] = first
      end
    end
  else
    debug("No battle cries met criteria")
  end
end

---------------------------------------------------------------------------
-- ManipulateProcess (.lic 3262-3319). Only constructed when
-- manipulate_threshold is set (Empath manipulation).
---------------------------------------------------------------------------

-- $ORDINALS (drvariables.rb:272).
local ORDINALS = {
  "first", "second", "third", "fourth", "fifth", "sixth", "seventh",
  "eighth", "ninth", "tenth", "eleventh", "twelfth", "thirteenth",
  "fourteenth", "fifteenth", "sixteenth", "seventeenth", "eighteenth",
  "nineteenth", "twentieth",
}

local ManipulateProcess = {}
ManipulateProcess.__index = ManipulateProcess
processes.ManipulateProcess = ManipulateProcess

function processes.new_manipulate()
  local self = setmetatable({}, ManipulateProcess)
  debug("New ManipulateProcess")

  -- Ruby &.to_i: nil stays nil.
  local threshold = setting("manipulate_threshold")
  self.threshold = threshold and (tonumber(threshold) or 0) or nil
  dbg("  @threshold: ", self.threshold)

  self.manip_to_train = setting("manipulate_only_to_train")
  dbg("  @manip_to_train: ", self.manip_to_train)

  self.last_manip = os.time() - 200
  return self
end

function ManipulateProcess:execute(game_state)
  dr.wait_roundtime()
  if game_state.danger or self.threshold == nil
      or game_state:is_construct_mode() then
    return
  end

  self.filtered_npcs = game_state:npcs()
  self.filtered_creatures = game_state.cached_creatures or {}
  if #self.filtered_creatures == 0 then
    self.filtered_creatures = {}
    for _, npc in ipairs(self.filtered_npcs) do
      self.filtered_creatures[#self.filtered_creatures + 1] = {
        target_name = npc, identity_known = false,
      }
    end
  end
  if self:should_manipulate() then self:manipulate(game_state) end
end

function ManipulateProcess:should_manipulate()
  if self.manip_to_train and combat_state.skill_xp("Empathy") > 30 then
    return false
  end

  return #self.filtered_npcs >= self.threshold
    and os.time() - self.last_manip > 120
end

function ManipulateProcess:manipulate(game_state)
  exchange("manipulate stop all", {
    "^You relax your will", "^But you aren't manipulating anything",
  })

  local manipulate_count = 0
  local npc_occurrences = {}

  for _, creature in ipairs(self.filtered_creatures) do
    local npc = creature.target_name
    -- Ruby order: next-if-construct first, THEN the threshold break.
    if not game_state:is_construct(npc) then
      if manipulate_count >= self.threshold then break end
      if creature then
      local index = npc_occurrences[npc] or 0
      local ordinal_string = ORDINALS[index + 1]

      local target = creature.identity_known and ("#" .. creature.id)
        or (interp(ordinal_string) .. " " .. interp(npc))
      local result = exchange(
        "manipulate friendship " .. trim(target), {
          "(?i)You're already manipulating", "(?i)beyond your ken",
          "(?i)You attempt to empathically manipulate", "(?i)You strain",
          -- The game's other at-capacity answer (Elanthipedia Manipulate:
          -- two creatures at once; Brachius 2026-10-07).
          "(?i)unable to grasp",
          "(?i)does not seem to have a life essence", "(?i)Manipulate what",
          "(?i)deep sense of loss",
        })
      if result == "does not seem to have a life essence" then
        game_state:add_construct(npc)
      elseif result == "deep sense of loss" then
        message("***WARNING*** Too shocked to manipulate -- disabling"
                .. " manipulation for this hunt")
        self.threshold = nil
        break
      else
        manipulate_count = manipulate_count + 1
        npc_occurrences[npc] = (npc_occurrences[npc] or 0) + 1
      end
      end
    end
  end

  self.last_manip = os.time()
end

---------------------------------------------------------------------------
-- TrainerProcess (.lic 3321-3996).
--
-- Decisions (recorded in PORT-STATE): training_abilities accepts an
-- ORDERED ARRAY form ({name=, cooldown=|check=} entries — the config
-- migration emits it; author order IS the ability priority) with a
-- sorted-name fallback for a plain map; DRCTH goes through the
-- dr.theurgy LOUD-ERROR seam (OPEN ITEM, live-critical for Braxa's
-- Meraud commune — which is the user's CUSTOM block, ported verbatim);
-- locksmithing/heal-remedy companion scripts are loud-error seams; the
-- $ALMANAC cross-script branch is a constant-false guard; the Astro
-- observe LICH_VERSION legacy branch is dropped and constellations
-- data is unconverted (loud error at the site); select_ability's
-- cooldown_timers[nil] write uses the B-3 "__none__" sentinel.
---------------------------------------------------------------------------

-- $tactics_actions (63's skill groups: bob/weave/circle).
local TACTICS_ACTIONS = { "bob", "weave", "circle" }

local function theurgy()
  if dr.theurgy == nil then
    error("combat-processes: dr.theurgy (DRCTH) is not ported — build it"
          .. " before Braxa's Meraud commune (OPEN ITEM)", 0)
  end
  return dr.theurgy
end

-- This list is the single spelling authority for configured training
-- abilities. Configuration Studio's dropdown is generated from this exact
-- table, and the runtime canonicalizes every configured row through it.
processes.TRAINING_ABILITY_NAMES = {
  "Almanac",
  "Ambush Choke",
  "Ambush Stun",
  "Analyze",
  "App",
  "App Bundle",
  "App Careful",
  "App Pouch",
  "App Quick",
  "Astro",
  "Barb Research Augmentation",
  "Barb Research Utility",
  "Barb Research Warding",
  "Berserk Avalanche",
  "Berserk Landslide",
  "Charged Maneuver",
  "Collect",
  "Commands",
  "Confidence",
  "Favor Orb",
  "Flee",
  "Herbs",
  "Hunt",
  "Khri Prowess",
  "Locksmithing",
  "Meraud",
  "Perc",
  "Perc Health",
  "PercMana",
  "Pray",
  "PrayerMat",
  "Recall",
  "Ret Stealth",
  "Retreat Stealth",
  "Scream",
  "Smite",
  "Stealth",
  "Summon Aether Domain",
  "Summon Air Domain",
  "Summon Earth Domain",
  "Summon Electricity Domain",
  "Summon Fire Domain",
  "Summon Water Domain",
  "Tactics",
  "Teach",
  "Tessera",
}

local training_ability_by_lower = {}
for _, ability_name in ipairs(processes.TRAINING_ABILITY_NAMES) do
  training_ability_by_lower[string.lower(ability_name)] = ability_name
end

local function canonical_training_ability_name(value)
  return training_ability_by_lower[string.lower(tostring(value or ""))]
end

local TrainerProcess = {}
TrainerProcess.__index = TrainerProcess
processes.TrainerProcess = TrainerProcess

function processes.new_trainer()
  local self = setmetatable({}, TrainerProcess)
  debug("New TrainerProcess")

  -- training_abilities: ordered array form {name=, cooldown=|check=}
  -- (native, priority-preserving) or plain map (sorted-name fallback).
  self.training_abilities = {}
  self.ability_order = {}
  local raw_abilities = setting("training_abilities") or {}
  if raw_abilities[1] ~= nil and type(raw_abilities[1]) == "table"
      and raw_abilities[1]["name"] then
    for _, entry in ipairs(raw_abilities) do
      local name = canonical_training_ability_name(entry["name"])
      if not name then
        message("Ignoring unknown training ability: "
                .. tostring(entry["name"]))
      else
        local info = {}
        for key, value in pairs(entry) do
          if key ~= "name" then info[key] = value end
        end
        -- A cooldown-only entry collapses to the Lich scalar form.
        if info.check == nil and info.cooldown ~= nil then
          local only_cooldown = true
          for key in pairs(info) do
            if key ~= "cooldown" then only_cooldown = false end
          end
          if only_cooldown then info = info.cooldown end
        end
        self.training_abilities[name] = info
        self.ability_order[#self.ability_order + 1] = name
      end
    end
  else
    for _, configured_name in ipairs(sorted_names(raw_abilities)) do
      local name = canonical_training_ability_name(configured_name)
      if name then
        self.training_abilities[name] = raw_abilities[configured_name]
        self.ability_order[#self.ability_order + 1] = name
      else
        message("Ignoring unknown training ability: "
                .. tostring(configured_name))
      end
    end
  end
  dbg("  @training_abilities: ", self.training_abilities)

  self.skill_map = {
    ["Almanac"] = "Anything",
    ["Ambush Choke"] = "Debilitation",
    ["Ambush Stun"] = setting("stun_skill"),
    ["Analyze"] = "Tactics",
    ["App Bundle"] = "Appraisal",
    ["App Careful"] = "Appraisal",
    ["App Pouch"] = "Appraisal",
    ["App Quick"] = "Appraisal",
    ["App"] = "Appraisal",
    ["Astro"] = "Astrology",
    -- Debilitation cannot be learned via meditate research because it
    -- is a combat skill (contest an opponent, e.g. roaring) (.lic).
    ["Barb Research Augmentation"] = "Augmentation",
    ["Barb Research Utility"] = "Utility",
    ["Barb Research Warding"] = "Warding",
    ["Berserk Landslide"] = "Warding",
    ["Berserk Avalanche"] = "Utility",
    ["Charged Maneuver"] = "Expertise",
    ["Collect"] = "Outdoorsmanship",
    ["Favor Orb"] = "Anything",
    ["Flee"] = "Athletics",
    ["Hunt"] = "Perception",
    ["Khri Prowess"] = "Debilitation",
    ["Meraud"] = "Theurgy",
    ["Perc Health"] = "Empathy",
    ["Perc"] = "Attunement",
    ["PercMana"] = "Attunement",
    ["Pray"] = "Theurgy",
    ["PrayerMat"] = "Theurgy",
    ["Recall"] = "Scholarship",
    ["Scream"] = "Bardic Lore",
    ["Smite"] = "Conviction",
    ["Stealth"] = "Stealth",
    ["Tactics"] = "Tactics",
    ["Teach"] = "Scholarship",
    ["Tessera"] = "Trading",
    ["Locksmithing"] = "Locksmithing",
  }

  if combat_state.ranger() then
    self.skill_map["Hunt"] = { "Perception", "Instinct" }
  end
  self.favor_god = setting("favor_god")
  if setting("favor_goal") and self.favor_god then
    local orb = exchange("tap " .. interp(self.favor_god) .. " orb",
                     { "(?i)The orb is delicate", "(?i)I could not find" })
    if dr.match("delicate", orb) then
      self.training_abilities["Favor Orb"] = setting("favor_orb_rub_frequency")
      self.ability_order[#self.ability_order + 1] = "Favor Orb"
    end
  end

  -- Skill check that you can summon an elemental domain. Iterate a
  -- snapshot: delete_ability mutates ability_order (Ruby snapshots via
  -- .keys.select).
  local summoning_ranks = combat_state.skill_rank("Summoning")
  local ability_order_snapshot = {}
  for index, ability in ipairs(self.ability_order) do
    ability_order_snapshot[index] = ability
  end
  for _, ability in ipairs(ability_order_snapshot) do
    if dr.match("(?i)Summon .* Domain", ability)
        and summoning_ranks < 200 then
      message("Removing training ability '" .. ability .. "' because you"
              .. " need at least 200 ranks of Summoning, and you only have "
              .. summoning_ranks)
      self:delete_ability(ability)
    end
  end

  self.no_app = {}

  self.dont_stalk = setting("dont_stalk")
  dbg("  @dont_stalk: ", self.dont_stalk)

  self.hide_type = setting("hide_type")
  dbg("  @hide_type: ", self.hide_type)

  self.force_unhide = setting("force_unhide")
  dbg("  @force_unhide: ", self.force_unhide)

  self.stun_weapon = setting("stun_weapon")
  dbg("  @stun_weapon: ", self.stun_weapon)

  self.stun_weapon_skill = setting("stun_weapon_skill")
  dbg("  @stun_weapon_skill: ", self.stun_weapon_skill)

  self.theurgy_supply_container = setting("theurgy_supply_container")
  dbg("  @theurgy_supply_container: ", self.theurgy_supply_container)

  self.water_holder = setting("water_holder")
  dbg("  @water_holder: ", self.water_holder)

  self.flint_lighter = setting("flint_lighter")
  dbg("  @flint_lighter: ", self.flint_lighter)

  self.prayer_mat = setting("prayer_mat")
  dbg("  @prayer_mat: ", self.prayer_mat)

  self.prayer_mat_container = setting("prayer_mat_container")
    or setting("theurgy_supply_container")
  dbg("  @prayer_mat_container: ", self.prayer_mat_container)

  self.dirt_stacker = setting("dirt_stacker")
  dbg("  @dirt_stacker: ", self.dirt_stacker)

  self.forage_item = setting("forage_item")
  dbg("  @forage_item: ", self.forage_item)

  self.analyze_retry_count = setting("combat_analyze_retry_count")
  dbg("  @analyze_retry_count: ", self.analyze_retry_count)

  self.combat_teaching_skill = setting("combat_teaching_skill")
  dbg("  @combat_teaching_skill: ", self.combat_teaching_skill)

  self.combat_training_abilities_target =
    setting("combat_training_abilities_target")
  dbg("  @combat_training_abilities_target: ",
      self.combat_training_abilities_target)

  self.combat_trainer_herbs_allowhands =
    setting("combat_trainer_herbs_allowhands")
  dbg("  @combat_trainer_herbs_allowhands: ",
      self.combat_trainer_herbs_allowhands)

  self.telescope_storage = setting("telescope_storage")
  dbg("  @telescope_storage: ", self.telescope_storage)

  self.have_telescope = setting("have_telescope")
  dbg("  @have_telescope: ", self.have_telescope)

  self.telescope_name = setting("telescope_name")
  dbg("  @telescope_name: ", self.telescope_name)

  self.astrology_prediction_skills_survival =
    (setting("astrology_prediction_skills") or {})["survival"]
  dbg("  @astrology_prediction_skills_survival: ",
      self.astrology_prediction_skills_survival)

  self.gem_pouch_adjective = setting("gem_pouch_adjective")
  dbg("  @gem_pouch_adjective: ", self.gem_pouch_adjective)

  self.gem_pouch_noun = setting("gem_pouch_noun")
  dbg("  @gem_pouch_noun: ", self.gem_pouch_noun)

  self.almanac_skills = setting("almanac_skills")
  dbg("  @almanac_skills: ", self.almanac_skills)

  self.almanac_priority_skills = setting("almanac_priority_skills")
  -- .lic label quirk: no colon after @almanac_priority_skills.
  dbg("  @almanac_priority_skills ", self.almanac_priority_skills)

  self.almanac = setting("almanac_noun")
  dbg("  @almanac: ", self.almanac)

  self.barb_buffs_inner_fire_threshold =
    setting("barb_buffs_inner_fire_threshold")
  dbg("  @barb_buffs_inner_fire_threshold: ",
      self.barb_buffs_inner_fire_threshold)

  self.always_use_maneuvers = setting("always_use_maneuvers")
  dbg("  @always_use_maneuvers: ", self.always_use_maneuvers)

  self.tessera_mindstates = setting("tessera_mindstates")
  dbg("  @tessera_mindstates: ", self.tessera_mindstates)
  return self
end

function TrainerProcess:delete_ability(name)
  self.training_abilities[name] = nil
  array_delete(self.ability_order, name)
end

function TrainerProcess:execute(game_state)
  dr.wait_roundtime()
  if game_state.danger then return end

  local ability = self:select_ability(game_state)
  local name = interp(ability)
  if name == "Commands" then
    self:send_commands()
  elseif dr.match("(?i)^PercMana$", name) then
    self:moon_mage_perc(game_state)
  elseif dr.match("(?i)^Perc$", name) then
    if not game_state:is_retreating() then
      exchange("perc", {
        "(?i)You reach out",
        "(?i)Strangely, you can sense absolutely nothing.",
        "(?i)Something in the area is interfering with your ability to perceive power.",
      })
    end
  elseif dr.match("(?i)^Perc Health$", name) then
    exchange("perc heal", { "(?i)You close your eyes" })
  elseif dr.match("(?i)^Astro$", name) then
    self:astrology(game_state)
  elseif dr.match("(?i)^Flee$", name) then
    local flee = exchange("flee bluff", {
      "(?i)You begin", "(?i)see anything engaged with you",
      "(?i)You suddenly realize",
    })
    if flee ~= "see anything engaged with you" then
      dr.wait_text("Obvious")
    end
  elseif dr.match("(?i)^App$", name) then
    self:appraise(game_state, "")
  elseif dr.match("(?i)^App Quick$", name) then
    self:appraise(game_state, "quick")
  elseif dr.match("(?i)^App Careful$", name) then
    self:appraise(game_state, "careful")
  elseif dr.match("(?i)^App Pouch$", name) then
    equipment.retreat()
    exchange("app my " .. interp(self.gem_pouch_adjective) .. " "
         .. interp(self.gem_pouch_noun) .. " quick", {
      "(?i)You sort", "(?i)Appraise what", "(?i)You cannot appraise",
      "(?i)You can't appraise", "(?i)There doesn't appear to be anything",
    })
  elseif dr.match("(?i)^App Bundle$", name) then
    equipment.retreat()
    exchange("app my bundle quick", {
      "(?i)You scan", "(?i)Appraise what", "(?i)You cannot appraise",
      "(?i)You can't appraise",
    })
  elseif dr.match("(?i)^Summon (.*?) Domain$", name) then
    local element = dr.captures("(?i)^Summon (.*?) Domain$", name)[2]
    equipment.retreat()
    exchange("summon " .. interp(element) .. " domain", {
      "(?i)turn your attention inward", "(?i)It isn't possible to perform",
      "(?i)Summon allows Warrior Mages", "(?i)Roundtime",
    })
    dr.wait_roundtime()
    equipment.fix_standing()
  elseif dr.match("(?i)^Tactics$", name) then
    if game_state:can_engage() then
      if not game_state:ensure_target_face() then return false end
      exchange(TACTICS_ACTIONS[math.random(#TACTICS_ACTIONS)], {
        "(?i)roundtime", "(?i)There is nothing else", "(?i)Face what",
        "(?i)You must be closer", "(?i)You must be standing",
        "(?i)Strangely, you don't feel like fighting right now",
        "(?i)flying too high for you to attack",
      })
    end
  elseif dr.match("(?i)^Analyze$", name) then
    self:analyze(game_state, 0)
  elseif dr.match("(?i)^Hunt$", name) then
    if not game_state:is_retreating() then
      exchange("hunt", {
        "(?i)You take note of ",
        "(?i)You find yourself unable to hunt in this area",
      })
    end
  elseif dr.match("(?i)^Teach$", name) then
    local friends = dr.vars.get("friends") or {}
    -- DRRoom.pcs = BARE names via Lich's extract_pcs chain (drdefs.rb:
    -- 124-146): strip the status clause and parenthetical, keep the last
    -- \w+ run ("Empath Alaint who is sitting" -> "Alaint"). Raw
    -- display_name would never equal a friends entry (second-read fix).
    local pcs = {}
    for _, pc in ipairs((dr.field("room") or {}).player_roster or {}) do
      local text = tostring(pc.display_name or "")
      local status = dr.captures(
        "^(.*?) (?:who |whose body )?(?:has|is|appears|glows) .+$", text)
      if status then text = status[2] end
      local parenthetical = dr.captures("^(.*?) \\(.+\\)", text)
      if parenthetical then text = parenthetical[2] end
      local capture = dr.captures("(\\w+)$", text)
      if capture then pcs[#pcs + 1] = capture[2] end
    end
    for _, character in ipairs(friends) do
      if array_includes(pcs, character) then
        exchange("teach " .. interp(self.combat_teaching_skill) .. " to "
             .. interp(character), {
          "(?i)You begin to", "(?i)is already listening to you",
          "(?i)is listening to someone else",
          "(?i)I could not find who you were referring to",
          "(?i)You have already offered",
          "(?i)That person is too busy teaching",
          "(?i)You are already teaching",
          "(?i)You cannot teach two different classes at the same time",
          "(?i)is not paying attention to you",
          "(?i)You cannot listen to a teacher and teach",
          "(?i)already trying to teach you something",
          "(?i)trying to teach someone else",
        })
      end
    end
  elseif dr.match("(?i)^Pray$", name) then
    exchange("pray " .. interp(self.favor_god), {
      "(?i)You offer a quiet prayer", "(?i)Clasping your hands humbly",
      "(?i)You hum under your breath", "(?i)You murmur under your breath",
      "(?i)You proclaim cheerfully", "(?i)You raise your voice",
      "(?i)You glance heavenward", "(?i)You quietly go over the mantra",
      "(?i)Immersing yourself in your faith", "(?i)You bow your head",
      "(?i)You murmur softly to yourself", "(?i)You pray in susurration",
      "(?i)You raise your fist", "(?i)You lift your chin proudly",
      "(?i)Feeling your blood boiling", "(?i)You sigh and say softly",
      "(?i)You open your arms", "(?i)You glance at your surroundings",
      "(?i)You mutter a prayer", "(?i)Aligning your thoughts",
      "(?i)You grumble ominously", "(?i)You offer a prayer",
      "(?i)You pray quietly", "(?i)You throw your head back",
      "(?i)With a mirthful laugh", "(?i)Smiling joyously",
      "(?i)You chant solemnly", "(?i)You roll your eyes heavenward",
      "(?i)You intone serenely", "(?i)You narrow your eyes",
      "(?i)You take a deep breath", "(?i)You recite fervently",
      "(?i)With an exultant grin", "(?i)With renewed purpose",
      "(?i)Drawing your fist to your heart",
      "(?i)Glancing furtively at the comforting",
      "(?i)You close your eyes and slow",
      "(?i)You still your thoughts and whisper",
      "(?i)You prepare to take lives", "(?i)You raise your hands lightly",
      "(?i)Bristling up against a sudden",
      "(?i)You slowly square your shoulders",
      "(?i)You tap the center of your forehead",
      "(?i)You whisper your prayer",
      "(?i)With a pat you double-check", "(?i)Quietly touching your lips",
    })
  elseif dr.match("(?i)^Scream$", name) then
    if #game_state:npcs() > 0 then
      if not game_state:ensure_target_face() then return false end
      exchange("Scream conc", {
        "(?i)Inhaling deeply", "(?i)There is nothing",
        "(?i)You open your mouth, then close it suddenly, looking somewhat like a fish",
        "(?i)Scream at what?",
      })
    end
  elseif dr.match("(?i)^Khri Prowess$", name) then
    -- Lich kneels here only under its kneel_khri setting, which is gone
    -- (Brachius 2026-10-16), so Prowess is always started standing.
    if #game_state:npcs() > 0 then
      exchange("khri prowess", {
        "(?i)Remembering the mantra of mind over matter",
        "(?i)You're already using the Prowess meditation.",
        "(?i)previous use of the Prowess", "(?i)Your body is willing",
        "(?i)Your mind and body are willing",
      })
    end
  elseif dr.match("(?i)^Stealth$", name) then
    self:hide_action(game_state)
  elseif dr.match("(?i)^Confidence$", name) then
    if combat_state.guild() == "Thief" then
      self:hide_action(game_state)
    else
      message("Confidence is only for thieves, removing from"
              .. " training_abilities.")
      self:delete_ability("Confidence")
    end
  elseif dr.match("(?i)^(Ret|Retreat) Stealth$", name) then
    equipment.retreat()
    self:hide_action(game_state)
  elseif dr.match("(?i)^Ambush Stun$", name) then
    return self:ambush_stun(game_state)
  elseif dr.match("(?i)^Ambush Choke$", name) then
    self:ambush_choke(game_state)
  elseif dr.match("(?i)^Favor Orb$", name) then
    exchange("rub my " .. interp(self.favor_god) .. " orb")
  elseif dr.match("(?i)^Charged Maneuver$", name) then
    -- Tells the attack process to perform a combat maneuver when it can.
    -- The Studio switch "Use charged maneuvers" = No leaves it disarmed.
    if game_state.charged_maneuvers_enabled ~= false then
      game_state.use_charged_maneuvers = true
    end
  elseif dr.match("(?i)^Meraud$", name) then
    self:meraud_commune(game_state)
  elseif dr.match("(?i)^PrayerMat$", name) then
    self:pray_mat(game_state)
  elseif dr.match("(?i)^Recall$", name) then
    if #game_state:npcs() > 0 then
      exchange("recall " .. game_state:target_reference(), {
        "(?i)Roundtime", "(?i)You are far too occupied",
        "(?i)You search your mind",
      })
    end
  elseif dr.match("(?i)^Barb Research Augmentation$", name) then
    exchange("meditate research monkey", {
      "^You clear your mind and begin to meditate",
      "^What did you want to research",
    })
  elseif dr.match("(?i)^Barb Research Warding$", name) then
    exchange("meditate research turtle", {
      "^You clear your mind and begin to meditate",
      "^What did you want to research",
    })
  elseif dr.match("(?i)^Barb Research Utility$", name) then
    exchange("meditate research prediction", {
      "^You clear your mind and begin to meditate",
      "^What did you want to research",
    })
  elseif dr.match("(?i)^Berserk Landslide$", name) then
    dr.spells.activate_barb("Landslide")
  elseif dr.match("(?i)^Berserk Avalanche$", name) then
    dr.spells.activate_barb("Avalanche")
  elseif dr.match("(?i)^Collect$", name) then
    -- Collect's high RT can overrun the weapon switch window when loaded.
    if game_state.loaded then return end
    game_state:sheath_whirlwind_offhand()
    equipment.retreat()
    game_state:engage_slow()
    -- DRC.collect / DRC.kick_pile? are unported (Collect ability seam).
    error("combat-processes: DRC.collect/kick_pile are not ported"
          .. " (Collect training ability)", 0)
  elseif dr.match("(?i)^Almanac$", name) then
    if not dr.vars.get("ct_almanac_last_use") then
      dr.vars.set("ct_almanac_last_use", os.time() - 600)
    end
    self:use_almanac(game_state)
  elseif dr.match("(?i)^Locksmithing$", name) then
    error("combat-processes: the locksmithing companion script is not"
          .. " ported (no cross-script mechanisms)", 0)
  elseif dr.match("(?i)^Smite$", name) then
    self:smite(game_state)
  elseif dr.match("(?i)^Herbs$", name) then
    error("combat-processes: the heal-remedy companion script is not"
          .. " ported (no cross-script mechanisms)", 0)
  elseif dr.match("(?i)^Tessera$", name) then
    self:invest_in_tessera(game_state)
  end
  dr.wait_roundtime()
  return false
end

function TrainerProcess:hide_action(game_state)
  if processes.hide(self.hide_type) and not self.dont_stalk
      and #game_state:npcs() > 0 and self.hide_type == "hide" then
    local stalk = exchange("stalk " .. game_state:target_reference(), {
      "(?i)Stalk what", "(?i)Try being out of sight",
      "(?i)You move into position", "(?i)already stalking",
      "(?i)discovers you, ruining your hiding place",
    })
    local stalked = stalk == "You move into position"
      or stalk == "already stalking"
    if stalked then
      exchange("stop stalk", { "(?i)You're not stalking anything though",
                           "(?i)You stop stalking" })
    end
  end
  if (#game_state:npcs() == 0 or self.force_unhide)
      and processes.hiding() then
    exchange("unhide", {
      "(?i)You come out of hiding", "(?i)You slip out of hiding",
      "(?i)But you are not",
      "(?i)You try to creep out of hiding but your injuries cause you to stumble and crash to the ground!",
    })
  end
end

function TrainerProcess:almanac_sort_by_rate_then_rank(skills)
  local best = nil
  for _, skill in ipairs(skills or {}) do
    if combat_state.skill_xp(skill) < 18 then
      if best == nil
          or combat_state.skill_xp(skill) < combat_state.skill_xp(best)
          or (combat_state.skill_xp(skill) == combat_state.skill_xp(best)
              and combat_state.skill_rank(skill)
                < combat_state.skill_rank(best)) then
        best = skill
      end
    end
  end
  return best
end

function TrainerProcess:skill_with_lowest_mindstate()
  local list = {}
  local snapshot = dr.skills.snapshot()
  for _, skill in ipairs((snapshot and snapshot.skills) or {}) do
    local rank = tonumber(skill.rank) or 0
    if skill.mindstate ~= nil and rank ~= 1750 and rank ~= 0
        and skill.name ~= "Mechanical Lore" then
      list[#list + 1] = { skill.name, tonumber(skill.mindstate) or 0 }
    end
  end
  table.sort(list, function(a, b) return a[2] < b[2] end)
  if not list[1] then return nil end
  local name = list[1][1]
  for _, prefix in ipairs({ "Lunar ", "Life ", "Arcane ", "Holy ",
                            "Elemental " }) do
    if name:sub(1, #prefix) == prefix then
      name = name:sub(#prefix + 1)
      break
    end
  end
  return name
end

function TrainerProcess:use_almanac(game_state)
  if not self.almanac then return end
  local last_use = tonumber(dr.vars.get("ct_almanac_last_use")) or 0
  if not (os.time() - last_use >= 600) then return end
  if equipment.left_hand() and not game_state.currently_whirlwinding then
    return
  end

  local training_skill = nil
  -- Ruby `unless @almanac_skills.empty?`: a NIL list nil-flows INTO the
  -- selection (nil.empty? is falsy under the NilClass patch) and falls
  -- through the nil sorters to skill_with_lowest_mindstate; only an
  -- explicit [] skips selection (second-read fix).
  if self.almanac_skills == nil or #self.almanac_skills > 0 then
    training_skill =
      self:almanac_sort_by_rate_then_rank(self.almanac_priority_skills)
      or self:almanac_sort_by_rate_then_rank(self.almanac_skills)
      or self:skill_with_lowest_mindstate()
    debug("training skill is " .. interp(training_skill))
    if not training_skill then return end
  end

  if game_state.currently_whirlwinding then
    game_state:sheath_whirlwind_offhand()
  end
  equipment.retreat()
  game_state:engage_slow()

  -- Lich: if Script.running?('almanac') && $ALMANAC — the almanac
  -- companion script does not exist in GrayDR (constant false).
  local almanac_script_running = false
  if almanac_script_running then
    error("unreachable: $ALMANAC cross-script path", 0)
  end

  if not (equipment.drci_get_item_if_not_held(self.almanac)
          and equipment.in_hands(self.almanac)) then
    if not equipment.drci_exists(self.almanac) then
      message("Almanac not found, disabling almanac usage for this hunt.")
      self.almanac = nil
    end
    if game_state.currently_whirlwinding then
      game_state:wield_whirlwind_offhand()
    end
    return
  end
  if training_skill then
    exchange("turn " .. interp(self.almanac) .. " to " .. interp(training_skill),
         { "(?i)You turn", "(?i)You attempt to turn" })
  end
  exchange("study my " .. interp(self.almanac), {
    "(?i)You set about", "(?i)gleaned all the insight you can",
    "(?i)Study what",
  })
  dr.wait_roundtime()
  equipment.drci_put_away_item(self.almanac)
  dr.vars.set("ct_almanac_last_use", os.time())
  if game_state.currently_whirlwinding then
    game_state:wield_whirlwind_offhand()
  end
end

function TrainerProcess:smite(game_state)
  if #game_state:npcs() == 0 then return end
  if game_state:brawling() or game_state:offhand()
      or game_state:aimed_skill() then
    return
  end
  if equipment.right_hand() == nil then return end

  if not game_state:ensure_target_face() then return end
  exchange("smite", {
    "(?i)Drawing strength from your conviction",
    "(?i)Drawing upon holy wrath", "(?i)You aren't close enough",
    "(?i)What are you trying to attack",
  })
end

-- The user's CUSTOM Meraud commune (this install's .lic): retreat out of
-- melee instead of requiring an empty room, so a sub-300 Theurgy
-- character can run it mid-hunt (.lic comment block, ported verbatim).
function TrainerProcess:meraud_commune(game_state)
  -- Training an aimed weapon skill uses a different stow/wield flow.
  if game_state:aimed_skill() then
    self:reset_ability(game_state, "Meraud")
    return
  end
  local sense = exchange("commune sense",
                     { "(?i)roundtime", "(?i)Meraud", "(?i)Meraud's" })
  if dr.match("(?i)meraud", sense) then
    self:reset_ability(game_state, "Meraud", 60)
    game_state.blessed_room = true
    return
  end
  dr.wait_roundtime()
  if #game_state:npcs() > 0 then equipment.retreat() end
  equipment.stow_weapon(game_state:weapon_name())
  if not (theurgy().sprinkle_holy_water(self.theurgy_supply_container,
                                        self.water_holder, dr.character())
          and theurgy().wave_incense(self.theurgy_supply_container,
                                     self.flint_lighter, dr.character())) then
    message("Holy water sprinkling, or incense waving routine failed,"
            .. " skipping Meraud commune")
    equipment.wield_weapon(game_state:weapon_name(),
                           game_state:weapon_skill())
    self:delete_ability("Meraud")
    return
  end

  dr.wait_ms(1000)
  equipment.wield_weapon(game_state:weapon_name(), game_state:weapon_skill())
  exchange("commune meraud", {
    "^You struggle to commune", "(?i)Nothing happens.",
    "(?i)you have attempted a commune too recently",
    "(?i)You close your eyes and concentrate, letting your mind still and feeling your breathing grow shallow",
    "(?i)the ground is already consecrated",
  })
  dr.wait_roundtime()
  equipment.fix_standing()
  game_state.blessed_room = true
end

function TrainerProcess:pray_mat(game_state)
  if not equipment.drci_exists(self.prayer_mat, self.prayer_mat_container) then
    message("*** Cannot run PrayerMat; need prayer mat in"
            .. " prayer_mat_container or in theurgy_supply_container")
    self:delete_ability("PrayerMat")
    return
  end
  dr.wait_roundtime()
  equipment.retreat()
  equipment.stow_weapon(game_state:weapon_name())

  if not equipment.drci_get_item(self.prayer_mat,
                                 self.prayer_mat_container) then
    message("*** Cannot run PrayerMat; Cannot get prayer mat from"
            .. " prayer_mat_container, or from theurgy_supply_container.")
    self:delete_ability("PrayerMat")
    return
  end
  equipment.fix_standing()
  exchange("unroll " .. interp(self.prayer_mat),
       { "(?i)reverently lay your", "(?i)need to be holding that first" })

  exchange("kneel " .. interp(self.prayer_mat),
       { "(?i)You humbly kneel", "(?i)You kneel in the water" })
  exchange("kiss " .. interp(self.prayer_mat),
       { "(?i)You bend forward to kiss" })

  if equipment.drci_get_item("wine", self.theurgy_supply_container) then
    -- Unblessed wine gives NO messaging on pour; a short suppressed
    -- timeout prevents the 15s hang (.lic comment).
    exchange("pour wine on " .. interp(self.prayer_mat), {
      "(?i)You quietly pour", "(?i)Pour what", "(?i)You set aside",
    }, { timeout_seconds = 2, suppress_no_match = true })
    theurgy().empty_cleric_hands(self.theurgy_supply_container)
  else
    message("*** Finishing PrayerMat early; Cannot get wine from"
            .. " theurgy_supply_container")
    self:delete_ability("PrayerMat")
  end
  equipment.fix_standing()
  exchange("roll " .. interp(self.prayer_mat), {
    "(?i)carefully gather up", "(?i)need to be holding that first",
    "(?i)not on the ground",
  })
  equipment.drci_put_away_item(self.prayer_mat, self.prayer_mat_container)
  equipment.wield_weapon(game_state:weapon_name(), game_state:weapon_skill())
end

function TrainerProcess:ambush_stun(game_state)
  if not game_state:can_ambush_stun() then return false end

  local dead_count = #dead_room_npcs()
  if not (game_state:weapon_name() == self.stun_weapon
          and not game_state:offhand()) then
    equipment.stow_weapon(game_state:weapon_name())
    game_state:wield_specific_weapon(self.stun_weapon,
                                     self.stun_weapon_skill)
  end

  if processes.hide() then
    if not game_state:ensure_target_face() then return false end
    exchange("ambush stun", {
      "(?i)Wouldn't it be better if you used a melee weapon?",
      "(?i)You must be hidden or invisible to ambush",
      "(?i)You aren't close enough to attack",
      "(?i)You don't have enough focus",
      "(?i)You don't think you have enough focus", "(?i)Roundtime",
      "(?i)is already out cold",
    })
    dr.wait_roundtime()
  end

  if not (game_state:weapon_name() == self.stun_weapon
          and not game_state:offhand()) then
    equipment.stow_weapon(self.stun_weapon)
    game_state:wield_weapon()
  end
  return #dead_room_npcs() > dead_count
end

function TrainerProcess:ambush_choke(game_state)
  if not game_state:can_ambush_stun() then return end
  if not self.dirt_stacker then return end
  if self.dirt_empty then return end

  if exchange("push my " .. interp(self.dirt_stacker), {
    "(?i)You push", "(?i)have any dirt", "(?i)I don't think pushing",
  }) ~= "You push" then
    self.dirt_empty = true
    return
  end

  local dirt_in_hand = true
  if processes.hide() then
    if not game_state:ensure_target_face() then return end
    dirt_in_hand = exchange("ambush choke", {
      "(?i)Wouldn't it be better if you used a melee weapon?",
      "(?i)You must be hidden or invisible to ambush",
      "(?i)You aren't close enough to attack",
      "(?i)You don't have enough focus",
      "(?i)You don't think you have enough focus",
      "(?i)Snipe dirt at somebody", "(?i)Roundtime",
    }) ~= "Roundtime"
    dr.wait_roundtime()
  end

  if not dirt_in_hand then return end

  exchange("put my dirt in my " .. interp(self.dirt_stacker),
       { "(?i)dumping some dirt", "(?i)What were you referring" })
end

function TrainerProcess:analyze(game_state, fail_count)
  if not game_state:can_engage() then return end
  if fail_count > self.analyze_retry_count then return end
  if combat_state.skill_xp("Tactics")
      >= self.combat_training_abilities_target then
    return
  end

  if not game_state:ensure_target_face() then return end
  -- "is already quite dead": we analyze the exact target (Lich sends a
  -- bare `analyze` at whatever it faces), and the cached target can be
  -- the creature killed and looted earlier in this same tick (Brachius
  -- 2026-09-08, "The shadowfrost moth is already quite dead.", both the
  -- "#id" and the ambiguous-roster noun form; 15 s stall each while
  -- unmatched). Lich carries the same arm on `engage`. Drop the dead
  -- target so the next tick selects a living one; no retry, no roundtime.
  local result = exchange("analyze " .. game_state:target_reference(), {
    "(?i)roundtime", "(?i)Analyze what",
    "(?i)Your analysis reveals a massive opening",
    "You reveal an? .* (?:weakness|opening)",
    "Your analysis reveals an? .* (?:weakness|opening)",
    "(?i)You fail to find any holes", "(?i)There is nothing else",
    "(?i)Face what", "(?i)You must be closer", "(?i)You must be standing",
    "(?i)Strangely, you don't feel like fighting right now",
    "(?i)flying too high for you to attack", "(?i)Bumbling, you slip",
    "(?i)is already quite dead",
  })
  if dr.match("(?i)is already quite dead", result) then
    game_state:drop_dead_target()
    return
  elseif dr.match("(?i)^Analyze what", result) then
    game_state.target_face_confirmed = false
    if not game_state:ensure_target_face() then
      game_state:engage()
      return
    end
    self:analyze(game_state, fail_count + 1)
  elseif dr.match("(?i)^You must be closer", result) then
    game_state:engage()
  elseif dr.match("(?i)^Your analysis reveals a massive opening", result) then
    dr.wait_roundtime()
    return
  elseif dr.match("(?i)^You fail to find any holes", result) then
    self:analyze(game_state, fail_count + 1)
  elseif dr.match("You reveal an? .* (?:weakness|opening)", result)
      or dr.match("Your analysis reveals an? .* (?:weakness|opening)",
                  result) then
    self:analyze(game_state, fail_count)
  end
  dr.wait_roundtime()
end

function TrainerProcess:appraise(game_state, modifier)
  if game_state:is_retreating() then return end
  if #game_state:npcs() == 0 then return end

  -- "Can't appraise" is remembered per CREATURE (exist id), not per noun
  -- (user, 2026-09-08; upstream dr-scripts #7577): keyed by noun, one
  -- rat that answered "Perhaps that" blocked every later rat.
  local target, target_key = nil, nil
  for _, npc in ipairs(game_state:npcs()) do
    local creature = game_state:creature_for_name(npc)
    local key = (creature and creature.identity_known and creature.id)
      and tostring(creature.id) or npc
    if not array_includes(self.no_app, key) then
      target = npc
      target_key = key
      break
    end
  end
  if not target then return end
  if combat_state.skill_rank("Appraisal") < 76 then return end
  if exchange("app " .. game_state:reference_for_name(target)
      .. " " .. interp(modifier), {
    "(?i)Taking stock of", "(?i)It's dead",
    "(?i)You can't determine anything about this creature.",
    "(?i)I could not find", "(?i)You cannot appraise that",
    "(?i)roundtime", "(?i)^Perhaps that", "(?i)Appraise what",
  }) ~= "Perhaps that" then
    return
  end

  self.no_app[#self.no_app + 1] = target_key
end

function TrainerProcess:moon_mage_perc(game_state)
  if game_state:is_retreating() then return end

  if not (combat_state.skill_rank("Attunement") > 500
          or combat_state.trader()) then
    equipment.retreat()
  end
  exchange("perc mana", { "(?i)You reach out" })
end

function TrainerProcess:astrology(game_state)
  if game_state:is_retreating() then return end

  equipment.retreat()
  if combat_state.skill_rank("Astrology") <= 120 then
    moonmagic().predict("weather")
    dr.wait_roundtime()
    game_state:engage()
  else
    equipment.retreat()
    self:check_heavens(game_state)
    flags.reset("bad-search")
  end
end

function TrainerProcess:check_heavens(game_state)
  -- Summoned-aware store/restore frees a moon mage's hand for the
  -- telescope (.lic comment).
  game_state:stow_or_store_weapon()
  if self.have_telescope then
    if moonmagic().get_telescope(self.telescope_name,
                                 self.telescope_storage) then
      self:determine_time()
    end
  else
    self:determine_time()
  end
  game_state:restore_weapon()
end

function TrainerProcess:determine_time()
  debug("Determining time")
  local result = exchange("time", {
    "(?i)it is dawn", "(?i)morning", "(?i)midday", "(?i)noon",
    "(?i)afternoon", "(?i)dusk", "(?i)sunset", "(?i)evening",
    "(?i)midnight", "(?i)night", "(?i)almost dawn",
    "(?i)approaching sunrise",
  })
  if result == "it is dawn" or result == "morning" or result == "midday"
      or result == "noon" or result == "afternoon" or result == "dusk" then
    self:center("elanthian sun")
  elseif result == "sunset" or result == "evening" or result == "midnight"
      or result == "night" or result == "almost dawn"
      or result == "approaching sunrise" then
    self:center("heart")
  end
end

function TrainerProcess:center(target)
  if self.have_telescope then
    moonmagic().center_telescope(target)
    self:observe()
  else
    exchange("observe " .. interp(target))
    self:check_predict()
  end
end

-- LICH_VERSION <= 5.11.0 legacy string branch DROPPED (meaningless in
-- GrayDR); the modern constellations-data branch needs the data
-- conversion, which is deferred until an astrology consumer exists.
function TrainerProcess:observe()
  local result = moonmagic().peer_telescope()
  if not (dr_combat_data.observe_full_messages
          and dr_combat_data.observe_injured_messages) then
    error("combat-processes: constellations observe data is not converted"
          .. " (no astrology roster user; extend convert_combat_data.rb"
          .. " when one appears)", 0)
  end
  local full_pool = false
  local injured = false
  for _, line in ipairs(result or {}) do
    for _, pattern in ipairs(dr_combat_data.observe_full_messages) do
      if dr.match(pattern, line) then full_pool = true end
    end
    for _, pattern in ipairs(dr_combat_data.observe_injured_messages) do
      if dr.match(pattern, line) then injured = true end
    end
  end
  dr.wait_roundtime()
  moonmagic().store_telescope(self.telescope_name, self.telescope_storage)
  if full_pool then
    self:check_predict()
  elseif injured then
    self:delete_ability("Astro")
  end
end

function TrainerProcess:check_predict()
  dr.wait_roundtime()
  dr.wait_ms(1000)
  if combat_state.skill_xp("Astrology") > 25 then return end

  moonmagic().align(self.astrology_prediction_skills_survival)
  dr.wait_roundtime()
  dr.wait_ms(1000)
  self:execute_predict()
end

function TrainerProcess:execute_predict()
  equipment.retreat()
  local result = moonmagic().predict("future")
  if result == "You are far too occupied by present matters to immerse"
      .. " yourself in matters of the future" then
    equipment.retreat()
    dr.wait_roundtime()
    self:execute_predict()
  elseif result == "You look inside yourself" then
    -- DRCI.stow_hands: (!left || stow left) && (!right || stow right).
    if (equipment.left_hand() == nil or equipment.drci_stow_hand("left"))
        and equipment.right_hand() ~= nil then
      equipment.drci_stow_hand("right")
    end
    return
  end
end

function TrainerProcess:invest_in_tessera(game_state)
  if not combat_state.trader() then return end
  if game_state:is_retreating() then return end
  if game_state.loaded or game_state:offhand() then return end
  if combat_state.skill_xp("Trading")
      > (tonumber(self.tessera_mindstates) or 0) then
    return
  end

  equipment.retreat()
  local got = exchange("get my tessera", {
    "(?i)You get a .+ tessera from inside your (.*).", "(?i)What were you",
  })
  local capture = dr.captures("inside your (.*)\\.", got)
  if not capture then return end

  local container = equipment.get_noun(capture[2])
  if exchange("ask my tessera about invest", { "(?i)You send your" })
      == "You send your" then
    -- Ruby nil[]= nil-flows silently when starlight_values is unset.
    if game_state.starlight_values then
      game_state.starlight_values.level = 0
    end
  end
  exchange("put my tessera in my " .. interp(container),
       { "(?i)You put", "(?i)What were you" })
  if equipment.left_hand()
      and tostring(equipment.left_hand()):find("tessera", 1, true) then
    equipment.drci_stow_hand("left")
  end
  if equipment.right_hand()
      and tostring(equipment.right_hand()):find("tessera", 1, true) then
    equipment.drci_stow_hand("right")
  end
end

function TrainerProcess:reset_ability(game_state, ability_name, offset)
  offset = offset or 0
  local ability_info = self.training_abilities[ability_name]
  local cooldown
  if type(ability_info) == "table" then
    cooldown = ability_info.cooldown
  else
    cooldown = tonumber(ability_info) or 0
  end
  game_state.cooldown_timers[ability_name] =
    os.time() - math.max((cooldown or 0) - offset, 0)
end

function TrainerProcess:select_ability(game_state)
  local ability = nil
  for _, name in ipairs(self.ability_order) do
    if self:check_ability(name, self.training_abilities[name],
                          game_state) then
      ability = name
      break
    end
  end
  if ability then debug("Selected: " .. ability) end
  -- Ruby writes cooldown_timers[nil] when nothing selected (harmless
  -- hash write); Lua uses the B-3 "__none__" sentinel.
  game_state.cooldown_timers[ability or "__none__"] = os.time()
  return ability
end

-- "Commands" (Brachius 2026-10-07, Alaint healing his Guardian Spirit warrior):
-- the row's own commands, in order, every Cooldown seconds. Each goes
-- through the command door, so its answer must be in the command list.
function TrainerProcess:send_commands()
  local info = self.training_abilities["Commands"]
  local commands = type(info) == "table" and info.commands or nil
  if type(commands) ~= "table" or #commands == 0 then
    error("FATAL: the Commands training ability has no commands to send", 0)
  end
  for _, command in ipairs(commands) do
    exchange(tostring(command))
  end
end

function TrainerProcess:check_ability(name, ability_info, game_state)
  if (name == "PercMana" or name == "App Careful")
      and game_state.casting then
    return false
  end
  -- Commands only while its "Only when in the room" creature or pet is here:
  -- the full room list (Lich DRRoom.npcs), since a pet belongs on Ignored
  -- creatures so the hunt never targets or manipulates it.
  if name == "Commands" and type(ability_info) == "table"
      and type(ability_info.only_when) == "string" and ability_info.only_when ~= ""
      and not array_includes(combat_state.live_room_npcs(), ability_info.only_when) then
    return false
  end
  if dr.match("^Berserk ", name)
      and combat_state.mana() < self.barb_buffs_inner_fire_threshold then
    return false
  end

  local check
  if type(ability_info) == "table" then
    check = ability_info.check
    -- Studio rows are always tables; a blank "Training skill check" used
    -- to mean NO check, so PercMana fired with Attunement locked and Hunt
    -- with Perception locked (user 2026-09-12). Blank = the built-in
    -- mapping (PercMana -> Attunement, Hunt -> Perception, ...), exactly
    -- what the plain name/cooldown form gets.
    if check == nil or check == "" then check = self.skill_map[name] end
  else
    check = self.skill_map[name]
  end
  local cooldown
  if type(ability_info) == "table" then
    cooldown = ability_info.cooldown
  else
    cooldown = tonumber(ability_info) or 0
  end
  -- Ruby [check].flatten: a nil check becomes [nil] and getxp(nil) is 0.
  local check_list
  if check == nil then
    check_list = { "" }
  elseif type(check) == "table" then
    check_list = check
  else
    check_list = { check }
  end
  local expcheck = false
  for _, skill_to_check in ipairs(check_list) do
    local xp = skill_to_check == "" and 0
      or combat_state.skill_xp(skill_to_check)
    if xp < self.combat_training_abilities_target then
      expcheck = true
      break
    end
  end
  if name == "Charged Maneuver" and self.always_use_maneuvers then
    expcheck = true
  end
  if not game_state.cooldown_timers[name] then return expcheck end

  if os.time() - game_state.cooldown_timers[name] >= (cooldown or 0) then
    return expcheck
  end
  return false
end

return processes
