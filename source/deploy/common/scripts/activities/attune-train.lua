-- attune-train -- exact rotating-room Attunement trainer.

local context = ... or {}
local support = dr.activity_support
local START_ROOM = 2107147 -- Lich room 6402, Western Road low cliffs.
local MIND_LOCK = 34
local ROUTE = {
  "ne", "e", "ne", "e", "se", "ne", "ne", "e",
  "e", "se", "ne", "ne", "e", "e", "se", "ne",
  "e", "e", "e", "e", "e", "se", "ne", "e",
  "e", "se", "e", "se", "se", "s", "sw", "s",
}

local function usage()
  dr.log("SCRIPT SUMMARY: Mind locks Attunement by rotating through concentration rooms.")
  dr.log("  attune-train [sacrifice]")
end

local sacrifice_enabled = context.sacrifice == true
for _, value in ipairs(support.argv(context)) do
  local argument = string.lower(tostring(value))
  if argument == "sacrifice" then
    sacrifice_enabled = true
  elseif argument == "help" or argument == "h" or argument == "?" then
    usage()
    return { ok = true, status = "help" }
  else
    dr.log("***ERROR*** Invalid attune-train argument: " .. tostring(value))
    usage()
    return { ok = true, status = "help" }
  end
end

local ready, skill_error = dr.skills.ensure()
if not ready then error(tostring(skill_error), 0) end

local function mindlocked()
  return support.mindstate("Attunement") >= MIND_LOCK
end

local function concentrate()
  while true do
    local result = support.command("concentrate", {
      "(?i)Roundtime", "(?i)magic didn't exist\\.",
    })
    if result.reason ~= "match" then
      error("Attunement concentration failed: " .. tostring(result.reason), 0)
    end
    if result.pattern_index ~= 2 then
      dr.wait_roundtime()
      return
    end
  end
end

local function move(direction)
  dr.wait_roundtime()
  -- A "...wait N" rebuff is re-sent by the engine's send layer, which
  -- holds this wait open until the re-send's room arrives.
  local result = dr.command(direction, {}, {
    scope = "line", timeout_ms = 20000, complete_on_prompt = false,
    complete_on_room = true,
  })
  if result.reason == "room" then return end
  error("Attunement route movement failed for '" .. direction .. "': "
        .. tostring(result.reason), 0)
end

-- Returns the one-based index of the next direction to use.
local function train_pass(pass_number, route_index, concentrate_first)
  dr.log("***STATUS*** Beginning Attunement pass " .. pass_number .. ".")
  if concentrate_first then
    concentrate()
    if mindlocked() then
      dr.log("***STATUS*** Attunement is mind locked after pass "
             .. pass_number .. ".")
      return route_index
    end
  end

  while true do
    if route_index > #ROUTE then
      dr.log("***STATUS*** Full room route completed without mind lock; returning to room "
             .. START_ROOM .. " and repeating it.")
      support.walk(START_ROOM, "Attunement start room")
      route_index = 1
      concentrate()
      if mindlocked() then
        dr.log("***STATUS*** Attunement is mind locked after pass "
               .. pass_number .. ".")
        return route_index
      end
    end

    move(ROUTE[route_index])
    route_index = route_index + 1
    concentrate()
    if mindlocked() then
      dr.log("***STATUS*** Attunement is mind locked after pass "
             .. pass_number .. ".")
      return route_index
    end
  end
end

support.walk(START_ROOM, "Attunement start room")
local next_route_index = train_pass(1, 1, true)

if not sacrifice_enabled then
  dr.log("***STATUS*** Attunement is mind locked; sacrifice is disabled, so the script is complete.")
  return { ok = true, status = "complete", sacrificed = false,
           mindstate = support.mindstate("Attunement") }
end

local ported = select(1, dr.configuration.magic_training())
local noun = support.setting("activities.tarantula_noun",
  ported and ported.tarantula_noun or "")
local outcome = dr.tarantula.run_workflow("attune-train", { noun = noun })
if not outcome.ok then
  local detail = tostring(outcome.error or outcome.text
    or outcome.minutes_remaining or "")
  local message
  if outcome.status == "same_skillset" then
    message = "Tarantula could not sacrifice Attunement because the previous sacrifice used the same Magic skillset. Skipping the second Attunement pass."
  else
    message = "Tarantula could not sacrifice Attunement: "
      .. tostring(outcome.status) .. (detail ~= "" and " " .. detail or "")
      .. ". Skipping the second Attunement pass."
  end
  dr.log("***WARNING*** " .. message)
  dr.log("***MASTER-TRAIN-TARANTULA-SKIP*** " .. message)
  dr.log("***STATUS*** Attunement sacrifice was skipped; advancing to the next master-train step.")
  return { ok = true, status = "sacrifice_skipped", sacrificed = false,
           sacrifice_status = outcome.status }
end

train_pass(2, next_route_index, false)
dr.log("***STATUS*** Attunement sacrifice cycle complete.")
return { ok = true, status = "complete", sacrificed = true,
         mindstate = support.mindstate("Attunement") }
