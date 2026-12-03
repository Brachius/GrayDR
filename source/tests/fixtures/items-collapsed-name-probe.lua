-- Regression probe for dr.items.held / dr.items.gone collapsed-name
-- matching (live Jang 2026-08-26, crash 2026-08-27): game references
-- collapse to first+last word ("jagged wood shaper" -> "jagged shaper"),
-- and the ordered-word-subset matcher must resolve them against the full
-- hand text — running under the engine sandbox, where Lua pattern syntax
-- (string.gmatch etc.) is a native CPU-safety error. Simply exercising
-- these calls here is half the test: the 2026-08-27 live crash was an
-- illegal gmatch on this exact path that no offline probe had touched.
dr.wait_ms = function() end

local empty = { empty = true, id = "", noun = "", text = "" }
local function hand(text, noun)
  return { empty = false, id = "item-1", noun = noun or "", text = text }
end

local function holding(right, check)
  dr.hands = function() return { right = right, left = empty } end
  return check()
end

-- The live failure: collapsed two-word reference vs three-word hand text.
assert(holding(hand("a jagged wood shaper", "shaper"), function()
  return dr.items.held("jagged shaper", 0)
end), "collapsed 'jagged shaper' must match 'a jagged wood shaper'")

-- Exact noun still matches.
assert(holding(hand("a forging work order logbook", "logbook"), function()
  return dr.items.held("logbook", 0)
end), "exact noun must match")

-- Full-substring reference still matches.
assert(holding(hand("a forging work order logbook", "logbook"), function()
  return dr.items.held("work order logbook", 0)
end), "substring reference must match")

-- Word order is respected: reversed words must NOT match.
assert(not holding(hand("a jagged wood shaper", "shaper"), function()
  return dr.items.held("shaper jagged", 0)
end), "reversed word order must NOT match")

-- Unrelated reference must NOT match.
assert(not holding(hand("a jagged wood shaper", "shaper"), function()
  return dr.items.held("silver hammer", 0)
end), "unrelated reference must NOT match")

-- Repeated spaces in the reference are tolerated.
assert(holding(hand("a jagged wood shaper", "shaper"), function()
  return dr.items.held("jagged  shaper", 0)
end), "double-spaced reference must match")

-- dr.items.gone sees the collapsed name as still held...
assert(not holding(hand("a jagged wood shaper", "shaper"), function()
  return dr.items.gone("jagged shaper", 0)
end), "gone() must see collapsed 'jagged shaper' as still held")

-- ...and reports gone once the hands empty.
assert(holding(empty, function()
  return dr.items.gone("jagged shaper", 0)
end), "gone() must be true with empty hands")

return true
