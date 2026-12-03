-- repair-pickup — faithful port of custom/repair-pickup.lic.
--
-- Gives every Ylono ticket back, waits when a repair is not ready,
-- stores ordinary returned gear (tie for belt tools, stow otherwise),
-- and handles the worn-gear repair sack: every worn-role configured
-- item is attempted from the sack and WORN, the sack must explicitly
-- report empty, and only then is it thrown in Ylono's waste bucket.
-- A sack that cannot be proven empty is a FATAL stop with the sack
-- left in hand for inspection.
--
-- No weapon unloading anywhere (user directive 2026-08-16).
-- This script does not leave Ylono's room.

local DEBUG = true

-- Gear recovery (Brachius 2026-09-25): hunt's combat-gear boundary found
-- configured gear not worn and started this pickup to collect it. Only
-- then does the pickup end by checking that the standard combat set is
-- worn; a failure is the hard stop (no second pickup, no loop). Every
-- other run (master-train's after-hunt pickup, a manual run) never checks.
local context = ... or {}
local gear_recovery = context.gear_recovery == true

local REPAIR_ROOM = 2030900  -- Waystation, Ylono's Repairs
local REPAIRER = "ylono"

local TICKET_NOT_READY = "(?i)isn't gonna be done|(?i)almost done,"
local GIVE_TICKET_SUCCESS = "(?i)^You hand|(?i)takes your ticket"
-- Every refusal is a fatal stop. Each is anchored to the line's start
-- (the game's own words, or Ylono speaking) so another player's line
-- never matches: "You cannot" matched "Chelseah murmurs something under
-- her breath you cannot quite hear" (Jang 2026-10-15). The wordings are
-- Brachius's live answers from giving to Ylono.
local GIVE_TICKET_FAILURE = "(?i)^What were you referring to"
  .. "|(?i)^What is it you're trying to give"
  .. "|(?i)^Ylono .*I don't repair those here"
  .. "|(?i)^Ylono .*I will not repair something that isn't broken"
-- Anchored to the full rummage response: a bare "there is nothing"
-- could be matched by ambient speech and falsely authorize disposal
-- (the gear in this sack is irreplaceable — user, 2026-08-16).
local SACK_EMPTY =
  "(?i)^You rummage through .* but there is nothing in there"
local SOL_SPELL = "Shield of Light"
local SOL_SHIELD_FORM = "(?i)\\b(target|oval|tower) shield\\b"

local fatal_error

local function debug(text)
  if DEBUG then dr.log("[repair-pickup] " .. text) end
end

local function message(text)
  dr.log("repair-pickup: " .. text)
end

local function matches(text, pattern)
  return dr.match(pattern, text)
end

fatal_error = function(reason)
  message("============================================================")
  message("FATAL ERROR: YLONO REPAIR PICKUP STOPPED")
  message("Reason: " .. reason)
  message("Any item currently held has been left in hand for inspection.")
  message("============================================================")
  error("repair-pickup stopped: " .. reason, 0)
end

local function fatal_nonempty_sack(reason)
  message("============================================================")
  message("FATAL ERROR: YLONO REPAIR SACK IS NOT CONFIRMED EMPTY")
  message("THE SACK HAS NOT BEEN THROWN INTO THE BUCKET.")
  message("Reason: " .. reason)
  message("Inspect the sack manually before doing anything else.")
  message("============================================================")
  error("repair-pickup stopped: repair sack not confirmed empty", 0)
end

local function walk_to_ylono()
  debug("walking to Ylono")
  -- Shared retrying walker (lib/30-travel.lua): re-plans and tries
  -- again on route failures, go2-style, before giving up.
  local ok, why = dr.travel.walk_to(REPAIR_ROOM, "Ylono")
  if not ok then
    fatal_error("Unable to reach Ylono's repair room: " .. tostring(why))
  end
end

local function held_non_ticket()
  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side]
    if not hand.empty
        and not matches(hand.text, "(?i)\\bticket\\b") then
      return hand
    end
  end
  return nil
end

-- Shield of Light: before pickup, any shield-form object in hand while
-- SOL is active is generated. The physical shield is still with Ylono.
local function dismiss_generated_sol_shield()
  local active = dr.active_spells()
  local sol_active = false
  for _, spell in ipairs(active) do
    if spell.name == SOL_SPELL then sol_active = true end
  end
  if not sol_active then return end

  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side]
    if not hand.empty and matches(hand.text, SOL_SHIELD_FORM) then
      message("Generated Shield of Light object detected ("
              .. hand.text .. "); releasing SOL before pickup.")
      dr.activity_support.command("release sol")
      for _ = 1, 3 do
        dr.wait_ms(1000)
        local check = dr.hands()
        local still = false
        for _, s in ipairs({ "right", "left" }) do
          if not check[s].empty and matches(check[s].text, SOL_SHIELD_FORM) then
            still = true
          end
        end
        if not still then return end
      end
      fatal_error("Shield of Light was released, but its generated "
                  .. "shield object is still present.")
    end
  end
