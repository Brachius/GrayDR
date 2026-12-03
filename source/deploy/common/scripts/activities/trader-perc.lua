local support = dr.activity_support

if support.mindstate("Attunement") >= 34 then
  dr.log("[trader-perc] Attunement is already mind locked")
  return { ok = true, status = "already_trained", attempts = 0 }
end

local attempts = 0
for _, target in ipairs({ "mana", "planets", "illusion" }) do
  if support.mindstate("Attunement") >= 34 then break end
  local result = support.command("perc " .. target, {
    "(?i)Roundtime",
    "(?i)Something in the area is interfering|You should wait"
      .. "|not ready to do that again|unable to sense|cannot perceive"
      .. "|^Usage: PERCEIVE|The following options"
  })
  if result.reason ~= "match" then
    error("perc " .. target .. " failed: " .. tostring(result.reason), 0)
  end
  attempts = attempts + 1
  if result.pattern_index == 1 then dr.wait_roundtime() end
  dr.handoff.checkpoint("after completing a Trader perceive action")
end

return { ok = true, status = "complete", attempts = attempts,
         mindstate = support.mindstate("Attunement") }
