-- gkaz -- stop zasele at the end of its loop (Brachius 2026-11-03).
--
--   .gkaz            this character
--   .gkaz cascade    every character (the engine's cascade word)
--
-- Tells this character's running zasele to finish the task it is on, hand
-- in, process the sack, ride back, collect the tools from Catrox, and end.
-- .gka stays the quick stop, at zasele's next safe point. gkaz sends nothing
-- to the game. The word is a saved flag (dr.vars, read from disk each time),
-- not a note: in the live app a note goes to the character's last-started
-- script, which here is gkaz itself, and is refused.
local me = tostring(dr.character() or "")
local running = false
for _, script in ipairs(dr.scripts.list()) do
  -- Names are full paths ("C:/.../scripts/zasele.lua").
  local name = type(script) == "table" and script.name or script
  local capture = dr.captures("([^/\\\\]+?)(?:\\.lua)?$", tostring(name or ""))
  if capture and string.lower(tostring(capture[2] or "")) == "zasele" then running = true end
end
if not running then
  dr.log("[gkaz] zasele is not running on " .. me)
  return
end
local saved, why = dr.vars.set("zasele_end_loop", true)
if not saved then error("gkaz: could not save the stop for " .. me .. ": " .. tostring(why), 0) end
dr.log("[gkaz] zasele on " .. me .. " stops after this loop")
