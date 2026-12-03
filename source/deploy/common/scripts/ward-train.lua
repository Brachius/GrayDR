local arguments = type(script_args) == "table" and script_args or {}
local outcome = dr.activities.run("ward-train", {
  argv = arguments, arguments = table.concat(arguments, " "),
})
if type(outcome) ~= "table" or outcome.ok ~= true then
  error("ward-train failed: " .. tostring(outcome and outcome.error or "unknown error"), 0)
end
return outcome
