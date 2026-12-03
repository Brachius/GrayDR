-- Direct migration of the production handoff coordination shape.
-- One coordinator owns all flags and ordering. Participants only send facts.
-- Game-specific travel/exchange operations are injected and attempted once.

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

function M.notify_and_transfer(config, ops, api)
  api = api or dr
  local coordinator = assert(config.coordinator, "coordinator is required")
  local ttl_ms = config.notice_ttl_ms or 240000
  local timeout_ms = config.phase_timeout_ms or 360000

  local sent = api.workflow.send(coordinator, "handoff start", { ttl_ms = ttl_ms })
  if sent.reason ~= "sent" then
    log(api, "HANDOFF: start notice failed: " .. tostring(sent.reason))
    return { reason = "notice_failed", phase = "start" }
  end

  local ok, problem = pcall(function()
    ops.safe_stop_current()
    ops.travel(config.room_id)
    local ready = api.workflow.send(
      coordinator, "handoff ready", { ttl_ms = ttl_ms })
    if ready.reason ~= "sent" then
      error("ready notice failed: " .. tostring(ready.reason))
    end
    ops.wait_for_start(coordinator, timeout_ms)
    ops.transfer_payload(coordinator, timeout_ms)
  end)

  if not ok then log(api, "HANDOFF ERROR: " .. tostring(problem)) end
  cleanup_once(api, ops)
  return {
    reason = ok and "complete" or "failed",
    error = ok and "" or tostring(problem)
  }
end

function M.new_coordinator(config, ops, api)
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

  function coordinator:wait_for_notice(timeout_ms)
    local notice = api.workflow.receive({ timeout_ms = timeout_ms })
    self:observe(notice)
    return notice
  end

  function coordinator:next_ready()
    for _, character in ipairs(participants) do
      local state = flags[character]
      if state.start and state.ready then return character end
    end
    return nil
  end

  function coordinator:service_one()
    self:drain()
    local giver = self:next_ready()
    if not giver then return { reason = "idle" } end

    local timeout_ms = config.phase_timeout_ms or 360000
    local ok, problem = pcall(function()
      ops.safe_stop_current()
      ops.travel(config.room_id)
      ops.service_handoff(giver, timeout_ms)
    end)

    -- Deliberately no retry or distributed rollback. Clear this local attempt,
    -- clean up once, and let a human inspect the bounded error if it failed.
    flags[giver] = { start = false, ready = false }
    if not ok then log(api, "HANDOFF ERROR: " .. tostring(problem)) end
    cleanup_once(api, ops)
    return {
      reason = ok and "complete" or "failed",
      giver = giver,
      error = ok and "" or tostring(problem)
    }
  end

  function coordinator:flags_for(character)
    local state = flags[character]
    if not state then return nil end
    return { start = state.start, ready = state.ready }
  end

  return coordinator
end

return M
