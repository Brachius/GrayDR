-- Shared Performance/instrument behavior used by Performance and Athletics.
-- Observable command ordering and response handling follow current Lich
-- DRC.play_song?, clean_instrument, and tune_instrument.  GrayDR-native state,
-- item IDs, and response transactions replace Lich internals.

dr.performance = dr.performance or {}
local performance = dr.performance
local support = dr.activity_support

performance.songs = {
  "scales halt", "scales", "arpeggios halt", "arpeggios", "ditty halt",
  "ditty", "folk halt", "folk", "ballad halt", "ballad", "waltz halt",
  "waltz", "lullaby halt", "lullaby", "march halt", "march", "jig halt",
  "jig", "lament halt", "lament", "wedding halt", "wedding", "hymn halt",
  "hymn", "rumba halt", "rumba", "polka halt", "polka", "battle halt",
  "battle", "reel halt", "reel", "elegy halt", "elegy", "serenade halt",
  "serenade", "minuet halt", "minuet", "psalm halt", "psalm", "dirge halt",
  "dirge", "gavotte halt", "gavotte", "tango halt", "tango",
  "tarantella halt", "tarantella", "bolero halt", "bolero", "nocturne halt",
  "nocturne", "requiem halt", "requiem", "fantasia halt", "fantasia",
  "rondo halt", "rondo", "aria halt", "aria", "sonata halt", "sonata",
  "concerto halt", "concerto", "concerto masterful",
}

local function song_index(song)
  for index, candidate in ipairs(performance.songs) do
    if candidate == song then return index end
  end
  return 1
end

local function state_for(instrument)
  local state = dr.vars.get("performance_state")
  if type(state) ~= "table" or state.instrument ~= instrument then
    state = {
      instrument = instrument,
      song_index = 1,
      climbing_song_index = 1,
      climbing_song_offset = false,
    }
  end
  state.song_index = math.max(1, math.min(#performance.songs,
    tonumber(state.song_index) or 1))
  state.climbing_song_index = math.max(1, math.min(#performance.songs,
    tonumber(state.climbing_song_index) or 1))
  return state
end

local function save(state)
  local ok, why = dr.vars.set("performance_state", state)
  if ok ~= true then error("unable to save Performance song: "
                           .. tostring(why), 0) end
end

local function active_spell(name)
  for _, spell in ipairs(dr.active_spells()) do
    if spell.name == name then return true end
  end
  return false
end

function performance.stop()
  support.stop_playing()
end

local function instrument_in_hand(instrument)
  return dr.items.held(instrument, 0)
end

local function acquire_instrument(settings)
  local held = instrument_in_hand(settings.instrument)
  if held then return held end
  return dr.items.acquire({
    noun = settings.instrument,
    worn = settings.worn == true,
  })
end

local function restore_worn(settings, held)
  if settings.worn and held then
    local ok, why = dr.items.restore({ worn = true }, held.id)
    if not ok then error("could not wear " .. settings.instrument .. ": "
                         .. tostring(why), 0) end
  end
end

-- .gka in the middle of cleaning or tuning (user directive 2026-09-08):
-- the instrument is off and the cloth is in hand at that point, and every
-- stop/remove/wipe/wring/clean/tune command is a graceful checkpoint. Run
-- the body; if the graceful marker unwinds it, put the worn instrument
-- back on (if it is in hand) and return the cloth to its home, then let
-- the unwind continue. The checkpoint latch is already set by then, so
-- these restore commands run. The body's own return value passes through.
local function with_graceful_restore(settings, held_cloth, body)
  local ok, value = pcall(body)
  if ok then return value end
  if support.graceful_stop_error(value) then
    if settings.worn then
      local held = instrument_in_hand(settings.instrument)
      if held then restore_worn(settings, held) end
    end
    if held_cloth then dr.items.restore({}, held_cloth.id) end
  end
  error(value, 0)
end

function performance.clean(settings, skip_clean)
  if skip_clean then return true end
  if support.skill("Performance").rank < 20 then return true end

  -- Lich gets the cloth before stopping play or removing the instrument.
  local held_cloth, cloth_why = dr.items.acquire({ noun = settings.cloth })
  if not held_cloth then
    dr.log("[performance] You have no " .. settings.cloth
           .. "; not trying to clean the instrument: "
           .. tostring(cloth_why))
    return false
  end

  return with_graceful_restore(settings, held_cloth, function()
  performance.stop()
  local held_instrument, instrument_why = acquire_instrument(settings)
  if not held_instrument then
    dr.items.restore({}, held_cloth.id)
    dr.log("[performance] Could not retrieve " .. settings.instrument
           .. "; not trying to clean: " .. tostring(instrument_why))
    return false
  end

  -- Lich continues until the game says drying/cleaning is complete.  Retain a
  -- large fatal ceiling only as the user-approved Gray error boundary.
  local wipes = 0
  while true do
    wipes = wipes + 1
    local wipe = support.command("wipe my " .. settings.instrument
                                 .. " with my " .. settings.cloth, {
      "(?i)Roundtime", "(?i)not in need of drying",
      "(?i)^You should be sitting up"
    })
    if wipe.reason ~= "match" then error("instrument wiping failed", 0) end
    if wipe.pattern_index == 2 then break end
    if wipe.pattern_index == 3 then
      support.fix_standing()
    else
      dr.wait_ms(1000)
      dr.wait_roundtime()
      local wrings = 0
      while true do
        wrings = wrings + 1
        local wring = support.command("wring my " .. settings.cloth, {
          "(?i)You wring a dry", "(?i)You wring out"
        })
        if wring.reason ~= "match" then error("cloth wringing failed", 0) end
        if wring.pattern_index == 1 then break end
        dr.wait_ms(1000)
        dr.wait_roundtime()
      end
    end
  end

  local cleans = 0
  while true do
    cleans = cleans + 1
    local cleaned = support.command("clean my " .. settings.instrument
                                    .. " with my " .. settings.cloth, {
      "(?i)Roundtime", "(?i)not in need of cleaning"
    })
    if cleaned.reason ~= "match" then error("instrument cleaning failed", 0) end
    if cleaned.pattern_index == 2 then break end
    dr.wait_ms(1000)
    dr.wait_roundtime()
  end

  restore_worn(settings, held_instrument)
  dr.items.restore({}, held_cloth.id)
  return true
  end)
