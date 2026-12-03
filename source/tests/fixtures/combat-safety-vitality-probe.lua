-- SafetyProcess vitality stop (Brachius 2026-09-22, after Matza died with both
-- safeguards down): under "Stop hunting below vitality" the hunt LEAVES -
-- retreat before anything else, skip the last kill, name the reason for
-- Master Train, then the normal stop. The stun exit is gone.
local processes = dr.combat_processes
local equipment = dr.equipment

local settings = {}
dr.settings.get = function(id) return settings[id] end
dr.character = function() return "Matza" end
local vitals = { health = 100, concentration = 100 }
dr.vital = function(id) return vitals[id] end
dr.status = function(name)
  if name == "IconSTANDING" then return "y" end
  return "n"
end

local retreats = 0
equipment.retreat = function() retreats = retreats + 1 end
local stop_reason, hunt_stops, combat_stops = nil, 0, 0
processes.safety.stop_hunting = function() hunt_stops = hunt_stops + 1 end
processes.safety.stop_hunting_for = function(reason) stop_reason = reason end
processes.safety.stop_combat = function() combat_stops = combat_stops + 1 end

local function new_safety(threshold)
  local safety = setmetatable({ stop_hunting_below_vitality = threshold },
    processes.SafetyProcess)
  -- The tail of execute() (item recovery, tending, mitigation, danger) is
  -- not under test here.
  safety.check_item_recovery = function() end
  safety.tend_lodged = function() end
  safety.tend_parasite = function() end
  safety.active_mitigation = function() end
  safety.in_danger = function(_, danger) return danger end
  return safety
end

assert(processes.SafetyProcess.stunned_at_low_health == nil,
       "the stun exit must be gone")

-- A. Under the threshold: retreat, skip the last kill, reason, both stops.
local state = dr.combat_state.new()
vitals.health = 35
local safety = new_safety(40)
safety:execute(state)
assert(retreats == 1, "expected one retreat, got " .. retreats)
assert(state.skip_last_kill == true, "the last kill must be skipped")
assert(stop_reason == "low_vitality", "reason: " .. tostring(stop_reason))
assert(hunt_stops == 1 and combat_stops == 1,
       "expected one hunt stop and one combat stop")

-- Once the trainer is winding down the pass must not fire again.
state.clean_up_step = "clear_magic"
safety:execute(state)
assert(retreats == 1 and hunt_stops == 1 and combat_stops == 1,
       "the stop fired again during cleanup")

-- B. Above the threshold: nothing.
retreats, hunt_stops, combat_stops, stop_reason = 0, 0, 0, nil
state = dr.combat_state.new()
vitals.health = 45
new_safety(40):execute(state)
assert(retreats == 0 and hunt_stops == 0 and combat_stops == 0
       and stop_reason == nil and state.skip_last_kill ~= true,
       "the stop fired above the threshold")

-- C. Threshold 0 = off, even near death.
state = dr.combat_state.new()
vitals.health = 5
new_safety(0):execute(state)
assert(retreats == 0 and hunt_stops == 0 and combat_stops == 0,
       "the stop fired with the threshold off")

-- D. Master Train knows the reason (a hunt result can be configured for it).
local reasons = dr.master_train and dr.master_train.hunt_result_reasons
  and dr.master_train.hunt_result_reasons() or nil
if reasons then
  assert(reasons.low_vitality == true, "master-train must accept low_vitality")
end

-- E. Order guard on lib/67: a local function used above its definition is
--    nil at call time (hold_hunt_lease, live 2026-09-22, broke every hunt).
do
  local handle = assert(io.open(dr.paths.scripts .. "/lib/67-combat-hunt.lua", "r"))
  local text = handle:read("*a"); handle:close()
  local lines = {}
  local from = 1
  while true do
    local cut = string.find(text, "\n", from, true)
    if not cut then lines[#lines + 1] = string.sub(text, from); break end
    lines[#lines + 1] = string.sub(text, from, cut - 1)
    from = cut + 1
  end
  local defined_at = {}
  for number, line in ipairs(lines) do
    local name = dr.captures("^local function ([A-Za-z0-9_]+)\\(", line)
    if name then defined_at[name[2]] = number end
  end
  for name, definition in pairs(defined_at) do
    for number = 1, definition - 1 do
      local line = lines[number]
      if not dr.match("^\\s*--", line)
          and dr.match("(?<![A-Za-z0-9_.:])" .. name .. "\\(", line) then
        error("lib/67: " .. name .. " is called on line " .. number
          .. " but defined on line " .. definition, 0)
      end
    end
  end
end
print("combat-safety-vitality-probe: ok")
