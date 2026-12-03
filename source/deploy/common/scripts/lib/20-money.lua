-- dr.money — banking helpers (the DRCM niche, trimmed to what the
-- repair workflow needs; grows as scripts need more).
-- Baseline evidence: repair-dropoff.lic + live Tirax run 2026-08-15.

dr.money = dr.money or {}

-- Teller exchanges. Deposit confirms with the clerk/ledger line;
-- withdraw confirms with the counted-out line. "...wait" rebuffs are
-- retried by dr.items.command.
local bank_patterns = {
  deposit = {
    success = "(?i)you drop all your|she counts them carefully"
      .. "|records the deposit|You hand the clerk"
      .. "|(?i)you don't have any"
      -- F2P cap: the teller refuses over 10 platinum. Answered, not a
      -- failure, and never a wait (Croflux 2026-09-18: 24 s of retries).
      .. "|(?i)maximum balance I can permit",
    failure = "(?i)there is no bank here|(?i)you have no account",
    retry = "",
  },
  withdraw = {
    success = "(?i)the clerk counts out|(?i)hands you"
      .. "|(?i)you withdraw",
    failure = "(?i)you don't have that much|(?i)your balance is"
      .. "|(?i)there is no bank here|(?i)you have no account"
      .. "|(?i)the clerk glares|Hey!\\s+Slow down"
      -- Too large a pile of one coin (Tirax 2026-10-06, 199910 copper).
      .. "|(?i)can't withdraw that much at once",
    retry = "",
  },
}

-- The teller's "not right now" answers. Lich's get_money_from_bank pauses
-- 15 seconds on these and sends the withdraw again (Braxa 2026-10-05: the
-- withdraw went out 2 ms after the deposit answer and drew 'The clerk
-- glares at you. "I don't know what you think you're doing Braxa, but I
-- don't like it much."'). Lich loops for ever; Brachius: 10 tries at most.
local TELLER_NOT_NOW = "(?i)the clerk glares|Slow down"
local WITHDRAW_TRIES = 10
local WITHDRAW_PAUSE_MS = 15000

-- Deposits everything. Must be standing at a teller.
function dr.money.deposit_all()
  local outcome, text = dr.items.command("deposit all",
                                      bank_patterns.deposit,
                                      { timeout_ms = 8000 })
  return outcome ~= "failure", text
end

-- Withdraws e.g. "100 plat dok" / "20 plat dok" (exact .lic phrasing).
function dr.money.withdraw(amount)
  local outcome, text
  for attempt = 1, WITHDRAW_TRIES do
    outcome, text = dr.items.command("withdraw " .. amount,
                                     bank_patterns.withdraw,
                                     { timeout_ms = 8000 })
    if outcome ~= "failure"
        or not dr.match(TELLER_NOT_NOW, tostring(text or "")) then
      break
    end
    if attempt < WITHDRAW_TRIES then
      dr.log("[money] the clerk refused 'withdraw " .. tostring(amount)
             .. "' for now (try " .. attempt .. " of " .. WITHDRAW_TRIES
             .. "); trying again in 15 seconds")
      dr.wait_ms(WITHDRAW_PAUSE_MS)
    end
  end
  return outcome == "success", text
end

