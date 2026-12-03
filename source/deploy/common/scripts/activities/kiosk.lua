-- kiosk -- the Trader kiosk (Prosperity in Absentia), Jang's side.
-- Design agreed with Brachius 2026-09-19/20; every game line below is a live
-- capture from 2026-09-18 (Proposed changes and fixes\trader kiosks.txt,
-- knowledge base references\trader-kiosk-pria.md).
--
--   .kiosk            ensure the kiosk is up in the kiosk room (summon or
--                     refresh), markup set     -- master-train startup
--   .kiosk maintain   refresh it when it is close to expiring
--                                              -- master-train, between steps
--   .kiosk service    tap everything it holds, top the reserve up from the
--                     bank, sell the crystalline bundles at the furrier
--                                              -- trading-train, first thing
--   .kiosk status     CONC + STUDY, printed, nothing changed
--
-- THE TESSERA LAW (Brachius, after ~400 plat vanished on 2026-09-18): the
-- tessera comes out of its container ONLY for the cast and for POKE / TAP
-- / TOUCH, NOTHING else is sent while a hand holds it, and it goes straight
-- back afterwards. Every reply while it is out is matched as a known line;
-- an unknown reply is a hard stop (the command waits time out into an
-- error). A cast in any other room MOVES the kiosk there, so every cast
-- happens in the kiosk room. Logging out destroys the kiosk (the coin
-- stays on the tessera); a recast brings it back with the reserve intact
-- and the markup reset to 0%.
--
-- Settings: Configuration Studio, Trading Training -> Trader kiosk.

local context = ... or {}
local support = dr.activity_support
local spells = dr.spells

local function log(text) dr.log("[kiosk] " .. text) end

local raw = dr.settings.get("activities.trading_train")
if type(raw) ~= "table" then
  return { ok = false, status = "not_configured",
           error = "trading-train is not configured for " .. tostring(dr.character()) }
end
-- Flat kiosk_* fields on the Trading Training page (the Studio's generic
-- editor does not show scalar fields inside an optional nested block,
-- 2026-09-20).
if raw.kiosk_enabled ~= true then
  return { ok = true, status = "disabled" }
end

local function number(value, fallback, label)
  local n = tonumber(value)
  if n == nil then n = fallback end
  if n == nil then error("activities.trading_train.kiosk_" .. label .. " is required", 0) end
  return n
end
local function text(value, fallback)
  local t = dr.configuration.text(value)
  if t == "" then t = fallback or "" end
  return t
end

local spell_raw = type(raw.kiosk_spell) == "table" and raw.kiosk_spell or {}
local cfg = {
  room = number(raw.kiosk_room, 2030017, "room"),
  markup = number(raw.kiosk_markup, -10, "markup"),
  reserve_plats = number(raw.kiosk_reserve_plats, 200, "reserve_plats"),
  refill_threshold_plats = number(raw.kiosk_refill_threshold_plats, 0, "refill_threshold_plats"),
  bank_room = number(raw.kiosk_bank_room, 19104, "bank_room"),
  refresh_when_below = number(raw.kiosk_refresh_when_below_minutes, 60, "refresh_when_below_minutes"),
  tessera_container = text(raw.kiosk_tessera_container, "backpack"),
  furrier_room = number(raw.kiosk_furrier_room, 2014542, "furrier_room"),
  -- The standard spell block (the Buffs page shape): every field passes
  -- through to the casting library as it is.
  spell = (function()
    local spell = {}
    for key, value in pairs(spell_raw) do spell[key] = value end
    spell.name = text(spell_raw.name, "Prosperity in Absentia")
    spell.abbrev = text(spell_raw.abbrev, "pria")
    spell.mana = number(spell_raw.mana, 50, "spell.mana")
    return spell
  end)(),
  finesse = type(raw.finesse_spell) == "table" and raw.finesse_spell or nil,
  cast = dr.configuration.apply_magic_cast_settings(raw.cast or {}),
}
if cfg.markup % 5 ~= 0 or cfg.markup < -10 or cfg.markup > 80 then
  error("kiosk markup must be a multiple of 5 between -10 and 80", 0)
end

local argv = support.argv(context)
local mode = string.lower(tostring(argv[1] or "summon"))

local function copy(value)
  if type(value) ~= "table" then return value end
  local out = {}
  for key, item in pairs(value) do out[key] = copy(item) end
  return out
