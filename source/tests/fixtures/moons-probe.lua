-- moonwatch.lic v4.5.4 core port (lib/49-moons.lua, 2026-09-13): every
-- number below was produced by running the Ruby DRTime / Moons /
-- MoonwatchOffsetManager code itself outside Lich (scratch reference.rb)
-- with zero offsets, for eight epochs 1,300,000 s apart (~105 real days,
-- more than one 100-day DR year). Timers must agree within 1 minute, t
-- within 0.001; the offset corrections must agree exactly.
local moons = dr.moons
assert(type(moons) == "table", "dr.moons missing")
for _, name in ipairs({ "moons", "visible", "sun", "calendar", "drain",
                        "correct_moon_offset", "correct_sun_offset",
                        "offsets", "reset_offsets", "_set_offsets" }) do
  assert(type(moons[name]) == "function", "dr.moons." .. name .. " missing")
end
assert(moons.running == true)

-- The Lich patterns, through the engine's PCRE.
local cap = dr.captures(moons.patterns.MOON_RISE_PATTERN,
                        "Katamba slowly rises above the horizon.")
assert(cap and cap[2] == "Katamba", "rise pattern capture")
cap = dr.captures(moons.patterns.MOON_SET_PATTERN, "xibar sets behind the hills.")
assert(cap and string.lower(cap[2]) == "xibar", "set pattern capture (case-insensitive)")
assert(not dr.match(moons.patterns.MOON_SET_PATTERN, 'Someone says, "Katamba sets"'),
       "moon patterns are line-anchored")
assert(dr.match(moons.patterns.SUN_RISE_COMBINED_PATTERN,
                "The rising sun slowly climbs into the sky."), "sun rise union")
assert(dr.match(moons.patterns.SUN_SET_COMBINED_PATTERN,
                "The grey light fades into a heavy mantle of black."), "sun set union")
assert(not dr.match(moons.patterns.SUN_SET_COMBINED_PATTERN, "The sun is warm."))

local REFERENCE = {
  { at = 1772000000,
    katamba = { visible = false, timer = 28, seconds = 1720, t = 0.837 },
    xibar = { visible = true, timer = 138, seconds = 8320, t = 0.205 },
    yavash = { visible = true, timer = 157, seconds = 9460, t = 0.109 },
    sun = { visible = true, timer = 19, seconds = 1168, time_of_day = "dusk", day_of_year = 260, season = "fall", date_string = "455-07-21 08:27", year_name = "Year of the Silver Unicorn", month_name = "Moliko the Balance", anlas_name = "Tamsine's Toil" },
  },
  { at = 1773300000,
    katamba = { visible = false, timer = 153, seconds = 9180, t = 0.122 },
    xibar = { visible = true, timer = 15, seconds = 900, t = 0.912 },
    yavash = { visible = false, timer = 148, seconds = 8880, t = 0.156 },
    sun = { visible = false, timer = 124, seconds = 7488, time_of_day = "evening", day_of_year = 320, season = "fall", date_string = "455-09-01 11:04", year_name = "Year of the Silver Unicorn", month_name = "Dolefaren the Brigantine", anlas_name = "Revelfae" },
  },
  { at = 1774600000,
    katamba = { visible = true, timer = 103, seconds = 6200, t = 0.414 },
    xibar = { visible = false, timer = 64, seconds = 3860, t = 0.626 },
    yavash = { visible = true, timer = 140, seconds = 8420, t = 0.209 },
    sun = { visible = false, timer = 77, seconds = 4628, time_of_day = "night", day_of_year = 381, season = "winter", date_string = "455-10-22 01:10", year_name = "Year of the Silver Unicorn", month_name = "Nissa the Maiden", anlas_name = "Starwatch" },
  },
  { at = 1775900000,
    katamba = { visible = false, timer = 51, seconds = 3100, t = 0.704 },
    xibar = { visible = true, timer = 115, seconds = 6940, t = 0.338 },
    yavash = { visible = false, timer = 129, seconds = 7780, t = 0.257 },
    sun = { visible = false, timer = 4, seconds = 268, time_of_day = "approaching sunrise", day_of_year = 41, season = "winter", date_string = "456-02-02 03:17", year_name = "Year of the Bronze Wyvern", month_name = "Ka'len the Sea Drake", anlas_name = "Berengaria's Touch" },
  },
  { at = 1777200000,
    katamba = { visible = true, timer = 2, seconds = 120, t = 0.99 },
    xibar = { visible = false, timer = 165, seconds = 9900, t = 0.046 },
    yavash = { visible = true, timer = 122, seconds = 7320, t = 0.31 },
    sun = { visible = true, timer = 95, seconds = 5748, time_of_day = "late morning", day_of_year = 101, season = "spring", date_string = "456-03-22 05:24", year_name = "Year of the Bronze Wyvern", month_name = "Lirisa the Archer", anlas_name = "Peri'el's Watch" },
  },
  { at = 1778500000,
    katamba = { visible = true, timer = 126, seconds = 7580, t = 0.283 },
    xibar = { visible = false, timer = 41, seconds = 2480, t = 0.761 },
    yavash = { visible = false, timer = 112, seconds = 6740, t = 0.358 },
    sun = { visible = true, timer = 53, seconds = 3188, time_of_day = "mid-afternoon", day_of_year = 161, season = "summer", date_string = "456-05-02 08:00", year_name = "Year of the Bronze Wyvern", month_name = "Uthmor the Giant", anlas_name = "Tamsine's Toil" },
  },
  { at = 1779800000,
    katamba = { visible = false, timer = 74, seconds = 4480, t = 0.571 },
    xibar = { visible = true, timer = 92, seconds = 5560, t = 0.471 },
    yavash = { visible = true, timer = 104, seconds = 6280, t = 0.41 },
    sun = { visible = false, timer = 114, seconds = 6868, time_of_day = "sunset", day_of_year = 221, season = "summer", date_string = "456-06-22 10:07", year_name = "Year of the Bronze Wyvern", month_name = "Arhat the Fire Lion", anlas_name = "Phelim's Vigil" },
  },
  { at = 1781100000,
    katamba = { visible = true, timer = 25, seconds = 1500, t = 0.858 },
    xibar = { visible = false, timer = 142, seconds = 8520, t = 0.181 },
    yavash = { visible = false, timer = 95, seconds = 5700, t = 0.459 },
    sun = { visible = false, timer = 67, seconds = 4068, time_of_day = "night", day_of_year = 282, season = "fall", date_string = "456-08-03 00:14", year_name = "Year of the Bronze Wyvern", month_name = "Skullcleaver the Dwarven Axe", anlas_name = "Anduwen" },
  },
}
local CORRECTIONS = {
  { moon = "katamba", visible = true, at = 1772001720, expect = 0 },      -- on-tick rise
  { moon = "katamba", visible = true, at = 1772001840, expect = -129 },   -- late rise realign
  { moon = "katamba", visible = true, at = 1772001620, expect = 100 },    -- early rise mismatch
  { moon = "xibar", visible = false, at = 1772021703, expect = 7497 },    -- set while model up (mismatch)
  { moon = "yavash", visible = false, at = 1772030670, expect = -78 },    -- late set realign
}
local THRESHOLD_CASE = { preset = 10600, moon = "katamba", at = 1772001720, expect = 0 }
local SUN_CORRECTIONS = {
  { visible = true, at = 1771988388, expect = -60 },    -- rise 60 s late (drift)
  { visible = true, at = 1771988928, expect = -600 },   -- rise 600 s late (drift)
  { visible = false, at = 1771988928, expect = 0 },     -- set while model up (mismatch, then threshold reset)
  { visible = true, at = 1771988208, expect = 120 },    -- rise 120 s early (mismatch)
}
local DRAIN = { moon = { at = 1781217540, expect = -106 }, sun = { at = 1781233908, expect = -60 } }

