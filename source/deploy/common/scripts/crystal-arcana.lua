local arguments = type(script_args) == "table" and script_args or {}
return dr.activities.run("crystal-arcana", { argv = arguments, arguments = table.concat(arguments, " ") })
