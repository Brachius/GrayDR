local port = assert(loadfile(
  dr.paths.scripts .. "/activities/crafting-port-data.lua", "t"))()
local support, crafting = dr.activity_support, dr.crafting
local argv = type(script_args) == "table" and script_args or {}
local first = string.lower(tostring(argv[1] or ""))
local mode = "standard"
if first == "resume" or first == "instructions" or first == "mechanisms" then
  mode = first
elseif first == "laminate" or first == "lighten" or first == "cable" then
  mode = "enhancement"
end

local chapter, recipe_name, material, noun, skip, mechanism
local number, speed = 1, 6
-- Optional trailing words (tinker.lic parse_args matches them by shape):
-- "skip" skips consumable restocking; any other word is the mechanism
-- metal. Positional reading ignored "glaes" in slot five and left resume
-- with no metal at all, so both fetched bronze (user 2026-09-12).
local function read_trailing(from)
  for index = from, #argv do
    local word = tostring(argv[index] or "")
    if string.lower(word) == "skip" then skip = true
    elseif word ~= "" then mechanism = word end
  end
end
if first == "help" or first == "" then
  dr.log("tinker: .tinker <chapter> \"<recipe>\" <material> <noun> [skip] [mechanism metal]")
  dr.log("        .tinker instructions <material> <noun> [skip]")
  dr.log("        .tinker resume <noun> [skip] [mechanism metal]")
  dr.log("        .tinker laminate|lighten|cable <noun> [skip]")
  dr.log("        .tinker mechanisms <metal> [count] [s1-s12]")
  return { ok = true, status = "help" }
end
if mode == "resume" then noun = tostring(argv[2] or ""); read_trailing(3)
elseif mode == "instructions" then
  material, noun, skip = tostring(argv[2] or ""), tostring(argv[3] or ""), argv[4] == "skip"
elseif mode == "mechanisms" then
  material = tostring(argv[2] or "")
  -- tinker.lic parse_args: the count and the s-speed are both optional
  -- and matched by shape, so "mechanisms nickel s11" is valid (the count
  -- slot used to swallow the s-word and the speed stayed 6, 2026-09-12).
  for index = 3, #argv do
    local word = string.lower(tostring(argv[index] or ""))
    if string.sub(word, 1, 1) == "s" and tonumber(string.sub(word, 2)) then
      speed = tonumber(string.sub(word, 2))
    elseif tonumber(word) then
      number = tonumber(word)
    end
  end
elseif mode == "enhancement" then
  local names = { laminate="crossbow lamination", lighten="crossbow lightening",
                  cable="crossbow cable-backing" }
  recipe_name, noun, skip = names[first], tostring(argv[2] or ""), argv[3] == "skip"
  chapter = 8
else
  chapter = tonumber(argv[1])
  recipe_name, material, noun = tostring(argv[2] or ""), tostring(argv[3] or ""), tostring(argv[4] or "")
  read_trailing(5)
end
if mode == "mechanisms" then
  if material == "" then error("tinker: use mechanisms <metal> [number] [s1-s12]", 0) end
elseif noun == "" or (mode == "standard" and (not chapter or recipe_name == "" or material == "")) then
  error("tinker: invalid arguments; use chapter recipe material noun [skip] [mechanism], instructions material noun [skip], resume noun [skip], laminate|lighten|cable noun [skip], or mechanisms metal [number] [sN]", 0)
end

local belt = port.belt()
local cube = tostring(port.setting("crafting.cube_armor_piece", "") or "")
local stamp = port.setting("crafting.mark_crafted_goods", false) == true
local adjustable = port.setting("gear.adjustable_tongs", false)
if mechanism == nil or mechanism == "" then
  local mats = port.setting("workorders.materials", {})
  mechanism = type(mats) == "table" and tostring(mats.mechanism_ingot_type or "bronze") or "bronze"
end

local mechanisms_per_item = 0
if recipe_name and recipe_name ~= "" then
  local page = dr.game_data.find_recipes({ types={"tinkering"}, name_contains=recipe_name, limit=100 })
  for _, recipe in ipairs((page and page.recipes) or {}) do
    if string.find(string.lower(tostring(recipe.name)), string.lower(recipe_name), 1, true) then
      for _, part in ipairs(recipe.part or {}) do
        if string.find(string.lower(tostring(part)), "mechanism", 1, true) then
          mechanisms_per_item = mechanisms_per_item + 1
        end
      end
      break
    end
  end
