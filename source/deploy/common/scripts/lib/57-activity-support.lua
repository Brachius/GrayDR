-- Shared helpers for the ordered training activities. This layer owns no
-- timers or listeners while idle; activities load it once with the other
-- package libraries and allocate watches only for the duration of a run.

dr.activity_support = dr.activity_support or {}
local support = dr.activity_support

-- One complete skill snapshot feeds every consumer (activities, travel,
-- Tarantula, and later combat). The engine normally starts it at the first
-- in-game prompt. This bounded wait handles a script launched during that
-- startup exchange; only if startup did not complete do we issue one direct
-- fallback request. There is no idle timer or polling after readiness.
function dr.skills.ensure(options)
  options = options or {}
  local snapshot = dr.skills.snapshot()
  if snapshot.complete then return true, snapshot end

  local wait_ms = tonumber(options.startup_wait_ms) or 3000
  if wait_ms < 0 then wait_ms = 0 end
  if wait_ms > 10000 then wait_ms = 10000 end
  local waited = 0
  while waited < wait_ms do
    local slice = math.min(50, wait_ms - waited)
    dr.wait_ms(slice)
    waited = waited + slice
    snapshot = dr.skills.snapshot()
    if snapshot.complete then return true, snapshot end
  end

  local timeout_ms = tonumber(options.timeout_ms) or 12000
  -- Anchored on the answer's own first line, the whole-line "Circle: N"
  -- (Brachius's live paste 2026-09-27; INFO's "Gender: ... Circle:" line cannot
  -- match a whole-line anchor). No such line = FATAL inside the door.
  local result = dr.commands.read("exp all 0", "^Circle:\\s+\\d+\\s*$", {
    timeout_ms = timeout_ms,
    maximum_diagnostic_lines = 20,
  })
  -- The prompt can complete this command BEFORE the skill table has been
  -- parsed (live-hit at login, Alaint 2026-08-18: the connection's own
  -- refresh was still streaming). Completeness is the real signal — poll
  -- for it instead of checking once.
  local settled = 0
  while settled < timeout_ms do
    snapshot = dr.skills.snapshot()
    if snapshot.complete then return true, snapshot end
    dr.wait_ms(250)
    settled = settled + 250
  end
  snapshot = dr.skills.snapshot()
  if snapshot.complete then return true, snapshot end
  return false, "skill snapshot failed: " .. tostring(result.reason)
         .. " " .. tostring(result.error or "")
end

function support.setting(id, default)
  local value, why = dr.settings.get(id)
  if value == nil then
    if why == "unknown_setting" or why == "unavailable" then return default end
    error("unable to read " .. id .. ": " .. tostring(why), 0)
  end
  return value
end

local function normalized_room_name(value)
  local text = string.lower(tostring(value or ""))
  local first, last = 1, #text
  while first <= last and string.sub(text, first, first) == " " do
    first = first + 1
  end
  while last >= first and string.sub(text, last, last) == " " do
    last = last - 1
  end
  local result = ""
  local previous_separator = false
  for index = first, last do
    local character = string.sub(text, index, index)
    local separator = character == " " or character == "-"
    if separator then
      if not previous_separator then result = result .. "_" end
    else
      result = result .. character
    end
    previous_separator = separator
  end
  return result
end

local function positive_room(value)
  local number = tonumber(value)
  if number and number > 0 and number == math.floor(number) then return number end
  return nil
end

