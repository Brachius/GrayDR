local support = dr.activity_support
local context = ... or {}

-- A configured Master Train row is already an intentional invocation. Direct
-- use retains Lich Burgle's safety word so a typo cannot start a caper.
if context.coordinator ~= "master-train" and not support.has_arg(context, "start") then
  error("standalone burgle requires: .burgle start", 0)
end

local function exact_contains(values, wanted)
  for _, value in ipairs(values or {}) do
    if value == wanted then return true end
  end
  return false
end

local function override(name)
  for _, value in ipairs(support.argv(context)) do
    local capture = dr.captures("(?i)^" .. name .. "=(.+)$", tostring(value))
    if capture then return capture[2] end
  end
  return nil
end

-- The rooms to start from, a list in the Studio like Lich's own room setting;
-- the run goes to the closest one. roomid= on the command line is that room.
local rooms = {}
if tonumber(override("roomid")) then
  rooms[1] = tonumber(override("roomid"))
else
  for _, value in ipairs(support.setting("activities.burgle_room", {})) do
    if tonumber(value) and tonumber(value) > 0 then rooms[#rooms + 1] = tonumber(value) end
  end
end
local entry = string.lower(override("entry") or support.setting(
  "activities.burgle_entry", "prioritylockpick"))
-- One lockpick holder for every script that picks (Brachius 2026-10-04).
local lockpick_container = support.setting(
  "activities.pick_lockpick_container", "")
local use_lockpick_ring = support.setting(
  "activities.burgle_use_lockpick_ring", true)
local rope_adjective = support.setting(
  "activities.burgle_rope_adjective", "heavy")
local loot_container = support.setting(
  "activities.burgle_loot_container", "")
local loot_action = string.lower(override("loot_type") or support.setting(
  "activities.burgle_loot_action", "pawn"))
local max_searches = support.setting(
  "activities.burgle_max_searches", 2)
local max_priority_mindstate = support.setting(
  "activities.burgle_max_priority_mindstate", 26)
local safe_mode = support.setting(
  "activities.burgle_safe_mode", true)
local retry_search = support.setting(
  "activities.burgle_retry", false)
local stealth_inside = support.setting(
  "activities.burgle_stealth_inside", true)
local blacklist = support.split(support.setting(
  "activities.burgle_room_blacklist", "Kitchen"))
local whitelist = support.split(support.setting(
  "activities.burgle_item_whitelist",
  "memory orb; jewelry box; keepsake box"))
local prioritize_rooms = support.split(support.setting(
  "activities.burgle_prioritize_rooms", ""))
local room_priority_type = string.lower(support.setting(
  "activities.burgle_room_priority_type", "any"))
local pawn_room = support.setting(
  "activities.burgle_pawn_room", 0)
local bin_room = support.setting(
  "activities.burgle_bin_room", 0)
local worn_trashcan = support.setting("character.trash_container", "")
if worn_trashcan == "" then
  worn_trashcan = support.setting("activities.burgle_worn_trashcan", "")
end
local worn_trashcan_verb = support.setting(
  "character.trash_container_verb", "")
if worn_trashcan_verb == "" then
  worn_trashcan_verb = support.setting(
    "activities.burgle_worn_trashcan_verb", "")
end
local follow = support.has_arg(context, "follow")

local disposal_services = nil
local function local_disposal_services()
  if disposal_services then return disposal_services end
  local town, why = dr.services.current({ required={} })
  if not town then
    dr.log("[burgle] local disposal services unavailable: " .. tostring(why))
    town = {}
  end
  disposal_services = town
  return town
end

local function thief_guild()
  if not dr.char_info then return false end
  local info = dr.char_info()
  return type(info) == "table" and info.observed == true
    and string.lower(tostring(info.guild or "")) == "thief"
end

local valid_entries = {
  lockpick = true, rope = true, cycle = true,
  prioritylockpick = true, priorityrope = true,
}
local valid_loot_actions = {
  drop = true, keep = true, pawn = true, bin = true, trashcan = true,
}
if not valid_entries[entry] then
  error("invalid burgle entry method: " .. entry, 0)
end
if not valid_loot_actions[loot_action] then
  error("invalid burgle loot action: " .. loot_action, 0)
end
if #rooms == 0 then
  error("burgle room must be configured in Training Activities", 0)
end
if max_searches > 0 and loot_container == "" then
  error("burgle loot container must be configured when searches are enabled", 0)
end
if loot_action == "trashcan"
    and (worn_trashcan == "" or worn_trashcan_verb == "") then
  error("burgle trashcan loot requires a configured worn trashcan and activation verb", 0)
end

local reverse = {
  east = "west", west = "east", north = "south", south = "north",
  northeast = "southwest", southwest = "northeast",
  northwest = "southeast", southeast = "northwest",
}
local searchable = {
  Kitchen = "counter", Bedroom = "bed", Armory = "rack",
  Library = "bookshelf", Sanctum = "desk", ["Work Room"] = "table",
}

-- Priority-room validation is deliberately best effort, as it is in Lich.
do
  local accepted = {}
  for _, kind in ipairs(prioritize_rooms) do
    if searchable[kind] and not exact_contains(blacklist, kind) then
      accepted[#accepted + 1] = kind
    else
      dr.log("[burgle] ignoring unknown or blacklisted priority room: " .. kind)
    end
  end
  prioritize_rooms = accepted
  if room_priority_type ~= "any" and room_priority_type ~= "inorder" then
    dr.log("[burgle] invalid room priority type; using any")
    room_priority_type = "any"
  end
end

local loot = {}
local searches = 0
local watches_active = false

local function remove_watches()
  if not watches_active then return end
  dr.watch.remove("burgle-footsteps")
  dr.watch.remove("group-burgle-leave")
  dr.watch.remove("group-burgle-disband")
  watches_active = false
end

local function watched(name)
  local value = dr.watch.get(name)
  return type(value) == "table" and value.reason == "match"
end

local function footsteps()
  return safe_mode and watches_active and watched("burgle-footsteps")
end

local function setup_watches()
  watches_active = true
  if safe_mode then
    dr.watch.add("burgle-footsteps", {
      { pattern = "Footsteps nearby make you wonder if you're pushing your luck\\." },
    })
  end
  dr.watch.add("group-burgle-disband", {
    { pattern = "With aid from your group" },
  })
  dr.watch.add("group-burgle-leave", {
    { pattern = "With aid from (?:his|her) group" },
  })
end

local function item_exists(reference)
  if reference == "" then return false end
  return dr.equipment.drci_exists(reference)
end

local function entry_exists(kind)
  if kind == "rope" then
    return item_exists(rope_adjective .. " rope")
  end
  if kind == "lockpick" then
    if use_lockpick_ring then return item_exists(lockpick_container) end
    return item_exists("lockpick")
  end
  return false
end

local function select_flexible_entry(preferred)
  if entry_exists(preferred) then return preferred end
  local alternate = preferred == "rope" and "lockpick" or "rope"
  if entry_exists(alternate) then
    dr.log("[burgle] preferred " .. preferred .. " entry is unavailable; using "
           .. alternate)
    return alternate
  end
  error("could not find any configured Burgle entry method", 0)
end

local function select_entry()
  if follow then return nil end
  if entry == "rope" or entry == "lockpick" then
    if not entry_exists(entry) then
      local reference = entry == "rope" and (rope_adjective .. " rope")
        or (use_lockpick_ring and lockpick_container or "lockpick")
      error("could not find Burgle entry item: " .. reference, 0)
    end
    return entry
  end

  local athletics = support.skill("Athletics")
  local locksmithing = support.skill("Locksmithing")
  local preferred
  if entry == "priorityrope" then
    preferred = (athletics.mindstate <= max_priority_mindstate
      or athletics.mindstate < locksmithing.mindstate) and "rope" or "lockpick"
  elseif entry == "prioritylockpick" then
    preferred = (locksmithing.mindstate <= max_priority_mindstate
      or locksmithing.mindstate < athletics.mindstate) and "lockpick" or "rope"
  elseif athletics.mindstate < locksmithing.mindstate then
    preferred = "rope"
  elseif athletics.mindstate > locksmithing.mindstate then
    preferred = "lockpick"
  elseif athletics.rank < locksmithing.rank then
    preferred = "rope"
  else
    preferred = "lockpick"
  end
  return select_flexible_entry(preferred)
end

local function get_entry(kind)
  if kind == nil or (kind == "lockpick" and use_lockpick_ring) then return end
  local reference = kind == "rope" and (rope_adjective .. " rope") or "lockpick"
  local result = support.command("get my " .. reference, {
    "(?i)You get|You are already holding",
    "(?i)What were you|I could not find",
  })
  if result.reason ~= "match" or result.pattern_index ~= 1 then
    error("could not retrieve Burgle entry item: " .. reference, 0)
  end
end

local function ensure_hidden()
  if dr.status("IconINVISIBLE") == "y" or dr.status("IconHIDDEN") == "y" then
    return true
  end
  for _ = 1, 3 do
    local result = support.command("hide", {
      "(?i)You melt into|You blend|You slip into|already hidden",
      "(?i)cannot hide|can't hide|nowhere to hide",
    })
    if result.reason == "match" and result.pattern_index == 1 then return true end
  end
  error("could not hide before burgling", 0)
end

local function room_kind()
  local title = tostring(dr.field("room").title or "")
  local capture = dr.captures("Someone Else's Home, ([^\\]]+)", title)
  return capture and capture[2] or nil
end

local function exits()
  local values = {}
  for _, direction in ipairs(dr.field("room").exit_directions or {}) do
    if reverse[direction] then values[#values + 1] = direction end
  end
  return values
end

-- The moves taken from the entry room, in order (a move back pops). Every
-- error path inside the house walks this back to the window first.
local path_from_entry = {}

local function inside_house()
  local title = tostring((dr.field("room") or {}).title or "")
  return string.find(title, "Someone Else's Home", 1, true) ~= nil
end

local function move(direction)
  if not reverse[direction] then
    error("Burgle cannot reverse unsupported exit: " .. tostring(direction), 0)
  end
  local function arrived()
    if #path_from_entry > 0
        and direction == reverse[path_from_entry[#path_from_entry]] then
      path_from_entry[#path_from_entry] = nil
    else
      path_from_entry[#path_from_entry + 1] = direction
    end
  end
  if stealth_inside and dr.status("IconINVISIBLE") ~= "y"
      and dr.status("IconHIDDEN") == "y" and searches < max_searches
      and not footsteps() then
    -- The refusals are anchored to the line start (support.command matches
    -- case-free): "Lacking the knowledge to throw your voice, you can't
    -- whisper from the shadows." was read as a refused sneak while the
    -- sneak went through, the plain move then hit "You can't go there."
    -- and the caper ended with Ratti's hand (2026-09-25).
    local sneaked = support.command("sneak " .. direction, {
      "Someone Else's Home",
      "^Sneaking is an|^You can't|^In YOUR condition",
    })
    if sneaked.reason == "match" and sneaked.pattern_index == 1 then
      arrived()
      return
    end
  end

  -- This ordinary move is load-bearing Lich behavior. It must execute while
  -- retreating even after footsteps and after the search budget is exhausted.
  local moved = support.command(direction, {
    "Someone Else's Home", "^You can't go there",
  })
  if moved.reason == "match" and moved.pattern_index == 1 then
    arrived()
    return
  end
  if moved.reason == "match" then
    error("Burgle movement failed for " .. direction .. ": the game says \"You"
          .. " can't go there.\" (exits here: " .. table.concat(exits(), ", ")
          .. ")", 0)
  end
  error("Burgle movement failed for " .. direction .. ": "
        .. tostring(moved.reason), 0)
end

-- A failure inside the house: walk the recorded path back to the entry room
-- and out of the window BEFORE the error goes anywhere. A hand was lost to
-- master-train carrying on with the next step from a bedroom (Ratti
-- 2026-09-25). Still inside afterwards = FATAL, nothing else may run.
local function escape_after_failure(why)
  if not inside_house() then return end
  dr.log("[burgle] " .. tostring(why) .. "; leaving the burgled home first")
  for index = #path_from_entry, 1, -1 do
    local back = reverse[path_from_entry[index]]
    local moved = support.command(back, {
      "Someone Else's Home", "^You can't go there",
    })
    if moved.reason ~= "match" or moved.pattern_index ~= 1 then break end
  end
  path_from_entry = {}
  local room_before_exit = tonumber((dr.field("room") or {}).number)
  local escaped = support.command("go window", {
    "You take a moment to reflect on the caper",
  }, { timeout_ms = 15000 })
  if escaped.reason ~= "match" or escaped.pattern_index ~= 1 then
    error("FATAL: still inside the burgled home after: " .. tostring(why)
          .. ". Walk back to the entry room and GO WINDOW by hand before"
          .. " running anything else.", 0)
  end
  -- The room block follows the caper line: let it land so the stop
  -- handler reads the bailey, not the kitchen.
  if tonumber((dr.field("room") or {}).number) == room_before_exit then
    dr.wait_room()
  end
end

local function hand_holds(id)
  local hands = dr.hands()
  return (not hands.right.empty and hands.right.id == id)
    or (not hands.left.empty and hands.left.id == id)
end

local function drop_item(item)
  while hand_holds(item.id) do
    local result = support.command("drop #" .. item.id, {
      "(?i)You drop|You spread|You wince|smashing it to bits",
      "(?i)would damage it|Something appears different about",
      "(?i)What were you",
    })
    if result.reason ~= "match" then
      error("could not drop Burgle loot #" .. item.id .. ": "
            .. tostring(result.reason), 0)
    end
    if result.pattern_index == 3 and hand_holds(item.id) then
      error("game no longer recognizes held Burgle loot #" .. item.id, 0)
    end
  end
end

local function put_item(item)
  while hand_holds(item.id) do
    local result = support.command(
      "put #" .. item.id .. " in my " .. loot_container, {
        "(?i)You put|You drop",
        "(?i)perhaps try doing that again",
        "(?i)But that's closed|That is closed|While it's closed",
        "(?i)What were you",
        "(?i)You can't do that|You can't put that there|no matter how you arrange it|even after stuffing|too \\w+ to fit in|There isn't any more room|That's too heavy|Weirdly, you can't manage|There's no room",
      })
    if result.reason ~= "match" then
      drop_item(item)
      return false
    end
    if result.pattern_index == 1 then return true end
    if result.pattern_index == 2 then
      -- Native Burgle retries this transient response with no other action.
    elseif result.pattern_index == 3 then
      -- (Brachius 2026-09-20: scripts never open containers to recover; a closed container is a hard stop so the closer gets found)
      error("FATAL: " .. loot_container .. " is closed; " .. tostring(item.text or item.id) .. " could not be put away. Nothing opens containers any more: find what closed it.", 0)
    elseif result.pattern_index == 4 and not hand_holds(item.id) then
      return false
    else
      drop_item(item)
      return false
    end
  end
  return false
end

local function dispose_trash(item)
  if worn_trashcan ~= "" then
    local result = support.command(
      "put #" .. item.id .. " in my " .. worn_trashcan, {
        "(?i)You put|You drop|disappears into|vanishes into",
        "(?i)perhaps try|would damage|can't put|What were you",
      })
    if result.reason == "match" and result.pattern_index == 1
        and not hand_holds(item.id) then
      if worn_trashcan_verb ~= "" then
        for _ = 1, 2 do
          support.command(worn_trashcan_verb .. " my " .. worn_trashcan, {
            "(?i)You |already|nothing happens|What were you",
          }, { timeout_ms = 5000 })
        end
      end
      return
    end
  end
  drop_item(item)
end

local function is_whitelisted(item)
  return exact_contains(whitelist, item.text)
    or exact_contains(whitelist, item.noun)
end

local function store_hand(hand)
  if hand.empty or footsteps() then return end
  local item = { id = hand.id, text = hand.text, noun = hand.noun }
  if hand.noun == "rope" or hand.noun == "lockpick" then
    local result = support.command("stow #" .. hand.id, {
      "(?i)You put|You stow|You tuck|You sling",
      "(?i)Stow what|can't stow|no room|too full",
    })
    if result.reason ~= "match" or result.pattern_index ~= 1 then
      error("could not stow Burgle entry item", 0)
    end
    return
  end
  if is_whitelisted(item) then
    put_item(item)
    return
  end
  if loot_action == "trashcan" then
    dispose_trash(item)
    return
  end
  if put_item(item) then
    loot[#loot + 1] = item
  end
end

local function store_loot()
  if footsteps() then return end
  local hands = dr.hands()
  store_hand(hands.right)
  if footsteps() then return end
  hands = dr.hands()
  store_hand(hands.left)
end

local function hide_inside_once()
  if not stealth_inside or dr.status("IconINVISIBLE") == "y"
      or dr.status("IconHIDDEN") == "y" then return end
  local result = support.command("hide", {
    "(?i)You melt into|You blend|You slip into|already hidden",
    "(?i)cannot hide|can't hide|nowhere to hide",
  })
  if result.reason ~= "match" or result.pattern_index ~= 1 then
    dr.log("[burgle] could not rehide; searching to avoid delay")
  end
end

local function search_for_loot(target)
  if footsteps() or searches >= max_searches then return end
  hide_inside_once()
  if footsteps() then return end

  local result = support.command("search " .. target, {
    "(?i)It looks valuable",
    "(?i)Roundtime",
    "(?i)I could not",
  })
  if result.reason ~= "match" then
    error("Burgle search failed: " .. tostring(result.reason), 0)
  end
  dr.wait_roundtime()
  searches = searches + 1
  if result.pattern_index == 1 then
    local hands = dr.hands()
    if not hands.right.empty and not hands.left.empty then store_loot() end
  elseif retry_search and searches < max_searches and not footsteps() then
    search_for_loot(target)
  end
end

local function random_unvisited(all, visited)
  local available = {}
  for _, direction in ipairs(all) do
    if not visited[direction] then available[#available + 1] = direction end
  end
  if #available == 0 then return nil end
  return available[math.random(#available)]
end

local function rob_the_place(direction)
  local visited = {}
  if direction then visited[direction] = true end
  local kind = room_kind()
  if not kind then return end

  if not exact_contains(blacklist, kind) and searchable[kind] then
    search_for_loot(searchable[kind])
  end
  while searches < max_searches and not footsteps() do
    local direction_out = random_unvisited(exits(), visited)
    if not direction_out then break end
    visited[direction_out] = true
    local direction_back = reverse[direction_out]
    move(direction_out)
    if not footsteps() then rob_the_place(direction_back) end
    move(direction_back)
  end
end

local function map_house(path, direction, map)
  path = path or {}
  map = map or { order = {} }
  local visited = {}
  if direction then visited[direction] = true end
  local kind = room_kind()
  if not kind or map[kind] then return map end
  local copy = {}
  for index, value in ipairs(path) do copy[index] = value end
  map[kind] = copy
  map.order[#map.order + 1] = kind

  while not footsteps() do
    local direction_out = random_unvisited(exits(), visited)
    if not direction_out then break end
    visited[direction_out] = true
    local direction_back = reverse[direction_out]
    move(direction_out)
    if not footsteps() then
      local child = {}
      for index, value in ipairs(path) do child[index] = value end
      child[#child + 1] = direction_out
      map_house(child, direction_back, map)
    end
    move(direction_back)
  end
  return map
end

local function path_between(from, to)
  local common = 0
  while common < #from and common < #to
      and from[common + 1] == to[common + 1] do
    common = common + 1
  end
  local result = {}
  for index = #from, common + 1, -1 do
    result[#result + 1] = reverse[from[index]]
  end
  for index = common + 1, #to do result[#result + 1] = to[index] end
  return result
end

local function search_queue(map)
  local candidates = {}
  for _, kind in ipairs(map.order) do
    if searchable[kind] and not exact_contains(blacklist, kind) then
      candidates[#candidates + 1] = kind
    end
  end
  local priority = {}
  if room_priority_type == "inorder" then
    for _, wanted in ipairs(prioritize_rooms) do
      if map[wanted] and exact_contains(candidates, wanted) then
        priority[#priority + 1] = wanted
      end
    end
  else
    for _, kind in ipairs(candidates) do
      if exact_contains(prioritize_rooms, kind) then
        priority[#priority + 1] = kind
      end
    end
  end
  local result = {}
  for _, kind in ipairs(priority) do result[#result + 1] = kind end
  for _, kind in ipairs(candidates) do
    if not exact_contains(priority, kind) then result[#result + 1] = kind end
  end
  return result
end

local function rob_the_place_prioritized()
  local map = map_house()
  if footsteps() then return end
  local current = {}
  for _, kind in ipairs(search_queue(map)) do
    if searches >= max_searches or footsteps() then break end
    for _, direction in ipairs(path_between(current, map[kind])) do move(direction) end
    current = map[kind]
    search_for_loot(searchable[kind])
  end
  for _, direction in ipairs(path_between(current, {})) do move(direction) end
end

local function pawn_item(item)
  local sold = support.command("sell #" .. item.id, {
    "(?i)You sell your",
    "(?i)You'll want to empty that first|shakes (?:his|her) head and says|briefly glances at your|growls and says|folk around here that'd slit|much too fine for me|Bynari laughs",
  })
  if sold.reason ~= "match" or sold.pattern_index ~= 1 then drop_item(item) end
end

local function process_loot()
  if loot_action ~= "drop" and loot_action ~= "pawn" and loot_action ~= "bin" then
    return
  end
  if #loot == 0 then return end

  local resolved_pawn = tonumber(pawn_room)
  if not resolved_pawn or resolved_pawn <= 0 then
    resolved_pawn = nil
    if loot_action ~= "drop" then
      local shop, why = dr.services.closest("pawnshop")
      if shop then resolved_pawn = shop.pawnshop
      else dr.log("[burgle] no pawnshop found: " .. tostring(why)) end
    end
  end
  local resolved_bin = tonumber(bin_room)
  if not resolved_bin or resolved_bin <= 0 then
    resolved_bin = loot_action == "bin" and local_disposal_services().thief_bin or nil
  end

  if loot_action == "bin" and (not thief_guild() or not resolved_bin) then
    dr.log("[burgle] thief bin is unavailable; falling back to pawn")
    loot_action = "pawn"
  end
  if loot_action == "pawn" and resolved_pawn then
    support.walk(resolved_pawn, "the local Burgle pawnshop")
  elseif loot_action == "pawn" then
    dr.log("[burgle] no pawnshop configured; falling back to drop")
    loot_action = "drop"
  elseif loot_action == "bin" and resolved_bin then
    support.walk(resolved_bin, "the local Burgle thief bin")
  elseif loot_action == "bin" then
    dr.log("[burgle] no thief bin configured; falling back to pawn")
    loot_action = "pawn"
    if resolved_pawn then
      support.walk(resolved_pawn, "the local Burgle pawnshop")
    else
      loot_action = "drop"
    end
  end

  for _, item in ipairs(loot) do
    local got = support.command(
      "get #" .. item.id .. " from my " .. loot_container, {
        "(?i)You get",
        "(?i)What were you referring|I could not find",
      })
    if got.reason == "match" and got.pattern_index == 1 then
      if loot_action == "pawn" then
        pawn_item(item)
      elseif loot_action == "bin" then
        local binned = support.command("put #" .. item.id .. " in bin", {
          "(?i)falls into the .* bin",
          "(?i)What were you|can't put",
        })
        if binned.reason ~= "match" or binned.pattern_index ~= 1 then
          error("could not put Burgle loot in the thief bin: " .. item.text, 0)
        end
      else
        drop_item(item)
      end
    end
  end
end

local function main()
  -- A caller that already asked (zasele, before leaving the island) passes
  -- cooldown_checked: no second BURGLE RECALL.
  if not context.cooldown_checked then
    local on_cooldown, recall = support.burgle_on_cooldown()
    if on_cooldown == nil then
      error("Burgle recall failed: " .. tostring(recall.reason), 0)
    end
    if on_cooldown then
      dr.log("[burgle] still on cooldown; skipping")
      return { ok = true, status = "cooldown", searches = 0 }
    end
  end

  local selected_entry = select_entry()
  if not support.empty_hands() then error("Burgle requires empty hands", 0) end
  if not follow then
    local room, why = rooms[1], nil
    if #rooms > 1 then room, why = dr.services.closest_room(rooms) end
    if not room then error("no configured burgle room can be reached: " .. tostring(why), 0) end
    support.walk(room, "the configured burgle room")
  end
  get_entry(selected_entry)
  local playing = false
  for _, script in ipairs(dr.scripts.list()) do
    local name = string.lower(tostring(script.name or ""))
    local capture = dr.captures("(?i)(?:^|[\\\\/])([^\\\\/]+?)(?:\\.lua)?$", name)
    if capture then name = string.lower(capture[2]) end
    if name == "performance" or name == "play" then
      playing = true
      break
    end
  end
  if playing then support.stop_playing() end
  support.fix_standing()
  ensure_hidden()
  setup_watches()

  if follow then
    local entered = dr.wait_regex("Someone Else's Home", {
      scope = "line", timeout_ms = 0, complete_on_prompt = false,
    })
    if entered.reason ~= "match" then
      error("did not follow the group into a burgled home: "
            .. tostring(entered.reason), 0)
    end
  else
    local entered = support.command("burgle", { "Someone Else's Home" }, {
      timeout_ms = 15000,
    })
    if entered.reason ~= "match" or entered.pattern_index ~= 1 then
      error("could not enter the burgled home: "
            .. tostring(entered.match or entered.reason), 0)
    end
  end

  -- Inside the burgled home there is NO safe stopping point: the only
  -- exit is the window, so a graceful kill must wait until the caper is
  -- done and the character is back outside. Suppress the checkpoint for
  -- the whole in-house span (combat's pattern).
  path_from_entry = {}
  support.suppress_graceful_checkpoint(true)
  local house_ok, house_error = pcall(function()
    if watched("group-burgle-leave") then
      dr.activity_support.command("leave")
    elseif watched("group-burgle-disband") then
      dr.activity_support.command("disband stalk")
      dr.activity_support.command("disband group")
    else
      dr.wait_ms(1000)
    end

    if max_searches > 0 then
      if #prioritize_rooms == 0 then rob_the_place(nil)
      else rob_the_place_prioritized() end
    end

    local room_before_exit = tonumber((dr.field("room") or {}).number)
    if not room_before_exit then
      error("burgled-home room state is not observed before exit", 0)
    end
    local escaped = support.command("go window", {
      "You take a moment to reflect on the caper",
    }, { timeout_ms = 15000 })
    if escaped.reason ~= "match" or escaped.pattern_index ~= 1 then
      error("could not leave the burgled home", 0)
    end
    local room_after_exit = tonumber((dr.field("room") or {}).number)
    if room_after_exit == room_before_exit then
      dr.wait_room()
      room_after_exit = tonumber((dr.field("room") or {}).number)
    end
    if not room_after_exit or room_after_exit == room_before_exit then
      error("burgled-home exit did not reach an exterior room", 0)
    end
  end)
  if not house_ok then
    -- Still under the suppressed checkpoint: nothing may interrupt the
    -- way out.
    local out_ok, out_error = pcall(escape_after_failure, house_error)
    support.suppress_graceful_checkpoint(false)
    if not out_ok then error(out_error, 0) end
    error(house_error, 0)
  end
  support.suppress_graceful_checkpoint(false)

  dr.spells.release_invisibility()
  remove_watches()
  store_loot()
  process_loot()
  return { ok = true, status = "complete", searches = searches,
           loot_processed = #loot }
end

-- Emergency escape for external stops (command-only, no waits): walk the
-- recorded path back to the entry room, then the window. "go window" only
-- works from the entry room.
dr.activities.set_stop_handler(function()
  if inside_house() then
    for index = #path_from_entry, 1, -1 do
      dr.send(reverse[path_from_entry[index]])
    end
    dr.send("go window")
  end
end)

local ok, result = pcall(main)
remove_watches()
if not ok then error(result, 0) end
return result
