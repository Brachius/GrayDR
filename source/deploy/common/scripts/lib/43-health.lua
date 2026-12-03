-- dr.health -- HEALTH command parsing with the Lich DRCH.check_health
-- classifications used by hospital-heal.  This stays in the Lua layer: it
-- consumes the same normalized game lines that scripts and the display see.

dr.health = dr.health or {}

local BODY = "(?:inside)?\\s?(?:(?:l\\.|r\\.|left|right)?\\s?(?:\\w+))"

-- Entries preserve DRCH's WOUND_SEVERITY_REGEX_MAP classifications.  A
-- single clause is deliberately tested against every entry because that is
-- what the Ruby helper does; a longer description can therefore satisfy a
-- general prefix and a more specific pattern.
local WOUND_PATTERNS = {
  { "minor abrasions to the " .. BODY, 1, false },
  { "a few nearly invisible scars along the " .. BODY, 1, true },
  { "some tiny scars (?:across|along) the " .. BODY, 2, true },
  { "(?:light|tiny) scratches to the " .. BODY, 2, false },

  { "a bruised head", 3, false },
  { "a small skin rash", 3, false },
  { "loss of skin tone", 3, true },
  { "some minor twitching", 3, false },
  { "slight difficulty moving your fingers and toes", 3, true },
  { "cuts and bruises about the " .. BODY, 3, false },
  { "minor scar\\w+ (?:about|along|across) the " .. BODY, 3, true },
  { "minor swelling and bruising (?:around|in) the " .. BODY, 3, false },
  { "occasional twitch\\w* (?:on|in) the " .. BODY, 3, true },
  { "a black and blue " .. BODY, 3, false },

  { "a deeply bruised head", 4, false },
  { "a large skin rash", 4, false },
  { "minor skin discoloration", 4, true },
  { "some severe twitching", 4, false },
  { "slight numbness in your arms and legs", 4, true },
  { "deep cuts (?:about|across) the " .. BODY, 4, false },
  { "severe scarring (?:across|along|about) the " .. BODY, 4, true },
  { "a severely swollen and\\s?(?:deeply)? bruised " .. BODY, 4, false },
  { "(?:occasional|constant) twitch\\w* (?:on|in) the " .. BODY, 4, true },
  { "a bruised and swollen (?:right|left) eye", 4, false },

  { "some deep slashes and cuts about the head", 5, false },
  { "major swelling and bruising around the head", 5, false },
  { "an occasional twitch on the forehead", 5, true },
  { "a bruised,* swollen and bleeding " .. BODY, 5, false },
  { "deeply scarred gashes across the " .. BODY, 5, true },
  { "a severely swollen, bruised and crossed " .. BODY, 5, false },
  { "a constant twitching in the " .. BODY, 5, true },
  { "deep slashes across the " .. BODY, 5, false },
  { "a severely swollen and deeply bruised " .. BODY, 5, false },
  { "severely swollen and bruised " .. BODY, 5, false },
  { "a constant twitching in the chest area and difficulty breathing", 5, true },
  { "a somewhat emaciated look", 5, true },
  { "a constant twitching in the " .. BODY .. " and difficulty moving in general", 5, true },
  { "a body rash", 5, false },
  { "severe skin discoloration", 5, true },
  { "difficulty controlling actions", 5, false },
  { "numbness in your fingers and toes", 5, true },

  { "a cracked skull with deep slashes", 6, false },
  { "missing chunks out of the head", 6, true },
  { "a bruised, swollen and slashed " .. BODY, 6, false },
  { "a punctured and shriveled " .. BODY, 6, true },
  { "a severely swollen,* bruised and cloudy " .. BODY, 6, false },
  { "a clouded " .. BODY, 6, true },
  { "gaping holes in the " .. BODY, 6, false },
  { "a broken " .. BODY .. " with gaping holes", 6, false },
  -- The identical severity-5 key is overwritten by this entry in Ruby.
  { "severe scarring and ugly gashes about the " .. BODY, 6, true },
  { "severe scarring and chunks of flesh missing from the " .. BODY, 6, true },
  { "a severely swollen and deeply bruised " .. BODY .. " with odd protrusions under the skin", 6, false },
  { "a severely swollen and deeply bruised chest area with odd protrusions under the skin", 6, false },
  { "a partially paralyzed " .. BODY, 6, true },
  { "a painful " .. BODY .. " and difficulty moving without pain", 6, true },
  { "a painful chest area and difficulty getting a breath without pain", 6, true },
  { "a definite greenish pallor and emaciated look", 6, true },
  { "a painful,* inflamed body rash", 6, false },
  { "a painful,* enflamed body rash", 6, false },
  { "some shriveled and oddly folded skin", 6, true },
  { "partial paralysis of the entire body", 6, false },
  { "numbness in your arms and legs", 6, true },

  { "a crushed skull with horrendous wounds", 7, false },
  { "a mangled and malformed head", 7, true },
  { "a ghastly bloated head with bleeding from the ears", 7, false },
  { "a confused look with sporadic twitching of the forehead", 7, true },
  { "a bruised,* swollen and shattered " .. BODY, 7, false },
  { "a painfully mangled and malformed " .. BODY .. " in a shattered eye socket", 7, true },
  { "severely scarred,* mangled and malformed " .. BODY, 7, true },
  { "a completely clouded " .. BODY, 7, true },
  { "a shattered " .. BODY .. " with gaping wounds", 7, false },
  { "shattered chest area with gaping wounds", 7, false },
  { "a severely swollen and deeply bruised " .. BODY .. " with bones protruding out from the skin", 7, false },
  { "a severely swollen and deeply bruised " .. BODY .. " with ribs or vertebrae protruding out from the skin", 7, false },
  { "a severely paralyzed " .. BODY, 7, true },
  { "a severely painful " .. BODY .. " with significant problems moving", 7, true },
  { "a severely painful chest area with significant problems breathing", 7, true },
  { BODY .. " deeply gouged with gaping wounds", 7, false },
  -- The identical severity-6 key is overwritten by this entry in Ruby.
  { "a severely bloated and discolored " .. BODY .. " with strange round lumps under the skin", 7, false },
  { "a severely yellow pallor and a look of starvation", 7, true },
  { "boils and sores around the skin", 7, false },
  { "severely stiff and shriveled skin that seems to be peeling off the body", 7, true },
  { "severe paralysis of the entire body", 7, false },
  { "general numbness all over", 7, true },

  { "pulpy stump for a head", 8, false },
  { "a stump for a head", 8, true },
  { "an ugly stump for a " .. BODY, 8, false },
  { "a grotesquely bloated head with bleeding from the eyes and ears", 8, false },
  { "a blank stare", 8, true },
  { "a pulpy cavity for a " .. BODY, 8, false },
  { "an empty " .. BODY .. " socket overgrown with bits of odd shaped flesh", 8, true },
  -- The identical severity-7 key is overwritten by this entry in Ruby.
  { "a severely swollen,* bruised and blind " .. BODY, 8, false },
  { "a blind " .. BODY, 8, true },
  { "a completely useless " .. BODY .. " with nearly all flesh and bone torn away", 8, false },
  { "a completely destroyed " .. BODY .. " with nearly all flesh and bone torn away revealing a gaping hole", 8, false },
  { "an ugly flesh stump for a " .. BODY, 8, true },
  { "an ugly flesh stump for a " .. BODY .. " with little left to support the head", 8, true },
  { "a severely swollen and shattered " .. BODY .. " which appears completely useless", 8, false },
  { "a severely swollen and shattered " .. BODY .. " which appears useless to hold up the head", 8, false },
  { "a completely paralyzed " .. BODY, 8, true },
  { "a mostly non-existent " .. BODY .. " filled with ugly chunks of scarred flesh", 8, true },
  { "a severely swollen chest area with a shattered rib cage", 8, false },
  { "an extremely painful " .. BODY .. " while gasping for breath in short shallow bursts", 8, true },
  { "a severely bloated and discolored " .. BODY .. " which appears oddly rearranged", 8, false },
  { "a death pallor and extreme loss of weight", 8, true },
  { "a severely swollen " .. BODY .. " with a shattered spinal cord", 8, false },
  { "an extremely painful and bizarrely twisted " .. BODY .. " making it nearly impossible to move", 8, true },
  { "open and bleeding sores all over the skin", 8, false },
  { "severe skin loss exposing bone and internal organs", 8, true },
  { "complete paralysis of the entire body", 8, false },
  { "general numbness all over and have difficulty thinking", 8, true },
}

