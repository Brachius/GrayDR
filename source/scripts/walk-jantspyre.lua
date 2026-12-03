-- One-shot: learn Lich go2's Jantspyre crossing + south forest path
-- (2026-08-15). Start: [Jantspyre River, North Bank] (1401001), where
-- walk-gyfford.lua ends. Chain = Dehaka's executed go2 sequence
-- (lich rooms 7658 water 7651-7647, South Bank 7633, forest 7634-7642
-- 554-552, outcropping climbs, road 551-547, wooden stile, Ceceline's).
-- This path has NO maze and NO lost-path procedure — learning it lets
-- routing bypass the Mistwood maze entirely.
-- Slow pace on purpose: wades carry roundtime and a rebuffed move would
-- desync the chain, so every step waits generously.

local CHAIN = {
  "go bank",                        -- North Bank -> In the Water
  "west", "southwest", "southwest", "west",
  "go bank",                        -- -> South Bank
  "southwest", "south", "southeast", "south", "south", "south",
  "search out",
  "climb irregular handholds",
  "southwest", "southeast", "south", "southwest", "south", "southeast",
  "east",
  "go wooden stile",
  "southwest", "south",
}

dr.log("walk-jantspyre: walking " .. #CHAIN .. " steps")
for index, command in ipairs(CHAIN) do
  local result = dr.command(command, {
    "You can't go there",
    "You can't swim in that direction",
    "You can't go in that direction",
    "I could not find what you were referring to",
    "What were you referring to",
  })
  if result and result.pattern_index then
    dr.log(string.format("walk-jantspyre: step %d '%s' refused (%s); stopping",
                         index, command, tostring(result.match)))
    return
  end
  dr.wait_ms(2500)
end
dr.log("walk-jantspyre: chain complete")
