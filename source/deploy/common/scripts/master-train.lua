-- One ordered coordinator and one Lua runtime. Activities are loaded lazily
-- into this coroutine; no child script is started.

local args = script_args or {}
local command = string.lower(args[1] or "run")

if command == "help" then
  for _, line in ipairs(dr.master_train.help()) do dr.log(line) end
  return
end

if command == "status" then
  local state = dr.master_train.status()
  -- The step it is on: the running activity, else the plan's step at the
  -- saved index (a stopped run resumes THAT step, not the last finished).
  local step = state.activity
  if step == nil or step == "" then
    local ok, name = pcall(dr.master_train.step_name, state.index or 1)
    step = ok and name or ""
  end
  dr.log(string.format(
      "[master-train] %s | step %s | cycle %s | %s",
      tostring(state.status or "ready"), tostring(state.index or 1),
      tostring(state.cycle or 1), tostring(step or "")))
  return
end

if command == "reset" then
  dr.master_train.reset()
  dr.log("[master-train] saved position reset to step 1")
  return
end

if command == "list" then
  for _, line in ipairs(dr.master_train.list()) do dr.log(line) end
  return
end

if command == "skip" or command == "stop" or command == "handoff-test" then
  dr.log("[master-train] " .. command
         .. " applies only while master-train is active")
  return
end

if command == "automana" then
  local words = {}
  for index = 2, #args do words[#words + 1] = tostring(args[index]) end
  local ok, result = pcall(dr.master_train.automana, words)
  if not ok then error(result, 0) end
  return result
end

local start_index = tonumber(command)
if command ~= "run" and command ~= "fresh" and start_index == nil then
  error("usage: .master-train [run|fresh|list|<position>|status|reset|automana|help]", 0)
end

local ok, result = pcall(dr.master_train.run, {
  fresh = command == "fresh", start_index = start_index,
})
if not ok then
  local state = dr.master_train.status()
  state.status = "failed"
  state.last_error = tostring(result)
  dr.vars.set("master_train_state", state)
  dr.master_train.report("failed", state.index or 0, 0,
                         state.activity or "", state.cycle or 1,
                         tostring(result))
  error(result, 0)
end

return result