local PARASITE_PATTERNS = {
  "(?:small|large) (?:black|red) blood mite",
  "(?:black|red|albino) (?:sand|forest) leech",
  "(?:green|red) blood worm",
  "retch maggot",
}

local BLEED_RATES = {
  ["tended"] = { severity = 1 },
  ["(tended)"] = { severity = 1 },
  ["clotted"] = { severity = 2 },
  ["clotted(tended)"] = { severity = 3 },
  ["slight"] = { severity = 3, skill = 30, internal_skill = 600 },
  ["slight(tended)"] = { severity = 4 },
  ["light"] = { severity = 4, skill = 40, internal_skill = 600 },
  ["light(tended)"] = { severity = 5 },
  ["moderate"] = { severity = 5, skill = 50, internal_skill = 600 },
  ["moderate(tended)"] = { severity = 6 },
  ["bad"] = { severity = 6, skill = 60, internal_skill = 620 },
  ["bad(tended)"] = { severity = 7 },
  ["very bad"] = { severity = 7, skill = 75, internal_skill = 620 },
  ["very bad(tended)"] = { severity = 8 },
  ["heavy"] = { severity = 8, skill = 90, internal_skill = 640 },
  ["heavy(tended)"] = { severity = 9 },
  ["very heavy"] = { severity = 9, skill = 105, internal_skill = 640 },
  ["very heavy(tended)"] = { severity = 10 },
  ["severe"] = { severity = 10, skill = 120, internal_skill = 660 },
  ["severe(tended)"] = { severity = 11 },
  ["very severe"] = { severity = 11, skill = 140, internal_skill = 660 },
  ["very severe(tended)"] = { severity = 12 },
  ["extremely severe"] = { severity = 12, skill = 160, internal_skill = 700 },
  ["extremely severe(tended)"] = { severity = 13 },
  ["profuse"] = { severity = 13, skill = 180, internal_skill = 800 },
  ["profuse(tended)"] = { severity = 14 },
  ["very profuse"] = { severity = 14, skill = 205, internal_skill = 800 },
  ["very profuse(tended)"] = { severity = 15 },
  ["massive"] = { severity = 15, skill = 230, internal_skill = 850 },
  ["massive(tended)"] = { severity = 16 },
  ["gushing"] = { severity = 16, skill = 255, internal_skill = 850 },
  ["gushing(tended)"] = { severity = 17 },
  ["massive stream"] = { severity = 17, skill = 285, internal_skill = 1000 },
  ["massive stream(tended)"] = { severity = 18 },
  ["gushing fountain"] = { severity = 18, skill = 285, internal_skill = 1200 },
  ["gushing fountain(tended)"] = { severity = 19 },
  ["uncontrollable"] = { severity = 19, skill = 400, internal_skill = 1400 },
  ["uncontrollable(tended)"] = { severity = 20 },
  ["unbelievable"] = { severity = 20, skill = 500, internal_skill = 1600 },
  ["unbelievable(tended)"] = { severity = 21 },
  ["beyond measure"] = { severity = 21, skill = 600, internal_skill = 1750 },
  ["beyond measure(tended)"] = { severity = 22 },
  ["death awaits"] = { severity = 22, skill = 700, internal_skill = 1750 },
}

