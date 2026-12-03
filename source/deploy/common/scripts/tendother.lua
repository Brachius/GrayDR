local arguments = type(script_args) == "table" and script_args or {}
return dr.activities.run("tendother", {
  argv = arguments, arguments = table.concat(arguments, " ")
})
