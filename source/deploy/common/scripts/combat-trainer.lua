-- combat-trainer: the standalone combat-trainer runner. Thin by design
-- (PORT-STATE standing decision) — the logic lives in the numbered
-- combat libraries (62-66); this mirrors only the .lic entry
-- (arg_definitions 4769-4777 + the 6677-6678 construction/start).
-- The args parser is engine.parse_script_args (shared with hunt).
--
-- Args: debug | construct | undead | innocence | d<N> (dance threshold)
--       | r<N> (retreat threshold)

local arguments = type(script_args) == "table" and script_args or {}

dr.combat_engine.run(dr.combat_engine.parse_script_args(arguments))
