local function check(value, message)
  if not value then error(message, 0) end
end

check(type(dr.paths) == "table", "dr.paths is missing")
check(type(dr.paths.scripts) == "string" and dr.paths.scripts ~= "",
      "dr.paths.scripts is missing")
check(type(dr.activities) == "table", "dr.activities is missing")

local names = dr.activities.names()
local registered = {}
for _, name in ipairs(names) do registered[name] = true end
for _, name in ipairs({ "repair-dropoff", "repair-pickup",
                        "utility-train", "ward-train",
                        "sorcery-train", "medic-plant",
                        "attune-train", "appraisal-train" }) do
  check(registered[name], name .. " activity is not registered")
end

local original_loadfile = loadfile
local activity_root = dr.paths.scripts .. "/activities/"
for _, name in ipairs(names) do
  local chunk, load_error = original_loadfile(
    activity_root .. name .. ".lua", "t")
  check(type(chunk) == "function",
        "activity did not compile: " .. tostring(load_error))
end

local loaded = {}
local cleanup_count = 0
local fail_next = false
loadfile = function(path, mode)
  loaded[#loaded + 1] = { path = path, mode = mode }
  return function(marker)
    dr.activities.set_stop_handler(function()
      cleanup_count = cleanup_count + 1
    end)
    if fail_next then error("simulated activity failure", 0) end
    return { ok = true, marker = marker }
  end
end

local direct = dr.activities.run("repair-dropoff", "direct")
check(direct.ok and direct.marker == "direct",
      "direct coordinator-style activity invocation failed")
check(cleanup_count == 0, "successful activity ran emergency cleanup")
check(loaded[1].path == activity_root .. "repair-dropoff.lua"
      and loaded[1].mode == "t",
      "drop-off activity used the wrong lazy-load path")

local direct_pickup = dr.activities.run("repair-pickup", "pickup-direct")
check(direct_pickup.ok and direct_pickup.marker == "pickup-direct",
      "direct pickup activity invocation failed")

local wrapper_chunk, wrapper_error = original_loadfile(
  dr.paths.scripts .. "/repair-dropoff.lua", "t")
check(type(wrapper_chunk) == "function",
      "standalone drop-off wrapper did not compile: "
      .. tostring(wrapper_error))
wrapper_chunk()
check(loaded[3].path == activity_root .. "repair-dropoff.lua",
      "standalone drop-off wrapper did not use the shared activity")

wrapper_chunk, wrapper_error = original_loadfile(
  dr.paths.scripts .. "/repair-pickup.lua", "t")
check(type(wrapper_chunk) == "function",
      "standalone pickup wrapper did not compile: "
      .. tostring(wrapper_error))
wrapper_chunk()
check(loaded[4].path == activity_root .. "repair-pickup.lua",
      "standalone pickup wrapper did not use the shared activity")

fail_next = true
local failed, failure = pcall(dr.activities.run, "repair-dropoff")
check(not failed and string.find(tostring(failure),
      "simulated activity failure", 1, true) ~= nil,
      "activity failure was not propagated")
check(cleanup_count == 1,
      "failed activity did not run its emergency cleanup exactly once")

local known, known_error = pcall(dr.activities.run, "not-an-activity")
check(not known and string.find(tostring(known_error), "unknown activity",
      1, true) ~= nil, "unknown activity was accepted")

loadfile = original_loadfile
print("activity-library-probe: PASS")
