dr.profit_tracker = dr.profit_tracker or {}

local tracker = dr.profit_tracker

local POUCHES = {
  black = { "Brachius", "ground_gems" },
  burlap = { "Brachius", "box_gems" },
  blue = { "Alaint", "ground_gems" },
  canvas = { "Alaint", "box_gems" },
  fuzzy = { "Tirax", "ground_gems" },
  dotted = { "Tirax", "box_gems" },
  green = { "Jang", "ground_gems" },
  oxhide = { "Jang", "box_gems" },
  indigo = { "Dehaka", "ground_gems" },
  paisley = { "Dehaka", "box_gems" },
  purple = { "Braxa", "ground_gems" },
  patchwork = { "Braxa", "box_gems" },
}

-- Studio table profit_tracker.pouch_owners (user 2026-09-13): rows of
-- { color, owner, pouch = ground|box }, pre-filled with the roster above
-- as the manifest default. The table above is only the fallback for a
-- state with no settings at all. Returns { character, subtype } or nil.
-- `description` is the pouch's words before "gem pouch" ("black",
-- "yak-hair", "plain linen"); a row's color matches any one of them. Returns
-- { character, subtype }, matched_color — or nil.
local function pouch_owner(description)
  local words = {}
  local rest = string.lower(tostring(description or ""))
  while rest ~= "" do
    local captures = dr.captures("^\\s*(\\S+)\\s*(.*)$", rest)
    if not captures then break end
    words[#words + 1] = captures[2]
    rest = captures[3] or ""
  end
  local rows = dr.activity_support
    and dr.activity_support.setting("profit_tracker.pouch_owners", nil)
  if type(rows) == "table" then
    for _, word in ipairs(words) do
      for _, row in ipairs(rows) do
        if type(row) == "table"
            and string.lower(tostring(row.color or "")) == word then
          local owner = tostring(row.owner or "")
          if owner ~= "" then
            local subtype = string.lower(tostring(row.pouch or "")) == "box"
              and "box_gems" or "ground_gems"
            return { owner, subtype }, word
          end
        end
      end
    end
    return nil
  end
  for _, word in ipairs(words) do
    if POUCHES[word] then return POUCHES[word], word end
  end
  return nil
end
tracker.pouch_owner = pouch_owner

local MONEY = "(\\d[\\d,]*)\\s+(Kronars?|Lirums?|Dokoras?)"
local PATTERNS = {
  "purchase\\s+.+?\\s+for\\s+" .. MONEY,
  "takes some coins from you and hands you",
  "pay the sales clerk\\s+" .. MONEY,
  "logbook.*(?:given|hands you).*(?:in return|payment)",
  "You\\s+pick\\s+up\\s+\\d[\\d,]*\\s+(?:(?:copper|bronze|silver|gold|platinum)\\s+)?(?:Kronars?|Lirums?|Dokoras?)",
  "separates the bundle and sorts through it carefully,\\s+then hands you\\s+" .. MONEY .. ",\\s+along with your rope",
  "contents of (?:a|an|the) [\\w -]+? gem pouch carefully,\\s+then hands you\\s+" .. MONEY,
  "hands you|You sell your|gives you|in return|You'll want to empty that first|briefly glances at your|much too fine for me|Bynari laughs",
}

local DENOMINATIONS = {
  copper = 1,
  bronze = 10,
  silver = 100,
  gold = 1000,
  platinum = 10000,
}

local function lower(value)
  return string.lower(tostring(value or ""))
end

local function contains(value, needle)
  return string.find(lower(value), lower(needle), 1, true) ~= nil
end

local function number(value)
  local result = 0
  local seen = false
  value = tostring(value or "")
  for index = 1, #value do
    local byte = string.byte(value, index)
    if byte >= 48 and byte <= 57 then
      result = result * 10 + byte - 48
      seen = true
    end
  end
  return seen and result or 0
end

local function current_scripts()
  local result = {}
  for _, script in ipairs(dr.scripts.list()) do
    result[#result + 1] = lower(script.name)
  end
  return result
end

-- dr.scripts.list() names are full paths ("C:/.../scripts/master-train.lua");
-- compare the basename. The old whole-string compare never matched live,
-- so no runtime was ever recorded and every event read "outside
-- master-train" (ledger audit 2026-09-13).
local function running(scripts, name)
  local wanted = lower(name)
  for _, script in ipairs(scripts) do
    local base = script
    local slash = nil
    for index = #base, 1, -1 do
      local byte = string.byte(base, index)
      if byte == 47 or byte == 92 then slash = index break end
    end
    if slash then base = string.sub(base, slash + 1) end
    if string.sub(base, -4) == ".lua" then base = string.sub(base, 1, -5) end
    if base == wanted then return true end
  end
  return false
end

-- Hunting, workorders, and burgle run INSIDE master-train here (Lich ran
-- them as separate scripts), so their runtime comes from master-train's
-- current activity. The state lives in dr.vars (a small file read); poll
-- it at most every 5 s to keep the service as cheap as Lich's.
local ACTIVITY_POLL_SECONDS = 5
local function master_train_activity(state, scripts, now)
  if not running(scripts, "master-train") then
    state.activity_cache, state.activity_checked_at = nil, nil
    return nil
  end
  if state.activity_checked_at and now - state.activity_checked_at < ACTIVITY_POLL_SECONDS then
    return state.activity_cache
  end
  state.activity_checked_at = now
  local ok, status = pcall(function()
    return dr.master_train and dr.master_train.status and dr.master_train.status()
  end)
  local activity = nil
  if ok and type(status) == "table" and status.status == "running"
      and type(status.activity) == "string" then
    activity = lower(status.activity)
  end
  state.activity_cache = activity
  return activity
end

-- A tracked name is active as its own script OR as master-train's current
-- activity; "combat-trainer" is master-train's hunt.
local ACTIVITY_FOR = { ["combat-trainer"] = "hunt" }
local function active(state, scripts, name, now)
  if running(scripts, name) then return true end
  local activity = master_train_activity(state, scripts, now or os.time())
  return activity ~= nil and activity == (ACTIVITY_FOR[name] or name)
end

local function configured_creature()
  local hunting = dr.activity_support.setting("hunting_info", {})
  local first = type(hunting) == "table" and hunting[1] or nil
  local zone = type(first) == "table" and first.zone or nil
  if type(zone) == "table" then zone = zone[1] end
  zone = tostring(zone or "")
  if zone == "" then return "unknown" end
  local chars = {}
  for index = 1, #zone do
    local byte = string.byte(zone, index)
    chars[#chars + 1] = byte == 95 and " " or string.char(byte)
  end
  return table.concat(chars)
end

local function add_event(character, category, source, subtype, amount, currency,
                         creature, details, scripts, event_id)
  local id, why = dr.profit.add_event({
    event_id = event_id or "",
    occurred_at = os.time(),
    character = character,
    category = category,
    source = source,
    subtype = subtype,
    creature = creature or "",
    amount = amount,
    currency = currency,
    during_master = running(scripts, "master-train"),
    details = details or {},
  })
  if not id then error("profit tracker could not record event: " .. tostring(why), 0) end
  return id
end

local function match(pattern, line)
  return dr.captures(pattern, line, true)
end

local function money(line)
  local captures = match(MONEY, line)
  if not captures then return nil end
  return number(captures[2]), captures[3]
end

local function process_line(state, line, scripts)
  local character = dr.character()
  local creature = state.creature

  local captures = match("purchase\\s+(.+?)\\s+for\\s+" .. MONEY, line)
  if captures and active(state, scripts, "workorders") then
    state.pending_material = {
      item = captures[2], amount = number(captures[3]), currency = captures[4]
    }
    return
  end

  if state.pending_material and contains(line, "takes some coins from you and hands you") then
    local material = state.pending_material
    state.pending_material = nil
    add_event(character, "workorders", "workorders", "material",
      -material.amount, material.currency, "",
      { item = material.item, discipline = state.workorder_detail or "" }, scripts)
    return
  end

  captures = match("pay the sales clerk\\s+" .. MONEY, line)
  if captures and active(state, scripts, "workorders") then
    add_event(character, "workorders", "craft-child", "material",
      -number(captures[2]), captures[3], "",
      { item = "crafting component", discipline = state.workorder_detail or "" }, scripts)
    return
  end

  if active(state, scripts, "workorders") and
      match("logbook.*(?:given|hands you).*(?:in return|payment)", line) then
    local amount, currency = money(line)
    if amount then
      add_event(character, "workorders", "workorders", "payment",
        amount, currency, "", { discipline = state.workorder_detail or "" }, scripts)
    end
    return
  end

  captures = match("You\\s+pick\\s+up\\s+(\\d[\\d,]*)\\s+(?:(copper|bronze|silver|gold|platinum)\\s+)?(Kronars?|Lirums?|Dokoras?)", line)
  if captures then
    local subtype, source
    if active(state, scripts, "combat-trainer") then
      subtype, source = "ground_coins", "combat-trainer"
    elseif active(state, scripts, "pick") then
      subtype, source = "boxes", "pick"
    end
    if subtype then
      local denomination = lower(captures[3])
      local multiplier = DENOMINATIONS[denomination] or 1
      add_event(character, "hunting", source, subtype,
        number(captures[2]) * multiplier, captures[4], creature, {}, scripts)
    end
    return
  end

  captures = match("separates the bundle and sorts through it carefully,\\s+then hands you\\s+" .. MONEY .. ",\\s+along with your rope", line)
  if captures then
    add_event(character, "hunting", "sell-loot", "skins",
      number(captures[2]), captures[3], creature, {}, scripts)
    return
  end

  -- The whole description before "gem pouch": "black", "yak-hair", or
  -- "plain linen" (the plain pouch is described with two words).
  captures = match("contents of (?:a|an|the) ([\\w -]+?) gem pouch carefully,\\s+then hands you\\s+" .. MONEY, line)
  if captures and lower(character) == "jang" then
    local owner, matched_color = pouch_owner(captures[2])
    local adjective = matched_color or lower(captures[2])
    local day = os.date("%Y%m%d")
    local event_id, why = dr.profit.next_pouch_id(day)
    if not event_id then error("profit tracker could not allocate pouch id: " .. tostring(why), 0) end
    if owner then
      add_event(owner[1], "hunting", "gem-pouch", owner[2],
        number(captures[3]), captures[4], "",
        { adjective = adjective, sold_by = "Jang" }, scripts, event_id)
    else
      add_event("Jang", "unassigned", "gem-pouch", "unassigned_pouch",
        number(captures[3]), captures[4], creature,
        { adjective = adjective, sold_by = "Jang" }, scripts, event_id)
    end
    return
  end

  local amount, currency = money(line)
  if not amount or not match("hands you|You sell your|gives you|in return", line) then return end
  if active(state, scripts, "burgle") then
    add_event(character, "burgle", "burgle", "pawn", amount, currency,
      "", {}, scripts)
  elseif active(state, scripts, "sell-loot") then
    add_event(character, "hunting", "sell-loot", "ground_gems",
      amount, currency, creature, {}, scripts)
  end
end

local function update_runtimes(state, scripts, now)
  local tracked = { "master-train", "combat-trainer", "workorders", "burgle" }
  for _, name in ipairs(tracked) do
    local is_active = active(state, scripts, name, now)
    local id = state.runtime_ids[name]
    if is_active and not id then
      local runtime, why = dr.profit.start_runtime({
        character = dr.character(), script = name,
        detail = name == "workorders" and (state.workorder_detail or "") or "",
        creature = name == "combat-trainer" and state.creature or "", now = now,
      })
      if not runtime then error("profit tracker could not start runtime: " .. tostring(why), 0) end
      state.runtime_ids[name] = runtime
      state.heartbeat_at[name] = now
    elseif is_active and now - (state.heartbeat_at[name] or now) >= state.heartbeat_seconds then
      local ok, why = dr.profit.touch_runtime(id, now)
      if not ok then error("profit tracker could not heartbeat runtime: " .. tostring(why), 0) end
      state.heartbeat_at[name] = now
    elseif not is_active and id then
      local ok, why = dr.profit.end_runtime(id, now)
      if not ok then error("profit tracker could not end runtime: " .. tostring(why), 0) end
      state.runtime_ids[name] = nil
      state.heartbeat_at[name] = nil
    end
  end
end

local function close_runtimes(state)
  local now = os.time()
  for name, id in pairs(state.runtime_ids) do
    dr.profit.end_runtime(id, now)
    state.runtime_ids[name] = nil
  end
end

function tracker.run_service()
  if dr.activity_support.setting("profit_tracker.enabled", true) == false then
    return { ok = true, status = "disabled" }
  end
  no_kill_all()
  local recovered, why = dr.profit.recover_open_runtimes(dr.character())
  if not recovered then error("profit tracker could not recover runtimes: " .. tostring(why), 0) end
  local state = {
    creature = configured_creature(),
    runtime_ids = {}, heartbeat_at = {}, pending_material = nil,
    workorder_detail = "",
    heartbeat_seconds = tonumber(dr.activity_support.setting(
      "profit_tracker.runtime_heartbeat_seconds", 60)) or 60,
  }
  state.heartbeat_seconds = math.max(10, math.min(300,
    state.heartbeat_seconds))
  dr.on_stop(function() close_runtimes(state) end)
  while true do
    -- Graceful stop (.gka): the service holds nothing; the ledger is
    -- already persisted per event, so a clean exit is the graceful exit.
    if dr.graceful_requested and dr.graceful_requested() then
      dr.log("[profit-tracker] graceful stop; exiting")
      return { ok = true, status = "graceful_stop" }
    end
    local scripts = current_scripts()
    update_runtimes(state, scripts, os.time())
    local result = dr.wait_regex(PATTERNS, {
      timeout_ms = 1000,
      complete_on_prompt = false,
      case_insensitive = true,
      maximum_diagnostic_lines = 4,
    })
    if result.reason == "match" then
      local ok, error_message = pcall(process_line, state, result.text or "", current_scripts())
      if not ok then dr.log("*** profit-tracker ignored one line: " .. tostring(error_message)) end
    elseif result.reason ~= "timeout" then
      error("profit tracker response watcher failed: " .. tostring(result.reason), 0)
    end
  end
end

local function denomination(value)
  local sign = value < 0 and "-" or ""
  local remaining = math.abs(value)
  local platinum = math.floor(remaining / 10000)
  remaining = remaining % 10000
  local silver = math.floor(remaining / 100)
  remaining = remaining % 100
  local bronze = math.floor(remaining / 10)
  local copper = remaining % 10
  return string.format("%s%dp %ds %db %dc", sign, platinum, silver, bronze, copper)
end

local function duration(seconds)
  return string.format("%dh %dm", math.floor(seconds / 3600), math.floor((seconds % 3600) / 60))
end

local function rate(amount, seconds)
  if seconds <= 0 then return 0 end
  local value = amount * 3600 / seconds
  if value >= 0 then return math.floor(value + 0.5) end
  return math.ceil(value - 0.5)
end

local function sorted_keys(values)
  local keys = {}
  for key in pairs(values or {}) do keys[#keys + 1] = key end
  table.sort(keys)
  return keys
end

local function money_line(label, value, indent)
  indent = indent or 2
  return string.rep(" ", indent) .. string.format("%-" .. tostring(29 - indent) .. "s %s", label, denomination(value))
end

function tracker.report(period, creature)
  local now = os.time()
  local from
  if period == "day" then
    local date = os.date("*t", now)
    from = os.time({ year = date.year, month = date.month, day = date.day,
      hour = 0, min = 0, sec = 0 })
  elseif period == "week" then
    from = now - 7 * 86400
  elseif period == "lifetime" then
    from = 0
  else
    return nil, "Use day, week, or lifetime."
  end
  local summary, why = dr.profit.summary({
    character = dr.character(), from = from, creature = creature or "", now = now,
  })
  if not summary then return nil, why end
  local runtimes = summary.runtimes or {}
  local subtypes = summary.hunting_subtypes or {}
  local sources = summary.hunting_sources or {}
  local title = "Profit Tracker - " .. string.upper(string.sub(period, 1, 1)) .. string.sub(period, 2)
  if creature and creature ~= "" then title = title .. " - " .. creature end
  local lines = {
    title,
    "Generated " .. os.date("%Y-%m-%d %H:%M:%S", now), "",
    "Overall",
    money_line("Master-train net profit:", summary.overall),
    "  " .. string.format("%-27s %s", "Master-train runtime:", duration(runtimes["master-train"] or 0)),
    money_line("Profit per hour:", rate(summary.overall, runtimes["master-train"] or 0)),
    money_line("Exchange fees:", summary.fees), "",
    "Hunting",
    money_line("Total profit:", summary.hunting),
    "  " .. string.format("%-27s %s", "Combat-trainer runtime:", duration(runtimes["combat-trainer"] or 0)),
    money_line("Profit per hunting hour:", rate(summary.hunting, runtimes["combat-trainer"] or 0)),
    money_line("Skins and bundles:", subtypes.skins or 0),
    money_line("Boxes:", (subtypes.boxes or 0) + (subtypes.box_gems or 0)),
    money_line("  Box-pouch gems:", subtypes.box_gems or 0),
    money_line("Ground gems:", subtypes.ground_gems or 0),
    money_line("Ground coins:", subtypes.ground_coins or 0),
    money_line("Gem-pouch sales:", sources["gem-pouch"] or 0), "",
    "Workorders",
    money_line("Payments:", summary.workorder_payments),
    money_line("Material expenses:", summary.material_expenses),
    money_line("Net profit:", summary.workorders),
    "  " .. string.format("%-27s %s", "Workorders runtime:", duration(runtimes.workorders or 0)),
    money_line("Net profit per hour:", rate(summary.workorders, runtimes.workorders or 0)),
  }
  for _, item in ipairs(sorted_keys(summary.material_totals)) do
    local amount = summary.material_totals[item]
    lines[#lines + 1] = money_line("  " .. item .. ":", amount)
  end
  lines[#lines + 1] = ""
  lines[#lines + 1] = "Burgling"
  lines[#lines + 1] = money_line("Total profit:", summary.burgle)
  lines[#lines + 1] = "  " .. string.format("%-27s %s", "Burgle runtime:", duration(runtimes.burgle or 0))
  lines[#lines + 1] = money_line("Profit per hour:", rate(summary.burgle, runtimes.burgle or 0))
  local disciplines = sorted_keys(summary.discipline_seconds)
  if #disciplines > 0 then
    lines[#lines + 1] = ""
    lines[#lines + 1] = "Workorders by discipline"
    for _, discipline in ipairs(disciplines) do
      local amount = (summary.discipline_amounts or {})[discipline] or 0
      local seconds = summary.discipline_seconds[discipline] or 0
      local label = string.upper(string.sub(discipline, 1, 1))
        .. string.sub(discipline, 2)
      lines[#lines + 1] = "  " .. label .. ": " .. denomination(amount)
        .. " total, " .. denomination(rate(amount, seconds))
        .. "/hour (" .. duration(seconds) .. ")"
    end
  end
  lines[#lines + 1] = ""
  lines[#lines + 1] = "Unassigned pouch sales: " .. tostring(summary.unassigned or 0)
  return table.concat(lines, "\n")
end
