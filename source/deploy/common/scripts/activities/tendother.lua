-- tendother -- bind another character and maintain bandages for its run.

local support = dr.activity_support
local context = ... or {}
local target = support.argv(context)[1]
if not target or target == "" then
  return { ok = false, status = "bad_arguments", error = "Usage: tendother <player>" }
end
target = string.upper(string.sub(target, 1, 1)) .. string.lower(string.sub(target, 2))

local PARTS = {
  "left eye", "right eye", "left arm", "right arm", "left hand", "right hand",
  "left leg", "right leg", "left foot", "right foot", "head", "neck", "chest",
  "abdomen", "back", "skin", "tail",
}

local function bind(part)
  local result = support.command("tend " .. target .. " " .. part, {
    "(?i)^You work|^You carefully|^You begin|^You tend|Roundtime",
    "(?i)not bleeding|cannot tend|too difficult|already tended|Tend what",
  })
  dr.wait_roundtime()
  return result.reason == "match" and result.pattern_index == 1
end

local function bind_open_wounds()
  local looked = dr.command("look " .. target .. " wound", {}, {
    timeout_ms = 12000, complete_on_prompt = true,
    maximum_buffer_characters = 32768, maximum_diagnostic_lines = 80,
  })
  for _, line in ipairs(looked.lines or {}) do
    if dr.match("(?i)^" .. target .. " is bleeding", line) then
      local lower = string.lower(line)
      for _, part in ipairs(PARTS) do
        if string.find(lower, " the " .. part, 1, true) then bind(part) end
      end
    end
  end
end

local watch_name = "tendother-bandages"
dr.watch.add(watch_name, { {
  pattern = "(?i)The bandages (?:binding|compressing) " .. target
    .. "'s (?<body_part>.*) (?:come loose|fall apart|soak through)",
} })
dr.activities.set_stop_handler(function() pcall(dr.watch.remove, watch_name) end)

local ok, outcome = pcall(function()
  bind_open_wounds()
  local duration = tonumber(context.duration_seconds) or 10
  local elapsed = 0
  while elapsed < duration * 1000 do
    local event = dr.watch.get(watch_name)
    if event and event.reason == "match" then
      local part = event.named and event.named.body_part or ""
      if part ~= "" then bind(part) end
      bind_open_wounds()
      dr.watch.reset(watch_name)
    end
    dr.wait_ms(250)
    elapsed = elapsed + 250
  end
  return { ok = true, status = "complete", target = target }
end)
dr.watch.remove(watch_name)
if ok then return outcome end
return { ok = false, status = "failed", error = tostring(outcome) }
