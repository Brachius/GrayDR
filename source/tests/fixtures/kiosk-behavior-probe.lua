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
-- The Trader kiosk activity (activities/kiosk.lua) against stand-ins: STUDY
-- and CONC parsing, the tessera law (nothing but kiosk commands while it is
-- out, away before any walk), tap -> stow -> tap-until-dry, the bank top-up
-- with the POKE quote + confirm, Finesse before the furrier, the rope trashed.
local support = dr.activity_support
assert(dr.activities.exists("kiosk"), "kiosk activity is not registered")

local real_log = dr.log
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.wait_prep = function() end
dr.log = function() end
dr.character = function() return "Jang" end
dr.state = function() return { room = { number = "2032019" } } end

local config = {
  guild = "Trader",
  finesse_spell = { name = "Finesse", abbrev = "fin", mana = 33, cambrinth = "66" },
  cast = { cambrinth = "cambrinth prism", cambrinth_cap = 108,
           stored_cambrinth = false, cambrinth_invoke_exact_amount = true },
  kiosk_enabled = true, kiosk_room = 2030017, kiosk_markup = -10, kiosk_reserve_plats = 200,
  kiosk_refill_threshold_plats = 0, kiosk_bank_room = 19104,
  kiosk_refresh_when_below_minutes = 60, kiosk_tessera_container = "backpack",
  kiosk_furrier_room = 2014542, gem_buyer_room = 2010007, gem_buyer_entry = "go door",
  kiosk_spell = { name = "Prosperity in Absentia", abbrev = "pria", mana = 50, cambrinth = "50" },
}
dr.settings.get = function(id)
  if id == "activities.trading_train" then return config, nil end
  return nil, "unknown_setting"
end

-- World state.
local empty = { empty = true, id = "", noun = "", text = "" }
local hands = { right = empty, left = empty }
local function hold(side, noun, id)
  hands[side] = { empty = false, id = id, noun = noun, text = "a " .. noun }
end
local function release(side) hands[side] = empty end
dr.hands = function() return { right = hands.right, left = hands.left } end
dr.items.hands_empty = function() return hands.right.empty and hands.left.empty end

local world = {
  present = true, remaining = "seven anlaen", markup = -10, mode = "pouch",
  reserve = "150 platinum, 2 gold and 4 silver Kronars",
  held_pouch = "No Kronars", held_bundle = "5 platinum, 6 gold, 9 silver, 8 bronze, and 7 copper Kronars",
  bundles_in_duffel = 0, active = {},
}

