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
-- rezz: replay of Tirax's by-hand rezz of Croflux (2026-09-25 log) through
-- the ported script, plus the branches rezz.lic has (no bodies, already
-- alive, soul not found, low Rejuvenation mana).
assert(dr.activities.exists("rezz"), "rezz is not registered")
assert(loadfile(dr.paths.scripts .. "/rezz.lua", "t"))
assert(loadfile(dr.paths.scripts .. "/activities/rezz.lua", "t"))

-- The registry knows the four spells by their real lines.
local spells = dr.spells
local function judged(name, line)
  local arms = spells.cast_arms_for(spells.lookup(name))
  for index, pattern in ipairs(arms.patterns) do
    if dr.match(pattern, line) then return arms:kind_of(index) end
  end
  return nil
end
assert(judged("Rejuvenation", "A thin orange nimbus surrounds Croflux for a brief moment.") == "success")
assert(judged("Rejuvenation", "A thin silver nimbus surrounds Croflux.") == "success")
assert(judged("Vigil", "A shaft of pure white light pools in your hands and streaks out toward Croflux.  You feel a conduit of magical energy form between yourself and Croflux's spirit.") == "success")
assert(judged("Resurrection", "A pale blue nimbus explodes outward, enshrouding your body like a ghostly blanket.  Slender tendrils of silver vapor slowly arise from the cloud and reach for your eyes like long spectral fingers.") == "success")
assert(judged("Soul Bonding", "Croflux is outlined by a silvery corona for a moment.") == "success")

dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.wait_prep = function() end
local projected = {}
dr.settings.get = function(id)
  if projected[id] ~= nil then return projected[id], nil end
  return nil, "unknown_setting"
end

