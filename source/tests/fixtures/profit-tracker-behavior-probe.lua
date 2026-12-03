assert(loadfile(dr.paths.scripts .. "/activities/sell-loot.lua", "t"))

local recorded = {}
local waits = 0
local stop_hook

no_kill_all = function() end
dr.on_stop = function(callback) stop_hook = callback end
dr.character = function() return "Jang" end
-- Live shape: full paths (the old bare-name compare never matched live,
-- so no runtime was ever recorded — ledger audit 2026-09-13).
dr.scripts.list = function()
  return {
    { name = "C:/package/scripts/master-train.lua" },
    { name = "C:/package/scripts/profit-tracker-service.lua" },
  }
end
-- Hunting runs inside master-train; the tracker reads its current activity.
dr.master_train = dr.master_train or {}
dr.master_train.status = function()
  return { status = "running", activity = "hunt", index = 3 }
end
local started_runtimes = {}
dr.activity_support.setting = function(id, fallback)
  if id == "hunting_info" then return { { zone = "adult_wyverns" } } end
  return fallback
end
dr.profit = {
  recover_open_runtimes = function(character)
    assert(character == "Jang")
    return true
  end,
  start_runtime = function(options)
    started_runtimes[#started_runtimes + 1] = options.script
    return options.script == "master-train" and 1 or 2
  end,
  touch_runtime = function() return true end,
  end_runtime = function() return true end,
  next_pouch_id = function(day)
    assert(#day == 8)
    return day .. "-001"
  end,
  add_event = function(event)
    recorded[#recorded + 1] = event
    return event.event_id ~= "" and event.event_id or "generated"
  end,
}
dr.wait_regex = function()
  waits = waits + 1
  if waits == 1 then
    return {
      reason = "match",
      text = "Veilex scrutinizes the contents of the black gem pouch carefully, then hands you 288890 Dokoras.",
    }
  end
  coroutine.yield("observed")
  return { reason = "timeout" }
end

local service = coroutine.create(function()
  dr.profit_tracker.run_service()
end)
local ok, marker = coroutine.resume(service)
assert(ok, tostring(marker))
assert(marker == "observed")
assert(#recorded == 1)
assert(recorded[1].character == "Brachius")
assert(recorded[1].category == "hunting")
assert(recorded[1].source == "gem-pouch")
assert(recorded[1].subtype == "ground_gems")
assert(recorded[1].amount == 288890)
assert(recorded[1].currency == "Dokoras")
assert(recorded[1].during_master == true)
assert(recorded[1].details.adjective == "black")
assert(recorded[1].details.sold_by == "Jang")
assert(type(stop_hook) == "function")
-- Runtimes: master-train by its script (full path), hunting by
-- master-train's current activity; nothing else is active.
local function started(name)
  for _, value in ipairs(started_runtimes) do
    if value == name then return true end
  end
  return false
end
assert(started("master-train"), "master-train runtime from the full-path script list")
assert(started("combat-trainer"), "hunting runtime from master-train's hunt activity")
assert(not started("workorders") and not started("burgle"))

dr.profit.summary = function(options)
  assert(options.character == "Jang")
  return {
    overall = 10000, fees = 0, hunting = 10000, workorders = 0,
    workorder_payments = 0, material_expenses = 0, burgle = 0,
    unassigned = 0,
    hunting_subtypes = { ground_gems = 10000 },
    hunting_sources = { ["gem-pouch"] = 10000 },
    runtimes = { ["master-train"] = 3600, ["combat-trainer"] = 3600 },
    material_totals = {}, discipline_amounts = {}, discipline_seconds = {},
  }
end
local report = assert(dr.profit_tracker.report("day"))
assert(string.find(report, "Profit Tracker - Day", 1, true))
assert(string.find(report, "1p 0s 0b 0c", 1, true))

-- Studio table profit_tracker.pouch_owners (user 2026-09-13): rows of
-- color / owner / pouch use. The rows are the whole truth once present:
-- a color without a row is unassigned. Without any settings the built-in
-- roster still answers (the earlier sale above credited Brachius that way).
dr.activity_support.setting = function(id, fallback)
  if id == "profit_tracker.pouch_owners" then
    return {
      { color = "Yak-hair", owner = "Ratti", pouch = "ground" },
      { color = "plaid", owner = "Ratti", pouch = "box" },
      { color = "black", owner = "Someone", pouch = "box" },
      { color = "broken", owner = "", pouch = "ground" },
      { color = "plain", owner = "Ratti", pouch = "box" },
    }
  end
  return fallback
end
-- The plain pouch is described as "plain linen gem pouch": the color is
-- found among the description's words, and the matched color is returned.
local plain_owner, plain_color = dr.profit_tracker.pouch_owner("plain linen")
assert(plain_owner and plain_owner[1] == "Ratti" and plain_owner[2] == "box_gems"
       and plain_color == "plain", "plain linen -> plain row")
local owner = dr.profit_tracker.pouch_owner("yak-hair")
assert(owner and owner[1] == "Ratti" and owner[2] == "ground_gems",
       "ground row, case-insensitive color")
owner = dr.profit_tracker.pouch_owner("plaid")
assert(owner and owner[1] == "Ratti" and owner[2] == "box_gems", "box row")
owner = dr.profit_tracker.pouch_owner("black")
assert(owner and owner[1] == "Someone" and owner[2] == "box_gems",
       "the Studio row, not the built-in roster, decides")
assert(dr.profit_tracker.pouch_owner("blue") == nil,
       "a color without a row is unassigned once rows exist")
assert(dr.profit_tracker.pouch_owner("broken") == nil, "an empty owner is no owner")
assert(dr.profit_tracker.pouch_owner("velvet") == nil)

dr.log("profit-tracker-behavior-probe-ok")
