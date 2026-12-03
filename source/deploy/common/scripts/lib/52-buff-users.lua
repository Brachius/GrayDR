-- dr.buffs — which buff set a script casts before it works (Brachius
-- 2026-09-30). One place: each Buff set on the Buffs page carries "Cast
-- before", the scripts it is cast for. A script listed on no set never
-- runs the buffs pass and never complains "no set named X".
--
-- Two names keep their old meaning with nothing filled in: the set named
-- `default` is the hunt's (in combat AND the optional pre-hunt walk; not
-- configurable, Lich's rule), and a set named `astrology` is astrology's.
-- The Osrel Meraud sets (create_om, buff_om) are not part of this: the OM
-- activity calls them directly.

dr = dr or {}
dr.buffs = dr.buffs or {}
local buffs = dr.buffs

-- The scripts a set can be cast before (the Studio's "Cast before" list).
buffs.SCRIPTS = {
  "astrology", "utility_train", "ward_train", "aug_train", "sorcery_train",
  "athletics", "outdoorsmanship", "pick", "walkingastro",
  "forge", "smith", "sew", "shape", "carve", "tinker", "enchant", "remedy",
}
local KNOWN = { hunt = true }
for _, script in ipairs(buffs.SCRIPTS) do KNOWN[script] = true end

-- The magic trainers, by skill.
buffs.TRAINER_KEYS = {
  Utility = "utility_train", Warding = "ward_train",
  Augmentation = "aug_train", Sorcery = "sorcery_train",
}

local function configuration()
  if dr.configuration == nil or dr.configuration.buff_configuration == nil then
    return nil
  end
  return select(1, dr.configuration.buff_configuration())
end

-- The set name this script should cast, or nil when nothing lists it.
function buffs.set_for(script)
  if not KNOWN[script] then
    error("dr.buffs.set_for: '" .. tostring(script)
      .. "' is not a script a buff set can be cast before", 2)
  end
  if script == "hunt" then return "default" end
  local config = configuration()
  if type(config) ~= "table" then return nil end
  local found = nil
  for set_name, scripts in pairs(config.cast_before or {}) do
    for _, listed in ipairs(type(scripts) == "table" and scripts or {}) do
      if tostring(listed) == script then
        if found and found ~= set_name then
          error("FATAL: two buff sets are cast before " .. script .. " ('"
            .. found .. "' and '" .. set_name .. "'); keep it on one.", 0)
        end
        found = set_name
      end
    end
  end
  if found then return found end
  if script == "astrology" then
    for set_name in pairs(config.sets or {}) do
      if string.lower(tostring(set_name)) == "astrology" then return set_name end
    end
  end
  return nil
end

-- Runs the buffs activity for this script when a set lists it. Extra
-- words (force, strict) ride along. Nothing listed = { ok = true,
-- status = "off" }.
function buffs.run_for(script, extra)
  local set = buffs.set_for(script)
  if not set then return { ok = true, status = "off", script = script } end
  local argv = { set }
  for _, word in ipairs(extra or {}) do argv[#argv + 1] = word end
  return dr.activities.run("buffs", { argv = argv, coordinator = script })
end
