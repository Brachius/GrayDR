local arguments = type(script_args) == "table" and script_args or {}
return dr.activities.run("pick", { argv = arguments, arguments = table.concat(arguments, " ") })
