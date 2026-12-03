-- dr.moons -- the CORE of Lich's moonwatch.lic v4.5.4 (Bresenham moons +
-- empirical sun table), ported 2026-09-13 as an on-demand service.
--
-- What is ported, faithfully and with Lich's constant names/values:
--   DRTime   (DR calendar from real time, sun day-of-year tables + the
--             cosine fallback, time_of_day, season, names)
--   Moons    (60-second tick prediction with the OLS fractional periods
--             and epochs: visible, timer, sky position t, pretty string)
--   MoonwatchOffsetManager (per-character offsets, tick-aware correction
--             from observed rise/set lines, auto-reset thresholds)
--   the game-event patterns the offset manager consumes.
--
-- NOT ported (deliberately): the status window / UserVars refresh loop,
-- CSV logging, the `moon` alias, auto-observe, the ServerResetTracker,
-- the instance notice, and the LUNAR PHASE model (Moons.phase,
-- OBSERVED_PHASE_MAP, the observe-response patterns). Phase is model-only
-- in Lich and nothing here consumes it; the `pretty` string therefore
-- lacks Lich's trailing "(phase)" suffix.
--
-- Design (GrayDR-native, not a background script): nothing runs while
-- idle. Every value is computed from the clock when a consumer calls
-- moons() / visible() / sun() / calendar(). Clock = os.time() (the
-- engine keeps os.time; only os.execute/os.exit are removed). Lich used
-- XMLData.server_time (the game's clock); the local clock's skew from
-- it is absorbed by the same self-correcting offsets.
--
-- Self-correction: on the first consumer call the rise/set/sun patterns
-- are registered as response watches (dr.watch). Each consumer call first
-- drains them and feeds a matched event to the offset manager exactly as
-- Lich's main loop does. dr.watch results carry no timestamp, so the
-- event time is approximated by the drain time (now). Lich's tick check
-- tolerates +/- TICK_DURATION/2, so a correction is applied only when the
-- event is known to that precision -- i.e. when the previous drain was
-- no more than TICK_DURATION/2 ago; otherwise the sighting is logged and
-- dropped rather than mis-correcting the offset by the unknown delay
-- (dr.moons.event_time_tolerance_seconds; see drain()).
--
-- Contract consumed by lib/62-moonmage.lua, 63-combat-state.lua and
-- 64-combat-processes.lua:
--   dr.moons.moons()   -> { katamba = {visible, timer, timer_seconds, t,
--                            pretty, short}, xibar = ..., yavash = ...,
--                            visible = {names}, running = true }
--   dr.moons.visible() -> array of lowercase moon names currently up
--   dr.moons.sun()     -> { day, night, visible, timer, timer_seconds,
--                            season, time_of_day, pretty, short, running }
--   dr.moons.calendar()-> { year, month, day, day_of_year, anlas, rois,
--                            season, time_of_day, year_name, month_name,
--                            anlas_name, date_string, running }
-- Test hooks: dr.moons._clock (function returning epoch seconds),
-- dr.moons._watch (table with add/get/reset overriding dr.watch),
-- dr.moons._set_offsets(table), dr.moons.reset_offsets().
--
-- Footprint: two 400-entry integer arrays (~13 KB) plus a few small
-- tables and closures -- about 20 KB per Lua state, no per-tick work.
-- The four watches cost the engine four regex evaluations per ingested
-- line per script state.
--
-- Lua patterns are disabled by the engine: only plain string.find /
-- string.sub and dr.match / dr.captures (PCRE) are used here.

dr.moons = dr.moons or {}
local moons = dr.moons

---------------------------------------------------------------------------
-- Game event patterns (moonwatch.lic "CONSTANTS: Game Event Patterns").
---------------------------------------------------------------------------

-- @example "Katamba sets behind the distant hills"
local MOON_SET_PATTERN = "(?i)^(?<moon>Katamba|Xibar|Yavash) sets"
-- @example "Katamba slowly rises above the horizon"
local MOON_RISE_PATTERN = "(?i)^(?<moon>Katamba|Xibar|Yavash) slowly rises"

-- Sun rise event patterns - multiple variations exist in-game
local SUN_RISE_PATTERNS = {
  "heralding another fine day",
  "rises to create the new day",
  "as the sun rises, hidden",
  "as the sun rises behind it",
  "faintest hint of the rising sun",
  "The rising sun slowly",
  "Night slowly turns into day as the horizon",
}

-- Sun set event patterns - multiple variations exist in-game
local SUN_SET_PATTERNS = {
  "The sun sinks below the horizon",
  "night slowly drapes its starry banner",
  "sun slowly sinks behind the scattered clouds and vanishes",
  "grey light fades into a heavy mantle of black",
}

-- Regexp.union equivalents (no metacharacters in any member).
local SUN_RISE_COMBINED_PATTERN = table.concat(SUN_RISE_PATTERNS, "|")
local SUN_SET_COMBINED_PATTERN = table.concat(SUN_SET_PATTERNS, "|")

moons.patterns = {
  MOON_SET_PATTERN = MOON_SET_PATTERN,
  MOON_RISE_PATTERN = MOON_RISE_PATTERN,
  SUN_RISE_PATTERNS = SUN_RISE_PATTERNS,
  SUN_SET_PATTERNS = SUN_SET_PATTERNS,
  SUN_RISE_COMBINED_PATTERN = SUN_RISE_COMBINED_PATTERN,
  SUN_SET_COMBINED_PATTERN = SUN_SET_COMBINED_PATTERN,
}

---------------------------------------------------------------------------
-- Number helpers (Ruby semantics where they differ from Lua's).
---------------------------------------------------------------------------

-- Integer#/ and Integer#% in Ruby floor toward -inf, like Lua's // and %.
-- Float#round (no digits) rounds half away from zero.
local function ruby_round(value)
  if value >= 0 then return math.floor(value + 0.5) end
  return -math.floor(-value + 0.5)
end

-- Float#round(3), half away from zero (values here are 0..1).
local function round3(value)
  return math.floor(value * 1000 + 0.5) / 1000
end

local function to_int(value)
  return math.floor(tonumber(value) or 0)
end

---------------------------------------------------------------------------
-- MODULE: DRTime - DragonRealms Calendar and Time Calculations
---------------------------------------------------------------------------
-- 60 real seconds = 1 rois; 30 rois = 1 anlas; 12 anlas = 1 DR day;
-- 40 days = 1 month; 10 months = 1 year (400 days, 21600 s per day).

local SECONDS_PER_ROIS = 60
local SECONDS_PER_ANLAS = SECONDS_PER_ROIS * 30      -- 1800
local SECONDS_PER_DAY = SECONDS_PER_ANLAS * 12       -- 21600
local DAYS_PER_MONTH = 40
local MONTHS_PER_YEAR = 10
local DAYS_PER_YEAR = DAYS_PER_MONTH * MONTHS_PER_YEAR -- 400

-- Reference Unix timestamp when the DR calendar was calibrated
-- (recalibrated 2026-03-12 from 82 sun events + 2 in-game TIME readings).
local CALENDAR_EPOCH = 1688607948
-- DR year at the calibration epoch.
local CALIBRATION_YEAR = 446

-- Cosine fallback constants (only for a day the tables do not cover).
local SUN_RISE_BASE_ROIS = 90
local SUN_RISE_AMPLITUDE_ROIS = 29.51
local ROIS_PER_DAY = SECONDS_PER_DAY // SECONDS_PER_ROIS -- 360

-- Empirical sun lookup tables: sunrise/sunset rois indexed by day_of_year
-- (0-399; Lua index = day + 1). Copied byte-for-byte from moonwatch.lic
-- v4.5.4 (SUN_RISE_ROIS_TABLE / SUN_SET_ROIS_TABLE).
local SUN_RISE_ROIS_TABLE = {
  120, 119, 119, 119, 119, 119, 119, 119, 119, 119, 119, 119, 119, 119, 119, 119, 118, 118, 118, 118,  -- day 0
  118, 118, 118, 118, 117, 117, 117, 116, 115, 115, 115, 115, 115, 114, 114, 114, 114, 113, 113, 113,  -- day 20
  113, 112, 112, 112, 111, 111, 111, 110, 110, 110, 110, 109, 109, 109, 108, 108, 107, 107, 107, 106,  -- day 40
  106, 106, 105, 105, 104, 104, 104, 103, 103, 102, 102, 102, 101, 101, 100, 100, 99, 99, 98, 98,  -- day 60
  98, 97, 97, 96, 96, 95, 95, 94, 94, 93, 93, 94, 93, 93, 92, 92, 91, 91, 90, 90,  -- day 80
  90, 90, 89, 89, 88, 88, 87, 87, 86, 86, 86, 85, 85, 84, 84, 83, 83, 82, 82, 81,  -- day 100
  81, 81, 80, 80, 80, 79, 78, 78, 77, 77, 77, 76, 76, 75, 75, 75, 74, 74, 73, 73,  -- day 120
  73, 72, 72, 72, 71, 71, 70, 70, 70, 69, 69, 69, 69, 68, 68, 68, 67, 67, 67, 66,  -- day 140
  66, 66, 66, 65, 65, 65, 65, 65, 64, 64, 64, 64, 63, 63, 63, 63, 62, 62, 62, 62,  -- day 160
  62, 62, 62, 62, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 60,  -- day 180
  60, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 61, 62, 62, 62, 62,  -- day 200
  62, 62, 62, 62, 63, 63, 63, 63, 64, 64, 64, 64, 64, 65, 65, 65, 65, 66, 66, 66,  -- day 220
  66, 67, 67, 67, 68, 68, 68, 69, 69, 69, 69, 70, 70, 70, 71, 71, 72, 72, 72, 73,  -- day 240
  73, 73, 74, 74, 75, 75, 75, 76, 76, 77, 77, 77, 78, 78, 79, 79, 80, 80, 81, 81,  -- day 260
  81, 82, 82, 83, 83, 84, 84, 85, 85, 86, 86, 86, 87, 87, 88, 88, 89, 89, 90, 90,  -- day 280
  90, 90, 91, 91, 92, 92, 93, 93, 94, 94, 94, 95, 95, 96, 96, 97, 97, 98, 98, 99,  -- day 300
  99, 99, 100, 100, 101, 101, 102, 102, 103, 103, 103, 104, 104, 105, 105, 105, 106, 106, 107, 107,  -- day 320
  107, 108, 108, 108, 109, 109, 110, 110, 110, 111, 111, 111, 111, 112, 112, 112, 113, 113, 113, 114,  -- day 340
  114, 114, 114, 115, 115, 115, 116, 116, 116, 116, 116, 116, 117, 117, 117, 117, 118, 118, 118, 118,  -- day 360
  118, 118, 118, 118, 119, 119, 119, 119, 119, 119, 119, 119, 119, 119, 119, 119, 119, 119, 119, 120,  -- day 380
}
local SUN_SET_ROIS_TABLE = {
  240, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 242, 242, 242, 242,  -- day 0
  242, 242, 242, 242, 243, 243, 243, 242, 243, 243, 243, 243, 243, 244, 244, 244, 244, 245, 245, 245,  -- day 20
  245, 246, 246, 246, 247, 247, 247, 248, 248, 248, 248, 249, 249, 249, 250, 250, 251, 251, 251, 252,  -- day 40
  252, 252, 253, 253, 254, 254, 254, 255, 255, 256, 256, 256, 257, 257, 258, 258, 259, 259, 260, 260,  -- day 60
  260, 261, 261, 262, 262, 263, 263, 264, 264, 265, 265, 266, 267, 267, 268, 268, 269, 269, 270, 270,  -- day 80
  270, 270, 271, 271, 272, 272, 273, 273, 274, 274, 274, 275, 275, 276, 276, 277, 277, 278, 278, 279,  -- day 100
  279, 279, 280, 280, 281, 281, 282, 282, 283, 283, 283, 284, 284, 285, 285, 285, 286, 286, 287, 287,  -- day 120
  287, 288, 288, 288, 289, 289, 290, 290, 290, 291, 291, 291, 291, 292, 292, 292, 293, 293, 293, 294,  -- day 140
  294, 294, 294, 295, 295, 295, 296, 296, 296, 296, 296, 296, 297, 297, 297, 297, 298, 298, 298, 298,  -- day 160
  298, 298, 298, 298, 299, 299, 299, 299, 299, 299, 299, 299, 299, 299, 299, 299, 299, 299, 299, 300,  -- day 180
  300, 299, 299, 299, 299, 299, 299, 299, 299, 299, 299, 299, 299, 299, 299, 299, 298, 298, 298, 298,  -- day 200
  298, 298, 298, 298, 297, 297, 297, 297, 296, 296, 296, 296, 296, 295, 295, 295, 295, 294, 294, 294,  -- day 220
  294, 293, 293, 293, 292, 292, 292, 291, 291, 291, 291, 290, 290, 290, 289, 289, 288, 288, 288, 287,  -- day 240
  287, 287, 286, 286, 285, 285, 285, 284, 284, 283, 283, 283, 282, 282, 281, 281, 280, 280, 279, 279,  -- day 260
  279, 278, 278, 277, 277, 276, 276, 275, 275, 274, 274, 274, 273, 273, 272, 272, 271, 271, 270, 270,  -- day 280
  270, 270, 269, 269, 268, 268, 267, 267, 266, 266, 266, 265, 265, 264, 264, 263, 263, 262, 262, 261,  -- day 300
  261, 261, 260, 260, 259, 259, 258, 258, 257, 257, 257, 256, 256, 255, 255, 255, 254, 254, 253, 253,  -- day 320
  253, 252, 252, 252, 251, 251, 250, 250, 250, 249, 249, 249, 249, 248, 248, 248, 247, 247, 247, 246,  -- day 340
  246, 246, 246, 245, 245, 245, 245, 244, 244, 244, 244, 244, 243, 243, 243, 243, 242, 242, 242, 242,  -- day 360
  242, 242, 242, 242, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 241, 240,  -- day 380
}

-- Names of the 12 DR hours (anlas), index = anlas + 1 (anlas 0 = midnight).
local ANLAS_NAMES = {
  "Anduwen", "Starwatch", "Asketi's Hunt", "Berengaria's Touch",
  "Hodierna's Blessing", "Peri'el's Watch", "Dergati's Bane",
  "Firulf's Flame", "Tamsine's Toil", "Meraud's Cloak", "Phelim's Vigil",
  "Revelfae",
}

-- Names of the 10 DR months, index = month (1-10).
local MONTH_NAMES = {
  "Akroeg the Ram", "Ka'len the Sea Drake", "Lirisa the Archer",
  "Shorka the Cobra", "Uthmor the Giant", "Arhat the Fire Lion",
  "Moliko the Balance", "Skullcleaver the Dwarven Axe",
  "Dolefaren the Brigantine", "Nissa the Maiden",
}

-- Names of years in the 7-year cycle, index = cycle position (1-7).
local YEAR_NAMES = {
  "Year of the Bronze Wyvern", "Year of the Golden Panther",
  "Year of the Amber Phoenix", "Year of the Iron Toad",
  "Year of the Emerald Dolphin", "Year of the Crystal Snow Hare",
  "Year of the Silver Unicorn",
}

local drtime = {}
moons.drtime = drtime

drtime.SECONDS_PER_ROIS = SECONDS_PER_ROIS
drtime.SECONDS_PER_ANLAS = SECONDS_PER_ANLAS
drtime.SECONDS_PER_DAY = SECONDS_PER_DAY
drtime.DAYS_PER_MONTH = DAYS_PER_MONTH
drtime.MONTHS_PER_YEAR = MONTHS_PER_YEAR
drtime.DAYS_PER_YEAR = DAYS_PER_YEAR
drtime.CALENDAR_EPOCH = CALENDAR_EPOCH
drtime.CALIBRATION_YEAR = CALIBRATION_YEAR
drtime.SUN_RISE_BASE_ROIS = SUN_RISE_BASE_ROIS
drtime.SUN_RISE_AMPLITUDE_ROIS = SUN_RISE_AMPLITUDE_ROIS
drtime.ROIS_PER_DAY = ROIS_PER_DAY
drtime.SUN_RISE_ROIS_TABLE = SUN_RISE_ROIS_TABLE
drtime.SUN_SET_ROIS_TABLE = SUN_SET_ROIS_TABLE
drtime.ANLAS_NAMES = ANLAS_NAMES
drtime.MONTH_NAMES = MONTH_NAMES
drtime.YEAR_NAMES = YEAR_NAMES

-- Sunrise/sunset seconds-into-day for a day of the DR year (0-399) from
-- the empirical tables; cosine fallback for any day outside them.
function drtime.sun_times_for_day(day_of_year)
  local in_range = math.type(day_of_year) == "integer"
    and day_of_year >= 0 and day_of_year < DAYS_PER_YEAR
  local rise_rois = in_range and SUN_RISE_ROIS_TABLE[day_of_year + 1] or nil
  local set_rois = in_range and SUN_SET_ROIS_TABLE[day_of_year + 1] or nil

  if rise_rois == nil or set_rois == nil then
    local theta = 2 * math.pi * day_of_year / DAYS_PER_YEAR
    rise_rois = ruby_round(SUN_RISE_BASE_ROIS
                           + SUN_RISE_AMPLITUDE_ROIS * math.cos(theta))
    set_rois = ROIS_PER_DAY - rise_rois
  end

  return { rise = rise_rois * SECONDS_PER_ROIS, set = set_rois * SECONDS_PER_ROIS }
end

-- Complete DR date from a Unix timestamp (+ correction offset in seconds).
function drtime.calculate_date(game_time, offset)
  local total_seconds = to_int(game_time) + to_int(offset) - CALENDAR_EPOCH
  local seconds_per_year = SECONDS_PER_DAY * DAYS_PER_YEAR -- 8,640,000

  local years_elapsed = total_seconds // seconds_per_year
  local remainder = total_seconds % seconds_per_year

  local day_of_year = remainder // SECONDS_PER_DAY      -- 0-399
  local seconds_in_day = remainder % SECONDS_PER_DAY    -- 0-21599

  local month = day_of_year // DAYS_PER_MONTH + 1       -- 1-10
  local day = day_of_year % DAYS_PER_MONTH + 1          -- 1-40

  local anlas = seconds_in_day // SECONDS_PER_ANLAS     -- 0-11
  local rois = (seconds_in_day % SECONDS_PER_ANLAS) // SECONDS_PER_ROIS -- 0-29

  return {
    year = CALIBRATION_YEAR + years_elapsed,
    month = month,
    day = day,
    day_of_year = day_of_year,
    anlas = anlas,
    rois = rois,
    seconds_in_day = seconds_in_day,
  }
end

function drtime.season(day_of_year)
  if day_of_year < 50 then return "winter" end
  if day_of_year < 150 then return "spring" end
  if day_of_year < 250 then return "summer" end
  if day_of_year < 350 then return "fall" end
  return "winter" -- days 350-399 wrap to winter
end

-- Natural-language time period. Ruby integer division throughout.
function drtime.time_of_day(seconds_in_day, day_of_year)
  local sun = drtime.sun_times_for_day(day_of_year)
  local rise = sun.rise
  local set = sun.set

  local day_length = set - rise
  local night_length = SECONDS_PER_DAY - day_length

  if seconds_in_day < rise - (night_length // 8) then
    return "night"
  elseif seconds_in_day < rise then
    return "approaching sunrise"
  elseif seconds_in_day < rise + (night_length // 8) then
    return "dawn"
  elseif seconds_in_day < (10800 - day_length // 4) then
    return "early morning"
  elseif seconds_in_day < (10800 - day_length // 8) then
    return "mid-morning"
  elseif seconds_in_day < 10800 then
    return "late morning"
  elseif seconds_in_day < (10800 + day_length // 8) then
    return "midday"
  elseif seconds_in_day < (10800 + day_length // 4) then
    return "early afternoon"
  elseif seconds_in_day < set - (day_length // 8) then
    return "mid-afternoon"
  elseif seconds_in_day < set - (day_length // 9) then
    return "late afternoon"
  elseif seconds_in_day < set then
    return "dusk"
  elseif seconds_in_day < set + (night_length // 9) then
    return "sunset"
  elseif seconds_in_day < (SECONDS_PER_DAY - night_length // 4) then
    return "early evening"
  elseif seconds_in_day < (SECONDS_PER_DAY - night_length // 8) then
    return "evening"
  else
    return "late evening"
  end
end

-- Sun visibility and seconds until the next sun event.
function drtime.calculate_sun_position(game_time, offset)
  local date = drtime.calculate_date(game_time, offset)
  local sun = drtime.sun_times_for_day(date.day_of_year)
  local seconds_in_day = date.seconds_in_day

  if seconds_in_day >= sun.rise and seconds_in_day < sun.set then
    return { visible = true, seconds = sun.set - seconds_in_day, event = "set" }
  elseif seconds_in_day < sun.rise then
    return { visible = false, seconds = sun.rise - seconds_in_day, event = "rise" }
  else
    local tomorrow_day = (date.day_of_year + 1) % DAYS_PER_YEAR
    local tomorrow_sun = drtime.sun_times_for_day(tomorrow_day)
    local seconds_until_midnight = SECONDS_PER_DAY - seconds_in_day
    return { visible = false, seconds = seconds_until_midnight + tomorrow_sun.rise,
             event = "rise" }
  end
end

function drtime.year_name(year)
  local cycle_position = year % 7
  if cycle_position == 0 then cycle_position = 7 end
  return YEAR_NAMES[cycle_position]
end

function drtime.anlas_name(anlas)
  return ANLAS_NAMES[anlas + 1] or "Unknown"
end

function drtime.month_name(month)
  return MONTH_NAMES[month] or "Unknown"
end

---------------------------------------------------------------------------
-- MODULE: Moons - Moon Position Calculations (Bresenham tick prediction)
---------------------------------------------------------------------------
-- The game fires moon events on 60 s server ticks; cycle is the OLS-fit
-- fractional period (the game's true period), epoch the OLS intercept (a
-- real rise), visible the observed rise-to-set duration.

local CONSTANTS = {
  katamba = {
    epoch = 1771558850,   -- OLS intercept (rise anchor)
    cycle = 21088.611,    -- OLS slope; integer 21089 drifted +0.39s/cycle
    visible = 10602,      -- Observed 10560/10620, mean ~10603
  },
  xibar = {
    epoch = 1771560044,   -- OLS intercept (rise anchor)
    cycle = 20848.143,    -- OLS slope; integer was 20848
    visible = 10482,      -- Observed 10440/10500, mean ~10482
  },
  yavash = {
    epoch = 1771555118,   -- OLS intercept (rise anchor)
    cycle = 21129.564,    -- OLS slope; integer 21130 drifted -0.44s/cycle
    visible = 10624,      -- Observed 10620/10680, mean ~10623
  },
}

local MOON_NAMES = { "katamba", "xibar", "yavash" }

-- Game server tick duration in seconds.
local TICK_DURATION = 60

local model = {}
moons.model = model
model.CONSTANTS = CONSTANTS
model.MOON_NAMES = MOON_NAMES
model.TICK_DURATION = TICK_DURATION
moons.CONSTANTS = CONSTANTS
moons.MOON_NAMES = MOON_NAMES

-- Nearest multiple of TICK_DURATION to an unquantized event time.
function model.nearest_tick(true_time)
  return math.floor((true_time + TICK_DURATION / 2) / TICK_DURATION) * TICK_DURATION
end

-- Moon visibility, seconds to the next (tick-quantized) event, and the
-- fractional progress t across the current arc.
function model.calculate_position(moon, game_time, offset)
  local constants = CONSTANTS[moon]
  if constants == nil then error("dr.moons: unknown moon " .. tostring(moon), 0) end
  game_time = to_int(game_time)
  offset = to_int(offset)

  local e_eff = constants.epoch - offset
  local elapsed = game_time - e_eff
  local n = math.floor(elapsed / constants.cycle) -- floor: cycle is fractional
  local position = elapsed % constants.cycle

  local is_visible = position < constants.visible

  local segment_len = is_visible and constants.visible
                                  or (constants.cycle - constants.visible)
  local segment_pos = is_visible and position or (position - constants.visible)
  local t = segment_len > 0 and (segment_pos / segment_len) or 0.0
  if t < 0.0 then t = 0.0 elseif t > 1.0 then t = 1.0 end
  t = round3(t)

  if is_visible then
    local true_set = e_eff + n * constants.cycle + constants.visible
    local tick_set = model.nearest_tick(true_set)
    local seconds = math.max(tick_set - game_time, 0)
    return { visible = true, seconds = seconds, event = "set", t = t }
  else
    local true_rise = e_eff + (n + 1) * constants.cycle
    local tick_rise = model.nearest_tick(true_rise)
    local seconds = math.max(tick_rise - game_time, 0)
    return { visible = false, seconds = seconds, event = "rise", t = t }
  end
end

-- "2h 0m" / "2m 30s" / "45s"
function model.format_duration(seconds)
  local hours = seconds // 3600
  local mins = (seconds % 3600) // 60
  local secs = seconds % 60
  if hours > 0 then return hours .. "h " .. mins .. "m" end
  if mins > 0 then return mins .. "m " .. secs .. "s" end
  return secs .. "s"
end

-- Lunar phase (Moons.phase / OBSERVED_PHASE_MAP) is NOT ported: model-only
-- in Lich, no consumer here reads it.

---------------------------------------------------------------------------
-- Clock and persistence seams.
---------------------------------------------------------------------------

-- Test hook: dr.moons._clock = function() return fixed_epoch end
function moons.now()
  local clock = moons._clock
  if clock ~= nil then return to_int(clock()) end
  return to_int(os.time())
end

-- Per-character persistence: one JSON document holding all four offsets
-- (Lich: CharSettings['<moon>_offset'] / ['sun_offset']).
local OFFSETS_KEY = "moonwatch_offsets"

local function persistence_unavailable(why)
  if moons._persistence_warned then return end
  moons._persistence_warned = true
  dr.log("moons: offsets are not persisted (" .. tostring(why) .. ")")
end

---------------------------------------------------------------------------
-- CLASS: MoonwatchOffsetManager - Offset Persistence and Correction
---------------------------------------------------------------------------

-- ~50% of a cycle / a day indicates an epoch mismatch: auto-reset.
local MOON_OFFSET_THRESHOLD = 10500
local SUN_OFFSET_THRESHOLD = 10800
moons.MOON_OFFSET_THRESHOLD = MOON_OFFSET_THRESHOLD
moons.SUN_OFFSET_THRESHOLD = SUN_OFFSET_THRESHOLD

local offsets = nil -- { katamba=, xibar=, yavash=, sun= } once loaded

local function load_offsets()
  if offsets ~= nil then return offsets end
  offsets = { katamba = 0, xibar = 0, yavash = 0, sun = 0 }
  if dr.vars == nil or dr.vars.get == nil then
    persistence_unavailable("dr.vars missing")
    return offsets
  end
  local stored, why = dr.vars.get(OFFSETS_KEY)
  if stored == nil and why ~= nil then
    persistence_unavailable(why)
    return offsets
  end
  if type(stored) == "table" then
    for key in pairs(offsets) do
      if stored[key] ~= nil then offsets[key] = to_int(stored[key]) end
    end
  end
  return offsets
end

local function persist_offsets()
  if dr.vars == nil or dr.vars.set == nil then
    persistence_unavailable("dr.vars missing")
    return
  end
  local saved, why = dr.vars.set(OFFSETS_KEY, {
    katamba = offsets.katamba, xibar = offsets.xibar, yavash = offsets.yavash,
    sun = offsets.sun,
  })
  if not saved then persistence_unavailable(why) end
end

function moons.moon_offset(moon)
  return load_offsets()[moon] or 0
end

function moons.sun_offset()
  return load_offsets().sun
end

-- Copy of the current offsets (Lich: offset_manager.moon_offsets + sun).
function moons.offsets()
  local current = load_offsets()
  return { katamba = current.katamba, xibar = current.xibar,
           yavash = current.yavash, sun = current.sun }
end

-- Test hook: replace the offsets without touching the store.
function moons._set_offsets(values)
  offsets = { katamba = 0, xibar = 0, yavash = 0, sun = 0 }
  for key in pairs(offsets) do
    if values and values[key] ~= nil then offsets[key] = to_int(values[key]) end
  end
end

-- Lich `;moonwatch reset`: all offsets to zero, persisted.
function moons.reset_offsets()
  offsets = { katamba = 0, xibar = 0, yavash = 0, sun = 0 }
  persist_offsets()
end

local function apply_moon_correction(moon, correction, reason)
  offsets[moon] = offsets[moon] + correction
  persist_offsets()
  dr.log("moons: " .. moon .. " " .. reason .. " corrected by "
         .. (correction >= 0 and "+" or "") .. tostring(correction)
         .. "s (total: " .. tostring(offsets[moon]) .. "s)")
end

local function check_moon_offset_threshold(moon)
  if math.abs(offsets[moon]) <= MOON_OFFSET_THRESHOLD then return end
  dr.log("moons: " .. moon .. " offset exceeded " .. MOON_OFFSET_THRESHOLD
         .. "s (" .. tostring(offsets[moon]) .. "s), auto-resetting to 0")
  offsets[moon] = 0
  persist_offsets()
end

local function apply_sun_correction(correction, reason)
  offsets.sun = offsets.sun + correction
  persist_offsets()
  dr.log("moons: sun " .. reason .. " corrected by "
         .. (correction >= 0 and "+" or "") .. tostring(correction)
         .. "s (total: " .. tostring(offsets.sun) .. "s)")
end

local function check_sun_offset_threshold()
  if math.abs(offsets.sun) <= SUN_OFFSET_THRESHOLD then return end
  dr.log("moons: sun offset exceeded " .. SUN_OFFSET_THRESHOLD .. "s ("
         .. tostring(offsets.sun) .. "s), auto-resetting to 0")
  offsets.sun = 0
  persist_offsets()
end

-- Rise event: position should be 0; set event: visible_duration.
local function calculate_moon_drift(is_rise, position, visible_duration)
  if is_rise then return position end
  return position - visible_duration
end

-- Tick-aware correction from an observed rise (observed_visible=true) or
-- set (false) at game_time (Unix seconds). Verbatim Lich logic.
function moons.correct_moon_offset(moon, observed_visible, game_time)
  local constants = CONSTANTS[moon]
  if constants == nil then error("dr.moons: unknown moon " .. tostring(moon), 0) end
  load_offsets()
  game_time = to_int(game_time)
  local current_offset = offsets[moon]

  local predicted = model.calculate_position(moon, game_time, current_offset)
  local position = (game_time + current_offset - constants.epoch) % constants.cycle

  if predicted.visible ~= observed_visible then
    -- Visibility mismatch: full correction (cold start, reset, large drift)
    apply_moon_correction(moon, predicted.seconds, "mismatch")
  else
    local e_eff = constants.epoch - current_offset
    local elapsed = game_time - e_eff
    local n = math.floor(elapsed / constants.cycle)

    local predicted_tick
    if observed_visible then
      predicted_tick = model.nearest_tick(e_eff + n * constants.cycle)
    else
      predicted_tick = model.nearest_tick(e_eff + n * constants.cycle
                                          + constants.visible)
    end

    local tick_error = math.abs(game_time - predicted_tick)
    if tick_error <= TICK_DURATION / 2 then
      -- Tick prediction correct: offset stays.
    else
      local drift = ruby_round(calculate_moon_drift(observed_visible, position,
                                                    constants.visible))
      if drift ~= 0 then apply_moon_correction(moon, -drift, "tick_realign") end
    end
  end

  check_moon_offset_threshold(moon)
end

-- Sun correction from an observed sunrise (true) / sunset (false).
function moons.correct_sun_offset(observed_visible, game_time)
  load_offsets()
  game_time = to_int(game_time)
  local predicted = drtime.calculate_sun_position(game_time, offsets.sun)
  local date = drtime.calculate_date(game_time, offsets.sun)
  local sun_times = drtime.sun_times_for_day(date.day_of_year)

  if predicted.visible ~= observed_visible then
    apply_sun_correction(predicted.seconds, "mismatch")
  else
    local expected_time = observed_visible and sun_times.rise or sun_times.set
    local drift = date.seconds_in_day - expected_time
    if drift ~= 0 then apply_sun_correction(-drift, "drift") end
  end

  check_sun_offset_threshold()
end

---------------------------------------------------------------------------
-- Observed events: response watches drained on demand.
---------------------------------------------------------------------------

local WATCHES = {
  { name = "moons-rise", pattern = MOON_RISE_PATTERN, kind = "moon", visible = true },
  { name = "moons-set", pattern = MOON_SET_PATTERN, kind = "moon", visible = false },
  { name = "moons-sun-rise", pattern = SUN_RISE_COMBINED_PATTERN, kind = "sun", visible = true },
  { name = "moons-sun-set", pattern = SUN_SET_COMBINED_PATTERN, kind = "sun", visible = false },
}

-- A sighting is applied only when its time is known to Lich's own tick
-- tolerance (TICK_DURATION / 2): the previous drain bounds how old the
-- line can be. Adjustable; not a game measurement.
moons.event_time_tolerance_seconds = TICK_DURATION / 2

local function watch_api()
  return moons._watch or dr.watch
end

local function add_watch(spec)
  local api = watch_api()
  if api == nil or api.add == nil then return false end
  local ok = pcall(api.add, spec.name, { { pattern = spec.pattern } })
  return ok
end

local last_drain = nil

local function moon_from_match(result)
  local captured = result.captures and result.captures[1]
  if type(captured) ~= "string" or captured == "" then
    local found = dr.captures(MOON_RISE_PATTERN, tostring(result.match or ""))
      or dr.captures(MOON_SET_PATTERN, tostring(result.match or ""))
    captured = found and found[2]
  end
  if type(captured) ~= "string" then return nil end
  return string.lower(captured)
end

-- Feed matched sightings to the offset manager, as Lich's main loop does
-- with each line. Event time := now (the drain time; see header).
function moons.drain()
  local api = watch_api()
  if api == nil or api.get == nil then return end
  local now = moons.now()
  local since = last_drain and (now - last_drain) or nil
  last_drain = now

  for _, spec in ipairs(WATCHES) do
    local result = api.get(spec.name)
    if result == nil then
      add_watch(spec) -- this Lua state has no such watch yet
    elseif result.reason == "match" then
      api.reset(spec.name)
      local label = spec.kind == "moon" and (moon_from_match(result) or "?")
                    or "sun"
      local event = label .. (spec.visible and " rise" or " set")
      -- Unknown (first drain), backwards (clock adjusted), or too old.
      if since == nil or since < 0 or since > moons.event_time_tolerance_seconds then
        dr.log("moons: " .. event .. " seen, but its time is only known to "
               .. tostring(since or "?") .. "s; correction skipped")
      elseif spec.kind == "sun" then
        moons.correct_sun_offset(spec.visible, now)
      elseif label ~= "?" then
        moons.correct_moon_offset(label, spec.visible, now)
      end
    elseif result.reason ~= "pending" then
      error("dr.moons watch " .. spec.name .. " failed: "
            .. tostring(result.reason) .. " " .. tostring(result.error), 0)
    end
  end
end

---------------------------------------------------------------------------
-- The consumer contract (MoonwatchUI.update_moon_vars /
-- update_sun_and_calendar_vars shapes, computed on demand).
---------------------------------------------------------------------------

function moons.moons()
  moons.drain()
  local game_time = moons.now()
  local out = { visible = {}, running = true }
  for _, moon in ipairs(MOON_NAMES) do
    local result = model.calculate_position(moon, game_time, moons.moon_offset(moon))
    local timer_minutes = result.seconds // 60
    local entry = {
      visible = result.visible,
      timer = timer_minutes,
      timer_seconds = result.seconds,
      t = result.t,
    }
    if result.visible then
      entry.pretty = moon .. " is up for " .. timer_minutes .. " minutes"
      entry.short = "[" .. string.sub(moon, 1, 1) .. "]+(" .. timer_minutes .. ")"
      out.visible[#out.visible + 1] = moon
    else
      entry.pretty = moon .. " will rise in " .. timer_minutes .. " minutes"
      entry.short = "[" .. string.sub(moon, 1, 1) .. "]-(" .. timer_minutes .. ")"
    end
    out[moon] = entry
  end
  return out
end

function moons.visible()
  return moons.moons().visible
end

function moons.sun()
  moons.drain()
  local game_time = moons.now()
  local sun_offset = moons.sun_offset()
  local sun_result = drtime.calculate_sun_position(game_time, sun_offset)
  local date = drtime.calculate_date(game_time, sun_offset)
  local season = drtime.season(date.day_of_year)
  local time_of_day = drtime.time_of_day(date.seconds_in_day, date.day_of_year)
  local timer_minutes = sun_result.seconds // 60

  local out = {
    day = sun_result.visible,
    night = not sun_result.visible,
    visible = sun_result.visible,
    timer = timer_minutes,
    timer_seconds = sun_result.seconds,
    season = season,
    time_of_day = time_of_day,
    running = true,
  }
  if sun_result.visible then
    out.pretty = "sun sets in " .. timer_minutes .. " minutes (" .. time_of_day .. ")"
    out.short = "[S]+(" .. timer_minutes .. ")"
  else
    out.pretty = "sun rises in " .. timer_minutes .. " minutes (" .. time_of_day .. ")"
    out.short = "[S]-(" .. timer_minutes .. ")"
  end
  return out
end

function moons.calendar()
  moons.drain()
  local game_time = moons.now()
  local sun_offset = moons.sun_offset()
  local date = drtime.calculate_date(game_time, sun_offset)
  local season = drtime.season(date.day_of_year)
  return {
    year = date.year,
    month = date.month,
    day = date.day,
    day_of_year = date.day_of_year,
    anlas = date.anlas,
    rois = date.rois,
    season = season,
    time_of_day = drtime.time_of_day(date.seconds_in_day, date.day_of_year),
    year_name = drtime.year_name(date.year),
    month_name = drtime.month_name(date.month),
    anlas_name = drtime.anlas_name(date.anlas),
    date_string = string.format("%03d-%02d-%02d %02d:%02d", date.year, date.month,
                                date.day, date.anlas, date.rois),
    running = true,
  }
end

moons.running = true

-- The sighting watches are registered by the first drain() (a consumer's
-- first call), never at load: every script state loads this library,
-- and a character that never asks about the sky must not pay four PCRE
-- evaluations per game line for it (Lich only ran moonwatch on request).
