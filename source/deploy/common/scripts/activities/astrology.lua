-- astrology -- faithful port of astrology.lic (Moon Mage Astrology
-- trainer, 2026-09-12). Cycles the configured training tasks (observe,
-- rtr, weather, events, attunement, ways) until Astrology reaches mind
-- state 32, predicting from every pool that meets the target after each
-- pass. `rtr` argument: cast Read the Ripples and observe its visions.
--
-- Settings reused from the Combat page: have_telescope, telescope_name,
-- telescope_storage, astrology_prediction_skills. Buff set: the Buff sets
-- page set named "astrology" (its Read the Ripples entry is the rtr
-- spell). New (Magic page, activities.* ids): astrology_training,
-- astral_plane_training, divination_tool, divination_bones_storage,
-- astrology_force_visions, astrology_use_full_pools, astrology_pool_target.

local context = ... or {}
local support = dr.activity_support
local moonmagic = dr.moonmagic
local equipment = dr.equipment

local function message(text) dr.log("astrology: " .. text) end

local MAX_HEAVENS_RETRIES = 3
local MAX_OBSERVE_RETRIES = 5
local MAX_OBSERVE_ITERATIONS = 20

-- POOL_PATTERNS in Lich hash order; first match wins.
local POOL_PATTERNS = {
  { "You have no understanding of the celestial influences over", 0 },
  { "You have a feeble understanding of the celestial influences over", 1 },
  { "You have a weak understanding of the celestial influences over", 2 },
  { "You have a fledgling understanding of the celestial influences over", 3 },
  { "You have a modest understanding of the celestial influences over", 4 },
  { "You have a decent understanding of the celestial influences over", 5 },
  { "You have a significant understanding of the celestial influences over", 6 },
  { "You have a potent understanding of the celestial influences over", 7 },
  { "You have an insightful understanding of the celestial influences over", 8 },
  { "You have a powerful understanding of the celestial influences over", 9 },
  { "You have a complete understanding of the celestial influences over", 10 },
}

-- Lich `pools` hash insertion order (predict_all iterates it).
local POOL_NAMES = { "lore", "magic", "survival", "offensive combat",
                     "defensive combat", "future events" }

local OBSERVE_SUCCESS_PATTERNS = {
  "While the sighting", "You learned something useful", "Clouds obscure",
  "You learn nothing", "too close to the sun", "too faint for you",
  "below the horizon", "You have not pondered", "You are unable to make use",
  "you still learned more",
}

local PERCEIVE_TARGETS = { "", "mana", "moons", "planets", "psychic",
                           "transduction", "perception", "moonlight" }

