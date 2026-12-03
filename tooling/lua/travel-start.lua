-- Travel gate movement-start probe (single source; see
-- travel-readiness.lua header). __TRAVEL_DESTINATION__ is substituted
-- by the loader.
local began = dr.travel.start({ room_id = __TRAVEL_DESTINATION__ })
dr.log("LIVE|travel|start", tostring(began.started), began.reason,
       began.step_count or -1, began.total_cost_ms or -1)
assert(began.started, "travel refused: " .. began.reason)