end

-- Returns the held hand for the repaired item Ylono handed back
-- (anything in hand that is not a ticket), or nil after 10s.
local function wait_for_returned_item()
  local waited = 0
  while waited <= 10000 do
    local hand = held_non_ticket()
    if hand then return hand end
    dr.wait_ms(250)
    waited = waited + 250
  end
  return nil
end

local function redeem_ticket()
  while true do
    dr.items.waitrt()
    local list = {
      TICKET_NOT_READY,
      GIVE_TICKET_SUCCESS,
      GIVE_TICKET_FAILURE,
    }
    local result = dr.command("give my ticket to " .. REPAIRER, list,
                              { scope = "line", timeout_ms = 10000,
                                complete_on_prompt = false })
    if result.reason ~= "match" then
      fatal_error("No response while giving a ticket to Ylono (reason="
                  .. tostring(result.reason) .. ")")
    end
    if result.pattern_index == 1 then
      debug("repair not ready; waiting 10s")
      dr.wait_ms(10000)
    elseif result.pattern_index == 3 then
      fatal_error("Ylono did not accept the ticket: " .. result.match)
    else
      local hand = wait_for_returned_item()
      if not hand then
        fatal_error("Ylono accepted the ticket, but no repaired item "
                    .. "appeared in hand.")
      end
      return hand
    end
  end
end

-- Finds the configured gear item matching a returned description; the
-- .lic fatals when a returned item is not configured gear.
-- Lich Item#short_regex semantics (standing rule, 2026-08-27): an entry
-- with an adjective matches only "\badjective.*\bnoun"; only an
-- adjectiveless entry may match on its bare noun. A bare-noun fallback
-- here filed Dehaka's returned forging hammer as his throwing hammer.
local function configured_item_for(text, gear)
  for _, item in ipairs(gear.items) do
    local noun = tostring(item.noun or "")
    local adjective = tostring(item.adjective or "")
    if noun ~= "" then
      local pattern
      if adjective ~= "" then
        pattern = "(?i)\\b" .. adjective .. ".*\\b" .. noun
      else
        pattern = "(?i)\\b" .. noun
      end
      if dr.match(pattern, text) then return item end
    end
  end
  return nil
end

local function repair_belt_name(item)
  -- The Gear page is the sole authority (Brachius 2026-10-04): the row's Belt
  -- column says the tool is tied, the belt's own row gives the two words
  -- typed for it.
  return dr.crafting.belt_for_item(item)
end

local function store_returned_item(hand, gear)
  local item = configured_item_for(hand.text, gear)
  if not item then
    fatal_error("Returned repair item is not present in configured "
                .. "gear: " .. hand.text)
  end
  local belt_name = repair_belt_name(item)
  local plan = {
    worn = false,
    tied = belt_name ~= nil,
    -- The belt row's adjective plus noun, never the full inventory
    -- description or bare noun.
    belt_noun = belt_name,
  }
  local ok, why = dr.items.restore(plan, hand.id)
  if not ok then
    fatal_error("Unable to return repaired item to its storage: "
                .. hand.text .. " (" .. tostring(why) .. ")")
  end
  debug("stored: " .. hand.text)
end

local function worn_role(item)
  return item.category == "armor" or item.category == "shield"
      or item.category == "brawling"
end

-- Sack list = worn-role AND damageable, derived from gear-rules.yaml:
-- no-damage categories (ordinary brawling) can never be in the sack,
-- parry devices are the exception and always can. NO per-item flags,
-- NO probe commands for items that cannot be there (user, 2026-08-16).
local gear_rules = dr.gear.rules()
local function in_list(list, value)
  for _, entry in ipairs(list or {}) do
    if entry == value then return true end
  end
  return false
end

local function damageable(item)
  if in_list(gear_rules.parry_device_nouns, item.noun) then
    return true
  end
  return not in_list(gear_rules.no_damage_categories, item.category)
end

