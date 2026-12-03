-- rezz -- native port of rezz.lic (Cleric resurrection of a dead player).
--
-- Every game line here is evidence: rezz.lic's own match lines, and
-- Brachius's by-hand rezz of Croflux on Tirax (2026-09-25, pasted log):
--   perc:     "His soul is not bound to his body." / "His body will decay
--             in less than a half hour." / "Croflux has seven favors with
--             his god."
--   rejuv:    "A thin <color> nimbus surrounds Croflux for a brief
--             moment." ... "A thin silver nimbus surrounds Croflux." The
--             colour follows the MANA of the cast (5 stayed orange three
--             times; 20 yellow, 30 golden, 40 silver), not the count.
--   vigil:    "A shaft of pure white light pools in your hands and streaks
--             out toward Croflux.  You feel a conduit of magical energy
--             form between yourself and Croflux's spirit."
--   rezz:     autocasts; "A pale blue nimbus explodes outward, ..."
--   infuse:   "You sense a spirit nearby, but you are unable to make it
--             out clearly." / "You clearly sense the spirit of Croflux in
--             the Void."
--   sb:       "Croflux is outlined by a silvery corona for a moment."
--   gesture:  "...Croflux blinks dazedly, wobbling on his feet."
-- Rejuvenation and Vigil "cannot be autocast" (the game refuses the
-- setting); Soul Bonding is AUTOCAST SB OFF on Tirax: all three are cast
-- at the name by hand. Resurrection is a plain cast and autocasts.
--
-- Usage: rezz [player]   (no name: every body in the room)
-- Studio (Healing -> Rezz): Resurrection mana, Rejuvenation mana.

local support = dr.activity_support
local spells = dr.spells
local context = ... or {}
local args = support.argv(context)

local function log(text) dr.log("[rezz] " .. tostring(text)) end

local info = type(dr.char_info) == "function" and (dr.char_info() or {}) or {}
if tostring(info.guild or "") ~= "Cleric" then
  log("*** Nice try, heathen! ***")
  return { ok = false, status = "not_a_cleric" }
end

local settings = support.setting("activities.rezz", nil)
if type(settings) ~= "table" then settings = {} end
local REZZ_MANA = tonumber(settings.rezz_mana) or 30
local REJUV_MANA = tonumber(settings.rejuv_mana) or 40
-- Lich's bare defaults for the two helper spells.
local VIGIL = { name = "Vigil", mana = 20, prep_time = 10 }
local SOUL_BONDING = { name = "Soul Bonding", mana = 3, prep_time = 2 }
-- Rejuvenation casts that never reach silver stop loud instead of looping
-- forever (the colour follows the mana: a low field can never get there).
local MAX_REJUV_CASTS = 10
local MAX_VIGIL_CASTS = 3

