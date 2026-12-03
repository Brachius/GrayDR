local arguments = type(script_args) == "table" and script_args or {}
local outcome = dr.activities.run("first-aid", {
  argv = arguments,
  arguments = table.concat(arguments, " "),
})
if type(outcome) ~= "table" or outcome.ok ~= true then
  error("first-aid activity did not complete successfully: "
        .. tostring(type(outcome) == "table" and outcome.error or outcome), 0)
end
return outcome
