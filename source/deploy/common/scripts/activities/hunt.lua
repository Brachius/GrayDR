local context = ... or {}
local outcome = dr.combat_hunt.run(context)
if outcome.reason == "handoff" then
  -- The exchange usually happens right here. master-train's own later
  -- checkpoints then find nothing pending and, without this flag, called
  -- it "no handoff was performed" and did not restart the hunt (Jang with
  -- Tirax, 2026-09-30).
  outcome.handoff_performed =
    dr.handoff.checkpoint("after graceful Hunt cleanup") == true
end
return outcome
