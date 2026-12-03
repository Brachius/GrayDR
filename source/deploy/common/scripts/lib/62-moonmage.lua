-- DRCMM (common-moonmage.rb) -- Moon Mage helpers, ported 2026-09-12 for
-- the astrology and walkingastro trainers as `dr.moonmagic` (the seam
-- 63/64/65/67 already reference). Command texts and response arms are
-- verbatim Lich. Moonwatch-derived facts (UserVars.moons / UserVars.sun)
-- go through the dormant dr.moons seam and raise loudly until that
-- companion script is ported.
--
-- Return contract of the bput-shaped helpers: the matched ARM TEXT (the
-- string Ruby's `case` compares against), or nil when nothing matched in
-- time (Ruby bput returns '' there; every caller here guards nil).
--
-- Deliberate deviation (recorded): Lich's center_telescope, get_telescope
-- and store_telescope wrappers return nil on EVERY path (a `case` with no
-- matching `when`, or Lich::Messaging.msg), which dead-ends the recovery
-- arms astrology.lic and walkingastro.lic were written against. This port
-- returns the matched arm / the boolean the scripts expect.

dr.moonmagic = dr.moonmagic or {}
local moonmagic = dr.moonmagic

local function support() return dr.activity_support end
local function equipment() return dr.equipment end

local function message(text)
  dr.log("DRCMM: " .. text)
end

-- Ruby interpolation: nil renders as "" (NilClass#to_s), never "nil".
local function interp(value)
  if value == nil then return "" end
  return tostring(value)
end

local function exchange(command, arms, timeout_ms)
  local result = support().command(command, arms,
                                   { timeout_ms = timeout_ms or 15000 })
  if result.reason ~= "match" then return nil end
  return arms[result.pattern_index]
end

-- Lich::Util.issue_command(command, start, end): every line from the first
-- one matching a start pattern through the end line (inclusive). Times out
-- like Lich (returns what was captured so far, possibly nothing).
local function issue_command(command, start_patterns, end_pattern, timeout_ms)
  local result = dr.command(command, { end_pattern }, {
    scope = "line", complete_on_prompt = false,
    timeout_ms = timeout_ms or 5000, maximum_buffer_characters = 16384,
  })
  local lines = {}
  local started = false
  for _, line in ipairs(result.lines or {}) do
    local text = tostring(line)
    if not started then
      for _, pattern in ipairs(start_patterns) do
        if dr.match(pattern, text) then started = true; break end
      end
    end
    if started then lines[#lines + 1] = text end
  end
  return lines
end
moonmagic.issue_command = issue_command

local function constellations() return dr_constellations_data end
moonmagic.constellations = function() return constellations().constellations end
moonmagic.data = constellations

-- PCRE-escape a literal (Regexp.escape).
local function escape(text)
  local out = {}
  for index = 1, #text do
    local char = string.sub(text, index, index)
    if string.find(".^$*+?()[]{}|\\-/", char, 1, true) then
      out[#out + 1] = "\\" .. char
    else
      out[#out + 1] = char
    end
  end
  return table.concat(out)
end
moonmagic.escape = escape

---------------------------------------------------------------------------
-- Constants (verbatim).
---------------------------------------------------------------------------

local MOON_WEAPON_REGEX = "(?i)^(?:black|red-hot|blue-white) moon(?:blade|staff)$"
local MOON_WEAPON_NAMES = { "moonblade", "moonstaff" }
local MOON_WEAR_MESSAGES = { "You're already", "You can't wear", "Wear what", "telekinetic" }
local MOON_DROP_MESSAGES = { "As you open your hand", "What were you referring to" }
local MOON_COLOR_TO_NAME = { black = "katamba", ["red-hot"] = "yavash", ["blue-white"] = "xibar" }
local MOON_GLANCE_REGEX = "(?i)You glance at a .* (black|red-hot|blue-white) moon(?:blade|staff)"
local MOON_FOCUS_DURATION_REGEX = "(?i)will last for roughly ([a-z][a-z-]*) roisae?n"
local MOON_FOCUS_EXPIRING_REGEX = "(?i)will last for less than one roisae?n"

-- Ordered like the Ruby hash (select/each iterate in insertion order).
local DIV_TOOL_VERBS = {
  { "charts", "review" }, { "bones", "roll" }, { "mirror", "gaze" },
  { "bowl", "gaze" }, { "prism", "raise" },
}

local MOON_VISIBILITY_TIMER_THRESHOLD = 4

local CENTER_TELESCOPE_MESSAGES = {
  "Center what",
  "You put your eye",
  "open it to make any use of it",
  "The pain is too much",
  "That's a bit tough to do when you can't see the sky",
  "You would probably need a periscope to do that",
  "Your search for",
  "Your vision is too fuzzy",
  "You'll need to open it to make any use of it",
  "You must have both hands free",
}

local OBSERVE_MESSAGES = {
  "Your search for",
  "You see nothing regarding the future",
  "Clouds obscure",
  "The following heavenly bodies are visible:",
  "That's a bit hard to do while inside",
  "too close to the sun",
  "too faint for you to pick out",
  "You learn nothing of the future",
  "below the horizon",
  "You have not pondered",
  "You are unable to make use",
  "While the sighting",
  "You learned something useful",
}
moonmagic.OBSERVE_MESSAGES = OBSERVE_MESSAGES

-- $NUM_MAP (drvariables.rb).
local NUM_MAP = {
  zero = 0, one = 1, two = 2, three = 3, four = 4, five = 5, six = 6,
  seven = 7, eight = 8, nine = 9, ten = 10, eleven = 11, twelve = 12,
  thirteen = 13, fourteen = 14, fifteen = 15, sixteen = 16, seventeen = 17,
  eighteen = 18, nineteen = 19, twenty = 20, thirty = 30, forty = 40,
  fifty = 50, sixty = 60, seventy = 70, eighty = 80, ninety = 90,
}

---------------------------------------------------------------------------
-- Observation and prediction.
---------------------------------------------------------------------------

function moonmagic.observe(thing)
  local output = "observe " .. interp(thing) .. " in heavens"
  if thing == "heavens" then output = "observe heavens" end
  return exchange(output, OBSERVE_MESSAGES)
end

-- astrology.lic visible_bodies: `observe heavens`, then every following
-- line until /^Roundtime/i. Returns (indoors, lines).
function moonmagic.observe_heavens_listing()
  -- Terminal arms: the roundtime that closes the listing, plus the two
  -- OBSERVE_MESSAGES answers that end the response without a listing.
  local result = dr.command("observe heavens", {
    "(?i)^Roundtime", "That's a bit hard to do while inside", "Clouds obscure",
  }, { scope = "line", complete_on_prompt = false, timeout_ms = 15000,
       maximum_buffer_characters = 16384 })
  if result.reason == "match" and result.pattern_index == 2 then
    return true, {}
  end
  local lines = {}
  for _, line in ipairs(result.lines or {}) do
    local text = tostring(line)
    if dr.match("(?i)^Roundtime", text) then break end
    lines[#lines + 1] = text
  end
  return false, lines
end

function moonmagic.predict(thing)
  local output = "predict " .. interp(thing)
  if thing == "all" then output = "predict state all" end
  return exchange(output, {
    "You predict that", "You are far too",
    "you lack the skill to grasp them fully", "(?i)(R|r)oundtime",
    "You focus inwardly",
  })
end

function moonmagic.study_sky()
  return exchange("study sky", {
    "You feel a lingering sense", "You feel it is too soon", "Roundtime",
    "You are unable to sense additional information", "detect any portents",
  })
end

function moonmagic.align(skill)
  return exchange("align " .. interp(skill), { "You focus internally" })
end

---------------------------------------------------------------------------
-- Telescope.
---------------------------------------------------------------------------

local function storage_field(storage, key)
  if type(storage) ~= "table" then return nil end
  local value = storage[key]
  if value == nil or value == "" or value == false then return nil end
  return value
end

-- DRCMM.get_telescope?(telescope_name, storage) -> boolean.
function moonmagic.get_telescope(telescope_name, storage)
  telescope_name = telescope_name or "telescope"
  if equipment().in_hands(telescope_name) then return true end

  if storage_field(storage, "tied") then
    return equipment().drci_untie_item(telescope_name, storage_field(storage, "tied"))
  elseif storage_field(storage, "container") then
    if not equipment().drci_get_item(telescope_name, storage_field(storage, "container")) then
      message("Telescope not found in container. Trying to get it from anywhere we can.")
      return equipment().drci_get_item(telescope_name)
    end
    return true
  else
    return equipment().drci_get_item(telescope_name)
  end
end

-- DRCMM.store_telescope?(telescope_name, storage) -> boolean.
function moonmagic.store_telescope(telescope_name, storage)
  telescope_name = telescope_name or "telescope"
  if not equipment().in_hands(telescope_name) then return true end

  if storage_field(storage, "tied") then
    return equipment().drci_tie_item(telescope_name, storage_field(storage, "tied"))
  elseif storage_field(storage, "container") then
    return equipment().drci_put_away_item(telescope_name, storage_field(storage, "container"))
  else
    return equipment().drci_put_away_item(telescope_name)
  end
end

-- Lich::Util.issue_command("peer my telescope", union(...), /Roundtime: /):
-- the captured line array (empty on timeout).
function moonmagic.peer_telescope()
  local starts = {
    "The pain is too much", "You see nothing regarding the future",
    "You believe you've learned all that you can about", "open it",
    "Your vision is too fuzzy",
  }
  for _, finished in ipairs(constellations().observe_finished_messages) do
    starts[#starts + 1] = escape(finished)
  end
  return issue_command("peer my telescope", starts, "Roundtime: ", 5000)
end

-- Returns the matched arm (see the header deviation note).
function moonmagic.center_telescope(target)
  local result = exchange("center telescope on " .. interp(target), CENTER_TELESCOPE_MESSAGES)
  if result == "The pain is too much"
      or result == "That's a bit tough to do when you can't see the sky" then
    message("Planet " .. interp(target) .. " not visible. Are you indoors perhaps?")
  elseif result == "You'll need to open it to make any use of it" then
    support().fput("open my telescope")
    support().fput("center telescope on " .. interp(target))
  end
  return result
end

---------------------------------------------------------------------------
-- Bones and divination tools.
---------------------------------------------------------------------------

function moonmagic.get_bones(storage)
  if storage_field(storage, "tied") then
    return equipment().drci_untie_item("bones", storage_field(storage, "tied"))
  elseif storage_field(storage, "container") then
    return equipment().drci_get_item("bones", storage_field(storage, "container"))
  else
    return equipment().drci_get_item("bones")
  end
end

function moonmagic.store_bones(storage)
  if storage_field(storage, "tied") then
    return equipment().drci_tie_item("bones", storage_field(storage, "tied"))
  elseif storage_field(storage, "container") then
    return equipment().drci_put_away_item("bones", storage_field(storage, "container"))
  else
    return equipment().drci_put_away_item("bones")
  end
end

function moonmagic.roll_bones(storage)
  if not moonmagic.get_bones(storage) then
    message("Failed to get bones, aborting roll_bones.")
    return
  end
  exchange("roll my bones", { "(?i)roundtime" })
  dr.wait_roundtime()
  if not moonmagic.store_bones(storage) then
    message("Failed to store bones after rolling.")
  end
end

local function tool_field(tool, key) return storage_field(tool, key) end

function moonmagic.get_div_tool(tool)
  if tool_field(tool, "tied") then
    return equipment().drci_untie_item(tool_field(tool, "name"), tool_field(tool, "container"))
  elseif tool_field(tool, "worn") then
    return equipment().drci_remove_item(tool_field(tool, "name"))
  else
    return equipment().drci_get_item(tool_field(tool, "name"), tool_field(tool, "container"))
  end
end

function moonmagic.store_div_tool(tool)
  if tool_field(tool, "tied") then
    return equipment().drci_tie_item(tool_field(tool, "name"), tool_field(tool, "container"))
  elseif tool_field(tool, "worn") then
    return equipment().drci_wear_item(tool_field(tool, "name"))
  else
    return equipment().drci_put_away_item(tool_field(tool, "name"), tool_field(tool, "container"))
  end
end

function moonmagic.use_div_tool(tool)
  if not moonmagic.get_div_tool(tool) then
    message("Failed to get divination tool '" .. interp(tool_field(tool, "name"))
            .. "', aborting use_div_tool.")
    return
  end
  local name = interp(tool_field(tool, "name"))
  for _, entry in ipairs(DIV_TOOL_VERBS) do
    local keyword, verb = entry[1], entry[2]
    if string.find(name, keyword, 1, true) then
      exchange(verb .. " my " .. keyword, { "(?i)roundtime" })
      dr.wait_roundtime()
    end
  end
  if not moonmagic.store_div_tool(tool) then
    message("Failed to store divination tool '" .. name .. "'.")
  end
end

---------------------------------------------------------------------------
-- Summoned moon weapons.
---------------------------------------------------------------------------

function moonmagic.is_moon_weapon(item)
  if not item then return false end
  return dr.match(MOON_WEAPON_REGEX, tostring(item))
end

function moonmagic.wear_moon_weapon()
  local wore_it = false
  local left = equipment().left_hand()
  if moonmagic.is_moon_weapon(left) then
    wore_it = wore_it or exchange("wear " .. left, MOON_WEAR_MESSAGES) == "telekinetic"
  end
  local right = equipment().right_hand()
  if moonmagic.is_moon_weapon(right) then
    wore_it = wore_it or exchange("wear " .. right, MOON_WEAR_MESSAGES) == "telekinetic"
  end
  return wore_it
end

function moonmagic.drop_moon_weapon()
  local dropped_it = false
  local left = equipment().left_hand()
  if moonmagic.is_moon_weapon(left) then
    dropped_it = dropped_it or exchange("drop " .. left, MOON_DROP_MESSAGES) == "As you open your hand"
  end
  local right = equipment().right_hand()
  if moonmagic.is_moon_weapon(right) then
    dropped_it = dropped_it or exchange("drop " .. right, MOON_DROP_MESSAGES) == "As you open your hand"
  end
  return dropped_it
end

function moonmagic.holding_moon_weapon()
  return moonmagic.is_moon_weapon(equipment().left_hand())
    or moonmagic.is_moon_weapon(equipment().right_hand())
end

function moonmagic.hold_moon_weapon()
  if moonmagic.holding_moon_weapon() then return true end
  if equipment().left_hand() and equipment().right_hand() then return false end

  for _, weapon in ipairs(MOON_WEAPON_NAMES) do
    local glance = exchange("glance my " .. weapon,
                        { "You glance at a .* " .. weapon, "I could not find" })
    if glance and dr.match("You glance", glance) then
      return exchange("hold my " .. weapon, {
        "You grab", "You aren't wearing", "Hold hands with whom?",
        "You need a free hand",
      }) == "You grab"
    end
  end
  return false
end

function moonmagic.moon_used_to_summon_weapon()
  for _, weapon in ipairs(MOON_WEAPON_NAMES) do
    local result = support().command("glance my " .. weapon,
                                     { MOON_GLANCE_REGEX, "I could not find" })
    if result.reason == "match" and result.pattern_index == 1 then
      local match = dr.captures(MOON_GLANCE_REGEX, tostring(result.match or ""))
      if match and match[2] then
        return MOON_COLOR_TO_NAME[string.lower(tostring(match[2]))]
      end
    end
  end
  return nil
end

function moonmagic.parse_roisaen(text)
  if text == nil then return nil end
  local lowered = string.lower(tostring(text))
  local words = {}
  local word = ""
  for index = 1, #lowered do
    local char = string.sub(lowered, index, index)
    if char == "-" or char == " " then
      if word ~= "" then words[#words + 1] = word end
      word = ""
    else
      word = word .. char
    end
  end
  if word ~= "" then words[#words + 1] = word end
  if #words == 0 then return nil end
  local total = 0
  for _, each in ipairs(words) do
    if NUM_MAP[each] == nil then return nil end
    total = total + NUM_MAP[each]
  end
  return total
end

function moonmagic.moon_weapon_duration()
  for _, weapon in ipairs(MOON_WEAPON_NAMES) do
    local result = support().command("focus my " .. weapon, {
      MOON_FOCUS_DURATION_REGEX, MOON_FOCUS_EXPIRING_REGEX,
      "I could not find", "Focus on what",
    })
    if result.reason == "match" then
      local text = tostring(result.match or "")
      if dr.match(MOON_FOCUS_EXPIRING_REGEX, text) then
        dr.wait_roundtime()
        return 0
      end
      local match = dr.captures(MOON_FOCUS_DURATION_REGEX, text)
      if match then
        dr.wait_roundtime()
        return moonmagic.parse_roisaen(match[2])
      end
    end
  end
  return nil
end

---------------------------------------------------------------------------
-- Astral spell data (cast target selection).
---------------------------------------------------------------------------

-- UserVars.moons / UserVars.sun come from the moonwatch script; the
-- engine has no sun/moon state service yet. Loud seam (same as 64's).
local function moons_service()
  if dr.moons == nil then
    error("dr.moonmagic: moonwatch (dr.moons sun/moon state) is not ported;"
          .. " a moon/planet spell or a moon-visibility check needs it", 0)
  end
  return dr.moons
end

function moonmagic.check_moonwatch()
  moons_service()
end

function moonmagic.visible_moons()
  local service = moons_service()
  local moons = service.moons()
  local names = {}
  for _, name in ipairs(service.visible() or {}) do
    local data = moons[name]
    if data and (tonumber(data.timer) or 0) >= MOON_VISIBILITY_TIMER_THRESHOLD then
      names[#names + 1] = name
    end
  end
  return names
end

function moonmagic.moon_timer(moon_name)
  local data = moons_service().moons()[moon_name]
  return data and tonumber(data.timer) or 0
end

function moonmagic.moons_visible()
  return #moonmagic.visible_moons() > 0
end

function moonmagic.moon_visible(moon_name)
  for _, name in ipairs(moonmagic.visible_moons()) do
    if name == moon_name then return true end
  end
  return false
end

local function sun_up()
  local sun = moons_service().sun() or {}
  return sun.day == true and (tonumber(sun.timer) or 0) >= MOON_VISIBILITY_TIMER_THRESHOLD
end

function moonmagic.bright_celestial_object()
  moonmagic.check_moonwatch()
  return sun_up() or moonmagic.moon_visible("xibar") or moonmagic.moon_visible("yavash")
end

function moonmagic.any_celestial_object()
  moonmagic.check_moonwatch()
  return sun_up() or moonmagic.moons_visible()
end

function moonmagic.find_visible_planets(planets, telescope_name, telescope_storage)
  if not moonmagic.get_telescope(telescope_name, telescope_storage) then
    message("Could not get telescope to find visible planets.")
    return nil
  end

  dr.watch.add("planet-not-visible", { { pattern = "turns up fruitless" } })
  local observed_planets = {}
  local ok, err = pcall(function()
    for _, planet in ipairs(planets) do
      moonmagic.center_telescope(planet)
      local flag = dr.watch.get("planet-not-visible")
      local fruitless = type(flag) == "table" and flag.reason == "match"
      if not fruitless then observed_planets[#observed_planets + 1] = planet end
      dr.watch.reset("planet-not-visible")
    end
  end)
  pcall(dr.watch.remove, "planet-not-visible")
  if not ok then error(err, 0) end

  if not moonmagic.store_telescope(telescope_name, telescope_storage) then
    message("Could not store telescope after finding visible planets.")
  end
  return observed_planets
end

local function array_includes(list, wanted)
  for _, value in ipairs(list or {}) do
    if value == wanted then return true end
  end
  return false
end

function moonmagic.set_planet_data(data, telescope_name, telescope_storage)
  if not data.stats then return data end

  local planets = {}
  for _, body in ipairs(constellations().constellations) do
    if body.stats then planets[#planets + 1] = body end
  end
  local planet_names = {}
  for _, planet in ipairs(planets) do planet_names[#planet_names + 1] = planet.name end
  local visible_planets = moonmagic.find_visible_planets(planet_names, telescope_name,
                                                         telescope_storage)
  for _, stat in ipairs(data.stats) do
    local cast_on = nil
    for _, planet in ipairs(planets) do
      if array_includes(planet.stats, stat)
          and array_includes(visible_planets, planet.name) then
        cast_on = planet.name
        break
      end
    end
    if cast_on then
      data.cast = "cast " .. cast_on
      return data
    end
  end
  message("Could not set planet data. Cannot cast " .. interp(data.abbrev) .. ".")
  return nil
end

function moonmagic.set_moon_data(data)
  if not data.moon then return data end

  local moon = moonmagic.visible_moons()[1]
  if moon then
    data.cast = "cast " .. moon
  elseif string.lower(interp(data.name)) == "cage of light" then
    data.cast = "cast ambient"
  else
    message("No moon available to cast " .. interp(data.name) .. ".")
    data = nil
  end
  return data
end

-- Telescope facts come from the shared settings when the caller passes
-- none (Lich read settings.telescope_name / telescope_storage).
function moonmagic.update_astral_data(data, telescope_name, telescope_storage)
  if data.moon then
    data = moonmagic.set_moon_data(data)
  elseif data.stats then
    telescope_name = telescope_name or support().setting("telescope_name", "telescope")
    telescope_storage = telescope_storage or support().setting("telescope_storage", nil)
    data = moonmagic.set_planet_data(data, telescope_name, telescope_storage)
  end
  return data
end