end

---------------------------------------------------------------------------
-- Parsing: coins, number words, STUDY, CONC.
---------------------------------------------------------------------------

local UNITS = { platinum = 10000, gold = 1000, silver = 100, bronze = 10, copper = 1 }

-- "445 platinum, 6 gold, 2 silver, 8 bronze, and 3 copper Kronars" -> copper.
local function kronars_to_copper(line)
  local total = 0
  for unit, worth in pairs(UNITS) do
    local caps = dr.captures("(\\d+) " .. unit, tostring(line or ""))
    if caps then total = total + (tonumber(caps[2]) or 0) * worth end
  end
  return total
end

local function copper_to_plats(copper) return copper / 10000 end

local WORDS = {
  zero = 0, one = 1, two = 2, three = 3, four = 4, five = 5, six = 6,
  seven = 7, eight = 8, nine = 9, ten = 10, eleven = 11, twelve = 12,
  thirteen = 13, fourteen = 14, fifteen = 15, sixteen = 16, seventeen = 17,
  eighteen = 18, nineteen = 19, twenty = 20, thirty = 30, forty = 40,
  fifty = 50, sixty = 60, seventy = 70, eighty = 80, ninety = 90,
}
-- "two hundred thirty" -> 230; "seven" -> 7; "eighty-two" -> 82 (the
-- game hyphenates 21-99; read as 0 until 2026-09-23, so every roisaen
-- reading recast the kiosk); digits pass through.
local function words_to_number(words)
  -- Plain finds only: the sandbox rejects Lua pattern syntax. A hyphen
  -- splits words exactly like a space.
  local current = 0
  local text = string.lower(tostring(words or "")) .. " "
  local start = 1
  while true do
    local space = string.find(text, " ", start, true)
    if not space then break end
    local dash = string.find(text, "-", start, true)
    if dash and dash < space then space = dash end
    local word = string.sub(text, start, space - 1)
    start = space + 1
    if tonumber(word) then
      current = current + tonumber(word)
    elseif word == "hundred" then
      current = (current == 0 and 1 or current) * 100
    elseif WORDS[word] then
      current = current + WORDS[word]
    end
  end
  return current
end

-- CONC's "about seven anlaen" / "about eighty-two roisaen" -> real minutes.
-- Measured on Jang's log 2026-09-23: the Active Spells count fell 237 ->
-- 88 roisaen over 149 real minutes, so 1 roisan = 1 real minute; the game
-- says "N anlaen" once 30 or more remain (239 -> "seven", 121 -> "four",
-- 94 -> "three"), so 1 anlas = 30 roisaen = 30 minutes, rounded down.
local function duration_minutes(phrase)
  local caps = dr.captures("(?i)^(.*?)\\s*(anlaen|anlas|roisaen|roisan)", tostring(phrase or ""))
  if not caps then return nil end
  local count = words_to_number(caps[2])
  if string.find(string.lower(caps[3]), "anla", 1, true) then return count * 30 end
  return count
end

