local arguments = type(script_args) == "table" and script_args or {}
return dr.activities.run("scholarship-train", { argv = arguments, arguments = table.concat(arguments, " ") })
