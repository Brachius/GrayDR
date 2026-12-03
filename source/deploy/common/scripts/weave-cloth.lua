local outcome = dr.activities.run("weave-cloth", {
  argv = script_args or {},
})
if type(outcome) ~= "table" or outcome.ok ~= true then
  error("weave-cloth did not complete successfully", 0)
end
return outcome
