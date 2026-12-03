-- dr.yaml — a small reader for the hand-edited data files under
-- <project>/data (2026-09-17, built for data/spell-messages.yaml). It reads
-- the subset those files use, nothing more:
--
--   key:            a map or a list follows (deeper indent)
--   key: value      scalar: "double quoted" (\" and \\ escapes), 'single
--                   quoted', true/false, integers, or a plain word/phrase
--   key: [a, b, c]  flow list of plain or quoted items ([] = empty)
--   key: >-         folded block: the indented lines below, joined by spaces
--   - item          list entry (scalar; a "- key: value" entry is a one-key map)
--   # comment       at line start, or after whitespace outside quotes
--
-- Anything else raises an error naming the line, so a typo in the data file
-- is a loud stop, never a silently missing spell. Lua patterns are off in
-- scripts (CPU guard), so this walks characters with string.sub and uses
-- dr.captures (PCRE) for the line shapes.

dr = dr or {}
dr.yaml = dr.yaml or {}

local function fail(line_number, line, why)
  error("yaml line " .. tostring(line_number) .. ": " .. why .. " -- " .. tostring(line), 0)
end

local function trim(text)
  local caps = dr.captures("^\\s*(.*?)\\s*$", text)
  return caps and caps[2] or text
end

-- Strips a trailing comment that is not inside quotes.
local function strip_comment(line)
  local quote = nil
  local index = 1
  local length = #line
  while index <= length do
    local char = string.sub(line, index, index)
    if quote then
      if char == "\\" and quote == '"' then
        index = index + 1
      elseif char == quote then
        quote = nil
      end
    elseif char == '"' or char == "'" then
      quote = char
    elseif char == "#" then
      if index == 1 or dr.match("\\s", string.sub(line, index - 1, index - 1)) then
        return string.sub(line, 1, index - 1)
      end
    end
    index = index + 1
  end
  return line
end

local function indent_of(line)
  local count = 0
  while string.sub(line, count + 1, count + 1) == " " do count = count + 1 end
  return count
end

-- Reads one quoted string starting at `start` (the quote character); returns
-- the value and the index just past the closing quote.
local function read_quoted(text, start, line_number, line)
  local quote = string.sub(text, start, start)
  local parts = {}
  local index = start + 1
  local length = #text
  while index <= length do
    local char = string.sub(text, index, index)
    if quote == '"' and char == "\\" then
      local next_char = string.sub(text, index + 1, index + 1)
      if next_char == "n" then parts[#parts + 1] = "\n"
      elseif next_char == "t" then parts[#parts + 1] = "\t"
      else parts[#parts + 1] = next_char end
      index = index + 2
    elseif char == quote then
      if quote == "'" and string.sub(text, index + 1, index + 1) == "'" then
        parts[#parts + 1] = "'"
        index = index + 2
      else
        return table.concat(parts), index + 1
      end
    else
      parts[#parts + 1] = char
      index = index + 1
    end
  end
  fail(line_number, line, "unterminated quoted string")
end

local function plain_scalar(text)
  if text == "true" then return true end
  if text == "false" then return false end
  if text == "null" or text == "~" then return nil end
  if dr.match("^-?\\d+$", text) then return tonumber(text) end
  return text
end

local function parse_scalar(text, line_number, line)
  text = trim(text)
  if text == "" then return nil end
  local first = string.sub(text, 1, 1)
  if first == '"' or first == "'" then
    local value, after = read_quoted(text, 1, line_number, line)
    if trim(string.sub(text, after)) ~= "" then
      fail(line_number, line, "text after the closing quote")
    end
    return value
  end
  if first == "[" then
    if string.sub(text, -1) ~= "]" then fail(line_number, line, "unterminated flow list") end
    local inner = string.sub(text, 2, -2)
    local items = {}
    local index = 1
    local length = #inner
    while index <= length do
      while string.sub(inner, index, index) == " " do index = index + 1 end
      if index > length then break end
      local char = string.sub(inner, index, index)
      if char == '"' or char == "'" then
        local value, after = read_quoted(inner, index, line_number, line)
        items[#items + 1] = value
        index = after
        while string.sub(inner, index, index) == " " do index = index + 1 end
        if index <= length then
          if string.sub(inner, index, index) ~= "," then
            fail(line_number, line, "expected a comma in the flow list")
          end
          index = index + 1
        end
      else
        local comma = string.find(inner, ",", index, true)
        local piece = comma and string.sub(inner, index, comma - 1) or string.sub(inner, index)
        items[#items + 1] = plain_scalar(trim(piece))
        index = comma and (comma + 1) or (length + 1)
      end
    end
    return items
  end
  return plain_scalar(text)
end

-- Parses YAML text into nested Lua tables (maps keyed by string, lists as
-- arrays). Key order is not preserved (maps are plain tables).
function dr.yaml.parse(text)
  local raw_lines = {}
  local start = 1
  while true do
    local newline = string.find(text, "\n", start, true)
    if not newline then
      raw_lines[#raw_lines + 1] = string.sub(text, start)
      break
    end
    raw_lines[#raw_lines + 1] = string.sub(text, start, newline - 1)
    start = newline + 1
  end

  local root = {}
  -- stack entries: { indent = n, node = table, kind = "map"|"list" }
  local stack = { { indent = -1, node = root, kind = "map" } }
  local pending = nil -- { parent = table, key = string, indent = n } awaiting a child block
  local block = nil   -- folded scalar collector { parent, key, indent, lines }

  local function close_pending_as(kind, indent)
    local container = {}
    pending.parent[pending.key] = container
    stack[#stack + 1] = { indent = indent, node = container, kind = kind }
    pending = nil
    return container
  end

  for line_number, raw in ipairs(raw_lines) do
    local line = raw
    if string.sub(line, -1) == "\r" then line = string.sub(line, 1, -2) end
    local stripped = strip_comment(line)
    local content = trim(stripped)
    if block then
      local indent = indent_of(stripped)
      if content ~= "" and indent > block.indent then
        block.lines[#block.lines + 1] = content
        goto continue
      elseif content == "" then
        goto continue
      else
        block.parent[block.key] = table.concat(block.lines, " ")
        block = nil
      end
    end
    if content ~= "" then
      local indent = indent_of(stripped)
      if pending and indent <= pending.indent then
        -- "key:" with nothing beneath it: an empty map
        pending.parent[pending.key] = {}
        pending = nil
      end
      -- A container's indent is the indent of ITS entries: pop every
      -- container whose entries sit deeper than this line.
      while #stack > 1 and stack[#stack].indent > indent do
        table.remove(stack)
      end
      local top = stack[#stack]

      if string.sub(content, 1, 2) == "- " or content == "-" then
        local item_text = content == "-" and "" or string.sub(content, 3)
        local list
        if pending then
          list = close_pending_as("list", indent)
        elseif top.kind == "list" and top.indent == indent then
          list = top.node
        else
          fail(line_number, line, "list entry without a list")
        end
        local entry = dr.captures("^([A-Za-z_][A-Za-z0-9_' ]*):(?:\\s+(.*))?$", item_text)
        if entry and not (string.sub(item_text, 1, 1) == '"' or string.sub(item_text, 1, 1) == "'") then
          local map = {}
          map[entry[2]] = parse_scalar(entry[3] or "", line_number, line)
          list[#list + 1] = map
        else
          list[#list + 1] = parse_scalar(item_text, line_number, line)
        end
      else
        local caps = dr.captures("^([^:#\\[\\-][^:]*?):(?:\\s+(.*)|)$", content)
        if not caps then fail(line_number, line, "expected `key:` or `- item`") end
        local key = trim(caps[2])
        local value_text = caps[3]
        local map
        if pending then
          map = close_pending_as("map", indent)
        elseif top.kind == "map" and (top.indent == indent or #stack == 1) then
          map = top.node
          if #stack == 1 then top.indent = indent end
        else
          fail(line_number, line, "map key at an unexpected indent")
        end
        if value_text == nil or value_text == false or trim(value_text) == "" then
          pending = { parent = map, key = key, indent = indent }
        elseif trim(value_text) == ">-" or trim(value_text) == ">" or trim(value_text) == "|" then
          block = { parent = map, key = key, indent = indent, lines = {} }
        else
          map[key] = parse_scalar(value_text, line_number, line)
        end
      end
    end
    ::continue::
  end
  if block then block.parent[block.key] = table.concat(block.lines, " ") end
  if pending then pending.parent[pending.key] = {} end
  return root
end

-- Reads and parses a file; returns nil, reason when it cannot be opened.
function dr.yaml.load(path)
  -- The engine's reader when it has one (dr.data, 2026-09-29): parsed once
  -- per process and shared, re-read when the file changes. The Lua reader
  -- below stays for older engines and for text that is not a file.
  if dr.data and type(dr.data.get) == "function" then
    local document, why = dr.data.get(path)
    if document == nil then return nil, why or ("cannot open " .. tostring(path)) end
    return document
  end
  local handle = io.open(path, "r")
  if not handle then return nil, "cannot open " .. tostring(path) end
  local text = handle:read("a")
  handle:close()
  return dr.yaml.parse(text)
end
