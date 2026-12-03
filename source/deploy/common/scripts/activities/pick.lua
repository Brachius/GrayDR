local support = dr.activity_support
local context = ... or {}

local data_chunk, data_error = loadfile(
  dr.paths.scripts .. "/activities/pick-data.lua", "t")
if not data_chunk then error("unable to load picking data: " .. tostring(data_error), 0) end
local data = data_chunk()

local args = support.argv(context)
local refill_only = support.has_arg(context, "refill")
local ignore_mindlock = support.has_arg(context, "all")
local stand_to_pick = support.has_arg(context, "stand")
local debug = support.has_arg(context, "debug")
  or support.setting("activities.pick_debug", false)
local assumed = nil
for _, value in ipairs(args) do
  local lower = string.lower(tostring(value))
  if lower == "quick" or lower == "normal" or lower == "careful"
      or lower == "blind" then
    assumed = lower == "blind" and "quick" or lower
  end
end

local source_override = nil
for _, value in ipairs(args) do
  local capture = dr.captures("(?i)^source=(.+)$", tostring(value))
  if capture then source_override = capture[2] end
end

local room = support.setting("activities.pick_room", 0)
local sources = source_override and { source_override }
  or support.split(support.setting("activities.pick_box_sources", ""))
local ring = support.setting("activities.pick_lockpick_container", "")
local pouch_adjective = support.setting(
  "activities.pick_box_pouch_adjective", "")
local pouch_noun = support.setting("gem_pouch_noun", "pouch")
local full_pouch_container = support.setting(
  "activities.pick_full_pouch_container", "")
local spare_pouch_container = support.setting(
  "activities.pick_spare_pouch_container", "")
-- Single worn pouch (free-to-play, Matza 2026-09-10): the hunting pouch
-- comes off for the run and the box pouch goes on; the one not worn waits
-- in the off-duty container, never in the full-pouch container (the
-- handoff counts every pouch there as full).
local swap_worn_pouch = support.setting(
  "activities.pick_swap_worn_pouch", false) == true
local offduty_pouch_container = support.setting(
  "activities.pick_offduty_pouch_container", "")
local hunting_pouch_adjective = support.setting("gem_pouch_adjective", "")
local too_hard = support.setting("activities.pick_too_hard_threshold", 10)
local glance_override = select(1, dr.settings.get("activities.pick_use_glance"))
-- Guild/circle from the engine's INFO bootstrap, never configuration.
local char_info = dr.char_info and dr.char_info() or {}
local guild = tostring(char_info.guild or "")
local circle = tonumber(char_info.circle) or 0
local use_glance = glance_override == nil
  and string.lower(guild) == "thief" and circle >= 13
  or glance_override == true
local stop_on_mindlock = support.setting(
  "activities.pick_stop_on_mindlock", true)
local use_lockpick_ring = support.setting(
  "activities.pick_use_lockpick_ring", true)
local skip_lockpick_refill = support.setting(
  "activities.pick_skip_lockpick_ring_refill", false)
local configured_assumed = string.lower(tostring(support.setting(
  "activities.pick_assumed_difficulty", "")))
if assumed == nil and (configured_assumed == "quick"
    or configured_assumed == "normal" or configured_assumed == "careful"
    or configured_assumed == "blind") then
  assumed = configured_assumed == "blind" and "quick" or configured_assumed
end
local pick_normal_threshold = support.setting(
  "activities.pick_pick_normal_threshold", 4)
local pick_careful_threshold = support.setting(
  "activities.pick_pick_careful_threshold", 7)
local disarm_normal_threshold = support.setting(
  "activities.pick_disarm_normal_threshold", 2)
local disarm_careful_threshold = support.setting(
  "activities.pick_disarm_careful_threshold", 5)
local dismantle_type = tostring(support.setting(
  "activities.pick_dismantle_type", ""))
local fill_pouch_with_box = support.setting(
  "activities.pick_fill_pouch_with_box", false)
local configured_keep = support.split(support.setting(
  "activities.pick_keep_nouns", ""))
local too_hard_container = support.setting(
  "activities.pick_too_hard_container", "")
local blacklist_container = support.setting(
  "activities.pick_blacklist_container", "")
local trap_blacklist = support.split(support.setting(
  "activities.pick_trap_blacklist", ""))
local trap_greylist = support.split(support.setting(
  "activities.pick_trap_greylist", ""))
local harvest_traps = support.setting("activities.pick_harvest_traps", false)
local component_container = support.setting(
  "activities.pick_component_container", "")
local tend_own_wounds = support.setting(
  "activities.pick_tend_own_wounds", false)
local safe_room = tonumber(support.setting("safe_room", 0)) or 0
local safe_room_threshold = tonumber(support.setting(
  "activities.saferoom_health_threshold", 7)) or 7
local use_skeleton_key = support.setting(
  "activities.pick_use_skeleton_key", false)
local skeleton_key = support.setting("activities.pick_skeleton_key", "")
local balance_ring = support.setting(
  "activities.pick_balance_lockpick_container", false)
local buff_bot = support.setting("activities.pick_buff_bot", "")
local buff_bot_buff = support.setting("activities.pick_buff_bot_buff", "hol")
local trash_empty_boxes = support.setting(
  "activities.pick_trash_empty_boxes", false)
local refill_town = support.setting("activities.pick_refill_town", "")
local lockpick_type = support.setting(
  "activities.pick_lockpick_type", "")
local refill_room = tonumber(support.setting("activities.pick_refill_room", 0))
local refill_bank_room = tonumber(support.setting(
  "activities.pick_refill_bank_room", 0))
local refill_npc = support.setting("activities.pick_refill_npc", "")
local gemshop_room = tonumber(support.setting("activities.pick_gemshop_room", 0))
local gemshop_npc = support.setting("activities.pick_gemshop_npc", "")
local buff_configuration = select(1, dr.configuration.buff_configuration())
local loot_specials = select(1, dr.settings.get("loot_specials"))
if type(loot_specials) ~= "table" then loot_specials = {} end
local loot_nouns = select(1, dr.settings.get("lootables"))
if type(loot_nouns) ~= "table" then
  loot_nouns = type(dr_combat_data) == "table" and dr_combat_data.lootables or {}
end

local removed_gear = {}
local watches_active = false
local use_ring = use_lockpick_ring
local consumed_pouches = 0
local pouch_swapped = false
-- Lich pick's @first_fill: the blind tie after a fill happens once per
-- run. Ties the game asks for, and the tie on a swapped-in pouch, stay on.
local first_fill = true
local initial_spare_pouch_count = nil
local resolved_pick_services = nil

