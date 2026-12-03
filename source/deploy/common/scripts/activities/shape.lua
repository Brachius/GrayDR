-- shape -- direct behavioral port of dr-scripts shape.lic.
--
-- Engineering wood shaping: lumber items, arrow shafts, bow enhancements
-- (laminate/lighten/cable), instructions crafting, and resume, with
-- Lich's exact response-driven tool loop, assembly handling, consumable
-- restocking by chapter, crafting-magic training, and finish modes
-- (hold/log/stow/trash).
--
-- Deliberate GrayDR plumbing differences (behavior preserved):
--  * `DRC.wait_for_script_to_complete('buff', ['shape'])` runs the buffs
--    activity in this coroutine.
--  * Lich Flags become engine watches; captures join exactly like
--    Flags[...].to_a[1..-1].
--  * Crafting town facts come from lib/44-crafting-data.lua (offline
--    conversion, game room numbers) instead of get_data('crafting').
--  * shape.lic line 45 calls args.recipe_name.sub! on every arg form;
--    the resume and instructions forms have no recipe_name (nil in
--    Ruby), so the subs are guarded here instead of crashing.
--  * shape.lic line 123 calls check_hand with no argument (Ruby arity
--    error if reached); the intended item 'shafts' is passed here.
--  * shape.lic line 206 interpolates @NOUN (typo, always nil) so Lich
--    prints a blank noun in the not-enough-material message; preserved.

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
-- workorders.lua). Shape performs the strokes, so shape writes it: ONE
-- record right before the first scrape (nothing irreversible sent yet)
-- saying a piece is in progress and who owns it, and the clear once the
-- logbook is back in the pack after the bundle. Nothing about progress is
-- ever written; the check reads the piece's state from the game. Only
-- when workorders passes context.record; a hand-run .shape writes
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
  dr.log("shape: crafting record written (" .. tostring(fields.recipe) .. ")")
end

local function record_clear()
  if not recording then return end
  local ok, why = dr.vars.set(RECORD_KEY, nil)
  if ok ~= true then
    error("FATAL: the crafting record could not be cleared: "
      .. tostring(why), 0)
  end
end

local FINISHES = { hold = true, log = true, stow = true, trash = true }
local ENHANCEMENTS = {
  laminate = "bow lamination",
  lighten = "bow lightening",
  cable = "bow cable-backing",
}

local function message(text) dr.log(text) end

local function show_help()
  message("SCRIPT CALL FORMAT (matches shape.lic):")
  message("  .shape <hold|log|stow|trash> <chapter> \"<recipe name>\""
    .. " <material> <noun> [skip]")
  message("  .shape <hold|stow> instructions <material> <noun> [skip]")
  message("  .shape resume <noun>")
  message("  .shape <laminate|lighten|cable> <noun>")
  return { ok = true, status = "help" }
end

