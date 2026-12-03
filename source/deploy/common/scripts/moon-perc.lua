local outcome = dr.activities.run("moon-perc", {
  argv = script_args or {},
})
if type(outcome) ~= "table" or outcome.ok ~= true then
  error("moon-perc did not complete successfully", 0)
end
return outcome