end

dr.watch.add("tinker-assembly", {
  { pattern="with.*(backer) material" },
  { pattern="You need another bone, wood or horn (backing) material" },
  { pattern="another finished bow (string)" },
  { pattern="another finished (long|short) wooden (pole)" },
  { pattern="another .* leather (strip|cord)" },
  { pattern="need another (lenses)" },
  { pattern="another finished (mechanism)" },
  { pattern="You must assemble the (strips)" },
  { pattern="^You need another (.* boltheads)" },
  { pattern="You need another (bolt flights)" },
})
dr.watch.add("tinker-done", {
  { pattern="Applying the final touches" },
  { pattern="the successful (lamination|lightening|cable-backing) process" },
})

local function cleanup() port.cleanup("tinker") end

crafting.register_graceful_restore({
  belt = belt,
  watches = { "tinker-assembly", "tinker-done" },
  cleanup = cleanup,
  resume_hint = "work in progress recoverable with: tinker resume <noun>",
})
local function swap_tool(name, optional)
  local tool = port.tool_name(name, "tinkering")
  if crafting.in_hands(tool) then return tool end
  if string.find(tool, "shovel", 1, true) and adjustable then
    crafting.get_adjust_tongs("shovel", belt, adjustable)
    return tool
  end
  crafting.stow_crafting_item(crafting.right_hand(), belt)
  if not crafting.get_crafting_item(tool, belt, optional == true) then return nil end
  return tool
end

local function finish()
  if stamp then
    swap_tool("stamp")
    support.command("mark my " .. noun .. " with my stamp", {
      "carefully hammer the stamp", "You cannot figure out how to do that",
      "too badly damaged",
    })
  end
  crafting.stow_crafting_item(crafting.right_hand(), nil)
  port.message(noun .. " complete!")
  local lifted = support.command("lift", { "^You pick up", "^There are no" })
  if lifted.reason == "match" and lifted.pattern_index == 1 then
    crafting.stow_crafting_item(crafting.right_hand(), nil)
  end
  cleanup()
  return { ok=true, status="complete", noun=noun }
end

local function assemble_part()
  local value = port.watch("tinker-assembly")
  if not value then return end
  local part = port.capture_words(value, " ")
  if string.find(part, "backing", 1, true) then part = "backer" end
  if string.find(part, "mechanism", 1, true) then part = mechanism .. " " .. part end
  swap_tool(part)
  if string.find(part, "mechanism", 1, true) then
    local count = mechanisms_per_item > 0 and mechanisms_per_item or 1
    for _ = 1, count do
      support.command("assemble my mechanism with my " .. noun, {
        "^You place your mechanisms", "is not required to continue crafting",
      })
    end
  else
    support.command("assemble my " .. noun .. " with my " .. part, {
      "affix it securely in place", "loop both ends", "loop the string",
      "carefully mark where it will attach when you continue crafting",
      "add several marks indicating optimal locations",
    })
  end
  dr.watch.reset("tinker-assembly")
end

local RESPONSES = {
  {"a wood shaper is needed","shaper"},{"haping with a wood shaper","shaper"},
  {"^Using slow strokes you scrape","shaper"},{"continued knife carving","knife"},
  {"carv(ed|ing) with a knife","knife"},{"with a carving knife","knife"},
  {"trimmed with a carving knife","knife"},{"rubbed out with a rasp","rasp"},
  {"^A cluster of small knots","rasp"},{"^That tool does not seem suitable for that task","analyze"},
  {"^You cannot figure out","analyze"},{"doesn't appear suitable for working","analyze"},
  {"while it is inside of something","error"},{"^You fumble around but","error"},
  {"^Glue should now be applied","glue"},{"glue to fasten it","glue"},
  {"application of glue","glue"},{"glue applied","glue"},
  {"ready to be clamped","clamp"},{"with clamps","clamp"},
  {"^Some wood stain","stain"},{"application of stain","stain"},
  {"adjust(ing|ed) with some tinker's tools","tools"},
  -- ANALYZE wording (resume): "ready to be adjusted with a set of
  -- tinker's tools". Unmatched, it fell through to the Roundtime->shaper
  -- default and a shaper pass cost a rare slingbow a quality step
  -- (2026-09-12). Lich has the same hole.
  {"adjusted with a set of tinker's tools","tools"},
  {"mechanisms must be affixed","mechanisms"},{"pulling them into place","pliers"},
  {"pulling on the gear press","press"},{"you are left with several complete mechanisms","mechanisms-done"},
  {"^You need at least","material"},{"Roundtime","shaper"},
}
local ROUNDTIME_FALLBACK = #RESPONSES

