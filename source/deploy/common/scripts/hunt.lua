-- hunt: the hunting-buddy runner. hunting-buddy IS hunt (PORT-STATE
-- standing decision): the logic lives in lib/67-combat-hunt.lua with
-- the combat engine held in-process; this mirrors only the .lic entry
-- ($HUNTING_BUDDY = HuntingBuddy.new; $HUNTING_BUDDY.main).
--
-- Lich's hunting-buddy took flex args (suffixes selecting extra
-- "{character}-{suffix}.yaml" hunting files). GrayDR's replacement is the
-- NAMED HUNT (2026-09-08): `.hunt <name>` runs the hunt called <name> in
-- Configuration Studio with that hunt's settings layer active; a bare
-- `.hunt` is the main hunt with the character's settings. master-train
-- does the same for a `hunt <name>` step.

local arguments = type(script_args) == "table" and script_args or {}

if #arguments > 1 then
  error("hunt: give one hunt name (from Configuration Studio) or nothing", 0)
end

local hunt_name = arguments[1]
if hunt_name ~= nil then
  local activated, why = dr.settings.activate_hunt(hunt_name)
  if activated ~= true then
    local hunts = dr.settings.hunts() or {}
    error("hunt: '" .. tostring(hunt_name) .. "' is not one of this "
      .. "character's hunts (" .. tostring(why) .. "); defined hunts: "
      .. (#hunts > 0 and table.concat(hunts, ", ") or "none"), 0)
  end
  dr.log("[hunt] using the settings of hunt '" .. hunt_name .. "'")
end

local ok, result = pcall(dr.combat_hunt.run)
if hunt_name ~= nil then dr.settings.deactivate_hunt() end
if not ok then error(result, 0) end
return result
