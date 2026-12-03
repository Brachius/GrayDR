local outcome = dr.activities.run("smelt", {
  argv = script_args or {},
})
if type(outcome) ~= "table" or outcome.ok ~= true then
  error("smelt did not complete successfully", 0)
end
return outcome