local MOONS = { "katamba", "xibar", "yavash" }
local max_timer_dev, max_t_dev, max_sun_dev = 0, 0, 0

local function includes(list, wanted)
  for _, value in ipairs(list) do if value == wanted then return true end end
  return false
end

moons._set_offsets({})
for _, ref in ipairs(REFERENCE) do
  moons._clock = function() return ref.at end
  local m = moons.moons()
  assert(m.running == true)
  for _, name in ipairs(MOONS) do
    local got, want = m[name], ref[name]
    assert(type(got) == "table", name .. " missing at " .. ref.at)
    assert(got.visible == want.visible, name .. " visible at " .. ref.at)
    assert(math.type(got.timer) == "integer", name .. " timer must be an integer")
    local dev = math.abs(got.timer - want.timer)
    if dev > max_timer_dev then max_timer_dev = dev end
    assert(dev <= 1, name .. " timer at " .. ref.at .. ": " .. got.timer .. " vs " .. want.timer)
    assert(got.timer_seconds == want.seconds,
           name .. " seconds at " .. ref.at .. ": " .. got.timer_seconds .. " vs " .. want.seconds)
    local tdev = math.abs(got.t - want.t)
    if tdev > max_t_dev then max_t_dev = tdev end
    assert(tdev <= 0.001, name .. " t at " .. ref.at .. ": " .. got.t .. " vs " .. want.t)
    assert(includes(m.visible, name) == want.visible, name .. " visible list at " .. ref.at)
    assert(type(got.pretty) == "string" and string.find(got.pretty, name, 1, true) == 1)
    assert(type(got.short) == "string")
  end
  local visible = moons.visible()
  assert(#visible == #m.visible)

  local s = moons.sun()
  assert(s.running == true)
  assert(s.visible == ref.sun.visible and s.day == ref.sun.visible
         and s.night == (not ref.sun.visible), "sun visible at " .. ref.at)
  local sdev = math.abs(s.timer - ref.sun.timer)
  if sdev > max_sun_dev then max_sun_dev = sdev end
  assert(sdev <= 1, "sun timer at " .. ref.at .. ": " .. s.timer .. " vs " .. ref.sun.timer)
  assert(s.timer_seconds == ref.sun.seconds, "sun seconds at " .. ref.at)
  assert(s.time_of_day == ref.sun.time_of_day,
         "time_of_day at " .. ref.at .. ": " .. s.time_of_day .. " vs " .. ref.sun.time_of_day)
  assert(s.season == ref.sun.season, "season at " .. ref.at)
  assert(type(s.pretty) == "string" and string.find(s.pretty, "sun ", 1, true) == 1)

  local c = moons.calendar()
  assert(c.running == true)
  assert(c.date_string == ref.sun.date_string,
         "date_string at " .. ref.at .. ": " .. c.date_string .. " vs " .. ref.sun.date_string)
  assert(c.day_of_year == ref.sun.day_of_year, "day_of_year at " .. ref.at)
  assert(c.year_name == ref.sun.year_name and c.month_name == ref.sun.month_name
         and c.anlas_name == ref.sun.anlas_name, "calendar names at " .. ref.at)
end

-- The cosine fallback (only a day outside 0-399 reaches it).
local fallback = moons.drtime.sun_times_for_day(400)
assert(fallback.rise == 120 * 60 and fallback.set == 240 * 60, "cosine fallback at day 400")

-- MoonwatchOffsetManager.correct_moon_offset: on-tick, tick_realign,
-- mismatch, and the auto-reset threshold, all from zero offsets.
for _, case in ipairs(CORRECTIONS) do
  moons._set_offsets({})
  moons.correct_moon_offset(case.moon, case.visible, case.at)
  local got = moons.offsets()[case.moon]
  assert(got == case.expect, case.moon .. " correction at " .. case.at
         .. ": " .. got .. " vs " .. case.expect)
end
moons._set_offsets({ [THRESHOLD_CASE.moon] = THRESHOLD_CASE.preset })
moons.correct_moon_offset(THRESHOLD_CASE.moon, true, THRESHOLD_CASE.at)
assert(moons.offsets()[THRESHOLD_CASE.moon] == THRESHOLD_CASE.expect, "moon threshold reset")

for _, case in ipairs(SUN_CORRECTIONS) do
  moons._set_offsets({})
  moons.correct_sun_offset(case.visible, case.at)
  local got = moons.offsets().sun
  assert(got == case.expect, "sun correction at " .. case.at .. ": " .. got .. " vs " .. case.expect)
end

-- An applied offset changes the prediction (the mechanism is live).
moons._set_offsets({})
moons._clock = function() return REFERENCE[1].at end
local base = moons.moons().katamba.timer_seconds
moons._set_offsets({ katamba = -300 })
assert(moons.moons().katamba.timer_seconds == base + 300, "offset shifts the predicted tick")

-- The drain path: synthetic rise/sunrise sightings through the watch seam.
local matched = {}
moons._watch = {
  add = function() return true end,
  get = function(name) return matched[name] or { reason = "pending" } end,
  reset = function(name) matched[name] = nil; return true end,
}
local function rise_sighting()
  return { reason = "match", match = "Katamba slowly rises",
           text = "Katamba slowly rises above the horizon.", captures = { "Katamba" } }
end
moons._set_offsets({})
-- Too old: the previous drain was an hour before the sighting -> skipped.
moons._clock = function() return REFERENCE[#REFERENCE].at + 3600 end
matched["moons-rise"] = rise_sighting()
moons.moons()
assert(matched["moons-rise"] == nil, "a drained sighting is reset")
assert(moons.offsets().katamba == 0, "an untimed sighting must not move the offset")
-- Timed: drained 10 s before the sighting -> Lich's tick_realign applies.
moons._clock = function() return DRAIN.moon.at - 10 end
moons.sun()
moons._clock = function() return DRAIN.moon.at end
matched["moons-rise"] = rise_sighting()
moons.moons()
assert(moons.offsets().katamba == DRAIN.moon.expect,
       "drained rise correction: " .. moons.offsets().katamba .. " vs " .. DRAIN.moon.expect)
-- Sunrise through the sun watch.
moons._set_offsets({})
moons._clock = function() return DRAIN.sun.at - 5 end
moons.calendar()
moons._clock = function() return DRAIN.sun.at end
matched["moons-sun-rise"] = { reason = "match", match = "heralding another fine day",
                              text = "...heralding another fine day.", captures = {} }
moons.visible()
assert(moons.offsets().sun == DRAIN.sun.expect,
       "drained sunrise correction: " .. moons.offsets().sun .. " vs " .. DRAIN.sun.expect)
moons._watch = nil
moons._clock = nil
moons._set_offsets({})

dr.log("moons-probe: max deviation timer=" .. max_timer_dev .. "m sun=" .. max_sun_dev
       .. "m t=" .. max_t_dev)
dr.log("moons-probe: ok")
