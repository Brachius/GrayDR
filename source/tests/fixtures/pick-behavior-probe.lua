assert(dr.activities.exists("pick"), "pick activity is not registered")
assert(loadfile(dr.paths.scripts .. "/pick.lua", "t"),
       "standalone pick wrapper does not compile")
assert(loadfile(dr.paths.scripts .. "/activities/pick.lua", "t"),
       "pick activity does not compile")
assert(loadfile(dr.paths.scripts .. "/activities/pick-data.lua", "t"),
       "pick data does not compile")

local pick_file = assert(io.open(dr.paths.scripts .. "/activities/pick.lua", "rb"))
local pick_source = pick_file:read("*a")
pick_file:close()
local function source_has(text)
  return string.find(pick_source, text, 1, true) ~= nil
end
local function source_count(text)
  local count, position = 0, 1
  while true do
    local first, last = string.find(pick_source, text, position, true)
    if not first then return count end
    count = count + 1
    position = last + 1
  end
end
assert(source_count("holding_box(noun)") >= 5,
       "Pick no longer guards each trap/lock loop with the held-box invariant")
assert(source_count("Thanks to an instinct provided by your sense of security") == 2,
       "Safe-instinct retry must remain in identify and disarm families")
assert(source_has("box.trap_difficulty = disarm_careful_threshold"),
       "greylisted traps no longer use the configured careful threshold")
assert(source_has("pouch_adjective, pouch_noun, full_pouch_container"),
       "full-pouch swap lost adjective+noun semantics")
assert(source_has("if not dr.equipment.lower_item(noun) then return false end")
       and source_has("if not dr.equipment.drci_get_item(noun) then return false end"),
       "single-gem full-pouch recovery lost its lower/swap/re-get sequence")
assert(source_has("[pick] could not retrieve ")
       and source_has("; skipping"),
       "ambiguous loot item no longer logs and skips locally")
assert(not source_has("activities.pick_refill_ring"),
       "explicit refill regained the obsolete extra enable gate")
assert(source_has("initial_spare_pouch_count - spare_pouch_count()"),
       "pouch restock no longer measures initial minus final inventory")
-- Single worn pouch (free-to-play, 2026-09-10): the swap runs at start,
-- reverses on the normal AND error exits, and the emergency stop handler
-- blind-sends the reverse. The off-duty pouch never touches the
-- full-pouch container (the handoff counts every pouch there as full).
assert(source_has("activities.pick_swap_worn_pouch")
       and source_has("activities.pick_offduty_pouch_container"),
       "pick lost the single-worn-pouch settings")
assert(source_count("swap_back_hunting_pouch()") >= 2
       and source_has("swap_in_box_pouch()"),
       "pouch swap must run at start and reverse on both exits")
assert(source_has("drci_put_away_item(hunting, offduty_pouch_container)")
       and not source_has("drci_put_away_item(hunting, full_pouch_container)"),
       "the off-duty hunting pouch must go to the off-duty container, never the full-pouch container")

