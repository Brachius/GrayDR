-- Offline probe for the graceful-restore machinery in lib/56-activities.
-- The harness registers a 'graceful-probe' activity (temp file) that
-- registers one restore handler and one stop handler, then finishes
-- according to _G.__probe_mode: nil = success, 'graceful' = raises the
-- graceful marker, 'error' = raises a plain error.

local support = dr.activity_support

-- 1. Normal completion: neither handler runs.
__probe_mode = nil
__restore_should_fail = nil
__restore_ran = 0
__stop_ran = 0
local result = dr.activities.run("graceful-probe", {})
assert(result.ok == true, "probe activity should succeed")
assert(__restore_ran == 0, "restore handler must not run on success")
assert(__stop_ran == 0, "stop handler must not run on success")

-- 2. Graceful unwind: restore runs, stop handler still runs, and the
--    marker re-raises so the coordinator sees a graceful stop.
__probe_mode = "graceful"
__restore_ran = 0
__stop_ran = 0
local ok, err = pcall(dr.activities.run, "graceful-probe", {})
assert(not ok, "graceful marker must propagate out of run")
assert(support.graceful_stop_error(err),
       "graceful marker must re-raise intact, got: " .. tostring(err))
assert(__restore_ran == 1, "restore handler must run on graceful unwind")
assert(__stop_ran == 1, "stop handler must still run on graceful unwind")

-- 3. Plain error: restore is skipped, stop handler (emergency) runs.
__probe_mode = "error"
__restore_ran = 0
__stop_ran = 0
ok, err = pcall(dr.activities.run, "graceful-probe", {})
assert(not ok, "plain error must propagate")
assert(string.find(tostring(err), "plain failure", 1, true),
       "plain error text must survive, got: " .. tostring(err))
assert(__restore_ran == 0, "restore handler must NOT run on plain errors")
assert(__stop_ran == 1, "stop handler must run on plain errors")

-- 4. A failing restore replaces the marker with a LOUD real error that
--    graceful_stop_error must NOT classify as a clean graceful stop.
__probe_mode = "graceful"
__restore_should_fail = true
__restore_ran = 0
__stop_ran = 0
ok, err = pcall(dr.activities.run, "graceful-probe", {})
assert(not ok, "failing restore must raise")
assert(string.find(tostring(err), "graceful restore failed", 1, true),
       "failure must name the restore, got: " .. tostring(err))
assert(not support.graceful_stop_error(err),
       "a failed restore must NOT read as a clean graceful stop: "
       .. tostring(err))
assert(__stop_ran == 1, "stop handler must still run when restore fails")

-- 5. Handlers are scoped per run: a fresh run after all of the above
--    starts with empty stacks (no leakage across invocations).
__probe_mode = nil
__restore_should_fail = nil
__restore_ran = 0
__stop_ran = 0
result = dr.activities.run("graceful-probe", {})
assert(result.ok == true, "probe activity should succeed after unwinds")
assert(__restore_ran == 0 and __stop_ran == 0,
       "no handler leakage across runs")

-- 6. dr.activities.main (standalone wrappers, Brachius 2026-09-23): a graceful
--    unwind is a clean finish for the script that IS the activity; a plain
--    error still fails; a bad outcome still fails.
__probe_mode = "graceful"
__restore_should_fail = nil
__restore_ran = 0
__stop_ran = 0
result = dr.activities.main("graceful-probe", {})
assert(type(result) == "table" and result.ok == true and result.status == "graceful_stop",
       "main must turn the graceful marker into a clean finish")
assert(__restore_ran == 1 and __stop_ran == 1, "main still runs the unwind handlers")
__probe_mode = "error"
ok, err = pcall(dr.activities.main, "graceful-probe", {})
assert(not ok and string.find(tostring(err), "plain failure", 1, true),
       "main must keep a plain error loud, got: " .. tostring(err))
__probe_mode = nil
result = dr.activities.main("graceful-probe", {})
assert(result.ok == true, "main returns the activity outcome on success")

return true
