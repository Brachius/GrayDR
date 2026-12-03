local arguments = type(script_args) == "table" and script_args or {}
return dr.activities.run("sew", {
  argv = arguments,
  arguments = table.concat(arguments, " "),
})
