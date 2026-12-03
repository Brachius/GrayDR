-- Native tithe.lic behavior, available standalone and to Theurgy in-process.

local support = dr.activity_support
local module_path = dr.paths.scripts .. "/activities/theurgy-data.lua"
local data = assert(loadfile(module_path, "t"))()
local config, config_error = data.configuration()
if not config then
  return { ok=false, status=config_error or "not_configured",
    error="tithe has no projected or ported character configuration" }
end

local function save_time(key, value)
  local ok, why = dr.vars.set(key, value)
  if ok ~= true then error("unable to save " .. key .. ": " .. tostring(why), 0) end
end

local function run_tithe()
  if config.tithe ~= true then return false, "disabled" end
  local almsbox = tonumber(config.tithe_almsbox)
    or (config.town.almsbox and config.town.almsbox.id)
  if not almsbox then return false, "no_almsbox" end

  local last = tonumber(dr.vars.get("tithe_timer")) or (os.time() - 14400)
  local delta = os.time() - last
  if (config.guild == "Paladin" and delta < 14400)
      or (config.guild == "Cleric" and delta < 600) then
    return false, "cooldown"
  end

  local withdrew = nil
  local bankbot_present = false
  if config.bankbot_enabled and config.bankbot_room > 0
      and config.bankbot_name ~= "" then
    support.walk(config.bankbot_room, "the configured bankbot room")
    dr.spells.release_invisibility()
    local players = tostring((dr.field("room") or {}).players or "")
    if support.roster_has(players, config.bankbot_name) then
      bankbot_present = true
      local offered = support.command("whisper " .. config.bankbot_name
        .. " withdraw 500 " .. string.lower(config.town.currency), {
        "(?i)offers you", "(?i)Whisper what to who",
      })
      if offered.reason == "match" and offered.pattern_index == 1 then
        withdrew = support.command("accept tip", {
          "(?i)Your current balance is", "(?i)There is no offer",
        })
      end
    end
  end
  if bankbot_present
      and (not withdrew or withdrew.reason ~= "match"
        or withdrew.pattern_index ~= 1) then
    return false, "withdraw_failed"
  end
  if not withdrew or withdrew.reason ~= "match" or withdrew.pattern_index ~= 1 then
    support.walk(config.town.bank, "the bank for the tithe")
    dr.spells.release_invisibility()
    withdrew = support.command("withdraw 5 silver", {
      "(?i)The clerk counts|You count out",
      "(?i)The clerk tells|The clerk glares|If you value your hands|find a new deposit jar|must be at a bank teller|don't have that much|have an account|can't withdraw that much|How much do you wish",
    })
    if withdrew.reason ~= "match" or withdrew.pattern_index ~= 1 then
      return false, "withdraw_failed"
    end
  end

  if dr.activities.exists("pay-debt") then
    dr.activities.run("pay-debt", { coordinator="tithe" })
  end

  -- The tithe timer is saved BEFORE the coins reach the almsbox; a
  -- graceful kill must not split the pair or the tithe is marked done
  -- with the coins still on hand.
  support.suppress_graceful_checkpoint(true)
  local deposit_ok, deposited, status = pcall(function()
    save_time("tithe_timer", os.time())
    support.walk(almsbox, "the local almsbox")
    local noun = config.town.almsbox and config.town.almsbox.noun or "almsbox"
    local result = support.command("put 5 silver "
      .. string.lower(config.town.currency) .. " in " .. noun, {
        "(?i)You drop", "(?i)But you do not|attend to thy own woes",
      })
    return result.reason == "match" and result.pattern_index == 1,
      result.reason == "match" and "complete" or "deposit_failed"
  end)
  support.suppress_graceful_checkpoint(false)
  if not deposit_ok then error(deposited, 0) end
  return deposited, status
end

-- A kill during the Chadatru prayer wait leaves the Paladin kneeling;
-- the wind-down must not try to walk a kneeling character.
local kneeling = false
dr.activities.set_stop_handler(function()
  if kneeling then dr.send("stand") end
end)

local function pray_chadatru()
  if config.guild ~= "Paladin" or config.pray_to_chadatru ~= true then
    return false, "disabled"
  end
  local last = tonumber(dr.vars.get("chadatru_prayer_last")) or (os.time() - 3600)
  if os.time() - last <= 3600 then return false, "cooldown" end
  local altar = config.town.chadatru_altar and config.town.chadatru_altar.id
  if not altar then
    dr.log("***WARNING*** CHADATRU PRAYER SUPPORT NOT IMPLEMENTED IN "
      .. string.upper(config.hometown) .. "; skipping prayer")
    return false, "no_altar"
  end
  support.walk(altar, "the Chadatru altar")
  kneeling = true
  support.command("kneel", { "(?i)You kneel|already|You rise" })
  local prayer = support.command("pray chadatru", {
    "(?i)As you kneel", "(?i)decide it would be inappropriate",
  })
  if prayer.reason == "match" and prayer.pattern_index == 1 then
    dr.wait_regex("(?i)soothing sensation washes over your soul", {
      scope="line", timeout_ms=0, complete_on_prompt=false })
  end
  save_time("chadatru_prayer_last", os.time())
  kneeling = false
  return prayer.reason == "match" and prayer.pattern_index == 1, "complete"
end

local ok, outcome = pcall(function()
  local tithed, tithe_status = run_tithe()
  local prayed, prayer_status = pray_chadatru()
  return { ok=true, status="complete", tithed=tithed, prayed=prayed,
    tithe_status=tithe_status, prayer_status=prayer_status }
end)
if ok then return outcome end
-- A graceful kill must reach the coordinator as a graceful stop, not a
-- spurious step failure.
if support.graceful_stop_error(outcome) then error(outcome, 0) end
return { ok=false, status="failed", error=tostring(outcome) }
