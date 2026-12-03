-- Standalone entry point. Master-train calls the same activity directly.
--   .buffs             cast the "default" set
--   .buffs SET         cast the named set (see lib/50-buff-sets.lua)
--   .buffs list        show this character's sets
--   .buffs [SET] force recast everything even if active
--   .buffs [SET] strict keep going until every buff sticks
--   .buffs set=NAME    list spells in one set
-- Buff sets live in lib/50-buff-sets.lua — edit, then just re-run.

return dr.activities.main("buffs", script_args)
