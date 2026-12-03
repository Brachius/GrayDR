local support = dr.activity_support
local adjective = support.setting("activities.pouch_adjective", "")
local noun = support.setting("activities.pouch_noun", "pouch")
local source = support.setting("activities.pouch_source", "")
local processed = support.setting("activities.pouch_processed", "")
local safe_room = support.setting("safe_room", 0)

if adjective == "" or source == "" or processed == "" then
  return { ok = true, status = "not_configured", appraised = 0 }
end
if safe_room <= 0 then
  error("pouch-appraisal safe room must be configured in Training Activities", 0)
end
if string.lower(source) == string.lower(processed) then
  error("pouch-appraisal source and processed containers must be different", 0)
end

local item = adjective .. " " .. noun
if support.mindstate("Appraisal") >= 34 then
  dr.log("[pouch-appraisal] Appraisal is already mind locked")
  return { ok = true, status = "already_trained", appraised = 0 }
end

support.walk(safe_room, "the safe room for pouch appraisal")
local holding = false

local function put_held(destination)
  local result = support.command("put my " .. item .. " in my " .. destination, {
    "(?i)You put|You drop",
    "(?i)There is no room|What were you referring|can't put|too full"
  })
  return result.reason == "match" and result.pattern_index == 1
end

local function restore_processed()
  while true do
    local got = support.command("get my " .. item .. " from my " .. processed, {
      "(?i)You get|already holding",
      "(?i)What were you referring|I could not find"
    })
    if got.reason ~= "match" then
      error("no response while restoring " .. item .. "s from "
            .. processed, 0)
    end
    if got.pattern_index == 2 then break end
    if not put_held(source) then
      error("could not return an appraised " .. item .. " to " .. source, 0)
    end
  end
end

-- Graceful kill: wait out the appraise roundtime (a put during
-- roundtime is eaten silently), return the held pouch, then drain the
-- staged pouches back to the source container.
dr.activities.set_restore_handler(function()
  dr.wait_roundtime()
  if holding then
    if not put_held(source) then
      error("could not return the held " .. item .. " to " .. source, 0)
    end
    holding = false
  end
  restore_processed()
end)

-- Hard-stop backstop: one blind send; the stranded processed pouches
-- self-heal on the next completed run's restore_processed.
dr.activities.set_stop_handler(function()
  if holding then
    dr.send("put my " .. item .. " in my " .. source)
  end
end)

while support.mindstate("Appraisal") < 34 do
  local got = support.command("get my " .. item .. " from my " .. source, {
    "(?i)You get|already holding",
    "(?i)What were you referring|I could not find"
  })
  if got.reason ~= "match" then
    restore_processed()
    error("no response while retrieving " .. item, 0)
  end
  if got.pattern_index == 2 then break end
  holding = true

  local appraised = support.command("appraise my " .. item, {
    "(?i)Roundtime",
    "(?i)What were you referring|You cannot appraise"
  })
  if appraised.reason ~= "match" or appraised.pattern_index ~= 1 then
    put_held(source)
    holding = false
    restore_processed()
    error("could not appraise " .. item .. ": "
          .. tostring(appraised.match or appraised.reason), 0)
  end
  dr.wait_roundtime()

  if not put_held(processed) then
    put_held(source)
    holding = false
    restore_processed()
    error("could not stage appraised " .. item .. " in " .. processed, 0)
  end
  holding = false
  dr.handoff.checkpoint("after appraising and staging the current pouch")
end

restore_processed()
dr.log("[pouch-appraisal] complete; all staged pouches returned")
return { ok = true, status = "complete" }
