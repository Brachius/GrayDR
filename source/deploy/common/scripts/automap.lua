-- automap: record the moves you make by hand so the Data Editor can put
-- them on the travel map (Brachius 2026-10-10: map new areas and fix broken
-- links without Claude).
--
--   .automap          start recording; walk the area one exit at a time
--                     with the light OFF. In a dark room: light up, L,
--                     light off, next exit (the L is what shows the room,
--                     so that is when it is recorded, with the dark mark).
--   .automap stop     stop and say what was recorded
--   .automap status   what is recorded so far
--
-- The engine does the recording: every room change, the commands sent
-- between the two rooms, the new room's name and exits, and how many
-- darkness answers came on the way. Nothing is sent to the game. The
-- Data Editor's Walks page ("Add all") puts the rows on the map.

local arguments = type(script_args) == "table" and script_args or {}
local word = string.lower(tostring(arguments[1] or "start"))
if word ~= "start" and word ~= "stop" and word ~= "status" then
  error("automap: say .automap, .automap stop or .automap status", 0)
end
local result = dr.travel.automap(word)
if type(result) ~= "table" or not result.ok then
  error("automap: " .. tostring(type(result) == "table" and result.message or "unavailable"), 0)
end
dr.log("[automap] " .. tostring(result.message))