-- A block read that obeys the send rule: the wait ends ONLY on the prompt
-- that follows a KNOWN line (the health check's shape); anything else
-- times out into a stop that shows the lines.
local function read_known(command, known_start, timeout_ms)
  local result = dr.command(command, {}, {
    complete_on_prompt = true, prompt_after = known_start,
    timeout_ms = timeout_ms or 15000,
    maximum_buffer_characters = 32768, maximum_diagnostic_lines = 120,
  })
  if result.reason ~= "prompt" then
    local seen = {}
    for _, line in ipairs(result.lines or {}) do seen[#seen + 1] = "  | " .. tostring(line) end
    error("FATAL: no known answer to '" .. command .. "' within "
          .. tostring(math.floor((timeout_ms or 15000) / 1000)) .. " s (waited for: "
          .. known_start .. "). Lines seen:\n" .. table.concat(seen, "\n")
          .. "\nIf the game printed a new wording, teach activities/kiosk.lua.", 0)
  end
  return result.lines or {}, result
end

-- STUDY kiosk -> { present, markup, mode, reserve, held_pouch, held_bundle }
-- (money in copper Kronars). Known answers: the owner report ("As the
-- owner of this arbitration mechanism") or "Study what?" (no kiosk in
-- this room). Anything else is a stop.
local STUDY_KNOWN = "(?i)As the owner of this arbitration mechanism|^Study what\\?"
local function study()
  local lines = read_known("study kiosk", STUDY_KNOWN)
  local out = { present = false, markup = nil, mode = nil,
                reserve = 0, held_pouch = 0, held_bundle = 0 }
  local in_reserves = false
  for _, line in ipairs(lines) do
    if dr.match("(?i)^Study what\\?", line) then
      return out
    end
    if dr.match("(?i)As the owner of this arbitration mechanism", line) then out.present = true end
    local markup = dr.captures("(?i)The mark(?:up|down) is set to (-?\\d+)%", line)
    if markup then out.markup = tonumber(markup[2]) end
    -- Game wordings (Jang 2026-09-21): "configured to dispense tied gem pouches."
    -- and "configured to dispense tied bundles of skins and pelts." - no "gem"
    -- before "bundles"; the old pattern missed it, rubbed a kiosk already in
    -- bundle mode, and stopped on the pouch answer.
    if dr.match("(?i)configured to dispense tied gem pouches", line) then
      out.mode = "pouch"
    elseif dr.match("(?i)configured to dispense tied bundles", line) then
      out.mode = "bundle"
    end
    if dr.match("(?i)kiosk's current reserves are", line) then in_reserves = true end
    if in_reserves then
      if dr.match("(?i)in reserve for purchases", line) then
        out.reserve = kronars_to_copper(line)
      elseif dr.match("(?i)holds no funds for purchases", line) then
        out.reserve = 0
      elseif dr.match("(?i)Kronars in pouches", line) then
        out.held_pouch = dr.match("(?i)^\\s*No Kronars", line) and 0 or kronars_to_copper(line)
      elseif dr.match("(?i)Kronars in bundles", line) then
        out.held_bundle = dr.match("(?i)^\\s*No Kronars", line) and 0 or kronars_to_copper(line)
      end
    end
  end
  if not out.present then
    error("STUDY kiosk answered with neither the owner report nor 'Study what?' - "
          .. "read the lines and teach kiosk.lua the new shape", 0)
  end
  return out
end

-- CONC (Brachius 2026-09-20: always CONC for the kiosk, never the Active Spells
-- window - only CONC says whether the KIOSK still exists: "within a ...
-- crystalline kiosk" versus "upon you" after a relog) -> { active, present, remaining_minutes }.
-- Known answer: NOT the moon line - it changes with the sky (four wordings by
-- 2026-09-22, "The influence of the three moons is in balance." included).
-- Every CONC seen prints "... spells are favored." second and ends with
-- "Roundtime: 3 sec."; either proves the game answered. The kiosk line is
-- read from the block after it.
local CONC_KNOWN = "(?i)spells are favored\\.|^Roundtime: \\d+ sec\\."
local function conc()
  local lines = read_known("conc", CONC_KNOWN, 12000)
  local out = { active = false, present = false, remaining = nil }
  for _, line in ipairs(lines) do
    if dr.match("(?i)Prosperity in Absentia|Properity in Abstentia", line) then
      out.active = true
      out.present = dr.match("(?i)within a[^.]*crystalline kiosk", line) and true or false
      local caps = dr.captures("(?i)last for about ([^.,]+)", line)
      if caps then out.remaining = duration_minutes(caps[2]) end
    end
  end
  return out
end

---------------------------------------------------------------------------
-- The tessera.
---------------------------------------------------------------------------

local function hand_holding(noun)
  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side]
    if not hand.empty and tostring(hand.noun or "") == noun then return side, hand end
  end
  return nil
end

local function assert_tessera_out()
  local side = hand_holding("tessera")
  if not side then error("the tessera is not in a hand", 0) end
  local hands = dr.hands()
  local other = hands[side == "right" and "left" or "right"]
  if not other.empty then
    error("the tessera is out with '" .. tostring(other.text or other.noun)
          .. "' in the other hand; nothing else may be held with it", 0)
  end
end

local function tessera_out()
  if hand_holding("tessera") then assert_tessera_out() return end
  if not dr.items.hands_empty() then
    error("both hands must be empty before the tessera comes out", 0)
  end
  -- The container is never closed or opened by this script; a closed
  -- container is a hard stop so the closer gets found (Brachius 2026-09-20).
  local got = support.command("get my tessera from my " .. cfg.tessera_container)
  if got.kind ~= "success" then
    error("could not get the tessera from the " .. cfg.tessera_container
          .. ": " .. tostring(got.text or got.match), 0)
  end
  assert_tessera_out()
end

local function tessera_away()
  if not hand_holding("tessera") then return end
  local put = support.command("put my tessera in my " .. cfg.tessera_container)
  if put.kind ~= "success" then
    error("could not put the tessera away (a closed " .. cfg.tessera_container .. " is a hard stop; nothing opens it): " .. tostring(put.text or put.match), 0)
  end
  if hand_holding("tessera") then
    error("the tessera is still in a hand after putting it away", 0)
  end
end

-- Runs fn with the tessera out; whatever happens, the tessera goes away
-- before the error (if any) is re-raised.
local function with_tessera(fn)
  tessera_out()
  local ok, err = pcall(fn)
  tessera_away()
  if not ok then error(err, 0) end
end

---------------------------------------------------------------------------
-- Kiosk commands (explicit lines; an unknown reply times out into a stop).
---------------------------------------------------------------------------

local KIOSK_GONE = "(?i)What were you referring to|I could not find|Study what"

local function kiosk_command(command, patterns, label)
  local result = support.command(command, patterns)
  if result.reason ~= "match" then
    error(label .. " ('" .. command .. "') got no known answer: "
          .. tostring(result.reason), 0)
  end
  return result
end

-- STUDY at the kiosk: walks to the kiosk room first; a "Study what?"
-- there, while CONC says the kiosk exists, is a hard stop (it is somewhere
-- else, or the game changed) - never an empty kiosk.
local function study_here()
  support.walk(cfg.room, "the kiosk room")
  local report = study()
  if not report.present then
    error("STUDY kiosk in the kiosk room answered 'Study what?' although CONC"
          .. " reports the kiosk exists; it is not here. Stopping.", 0)
  end
  return report
end

-- The game says "markup" at 0% and above, "markdown" below (Jang, 2026-09-20).
local function set_markup(target)
  local report = study_here()
  local current = report.markup or 0
  local guard = 0
  while current ~= target do
    guard = guard + 1
    if guard > 20 then error("markup did not settle after 20 steps", 0) end
    local verb = current < target and "pull" or "push"
    local result = kiosk_command(verb .. " kiosk", {
      "(?i)mark(?:up|down) it will pay is set to (-?\\d+)%", KIOSK_GONE,
    }, "markup " .. verb)
    if result.pattern_index ~= 1 then error("the kiosk is gone while setting the markup", 0) end
    current = tonumber(result.captures and result.captures[2]) or current
    dr.wait_roundtime()
  end
  log("markup is " .. tostring(current) .. "%")
end

local function cast_kiosk(label)
  with_tessera(function()
    local ok, why = spells.cast(copy(cfg.spell), copy(cfg.cast))
    if not ok then error(label .. " cast failed: " .. tostring(why), 0) end
  end)
end

-- Ensures a kiosk is up in the kiosk room. Returns "present", "summoned"
-- or "refreshed".
local function ensure_up(force_refresh)
  local state = conc()
  if state.present and state.remaining and not force_refresh
      and state.remaining >= cfg.refresh_when_below then
    return "present"
  end
  support.walk(cfg.room, "the kiosk room")
  if state.present then
    log("refreshing the kiosk (" .. tostring(state.remaining) .. " minutes left)")
    cast_kiosk("refresh")
    return "refreshed"
  end
  log("summoning the kiosk")
  cast_kiosk("summon")
  local after = conc()
  if not after.present then
    error("the kiosk did not appear after the cast (CONC says the spell is "
          .. (after.active and "upon you" or "absent") .. ")", 0)
  end
  set_markup(cfg.markup)
  return "summoned"
end

---------------------------------------------------------------------------
-- Service: tap, top up, sell.
---------------------------------------------------------------------------

local function top_up(report)
  local target = cfg.reserve_plats * 10000
  local shortfall = target - report.reserve
  if shortfall <= 0 or shortfall <= cfg.refill_threshold_plats * 10000 then return false end
  if hand_holding("tessera") then error("the tessera must be away before walking to the bank", 0) end
  -- POKE commits EVERY Kronar on hand and takes no amount, so the pocket
  -- is made exact first: deposit everything at the Crossing bank, then
  -- withdraw only the shortfall (Brachius 2026-09-20). The reserve lands on
  -- the setting whatever he was carrying.
  local plats = math.ceil(shortfall / 10000)
  log("reserve is " .. string.format("%.1f", copper_to_plats(report.reserve))
  .. " plat; banking all Kronars and withdrawing " .. plats .. " plat for the top-up")
  support.walk(cfg.bank_room, "the bank for Kronars")
  dr.money.top_up_platinum(plats)
  support.walk(cfg.room, "the kiosk room")
  with_tessera(function()
    -- POKE commits EVERY Kronar on hand; the quote asks for a repeat within
    -- 10 seconds, and the repeat is the deposit.
    local quote = kiosk_command("poke kiosk", {
      "(?i)repeat the request to confirm", KIOSK_GONE,
    }, "poke")
    if quote.pattern_index ~= 1 then error("the kiosk is gone while poking", 0) end
    local deposit = kiosk_command("poke kiosk", {
      "(?i)chimes merrily|drop some Kronars into the crystalline kiosk",
      "(?i)repeat the request to confirm", KIOSK_GONE,
    }, "poke confirm")
    if deposit.pattern_index ~= 1 then
      error("the POKE confirm did not deposit: " .. tostring(deposit.text or deposit.match), 0)
    end
    dr.wait_roundtime()
  end)
  return true
end

local function ensure_finesse()
  if not cfg.finesse then return end
  local name = dr.configuration.text(cfg.finesse.name)
  if name == "" or spells.active()[name] then return end
  local ok, why = spells.cast(copy(cfg.finesse), copy(cfg.cast))
  if not ok then error("Could not cast " .. name .. ": " .. tostring(why), 0) end
end

-- Sells whatever TAP put in the free hand, right away (Brachius 2026-09-20:
-- no container, no later get): a bundle at the furrier, a gem pouch at
-- the gem buyer ("gem" is the only adjective the game takes for a
-- crystalline gem pouch). The tessera is away before any walk.
local SALE_ARMS = {
  "(?i)You sell|hands you|offers you|(?:ponders over the bundle|sorts through it"
    .. "|gives it a close inspection|takes the).*\\byou\\b",
  "(?i)worthless thing|not interested|I could not find|Sell to whom|What were you referring",
}

local function tidy_hands_after_sale()
  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side]
    if not hand.empty and tostring(hand.noun) == "rope" then
      -- The furrier hands the rope back; a crystalline rope is always trash.
      dr.items.dispose_trash("rope")
    elseif not hand.empty and tostring(hand.noun) ~= "tessera" then
      error("after the sale a " .. tostring(hand.noun) .. " is still in hand; nothing was configured for it", 0)
    end
  end
end

local function sell_from_hand(mode)
  if hand_holding("tessera") then error("the tessera must be away before selling", 0) end
  ensure_finesse()
  local sale
  if mode == "bundle" then
    support.walk(cfg.furrier_room, "the furrier")
    sale = support.command("sell my bundle", SALE_ARMS)
  else
    support.walk(cfg.gem_buyer, "the gem buyer")
    if cfg.gem_buyer_entry ~= "" then
      support.command(cfg.gem_buyer_entry, { "(?i)You go|You step|Obvious exits" })
    end
    sale = support.command("sell my gem pouch", SALE_ARMS)
  end
  if sale.reason ~= "match" or sale.pattern_index ~= 1 then
    error("the " .. mode .. " did not sell: " .. tostring(sale.text or sale.match or sale.reason), 0)
  end
  dr.wait_roundtime()
  tidy_hands_after_sale()
end

-- One TAP in the given mode: true when an item came out (now in the free
-- hand), false when the kiosk holds nothing of that kind.
local function tap_one(mode, report)
  if report.mode ~= mode then
    local rubbed = kiosk_command("rub kiosk", {
      "(?i)now set to pay out (bundle|pouch) sales", KIOSK_GONE,
    }, "rub")
    if rubbed.pattern_index ~= 1 then error("the kiosk is gone while rubbing", 0) end
    report.mode = rubbed.captures and rubbed.captures[2] or mode
    if report.mode ~= mode then error("rub did not switch the kiosk to " .. mode .. " mode", 0) end
  end
  -- Two ways an item comes out: the usual "revealing a crystalline bundle
  -- ..., which you remove." and the Negotiants' tendrils ("... explodes
  -- into a flurry of crystalline tendrils! The tendrils lash about
  -- chaotically, place a crystalline bundle in your hand, and withdraw
  -- ...", Jang 2026-09-22: unknown then, 15 s timeout, the step was
  -- abandoned and the bundle stowed into the backpack unsold).
  local tapped = kiosk_command("tap kiosk", {
    "(?i)which you remove|place a crystalline (?:bundle|pouch) in your hand",
    "(?i)no held liabilities",
    "(?i)do not have an available appendage", KIOSK_GONE,
  }, "tap")
  dr.wait_roundtime()
  if tapped.pattern_index == 2 then return false end
  if tapped.pattern_index == 3 then error("both hands full while tapping the kiosk", 0) end
  if tapped.pattern_index == 4 then error("the kiosk is gone while tapping", 0) end
  return true
