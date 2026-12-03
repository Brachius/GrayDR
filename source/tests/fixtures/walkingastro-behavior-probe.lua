-- Test shim (2026-10-14): scripts read dr.field("room") etc.; when this
-- probe fakes dr.state, dr.field answers from the fake.
do
  local native_state, native_field = dr.state, dr.field
  dr.field = function(path)
    if dr.state == native_state then return native_field(path) end
    local value, rest = dr.state(), tostring(path)
    while value ~= nil and rest ~= "" do
      if type(value) ~= "table" then return nil end
      local dot = string.find(rest, ".", 1, true)
      local key = dot and string.sub(rest, 1, dot - 1) or rest
      rest = dot and string.sub(rest, dot + 1) or ""
      value = value[key]
    end
    return value
  end
end
-- walkingastro (walkingastro.lic port, 2026-09-12): buff, telescope,
-- time-of-day centering, peer, predict on a full pool, then the 10 s loop.
assert(dr.activities.exists("walkingastro"), "walkingastro activity is not registered")
assert(loadfile(dr.paths.scripts .. "/walkingastro.lua", "t"),
       "standalone walkingastro wrapper does not compile")
assert(loadfile(dr.paths.scripts .. "/activities/walkingastro.lua", "t"),
       "walkingastro activity does not compile")

local values = {
  telescope_storage = { container = "backpack" },
  ["activities.walkingastro_no_use_scripts"] = { "hunting-buddy", "forge" },
  ["activities.walkingastro_use_tools"] = false,
  ["activities.walkingastro_use_partial_pools"] = false,
  ["activities.walkingastro_predict_regardless_of_mindstate"] = false,
  ["activities.walkingastro_startup_delay"] = 0,
  -- "Cast before" (2026-09-30): a script casts buffs only when a set lists
  -- it; this probe lists walkingastro to keep proving the buffs-first order.
  ["magic.buff_configuration"] = { sets = { walkingastro = {
    cast_before = { "walkingastro" }, buffs = {} } } },
}
dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end
dr.char_info = function() return { guild = "Moon Mage", circle = 30 } end
dr.skills.ensure = function() return true end
dr.skills.get = function(name)
  return { name = name, rank = 300, percent = 0,
           mindstate = name == "Astrology" and 10 or 0, mindstate_name = "clear" }
end
dr.status = function(id) if id == "IconSTANDING" then return "y" end return "n" end
local held = nil
dr.hands = function()
  return {
    right = held and { empty = false, id = "1", noun = "telescope", text = held }
                 or { empty = true, id = "", noun = "", text = "Empty" },
    left = { empty = true, id = "", noun = "", text = "Empty" },
  }
end
dr.items.hands_empty = function() return held == nil end
dr.send = function() end
dr.wait_roundtime = function() end
dr.state = function() return { room = { number = "2030017", title = "A Field" } } end
dr.scripts.list = function() return { { name = "afk" } } end
dr.vars = { get = function() return nil end, set = function() end }
dr.equipment.retreat = function() end
dr.equipment.drci_get_item = function(text) held = text; return true end
dr.equipment.drci_put_away_item = function() held = nil; return true end

local watches = {}
local registered = {}
local resets = {}
dr.watch = {
  add = function(name, specs)
    watches[name] = { reason = "pending", specs = specs }
    registered[name] = true
  end,
  get = function(name) return watches[name] end,
  reset = function(name)
    resets[#resets + 1] = name
    if watches[name] then watches[name].reason = "pending" end
  end,
  set = function(name, value)
    if watches[name] then watches[name].reason = value and "set" or "pending" end
  end,
  remove = function(name) watches[name] = nil end,
}

local buff_runs = {}
local real_run = dr.activities.run
dr.activities.run = function(name, context)
  if name == "buffs" then
    buff_runs[#buff_runs + 1] = context.argv[1]
    return { ok = true, status = "complete" }
  end
  return real_run(name, context)
end

local commands, captures = {}, {}
dr.activity_support.command = function(command, patterns)
  if patterns == nil then return { reason = "match", kind = "success" } end
  commands[#commands + 1] = command
  if command == "time" then
    return { reason = "match", pattern_index = 2, match = "morning" }
  elseif string.find(command, "center telescope on ", 1, true) then
    return { reason = "match", pattern_index = 2, match = "You put your eye" }
  elseif command == "align survival" then
    return { reason = "match", pattern_index = 1, match = "You focus internally" }
  end
  return { reason = "match", pattern_index = 1, match = patterns and patterns[1] or "" }
end
dr.command = function(command, patterns, options)
  captures[#captures + 1] = command
  if command == "peer my telescope" then
    -- The game line that fills the survival pool also trips the flag.
    watches["survival-full"].reason = "match"
    return { reason = "match", pattern_index = 1, match = "Roundtime: ", lines = {
      "You peer through your telescope.",
      "You believe you've learned all that you can about survival from the current position of the stars.",
      "Roundtime: 5 sec.",
    } }
  end
  return { reason = "match", pattern_index = 1, match = "", lines = {} }
end

-- The activity loops until killed: stop it at the first 10 s tick.
local ticks = 0
dr.wait_ms = function(ms)
  if ms == 10000 then
    ticks = ticks + 1
    if ticks >= 2 then error("probe-stop", 0) end
  end
end

local ok, err = pcall(dr.activities.run, "walkingastro", {})
assert(not ok and tostring(err) == "probe-stop", "unexpected exit: " .. tostring(err))

local function count(list, wanted)
  local total = 0
  for _, command in ipairs(list) do if command == wanted then total = total + 1 end end
  return total
end
assert(#buff_runs == 1 and buff_runs[1] == "walkingastro", "buffs walkingastro runs first")
assert(count(commands, "time") == 1, "time of day checked once")
local centered = 0
for _, command in ipairs(commands) do
  if string.find(command, "center telescope on ", 1, true) then centered = centered + 1 end
end
assert(centered == 1, "one centering")
assert(count(captures, "peer my telescope") == 1, "one peer")
assert(count(commands, "align survival") == 1, "full survival pool aligned")
assert(count(commands, "predict future") == 1, "predict future without tools")
assert(count(commands, "predict state all") == 0, "flag already named the pool")
assert(held == nil, "telescope stored after the observation")
assert(resets[#resets] == "survival-full", "pool flag reset after predicting")
assert(registered["observation-ready"] and registered["ct-engaged"]
       and registered["lore-full"], "flags registered")
for name in pairs(registered) do
  assert(watches[name] == nil, "watch " .. name .. " must be removed on exit")
end
-- Order: time -> center -> (peer) -> align -> predict future.
assert(commands[1] == "time" and commands[3] == "align survival"
       and commands[4] == "predict future",
       "command order: " .. table.concat(commands, ", "))

-- Weather check is asked only in a new room and answered from cache after.
-- (should_observe is only consulted once the observation-ready flag is set;
-- the first tick's flag is pending, so no weather command was sent.)
assert(count(commands, "weather") == 0, "no weather query before the flag")

dr.log("walkingastro-behavior-probe: ok")
