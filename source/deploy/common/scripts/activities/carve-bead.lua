-- Native carve-bead.lic behavior as an in-process GrayDR activity.

local context = ... or {}
local support = dr.activity_support
local data = assert(loadfile(dr.paths.scripts
  .. "/activities/theurgy-data.lua", "t"))()
local config, config_error = data.configuration()
if not config then
  return { ok=false, status=config_error or "not_configured",
    error="carve-bead has no projected or ported character configuration" }
end

local debug = support.has_arg(context, "debug")
  or config.carve_bead.debug == true
local use_primer = support.has_arg(context, "primer")
  or config.carve_bead.primer == true
local aspect = nil
for _, arg in ipairs(support.argv(context)) do
  local lower = string.lower(tostring(arg))
  if lower ~= "debug" and lower ~= "primer" and lower ~= "help" then
    aspect = tostring(arg)
  end
end
aspect = aspect or config.immortal_aspect
local knife_adjective = tostring(config.carve_bead.knife_adjective or "carving")

if support.has_arg(context, "help") then
  dr.log("carve-bead: carves a prayer bead; args: debug, primer, <aspect>")
  return { ok=true, status="help" }
end
if not aspect or aspect == "" then
  return { ok=false, status="not_configured",
    error="carve-bead requires immortal_aspect or an aspect argument" }
end

local function get_from(item, container)
  local result = support.command("get my " .. item .. " from my " .. container, {
    "(?i)^You get|already holding", "(?i)That is closed",
    "(?i)What were you referring to|I could not find",
  })
  if result.reason == "match" and result.pattern_index == 2 then
    error("FATAL: " .. container .. " is closed; could not get " .. item .. ". " .. "(Brachius 2026-09-20: scripts never open containers to recover; a closed container is a hard stop so the closer gets found)", 0)
  end
  return result.reason == "match" and result.pattern_index == 1
end

local function put_in(item, container)
  local result = support.command("put my " .. item .. " in my " .. container, {
    "(?i)^You put", "(?i)That is closed", "(?i)What were|There is no room",
  })
  if result.reason == "match" and result.pattern_index == 2 then
    error("FATAL: " .. container .. " is closed; could not put " .. item .. " away. " .. "(Brachius 2026-09-20: scripts never open containers to recover; a closed container is a hard stop so the closer gets found)", 0)
  end
  return result.reason == "match" and result.pattern_index == 1
end

local function list_contains_tool(items, item)
  local wanted = string.lower(tostring(item or ""))
  for _, configured in ipairs(items or {}) do
    local candidate = string.lower(tostring(configured))
    if string.find(candidate, wanted, 1, true)
        or string.find(wanted, candidate, 1, true) then return true end
  end
  return false
end

-- A tool tied to a belt on the Gear page is untied from and tied back to
-- that belt (Brachius 2026-10-04: the Gear page is the only tool list).
local function belt_of(item)
  return dr.crafting.belt_for_tool(item)
end

local function heal_belt_wounds()
  local room = tonumber((dr.field("room") or {}).number)
  if not dr.activities.exists("safe-room") then
    error("wounds prevent use of the crafting belt and safe-room is unavailable", 0)
  end
  local healed = dr.activities.run("safe-room", {
    coordinator="carve-bead", argv={ "force" }, arguments="force",
  })
  if type(healed) == "table" and healed.ok == false then
    error("safe-room could not heal crafting-belt wounds: "
      .. tostring(healed.error or healed.status), 0)
  end
  if room and room > 0 then support.walk(room, "the bead-carving room") end
end

local function get_crafting_item(item)
  local crafting_belt = belt_of(item)
  if crafting_belt then
    local untied = support.command("untie my " .. item .. " from my "
      .. crafting_belt, {
        "(?i)^You (?:remove|untie)|^You are already",
        "(?i)^Untie what|What were|I could not find",
        "(?i)^Your wounds hinder your ability to do that",
      })
    if untied.reason == "match" and untied.pattern_index == 1 then return true end
    if untied.reason == "match" and untied.pattern_index == 3 then
      heal_belt_wounds()
      return get_crafting_item(item)
    end
  end
  if list_contains_tool(config.crafting_items_in_container, item) then
    return get_from(item, config.crafting_container)
  end
  local got = support.command("get my " .. item, {
    "(?i)^You get|already holding", "(?i)What were|I could not find",
  })
  return got.reason == "match" and got.pattern_index == 1
end

local function stow_crafting_item(item)
  local crafting_belt = belt_of(item)
  if crafting_belt then
    local tied = support.command("tie my " .. item .. " to my "
      .. crafting_belt, {
        "(?i)You tie|you attach|already tied",
        "(?i)What were|cannot tie",
        "(?i)Your wounds hinder",
      })
    if tied.reason == "match" and tied.pattern_index == 1 then return true end
    heal_belt_wounds()
    return stow_crafting_item(item)
  end
  return put_in(item, config.crafting_container)
end

local function holy_water()
  if config.water_holder == "" then return false end
  if not get_from(config.water_holder, config.supply_container) then return false end
  local looked = dr.commands.read("look in my " .. config.water_holder,
    "(?i)^In the .+ you see|^There is nothing in there", {
      failure = "(?i)I could not find what you were referring to|What were you referring to",
    })
  local present = dr.match("(?i)holy water", table.concat(looked.lines or {}, " "))
  put_in(config.water_holder, config.supply_container)
  return present