end

-- Tap-and-sell until the kiosk holds no more of this kind. Each round:
-- tessera out, one TAP, tessera away, sell from the hand, back, STUDY.
local function drain(mode, report)
  local sold = 0
  local held = (mode == "bundle") and report.held_bundle or report.held_pouch
  while held > 0 do
    if sold >= 40 then error("40 rounds of tapping without the kiosk running dry", 0) end
    local came_out = false
    with_tessera(function() came_out = tap_one(mode, report) end)
    if not came_out then break end
    sell_from_hand(mode)
    sold = sold + 1
    report = study_here()
    held = (mode == "bundle") and report.held_bundle or report.held_pouch
  end
  return sold, report
end

local function service()
  local up = ensure_up(false)
  local report = study_here()
  if report.markup ~= nil and report.markup ~= cfg.markup then
    set_markup(cfg.markup)
    report = study_here()
  end
  local bundles, pouches = 0, 0
  bundles, report = drain("bundle", report)
  pouches, report = drain("pouch", report)
  local topped = top_up(report)
  -- master-train accepts a fixed status set; what happened is in `kiosk`.
  return { ok = true, status = "complete", serviced = true, kiosk = up,
           bundles_sold = bundles, pouches_sold = pouches,
           topped_up = topped, reserve_plats = copper_to_plats(report.reserve) }
