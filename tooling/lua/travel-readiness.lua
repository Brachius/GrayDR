-- Travel gate readiness probe. Single source: loaded by
-- travel_live_validation.rb for live runs AND executed offline by
-- tst_engine_travel_lua.cpp (which is how a bad field read gets caught
-- before any login — the dr.state().room_number nil cost four live runs
-- on 2026-08-13). __TRAVEL_DESTINATION__ is substituted by the loader.
-- dr.field validates the path against the real schema, so a typo here
-- errors immediately instead of reading nil. Poll briefly because the
-- first room snapshot can land moments after the first prompt.
local here
for _ = 1, 60 do
  here = dr.field("room.number")
  if here and here ~= "" then break end
  dr.wait_ms(250)
end
assert(here and here ~= "", "no room number is visible after 15 seconds; title="
       .. tostring(dr.field("room.title"))
       .. " prompt=" .. tostring(dr.field("prompt_visible")))
local here_id = tonumber(here)
assert(here_id, "room number is not numeric: " .. tostring(here))
local resolved = dr.travel.resolve({ room_id = here_id })
assert(resolved.resolved, "current room is not in the travel graph: " .. here)
local route = dr.travel.route({ from = here_id, to = __TRAVEL_DESTINATION__ })
local idle = dr.travel.status()
assert(idle.active == false, "travel is unexpectedly active")
dr.log("LIVE|travel|ready", here_id, tostring(route.ok),
       route.reason, route.step_count, route.unsupported_steps)
