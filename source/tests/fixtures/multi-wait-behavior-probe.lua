local support = dr.activity_support

assert(dr.activities.exists("multi"), "multi activity is not registered")
assert(dr.activities.exists("wait"), "wait activity is not registered")

local fputs = {}
local starts = {}
local logs = {}
local waits = {}
local roundtime_waits = 0
local clock_ms = 0
local next_id = 2
local children = {}

-- Game commands go to the game as typed (see chain-behavior-probe).
dr.command = function(command, patterns, options)
  assert(type(patterns) == "table" and #patterns == 0, "multi sends plain commands")
  assert(type(options) == "table" and options.complete_on_prompt == true, "multi waits on the prompt only")
  fputs[#fputs + 1] = command
  return { reason = "prompt" }
end
support.command = function(command)
  error("multi must not use the command registry for: " .. tostring(command), 0)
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
  -- The engine's list carries ids as JSON doubles ("12.0") while start
  -- returns integers ("12"); the probe must use the same shapes or it
  -- hides the text-compare bug that fired a whole chain at once (2026-09-11).
  local values = { { id=1.0, name="C:/package/scripts/multi.lua" } }
  for id, child in pairs(children) do
    values[#values + 1] = { id=tonumber(id) + 0.0, name=child.name }
  end
  return values
end

dr.scripts.start = function(name, arguments)
  starts[#starts + 1] = { name=name, arguments=arguments }
  if name == "missing" then return false, "script missing not found" end
  local duration = 0
  if name == "wait" then duration = (tonumber(arguments[1]) or 0) * 1000 end
  if name == "slow-script" then duration = 2600 end
  local id = tostring(next_id)
  next_id = next_id + 1
  children[id] = {
    name="C:/package/scripts/" .. name .. ".lua",
    ends_at=clock_ms + duration,
  }
  return true, tonumber(id)
end

local function reset()
  fputs, starts, logs, waits = {}, {}, {}, {}
  roundtime_waits, clock_ms, next_id, children = 0, 0, 2, {}
end

local function run(name, argv)
  return dr.activities.run(name, {
    argv=argv,
    arguments=table.concat(argv, " "),
  })
end

local function same(values, expected)
  assert(#values == #expected,
         "expected " .. tostring(#expected) .. " values, got " .. tostring(#values))
  for index, value in ipairs(expected) do
    assert(values[index] == value,
           "value " .. tostring(index) .. ": expected " .. tostring(value)
             .. ", got " .. tostring(values[index]))
  end
end

-- Captured mode: commands and a script-with-argument repeat twice.  The
-- successful child start enforces Lich's two-second minimum each time.
reset()
local result = run("multi", {"2,cough,:wait", "1,sneeze"})
assert(result.ok and result.repetitions == 2 and result.commands == 3)
same(fputs, {"cough", "sneeze", "cough", "sneeze"})
assert(#starts == 2 and starts[1].name == "wait")
same(starts[1].arguments, {"1"})
same(waits, {2000, 2000})
assert(roundtime_waits == 6)

-- Count-last and semicolon-delimiter forms retain spaces inside the child
-- invocation, while comma mode also permits semicolon as a script prefix.
reset()
result = run("multi", {"cough;:wait", "1;sneeze;2"})
assert(result.ok and result.repetitions == 2)
same(fputs, {"cough", "sneeze", "cough", "sneeze"})
assert(#starts == 2 and starts[1].name == "wait")

reset()
result = run("multi", {"1,cough,;wait", "1,sneeze"})
same(fputs, {"cough", "sneeze"})
assert(#starts == 1 and starts[1].name == "wait")

reset()
result = dr.activities.run("multi", {arguments="1,:wait\t1,sneeze"})
same(fputs, {"sneeze"})
assert(#starts == 1 and starts[1].name == "wait")
same(starts[1].arguments, {"1"})

-- Literal outer quotes are removed only by the parser, matching calls made
-- through DRC.wait_for_script_to_complete.
reset()
result = dr.activities.run("multi", {argv={"\"1,cough,sneeze\""}})
same(fputs, {"cough", "sneeze"})

-- The launcher glues a quoted recipe into ONE argument (no quotes left);
-- the child must still get it as one argument (Jang 2026-09-13: sew read
-- "padded" as the recipe and made a tasset instead of the hood).
reset()
result = dr.activities.run("multi", {argv={
  "1,:sew", "hold", "sewing", "4", "padded cloth hood", "silk", "hood",
  ",:sew", "seal", "hood"}})
assert(#starts == 2 and starts[1].name == "sew", "sew child expected")
same(starts[1].arguments, {"hold", "sewing", "4", "padded cloth hood", "silk", "hood"})
same(starts[2].arguments, {"seal", "hood"})

-- A missing child is reported and the remaining sequence continues without
-- the two-second successful-start delay.
reset()
result = run("multi", {"1,:missing,sneeze"})
same(fputs, {"sneeze"})
assert(#logs == 2 and logs[1] == "DRC: Failed to find a script named 'missing'")
assert(string.find(logs[2], "not found", 1, true))
assert(#waits == 0)

-- Slow children are polled every 500 ms after the initial two seconds.
reset()
result = run("multi", {"1,:slow-script", "argument,sneeze"})
same(fputs, {"sneeze"})
same(waits, {2000, 500, 500})
same(starts[1].arguments, {"argument"})

-- Help and nonnumeric effective counts send nothing.
reset()
result = run("multi", {"help"})
assert(result.ok and result.status == "help" and #logs == 1)
reset()
result = run("multi", {"cough,sneeze"})
assert(result.ok and result.repetitions == 0 and #fputs == 0)
reset()
result = run("multi", {","})
assert(result.ok and result.repetitions == 0 and #fputs == 0 and #starts == 0)
reset()
result = run("multi", {"\"\""})
assert(result.ok and result.repetitions == 0 and #fputs == 0 and #starts == 0)
reset()
result = run("multi", {"\"2,cough\"\n"})
assert(result.ok and result.repetitions == 2)
same(fputs, {"cough", "cough"})
reset()
result = run("multi", {"cough,1_2"})
assert(result.ok and result.repetitions == 12)
assert(#fputs == 12 and fputs[1] == "cough" and fputs[12] == "cough")

-- wait.lic uses the first argument's numeric prefix, supports fractional and
-- long waits, and waits roundtime after the pause.
reset()
result = run("wait", {"0.25seconds"})
assert(result.ok and result.seconds == 0.25)
same(waits, {250})
assert(roundtime_waits == 1)

reset()
result = run("wait", {"1_2.3_4seconds"})
assert(result.ok and result.seconds == 12.34)
same(waits, {12340})

reset()
result = run("wait", {"0.0004"})
same(waits, {1})

reset()
local negative = pcall(run, "wait", {"-0.0004"})
assert(not negative and #waits == 0 and roundtime_waits == 0)

reset()
result = run("wait", {"3600.5"})
same(waits, {3600000, 500})
assert(roundtime_waits == 1)

-- Standalone wrappers delegate to the canonical activities.
reset()
script_args = {"1,cough,sneeze"}
local wrapper = assert(loadfile(dr.paths.scripts .. "/multi.lua", "t"))
result = wrapper()
script_args = nil
same(fputs, {"cough", "sneeze"})

reset()
script_args = {"0.5"}
wrapper = assert(loadfile(dr.paths.scripts .. "/wait.lua", "t"))
result = wrapper()
script_args = nil
same(waits, {500})
assert(roundtime_waits == 1)

dr.log("multi-wait-behavior-probe: ok")