local function work(command)
  if cube ~= "" then support.command("touch my " .. cube, {
    "^Warm vapor swirls around your head in a misty halo",
    "^A thin cloud of vapor manifests with no particular effect\\.", "^Touch what",
  }) end
  local patterns = {}; for i,e in ipairs(RESPONSES) do patterns[i]=e[1] end
  while true do
    dr.items.waitrt(); crafting.magic_routine()
    local result = support.command(command, patterns)
    if result.reason ~= "match" then error("tinker: unrecognized response to " .. command, 0) end
    -- An ANALYZE always names the next step. If the only thing we matched
    -- is its Roundtime line, the step is one this script does not know:
    -- STOP and show the text. Never guess a tool with the piece in hand.
    if string.sub(command, 1, 8) == "analyze " and result.pattern_index == ROUNDTIME_FALLBACK then
      local shown = table.concat(result.lines or {}, " | ")
      port.stow_hands(belt)
      error("tinker: ANALYZE named a step this script does not recognize; stopping so no wrong tool is used. Analyze said: "
            .. (shown ~= "" and shown or tostring(result.match)), 0)
    end
    local key = RESPONSES[result.pattern_index][2]
    local tool
    if key == "shaper" then dr.items.waitrt(); tool="shaper"; command="shape my "..noun.." with my shaper"
    elseif key == "knife" then dr.items.waitrt(); tool="carving knife"; command="carve my "..noun.." with my knife"
    elseif key == "rasp" then dr.items.waitrt(); tool="rasp"; command="scrape my "..noun.." with my rasp"
    elseif key == "clamp" then dr.items.waitrt(); tool="clamp"; command="push my "..noun.." with my clamp"
    elseif key == "glue" then dr.items.waitrt(); tool="glue"; command="apply my glue to my "..noun
    elseif key == "tools" then dr.items.waitrt(); tool="tinker tools"; command="adjust my "..noun.." with my tinker tools"
    elseif key == "stain" then dr.items.waitrt(); tool="stain"; command="apply my stain to my "..noun
    elseif key == "mechanisms" then dr.items.waitrt(); assemble_part(); tool="pliers"; command="pull my "..noun.." with my pliers"
    elseif key == "pliers" then tool="pliers"; command="pull my "..noun.." with my pliers"
    elseif key == "press" then tool="pliers"; command="pull my "..noun.." with press"
    elseif key == "mechanisms-done" then crafting.stow_crafting_item(crafting.right_hand(), nil); return {ok=true,status="complete"}
    elseif key == "analyze" then command="analyze my "..noun
    elseif key == "error" then port.stow_hands(belt); error("tinker: error trying to craft",0)
    elseif key == "material" then error("tinker: not enough material",0) end
    if port.watch("tinker-done") then return finish() end
    assemble_part()
    if tool then swap_tool(tool) end
  end
end

