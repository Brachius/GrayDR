-- dr.skill_names: the game's skill names, read from data/skills.yaml.
--
-- One list for every script that has to decide whether a configured name
-- is a skill (the configuration check, the Tarantula cutoff, ...). The
-- file is Brachius's to edit; a missing file is a loud stop naming it. Read
-- once per script start (libraries reload on every start).

dr.skill_names = dr.skill_names or {}
local M = dr.skill_names

local override_path = nil
local cache = nil

-- Test seam: point the reader at a fixture file.
function M.set_registry_path(path)
  override_path = path
  cache = nil
end

local function candidates()
  if override_path then return { override_path } end
  local scripts = tostring(dr.paths.scripts)
  return {
    -- The file Brachius edits (<project>/data/...): five levels up from a
    -- package's scripts dir, six from the source tree's.
    scripts .. "/../../../../../data/skills.yaml",
    scripts .. "/../../../../../../data/skills.yaml",
    -- The package copy (game-data/) is the fallback.
    scripts .. "/../game-data/skills.yaml",
  }
end

local function trim(text)
  text = tostring(text or "")
  local first, last = 1, #text
  while first <= last and string.byte(text, first) <= 32 do first = first + 1 end
  while last >= first and string.byte(text, last) <= 32 do last = last - 1 end
  return string.sub(text, first, last)
end

local function load()
  if cache then return cache end
  local tried = {}
  for _, path in ipairs(candidates()) do
    local data = dr.yaml.load(path)
    if type(data) == "table" then
      local sets = data.skillsets
      if type(sets) ~= "table" then
        error("FATAL: " .. path .. " has no skillsets: block", 0)
      end
      local registry = {
        path = path, sets = {}, by_name = {}, by_lower = {}, list = {},
        weapon_trained = {},
      }
      for set_name, names in pairs(sets) do
        registry.sets[set_name] = {}
        for _, raw in ipairs(type(names) == "table" and names or {}) do
          local name = trim(raw)
          if name ~= "" then
            registry.sets[set_name][#registry.sets[set_name] + 1] = name
            registry.by_name[name] = set_name
            registry.by_lower[string.lower(name)] = name
            registry.list[#registry.list + 1] = name
          end
        end
      end
      table.sort(registry.list)
      for _, raw in ipairs(type(data.trained_with_weapons) == "table"
                           and data.trained_with_weapons or {}) do
        registry.weapon_trained[trim(raw)] = true
      end
      if #registry.list == 0 then
        error("FATAL: " .. path .. " lists no skills", 0)
      end
      cache = registry
      return registry
    end
    tried[#tried + 1] = path
  end
  error("FATAL: data/skills.yaml was not found (looked in "
        .. table.concat(tried, "; ") .. ")", 0)
end

-- Every skill name, sorted.
function M.all()
  return load().list
end

-- The skillset ("Armor", "Weapon", "Magic", "Survival", "Lore") of an
-- exactly written name, or nil.
function M.skillset(name)
  if type(name) ~= "string" then return nil end
  return load().by_name[name]
end

function M.is_skill(name)
  return M.skillset(name) ~= nil
end

-- The exact spelling for a name written with the wrong capitals or stray
-- spaces ("evasion" -> "Evasion"), or nil when no skill matches at all.
function M.canonical(name)
  if type(name) ~= "string" then return nil end
  local registry = load()
  local exact = trim(name)
  if registry.by_name[exact] then return exact end
  return registry.by_lower[string.lower(exact)]
end

function M.in_set(name, set_name)
  return M.skillset(name) == set_name
end

-- True for a skill trained by swinging or firing a weapon (needs a Weapon
-- training entry to be trainable by the hunt).
function M.trained_with_weapon(name)
  if type(name) ~= "string" then return false end
  return load().weapon_trained[name] == true
end

function M.path()
  return load().path
end
