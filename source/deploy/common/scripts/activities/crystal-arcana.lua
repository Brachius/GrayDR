-- crystal-arcana -- gaze into the worn sanowret crystal once.

local support = dr.activity_support
local safe_room = tonumber(support.setting("safe_room", 0)) or 0
if safe_room <= 0 then
  return { ok = false, status = "not_configured",
           error = "Set the safe room to a positive GrayDR room UID." }
end
support.walk(safe_room, "the Crystal Arcana safe room")

while true do
  dr.wait_roundtime()
  local result = support.command("gaze my san crystal", {
    "(?i)soft light blossoms", "(?i)lack the concentration",
    "(?i)What were you referring to|I could not find",
  })
  if result.reason ~= "match" then
    return { ok = false, status = "failed",
             error = "Unable to gaze into the worn sanowret crystal: "
                     .. tostring(result.reason) }
  elseif result.pattern_index == 1 then
    local complete = dr.wait_regex("(?i)feel quite enlightened,", {
      scope = "line", timeout_ms = 0, complete_on_prompt = false,
    })
    if complete.reason ~= "match" then
      return { ok = false, status = "failed",
               error = "The sanowret enlightenment sequence did not finish." }
    end
    dr.log("***STATUS*** Finished gazing into the sanowret crystal.")
    return { ok = true, status = "complete" }
  elseif result.pattern_index == 2 then
    dr.log("***STATUS*** Not enough concentration to gaze into the sanowret crystal.")
    return { ok = true, status = "cooldown" }
  else
    return { ok = false, status = "failed",
             error = "Unable to gaze into the worn sanowret crystal: "
                     .. tostring(result.match) }
  end
end
