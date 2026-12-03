-- Free-to-play sell-loot coordination. This is loaded only by sell-loot when
-- a character is F2P or when the standalone vault mode is requested.
-- Coordination is event-driven and local to one GrayDR process; only the
-- actual TIP/GIVE exchange uses DragonRealms commands.

local M = {}
local PROTOCOL = "SLF2P2"
local COPPER_PER_PLATINUM = 10000

local function message(token, kind, detail)
  return PROTOCOL .. "|" .. token .. "|" .. kind .. "|"
    .. tostring(detail or "")
end

local function parse_message(text)
  local capture = dr.captures(
    "^SLF2P2\\|([^|]+)\\|([A-Z_]+)\\|(.*)$", tostring(text or ""))
  if not capture then return nil end
  return { token = capture[2], kind = capture[3], detail = capture[4] }
end

local function same_name(left, right)
  return string.lower(tostring(left or "")) == string.lower(tostring(right or ""))
end

local function room_has(name)
  local players = tostring(dr.field("room").players or "")
  return dr.activity_support.roster_has(players, name)
end

local function send(target, token, kind, detail, ttl_ms)
  return dr.workflow.send(target, message(token, kind, detail), {
    ttl_ms = ttl_ms or 120000,
  })
end

local function wait_for(source, token, timeout_ms)
  local deadline = os.time() + math.max(1, math.floor(timeout_ms / 1000))
  repeat
    local remaining = math.max(1, (deadline - os.time()) * 1000)
    local received = dr.workflow.receive({ timeout_ms = math.min(remaining, 1000) })
    if received.reason == "message" then
      local parsed = parse_message(received.text)
      if parsed and parsed.token == token
          and same_name(received.source_owner.character_id, source) then
        parsed.source = received.source_owner.character_id
        return parsed
      end
    end
  until os.time() >= deadline
  return { kind = "TIMEOUT", detail = "" }
end

local function valid_name(name)
  local capture = dr.captures("^([A-Za-z][A-Za-z'-]*)$", tostring(name or ""))
  return capture and capture[2] or nil
end

local function authorized(clients, name)
  for _, client in ipairs(clients) do
    if same_name(client, name) then return client end
  end
  return nil
end

