-- Test shim (2026-10-14): scripts read dr.field("room") etc.; when this
-- probe fakes dr.state, dr.field answers from the fake.
do
  local native_state, native_field = dr.state, dr.field
  dr.field = function(path)
    if dr.state == native_state then return native_field(path) end
    local value, rest = dr.state(), tostring(path)
    while value ~= nil and rest ~= "" do
      if type(value) ~= "table" then return nil end
      local dot = string.find(rest, ".", 1, true)
      local key = dot and string.sub(rest, 1, dot - 1) or rest
      rest = dot and string.sub(rest, dot + 1) or ""
      value = value[key]
    end
    return value
  end
end
local state = {}
local logs = {}
local responses = {}

dr.vars.get = function(key)
  assert(key == "ct_yiamura")
  return state
end
dr.vars.set = function(key, value)
  assert(key == "ct_yiamura")
  state = value
  return true
end
dr.state = function() return { room={ number=2114257 } } end
dr.log = function(message) logs[#logs + 1] = tostring(message) end
local last_patterns = {}
dr.activity_support.command = function(command, patterns)
  last_patterns = patterns
  local response = table.remove(responses, 1)
  assert(response, "unexpected command: " .. command)
  assert(response.command == command, command)
  assert(#patterns == response.patterns, command .. " pattern count")
  if response.timeout then return { reason="timeout" } end
  return { reason="match", pattern_index=response.index,
           match=response.match or "matched" }
end
local history_lines = {}
local history_options = nil
dr.history = function(options)
  history_options = options
  return { reason="complete", lines=history_lines }
end

local function enqueue(command, patterns, index, match)
  responses[#responses + 1] = {
    command=command, patterns=patterns, index=index, match=match,
  }
end

local function enqueue_timeout(command, patterns)
  responses[#responses + 1] = {
    command=command, patterns=patterns, timeout=true,
  }
end

local function run(option)
  local path = dr.paths.scripts .. "/activities/yiamura.lua"
  local chunk = assert(loadfile(path, "t"))
  local argv = option and { option } or {}
  return chunk({ argv=argv, arguments=option or "" })
end

-- RAISE records the exact game-room number and activation time.
enqueue("raise my yiamura", 3, 2, "The air takes on a noticeable chill")
local before = os.time()
local result = run("raise")
assert(result.ok and result.status == "raised" and result.room == 2114257)
assert(state.last_raised >= before and state.last_raised <= os.time())
assert(state.last_raised_room_id == 2114257)
local first_raise = state.last_raised

-- An already-active observer is normal and must not rewrite the timestamp.
enqueue("raise my yiamura", 3, 1, "but nothing happens")
result = run("raise")
assert(result.ok and result.status == "already_raised")
assert(state.last_raised == first_raise)

-- Successful POINT and its cooldown response both maintain Lich-compatible
-- last_pointed state.  Lich deliberately treats the game's ET label as -0500.
enqueue("point my yiamura", 3, 1, "You grab the yiamura and direct it")
result = run("point")
assert(result.ok and result.status == "pointed")
assert(state.last_pointed >= before and state.last_pointed <= os.time())

enqueue("point my yiamura", 3, 2,
  "You cannot use POINT until Tue Aug 25 18:00:00 ET 2026")
result = run("point")
assert(result.ok and result.status == "point_cooldown")
local next_utc = os.date("!%Y-%m-%dT%H:%M:%SZ", result.next_available)
local pointed_utc = os.date("!%Y-%m-%dT%H:%M:%SZ", state.last_pointed)
assert(next_utc == "2026-08-25T23:00:00Z", tostring(next_utc))
assert(pointed_utc == "2026-08-25T21:00:00Z", tostring(pointed_utc))

-- Empty observer/harvester pools are normal outcomes; successful claims are
-- the only paths that record OBSERVE/INVOKE timestamps.
enqueue("observe my yiamura", 6, 2,
  "but fail to glean any new knowledge from it")
result = run("observe")
assert(result.ok and result.status == "no_observer_knowledge")
assert(state.last_observed == nil)
assert(state.observe_done_for == state.last_raised)

enqueue("observe my yiamura", 6, 3,
  "Very quickly, your head reels as knowledge fills your mind")
result = run("observe")
assert(result.ok and result.status == "observed")
assert(state.last_observed ~= nil)
assert(state.observe_done_for == state.last_raised)

-- The head word follows the amount claimed (Alaint 2026-12-05: "aches" for
-- 18 skills, "spins" for 7, which stopped master-train). Every head word
-- is the claim; the plain examine and empty answers are not.
local claim_pattern = last_patterns[3]
for _, word in ipairs({ "reels", "aches", "spins", "throbs" }) do
  assert(dr.match(claim_pattern, "You stare at your coralite yiamura.  "
    .. "Very quickly, your head " .. word .. " as knowledge fills your mind!"),
    "claim wording with '" .. word .. "'")
end
assert(not dr.match(claim_pattern,
  "You observe a gold-speckled coralite yiamura with fascination."))
assert(not dr.match(claim_pattern,
  "You stare at your yiamura, but fail to glean any new knowledge from it."))

enqueue("invoke my yiamura", 3, 1, "but otherwise fails to respond")
result = run("invoke")
assert(result.ok and result.status == "no_harvester_knowledge")
assert(state.last_invoked == nil)

enqueue("invoke my yiamura", 3, 2, "As you make contact with a harvester")
result = run("invoke")
assert(result.ok and result.status == "invoked")
assert(state.last_invoked ~= nil)

-- Status is read-only. RESET clears only the native persistent tracking.
logs = {}
result = run(nil)
assert(result.ok and result.status == "status" and #logs == 6)
local raised = state.last_raised
result = run("reset")
assert(result.ok and result.status == "reset" and next(state) == nil)
assert(raised ~= nil)

-- Missing-item and invalid-option paths fail closed.
enqueue("invoke my yiamura", 3, 3, "What were you referring to?")
result = run("invoke")
assert(not result.ok and result.status == "missing_item")
local ok = pcall(run, "whistle")
assert(not ok)

-- Hunt's checkpoint plugin owns the lifecycle; its pure decision function
-- sequences hold -> observe -> wait -> raise.
local decide = dr.combat_hunt.yiamura_decision
assert(decide({}, false, 1000) == "raise")
assert(decide({ last_raised = 900 }, false, 1000) == "hold")
assert(decide({ last_raised = 900 }, true, 1000) == "observe")
assert(decide({ last_raised = 300 }, false, 1000) == "observe")
assert(decide({ last_raised = 300, observe_done_for = 300 }, false, 1000)
  == "wait")
assert(decide({ last_raised = 300, observe_done_for = 300 }, false, 7501)
  == "raise")

-- "Already raised" with no usable record adopts the moment and room so the
-- lifecycle stops re-raising and still claims the stored knowledge later.
state = {}
enqueue("raise my yiamura", 3, 1, "but nothing happens")
result = run("raise")
assert(result.ok and result.status == "already_raised")
assert(state.last_raised ~= nil and state.last_raised_room_id == 2114257)
assert(decide(state, false, state.last_raised + 1) == "hold")

-- A stale record (the game disagrees with it) is adopted the same way.
state = { last_raised = os.time() - 4000, last_raised_room_id = 1 }
enqueue("raise my yiamura", 3, 1, "but nothing happens")
result = run("raise")
assert(result.ok and result.status == "already_raised")
assert(os.time() - state.last_raised <= 5)
assert(state.last_raised_room_id == 2114257)

-- Combat blocks OBSERVE; the distracted refusal defers without settling.
local settled = state.observe_done_for
enqueue("observe my yiamura", 6, 5,
  "You are a bit too distracted to be observing something.")
result = run("observe")
assert(result.ok and result.status == "distracted")
assert(state.observe_done_for == settled)

-- The plain examine response means nothing was claimable; it defers too.
enqueue("observe my yiamura", 6, 6,
  "You observe a gold-speckled coralite yiamura with fascination.")
result = run("observe")
assert(result.ok and result.status == "no_claim")
assert(state.observe_done_for == settled)

-- Unknown wording reports instead of erroring so callers can capture it.
enqueue_timeout("observe my yiamura", 6)
result = run("observe")
assert(not result.ok and result.status == "unmatched")

-- A refusal carrying the game's own schedule is a cooldown, not an
-- observer: the exact time is stored and no phantom observer is adopted.
state = {}
history_lines = { "[You cannot use RAISE until Tue Aug 25 23:01:13 ET 2026.]" }
enqueue("raise my yiamura", 3, 1, "but nothing happens")
result = run("raise")
assert(result.ok and result.status == "raise_cooldown")
assert(state.last_raised == nil)
local until_utc = os.date("!%Y-%m-%dT%H:%M:%SZ", state.raise_available)
assert(until_utc == "2026-08-26T04:01:13Z", tostring(until_utc))
assert(decide(state, false, state.raise_available - 1) == "wait")
assert(decide(state, false, state.raise_available + 1) == "raise")
history_lines = {}

-- yiamura-claim owns OBSERVE (hunt never claims). It sends only when a raise
-- is unclaimed and the observer's ten minutes are over, with empty hands.
dr.activities.register("yiamura", { file = "yiamura.lua" })
dr.activities.register("yiamura-claim", { file = "yiamura-claim.lua" })
local hands_empty = true
dr.items.hands_empty = function() return hands_empty end
local function claim()
  return dr.activities.run("yiamura-claim", { argv = {}, arguments = "" })
end

state = {}
result = claim()
assert(result.ok and result.status == "complete" and result.claimed == false)
state = { last_raised = os.time() - 60 }
result = claim()
assert(result.ok and result.claimed == false)

state = { last_raised = os.time() - 700 }
hands_empty = false
assert(not pcall(claim))
hands_empty = true
enqueue("observe my yiamura", 6, 3,
  "Very quickly, your head reels as knowledge fills your mind")
result = claim()
assert(result.ok and result.status == "complete" and result.claimed == true)
assert(state.observe_done_for == state.last_raised)
result = claim()
assert(result.ok and result.claimed == false)

-- The plain examine answer with empty hands settles the raise, so later
-- runs do not resend OBSERVE.
state = { last_raised = os.time() - 700 }
enqueue("observe my yiamura", 6, 6,
  "You observe a gold-speckled coralite yiamura with fascination.")
result = claim()
assert(result.ok and result.claimed == false)
assert(state.observe_done_for == state.last_raised)
result = claim()
assert(result.ok and result.claimed == false)

-- Engaged (distracted) and an unknown answer are loud stops.
state = { last_raised = os.time() - 700 }
enqueue("observe my yiamura", 6, 5,
  "You are a bit too distracted to be observing something.")
assert(not pcall(claim))
-- The unknown-answer stop prints the game's text, not the bare prompts the
-- 15-second wait leaves newest (Alaint 2026-12-05 printed eight ">").
logs = {}
history_lines = { "You stare at your yiamura.  Something new happens!",
                  "Roundtime: 2 sec." }
enqueue_timeout("observe my yiamura", 6)
assert(not pcall(claim))
assert(history_options and history_options.maximum_lines >= 40)
local prompt_filter = history_options.patterns[1]
assert(not dr.match(prompt_filter, ">") and not dr.match(prompt_filter, "  > "))
assert(dr.match(prompt_filter, "Roundtime: 2 sec."))
local printed = table.concat(logs, "\n")
assert(string.find(printed, "Something new happens!", 1, true), printed)
history_lines = {}
assert(#responses == 0)

-- Persistence failure is never reported as a successful game activation.
dr.vars.set = function() return false, "fixture write failure" end
enqueue("raise my yiamura", 3, 2, "The air takes on a noticeable chill")
ok = pcall(run, "raise")
assert(not ok)

dr.log("yiamura-behavior-probe: ok")
