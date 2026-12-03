local arguments = type(script_args) == "table" and script_args or {}
local result = dr.activities.run("autofavor", {
  argv = arguments, arguments = table.concat(arguments, " ")
})
-- A failed run says why before the script ends (silent "finished" on the
-- first live run, Jang 2026-09-30).
if type(result) == "table" and result.ok == false then
  dr.log("***ERROR*** AutoFavor stopped: " .. tostring(result.error))
end
return result