local function pick_services()
  if resolved_pick_services then return resolved_pick_services end
  local town, why = dr.services.current({
    town=refill_town, required={ "bank", "locksmith", "locksmith_npc",
                                "lockpick_costs", "currency_suffix" },
  })
  if not town then error("could not resolve current lockpick services: "
    .. tostring(why), 0) end
  resolved_pick_services = town
  return town
end

local function log(text)
  if debug then dr.log("[pick] " .. text) end
end

local function alternation(values)
  return "(?i)(?:" .. table.concat(values, "|") .. ")"
end

local sprung_pattern = alternation(data.trap_sprung)
local retry_pattern = alternation(data.disarm_retry)
local disarm_success_pattern = alternation(data.disarm_success)
local already_disarmed_pattern = alternation(data.already_disarmed)
local identify_failed_pattern = alternation(data.identify_failed)

local function watched(name)
  local value = dr.watch.get(name)
  return type(value) == "table" and value.reason == "match" and value or nil
end

local function reset_watch(name)
  if watches_active then dr.watch.reset(name) end
end

local function remove_watches()
  if not watches_active then return end
  for _, name in ipairs({
      "pick-shift", "pick-more-traps", "pick-more-locks",
      "pick-no-traps", "pick-no-locks", "pick-trap-type" }) do
    dr.watch.remove(name)
  end
  watches_active = false
end

local function setup_watches()
  watches_active = true
  dr.watch.add("pick-shift", {
    { pattern = "(?i)something to shift" },
  })
  dr.watch.add("pick-more-traps", {
    { pattern = "(?i)not fully disarmed|not yet fully disarmed|still has more to torment you with" },
  })
  dr.watch.add("pick-more-locks", {
    { pattern = "(?i)You discover another lock protecting" },
  })
  dr.watch.add("pick-no-traps", {
    { pattern = "(?i)It looks like there are no traps left on" },
  })
  dr.watch.add("pick-no-locks", {
    { pattern = "(?i)It looks like there are no locks left on" },
  })
  local patterns = {}
  for _, trap in ipairs(data.trap_types) do
    patterns[#patterns + 1] = { pattern = "(?i)" .. trap.pattern }
  end
  dr.watch.add("pick-trap-type", patterns)
end

local function noun_of(reference)
  local capture = dr.captures("([A-Za-z'-]+)\\s*$", tostring(reference or ""))
  return capture and string.lower(capture[2]) or ""
end

local function hands_hold(noun)
  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side]
    if not hand.empty and (hand.noun == noun
        or string.find(string.lower(hand.text), string.lower(noun), 1, true)) then
      return hand, side
    end
  end
  return nil
end

local function stow_hands_except(box_noun)
  for _, side in ipairs({ "left", "right" }) do
    local hands = dr.hands()
    local hand = hands[side]
    if not hand.empty and hand.noun ~= box_noun then
      local stowed
      if hand.noun == "lockpick" and ring ~= "" then
        stowed = dr.equipment.drci_put_away_item("lockpick", ring, nil, "on")
      else
        stowed = dr.equipment.drci_stow_hand(side)
      end
      if not stowed then
        error("could not clear " .. side .. " hand while preserving "
              .. box_noun, 0)
      end
      local current = dr.hands()[side]
      if not current.empty and current.noun ~= box_noun then
        error(side .. " hand remained occupied while preserving "
              .. box_noun, 0)
      end
    end
  end
  return true
end

-- Containers are not opened at start any more (Brachius 2026-09-20: scripts never open containers to recover; a closed container is a hard stop so the closer gets found).

local function list_has(values, wanted)
  wanted = string.lower(tostring(wanted or ""))
  for _, value in ipairs(values or {}) do
    if string.lower(tostring(value)) == wanted then return true end
  end
  return false
end

-- Everything removed for lock work goes back on through the shared
-- equipment wear path (the same helpers hunt uses for gear-set swaps).
local function restore_gear()
  dr.equipment.wear_items(removed_gear.items)
  removed_gear = {}
end

-- Single worn pouch: hunting pouch off and into the off-duty container,
-- box pouch (off-duty first, else a spare) on. Reverse at the end. Each
-- step is the same verified DRCI exchange the full-pouch swap uses.
local function pouch_ref(adjective)
  return tostring(adjective) .. " " .. tostring(pouch_noun)
end

local function swap_in_box_pouch()
  if not swap_worn_pouch then return end
  if offduty_pouch_container == "" or hunting_pouch_adjective == "" then
    error("pick pouch swap needs the off-duty pouch container and the "
          .. "hunting gem pouch adjective", 0)
  end
  if not support.empty_hands() then error("pick requires empty hands", 0) end
  local hunting = pouch_ref(hunting_pouch_adjective)
  if dr.equipment.drci_check_belt_for_pouch(hunting_pouch_adjective, pouch_noun) then
    if not dr.equipment.drci_remove_item(hunting) then
      error("could not remove the worn " .. hunting, 0)
    end
    if not dr.equipment.drci_put_away_item(hunting, offduty_pouch_container) then
      error("could not put the " .. hunting .. " in " .. offduty_pouch_container, 0)
    end
  end
  local box = pouch_ref(pouch_adjective)
  if not dr.equipment.drci_get_item(box, offduty_pouch_container)
      and not dr.equipment.drci_get_item(box, spare_pouch_container) then
    error("no " .. box .. " in " .. offduty_pouch_container .. " or "
          .. spare_pouch_container, 0)
  end
  if not dr.equipment.drci_wear_item(box) then
    error("could not wear the " .. box, 0)
  end
  pouch_swapped = true
  dr.log("[pick] wearing the " .. box .. "; " .. hunting .. " stowed in "
         .. offduty_pouch_container)
end

local function swap_back_hunting_pouch()
  if not pouch_swapped then return end
  pouch_swapped = false
  if not support.empty_hands() then error("pick requires empty hands", 0) end
  local box = pouch_ref(pouch_adjective)
  if dr.equipment.drci_check_belt_for_pouch(pouch_adjective, pouch_noun) then
    if not dr.equipment.drci_remove_item(box) then
      error("could not remove the worn " .. box, 0)
    end
    if not dr.equipment.drci_put_away_item(box, offduty_pouch_container) then
      error("could not put the " .. box .. " in " .. offduty_pouch_container, 0)
    end
  end
  local hunting = pouch_ref(hunting_pouch_adjective)
  if not dr.equipment.drci_get_item(hunting, offduty_pouch_container) then
    error("no " .. hunting .. " in " .. offduty_pouch_container, 0)
  end
  if not dr.equipment.drci_wear_item(hunting) then
    error("could not wear the " .. hunting, 0)
  end
  dr.log("[pick] wearing the " .. hunting .. " again")
