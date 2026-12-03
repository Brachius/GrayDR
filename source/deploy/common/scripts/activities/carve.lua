local port = assert(loadfile(
  dr.paths.scripts .. "/activities/crafting-port-data.lua", "t"))()
local support, crafting = dr.activity_support, dr.crafting
local argv = type(script_args) == "table" and script_args or {}

local resume = string.lower(tostring(argv[1] or "")) == "resume"
local chapter, recipe_name, material, material_type, noun
if resume then
  material_type, noun = tostring(argv[2] or ""), tostring(argv[3] or "")
  if not (material_type == "bone" or material_type == "stone") or noun == "" then
    error("carve: use resume <bone|stone> <noun>", 0)
  end
else
  chapter = tonumber(argv[1])
  recipe_name, material = tostring(argv[2] or ""), tostring(argv[3] or "")
  material_type, noun = tostring(argv[4] or ""), tostring(argv[5] or "")
  local valid = { stack=true, rock=true, stone=true, pebble=true,
                  boulder=true, deed=true }
  if not chapter or recipe_name == "" or material == ""
      or not valid[material_type] or noun == "" then
    error("carve: use <chapter> <recipe> <material> <stack|rock|stone|pebble|boulder|deed> <noun>, or resume <bone|stone> <noun>", 0)
  end
end

local belt = port.belt()
local stamp = port.setting("crafting.mark_crafted_goods", false) == true
local tool_fragment = (material_type == "stack" or material_type == "bone")
  and "saw" or "chisel"
local main_tool = port.tool_name(tool_fragment, "carving")
local my = "my "

dr.watch.add("carve-assembly", {
  { pattern = "another finished wooden (hilt|haft)" },
  { pattern = "another finished (long|short) wooden (pole)" },
  { pattern = "another finished (long|short) leather (cord)" },
})

local function cleanup() port.cleanup("carve") end

crafting.register_graceful_restore({
  belt = belt,
  watches = { "carve-assembly" },
  cleanup = cleanup,
  resume_hint = "work in progress recoverable with: carve resume <bone|stone> "
    .. noun,
})

local function swap_tool(name)
  if crafting.in_hands(name) then return name end
  crafting.stow_crafting_item(crafting.right_hand(), belt)
  crafting.get_crafting_item(name, belt)
  return name
end

local function finish()
  crafting.stow_crafting_item(crafting.right_hand(), belt)
  if stamp then
    crafting.get_crafting_item("stamp", belt)
    support.command("mark my " .. noun .. " with my stamp", {
      "carefully hammer the stamp", "You cannot figure out how to do that",
      "too badly damaged",
    })
    crafting.stow_crafting_item("stamp", belt)
  end
  dr.items.waitrt()
  cleanup()
  if not crafting.in_hands(noun) then support.command("get " .. noun) end
  return { ok=true, status="complete", noun=noun }
end

local function assemble_part()
  local value = port.watch("carve-assembly")
  if not value then return end
  local tool = crafting.right_hand()
  crafting.stow_crafting_item(tool, belt)
  local part = port.capture_words(value, ".")
  dr.watch.reset("carve-assembly")
  crafting.get_crafting_item(part, belt)
  support.command("assemble " .. my .. noun .. " with my " .. part, {
    "affix it securely in place",
    "carefully mark where it will attach when you continue crafting",
    "add several marks indicating optimal locations",
  })
  if tool then crafting.get_crafting_item(tool, belt) end
end

local RESPONSES = {
  { "rough, jagged", "rifflers" },
  { "determine", "rasp" },
  { "developed an uneven texture along its surface", "rasp" },
  { "You cannot figure out how to do that\\.", "finish" },
  { "you see some discolored areas", "polish" },
  { "Roundtime", "main" },
}

