-- memory-orbs -- Master Train's embedded `orbs` routine.

local support = dr.activity_support
local context = ... or {}

local PORTED = {
  Brachius = {
    item = "memory orb", source_container = "backpack",
    processed_container = "case",
  },
  Tirax = {
    item = "memory orb", source_container = "backpack",
    processed_container = "duffel bag",
  },
}

local raw_config = dr.configuration.activity("activities.memory_orbs", PORTED)
if not raw_config then
  return { ok = false, status = "not_configured",
           error = "no memory-orb configuration for " .. tostring(dr.character()) }
end
local config = {
  item = dr.configuration.text(raw_config.item),
  source = dr.configuration.text(raw_config.source_container),
  processed = dr.configuration.text(raw_config.processed_container),
}
if config.item == "" then config.item = "memory orb" end
if config.source == "" then
  error("activities.memory_orbs.source_container is required", 0)
end
if config.processed == "" then
  error("activities.memory_orbs.processed_container is required", 0)
end
if string.lower(config.source) == string.lower(config.processed) then
  error("memory-orb source and processed containers must be different", 0)
end

-- Trash bin (Brachius 2026-10-05): with the Character page's "Trash bin room"
-- and "Trash bin name" set, the orbs that could not be used are thrown
-- away there instead of going back in the source container. Both or
-- neither: one without the other is a setup slip, said before any orb moves.
local trash_room = tonumber(support.setting("character.trash_bin_room", 0)) or 0
local trash_bin = dr.configuration.text(support.setting("character.trash_bin_name", ""))
if (trash_room > 0) ~= (trash_bin ~= "") then
  error("Character page: Trash bin room and Trash bin name must both be set "
        .. "(or both left empty)", 0)
end
local use_trash = trash_room > 0
local trashed = 0

local holding = false
local processed_opened = false
local cleaned = false
local handled = 0
local consumed = 0
-- The skill of each orb that could not be used and goes back (Brachius
-- 2026-10-04): the Account Board keeps the warning that names them.
local unused_skills = {}

local function command(text, patterns)
  return support.command(text, patterns, { timeout_ms = 12000 })
end

local function orb_held()
  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side]
    if not hand.empty and string.find(string.lower(tostring(hand.text or "")),
                                      "orb", 1, true) then return true end
  end
  return false
end

local function put_orb(container)
  local result = command("put my orb in my " .. container, {
    "(?i)^You put", "(?i)There is no room|What were you referring to",
    "(?i)But that's closed|That is closed|While it's closed",
  })
  if result.reason == "match" and result.pattern_index == 1 then return false end
  if result.reason ~= "match" or result.pattern_index ~= 3 then
    error("Could not place " .. config.item .. " in " .. container .. ": "
          .. tostring(result.match or result.reason), 0)
  end
  -- (Brachius 2026-09-20: scripts never open containers to recover; a closed container is a hard stop so the closer gets found)
  error("FATAL: " .. container .. " is closed; could not place " .. config.item .. ". Nothing opens containers any more: find what closed it.", 0)
end

local function restore()
  local moved = 0
  if holding and orb_held() then
    local returned = command("put my orb in my " .. config.source, {
      "(?i)^You put", "(?i)There is no room|What were you referring to",
    })
    if returned.reason ~= "match" or returned.pattern_index ~= 1 then
      dr.log("***WARNING*** Could not return held memory orb to "
             .. config.source .. ".")
    end
    holding = false
  end
  while true do
    local got = command("get my " .. config.item .. " from my "
                        .. config.processed, {
      "(?i)^You get|already holding",
      "(?i)What were you referring to|I could not find",
    })
    if got.reason ~= "match" or got.pattern_index ~= 1 then break end
    local put = command("put my " .. config.item .. " in my " .. config.source, {
      "(?i)^You put", "(?i)There is no room|What were you referring to",
    })
    if put.reason ~= "match" or put.pattern_index ~= 1 then
      error("Could not return " .. config.item .. " to " .. config.source, 0)
    end
    moved = moved + 1
  end
  if moved > 0 then
    dr.log("[orbs] Returned " .. moved .. " processed orb(s) to "
           .. config.source .. ".")
  end
  if processed_opened then
    local close_ref = config.processed == "duffel bag" and "duff bag"
      or config.processed
    local closed = command("close my " .. close_ref, {
      "(?i)^You close your", "(?i)already closed",
      "(?i)What were you referring to",
    })
    if closed.reason ~= "match" or closed.pattern_index == 3 then
      error("Could not close " .. config.processed
            .. " after memory-orb processing", 0)
    end
  end
end

