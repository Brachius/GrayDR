-- dr.activities -- one unified, lazy activity namespace.
-- Standalone scripts and coordinators call the same implementation in the
-- same coroutine; no child Lua script is started.

dr.activities = dr.activities or {}

local definitions = {}
local aliases = {
  appraise_pouches = "pouch-appraisal",
  perc_trader = "trader-perc",
  Barb_Magic = "barb-magic",
  barb_magic = "barb-magic",
  medic_check = "medic-check",
  orbs = "memory-orbs",
  buff = "buffs",
  sell_loot = "sell-loot",
  hospital_heal = "hospital-heal",
  safe_room = "safe-room",
  first_aid = "first-aid",
  scholarship_train = "scholarship-train",
  trading_train = "trading-train",
  crystal_arcana = "crystal-arcana",
  ["repair_dropoff"] = "repair-dropoff",
  ["repair_pickup"] = "repair-pickup",
}
local stop_handlers = {}
local restore_handlers = {}
local stop_hook_registered = false

local function canonical(name)
  name = tostring(name or "")
  return aliases[name] or name
end

local function clear_handlers_after(depth, run_handlers)
  for index = #stop_handlers, depth + 1, -1 do
    local handler = stop_handlers[index]
    stop_handlers[index] = nil
    if run_handlers and handler then pcall(handler) end
  end
end

local function clear_restore_after(depth)
  for index = #restore_handlers, depth + 1, -1 do
    restore_handlers[index] = nil
  end
end

-- Run restore handlers LIFO. Failures are collected, never swallowed:
-- the caller raises them in place of the graceful marker so a broken
-- restoration halts the coordinator loudly instead of walking away.
local function run_restore_after(depth)
  local failures = {}
  for index = #restore_handlers, depth + 1, -1 do
    local handler = restore_handlers[index]
    restore_handlers[index] = nil
    if handler then
      local ok, why = pcall(handler)
      if not ok then failures[#failures + 1] = tostring(why) end
    end
  end
  return failures
end

local function graceful_marker(err)
  local support = dr.activity_support
  return support and support.graceful_stop_error
    and support.graceful_stop_error(err) or false
end

-- Plain-text marker replacement (string.gsub is off-limits: the native
-- CPU-safety sandbox rejects Lua pattern syntax).
local function without_marker(text)
  local sanitized = ""
  local cursor = 1
  while true do
    local first, last = string.find(text, "GRACEFUL_STOP_REQUESTED",
                                    cursor, true)
    if not first then return sanitized .. string.sub(text, cursor) end
    sanitized = sanitized .. string.sub(text, cursor, first - 1)
      .. "<graceful marker>"
    cursor = last + 1
  end
end

local function ensure_stop_hook()
  if stop_hook_registered then return end
  stop_hook_registered = true
  dr.on_stop(function()
    -- External stop cannot yield: restore handlers are discarded and
    -- only the command-only emergency handlers run.
    clear_restore_after(0)
    clear_handlers_after(0, true)
  end)
end

function dr.activities.register(name, definition)
  assert(type(name) == "string" and name ~= "",
         "activity name must be a non-empty string")
  assert(type(definition) == "table" and type(definition.file) == "string",
         "activity definition needs a file")
  definitions[name] = definition
end

-- Engine discovery scans top-level *.lua entry points. Support chunks kept in
-- that directory use the -data.lua or -f2p.lua suffix and are not published.
local activity_files = dr.paths and dr.paths.activity_files or {}
for _, file in ipairs(activity_files) do
  local name = file:sub(-4) == ".lua" and file:sub(1, -5) or ""
  if name ~= "" then dr.activities.register(name, { file = file }) end
end

function dr.activities.canonical_name(name)
  return canonical(name)
end

function dr.activities.exists(name)
  return definitions[canonical(name)] ~= nil
end

function dr.activities.names()
  local names = {}
  for name in pairs(definitions) do names[#names + 1] = name end
  table.sort(names)
  return names
end

-- Activity implementations may install command-only emergency cleanup for
-- external stop and uncaught-error paths. Handlers must not yield.
function dr.activities.set_stop_handler(handler)
  assert(type(handler) == "function",
         "activity stop handler must be a function")
  ensure_stop_hook()
  stop_handlers[#stop_handlers + 1] = handler
end

-- Graceful-kill restoration (state put back the way the activity found
-- it: armor re-worn, tools re-tied, staged items returned). Unlike stop
-- handlers these run ONLY on the graceful unwind, inside the activity
-- coroutine after the checkpoint latch is set, so they MAY yield
-- (wait_roundtime, support.command, belt ties). A handler failure is
-- re-raised in place of the graceful marker so the stop is LOUD and the
-- wind-down never walks away from broken state. Cleared without running
-- on normal completion, genuine errors, and external stop — pair with
-- set_stop_handler when the external-stop path needs command-only cover.
function dr.activities.set_restore_handler(handler)
  assert(type(handler) == "function",
         "activity restore handler must be a function")
  ensure_stop_hook()
  restore_handlers[#restore_handlers + 1] = handler
end

function dr.activities.run(name, context)
  name = canonical(name)
  local definition = definitions[name]
  if not definition then error("unknown activity: " .. tostring(name), 0) end

  local scripts_root = dr.paths and dr.paths.scripts
  if type(scripts_root) ~= "string" or scripts_root == "" then
    error("GrayDR did not publish the package scripts path", 0)
  end
  local path = scripts_root .. "/activities/" .. definition.file
  local chunk, load_error = loadfile(path, "t")
  if not chunk then
    error("unable to load activity " .. name .. ": "
          .. tostring(load_error), 0)
  end

  local handler_depth = #stop_handlers
  local restore_depth = #restore_handlers
  local values = table.pack(pcall(chunk, context or {}))
  if not values[1] then
    local failures = {}
    if graceful_marker(values[2]) then
      -- Graceful unwind: proper restoration first (yield-capable — the
      -- checkpoint latch is set, so cleanup commands flow), then the
      -- command-only emergency handlers exactly as before.
      failures = run_restore_after(restore_depth)
    else
      clear_restore_after(restore_depth)
    end
    clear_handlers_after(handler_depth, true)
    if #failures > 0 then
      -- Deliberately must NOT contain the graceful marker text: a
      -- failed restoration surfaces as a REAL error (loud halt, no
      -- safe-room walk), never as a clean graceful stop.
      error("graceful restore failed: "
            .. without_marker(table.concat(failures, "; ")), 0)
    end
    error(values[2], 0)
  end
  clear_restore_after(restore_depth)
  clear_handlers_after(handler_depth, false)
  return table.unpack(values, 2, values.n)
end

-- Standalone entry point for an activity started as its own script
-- (.performance, .buffs, .sell-loot ...). A graceful stop (.gka) unwinds
-- the activity with the marker error; for a script that IS the activity
-- that is a clean finish, not a failure ("Engine Lua FAILED: performance:
-- GRACEFUL_STOP_REQUESTED" on every .gka during first-aid, Brachius
-- 2026-09-23). Master-train keeps calling dr.activities.run directly and
-- still sees the marker from its steps. Any other error stays an error.
function dr.activities.main(name, argv)
  local ok, outcome = pcall(dr.activities.run, name, { argv = argv or {} })
  if not ok then
    if graceful_marker(outcome) then
      return { ok = true, status = "graceful_stop" }
    end
    error(outcome, 0)
  end
  if type(outcome) ~= "table" or outcome.ok ~= true then
    error(tostring(name) .. " activity did not return success", 0)
  end
  return outcome
end