local function process_repair_sack(gear)
  message("Ylono returned the worn-gear repair sack.")

  for _, item in ipairs(gear.items) do
    if worn_role(item) and damageable(item) and item.repair ~= "never" then
      local ref = dr.items.reference(item)
      local result
      while true do
        dr.items.waitrt()
        local list = {
          dr_item_patterns.get.success,
          dr_item_patterns.get.failure,
        }
        result = dr.command("get my " .. ref .. " from my sack", list,
                            { scope = "line", timeout_ms = 10000,
                              complete_on_prompt = false })
        if result.reason ~= "match" then
          fatal_nonempty_sack("No response while checking the repair "
                              .. "sack for " .. ref .. ".")
        end
        break
      end
      local hand = dr.items.held(item.noun, 1500)
      if hand then
        local ok = dr.items.restore({ worn = true }, hand.id)
        if not ok then
          fatal_nonempty_sack("Removed " .. ref .. " from the repair "
                              .. "sack but could not wear it.")
        end
        debug("re-wore: " .. item.description)
      elseif result.pattern_index ~= 2 then
        fatal_nonempty_sack("The game reported success retrieving "
                            .. ref .. ", but it did not appear in hand.")
      end
    end
  end

  -- The sack MUST explicitly report empty before disposal.
  dr.items.waitrt()
  local rummage = dr.command("rummage in my sack",
                             { SACK_EMPTY,
                               "(?i)^You rummage through"
                                 .. "|(?i)^In the .* you see",
                               "(?i)^I could not find"
                                 .. "|(?i)^I don't know what"
                                 .. "|(?i)You don't seem to be able" },
                             { scope = "line", timeout_ms = 10000,
                               complete_on_prompt = false })
  if rummage.reason ~= "match" then
    fatal_nonempty_sack("No recognizable response was received while "
                        .. "checking whether the repair sack was empty.")
  end
  if rummage.pattern_index == 2 then
    fatal_nonempty_sack("Repair sack contents were detected: "
                        .. rummage.match)
  end
  if rummage.pattern_index == 3 then
    fatal_nonempty_sack("Unable to inspect the repair sack: "
                        .. rummage.match)
  end

  local discard = dr.items.command("put my sack in bucket",
                                dr_item_patterns.stow)
  if not dr.items.gone("sack", 5000) then
    fatal_error("The empty repair sack is still in hand after the "
                .. "bucket command (" .. tostring(discard) .. ").")
  end
  message("Empty repair sack discarded.")
end

-- ==== run ====

local support = dr.activity_support

-- Hard-stop backstop: never touch the hands here — this gear is
-- irreplaceable and must be inspected, never blind-stowed.
dr.activities.set_stop_handler(function()
  local hands = dr.hands()
  if not hands.right.empty or not hands.left.empty then
    message("***WARNING*** repair-pickup was interrupted with an item "
            .. "or the repair sack in hand. Inspect before rerunning; "
            .. "do NOT stow the sack blindly.")
  end
end)

message("Ylono repair pickup: starting.")

local gear, gear_error = dr.gear.list()
if not gear then
  fatal_error("Gear configuration unavailable: " .. tostring(gear_error))
end

dismiss_generated_sol_shield()

if not dr.items.hands_empty() then
  fatal_error("Empty both hands before starting.")
end

walk_to_ylono()

while true do
  dr.items.waitrt()
  local list = {
    dr_item_patterns.get.success,
    dr_item_patterns.get.failure,
  }
  local result = dr.command("get my ylono ticket", list,
                            { scope = "line", timeout_ms = 10000,
                              complete_on_prompt = false })
  if result.reason ~= "match" then
    fatal_error("No response while retrieving a ticket (reason="
                .. tostring(result.reason) .. ")")
  end
  do
    local ticket = dr.items.held("ticket", 1500)
    if not ticket then
      break  -- no more tickets
    end
    debug("repair ticket retrieved")
    -- A redeemed ticket's item must reach its proper home before a
    -- graceful kill may land — the sack span especially (worn armor is
    -- re-worn piece by piece out of the sack). Kills land only between
    -- tickets, where state is clean.
    support.suppress_graceful_checkpoint(true)
    local ticket_ok, ticket_error = pcall(function()
      local returned = redeem_ticket()
      if matches(returned.text, "(?i)\\bsack\\b") then
        process_repair_sack(gear)
      else
        store_returned_item(returned, gear)
      end
    end)
    support.suppress_graceful_checkpoint(false)
    if not ticket_ok then error(ticket_error, 0) end
    support.graceful_checkpoint()
  end
end

message("Ylono repair pickup complete. No repair tickets remain.")

if gear_recovery then
  local worn, worn_error = pcall(dr.equipment.ensure_standard_combat_gear)
  if not worn then
    fatal_error("gear recovery: the pickup is done but combat gear is still "
                .. "not worn (" .. tostring(worn_error) .. ")")
  end
  message("gear recovery: combat gear is worn; back to the hunt.")
end

return {
  ok = true,
  status = "complete",
}
