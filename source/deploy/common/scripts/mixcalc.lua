local arguments = type(script_args) == "table" and script_args or {}
local outcome = dr.activities.run("mixcalc", { argv = arguments })
if type(outcome) ~= "table" or outcome.ok ~= true then
  error("mixcalc did not complete successfully", 0)
end
return outcome