local function work(command)
  local patterns = {}
  for i, entry in ipairs(RESPONSES) do patterns[i] = entry[1] end
  while true do
    dr.items.waitrt()
    crafting.magic_routine()
    assemble_part()
    local result = support.command(command, patterns)
    if result.reason ~= "match" then
      error("carve: no recognized response to '" .. command .. "'", 0)
    end
    local key = RESPONSES[result.pattern_index][2]
    if key == "finish" then return finish()
    elseif key == "rifflers" then
      dr.items.waitrt(); swap_tool("rifflers")
      command = "rub " .. my .. noun .. " with my rifflers"
    elseif key == "rasp" then
      dr.items.waitrt(); swap_tool("rasp")
      command = "rub " .. my .. noun .. " with my rasp"
    elseif key == "polish" then
      dr.items.waitrt(); swap_tool("polish")
      command = "apply my polish to " .. my .. noun
    else
      dr.items.waitrt(); swap_tool(main_tool)
      command = "cut " .. my .. noun .. " with my " .. main_tool
    end
  end
end

local function resume_item()
  dr.items.waitrt()
  local got = support.command("get " .. noun, {
    "^You get", "^You are already holding", "^You pick up",
    "^You are not strong enough", "^What were you referring to",
  })
  if got.reason ~= "match" or got.pattern_index == 5 then
    port.message("*** ITEM NOT FOUND ***")
    return { ok=false, status="missing", noun=noun }
  elseif got.pattern_index == 4 then my = ""
  else
    my = "my "
    if not crafting.in_left_hand(noun) then
      support.command("swap", { "to your left hand", "^You move" })
    end
  end
  crafting.stow_crafting_item(crafting.right_hand(), belt)
  local analyzed = support.command("analyze my " .. noun, {
    "You do not see anything that would (prevent|obstruct) carving",
    "free of defects that would impede further carving",
    "ready for further carving",
    "corrected by rubbing the .* with a riffler set",
    "corrected by scraping the .* with a rasp",
    "angle of cut will improve if scraped with a rasp",
    "by applying some polish to", "This appears to be a type of finished",
    "Roundtime",
  })
  if analyzed.reason ~= "match" then
    return { ok=false, status="unknown-resume", noun=noun }
  end
  local i = analyzed.pattern_index
  if i <= 3 then swap_tool(main_tool); return work("cut " .. my .. noun .. " with my " .. main_tool)
  elseif i == 4 then swap_tool("rifflers"); return work("rub " .. my .. noun .. " with my rifflers")
  elseif i == 5 or i == 6 then swap_tool("rasp"); return work("rub " .. my .. noun .. " with my rasp")
  elseif i == 7 then swap_tool("polish"); return work("apply my polish to " .. my .. noun)
  elseif i == 8 then
    port.message("*** THIS ITEM IS ALREADY FINISHED ***")
    return { ok=true, status="already-finished", noun=noun }
  end
  port.message("*** UNKNOWN NEXT COMMAND WHEN TRYING TO RESUME ***")
  return { ok=false, status="unknown-resume", noun=noun }
end

dr.buffs.run_for("carve")
if resume then return resume_item() end
crafting.magic_routine()
local master = tostring(port.setting("crafting.master_crafting_book", "") or "")
if master ~= "" then
  crafting.find_recipe(chapter, recipe_name, master, "carving")
else
  crafting.get_crafting_item("carving book", belt)
  if tonumber(support.skill("Engineering").rank) == 175 then
    port.message("*** You will need to upgrade to a journeyman or master book before 176 ranks! ***")
  end
  crafting.find_recipe(chapter, recipe_name)
  crafting.stow_crafting_item("book", belt)
end
crafting.get_crafting_item(main_tool, belt)
if material_type ~= "boulder" then
  local got = support.command("get my " .. material .. " " .. material_type, {
    "^You get", "^You carefully remove", "^You are already", "^What do you",
    "^What were you", "You pick up", "can't quite lift it",
  })
  if got.reason ~= "match" or got.pattern_index == 4 or got.pattern_index == 5 then
    error("carve: missing " .. material .. " " .. material_type, 0)
  elseif got.pattern_index == 7 then my = "" else my = "my " end
  if material_type == "deed" then
    local tapped = support.command("tap deed", { "(\\w+) onto a sled" })
    local captured = tapped.captures and tapped.captures[2]
    material_type = crafting.left_hand() or captured or material_type
    if not crafting.left_hand() then my = "" end
  end
else my = "" end
return work("cut " .. my .. material_type .. " with my " .. main_tool)