-- Resolve a user-facing room reference. Numbers remain valid, while names
-- restore the reuse that Lich YAML anchors previously supplied.
function support.resolve_room(reference)
  local direct = positive_room(reference)
  if direct then return direct, "number" end
  -- An event-island room's own name ("h249", Hollow Eve; 2026-11-01).
  local event_room = type(reference) == "string" and dr.travel and dr.travel.room_key
    and dr.match("^[A-Za-z][0-9]+$", reference) and dr.travel.room_key(reference) or nil
  if event_room then return event_room, "event room" end

  local name = normalized_room_name(reference)
  if name == "" then return nil, "blank room reference" end

  local aliases = support.setting("room_aliases", {})
  if type(aliases) == "table" then
    for alias, value in pairs(aliases) do
      if normalized_room_name(alias) == name then
        local room = positive_room(value)
        if room then return room, "room_aliases." .. tostring(alias) end
        return nil, "room alias '" .. tostring(alias)
          .. "' is not a positive GrayDR room UID"
      end
    end
  end

  if name == "magic_room" or name == "magic_training_room" then
    local config = dr.configuration and dr.configuration.magic_training
      and select(1, dr.configuration.magic_training()) or nil
    local configured = type(config) == "table" and config.room or nil
    local room = positive_room(configured)
    if room then return room, "magic_training_room" end
    local configured_name = normalized_room_name(configured)
    if configured_name ~= "" and configured_name ~= "magic_room"
        and configured_name ~= "magic_training_room" then
      local resolved, source = support.resolve_room(configured)
      if resolved then
        return resolved, "magic_training_room -> " .. tostring(source)
      end
      return nil, "magic_training_room refers to " .. tostring(source)
    end
    name = "magic_training_room"
  elseif name == "picking_room" then
    name = "pick_room"
  elseif name == "outdoor_room" then
    name = "outdoors_room"
  end

  local candidates = { name }
  if not string.find(name, ".", 1, true) then
    candidates[#candidates + 1] = "activities." .. name
    candidates[#candidates + 1] = "crafting." .. name
    candidates[#candidates + 1] = "magic." .. name
  end
  for _, path in ipairs(candidates) do
    local room = positive_room(support.setting(path, nil))
    if room then return room, path end
  end
  return nil, "no configured room named '" .. tostring(reference) .. "'"
end

-- Lich Script#initialize re-scans a child's argument words with quote
-- awareness, so `:sew stow sewing 3 "duffel bag" burlap duffel.bag` inside
-- multi reaches sew with one recipe name. Multi (ours and Lich's) splits
-- on spaces, so the pieces arrive as `"duffel` and `bag"`; glue any run
-- that opens with a quote back into one word and drop the quotes. Words
-- that arrive whole (workorders passes "cloth duffel bag" as one entry)
-- are left exactly as they are. (user 2026-09-11)
local function glue_quoted_words(values)
  local result = {}
  local open = nil
  for _, value in ipairs(values) do
    local word = tostring(value)
    if open ~= nil then
      open = open .. " " .. word
      if string.sub(word, -1) == "\"" then
        result[#result + 1] = string.sub(open, 2, -2)
        open = nil
      end
    elseif string.sub(word, 1, 1) == "\"" then
      if #word >= 2 and string.sub(word, -1) == "\"" then
        result[#result + 1] = string.sub(word, 2, -2)
      else
        open = word
      end
    else
      result[#result + 1] = word
    end
  end
  -- An unclosed quote keeps its words, quote stripped, like Lich's scan.
  if open ~= nil then result[#result + 1] = string.sub(open, 2) end
  return result
end
support.glue_quoted_words = glue_quoted_words

function support.argv(context)
  context = context or {}
  if type(context.argv) == "table" then return glue_quoted_words(context.argv) end
  local text = tostring(context.arguments or "")
  local values = {}
  local cursor = 1
  while cursor <= #text do
    while cursor <= #text and string.sub(text, cursor, cursor) == " " do
      cursor = cursor + 1
    end
    if cursor > #text then break end
    local boundary = string.find(text, " ", cursor, true)
    if not boundary then
      values[#values + 1] = string.sub(text, cursor)
      break
    end
    values[#values + 1] = string.sub(text, cursor, boundary - 1)
    cursor = boundary + 1
  end
  return values
end

function support.has_arg(context, wanted)
  wanted = string.lower(tostring(wanted))
  for _, value in ipairs(support.argv(context)) do
    if string.lower(tostring(value)) == wanted then return true end
  end
  return false
end

function support.numeric_arg(context)
  for _, value in ipairs(support.argv(context)) do
    local number = tonumber(value)
    if number then return number end
  end
  return nil
end

function support.split(text)
  text = tostring(text or "")
  local values = {}
  local cursor = 1
  while cursor <= #text do
    local boundary = string.find(text, ";", cursor, true)
    local value
    if boundary then
      value = string.sub(text, cursor, boundary - 1)
      cursor = boundary + 1
    else
      value = string.sub(text, cursor)
      cursor = #text + 1
    end
    local trimmed = dr.captures("^\\s*(.*?)\\s*$", value)
    value = trimmed and trimmed[2] or value
    if value ~= "" then values[#values + 1] = value end
  end
  return values
end

function support.contains(values, text)
  text = string.lower(tostring(text or ""))
  for _, value in ipairs(values or {}) do
    if string.find(text, string.lower(value), 1, true) then return true end
  end
  return false
end

-- Lich DRRoom.npcs: the final noun of every LIVE bold NPC in the room
-- ("Outfitting Society Master Jakke" -> "Jakke", "an Engineering Master"
-- -> "Master"). The engine roster already carries each NPC's noun.
function support.room_npc_nouns()
  local nouns = {}
  for _, npc in ipairs(((dr.field("room") or {}).npc_roster) or {}) do
    if not npc.dead then
      local noun = tostring(npc.noun or "")
      if noun == "" then
        local final = dr.captures("([A-Za-z'-]+)\\s*$", tostring(npc.display_name or ""))
        noun = final and final[2] or ""
      end
      if noun ~= "" then nouns[#nouns + 1] = noun end
    end
  end
  return nouns
end

-- DRRoom.npcs.include?(name): EXACT noun match, never a word search over
-- the room text. Live 2026-09-11 (Matza): a word search for "Master" hit
-- "Outfitting Society Master Jakke", so workorders asked the outfitting
-- master for shaping work 60 times instead of walking to the Engineering
-- Master.
function support.room_has_npc(name)
  name = string.lower(tostring(name or ""))
  if name == "" then return false end
  for _, noun in ipairs(support.room_npc_nouns()) do
    if string.lower(noun) == name then return true end
  end
  return false
end

function support.roster_has(text, name)
  name = tostring(name or "")
  if not dr.match("^[A-Za-z][A-Za-z'-]*$", name) then return false end
  return dr.match("(?i)(?:^|[^A-Za-z'-])" .. name
                  .. "(?:$|[^A-Za-z'-])", tostring(text or ""))
end

function support.skill(name)
  local record, why = dr.skills.get(name)
  if not record and why == "not_observed" then
    local ready, detail = dr.skills.ensure()
    if not ready then
      error("skill " .. name .. " is unavailable: " .. tostring(detail), 0)
    end
    record, why = dr.skills.get(name)
  end
  if not record then error("skill " .. name .. " is unavailable: "
                           .. tostring(why), 0) end
  return record
end

function support.mindstate(name)
  return support.skill(name).mindstate
end

-- A skill that can learn nothing more: mind locked (34/34), or at the
-- rank cap, where the game reports "clear (0/34)" forever (Brachius's
-- Perception 1750, 2026-09-30). Every "keep going until it locks" loop
-- treats the cap as locked, like the Lich scripts do.
support.RANK_CAP = 1750
function support.learning_done(name)
  if (tonumber(support.mindstate(name)) or 0) >= 34 then return true end
  return (tonumber(support.skill(name).rank) or 0) >= support.RANK_CAP
end

-- Graceful stop (.gka 2026-08-30). A "full" request interrupts activities
-- at the next COMMAND boundary — the definition of a safe point: nothing
-- is in flight between commands. It raises a marker error that unwinds
-- the activity; master-train recognizes the marker, cleans hands, and
-- walks to the safe room. Combat and handoff execution SUPPRESS the
-- checkpoint (they own richer graceful paths: finish the kill / finish
-- the item exchange). The latch disarms the checkpoint once the unwind
-- has begun so cleanup commands can run.
local GRACEFUL_MARKER = "GRACEFUL_STOP_REQUESTED"
local graceful_latched = false
local graceful_suppressed = 0

function support.suppress_graceful_checkpoint(on)
  graceful_suppressed = graceful_suppressed + (on and 1 or -1)
  if graceful_suppressed < 0 then graceful_suppressed = 0 end
end

function support.latch_graceful()
  graceful_latched = true
end

function support.graceful_stop_error(err)
  return type(err) == "string"
    and string.find(err, GRACEFUL_MARKER, 1, true) ~= nil
end

-- Run fn with the graceful checkpoint UN-suppressed, whatever the current
-- depth, then put that exact depth back (a lift/re-engage pair would
-- clamp at zero and leave a stale level when called outside the
-- suppressing scope). The hunt uses it for the pre-hunt buffs
-- (2026-09-21): the buffs' between-cast checkpoints fire inside, the
-- hunt's own suppression is back for travel and combat.
function support.with_graceful_checkpoints(fn)
  local saved = graceful_suppressed
  graceful_suppressed = 0
  local values = table.pack(pcall(fn))
  graceful_suppressed = saved
  if not values[1] then error(values[2], 0) end
  return table.unpack(values, 2, values.n)
end

function support.graceful_checkpoint()
  if graceful_latched or graceful_suppressed > 0 then return end
  if (dr.graceful_requested and dr.graceful_requested()) ~= "full" then
    return
  end
  graceful_latched = true
  error(GRACEFUL_MARKER, 0)
end

-- The activity door: the graceful-stop (.gka) checkpoint, then
-- dr.command (lib/05-command-door.lua). With patterns the caller owns
-- the verdict and the timeout (15 s, Lich bput's default). Without
-- patterns the command registry (data/command-messages.yaml) supplies
-- the answers and an unrecognised one is a FATAL stop.
function support.command(command, patterns, options)
  support.graceful_checkpoint()
  options = options or {}
  if type(patterns) == "table" and #patterns == 0 then patterns = nil end
  if patterns == nil then
    return dr.command(command, nil, {
      timeout_ms = options.timeout_ms,
      maximum_buffer_characters = options.maximum_buffer_characters,
      maximum_diagnostic_lines = options.maximum_diagnostic_lines,
    })
  end
  dr.wait_roundtime()
  -- Check again AFTER the roundtime wait (Tirax first-aid 2026-09-21: a
  -- .gka typed during a 20 s study roundtime passed the check above, sat
  -- out the wait, and one more study went out before the next command's
  -- check caught it). A stop typed inside any roundtime now lands before
  -- the very next send.
  support.graceful_checkpoint()
  local result = dr.command(command, patterns, {
    scope = "line", case_insensitive = true, complete_on_prompt = false,
    timeout_ms = options.timeout_ms or 15000,
    maximum_buffer_characters = options.maximum_buffer_characters or 8192,
    maximum_diagnostic_lines = options.maximum_diagnostic_lines or 60,
  })
  if result.reason == "timeout" and not options.suppress_no_match then
    dr.log("No match was found after " .. tostring((options.timeout_ms or 15000) / 1000)
           .. " seconds for command '" .. command .. "'")
  elseif result.reason == "blocked" then
    error("FATAL: '" .. command .. "' " .. tostring(result.error), 0)
  end
  return result
end

-- One authoritative Burgle heat query shared by Burgle itself and Hunt.
-- true means the character is still on cooldown; false means Burgle is ready.
function support.burgle_on_cooldown()
  local result = support.command("burgle recall", {
    "The heat has died down from your last caper",
    "You should wait at least \\d+ roisaen for the heat to die down",
  })
  if result.reason ~= "match" then return nil, result end
  return result.pattern_index == 2, result
end

function support.expect(command, patterns, label, options)
  local result = support.command(command, patterns, options)
  if result.reason ~= "match" then
    error((label or command) .. " failed: " .. tostring(result.reason)
          .. " " .. tostring(result.error or ""), 0)
  end
  return result
end

function support.walk(room, label)
  local resolved, why = support.resolve_room(room)
  if not resolved then
    error((label or "destination") .. " is not configured: "
      .. tostring(why), 0)
  end
  -- Walk provenance (added 2026-08-24, Dehaka road-forging diagnosis):
  -- every scripted journey names its target and requester in the log so
  -- a wrong destination is attributable from the transcript alone.
  local function room_label(room_key)
    local key = tonumber(room_key)
    if key and dr.travel.room_name then return dr.travel.room_name(key) end
    return tostring(room_key or "?")
  end
  local here = room_label((dr.field("room") or {}).number)
  dr.log("[walk] " .. here .. " -> " .. room_label(resolved)
         .. " (" .. tostring(label or "unlabeled")
         .. (tostring(room) ~= tostring(resolved)
             and ", from '" .. tostring(room) .. "'" or "") .. ")")
  local ok, travel_error = dr.travel.walk_to(resolved, label)
  if not ok then error("unable to reach " .. (label or tostring(resolved))
                       .. ": " .. tostring(travel_error), 0) end
end

-- Shield of Light (Cleric): its conjured tower shield cannot be put away.
-- "stow left" makes it fade and it re-manifests in the hand a moment later
-- ("In a fiery blaze, a glowing tower shield appears in your left hand";
-- Tirax at burgle, live 2026-09-21). The only way to empty that hand is
-- to release the spell; the buff step casts it again later. Sent ONLY
-- when the Active Spells window shows the spell, never blind (the Lich
-- scripts' 1,047 blind "release sol" sends were 85% "Release what?").
function support.release_shield_of_light()
  local active = dr.spells.active()
  if type(active) ~= "table" or active["Shield of Light"] == nil then
    return false
  end
  dr.command("release sol")
  dr.wait_ms(500)
  return true
end

function support.empty_hands()
  support.release_shield_of_light()
  local hands = dr.hands()
  if not hands.right.empty then dr.command("stow right") end
  if not hands.left.empty then dr.command("stow left") end
  local waited = 0
  while waited < 5000 do
    if dr.items.hands_empty() then return true end
    dr.wait_ms(250)
    waited = waited + 250
  end
  return false
end

function support.stop_playing()
  support.command("stop play", {
    "(?i)You stop playing|In the name of|not performing|not playing"
  }, { timeout_ms = 5000 })
end

function support.fix_standing()
  local standing = dr.status("IconSTANDING")
  if standing == "y" then return true end
  support.command("stand", {
    "(?i)You stand|already standing|must stand|struggle to stand"
  }, { timeout_ms = 6000 })
  return dr.status("IconSTANDING") == "y"
end
