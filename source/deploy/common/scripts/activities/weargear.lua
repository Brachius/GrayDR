-- weargear: put a configured gear set back on, from wherever the pieces
-- are (user request 2026-09-14).
--
--   .weargear            -> re-wear the "standard" set
--   .weargear <set>      -> re-wear that set instead
--   .weargear help
--
-- Why this exists. When a script dies between stripping your armour and
-- putting it back, you are left in your underwear with fourteen pieces in
-- a satchel. It happened on 2026-09-14: pick.lua's failure cleanup DID
-- run, but both hands were full of a pestle and a casket, so every single
-- "get" came back "You need a free hand to pick that up" and nothing went
-- back on.
--
-- Deliberately NOT equipment.wear_equipment_set. That one is a
-- reconciler: it resolves every configured entry up front and refuses the
-- whole job if even one fails to resolve, then takes an INV COMBAT
-- snapshot and REMOVES anything worn that is not in the target set. That
-- is correct before a hunt. It is the wrong shape for digging yourself
-- out of a hole, where you want each piece attempted on its own and a
-- failure on one to cost you only that one.
--
-- Hands are not managed here (user directive 2026-09-14): one free hand
-- is enough to run, both hands full means it simply does not run. It will
-- never stow something for you.
local context = ... or {}
local support = dr.activity_support
local equipment = dr.equipment

local argv = support.argv(context)
local first = tostring(argv[1] or "")

if string.lower(first) == "help" then
  dr.log("weargear: re-wear a configured gear set from wherever the pieces are")
  dr.log("  .weargear          put the 'standard' set back on")
  dr.log("  .weargear <set>    put that gear set on instead")
  dr.log("  needs at least one free hand; it never stows anything for you")
  return { ok = true, status = "help" }
end

local set_name = (first ~= "" and first) or "standard"

local set_list = equipment.gear_set(set_name)
if type(set_list) ~= "table" or #set_list == 0 then
  dr.log("weargear: no '" .. set_name .. "' gear set is configured "
         .. "(Configuration Studio: Gear page).")
  return { ok = true, status = "no_gear_set", gear_set = set_name }
end

-- One free hand is enough. Both full and it does nothing at all.
local hands = dr.hands()
if not hands.right.empty and not hands.left.empty then
  dr.log("weargear: both hands are full (" .. tostring(hands.right.text)
         .. " / " .. tostring(hands.left.text)
         .. "). Put something away and run it again.")
  return { ok = true, status = "hands_full", gear_set = set_name }
end

-- What is already on. Skipping these matters: wear_item on an item the
-- gear list calls "worn" starts by REMOVING it, so re-wearing something
-- already on costs a pointless remove/wear cycle and its roundtime.
local worn_now = equipment.get_combat_items()
if type(worn_now) ~= "table" then worn_now = {} end

-- Forward only: an entry that does not resolve is reported and skipped,
-- never a reason to abandon the other thirteen pieces.
local wanted, unresolved = {}, {}
for _, description in ipairs(set_list) do
  local item = equipment.item_by_desc(description)
  if item then
    wanted[#wanted + 1] = item
  else
    unresolved[#unresolved + 1] = tostring(description)
  end
end

local put_on, already, failed = 0, 0, {}
for _, item in ipairs(wanted) do
  local on = false
  for _, description in ipairs(worn_now) do
    if item:matches(description) then on = true break end
  end
  if on then
    already = already + 1
  -- Not on the worn list just read: no "remove my ..." try first (it
  -- only ever answered "Remove what?", Brachius 2026-10-04).
  elseif equipment.wear_item(item, { not_worn = true }) then
    put_on = put_on + 1
  else
    failed[#failed + 1] = item:short_name()
  end
end

local summary = "weargear: " .. put_on .. " put on, " .. already .. " already worn"
if #failed > 0 then
  summary = summary .. ", " .. #failed .. " failed"
end
dr.log(summary)
if #failed > 0 then
  dr.log("weargear: could not wear " .. table.concat(failed, ", "))
end
if #unresolved > 0 then
  dr.log("weargear: not in your gear list, skipped: "
         .. table.concat(unresolved, ", "))
end

return {
  ok = true,
  status = (#failed == 0 and #unresolved == 0) and "complete" or "incomplete",
  gear_set = set_name, worn = put_on, already_worn = already,
  failed = failed, unresolved = unresolved,
}