-- Returns the on-hand total shown by WEALTH in the selected copper currency.
-- DRCM.check_wealth: `wealth <currency>`, exactly as Lich sends it
-- (aligned 2026-08-18 from the Brachius workorders transcript).
function dr.money.wealth_copper(currency)
  currency = tostring(currency or "Dokoras")
  -- A Debt line ends in the same "(N copper <Currency>)" shape and is
  -- refused (Ratti 2026-09-14; sell-loot-f2p's rule, shared here 2026-09-27).
  local result = dr.command("wealth " .. string.lower(currency), {
    "(?i)^(?!.*\\bowe\\b).*\\((\\d+) copper " .. currency .. "\\)",
    "(?i)No " .. currency,
  }, {
    scope = "line", timeout_ms = 12000,
    maximum_buffer_characters = 16384, maximum_diagnostic_lines = 80,
  })
  if result.reason ~= "match" then
    return nil, "wealth command failed: " .. tostring(result.reason)
  end
  if result.pattern_index == 1 then
    return tonumber(result.captures and result.captures[2]) or 0
  end
  return 0
end

-- The ONE way money is fetched (Brachius 2026-10-06): at the bank, DEPOSIT ALL,
-- then WITHDRAW <n> PLATINUM - whole platinum only, never a copper
-- shortfall (Tirax asked for "withdraw 199910 copper dokoras" and the clerk
-- refused). The bank pays in its own coin, so no currency word. Not getting
-- the money is a hard stop. bank_room nil = already at the teller.
-- Free-to-play accounts (Character page subscription F2P). Their bank caps
-- deposits at 10 platinum, so DEPOSIT ALL / WITHDRAW are refused nearly
-- every time; for them the clerk's answer is not checked (Brachius 2026-10-07).
function dr.money.free_to_play()
  return tostring((dr.settings.get("character.subscription_tier")) or "") == "f2p"
end

function dr.money.top_up_platinum(platinum, bank_room)
  platinum = tonumber(platinum)
  if not platinum or platinum < 1 or platinum ~= math.floor(platinum) then
    error("FATAL: money is only withdrawn in whole platinum; asked for "
          .. tostring(platinum), 0)
  end
  if bank_room then
    local ok, walk_why = dr.travel.walk_to(tonumber(bank_room), "the bank for coins")
    if not ok then
      error("FATAL: could not reach the bank for coins: " .. tostring(walk_why), 0)
    end
  end
  if dr.spells and dr.spells.release_invisibility then dr.spells.release_invisibility() end
  if dr.money.free_to_play() then
    dr.money.deposit_all()
    dr.money.withdraw(string.format("%d platinum", platinum))
    dr.log("[money] F2P: deposit all, withdraw " .. platinum
           .. " platinum; the clerk's answers are not checked")
    return true
  end
  local deposited, deposit_text = dr.money.deposit_all()
  if not deposited then
    error("FATAL: DEPOSIT ALL failed: " .. tostring(deposit_text), 0)
  end
  local ok, text = dr.money.withdraw(string.format("%d platinum", platinum))
  if not ok then
    error("FATAL: the bank would not give " .. platinum .. " platinum: "
          .. tostring(text), 0)
  end
  return true
end

-- A script needs `amount` copper on hand. Enough already: nothing. Short:
-- top up to keep_platinum (the character's setting), or to the whole
-- platinum the need rounds up to when that is more. Hard stop on failure.
function dr.money.ensure_copper_on_hand(amount, bank_room, currency, keep_platinum)
  amount = tonumber(amount) or 0
  local current, why = dr.money.wealth_copper(currency or "Dokoras")
  if current == nil then
    error("FATAL: could not read WEALTH before buying: " .. tostring(why), 0)
  end
  if current >= amount then return true end
  local platinum = math.max(math.ceil(amount / 10000),
                            math.floor(tonumber(keep_platinum) or 0), 1)
  return dr.money.top_up_platinum(platinum, bank_room)
end

-- Money-changer exchange, e.g. exchange("1 silver dok", "kronar"). Live
-- reply (user 2026-09-16): "You hand your 1 silver Dokoras to the
-- money-changer.  After collecting a modest fee, he hands you 1 silver,
-- 3 bronze, and 1 copper Kronars." Must be standing at a money-changer.
local exchange_patterns = {
  success = "(?i)hands you",
  failure = "(?i)you don't have that much|(?i)you don't have any"
    .. "|(?i)there is no money-changer|(?i)there is no bank here"
    .. "|(?i)I could not find|(?i)what were you referring to",
  retry = "",
}
function dr.money.exchange(spend, to_currency)
  local outcome, text = dr.items.command(
    "exchange " .. tostring(spend) .. " to " .. tostring(to_currency),
    exchange_patterns, { timeout_ms = 8000 })
  return outcome == "success", text
end

-- Where a character can change money without an account: the town's
-- money-changer when the facts name one, else its bank (Shard's changer
-- is the room beside the bank, as sell-loot already knows).
local EXCHANGE_ROOMS = { Shard = 2014102 }

-- "1 silver dok" -> "Dokoras" (the WEALTH name of the coin being spent).
local function currency_of_spend(spend)
  local text = string.lower(tostring(spend or ""))
  if string.find(text, "dok", 1, true) then return "Dokoras" end
  if string.find(text, "lir", 1, true) then return "Lirums" end
  if string.find(text, "kron", 1, true) then return "Kronars" end
  return nil
end

local function exchange_room(town_name)
  local town = dr.services and dr.services.town and dr.services.town(town_name)
  if not town then return nil end
  return EXCHANGE_ROOMS[town.town or town_name] or town.exchange or town.bank, town
end

-- Settles the fares travel reported on a planned route
-- (dr.travel.route(...).fares) BEFORE the trip, the 2026-09-16 band-aid
-- for the Segoltha ferry: hold at least the trip's coppers in the fare
-- currency, else go to a money-changer and spend the fare's `exchange`
-- amount of our own coin, withdrawing it first at our bank when on-hand
-- coin is under the fare's minimum. The changer is chosen so the way
-- there has no fare of its own (home town first, then the fare's own
-- Zoluren side), which is what keeps this from recursing.
-- Returns true, or false + reason (the caller stops loudly).
function dr.money.ensure_fares(fares, options)
  options = options or {}
  if type(fares) ~= "table" or #fares == 0 then return true end
  local needed = {}   -- currency -> copper for the whole trip
  local exchange_for = {}
  for _, fare in ipairs(fares) do
    local currency = string.lower(tostring(fare.currency or ""))
    if currency ~= "" then
      local copper = (tonumber(fare.copper) or 0) * (fare.round_trip ~= false and 2 or 1)
      needed[currency] = (needed[currency] or 0) + copper
      if type(fare.exchange) == "table" then exchange_for[currency] = fare.exchange end
    end
  end
  local walk = options.walk or dr.travel.walk_to
  local route = options.route or dr.travel.route
  local here = tonumber((dr.field("room") or {}).number)
  for currency, copper in pairs(needed) do
    local have, why = dr.money.wealth_copper(currency)
    if have == nil then return false, why end
    if have < copper then
      local exchange = exchange_for[currency]
      if not exchange or not exchange.spend then
        return false, string.format(
          "%d copper %s needed for the trip, %d on hand, and the fare has no exchange rule",
          copper, currency, have)
      end
      -- A changer whose route carries no fare: home town, then any
      -- other candidate the caller names.
      local home = options.home_town
        or (dr.activity_support and dr.activity_support.setting
            and dr.activity_support.setting("character.home_town", nil))
      local candidates = { home }
      for _, name in ipairs(options.fallback_towns or { "Crossing" }) do
        candidates[#candidates + 1] = name
      end
      local changer, changer_town
      for _, town_name in ipairs(candidates) do
        local room, town = exchange_room(town_name)
        if room then
          local plan = here and route({ from = here, to = room }) or nil
          local toll_free = plan == nil or (plan.ok and #(plan.fares or {}) == 0)
            or plan.reason == "already_at_destination"
          if toll_free then
            changer, changer_town = room, town
            break
          end
        end
      end
      if not changer then
        return false, "no money-changer reachable without paying a fare first"
      end
      -- Our own coin to spend: withdraw it first when short (home bank only).
      local minimum = tonumber(exchange.minimum_copper) or 0
      local own_total = currency_of_spend(exchange.spend)
        or changer_town.currency_label or "Dokoras"
      local own, own_why = dr.money.wealth_copper(own_total)
      if own == nil then return false, own_why end
      if own < minimum then
        if not exchange.withdraw then
          return false, string.format("only %d copper %s on hand and no withdraw rule", own, own_total)
        end
        local home_town = home and dr.services.town(home) or nil
        if not home_town or not home_town.bank then
          return false, "no home bank to withdraw from"
        end
        local ok, walk_why = walk(tonumber(home_town.bank), "the bank for ferry money")
        if not ok then return false, walk_why end
        local drew, draw_text = dr.money.withdraw(exchange.withdraw)
        if not drew then return false, "withdraw failed: " .. tostring(draw_text) end
        here = tonumber((dr.field("room") or {}).number)
      end
      local ok, walk_why = walk(tonumber(changer), "the money-changer for the ferry fare")
      if not ok then return false, walk_why end
      local changed, change_text = dr.money.exchange(exchange.spend, currency)
      if not changed then return false, "exchange failed: " .. tostring(change_text) end
      local after, after_why = dr.money.wealth_copper(currency)
      if after == nil then return false, after_why end
      if after < copper then
        return false, string.format("still short after the exchange: %d of %d copper %s",
                                    after, copper, currency)
      end
      dr.log(string.format("[money] fare ready: %d copper %s on hand for the trip", after, currency))
    end
  end
  return true
end
