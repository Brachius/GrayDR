local expected = {
  "athletics", "burgle", "performance", "pouch-appraisal",
  "pick", "sell-loot", "trader-perc",
}

for _, name in ipairs(expected) do
  assert(dr.activities.exists(name), "missing activity registration: " .. name)
  local path = dr.paths.scripts .. "/activities/" .. name .. ".lua"
  local chunk, why = loadfile(path, "t")
  assert(chunk, "activity did not compile: " .. name .. ": " .. tostring(why))

  local wrapper, wrapper_why = loadfile(dr.paths.scripts .. "/" .. name .. ".lua", "t")
  assert(wrapper, "wrapper did not compile: " .. name .. ": "
                  .. tostring(wrapper_why))
end

local f2p, f2p_why = loadfile(
  dr.paths.scripts .. "/activities/sell-loot-f2p.lua", "t")
assert(f2p, "F2P sell-loot support did not compile: " .. tostring(f2p_why))

dr.log("activities-six-probe: ok")
