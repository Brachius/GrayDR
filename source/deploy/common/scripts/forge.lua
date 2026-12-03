local arguments = type(script_args) == "table" and script_args or {}
return dr.activities.run("forge", {
  argv = arguments,
  arguments = table.concat(arguments, " "),
})
