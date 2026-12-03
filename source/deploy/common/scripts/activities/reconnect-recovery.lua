-- reconnect-recovery -- the cleanup run after GrayDR reconnects a
-- character that was dropped mid-script, BEFORE master-train resumes.
--
-- Every step is a shared helper the live scripts already use, and every
-- step is judged by the game's reply, never assumed:
--   1. stand                      support.fix_standing (IconSTANDING)
--   2. stow feet until nothing    hunting-buddy.lic:261 loop —
--      is at the feet             bput 'stow feet' /You pick up/ /Stow what/
--                                 while the answer is "You pick up"
--   3. unload a held loaded       equipment.unload_weapon, for a held
--      bow/crossbow               ranged weapon that is NOT in the gear
--                                 list; a listed one is unloaded by
--                                 return_held_gear inside step 4 (one
--                                 unload per weapon — a second "unload"
--                                 would be a junk command)
--   4. empty the hands through    equipment.empty_hands: held gear goes
--      the gear routing           back to its home, everything else is
--                                 stowed. false = HARD STOP naming the
--                                 hand contents: a half-worked crafting
--                                 item in hand is the user's decision
--   5. re-wear the standard set   equipment.wear_equipment_set("standard")
--                                 only when a standard set is configured;
--                                 a set that cannot be worn is a hard stop
--   6. { ok = true, status = "complete", ... } with what was done
--
-- With a crafting record present (dr.vars "craft_in_progress"): stand,
-- then stop with status "crafting_record" - steps 2 to 5 are skipped so
-- the workorders check at master-train startup sees the true state.
--
-- In combat at the start (a live NPC in the room that is not in
-- ignored_npcs — the DRRoom.npcs - ignored test DRC.retreat uses): never
-- fight, never retreat; run steps 1-4 and report status = "in_combat" so
-- the caller lets hunt take over. In that case a failed stand is reported
-- (hunt's own fix_standing loop owns it), not raised.

local context = ... or {}
local support = dr.activity_support
local equipment = dr.equipment

local steps = {}
local function note(step, detail)
  steps[#steps + 1] = { step = step, detail = detail }
  dr.log("reconnect-recovery: " .. step .. " - " .. tostring(detail))
end

local function hand_contents()
  local hands = dr.hands()
  local parts = {}
  if not hands.left.empty then
    parts[#parts + 1] = "left: " .. tostring(hands.left.text)
  end
  if not hands.right.empty then
    parts[#parts + 1] = "right: " .. tostring(hands.right.text)
  end
  if #parts == 0 then return "both hands empty" end
  return table.concat(parts, ", ")
end

-- DRRoom.npcs - ignored_npcs: live NPC nouns, the configured ignored
-- nouns removed. Any left = the character is in combat.
local function creatures_present()
  local ignored = {}
  local list = support.setting("ignored_npcs", nil)
  if type(list) == "table" then
    for _, name in ipairs(list) do
      ignored[string.lower(tostring(name))] = true
    end
  end
  local present = {}
  for _, noun in ipairs(support.room_npc_nouns()) do
    if not ignored[string.lower(noun)] then present[#present + 1] = noun end
  end
  return present
end

local npcs = creatures_present()
local in_combat = #npcs > 0
if in_combat then
  note("combat", "live creatures present: " .. table.concat(npcs, ", ")
    .. " - no fighting or retreating here; hunt takes over afterwards")
end

-- 1. stand
local standing = support.fix_standing()
if not standing and not in_combat then
  error("reconnect-recovery: could not stand (IconSTANDING is still off)", 0)
end
note("stand", standing and "standing" or "still not standing")

-- A crafting record (Brachius 2026-09-20, resumechanges.txt) means a work
-- piece was in progress when the drop hit: the piece may be in a hand,
-- at the feet, or on an anvil, with a tool in the other hand. NOTHING
-- here may tidy it away (the old step 4 stowed a half-made piece into
-- the pack - the state that spun Jang's grindstone for days). Stand only;
-- master-train's startup runs the workorders check, which owns the
-- hands, the feet and the anvil, and puts the tools away itself.
local crafting_record = dr.vars.get("craft_in_progress")
if type(crafting_record) == "table" then
  note("crafting", "crafting record present ("
    .. tostring(crafting_record.discipline) .. " "
    .. tostring(crafting_record.piece or crafting_record.noun)
    .. "): hands, feet and gear left for the workorders check")
  return {
    ok = true, status = "crafting_record", standing = standing,
    feet_items = 0, unloaded = {}, hands_emptied = false,
    gear_set = "skipped: crafting record", steps = steps,
  }
end

-- 2. stow feet until nothing is at the feet (hunting-buddy.lic loop:
--    a bput timeout ends the loop there too, so a no-answer is not fatal).
local feet_items = 0
while true do
  local result = support.command("stow feet", { "You pick up", "Stow what" })
  if result.reason ~= "match" then
    note("feet", "'stow feet' got no answer (" .. tostring(result.reason)
      .. ") after " .. feet_items .. " item(s)")
    break
  end
  if result.pattern_index ~= 1 then break end
  feet_items = feet_items + 1
end
note("feet", feet_items .. " item(s) picked up from the feet")

-- 3. unload a held loaded bow/crossbow that the gear list does not know
--    (listed ones are unloaded by return_held_gear in step 4).
local unloaded = {}
for _, side in ipairs({ "left", "right" }) do
  local held
  if side == "left" then held = equipment.left_hand()
  else held = equipment.right_hand() end
  if held and not equipment.item_by_desc(held) then
    local item = equipment.Item.from_text(held)
    if item and item.needs_unloading then
      local ok, response = equipment.unload_weapon(item:short_name())
      unloaded[#unloaded + 1] = {
        item = item:short_name(), unloaded = ok == true,
        response = tostring(response or ""),
      }
      note("unload", item:short_name() .. " -> " .. tostring(response or ""))
    end
  end
end

-- 4. empty the hands through the gear routing.
if not equipment.empty_hands() then
  error("reconnect-recovery: hands could not be emptied: "
    .. hand_contents(), 0)
end
note("hands", "empty (" .. hand_contents() .. ")")

if in_combat then
  return {
    ok = true, status = "in_combat", standing = standing,
    creatures = npcs, feet_items = feet_items, unloaded = unloaded,
    hands_emptied = true, gear_set = "skipped", steps = steps,
  }
end

-- 5. re-wear the standard gear set when one is configured - unless a
--    Ylono repair ticket is held: then the set is at the shop (Matza,
--    2026-09-16: dropped mid-hunt with his armor at Ylono's; the recovery
--    called the set unwearable and master-train never restarted). The
--    ticket look is repair-dropoff's own gate, shared through
--    equipment.repair_ticket_held; master-train's repair-pickup step brings
--    the gear home the normal way.
local gear_set_status = "none configured"
local standard = equipment.gear_set("standard")
if type(standard) == "table" and #standard > 0 then
  local ticket, why = equipment.repair_ticket_held()
  if ticket == nil then
    error("reconnect-recovery: could not check for a repair ticket: "
      .. tostring(why), 0)
  elseif ticket then
    gear_set_status = "skipped: repair ticket held (gear is at Ylono's)"
  else
    local worn, reason, gear_changed = equipment.wear_equipment_set("standard")
    if worn ~= true then
      error("reconnect-recovery: standard gear set could not be worn: "
        .. tostring(reason or "equipment manager failed"), 0)
    end
    gear_set_status = gear_changed and "repaired" or "already complete"
  end
end
note("gear", "standard set " .. gear_set_status)

return {
  ok = true, status = "complete", standing = standing,
  feet_items = feet_items, unloaded = unloaded, hands_emptied = true,
  gear_set = gear_set_status, steps = steps,
}
