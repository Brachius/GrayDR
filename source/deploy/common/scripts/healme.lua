local arguments = type(script_args) == "table" and script_args or {}
return dr.activities.run("healme", { argv = arguments, arguments = table.concat(arguments, " ") })
