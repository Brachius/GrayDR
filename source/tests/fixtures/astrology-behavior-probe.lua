-- Test shim (2026-10-14): scripts read dr.field("room") etc.; when this
-- probe fakes dr.state, dr.field answers from the fake.
do
  local native_state, native_field = dr.state, dr.field
  dr.field = function(path)
    if dr.state == native_state then return native_field(path) end
    local value, rest = dr.state(), tostring(path)
    while value ~= nil and rest ~= "" do
      if type(value) ~= "table" then return nil end
      local dot = string.find(rest, ".", 1, true)
      local key = dot and string.sub(rest, 1, dot - 1) or rest
      rest = dot and string.sub(rest, dot + 1) or ""
      value = value[key]
    end
    return value
  end
end
-- astrology (astrology.lic port, 2026-09-12): one observe -> ponder
-- (predict state) -> predict cycle to the mind lock, then the rtr path.
assert(dr.activities.exists("astrology"), "astrology activity is not registered")
assert(loadfile(dr.paths.scripts .. "/astrology.lua", "t"),
       "standalone astrology wrapper does not compile")
assert(loadfile(dr.paths.scripts .. "/activities/astrology.lua", "t"),
       "astrology activity does not compile")
assert(type(dr.moonmagic) == "table"
       and type(dr.moonmagic.update_astral_data) == "function"
       and type(dr.moonmagic.observe) == "function"
       and type(dr.moonmagic.predict) == "function"
       and type(dr.moonmagic.peer_telescope) == "function"
       and type(dr.moonmagic.center_telescope) == "function"
       and type(dr.moonmagic.get_telescope) == "function"
       and type(dr.moonmagic.store_telescope) == "function"
       and type(dr.moonmagic.align) == "function"
       and type(dr.moonmagic.visible_moons) == "function"
       and type(dr.moonmagic.wear_moon_weapon) == "function"
       and type(dr.moonmagic.hold_moon_weapon) == "function"
       and type(dr.moonmagic.moon_used_to_summon_weapon) == "function"
       and type(dr.moonmagic.moon_timer) == "function"
       and type(dr.moonmagic.check_moonwatch) == "function",
       "dr.moonmagic (DRCMM port) is missing seam functions")
assert(dr.moonmagic.wrong_name == nil)

