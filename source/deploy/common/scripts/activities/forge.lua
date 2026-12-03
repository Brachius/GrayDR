-- forge -- direct behavioral port of dr-scripts forge.lic.
--
-- Blacksmithing/armorsmithing/weaponsmithing: book and instructions
-- crafting, tempering, honing/balancing (weapons), lightening/reinforcing
-- (armor), resume, assembly (hilts/handles/padding/backing/poles/strips),
-- forge fuel and bellows management, grindstone spinning, slack-tub
-- cooling, oiling, stamping, ingot restow, private forge rental, and the
-- four finish modes.
--
-- Transcript baselines (2026-08-18): workorder streams from Braxa and
-- Alaint plus standalone armor and weapon crafts. Enhancement modes have
-- no baseline yet — first live use is their acceptance run.
--
-- GrayDR plumbing differences (behavior preserved):
--  * Flags become watches (capture-join identical); buff sets run via the
--    buffs activity; delegated cleanup matches cleanup_and_exit exactly.
--  * Adjustable tongs come from the native gear configuration
--    (gear.adjustable_tongs) instead of a YAML read.

local context = ... or {}
local support = dr.activity_support
local crafting = dr.crafting

-- Run fn with the graceful checkpoint suppressed, releasing it even when
-- fn throws: a span that must not be cut in half. Kept LOCAL on purpose --
-- a running master-train holds its old libs until it restarts, so a
-- hot-dropped activity must not depend on a new shared-lib function.
-- Keep the span as SMALL as the damage requires: one that also covers the
-- set-up swallows a stop that arrived before any work began and starts a
-- whole piece anyway (shaping, live 2026-09-19).
local function without_graceful_break(fn)
  support.suppress_graceful_checkpoint(true)
  local ok, result = pcall(fn)
  support.suppress_graceful_checkpoint(false)
  if not ok then error(result, 0) end
  return result
end

-- THE CRAFTING RECORD (Brachius 2026-09-20/21; the check and the clear live in
-- workorders.lua). Forge performs the strikes, so forge writes it: ONE
-- record right before the first pound (the ingot is on the anvil, nothing
-- irreversible has been sent) saying a piece is in progress and who owns
-- it. Nothing about progress is ever written - the drop can land one
-- command after any note; the check reads the piece's state from the game.
-- Only when workorders passes context.record; a hand-run .forge writes
-- nothing. Kept LOCAL (a running master-train keeps its old libs until it
-- restarts).
local RECORD_KEY = "craft_in_progress"
local recording = type(context.record) == "table" and context.record or nil

local function record_start()
  if not recording then return end
  local fields = {}
  for key, value in pairs(recording) do fields[key] = value end
  fields.room = tonumber((dr.field("room") or {}).number)
  fields.written = os.time()
  local ok, why = dr.vars.set(RECORD_KEY, fields)
  if ok ~= true then
    error("FATAL: the crafting record could not be written: "
      .. tostring(why), 0)
  end
  dr.log("Forge: crafting record written (" .. tostring(fields.recipe) .. ")")
end

local BOOK_TYPES = {
  blacksmithing = true, armorsmithing = true, weaponsmithing = true,
}
local ENHANCEMENTS = {
  temper = "temper",
  balance = "metal weapon balancing",
  hone = "metal weapon honing",
  lighten = "metal armor lightening",
  reinforce = "metal armor reinforcing",
}
local FINISHES = { hold = true, log = true, stow = true, trash = true }

local state = {
  belt = nil, home_tool = nil, home_command = nil, command = nil,
  location = nil, chapter = nil, book_type = nil, item = nil,
  recipe_name = nil, metal = nil, stamp = false, adjustable_tongs = false,
  next_spin = 0, resume = false,
}

local function message(text) dr.log("Forge: " .. text) end

local function setting(id, default) return support.setting(id, default) end

local function show_help()
  dr.log("SCRIPT CALL FORMAT (matches forge.lic):")
  dr.log("  .forge <blacksmithing|armorsmithing|weaponsmithing> <chapter>"
    .. " \"<recipe name>\" <metal> <noun> [hold|log|stow|trash] [skip]")
  dr.log("  .forge instructions <metal> <noun> [hold|log|stow|trash] [skip]")
  dr.log("  .forge <temper|balance|hone|lighten|reinforce> <noun> [skip]")
  dr.log("  .forge resume <blacksmithing|armorsmithing|weaponsmithing>"
    .. " <noun>")
  dr.log("  (The finish word is optional and may come first or last;"
    .. " default hold.)")
  return { ok = true, status = "help" }
