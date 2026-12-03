-- .handofftest [pouches] [scrolls] [boxes]  (Brachius 2026-09-20)
--
-- A REAL handoff with Jang, on demand, from an idle giver: full pouches
-- from the configured container, the scroll chest for Tirax, the boxes
-- for Braxa, exactly as Master Train's own handoff does it. The words
-- limit it to those kinds; no words means all three. A kind with nothing
-- on hand still goes through every motion. Jang running Master Train
-- does his side at his next safe boundary and carries on; an idle Jang
-- gets his receiver script started for him and ends where he stands.
-- Tirax sorts the scrolls he received afterwards (scroll-manage).
-- Never an empty pouch: that is `.master-train handoff-test`.
local arguments = type(script_args) == "table" and script_args or {}
if arguments[1] and string.lower(tostring(arguments[1])) == "help" then
  dr.log(".handofftest [pouches] [scrolls] [boxes]  - a real handoff with"
    .. " Jang limited to those kinds (none = all three)")
  return { ok = true, status = "help" }
end
local ok = dr.handoff.run_test(arguments)
return { ok = ok == true, status = ok == true and "complete" or "failed" }
