-- sew -- direct behavioral port of dr-scripts sew.lic.
--
-- Tailoring: cloth/leather sewing, knitting, and armor enhancements
-- (seal/reinforce/lighten), with Lich's exact response-driven tool loop,
-- assembly handling, consumable restocking, rental renewal, crafting-magic
-- training, and finish modes (hold/log/stow/trash).
--
-- Deliberate GrayDR plumbing differences (behavior preserved):
--  * `DRC.wait_for_script_to_complete('buff', ['sew'])` runs the buffs
--    activity in this coroutine; `safe-room force` likewise.
--  * Lich Flags become engine watches; captures join exactly like
--    Flags[...].to_a[1..-1].
--  * DRCI.lift? is called without arguments in sew.lic and therefore always
--    returns false, so feet handling is the `stow feet` branch only.
--  * Crafting town facts come from lib/44-crafting-data.lua (offline
--    conversion, game room numbers) instead of get_data('crafting').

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

-- THE CRAFTING RECORD (Brachius 2026-09-20/21; the check lives in
-- workorders.lua). Sew performs the strokes, so sew writes it: ONE record
-- right before the first cut / knit (nothing irreversible sent yet) saying
-- a piece is in progress and who owns it, and the clear once the logbook
-- is back in the pack after the bundle. Nothing about progress is ever
-- written; the check reads the piece's state from the game. Only when
-- workorders passes context.record; a hand-run .sew writes nothing. Kept
-- LOCAL (a running master-train keeps its old libs until it restarts).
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
  dr.log("sew: crafting record written (" .. tostring(fields.recipe) .. ")")
end

local function record_clear()
  if not recording then return end
  local ok, why = dr.vars.set(RECORD_KEY, nil)
  if ok ~= true then
    error("FATAL: the crafting record could not be cleared: "
      .. tostring(why), 0)
  end
end

local CLOTH = {
  "silk", "wool", "burlap", "cotton", "felt", "linen", "electroweave",
  "steelsilk", "arzumodine", "bourde", "dergatine", "dragonar", "faeweave",
  "farandine", "imperial", "jaspe", "khaddar", "ruazin", "titanese",
  "zenganne",
}

local FINISHES = { hold = true, log = true, stow = true, trash = true }
local TYPES = { knitting = true, sewing = true, leather = true }
local ENHANCEMENTS = {
  seal = "tailored armor sealing",
  reinforce = "tailored armor reinforcing",
  lighten = "tailored armor lightening",
}

local state = {
  pin_pokes = 0,
  home_tool = nil,
  home_command = nil,
}

local function message(text) dr.log(text) end

local function show_help()
  message("SCRIPT CALL FORMAT (matches sew.lic):")
  message("  .sew <hold|log|stow|trash> <knitting|sewing|leather> <chapter>"
    .. " \"<recipe name>\" <material> <noun> [skip]")
  message("  .sew <hold|stow> instructions <material> <noun> [knit] [skip]")
  message("  .sew <seal|reinforce|lighten> <noun>")
  message("  .sew resume <noun>")
  return { ok = true, status = "help" }
end

