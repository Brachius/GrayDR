-- Native activity port of wait.lic.  Pause for the first argument's Ruby
-- to_f-compatible number of seconds, then wait out any remaining roundtime.

local context = ... or {}
local argv = dr.activity_support.argv(context)
local captures = dr.captures(
  "^\\s*([+-]?(?:(?:[0-9](?:_?[0-9])*)(?:\\.(?:[0-9](?:_?[0-9])*)?)?"
    .. "|\\.(?:[0-9](?:_?[0-9])*))(?:[eE][+-]?(?:[0-9](?:_?[0-9])*))?)",
  tostring(argv[1] or ""))
local numeric = captures and captures[2] or ""
local normalized = ""
for index = 1, #numeric do
  local character = string.sub(numeric, index, index)
  if character ~= "_" then normalized = normalized .. character end
end
local seconds = tonumber(normalized) or 0

if seconds < 0 then error("time interval must not be negative", 0) end
-- dr.wait_ms uses the engine's millisecond scheduler.  Ceiling prevents a
-- fractional request from returning early; positive sub-millisecond Ruby
-- sleeps become the smallest native one-millisecond wait.
local remaining_ms = math.ceil(seconds * 1000)
while remaining_ms > 0 do
  local slice = math.min(remaining_ms, 3600000)
  dr.wait_ms(slice)
  remaining_ms = remaining_ms - slice
end
dr.wait_roundtime()

return { ok=true, status="complete", seconds=seconds }
