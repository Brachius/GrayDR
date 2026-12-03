-- Offline probe for lib/01-lazy-data.lua (RAM pass, 2026-08-31).
-- Runs after the full library stack has loaded, exactly like a real
-- script actor starting up.

-- 1. THE core assertion: loading every library must not materialize
--    any lazy table. If a library starts reading data at load time
--    again, this names the table that regressed.
local status = dr.lazy_data.status()
for _, name in ipairs({ "dr_combat_data", "dr_crafting_data", "dr_hunting_data" }) do
  assert(status[name] == false,
         name .. " materialized during library load — laziness defeated")
end

local before_kb = collectgarbage("count")

-- 2. First access materializes, transparently, with correct content.
-- (Spell facts left the lazy tables on 2026-09-17: the registry file
-- data/spell-messages.yaml is read by dr.spells on first use instead.)
assert(type(dr_combat_data.constructs) == "table"
       and #dr_combat_data.constructs > 0,
       "combat constructs missing after materialize")
assert(type(dr_crafting_data.tailoring) == "table",
       "crafting tailoring facts missing after materialize")
assert(type(dr_hunting_data.hunting_zones) == "table",
       "hunting zones missing after materialize")

-- 3. Status flips; the spell registry reads on first use as well.
status = dr.lazy_data.status()
assert(status.dr_hunting_data == true, "status did not record materialize")
local info = dr.spells.info("Ethereal Shield")
assert(type(info) == "table" and info.abbrev == "ES",
       "dr.spells.info did not read the spell registry")

-- 4. The deferral is real memory, not bookkeeping: materializing the
--    three tables must grow the heap substantially (they are ~125KB of
--    source; anything under 60KB means the tables were already loaded).
collectgarbage("collect")
local after_kb = collectgarbage("count")
assert(after_kb - before_kb > 60,
       string.format("expected the three tables to add real heap; got %.0f KB",
                     after_kb - before_kb))

return true
