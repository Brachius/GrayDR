-- hospital-heal -- faithful port of custom/hospital-heal.lic.
--
-- Lich room 8908 is Quentin's Healerium.  GrayDR travel uses the game's
-- stable room UID instead of Lich's local map index.

local context = ... or {}
local support = dr.activity_support

local HOSPITAL_ROOM = 2014200
local QUEUE_POLL_SECONDS = 2
local COMPLETION_WATCH = "hospital-heal-complete"
local COMPLETION_PATTERN = "(?i)^The last of your wounds knit shut\\b"
  .. "|^You sit up\\.$"
  .. "|^Alaint whispers,\\s*\"done!?\"\\s*$"
-- The plant giving up on us while connected (Jang/Dehaka/Croflux logs,
-- 2026-09-17..19): it recoils FROM YOU (never "from <someone else>"), or
-- the ethereal plant fades away entirely. "wilts and fades slightly, a
-- lone plant remaining" is the thicket shrinking, not our plant going.
local PLANT_FAILURE_PATTERN = "(?i)^The vela'tohr \\w+ recoils from you\\b"
  .. "|vela'tohr .* wilts and fades\\.$"
local DEFAULT_PLANT_ADJECTIVES = { "vela'tohr", "swaying" }
local DEFAULT_PLANT_NOUNS = {
  "briar", "bush", "plant", "shrub", "thicket", "thornbush",
}
local OWN_CHARACTERS = {
  Alaint = true,
  Brachius = true,
  Braxa = true,
  Dehaka = true,
  Jang = true,
  Tirax = true,
}
local completion_watch_active = false

local function message(text)
  dr.log(text)
end

local function usage()
  message(" SCRIPT SUMMARY: Heal at the Empath's plant room when configured, else Quentin's hospital. ")
  message("")
  message(" SCRIPT CALL FORMAT AND ARG DESCRIPTIONS (arguments in brackets are optional):")
  message("  hospital-heal [force]")
  message("   force        Run the complete hospital workflow even with no injuries found. ")
end

local function parse_force()
  local args = support.argv(context)
  if #args == 0 then return false, false end
  if #args == 1 then
    local value = string.lower(tostring(args[1]))
    if value == "force" then return true, false end
    if value == "help" or value == "?" or value == "h" then
      usage()
      return false, true
    end
  end
  message("***INVALID ARGUMENTS DON'T MATCH ANY PATTERN***")
  message("Provided Arguments: '" .. table.concat(args, " ") .. "'")
  usage()
  return false, true
end

