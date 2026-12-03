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
-- travel fares (2026-09-16, Segoltha ferry band-aid): dr.money.ensure_fares
-- settles the coppers a planned route charges before the trip, and
-- dr.travel.walk_to runs it once, guarded against re-entry.
assert(type(dr.money.ensure_fares) == "function", "dr.money.ensure_fares missing")
assert(type(dr.money.exchange) == "function", "dr.money.exchange missing")

-- Coin on hand, by WEALTH name, in copper.
local wealth = { Kronars = 0, Dokoras = 500 }
local commands = {}
local walks = {}
local room = 2014200  -- somewhere in Shard

dr.state = function() return { room = { number = tostring(room) } } end
dr.skills.ensure = function() return true end  -- the shared walk waits for a snapshot otherwise
dr.settings.get = function(id)
  if id == "character.home_town" then return "Shard" end
  return nil, "unknown_setting"
end

dr.command = function(command, patterns)
  commands[#commands + 1] = command
  local caught = dr.captures("^wealth (\\w+)$", command)
  local currency = caught and caught[2] or nil
  if currency then
    local key = currency:sub(1, 1):upper() .. currency:sub(2)
    local copper = wealth[key] or 0
    if copper == 0 then return { reason = "match", pattern_index = 2, match = "No " .. key } end
    return { reason = "match", pattern_index = 1,
             match = "(" .. copper .. " copper " .. key .. ")",
             captures = { "(" .. copper .. " copper " .. key .. ")", tostring(copper) } }
  end
  error("unexpected dr.command: " .. tostring(command))
end

local exchange_yield = 131
dr.items.command = function(command)
  commands[#commands + 1] = command
  if command == "withdraw 1 silver dok" then
    wealth.Dokoras = wealth.Dokoras + 100
    return "success", "The clerk counts out 1 silver Dokoras and hands it to you."
  elseif command == "exchange 1 silver dok to kronars" then
    if wealth.Dokoras < 100 then return "failure", "You don't have that much." end
    wealth.Dokoras = wealth.Dokoras - 100
    wealth.Kronars = wealth.Kronars + exchange_yield
    return "success", "After collecting a modest fee, he hands you 1 silver, 3 bronze, and 1 copper Kronars."
  end
  error("unexpected command: " .. tostring(command))
end

-- Routes: the Shard changer is toll-free unless we are on the far bank.
local far_bank = false
local function route(request)
  if request.to == 2014102 and far_bank then
    return { ok = true, fares = { { procedure = "segoltha-ferry", currency = "kronars", copper = 35 } } }
  end
  return { ok = true, fares = {} }
end
local function walk(target, label)
  walks[#walks + 1] = target
  room = target
  return true
end
local options = { walk = walk, route = route, home_town = "Shard" }

local ferry = { { procedure = "segoltha-ferry", from = 241003, to = 241002,
                  currency = "kronars", copper = 35, round_trip = true,
                  exchange = { spend = "1 silver dok", minimum_copper = 100, withdraw = "1 silver dok" } } }

local function count(prefix)
  local total = 0
  for _, command in ipairs(commands) do
    if string.find(command, prefix, 1, true) == 1 then total = total + 1 end
  end
  return total
end

-- 1. Enough Kronars already: nothing but the wealth check.
wealth = { Kronars = 70, Dokoras = 500 }
commands, walks = {}, {}
assert(dr.money.ensure_fares(ferry, options) == true)
assert(#walks == 0 and #commands == 1 and commands[1] == "wealth kronars",
       "enough coin: " .. table.concat(commands, " | "))

-- 2. No Kronars, plenty of Dokoras on hand: straight to the changer.
wealth = { Kronars = 0, Dokoras = 500 }
commands, walks = {}, {}
assert(dr.money.ensure_fares(ferry, options) == true)
assert(#walks == 1 and walks[1] == 2014102, "changer walk: " .. table.concat(walks, ","))
assert(count("withdraw") == 0 and count("exchange 1 silver dok to kronars") == 1,
       "exchange only: " .. table.concat(commands, " | "))
assert(wealth.Kronars == 131 and wealth.Dokoras == 400)

-- 3. Fewer than 1 silver Dokoras on hand: withdraw at the home bank first,
--    whatever the account holds.
wealth = { Kronars = 20, Dokoras = 40 }
commands, walks = {}, {}
assert(dr.money.ensure_fares(ferry, options) == true)
assert(#walks == 2 and walks[1] == 2014101 and walks[2] == 2014102,
       "bank then changer: " .. table.concat(walks, ","))
assert(count("withdraw 1 silver dok") == 1 and count("exchange 1 silver dok to kronars") == 1)
assert(wealth.Kronars == 151 and wealth.Dokoras == 40)

-- 4. On the far bank: the Shard changer's route carries the fare itself,
--    so the Crossing changer (its bank room) is used; no withdraw there.
far_bank = true
wealth = { Kronars = 0, Dokoras = 500 }
commands, walks = {}, {}
room = 241002
assert(dr.money.ensure_fares(ferry, options) == true)
assert(#walks == 1 and walks[1] == 19104, "far bank changer: " .. table.concat(walks, ","))
assert(count("withdraw") == 0 and count("exchange") == 1)
far_bank = false

-- 5. The exchange leaves us short: loud failure, no trip.
wealth = { Kronars = 0, Dokoras = 500 }
exchange_yield = 50
commands, walks = {}, {}
local ok, why = dr.money.ensure_fares(ferry, options)
assert(ok == false and string.find(tostring(why), "still short", 1, true), tostring(why))
exchange_yield = 131

-- 6. No fares: nothing happens at all.
commands, walks = {}, {}
assert(dr.money.ensure_fares({}, options) == true and #commands == 0)

-- 7. dr.travel.walk_to settles the route's fares once before starting,
--    and the money step's own walks do not re-enter the check.
local ensure_calls = 0
local starts = 0
dr.travel.route = function(request)
  if request.to == 19104 then
    return { ok = true, fares = { { procedure = "segoltha-ferry", currency = "kronars", copper = 35,
                                    round_trip = true } } }
  end
  return { ok = true, fares = {} }
end
dr.travel.start = function() starts = starts + 1; return { started = false, reason = "unavailable" } end
local real_ensure = dr.money.ensure_fares
dr.money.ensure_fares = function(fares)
  ensure_calls = ensure_calls + 1
  -- The money step walks somewhere toll-free itself; that inner walk
  -- must go straight to travel start without another fare check.
  dr.travel.walk_to(2014102, "the money-changer")
  return true
end
room = 2014200
starts = 0
local walked, walk_why = dr.travel.walk_to(19104, "the Crossing bank")
assert(ensure_calls == 1, "ensure_fares once, got " .. tostring(ensure_calls))
assert(starts == 2, "both walks reached travel start: " .. tostring(starts))

dr.money.ensure_fares = function() return false, "no money-changer reachable" end
ensure_calls, starts = 0, 0
walked, walk_why = dr.travel.walk_to(19104, "the Crossing bank")
assert(walked == false and string.find(tostring(walk_why), "fare for the Crossing bank", 1, true),
       tostring(walk_why))
assert(starts == 0, "a failed fare must not start the trip")

-- 8. The same door go2 asks directly (it starts travel itself): a fare on
--    the route is settled or refused before any start; no fare, no work.
ensure_calls = 0
local settled, settle_why = dr.travel.settle_fares(19104, "go2 destination")
assert(settled == false and string.find(tostring(settle_why), "fare for go2 destination", 1, true),
       tostring(settle_why))
assert(ensure_calls == 0, "the refusing stub is not counted")
dr.money.ensure_fares = function() ensure_calls = ensure_calls + 1; return true end
assert(dr.travel.settle_fares(19104, "go2 destination") == true and ensure_calls == 1)
assert(dr.travel.settle_fares(2014102, "toll-free") == true and ensure_calls == 1,
       "no fare on the route: the money step is not called")
assert(dr.travel.settle_fares(room, "already here") == true and ensure_calls == 1)
dr.money.ensure_fares = real_ensure
assert(loadfile(dr.paths.scripts .. "/go2.lua", "t"), "go2 does not compile")

dr.log("travel-fare-probe: ok")