-- Converted constellations data (offline conversion of base-constellations).
assert(#dr_constellations_data.constellations == 69,
       "expected 69 celestial bodies, got " .. #dr_constellations_data.constellations)
assert(dr_constellations_data.constellations[2].name == "Heart")
assert(dr_constellations_data.constellations[2].pools.Survival == 1)
assert(#dr_constellations_data.observe_finished_messages == 7)
assert(dr.moonmagic.parse_roisaen("twenty-nine") == 29)
assert(dr.moonmagic.parse_roisaen("five") == 5)
assert(dr.moonmagic.parse_roisaen("bogus") == nil)

local values = {
  have_telescope = false,
  telescope_name = "telescope",
  astrology_prediction_skills = { offense = "offense", defense = "defense",
                                  magic = "magic", survival = "survival", lore = "lore" },
  ["activities.astrology_training"] = { "observe" },
  ["activities.astrology_pool_target"] = 1,
  ["activities.astrology_use_full_pools"] = false,
}
dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end
dr.char_info = function() return { guild = "Moon Mage", circle = 30 } end
dr.skills.ensure = function() return true end
local astrology_mindstate = 20
dr.skills.get = function(name)
  return { name = name, rank = 300, percent = 0,
           mindstate = name == "Astrology" and astrology_mindstate or 0,
           mindstate_name = "clear" }
end
dr.status = function(id) if id == "IconSTANDING" then return "y" end return "n" end
local held = nil
dr.hands = function()
  return {
    right = held and { empty = false, id = "1", noun = "telescope", text = held }
                 or { empty = true, id = "", noun = "", text = "Empty" },
    left = { empty = true, id = "", noun = "", text = "Empty" },
  }
end
dr.items.hands_empty = function() return held == nil end
dr.send = function() end
dr.wait_roundtime = function() end
dr.wait_ms = function() end
dr.state = function() return { room = { number = "2030017", title = "A Field" } } end
dr.scripts.list = function() return {} end
dr.vars = { get = function() return nil end, set = function() end }
dr.equipment.empty_hands = function() return true end
dr.equipment.retreat = function() end
dr.equipment.drci_get_item = function(text) held = text; return true end
dr.equipment.drci_put_away_item = function() held = nil; return true end

-- Flags mirror.
local watches = {}
dr.watch = {
  add = function(name, specs) watches[name] = { reason = "pending", specs = specs } end,
  get = function(name) return watches[name] end,
  reset = function(name) if watches[name] then watches[name].reason = "pending" end end,
  set = function(name, value)
    if watches[name] then watches[name].reason = value and "set" or "pending" end
  end,
  remove = function(name) watches[name] = nil end,
}

local commands = {}   -- support.command (bput) sends
local captures = {}   -- dr.command capture sends
local blind = {}
local blind_command = function(command)
  blind[#blind + 1] = command
  return { reason = "match", kind = "success" }
end
local function arm_index(patterns, wanted)
  for index, pattern in ipairs(patterns) do
    if pattern == wanted then return index end
  end
  error("probe: no arm '" .. tostring(wanted) .. "'")
end
dr.activity_support.command = function(command, patterns)
  if patterns == nil then return blind_command(command) end
  commands[#commands + 1] = command
  if command == "observe Heart in heavens" then
    return { reason = "match", pattern_index = arm_index(patterns, "You learned something useful"),
             match = "You learned something useful" }
  elseif command == "align survival" then
    return { reason = "match", pattern_index = 1, match = "You focus internally" }
  elseif command == "predict future" then
    astrology_mindstate = 32
    return { reason = "match", pattern_index = 1, match = "You predict that" }
  elseif command == "predict analyze" then
    return { reason = "match", pattern_index = 4, match = "Roundtime" }
  end
  return { reason = "match", pattern_index = 1, match = patterns and patterns[1] or "" }
end
dr.command = function(command, patterns, options)
  captures[#captures + 1] = command
  if command == "observe heavens" then
    return { reason = "match", pattern_index = 1, match = "Roundtime", lines = {
      "You observe the heavens.",
      "The following heavenly bodies are visible:",
      "The Heart is high in the sky.",
      "Katamba is below the horizon.",
      "Roundtime: 3 sec.",
    } }
  elseif command == "predict state all" then
    return { reason = "match", pattern_index = 1, match = "Roundtime", lines = {
      "You have no understanding of the celestial influences over lore.",
      "You have a complete understanding of the celestial influences over survival.",
      "You have no understanding of the celestial influences over future events.",
      "Roundtime: 2 sec.",
    } }
  end
  return { reason = "match", pattern_index = 1, match = "", lines = {} }
end

local training_command, training_capture = dr.activity_support.command, dr.command
local result = dr.activities.run("astrology", {})
assert(result.ok and result.status == "complete", tostring(result.status))
assert(result.mindstate == 32)
-- observe (Heart is the only visible body in range) -> ponder (predict
-- state all) -> predict from the full survival pool -> analyze.
local function count(list, wanted)
  local total = 0
  for _, command in ipairs(list) do if command == wanted then total = total + 1 end end
  return total
end
assert(count(captures, "observe heavens") == 1, "observe heavens once")
assert(count(commands, "observe Heart in heavens") == 1, "observe Heart once")
assert(count(commands, "observe Katamba in heavens") == 0, "Katamba is below the horizon")
assert(count(captures, "predict state all") == 1, "one pool check")
assert(count(commands, "align survival") == 1, "align on the full survival pool")
assert(count(commands, "align lore") == 0, "empty pools are not aligned")
assert(count(commands, "predict future") == 1, "predict future once")
assert(count(commands, "predict analyze") == 1, "predict analyze after the pass")
assert(watches["bad-search"] == nil, "watches are removed on exit")
-- Order: observe heavens, observe Heart, predict state, align, predict.
local order = {}
for _, command in ipairs(commands) do order[#order + 1] = command end
assert(order[1] == "observe Heart in heavens" and order[2] == "align survival"
       and order[3] == "predict future" and order[4] == "predict analyze",
       "command order: " .. table.concat(order, ", "))

-- The rtr path: cast Read the Ripples, observe each vision, perc mana once
-- a minute, store the telescope when the spell ends.
values.have_telescope = true
values.telescope_storage = { container = "backpack" }
-- The buff set comes from the Studio's Buff sets page, matched by name
-- ignoring case (the user typed "Astrology").
values["magic.buff_configuration"] = { sets = {
  default = { { name = "Piercing Gaze", mana = 19, recast = 3 } },
  Astrology = { { name = "Read the Ripples", use_auto_mana = false } },
} }
values["activities.astrology_training"] = { "rtr" }
commands, captures, blind = {}, {}, {}
astrology_mindstate = 20
local casts = {}
dr.combat_arcana.cast_spell = function(def) casts[#casts + 1] = def end
local rtr_polls = 0
dr.active_spells = function()
  rtr_polls = rtr_polls + 1
  if rtr_polls <= 3 then return { { name = "Read the Ripples", remaining = 10,
                                   line = "Read the Ripples  (10 roisaen)" } } end
  return {}
end
local vision_served = false
local real_get = dr.watch.get
dr.watch.get = function(name)
  if name == "astrology-rtr-vision" and not vision_served then
    vision_served = true
    return { reason = "match", captures = {
      "As your consciousness drifts amongst the currents of Fate, you see the Heart",
      "you see the Heart" } }
  end
  return real_get(name)
end
dr.activity_support.command = function(command, patterns)
  if patterns == nil then return blind_command(command) end
  commands[#commands + 1] = command
  if command == "center telescope on Heart" then
    return { reason = "match", pattern_index = 2, match = "You put your eye" }
  end
  return { reason = "match", pattern_index = 1, match = patterns and patterns[1] or "" }
end
dr.command = function(command, patterns, options)
  captures[#captures + 1] = command
  if command == "peer my telescope" then
    return { reason = "match", pattern_index = 1, match = "Roundtime: ", lines = {
      "You peer through your telescope.",
      "You learned something useful from your observation of the Heart.",
      "Roundtime: 5 sec.",
    } }
  end
  return { reason = "match", pattern_index = 1, match = "", lines = {} }
end

result = dr.activities.run("astrology", { argv = { "rtr" } })
assert(result.ok and result.status == "complete" and result.rtr == true,
       tostring(result.status))
assert(#casts == 1 and casts[1].name == "Read the Ripples" and casts[1].abbrev == "RtR",
       "Read the Ripples is cast through the DRCA path with its spell data")
assert(count(captures, "perc mana") == 1, "perc mana once")
assert(count(commands, "center telescope on Heart") == 1, "the vision centers the telescope on the Heart")
assert(count(captures, "peer my telescope") == 1, "one peer per vision")
assert(count(commands, "observe Heart in heavens") == 0, "telescope owners peer, never observe")
assert(held == nil, "telescope stored after the ripples run")
assert(count(commands, "predict future") == 0, "rtr does not predict")

-- Recast window (Draegoth 2026-09-16): the buff pass follows the combat
-- rule - a Fading buff (0 minutes) with recast 3 is cast, one at 10
-- roisaen is left alone - and the training loop re-checks before each
-- task, so a buff that runs out mid-run is recast instead of blinding
-- every later observation.
dr.activity_support.command, dr.command = training_command, training_capture
values["magic.buff_configuration"] = { sets = {
  Astrology = { { name = "Piercing Gaze", mana = 19, recast = 3 },
                { name = "Clear Vision", mana = 22, recast = 3 } },
} }
values["activities.astrology_training"] = { "observe" }
values.have_telescope = false
commands, captures, casts = {}, {}, {}
astrology_mindstate = 20
local pg_remaining = "Fading"
dr.active_spells = function()
  return { { name = "Piercing Gaze", line = "Piercing Gaze  (" .. pg_remaining .. ")" },
           { name = "Clear Vision", line = "Clear Vision  (10 roisaen)" } }
end
dr.combat_arcana.cast_spell = function(def)
  casts[#casts + 1] = def
  if def.name == "Piercing Gaze" then pg_remaining = "30 roisaen" end
end
result = dr.activities.run("astrology", {})
assert(result.ok and result.status == "complete", tostring(result.status))
assert(#casts == 1 and casts[1].name == "Piercing Gaze",
       "a Fading buff inside its recast window is cast once: "
       .. tostring(#casts) .. " cast(s), first " .. tostring(casts[1] and casts[1].name))
assert(count(commands, "observe Heart in heavens") == 1, "the observation still runs")

-- Both buffs comfortably active: no cast at all, hands never emptied.
commands, captures, casts = {}, {}, {}
astrology_mindstate = 20
pg_remaining = "20 roisaen"
result = dr.activities.run("astrology", {})
assert(result.ok and #casts == 0, "no buff inside its window: nothing cast")

-- The buff drops between tasks: the loop recasts before the next task.
commands, captures, casts = {}, {}, {}
astrology_mindstate = 20
values["activities.astrology_training"] = { "observe", "observe" }
pg_remaining = "20 roisaen"
local observed = 0
dr.activity_support.command = function(command, patterns)
  if patterns == nil then return blind_command(command) end
  if command == "observe Heart in heavens" then
    observed = observed + 1
    if observed == 1 then pg_remaining = "Fading" end  -- runs out after the first pass
  end
  if command == "predict future" then astrology_mindstate = 20 end  -- keep looping
  local reply = training_command(command, patterns)
  if command == "predict future" then astrology_mindstate = observed >= 2 and 32 or 20 end
  return reply
end
result = dr.activities.run("astrology", {})
assert(result.ok, tostring(result.status))
assert(#casts == 1 and casts[1].name == "Piercing Gaze",
       "the buff that dropped mid-run is recast once: " .. tostring(#casts))
dr.activity_support.command = training_command

-- The list lags the cast (Draegoth 2026-09-26 03:01): Piercing Gaze's
-- success line arrives before the game's refreshed spell list, and the
-- mid-run check 13 ms later read the old list (Clear Vision only) and cast
-- it again. The refreshed list lands only once the script waits.
commands, captures, casts = {}, {}, {}
astrology_mindstate = 20
values["activities.astrology_training"] = { "observe" }
values["magic.buff_configuration"] = { sets = {
  Astrology = { { name = "Piercing Gaze", mana = 19, recast = 1 },
                { name = "Clear Vision", mana = 22, recast = 1 } },
} }
local listed = { { name = "Clear Vision", line = "Clear Vision  (19 roisaen)" } }
local refreshed = nil
dr.active_spells = function() return listed end
dr.combat_arcana.cast_spell = function(def)
  casts[#casts + 1] = def
  refreshed = { { name = "Piercing Gaze", line = "Piercing Gaze  (17 roisaen)" },
                { name = "Clear Vision", line = "Clear Vision  (18 roisaen)" } }
  return true
end
local real_wait_ms = dr.wait_ms
dr.wait_ms = function()
  if refreshed then listed, refreshed = refreshed, nil end   -- the prompt lands
end
result = dr.activities.run("astrology", {})
assert(result.ok, tostring(result.status))
assert(#casts == 1 and casts[1].name == "Piercing Gaze",
       "a buff just cast is not cast again before the list shows it: "
       .. tostring(#casts) .. " cast(s)")

-- The mana wait ran 15 s and the pass cast with no second look while the
-- list already showed Piercing Gaze at 16 roisaen: judge again after it.
commands, captures, casts = {}, {}, {}
astrology_mindstate = 20
listed = { { name = "Clear Vision", line = "Clear Vision  (19 roisaen)" } }
refreshed = nil
local real_wait_for_resources = dr.spells.wait_for_resources
dr.spells.wait_for_resources = function()
  listed = { { name = "Piercing Gaze", line = "Piercing Gaze  (16 roisaen)" },
             { name = "Clear Vision", line = "Clear Vision  (18 roisaen)" } }
end
result = dr.activities.run("astrology", {})
dr.spells.wait_for_resources = real_wait_for_resources
dr.wait_ms = real_wait_ms
assert(result.ok, tostring(result.status))
assert(#casts == 0, "a buff the list shows after the mana wait is not cast: "
       .. tostring(#casts) .. " cast(s)")

-- Not a Moon Mage: refused loudly.
dr.char_info = function() return { guild = "Bard", circle = 30 } end
local ok, err = pcall(dr.activities.run, "astrology", {})
assert(not ok and string.find(tostring(err), "only for Moon Mages", 1, true),
       "a non-Moon-Mage must be refused: " .. tostring(err))

dr.log("astrology-behavior-probe: ok")
