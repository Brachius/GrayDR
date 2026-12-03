-- afk -- direct behavioral port of dr-scripts afk.lic.
--
-- The activity retains the Lich policy: answer the game's idle warning with
-- a harmless command, release justice-triggering spells when the town crier
-- or authorities react, log out after too many justice complaints, escape the
-- Junk Yard and the Zaulfung Skeletal Claw traps, keep hands clear when
-- movement complains, count down and optionally depart on death, and log out
-- when health or spirit falls below the configured threshold.
--
-- THE LANE RULE (Brachius 2026-09-22, after Matza died): afk never sends beside
-- another script. Lich let afk's sends interleave with the running scripts;
-- here every script send waits its turn in one lane, and on 2026-09-22
-- afk's low-vitality "health" (no registry entry, 15 s hold) sat in front of
-- the hunt's cambrinth stow, the stow expired unsent, the hand stayed full,
-- the hunt safety-stopped, and afk itself died on the door without ever
-- sending the logout. Both safeguards gone in one minute.
-- So: afk WATCHES all day at no cost, and when it must act it first stops
-- every other script outright, waits until they are gone, then acts alone.
-- Every action it has is "stop everything and leave", so that is right for
-- all of them. The idle nudge only fires when nothing else is running (a
-- running script is never idle). Low vitality during a Hunt that has its
-- own "Stop hunting below vitality" is the Hunt's to handle (it leaves
-- combat instead of logging out under the in-combat logout penalty); afk
-- sees that through the hunt-active lease and stands down.
--
-- Deliberate GrayDR differences (plumbing only):
--  * Lich's Slack notification is not available; exit reasons are logged to
--    the frontend instead.
--  * `no_pause_all` has no GrayDR equivalent (there is no pause-all).
--  * The Lich-internal Skeletal Claw map id (9610) is dropped per project
--    doctrine; the room is recognized by its title, as Lich also required.
--  * afk.lic's 360-second idle-timestamp branch is dead code in the live
--    install ($_SCRIPTIDLETIMESTAMP_ is never assigned anywhere), so the
--    only real anti-idle trigger — the game's idle warning line — is ported.
--  * `stop_script('go2')` becomes stopping the go2 script AND cancelling the
--    native travel session, which is what actually halts movement here.
--  * The logout itself is a raw send of Lich's word ("exit"): nothing may
--    stand between the decision and the logout.

local context = ... or {}
local support = dr.activity_support

no_kill_all()

local health_threshold = tonumber(support.setting(
  "activities.afk_health_threshold", 0)) or 0
local depart_on_death = support.setting(
  "activities.afk_depart_on_death", false) and true or false
local depart_type = tostring(support.setting(
  "activities.afk_depart_type", "item") or "item")
local justice_threshold = tonumber(support.setting(
  "activities.afk_justice_threshold", 4)) or 4
local warning_threshold = math.floor((100 + health_threshold) / 2)
local warned = false

local function vital(id)
  return tonumber(dr.vital(id)) or 100
end

local function room_title()
  local room = dr.field("room") or {}
  return tostring(room.title or "")
end

---------------------------------------------------------------------------
-- The lane rule.
---------------------------------------------------------------------------

-- dr.scripts.list() names are full paths ("C:/.../scripts/master-train.lua").
local function script_basename(name)
  local capture = dr.captures("([^/\\\\]+?)(?:\\.lua)?$", tostring(name or ""))
  return capture and tostring(capture[2] or "") or ""
end

-- Background services (the engine starts them beside afk at login, e.g.
-- profit-tracker-service) watch and never send; they are not "another
-- script". Ratti 2026-09-22: counting the tracker made afk skip the idle
-- nudge and the game dropped him.
local function is_background(name)
  if name == "afk" then return true end
  return dr.match("-service$", name) and true or false
end

