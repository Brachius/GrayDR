-- .scroll-manage [help]: sort Tirax's loose spell scrolls into his two
-- eternity scroll folios (the activity does the work; this is the typed
-- entry). The handoff runs the same activity after Tirax receives scrolls.
local arguments = type(script_args) == "table" and script_args or {}
local outcome = dr.activities.run("scroll-manage", {
  argv = arguments, arguments = table.concat(arguments, " "),
})
if type(outcome) ~= "table" or outcome.ok ~= true then
  error("scroll-manage failed: "
    .. tostring(outcome and outcome.error or "unknown error"), 0)
end
return outcome
