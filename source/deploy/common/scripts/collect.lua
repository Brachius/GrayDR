local arguments = type(script_args) == "table" and script_args or {}
return dr.activities.run("collect", { argv = arguments, arguments = table.concat(arguments, " ") })
