-- Native activity port of multi.lic.  Runs a comma/semicolon-delimited
-- sequence of game commands and child scripts for a requested number of
-- repetitions.

local context = ... or {}
local support = dr.activity_support

local function trim(value)
  value = tostring(value or "")
  local captures = dr.captures("^\\s*(.*?)\\s*$", value)
  return captures and captures[2] or value
end

local function aggregate_arguments(value)
  -- The argument LIST comes first: the launcher has already glued a
  -- quoted phrase into one element, and the wrapper's flattened text
  -- copy has lost the quotes (live 2026-09-13: preferring the text sent
  -- sew "padded cloth hood" as three words). The text form only serves
  -- callers that pass nothing else.
  local raw = type(value.argv) == "table" and value.argv or nil
  if raw == nil or #raw == 0 then
    if type(value.arguments) == "string" and value.arguments ~= "" then
      return value.arguments
    end
    return ""
  end
  -- Native script input is an argument array, so whitespace between separate
  -- tokens is normalized to one space.  A caller that needs literal internal
  -- spacing can pass the complete Multi expression as one quoted argument.
  local parts = {}
  for index, argument in ipairs(raw) do
    local text = tostring(argument)
    -- The launcher glues a quoted phrase ("padded cloth hood") into ONE
    -- argument without its quotes; flattening it back to text must put
    -- them back, or the child sees loose words (sew picked the wrong
    -- recipe page, 2026-09-13). Elements that still carry their own
    -- quotes pass through untouched. split_script_command honours them.
    if dr.match("\\s", text) and not string.find(text, "\"", 1, true) then
      text = "\"" .. text .. "\""
    end
    parts[index] = text
  end
  return table.concat(parts, " ")
end

local function split_commands(text, delimiter)
  local values = {}
  local cursor = 1
  while true do
    local boundary = string.find(text, delimiter, cursor, true)
    if boundary then
      values[#values + 1] = string.sub(text, cursor, boundary - 1)
      cursor = boundary + #delimiter
    else
      values[#values + 1] = string.sub(text, cursor)
      break
    end
  end
  -- Ruby String#split drops every trailing empty field.
  while #values > 0 and values[#values] == "" do
    table.remove(values)
  end
  for index, value in ipairs(values) do values[index] = trim(value) end
  return values
end

local function split_script_command(text)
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
      -- A quoted phrase is one argument (the recipe name a crafting
      -- script takes in quotes); an unterminated quote runs to the end.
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

local function ruby_to_i(value)
  local captures = dr.captures(
    "^\\s*([+-]?[0-9]+(?:_[0-9]+)*)", tostring(value or ""))
  local numeric = captures and captures[2] or ""
  local normalized = string.gsub(numeric, "_", "")
  return tonumber(normalized) or 0
end

-- dr.scripts.start returns the child id as an integer ("12"); the running
-- list carries it as a JSON double ("12.0"). Compared as text they never
-- matched, so multi believed every child had ended two seconds after it
-- started and fired the whole chain at once (live 2026-09-11: three spins
-- and a weave-cloth all "busy" behind the first spin's walk). Compare
-- as numbers.
local function child_is_running(child_id)
  local wanted = tonumber(child_id)
  if wanted == nil then return false end
  for _, script in ipairs(dr.scripts.list()) do
    if tonumber(script.id) == wanted then return true end
  end
  return false
end

local function run_child(command)
  local name_and_arguments = split_script_command(string.sub(command, 2))
  local script_name = name_and_arguments[1]
  local script_arguments = {}
  for index = 2, #name_and_arguments do
    script_arguments[#script_arguments + 1] = name_and_arguments[index]
  end

  local started, child_id = dr.scripts.start(script_name, script_arguments)
  if not started then
    if string.find(tostring(child_id or ""), "not found", 1, true) then
      dr.log("DRC: Failed to find a script named '" .. tostring(script_name) .. "'")
    end
    dr.log("[multi] " .. tostring(child_id
      or ("unable to start " .. tostring(script_name))))
    return
  end

  -- DRC.wait_for_script_to_complete always pauses two seconds after a
  -- successful start, then polls the exact child handle every half second.
  dr.wait_ms(2000)
  while child_is_running(child_id) do dr.wait_ms(500) end
end

local raw_arguments = aggregate_arguments(context)
if raw_arguments == "" or raw_arguments == "help" then
  dr.log("For usage, see https://elanthipedia.play.net/Lich_script_repository#multi")
  return { ok=true, status="help", repetitions=0, commands=0 }
end

local cleaned = raw_arguments
local quote_end = #cleaned
if string.sub(cleaned, -1) == "\n" then
  quote_end = quote_end - 1
end
local quoted_body = string.sub(cleaned, 2, quote_end - 1)
if quote_end >= 2 and string.sub(cleaned, 1, 1) == "\""
    and string.sub(cleaned, quote_end, quote_end) == "\""
    and not string.find(quoted_body, "\n", 1, true) then
  -- Ruby's $ anchor also matches immediately before one final LF.
  cleaned = quoted_body
end

local delimiter = string.find(cleaned, ",", 1, true) and "," or ";"
local commands = split_commands(cleaned, delimiter)
local repetitions = 0
if #commands > 0 then
  if dr.match("^\\d+$", commands[1]) then
    repetitions = ruby_to_i(table.remove(commands, 1))
  else
    repetitions = ruby_to_i(table.remove(commands))
  end
end

-- Ruby integers are arbitrary precision; Lua's native numeric loop counter is
-- exact through 2^53.  Multi deliberately keeps the native representation:
-- counts above that are not exactly representable and cannot be completed in
-- a script lifetime, while every gameplay-realizable count is unchanged.

-- A game step goes to the game AS TYPED (Brachius 2026-09-23): no command
-- registry, no answer check, no stop. This is a hand-run helper, not
-- automation; the only wait is for the answer's prompt (so the next step's
-- roundtime wait sees the roundtime), capped at 15 s, and a silent answer
-- is simply moved past.
local function send_to_game(text)
  dr.command(text, {}, { complete_on_prompt = true, timeout_ms = 15000 })
end
for _ = 1, repetitions do
  for _, command in ipairs(commands) do
    dr.wait_roundtime()
    local prefix = string.sub(command, 1, 1)
    if prefix == ":" or prefix == ";" then
      run_child(command)
    else
      send_to_game(command)
    end
  end
end

return { ok=true, status="complete", repetitions=repetitions,
         commands=#commands }
