local arguments = type(script_args) == "table" and script_args or {}
return dr.activities.run("rezz", {
  argv = arguments, arguments = table.concat(arguments, " ")
})