---------------------------------------------------------------------------
-- Flags (rezz.lic's Flags, as watches).
---------------------------------------------------------------------------
local FLAGS = {
  ["rezz-no-favor"] = { "(?i)has no favor with h.. god!" },
  ["rezz-silver"] = {
    "A thin silver nimbus surrounds",
    "As you concentrate, a thin silver nimbus flickers into view around",
    "memories are protected from loss by the Resumption spell",
  },
  ["rezz-dead"] = { "(?i)H.. soul (is|is not) bound to h.. body\\." },
  ["rezz-decaying"] = {
    "will decay in less than a minute", "will decay in about a minute",
    "decay in a few minutes", "decay in several minutes",
  },
  ["rezz-necro"] = { "has no protection from the gods. judgment" },
}

local function flag_add(name, patterns)
  local list = {}
  for _, pattern in ipairs(patterns) do list[#list + 1] = { pattern = pattern } end
  pcall(dr.watch.remove, name)
  dr.watch.add(name, list)
end

local function flag(name)
  local result = dr.watch.get(name)
  if result == true then return true end
  return type(result) == "table" and (result.reason == "match" or result.reason == "set")
end

local function flag_reset(name) pcall(dr.watch.reset, name) end

local function flags_remove()
  for name in pairs(FLAGS) do pcall(dr.watch.remove, name) end
  pcall(dr.watch.remove, "rezz-rotting")
end

for name, patterns in pairs(FLAGS) do flag_add(name, patterns) end

dr.activities.set_stop_handler(function() flags_remove() end)

---------------------------------------------------------------------------
-- Helpers.
---------------------------------------------------------------------------
local function mana_percent()
  return tonumber(dr.vital("mana")) or 100
end

local function wait_for_mana(minimum)
  while mana_percent() < minimum do dr.wait_ms(5000) end
end

local function rezz_active()
  return spells.active()["Resurrection"] ~= nil
end

local function release_rezz()
  support.command("release rezz", {
    "The supernatural sight granted to you fades, returning your vision to normal",
  })
end

local function capitalized(name)
  name = tostring(name or "")
  if name == "" then return name end
  return string.upper(string.sub(name, 1, 1)) .. string.lower(string.sub(name, 2))
end

-- Plain-text split (Lua patterns are disabled in scripts).
local function split(text, separator)
  local pieces = {}
  local cursor = 1
  text = tostring(text or "")
  while true do
    local from, to = string.find(text, separator, cursor, true)
    if not from then
      if cursor <= #text then pieces[#pieces + 1] = string.sub(text, cursor) end
      break
    end
    if from > cursor then pieces[#pieces + 1] = string.sub(text, cursor, from - 1) end
    cursor = to + 1
  end
  return pieces
end

-- rezz.lic: DRRoom.pcs.find { |name| /^#{player}/i =~ name }
local function player_in_room(prefix)
  local roster = tostring((dr.field("room") or {}).players or "")
  local lower = string.lower(prefix)
  for _, piece in ipairs(split(roster, " ")) do
    local word = dr.captures("^([A-Za-z']+)", piece)
    word = word and word[2] or nil
    if word and string.sub(string.lower(word), 1, #lower) == lower then return word end
  end
  return nil
end

-- rezz.lic find_dead: LOOK PEOPLE, every "the body of <Title> <Name> who"
-- (or "(" for a player-set status); the name is the last word.
local function find_dead()
  local looked = support.command("look people", {
    "(?i)You take a moment to look for everybody in the area and see (.*)",
    "(?i)You look around and notice that you're the only one in the area",
  })
  if looked.reason ~= "match" or looked.pattern_index ~= 1 then return {} end
  local capture = dr.captures(
    "(?i)You take a moment to look for everybody in the area and see (.*)",
    tostring(looked.match or ""))
  local listing = capture and capture[2] or ""
  local names = {}
  for _, piece in ipairs(split(listing, ",")) do
    local found = dr.captures("(?i)the body of ([^,]+?) (?:who|\\()", piece)
    if found then
      local words = split(found[2], " ")
      if #words > 0 then names[#names + 1] = words[#words] end
    end
  end
  return names
end

local total_infused = 0
local infuse_attempts = 0

---------------------------------------------------------------------------
-- Spells.
---------------------------------------------------------------------------
local function rejuv(player)
  local casts = 0
  while not flag("rezz-silver") and not flag("rezz-necro") do
    if casts >= MAX_REJUV_CASTS then
      error("FATAL: Rejuvenation at " .. REJUV_MANA .. " mana never reached the"
            .. " silver nimbus on " .. player .. " after " .. casts .. " casts"
            .. " (the colour follows the mana: 40 reached silver on 2026-09-25)."
            .. " Raise the Rejuvenation mana in the Studio.", 0)
    end
    wait_for_mana(30)
    casts = casts + 1
    local ok, why = spells.cast({
      name = "Rejuvenation", mana = REJUV_MANA, cast = "cast " .. player,
    }, {})
    if not ok then error("Rejuvenation on " .. player .. " failed: " .. tostring(why), 0) end
  end
end

local function vigil(player)
  for _ = 1, MAX_VIGIL_CASTS do
    local ok = spells.cast({
      name = VIGIL.name, mana = VIGIL.mana, prep_time = VIGIL.prep_time,
      cast = "cast " .. player,
    }, {})
    if ok then return true end
  end
  error("FATAL: Vigil on " .. player .. " failed " .. MAX_VIGIL_CASTS .. " times", 0)
end

-- rezz.lic infuse_amount: the configured Resurrection mana, cut when
-- the caster's own mana is low.
local function infuse_amount()
  local mana = mana_percent()
  local amount
  if mana < 20 then amount = math.floor(REZZ_MANA / 5)
  elseif mana < 40 then amount = math.floor(REZZ_MANA / 4)
  elseif mana < 61 then amount = math.floor(REZZ_MANA / 3)
  else amount = REZZ_MANA end
  if amount <= 0 then amount = 1 end
  return amount
end

local function find_soul(player)
  flag_add("rezz-rotting", {
    "(?i)" .. player .. ".s body'?s? (grows paler|seems to|appears to|appearance takes)",
  })
  for _ = 1, 15 do
    local amount = infuse_amount()
    wait_for_mana(20)
    if spells.harnessing_enabled() then spells.harness_mana({ amount }) end
    -- Two roundtimes in one reply (harness 1 s, infuse 1 s), like infuse om.
    local result = support.command("infuse rezz " .. amount, {
      "(?i)You sense a spirit nearby, but you are unable to make it out clearly",
      "(?i)spirit of " .. player .. " in the Void",
    })
    if result.reason ~= "match" then
      error("FATAL: no known answer to 'infuse rezz " .. amount .. "': "
            .. tostring(result.reason), 0)
    end
    infuse_attempts = infuse_attempts + 1
    total_infused = total_infused + amount
    dr.wait_roundtime()
    if flag("rezz-rotting") then
      flag_reset("rezz-rotting")
      vigil(player)
    end
    if result.pattern_index == 2 then return true end
  end
  return false
end

-- rezz.lic keep_going?: ask in the client window; the answer is typed.
local function keep_going()
  log("*** Not found after " .. infuse_attempts .. " infuses so far. Do you want to continue? ***")
  log("*** To continue type: yes ***")
  log("*** To give up type: no ***")
  while true do
    local line = dr.wait_input("(?i)^\\s*(yes|no)\\s*$", 3600000,
                               "[rezz] waiting for yes or no")
    if line then
      if dr.match("(?i)^\\s*yes\\s*$", line) then return true end
      log("*** QUITTER!! ***")
      release_rezz()
      return false
    end
  end
end

local function rejuv_process(player)
  for _, name in ipairs({ "rezz-no-favor", "rezz-silver", "rezz-dead",
                          "rezz-decaying", "rezz-necro" }) do
    flag_reset(name)
  end
  local perceived = support.command("perc " .. player, {
    "(?i)" .. player .. " has (.*) favors* with h.. god",
    "(?i)has no favor with h.. god!",
    "(?i)What were you referring to|I could not find",
  })
  if perceived.reason ~= "match" then
    error("FATAL: no known answer to 'perc " .. player .. "': "
          .. tostring(perceived.reason), 0)
  end
  if perceived.pattern_index == 3 then
    error("FATAL: the game does not see '" .. player .. "' here.", 0)
  end
  dr.wait_roundtime()
  if flag("rezz-decaying") then vigil(player) end
  if not flag("rezz-silver") and flag("rezz-dead") then rejuv(player) end
end

local function rezz_process(player)
  if not rezz_active() then
    local ok, why = spells.cast({ name = "Resurrection", mana = REZZ_MANA }, {})
    if not ok then error("Resurrection failed: " .. tostring(why), 0) end
  end
  dr.wait_ms(3000)

  while not find_soul(player) do
    if not keep_going() then
      support.command("whisper " .. player .. " I can't find your soul.  You need more favors!", {
        "(?i)You whisper", "(?i)Who are you trying to whisper to",
      })
      return false
    end
  end

  local bonded, bond_why = spells.cast({
    name = SOUL_BONDING.name, mana = SOUL_BONDING.mana,
    prep_time = SOUL_BONDING.prep_time, cast = "cast " .. player,
  }, {})
  if not bonded then error("Soul Bonding on " .. player .. " failed: " .. tostring(bond_why), 0) end
  flag_reset("rezz-silver")
  rejuv(player)

  local gestured = support.command("gesture " .. player, {
    "(?i)Roundtime", "(?i)gift of life to a body that badly broken",
  })
  if gestured.reason ~= "match" then
    error("FATAL: no known answer to 'gesture " .. player .. "': "
          .. tostring(gestured.reason), 0)
  end
  if gestured.pattern_index == 2 then
    dr.command("'" .. player .. " still needs healing.")
    return false
  end
  dr.wait_roundtime()
  log("*** It took " .. total_infused .. " infused mana to find " .. player .. "'s soul. ***")
  while rezz_active() do dr.wait_ms(1000) end
  return true
end

---------------------------------------------------------------------------
-- Main (rezz.lic initialize).
---------------------------------------------------------------------------
local function main()
  if rezz_active() then release_rezz() end

  local targets = {}
  if args[1] and args[1] ~= "" then
    local found = player_in_room(args[1]) or capitalized(args[1])
    targets[1] = found
  else
    targets = find_dead()
  end
  if #targets == 0 then
    log("*** No bodies! ***")
    return { ok = true, status = "no_bodies", raised = {} }
  end

  local raised = {}
  for _, name in ipairs(targets) do
    rejuv_process(name)
    if not flag("rezz-dead") then
      log("*** " .. name .. " is already alive, dumbass! ***")
    elseif flag("rezz-necro") then
      log("*** " .. name .. " is a necro! ***")
    elseif flag("rezz-no-favor") then
      log("*** " .. name .. " has no favors! ***")
    elseif rezz_process(name) then
      raised[#raised + 1] = name
    end
  end
  return { ok = true, status = "complete", raised = raised,
           infused = total_infused }
end

local ok, outcome = pcall(main)
flags_remove()
if not ok then error(outcome, 0) end
return outcome
