-- one-shot: go2 quentin (search the map's tags/titles and walk there)
local found = dr.travel.search({ text = "quentin", limit = 5 })
if not found or not found.ok then
  dr.log("go2-quentin: search failed: "
         .. tostring(found and found.reason))
  return
end
for index, c in ipairs(found.candidates) do
  dr.log(string.format("go2-quentin match %d: %s (%d) by %s", index,
                       c.title, c.room_id, tostring(c.matched)))
end
local destination = found.candidates[1].room_id
local began = dr.travel.start({ room_id = destination })
if not began or not began.started then
  dr.log("go2-quentin: cannot start: "
         .. tostring(began and began.reason))
  return
end
while true do
  local status = dr.travel.status()
  if not status.active then
    dr.log("go2-quentin: " .. tostring(status.reason))
    return
  end
  dr.wait_ms(500)
end