-- WEALTH DOKORAS (user 2026-09-17), exactly as dr.money.wealth_copper and
-- Lich's DRCM.check_wealth send it: the game answers with the one Dokoras
-- line ("  83 platinum, 8 gold, 5 silver, 13 bronze, and 7 copper Dokoras
-- (838637 copper Dokoras).") or "  No Dokoras.". The bare WEALTH answer
-- arrived as ONE chunk holding the Kronars and Lirums sentences too, and
-- the copper count was read off the Kronars sentence ("deposit 9 copper"
-- with 7 copper Dokoras on hand, Croflux 2026-09-17). Read completes on
-- the Dokoras line itself, never on a prompt (Matza 2026-09-11); no start
-- anchor because the line is indented (Draegoth 2026-09-13); a Debt line
-- ends in the same "(N copper Dokoras)" shape and is refused (Ratti
-- 2026-09-14).
local function wealth(support)
  local result = dr.command("wealth dokoras", {
    "^(?!.*\\bowe\\b).*\\(\\d+ copper Dokoras?\\)", "No Dokoras\\.?",
  }, { scope = "line", timeout_ms = 15000 })
  if result.reason ~= "match" then
    return nil, "WEALTH DOKORAS ended with " .. tostring(result.reason)
  end
  local counts = { copper = 0, bronze = 0, silver = 0, gold = 0,
                   platinum = 0 }
  local line = tostring(result.match or "")
  if result.pattern_index == 2
      or string.find(string.lower(line), "no dokoras", 1, true) then
    return { counts = counts, total = 0 }
  end
  local total_capture = dr.captures("\\((\\d+) copper Dokoras?\\)", line)
  if not total_capture then
    return nil, "WEALTH DOKORAS did not report a total: " .. line
  end
  -- Coin counts come from the list before the parentheses; the total in
  -- the parentheses is also "N copper" and must not be read as coppers.
  local list = dr.captures("^(.*?)\\s*\\(\\d+ copper Dokoras?\\)", line)
  local coins = list and list[2] or ""
  for denomination in pairs(counts) do
    local capture = dr.captures("(\\d+)\\s+" .. denomination .. "\\b", coins)
    if capture then counts[denomination] = tonumber(capture[2]) or 0 end
  end
  return { counts = counts, total = tonumber(total_capture[2]) }
end

local function close_account(support)
  local result = support.command("withdraw all", {
    "(?i)The clerk counts out all your Dokoras and hands them over",
    "(?i)do not seem to have an account|don't have an account|find a new deposit jar",
    "(?i)The clerk glares at you|There is no teller here",
  })
  return result.reason == "match" and result.pattern_index <= 2,
    result.match or result.reason
end

local function finalize_deposit(support)
  local result = support.command("deposit all", {
    "(?i)You hand the clerk some coins.*returns the change with a smile"
      .. "|you drop all your Dokoras|You don't have any",
    "(?i)reached the maximum balance I can permit|can't allow more than 10 platinum",
    "(?i)There is no teller here",
  })
  if result.reason == "match" and result.pattern_index == 2 then
    local closed = close_account(support)
    if not closed then return false, "could not recombine the capped account" end
    result = support.command("deposit all", {
      "(?i)You hand the clerk some coins.*returns the change with a smile"
        .. "|you drop all your Dokoras|You don't have any",
      "(?i)reached the maximum balance I can permit|can't allow more than 10 platinum",
      "(?i)There is no teller here",
    })
  end
  return result.reason == "match" and result.pattern_index == 1,
    result.match or result.reason
end

local function normalize_coins(support, bank_room)
  support.walk(bank_room, "the bank for F2P denomination consolidation")
  local closed, close_error = close_account(support)
  if not closed then return nil, close_error end

  local before, wealth_error = wealth(support)
  if not before then return nil, wealth_error end
  for _, denomination in ipairs({ "copper", "bronze", "silver", "gold" }) do
    local amount = before.counts[denomination]
    if amount > 0 then
      local result = support.command(
        "deposit " .. tostring(amount) .. " " .. denomination, {
          "(?i)you drop " .. tostring(amount) .. " " .. denomination
            .. "|You hand the clerk some coins",
          "(?i)account only has room for|reached the maximum balance I can permit"
            .. "|can't allow more than 10 platinum",
          "(?i)You don't have that many|There is no teller here",
        })
      if result.reason ~= "match" then
        return nil, "deposit " .. denomination .. " ended with "
          .. tostring(result.reason)
      end
      if result.pattern_index == 2 then
        local recombined = close_account(support)
        if not recombined then return nil, "could not recombine a capped account" end
        local finished, finish_error = finalize_deposit(support)
        if not finished then return nil, finish_error end
        local after, after_error = wealth(support)
        if not after then return nil, after_error end
        after.banked = before.total - after.total
        return after
      elseif result.pattern_index ~= 1 then
        return nil, result.match or "F2P denomination deposit failed"
      end
    end
  end

  local finished, finish_error = finalize_deposit(support)
  if not finished then return nil, finish_error end
  local after, after_error = wealth(support)
  if not after then return nil, after_error end
  for _, denomination in ipairs({ "copper", "bronze", "silver", "gold" }) do
    if after.counts[denomination] >= 10 then
      return nil, "bank returned non-canonical " .. denomination .. " coins"
    end
  end
  -- The pass opened with withdraw all, so everything not on hand now is
  -- what the teller kept (up to the F2P cap).
  after.banked = before.total - after.total
  return after
end

-- No bank bot (user 2026-09-13): after the teller pass the coins sit in
-- the account, so bring the keep amount back on hand. Less banked than
-- wanted = withdraw all (close_account, everything back compact);
-- otherwise withdraw whole platinum. Returns the WEALTH read afterward.
local function restore_keep(support, normalized, keep_platinum)
  local keep = (tonumber(keep_platinum) or 0) * COPPER_PER_PLATINUM
  local banked = tonumber(normalized.banked) or 0
  if keep <= 0 or banked <= 0 or normalized.total >= keep then
    return normalized
  end
  local wanted = keep - normalized.total
  if banked <= wanted then
    local closed, why = close_account(support)
    if not closed then return nil, "withdraw all: " .. tostring(why) end
  else
    local platinum = math.floor(wanted / COPPER_PER_PLATINUM)
    if platinum <= 0 then return normalized end
    local command = "withdraw " .. tostring(platinum) .. " platinum dokoras"
    local result = support.command(command, {
      "(?i)The clerk counts out|(?i)hands you",
      "(?i)The clerk glares at you|There is no teller here"
        .. "|do not seem to have an account|don't have an account"
        .. "|you don't have that much",
    })
    if result.reason ~= "match" or result.pattern_index ~= 1 then
      return nil, command .. " ended with " .. tostring(result.match or result.reason)
    end
  end
  return wealth(support)
end

local function next_active_before(clients, last_served, requester)
  if not last_served then return nil end
  local last_index = nil
  for index, client in ipairs(clients) do
    if same_name(client, last_served) then last_index = index break end
  end
  local rotation = {}
  for offset = 1, #clients do
    local index = last_index and ((last_index + offset - 1) % #clients + 1)
      or offset
    rotation[#rotation + 1] = clients[index]
  end
  local requester_index = nil
  for index, client in ipairs(rotation) do
    if same_name(client, requester) then requester_index = index break end
  end
  if not requester_index or requester_index <= 1 then return nil end

  for index = 1, requester_index - 1 do
    local candidate = rotation[index]
    local probe = dr.workflow.send(candidate,
      message("status", "STATUS", ""), { ttl_ms = 1 })
    if probe.reason == "sent" and probe.target_owner
        and probe.target_owner.script_name == "master-train" then
      return candidate
    end
  end
  return nil
end

local function probe_return_cooldown(support, client)
  local offered = support.command("tip " .. client .. " 1 dokoras", {
    "(?i)You offer " .. client .. " a tip of 1 Dokoras?\\.",
    "(?i)exceeded your coin handoff limit",
    "(?i)You already have a tip offer outstanding|already has a tip offer pending"
      .. "|But you don't have that much|I don't know who",
  })
  if offered.reason ~= "match" or offered.pattern_index ~= 1 then
    if offered.reason == "match" and offered.pattern_index == 2 then
      return false, "COOLDOWN"
    end
    return false, "FAILED"
  end
  local cancelled = support.command("cancel tip", {
    "(?i)^You cancel your offer to " .. client .. "\\.$",
    "(?i)no tip offers? outstanding|don't have a tip offer"
      .. "|do not have a tip offer|aren't offering anyone a tip",
  })
  if cancelled.reason == "match" and cancelled.pattern_index == 1 then
    return true
  end
  return false, "FAILED"
end

local function give_return(support, request, return_platinum)
  local result = support.command(
    "give " .. request.client .. " " .. tostring(return_platinum)
      .. " platinum dokoras", {
      "(?i)You give " .. tostring(return_platinum)
        .. " platinum Dokoras? to " .. request.client .. "\\.",
      "(?i)exceeded your coin handoff limit|not interested in taking coins"
        .. "|I don't know who|don't have (?:that many|that much)",
    })
  return result.reason == "match" and result.pattern_index == 1,
    result.match or result.reason
end

function M.run_vault(support)
  local clients = {}
  for _, name in ipairs(support.split(support.setting(
      "activities.f2p_vault_clients", ""))) do
    local valid = valid_name(name)
    if valid and not authorized(clients, valid) then clients[#clients + 1] = valid end
  end
  local room = support.setting("activities.f2p_banker_room", 0)
  local return_platinum = support.setting("activities.f2p_return_platinum", 10)
  local idle_training = support.setting("activities.f2p_idle_outdoorsmanship", true)
  if #clients == 0 or room <= 0 or return_platinum <= 0 then
    error("F2P vault clients, banker room, and return platinum must be configured", 0)
  end
  support.walk(room, "the configured F2P vault room")
  support.fix_standing()
  dr.log("[sell-loot] F2P vault ready for " .. table.concat(clients, ", "))

  local reservation = nil
  local pending = nil
  local last_served = dr.vars.get("sell_loot_f2p_last_served")
  local next_posture = os.time() + 120
  local next_collect = os.time()

  dr.activities.set_stop_handler(function()
    if pending then dr.send("decline tip") end
    -- The return-cooldown probe offers a 1-dokora tip and cancels it
    -- itself; a kill inside that window leaves the offer outstanding.
    -- Cancel is harmless when no offer exists.
    dr.send("cancel tip")
  end)

  while true do
    local now = os.time()
    if reservation and now - reservation.created_at > 120 then
      dr.log("[sell-loot] released expired F2P reservation for "
             .. reservation.client)
      reservation = nil
    end
    if pending and now - pending.created_at > 60 then
      send(pending.client, pending.token, "FAILED", "TIP_TIMEOUT", 10000)
      pending = nil
    end
    if now >= next_posture then
      support.fix_standing()
      next_posture = now + 120
    end

    local received = dr.workflow.receive({ timeout_ms = 1000 })
    if received.reason == "message" then
      local parsed = parse_message(received.text)
      local source = received.source_owner and received.source_owner.character_id or ""
      local client = authorized(clients, source)
      if parsed and client then
        if parsed.kind == "PREFLIGHT" then
          if pending then
            send(client, parsed.token, "PREFLIGHT_BUSY", "", 10000)
          elseif reservation and not same_name(reservation.client, client) then
            send(client, parsed.token, "PREFLIGHT_BUSY", "", 10000)
          elseif not room_has(client) then
            send(client, parsed.token, "PREFLIGHT_NOT_PRESENT", "", 10000)
          else
            local waiting = next_active_before(clients, last_served, client)
            if waiting then
              send(client, parsed.token, "PREFLIGHT_WAIT_TURN", waiting, 10000)
            else
              local ready, why = probe_return_cooldown(support, client)
              if ready then
                reservation = { client = client, token = parsed.token,
                                created_at = os.time() }
                send(client, parsed.token, "PREFLIGHT_READY", "", 120000)
              else
                send(client, parsed.token, "PREFLIGHT_" .. why, "", 10000)
              end
            end
          end
        elseif parsed.kind == "DEPOSIT" then
          local values = dr.captures("^(\\d+)\\|(\\d+)$", parsed.detail)
          local deposit = values and tonumber(values[2]) or nil
          local requested_return = values and tonumber(values[3]) or nil
          if not reservation or not same_name(reservation.client, client)
              or reservation.token ~= parsed.token then
            send(client, parsed.token, "FAILED", "NO_RESERVATION", 10000)
          elseif requested_return ~= return_platinum then
            reservation = nil
            send(client, parsed.token, "FAILED", "RETURN_MISMATCH", 10000)
          elseif not room_has(client) then
            reservation = nil
            send(client, parsed.token, "FAILED", "NOT_PRESENT", 10000)
          else
            pending = { client = client, token = parsed.token,
                        deposit = deposit or 0, created_at = os.time() }
            reservation = nil
            send(client, parsed.token, "READY", "", 60000)
            if pending.deposit == 0 then
              local returned, why = give_return(support, pending, return_platinum)
              if returned then
                last_served = client
                dr.vars.set("sell_loot_f2p_last_served", client)
                send(client, parsed.token, "DONE", "", 30000)
              else
                send(client, parsed.token, "FAILED", why, 30000)
              end
              pending = nil
            end
          end
        elseif parsed.kind == "TIP_OFFERED" then
          local amount = tonumber(parsed.detail)
          if not pending or pending.token ~= parsed.token
              or not same_name(pending.client, client)
              or pending.deposit ~= amount then
            dr.activity_support.command("decline tip")
            send(client, parsed.token, "FAILED", "TIP_MISMATCH", 10000)
            pending = nil
          else
            local accepted = support.command("accept tip", {
              "(?i)You accept " .. client .. "'s tip and slip it away",
              "(?i)But you have no tip offers outstanding|But .* isn't here",
            })
            if accepted.reason == "match" and accepted.pattern_index == 1 then
              local returned, why = give_return(support, pending, return_platinum)
              if returned then
                last_served = client
                dr.vars.set("sell_loot_f2p_last_served", client)
                send(client, parsed.token, "DONE", "", 30000)
                dr.log("[sell-loot] F2P vault completed " .. client)
              else
                send(client, parsed.token, "FAILED", why, 30000)
              end
            else
              send(client, parsed.token, "FAILED", "TIP_ACCEPT_FAILED", 30000)
            end
            pending = nil
          end
        elseif parsed.kind == "CANCEL" then
          if reservation and same_name(reservation.client, client) then reservation = nil end
          if pending and same_name(pending.client, client) then pending = nil end
        end
      end
    elseif idle_training and not reservation and not pending
        and now >= next_collect
        and support.mindstate("Outdoorsmanship") < 34 then
      local client_present = false
      for _, client in ipairs(clients) do
        if room_has(client) then client_present = true break end
      end
      if not client_present then
        local collected = support.command("collect rock practice", {
          "(?i)Roundtime", "(?i)You cannot collect|can't collect|no rocks",
        }, { timeout_ms = 15000 })
        if collected.reason == "match" and collected.pattern_index == 1 then
          dr.wait_roundtime()
        end
      end
      next_collect = os.time() + 5
    end
  end
end

function M.run_client(support, options)
  local banker = valid_name(support.setting("activities.f2p_banker_name", ""))
  local banker_room = support.setting("activities.f2p_banker_room", 0)
  local bank_room = options.bank_room
  local return_platinum = options.keep_platinum
  if bank_room <= 0 then
    error("F2P sell-loot needs the hometown bank room", 0)
  end

  -- Consolidate at the teller BEFORE the banker preflight (user policy
  -- 2026-09-11: "it should always consolidate no matter what"). A cooldown
  -- or absent banker used to skip the teller too, so loose coins piled up.
  local normalized, normalize_error = normalize_coins(support, bank_room)
  if not normalized then
    error("F2P denomination consolidation failed: "
          .. tostring(normalize_error), 0)
  end

  -- No banker configured = no vault step (user 2026-09-12): the coins stay
  -- consolidated on this character. Blank name AND room both count.
  if not banker or banker_room <= 0 then
    local restored, restore_error = restore_keep(support, normalized, return_platinum)
    if not restored then
      error("F2P keep-on-hand withdrawal failed: " .. tostring(restore_error), 0)
    end
    dr.log("[sell-loot] F2P banker not configured; coins consolidated, "
           .. tostring(restored.total) .. " copper Dokoras on hand")
    return { ok = true, status = "banker_not_configured", transferred = false,
             on_hand = restored.total }
  end

  support.walk(banker_room, "the F2P banker for cooldown preflight")
  if not room_has(banker) then
    dr.log("***WARNING: F2P banker " .. banker
           .. " is not present; coins remain on this character")
    return { ok = true, status = "banker_not_present", transferred = false }
  end

  local sequence = (tonumber((dr.vars.get("sell_loot_f2p_sequence"))) or 0) + 1
  dr.vars.set("sell_loot_f2p_sequence", sequence)
  local token = tostring(os.time()) .. "-" .. tostring(sequence)
  dr.activities.set_stop_handler(function()
    send(banker, token, "CANCEL", "", 10000)
    -- The client tips its consolidated wealth to the banker; a kill
    -- between offer and accept leaves the full-wealth tip outstanding.
    dr.send("cancel tip")
  end)
  local sent = send(banker, token, "PREFLIGHT", tostring(return_platinum))
  if sent.reason ~= "sent" then
    dr.log("***WARNING: F2P vault is not running locally; coins remain on this character")
    return { ok = true, status = "vault_not_running", transferred = false }
  end
  local preflight = wait_for(banker, token, 15000)
  if preflight.kind ~= "PREFLIGHT_READY" then
    dr.log("[sell-loot] F2P preflight skipped: " .. tostring(preflight.kind)
           .. " " .. tostring(preflight.detail))
    return { ok = true, status = string.lower(preflight.kind), transferred = false }
  end

  -- Already in the banker's room with consolidated coins; no second walk.
  local requested = send(banker, token, "DEPOSIT",
                         tostring(normalized.total) .. "|"
                           .. tostring(return_platinum), 60000)
  if requested.reason ~= "sent" then
    return { ok = true, status = "vault_stopped", transferred = false }
  end
  local ready = wait_for(banker, token, 15000)
  if ready.kind ~= "READY" then
    return { ok = true, status = string.lower(ready.kind), transferred = false }
  end

  if normalized.total > 0 then
    local offered = support.command(
      "tip " .. banker .. " " .. tostring(normalized.total) .. " dokoras", {
      "(?i)You offer " .. banker .. " a tip of "
        .. tostring(normalized.total) .. " Dokoras",
      "(?i)exceeded your coin handoff limit|tip offer outstanding"
        .. "|already has a tip offer pending|don't have that much|I don't know who",
    })
    if offered.reason ~= "match" or offered.pattern_index ~= 1 then
      send(banker, token, "CANCEL", "", 10000)
      return { ok = true, status = "tip_not_offered", transferred = false }
    end
    send(banker, token, "TIP_OFFERED", tostring(normalized.total), 30000)
  end

  local done = wait_for(banker, token, 25000)
  if done.kind ~= "DONE" then
    return { ok = true, status = "return_failed", transferred = false }
  end
  local after, after_error = wealth(support)
  if not after then error("could not verify F2P return: " .. after_error, 0) end
  local expected = return_platinum * COPPER_PER_PLATINUM
  if after.total ~= expected then
    dr.log("***WARNING: expected " .. tostring(expected)
           .. " copper Dokoras after F2P return, found " .. tostring(after.total))
    return { ok = true, status = "return_mismatch", transferred = true }
  end
  return { ok = true, status = "f2p_complete", transferred = true,
           keep_platinum = return_platinum }
end

return M