local function other_scripts()
  local names = {}
  for _, script in ipairs(dr.scripts.list()) do
    local name = script_basename(type(script) == "table" and script.name or script)
    if name ~= "" and not is_background(name) then names[#names + 1] = name end
  end
  return names
end

local function alone()
  return #other_scripts() == 0
end

-- Stop every other script outright, wait for them to be gone (their stop
-- handlers may send; those sends go first, in the lane), then we act.
local function take_over(reason)
  local others = other_scripts()
  if #others == 0 then return end
  dr.log("[afk] " .. reason .. ": stopping " .. table.concat(others, ", ")
    .. " so afk can act alone")
  for _, name in ipairs(others) do dr.scripts.stop(name) end
  dr.travel.cancel()
  local deadline = os.time() + 15
  while #other_scripts() > 0 and os.time() < deadline do dr.wait_ms(200) end
  local left = other_scripts()
  if #left > 0 then
    dr.log("[afk] still running after 15 s: " .. table.concat(left, ", ")
      .. "; acting anyway")
  end
end

-- A Hunt with its own vitality stop holds this lease while it fights
-- (lib/67 hold_hunt_lease). Probe it the way the corpse mark does.
local function hunt_active()
  local resource = "hunt-active:" .. tostring(dr.character() or "")
  local probe = dr.workflow.acquire(resource, { ttl_ms = 1000 })
  if probe.reason == "acquired" then
    dr.workflow.release(probe.fencing_token)
    return false
  end
  return probe.reason == "busy"
end

-- Sends that are only worth making when nothing else owns the lane.
local function when_alone(what, fn)
  if alone() then return fn() end
  dr.log("[afk] " .. what .. " skipped: another script is running")
  return nil
end

---------------------------------------------------------------------------
-- Actions.
---------------------------------------------------------------------------

local function exit_game(message)
  take_over(message)
  local room = dr.field("room") or {}
  dr.log(message)
  dr.log("Current room: " .. tostring(room.number or "unknown"))
  dr.log("Exiting at " .. os.date("%Y-%m-%d %H:%M:%S"))
  dr.wait_ms(2000)
  -- Lich afk.lic: fput('exit'). Raw, no wait: the game answers by closing
  -- the connection, and no door may hold the logout (Matza 2026-09-22).
  dr.send("exit")
  return { ok = true, status = "exited", detail = message }
end

local function stop_go2()
  dr.scripts.stop("go2")
  dr.travel.cancel()
end

-- Lich: release every active spell flagged triggers_justice in spell data.
local function release_justice_spells()
  local active = dr.spells.active()
  for name in pairs(active) do
    local info = dr.spells.info(name)
    if info and info.triggers_justice and info.abbrev then
      dr.activity_support.command("release " .. info.abbrev .. " spell")
    end
  end
end

local IDLE_COMMANDS = { "tdp", "time", "age" }

local function setup_watches()
  dr.watch.add("afk-idle", {
    { pattern = "(?i)you have been idle too long" },
  })
  dr.watch.add("afk-justice-crier", {
    { pattern = "^\"Burn .+!  Burn .+!\" .* giving you a wide berth" },
  })
  dr.watch.add("afk-justice-authorities", {
    { pattern = "authorities will try to bring you in for endangering the public" },
  })
  dr.watch.add("afk-junkyard", {
    { pattern = "For a current status of how many items you have, use LOOK PORTAL\\." },
  })
  dr.watch.add("afk-empty-hands", {
    { pattern = "^You should empty your hands first" },
  })
end

local function watched(name)
  local value = dr.watch.get(name)
  if value.reason == "match" then return true end
  if value.reason == "pending" then return false end
  error("afk watch " .. name .. " failed: " .. tostring(value.reason), 0)
end

local function handle_junk_yard()
  dr.log("Looks like you're in the junk yard.  We'll log you out in 60"
    .. " seconds unless you exit the junk yard.  You can also '.k afk' to"
    .. " stay in the game, just remember to restart it once you get out of"
    .. " the junk yard.")
  local junk_timer = os.time()
  while string.find(room_title(), "A Junk Yard", 1, true) do
    dr.wait_ms(1000)
    if os.time() - junk_timer > 60 then
      return exit_game("Exiting from the Junk Yard")
    end
  end
  return nil
end

local function handle_death()
  take_over("death")
  for _, minutes in ipairs({ 3, 2, 1 }) do
    dr.log(string.rep("*", 30))
    dr.log("Afk - detected death departing in " .. minutes
      .. (minutes == 1 and " minute" or " minutes"))
    dr.log(string.rep("*", 30))
    dr.wait_ms(60000)
  end
  if depart_on_death then dr.activity_support.command("depart " .. depart_type) end
  return exit_game("You died!")
end

-- The low-vitality logout. The two lines before the exit are for the
-- record only (Lich printed them); neither may stop the exit.
local function low_vitality_logout()
  take_over("low vitality/spirit")
  local ok, err = pcall(dr.activity_support.command, "health")
  if not ok then dr.log("[afk] health not shown: " .. tostring(err)) end
  dr.log("Turning off avoids")
  ok, err = pcall(dr.activity_support.command, "avoid all")
  if not ok then dr.log("[afk] avoid all failed: " .. tostring(err)) end
  return exit_game("Detected low vitality/spirit health")
end

dr.log("Afk script started - pausing for 10 seconds or until health passes"
  .. " threshold")
dr.wait_ms(10000)

local vitality_gate = math.min(health_threshold + 20, 100)
while vital("health") < vitality_gate or vital("spirit") < vitality_gate do
  dr.wait_ms(1000)
end

setup_watches()

local justice_message_count = 0
local spell_check_count = 0
local deferred_to_hunt = false

while true do
  dr.wait_ms(200)

  -- Graceful stop (.gka): afk holds nothing and moves nowhere, so a
  -- clean immediate exit IS its graceful exit.
  if dr.graceful_requested and dr.graceful_requested() then
    dr.log("[afk] graceful stop; exiting")
    return { ok = true, status = "graceful_stop" }
  end

  if watched("afk-idle") then
    dr.watch.reset("afk-idle")
    when_alone("idle nudge", function()
      dr.activity_support.command(IDLE_COMMANDS[math.random(#IDLE_COMMANDS)])
    end)
  end

  if watched("afk-justice-crier") then
    dr.watch.reset("afk-justice-crier")
    justice_message_count = justice_message_count + 1
  end
  if watched("afk-justice-authorities") then
    dr.watch.reset("afk-justice-authorities")
    justice_message_count = justice_message_count + 1
  end

  if justice_message_count ~= spell_check_count then
    -- Releasing beside a running script would collide; the count still
    -- climbs, and the threshold below stops everything and leaves.
    when_alone("justice spell release", release_justice_spells)
    spell_check_count = justice_message_count
  end
  if justice_message_count > justice_threshold then
    return exit_game(
      "It looks like you've run into trouble with the law too many times")
  end

  if watched("afk-junkyard") then
    dr.watch.reset("afk-junkyard")
    local exited = handle_junk_yard()
    if exited then return exited end
  end

  if watched("afk-empty-hands") then
    dr.watch.reset("afk-empty-hands")
    when_alone("empty hands", function()
      support.empty_hands()
      stop_go2()
    end)
  end

  -- The Zaulfung bone-claw room (Lich map 9610, "Obvious paths: out."):
  -- its fingers close on whoever stays. Leave, and the new room's exits
  -- line is the answer (the same shape as every other move); a refusal
  -- or silence is a FATAL stop (Brachius 2026-09-27).
  if string.find(room_title(), "Skeletal Claw", 1, true) then
    take_over("Skeletal Claw trap")
    support.fix_standing()
    local left = support.command("out", {
      "(?i)^Obvious (exits|paths):",
      "(?i)You can't go there|What were you referring to|You can't just leave",
    })
    if left.reason ~= "match" or left.pattern_index ~= 1 then
      error("FATAL: 'out' did not leave the Skeletal Claw room: "
            .. tostring((left.lines or {})[#(left.lines or {})] or left.reason), 0)
    end
  end

  if dr.status("IconDEAD") == "y" then
    return handle_death()
  end

  if not warned
      and (vital("health") < warning_threshold
           or vital("spirit") < warning_threshold) then
    dr.log("Afk - approaching low vitality/spirit threshold")
    warned = true
  end
  if warned and vital("health") > warning_threshold
      and vital("spirit") > warning_threshold then
    warned = false
  end

  if vital("health") < health_threshold
      or vital("spirit") < health_threshold then
    if hunt_active() then
      if not deferred_to_hunt then
        dr.log("[afk] vitality under threshold during a hunt; the hunt's "
          .. "own vitality stop owns this")
        deferred_to_hunt = true
      end
    else
      return low_vitality_logout()
    end
  else
    deferred_to_hunt = false
  end
end
