local outcome = dr.activities.run("makesteel", {
  argv = script_args or {},
})
if type(outcome) ~= "table" or outcome.ok ~= true then
  error("makesteel did not complete successfully", 0)
end
return outcome