end

local function read_primer()
  local primer = aspect .. " primer"
  if not get_from(primer, config.supply_container) then
    error("unable to get " .. primer, 0)
  end
  support.command("open my primer", {
    "(?i)You open the cover of|primer is already open" })
  while true do
    local studied = support.command("study my primer", {
      "(?i)Roundtime:|already studied this page",
      "(?i)start on the first page",
      "(?i)too recently been studying how to carve a",
    })
    if studied.reason ~= "match" then error("primer study failed", 0) end
    if studied.pattern_index == 2 then
      support.command("close my primer", { ".*" })
      support.command("open my primer", {
        "(?i)You open the cover of|primer is already open" })
    elseif studied.pattern_index == 3 then
      put_in(primer, config.supply_container)
      return false, "primer_cooldown"
    else
      local turned = support.command("turn my primer", {
        "(?i)You flip forward a page", "(?i)You flip to the end of your primer",
      })
      if turned.reason ~= "match" then error("primer page turn failed", 0) end
      if turned.pattern_index == 2 then break end
    end
  end
  put_in(primer, config.supply_container)
  return true
end

local function make_block()
  if not holy_water() then return false, "no_holy_water" end
  local room = config.town.limb_foraging and config.town.limb_foraging.id
  if not room then return false, "no_limb_room" end
  support.walk(room, "the limb-foraging room")
  local prepared, why = dr.spells.prepare_only({ name="Bless", abbrev="bless",
    mana=1 }, {})
  if not prepared then return false, tostring(why) end
  local forage = support.command("forage limb", {
    "(?i)Roundtime|You find", "(?i)foraging efforts would be futile|come up empty",
  })
  if forage.reason ~= "match" or forage.pattern_index ~= 1 then
    return false, "forage_failed"
  end
  dr.wait_roundtime()
  if not get_from(config.water_holder, config.supply_container) then
    return false, "water_holder_missing"
  end
  support.expect("sprinkle " .. config.water_holder .. " on my limb",
    { "(?i)You sprinkle" }, "sprinkling the limb")
  put_in(config.water_holder, config.supply_container)
  dr.wait_ms(1000)
  local casted, cast_why = dr.spells.cast_prepared({ name="Bless",
    cast="cast my limb" }, {})
  if not casted then return false, tostring(cast_why) end
  local knife = knife_adjective .. " knife"
  if not get_crafting_item(knife) then return false, "knife_missing" end
  while dr.items.held("limb", 0) do
    local carved = support.command("carve my limb with my knife", {
      "(?i)You begin to hack|With fluid strokes|continue to whittle|narrowing the connection|final deep cut",
    })
    if carved.reason ~= "match" then error("limb carving failed", 0) end
    dr.wait_roundtime()
  end
  stow_crafting_item(knife)
  return true
end

local function shape_bead()
  if not get_crafting_item("shaper") then return false, "shaper_missing" end
  while dr.items.held("block", 0) do
    local shaped = support.command("shape my block to " .. aspect, {
      "(?i)block suddenly cracks and breaks", "(?i)Roundtime",
    })
    if shaped.reason ~= "match" then error("bead shaping failed", 0) end
    dr.wait_roundtime()
  end
  stow_crafting_item("shaper")
  return true
end

local ok, outcome = pcall(function()
  local hands = dr.hands()
  local held_block = (not hands.right.empty
    and dr.match("(?i)block", tostring(hands.right.text or "")))
    or (not hands.left.empty
      and dr.match("(?i)block", tostring(hands.left.text or "")))
  if held_block and not hands.left.empty
      and dr.match("(?i)block", tostring(hands.left.text or "")) then
    support.command("swap", { "(?i)You move a" })
  end
  if held_block then
    hands = dr.hands()
    if not hands.left.empty then dr.activity_support.command("stow left") end
  else
    support.empty_hands()
  end
  if debug then
    dr.log("[carve-bead] aspect=" .. aspect .. " primer="
      .. tostring(use_primer) .. " knife=" .. knife_adjective)
  end
  if use_primer then
    local read, why = read_primer()
    if not read then return { ok=true, status=why } end
  end
  if not held_block then
    local made, why = make_block()
    if not made then return { ok=false, status="failed", error=why } end
  end
  local shaped, why = shape_bead()
  if not shaped then return { ok=false, status="failed", error=why } end
  return { ok=true, status="complete", aspect=aspect }
end)
if ok then return outcome end
if support.graceful_stop_error and support.graceful_stop_error(outcome) then
  -- Graceful kill: tie the knife/shaper back with this file's own belt
  -- routines (private config keys the shared crafting helper does not
  -- know), then re-raise the marker so the coordinator halts as a
  -- graceful stop instead of logging a spurious failure.
  dr.items.waitrt()
  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    local text = string.lower(tostring(hands[side].text or ""))
    if not hands[side].empty then
      if text:find("knife", 1, true) then
        stow_crafting_item(knife_adjective ~= "" and
          (knife_adjective .. " knife") or "knife")
      elseif text:find("shaper", 1, true) then
        stow_crafting_item("shaper")
      end
    end
  end
  error(outcome, 0)
end
return { ok=false, status="failed", error=tostring(outcome) }
