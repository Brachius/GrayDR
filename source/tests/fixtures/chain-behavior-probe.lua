-- chain (user design 2026-09-13): pipe-separated steps; a step whose first
-- word is a script runs it and waits, anything else goes to the game.
local support = dr.activity_support

assert(dr.activities.exists("chain"), "chain activity is not registered")
assert(loadfile(dr.paths.scripts .. "/chain.lua", "t"),
       "standalone chain wrapper does not compile")

local fputs, starts, logs, waits = {}, {}, {}, {}
local roundtime_waits, clock_ms, next_id, children = 0, 0, 2, {}
local known = { sew = true, wait = true, ["weave-cloth"] = true, spin = true }

-- Game steps go to the game as typed: dr.command with an empty pattern
-- list and a prompt wait, never the registry (Brachius 2026-09-23: "turn
-- cutter to 1" had no entry and chain stopped).
dr.command = function(command, patterns, options)
  assert(type(patterns) == "table" and #patterns == 0, "chain sends plain commands")
  assert(type(options) == "table" and options.complete_on_prompt == true, "chain waits on the prompt only")
  fputs[#fputs + 1] = command
  return { reason = "prompt" }
end
support.command = function(command)
  error("chain must not use the command registry for: " .. tostring(command), 0)
end
dr.log = function(message) logs[#logs + 1] = tostring(message) end
dr.wait_roundtime = function() roundtime_waits = roundtime_waits + 1 end
dr.wait_ms = function(milliseconds)
  waits[#waits + 1] = milliseconds
  clock_ms = clock_ms + milliseconds
  for id, child in pairs(children) do
    if clock_ms >= child.ends_at then children[id] = nil end
  end
end
dr.scripts.list = function()
  local values = { { id=1.0, name="C:/package/scripts/chain.lua" } }
  for id, child in pairs(children) do
    values[#values + 1] = { id=tonumber(id) + 0.0, name=child.name }
  end
  return values
end
dr.scripts.start = function(name, arguments)
  if not known[name] then return false, "script " .. name .. " not found" end
  starts[#starts + 1] = { name=name, arguments=arguments }
  local duration = 0
  if name == "wait" then duration = (tonumber(arguments[1]) or 0) * 1000 end
  local id = tostring(next_id)
  next_id = next_id + 1
  children[id] = { name="C:/package/scripts/" .. name .. ".lua",
                   ends_at=clock_ms + duration }
  return true, tonumber(id)
end

local function reset()
  fputs, starts, logs, waits = {}, {}, {}, {}
  roundtime_waits, clock_ms, next_id, children = 0, 0, 2, {}
end
local function run(argv) return dr.activities.run("chain", { argv=argv }) end
local function same(values, expected)
  assert(#values == #expected,
         "expected " .. #expected .. " values, got " .. #values .. ": "
           .. table.concat(values, " / "))
  for index, value in ipairs(expected) do
    assert(values[index] == value, "value " .. index .. ": expected "
             .. tostring(value) .. ", got " .. tostring(values[index]))
  end
end

-- The user's hood line, as the launcher delivers it (quoted recipe glued
-- into one argument): both sews run in order, each awaited.
reset()
local result = run({ "sew", "hold", "sewing", "4", "padded cloth hood",
                     "silk", "hood", "|", "sew", "seal", "hood", "|",
                     "sew", "lighten", "hood" })
assert(result.ok and result.status == "complete" and result.steps == 3
       and result.repetitions == 1, tostring(result.status))
assert(#starts == 3 and #fputs == 0)
same(starts[1].arguments, { "hold", "sewing", "4", "padded cloth hood", "silk", "hood" })
same(starts[2].arguments, { "seal", "hood" })
same(starts[3].arguments, { "lighten", "hood" })
same(waits, { 2000, 2000, 2000 })

-- Mixed steps: game commands go to the game (roundtime waited), scripts
-- run; a pipe glued onto a word still separates.
reset()
result = run({ "cough", "|", "wait", "1", "|sneeze" })
same(fputs, { "cough", "sneeze" })
assert(#starts == 1 and starts[1].name == "wait")
same(starts[1].arguments, { "1" })
assert(roundtime_waits == 3)

-- Nx repeats the whole chain.
reset()
result = run({ "2x", "spin", "silk", "fine", "|", "weave-cloth" })
assert(result.repetitions == 2 and result.steps == 2)
assert(#starts == 4 and starts[1].name == "spin" and starts[2].name == "weave-cloth"
       and starts[3].name == "spin")
same(starts[1].arguments, { "silk", "fine" })

-- xN works the same as Nx (Brachius 2026-09-23).
reset()
result = run({ "x2", "spin", "silk", "fine", "|", "weave-cloth" })
assert(result.repetitions == 2 and result.steps == 2 and #starts == 4,
       "x2 repeats twice: " .. tostring(result.repetitions) .. " " .. #starts)

-- > forces a step to the game even when its first word is a script.
reset()
result = run({ ">spin", "wheel", "|", "spin", "silk" })
same(fputs, { "spin wheel" })
assert(#starts == 1 and starts[1].name == "spin")

-- Unknown first word = a game command, not an error.
reset()
result = run({ "search", "|", "sneeze" })
same(fputs, { "search", "sneeze" })
assert(#starts == 0)

-- A dotted step names the script, as at the prompt (Brachius 2026-11-16:
-- ".smith steel ..." went to the game); a dotted name with no script is
-- logged and never sent.
reset()
known.smith = true
result = run({ "x3", ".smith", "steel", "thin sewing needles", "temper", "|", "stow", "my", "needles", "|", ".nosuch", "thing" })
assert(#starts == 3 and starts[1].name == "smith", "smith started three times: " .. #starts)
same(starts[1].arguments, { "steel", "thin sewing needles", "temper" })
same(fputs, { "stow my needles", "stow my needles", "stow my needles" })
assert(string.find(logs[#logs], "no script named nosuch", 1, true), tostring(logs[#logs]))

-- Help and an empty chain send nothing.
reset()
result = run({ "help" })
assert(result.status == "help" and #fputs == 0 and #starts == 0)
reset()
result = run({ "|" })
assert(result.status == "empty" and #fputs == 0)

dr.log("chain-behavior-probe: ok")
