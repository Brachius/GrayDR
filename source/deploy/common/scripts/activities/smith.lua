-- smith -- direct behavioral port of dr-scripts smith.lic.
--
-- Wrapper over forge: resolves the recipe by name, buys parts (and
-- optionally the ingot), walks to an anvil or the private forge (with
-- its own rental check), restocks oil, runs the buffs 'smith' set, then
-- runs forge — plus optional stamp and enhancement passes and scrap/part
-- disposal. This is the script workorders' forging path runs per item.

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
local data = dr_crafting_data

local function message(text) dr.log("smith: " .. text) end

local function setting(id, default) return support.setting(id, default) end

local function show_help()
  dr.log("SCRIPT CALL FORMAT (matches smith.lic):")
  dr.log("  .smith <metal> \"<recipe name>\" [stamp] [here] [temper] [hone]"
    .. " [balance] [lighten] [reinforce] [buy]")
  return { ok = true, status = "help" }
end

local FLAGS = {
  stamp = true, here = true, temper = true, hone = true, balance = true,
  lighten = true, reinforce = true, buy = true,
}

local function parse_arguments()
  local argv = {}
  for _, value in ipairs(support.argv(context)) do
    argv[#argv + 1] = tostring(value)
  end
  if #argv < 2 then return nil end
  local args = { material = string.lower(argv[1]), item_name = argv[2] }
  for index = 3, #argv do
    local word = string.lower(argv[index])
    if FLAGS[word] then args[word] = true end
  end
  return args
end

local args = parse_arguments()
if not args then return show_help() end

local town = crafting.town()
local info = (data.blacksmithing or {})[town]
if not info then
  error("smith: no blacksmithing facts for town '" .. town .. "'", 0)
end
local belt = crafting.belt()
crafting.register_graceful_restore({ belt = belt })
local materials = setting("workorders.materials", nil)
if type(materials) ~= "table" then materials = {} end
local materials_info = (data.stock or {})[materials["metal_type"]
  or "bronze"]

-- Candidates come from the shared game-data pack; the name filter runs
-- in the query, and recipe_lookup applies Lich's exact-name preference.
local candidates = {}
local continuation = nil
repeat
  local page, why = dr.game_data.find_recipes({
    types = { "blacksmithing", "weaponsmithing", "armorsmithing" },
    name_contains = args.item_name,
    limit = 100,
    continuation = continuation,
  })
  if not page then
    error("smith: recipe data unavailable: " .. tostring(why), 0)
  end
  for _, entry in ipairs(page.recipes) do
    candidates[#candidates + 1] = entry
  end
  continuation = page.continuation
until not continuation
local recipe = crafting.recipe_lookup(candidates, args.item_name)
if not recipe then return { ok = true, status = "no-recipe" } end

local use_private_forge = setting("crafting.use_private_forge", false)
local private_forge = info["private_forge"]
if use_private_forge and not private_forge then
  message("use_private_forge is enabled, but '" .. town
    .. "' has no private forge.")
  error("smith: no private forge in " .. town, 0)
end

if not args.here then crafting.ensure_copper_on_hand(3000) end
if use_private_forge then crafting.ensure_copper_on_hand(50000) end

local parts = {}
for _, part in ipairs(recipe.part or {}) do parts[#parts + 1] = part end
if args.reinforce then parts[#parts + 1] = "leather strip" end

if args.buy and materials_info
    and info["stock-volume"] and recipe.volume
    and info["stock-volume"] < recipe.volume then
  message("You cannot buy an ingot large enough to craft this item.")
  error("smith: ingot too small to buy for " .. recipe.name, 0)
end

if not args.here and #parts > 0 then
  support.empty_hands()
  crafting.order_parts(parts, 1, belt)
end

if args.buy and materials_info then
  crafting.order_item(info["stock-room"], materials_info["stock-number"])
  crafting.stow_crafting_item("ingot", belt)
  support.empty_hands()
end

-- smith.lic's own rental check parses "[It will expire ...]" and renews
-- via "mark prominent notice" when under 15 minutes.
local function check_and_renew_forge_rental()
  message("Checking forge rental status...")
  local result = support.command("read notice", {
    "\\[It will expire ([^\\]]+)\\.\\]",
    "(?i)could not find",
  })
  if result.reason ~= "match" or result.pattern_index ~= 1 then
    message("Could not determine rental expiration.")
    return
  end
  local minutes = crafting.rental_minutes_remaining(
    tostring(result.captures and result.captures[2] or ""))
  if minutes == nil then
    message("Error parsing expiration time.")
    return
  end
  if minutes < 15 then
    message("Forge rental expires in " .. minutes .. " minutes -- renewing...")
    local renewed = support.command("mark prominent notice", {
      "(?i)You reach to make your mark|has been extended"
        .. "|You've got more time",
      "(?i)don't have enough|insufficient",
      "(?i)could not find",
    })
    if renewed.reason == "match" and renewed.pattern_index == 1 then
      message("Forge rental renewed successfully.")
    elseif renewed.reason == "match" and renewed.pattern_index == 2 then
      message("Insufficient funds to renew forge rental!")
    elseif renewed.reason == "match" and renewed.pattern_index == 3 then
      message("Could not find notice to mark!")
    else
      message("Forge rental renewal status unclear -- check manually.")
    end
  else
    message("Forge rental has " .. minutes
      .. " minutes remaining -- no renewal needed.")
  end
end

if use_private_forge and not args.here then
  support.walk(private_forge, "private forge")
  -- Rental notice only for characters who rent a workroom (user flag
  -- 2026-09-13).
  if support.setting("crafting.forge_rental", false) == true then
    check_and_renew_forge_rental()
  end
elseif use_private_forge and args.here then
  message("Using 'here' -- skipping private forge walk and rental check.")
elseif not args.here then
  if not crafting.find_anvil() then
    error("smith: could not reach a clean, available anvil", 0)
  end
end

crafting.check_consumables("oil", info["finisher-room"],
  info["finisher-number"], belt)
dr.buffs.run_for("smith")

local forge_argv = { recipe.type, tostring(recipe.chapter), recipe.name,
                     args.material, recipe.noun }
if args.here then forge_argv[#forge_argv + 1] = "skip" end
-- Everything up to here is set-up and stays interruptible. From the forge
-- run onward the metal is committed, and the stamp and the enhancements
-- belong to the same piece, so a graceful stop may not cut between them
-- (the caller bundles immediately after this returns).
without_graceful_break(function()
  -- context.record (from workorders) rides through to forge, which
  -- writes the crafting record at the first pound.
  local forge_result = dr.activities.run(
    "forge", { argv = forge_argv, from_smith = true, record = context.record })
  if type(forge_result) == "table" and forge_result.ok == false then
    error("smith: forge did not complete successfully", 0)
  end

  if args.stamp then
    crafting.get_crafting_item("stamp", belt)
    support.command("mark my " .. recipe.noun .. " with my stamp", {
      "carefully hammer the stamp", "already a maker's mark",
      "You cannot figure out how to do that", "too badly damaged",
    })
    crafting.stow_crafting_item("stamp", belt)
  end

  for _, enhancement in ipairs({ "temper", "hone", "balance", "lighten",
                                 "reinforce" }) do
    if args[enhancement] then
      local argv = { enhancement, recipe.noun }
      if args.here then argv[#argv + 1] = "skip" end
      dr.activities.run("forge", { argv = argv, from_smith = true })
    end
  end
end)

if args.buy and materials_info and materials_info["stock-volume"]
    and recipe.volume and materials_info["stock-volume"] > recipe.volume then
  dr.items.dispose_trash(materials_info["stock-name"] .. " ingot")
end
-- smith.lic's dispose_parts is deliberately NOT mirrored: a failed forge
-- errors out above, so every part reaching this line was assembled into
-- the finished item, and the disposal only ever sent a junk "get my
-- hilt" -> "What were you referring to?" (user 2026-09-12). The scrap
-- ingot above is the one genuine leftover.

return { ok = true, status = "complete", item = recipe.name }
