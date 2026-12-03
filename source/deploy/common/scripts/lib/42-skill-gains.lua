-- dr.skill_gains: warnings for a skill that is learning poorly.
--
-- The engine records every upward step of a skill's mind state
-- (dr.skills.gains). data/skill-gain-rules.yaml says which skill is watched
-- where, and the gain that counts as too low. A script opens a watch for
-- its context ("hunt"), asks it for warnings as it runs, and prints them.
-- Each rule warns once per watch. Reads only; no command is ever sent.

dr.skill_gains = dr.skill_gains or {}
local M = dr.skill_gains

local override_path = nil
local cache = nil

-- Test seam: point the reader at a fixture file.
function M.set_rules_path(path)
  override_path = path
  cache = nil
end

local function candidates()
  if override_path then return { override_path } end
  local scripts = tostring(dr.paths.scripts)
  return {
    -- The file Brachius edits (<project>/data/...): five levels up from a
    -- package's scripts dir, six from the source tree's.
    scripts .. "/../../../../../data/skill-gain-rules.yaml",
    scripts .. "/../../../../../../data/skill-gain-rules.yaml",
    -- The package copy (game-data/) is the fallback.
    scripts .. "/../game-data/skill-gain-rules.yaml",
  }
end

local function load()
  if cache then return cache end
  local tried = {}
  for _, path in ipairs(candidates()) do
    local data = dr.yaml.load(path)
    if type(data) == "table" then
      if type(data.rules) ~= "table" then
        error("FATAL: " .. path .. " has no rules: block", 0)
      end
      local rules = {}
      for name, raw in pairs(data.rules) do
        if type(raw) ~= "table" or type(raw.skill) ~= "string"
            or raw.skill == "" then
          error("FATAL: " .. path .. " rule '" .. tostring(name)
                .. "' names no skill", 0)
        end
        local floor = tonumber(raw.warn_at_or_below)
        if floor == nil then
          error("FATAL: " .. path .. " rule '" .. tostring(name)
                .. "' has no warn_at_or_below number", 0)
        end
        rules[#rules + 1] = {
          name = tostring(name), skill = raw.skill,
          skill_lower = string.lower(raw.skill),
          during = string.lower(tostring(raw.during or "")),
          floor = floor,
          skip_from = tonumber(raw.skip_from) or 35,
          advice = tostring(raw.advice or ""),
        }
      end
      table.sort(rules, function(a, b) return a.name < b.name end)
      cache = { path = path, rules = rules }
      return cache
    end
    tried[#tried + 1] = path
  end
  error("FATAL: data/skill-gain-rules.yaml was not found (looked in "
        .. table.concat(tried, "; ") .. ")", 0)
end

function M.path()
  return load().path
end

-- The rules watched in one context ("hunt").
function M.rules(during)
  local wanted = string.lower(tostring(during or ""))
  local found = {}
  for _, rule in ipairs(load().rules) do
    if rule.during == wanted then found[#found + 1] = rule end
  end
  return found
end

-- Opens a watch that starts at the gains recorded from now on. An engine
-- without the gain record (an older package) gives an inert watch.
function M.watch(during)
  local watch = { during = during, rules = M.rules(during), warned = {},
                  cursor = 0, live = type(dr.skills.gains) == "function" }
  if watch.live then watch.cursor = dr.skills.gains().serial or 0 end
  return watch
end

-- The warnings that became due since the last call, as finished lines.
function M.check(watch)
  local lines = {}
  if type(watch) ~= "table" or not watch.live or #watch.rules == 0 then
    return lines
  end
  local recorded = dr.skills.gains(watch.cursor)
  watch.cursor = recorded.serial or watch.cursor
  for _, gain in ipairs(recorded.gains or {}) do
    local skill = string.lower(tostring(gain.skill))
    for _, rule in ipairs(watch.rules) do
      if not watch.warned[rule.name] and rule.skill_lower == skill
          and gain.change <= rule.floor and gain.from < rule.skip_from then
        watch.warned[rule.name] = true
        lines[#lines + 1] = "***WARNING*** " .. rule.skill
          .. " gained only " .. tostring(gain.change)
          .. " mind state" .. (gain.change == 1 and "" or "s")
          .. (rule.advice ~= "" and (": " .. rule.advice) or "")
      end
    end
  end
  return lines
end