---------------------------------------------------------------------------
-- Setup (Astrology#initialize).
---------------------------------------------------------------------------

local char_info = dr.char_info and dr.char_info() or {}
if tostring(char_info.guild or "") ~= "Moon Mage" then
  error("astrology: This script is only for Moon Mages. Exiting.", 0)
end

local rtr_arg = support.has_arg(context, "rtr")

-- Make sure that our Circle is up-to-date (new guild members).
if (tonumber(char_info.circle) or 0) == 0 then
  support.command("info", { "Circle:" })
  char_info = dr.char_info and dr.char_info() or char_info
end
local function circle() return tonumber(char_info.circle) or 0 end

local ready, skill_error = dr.skills.ensure()
if not ready then error(tostring(skill_error), 0) end

local data = moonmagic.data()
local constellations = data.constellations
local finished_messages = data.observe_finished_messages
local success_messages = data.observe_success_messages
local injured_messages = data.observe_injured_messages

local function blank(value)
  return value == nil or value == "" or value == false
end

-- Ruby Hash#empty? on a settings object: no key with a non-blank value.
local function empty_config(value)
  if type(value) ~= "table" then return true end
  for _, each in pairs(value) do
    if not blank(each) then return false end
  end
  return true
end

local force_visions = support.setting("activities.astrology_force_visions", nil)
local divination_tool = support.setting("activities.divination_tool", nil)
local divination_bones_storage = support.setting("activities.divination_bones_storage", nil)
local have_telescope = support.setting("have_telescope", false) == true
local telescope_storage = support.setting("telescope_storage", nil)
local telescope_name = support.setting("telescope_name", "telescope")
if blank(telescope_name) then telescope_name = "telescope" end
local astral = support.setting("activities.astral_plane_training", nil)
local astral_place_source = type(astral) == "table" and not blank(astral.train_source)
  and astral.train_source or nil
local astral_plane_destination = type(astral) == "table" and not blank(astral.train_destination)
  and astral.train_destination or nil
local prediction_pool_target
if support.setting("activities.astrology_use_full_pools", false) == true then
  prediction_pool_target = 10
else
  prediction_pool_target = tonumber(support.setting("activities.astrology_pool_target", 1)) or 1
end
local rtr_data = nil
local prediction_skills = support.setting("astrology_prediction_skills", nil)
if type(prediction_skills) ~= "table" then prediction_skills = {} end
local astrology_training = support.setting("activities.astrology_training", nil)

-- Flags['rtr-expire']: nil until added, false (pending) after Flags.add,
-- truthy once the expire line arrives.
local rtr_expire_added = false
local RTR_EXPIRE_WATCH = "astrology-rtr-expire"
local RTR_VISION_WATCH = "astrology-rtr-vision"
local BAD_SEARCH_WATCH = "bad-search"
local watches_added = {}

local function watch_add(name, patterns)
  local specs = {}
  for _, pattern in ipairs(patterns) do specs[#specs + 1] = { pattern = pattern } end
  dr.watch.add(name, specs)
  watches_added[name] = true
end

local function watch_matched(name)
  local result = dr.watch.get(name)
  if result == true then return true end
  if type(result) ~= "table" then return false end
  return result.reason == "match" or result.reason == "set"
end

local function remove_watches()
  for name in pairs(watches_added) do pcall(dr.watch.remove, name) end
  watches_added = {}
end

local function mindstate(skill) return support.mindstate(skill) end

local function stunned() return dr.status("IconSTUNNED") == "y" end

local function includes_any(text, needles)
  if text == nil then return false end
  for _, needle in ipairs(needles) do
    if string.find(tostring(text), needle, 1, true) then return true end
  end
  return false
end

local function lines_include_any(result, needles)
  if result == nil then return false end
  if type(result) == "table" then
    for _, line in ipairs(result) do
      if includes_any(line, needles) then return true end
    end
    return false
  end
  return includes_any(result, needles)
end

local function active_spells() return (dr.spells.active()) end

---------------------------------------------------------------------------
-- Telescope helpers (private get_telescope / store_telescope / empty_hands).
---------------------------------------------------------------------------

local function get_telescope()
  if have_telescope then
    return moonmagic.get_telescope(telescope_name, telescope_storage)
  end
end

local function store_telescope()
  if have_telescope then
    return moonmagic.store_telescope(telescope_name, telescope_storage)
  end
end

local function empty_hands()
  if equipment.in_hands(telescope_name) then
    moonmagic.store_telescope(telescope_name, telescope_storage)
  end
  equipment.empty_hands()
end

---------------------------------------------------------------------------
-- Buffs (do_buffs): waggle_sets['astrology'] minus Read the Ripples.
---------------------------------------------------------------------------

-- Lich SettingsTransformer: the waggle entry is merged OVER its
-- base-spells spell_data row, name injected from the map key.
local function spell_def(name, entry)
  local def = {}
  local row = dr.spells.lich_row(name)
  if type(row) == "table" then
    for key, value in pairs(row) do def[key] = value end
  end
  if type(entry) == "table" then
    for key, value in pairs(entry) do def[key] = value end
  end
  if def.name == nil then def.name = name end
  return def
end

-- The set comes from the Studio's Buff sets page (magic.buff_configuration
-- .sets), the same place buffs.lua and master-train read from; Lich's
-- waggle_sets key is hidden by the Studio, so a set made there never
-- reached the script (user 2026-09-12). The set name match ignores case
-- ("Astrology" as typed in the Studio). Entries are the Studio's list
-- shape ({ name, mana, recast, cambrinth, ... }); returned keyed by name.
local function astrology_buff_set()
  if dr.configuration == nil or dr.configuration.buff_configuration == nil then
    return nil
  end
  -- The Buff users table (Brachius 2026-09-30): off = no buffs; the row names
  -- the set (default "astrology"; the name is matched without case).
  local wanted = dr.buffs and dr.buffs.set_for("astrology") or "astrology"
  if not wanted then return nil end
  wanted = string.lower(wanted)
  local config = select(1, dr.configuration.buff_configuration())
  local sets = type(config) == "table" and config.sets or nil
  if type(sets) ~= "table" then return nil end
  for set_name, set in pairs(sets) do
    if type(set_name) == "string" and string.lower(set_name) == wanted
        and type(set) == "table" then
      local by_name = {}
      for _, entry in ipairs(set) do
        if type(entry) == "table" and type(entry.name) == "string" then
          by_name[entry.name] = entry
        elseif type(entry) == "string" then
          by_name[entry] = {}
        end
      end
      return by_name
    end
  end
  return nil
end

local function astrology_buffs()
  local set = astrology_buff_set()
  if type(set) ~= "table" then return nil end
  local buffs = {}
  local names = {}
  for name, entry in pairs(set) do
    if name == "Read the Ripples" then
      rtr_data = spell_def(name, entry)
    else
      names[#names + 1] = name
    end
  end
  table.sort(names)
  for _, name in ipairs(names) do buffs[#buffs + 1] = spell_def(name, set[name]) end
  return buffs
end

-- Which buffs need casting NOW: the combat rule (dr.spells.needs) - gone,
-- or remaining minutes at/under the set's recast, Fading counting as 0.
-- Lich's astrology (and this port until 2026-09-16) skipped anything still
-- listed, so a Fading Piercing Gaze was left to die and every later
-- observation of the run was blind (Draegoth: 17 "No observable celestial
-- bodies" passes).
local function buffs_to_cast(buffs)
  local active = active_spells()
  local to_cast = {}
  for _, def in ipairs(buffs) do
    if dr.spells.needs(def.name, def, active) then to_cast[#to_cast + 1] = def end
  end
  return to_cast
end

-- The game's spell list reaches scripts at the prompt AFTER a cast's
-- success line, and the cast returns on that line. Draegoth 2026-09-26:
-- the mid-run check 13 ms after Piercing Gaze landed read the old list
-- (no Piercing Gaze) and cast it again. After a cast, wait for the list to
-- show the buff outside its recast window before anything judges it
-- (Lich's rtr poll below: up to 100 x 10 ms).
local function await_listed(def)
  for _ = 1, 100 do
    if not dr.spells.needs(def.name, def, active_spells()) then return true end
    dr.wait_ms(10)
  end
  return false
end

local function do_buffs()
  local buffs = astrology_buffs()
  if buffs == nil then return end

  local to_cast = buffs_to_cast(buffs)
  if #to_cast == 0 then return end

  empty_hands()
  for _, def in ipairs(buffs) do
    if def.use_auto_mana then dr.combat_arcana.check_discern(def) end
  end

  -- DRCA.cast_spells: infuse OM first, then cast each spell that is not
  -- active or is inside its recast window, waiting for mana/concentration.
  local osrel_amount = support.setting("osrel_amount", nil)
  if osrel_amount then
    dr.spells.infuse_om(not support.setting("osrel_no_harness", false), osrel_amount)
  end
  local mana_floor = tonumber(support.setting("waggle_spells_mana_threshold", 40)) or 40
  local concentration_floor = tonumber(support.setting("waggle_spells_concentration_threshold", 80)) or 80
  for _, def in ipairs(to_cast) do
    if dr.spells.needs(def.name, def, active_spells()) then
      dr.spells.wait_for_resources(mana_floor, concentration_floor)
      -- The mana wait can run for minutes: judge again from the list as it
      -- is now (Draegoth 2026-09-26 waited 15 s, then cast Piercing Gaze
      -- while the list showed it at 16 roisaen).
      if dr.spells.needs(def.name, def, active_spells()) then
        if dr.combat_arcana.cast_spell(def) then await_listed(def) end
      end
    end
  end
end

---------------------------------------------------------------------------
-- Heavens.
---------------------------------------------------------------------------

local function pool_count(body)
  local count = 0
  for _ in pairs(body.pools or {}) do count = count + 1 end
  return count
end

-- Returns visible body records within circle range, or nil when indoors.
local function visible_bodies()
  local inside, lines = moonmagic.observe_heavens_listing()
  if inside then
    message("Must be outdoors to observe sky. Exiting.")
    return nil
  end

  local result = {}
  for _, line in ipairs(lines) do
    for _, body in ipairs(constellations) do
      local words = support.split(body.name)
      local last = words[#words] or body.name
      if dr.match("(?i)\\b" .. moonmagic.escape(last) .. "\\b", line)
          and not dr.match("below the horizon", line) then
        result[#result + 1] = body
        break
      end
    end
  end
  local in_range = {}
  for _, body in ipairs(result) do
    if body.circle <= circle() then in_range[#in_range + 1] = body end
  end
  return in_range
end

local function check_attunement()
  if mindstate("Attunement") > 30 then return end
  for _, target in ipairs(PERCEIVE_TARGETS) do
    support.command("perceive " .. target, { "(?i)roundtime" })
    dr.wait_roundtime()
  end
end

local function check_pools()
  local pools = {}
  for _, name in ipairs(POOL_NAMES) do pools[name] = 0 end

  local result = dr.command("predict state all", { "(?i)Roundtime" }, {
    scope = "line", complete_on_prompt = false, timeout_ms = 10000,
    maximum_buffer_characters = 16384,
  })
  local lines = {}
  for _, line in ipairs(result.lines or {}) do
    if string.find(tostring(line), "celestial influences", 1, true) then
      lines[#lines + 1] = tostring(line)
    end
  end
  if result.reason ~= "match" and #lines == 0 then
    message("Failed to capture predict state output. Using default pool values.")
    dr.wait_roundtime()
    return pools
  end

  for _, name in ipairs(POOL_NAMES) do
    local matching_line = nil
    for _, line in ipairs(lines) do
      if string.find(line, name, 1, true) then matching_line = line; break end
    end
    if matching_line then
      for _, entry in ipairs(POOL_PATTERNS) do
        if string.find(matching_line, entry[1], 1, true) then
          pools[name] = entry[2]
          break
        end
      end
    end
  end
  dr.wait_roundtime()
  return pools
end

local function check_events(pools)
  dr.wait_roundtime()
  local prev_size = pools["future events"]
  local start_time = os.time()
  local timeout = 10

  while not (os.time() - start_time > timeout) do
    local result = moonmagic.study_sky()
    dr.wait_roundtime()
    if result and dr.match("You are unable to sense additional information|detect any portents", result) then
      return
    end
    local new_pools = check_pools()
    if new_pools["future events"] == prev_size then break end
    if new_pools["future events"] == 10 then break end
    prev_size = new_pools["future events"]
  end
  moonmagic.predict("event")
end

local function check_weather()
  moonmagic.predict("weather")
  dr.wait_roundtime()
end

-- DRSpells.active_spells sometimes lags: poll up to 100 x 10 ms.
local function rtr_active()
  for _ = 1, 100 do
    dr.wait_ms(10)
    if active_spells()["Read the Ripples"] then return true end
  end
  return false
end

local observe_routine, align_routine -- forward declarations

local function perc_mana()
  -- DRCA.perc_mana (Moon Mage branch): `perc mana` captured to Roundtime.
  dr.command("perc mana", { "(?i)Roundtime" }, {
    scope = "line", complete_on_prompt = false, timeout_ms = 5000,
  })
end

local function check_ripples()
  if not rtr_data then
    message("No Read the Ripples spell data configured. Skipping ripples check.")
    return
  end
  if rtr_expire_added and not watch_matched(RTR_EXPIRE_WATCH) then
    return
  end

  empty_hands()
  dr.combat_arcana.cast_spell(rtr_data)
  local perc_time = os.time() - 61
  if rtr_active() then
    local expire = dr.spells.info("Read the Ripples").expire
    if not expire then error("astrology: Read the Ripples has no expire message in the spell data", 0) end
    pcall(dr.watch.remove, RTR_EXPIRE_WATCH)
    watch_add(RTR_EXPIRE_WATCH, { expire })
    rtr_expire_added = true
  end
  pcall(dr.watch.remove, RTR_VISION_WATCH)
  watch_add(RTR_VISION_WATCH,
            { "(?i)As your consciousness drifts amongst the currents of Fate, (.*)$" })
  get_telescope()
  while rtr_active() do
    if perc_time + 60 < os.time() then
      perc_mana()
      perc_time = os.time()
    end
    local vision = dr.watch.get(RTR_VISION_WATCH)
    if type(vision) == "table" and vision.reason == "match" then
      dr.watch.reset(RTR_VISION_WATCH)
      local rest = tostring(vision.captures and vision.captures[2] or "")
      for _, body in ipairs(constellations) do
        if dr.match("(?i) " .. moonmagic.escape(body.name), rest) then
          observe_routine(body.name, 0)
          break
        end
      end
    else
      -- Lich spins on get?; a yielding tick is the nearest equivalent.
      dr.wait_ms(250)
    end
  end
  pcall(dr.watch.remove, RTR_VISION_WATCH)
  watches_added[RTR_VISION_WATCH] = nil
  store_telescope()
end

local function check_astral()
  if not (circle() > 99) then return end
  if not astral_place_source then return end
  if not astral_plane_destination then return end
  local timer = tonumber((dr.vars.get("astral_plane_exp_timer")))
  if timer and os.time() - timer < 3600 then return end

  -- DRC.wait_for_script_to_complete('bescort', ['ways', destination])
  error("astrology: the 'ways' task needs the bescort companion script, which is"
        .. " not ported (astral plane travel to " .. tostring(astral_plane_destination)
        .. ")", 0)
end

local function predict_all(pools)
  local skillset_to_pool = {
    ["offensive combat"] = prediction_skills["offense"],
    ["defensive combat"] = prediction_skills["defense"],
    ["magic"] = prediction_skills["magic"],
    ["survival"] = prediction_skills["survival"],
    ["lore"] = prediction_skills["lore"],
    ["future events"] = "future events",
  }
  for _, skill in ipairs(POOL_NAMES) do
    if pools[skill] >= prediction_pool_target then
      if mindstate("Astrology") > 30 then break end
      align_routine(skillset_to_pool[skill])
    end
  end
end

local function check_observation_finished(result)
  return lines_include_any(result, finished_messages)
end

local function check_observation_success(result)
  return lines_include_any(result, success_messages)
end

local function observe_success(result)
  return includes_any(result, OBSERVE_SUCCESS_PATTERNS)
end

local function get_healed()
  store_telescope()
  local snapshot = tonumber((dr.field("room") or {}).number)
  local outcome = dr.activities.run("safe-room", { argv = { "force" } })
  if type(outcome) ~= "table" or outcome.ok ~= true then
    error("astrology: safe-room did not complete", 0)
  end
  if snapshot then support.walk(snapshot, "astrology observation room") end
  do_buffs()
  get_telescope()
end

local function check_telescope_result(result)
  local injuries, closed = false, false
  if type(result) == "table" then
    injuries = lines_include_any(result, injured_messages)
    for _, line in ipairs(result) do
      if string.sub(tostring(line), 1, #"You'll need to open it") == "You'll need to open it" then
        closed = true
      end
    end
  elseif result then
    if dr.match("The pain is too much|Your vision is too fuzzy", result) then
      injuries = true
    elseif dr.match("open it", result) then
      closed = true
    end
  end
  return injuries, closed
end

-- Returns the observation output: the peer line array (telescope) or the
-- observe arm (naked eye); nil past the retry limit.
observe_routine = function(body, depth)
  depth = depth or 0
  if depth > MAX_OBSERVE_RETRIES then
    message("Max observe retries reached. Aborting observation.")
    return nil
  end

  -- Flags.add re-registers (and so resets) the flag on every call.
  pcall(dr.watch.remove, BAD_SEARCH_WATCH)
  watch_add(BAD_SEARCH_WATCH, { "is foiled by the (daylight|darkness)", "turns up fruitless" })

  if have_telescope then
    local centered = moonmagic.center_telescope(body)
    if centered and dr.match("Center what", centered) then
      get_telescope()
      return observe_routine(body, depth + 1)
    elseif centered and dr.match("open it", centered) then
      support.command("open my telescope", { "extend your telescope" })
      return observe_routine(body, depth + 1)
    elseif centered and dr.match("The pain is too much|Your vision is too fuzzy", centered) then
      get_healed()
      return observe_routine(body, depth + 1)
    end
    local result = moonmagic.peer_telescope()
    local injuries, closed = check_telescope_result(result)
    if injuries then
      get_healed()
      return observe_routine(body, depth + 1)
    elseif closed then
      support.command("open my telescope", { "extend your telescope" })
      return observe_routine(body, depth + 1)
    end
    return result
  else
    return moonmagic.observe(body)
  end
end

align_routine = function(skill)
  if skill == "future events" then
    moonmagic.predict("event")
    return
  end
  moonmagic.align(skill)
  dr.wait_roundtime()
  if not empty_config(divination_bones_storage) and force_visions ~= true then
    moonmagic.roll_bones(divination_bones_storage)
  elseif not empty_config(divination_tool) and force_visions ~= true then
    moonmagic.use_div_tool(divination_tool)
  else
    moonmagic.predict("future")
  end
  dr.wait_roundtime()
  dr.wait_ms(1000)
  while stunned() do dr.wait_ms(500) end
  support.fix_standing()
end

local check_heavens -- forward declaration

local function observe_with_telescope(best_eye_data, night, depth)
  local things_to_try = {}
  for _, body in ipairs(constellations) do
    if body.telescope and body.circle <= circle() and body.circle > best_eye_data.circle
        and (night or not body.constellation)
        and pool_count(body) > pool_count(best_eye_data) then
      things_to_try[#things_to_try + 1] = body
    end
  end
  things_to_try[#things_to_try + 1] = best_eye_data
  -- sort_by { -circle }; ties keep source order (Ruby's order is unspecified).
  local order = {}
  for index, body in ipairs(things_to_try) do order[body] = index end
  table.sort(things_to_try, function(a, b)
    if a.circle ~= b.circle then return a.circle > b.circle end
    return order[a] < order[b]
  end)

  local ok, err = pcall(function()
    for _, body in ipairs(things_to_try) do
      local result = nil
      local finished = nil
      get_telescope()
      for _ = 1, MAX_OBSERVE_ITERATIONS do
        -- Lich compares Flags['bad-search'] (a MatchData) with a String
        -- here: never equal, so both daylight/fruitless checks are dead.
        result = observe_routine(body.name, 0)
        if result == nil then break end
        finished = check_observation_finished(result)
        if finished then break end
      end
      if check_observation_success(result) then return end
    end
  end)
  store_telescope()
  if not ok then error(err, 0) end
end

local function observe_without_telescope(best_eye_data, depth)
  for _ = 1, MAX_OBSERVE_ITERATIONS do
    local result = observe_routine(best_eye_data.name, 0)
    if observe_success(result) then break end
    if watch_matched(BAD_SEARCH_WATCH) then
      return check_heavens(depth + 1)
    end
  end
end

check_heavens = function(depth)
  depth = depth or 0
  if depth > MAX_HEAVENS_RETRIES then
    message("Max observation retries reached. Aborting check_heavens.")
    return
  end

  empty_hands()
  local vis_bodies = visible_bodies()
  if not vis_bodies then
    message("Could not observe visible bodies. Aborting check_heavens.")
    return
  end

  local night = nil
  for _, body in ipairs(vis_bodies) do
    if body.constellation then night = body; break end
  end

  -- max_by [pool count, circle]; the first maximum wins.
  local best_eye_data = nil
  for _, body in ipairs(vis_bodies) do
    if have_telescope or not body.telescope then
      if best_eye_data == nil
          or pool_count(body) > pool_count(best_eye_data)
          or (pool_count(body) == pool_count(best_eye_data)
              and body.circle > best_eye_data.circle) then
        best_eye_data = body
      end
    end
  end
  if not best_eye_data then
    message("No observable celestial bodies found. Aborting check_heavens.")
    return
  end

  dr.wait_roundtime()
  if have_telescope then
    observe_with_telescope(best_eye_data, night, depth)
  else
    observe_without_telescope(best_eye_data, depth)
  end
  dr.wait_ms(2000)
  dr.wait_roundtime()
end

---------------------------------------------------------------------------
-- Training loop.
---------------------------------------------------------------------------

local function train_astrology()
  while true do
    if type(astrology_training) ~= "table" then
      error("astrology: activities.astrology_training is not a list. Exiting training loop.", 0)
    end
    if #astrology_training == 0 then
      error("astrology: activities.astrology_training is empty. Exiting training loop.", 0)
    end

    for _, task in ipairs(astrology_training) do
      if mindstate("Astrology") >= 32 then break end
      -- Mid-run recast (2026-09-16): the loop never re-ran the buff pass,
      -- so a buff that ran out blinded the rest of the run. One check per
      -- task from the perc window (no command); a cast stores the
      -- telescope through empty_hands and takes it back after.
      local buffs = astrology_buffs()
      if buffs ~= nil and #buffs_to_cast(buffs) > 0 then
        do_buffs()
        get_telescope()
      end
      task = tostring(task)
      if task == "ways" then check_astral()
      elseif task == "observe" then check_heavens(0)
      elseif task == "rtr" then check_ripples()
      elseif task == "weather" then check_weather()
      elseif task == "events" then check_events(check_pools())
      elseif task == "attunement" then check_attunement()
      else message("Unknown training task '" .. task .. "'. Skipping.") end
    end

    if mindstate("Astrology") >= 32 then
      message("Reached target Astrology XP. Training complete.")
      return "complete"
    end
    predict_all(check_pools())
    moonmagic.predict("analyze")
    dr.wait_roundtime()
  end
end

---------------------------------------------------------------------------
-- before_dying: store the telescope and divination tool if still held.
---------------------------------------------------------------------------

local cleaned = false

local function blind_store(name, tied, container)
  if tied then dr.activity_support.command("tie my " .. name .. " to my " .. tostring(tied))
  elseif container then dr.activity_support.command("put my " .. name .. " in my " .. tostring(container))
  else dr.activity_support.command("stow my " .. name) end
end

dr.activities.set_stop_handler(function()
  if cleaned then return end
  if equipment.in_hands(telescope_name) then
    blind_store(telescope_name, type(telescope_storage) == "table" and not blank(telescope_storage.tied)
      and telescope_storage.tied or nil,
      type(telescope_storage) == "table" and not blank(telescope_storage.container)
      and telescope_storage.container or nil)
  end
  local tool_name = type(divination_tool) == "table" and divination_tool.name or nil
  if not blank(tool_name) and equipment.in_hands(tool_name) then
    if not blank(divination_tool.worn) then dr.send("wear my " .. tool_name)
    else blind_store(tool_name, not blank(divination_tool.tied) and divination_tool.container or nil,
                     not blank(divination_tool.container) and divination_tool.container or nil) end
  end
end)

local function cleanup()
  remove_watches()
  if equipment.in_hands(telescope_name) then
    moonmagic.store_telescope(telescope_name, telescope_storage)
  end
  local tool_name = type(divination_tool) == "table" and divination_tool.name or nil
  if not blank(tool_name) and equipment.in_hands(tool_name) then
    moonmagic.store_div_tool(divination_tool)
  end
  cleaned = true
end

local ok, outcome = pcall(function()
  do_buffs()
  if rtr_arg then
    check_ripples()
    return "complete"
  end
  return train_astrology()
end)

local cleanup_ok, cleanup_err = pcall(cleanup)
if not ok then error(outcome, 0) end
if not cleanup_ok then error(cleanup_err, 0) end
return { ok = true, status = outcome, mindstate = mindstate("Astrology"),
         rtr = rtr_arg }
