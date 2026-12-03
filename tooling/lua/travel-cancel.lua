-- Travel gate cancel probe (single source; see travel-readiness.lua
-- header).
local cancelled = dr.travel.cancel()
dr.log("LIVE|travel|cancel", tostring(cancelled))