-- Refill price capture must be digits-only (live 2026-08-27: a loose
-- phrase capture turned Kilam's quote into "offer that to you for 270").
-- Exercise the exact pattern against the two live quote lines.
assert(source_has('string.gsub(price[2], ",", "")'),
       "pick refill price capture lost its digits-only extraction")
local price_pattern =
  "(?i)(\\d[\\d,]*)\\s+(?:copper\\s+)?(?:kronar|lirum|dokora|dok|coin)s?"
local kilam = dr.captures(price_pattern,
  'Kilam says, "I\'ll give that to you for 270 dokoras."')
assert(kilam and kilam[2] == "270",
       "price capture failed Kilam's live quote")
local malik = dr.captures(price_pattern,
  'Malik nods and says, "That would suit you well!  I can let that go for...45 doks."')
assert(malik and malik[2] == "45",
       "price capture failed Malik's live quote")

local values = {
  ["activities.pick_room"] = 2032019,
  ["activities.pick_box_sources"] = "backpack",
  ["activities.pick_lockpick_container"] = "lockpick wristcuff",
  ["activities.pick_box_pouch_adjective"] = "dotted",
  ["activities.pick_full_pouch_container"] = "backpack",
  ["activities.pick_spare_pouch_container"] = "haversack",
  ["activities.pick_swap_worn_pouch"] = false,
  ["activities.pick_offduty_pouch_container"] = "",
  ["activities.pick_too_hard_threshold"] = 10,
  ["activities.pick_use_glance"] = false,
  ["activities.pick_stop_on_mindlock"] = false,
  ["activities.pick_use_lockpick_ring"] = true,
  ["activities.pick_skip_lockpick_ring_refill"] = false,
  ["activities.pick_keep_nouns"] = "",
  ["activities.pick_debug"] = false,
}
dr.settings.get = function(id)
  if values[id] == nil then return nil, "unknown_setting" end
  return values[id]
end
dr.skills.get = function(name)
  assert(name == "Locksmithing")
  return { name = name, mindstate = 0 }
end
dr.health.check = function()
  return { wounds = {}, bleeders = {}, parasites = {}, lodged = {},
    poisoned = false, diseased = false, score = 0 }
end

local right_hand = nil
local left_hand = nil
dr.hands = function()
  return {
    right = right_hand or { empty = true, id = "", noun = "", text = "Empty" },
    left = left_hand or { empty = true, id = "", noun = "", text = "Empty" },
  }
end

local commands = {}
local identify_count = 0
local lock_identify_count = 0
local loose_lockpick_stowed = 0
local scenario = "success"
local rummages = {}
local opened_containers = {}
local support = dr.activity_support
support.walk = function(room) assert(room == 2032019) end
support.fix_standing = function() return true end
dr.equipment.rummage = function(kind, container)
  assert(kind == "B" and container == "backpack")
  rummages[#rummages + 1] = container
  if scenario == "empty" then return {} end
  return { "wooden chest" }
end
dr.equipment.open_container = function(container)
  opened_containers[#opened_containers + 1] = container
  return true
end
dr.equipment.drci_put_away_item = function(noun, container, retries, preposition)
  assert(noun == "lockpick" and container == "lockpick wristcuff")
  assert(retries == nil and preposition == "on")
  left_hand = nil
  loose_lockpick_stowed = loose_lockpick_stowed + 1
  return true
end
dr.equipment.drci_stow_hand = function(side)
  if side == "left" then left_hand = nil else right_hand = nil end
  return true
end
dr.equipment.drci_fill_gem_pouch_with_container = function(
    adjective, noun, source, full_container, spare_container, should_tie)
  assert(adjective == "dotted" and noun == "pouch" and source == "chest")
  assert(full_container == "backpack" and spare_container == "haversack")
  assert(should_tie == true)
end
local managed_item = { hinders_lockpicking = true }
dr.equipment.get_combat_items = function() return { "scale helm" } end
dr.equipment.desc_to_items = function() return { managed_item } end
dr.equipment.empty_hands = function() return true end
dr.equipment.remove_item = function(item)
  assert(item == managed_item)
  return true
end
dr.equipment.wear_items = function(items)
  assert(#items == 1 and items[1] == managed_item)
end
dr.equipment.wear_equipment_set = function(name)
  assert(name == "standard")
  return true
end
support.command = function(command, patterns)
  commands[#commands + 1] = command
  if command == "appraise my lockpick wristcuff quick" then
    return { reason = "match", pattern_index = 1, match = "It appears to be full." }
  elseif command == "rummage /C pouch in my haversack" then
    return { reason = "match", pattern_index = 1,
             match = "You rummage through the haversack and find nothing.",
             text = "You rummage through the haversack and find nothing." }
  elseif command == "sit" then
    return { reason = "match", pattern_index = 1, match = "You sit down." }
  elseif command == "get my wooden chest from my backpack" then
    right_hand = { empty = false, id = "box-1", noun = "chest", text = "a chest" }
    return { reason = "match", pattern_index = 1, match = "You get a chest." }
  elseif command == "disarm my chest identify" then
    identify_count = identify_count + 1
    if scenario == "safe_retry" and identify_count == 1 then
      return { reason = "match", pattern_index = 22,
               match = "Thanks to an instinct provided by your sense of security" }
    end
    if scenario == "failure" then
      return { reason = "match", pattern_index = 18,
               match = "A stream of corrosive acid sprays out from the chest" }
    end
    if identify_count < 3 then
      return { reason = "match", pattern_index = 20,
               match = "fails to reveal to you what type of trap protects it" }
    end
    return { reason = "match", pattern_index = 1,
             match = "An aged grandmother could defeat this trap in her sleep" }
  elseif command == "disarm my chest quick" then
    if scenario == "lost_box" then
      right_hand = nil
      return { reason = "timeout" }
    end
    return { reason = "match", pattern_index = 4,
             match = "stopping it up and disarming the trap" }
  elseif command == "pick my chest ident" then
    lock_identify_count = lock_identify_count + 1
    if scenario == "empty_hand" and lock_identify_count == 1 then
      left_hand = { empty = false, id = "pick-1", noun = "lockpick",
                    text = "a stout iron lockpick" }
      return { reason = "match", pattern_index = 20,
               match = "You had better have an empty hand first" }
    end
    return { reason = "match", pattern_index = 1,
             match = "An aged grandmother could open this" }
  elseif command == "pick my chest quick" then
    return { reason = "match", pattern_index = 2,
             match = "you remove your lockpick and open and remove the lock" }
  elseif command == "open my chest" then
    if scenario == "locked_loot" then
      return { reason = "match", pattern_index = 2,
               match = "It is locked." }
    end
    return { reason = "match", pattern_index = 1,
             match = "In the chest you see nothing." }
  elseif command == "fill my dotted pouch with my chest" then
    return { reason = "match", pattern_index = 1,
             match = "There aren't any gems in the chest." }
  elseif command == "tie my dotted pouch" then
    return { reason = "match", pattern_index = 1, match = "It is already tied." }
  elseif command == "look in my chest" then
    return { reason = "match", pattern_index = 1,
             match = "There is nothing in there." }
  elseif command == "dismantle my chest" then
    right_hand = nil
    return { reason = "match", pattern_index = 2, match = "Roundtime: 3 sec." }
  end
  error("unexpected pick probe command: " .. command)
end

local result = dr.activities.run("pick", { argv = {} })
assert(result.ok and result.status == "complete" and result.boxes == 1)
assert(identify_count == 3, "trap identify did not continue after repeated failures")
for _, command in ipairs(commands) do
  assert(not string.find(string.lower(command), "blind", 1, true),
         "custom pick emitted a blind command")
end
assert(commands[#commands - 2] == "dismantle my chest", table.concat(commands, " | "))
assert(commands[3] == "get my wooden chest from my backpack",
       "box adjective was discarded before retrieval")
assert(table.concat(opened_containers, "|") ==
       "my backpack|my haversack",
       "configured containers were not opened once after source preflight")

scenario = "failure"
commands = {}
identify_count = 0
right_hand = nil
left_hand = nil
local sprung = dr.activities.run("pick", { argv = {} })
assert(sprung.ok and sprung.status == "complete",
       "sprung trap did not resume picking after danger handling")
assert(commands[#commands - 2] == "dismantle my chest",
       "sprung-trap failure did not resume through box disposal")

scenario = "safe_retry"
commands = {}
identify_count = 0
lock_identify_count = 0
right_hand = nil
left_hand = nil
local safe_retry = dr.activities.run("pick", { argv = {} })
assert(safe_retry.ok and safe_retry.status == "complete")
assert(identify_count == 2,
       "Safe-instinct trap response did not retry identification")

scenario = "empty_hand"
commands = {}
identify_count = 0
lock_identify_count = 0
loose_lockpick_stowed = 0
right_hand = nil
left_hand = nil
local empty_hand = dr.activities.run("pick", { argv = {} })
assert(empty_hand.ok and empty_hand.status == "complete")
assert(lock_identify_count == 2 and loose_lockpick_stowed == 1,
       "empty-hand recovery did not synchronously return the loose lockpick")

scenario = "locked_loot"
commands = {}
identify_count = 0
lock_identify_count = 0
right_hand = nil
left_hand = nil
local locked_loot = dr.activities.run("pick", { argv = {} })
assert(locked_loot.ok and locked_loot.status == "complete")
assert(commands[#commands - 2] == "dismantle my chest",
       "locked loot response did not dispose and advance locally")

scenario = "lost_box"
commands = {}
identify_count = 0
lock_identify_count = 0
right_hand = nil
left_hand = nil
local lost_box = dr.activities.run("pick", { argv = {} })
assert(lost_box.ok and lost_box.status == "no_boxes" and lost_box.boxes == 0,
       "lost box did not terminate its guarded loop and advance")

scenario = "empty"
commands = {}
rummages = {}
right_hand = nil
left_hand = nil
opened_containers = {}
local empty = dr.activities.run("pick", { argv = {} })
assert(empty.ok and empty.status == "no_boxes" and empty.boxes == 0)
assert(#rummages == 1 and #commands == 0,
       "empty Pick touched gear, pouches, buffs, or containers")
assert(#opened_containers == 0,
       "empty Pick opened configured containers before confirming work")

scenario = "refill"
commands = {}
local refilled = dr.activities.run("pick", { argv = { "refill" } })
assert(refilled.ok and refilled.status == "refilled")
assert(#commands == 1 and commands[1] == "appraise my lockpick wristcuff quick",
       "refill-only mode did not stop after finding a full lockpick container")

values["activities.pick_use_lockpick_ring"] = false
values["activities.pick_lockpick_container"] = ""
commands = {}
local refill_disabled = dr.activities.run("pick", { argv = { "refill" } })
assert(refill_disabled.ok and refill_disabled.status == "refilled")
assert(#commands == 0,
       "disabled explicit refill should honor the use-ring gate without error")
dr.log("pick-behavior-probe: ok")
