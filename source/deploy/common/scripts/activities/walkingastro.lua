-- walkingastro -- faithful port of walkingastro.lic (2026-09-12): trains
-- Moon Mage Astrology alongside other work. Every ~205 s (or when the
-- game says the last observation is pondered) it buffs, takes the
-- telescope, centers it on a constellation for the time of day, peers,
-- and predicts when a pool is full. Loops until stopped (.k walkingastro).
--
-- Settings: telescope_storage (Combat page), activities.divination_tool
-- and activities.divination_bones_storage (Astrology page), and the
-- activities.walkingastro_* fields in this activity's manifest.

local context = ... or {}
local support = dr.activity_support
local moonmagic = dr.moonmagic
local equipment = dr.equipment

local function message(text) dr.log("walkingastro: " .. text) end

local char_info = dr.char_info and dr.char_info() or {}
if tostring(char_info.guild or "") ~= "Moon Mage" then
  error("walkingastro: This script is only for Moon Mages.", 0)
end
local function circle() return tonumber(char_info.circle) or 0 end

local debug_mode = support.has_arg(context, "debug")
  or (dr.vars.get("walkingastro_debug")) == true
local function debug(text) if debug_mode then message(text) end end

local ready, skill_error = dr.skills.ensure()
if not ready then error(tostring(skill_error), 0) end

---------------------------------------------------------------------------
-- Flags.
---------------------------------------------------------------------------

