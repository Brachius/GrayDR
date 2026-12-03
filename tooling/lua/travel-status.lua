-- Travel gate movement-status probe (single source; see
-- travel-readiness.lua header).
local status = dr.travel.status()
dr.log("LIVE|travel|status", tostring(status.active), status.reason,
       status.completed_steps, status.total_steps,
       status.verified_arrivals, status.unverified_arrivals,
       status.response_category or "-")
