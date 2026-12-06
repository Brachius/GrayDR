-- yiamura-claim -- collect the frosty observer's stored knowledge with
-- OBSERVE MY YIAMURA. Hunt raises the observer; claiming is this step's job
-- alone (Brachius 2026-10-06): run it as a master-train or before/after step once
-- the hunt's skills have drained, never at hunt end.

local context = ... or {}
local STATE_KEY = "ct_yiamura"
-- The observer gathers this long before it deposits (live 2026-08-25).
local OBSERVER_SECONDS = 600

local function load_state()
  local value = dr.vars.get(STATE_KEY)
  return type(value) == "table" and value or {}
end

local state = load_state()
local raised = tonumber(state.last_raised)
if not raised or state.observe_done_for == state.last_raised then
  dr.log("***STATUS*** Yiamura claim: nothing is waiting to be claimed.")
  return { ok = true, status = "complete", claimed = false }
end
if os.time() - raised < OBSERVER_SECONDS then
  dr.log("***STATUS*** Yiamura claim: the observer is still gathering; "
         .. "the claim waits for the next run.")
  return { ok = true, status = "complete", claimed = false }
end
if not dr.items.hands_empty() then
  error("yiamura-claim: OBSERVE MY YIAMURA needs both hands empty", 0)
end

local outcome = dr.activities.run("yiamura", {
  argv = { "observe" }, arguments = "observe",
  coordinator = context.coordinator,
})
if type(outcome) ~= "table" then
  error("yiamura-claim: observe returned " .. tostring(outcome), 0)
end

if outcome.status == "observed" then
  dr.log("***STATUS*** Yiamura claim: observer knowledge claimed.")
  return { ok = true, status = "complete", claimed = true }
end
if outcome.status == "observer_inactive"
    or outcome.status == "no_observer_knowledge" then
  dr.log("***STATUS*** Yiamura claim: the yiamura had no new knowledge.")
  return { ok = true, status = "complete", claimed = false }
end
if outcome.status == "no_claim" then
  -- Empty hands and out of combat, yet only the plain examine answered: the
  -- device holds nothing for this raise. Settle it so later runs do not
  -- resend OBSERVE until the next raise.
  local settled = load_state()
  settled.observe_done_for = settled.last_raised
  local saved, why = dr.vars.set(STATE_KEY, settled)
  if saved ~= true then
    error("yiamura-claim: could not save yiamura state: " .. tostring(why), 0)
  end
  dr.log("***STATUS*** Yiamura claim: the yiamura had nothing to hand over.")
  return { ok = true, status = "complete", claimed = false }
end
if outcome.status == "distracted" then
  error("yiamura-claim: the game says you are too distracted to observe "
        .. "(something is engaged with you)", 0)
end
if outcome.status == "missing_item" then
  error("yiamura-claim: no yiamura found", 0)
end
if outcome.status == "unmatched" then
  -- The match wait runs 15 seconds, so the newest lines are bare prompts
  -- (Alaint 2026-12-05: eight ">" lines and no answer). Scan further back,
  -- keep only lines with text, and print the newest twelve.
  local tail = dr.history({ maximum_lines = 80, patterns = { "[^>\\s]" } })
  local lines = tail and tail.lines or {}
  for index = math.max(1, #lines - 11), #lines do
    dr.log("[yiamura-claim]   " .. tostring(lines[index]))
  end
  error("yiamura-claim: OBSERVE MY YIAMURA answered with unrecognized text "
        .. "(captured above)", 0)
end
error("yiamura-claim: observe ended with " .. tostring(outcome.status), 0)