end

function performance.tune(settings, skip_tuning)
  if skip_tuning then return true end
  if support.skill("Performance").rank < 20 then return true end

  return with_graceful_restore(settings, nil, function()
  performance.stop()
  local held = instrument_in_hand(settings.instrument)
  if not held and not dr.items.hands_empty() then
    dr.log("[performance] Need two free hands. Not tuning now.")
    return false
  end
  local why
  if not held then held, why = acquire_instrument(settings) end
  if not held then
    dr.log("[performance] Could not retrieve " .. settings.instrument
           .. ". Not trying to tune: " .. tostring(why))
    return false
  end

  local adjustment = ""
  while true do
    local command = "tune my " .. settings.instrument
    if adjustment ~= "" then command = command .. " " .. adjustment end
    local result = support.command(command, {
      "(?i)^You should be sitting up",
      "(?i)After a moment, you .* flat",
      "(?i)After a moment, you .* sharp",
      "(?i)After a moment, you .* tune"
    })
    if result.reason ~= "match" then error("instrument tuning failed", 0) end
    if result.pattern_index == 4 then
      dr.wait_roundtime()
      dr.wait_ms(1000)
      restore_worn(settings, held)
      return true
    elseif result.pattern_index == 2 then
      adjustment = "sharp"
    elseif result.pattern_index == 3 then
      adjustment = "flat"
    else
      support.fix_standing()
      adjustment = ""
    end
  end
  end)
end

function performance.pick_climbing_song(rank)
  if rank <= 100 then return "lament" end
  if rank <= 250 then return "psalm" end
  if rank <= 350 then return "tarantella" end
  if rank <= 450 then return "rondo" end
  return "concerto masterful"
end

function performance.set_climbing_song(settings, song)
  local state = state_for(settings.instrument)
  state.climbing_song_index = song_index(song)
  save(state)
end

function performance.offset_climbing_song(settings, direction)
  local state = state_for(settings.instrument)
  state.climbing_song_offset = true
  state.climbing_song_index = math.max(1, math.min(#performance.songs,
    state.climbing_song_index + direction))
  save(state)
end

function performance.play_song(settings, options)
  options = options or {}
  local state = state_for(settings.instrument)
  if options.climbing and options.initial_climbing_song
      and not state.climbing_song_initialized then
    state.climbing_song_index = song_index(options.initial_climbing_song)
    state.climbing_song_initialized = true
    save(state)
  end

  while true do
    local index = options.climbing and state.climbing_song_index
      or state.song_index
    local song = performance.songs[index]
    local command = "play " .. song
    if settings.instrument and settings.instrument ~= "" then
      command = command .. " on my " .. settings.instrument
    end

    if active_spell("Eillie's Cry") then dr.command("release ecry") end
    local result = support.command(command, {
      "(?i)too damaged to play",
      "(?i)dirtiness may affect your performance",
      "(?i)slightest hint of difficulty|fumble slightly",
      "(?i)Your .+ is submerged in the water",
      "(?i)You begin a|You effortlessly begin|You begin some",
      "(?i)You struggle to begin",
      "(?i)already playing a song",
      "(?i)You cannot play",
      "(?i)Play on what instrument|right instrument",
      "(?i)now isn't the best time to be playing|find somewhere drier before trying to play|You should stop practicing",
      "(?i)^You really need to drain",
      "(?i)tuning is off, and may hinder your performance"
    })
    if result.reason ~= "match" then return false end

    if result.pattern_index == 1 then
      return false
    elseif result.pattern_index == 2 or result.pattern_index == 11 then
      if support.skill("Performance").rank < 20 or options.skip_clean then
        return true
      end
      if not performance.clean(settings, false) then return true end
    elseif result.pattern_index == 3 then
      save(state)
      return true
    elseif result.pattern_index == 4 or result.pattern_index == 10 then
      return false
    elseif result.pattern_index == 5 then
      if index >= #performance.songs
          or (options.climbing and state.climbing_song_offset) then
        save(state)
        return true
      end
      performance.stop()
      if options.climbing then state.climbing_song_index = index + 1
      else state.song_index = index + 1 end
      save(state)
    elseif result.pattern_index == 6 then
      if index == 1 or (options.climbing and state.climbing_song_offset) then
        save(state)
        return true
      end
      performance.stop()
      if options.climbing then state.climbing_song_index = 1
      else state.song_index = 1 end
      save(state)
    elseif result.pattern_index == 7 then
      performance.stop()
    elseif result.pattern_index == 8 then
      if settings.safe_room and settings.safe_room > 0 then
        support.walk(settings.safe_room, "the safe room for Performance")
      end
      return true
    elseif result.pattern_index == 9 then
      local held, why = dr.items.acquire({
        noun = settings.instrument,
        worn = false,
      })
      if not held then
        dr.log("[performance] Failed to get " .. settings.instrument
               .. ": " .. tostring(why))
        return false
      end
      if settings.worn then restore_worn(settings, held) end
    elseif result.pattern_index == 12 then
      if support.skill("Performance").rank < 20 or options.skip_tuning then
        return true
      end
      if not performance.tune(settings, false) then return true end
    end
  end
end