local function configured_list(id, defaults)
  local value = support.setting(id, "")
  local values = {}
  if type(value) == "table" then
    for _, entry in ipairs(value) do
      entry = tostring(entry or "")
      if entry ~= "" then values[#values + 1] = entry end
    end
  else
    values = support.split(tostring(value or ""))
  end
  if #values > 0 then return values end

  for _, entry in ipairs(defaults) do values[#values + 1] = entry end
  return values
end

local REGEX_SPECIAL = {
  ["\\"] = true, ["."] = true, ["^"] = true, ["$"] = true,
  ["|"] = true, ["?"] = true, ["*"] = true, ["+"] = true,
  ["("] = true, [")"] = true, ["["] = true, ["]"] = true,
  ["{"] = true, ["}"] = true,
}

local function regex_escape(text)
  local escaped = {}
  text = tostring(text)
  for index = 1, #text do
    local character = string.sub(text, index, index)
    if REGEX_SPECIAL[character] then escaped[#escaped + 1] = "\\" end
    escaped[#escaped + 1] = character
  end
  return table.concat(escaped)
end

local function alternation(values)
  local patterns = {}
  for _, value in ipairs(values) do
    patterns[#patterns + 1] = regex_escape(value)
  end
  return "(?:" .. table.concat(patterns, "|") .. ")"
end

-- User rule 2026-09-02: heal on ANY injury. Lich's hospital-heal only went
-- when minor wounds exceeded a count or one wound was serious; Brachius wants
-- every wound (scars included, as the Lich script effectively counted
-- them) treated, so the threshold is gone.
-- Brachius 2026-09-21: wounds and bleeders ONLY. Poison wears off on its own
-- (TAKE ALL leaves it alone anyway), disease needs an Empath spell nobody
-- scripts, parasites and lodged items are tendme's job. Quentin brushed
-- off a hunter who came with nothing but poison ("you don't need
-- healing!").
local function hospital_needed(health)
  if type(health) ~= "table" then return false end
  return #(health.wounds or {}) > 0
    or #(health.bleeders or {}) > 0
end

local function refresh_room_people()
  dr.activity_support.command("look")
  dr.wait_ms(500)
end

local function first_and_to_comma(text)
  local first, last = string.find(text, " and ", 1, true)
  if not first then return text end
  return string.sub(text, 1, first - 1) .. ", "
    .. string.sub(text, last + 1)
end

local function comma_space_split(text)
  local values = {}
  local cursor = 1
  while cursor <= #text do
    local boundary = string.find(text, ", ", cursor, true)
    if not boundary then
      values[#values + 1] = string.sub(text, cursor)
      break
    end
    values[#values + 1] = string.sub(text, cursor, boundary - 1)
    cursor = boundary + 2
  end
  return values
end

-- Port of DRRoom.pcs_prone/find_pcs_prone.  It supports both the ordinary
-- "who is lying down" text and HidePostStrings' "(prone)" form.
local function prone_players()
  local players = tostring(dr.field("room").players or "")
  if players == "" then return {} end
  players = first_and_to_comma(players)

  local prone = {}
  for _, entry in ipairs(comma_space_split(players)) do
    local lower = string.lower(entry)
    if string.find(lower, "who is lying down", 1, true)
        or string.find(lower, "(prone)", 1, true) then
      local status = string.find(lower, " who has ", 1, true)
      if not status then status = string.find(lower, " who is ", 1, true) end
      if status then
        entry = string.sub(entry, 1, status - 1)
      else
        local parenthetical = string.find(entry, " (", 1, true)
        if parenthetical then entry = string.sub(entry, 1, parenthetical - 1) end
      end
      local captures = dr.captures("(\\w+)$", entry)
      if captures then prone[#prone + 1] = captures[2] end
    end
  end
  return prone
end

local function current_prone_set()
  local values = {}
  for _, name in ipairs(prone_players()) do
    values[string.lower(name)] = true
  end
  return values
end

local function initial_courtesy_queue()
  local ignored = {}
  for name in pairs(OWN_CHARACTERS) do ignored[string.lower(name)] = true end
  ignored[string.lower(tostring(dr.character() or ""))] = true

  local queue = {}
  for _, name in ipairs(prone_players()) do
    if not ignored[string.lower(name)] then queue[#queue + 1] = name end
  end
  return queue
end

local function start_completion_watch(pattern)
  dr.watch.add(COMPLETION_WATCH, { { pattern = pattern } })
  completion_watch_active = true
end

local function stop_completion_watch()
  if completion_watch_active then pcall(dr.watch.remove, COMPLETION_WATCH) end
  completion_watch_active = false
end

-- A kill can land while lying on the hospital floor waiting for the
-- healer; the wind-down must not try to walk a prone character.
local lying = false
dr.activities.set_stop_handler(function()
  if lying then dr.send("stand") end
  if completion_watch_active then pcall(dr.watch.remove, COMPLETION_WATCH) end
end)

-- nil while waiting; "plant_failed" when the plant's recoil/fade line
-- matched; "complete" on the finish line, "You sit up." or Alaint's done.
local function healing_outcome()
  local result = dr.watch.get(COMPLETION_WATCH)
  if type(result) ~= "table" or result.reason ~= "match" then return nil end
  if dr.match(PLANT_FAILURE_PATTERN, tostring(result.match or "")) then
    return "plant_failed"
  end
  return "complete"
end

local function healing_complete()
  return healing_outcome() == "complete"
end

local function trimmed(value)
  local text = tostring(value or "")
  local first, last = 1, #text
  while first <= last and string.sub(text, first, first) == " " do
    first = first + 1
  end
  while last >= first and string.sub(text, last, last) == " " do
    last = last - 1
  end
  return string.sub(text, first, last)
end

local function run()
  local force, help_only = parse_force()
  if help_only then return { ok = true, status = "help" } end

  local safe_room = tonumber(support.setting("safe_room", 0)) or 0
  if safe_room <= 0 then
    error("Set the safe room to a positive room UID in Training Activities.", 0)
  end

  local plant_adjectives = configured_list(
    "activities.healing_plant_adjectives", DEFAULT_PLANT_ADJECTIVES)
  local plant_nouns = configured_list(
    "activities.healing_plant_nouns", DEFAULT_PLANT_NOUNS)
  local plant_pattern = "(?i)" .. alternation(plant_adjectives)
    .. "\\s+(" .. string.sub(alternation(plant_nouns), 4, -2) .. ")"
  local plant_touched = false

  local function leave_for_handoff(context_name)
    if not dr.handoff.pending() then return false end
    if dr.status("IconBLEEDING") == "y" then return false end
    dr.wait_roundtime()
    dr.handoff.checkpoint(context_name, { return_room = safe_room })
    return true
  end

  local function healing_plant_noun()
    local objects = tostring(dr.field("room").objects or "")
    local captures = dr.captures(plant_pattern, objects)
    return captures and string.lower(tostring(captures[2])) or nil
  end

  local function touch_healing_plant()
    if plant_touched then return true end
    local noun = healing_plant_noun()
    if not noun then return false end

    dr.wait_roundtime()
    dr.wait_prep()
    local result = support.command("touch " .. noun, {
      "(?i)You reach out to touch|brief flare of warmth",
      "(?i)Touch what\\?|What were you referring to|You should wait|You cannot|You can't",
    })
    if result.reason ~= "match" or result.pattern_index ~= 1 then return false end

    plant_touched = true
    message("Connected to the vela'tohr " .. noun
            .. "; its healing will continue automatically.")
    return true
  end

  local function wait_for_courtesy_queue(queue)
    local pending = {}
    for _, name in ipairs(queue) do pending[#pending + 1] = name end

    while #pending > 0 do
      if healing_complete() then return true, false end
      if leave_for_handoff("while waiting in the hospital") then
        return false, true
      end
      refresh_room_people()
      if healing_complete() then return true, false end
      local prone_now = current_prone_set()
      local remaining = {}
      for _, name in ipairs(pending) do
        if prone_now[string.lower(name)] then
          remaining[#remaining + 1] = name
        end
      end
      pending = remaining
      if #pending == 0 then break end

      dr.wait_ms(QUEUE_POLL_SECONDS * 1000)
    end
    return healing_complete(), false
  end

  local function back_to_safe_room(healed_by)
    dr.wait_roundtime()
    support.fix_standing()
    lying = false
    message("Returning to safe room " .. tostring(safe_room) .. ".")
    support.walk(safe_room, "safe room " .. tostring(safe_room))
    return { ok = true, status = "complete", healed = true, healed_by = healed_by }
  end

  local health = dr.health.check()
  if not force and not hospital_needed(health) then
    message("Hospital healing is not needed.")
    return { ok = true, status = "not_needed", healed = false }
  end

  -- Brachius 2026-09-21: the Empath's own plant room first (Studio: Healing
  -- and Study -> "Empath plant room", number or room name; blank = Quentin
  -- as before). Plant there and the touch connects: wait standing for the
  -- finish line or Alaint's done. No plant, a refused touch, or the plant
  -- giving up mid-heal: Quentin, the old sequence.
  local plant_room_text = trimmed(support.setting("activities.empath_plant_room", ""))
  if plant_room_text ~= "" then
    local plant_room, why = support.resolve_room(plant_room_text)
    if not plant_room then
      error("Empath plant room '" .. plant_room_text .. "' does not resolve: "
            .. tostring(why), 0)
    end
    message("Walking to the Empath plant room.")
    support.walk(plant_room, "Empath plant room")
    start_completion_watch(COMPLETION_PATTERN .. "|" .. PLANT_FAILURE_PATTERN)
    refresh_room_people()
    if touch_healing_plant() then
      message("Waiting for the plant to finish healing.")
      while true do
        local outcome = healing_outcome()
        if outcome == "complete" then
          stop_completion_watch()
          return back_to_safe_room("plant")
        end
        if outcome == "plant_failed" then
          message("The plant could not finish healing; going to Quentin.")
          break
        end
        if leave_for_handoff("while waiting at the Empath plant") then
          stop_completion_watch()
          return { ok = true, status = "handoff", healed = false }
        end
        dr.wait_ms(1000)
      end
    else
      message("No usable vela'tohr plant here; going to Quentin.")
    end
    stop_completion_watch()
    plant_touched = false
  end

  message("Walking to Quentin's hospital.")
  support.walk(HOSPITAL_ROOM, "Quentin's hospital")
  start_completion_watch(COMPLETION_PATTERN)

  refresh_room_people()
  local courtesy_queue = initial_courtesy_queue()
  local complete = healing_complete()
  if #courtesy_queue > 0 then
    touch_healing_plant()
    message("Waiting for: " .. table.concat(courtesy_queue, ", ") .. ".")
    local handed_off
    complete, handed_off = wait_for_courtesy_queue(courtesy_queue)
    if handed_off then
      return { ok = true, status = "handoff", healed = false }
    end
  end

  if not complete then
    dr.wait_roundtime()
    dr.wait_prep()
    local lie_result = support.command("lie", {
      "(?i)You lie down",
      "(?i)You are already lying down",
      "(?i)You should stand up first",
      "(?i)You cannot do that",
    })
    if lie_result.reason == "match"
        and (lie_result.pattern_index == 1 or lie_result.pattern_index == 2) then
      lying = true
      touch_healing_plant()
    end

    message("Waiting for healing to finish.")
    while not healing_complete() do
      if leave_for_handoff("while waiting for Quentin") then
        return { ok = true, status = "handoff", healed = false }
      end
      dr.wait_ms(1000)
    end
  end

  return back_to_safe_room("hospital")
end

local ok, outcome = pcall(run)
if completion_watch_active then pcall(dr.watch.remove, COMPLETION_WATCH) end
if ok then return outcome end
message("*** HOSPITAL-HEAL STOPPED: " .. tostring(outcome))
return { ok = false, status = "failed", error = tostring(outcome) }
