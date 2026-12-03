-- makesteel -- direct behavioral port of dr-scripts makesteel.lic.
--
-- Buys iron and coal nuggets at the blacksmithing stock room, loads an
-- empty crucible (all coal, then all iron), runs smelt, and stows the
-- steel ingot. `refine` then buys flux if needed and runs smelt refine on
-- the finished ingot.
--
--   .makesteel <count 1-21> [l|m|h] [refine]
--
-- Carbon content sets the coal per ingot: low 1, medium 2, high 3
-- (default high). Costs 2000 copper per ingot, drawn from the bank first.

local context = ... or {}
local support = dr.activity_support
local crafting = dr.crafting
local equipment = dr.equipment

local function usage()
  error("usage: makesteel <count 1-21> [l|m|h] [refine]", 0)
end

local argv = support.argv(context)
local count = tonumber(argv[1])
if not count or count < 1 or count > 21 or count ~= math.floor(count) then
  usage()
end
local carbon = "h"
local refine = false
for index = 2, #argv do
  local word = string.lower(tostring(argv[index]))
  if word == "l" or word == "m" or word == "h" then
    carbon = word
  elseif word == "refine" then
    refine = true
  else
    usage()
  end
end

local info = crafting.town_info("blacksmithing")
if not info then
  error("no blacksmithing facts for town '" .. crafting.town() .. "'", 0)
end
local stock_room = info["stock-room"]

local GEAR = equipment.patterns
local function any_of(family)
  return "(?:" .. table.concat(family, "|") .. ")"
end

-- DRCI.get_item.
local function get_item(name)
  local result = support.command("get my " .. name, {
    any_of(GEAR.get_success), any_of(GEAR.get_failure),
  })
  return result.reason == "match" and result.pattern_index == 1
end

local function order_stow(number)
  crafting.order_item(stock_room, number)
  equipment.drci_stow_item("nugget")
end

local function put_in_crucible(name, command)
  if not get_item(name) then
    error("makesteel: could not get " .. name, 0)
  end
  local result = support.command(command, {
    "You put your.*in the.*crucible\\.",
    "You decide that smelting such a volume of metal at once would be dangerous",
  })
  if result.reason == "match" and result.pattern_index == 2 then
    error("*** An error has occurred, too much metal in crucible. ***", 0)
  end
end

local function run_smelt(arguments)
  local outcome = dr.activities.run("smelt", { argv = arguments or {} })
  if type(outcome) ~= "table" or outcome.ok ~= true then
    error("smelt did not complete successfully", 0)
  end
end

local function smelt_ingot()
  for _ = 1, count do
    order_stow(7)
    order_stow(2)
    if carbon == "m" or carbon == "h" then order_stow(2) end
    if carbon == "h" then order_stow(2) end
  end

  crafting.find_empty_crucible()

  local multiplier = ({ l = 1, m = 2, h = 3 })[carbon]
  for _ = 1, count * multiplier do
    put_in_crucible("coal nugget", "put my nugget in crucible")
  end
  for _ = 1, count do
    put_in_crucible("iron nugget", "put my nugget in cruc")
  end

  run_smelt({})
  equipment.drci_stow_item("ingot")
end

local function refine_ingot()
  if not equipment.drci_exists("flux") then
    crafting.order_item(info["finisher-room"], 9)
  end
  crafting.find_empty_crucible()
  if not get_item("steel ingot") then
    error("makesteel: could not get the steel ingot to refine", 0)
  end
  support.command("put my steel ingot in crucible", {
    "You put your.*in the.*crucible\\.",
  })
  run_smelt({ "refine" })
  equipment.drci_stow_item("ingot")
end

crafting.ensure_copper_on_hand(2000 * count)
smelt_ingot()
if refine then refine_ingot() end

return { ok = true, status = "complete", count = count, carbon = carbon,
         refined = refine }
