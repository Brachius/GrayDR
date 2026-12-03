-- dr.fissure — Ethereal Fissure, the Warrior Mage room-mana spell (Brachius
-- 2026-09-30). It is not in the Active Spells window, so the buffs pass
-- cannot judge it the usual way: CONC is the only read. The module owns
-- the whole lifecycle (tarantula-style): read it, keep it, close it, cast
-- it. Every wording it reads comes from Brachius's captures; a size word, a
-- duration word or a cast answer it does not know is a FATAL stop that
-- shows the line, never a guess.
--
-- The rule (Brachius): no fissure -> cast N times (2 at 44 reaches
-- "staggering"; a 45 cast sometimes backfires). Fissure present -> keep
-- it only when the size is at least the floor (large) AND the duration is
-- at least the floor (15 roisaen); anything less -> "close fissure", then
-- cast N times. A third cast on a live fissure, or a cast too soon after
-- a close, is refused by the game ("too unstable to attempt stacking");
-- that is FATAL on purpose: the two-cast rule exists so it never happens.
-- Checked once, at the start of a trainer, in the training room (the
-- fissure belongs to the room it was cast in); never re-checked mid-run.

dr = dr or {}
dr.fissure = dr.fissure or {}
local fissure = dr.fissure

fissure.SPELL = "Ethereal Fissure"

-- Big to small, as CONC words them.
fissure.SIZES = { "staggering", "very large", "large", "good", "decent", "small", "minute" }
local SIZE_RANK = {}
for index, word in ipairs(fissure.SIZES) do SIZE_RANK[word] = #fissure.SIZES - index + 1 end

local DEFAULT_CASTS = 2
local DEFAULT_MIN_SIZE = "large"
local DEFAULT_MIN_ROISAEN = 15

local ONES = { one = 1, two = 2, three = 3, four = 4, five = 5, six = 6, seven = 7,
  eight = 8, nine = 9, ten = 10, eleven = 11, twelve = 12, thirteen = 13,
  fourteen = 14, fifteen = 15, sixteen = 16, seventeen = 17, eighteen = 18,
  nineteen = 19 }
local TENS = { twenty = 20, thirty = 30, forty = 40, fifty = 50, sixty = 60,
  seventy = 70, eighty = 80, ninety = 90 }

-- "thirty-four" -> 34, "eight" -> 8, "20" -> 20; nil when unknown.
function fissure.number(word)
  word = string.lower(tostring(word or ""))
  if word == "" then return nil end
  local digits = tonumber(word)
  if digits then return digits end
  if ONES[word] then return ONES[word] end
  if TENS[word] then return TENS[word] end
  local caps = dr.captures("^([a-z]+)-([a-z]+)$", word)
  if caps and TENS[caps[2]] and ONES[caps[3]] and ONES[caps[3]] < 10 then
    return TENS[caps[2]] + ONES[caps[3]]
  end
  return nil
end

local function log(text) dr.log("[fissure] " .. text) end

-- CONC, read as a block. Returns { present = false } or
-- { present = true, size = word, roisaen = n }. Unknown wording = FATAL.
function fissure.read()
  local result = dr.commands.read("conc", "You reach out with your senses")
  local size, duration_word = nil, nil
  for _, line in ipairs(result.lines or {}) do
    local text = tostring(line)
    local size_caps = dr.captures(
      "Ethereal Fissure spell matrix infusing the available mana streams with an? (.+?) amount of extra",
      text)
    if size_caps then size = string.lower(size_caps[2]) end
    local time_caps = dr.captures(
      "The Ethereal Fissure should last for approximately (\\S+) roisaen", text)
    if time_caps then duration_word = time_caps[2] end
  end
  if size == nil and duration_word == nil then return { present = false } end
  if size == nil or duration_word == nil then
    error("FATAL: CONC named an Ethereal Fissure but not both its size and its"
      .. " duration; lines seen:\n" .. table.concat(result.lines or {}, "\n"), 0)
  end
  if SIZE_RANK[size] == nil then
    error("FATAL: CONC gave an Ethereal Fissure size this script does not know: '"
      .. size .. "'. Add it to fissure.SIZES in lib/46-fissure.lua (big to small).", 0)
  end
  local roisaen = fissure.number(duration_word)
  if roisaen == nil then
    error("FATAL: CONC gave an Ethereal Fissure duration this script cannot read: '"
      .. duration_word .. " roisaen'.", 0)
  end
  return { present = true, size = size, roisaen = roisaen }
end

function fissure.close()
  local result = dr.command("close fissure", {
    "collapses in on itself, winking out of existence",
    "What were you referring to",
  }, { scope = "line", case_insensitive = true, timeout_ms = 15000 })
  if result.reason ~= "match" or result.pattern_index ~= 1 then
    error("FATAL: 'close fissure' did not close the fissure CONC just reported: "
      .. tostring(result.match or result.reason), 0)
  end
  log("closed the old fissure.")
end

-- Ensures the fissure for one buff entry (name, mana, cambrinth, cast =
-- "cast fire", casts, fissure_min_size, fissure_min_roisaen). `config` is
-- the buff configuration handed to dr.spells.cast.
function fissure.ensure(def, config)
  local casts = tonumber(def.casts) or DEFAULT_CASTS
  local min_size = string.lower(tostring(def.fissure_min_size or DEFAULT_MIN_SIZE))
  local min_roisaen = tonumber(def.fissure_min_roisaen) or DEFAULT_MIN_ROISAEN
  if SIZE_RANK[min_size] == nil then
    error("FATAL: the Ethereal Fissure buff's minimum size '" .. min_size
      .. "' is not one of: " .. table.concat(fissure.SIZES, ", "), 0)
  end

  local state = fissure.read()
  if state.present then
    if SIZE_RANK[state.size] >= SIZE_RANK[min_size] and state.roisaen >= min_roisaen then
      log("keeping the fissure: " .. state.size .. ", " .. state.roisaen
        .. " roisaen left (floor " .. min_size .. ", " .. min_roisaen .. ").")
      return true
    end
    log("fissure too weak: " .. state.size .. ", " .. state.roisaen
      .. " roisaen left (floor " .. min_size .. ", " .. min_roisaen .. "); closing it.")
    fissure.close()
  else
    log("no fissure here.")
  end

  for count = 1, casts do
    dr.spells.wait_for_resources((config or {}).mana_threshold or 40,
                                 (config or {}).concentration_threshold or 80)
    local ok, why = dr.spells.cast(def, config)
    if not ok then
      error("FATAL: Ethereal Fissure cast " .. count .. " of " .. casts
        .. " failed: " .. tostring(why), 0)
    end
    log("cast " .. count .. " of " .. casts .. " done.")
  end
  return true
end
