-- dr.ambient -- cooperative, command-producing side work.
--
-- Ambient work never runs concurrently with an actor. The actor calls
-- checkpoint() at a state it declares safe; this dispatcher requests an
-- interruption of that same task, runs one registered service inline, then
-- explicitly resumes a resume-policy task. Other interruption reasons are
-- returned untouched to the actor.

dr.ambient = dr.ambient or {}

local services = {}
local service_order = {}

local function copy_table(source)
  local target = {}
  for key, value in pairs(source or {}) do target[key] = value end
  return target
end

function dr.ambient.register(name, service)
  assert(type(name) == "string" and name ~= "",
         "ambient service name must be a non-empty string")
  assert(type(service) == "table", "ambient service must be a table")
  assert(type(service.pending) == "function",
         "ambient service needs pending(context)")
  assert(type(service.run) == "function",
         "ambient service needs run(context, plan)")
  if services[name] == nil then service_order[#service_order + 1] = name end
  services[name] = service
end

function dr.ambient.names()
  local names = {}
  for index, name in ipairs(service_order) do names[index] = name end
  return names
end

function dr.ambient.pending(context)
  context = context or {}
  if context.safe ~= true or context.ambient == false then return nil end
  for _, name in ipairs(service_order) do
    local service = services[name]
    local plan = service.pending(context)
    if plan then
      plan = copy_table(plan)
      plan.service = name
      return plan
    end
  end
  return nil
end

-- Returns {handled=, reason=, checkpoint=, plan=, result=}.
-- The caller must handle a returned non-ambient interruption itself.
function dr.ambient.checkpoint(task_id, checkpoint_name, context)
  assert(type(task_id) == "number", "ambient checkpoint needs a task id")
  assert(type(checkpoint_name) == "string" and checkpoint_name ~= "",
         "ambient checkpoint needs a name")
  context = context or {}

  local current = dr.task.current()
  if not current or current.task_id ~= task_id then
    return { handled = false, reason = "not_current_task" }
  end

  local plan
  if current.state == "running" and current.after_interrupt == "resume" then
    plan = dr.ambient.pending(context)
    if plan then
      dr.task.request_interrupt(task_id, "ambient:" .. plan.service)
    end
  end

  if current.state ~= "running" and current.state ~= "interrupt_requested" then
    return { handled = false, reason = current.state, plan = plan }
  end

  local checkpoint = dr.task.checkpoint(task_id, checkpoint_name)
  local expected = plan and ("ambient:" .. plan.service) or nil
  if checkpoint.reason ~= "interrupted"
      or checkpoint.interrupt_reason ~= expected then
    return {
      handled = false,
      reason = checkpoint.reason,
      checkpoint = checkpoint,
      plan = plan,
    }
  end

  local service = services[plan.service]
  local called, result = pcall(service.run, context, plan)
  if not called then
    result = { ok = false, status = "service_error", error = tostring(result) }
  end

  if checkpoint.after_interrupt == "resume" then
    dr.task.resume(task_id)
  end

  return {
    handled = true,
    reason = "ambient_serviced",
    checkpoint = checkpoint,
    plan = plan,
    result = result,
  }
end
