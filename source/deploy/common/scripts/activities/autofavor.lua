-- autofavor -- favors in a loop (Brachius's StormFront autofavor, ported
-- 2026-09-30). `.autofavor 30` runs until FAVOR reports 30: an orb from the
-- temple puzzle (the favor activity), rubbed until the game says the
-- sacrifice is properly prepared, then put on the town's favor altar. When
-- a rub says the pools are empty ("lacking in the type of sacrifice"),
-- Utility magic trains to mind lock in the configured training room and
-- the rubbing resumes. `.autofavor drain` is one orb only: rub with the
-- experience on hand, turn it in if it fills, otherwise stow it and stop.

local support = dr.activity_support
local equipment = dr.equipment
local context = ... or {}
local args = support.argv(context)

-- Towns. altar = the favor altar (Lich base-town.yaml favor_altar ids
-- converted offline: Shard 11381 -> 2012119, Crossing 5865 -> 754028).
-- train = where Utility trains there; nil = the character's configured
-- magic training room (home). Crossing's 204103 is Brachius's (2026-09-30).
local TOWNS = {
  shard = { name = "Shard", altar = 2012119, train = nil },
  crossing = { name = "Crossing", altar = 754028, train = 204103 },
}

local USAGE = ".autofavor <favor count>|drain [shard|crossing]"

local function nonblank_setting(names)
  for _, name in ipairs(names) do
    local value = support.setting(name, nil)
    if value ~= nil and tostring(value) ~= "" then return tostring(value) end
  end
  return ""
end

local function log(text) dr.log("AutoFavor: " .. text) end

local function favor_count()
  local result = support.command("favor", {
    "(?i)You currently have (\\d+)",
    "(?i)You are not currently",
  })
  if result.reason ~= "match" then
    error("FAVOR did not answer with a favor count: " .. tostring(result.reason), 0)
  end
  if result.pattern_index == 2 then return 0 end
  local caps = dr.captures("(\\d+)", tostring(result.match or ""))
  return caps and tonumber(caps[2]) or 0
end

local function run()
  local mode = string.lower(tostring(args[1] or ""))
  local goal = tonumber(mode)
  if mode == "" or (mode ~= "drain" and (goal == nil or goal < 1)) then
    error("usage: " .. USAGE, 0)
  end
  local town_word = string.lower(tostring(args[2] or ""))
  if town_word ~= "" and not TOWNS[town_word] then
    error("unknown town '" .. tostring(args[2]) .. "'; usage: " .. USAGE, 0)
  end

  local god = nonblank_setting({ "favor_god" })
  if god == "" then
    error("Favor god is not set (Studio: Combat page, Favor god).", 0)
  end
  -- No town word: the favor activity's own town (the settings) decides.
  local town = TOWNS[town_word]
  if not town then
    local audit = dr.activities.run("favor", { audit_only = true })
    if type(audit) ~= "table" or not audit.ok then
      error(tostring(type(audit) == "table" and audit.error or audit), 0)
    end
    town = TOWNS[string.lower(tostring(audit.hometown or ""))]
    if not town then
      error("No favor altar room is recorded for " .. tostring(audit.hometown)
        .. " (autofavor knows Shard and Crossing; say which: " .. USAGE .. ").", 0)
    end
  end
  local hometown = town.name
  local altar_room = town.altar
  local orb = god .. " orb"

  local function have_orb() return equipment.drci_exists(orb) == true end

  local function obtain_orb()
    log("no " .. orb .. " on hand; getting one from the " .. hometown .. " temple puzzle.")
    local result = dr.activities.run("favor", {
      coordinator = "autofavor", hometown = hometown,
    })
    if type(result) ~= "table" or not result.ok then
      error("could not get a " .. orb .. ": "
        .. tostring(type(result) == "table" and result.error or result), 0)
    end
    support.empty_hands()
    if not have_orb() then
      error("the favor puzzle finished but no " .. orb .. " was found.", 0)
    end
  end

  -- One rub; the three answers the game gives (Lich checkfavors.lic).
  local function rub()
    local result = support.command("rub my " .. orb, {
      "(?i)not yet fully prepared",
      "(?i)lacking in the type of sacrifice",
      "(?i)your sacrifice is properly prepared",
      "(?i)What were you referring to|I could not find",
    })
    if result.reason ~= "match" then
      error("FATAL: 'rub my " .. orb .. "' got no known answer: "
        .. tostring(result.reason) .. " " .. tostring(result.error or ""), 0)
    end
    if result.pattern_index == 1 then return "more" end
    if result.pattern_index == 2 then return "empty" end
    if result.pattern_index == 3 then return "ready" end
    error("FATAL: the " .. orb .. " is gone: " .. tostring(result.match), 0)
  end

  local function turn_in()
    support.empty_hands()
    support.walk(altar_room, "the " .. hometown .. " favor altar")
    local got = support.command("get my " .. orb, {
      "(?i)^You get|already holding", "(?i)What were you referring to|I could not find",
    })
    if got.reason ~= "match" or got.pattern_index ~= 1 then
      error("FATAL: could not get the " .. orb .. " at the altar: "
        .. tostring(got.match or got.reason), 0)
    end
    -- The altar's answer, captured live 2026-10-02: "As you start to place
    -- your Hodierna orb on the altar it leaps from your hand and suddenly
    -- glows brightly, ..."
    local put = support.command("put my " .. orb .. " on altar", {
      "^As you start to place your .+ on the altar it leaps from your hand",
    })
    if put.reason ~= "match" then
      -- Any other answer stops here so the log shows it; add it above.
      error("FATAL: the altar's answer to 'put my " .. orb
        .. " on altar' is not one this script knows: "
        .. tostring(put.reason) .. " " .. tostring(put.error or ""), 0)
    end
    log("favor turned in.")
    support.empty_hands()
  end

  local function train()
    local before = support.mindstate("Utility")
    if before >= 34 then
      error("the orb still wants experience but Utility is already mind locked (34/34); nothing more to train.", 0)
    end
    log("pools are empty; training Utility from " .. before .. "/34 to mind lock"
      .. (town.train and (" in room " .. town.train) or "") .. ".")
    local result = dr.magic_training.run("Utility", { room = town.train })
    if type(result) ~= "table" or not result.ok then
      error("Utility training failed: "
        .. tostring(type(result) == "table" and result.error or result), 0)
    end
    if result.status ~= "complete" then
      error("Utility training ended early (" .. tostring(result.status)
        .. "); see the lines above.", 0)
    end
  end

  if mode == "drain" then
    if not have_orb() then obtain_orb() end
    log("draining experience into the " .. orb .. ".")
    while true do
      local answer = rub()
      if answer == "ready" then
        turn_in()
        return { ok = true, status = "turned_in" }
      elseif answer == "empty" then
        support.empty_hands()
        log("the " .. orb .. " is not full and the pools are empty; orb stowed, stopping.")
        return { ok = true, status = "drained" }
      end
    end
  end

  while true do
    local count = favor_count()
    log(count .. " of " .. goal .. " favors.")
    if count >= goal then return { ok = true, status = "complete", favors = count } end
    if not have_orb() then obtain_orb() end
    while true do
      local answer = rub()
      if answer == "ready" then
        turn_in()
        break
      elseif answer == "empty" then
        train()
      end
    end
  end
end

local ok, outcome = pcall(run)
if ok then return outcome end
-- A graceful kill must reach the coordinator as a graceful stop, not a
-- spurious step failure.
if support.graceful_stop_error(outcome) then error(outcome, 0) end
return { ok = false, status = "failed", error = tostring(outcome) }
