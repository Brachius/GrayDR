local arguments = type(script_args) == "table" and script_args or {}
local outcome = dr.activities.run("multi", {
  argv = arguments,
  arguments = table.concat(arguments, " "),
})
if type(outcome) ~= "table" or outcome.ok ~= true then
  error("multi did not complete successfully", 0)
end
return outcome
