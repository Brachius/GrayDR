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
-- sell-loot's Trader-kiosk branch (Brachius 2026-09-20): a hunter with skins
-- walks to the kiosk room first, removes the bundle, GIVEs it to the kiosk
-- (quote, then the confirm within 10 seconds), waits for the full sale line
-- and wears the now-empty bundle again. No kiosk there -> the furrier as
-- before. A partial sale or an empty reserve is a hard stop. Every send
-- answers only on a line the game says to us; anything else is a stop.
assert(dr.activities.exists("sell-loot"), "sell-loot activity is not registered")

local settings = {
  ["character.home_town"] = "Shard",
  ["activities.sell_bundle"] = true,
  ["activities.sell_gem_pouch"] = false,
  ["activities.sell_skip_bank"] = true,
  ["activities.sell_skip_exchange"] = true,
  ["activities.keep_platinum"] = 20,
  ["activities.sell_bundle_to_kiosk"] = true,
  ["activities.kiosk_room"] = 2030017,
  ["activities.sell_kiosk_markup"] = 0,
  ["activities.sell_kiosk_strict_markup"] = false,
}
dr.settings.get = function(id)
  if settings[id] == nil then return nil, "unknown_setting" end
  return settings[id]
end

local real_log = dr.log
dr.log = function() end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.spells.release_invisibility = function() end
dr.money.deposit_all = function() return true end
dr.money.withdraw = function() return true end
dr.state = function() return { room = { number = 2030017, players = "" } } end

-- World: the kiosk's state and the hands.
local world = { kiosk = "present", skins = 12, worn = true, gives = 0, markup = -10 }
local empty = { empty = true, id = "", noun = "", text = "" }
local hands = { right = empty, left = empty }
dr.hands = function() return { right = hands.right, left = hands.left } end
dr.items.hands_empty = function() return hands.right.empty and hands.left.empty end

