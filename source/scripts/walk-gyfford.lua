-- One-shot: walk the Gyfford's Bridge crossing by hand so the learning
-- layer records the rooms and edges with real uids (2026-08-15).
-- Command chain lifted from Dehaka's Lich go2 2780 run tonight
-- (D:\Lich data\Logs\DR-Dehaka\...03-09-09.log): Mistwood Forest Road
-- from the North Road link, down the deer trails, "go embankment",
-- over the bridge, then south to the Jantspyre area.
-- Precondition: start at [Mistwood Forest, Forest's Edge] side — reach
-- it via go2 to the road link room first (travel handles that leg).

local ROAD_LINK = 1445047 -- North Road room with "go road" to 1401065

local function walk_to(destination)
  local began, why = dr.travel.start({ room_id = destination })
  if not began then
    dr.log("walk-gyfford: travel unavailable: " .. tostring(why))
    return false
  end
  if not began.started then
    if began.reason == "already_there" then return true end
    dr.log("walk-gyfford: cannot start: " .. tostring(began.reason)
           .. " (" .. tostring(began.diagnostic) .. ")")
    return false
  end
  while true do
    local status = dr.travel.status()
    if not status.active then return status.reason == "arrived" end
    dr.wait_ms(500)
  end
end

-- Each entry: command to send. Every move waits for the room push (the
-- prompt-completion race doesn't matter here; slow and observable is
-- the point — the learning layer needs clean room-to-room records).
-- Executed sequence verified against Dehaka's log (lich rooms noted):
-- Forest's Edge 8657 ne 8656 e Trail 8655 se 8654 ne 8653 se 8652
-- s 8658 e North-of-Ravine 8650 [go embankment] NW-Embankment 17019
-- s Deck 17020 s SE-Embankment 17021 s Deer Trail 8637 se 8638 se 8641
-- se 8649 sw 8647 sw 8644 [go thicket] Rose Thicket 19187 s 19188
-- w 19101 w 19099 n 19100 [go forest] Narrow Trail 7666 sw 7661
-- s 7660 se Forest's Edge 7659 s Jantspyre North Bank.
local CHAIN = {
  -- Road link to Forest's Edge (lich 8665..8659):
  "go road", "south", "northeast", "southeast", "south",
  "southwest", "west", "south",
  -- Forest's Edge to the ravine (8657..8650):
  "northeast", "east", "southeast", "northeast", "southeast", "south",
  "east",
  "go embankment",
  "south", "south", "south",
  "southeast", "southeast", "southeast", "southwest", "southwest",
  "go thicket",
  "south", "west", "west", "north",
  "go forest",
  "southwest", "south", "southeast", "south",
}

if not walk_to(ROAD_LINK) then
  dr.log("walk-gyfford: could not reach the road link " .. ROAD_LINK)
  return
end
dr.log("walk-gyfford: at road link; walking the chain")
for index, command in ipairs(CHAIN) do
  local result = dr.command(command, {
    "You can't go there",
    "I could not find what you were referring to",
    "What were you referring to",
  })
  if result and result.pattern_index then
    dr.log(string.format("walk-gyfford: step %d '%s' refused (%s); stopping",
                         index, command, tostring(result.match)))
    return
  end
  dr.wait_ms(600)
end
dr.log("walk-gyfford: chain complete")
