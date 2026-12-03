-- Native redesign of the same single-authority workflow.
-- Mailbox flags remain local to the coordinator. dr.task only makes the
-- current training activity's safe interruption contract explicit.

local M = {}

local function log(api, text)
  if api.log then api.log(text) end
end

local function cleanup_once(api, ops)
  local ok, problem = pcall(ops.cleanup)
  if not ok then log(api, "HANDOFF CLEANUP ERROR: " .. tostring(problem)) end
  ok, problem = pcall(ops.return_to_origin)
  if not ok then log(api, "HANDOFF RETURN ERROR: " .. tostring(problem)) end
end

function M.new(config, ops, api)
  api = api or dr
  local participants = assert(config.participants, "participants are required")
  local flags = {}
  for _, character in ipairs(participants) do
    flags[character] = { start = false, ready = false }
  end

  local coordinator = {}

  function coordinator:observe(notice)
    if not notice or notice.reason ~= "message" then return false end
    local source = notice.source_owner and notice.source_owner.character_id
    local state = source and flags[source]
    if not state then return false end
    if notice.text == "handoff start" then
      state.start = true
      return true
    elseif notice.text == "handoff ready" then
      state.ready = true
      return true
    end
    return false
  end

  function coordinator:drain()
    for _, notice in ipairs(api.workflow.drain()) do self:observe(notice) end
  end

  function coordinator:next_ready()
    for _, character in ipairs(participants) do
      local state = flags[character]
      if state.start and state.ready then return character end
    end
    return nil
  end

  function coordinator:begin_task(name, after_interrupt)
    return api.task.begin(name, { after_interrupt = after_interrupt })
  end

  function coordinator:service_one(giver)
    giver = giver or self:next_ready()
    if not giver then return { reason = "idle" } end
    local timeout_ms = config.phase_timeout_ms or 360000
    local ok, problem = pcall(function()
      ops.travel(config.room_id)
      ops.service_handoff(giver, timeout_ms)
    end)
    flags[giver] = { start = false, ready = false }
    if not ok then log(api, "HANDOFF ERROR: " .. tostring(problem)) end
    cleanup_once(api, ops)
    return {
      reason = ok and "complete" or "failed",
      giver = giver,
      error = ok and "" or tostring(problem)
    }
  end

  function coordinator:safe_step(task, checkpoint_name)
    -- The task itself owns this polling point. Delivery does not remotely
    -- mutate another Lua state or force an unsafe stop.
    ops.run_safe_step(task.name)
    self:drain()
    local giver = self:next_ready()
    local current = api.task.current()
    if giver and current and current.state == "running" then
      api.task.request_interrupt(task.task_id, "handoff:" .. giver)
    end

    local checkpoint = api.task.checkpoint(task.task_id, checkpoint_name)
    if checkpoint.reason == "interrupted" then
      local handoff = self:service_one(giver)
      if checkpoint.after_interrupt == "resume" then
        api.task.resume(task.task_id)
      end
      return {
        reason = "handoff",
        after_interrupt = checkpoint.after_interrupt,
        giver = giver,
        handoff = handoff
      }
    elseif checkpoint.reason == "finish_current" then
      -- Hot work keeps running. The caller invokes finish_task after its
      -- natural completion, then the pending giver is serviced once.
      return {
        reason = "finish_current",
        after_interrupt = checkpoint.after_interrupt,
        giver = giver
      }
    end

    return { reason = "continue" }
  end

  function coordinator:finish_task(task, success, problem)
    local finished = api.task.finish(
      task.task_id, success ~= false, problem and tostring(problem) or "")
    local giver = self:next_ready()
    local handoff = giver and self:service_one(giver) or { reason = "idle" }
    return { task = finished, giver = giver, handoff = handoff }
  end

  function coordinator:flags_for(character)
    local state = flags[character]
    if not state then return nil end
    return { start = state.start, ready = state.ready }
  end

  return coordinator
end

return M