local sent, walks = {}, {}
dr.activity_support.walk = function(room) walks[#walks + 1] = room end

local function quote_line()
  return "The crystalline kiosk chimes and a silvery-voiced message ringing of glass and order echoes in your mind, \"The crystalline kiosk will purchase the bundle for 5 platinum, 6 gold, 9 silver, 8 bronze, and 7 copper Kronars based on the "
    .. (world.markup < 0 and "markdown" or "markup") .. " of " .. world.markup .. "%.\""
end
local PARTIAL = "A silvery-voiced message ringing of glass and order echoes in your mind, \"The assessed value of this asset exceeds available influence-reserves.  Partial acquisition authorized.  Exchange is permitted up to 2 gold and 6 silver Kronars, and the bundle will retain any unexchanged value within reasonable rounding calculations.\""
local WORTHLESS = "A silvery-voice message ringing of glass and order echoes in your mind, \"The assessed value of this asset is within range of empty-null.  Increase its worth to natural numerical evaluation corresponding to a minimum of 1 gold Kronar prior to repeating request.\""
local DRY = "A silvery-voiced message ringing of glass and order echoes in your mind, \"The kiosk is presently holding below the minimum held fiat-value corresponding to 1 gold Kronar and the value of this asset exceeds allowed influence-reserves.  Acquisition cannot proceed without additional allocation.\""

-- What the game answers to each command, one line per element.
local function lines_for(command)
  if command == "study kiosk" then
    error("hunters never STUDY the kiosk (Brachius 2026-09-20)")
    if world.kiosk == "absent" then return { "Study what?" } end
    return {
      "As you are not a Trader, a jaggedly dendritic crystalline kiosk rearranges slightly and displays that its "
        .. (world.markup < 0 and "markdown" or "markup") .. " is set to " .. world.markup .. "%.",
      "The kiosk also indicates that it is actively buying pouches and bundles if it has enough coins to support the sale.",
      "Roundtime: 5 sec.",
    }
  elseif command == "count my bundle" then
    return { "You flip through a tight bundle and find " .. world.skins .. " skins in it." }
  elseif command == "remove my bundle" then
    if not world.worn then return { "Remove what?" } end
    world.worn = false; hands.left = { empty = false, id = "701", noun = "bundle", text = "a tight bundle" }
    return { "You remove a tight bundle from your shoulders." }
  elseif command == "give kiosk" then
    if world.kiosk == "absent" then return { "What were you referring to?" } end
    if world.kiosk == "gone" then return { "What is it you're trying to give?" } end
    if world.kiosk == "partial" then return { PARTIAL, quote_line(), "[Repeat the command within 10 seconds to proceed.]" } end
    if world.kiosk == "dry" then return { DRY } end
    if world.kiosk == "worthless" then return { WORTHLESS } end
    world.gives = world.gives + 1
    if world.gives % 2 == 1 then return { quote_line(), "[Repeat the command within 10 seconds to proceed.]" } end
    world.skins = 0
    hands.left = { empty = false, id = "701", noun = "bundle", text = "a lumpy bundle" }
    return {
      "A monoclinic crystalline kiosk ripples like water, and the surface spirals open, revealing an empty interior chamber.  You place your bundle into the crystalline kiosk, which chimes and closes seamlessly.  After a brief moment, the kiosk pulses with soft light and a tidy pile of 5 platinum, 6 gold, 9 silver, 8 bronze, and 7 copper Kronars rises from its surface, which you quickly pocket.",
      "Retrieving your now empty bundle, you notice that it is covered in a layer of melting frost.",
      "Roundtime: 6 sec.",
    }
  elseif command == "wear my bundle" then
    if hands.left.noun ~= "bundle" then return { "Wear what?" } end
    hands.left = empty; world.worn = true
    return { "You drape a lumpy bundle around your shoulders." }
  elseif command == "sell my bundle" then
    assert(hands.left.noun == "bundle", "the furrier needs the bundle in hand")
    world.skins = 0
    hands.left = { empty = false, id = "702", noun = "rope", text = "a bundling rope" }
    return {
      "You ask Tremagis to buy a tight bundle.",
      "Tremagis separates the bundle and sorts through it carefully, then hands you 57948 Dokoras, along with your rope.",
      "Tremagis says, \"And there's your rope back again.\"",
    }
  elseif string.find(command, "stow #", 1, true) == 1 then
    hands.left = empty
    return { "You put your rope in your backpack." }
  end
  error("the probe has no answer for: " .. command)
end

-- The send door's verdict: the first line that matches any pattern wins.
local function answer(command, patterns, options)
  local lines = lines_for(command)
  for _, line in ipairs(lines) do
    for index, pattern in ipairs(patterns) do
      if dr.match(pattern, line) then
        return { reason = "match", pattern_index = index, match = line, text = line,
                 captures = dr.captures(pattern, line), lines = lines }
      end
    end
  end
  return { reason = "timeout", lines = lines }
end
local BUNDLE_SENDS = { ["study kiosk"] = true, ["count my bundle"] = true, ["remove my bundle"] = true, ["give kiosk"] = true,
                       ["wear my bundle"] = true, ["sell my bundle"] = true }
dr.activity_support.command = function(command, patterns, options)
  sent[#sent + 1] = command
  if BUNDLE_SENDS[command] or string.find(command, "stow #", 1, true) == 1 then
    assert(type(patterns) == "table" and #patterns >= 1, "every bundle send names its lines: " .. command)
  end
  if patterns == nil then return { reason = "match", kind = "success" } end
  return answer(command, patterns, options)
end
dr.command = function(command, patterns, options)
  sent[#sent + 1] = command
  if patterns and #patterns > 0 then return answer(command, patterns, options) end
  return { reason = "prompt", lines = {} }
end

local function count(command)
  local n = 0
  for _, c in ipairs(sent) do if c == command then n = n + 1 end end
  return n
end
local function index_of(command)
  for i, c in ipairs(sent) do if c == command then return i end end
  return nil
end
local function run()
  sent, walks = {}, {}
  world.gives = 0; world.skins = 12; world.worn = true
  hands.right, hands.left = empty, empty
  return pcall(dr.activities.run, "sell-loot", { argv = {} })
end

-- 1. Kiosk present: kiosk room, remove, give (quote), give (sale), wear.
world.kiosk = "present"
local ok, result = run()
assert(ok, tostring(result))
assert(result.ok and result.sold_bundle == true, tostring(result.error))
assert(walks[1] == 2030017, "the kiosk room first, got " .. tostring(walks[1]))
assert(count("give kiosk") == 2, "quote then confirm: " .. count("give kiosk"))
assert(count("study kiosk") == 0, "no study")
assert(index_of("remove my bundle") < index_of("give kiosk"), "remove before give")
assert(index_of("wear my bundle") and index_of("wear my bundle") > index_of("give kiosk"), "wear after the sale")
assert(count("sell my bundle") == 0, "no furrier sale when the kiosk bought it")
for _, room in ipairs(walks) do assert(room ~= 2014542, "no tannery walk when the kiosk bought it") end
assert(world.worn and hands.left.empty, "the empty bundle is worn again")

-- 2. No kiosk in the room: the give answers "What were you referring to?";
-- the bundle, already in hand, goes to the furrier as before.
world.kiosk = "absent"
ok, result = run()
assert(ok, tostring(result))
assert(result.ok and result.sold_bundle == true, tostring(result.error))
assert(walks[1] == 2030017 and walks[2] == 2014542, table.concat(walks, ","))
assert(count("give kiosk") == 1 and count("remove my bundle") == 1, "one give, one remove")
assert(count("sell my bundle") == 1, "the furrier sale")
assert(hands.left.empty, "the rope was stowed")

-- 2a. The live answer with the kiosk gone (Draegoth 2026-11-05): the same trip
-- to the furrier, and the rest of sell-loot runs.
world.kiosk = "gone"
ok, result = run()
assert(ok, tostring(result))
assert(result.ok and result.sold_bundle == true, tostring(result.error))
assert(walks[1] == 2030017 and walks[2] == 2014542, table.concat(walks, ","))
assert(count("give kiosk") == 1 and count("remove my bundle") == 1, "one give, one remove")
assert(count("sell my bundle") == 1, "the furrier sale")
assert(hands.left.empty, "the rope was stowed")

-- 2b. Wrong markup (5% above the accepted 0%): not our kiosk -> furrier.
world.kiosk = "present"; world.markup = 5
ok, result = run()
assert(ok and result.ok and result.sold_bundle == true, tostring(ok and result.error or result))
assert(count("give kiosk") == 1 and count("sell my bundle") == 1, "a 5% quote is not ours: no confirm")
-- Below the accepted number is fine when not strict.
world.markup = -5
ok, result = run()
assert(ok and result.ok and count("give kiosk") == 2 and count("sell my bundle") == 0, "-5% is at or below 0%")

-- 2c. Strict: only the exact number.
settings["activities.sell_kiosk_strict_markup"] = true
world.markup = -10
ok, result = run()
assert(ok and result.ok and count("give kiosk") == 1 and count("sell my bundle") == 1, "strict 0% rejects -10%: no confirm")
settings["activities.sell_kiosk_markup"] = -10
ok, result = run()
assert(ok and result.ok and count("give kiosk") == 2 and count("sell my bundle") == 0, "strict -10% takes -10%")
settings["activities.sell_kiosk_strict_markup"] = false
settings["activities.sell_kiosk_markup"] = 0

-- 2d. Worth under 1 gold (live 2026-09-22): wear the bundle back on, keep
-- the skins, no furrier, no stop, the rest of sell-loot goes on.
world.kiosk = "worthless"
ok, result = run()
assert(ok, tostring(result))
assert(result.ok and result.sold_bundle == false, tostring(result.error))
assert(count("give kiosk") == 1 and count("remove my bundle") == 1, "one give, one remove")
assert(count("sell my bundle") == 0, "no furrier for a bundle under 1 gold")
for _, room in ipairs(walks) do assert(room ~= 2014542, "no tannery walk for a bundle under 1 gold") end
assert(index_of("wear my bundle") and index_of("wear my bundle") > index_of("give kiosk"), "the bundle goes back on")
assert(world.worn and hands.left.empty and world.skins == 12, "skins kept in the worn bundle")

-- 3. Partial acquisition (reserve short): no confirm, the whole bundle
-- goes to the furrier (Brachius 2026-09-20: never a stop for the hunter).
world.kiosk = "partial"
ok, result = run()
assert(ok and result.ok and result.sold_bundle == true, tostring(ok and result.error or result))
assert(count("give kiosk") == 1, "the partial quote is not confirmed")
assert(count("sell my bundle") == 1 and walks[2] == 2014542, "sold at the furrier instead")
assert(count("remove my bundle") == 1, "the bundle stays in hand for the furrier")

-- 4. Reserve under 1 gold: same, the furrier.
world.kiosk = "dry"
ok, result = run()
assert(ok and result.ok and result.sold_bundle == true, tostring(ok and result.error or result))
assert(count("give kiosk") == 1 and count("sell my bundle") == 1, "an empty reserve means the furrier")

-- 5. Switch off: the old path, untouched.
world.kiosk = "present"
settings["activities.sell_bundle_to_kiosk"] = false
ok, result = run()
assert(ok and result.ok and result.sold_bundle == true, tostring(ok and result.error or result))
assert(walks[1] == 2014542 and count("give kiosk") == 0, "straight to the furrier when off")

dr.log = real_log
dr.log("sell-loot-kiosk-behavior-probe: ok")
