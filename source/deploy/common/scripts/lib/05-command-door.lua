-- dr.command — THE one door for every scripted send (user decision
-- 2026-09-19: "bput for everything"). The engine send layer underneath
-- owns roundtime, typeahead, stun, web and posture recovery; this door
-- owns WHAT COUNTS AS AN ANSWER.
--
--   dr.command(text, patterns, options)   caller's own patterns: sent as
--                                         is, the caller owns the timeout
--                                         (every hunt/crafting bput site).
--   dr.command(text)                      registry send: the answers come
--                                         from data/command-messages.yaml
--                                         (success / failure / confirm);
--                                         result.kind says which arrived.
--                                         No known answer within 15 s, or
--                                         no entry at all = FATAL stop
--                                         naming the command, the file and
--                                         the lines seen, casting-style.
--   dr.command(text, {}, {complete_on_prompt = true})
--                                         a block READ (wealth, inv, exp):
--                                         completes on the prompt that
--                                         FOLLOWS at least one line of
--                                         text, never on a bare prompt
--                                         (the old fput bug). Hand-run
--                                         helpers (multi, chain) only:
--                                         automation reads use
--                                         dr.commands.read below.
--   dr.commands.read(text, known_start, options)
--                                         a block READ that obeys the send
--                                         rule (Brachius 2026-09-27): the wait
--                                         ends ONLY on the prompt after a
--                                         line matching known_start (the
--                                         answer's own first line); a line
--                                         matching options.failure is a
--                                         FATAL stop at once; nothing known
--                                         within the timeout (15 s) is a
--                                         FATAL stop naming the command,
--                                         the anchor and the lines seen.
--
-- The native binding is captured once here; a probe that replaces
-- dr.command afterwards drives everything above it.

dr.commands = dr.commands or {}
local commands = dr.commands

commands.native = commands.native or dr.command
assert(type(commands.native) == "function", "05-command-door: dr.command missing")
-- Probes swap dr.commands.native to fake the engine underneath the door.
local function native_command(text, patterns, options)
  return commands.native(text, patterns, options)
end

local TIMEOUT_MS = 15000
local PATTERN_LIMIT = 3800 -- the engine caps one pattern at 4096 chars

local function debug(text)
  dr.log("[commands] " .. text)
end

local function trim(text)
  if text == nil then return "" end
  local caps = dr.captures("^\\s*(.*?)\\s*$", tostring(text))
  return caps and caps[2] or tostring(text)
end

-- A literal fragment as a PCRE that matches anywhere in a line with
-- flexible whitespace (the game double-spaces after some periods).
local function fragment_pattern(text)
  local out = {}
  local index = 1
  local length = #text
  local in_space = false
  while index <= length do
    local char = string.sub(text, index, index)
    if char == " " or char == "\t" then
      if not in_space then out[#out + 1] = "\\s+" end
      in_space = true
    else
      in_space = false
      if dr.match("[A-Za-z0-9]", char) then
        out[#out + 1] = char
      else
        out[#out + 1] = "\\" .. char
      end
    end
    index = index + 1
  end
  return table.concat(out)
end
commands.fragment_pattern = fragment_pattern

---------------------------------------------------------------------------
-- Registry: data/command-messages.yaml
---------------------------------------------------------------------------

local registry_cache = nil
local registry_override_path = nil

-- Test seam: point the door at a specific registry file.
function commands.set_registry_path(path)
  registry_override_path = path
  registry_cache = nil
end

function commands.reset_registry()
  registry_cache = nil
end

local function registry_candidates()
  if registry_override_path then return { registry_override_path } end
  local scripts = tostring(dr.paths.scripts)
  return {
    -- The file Brachius edits (<project>/data/...): five levels up from a
    -- package's scripts dir, six from the source tree's.
    scripts .. "/../../../../../data/command-messages.yaml",
    scripts .. "/../../../../../../data/command-messages.yaml",
    -- The package copy (game-data/) is the fallback.
    scripts .. "/../game-data/command-messages.yaml",
  }
end

local function as_list(value)
  if value == nil then return {} end
  if type(value) ~= "table" then return { value } end
  local out = {}
  for index, entry in ipairs(value) do out[index] = entry end
  return out
end

local function has_lines(entry)
  return #entry.success > 0 or #entry.failure > 0 or #entry.confirm > 0
      or entry.silent
end

local function load_registry()
  if registry_cache then return registry_cache end
  local data, path, why = nil, nil, nil
  for _, candidate in ipairs(registry_candidates()) do
    local handle = io.open(candidate, "r")
    if handle then
      handle:close()
      data, why = dr.yaml.load(candidate)
      path = candidate
      break
    end
  end
  if not data then
    error("FATAL: the command registry data/command-messages.yaml could not be"
          .. " read (" .. tostring(why or "no copy found next to the project or the package")
          .. "). No plain command can be sent without it.", 0)
  end
  if type(data.commands) ~= "table" then
    error("FATAL: " .. path .. " has no `commands:` section.", 0)
  end
  local registry = { entries = {}, keys = {}, path = path }
  for key, raw in pairs(data.commands) do
    if type(raw) ~= "table" then
      error("FATAL: command '" .. tostring(key) .. "' in " .. path
            .. " is not a map of fields.", 0)
    end
    local entry = {
      key = string.lower(trim(key)),
      success = as_list(raw.success),
      failure = as_list(raw.failure),
      confirm = as_list(raw.confirm),
      unverified = raw.unverified == true,
      -- silent: true = the game may answer with NOTHING (stop play when
      -- nothing is playing): the wait may also end on the prompt that
      -- follows the send, result.kind = "silent". Live 2026-09-19: Ratti's
      -- performance stopped on a silent 'stop play'.
      silent = raw.silent == true,
      note = raw.note,
    }
    registry.entries[entry.key] = entry
    registry.keys[#registry.keys + 1] = entry.key
  end
  -- Longest key first, so the first whole-word prefix hit is the winner.
  table.sort(registry.keys, function(a, b)
    if #a ~= #b then return #a > #b end
    return a < b
  end)
  registry_cache = registry
  debug("registry read from " .. path)
  return registry
end

function commands.registry()
  return load_registry()
end

-- The entry answering `text`: the longest key that is a whole-word prefix
-- of the command AND has lines. An unverified (empty) entry is skipped so
-- the next-shorter key applies. nil when nothing fits.
function commands.find(text)
  local registry = load_registry()
  local lowered = string.lower(trim(text))
  for _, key in ipairs(registry.keys) do
    if lowered == key
        or (#lowered > #key and string.sub(lowered, 1, #key) == key
            and string.sub(lowered, #key + 1, #key + 1) == " ") then
      local entry = registry.entries[key]
      if has_lines(entry) then return entry end
    end
  end
  return nil
end

-- One alternation per family, chunked under the engine's pattern cap.
local function add_family(arms, kind, lines)
  local current = ""
  for _, line in ipairs(lines) do
    if type(line) == "string" and trim(line) ~= "" then
      local fragment = fragment_pattern(trim(line))
      if current == "" then
        current = fragment
      elseif #current + #fragment + 1 > PATTERN_LIMIT then
        arms.patterns[#arms.patterns + 1] = "(?i)" .. current
        arms.kinds[#arms.kinds + 1] = kind
        current = fragment
      else
        current = current .. "|" .. fragment
      end
    end
  end
  if current ~= "" then
    arms.patterns[#arms.patterns + 1] = "(?i)" .. current
    arms.kinds[#arms.kinds + 1] = kind
  end
end

local function entry_arms(entry)
  local arms = { patterns = {}, kinds = {} }
  add_family(arms, "success", entry.success)
  add_family(arms, "failure", entry.failure)
  add_family(arms, "confirm", entry.confirm)
  return arms
end
commands.entry_arms = entry_arms

---------------------------------------------------------------------------
-- The door
---------------------------------------------------------------------------

local function has_patterns(patterns)
  if type(patterns) == "string" then return patterns ~= "" end
  if type(patterns) == "table" then return #patterns > 0 end
  return false
end

local function copy_options(options)
  local out = {}
  for key, value in pairs(options or {}) do out[key] = value end
  return out
end

local function seen_lines(result)
  local lines = {}
  for _, line in ipairs((type(result) == "table" and result.lines) or {}) do
    lines[#lines + 1] = "  | " .. tostring(line)
  end
  if #lines == 0 then return "  (nothing but prompts arrived)" end
  return table.concat(lines, "\n")
end

local function registry_send(text, options)
  options = options or {}
  local registry = load_registry()
  local entry = commands.find(text)
  local native = {
    scope = "line",
    timeout_ms = options.timeout_ms or TIMEOUT_MS,
    -- A silent-capable entry also ends on the prompt after the send (a
    -- known line in the same chunk still wins: lines are judged first).
    complete_on_prompt = (entry ~= nil and entry.silent == true),
    maximum_diagnostic_lines = options.maximum_diagnostic_lines or 60,
  }
  for _, key in ipairs({ "dispatch_timeout_ms", "maximum_buffer_characters",
                         "class", "priority", "lease_token" }) do
    if options[key] ~= nil then native[key] = options[key] end
  end
  local arms = entry and entry_arms(entry) or { patterns = {}, kinds = {} }
  -- The caller's own known answers on top of the registry's (2026-09-29:
  -- `release <spell>` adds the spell's wear-off line from the spell
  -- library, so a release line is written once, in the spell entry).
  if type(options.also) == "table" then
    if type(options.also.success) == "table" then
      add_family(arms, "success", options.also.success)
    end
    if type(options.also.failure) == "table" then
      add_family(arms, "failure", options.also.failure)
    end
  end

  -- Lich's bput: waitrt? BEFORE sending, so the answer clock starts clean.
  dr.wait_roundtime()
  -- A graceful stop typed during that wait lands before the send (Tirax
  -- first-aid 2026-09-21); the activity door checks the same way.
  if dr.activity_support and dr.activity_support.graceful_checkpoint then
    dr.activity_support.graceful_checkpoint()
  end
  local result = native_command(text, arms.patterns, native)
  if type(result) ~= "table" or type(result.reason) ~= "string" then
    error("dr.command returned an invalid result", 2)
  end
  if result.reason == "match" then
    result.kind = arms.kinds[result.pattern_index or 0] or "success"
    result.entry = entry and entry.key or nil
    return result
  elseif result.reason == "prompt" and entry and entry.silent then
    result.kind = "silent"
    result.entry = entry.key
    return result
  elseif result.reason == "timeout" then
    if entry then
      error("FATAL: no answer to '" .. text .. "' within "
            .. tostring(math.floor(native.timeout_ms / 1000)) .. " s: none of the"
            .. " success, failure or confirm lines under `" .. entry.key .. "` in "
            .. registry.path .. " arrived. Lines seen while waiting:\n"
            .. seen_lines(result) .. "\nIf the game printed a new wording, add it"
            .. " under success: or failure: for `" .. entry.key .. "`.", 0)
    end
    error("FATAL: '" .. text .. "' has no entry in the command registry ("
          .. registry.path .. "), so no answer could be recognised within "
          .. tostring(math.floor(native.timeout_ms / 1000)) .. " s. Lines seen"
          .. " while waiting:\n" .. seen_lines(result)
          .. "\nAdd a `" .. string.lower(trim(text)) .. ":` entry (or a shorter"
          .. " prefix of it) with the game's answer under success: or failure:.", 0)
  elseif result.reason == "blocked" then
    -- The send layer could not get the command past a stun, web or posture
    -- blocker (user 2026-09-18: recovery failing means look at why).
    error("FATAL: '" .. text .. "' " .. tostring(result.error), 0)
  end
  return result
end

-- A block read anchored on the answer's own first line (the health check
-- and kiosk shape, lifted here 2026-09-27 so every read shares it).
function commands.read(text, known_start, options)
  if type(text) ~= "string" or text == "" then
    error("dr.commands.read text must be a non-empty string", 2)
  end
  if type(known_start) ~= "string" or known_start == "" then
    error("dr.commands.read('" .. text .. "') needs the answer's known first line", 2)
  end
  options = options or {}
  local timeout_ms = tonumber(options.timeout_ms) or TIMEOUT_MS
  local native = {
    scope = "line",
    complete_on_prompt = true,
    prompt_after = known_start,
    timeout_ms = timeout_ms,
    maximum_buffer_characters = options.maximum_buffer_characters or 32768,
    maximum_diagnostic_lines = options.maximum_diagnostic_lines or 120,
  }
  for _, key in ipairs({ "dispatch_timeout_ms", "class", "priority", "lease_token" }) do
    if options[key] ~= nil then native[key] = options[key] end
  end
  dr.wait_roundtime()
  if dr.activity_support and dr.activity_support.graceful_checkpoint then
    dr.activity_support.graceful_checkpoint()
  end
  -- Through the public door (not the captured native) so a probe that
  -- replaces dr.command sees this read like any other send.
  local result = dr.command(text, {}, native)
  if type(result) ~= "table" or type(result.reason) ~= "string" then
    error("dr.command returned an invalid result", 2)
  end
  if result.reason == "blocked" then
    error("FATAL: '" .. text .. "' " .. tostring(result.error), 0)
  end
  if options.failure then
    for _, line in ipairs(result.lines or {}) do
      if dr.match(options.failure, tostring(line)) then
        error("FATAL: '" .. text .. "' was refused: " .. tostring(line), 0)
      end
    end
  end
  if result.reason ~= "prompt" and result.reason ~= "match" then
    error("FATAL: no known answer to '" .. text .. "' within "
          .. tostring(math.floor(timeout_ms / 1000)) .. " s (waited for a line matching "
          .. known_start .. "). Lines seen:\n" .. seen_lines(result)
          .. "\nIf the game printed a new wording, teach the caller's known_start.", 0)
  end
  return result
end

-- The replacement dr.command.
function dr.command(text, patterns, options)
  if type(text) ~= "string" or text == "" then
    error("dr.command text must be a non-empty string", 2)
  end
  if has_patterns(patterns) then
    return native_command(text, patterns, options)
  end
  options = options or {}
  if options.complete_on_room then
    return native_command(text, patterns, options)
  end
  if options.complete_on_prompt == true or options.prompt_after ~= nil then
    -- A block read: never let a bare prompt (no text since the send) end
    -- the wait — that is the 14 ms early close that doubled bob into
    -- roundtime (Ratti 2026-09-19).
    local native = copy_options(options)
    if native.prompt_after == nil then native.prompt_after = "^.+$" end
    return native_command(text, patterns, native)
  end
  if options.complete_on_prompt == false then
    -- An explicit "wait for nothing but the timeout" (no callers today).
    return native_command(text, patterns, options)
  end
  return registry_send(text, options)
end

