FIRST_AID_ONLY = true
local candidates = {
  dr.paths.scripts
    .. "/../../../tests/fixtures/remaining-activities-behavior-probe.lua",
  dr.paths.scripts
    .. "/../../../graydr-engine-lab-source/tests/fixtures/remaining-activities-behavior-probe.lua",
}
for _, path in ipairs(candidates) do
  local chunk = loadfile(path, "t")
  if chunk then return chunk() end
end
error("could not locate the shared First Aid behavior probe", 0)