local LODGED_SEVERITY = {
  ["loosely hanging"] = 1,
  ["shallowly"] = 2,
  ["firmly"] = 3,
  ["deeply"] = 4,
  ["savagely"] = 5,
}

local BODY_CAPTURE = "((?:(?:l\\.|r\\.|left|right)?\\s?(?:\\w+)))"

local function starts_with(text, prefix)
  return string.sub(text, 1, #prefix) == prefix
end

local function trim(text)
  local captures = dr.captures("^\\s*(.*?)\\s*$", tostring(text or ""))
  return captures and captures[2] or tostring(text or "")
end

local function normalize_body_part(text)
  text = string.lower(trim(text))
  if string.sub(text, 1, 3) == "l. " then
    return "left " .. string.sub(text, 4)
  end
  if string.sub(text, 1, 3) == "r. " then
    return "right " .. string.sub(text, 4)
  end
  return text
end

local function replace_literal(text, wanted, replacement)
  local pieces = {}
  local cursor = 1
  while true do
    local first, last = string.find(text, wanted, cursor, true)
    if not first then
      pieces[#pieces + 1] = string.sub(text, cursor)
      break
    end
    pieces[#pieces + 1] = string.sub(text, cursor, first - 1)
    pieces[#pieces + 1] = replacement
    cursor = last + 1
  end
  return table.concat(pieces)
end

local function protect_wound_commas(text)
  local before = { "swollen", "bruised", "scarred", "painful" }
  local after = { "swollen", "bruised", "mangled", "inflamed" }
  for _, left in ipairs(before) do
    for _, right in ipairs(after) do
      text = replace_literal(text, left .. ", " .. right,
                             left .. " " .. right)
    end
  end
  return text
end

local function comma_split(text)
  local values = {}
  local cursor = 1
  while cursor <= #text do
    local boundary = string.find(text, ",", cursor, true)
    if not boundary then
      values[#values + 1] = trim(string.sub(text, cursor))
      break
    end
    values[#values + 1] = trim(string.sub(text, cursor, boundary - 1))
    cursor = boundary + 1
  end
  return values
end

local function has_parasite_text(line)
  for _, pattern in ipairs(PARASITE_PATTERNS) do
    if dr.match(pattern, line) then return true end
  end
  return false
end

local function parse_wounds(line)
  local wounds = {}
  if not line then return wounds end
  line = protect_wound_commas(line)
  if starts_with(line, "You have ") then line = string.sub(line, 10) end
  if string.sub(line, -1) == "." then line = string.sub(line, 1, -2) end
  for _, clause in ipairs(comma_split(line)) do
    for _, entry in ipairs(WOUND_PATTERNS) do
      if dr.match(entry[1], clause) then
        wounds[#wounds + 1] = {
          severity = entry[2], scar = entry[3], text = clause,
        }
      end
    end
  end
  return wounds
end

local function parse_bleeders(lines)
  local has_header = false
  for _, value in ipairs(lines) do
    local line = trim(value)
    if starts_with(line, "Bleeding")
        or dr.match("^\\s*Area\\s+Rate\\b", line) then
      has_header = true
      break
    end
  end
  if not has_header then return {} end

  local bleeders = {}
  local started = false
  local pattern = "^(inside\\s+)?"
    .. "((?:(?:l\\.|r\\.|left|right)\\s+)?"
    .. "(?:head|eye|neck|chest|abdomen|back|arm|hand|leg|tail|skin))"
    .. "\\s+(.+)$"
  for _, value in ipairs(lines) do
    local line = trim(value)
    local captures = dr.captures(pattern, line)
    if captures then
      started = true
      local rate = string.lower(trim(captures[4]))
      local info = BLEED_RATES[rate]
      if info then
        local internal = captures[2] ~= false and captures[2] ~= nil
          and captures[2] ~= ""
        bleeders[#bleeders + 1] = {
          kind = "bleeder",
          body_part = normalize_body_part(captures[3]),
          severity = info.severity,
          rate = rate,
          internal = internal,
          skill_to_tend = internal and info.internal_skill or info.skill,
          text = line,
        }
      end
    elseif started then
      break
    end
  end
  return bleeders
end

function dr.health.parse_lines(lines)
  lines = type(lines) == "table" and lines or {}
  local wounds_line = nil
  local parasites_line = nil
  local lodged_line = nil
  local diseased = false
  local poisoned = false

  for _, value in ipairs(lines) do
    local line = trim(value)
    local parasite_text = has_parasite_text(line)
    if starts_with(line, "You have ")
        and not starts_with(line, "You have no significant injuries")
        and not dr.match("lodged .* in(?:to)? your", line)
        and not string.find(line, " infection", 1, true)
        and not dr.match(" poison(?:ed)?", line)
        and not parasite_text then
      wounds_line = line
    elseif dr.match("^You have .* lodged .* in(?:to)? your", line) then
      lodged_line = line
    elseif dr.match("^You have a .* on your", line) or parasite_text then
      parasites_line = line
    elseif starts_with(line, "You have a dormant infection")
        or starts_with(line, "Your wounds are infected")
        or starts_with(line, "Your body is covered in open oozing sores") then
      diseased = true
    elseif dr.match("^You have .* poison(?:ed)?", line)
        or starts_with(line, "You feel somewhat tired and seem to be having trouble breathing") then
      poisoned = true
    end
  end

  local wounds = parse_wounds(wounds_line)
  local score = 0
  for _, wound in ipairs(wounds) do
    score = score + wound.severity * wound.severity
  end

  local parasites = {}
  if parasites_line and dr.match("on your\\s+" .. BODY, parasites_line) then
    for _, clause in ipairs(comma_split(parasites_line)) do
      local captures = dr.captures("on your\\s+" .. BODY_CAPTURE, clause)
      if captures then
        parasites[#parasites + 1] = {
          kind = "parasite",
          body_part = normalize_body_part(captures[2]),
          severity = 1,
          text = clause,
        }
      end
    end
  end

  local lodged = {}
  if lodged_line then
    for _, clause in ipairs(comma_split(lodged_line)) do
      local captures = dr.captures(
        "lodged\\s+(loosely hanging|shallowly|firmly|deeply|savagely)"
        .. "\\s+into your\\s+" .. BODY_CAPTURE, clause)
      if captures then
        local depth = captures[2]
        lodged[#lodged + 1] = {
          kind = "lodged",
          body_part = normalize_body_part(captures[3]),
          severity = LODGED_SEVERITY[depth],
          text = clause,
        }
      end
    end
  end

  return {
    wounds = wounds,
    bleeders = parse_bleeders(lines),
    parasites = parasites,
    lodged = lodged,
    poisoned = poisoned,
    diseased = diseased,
    score = score,
  }
end

local PERCEIVED_SEVERITY = {
  insignificant = 1,
  negligible = 2,
  minor = 3,
  ["more than minor"] = 4,
  harmful = 5,
  ["very harmful"] = 6,
  damaging = 7,
  ["very damaging"] = 8,
  severe = 9,
  ["very severe"] = 10,
  devastating = 11,
  ["very devastating"] = 12,
  useless = 13,
}

-- Detailed Empath wound data from PERCEIVE HEALTH SELF. HEALTH is ideal for
-- quick score/safety checks, but only the Empath perception report identifies
-- the body part, internal/external location, and wound/scar type needed by
-- healme-style targeted casts.
function dr.health.parse_perceived_lines(lines)
  local wounds = {}
  local parasites = {}
  local body_part = nil
  local vitality = 100
  local dead = false
  local poisoned = false
  local diseased = false

  for _, value in ipairs(type(lines) == "table" and lines or {}) do
    local line = trim(value)
    local heading = dr.captures("^Wounds to the (.+):", line)
    local wound = dr.captures(
      "^(Fresh|Scars) (External|Internal).+--\\s+"
      .. "(insignificant|negligible|minor|more than minor|harmful|"
      .. "very harmful|damaging|very damaging|severe|very severe|"
      .. "devastating|very devastating|useless)\\b", line)
    local vital = dr.captures("has (\\d+)% vitality remaining", line)
    if heading then
      body_part = string.lower(trim(heading[2]))
    elseif wound and body_part then
      local severity = PERCEIVED_SEVERITY[string.lower(wound[4])]
      if severity then
        wounds[#wounds + 1] = {
          kind = "wound",
          body_part = body_part,
          severity = severity,
          internal = wound[3] == "Internal",
          scar = wound[2] == "Scars",
          text = line,
        }
      end
    elseif vital then
      vitality = tonumber(vital[2]) or vitality
    elseif dr.match("^(?:He|She) is dead", line) then
      dead = true
    elseif dr.match("^[A-Za-z]+ (?:has|have) a .* poison", line)
        or string.find(line, "having trouble breathing", 1, true)
        or string.find(line, "Cyanide poison", 1, true) then
      poisoned = true
    elseif dr.match("^[A-Za-z]+ wounds are (?:badly )?infected", line)
        or dr.match("^[A-Za-z]+ (?:has|have) a dormant infection", line)
        or dr.match("^[A-Za-z]+ (?:body|skin) is covered (?:in|with) open oozing sores", line) then
      diseased = true
    elseif has_parasite_text(line) then
      local parasite = dr.captures("on (?:his|her|your) ([A-Za-z ]+)", line)
      parasites[#parasites + 1] = {
        kind = "parasite", body_part = parasite and trim(parasite[2]) or nil,
        severity = 1, text = line,
      }
    end
  end

  local score = 0
  for _, wound in ipairs(wounds) do
    score = score + wound.severity * wound.severity
  end
  return {
    wounds = wounds, parasites = parasites, poisoned = poisoned,
    diseased = diseased, vitality = vitality, dead = dead, score = score,
  }
end

-- DRCH.perceive_health: issue_command('perceive health self',
-- /injuries include\.\.\.|feel only an aching emptiness/, /<prompt/) — the
-- read ends on the prompt that FOLLOWS the report's first line, never on
-- an earlier one (prompt_after, 2026-09-17).
function dr.health.perceive_self()
  dr.wait_roundtime()
  local result = dr.command("perceive health self", {}, {
    scope = "line",
    timeout_ms = 15000,
    prompt_after = "injuries include\\.\\.\\.|feel only an aching emptiness",
    maximum_buffer_characters = 32768,
    maximum_diagnostic_lines = 160,
  })
  if result.reason ~= "prompt" and result.reason ~= "match" then
    dr.log("DRCH: Failed to capture PERCEIVE HEALTH output ("
           .. tostring(result.reason) .. ").")
    return nil
  end

  for _, line in ipairs(result.lines or {}) do
    if string.find(string.lower(line), "feel only an aching emptiness", 1, true) then
      dr.wait_roundtime()
      return dr.health.check()
    end
  end

  local perceived = dr.health.parse_perceived_lines(result.lines)
  local diagnostics = dr.health.check()
  dr.wait_roundtime()
  perceived.bleeders = diagnostics.bleeders
  perceived.parasites = diagnostics.parasites
  perceived.lodged = diagnostics.lodged
  perceived.poisoned = diagnostics.poisoned
  perceived.diseased = diagnostics.diseased
  return perceived
end

-- Brachius's CHECKHEAL (years in service, user 2026-09-17): TOUCH, then wait
-- for the ONE game line that answers it — "... no injuries to speak of."
-- (clean) or "Wounds to the ..." (take) — never a prompt. The old
-- prompt-completed read was closed empty by the game's periodic
-- active-spell window refresh, which carries its own prompt 80 ms after
-- the send; Alaint whispered "done" to a Dehaka with a damaged leg.
-- "...wait N seconds" belongs to the send layer (resend, user law
-- 2026-09-15), so there is no arm for it. Anything else in a safe room
-- is a timeout and a loud stop. "Touch what?" is the game saying the
-- patient is no longer here (Brachius 2026-10-04): nil, "absent".
function dr.health.perceive_other(target)
  target = tostring(target or "")
  if target == "" then return nil end
  dr.wait_roundtime()
  local result = dr.command("touch " .. target, {
    "(?i)no injuries to speak of",
    "(?i)Wounds to the",
    "(?i)^Touch what\\?",
  }, {
    scope = "line", timeout_ms = 10000,
    maximum_buffer_characters = 32768, maximum_diagnostic_lines = 160,
  })
  if result.reason ~= "match" then
    error("TOUCH " .. target .. " got no injury report ("
          .. tostring(result.reason) .. ")", 0)
  end
  if dr.match("(?i)^Touch what", tostring(result.match or "")) then
    return nil, "absent"
  end
  dr.wait_roundtime()
  local perceived = dr.health.parse_perceived_lines(result.lines)
  if result.pattern_index == 2 then
    -- The report is still painting behind the first "Wounds to" line;
    -- that line is the decision, so the score is at least 1 (take).
    perceived.score = math.max(tonumber(perceived.score) or 0, 1)
  else
    perceived.score = 0
  end
  return perceived
end

-- DRCH.check_health: issue_command('health', /^Your body feels\b/,
-- /<prompt/) — the read ends on the prompt that FOLLOWS "Your body
-- feels", never on an earlier one (prompt_after, 2026-09-17). The report
-- has no fixed last line (bleeders/parasites/lodged sections come and
-- go), so the closing prompt is the end, exactly as Lich reads it.
function dr.health.check()
  local result = dr.command("health", {}, {
    scope = "line",
    timeout_ms = 15000,
    prompt_after = "^Your body feels\\b",
    maximum_buffer_characters = 32768,
    maximum_diagnostic_lines = 120,
  })
  if result.reason ~= "prompt" and result.reason ~= "match" then
    dr.log("DRCH: Failed to capture HEALTH output ("
           .. tostring(result.reason) .. ").")
    return dr.health.parse_lines({})
  end
  return dr.health.parse_lines(result.lines)
end
