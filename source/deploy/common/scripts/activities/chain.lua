-- chain: run steps left to right, separated by a pipe (user design
-- 2026-09-13, replacing multi's Lich syntax for day-to-day use):
--
--   .chain sew hold sewing 4 "padded cloth hood" silk hood | sew seal hood
--   .chain 3x spin silk fine | weave-cloth
--
-- A step whose first word is one of your scripts runs that script and
-- waits for it to end (multi's child mechanics: Lich's two-second
-- minimum, then a half-second poll). Any other step is a game command:
-- sent, then its roundtime waited out. A leading "Nx" repeats the whole
-- chain N times. Prefix a step with ">" to force it to the game when its
-- first word is also a script name (">spin wheel").
local context = ... or {}
local support = dr.activity_support

local function trim(value)
  value = tostring(value or "")
  local captures = dr.captures("^\\s*(.*?)\\s*$", value)
  return captures and captures[2] or value
end

-- The launcher glues a quoted phrase into ONE argument without its
-- quotes; put them back so a recipe name survives the round trip.
local function join_argv(value)
  local argv = support.argv(value)
  local parts = {}
  for index, argument in ipairs(argv) do
    local text = tostring(argument)
    if dr.match("\\s", text) and string.sub(text, 1, 1) ~= "\"" then
      text = "\"" .. text .. "\""
    end
    parts[index] = text
  end
  return table.concat(parts, " ")
end

local function split_steps(text)
  local steps = {}
  local cursor = 1
  while true do
    local boundary = string.find(text, "|", cursor, true)
    local piece
    if boundary then
      piece = string.sub(text, cursor, boundary - 1)
      cursor = boundary + 1
    else
      piece = string.sub(text, cursor)
    end
    piece = trim(piece)
    if piece ~= "" then steps[#steps + 1] = piece end
    if not boundary then break end
  end
  return steps
end

-- Quote-aware word split: "padded cloth hood" is one word.
local function split_words(text)
  local values = {}
  local cursor = 1
  local function whitespace(character)
    return character == " " or character == "\t" or character == "\r"
      or character == "\n" or character == "\f" or character == "\v"
  end
  while cursor <= #text do
    while cursor <= #text and whitespace(string.sub(text, cursor, cursor)) do
      cursor = cursor + 1
    end
    if cursor > #text then break end
    if string.sub(text, cursor, cursor) == "\"" then
      local closing = string.find(text, "\"", cursor + 1, true)
      if closing then
        values[#values + 1] = string.sub(text, cursor + 1, closing - 1)
        cursor = closing + 1
      else
        values[#values + 1] = string.sub(text, cursor + 1)
        cursor = #text + 1
      end
    else
      local boundary = cursor
      while boundary <= #text
          and not whitespace(string.sub(text, boundary, boundary)) do
        boundary = boundary + 1
      end
      values[#values + 1] = string.sub(text, cursor, boundary - 1)
      cursor = boundary + 1
    end
  end
  return values
end

-- dr.scripts.start returns an integer id; list carries doubles (multi's
-- 2026-09-11 lesson): compare as numbers.
local function child_is_running(child_id)
  local wanted = tonumber(child_id)
  if wanted == nil then return false end
  for _, script in ipairs(dr.scripts.list()) do
    if tonumber(script.id) == wanted then return true end
  end
  return false
end

-- Returns "ran" (started and finished), "not_found" (no such script), or
-- an error text (a script that exists but refused to start).
local function run_script(name, arguments)
  local started, detail = dr.scripts.start(name, arguments)
  if not started then
    if string.find(tostring(detail or ""), "not found", 1, true) then
      return "not_found"
    end
    return tostring(detail or ("unable to start " .. tostring(name)))
  end
  dr.wait_ms(2000)
  while child_is_running(detail) do dr.wait_ms(500) end
  return "ran"
end

local text = trim(join_argv(context))
if text == "" or text == "help" then
  dr.log("chain: steps separated by |; a step is a script name with its "
         .. "arguments, or a game command. Lead with Nx to repeat. "
         .. "Prefix a step with > to force it to the game.")
  dr.log("chain: example: .chain 2x spin silk fine | weave-cloth")
  return { ok = true, status = "help", repetitions = 0, steps = 0 }
end

-- A game step goes to the game AS TYPED (Brachius 2026-09-23): no command
-- registry, no answer check, no stop. This is a hand-run helper, not
-- automation; the only wait is for the answer's prompt (so the next step's
-- roundtime wait sees the roundtime), capped at 15 s, and a silent answer
-- is simply moved past.
local function send_to_game(text)
  dr.command(text, {}, { complete_on_prompt = true, timeout_ms = 15000 })
end
local repetitions = 1
-- "23x" or "x23" both mean repeat 23 times (Brachius 2026-09-23: kept
-- forgetting which way round it goes).
local counted = dr.captures("^(\\d+)[xX]\\s+(.*)$", text)
  or dr.captures("^[xX](\\d+)\\s+(.*)$", text)
if counted then
  repetitions = tonumber(counted[2]) or 1
  text = counted[3]
end

local steps = split_steps(text)
if #steps == 0 then
  dr.log("chain: nothing to run")
  return { ok = true, status = "empty", repetitions = 0, steps = 0 }
end

for _ = 1, repetitions do
  for _, step in ipairs(steps) do
    dr.wait_roundtime()
    if string.sub(step, 1, 1) == ">" then
      send_to_game(trim(string.sub(step, 2)))
    else
      local words = split_words(step)
      local name = words[1]
      -- ".smith" names the script smith, as at the prompt (Brachius
      -- 2026-11-16: the dot sent ".smith steel ..." to the game). A dotted
      -- name with no script behind it never goes to the game.
      local dotted = string.sub(name, 1, 1) == "."
      if dotted then name = string.sub(name, 2) end
      local arguments = {}
      for index = 2, #words do arguments[#arguments + 1] = words[index] end
      local outcome = run_script(name, arguments)
      if outcome == "not_found" and dotted then
        dr.log("[chain] no script named " .. name .. "; step skipped")
      elseif outcome == "not_found" then
        send_to_game(step)
      elseif outcome ~= "ran" then
        dr.log("[chain] " .. tostring(name) .. ": " .. outcome)
      end
    end
  end
end

return { ok = true, status = "complete", repetitions = repetitions,
         steps = #steps }
