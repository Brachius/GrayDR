-- handoff-receive  (Brachius 2026-09-20): Jang's side of .handofftest when
-- his Master Train is NOT running. Started on Jang's session by the
-- giver's script (dr.scripts.start_on); waits for the giver's start
-- notice, does the pass exactly as the Master Train checkpoint would,
-- and ends where he stands. With Master Train running this script is
-- never started (the giver's start_on sees it and sends the notice to
-- it instead); if it is started anyway it does nothing.
local ok = dr.handoff.run_receiver_now()
return { ok = ok == true, status = ok == true and "complete" or "not_needed" }