local WATCHES = {}
local function flag_add(name, ...)
  local specs = {}
  for _, pattern in ipairs({ ... }) do specs[#specs + 1] = { pattern = pattern } end
  dr.watch.add(name, specs)
  WATCHES[#WATCHES + 1] = name
end

local function flag(name)
  local ok, result = pcall(dr.watch.get, name)
  if not ok or result == nil then return false end
  if result == true then return true end
  if type(result) ~= "table" then return false end
  return result.reason == "match" or result.reason == "set"
end

local function flag_reset(name) pcall(dr.watch.reset, name) end

flag_add("ct-engaged", "closes to pole weapon range on you", "closes to melee range on you")
flag_add("observation-ready", "You feel you have sufficiently pondered your latest observation")
flag_add("offense-full", "You believe you've learned all that you can about offense",
         "Too many futures cloud your mind",
         "You have a complete understanding of the celestial influences over offensive combat")
flag_add("defense-full", "You believe you've learned all that you can about defense",
         "Too many futures cloud your mind",
         "You have a complete understanding of the celestial influences over defensive combat")
flag_add("magic-full", "You believe you've learned all that you can about magic",
         "Too many futures cloud your mind",
         "You have a complete understanding of the celestial influences over magic")
flag_add("survival-full", "You believe you've learned all that you can about survival",
         "Too many futures cloud your mind",
         "You have a complete understanding of the celestial influences over survival")
flag_add("lore-full", "You believe you've learned all that you can about lore",
         "Too many futures cloud your mind",
         "You have a complete understanding of the celestial influences over lore")

---------------------------------------------------------------------------
-- Settings.
---------------------------------------------------------------------------

local data = moonmagic.data()
local constellations = data.constellations
local full_messages = data.observe_full_messages
local partial_messages = data.observe_partial_messages
local failed_messages = data.observe_failed_messages
local divination_tool = support.setting("activities.divination_tool", nil)
local divination_bones_storage = support.setting("activities.divination_bones_storage", nil)
local telescope_storage = support.setting("telescope_storage", nil)
local no_use_scripts = support.setting("activities.walkingastro_no_use_scripts", nil)
if type(no_use_scripts) ~= "table" then no_use_scripts = {} end
local use_tools = support.setting("activities.walkingastro_use_tools", false) == true
local use_partial_pools = support.setting("activities.walkingastro_use_partial_pools", false) == true
local predict_regardless_of_mindstate =
  support.setting("activities.walkingastro_predict_regardless_of_mindstate", false) == true
local analyze_divination_tool =
  support.setting("activities.walkingastro_analyze_divination_tool", false) == true
local startup_delay = tonumber(support.setting("activities.walkingastro_startup_delay", 0)) or 0

debug("Confirming toggle states...")
debug("use_tools - " .. tostring(use_tools))
debug("use_partial_pools - " .. tostring(use_partial_pools))
debug("predict_regardless_of_mindstate - " .. tostring(predict_regardless_of_mindstate))

local function blank(value) return value == nil or value == "" or value == false end

-- Ruby `!config.empty?` under the NilClass patch: a NIL config is
-- "not empty" (nil.empty? -> nil), an empty hash is empty. Mirrored.
local function not_empty(value)
  if value == nil then return true end
  if type(value) ~= "table" then return true end
  for _, each in pairs(value) do
    if not blank(each) then return true end
  end
  return false
end

local pool = nil
local last_room_id, last_room_title, can_see_sky_cached = nil, nil, nil

local function lines_match_any(lines, needles)
  for _, line in ipairs(lines or {}) do
    for _, needle in ipairs(needles) do
      if string.find(tostring(line), needle, 1, true) then return true end
    end
  end
  return false
end

local function sample(list)
  return list[math.random(#list)]
end

local function hand_includes(which, needle)
  local hand = dr.hands()[which]
  if hand.empty then return false end
  return string.find(tostring(hand.text or ""), needle, 1, true) ~= nil
end

---------------------------------------------------------------------------
-- Prediction cycle.
---------------------------------------------------------------------------

local determine_time, check_predict, get_telescope, observe -- forward declarations

local function do_prediction()
  -- DRC.safe_pause_list / safe_unpause_list (pausing sibling scripts) has
  -- no GrayDR counterpart: scripts are not pausable. Skipped.
  local outcome = dr.buffs.run_for("walkingastro")
  if type(outcome) ~= "table" or outcome.ok ~= true then
    error("walkingastro: buffs walkingastro did not complete", 0)
  end
  get_telescope()
end

local function quick_retry()
  dr.wait_ms(20000)
  get_telescope()
end

get_telescope = function()
  if flag("offense-full") and flag("defense-full") and flag("magic-full")
      and flag("survival-full") and flag("lore-full") then
    debug("all pools full, skipping directly to prediction checks")
    check_predict()
    return
  end
  -- Lich's deprecated DRCMM.get_telescope(storage) returns nil on every
  -- path today (its `case` was written against the older bput string).
  -- The intended branches are reproduced from the boolean plus hand state.
  if moonmagic.get_telescope("telescope", telescope_storage) then
    determine_time()
    return
  end
  local hands = dr.hands()
  if not hands.left.empty and not hands.right.empty then
    -- 'You need a free hand to pick that up.'
    quick_retry()
    return
  end
  -- 'What were you referring to'
  if hand_includes("right", "telescope") then determine_time() end
  if hand_includes("left", "telescope") then
    if not moonmagic.store_telescope("telescope", telescope_storage) then
      message("DRCMM: Failed to store telescope.")
    end
    quick_retry()
  end
end

local function center(target)
  local result = moonmagic.center_telescope(target)
  if result == "That's a bit tough to do when you can't see the sky"
      or result == "Your search for" or result == "The pain is too much"
      or result == "Your vision is too fuzzy" then
    if not moonmagic.store_telescope("telescope", telescope_storage) then
      message("DRCMM: Failed to store telescope.")
    end
  else
    observe()
  end
end

determine_time = function()
  pool = nil
  local result = support.command("time", {
    "it is dawn", "morning", "midday", "noon", "afternoon", "dusk", "sunset",
    "evening", "midnight", "night", "almost dawn", "approaching sunrise",
  })
  if result.reason ~= "match" then return end
  local index = result.pattern_index
  if index >= 1 and index <= 6 then
    local constellation = sample({ "champions", "elide", "issendar", "kirmhara" })
    if use_partial_pools then pool = "survival" end
    center(constellation)
    -- center('elanthian sun') once the wild magic event is over (.lic comment)
  else
    local constellation = "heart"
    if circle() >= 2 then constellation = sample({ "heart", "wolf" }) end
    if circle() >= 4 then constellation = sample({ "heart", "wolf", "raven" }) end
    if circle() >= 12 then constellation = sample({ "heart", "wolf", "raven", "cat" }) end
    if circle() >= 13 then constellation = sample({ "wolf", "raven", "cat", "ram" }) end
    if circle() >= 18 then constellation = sample({ "wolf", "raven", "cat", "ram", "magpie" }) end
    if circle() >= 40 then constellation = sample({ "wolf", "raven", "spider", "ram", "magpie" }) end
    if circle() >= 41 then constellation = sample({ "wolf", "raven", "spider", "ram", "giant" }) end
    if circle() >= 44 then constellation = sample({ "toad", "raven", "spider", "ram", "magpie" }) end
    -- line to be deleted when wild magic event ends (.lic)
    constellation = sample({ "champions", "elide", "issendar", "kirmhara" })
    if use_partial_pools then
      if constellation == "cat" or constellation == "spider" then pool = "offense"
      elseif constellation == "magpie" or constellation == "giant" then pool = "defense"
      elseif constellation == "wolf" or constellation == "toad" then pool = "magic"
      elseif constellation == "heart" or constellation == "ram" or constellation == "champions"
          or constellation == "elide" or constellation == "issendar"
          or constellation == "kirmhara" then pool = "survival"
      elseif constellation == "raven" then pool = "lore" end
    end
    center(constellation)
  end
end

observe = function()
  local result = moonmagic.peer_telescope()
  local full_pool = lines_match_any(result, full_messages)
  local partial_pool = lines_match_any(result, partial_messages)
  local failed = lines_match_any(result, failed_messages)
  debug("result: " .. table.concat(result, " | "))
  debug("full_pool: " .. tostring(full_pool))
  debug("partial_pool: " .. tostring(partial_pool))
  debug("failed: " .. tostring(failed))
  local function store()
    if not moonmagic.store_telescope("telescope", telescope_storage) then
      message("DRCMM: Failed to store telescope.")
    end
  end
  if full_pool then
    debug("Matched on a full pool.")
    dr.wait_roundtime()
    store()
    check_predict()
  elseif partial_pool then
    debug("Matched on partial pool but not on full pool. Only predicting if use_partial_pools is set to true")
    dr.wait_roundtime()
    store()
    if use_partial_pools then check_predict() end
  elseif failed then
    debug("Failed observation. Not predicting.")
    dr.wait_roundtime()
    store()
  else
    debug("Something went wrong. Not predicting.")
    dr.wait_roundtime()
    store()
  end
end

local function check_pools()
  pool = nil
  if flag("offense-full") then pool = "offense" end
  if flag("defense-full") then pool = "defense" end
  if flag("magic-full") then pool = "magic" end
  if flag("survival-full") then pool = "survival" end
  if flag("lore-full") then pool = "lore" end
  debug("Flags['offense-full'] " .. tostring(flag("offense-full")))
  debug("Flags['defense-full'] " .. tostring(flag("defense-full")))
  debug("Flags['magic-full'] " .. tostring(flag("magic-full")))
  debug("Flags['survival-full'] " .. tostring(flag("survival-full")))
  debug("Flags['lore-full'] " .. tostring(flag("lore-full")))
  debug("@pool: " .. tostring(pool))
end

local function keep_away()
  if not flag("ct-engaged") then return end
  flag_reset("ct-engaged")
  equipment.retreat()
end

check_predict = function()
  debug("Prediction called. Checking if going to follow through based on mindstate settings")
  if support.mindstate("Astrology") > 25 and not predict_regardless_of_mindstate then
    debug("Not predicting.")
    return
  end
  debug("Predicting.")

  if not use_partial_pools then
    check_pools()
    if pool == nil then
      moonmagic.predict("all")
      dr.wait_roundtime()
      check_pools()
      if pool == nil then return end
    end
  end

  moonmagic.align(pool)
  dr.wait_roundtime()
  keep_away()
  if not_empty(divination_bones_storage) and use_tools then
    moonmagic.roll_bones(divination_bones_storage)
  elseif not_empty(divination_tool) and use_tools then
    moonmagic.use_div_tool(divination_tool)
    if analyze_divination_tool then
      if not moonmagic.get_div_tool(divination_tool) then
        message("DRCMM: Failed to get divination tool '"
                .. tostring(type(divination_tool) == "table" and divination_tool.name or "") .. "'.")
      end
      keep_away()
      support.command("analyze my " .. tostring(type(divination_tool) == "table"
                                                 and divination_tool.name or ""), { "Roundtime" })
      if not moonmagic.store_div_tool(divination_tool) then
        message("DRCMM: Failed to store divination tool '"
                .. tostring(type(divination_tool) == "table" and divination_tool.name or "") .. "'.")
      end
    end
  else
    moonmagic.predict("future")
  end
  dr.wait_roundtime()
  flag_reset(tostring(pool) .. "-full")
end

---------------------------------------------------------------------------
-- Should we observe now?
---------------------------------------------------------------------------

local function moved_rooms()
  debug("Checking if you've moved rooms...")
  local room = dr.field("room") or {}
  local room_id = room.number
  if room_id == "" then room_id = nil end
  local moved
  if room_id ~= nil then
    moved = last_room_id ~= room_id
  else
    moved = last_room_title ~= room.title
  end
  if debug_mode then
    debug("--- room_id=" .. tostring(room_id))
    debug("--- room_title=" .. tostring(room.title))
    debug("--- last_room_id=" .. tostring(last_room_id))
    debug("--- last_room_title=" .. tostring(last_room_title))
    debug("--- moved_rooms=" .. tostring(moved))
  end
  return moved
end

-- DRC.can_see_sky?: weather; only "inside" with no sky says no.
local function drc_can_see_sky()
  local result = support.command("weather", {
    "That's a bit hard to do while inside.", "You glance outside",
    "You glance up at the sky",
  })
  return not (result.reason == "match" and result.pattern_index == 1)
end

local function can_see_sky()
  if moved_rooms() then
    debug("Moved rooms, checking if we can see sky in this room")
    can_see_sky_cached = drc_can_see_sky()
    local room = dr.field("room") or {}
    last_room_id = room.number ~= "" and room.number or nil
    last_room_title = room.title
  else
    debug("In same room, returning previous answer if we can see the sky: "
          .. tostring(can_see_sky_cached))
  end
  return can_see_sky_cached
end

local function canonical_script_name(value)
  local name = string.lower(tostring(value or ""))
  local capture = dr.captures("(?i)(?:^|[\\\\/])([^\\\\/]+?)(?:\\.lua)?$", name)
  return capture and string.lower(capture[2]) or name
end

local function script_running(wanted)
  wanted = canonical_script_name(wanted)
  for _, script in ipairs(dr.scripts.list()) do
    if canonical_script_name(script.name) == wanted then return true end
  end
  return false
end

local function should_observe()
  for _, name in ipairs(no_use_scripts) do
    if script_running(name) then return false end
  end
  local hands = dr.hands()
  if not (hands.left.empty and hands.right.empty) then return false end
  return can_see_sky()
end

---------------------------------------------------------------------------
-- before_dying and the main loop.
---------------------------------------------------------------------------

local function storage_command(name, storage, worn)
  if worn then return "wear my " .. name end
  local tied = type(storage) == "table" and not blank(storage.tied) and storage.tied or nil
  local container = type(storage) == "table" and not blank(storage.container) and storage.container or nil
  if tied then return "tie my " .. name .. " to my " .. tostring(tied) end
  if container then return "put my " .. name .. " in my " .. tostring(container) end
  return "stow my " .. name
end

dr.activities.set_stop_handler(function()
  for _, name in ipairs(WATCHES) do pcall(dr.watch.remove, name) end
  if hand_includes("left", "telescope") or hand_includes("right", "telescope") then
    dr.send(storage_command("telescope", telescope_storage, false))
  end
  local tool_name = type(divination_tool) == "table" and divination_tool.name or nil
  if not blank(tool_name) and (hand_includes("left", tool_name) or hand_includes("right", tool_name)) then
    dr.send(storage_command(tool_name,
      { tied = not blank(divination_tool.tied) and divination_tool.container or nil,
        container = divination_tool.container }, not blank(divination_tool.worn)))
  end
end)

if startup_delay > 0 then dr.wait_ms(startup_delay * 1000) end

local ok, err = pcall(function()
  local last_observe = os.time()
  do_prediction()
  while true do
    support.graceful_checkpoint()
    if flag("observation-ready") then
      if should_observe() then
        do_prediction()
        flag_reset("observation-ready")
        last_observe = os.time()
      end
    end
    dr.wait_ms(10000)
    if os.time() - last_observe > 205 then dr.watch.set("observation-ready", true) end
  end
end)

for _, name in ipairs(WATCHES) do pcall(dr.watch.remove, name) end
if not ok then error(err, 0) end
return { ok = true, status = "complete" }
