local arguments = type(script_args) == "table" and script_args or {}
return dr.activities.run("tithe", { argv=arguments,
  arguments=table.concat(arguments, " ") })
