local arguments = type(script_args) == "table" and script_args or {}
local outcome = dr.activities.run("yiamura-claim", {
  argv = arguments,
  arguments = table.concat(arguments, " "),
})
if type(outcome) ~= "table" or outcome.ok ~= true then
  error("yiamura-claim failed: "
        .. tostring(type(outcome) == "table" and outcome.error or outcome), 0)
end
return outcome