local function create_mechanisms()
  if speed < 1 or speed > 12 then error("tinker: press speed must be 1-12",0) end
  local info = crafting.town_info("shaping")
  crafting.find_shaping_room(nil)
  local turned=support.command("turn press to "..speed, {
    "You dial the device to \\d+ and ready it for pressing",
    "The press cannot be turned to a speed greater than 12",
    "The press cannot be turned to a volume less than 1",
  })
  if turned.reason=="match" and turned.pattern_index>1 then return {ok=false,status="invalid-speed"} end
  local completed=0
  -- DRCC.create_mechanisms: the ingot stays in one hand while the shovel
  -- and pliers come into the other. The forge-style swap_tool stowed the
  -- right hand first, which put the ingot straight back in the bag and
  -- "push my ingot with press" answered "You must be holding that first"
  -- (2026-09-12).
  local shovel = port.tool_name("shovel", "tinkering")
  local pliers = port.tool_name("pliers", "tinkering")
  for _=1,number do
    if not crafting.get_crafting_item(material.." ingot", belt, true) then return {ok=false,status="missing-ingot",completed=completed} end
    if not crafting.in_hands(material.." ingot") then return {ok=false,status="missing-ingot",completed=completed} end
    if not crafting.in_hands(shovel) then
      if not crafting.get_crafting_item(shovel, belt, true) then return {ok=false,status="missing-shovel",completed=completed} end
    end
    support.command("push fuel with my shovel", {"^Roundtime"})
    crafting.stow_crafting_item(shovel, belt)
    crafting.get_crafting_item(pliers, belt)
    local pressed = support.command("push my ingot with press", {
      "Roundtime", "You must be holding that first",
    })
    if pressed.reason == "match" and pressed.pattern_index == 2 then
      crafting.stow_crafting_item(pliers, belt)
      error("tinker: the ingot is not in hand for the press", 0)
    end
    support.command("pull my mech with press", {"Roundtime"})
    crafting.stow_crafting_item(pliers, belt)
    crafting.get_crafting_item("mechanisms", nil, true)
    if crafting.right_hand() and crafting.left_hand() then support.command("combine") end
    crafting.stow_crafting_item("mechanisms", nil)
    completed=completed+1
  end
  if crafting.get_crafting_item(material.." ingot", nil, true) then
    crafting.stow_crafting_item(material.." ingot", nil)
  end
  return {ok=true,status="complete",number=completed}
end

dr.buffs.run_for("tinker")
if mode=="mechanisms" then
  if adjustable then crafting.get_adjust_tongs("reset shovel", belt, adjustable) end
  local result=create_mechanisms()
  local name=material.." mechanisms"
  local got=support.command("get my "..name.." from my "..crafting.bag(), {"^You get","^I could not find","^What were"})
  if got.reason=="match" and got.pattern_index==1 then
    while true do
      local more=support.command("get my "..name.." from my "..crafting.bag(), {"^You get","^I could not find","^What were"})
      if more.reason~="match" or more.pattern_index~=1 then break end
      support.command("combine")
    end
    crafting.stow_crafting_item(name,nil)
  end
  return result
end
if mode=="resume" then
  if not port.check_left(noun,cleanup) then return {ok=false,status="not-held"} end
  return work("analyze my "..noun)
end
local info=crafting.town_info("shaping")
if not skip then
  crafting.check_consumables("stain",info["tool-room"],info["stain-number"],belt)
  crafting.check_consumables("glue",info["tool-room"],info["glue-number"],belt)
end
crafting.magic_routine()
if mode=="instructions" then
  crafting.get_crafting_item(noun.." instructions",belt)
  local studied=support.command("study my instructions",{"Roundtime","Study them again"})
  if studied.reason=="match" and studied.pattern_index==2 then support.command("study my instructions",{"Roundtime","Study them again"}) end
else
  local master=tostring(port.setting("crafting.master_crafting_book","") or "")
  if master~="" then crafting.find_recipe(chapter,recipe_name,master,"tinkering")
  else
    crafting.get_crafting_item("tinkering book",belt)
    if tonumber(support.skill("Engineering").rank)==175 then port.message("*** You will need to upgrade to a journeyman or master book before 176 ranks! ***") end
    crafting.find_recipe(chapter,recipe_name)
    crafting.stow_crafting_item("tinkering book",belt)
  end
end
local command
if chapter==8 then stamp=false; if not port.check_left(noun,cleanup) then return {ok=false,status="not-held"} end; swap_tool("clamps"); command="push my "..noun.." with my clamp"
elseif chapter==7 then stamp=false; swap_tool("shaper"); crafting.get_crafting_item("bolt "..material,belt); if not port.check_left("shafts",cleanup) then return {ok=false,status="not-held"} end; command="shape my shafts with my shaper"
else swap_tool("drawknife"); crafting.get_crafting_item(material.." lumber",belt); if not port.check_left("lumber",cleanup) then return {ok=false,status="not-held"} end; command="scrape my lumber with my drawknife" end
return work(command)
