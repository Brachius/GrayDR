-- Hand matching (Matza 2026-09-22, Kilam's): the game binds a reference by
-- its LAST word to the item's noun. "lockpick" can never mean the
-- "lockpick ring" (noun ring), yet the substring test took the ring in the
-- right hand for the new pick and sent "put <ring> on my lockpick ring".
local hands = { right = { empty = true }, left = { empty = true } }
dr.hands = function() return hands end
dr.wait_ms = function() end

hands.right = { empty = false, id = "1", noun = "ring", text = "lockpick ring" }
hands.left = { empty = false, id = "2", noun = "lockpick", text = "stout iron lockpick" }

local held = dr.items.held("lockpick", 0)
assert(held and held.id == "2", "'lockpick' must be the pick, not the ring")
held = dr.items.held("ring", 0)
assert(held and held.id == "1", "'ring' must be the ring")
held = dr.items.held("lockpick ring", 0)
assert(held and held.id == "1", "'lockpick ring' must be the ring")
held = dr.items.held("iron lockpick", 0)
assert(held and held.id == "2", "'iron lockpick' must be the pick")
assert(dr.items.held("pouch", 0) == nil, "'pouch' matches nothing here")

-- Only the ring in hand: the pick is gone.
hands.left = { empty = true }
assert(dr.items.gone("lockpick", 0) == true, "the ring must not count as a held lockpick")
assert(dr.items.gone("ring", 0) == false, "the ring is still held")

-- Collapsed game names still match (Jang 2026-08-26: "jagged shaper" for
-- "jagged wood shaper").
hands.right = { empty = false, id = "3", noun = "shaper", text = "jagged wood shaper" }
held = dr.items.held("jagged shaper", 0)
assert(held and held.id == "3", "collapsed name must still match")
assert(dr.items.held("wood", 0) == nil, "an adjective alone is not the noun")

-- A hand record without a noun keeps the old text matching.
hands.right = { empty = false, id = "4", text = "lockpick ring" }
held = dr.items.held("lockpick", 0)
assert(held and held.id == "4", "no noun on the record: text matching stays")

print("items-hand-match-probe: ok")