-- Mirrors sew.lic's four arg_definitions forms.
local function parse_arguments()
  local argv = {}
  for _, value in ipairs(support.argv(context)) do
    argv[#argv + 1] = tostring(value)
  end
  if #argv == 0 then return nil end
  local first = string.lower(argv[1])
  if first == "help" or first == "?" then return nil end

  if first == "resume" and argv[2] then
    -- Optional third word picks the finish (workorders passes "log" so a
    -- resumed piece is bundled with the logbook like any other).
    local finish = argv[3] and string.lower(argv[3]) or nil
    if not (finish and FINISHES[finish]) then finish = "hold" end
    return { resume = true, noun = argv[2], finish = finish }
  end
  if ENHANCEMENTS[first] and argv[2] and #argv == 2 then
    return {
      finish = "hold",
      recipe_name = ENHANCEMENTS[first],
      noun = argv[2],
      enhancement = true,
    }
  end
  if FINISHES[first] and argv[2]
      and string.lower(argv[2]) == "instructions" then
    local args = {
      finish = first,
      instructions = true,
      material = argv[3],
      noun = argv[4],
    }
    for index = 5, #argv do
      local word = string.lower(argv[index])
      if string.sub(word, 1, 4) == "knit" then args.knit = true end
      if word == "skip" then args.skip = true end
    end
    if not args.material or not args.noun then return nil end
    if first ~= "hold" and first ~= "stow" then return nil end
    return args
  end
  if FINISHES[first] and argv[2] and TYPES[string.lower(argv[2])] then
    local args = {
      finish = first,
      type = string.lower(argv[2]),
      chapter = tonumber(argv[3]) or 1,
      recipe_name = argv[4],
      material = argv[5],
      noun = argv[6],
    }
    if argv[7] and string.lower(argv[7]) == "skip" then args.skip = true end
    if not args.recipe_name or not args.material or not args.noun then
      return nil
    end
    return args
  end
  return nil
end

local args = parse_arguments()
if not args then return show_help() end

local finish_mode = args.finish or "hold"
local recipe_name = args.recipe_name or ""
local noun = args.noun
local chapter = args.chapter or 1
local mat_type = args.material
local info = crafting.town_info("tailoring")
if not info then
  error("no tailoring facts for town '" .. crafting.town()
    .. "' — set character.home_town or crafting.force_crafting_town", 0)
end
local belt = crafting.belt()
local stamp = support.setting("crafting.mark_crafted_goods", false) and true
local cube = tostring(support.setting("crafting.cube_armor_piece", "") or "")
local master_book = tostring(support.setting(
  "crafting.master_crafting_book", "") or "")

local function is_cloth(material)
  return support.contains(CLOTH, tostring(material or ""))
end

local function magic_cleanup() crafting.magic_cleanup() end

crafting.register_graceful_restore({
  belt = belt,
  watches = { "sew-assembly", "sew-done", "sew-rental-warning" },
  cleanup = function()
    support.command("stow feet", { "You put", "Stow what" })
    magic_cleanup()
  end,
  resume_hint = "work in progress stowed; workorders picks it up again "
    .. "on its next run (or by hand: sew resume <noun>)",
})

local function check_hand(item)
  if crafting.in_right_hand(item) then
    support.command("swap", { "You move", "You have nothing" })
  else
    message("Please hold the item or material you wish to work on."
      .. " Expected '" .. item .. "' in right hand.")
    magic_cleanup()
    error("sew: expected " .. item .. " in hand", 0)
  end
end

-- sew.lic swap_tool: `return if next_tool.nil? ||
-- DRC.right_hand&.include?(next_tool)` — case-sensitive substring of the
-- FIXED hand name; stow also sends the fixed name (DRC.right_hand).
-- Pins: binned and rebought when 4 or fewer uses remain (Brachius 2026-10-10;
-- Lich's floor of 3 let a 3-use pack start a belt that needed three pokes).
local PINS_KEEP_USES = 5

local function swap_tool(next_tool, skip)
  if next_tool == nil then return end
  local right_name = crafting.right_hand()
  if right_name and string.find(right_name, next_tool, 1, true) then
    return
  end
  crafting.stow_crafting_item(right_name, belt)
  crafting.get_crafting_item(next_tool, belt, skip)
  if crafting.in_hands(next_tool) then return end
  -- Pins used up mid-piece ("The pins is all used up, so you toss it
  -- away."): buy more at the tool shop and come back, the piece stays in
  -- the left hand (Brachius 2026-10-10; sew.lic exits here).
  if next_tool == "pins" then
    message("sew: out of pins; buying more")
    crafting.check_consumables("pins", info["tool-room"], 5, belt,
                               PINS_KEEP_USES)
    crafting.get_crafting_item(next_tool, belt, skip)
    if crafting.in_hands(next_tool) then return end
  end
  message("sew: Failed to get '" .. next_tool
    .. "'. Cannot continue crafting.")
  magic_cleanup()
  error("sew: failed to get " .. next_tool, 0)
end

local function list_at_feet()
  local result = support.command("inv atfeet", {
    "All of your items lying at your feet",
  }, { timeout_ms = 8000 })
  if result.reason == "match" and result.lines then
    message("Items at feet: " .. table.concat(result.lines, ", "))
  end
end

-- sew.lic lift_or_stow_feet: DRCI.lift? is argument-less there and always
-- false, so the live branch is `stow feet`.
local function lift_or_stow_feet()
  support.command("stow feet", { "You put", "Stow what" })
end

local function setup_watches()
  dr.watch.add("sew-assembly", {
    { pattern = "ready to be .* with some (small|large) cloth (padding)" },
    { pattern = "another finished \\S+ shield (handle)" },
    { pattern = "another finished wooden (hilt|haft)" },
    { pattern = "another finished (long|short|small|large) leather (cord|backing)" },
    { pattern = "another finished (small|large) cloth (padding)" },
    { pattern = "another finished (long|short) wooden (pole)" },
  })
  dr.watch.add("sew-done", {
    { pattern = "The .* shows improved" },
    { pattern = "Applying the final touches" },
    { pattern = "The .* shows a slightly reduced weight" },
    { pattern = "^You realize that cannot be repaired, and stop" },
  })
  dr.watch.add("sew-rental-warning", {
    { pattern = "Your rental time is almost up" },
  })
end

local function watch_match(name)
  local value = dr.watch.get(name)
  if value == nil then return nil end
  if value.reason == "match" then return value end
  if value.reason == "pending" then return nil end
  error("sew watch " .. name .. " failed: " .. tostring(value.reason), 0)
end

-- Flags['sew-assembly'].to_a[1..-1].join(' ')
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
    local value = watch_match("sew-assembly")
    if not value then return end
    -- sew.lic: tool = DRC.right_hand (fixed name); stow handles nil.
    local tool = crafting.right_hand()
    if tool then crafting.stow_crafting_item(tool, belt) end
    local part = assembly_part(value)
    dr.watch.reset("sew-assembly")
    crafting.get_crafting_item(part, belt)
    support.command("assemble my " .. noun .. " with my " .. part, {
      "affix it securely in place",
      "and tighten the pommel to secure it",
      "carefully mark where it will attach when you continue crafting",
    })
    if tool then swap_tool(tool) end
  end
end

local function renew_rental()
  message("*** RENTAL EXPIRING -- AUTO-RENEWING ***")
  dr.watch.reset("sew-rental-warning")
  local result = support.command("mark notice", {
    "You mark the notice",
    "renewed your rental",
    "extends your rental",
    "You don't have enough",
    "I could not find",
  })
  if result.reason ~= "match" then return end
  if result.pattern_index == 4 then
    message("*** INSUFFICIENT FUNDS TO RENEW RENTAL ***")
  elseif result.pattern_index == 5 then
    message("*** COULD NOT FIND NOTICE -- CHECK LOCATION ***")
  else
    message("*** RENTAL RENEWED ***")
  end
end

-- Parses the notice expiry ("It will expire Sun Dec 28 23:39:15 ET 2025."
-- — the format forge.lic documents) via the shared crafting helper.
local function rental_minutes_remaining(expire_text)
  return dr.crafting.rental_minutes_remaining(expire_text)
end

local function check_rental_status()
  local result = support.command("read notice", {
    "It will expire (.+)\\.",
    "I could not find",
    "What were you referring to",
  })
  if result.reason ~= "match" or result.pattern_index ~= 1 then return end
  local expire_text = result.captures and result.captures[2] or ""
  local minutes = rental_minutes_remaining(tostring(expire_text))
  if minutes == nil then
    message("Could not parse rental expiry time: " .. tostring(expire_text))
    return
  end
  if minutes < 10 then
    message("*** RENTAL LOW (" .. minutes .. " min) -- AUTO-RENEWING ***")
    renew_rental()
  elseif minutes < 20 then
    message("*** Rental has " .. minutes .. " minutes remaining ***")
  end
end

local function finish()
  if stamp then
    swap_tool("stamp", true)
    support.command("mark my " .. noun .. " with my stamp", { "Roundtime" })
    crafting.stow_crafting_item("stamp", belt)
  end

  -- sew.lic: @noun.tr('.', ' ') (dots typed for adjective.noun forms);
  -- right/left are DRC.right_hand/left_hand fixed names.
  local plain_noun = ""
  for index = 1, #noun do
    local character = string.sub(noun, index, index)
    plain_noun = plain_noun .. (character == "." and " " or character)
  end
  local right_name = crafting.right_hand()
  local left_name = crafting.left_hand()
  if right_name and not string.find(right_name, plain_noun, 1, true) then
    crafting.stow_crafting_item(right_name, belt)
  end
  if left_name and not string.find(left_name, plain_noun, 1, true) then
    crafting.stow_crafting_item(left_name, belt)
  end

  if finish_mode == "log" then
    -- The record is cleared only after logbook_item's last reply (the
    -- logbook back in the pack).
    crafting.logbook_item(info["logbook"], noun, crafting.bag())
    record_clear()
  elseif finish_mode == "stow" then
    crafting.stow_crafting_item(noun, belt)
  elseif finish_mode == "trash" then
    dr.items.dispose_trash(noun)
  else
    message(noun .. " complete -- holding in hand.")
  end

  lift_or_stow_feet()
  magic_cleanup()
  message("sew: Completed " .. recipe_name .. " (chapter " .. chapter
    .. ", " .. tostring(noun) .. ") - " .. state.pin_pokes
    .. " pin pokes, finish: " .. finish_mode)
  return { ok = true, status = "complete", pin_pokes = state.pin_pokes }
end

-- The ordered response family from sew.lic's work loop, each with its
-- handler key. Order is match priority, exactly as the bput argument order.
local RESPONSES = {
  { "a slip knot in your yarn", "slip_knot" },
  { "A sufficient quantity of wax exists", "wax_done" },
  { "A buildup of wax on .* must now be rubbed", "wax_done" },
  { "and could use some pins to", "pins" },
  { "cutting with some scissors", "scissors" },
  { "deep crease develops along", "slickstone" },
  { "Deep creases and wrinkles in the fabric", "slickstone" },
  { "dimensions appear to have shifted and could benefit from some remeasuring", "measure" },
  { "dimensions changed while working on it", "measure" },
  { "Do you really want to discard", "pull_needles" },
  { "I could not find what you were", "missing" },
  { "Ingredients can be added", "assemble" },
  { "is in need of pinning to help arrange the material for further sewing", "pins" },
  { "need to be turned", "turn_needles" },
  { "needs holes punched", "awl" },
  { "New seams must now be sewn to properly fit the lightened material together", "lighten_seams" },
  { "Next the needles must be pushed", "push_needles" },
  { "Nothing obstructs the fabric from continued sewing", "sew_needles" },
  { "now needs some sealing wax applied", "apply_wax" },
  { "Now the needles must be turned", "turn_needles" },
  { "pushing it with a needle and thread", "sew_needles" },
  { "ready to be pushed", "push_needles" },
  { "requires some holes punched", "awl" },
  { "scissor cuts", "scissors" },
  { "Sealing wax now encases the material", "wax_done" },
  { "Some purl stitching is", "push_needles" },
  { "Some ribbing should be added", "turn_needles" },
  { "The garment is nearly complete and now must be cast off", "cast_needles" },
  { "The needles need to have thread put on them before they can be used for sewing", "thread_needles" },
  { "What were you referring", "missing" },
  { "With the measuring complete", "scissors" },
  { "wrinkles from all the handling and could use", "slickstone" },
  { "You are already knitting", "pull_needles" },
  { "You carefully thread some cotton thread", "threaded" },
  { "You must assemble", "assemble" },
  { "You need another", "assemble" },
  { "You untie and discard", "restart_knit" },
  { "^The .* needles must be cast to finish binding the knit yarn\\.$", "cast_needles" },
  { "You need a larger amount of material to continue crafting", "no_material" },
  { "^Roundtime", "roundtime" },
  { "^You need a free hand to do that", "roundtime" },
  { "^You realize that cannot be repaired, and stop", "roundtime" },
  { "^You must be holding the .* to do that", "tool_missing" },
  { "^You cannot do that while engaged!", "engaged" },
}

local function work(command)
  if cube ~= "" then
    support.command("touch my " .. cube, {
      "^Warm vapor swirls around your head in a misty halo",
      "^A thin cloud of vapor manifests with no particular effect\\.",
      "^Touch what",
      "^You reach out and touch",
    })
  end
  local patterns = {}
  for index, entry in ipairs(RESPONSES) do patterns[index] = entry[1] end

  while true do
    crafting.magic_routine()
    if watch_match("sew-rental-warning") then renew_rental() end
    assemble_part()
    local result = support.command(command, patterns)
    if result.reason ~= "match" then
      error("sew: no recognized response to '" .. command .. "' ("
        .. tostring(result.reason) .. ")", 0)
    end
    local key = RESPONSES[result.pattern_index][2]

    if key == "no_material" then
      message("sew: Not enough material to continue crafting " .. noun
        .. ". Exiting.")
      magic_cleanup()
      error("sew: out of material", 0)
    elseif key == "tool_missing" then
      message("sew: Required tool not in hand. Cannot continue crafting "
        .. noun .. ".")
      magic_cleanup()
      error("sew: required tool not in hand", 0)
    elseif key == "measure" then
      swap_tool("yardstick")
      state.home_tool = "sewing needles"
      state.home_command = "push my " .. noun .. " with my sewing needles"
      command = "measure my " .. noun .. " with my yardstick"
    elseif key == "scissors" then
      swap_tool("scissors")
      command = "cut my " .. noun .. " with my scissors"
    elseif key == "pins" then
      state.pin_pokes = state.pin_pokes + 1
      swap_tool("pins", true)
      command = "poke my " .. noun .. " with my pins"
    elseif key == "slickstone" then
      swap_tool("slickstone")
      command = "scrape my " .. noun .. " with my slickstone"
    elseif key == "thread_needles" then
      swap_tool("cotton thread", true)
      command = "put thread on my sewing needles"
    elseif key == "threaded" then
      swap_tool("sewing needles")
      command = "push my " .. noun .. " with my sewing needles"
    elseif key == "missing" then
      list_at_feet()
      lift_or_stow_feet()
      if command:find("wax", 1, true) then
        crafting.check_consumables("wax", info["tool-room"], 10, belt)
        swap_tool("wax")
      elseif command:find("pins", 1, true) then
        crafting.check_consumables("pins", info["tool-room"], 5, belt,
                                   PINS_KEEP_USES)
        swap_tool("pins")
      elseif command:find("thread", 1, true) then
        crafting.check_consumables("thread", info["stock-room"], 6, belt)
        swap_tool("thread")
      end
    elseif key == "awl" then
      state.home_tool = "sewing needles"
      state.home_command = "push my " .. noun .. " with my sewing needles"
      swap_tool("awl")
      command = "poke my " .. noun .. " with my awl"
    elseif key == "lighten_seams" then
      stamp = false
      state.home_tool = "scissors"
      state.home_command = "cut my " .. noun .. " with my scissors"
      swap_tool("sewing needles")
      command = "push my " .. noun .. " with my sewing needles"
    elseif key == "wax_done" then
      stamp = false
      state.home_tool = "sealing wax"
      state.home_command = "apply my wax to my " .. noun
      swap_tool("slickstone")
      command = "scrape my " .. noun .. " with my slickstone"
    elseif key == "apply_wax" then
      state.home_tool = "sealing wax"
      state.home_command = "apply my wax to my " .. noun
      swap_tool("sealing wax", true)
      command = "apply my wax to my " .. noun
    elseif key == "sew_needles" then
      state.home_tool = "sewing needles"
      state.home_command = "push my " .. noun .. " with my sewing needles"
      swap_tool("sewing needles")
      command = "push my " .. noun .. " with my sewing needles"
    elseif key == "assemble" then
      assemble_part()
    elseif key == "slip_knot" then
      crafting.stow_crafting_item("yarn", belt)
      command = "knit my needles"
    elseif key == "turn_needles" then
      command = "turn my needles"
    elseif key == "push_needles" then
      command = "push my needles"
    elseif key == "cast_needles" then
      command = "cast my needles"
    elseif key == "pull_needles" then
      command = "pull my needles"
    elseif key == "restart_knit" then
      command = "knit my yarn with my knitting needles"
    elseif key == "roundtime" then
      dr.items.waitrt()
      if watch_match("sew-done") then return finish() end
      if state.home_tool then swap_tool(state.home_tool) end
      command = state.home_command or command
    elseif key == "engaged" then
      support.command("retreat", {
        "You retreat|You sneak back|You are already as far away|You try to back away",
        "You are unable to retreat",
      })
      dr.wait_ms(10000)
    end
  end
end

local function prep()
  crafting.magic_routine()
  if args.instructions then
    crafting.get_crafting_item(noun .. " instructions", belt)
    local studied = support.command("study my instructions", {
      "Roundtime", "Study them again",
    })
    if studied.reason == "match" and studied.pattern_index == 2 then
      support.command("study my instructions", {
        "Roundtime", "Study them again",
      })
    end
  elseif master_book ~= "" then
    crafting.find_recipe(chapter, recipe_name, master_book, "tailoring")
  else
    crafting.get_crafting_item("tailoring book", belt)
    if tonumber(support.skill("Outfitting").rank) == 175 then
      message("You will need to upgrade to a journeyman or master book"
        .. " before 176 ranks!")
    end
    crafting.find_recipe(chapter, recipe_name)
    crafting.stow_crafting_item("tailoring book", belt)
  end

  if args.knit or chapter == 5 then -- knitting
    crafting.get_crafting_item("yarn", belt)
    if not crafting.in_left_hand("yarn") then check_hand("yarn") end
    swap_tool("knitting needles")
    state.home_tool = "knitting needles"
    state.home_command = "knit my needles"
    return "knit my yarn with my knitting needles"
  elseif recipe_name:find("tailored armor", 1, true) then -- enhancements
    stamp = false
    if not crafting.in_left_hand(noun) then check_hand(noun) end
    if recipe_name:find("seal", 1, true) then
      swap_tool("sealing wax")
      state.home_tool = "sealing wax"
      state.home_command = "apply my wax to my " .. noun
      return "apply my wax to my " .. noun
    else
      swap_tool("scissors")
      state.home_tool = "scissors"
      state.home_command = "cut my " .. noun .. " with my scissors"
      return "cut my " .. noun .. " with my scissors"
    end
  elseif is_cloth(mat_type) then -- any cloth products
    crafting.get_crafting_item(mat_type .. " cloth", belt)
    if not crafting.in_left_hand("cloth") then check_hand("cloth") end
    swap_tool("scissors")
    state.home_tool = "sewing needles"
    state.home_command = "push my " .. noun .. " with my needles"
    return "cut my " .. mat_type .. " cloth with my scissors"
  else -- any leather products
    crafting.get_crafting_item(mat_type .. " leather", belt)
    if not crafting.in_left_hand("leather") then check_hand("leather") end
    swap_tool("scissors")
    state.home_tool = "sewing needles"
    state.home_command = "push my " .. noun .. " with my needles"
    return "cut my " .. mat_type .. " leather with my scissors"
  end
end

-- sew.lic initialize order: buffs, watches, resume, consumables, rental,
-- then work.
dr.buffs.run_for("sew")

setup_watches()

if args.resume then
  message("Resuming work on " .. noun .. " (finish mode: " .. finish_mode
    .. ").")
  local command
  -- A knitting resume: the work is ON the needles. The check put every
  -- tool away before calling us, so fetch them back here.
  if recording and recording.mode == "knitting"
      and not crafting.in_hands("knitting needles") then
    crafting.get_crafting_item("knitting needles", belt)
  end
  if crafting.in_hands("knitting needles") then
    state.home_command = "knit my needles"
    command = "analyze my knitting needles"
  else
    if not crafting.in_left_hand(noun) then check_hand(noun) end
    state.home_command = "analyze my " .. noun
    command = "analyze my " .. noun
  end
  return without_graceful_break(function() return work(command) end)
end

if recipe_name:find("seal", 1, true) then
  if not args.skip then
    crafting.check_consumables("wax", info["tool-room"], 10, belt)
  end
elseif chapter ~= 5 then
  if not args.skip then
    crafting.check_consumables("pins", info["tool-room"], 5, belt,
                               PINS_KEEP_USES)
    crafting.check_consumables("thread", info["stock-room"], 6, belt)
  end
end

-- Rental notice only for characters who rent a workroom (user flag
-- 2026-09-13: "read notice" in a society room is a wasted command).
if support.setting("crafting.forge_rental", false) == true then
  check_rental_status()
end
local first_command = prep()
-- The next send cuts the cloth / casts the yarn on: record first.
record_start()
return without_graceful_break(function()
  return work(first_command)
end)
