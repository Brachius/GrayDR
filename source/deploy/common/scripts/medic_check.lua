local arguments = type(script_args) == "table" and script_args or {}
return dr.activities.run("medic-check", { argv = arguments, arguments = table.concat(arguments, " ") })