-- Mirrors shape.lic's four arg_definitions forms.
local function parse_arguments()
  local argv = {}
  for _, value in ipairs(support.argv(context)) do
    argv[#argv + 1] = tostring(value)
  end
  if #argv == 0 then return nil end
  local first = string.lower(argv[1])
  if first == "help" or first == "?" then return nil end

  if first == "resume" and argv[2] then
    -- Optional third word picks the finish (workorders passes "log").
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
    if first ~= "hold" and first ~= "stow" then return nil end
    local args = {
      finish = first,
      instructions = true,
      material = argv[3],
      noun = argv[4],
    }
    if argv[5] and string.lower(argv[5]) == "skip" then args.skip = true end
    if not args.material or not args.noun then return nil end
    return args
  end
  if FINISHES[first] and tonumber(argv[2]) then
    local args = {
      finish = first,
      chapter = tonumber(argv[2]),
      recipe_name = argv[3],
      material = argv[4],
      noun = argv[5],
    }
    if argv[6] and string.lower(argv[6]) == "skip" then args.skip = true end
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
-- shape.lic: @chapter = args.chapter == nil ? 6 : args.chapter.to_i
local chapter = args.chapter or 6
local mat_type = args.material
local info = crafting.town_info("shaping")
if not info then
  error("no shaping facts for town '" .. crafting.town()
    .. "' — set character.home_town or crafting.force_crafting_town", 0)
end
local belt = crafting.belt()
local stamp = support.setting("crafting.mark_crafted_goods", false) and true
local cube = tostring(support.setting("crafting.cube_armor_piece", "") or "")
local master_book = tostring(support.setting(
  "crafting.master_crafting_book", "") or "")

local function magic_cleanup() crafting.magic_cleanup() end

crafting.register_graceful_restore({
  belt = belt,
  watches = { "shape-assembly", "shape-done" },
  cleanup = function()
    support.command("stow feet", { "You put", "Stow what" })
    magic_cleanup()
  end,
  resume_hint = "work in progress recoverable with: shape resume <noun>",
})

local function check_hand(item)
  if crafting.in_right_hand(item) then
    support.command("swap", { "You move", "You have nothing" })
  else
    message("***Please hold the item or material you wish to work on.***")
    magic_cleanup()
    error("shape: expected " .. tostring(item) .. " in hand", 0)
  end
end

-- shape.lic swap_tool: `unless next_tool == DRC.right_hand_noun` — noun
-- EQUALITY, so 'shaper' in hand skips the swap for repeated shapes, but
-- 'carving knife' (hand noun 'knife') always re-stows/gets, exactly as
-- the Lich transcript shows. Stow sends DRC.right_hand (the FIXED name,
-- one adjective + noun); get sends the plain tool name ("drawknife").
local function swap_tool(next_tool, skip)
  local right = dr.hands().right
  local right_noun = right.empty and "" or right.noun
  if next_tool ~= right_noun then
    crafting.stow_crafting_item(crafting.right_hand(), belt)
    crafting.get_crafting_item(next_tool, belt, skip)
  end
end

local function setup_watches()
  -- Flags.add('shaping-assembly', ...) — capture groups become the part
  -- name, joined like Flags[...].to_a[1..-1].
  dr.watch.add("shape-assembly", {
    { pattern = "appears ready to be reinforced with some (backer)" },
    { pattern = "appears ready to be strengthened with some leather (strips)" },
    { pattern = "assembly with the (backing) material can begin" },
    { pattern = "You need another bone, wood or horn (backing) material" },
    { pattern = "another finished bow (string)" },
    { pattern = "another finished (long|short) wooden (pole)" },
    { pattern = "another finished (leather strips)" },
    { pattern = "another .* (long|short) leather (cord)" },
    { pattern = "You must assemble the (backer)" },
    { pattern = "You must assemble the (strips)" },
    { pattern = "another (arrow flights)" },
    { pattern = "another (.* arrowheads)" },
  })
  dr.watch.add("shape-done", {
    { pattern = "Applying the final touches" },
    { pattern = "from the successful (lamination|lightening|cable-backing) process" },
  })
end

local function watch_match(name)
  local value = dr.watch.get(name)
  if value == nil then return nil end
  if value.reason == "match" then return value end
  if value.reason == "pending" then return nil end
  error("shape watch " .. name .. " failed: " .. tostring(value.reason), 0)
end

-- Flags['shaping-assembly'].to_a[1..-1].join(' ')
local function assembly_part(value)
  local words = {}
  for index = 2, #(value.captures or {}) do
    local capture = value.captures[index]
    if capture and capture ~= false then words[#words + 1] = capture end
  end
  return table.concat(words, " ")
end

local function assemble_part()
  local value = watch_match("shape-assembly")
  if not value then return end

  -- shape.lic: tool = DRC.right_hand (fixed name); stow handles nil.
  local tool = crafting.right_hand()
  crafting.stow_crafting_item(tool, belt)
  local part = assembly_part(value)
  -- part.sub!("backing", "backer")
  if part:find("backing", 1, true) then
    part = part:gsub("backing", "backer", 1)
  end
  dr.watch.reset("shape-assembly")
  crafting.get_crafting_item(part, belt)
  local ASSEMBLE_PATTERNS = {
    "affix it securely in place",
    "loop both ends",
    "loop the string",
    "carefully mark where it will attach when you continue crafting",
    "add several marks indicating optimal locations",
  }
  support.command("assemble my " .. noun .. " with my " .. part,
                  ASSEMBLE_PATTERNS)
  if part == "long.pole" or part == "short.pole" then
    for _ = 1, 3 do
      crafting.get_crafting_item(part, belt)
      support.command("assemble my " .. noun .. " with my " .. part,
                      ASSEMBLE_PATTERNS)
    end
  end
  if tool then swap_tool(tool) end
end

local function finish()
  crafting.stow_crafting_item(crafting.right_hand(), belt)
  if stamp then
    swap_tool("stamp")
    support.command("mark my " .. noun .. " with my stamp", {
      "carefully hammer the stamp",
      "You cannot figure out how to do that",
      "too badly damaged",
    })
    crafting.stow_crafting_item("stamp", belt)
  end

  if finish_mode == "log" then
    -- The record is cleared only after logbook_item's last reply (the
    -- logbook back in the pack).
    crafting.logbook_item("engineering", noun, crafting.bag())
    record_clear()
  elseif finish_mode == "stow" then
    crafting.stow_crafting_item(noun, belt)
  elseif finish_mode == "trash" then
    dr.items.dispose_trash(noun)
  else
    message(noun .. " complete!")
  end
  support.command("stow feet", { "You put", "Stow what" })
  magic_cleanup()
  return { ok = true, status = "complete" }
end

-- The ordered response family from shape.lic's work loop, each with its
-- handler key, in the EXACT bput argument order (ties on one line resolve
-- by list position). The final-touches/process strings have NO case arm
-- in shape.lic — they fall through and the loop re-sends the command;
-- completion is reached via the shaping-done flag in the roundtime arm.
local RESPONSES = {
  { "a wood shaper is needed", "roundtime" },
  { "with a wood shaper", "roundtime" },
  { "carved with a carving knife", "knife" },
  { "further carving with a knife", "knife" },
  { "continued knife carving", "knife" },
  { "require carving with a knife", "knife" },
  { "trimmed with a carving knife", "knife" },
  { "carved with a knife", "knife" },
  { "rubbed out with a rasp", "rasp" },
  { "A cluster of small knots", "rasp" },
  { "Applying the final touches", "noop" },
  { "lamination process", "noop" },
  { "lightening process", "noop" },
  { "cable-backing process", "noop" },
  { "to be a type of finished", "finished_type" },
  { "That tool does not seem suitable for that task\\.", "unsuitable" },
  { "You cannot figure out", "unsuitable" },
  { "doesn't appear suitable for working", "unsuitable" },
  { "while it is inside of something", "error_exit" },
  { "ready to be clamped", "clamps" },
  { "with clamps", "clamps" },
  { "Glue should now be applied", "glue" },
  { "glue to fasten it", "glue" },
  { "glue applied", "glue" },
  { "appears ready to be reinforced", "clamps" },
  { "ready for an application of glue", "glue" },
  { "Some wood stain", "stain" },
  { "application of stain", "stain" },
  { "You fumble around but", "error_exit" },
  { "Roundtime", "roundtime" },
  { "You need more pieces", "no_material" },
  { "ASSEMBLE Ingredient1", "assemble" },
  { "You need another", "assemble" },
  { "You must assemble", "assemble" },
  { "I could not find what you were", "missing" },
  { "^You cannot do that while engaged!", "engaged" },
}

-- shape.lic work-loop case order: the carve/rasp/clamp/glue/stain/finish
-- arms are checked before 'Roundtime'/shaper. The bput above already
-- yields one result; the case arms below mirror shape.lic exactly.
local function work(command)
  if cube ~= "" then
    support.command("touch my " .. cube, {
      "^Warm vapor swirls around your head in a misty halo",
      "^A thin cloud of vapor manifests with no particular effect\\.",
      "^Touch what",
    })
  end
  local patterns = {}
  for index, entry in ipairs(RESPONSES) do patterns[index] = entry[1] end

  while true do
    dr.items.waitrt()
    crafting.magic_routine()
    assemble_part()
    local result = support.command(command, patterns)
    if result.reason ~= "match" then
      error("shape: no recognized response to '" .. command .. "' ("
        .. tostring(result.reason) .. ")", 0)
    end
    local key = RESPONSES[result.pattern_index][2]

    if key == "knife" then
      dr.items.waitrt()
      swap_tool("carving knife")
      command = "carve my " .. noun .. " with my knife"
    elseif key == "rasp" then
      dr.items.waitrt()
      swap_tool("rasp")
      command = "scrape my " .. noun .. " with my rasp"
    elseif key == "clamps" then
      dr.items.waitrt()
      swap_tool("clamps")
      command = "push my " .. noun .. " with my clamp"
    elseif key == "glue" then
      dr.items.waitrt()
      swap_tool("glue", true)
      command = "apply my glue to my " .. noun
    elseif key == "stain" then
      dr.items.waitrt()
      swap_tool("stain", true)
      command = "apply my stain to my " .. noun
    elseif key == "finished_type" then
      crafting.stow_crafting_item(crafting.right_hand(), belt)
      return finish()
    elseif key == "missing" then
      support.command("stow feet", { "You put", "Stow what" })
      if command:find("glue", 1, true) then
        crafting.check_consumables("glue", info["tool-room"],
                                   info["glue-number"], belt)
        swap_tool("glue")
      elseif command:find("stain", 1, true) then
        crafting.check_consumables("stain", info["tool-room"],
                                   info["stain-number"], belt)
        swap_tool("stain")
      end
    elseif key == "no_material" then
      -- shape.lic: "#{@NOUN}" is a typo for @noun and is always nil.
      message("*** NOT ENOUGH MATERIAL TO CRAFT  ***")
      crafting.stow_crafting_item(crafting.right_hand(), belt)
      error("shape: out of material", 0)
    elseif key == "error_exit" then
      message("*** ERROR TRYING TO CRAFT, EXITING ***")
      crafting.stow_crafting_item(crafting.right_hand(), belt)
      error("shape: error trying to craft", 0)
    elseif key == "unsuitable" then
      command = "analyze my " .. noun
    elseif key == "assemble" then
      assemble_part()
    elseif key == "roundtime" then
      dr.items.waitrt()
      if watch_match("shape-done") then return finish() end
      swap_tool("shaper")
      command = "shape my " .. noun .. " with my shaper"
    elseif key == "noop" then
      -- shape.lic has no case arm for these strings: fall through and
      -- re-send the same command after the loop-top waitrt. The
      -- shaping-done flag (set by the same line) then finishes via the
      -- roundtime arm or the finished-type rejection.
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
    swap_tool("drawknife")
    crafting.get_crafting_item(mat_type .. " lumber", belt)
    if not crafting.in_left_hand("lumber") then check_hand("lumber") end
    return "scrape my lumber with my drawknife"
  end

  if master_book ~= "" then
    crafting.find_recipe(chapter, recipe_name, master_book, "shaping")
  else
    crafting.get_crafting_item("shaping book", belt)
    if tonumber(support.skill("Engineering").rank) == 175 then
      message("*** You will need to upgrade to a journeyman or master book"
        .. " before 176 ranks! ***")
    end
    crafting.find_recipe(chapter, recipe_name)
    crafting.stow_crafting_item("shaping book", belt)
  end

  if chapter == 6 then
    if recipe_name:find("burin", 1, true) then
      swap_tool("drawknife")
      crafting.get_crafting_item(mat_type .. " lumber", belt)
      if not crafting.in_left_hand("lumber") then check_hand("lumber") end
      return "scrape my lumber with my drawknife"
    else
      stamp = false
      if not crafting.in_left_hand(noun) then check_hand(noun) end
      swap_tool("clamps")
      return "push my " .. noun .. " with my clamp"
    end
  elseif chapter == 5 then
    stamp = false
    swap_tool("shaper")
    crafting.get_crafting_item("arrow " .. mat_type, belt)
    if not crafting.in_left_hand("shafts") then check_hand("shafts") end
    return "shape my shafts with my shaper"
  else
    swap_tool("drawknife")
    crafting.get_crafting_item(mat_type .. " lumber", belt)
    if not crafting.in_left_hand("lumber") then check_hand("lumber") end
    return "scrape my lumber with my drawknife"
  end
end

-- shape.lic initialize order: buffs, flags, then resume or
-- consumables+prep.
dr.buffs.run_for("shape")

setup_watches()

if args.resume then
  if not crafting.in_left_hand(noun) then check_hand(noun) end
  return without_graceful_break(function()
    return work("analyze my " .. noun)
  end)
end

if chapter >= 2 and chapter <= 4 then
  if not args.skip then
    crafting.check_consumables("glue", info["tool-room"],
                               info["glue-number"], belt)
    crafting.check_consumables("stain", info["tool-room"],
                               info["stain-number"], belt)
  end
elseif chapter == 10 then
  if not args.skip then
    crafting.check_consumables("stain", info["tool-room"],
                               info["stain-number"], belt)
  end
elseif chapter == 5 then
  if not args.skip then
    crafting.check_consumables("glue", info["tool-room"],
                               info["glue-number"], belt)
  end
end

-- prep() (book, study, tools, lumber) stays interruptible: nothing is
-- committed yet. work() is the span -- it ends with finish(), which
-- bundles into the logbook.
local first_command = prep()
-- The next send scrapes the lumber into the piece: record first.
record_start()
return without_graceful_break(function()
  return work(first_command)
end)