dr.activities.set_stop_handler(function()
  if cleaned then return end
  if holding or orb_held() then dr.send("put my orb in my " .. config.source) end
  if processed_opened then
    dr.send("close my " .. (config.processed == "duffel bag" and "duff bag"
      or config.processed))
  end
end)

local ok, outcome = pcall(function()
  dr.log("[orbs] Processing " .. config.item .. " items from " .. config.source .. ".")
  while true do
    local got = command("get my " .. config.item .. " from my " .. config.source, {
      "(?i)^You get|already holding",
      "(?i)What were you referring to|I could not find",
    })
    if got.reason ~= "match" or got.pattern_index ~= 1 then break end
    holding = true
    local invoked = command("invoke my orb", {
      "(?i)pops like a soap bubble|leaving you feeling enlightened",
      "(?i)nothing seems to happen|sharp pain pierces your skull",
      "(?i)What were you referring to|You cannot|You are not holding",
    })
    if invoked.reason ~= "match" then
      error("Unexpected response while invoking " .. config.item .. ": "
            .. tostring(invoked.reason), 0)
    elseif invoked.pattern_index == 1 then
      consumed = consumed + 1
      holding = false
    elseif invoked.pattern_index == 2 then
      -- "You believe you could INVOKE the memory orb for a little
      -- enlightenment on Thievery." (Brachius, live 2026-10-04): the line's
      -- last words name the skill.
      local studied = command("study my orb", {
        "(?i)You believe you could INVOKE.*",
        "(?i)What were you referring to|You cannot|You are not holding",
      })
      if studied.reason ~= "match" or studied.pattern_index ~= 1 then
        error("Could not study " .. config.item .. ": "
              .. tostring(studied.match or studied.reason), 0)
      end
      local skill = dr.captures("(?i)enlightenment on (.+?)\\.?\\s*$",
                                tostring(studied.match or ""))
      unused_skills[#unused_skills + 1] =
        skill and skill[2] ~= "" and skill[2] or "skill not named"
    else
      error("Unexpected response while invoking " .. config.item .. ": "
            .. tostring(invoked.match), 0)
    end
    if orb_held() then
      if put_orb(config.processed) then processed_opened = true end
      holding = false
    end
    handled = handled + 1
  end
  if use_trash and #unused_skills > 0 then
    -- Exactly as many orbs as failed this run leave the holding
    -- container, one at a time, each put answered by the game.
    support.walk(trash_room, "trash bin room")
    for _ = 1, #unused_skills do
      local got = command("get my " .. config.item .. " from my " .. config.processed, {
        "(?i)^You get|already holding",
        "(?i)What were you referring to|I could not find",
      })
      if got.reason ~= "match" or got.pattern_index ~= 1 then
        error("Could not get " .. config.item .. " from " .. config.processed
              .. " to throw it away: " .. tostring(got.match or got.reason), 0)
      end
      holding = true
      local thrown = command("put my orb in " .. trash_bin, {
        "(?i)^You drop|^You put",
        "(?i)I could not find|What were you referring to",
        "(?i)You can't|You cannot",
      })
      if thrown.reason ~= "match" or thrown.pattern_index ~= 1 then
        error("Could not put " .. config.item .. " in the " .. trash_bin
              .. " in room " .. tostring(trash_room) .. ": "
              .. tostring(thrown.match or thrown.reason), 0)
      end
      holding = false
      trashed = trashed + 1
    end
  end
  return { ok = true, status = "complete", handled = handled,
           consumed = consumed, trashed = trashed }
end)

local restored, restore_error = pcall(restore)
cleaned = true
if not restored then
  if ok then return { ok = false, status = "failed", error = tostring(restore_error) } end
  dr.log("***WARNING*** Memory-orb cleanup failed: " .. tostring(restore_error))
end
if not ok then return { ok = false, status = "failed", error = tostring(outcome) } end
dr.log("[orbs] Memory-orb processing completed; checked " .. handled
       .. ", consumed " .. consumed .. ".")
-- Thrown away is the job done: a plain line, no Account Board warning
-- (Brachius 2026-10-05). Put back (no trash bin set) still warns.
if #unused_skills > 0 and use_trash then
  dr.log("[orbs] Threw away " .. #unused_skills .. " unused " .. config.item
         .. (#unused_skills == 1 and "" or "s") .. " in the " .. trash_bin
         .. ": " .. table.concat(unused_skills, ", ") .. ".")
elseif #unused_skills > 0 then
  dr.log("***WARNING*** [orbs] " .. #unused_skills .. " " .. config.item
         .. (#unused_skills == 1 and " could not be used and was"
             or "s could not be used and were")
         .. " put back in the " .. config.source .. ": "
         .. table.concat(unused_skills, ", ") .. ".")
end
return outcome
