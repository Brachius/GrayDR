local args = script_args or {}
local period = string.lower(tostring(args[1] or ""))
local creature = #args > 1 and table.concat(args, " ", 2) or nil
local report, why = dr.profit_tracker.report(period, creature)
if not report then
  dr.log("Usage: .profit-tracker day|week|lifetime [creature or hunting zone]")
  if why and why ~= "Use day, week, or lifetime." then error(tostring(why), 0) end
  return { ok = true, status = "usage" }
end
dr.log(report)
return { ok = true, status = "complete" }