end

-- Emergency (hard-stop / external-kill) armor recovery: blind sends
-- only. The graceful and error paths use the verified restore_gear in
-- the pcall tail at the bottom of this file.
dr.activities.set_stop_handler(function()
  if pouch_swapped then
    dr.send("remove my " .. pouch_ref(pouch_adjective))
    dr.send("put my " .. pouch_ref(pouch_adjective) .. " in my "
            .. offduty_pouch_container)
    dr.send("get my " .. pouch_ref(hunting_pouch_adjective) .. " from my "
            .. offduty_pouch_container)
    dr.send("wear my " .. pouch_ref(hunting_pouch_adjective))
  end
  for _, item in ipairs(removed_gear.items or {}) do
    dr.send("get my " .. tostring(item.noun))
    dr.send("wear my " .. tostring(item.noun))
  end
  if not use_ring and ring ~= "" then
    dr.send("put my lockpick on my " .. tostring(ring))
  end
end)

-- Lock work hindrance comes from armor, and the standard gear set IS the
-- armor: every worn item in it comes off before picking and goes back on
-- after (user decision 2026-09-11, replacing Lich's per-item
-- hinders_lockpicking flag and our text list — the list on Croflux held
-- Matza's armor and pick died on "remove my padded shirt").
local function remove_hindering_gear()
  local set_list = dr.equipment.gear_set("standard")
  if type(set_list) ~= "table" or #set_list == 0 then
    dr.log("[pick] no standard gear set configured; removing no gear")
    removed_gear = { items = {} }
    return
  end
  local set_items = dr.equipment.desc_to_items(set_list)
  local worn = dr.equipment.get_combat_items()
  local managed = {}
  for _, item in ipairs(set_items) do
    for _, description in ipairs(worn) do
      if item:matches(description) then
        managed[#managed + 1] = item
        break
      end
    end
  end
  if #managed == 0 then
    removed_gear = { items = {} }
    return
  end
  if not dr.equipment.empty_hands() then error("pick requires empty hands", 0) end
  for _, item in ipairs(managed) do
    if not dr.equipment.remove_item(item) then
      error("could not remove standard gear for lock work: "
            .. tostring(item:short_name()), 0)
    end
  end
  removed_gear = { items = managed }
end

local function split_listing(text)
  local values = {}
  local remaining = tostring(text or "")
  while remaining ~= "" do
    local capture = dr.captures(
      "^\\s*(?:(?:a|an|some)\\s+)?(.+?)(?:,\\s+(?:and\\s+)?|\\s+and\\s+)(?=(?:a|an|some)\\s+)(.*)$",
      remaining)
    if capture then
      values[#values + 1] = capture[2]
      remaining = capture[3]
    else
      capture = dr.captures("^\\s*(?:(?:a|an|some)\\s+)?(.+?)\\s*$", remaining)
      if capture and capture[2] ~= "" then values[#values + 1] = capture[2] end
      remaining = ""
    end
  end
  return values
end

local function listed_boxes(source)
  return dr.equipment.rummage("B", source)
end

local function posture()
  if stand_to_pick then
    support.fix_standing()
  else
    support.command("sit", {
      "(?i)You sit|already sitting|You rise", "(?i)While swimming",
    })
  end
end

local function speed_for(difficulty, normal_at, careful_at)
  if assumed then return assumed end
  if difficulty < normal_at then return "quick" end
  if difficulty < careful_at then return "" end
  return "careful"
end

local function holding_box(noun)
  return hands_hold(noun) ~= nil
end

local drop_held

local function danger(text)
  dr.log("[pick] **SPRUNG TRAP**")
  dr.log("[pick] **SPRUNG TRAP**")
  dr.log("[pick] " .. tostring(text))
  while dr.status("IconSTUNNED") == "y" do dr.wait_ms(1000) end
  local health = dr.health.check()
  local score = tonumber(health.score)
  if score == nil then
    score = 0
    for _, wound in ipairs(health.wounds or {}) do
      local severity = tonumber(wound.severity) or 0
      score = score + severity * severity
    end
  end
  local dangerous = #(health.bleeders or {}) > 0 or health.poisoned == true
    or health.diseased == true or score > safe_room_threshold
  if dangerous then
    if tend_own_wounds and dr.activities.exists("tendme") then
      dr.activities.run("tendme", { coordinator = "pick" })
    end
    if dr.activities.exists("safe-room") then
      dr.activities.run("safe-room", { coordinator = "pick" })
    elseif safe_room > 0 then
      support.walk(safe_room, "the safe room after a sprung trap")
    end
  end
  if room > 0 then support.walk(room, "the picking room after a sprung trap") end
end

-- The dispose reference must carry the adjective. A bare noun like "pants"
-- also matches worn "quilted pants", so dr.items.is_protected (correctly)
-- refuses and the pick loop dies holding the loot — live 2026-09-14, a
-- "calico pants" out of a caddy. Callers that know the item's listed name
-- pass it as `reference`; bare box nouns keep the old behaviour.
local function dispose_held(noun, reference)
  local disposed = dr.items.dispose_trash(reference or noun)
  return disposed == true or hands_hold(noun) == nil
end

local function store_box_or_dispose(noun, container)
  local hand = hands_hold(noun)
  if not hand then return true end
  if container and container ~= "" then
    local result = support.command("put #" .. hand.id .. " in my " .. container, {
      "(?i)You put|You drop|You stuff", "(?i)no room|too full|closed|What were",
    })
    if result.reason == "match" and result.pattern_index == 1
        and dr.items.gone(noun, 3000) then return true end
    dr.log("[pick] could not store " .. noun .. " in " .. container
           .. "; disposing of it")
  end
  return dispose_held(noun)
end

local function glance(box)
  reset_watch("pick-no-traps")
  reset_watch("pick-no-locks")
  support.command("glance my " .. box.noun, {
    "(?i)Looking more closely you see|It looks like there are no locks|You glance",
    "(?i)What were you referring|I could not find",
  })
  dr.wait_roundtime()
  if watched("pick-no-traps") then box.trapped = false end
  if watched("pick-no-locks") then box.locked = false end
end

local function identify_trap(box)
  reset_watch("pick-more-traps")
  reset_watch("pick-trap-type")
  local patterns = {}
  for _, pattern in ipairs(data.trap_difficulty) do
    patterns[#patterns + 1] = "(?i)" .. pattern
  end
  patterns[#patterns + 1] = sprung_pattern
  patterns[#patterns + 1] = "(?i)need to have the item in your hands|placed on the ground"
  patterns[#patterns + 1] = identify_failed_pattern
  patterns[#patterns + 1] = already_disarmed_pattern
  patterns[#patterns + 1] = "(?i)Thanks to an instinct provided by your sense of security"
  patterns[#patterns + 1] = "(?i)You're in no shape to be disarming anything"
  local result = support.command("disarm my " .. box.noun .. " identify", patterns)
  if result.reason ~= "match" then return end
  if result.pattern_index <= #data.trap_difficulty then
    box.trap_difficulty = result.pattern_index - 1
    local trap = watched("pick-trap-type")
    box.trap = trap and data.trap_types[trap.pattern_index].name or nil
  elseif result.pattern_index == #data.trap_difficulty + 1 then
    danger(result.match)
    box.trapped = false
  elseif result.pattern_index == #data.trap_difficulty + 2 then
    box.missing = true
  elseif result.pattern_index == #data.trap_difficulty + 3 then
    box.trap_difficulty = nil
  elseif result.pattern_index == #data.trap_difficulty + 4 then
    box.trapped = false
    box.trap_difficulty = 0
  elseif result.pattern_index == #data.trap_difficulty + 5 then
    box.trap_difficulty = nil
  else
    error("too injured to continue disarming", 0)
  end
  dr.wait_roundtime()
  if watched("pick-more-traps") then
    box.trapped = true
    box.trap_difficulty = nil
  end
end

local function disarm(box)
  reset_watch("pick-more-traps")
  reset_watch("pick-shift")
  local speed = speed_for(box.trap_difficulty, disarm_normal_threshold,
                          disarm_careful_threshold)
  local command = "disarm my " .. box.noun .. (speed ~= "" and " " .. speed or "")
  local result = support.command(command, {
    sprung_pattern, already_disarmed_pattern, retry_pattern,
    disarm_success_pattern,
    "(?i)Thanks to an instinct provided by your sense of security",
    "(?i)You're in no shape to be disarming anything",
  })
  if result.reason ~= "match" then return end
  if result.pattern_index == 1 then
    danger(box.trap)
    box.trapped = false
  elseif result.pattern_index == 2 or result.pattern_index == 4 then
    box.trapped = false
  elseif result.pattern_index == 6 then
    error("too injured to continue disarming", 0)
  end
  dr.wait_roundtime()
  if watched("pick-shift") then box.trap_difficulty = box.trap_difficulty + 1 end
  if watched("pick-more-traps") then
    box.trapped = true
    box.trap_difficulty = nil
  end
end

local function get_loose_lockpick(box)
  if use_ring then return end
  local hands = dr.hands()
  if not hands.left.empty and hands.left.noun == "lockpick" then return end
  local got = support.command("get my lockpick from my " .. ring, {
    "(?i)You get|You draw|You deftly remove|already holding",
    "(?i)What were you referring|I could not find|Out of lockpicks",
  })
  if got.reason ~= "match" or got.pattern_index ~= 1 then
    error("out of lockpicks while working on " .. box.noun, 0)
  end
end

local function identify_lock(box)
  reset_watch("pick-more-traps")
  local patterns = {}
  for _, pattern in ipairs(data.lock_difficulty) do
    patterns[#patterns + 1] = "(?i)" .. pattern
  end
  patterns[#patterns + 1] = sprung_pattern
  patterns[#patterns + 1] = "(?i)fails to teach you anything about the lock guarding it"
  patterns[#patterns + 1] = "(?i)better have an empty hand first"
  patterns[#patterns + 1] = "(?i)Find a more appropriate tool and try again"
  patterns[#patterns + 1] = "(?i)It's not even locked, why bother"
  local result = support.command("pick my " .. box.noun .. " ident", patterns)
  if result.reason ~= "match" then return end
  if result.pattern_index <= #data.lock_difficulty then
    box.lock_difficulty = result.pattern_index - 1
  elseif result.pattern_index == #data.lock_difficulty + 1 then
    danger(result.match)
    box.trapped = false
  elseif result.pattern_index == #data.lock_difficulty + 2 then
    box.lock_difficulty = nil
  elseif result.pattern_index == #data.lock_difficulty + 3 then
    stow_hands_except(box.noun)
    box.lock_difficulty = nil
  elseif result.pattern_index == #data.lock_difficulty + 4 then
    use_ring = false
    box.lock_difficulty = nil
  else
    box.locked = false
    box.lock_difficulty = 0
  end
  dr.wait_roundtime()
  if watched("pick-more-traps") then
    box.trapped = true
    box.trap_difficulty = nil
  end
end

local function pick_lock(box)
  reset_watch("pick-more-traps")
  reset_watch("pick-more-locks")
  local speed = speed_for(box.lock_difficulty, pick_normal_threshold,
                          pick_careful_threshold)
  local command = "pick my " .. box.noun .. (speed ~= "" and " " .. speed or "")
  local result = support.command(command, {
    sprung_pattern,
    "(?i)not even locked|you remove your lockpick and open and remove the lock",
    "(?i)You discover another lock protecting",
    "(?i)unable to make any progress towards opening the lock",
    "(?i)Find a more appropriate tool and try again",
    "(?i)better have an empty hand first",
    "(?i)Pick what|What were you referring",
  })
  if result.reason ~= "match" then return end
  if result.pattern_index == 1 then
    danger(result.match)
    box.trapped = false
  elseif result.pattern_index == 2 then
    box.locked = false
  elseif result.pattern_index == 3 then
    box.lock_difficulty = nil
    box.locked = true
  elseif result.pattern_index == 5 then
    use_ring = false
  elseif result.pattern_index == 6 then
    stow_hands_except(box.noun)
  elseif result.pattern_index == 7 then
    box.missing = true
    box.locked = false
  end
  dr.wait_roundtime()
  if watched("pick-more-traps") then
    box.trapped = true
    box.trap_difficulty = nil
  end
  if watched("pick-more-locks") then
    box.locked = true
    box.lock_difficulty = nil
  end
end

drop_held = function(noun)
  local hand = hands_hold(noun)
  if not hand then return true end
  local dropped = support.command("drop #" .. hand.id, {
    "(?i)You drop|You put|smashing it to bits|As you open your hand",
    "(?i)If you still wish to drop|would damage it",
    "(?i)No littering|can't do that|should empty it out",
  })
  if dropped.reason == "match" and dropped.pattern_index == 2 then
    dropped = support.command("drop #" .. hand.id, {
      "(?i)You drop|You put|smashing it to bits|As you open your hand",
      "(?i)can't do that|No littering|should empty it out",
    })
  end
  return dr.items.gone(noun, 3000)
end

local function fill_pouch(box_noun)
  local tie_after_fill = first_fill
  first_fill = false
  dr.equipment.drci_fill_gem_pouch_with_container(
    pouch_adjective, pouch_noun, box_noun, full_pouch_container,
    spare_pouch_container, true, nil, tie_after_fill)
end

local function spare_pouch_count()
  local result = support.command("rummage /C pouch in my "
    .. spare_pouch_container, {
    "(?i)^You rummage .*", "(?i)That would accomplish nothing",
  })
  if result.reason ~= "match" or result.pattern_index ~= 1 then return 0 end
  -- Color anywhere in the entry ("plain linen gem pouch"), shared with
  -- sell-loot's spare count (2026-09-13).
  return dr.equipment.count_gem_pouches(result.text or result.match or "",
                                        pouch_adjective)
end

local function should_keep(description)
  if support.contains(data.keep_nouns, description) then return true end
  return support.contains(configured_keep, description)
end

local function special_destination(description)
  for key, entry in pairs(loot_specials) do
    local name, bag
    if type(entry) == "table" then
      name = entry.name or entry["name"]
      bag = entry.bag or entry["bag"]
    elseif type(key) == "string" and type(entry) == "string" then
      name, bag = key, entry
    end
    if name and bag and dr.match("(?i)\\b" .. tostring(name) .. "\\b",
                                 description) then
      return tostring(bag)
    end
  end
  return nil
end

local function stow_box_gem(noun)
  local pouch = pouch_adjective .. " " .. pouch_noun
  local result = support.command("put my " .. noun .. " in my " .. pouch, {
    "(?i)You put|You open",
    "(?i)better tie it up before putting|need to tie it up before",
    "(?i)is too full to fit another gem",
  })
  if result.reason ~= "match" then return false end
  if result.pattern_index == 2 then
    dr.equipment.drci_tie_gem_pouch(pouch_adjective, pouch_noun)
    result = support.command("put my " .. noun .. " in my " .. pouch,
                             { "(?i)You put|You open" })
    return result.reason == "match"
  elseif result.pattern_index == 3 then
    if not dr.equipment.lower_item(noun) then return false end
    if not dr.equipment.drci_swap_out_full_gempouch(
        pouch_adjective, pouch_noun, full_pouch_container,
        spare_pouch_container, true) then return false end
    consumed_pouches = consumed_pouches + 1
    if not dr.equipment.drci_get_item(noun) then return false end
    result = support.command("put my " .. noun .. " in my " .. pouch,
                             { "(?i)You put|You open" })
    if result.reason ~= "match" then return false end
    dr.equipment.drci_tie_gem_pouch(pouch_adjective, pouch_noun)
    return true
  end
  dr.equipment.drci_tie_gem_pouch(pouch_adjective, pouch_noun)
  return true
end

local function loot_item(description, box_noun)
  local lower = string.lower(description)
  if string.find(lower, "fragment", 1, true) then return end
  if lower == "stuff" then return end
  local noun = noun_of(description)
  if noun == "" then error("could not identify box item: " .. description, 0) end
  -- Known trash never leaves the box (user 2026-09-14). DISMANTLE on a
  -- non-empty box asks once and then dumps the contents on the ground,
  -- and dismantle_box already answers that prompt, so pulling junk into a
  -- hand buys nothing. On 2026-09-14 it bought a 15 s stall and an entire
  -- failed re-equip pass with both hands full of a pestle and a casket.
  -- A configured loot special or a gem noun still outranks the trash list.
  if support.contains(data.trash_nouns, description)
      and not should_keep(description)
      and not special_destination(description)
      and not support.contains(loot_nouns, description) then
    dr.log("[pick] leaving " .. description .. " in the box (known trash)")
    return
  end
  local result = support.command("get " .. noun .. " from my " .. box_noun, {
    "(?i)You get .* from inside|You pick up .* (?:lirum|dokora|kronar)s?",
    "(?i)What were you referring|I could not find",
  })
  if result.reason ~= "match" then
    dr.log("[pick] could not retrieve " .. description .. "; skipping")
    return
  end
  if result.pattern_index == 2 then return end
  if string.find(string.lower(result.match), "you pick up", 1, true) then return end
  local hand = dr.items.held(noun, 2500)
  if not hand then
    dr.log("[pick] retrieved item did not arrive in hand: " .. description)
    return
  end
  local item_long_capture = dr.captures("(?i)^You get (.*) from inside",
                                        result.match or "")
  local item_long = item_long_capture and item_long_capture[2] or description
  local special = special_destination(item_long)
  if special then
    if not dr.equipment.drci_put_away_item(noun, special) then
      dr.log("[pick] could not store special box item " .. description)
    end
    return
  end
  if not string.find(string.lower(item_long), "sunstone runestone", 1, true)
      and support.contains(loot_nouns, item_long) then
    if not stow_box_gem(noun) then
      dr.log("[pick] could not pouch " .. description .. "; advancing")
    end
    return
  end
  if support.contains(data.trash_nouns, description) and not should_keep(description) then
    if not dispose_held(noun, description) then error("could not dispose of " .. description, 0) end
  else
    if not should_keep(description) then
      dr.log("[pick] unrecognized item '" .. description .. "' — disposing of it")
      if not dispose_held(noun, description) then error("could not dispose of " .. description, 0) end
    else
      local stored = support.command("stow #" .. hand.id, {
        "(?i)You put|You stow|You tuck|You sling",
        "(?i)no room|too full|Stow what|can't stow",
      })
      if stored.reason ~= "match" or stored.pattern_index ~= 1
          or not dr.items.gone(noun, 3000) then
        error("could not stow box item: " .. description, 0)
      end
    end
  end
end

local function loot_box(box_noun)
  local opened = support.command("open my " .. box_noun, {
    "(?i)^In the .* you see .*\\.|That is already open|There is nothing in there",
    "(?i)It is locked|What were you referring",
  })
  if opened.reason == "match" and opened.pattern_index == 2 then
    dr.log("[pick] bug: tried to loot a locked " .. box_noun .. "; skipping loot")
    return false
  end
  if fill_pouch_with_box or next(loot_specials) == nil then
    fill_pouch(box_noun)
  end
  for round = 1, 10 do
    local looked = support.command("look in my " .. box_noun, {
      "(?i)There is nothing in there|You see nothing|In the .* you see nothing|What were you referring",
      "(?i)^In the .* you see (?!nothing).*\\.",
    })
    if looked.reason ~= "match" then error("could not inspect opened box", 0) end
    if looked.pattern_index == 1 then return end
    local capture = dr.captures("(?i)\\bsee\\s+(.+)\\.$", looked.text or looked.match)
    if not capture then error("could not parse opened box contents", 0) end
    local items = split_listing(capture[2])
    local saw_stuff = false
    for _, item in ipairs(items) do
      if string.lower(item) == "stuff" then saw_stuff = true else loot_item(item, box_noun) end
    end
    if not saw_stuff then return end
    log("box reported 'stuff'; repeating content scan " .. tostring(round))
  end
  dr.log("[pick] box contents remained truncated after 10 scans; advancing")
  return false
end

local function dismantle_box(box_noun)
  if trash_empty_boxes then
    if not dispose_held(box_noun) then
      error("could not dispose of empty " .. box_noun, 0)
    end
    return
  end
  for _ = 1, 5 do
    dr.spells.release_invisibility()
    local command = "dismantle my " .. box_noun
      .. (dismantle_type ~= "" and " " .. dismantle_type or "")
    local result = support.command(command, {
      "(?i)repeat this request in the next 15 seconds",
      "(?i)Roundtime|You must be holding the object you wish to dismantle",
      "(?i)Your hands are too full for that",
      "(?i)You can not dismantle that",
    })
    if result.reason ~= "match" then error("dismantle failed: " .. result.reason, 0) end
    if result.pattern_index == 1 then
      -- Confirmation request: repeat immediately after the response.
    elseif result.pattern_index == 2 then
      dr.wait_roundtime()
      return
    elseif result.pattern_index == 3 then
      stow_hands_except(box_noun)
    else
      if not dispose_held(box_noun) then error("could not dispose of empty " .. box_noun, 0) end
      return
    end
  end
  if not dispose_held(box_noun) then error("could not dispose of undismantled box", 0) end
end

local function analyze_and_harvest(box)
  local analyzed = false
  for _ = 1, 5 do
    local result = support.command("disarm my " .. box.noun .. " analyze", {
      "(?i)You've already analyzed|Roundtime",
      "(?i)You are unable to determine a proper method",
    })
    if result.reason == "match" and result.pattern_index == 1 then
      dr.wait_roundtime()
      analyzed = true
      break
    end
  end
  if not analyzed then
    dr.log("[pick] failed to analyze trap after 5 attempts; skipping harvest")
    return
  end
  for _ = 1, 5 do
    local result = support.command("disarm my " .. box.noun .. " harvest", {
      "(?i)You fumble around with the trap apparatus",
      "(?i)Roundtime",
      "(?i)much for it to be successfully harvested"
        .. "|completely unsuitable for harvesting"
        .. "|previous trap have already been completely harvested",
    })
    if result.reason ~= "match" or result.pattern_index == 3 then return end
    if result.pattern_index == 2 then
      dr.wait_roundtime()
      local hands = dr.hands()
      local part = not hands.left.empty and hands.left or nil
      if part then
        if component_container ~= "" then
          local stored = support.command("put #" .. part.id .. " in my "
            .. component_container, {
            "(?i)You put|You drop", "(?i)no room|too full|What were",
          })
          if stored.reason == "match" and stored.pattern_index == 1 then return end
        end
        if support.contains(data.trap_parts, part.text) then
          dispose_held(part.noun)
        end
      end
      return
    end
  end
  dr.log("[pick] failed to harvest trap after 5 attempts; skipping")
end

local function try_skeleton_key(box)
  if not use_skeleton_key then return end
  if skeleton_key == "" then error("skeleton-key use is enabled but no key is configured", 0) end
  local key = hands_hold(noun_of(skeleton_key))
  if not key then
    local got = support.command("get my " .. skeleton_key, {
      "(?i)You get|already holding", "(?i)What were|I could not find",
    })
    if got.reason ~= "match" or got.pattern_index ~= 1 then
      error("could not get skeleton key '" .. skeleton_key .. "'", 0)
    end
  end
  local result = support.command("turn my " .. skeleton_key .. " at my "
    .. box.noun, {
    "(?i)^You turn", "(?i)that doesn't seem to do much|I could not find|What were",
  })
  dr.wait_roundtime()
  if result.reason == "match" and result.pattern_index == 1 then
    box.trapped = false
    box.locked = false
  end
end

local function process_box(reference, source)
  local noun = noun_of(reference)
  posture()
  local got = support.command("get my " .. reference .. " from my " .. source, {
    "(?i)You get|You pick|You draw|already holding",
    "(?i)What were you referring|I could not find|container is closed",
  })
  if got.reason ~= "match" or got.pattern_index ~= 1
      or not dr.items.held(noun, 2500) then
    dr.log("[pick] listed " .. reference .. " could not be retrieved from "
           .. source .. "; advancing")
    return false
  end
  local box = { noun = noun, trapped = true, locked = true,
                trap_difficulty = nil, lock_difficulty = nil,
                trap = nil, missing = false }
  if balance_ring and use_ring then
    support.command("turn my " .. ring .. " to best", {
      "(?i)You fiddle with|You think about it",
    })
  end
  try_skeleton_key(box)
  while not box.missing and holding_box(noun)
      and (box.trapped or box.locked) do
    while not box.missing and holding_box(noun) and box.trapped do
      if assumed then box.trap_difficulty = 0 end
      while not box.missing and holding_box(noun)
          and box.trapped and box.trap_difficulty == nil do
        if use_glance then glance(box) end
        if box.trapped then identify_trap(box) end
      end
      if box.missing or not box.trapped then break end
      if box.trap and list_has(trap_blacklist, box.trap) then
        dr.log("[pick] " .. box.trap .. " is blacklisted; storing/discarding " .. noun)
        if not store_box_or_dispose(noun, blacklist_container) then
          error("could not store or dispose of blacklisted " .. noun, 0)
        end
        return
      end
      -- The too-hard gate runs before EVERY disarm, not once up front: a
      -- shift ("something to shift inside the trap mechanism") raises the
      -- difficulty by one, and a box that started acceptable can climb to
      -- the threshold mid-loop. Attempts stay unlimited while it is under
      -- (user decision 2026-09-20 after Croflux's casket sprang a curse
      -- trap on 2026-09-19; Lich stops on a 5-attempt cap instead).
      local started_at = box.trap_difficulty
      while not box.missing and holding_box(noun)
          and box.trapped and box.trap_difficulty ~= nil do
        if box.trap_difficulty >= too_hard then
          dr.log("[pick] trap difficulty " .. tostring(box.trap_difficulty)
                 .. " (started at " .. tostring(started_at) .. ") is at/above the"
                 .. " configured threshold " .. tostring(too_hard)
                 .. "; storing/discarding " .. noun)
          if not store_box_or_dispose(noun, too_hard_container) then
            error("could not store or dispose of too-hard " .. noun, 0)
          end
          return
        end
        if box.trap and list_has(trap_greylist, box.trap) then
          box.trap_difficulty = disarm_careful_threshold
        end
        disarm(box)
      end
      if not box.missing and not box.trapped and harvest_traps then
        analyze_and_harvest(box)
      end
    end
    while not box.missing and holding_box(noun)
        and not box.trapped and box.locked do
      if assumed then box.lock_difficulty = 0 end
      while not box.missing and holding_box(noun)
          and box.locked and box.lock_difficulty == nil do
        if use_glance then glance(box) end
        get_loose_lockpick(box)
        if box.locked then identify_lock(box) end
      end
      while not box.missing and holding_box(noun)
          and not box.trapped and box.locked
          and box.lock_difficulty ~= nil do
        get_loose_lockpick(box)
        pick_lock(box)
      end
    end
  end
  if box.missing or not hands_hold(noun) then
    dr.log("***WARNING: pick lost the " .. noun .. "; advancing")
    return
  end
  stow_hands_except(noun)
  loot_box(noun)
  dismantle_box(noun)
  return true
end

local function refill_ring()
  if not use_lockpick_ring or skip_lockpick_refill or ring == "" then return end
  local appraisal = support.command("appraise my " .. ring .. " quick", {
    "(?i)it appears to be full",
    "(?i)it might hold an additional (\\d+)|(?:\\d+) lockpicks would probably fit",
    "(?i)What were you referring|I could not find",
  })
  if appraisal.reason ~= "match" then error("could not appraise lockpick container", 0) end
  if appraisal.pattern_index == 1 or appraisal.pattern_index == 3 then return end
  local number = dr.captures("(\\d+)", appraisal.match)
  local needed = number and tonumber(number[2]) or 0
  if needed < 15 then return end
  local town = pick_services()
  local town_costs = town.lockpick_costs
  local selected_lockpick = tostring(lockpick_type or "") ~= ""
    and lockpick_type or town.default_lockpick
  local cost = town_costs and town_costs[selected_lockpick] or nil
  if not cost then
    dr.log("[pick] unknown " .. town.town .. " lockpick type '"
           .. selected_lockpick .. "'; skipping refill")
    return
  end
  local required = cost * needed
  -- Short: at the bank, DEPOSIT ALL, WITHDRAW whole platinum; a refusal is
  -- a hard stop (Brachius 2026-10-06, never a copper shortfall).
  dr.money.ensure_copper_on_hand(required,
    (refill_bank_room and refill_bank_room > 0) and refill_bank_room or town.bank,
    town.currency_label)
  local shop_room = (refill_room and refill_room > 0) and refill_room
    or town.locksmith
  local shop_npc = tostring(refill_npc or "") ~= "" and refill_npc
    or town.locksmith_npc
  support.walk(shop_room, shop_npc .. " for lockpick-container refill")
  for _ = 1, needed do
    local bought = support.command("buy " .. selected_lockpick .. " lockpick", {
      "(?i)prepared to offer it to you for .* (?:kronar|lirum|dokora)s?",
      "(?i)humble sum of .* coins|it would be just .* (?:kronar|lirum|dokora)s?",
      "(?i)for a (?:mere )?.* (?:kronar|lirum|dokora)s?|let that go for.* (?:kronar|lirum|dokora)s?",
      "(?i)cost you .* (?:kronar|lirum|dokora)s?|yours for just .* (?:kronar|lirum|dokora)s?",
      "(?i)(?:give that to you|let you have it|it'll be|tis only|to you for|asking) .* (?:kronar|lirum|dokora)s?",
      "(?i)(?:give|ask|will be|that'll be) .* copper (?:kronar|lirum|dokora)s?",
      "(?i)price of .* coins? is all I ask|You decide to purchase",
      "(?i)Buy what|don't have enough|cannot afford",
    })
    if bought.reason ~= "match" or bought.pattern_index == 8 then
      error("could not buy a " .. selected_lockpick .. " lockpick", 0)
    end
    -- Digits-only, anchored to the currency word (live 2026-08-27:
    -- a loose phrase capture turned Kilam's "I'll give that to you for
    -- 270 dokoras" into "offer that to you for 270"). Every quote ends
    -- "<number> <currency>", so the number before the currency IS the
    -- price and nothing else can leak into the offer.
    local amount = nil
    local price = dr.captures(
      "(?i)(\\d[\\d,]*)\\s+(?:copper\\s+)?(?:kronar|lirum|dokora|dok|coin)s?",
      bought.match or "")
    if price then amount = string.gsub(price[2], ",", "") end
    if amount and amount ~= "" then
      -- "hands over your purchase" is Kilam's live phrasing (2026-08-27;
      -- the first run timed out waiting on "hands you"). Lich never
      -- gates on the offer at all — these succeed-patterns are ours, so
      -- they must cover every observed acceptance line.
      local offered = support.command("offer " .. amount, {
        "(?i)You offer|takes .* coins|hands you|hands over your purchase",
        "(?i)not enough|offer what",
      })
      if offered.reason ~= "match" or offered.pattern_index ~= 1 then
        error("could not pay for a stout iron lockpick", 0)
      end
    end
    local pick = dr.items.held("lockpick", 2500)
    if not pick then error("purchased lockpick did not arrive in hand", 0) end
    local stored = support.command("put #" .. pick.id .. " on my " .. ring, {
      "(?i)You put|You attach|You slip", "(?i)mixing types|can't put|What were",
    })
    if stored.reason ~= "match" or stored.pattern_index ~= 1 then
      error("could not put lockpick on " .. ring, 0)
    end
  end
  support.fix_standing()
  local exits = (dr.field("room") or {}).exits or {}
  local has_out = false
  if type(exits) == "table" then
    for key, value in pairs(exits) do
      if string.lower(tostring(key)) == "out"
          or string.lower(tostring(value)) == "out" then has_out = true end
    end
  elseif string.find(string.lower(tostring(exits)), "out", 1, true) then
    has_out = true
  end
  if has_out then support.command("out", { ".+" }) end
end

local function restock_pouches()
  local used = initial_spare_pouch_count ~= nil
    and (initial_spare_pouch_count - spare_pouch_count()) or consumed_pouches
  if used <= 0 then return 0 end
  -- The pouch's color decides the shop (user 2026-09-13): plain colors at
  -- the town gem shop, fancy ones at the nearest financed shop; "plain"
  -- is asked for as "linen".
  local shop, why = dr.services.pouch_shop_for(pouch_adjective)
  if not shop then error("could not resolve a gem shop for "
    .. tostring(pouch_adjective) .. " pouches: " .. tostring(why), 0) end
  local room = (gemshop_room and gemshop_room > 0) and gemshop_room or shop.room
  local npc = tostring(gemshop_npc or "") ~= "" and gemshop_npc or shop.npc
  support.walk(room, npc .. " for replacement box pouches")
  for _ = 1, used do
    local bought = support.command("ask " .. npc .. " for "
      .. shop.ask .. " pouch", {
      "(?i)hands you|gives you|You accept|You take",
      "(?i)does not seem to know|not available|don't have|Ask whom",
    })
    if bought.reason ~= "match" or bought.pattern_index ~= 1 then
      error(npc .. " did not provide a replacement "
            .. pouch_adjective .. " pouch", 0)
    end
    local pouch = dr.items.held("pouch", 2500)
    if not pouch then error("replacement pouch did not arrive in hand", 0) end
    local stored = support.command("put #" .. pouch.id .. " in my " .. spare_pouch_container, {
      "(?i)You put|You tuck|You drop", "(?i)no room|too full|closed|What were",
    })
    if stored.reason ~= "match" or stored.pattern_index ~= 1 then
      error("could not store replacement pouch in " .. spare_pouch_container, 0)
    end
  end
  return used
end

local function main()
  if refill_only then
    if use_lockpick_ring and not skip_lockpick_refill and ring == "" then
      error("pick lockpick ring/container is not configured", 0)
    end
    refill_ring()
    return { ok = true, status = "refilled" }
  end
  if #sources == 0 then
    error("pick box source is not configured in Locksmithing", 0)
  end
  if stop_on_mindlock and not ignore_mindlock
      and support.mindstate("Locksmithing") >= 30 then
    dr.log("[pick] Locksmithing is already at/above 30; skipping")
    return { ok = true, status = "mindstate", boxes = 0 }
  end
  if room > 0 then support.walk(room, "the configured picking room") end
  local boxes_by_source = {}
  local found_boxes = 0
  for _, source in ipairs(sources) do
    local listed = listed_boxes(source)
    boxes_by_source[#boxes_by_source + 1] = { source = source, boxes = listed }
    found_boxes = found_boxes + #listed
  end
  if found_boxes == 0 then
    dr.log("[pick] no boxes found; nothing to do")
    return { ok = true, status = "no_boxes", boxes = 0,
             pouches_replaced = 0 }
  end
  if ring == "" or pouch_adjective == "" or full_pouch_container == ""
      or spare_pouch_container == "" then
    error("pick lockpick container and box-pouch settings must be configured in Locksmithing", 0)
  end
  initial_spare_pouch_count = spare_pouch_count()
  setup_watches()
  remove_hindering_gear()
  swap_in_box_pouch()
  local boxes = 0
  for _, source_entry in ipairs(boxes_by_source) do
    for _, reference in ipairs(source_entry.boxes) do
      if stop_on_mindlock and not ignore_mindlock
          and support.mindstate("Locksmithing") >= 30 then break end
      local players = tostring((dr.field("room") or {}).players or "")
      if buff_bot ~= "" and support.roster_has(players, buff_bot) then
        support.command("whisper " .. buff_bot .. " buff " .. buff_bot_buff,
                        { "(?i)You whisper" })
      end
      if dr.buffs.set_for("pick") then
        local buff_result = dr.buffs.run_for("pick")
        if type(buff_result) ~= "table" or buff_result.ok ~= true then
          error("pick buff set failed", 0)
        end
      end
      if process_box(reference, source_entry.source) then boxes = boxes + 1 end
      if dr.handoff.pending() then
        restore_gear()
        support.fix_standing()
        dr.handoff.checkpoint("after completing and dismantling a box")
        remove_hindering_gear()
      end
    end
    if stop_on_mindlock and not ignore_mindlock
        and support.mindstate("Locksmithing") >= 30 then break end
  end
  if buff_configuration and buff_configuration.sets
      and buff_configuration.sets.pick then
    if guild == "Barbarian" then
      support.command("meditate stop", { ".+" })
    elseif guild == "Thief" then
      local pick_set = buff_configuration.sets.pick
      local names = {}
      if #pick_set > 0 then
        for _, entry in ipairs(pick_set) do
          names[#names + 1] = type(entry) == "table" and entry.name or entry
        end
      else
        for name in pairs(pick_set) do names[#names + 1] = name end
      end
      for _, name in ipairs(names) do
        support.command("khri stop " .. name, {
          "(?i)You attempt to relax your mind from some of its meditative states",
        })
      end
    end
  end
  swap_back_hunting_pouch()
  restore_gear()
  if type(dr.equipment) == "table"
      and type(dr.equipment.wear_equipment_set) == "function" then
    if not dr.equipment.wear_equipment_set("standard") then
      error("could not restore standard gear set", 0)
    end
  end
  support.fix_standing()
  refill_ring()
  local replaced_pouches = restock_pouches()
  return { ok = true, status = boxes == 0 and "no_boxes" or "complete",
           boxes = boxes, pouches_replaced = replaced_pouches }
end

local ok, result = pcall(main)
remove_watches()
if not ok then
  local cleanup_ok, cleanup_error = pcall(function()
    swap_back_hunting_pouch()
    restore_gear()
  end)
  if not cleanup_ok then
    error(tostring(result) .. "; cleanup also failed: " .. tostring(cleanup_error), 0)
  end
  error(result, 0)
end
return result
