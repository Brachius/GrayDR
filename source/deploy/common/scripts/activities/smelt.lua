-- smelt -- direct behavioral port of dr-scripts smelt.lic.
--
-- Works a loaded crucible until the metal is thoroughly mixed: stir with
-- the stirring rod, turn on clumps, push the bellows when the fire
-- flickers, push fuel with the shovel (or adjustable tongs) when it needs
-- fuel. `refine` pours flux instead of stirring. The caller loads the
-- crucible (makesteel, workorders own-ingot forging).
--
-- GrayDR plumbing differences (behavior preserved):
--  * Flags['smelt-done'] is a watch; adjustable tongs come from the native
--    gear configuration (gear.adjustable_tongs) like forge.

local context = ... or {}
local support = dr.activity_support
local crafting = dr.crafting
local equipment = dr.equipment

if support.has_arg(context, "help") then
  local lines = {
    "smelt: works a crucible you have already loaded. It does not load it.",
    "  1. Stand at a forging society crucible with your forging tools on your belt",
    "     (stirring rod, bellows, shovel or adjustable tongs).",
    "  2. Put the metal in yourself: put my <ingot> in crucible, one piece at a time.",
    "     Up to 210 volumes, 22 pieces, 8 different metals.",
    "  3. .smelt   - stirs, turns clumps, works the bellows and feeds fuel until the",
    "     game says the metal is thoroughly mixed. Take the new ingot out afterwards.",
    "  4. .smelt refine - pours flux over an ingot already in the crucible instead",
    "     of stirring, to raise its quality. Costs half the volume.",
    "Alloys mix by volume: 6 glaes + 3 oravir gives a 9-volume 67/33 ingot.",
    "One metal at 67% or more keeps that metal's properties.",
  }
  for _, line in ipairs(lines) do dr.log(line) end
  return { ok = true, status = "help" }
end

local refine = false
for _, value in ipairs(support.argv(context)) do
  if string.lower(tostring(value)) == "refine" then refine = true end
end

dr.watch.add("smelt-done", {
  { pattern = "At last the metal appears to be thoroughly mixed" },
})

local belt = crafting.belt()
local rod = crafting.tools("smelting")[1]
if not rod then
  dr.log("*** No stirring rod among the tools on your Gear page; assuming"
         .. " \"stirring rod\". Add it there (type Tool) to silence this. ***")
  rod = "stirring rod"
end

equipment.empty_hands()
local adjustable_tongs = false
local gear = dr.gear.list()
if gear and gear.adjustable_tongs then
  adjustable_tongs = crafting.get_adjust_tongs("reset shovel", belt) and true
    or false
  if adjustable_tongs then crafting.stow_crafting_item("tongs", belt) end
end

-- smelt.lic swap_tool: unless next_tool == DRC.right_hand, stow the right
-- hand and get the tool.
local function swap_tool(next_tool)
  if crafting.in_right_hand(next_tool) then return end
  crafting.stow_crafting_item(crafting.right_hand(), belt)
  crafting.get_crafting_item(next_tool, belt)
end

local function work(command, item)
  while true do
    swap_tool(item)
    local result = support.command(command, {
      "Pour what",
      "You can only mix a crucible",
      "clumps of molten metal",
      "flickers and is unable to consume",
      "needs more fuel|needs some more fuel",
      "think pushing that would have any effect",
      "(?i)roundtime",
    })
    local index = result.reason == "match" and result.pattern_index or 0
    if index == 1 then
      dr.log("Smelt: Missing Flux")
      break
    elseif index == 2 then
      break
    elseif index == 3 then
      command = "turn crucible with my " .. rod
      item = rod
    elseif index == 4 then
      command = "push my bellows"
      item = "bellows"
    elseif index == 5 then
      item = adjustable_tongs and "tongs" or "shovel"
      command = "push fuel with my " .. item
    elseif index == 6 then
      item = "shovel"
    else
      command = "stir crucible with my " .. rod
      item = rod
    end
    dr.wait_roundtime()
    local done = dr.watch.get("smelt-done")
    if done and done.reason == "match" then break end
  end
end

if refine then
  work("pour my flux in crucible", "flux")
else
  work("stir crucible with my " .. rod, rod)
end
crafting.stow_crafting_item(rod, belt)
dr.watch.remove("smelt-done")

return { ok = true, status = "complete", refine = refine }