end

---------------------------------------------------------------------------
-- Modes.
---------------------------------------------------------------------------

if mode == "help" then
  log("kiosk: the Trader kiosk (Prosperity in Absentia)")
  log("  .kiosk            put the kiosk up in the kiosk room (or refresh it)")
  log("  .kiosk maintain   refresh it when it is close to expiring")
  log("  .kiosk service    tap what it holds, top up the reserve, sell the bundles")
  log("  .kiosk status     CONC and STUDY, printed")
  return { ok = true, status = "help" }
end

if hand_holding("tessera") then
  error("the tessera is already in a hand; put it away before running kiosk", 0)
end

if mode == "status" then
  local state = conc()
  log("spell " .. (state.active and "active" or "absent") .. "; kiosk "
      .. (state.present and "present" or "absent") .. "; "
      .. tostring(state.remaining) .. " minutes left")
  if state.present then
    local report = study_here()
    log(string.format("markup %s%%; mode %s; reserve %.2f plat; held pouches %.2f plat; held bundles %.2f plat",
      tostring(report.markup), tostring(report.mode), copper_to_plats(report.reserve),
      copper_to_plats(report.held_pouch), copper_to_plats(report.held_bundle)))
  end
  return { ok = true, status = "status", conc = state }
end

if mode == "maintain" then
  return { ok = true, status = "complete", kiosk = ensure_up(false) }
end

if mode == "service" then
  return service()
end

if mode == "summon" or mode == "refresh" then
  local up = ensure_up(mode == "refresh")
  -- Startup checks the markup AND the reserve even on a kiosk that was
  -- already standing: a kiosk summoned by hand starts at 0% with no coin
  -- (Brachius 2026-09-20). Same steps as the service, minus the tapping.
  local report = study_here()
  if report.markup ~= nil and report.markup ~= cfg.markup then
    set_markup(cfg.markup)
    report = study_here()
  end
  local topped = top_up(report)
  return { ok = true, status = "complete", kiosk = up, topped_up = topped,
           reserve_plats = copper_to_plats(report.reserve) }
end

error("kiosk: unknown mode '" .. mode .. "' (summon | maintain | service | status | help)", 0)
