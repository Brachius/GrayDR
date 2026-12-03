-- repair-dropoff — faithful port of custom/repair-dropoff.lic
-- (baseline transcript: Tirax live run 2026-08-15, 15 tickets).
--
-- Drops off worn armor/shield with Ylono via REPAIR ALL, then hands
-- over every non-worn gear item (unless repair="never"), stowing every
-- ticket. Does not wait for repairs or retrieve them (that is
-- repair-pickup's job).
--
-- Money protocol (the .lic's, verbatim): start with exactly 100
-- platinum Dokoras; top up 20 platinum whenever Ylono needs more;
-- finish at the bank with exactly 20 platinum.
--
-- Set DEBUG=false to quiet the step-by-step narration.

local DEBUG = true

local support = dr.activity_support

local BANK_ROOM = 2014101    -- First Bank of Ilithi, Teller's Windows
local REPAIR_ROOM = 2030900  -- Waystation, Ylono's Repairs
local REPAIRER = "ylono"

local STARTING_PLAT = 100
local TOP_UP_PLAT = 20
local ENDING_PLAT = 20
local MAX_TOP_UPS = 25

local INSUFFICIENT = "need more coin"

-- ask <repairer> about repair all (worn gear, whole batch)
local ARMOR_RESPONSES = {
  success = "(?i)Ylono",
  failure = "(?i)I could not find what you were referring to"
    .. "|(?i)Ask whom|(?i)You cannot do that",
  retry = "",
}

-- give my <item> to <repairer> / give <repairer>
local ITEM_RESPONSES = {
  success = "(?i)There isn't a scratch on that"
    .. "|(?i)I don't work on those here|(?i)I don't repair those here"
    .. "|(?i)Just give it to me again"
    .. "|(?i)If you agree, give it to me again"
    .. "|(?i)You don't need to specify the object"
    .. "|(?i)I will not repair something that isn't broken"
    .. "|(?i)Please don't lose this ticket!|(?i)You hand.*Ylono"
    .. "|(?i)Lucky for you!  That isn't damaged!"
    .. "|(?i)need more coin"
    .. "|(?i)You can't hand this weapon to another person!",
  failure = "(?!)",
  retry = "",
}

local QUOTE = "(?i)just give it to me again|(?i)if you agree"
  .. "|(?i)you don't need to specify the object"
local UNDAMAGED = "(?i)isn't a scratch|(?i)isn't broken"
  .. "|(?i)isn't damaged"
local ACCEPTED = "(?i)please don't lose this ticket|(?i)you hand.*ylono"
local REFUSED = "(?i)i don't work on those here"
  .. "|(?i)i don't repair those here"
  .. "|(?i)you can't hand this weapon to another person"

local top_ups = 0

local function debug(text)
  if DEBUG then dr.log("[repair-dropoff] " .. text) end
end

local function message(text)
  dr.log("repair-dropoff: " .. text)
end

local function matches(text, pattern)
  return dr.match(pattern, text)
end

local function walk_to(room_id, label)
  debug("walking to " .. label)
  -- Shared retrying walker (lib/30-travel.lua): re-plans and tries
  -- again on route failures, go2-style, before giving up.
  return dr.travel.walk_to(room_id, label)
end

-- Role, not live state (the .lic's semantics, proven by the Tirax
-- baseline): armor/shield/brawling are WORN-ROLE gear covered by
-- REPAIR ALL — they are NEVER handed over individually, even when they
-- happen to be off the body (e.g. already at Ylono's). Weapons and
-- tools are the hand-over set.
local function hand_over_role(item)
  return item.category == "weapon" or item.category == "tool"
end

local function repair_belt_name(item)
  -- The Gear page is the sole authority (Brachius 2026-10-04): the row's Belt
  -- column says the tool is tied, the belt's own row gives the two words
  -- typed for it.
  return dr.crafting.belt_for_item(item)
end

local function restore_or_warn(item, hand_id)
  -- No unloading here: an item retrieved from a container CANNOT be
  -- loaded (the game refuses to store loaded weapons), so the attempt
  -- was pure noise (user, 2026-08-16). If a stow ever fails with an
  -- unload demand, that is an upstream problem worth surfacing loudly.
  local ok, why = dr.items.restore(item, hand_id)
  if not ok then
    message("WARNING: could not put back " .. item.description
            .. " (" .. tostring(why) .. ")")
  end
  return ok
end

local function normalize_ending_money()
  local hands = dr.hands()
  if not hands.right.empty then dr.activity_support.command("stow right") end
  if not hands.left.empty then dr.activity_support.command("stow left") end
  local ok, why = walk_to(BANK_ROOM, "the bank for coin cleanup")
  if not ok then
    message("ERROR: could not reach the bank for coin cleanup ("
            .. tostring(why) .. ")")
    return false
  end
  dr.money.top_up_platinum(ENDING_PLAT)
  return true
end

-- Graceful kill: bank the withdrawn float (up to ~100 platinum) and say
-- LOUDLY that the drop-off is incomplete — with any ticket stowed, the
-- next run's ticket gate skips every remaining item.
dr.activities.set_restore_handler(function()
  dr.wait_roundtime()
  message("GRACEFUL STOP: repair drop-off is INCOMPLETE. A stowed Ylono "
          .. "ticket makes the next drop-off run skip the remaining "
          .. "items; run repair-pickup, then repair-dropoff again.")
  if not normalize_ending_money() then
    error("repair-dropoff graceful stop: could not bank the withdrawn "
          .. "platinum; the coins are still on this character", 0)
  end
end)

local function abort_run(text, skip_money)
  message("ERROR: " .. text)
  if not skip_money then normalize_ending_money() end
  message("ABORTED: " .. text)
  error("repair-dropoff aborted: " .. text, 0)
end

-- Ticket gate (user 2026-08-26, ported from their Wrayth basic-script
-- CHECKARMOR loop): a Ylono ticket already in inventory means the repair
-- items are at the shop from a previous drop-off, and every
-- "get my <item>" below would abort the run (Brachius live, light spear).
-- Ask the game, never saved state: LOOK at the ticket, wherever it is
-- stowed. "Looking at the Ylono" = ticket present;
-- "referring to" (either punctuation) = no ticket.
-- The look itself lives in dr.equipment.repair_ticket_held (shared with
-- reconnect-recovery since 2026-09-16); this keeps the run's abort wording.
local function ticket_already_at_ylono()
  local held, why = dr.equipment.repair_ticket_held()
  if held == nil then
    abort_run((why or "Ylono ticket check failed") .. ".", true)
  end
  return held == true
end

local function stow_ticket_if_held(required, label)
  -- wait_for_ticket: 20 x 50ms in the .lic.
  local ticket = dr.items.held("ticket", 1500)
  if not ticket then
    if required then
      abort_run("Ylono accepted " .. label
                .. ", but no repair ticket appeared in hand.")
    end
    return
  end
  dr.items.command("stow my ticket", dr_item_patterns.stow)
  -- The hand EMPTYING is the verdict, not the message: wait for the
  -- ticket to leave the hand before judging (false-abort 2026-08-16).
  if not dr.items.gone("ticket", 5000) then
    abort_run("Unable to stow the repair ticket for " .. label .. ".")
  end
  debug("repair ticket stowed")
end

local function top_up_money()
  top_ups = top_ups + 1
  if top_ups > MAX_TOP_UPS then
    abort_run("Exceeded " .. MAX_TOP_UPS .. " repair-money top-ups.")
  end
  local ok, why = walk_to(BANK_ROOM, "the bank for additional money")
  if not ok then abort_run("Unable to reach the bank: " .. why, true) end
  -- The .lic's mid-run top-up adds 20 to what is left (no deposit first);
  -- the bank saying no is a hard stop (Brachius 2026-10-06).
  local drew, drew_text = dr.money.withdraw(TOP_UP_PLAT .. " platinum")
  if not drew and not dr.money.free_to_play() then abort_run("The bank would not give " .. TOP_UP_PLAT
    .. " platinum: " .. tostring(drew_text), true) end
  ok, why = walk_to(REPAIR_ROOM, "Ylono after withdrawing")
  if not ok then abort_run("Unable to return to Ylono: " .. why, true) end
end

local function drop_off_worn_gear()
  while true do
    message("Dropping off worn armor and shield.")
    local insufficient = false
    local completed_asks = 0
    while completed_asks < 2 do
      local list = {
        ARMOR_RESPONSES.success .. "|(?i)" .. INSUFFICIENT,
        ARMOR_RESPONSES.failure,
      }
      dr.items.waitrt()
      local result = dr.command("ask " .. REPAIRER .. " about repair all",
                                list, { scope = "line", timeout_ms = 10000,
                                        complete_on_prompt = false })
      if result.reason ~= "match" then
        abort_run("No response while asking Ylono to repair worn gear.")
      end
      if result.pattern_index == 2 then
        abort_run("Unexpected REPAIR ALL response: " .. result.match)
      end
      if matches(result.match, "(?i)" .. INSUFFICIENT) then
        insufficient = true
        break
      else
        completed_asks = completed_asks + 1
        dr.wait_ms(300)
      end
    end
    if insufficient then
      top_up_money()
    else
      stow_ticket_if_held(false, "worn gear")
      return
    end
  end
end

local function give_command(command, label)
  dr.items.waitrt()
  local list = { ITEM_RESPONSES.success, "(?!)" }
  local result = dr.command(command, list,
                            { scope = "line", timeout_ms = 10000,
                              complete_on_prompt = false })
  if result.reason ~= "match" then
    abort_run("No response while offering " .. label .. " to Ylono "
              .. "(reason=" .. tostring(result.reason) .. " error="
              .. tostring(result.error) .. ")")
  end
  return result.match
end

local function drop_off_item(item)
  while true do
    message("Repair item: " .. dr.items.reference(item))
    local hand, why = dr.items.acquire(item)
    if not hand then
      abort_run("Unable to retrieve configured gear item: "
                .. dr.items.reference(item)
                .. " (" .. tostring(why) .. ")")
    end

    local response = give_command(
      "give my " .. dr.items.reference(item) .. " to " .. REPAIRER,
      item.description)

    if matches(response, UNDAMAGED) then
      restore_or_warn(item, hand.id)
      return
    elseif matches(response, QUOTE) then
      local acceptance = give_command("give " .. REPAIRER,
                                      item.description)
      if matches(acceptance, ACCEPTED) then
        stow_ticket_if_held(true, item.description)
        return
      elseif matches(acceptance, "(?i)" .. INSUFFICIENT) then
        restore_or_warn(item, hand.id)
        top_up_money()
        -- loop: retry this item
      elseif matches(acceptance, UNDAMAGED) then
        restore_or_warn(item, hand.id)
        return
      else
        abort_run("Unexpected approval response for " .. item.description
                  .. ": " .. acceptance)
      end
    elseif matches(response, ACCEPTED) then
      stow_ticket_if_held(true, item.description)
      return
    elseif matches(response, "(?i)" .. INSUFFICIENT) then
      restore_or_warn(item, hand.id)
      top_up_money()
      -- loop: retry this item
    elseif matches(response, REFUSED) then
      abort_run("Ylono refused configured gear item " .. item.description
                .. ": " .. response)
    else
      abort_run("Unexpected response for " .. item.description .. ": "
                .. response)
    end
  end
end

-- ==== run ====

message("Ylono repair drop-off: starting.")

if ticket_already_at_ylono() then
  message("A Ylono repair ticket is already stowed - the repair items are "
          .. "at the shop. Skipping drop-off; repair-pickup collects them.")
  return { ok = true, status = "skipped_ticket_pending", top_ups = 0 }
end

local gear, gear_error = dr.gear.list()
if not gear then
  abort_run("Gear configuration unavailable: " .. tostring(gear_error),
            true)
end
if #gear.items == 0 then
  abort_run("No gear is configured; run Autodetect and Save gear first.",
            true)
end

-- Shield of Light comes off before the shield goes in for repair (user
-- rule 2026-09-07). With no real shield worn, SOL conjures a luminous
-- shield into the left hand on every refresh; that is what blocked
-- repair-pickup on 2026-09-03. The real shield is still worn at this
-- point, so no conjured shield can exist yet. Released ONLY when the
-- Active Spells window lists it (shared helper; junk-command audit
-- 2026-09-27 - the blind send drew "Release what?" on every non-Cleric).
dr.activity_support.release_shield_of_light()

if not dr.items.hands_empty() then
  abort_run("Empty both hands before starting.", true)
end

-- Hand-over set: weapons and tools only (armor/shield/brawling are
-- REPAIR ALL's domain by role). skip_repair maps to repair="never"
-- (user decision 2026-08-16).
local repair_items = {}
local tongs_item = nil
local has_shovel_form = false
for _, item in ipairs(gear.items) do
  if item.noun == "tongs" then tongs_item = item end
end
for _, item in ipairs(gear.items) do
  if item.repair ~= "never" and hand_over_role(item) then
    local candidate = item
    -- Adjustable tongs: shovel and tongs are ONE physical item; repair
    -- it once, as the tongs (the .lic's transform dedup).
    if gear.adjustable_tongs
        and (item.noun == "shovel" or item.noun == "tongs") then
      if item.noun == "shovel" then
        if not tongs_item then
          abort_run("adjustable_tongs is set and a shovel is configured, "
                    .. "but no tongs gear entry exists.", true)
        end
        has_shovel_form = true
        candidate = nil  -- the tongs entry covers this physical item
      end
    end
    if candidate then
      local belt_name = repair_belt_name(candidate)
      candidate = {
        description = candidate.description,
        adjective = candidate.adjective,
        noun = candidate.noun,
        category = candidate.category,
        worn = false,
        tied = belt_name ~= nil,
        -- The belt row's adjective plus noun.
        belt_noun = belt_name,
      }
      repair_items[#repair_items + 1] = candidate
    end
  end
end
debug(#repair_items .. " non-worn items to hand over"
      .. (has_shovel_form and " (tongs covers the shovel form)" or ""))

local ok, why = walk_to(BANK_ROOM, "the bank")
if not ok then abort_run("Unable to reach the bank: " .. why, true) end
dr.money.top_up_platinum(STARTING_PLAT)

ok, why = walk_to(REPAIR_ROOM, "Ylono")
if not ok then abort_run("Unable to reach Ylono: " .. why, true) end

-- Each hand-over must finish whole (give -> quote -> accept -> ticket
-- stowed); a graceful kill lands only between items.
support.suppress_graceful_checkpoint(true)
local worn_ok, worn_error = pcall(drop_off_worn_gear)
support.suppress_graceful_checkpoint(false)
if not worn_ok then error(worn_error, 0) end
support.graceful_checkpoint()

for _, item in ipairs(repair_items) do
  support.suppress_graceful_checkpoint(true)
  local item_ok, item_error = pcall(drop_off_item, item)
  support.suppress_graceful_checkpoint(false)
  if not item_ok then error(item_error, 0) end
  support.graceful_checkpoint()
end

message("All repair items have been dropped off.")
normalize_ending_money()
message("Ylono repair drop-off complete. Ending with 20 platinum Dokoras.")

return {
  ok = true,
  status = "complete",
  top_ups = top_ups,
}
