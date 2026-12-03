-- Offline end-to-end Tarantula flow probe. Shared libraries are already
-- loaded; replace the session APIs with deterministic fakes before invoking
-- their public behavior. No game connection or command is used.

local fake_now = 1000
os.time = function() return fake_now end

local saved_state = {}
dr.vars.get = function(_) return saved_state end
dr.vars.set = function(_, value)
  saved_state = value or {}
  return true
end

local skills = {
  Athletics = {rank = 600, percent = 0, mindstate = 34},
  Performance = {rank = 600, percent = 0, mindstate = 34},
  Arcana = {rank = 600, percent = 0, mindstate = 20},
  ["Shield Usage"] = {rank = 600, percent = 0, mindstate = 28},
}
dr.skills.get = function(name)
  local value = skills[name]
  if not value then return nil, "not_found" end
  return {
    rank = value.rank, percent = value.percent, mindstate = value.mindstate,
  }
end
dr.skills.ensure = function() return true end

local responses = {}
local commands = {}
local waits = {}

local function enqueue(command, response, effect)
  responses[#responses + 1] = {
    command = command, response = response, effect = effect,
  }
end

dr.wait_roundtime = function() end
dr.wait_ms = function(milliseconds) waits[#waits + 1] = milliseconds end
dr.command = function(command, _, _)
  commands[#commands + 1] = command
  local next_response = table.remove(responses, 1)
  assert(next_response, "unexpected command: " .. command)
  assert(next_response.command == command,
         "expected command '" .. next_response.command .. "', got '" .. command .. "'")
  if next_response.effect then next_response.effect() end
  return next_response.response
end

local function matched(index, text, capture)
  local captures = {text}
  if capture then captures[2] = tostring(capture) end
  return {
    reason = "match", pattern_index = index, match = text,
    captures = captures,
  }
end

local function prompt()
  return {reason = "prompt", match = "", captures = {}}
end

-- Fixed workflow: Athletics succeeds and only then requests retraining.
enqueue("turn my harvester spider to Athletics",
        matched(1, "your changes snap into place"))
enqueue("rub my harvester spider",
        matched(1, "The harvester spider comes alive in your hand."))
enqueue("skill athletics", prompt(), function() skills.Athletics.mindstate = 0 end)
local athletics = dr.tarantula.run_workflow("athletics", {
  noun = "harvester spider",
})
assert(athletics.ok and athletics.status == "success")
assert(athletics.retrain == true)
assert(athletics.mindstate_before == 34 and athletics.mindstate_after == 0)
assert(athletics.refreshed == true)
assert(saved_state.last_use_epoch == fake_now)
assert(saved_state.last_skillset == "Survival")

-- Same-skillset refusal reconciles the item and never requests retraining.
enqueue("turn my harvester spider to Performance",
        matched(2, "[You need to vary which skillset you sacrifice.]"))
enqueue("study my harvester spider",
        matched(1, "The spider holds knowledge of Lore techniques.", "Lore"))
local performance = dr.tarantula.run_workflow("performance", {
  noun = "harvester spider",
})
assert(not performance.ok and performance.status == "same_skillset")
assert(performance.retrain == false)
assert(saved_state.last_skillset == "Lore")

-- Server cooldown estimate preserves the established +40 second adjustment.
enqueue("turn my harvester spider to Arcana",
        matched(1, "your changes snap into place"))
enqueue("rub my harvester spider",
        matched(2, "7 roisaen to generate enough venom", 7))
local ward = dr.tarantula.run_workflow("ward-train", {
  noun = "harvester spider",
})
assert(not ward.ok and ward.status == "cooldown")
assert(ward.retrain == false and ward.minutes_remaining == 7)
assert(saved_state.last_use_epoch == 860)

-- No-experience is nonfatal and refreshes the cached skill reading.
enqueue("turn my harvester spider to Arcana",
        matched(1, "your changes snap into place"))
enqueue("rub my harvester spider",
        matched(3, "But you currently aren't learning any Arcana."))
enqueue("skill arcana", prompt(), function() skills.Arcana.mindstate = 0 end)
local empty = dr.tarantula.sacrifice("Arcana", {
  noun = "harvester spider",
})
assert(not empty.ok and empty.status == "no_experience")
assert(empty.mindstate_after == 0)

-- A roundtime rebuff loses the command; the helper waits and resends it.
skills.Arcana.mindstate = 20
enqueue("turn my harvester spider to Arcana",
        matched(6, "...wait 1 seconds", 1))
enqueue("turn my harvester spider to Arcana",
        matched(1, "your changes snap into place"))
enqueue("rub my harvester spider",
        matched(2, "3 roisaen to generate enough venom", 3))
local retry = dr.tarantula.sacrifice("Arcana", {
  noun = "harvester spider",
})
assert(retry.status == "cooldown" and retry.minutes_remaining == 3)
local saw_rebuff_wait = false
for _, milliseconds in ipairs(waits) do
  if milliseconds == 2000 then saw_rebuff_wait = true end
end
assert(saw_rebuff_wait)

-- Ambient hunting: request an interrupt at a safe point, execute the exact
-- selected plan inline, and resume the same actor task.
saved_state = {last_use_epoch = 0, last_skillset = "Lore"}
local task_state = "running"
local interrupt_reason
local resumed = false
dr.task.current = function()
  return {task_id = 12, state = task_state, after_interrupt = "resume"}
end
dr.task.request_interrupt = function(task_id, reason)
  assert(task_id == 12)
  task_state = "interrupt_requested"
  interrupt_reason = reason
end
dr.task.checkpoint = function(task_id, name)
  assert(task_id == 12 and name == "between-attacks")
  task_state = "paused"
  return {
    reason = "interrupted", interrupt_reason = interrupt_reason,
    after_interrupt = "resume", state = "paused",
  }
end
dr.task.resume = function(task_id)
  assert(task_id == 12)
  task_state = "running"
  resumed = true
end

enqueue("turn my harvester spider to Shield Usage",
        matched(1, "your changes snap into place"))
enqueue("rub my harvester spider",
        matched(1, "The harvester spider comes alive in your hand."))
enqueue("skill shield usage", prompt(),
        function() skills["Shield Usage"].mindstate = 0 end)
local ambient = dr.ambient.checkpoint(12, "between-attacks", {
  safe = true,
  mode = "combat",
  tarantula = {
    enabled = true,
    noun = "harvester spider",
    skillsets = {Armor = {combat = {"Shield Usage"}}},
    skip_alternate = true,
  },
})
assert(ambient.handled and ambient.result.ok)
assert(ambient.plan.skill == "Shield Usage")
assert(interrupt_reason == "ambient:tarantula")
assert(resumed and task_state == "running")

assert(#responses == 0, "unused fake responses remain")
dr.log("tarantula-flow-probe: PASS", #commands, "commands")
