-- Lazy data loading (RAM pass, 2026-08-31). The big generated data
-- tables (spells, combat, crafting, hunting) used to load eagerly into
-- EVERY script actor — the afk watchdog carried the whole spell table
-- it never reads. Each table is now a proxy that materializes itself on
-- FIRST ACCESS by running the real data chunk from lib/data/ (which the
-- engine's library scan deliberately does not auto-load).
--
-- Safety contract: nothing is ever missing — any field read triggers a
-- one-time load (a few ms) and then behaves exactly as the eager table
-- did. The proxy keeps its table IDENTITY (libraries capture these
-- globals into locals at load time: 45-spells, 61-crafting), so the
-- payload is merged into the proxy, never swapped behind it.
--
-- Known limitation, deliberate: direct pairs()/# on the TOP-LEVEL
-- global before any field access sees an empty table (Lua 5.4 has no
-- __pairs). No caller does that today — every consumer reads a named
-- field first. Read a field before iterating the root, always.

dr = dr or {}
dr.lazy_data = dr.lazy_data or {}

local registry = {}

function dr.lazy_data.install(global_name, relative_path)
  local proxy = {}
  local entry = { loaded = false, path = relative_path }
  registry[global_name] = entry
  local function materialize()
    if entry.loaded then return end
    entry.loaded = true
    setmetatable(proxy, nil)
    local path = dr.paths.scripts .. "/" .. relative_path
    local chunk = assert(loadfile(path, "t"))
    chunk()
    -- Replacement-style data files (`name = {...}`) leave a fresh table
    -- in the global; merge it into the proxy so captured locals see it.
    local real = _G[global_name]
    if type(real) == "table" and real ~= proxy then
      for key, value in pairs(real) do proxy[key] = value end
    end
    _G[global_name] = proxy
  end
  setmetatable(proxy, {
    __index = function(_, key)
      materialize()
      return proxy[key]
    end,
  })
  _G[global_name] = proxy
  return proxy
end

-- Diagnostic: which tables have materialized in this actor (.memory
-- companions and the offline probe read this).
function dr.lazy_data.status()
  local report = {}
  for name, entry in pairs(registry) do
    report[name] = entry.loaded
  end
  return report
end