-- Watches as rezz.lic's Flags: a line fed in marks every watch it matches.
local watches = {}
dr.watch.add = function(name, list)
  local patterns = {}
  for _, entry in ipairs(list) do patterns[#patterns + 1] = entry.pattern or entry end
  watches[name] = { patterns = patterns, matched = false }
  return true
end
dr.watch.remove = function(name) watches[name] = nil; return true end
dr.watch.reset = function(name) if watches[name] then watches[name].matched = false end; return true end
dr.watch.get = function(name)
  local watch = watches[name]
  if not watch then return nil end
  return { reason = watch.matched and "match" or "pending" }
end
local function feed(line)
  for _, watch in pairs(watches) do
    for _, pattern in ipairs(watch.patterns) do
      if dr.match(pattern, line) then watch.matched = true end
    end
  end
end

local function run_rezz(options)
  options = options or {}
  projected["activities.rezz"] = { rezz_mana = options.rezz_mana or 30,
                                   rejuv_mana = options.rejuv_mana or 40 }
  local commands, casts, logs = {}, {}, {}
  local rezz_up = false
  local rezz_polls_left = 3
  local infuses = 0
  dr.log = function(text) logs[#logs + 1] = tostring(text) end
  dr.char_info = function() return { observed = true, guild = options.guild or "Cleric" } end
  dr.vital = function() return options.mana or 100 end
  dr.state = function()
    return { room = { number = 2010109,
      players = options.alive and "Also here: Bouncer Croflux."
        or "Also here: the body of Bouncer Croflux who is lying down." } }
  end
  spells.active = function()
    if rezz_up then
      rezz_polls_left = rezz_polls_left - 1
      if rezz_polls_left < 0 then rezz_up = false end
    end
    return rezz_up and { Resurrection = 1000 } or {}
  end
  spells.harnessing_enabled = function() return false end
  spells.cast = function(def)
    casts[#casts + 1] = def.name .. ":" .. tostring(def.mana) .. ":" .. tostring(def.cast or "cast")
    if def.name == "Rejuvenation" then
      assert(def.cast == "cast Croflux", "Rejuvenation is cast at the name")
      -- the colour follows the mana (Tirax 2026-09-25): 40 is silver
      if def.mana >= 40 then feed("A thin silver nimbus surrounds Croflux.")
      else feed("A thin orange nimbus surrounds Croflux for a brief moment.") end
    elseif def.name == "Resurrection" then
      assert(def.cast == nil, "Resurrection is a plain cast (autocast)")
      rezz_up = true
    elseif def.name == "Soul Bonding" then
      assert(def.cast == "cast Croflux" and def.prep_time == 2, "Soul Bonding is cast fast at the name")
    elseif def.name == "Vigil" then
      assert(def.cast == "cast Croflux")
    end
    return true
  end
  dr.wait_input = function(pattern, timeout_ms)
    assert(timeout_ms == 3600000)
    return options.answer or "no"
  end
  dr.command = function(command) commands[#commands + 1] = command; return { reason = "prompt", lines = {} } end
  dr.activity_support.command = function(command, patterns)
    commands[#commands + 1] = command
    local function answer(index, line) feed(line); return { reason = "match", pattern_index = index, match = line } end
    if command == "look people" then
      if options.nobody then
        return answer(2, "You look around and notice that you're the only one in the area.")
      end
      return answer(1, "You take a moment to look for everybody in the area and see the body of Bouncer Croflux who is lying down and Kaieeigh.")
    elseif command == "perc Croflux" then
      if options.alive then
        return answer(1, "Croflux has seven favors with his god.")
      end
      feed("As you concentrate, a thin orange nimbus flickers into view around Croflux's head.")
      feed("His soul is not bound to his body.")
      feed(options.decaying and "His body will decay in less than a minute."
           or "His body will decay in less than a half hour.")
      return answer(1, "Croflux has seven favors with his god.")
    elseif string.sub(command, 1, 12) == "infuse rezz " then
      infuses = infuses + 1
      if options.never_found or infuses < 3 then
        return answer(1, "You sense a spirit nearby, but you are unable to make it out clearly.")
      end
      return answer(2, "You clearly sense the spirit of Croflux in the Void.")
    elseif command == "gesture Croflux" then
      if options.broken then return answer(2, "You cannot give the gift of life to a body that badly broken.") end
      return answer(1, "Roundtime: 2 sec.")
    elseif command == "release rezz" then
      rezz_up = false
      return answer(1, "The supernatural sight granted to you fades, returning your vision to normal.")
    elseif string.sub(command, 1, 8) == "whisper " then
      return answer(1, "You whisper to Croflux.")
    end
    error("unexpected rezz command: " .. command)
  end
  local ok, result = pcall(dr.activities.run, "rezz", { argv = options.argv or {} })
  return { ok = ok, result = result, commands = commands, casts = casts, logs = logs, infuses = infuses }
end

-- 1. The replay: look people, perc, rejuv to silver, rezz, three infuses,
--    soul bonding, rejuv, gesture. 30 mana per infuse at full mana.
local run = run_rezz({})
assert(run.ok, tostring(run.result))
assert(run.result.ok and run.result.status == "complete" and run.result.raised[1] == "Croflux",
       tostring(run.result.status) .. ": " .. tostring(run.result.error))
assert(run.commands[1] == "look people" and run.commands[2] == "perc Croflux", table.concat(run.commands, " | "))
assert(table.concat(run.casts, " | ") ==
  "Rejuvenation:40:cast Croflux | Resurrection:30:cast | Soul Bonding:3:cast Croflux | Rejuvenation:40:cast Croflux",
  table.concat(run.casts, " | "))
assert(run.infuses == 3 and run.result.infused == 90, "infused " .. tostring(run.result.infused))
assert(run.commands[#run.commands] == "gesture Croflux", table.concat(run.commands, " | "))
for _, command in ipairs(run.commands) do
  assert(command ~= "cast", "no bare cast is ever sent")
end

-- 2. A named target: no look people, the name is taken from the room line.
run = run_rezz({ argv = { "crof" } })
assert(run.ok and run.result.raised[1] == "Croflux", tostring(run.result))
assert(run.commands[1] == "perc Croflux", table.concat(run.commands, " | "))

-- 3. Decaying body: Vigil before the Rejuvenation.
run = run_rezz({ decaying = true })
assert(run.ok and run.casts[1] == "Vigil:20:cast Croflux", table.concat(run.casts, " | "))

-- 4. Low mana on the caster: the infuse amount is cut (rezz.lic infuse_amount).
run = run_rezz({ mana = 50 })
assert(run.ok and run.result.infused == 30, "a third of 30 per infuse at 50% mana: " .. tostring(run.result.infused))

-- 5. Soul never found: after 15 infuses the question is asked; "no" releases
--    the spell, whispers the player and stops with nobody raised.
run = run_rezz({ never_found = true, answer = "no" })
assert(run.ok and run.result.status == "complete" and #run.result.raised == 0, tostring(run.result.status))
assert(run.infuses == 15, "infuses " .. run.infuses)
local released, whispered = false, false
for _, command in ipairs(run.commands) do
  if command == "release rezz" then released = true end
  if string.sub(command, 1, 16) == "whisper Croflux " then whispered = true end
end
assert(released and whispered, table.concat(run.commands, " | "))

-- 6. Already alive: perc shows no soul line; nothing is cast.
run = run_rezz({ alive = true, argv = { "Croflux" } })
assert(run.ok and #run.casts == 0 and #run.result.raised == 0, table.concat(run.casts, " | "))
assert(run.logs[#run.logs] == "[rezz] *** Croflux is already alive, dumbass! ***", tostring(run.logs[#run.logs]))

-- 7. No bodies.
run = run_rezz({ nobody = true })
assert(run.ok and run.result.status == "no_bodies")

-- 8. Rejuvenation mana too low to reach silver: a loud stop naming the field.
run = run_rezz({ rejuv_mana = 5 })
assert(not run.ok and string.find(tostring(run.result), "Raise the Rejuvenation mana", 1, true), tostring(run.result))

-- 9. Body too broken: the say goes out and nobody is raised.
run = run_rezz({ broken = true })
assert(run.ok and #run.result.raised == 0 and run.commands[#run.commands] == "'Croflux still needs healing.",
       table.concat(run.commands, " | "))

-- 10. Not a cleric.
run = run_rezz({ guild = "Empath" })
assert(run.ok and run.result.ok == false and run.result.status == "not_a_cleric")

dr.log("rezz-behavior-probe: ok")