local sent = {}           -- every command in order
local tessera_out_sends = {}  -- commands sent while a hand held the tessera
local walks, casts, withdrawals, trashed = {}, {}, {}, {}
local function record(command)
  sent[#sent + 1] = command
  if hands.right.noun == "tessera" or hands.left.noun == "tessera" then
    tessera_out_sends[#tessera_out_sends + 1] = command
  end
end

local function study_lines()
  if not world.present or world.study_gone then return { "Study what?" } end
  return {
    "As you examine your kiosk, a silvery-voiced message ringing of glass and order echoes in your mind.  As the owner of this arbitration mechanism, the following interactions are available to you:",
    "   PULL - Increase the markup in 5% increments, to a maximum of 80%.",
    "You note that your kiosk is currently configured to dispense tied " .. (world.mode == "pouch" and "gem pouches" or "bundles of skins and pelts") .. ".",
    "During this kiosk's trading session, it has purchased the following:",
    "  2 gold, 5 silver and 2 bronze Kronars in pouches.",
    "  No Kronars in bundles.",
    "  The " .. (world.markup < 0 and "markdown" or "markup") .. " is set to " .. tostring(world.markup) .. "%.",
    "Finally, your kiosk's current reserves are:",
    "  It holds " .. world.reserve .. " in reserve for purchases.",
    "  " .. world.held_pouch .. " in pouches.",
    "  " .. world.held_bundle .. " in bundles.",
    "Flowing like water, the kiosk returns to its normal form.",
    "Roundtime: 5 sec.",
  }
end
local function conc_lines()
  if world.present then
    return { "The influence of the three moons is in balance.",
             "Fabrication and Illusion spells are favored.",
             "You sense your Properity in Abstentia spell within a stellate crystalline kiosk, which will last for about "
             .. world.remaining .. ".  It is deployed at [Beside the Jademist River, The Road to Shard], though is illiquid.",
             "Roundtime: 3 sec." }
  end
  return { "Yavash and Xibar are dominant, while Katamba's influence is strong.",
           "Fabrication and Illusion spells are favored.",
           "You sense the Prosperity in Absentia spell upon you, which will last for about two hundred thirty roisaen.",
           "Roundtime: 3 sec." }
end

-- Block reads (STUDY, CONC) come through dr.command.
dr.command = function(command, patterns, options)
  record(command)
  assert(options and options.complete_on_prompt == true, "block reads ask for the prompt: " .. command)
  assert(type(options.prompt_after) == "string" and options.prompt_after ~= "", "block reads wait on a known line: " .. command)
  local known = false
  for _, line in ipairs(command == "study kiosk" and study_lines() or conc_lines()) do
    if dr.match(options.prompt_after, line) then known = true end
  end
  if not known then return { reason = "timeout", lines = command == "study kiosk" and study_lines() or conc_lines() } end
  if command == "study kiosk" then return { reason = "prompt", lines = study_lines() } end
  if command == "conc" then return { reason = "prompt", lines = conc_lines() } end
  error("unexpected block read: " .. command)
end

local function hit(index, text, captures)
  return { reason = "match", pattern_index = index, match = text, text = text, captures = captures }
end
local function registry(kind, text) return { reason = "match", kind = kind, text = text, match = text } end

local next_id = 700
support.command = function(command, patterns)
  record(command)
  if patterns == nil then
    -- registry sends
    if command == "open my backpack" then return registry("failure", "That is already open.") end
    if command == "close my backpack" then return registry("success", "You close your backpack.") end
    if command == "get my tessera from my backpack" then
      hold("right", "tessera", "1"); return registry("success", "You get a clear tessera from inside your silk backpack.")
    end
    if command == "put my tessera in my backpack" then
      release("right"); return registry("success", "You put your tessera in your silk backpack.")
    end
    error("unexpected registry send: " .. command)
  end
  if command == "rub kiosk" then
    world.mode = world.mode == "pouch" and "bundle" or "pouch"
    return hit(1, "It is now set to pay out " .. world.mode .. " sales.", { nil, world.mode })
  end
  if command == "tap kiosk" then
    if world.mode == "bundle" and world.held_bundle ~= "No Kronars" then
      world.held_bundle = "No Kronars"
      next_id = next_id + 1; hold("left", "bundle", tostring(next_id))
      world.bundles_in_duffel = 0
      if world.tendrils then
        return hit(1, "Suddenly, your head fills with the psychic backlash of the Negotiants' chatter, \"... PRODUCING-SUMMONING MATURED ASSET FOR DISBURSEMENT ATTRIBUTION OF ILLIQUID VESTED INFLUENCE-MODEL ...\", and the crystalline kiosk explodes into a flurry of crystalline tendrils! The tendrils lash about chaotically, place a crystalline bundle in your hand, and withdraw back into the crystalline kiosk. The kiosk resettles into its normal form.")
      end
      return hit(1, "revealing a crystalline bundle dusted in frost, which you remove.")
    end
    return hit(2, "\"There are no held liabilities to render for bundle sales at this time.\"")
  end
  if string.find(command, "put #", 1, true) == 1 then
    for _, side in ipairs({ "right", "left" }) do
      if not hands[side].empty and command == "put #" .. hands[side].id .. " in my duffel bag" then
        if hands[side].noun == "bundle" then world.bundles_in_duffel = world.bundles_in_duffel + 1 end
        release(side)
        return hit(1, "You put your bundle in your duffel bag.")
      end
    end
    error("put of an item not in hand: " .. command)
  end
  if command == "poke kiosk" then
    if world.poke_quoted then
      world.poke_quoted = false; world.reserve = "200 platinum, 2 gold and 4 silver Kronars"
      return hit(1, "After a brief moment, the kiosk pulses with soft light and chimes merrily.")
    end
    world.poke_quoted = true
    return hit(1, "\"...repeat the request to confirm your intention.\"")
  end
  if command == "pull kiosk" or command == "push kiosk" then
    world.markup = world.markup + (command == "pull kiosk" and 5 or -5)
    return hit(1, "indicating the " .. (world.markup < 0 and "markdown" or "markup") .. " it will pay is set to " .. world.markup .. "%.", { nil, tostring(world.markup) })
  end
  if command == "get my crystalline bundle from my duffel bag" then
    if world.bundles_in_duffel > 0 then
      world.bundles_in_duffel = world.bundles_in_duffel - 1
      next_id = next_id + 1; hold("left", "bundle", tostring(next_id))
      return hit(1, "You get a crystalline tight bundle from inside your duffel bag.")
    end
    return hit(2, "What were you referring to?")
  end
  if command == "sell my bundle" then
    assert(hands.left.noun == "bundle", "a bundle must be in hand to sell")
    release("left"); next_id = next_id + 1; hold("left", "rope", tostring(next_id))
    return hit(1, "Tremagis separates the bundle and sorts through it carefully, then hands you 57948 Dokoras, along with your rope.")
  end
  error("unexpected patterned send: " .. command)
end

support.walk = function(room, label) walks[#walks + 1] = room end
dr.spells.active = function() return world.active end
dr.spells.cast = function(def, cfg)
  casts[#casts + 1] = def.name
  if def.name == "Prosperity in Absentia" then world.present = true; world.markup = 0; world.remaining = "seven anlaen" end
  world.active[def.name] = 100
  return true
end
dr.money.withdraw = function(amount) withdrawals[#withdrawals + 1] = amount return true, "ok" end
local kronars_on_hand = 0
local deposits = 0
dr.money.deposit_all = function() deposits = deposits + 1 return true, "ok" end
dr.money.wealth_copper = function(currency) assert(currency == "Kronars") return kronars_on_hand end
dr.items.dispose_trash = function(item)
  trashed[#trashed + 1] = item
  for _, side in ipairs({ "right", "left" }) do
    if not hands[side].empty and hands[side].noun == item then release(side) end
  end
  return true
end

local function index_of(command)
  for i, c in ipairs(sent) do if c == command then return i end end
  return nil
end

-- 1. Service: tap the held bundle value, top up 50 plat, sell the bundle.
local result = dr.activities.run("kiosk", { argv = { "service" }, arguments = "service" })
assert(result.ok, tostring(result.error))
assert(result.status == "complete" and result.serviced == true and result.kiosk == "present", tostring(result.status))
assert(result.bundles_sold == 1 and result.pouches_sold == 0 and result.topped_up == true,
       "bundles=" .. tostring(result.bundles_sold) .. " pouches=" .. tostring(result.pouches_sold) .. " topped=" .. tostring(result.topped_up))
for _, c in ipairs(sent) do assert(string.find(c, "put #", 1, true) ~= 1, "nothing is stowed: " .. c) end
assert(index_of("tap kiosk") < index_of("sell my bundle") and index_of("put my tessera in my backpack") < index_of("sell my bundle"),
       "tap, tessera away, then sell straight from the hand")
assert(index_of("rub kiosk") and index_of("tap kiosk"), "rub then tap")
assert(index_of("rub kiosk") < index_of("tap kiosk"))
assert(withdrawals[1] == "50 platinum", tostring(withdrawals[1]))
assert(table.concat(walks, ",") == "2030017,2014542,2030017,19104,2030017", table.concat(walks, ","))
assert(casts[1] == "Finesse", "Finesse is cast before the furrier: " .. tostring(casts[1]))
assert(trashed[1] == "rope", "the crystalline rope is trash")
assert(dr.items.hands_empty(), "hands end empty")
for _, command in ipairs(tessera_out_sends) do
  assert(command == "rub kiosk" or command == "tap kiosk" or command == "poke kiosk"
         or command == "put my tessera in my backpack",
         "sent while the tessera was out: " .. command)
end
local pokes = 0
for _, c in ipairs(sent) do if c == "poke kiosk" then pokes = pokes + 1 end end
assert(pokes == 2, "POKE is quoted then confirmed")

-- 1b. Coins on hand never shortcut the bank: everything is deposited at
-- the Crossing bank first, then exactly the shortfall is withdrawn, so the
-- reserve lands on the setting (Brachius 2026-09-20).
sent, walks, withdrawals, deposits = {}, {}, {}, 0
world.reserve = "150 platinum Kronars"; world.held_bundle = "No Kronars"
kronars_on_hand = 60 * 10000
result = dr.activities.run("kiosk", { argv = { "service" }, arguments = "service" })
assert(result.ok and result.topped_up == true, tostring(result.error))
assert(deposits == 1 and withdrawals[1] == "50 platinum", "deposit all, then the shortfall: " .. tostring(withdrawals[1]))
local bank_walks = 0
for _, room in ipairs(walks) do if room == 19104 then bank_walks = bank_walks + 1 end end
assert(bank_walks == 1, "one bank walk")
assert(index_of("poke kiosk") > 0, "POKE after the bank")
kronars_on_hand = 0

-- 1c. STUDY in the kiosk room answers 'Study what?' while CONC says the
-- kiosk exists: a hard stop, never an empty kiosk.
world.study_gone = true
local ok_gone, err_gone = pcall(dr.activities.run, "kiosk", { argv = { "service" }, arguments = "service" })
local gone_result = ok_gone and err_gone or nil
assert((not ok_gone) or (type(gone_result) == "table" and gone_result.ok ~= true),
       "a missing kiosk at the kiosk room must stop")
world.study_gone = false

-- 2. Summon: the kiosk is gone (CONC says 'upon you'); cast in the kiosk
-- room, then push the markup from 0 down to -10.
sent, walks, casts = {}, {}, {}
world.present = false
result = dr.activities.run("kiosk", { argv = { "summon" }, arguments = "summon" })
assert(result.ok and result.status == "complete" and result.kiosk == "summoned", tostring(result.kiosk) .. " " .. tostring(result.error))
assert(walks[1] == 2030017 and casts[1] == "Prosperity in Absentia")
assert(world.markup == -10, "markup pushed to " .. tostring(world.markup))
local pushes = 0
for _, c in ipairs(sent) do if c == "push kiosk" then pushes = pushes + 1 end end
assert(pushes == 2, "two pushes from 0% to -10%")
assert(index_of("get my tessera from my backpack") < index_of("put my tessera in my backpack"))

-- 2b. Summon (master-train startup) with the kiosk ALREADY standing at 0%
-- and short of coin: no cast, but STUDY, the pushes down to -10, and the
-- top-up (bank, then POKE quote + confirm) (Brachius 2026-09-20).
sent, walks, casts, withdrawals = {}, {}, {}, {}
world.markup = 0; world.reserve = "20 platinum Kronars"; kronars_on_hand = 0
result = dr.activities.run("kiosk", { argv = { "summon" }, arguments = "summon" })
assert(result.ok and result.status == "complete" and result.kiosk == "present", tostring(result.kiosk) .. " " .. tostring(result.error))
assert(#casts == 0, "no cast when the kiosk is up")
assert(index_of("study kiosk"), "startup studies a standing kiosk")
assert(world.markup == -10, "startup pushed the markup to " .. tostring(world.markup))
assert(result.topped_up == true and withdrawals[1] == "180 platinum", "startup tops the reserve up: " .. tostring(withdrawals[1]))
local startup_pokes = 0
for _, c in ipairs(sent) do if c == "poke kiosk" then startup_pokes = startup_pokes + 1 end end
assert(startup_pokes == 2, "POKE quoted then confirmed at startup")
-- Already at the setting and full: STUDY only, nothing pushed, no POKE.
sent, walks, casts, withdrawals = {}, {}, {}, {}
result = dr.activities.run("kiosk", { argv = { "summon" }, arguments = "summon" })
assert(result.ok and result.kiosk == "present" and result.topped_up == false)
for _, c in ipairs(sent) do assert(c ~= "push kiosk" and c ~= "pull kiosk" and c ~= "poke kiosk", "nothing to change: " .. c) end

-- 2b. The tendrils wording (Jang 2026-09-22) is a bundle in hand like any
-- other: sold at the furrier, nothing stowed.
world.tendrils = true
world.held_bundle = "50 platinum, 8 gold, 5 silver, and 6 copper Kronars"
world.mode = "pouch"
sent, walks, casts, withdrawals = {}, {}, {}, {}
result = dr.activities.run("kiosk", { argv = { "service" }, arguments = "service" })
assert(result.ok and result.bundles_sold == 1, "tendrils bundle sold: " .. tostring(result.error or result.bundles_sold))
assert(index_of("tap kiosk") < index_of("sell my bundle"), "tap then sell")
for _, c in ipairs(sent) do assert(string.find(c, "put #", 1, true) ~= 1 and c ~= "stow left", "nothing is stowed: " .. c) end
world.tendrils = false

-- 3. Maintain: plenty of time left -> nothing sent but CONC.
sent, walks, casts = {}, {}, {}
result = dr.activities.run("kiosk", { argv = { "maintain" }, arguments = "maintain" })
assert(result.ok and result.status == "complete" and result.kiosk == "present" and #walks == 0 and #casts == 0)
-- Under the refresh line ("one anlas" = 30 minutes) -> walk and recast.
world.remaining = "one anlas"
result = dr.activities.run("kiosk", { argv = { "maintain" }, arguments = "maintain" })
assert(result.ok and result.status == "complete" and result.kiosk == "refreshed" and walks[1] == 2030017 and casts[1] == "Prosperity in Absentia",
       tostring(result.kiosk))
-- Hyphenated roisaen (live 2026-09-23: "eighty-two roisaen" read as 0 and
-- recast every time). 82 minutes is above the 60 line: nothing but CONC.
world.remaining = "eighty-two roisaen"
sent, walks, casts = {}, {}, {}
result = dr.activities.run("kiosk", { argv = { "maintain" }, arguments = "maintain" })
assert(result.ok and result.kiosk == "present" and #walks == 0 and #casts == 0,
       "eighty-two roisaen is 82 minutes: " .. tostring(result.kiosk))
-- Fifty-eight is under the line -> recast.
world.remaining = "fifty-eight roisaen"
sent, walks, casts = {}, {}, {}
result = dr.activities.run("kiosk", { argv = { "maintain" }, arguments = "maintain" })
assert(result.ok and result.kiosk == "refreshed" and #casts == 1,
       "fifty-eight roisaen is 58 minutes: " .. tostring(result.kiosk))

dr.log = real_log
dr.log("kiosk-behavior-probe: ok")