end

-- forge.lic parse_args: required args fill from the front, optional args
-- (finish/skip/debug) are matched from whatever is left, anywhere.
local function parse_arguments()
  local argv = {}
  for _, value in ipairs(support.argv(context)) do
    argv[#argv + 1] = tostring(value)
  end
  if #argv == 0 then return nil end
  local extras = { finish = nil, skip = false }
  local rest = {}
  for _, word in ipairs(argv) do
    local lowered = string.lower(word)
    if FINISHES[lowered] and not extras.finish
        and not (BOOK_TYPES[lowered] or ENHANCEMENTS[lowered]) then
      extras.finish = lowered
    elseif lowered == "skip" then
      extras.skip = true
    elseif lowered == "debug" then
      local _ = lowered
    else
      rest[#rest + 1] = word
    end
  end
  local first = string.lower(rest[1] or "")
  if first == "resume" and BOOK_TYPES[string.lower(rest[2] or "")]
      and rest[3] then
    return { resume = true, book_type = string.lower(rest[2]),
             noun = rest[3], finish = extras.finish or "hold",
             skip = extras.skip }
  end
  if ENHANCEMENTS[first] and rest[2] and #rest == 2 then
    return { enhancement = first, noun = rest[2],
             finish = extras.finish or "hold", skip = extras.skip }
  end
  if first == "instructions" and rest[2] and rest[3] and #rest == 3 then
    return { instructions = true, metal = string.lower(rest[2]),
             noun = rest[3], finish = extras.finish or "hold",
             skip = extras.skip }
  end
  if BOOK_TYPES[first] and rest[2] and rest[3] and rest[4] and rest[5]
      and #rest == 5 then
    return { book_type = first, chapter = tonumber(rest[2]) or 1,
             recipe_name = rest[3], metal = string.lower(rest[4]),
             noun = rest[5], finish = extras.finish or "hold",
             skip = extras.skip }
  end
  return nil
end

local args = parse_arguments()
if not args then return show_help() end

local info = crafting.town_info("blacksmithing")
if not info then
  error("no blacksmithing facts for town '" .. crafting.town() .. "'", 0)
end
state.belt = crafting.belt()
state.item = args.noun
state.book_type = args.book_type
state.chapter = args.chapter
state.metal = args.metal
state.resume = args.resume and true or false
state.stamp = setting("crafting.mark_crafted_goods", false) and true or false
state.recipe_name = args.enhancement
  and ENHANCEMENTS[args.enhancement] or (args.recipe_name or "")
local finish_mode = args.finish
local cube = tostring(setting("crafting.cube_armor_piece", "") or "")
local master_book = tostring(setting(
  "crafting.master_crafting_book", "") or "")
local use_private_forge = setting("crafting.forge_use_private_forge", false)
local private_forge_cost = (tonumber(setting(
  "crafting.forge_private_forge_cost_platinum", 0.5)) or 0.5) * 10000

local tools = crafting.tools("blacksmithing")
local hammer = nil
for _, tool in ipairs(tools) do
  if dr.match("(?i)hammer|mallet", tool) then hammer = tool end
end

local function magic_cleanup() crafting.magic_cleanup() end

-- forge.lic stow_both_hands: DRC.right_hand then DRC.left_hand (fixed
-- names); stow handles nil.
local function stow_both_hands()
  crafting.stow_crafting_item(crafting.right_hand(), state.belt)
  crafting.stow_crafting_item(crafting.left_hand(), state.belt)
end

local function cleanup_and_exit(text)
  message(text)
  stow_both_hands()
  magic_cleanup()
  error("forge: " .. text, 0)
end

crafting.register_graceful_restore({
  belt = function() return state.belt end,
  watches = { "forge-assembly", "forge-work-done", "forge-ingot-restow",
              "forge-rental-warning" },
  cleanup = magic_cleanup,
  resume_hint = "work may remain on the anvil or forge; recover with: "
    .. "forge resume " .. tostring(state.item),
})

if crafting.bag() == "" then
  cleanup_and_exit("No crafting_container configured in your settings.")
end
if not hammer then
  cleanup_and_exit("No hammer or mallet among the tools on your Gear page (a row typed Tool).")
end

dr.buffs.run_for("forge")

-- validate_free_hand: holding the target item is fine; anything else exits.
do
  local hands = dr.hands()
  local right = hands.right
  local left = hands.left
  local function hand_ok(hand)
    return hand.empty
      or string.find(string.lower(hand.text),
                     string.lower(state.item), 1, true) ~= nil
  end
  local free = right.empty or left.empty
  if not (free and hand_ok(right) and hand_ok(left)) then
    local held = {}
    for _, hand in ipairs({ right, left }) do
      if not hand_ok(hand) then held[#held + 1] = hand.text end
    end
    message("Need a free hand to forge. Currently holding: "
      .. table.concat(held, " and "))
    cleanup_and_exit("Please stow extra items and try again.")
  end
end

-- setup_adjustable_tongs
local gear = dr.gear.list()
if gear and gear.adjustable_tongs and state.item ~= "tongs" then
  state.adjustable_tongs = crafting.get_adjust_tongs(
    "reset tongs", state.belt)
  crafting.stow_crafting_item("tongs", state.belt)
end

local function swap_tool(next_tool, skip)
  if string.find(next_tool, "tongs", 1, true) and state.adjustable_tongs then
    crafting.get_adjust_tongs("tongs", state.belt, state.adjustable_tongs)
  elseif string.find(next_tool, "shovel", 1, true)
      and state.adjustable_tongs then
    crafting.get_adjust_tongs("shovel", state.belt, state.adjustable_tongs)
  elseif not crafting.in_hands(next_tool) then
    if next_tool ~= "tongs" then
      -- forge.lic get_tool: DRCC.stow_crafting_item(DRC.right_hand, ...)
      crafting.stow_crafting_item(crafting.right_hand(), state.belt)
    end
    crafting.get_crafting_item(next_tool, state.belt, skip)
  end
  local verify = next_tool
  if next_tool == "shovel" and state.adjustable_tongs then verify = "tongs" end
  if not crafting.in_hands(verify) then
    cleanup_and_exit("Failed to get " .. next_tool .. ".")
  end
end

local function ready_hammer_with_tongs()
  swap_tool(hammer)
  swap_tool("tongs")
end

local function put_ingot_on_anvil()
  local function place()
    return support.command("put my ingot on anvil", {
      "^You put",
      "^What were you referring to",
      "^I could not find",
    })
  end

  local placed = place()
  if placed.reason == "match" and placed.pattern_index == 1 then return end

  message("No anvil accepted the ingot. Reacquiring a clean anvil.")
  if crafting.in_hands(hammer) then
    crafting.stow_crafting_item(hammer, state.belt)
  end
  if not crafting.find_anvil() then
    cleanup_and_exit("Could not reach a clean, available anvil.")
  end
  placed = place()
  if placed.reason ~= "match" or placed.pattern_index ~= 1 then
    cleanup_and_exit("Could not put the ingot on the anvil after reacquiring it.")
  end
end

local function ensure_item_in_left_hand(item)
  item = item or state.item
  if crafting.in_left_hand(item) then return end
  if crafting.in_right_hand(item) then
    support.command("swap", { "You move", "You have nothing" })
  else
    cleanup_and_exit("MISSING " .. item .. ". Please find it and restart.")
  end
end

local function prepare_item_in_left_hand(location)
  if crafting.in_left_hand(state.item) then return end
  stow_both_hands()
  local result = support.command("get " .. state.item .. " " .. location, {
    "You get", "What were you referring to\\?",
  })
  if result.reason == "match" and result.pattern_index == 2 then
    message("Failed to get " .. state.item .. " from " .. location .. ".")
  end
  ensure_item_in_left_hand()
end

local function setup_watches()
  dr.watch.add("forge-assembly", {
    { pattern = "another finished \\S+ shield (handle)" },
    { pattern = "another finished wooden (hilt|haft)" },
    { pattern = "another finished (long|short|small|large) leather (cord|backing)" },
    { pattern = "another finished (small|large) cloth (padding)" },
    { pattern = "another finished (long|short) wooden (pole)" },
    { pattern = "appears ready to be reinforced with some (leather strips)" },
  })
  dr.watch.add("forge-work-done", {
    { pattern = "from the successful .* process" },
    { pattern = "shows a slightly reduced weight" },
    { pattern = "shows improved protection" },
    { pattern = "Applying the final touches" },
    { pattern = "^The .* was successfully" },
  })
  dr.watch.add("forge-ingot-restow", {
    { pattern = "^You realize .* will not require as much metal as you"
        .. " have, and so you split the ingot and leave the portion you"
        .. " won't be using in your (.*)\\." },
  })
  dr.watch.add("forge-rental-warning", {
    { pattern = "Your rental time is almost up" },
  })
end

local function watch_match(name)
  local value = dr.watch.get(name)
  if value == nil then return nil end
  if value.reason == "match" then return value end
  if value.reason == "pending" then return nil end
  error("forge watch " .. name .. " failed: " .. tostring(value.reason), 0)
end

local function assembly_part(value)
  local words = {}
  for index = 2, #(value.captures or {}) do
    local capture = value.captures[index]
    if capture and capture ~= false then words[#words + 1] = capture end
  end
  return table.concat(words, " ")
end

local function assemble_part()
  while true do
    local value = watch_match("forge-assembly")
    if not value then return end
    -- forge.lic: tool = DRC.right_hand (fixed name).
    local tool = crafting.right_hand()
    if tool then crafting.stow_crafting_item(tool, state.belt) end
    local part = assembly_part(value)
    dr.watch.reset("forge-assembly")
    local got = support.command("get my " .. part, {
      "You get|You pick up|You are already holding",
      "What were you|What do you|I could not find",
    })
    if got.reason ~= "match" or got.pattern_index ~= 1 then
      cleanup_and_exit("Missing " .. part .. ". Cannot continue assembly.")
    end
    local result = support.command(
      "assemble my " .. state.item .. " with my " .. part, {
        "affix it securely in place",
        "and tighten the pommel to secure it",
        "carefully mark where it will attach when you continue crafting",
        "You layer the leather strips",
        "is not required to continue crafting",
      })
    if result.reason == "match" and result.pattern_index == 5 then
      dr.activity_support.command("put my " .. part .. " in my " .. crafting.bag())
    end
    if tool then swap_tool(tool) end
  end
end

local function renew_forge_rental()
  message("FORGE RENTAL EXPIRING - AUTO-RENEWING")
  dr.watch.reset("forge-rental-warning")
  local result = support.command("mark notice", {
    "You mark the notice", "renewed your rental", "extends your rental",
    "You don't have enough", "I could not find",
  })
  if result.reason ~= "match" then return end
  if result.pattern_index == 4 then
    message("INSUFFICIENT FUNDS TO RENEW RENTAL")
  elseif result.pattern_index == 5 then
    message("COULD NOT FIND NOTICE - CHECK LOCATION")
  else
    message("RENTAL RENEWED")
  end
end

local function check_rental_status()
  local result = support.command("read notice", {
    "It will expire (.+)\\.",
    "I could not find",
    "What were you referring to",
  })
  if result.reason ~= "match" or result.pattern_index ~= 1 then return end
  local expire_text = tostring(result.captures and result.captures[2] or "")
  local minutes = crafting.rental_minutes_remaining(expire_text)
  if minutes == nil then
    message("Could not parse rental time: " .. expire_text)
    return
  end
  if minutes < 10 then
    message("RENTAL LOW (" .. minutes .. " min) - PRE-EMPTIVELY RENEWING")
    renew_forge_rental()
  elseif minutes < 20 then
    message("Rental has " .. minutes .. " minutes remaining")
  end
end

local function go_to_private_forge()
  local room = info["private_forge"]
  if not room then
    message("No private forge defined for " .. crafting.town()
      .. ". Using public forge.")
    return
  end
  if not crafting.ensure_copper_on_hand(private_forge_cost) then
    message("Unable to get " .. private_forge_cost
      .. " copper for private forge rental.")
    cleanup_and_exit("Check your bank balance and try again.")
  end
  support.walk(room, "private forge")
  local here = tonumber((dr.field("room") or {}).number)
  if here == room then
    message("Arrived at private forge.")
    return
  end
  local result = support.command("go door", {
    "You head through|You walk|You go|Obvious exits",
    "You don't have enough|The sentry blocks|cannot enter|You need to pay",
    "What were you",
  })
  if result.reason == "match" and result.pattern_index == 2 then
    message("BLOCKED from entering private forge!")
    cleanup_and_exit("Use a public forge or resolve the issue.")
  elseif result.reason == "match" and result.pattern_index == 3 then
    message("No door found to enter private forge. Check room setup.")
  else
    message("Entered private forge.")
  end
end

local function spin_grindstone()
  local retries = 10
  while true do
    if retries <= 0 then
      cleanup_and_exit("Failed to spin grindstone after 10 attempts.")
    end
    dr.items.waitrt()
    if os.time() <= state.next_spin then return end
    local result = support.command("turn grind", {
      "keeping it spinning fast|making it spin even faster",
      "not spinning fast enough|Roundtime",
      "Turn what",
    })
    if result.reason == "match" and result.pattern_index == 1 then
      state.next_spin = os.time() + 20
      return
    elseif result.reason == "match" and result.pattern_index == 3 then
      crafting.find_grindstone()
    end
    retries = retries - 1
  end
end

local function forge_in_room()
  local result = support.command("look on forge", {
    "forge you see", "There is nothing",
    "I could not find|What were you referring to",
  })
  return result.reason == "match" and result.pattern_index <= 2
end

local function ensure_forge()
  if forge_in_room() then return end
  crafting.find_anvil()
  if not forge_in_room() then
    cleanup_and_exit("Could not find a forge to temper at.")
  end
end

local function restow_ingot(value)
  local tool = crafting.right_hand()
  dr.watch.reset("forge-ingot-restow")
  local temp_bag = tostring(value.captures and value.captures[2] or "")
  if temp_bag == "" then return end
  if string.find(crafting.bag(), temp_bag, 1, true) then return end
  if tool then crafting.stow_crafting_item(tool, state.belt) end
  local got = support.command(
    "get " .. tostring(state.metal) .. " ingot from my " .. temp_bag, {
      "You get|You pick up", "What were|I could not",
    })
  if got.reason == "match" and got.pattern_index == 1 then
    crafting.stow_crafting_item(tostring(state.metal) .. " ingot", nil)
  end
  if tool then swap_tool(tool) end
end

-- set_defaults
local function set_defaults()
  if state.recipe_name == "temper" then
    state.home_tool = "tongs"
    state.home_command = "turn " .. state.item .. " on forge with my tongs"
    state.stamp = false
    swap_tool("tongs")
    if not crafting.in_left_hand("tongs") then
      ensure_item_in_left_hand("tongs")
    end
    state.location = "on forge"
    state.command = state.command
      or ("put my " .. state.item .. " on the forge")
  elseif state.recipe_name == "metal weapon honing"
      or state.recipe_name == "metal weapon balancing" then
    state.home_tool = "wire brush"
    state.home_command = "push grindstone with my " .. state.item
    if not crafting.in_left_hand(state.item) then
      ensure_item_in_left_hand()
    end
    if not state.resume then spin_grindstone() end
    state.chapter = 10
    state.book_type = "weaponsmithing"
    state.stamp = false
  elseif state.recipe_name == "metal armor lightening"
      or state.recipe_name == "metal armor reinforcing" then
    state.home_tool = "pliers"
    state.home_command = "push grindstone with my " .. state.item
    state.command = state.command
      or ("pull my " .. state.item .. " with my pliers")
    if not crafting.in_left_hand(state.item) then
      ensure_item_in_left_hand()
    end
    state.chapter = 5
    state.book_type = "armorsmithing"
    state.stamp = false
  else
    state.location = "on anvil"
    state.home_tool = hammer
    state.home_command = "pound " .. state.item .. " on anvil with my "
      .. hammer
  end
end

-- find_item (resume)
local function find_item()
  if crafting.in_hands(state.item) then
    state.recipe_name = "metal weapon balancing"
    state.command = "analyze my " .. state.item
    return
  end
  local anvil = support.command("look on anvil", {
    "anvil you see", "clean and ready",
  })
  if anvil.reason == "match" and anvil.pattern_index == 1 then
    state.home_tool = hammer
    state.recipe_name = "metal thing"
    state.home_command = "pound " .. state.item .. " on anvil with my "
      .. hammer
    state.command = "analyze " .. state.item .. " on anvil"
    state.location = "on anvil"
    return
  end
  local forge_look = support.command("look on forge", {
    "forge you see", "There is nothing",
  })
  if forge_look.reason == "match" and forge_look.pattern_index == 1 then
    state.recipe_name = "temper"
    state.home_tool = "tongs"
    state.home_command = "turn " .. state.item .. " on forge with my tongs"
    state.stamp = false
    state.command = "analyze " .. state.item .. " on forge"
    state.location = "on forge"
    return
  end
  cleanup_and_exit(state.item .. " not found on anvil, forge, or in hands.")
end

local function study_instructions()
  local result = support.command("study my instructions", {
    "Roundtime", "Study them again",
  })
  if result.reason == "match" and result.pattern_index == 2 then
    support.command("study my instructions", {
      "Roundtime", "Study them again",
    })
  end
end

local function prep()
  crafting.magic_routine()
  if args.instructions then
    crafting.get_crafting_item(state.item .. " instructions", state.belt)
    if not crafting.in_hands("instructions") then
      cleanup_and_exit("Failed to get " .. state.item .. " instructions.")
    end
    study_instructions()
    crafting.stow_crafting_item(state.item .. " instructions", state.belt)
  elseif not string.find(state.recipe_name, "temper", 1, true) then
    if master_book ~= "" then
      crafting.find_recipe(state.chapter, state.recipe_name, master_book,
                           state.book_type)
    else
      crafting.get_crafting_item(state.book_type .. " book", state.belt)
      if not crafting.in_hands("book") then
        cleanup_and_exit("Failed to get " .. state.book_type .. " book.")
      end
      if tonumber(support.skill("Forging").rank) == 175 then
        message("You will need to upgrade to a journeyman or master book"
          .. " before 176 ranks!")
      end
      crafting.find_recipe(state.chapter, state.recipe_name)
      crafting.stow_crafting_item("book", state.belt)
    end
  end
  swap_tool(state.home_tool)
  if state.metal then
    -- context.ingot_on_anvil (the crafting check, Brachius 2026-09-21): the
    -- first pound never happened and the ingot is already on the anvil in
    -- front of us, so the book was studied above and the pound starts
    -- from that ingot; nothing is fetched or bought.
    if not context.ingot_on_anvil then
      crafting.get_crafting_item(state.metal .. " ingot", state.belt, true)
      if not crafting.in_hands("ingot") then
        cleanup_and_exit("Failed to get " .. state.metal .. " ingot.")
      end
      put_ingot_on_anvil()
    end
    ready_hammer_with_tongs()
    state.command = "pound ingot on anvil with my " .. hammer
    -- The next send turns the ingot into the piece: record first.
    record_start()
  end
end

local function stamp_item()
  swap_tool("stamp")
  support.command("mark my " .. state.item .. " with my stamp", {
    "carefully hammer the stamp", "You cannot figure out how to do that",
    "too badly damaged",
  })
  crafting.stow_crafting_item("stamp", state.belt)
end

local function finalize_item()
  if finish_mode == "log" then
    crafting.logbook_item("forging", state.item, crafting.bag())
    message(state.item .. " logged to forging logbook.")
  elseif finish_mode == "stow" then
    if crafting.stow_crafting_item(state.item, state.belt) then
      message(state.item .. " stowed in " .. crafting.bag() .. ".")
    else
      message("Failed to stow " .. state.item
        .. ". Item may still be in hand.")
    end
  elseif finish_mode == "trash" then
    dr.items.dispose_trash(state.item)
    message(state.item .. " disposed.")
  else
    message(state.item .. " complete. Holding in hand.")
  end
end

local function complete_crafting()
  local right = dr.hands().right
  if not right.empty then
    crafting.stow_crafting_item(crafting.right_hand(), state.belt)
  end
  if state.stamp then stamp_item() end
  finalize_item()
  magic_cleanup()
  return { ok = true, status = "complete", item = state.item }
end

-- The ordered response family of execute_work_command with handler keys.
local RESPONSES = {
  { "You must be holding some metal tongs", "tongs_error" },
  { "That tool does not seem", "tongs_error" },
  { "doesn't appear suitable", "not_suitable" },
  { "You glance down at the hot coals of the forge", "temper_start" },
  { "ensure even heating in the forge", "temper_continue" },
  { "has already been tempered", "temper_done" },
  { "needs more fuel|need some more fuel"
      .. "|Almost all of the coal has been consumed", "fuel" },
  { "fire dims and produces less heat"
      .. "|fire flickers and is unable to consume its fuel"
      .. "|The forge fire has died down", "bellows" },
  { "straightening along the horn of the anvil"
      .. "|would benefit from some soft reworking\\."
      .. "|set using tongs|sets using tongs"
      .. "|into wire using a mandrel or mold set"
      .. "|metal is in need of some gentle bending", "tongs_turn" },
  { "The grinding has left many nicks and burs", "wire_brush" },
  { "not spinning fast enough", "spin" },
  { "must be pounded free|the armor now needs reassembly with a hammer"
      .. "|looks ready to be pounded|appears ready for more pounding"
      .. "|anything that would obstruct pounding of the metal"
      .. "|appears ready for pounding the assembled handle", "pound" },
  { "ready for grinding away of the excess metal"
      .. "|now appears ready for grinding and polishing"
      .. "|thinning the armor's metal at a grindstone"
      .. "|The armor is ready to be lightened|ready to be ground away"
      .. "|You think adjusting the armor", "grindstone" },
  { "in the slack tub|The metal is ready to be cooled", "cooling" },
  { "Some pliers are now required|appear ready to be woven"
      .. "|using a pair of pliers|using pliers"
      .. "|ready for more bending of links and plates", "pliers" },
  { "in need of some oil to preserve|protection by pouring oil on it"
      .. "|metal will quickly rust|to be cleaned of the clay", "oil" },
  { "now needs the handle assembled and pounded into place",
    "handle_assembly" },
  { "You need a larger volume of metal", "ingot_small" },
  { "I could not find what you were referring to", "not_found" },
  { "Ingredients can be added", "ingredients" },
  { "Pour what", "oil_empty" },
  { "Applying the final touches", "final" },
  -- The game's answer to working a FINISHED piece (Jang's sieve spun the
  -- grindstone for 2.5 days on this line: it matched nothing, timed out,
  -- and master-train treated the timeout as lag). A hard stop, by Brachius.
  { "You cannot figure out how to do that", "not_craftable" },
  { "Roundtime", "roundtime" },
}

local function work()
  local patterns = {}
  for index, entry in ipairs(RESPONSES) do patterns[index] = entry[1] end
  while true do
    crafting.magic_routine()
    if watch_match("forge-rental-warning") then renew_forge_rental() end
    assemble_part()
    state.command = state.command or state.home_command
    if string.find(state.command, "forge", 1, true) then ensure_forge() end
    if string.find(state.command, "grindstone", 1, true) then
      spin_grindstone()
    end

    local result = support.command(state.command, patterns)
    if result.reason ~= "match" then
      error("forge: no recognized response to '" .. state.command .. "' ("
        .. tostring(result.reason) .. ")", 0)
    end
    local restow = watch_match("forge-ingot-restow")
    if restow then restow_ingot(restow) end
    local key = RESPONSES[result.pattern_index][2]

    if key == "tongs_error" then
      crafting.get_adjust_tongs("tongs", state.belt, state.adjustable_tongs)
    elseif key == "not_suitable" then
      swap_tool(state.home_tool)
      state.command = state.home_command
    elseif key == "temper_start" then
      state.command = "put my " .. state.item .. " on the forge"
    elseif key == "temper_continue" then
      swap_tool("tongs")
      state.command = "turn " .. state.item .. " on forge with my tongs"
    elseif key == "temper_done" then
      message(state.item .. " has already been tempered. Further heating"
        .. " would damage it.")
      cleanup_and_exit("Nothing to do.")
    elseif key == "fuel" then
      local shovel = state.adjustable_tongs and "tongs" or "shovel"
      swap_tool("shovel")
      state.command = "push fuel with my " .. shovel
    elseif key == "bellows" then
      swap_tool("bellows")
      state.command = "push my bellows"
    elseif key == "tongs_turn" then
      ready_hammer_with_tongs()
      state.command = "turn " .. state.item .. " on anvil with my tongs"
    elseif key == "cooling" then
      stow_both_hands()
      state.command = "push tub"
    elseif key == "wire_brush" then
      swap_tool("wire brush")
      state.command = "rub my " .. state.item .. " with my brush"
    elseif key == "pound" then
      if crafting.in_hands(state.item) then
        support.command("put my " .. state.item .. " on anvil",
                        { "You put" })
      end
      ready_hammer_with_tongs()
      state.command = "pound " .. state.item .. " on anvil with my "
        .. hammer
    elseif key == "spin" then
      spin_grindstone()
    elseif key == "grindstone" then
      prepare_item_in_left_hand("from anvil")
      if state.resume then state.home_tool = "wire brush" end
      state.command = "push grindstone with my " .. state.item
    elseif key == "pliers" then
      prepare_item_in_left_hand("from anvil")
      swap_tool("pliers")
      state.command = "pull my " .. state.item .. " with my pliers"
    elseif key == "oil" then
      if state.home_tool == "tongs"
          or not crafting.in_left_hand(state.item) then
        stow_both_hands()
        local got = support.command(
          "get " .. state.item .. " " .. tostring(state.location), {
            "You get", "What were you referring to\\?",
          })
        if got.reason == "match" and got.pattern_index == 2 then
          message("Failed to get " .. state.item .. " from "
            .. tostring(state.location) .. " for oiling.")
        end
      end
      ensure_item_in_left_hand()
      swap_tool("oil", true)
      state.command = "pour my oil on my " .. state.item
    elseif key == "handle_assembly" then
      local got = support.command("get " .. state.item .. " from anvil", {
        "You get", "What were you referring to\\?",
      })
      if got.reason == "match" and got.pattern_index == 2 then
        message("Failed to get " .. state.item
          .. " from anvil for handle assembly.")
      end
      ensure_item_in_left_hand()
      assemble_part()
      support.command("put my " .. state.item .. " on anvil", { "You put" })
      ready_hammer_with_tongs()
      state.command = "pound " .. state.item .. " on anvil with my "
        .. hammer
    elseif key == "ingot_small" then
      cleanup_and_exit("You need a larger ingot to forge this item.")
    elseif key == "oil_empty" then
      crafting.check_consumables("oil", info["finisher-room"],
        info["finisher-number"], state.belt)
      swap_tool("oil")
    elseif key == "not_found" then
      cleanup_and_exit("Could not find item or tool. Check your setup.")
    elseif key == "ingredients" then
      assemble_part()
    elseif key == "final" then
      return complete_crafting()
    elseif key == "not_craftable" then
      error("FATAL: forge: '" .. state.command .. "' answered 'You cannot"
        .. " figure out how to do that': " .. tostring(state.item)
        .. " is finished or is not a work piece; nothing to craft", 0)
    elseif key == "roundtime" then
      dr.items.waitrt()
      if watch_match("forge-work-done") then return complete_crafting() end
      swap_tool(state.home_tool)
      if state.home_tool == hammer then
        crafting.get_adjust_tongs("tongs", state.belt,
                                  state.adjustable_tongs)
      end
      state.command = state.home_command
    end
  end
end

-- execute_workflow
setup_watches()
if use_private_forge and not args.resume then go_to_private_forge() end
-- Rental notice only for characters who rent a workroom (user flag
-- 2026-09-13).
if support.setting("crafting.forge_rental", false) == true then
  check_rental_status()
end
if not args.skip then
  -- forge.lic skips the oil check when smith invoked it (smith already
  -- restocked oil); the wire brush is always checked.
  if not context.from_smith then
    crafting.check_consumables("oil", info["finisher-room"],
      info["finisher-number"], state.belt)
  end
  crafting.check_consumables("wire brush", info["finisher-room"],
    info["wire-brush-number"] or 10, state.belt)
end
if args.resume then find_item() end
set_defaults()
if args.resume then
  local outcome = without_graceful_break(function() return work() end)
  if outcome then return outcome end
end
prep()
if cube ~= "" then
  support.command("touch my " .. cube, {
    "^Warm vapor swirls around your head in a misty halo",
    "^A thin cloud of vapor manifests with no particular effect\\.",
    "^Touch what",
  })
end
return without_graceful_break(function() return work() end)
