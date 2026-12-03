local outcome = dr.activities.run("spin", {
  argv = script_args or {},
})
if type(outcome) ~= "table" or outcome.ok ~= true then
  error("spin did not complete successfully", 0)
end
return outcome
