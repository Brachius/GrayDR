-- Money is fetched one way (Brachius 2026-10-06): at the bank DEPOSIT ALL, then
-- WITHDRAW <n> PLATINUM, whole platinum only; a refusal is a hard stop.
-- Replays Tirax: 90 copper on hand, 20 platinum kept for stock, and the old
-- code asked for "withdraw 199910 copper dokoras".
local sent = {}
local answers = {}
dr.items.command = function(command, patterns)
  sent[#sent + 1] = command
  local answer = answers[command] or "success"
  return answer, answer == "success" and "ok" or "The clerk says, \"I'm afraid you can't withdraw that much at once\""
end
local walked = {}
dr.travel.walk_to = function(room) walked[#walked + 1] = room; return true end
local wealth = 90
dr.money.wealth_copper = function() return wealth end

-- Short: deposit all, then the kept platinum.
assert(dr.money.ensure_copper_on_hand(200000, 2014101, "Dokoras", 20) == true)
assert(walked[1] == 2014101)
assert(sent[1] == "deposit all" and sent[2] == "withdraw 20 platinum" and #sent == 2,
       table.concat(sent, " | "))

-- A need larger than the kept platinum rounds UP to whole platinum.
sent = {}
assert(dr.money.ensure_copper_on_hand(215000, 2014101, "Dokoras", 20) == true)
assert(sent[2] == "withdraw 22 platinum", tostring(sent[2]))

-- Enough on hand: no bank trip.
sent, wealth = {}, 250000
assert(dr.money.ensure_copper_on_hand(200000, 2014101, "Dokoras", 20) == true and #sent == 0)

-- The bank refusing is a hard stop, never a carry-on.
sent, wealth = {}, 90
answers["withdraw 20 platinum"] = "failure"
local ok, why = pcall(dr.money.ensure_copper_on_hand, 200000, 2014101, "Dokoras", 20)
assert(not ok and string.find(tostring(why), "FATAL: the bank would not give 20 platinum", 1, true),
       tostring(why))

-- F2P (10 platinum bank cap): the same two commands, the clerk's answers
-- are not checked, no stop (Brachius 2026-10-07).
local saved_settings_get = dr.settings.get
dr.settings.get = function(id)
  if id == "character.subscription_tier" then return "f2p" end
  return saved_settings_get(id)
end
sent = {}
answers["deposit all"] = "failure"
answers["withdraw 100 platinum"] = "failure"
assert(dr.money.top_up_platinum(100, 2014101) == true)
assert(sent[1] == "deposit all" and sent[2] == "withdraw 100 platinum", table.concat(sent, " | "))
dr.settings.get = saved_settings_get
answers["deposit all"] = nil

-- Fractions are refused outright.
ok, why = pcall(dr.money.top_up_platinum, 0.5)
assert(not ok and string.find(tostring(why), "whole platinum", 1, true), tostring(why))

-- The walk helper hands travel the destination's NAME, and the walk line
-- says it (Brachius 2026-11-01: a local "label" function hid the name, travel
-- crashed on "attempt to concatenate a function value", the line printed
-- "function: 0000...").
local walk_labels, walk_logs = {}, {}
dr.travel.walk_to = function(room, label) walk_labels[#walk_labels + 1] = label; return true end
local saved_log = dr.log
dr.log = function(text) walk_logs[#walk_logs + 1] = tostring(text) end
dr.activity_support.walk(2014101, "the bank teller")
dr.log = saved_log
assert(walk_labels[1] == "the bank teller", "travel got: " .. tostring(walk_labels[1]))
assert(string.find(walk_logs[#walk_logs], "-> 2014101 (the bank teller)", 1, true), walk_logs[#walk_logs])

-- A shop saying "not enough coins" is a hard stop (the lumber loop).
dr.activity_support.walk = function() end
dr.activity_support.command = function()
  return { reason = "match", pattern_index = 2,
           text = "Ugh, you don't have enough coins to purchase 5 pieces of maple lumber!" }
end
ok, why = pcall(dr.crafting.order_item, 2026100, 10)
assert(not ok and string.find(tostring(why), "FATAL: not enough coins to order item 10", 1, true),
       tostring(why))

-- ORDER reads each answer for what it is (Jang 2026-11-16): a price left
-- standing by a stopped run makes the FIRST order buy.
local function shop(replies)
  local orders = 0
  dr.activity_support.command = function(command, patterns)
    orders = orders + 1
    local text = replies[orders]
    if text == nil then return { reason = "timeout" } end
    for index, pattern in ipairs(patterns) do
      if dr.match("(?i)" .. pattern, text) then return { reason = "match", pattern_index = index, text = text } end
    end
    return { reason = "timeout" }
  end
  return function() return orders end
end
local BUY = "The attendant takes some coins from you and hands you 10 yards of burlap cloth."
local PRICE = "The attendant says, \"You can purchase 10 yards of burlap cloth for 437 Kronars.  Just order it again and we'll see it done!\""
local count = shop({ PRICE, BUY })
assert(dr.crafting.order_item(44205, 8) == true and count() == 2, "price then buy: " .. count())
count = shop({ BUY })
assert(dr.crafting.order_item(44205, 8) == true and count() == 1, "a standing price buys on the first order: " .. count())
shop({ PRICE, "You realize your hands are full, and stop." })
ok, why = pcall(dr.crafting.order_item, 44205, 8)
assert(not ok and string.find(tostring(why), "your hands are full", 1, true), tostring(why))
shop({ PRICE })
ok, why = pcall(dr.crafting.order_item, 44205, 8)
assert(not ok and string.find(tostring(why), "got no known answer", 1, true), "a silent shop stops: " .. tostring(why))
shop({ PRICE, PRICE })
ok, why = pcall(dr.crafting.order_item, 44205, 8)
assert(not ok and string.find(tostring(why), "never sold", 1, true), tostring(why))

dr.log("money-top-up-probe: ok")
