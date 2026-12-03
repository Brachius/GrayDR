-- Native activity port of spin.lic.  Converts purchased fibers into one
-- thread item at a tailoring-society spinning wheel.

local context = ... or {}
local support = dr.activity_support
local crafting = dr.crafting

local MATERIALS = {
  silk   = { index=1, cost=187, count=14 },
  cotton = { index=2, cost=185, count=8 },
  linen  = { index=3, cost=167, count=8 },
  wool   = { index=4, cost=133, count=8 },
  burlap = { index=5, cost=201, count=4 },
}

local WEIGHTS = {
  fine=true, thin=true, average=true, thick=true,
  heavy=true, yarn=true,
}

local function usage()
  error("usage: spin <silk|cotton|linen|wool|burlap> "
        .. "[fine|thin|average|thick|heavy|yarn]", 0)
end

local function held_item()
  return crafting.right_hand() or crafting.left_hand()
end

local argv = support.argv(context)
if #argv < 1 or #argv > 2 then usage() end
local material = string.lower(tostring(argv[1] or ""))
local weight = string.lower(tostring(argv[2] or "heavy"))
local material_info = MATERIALS[material]
if not material_info or not WEIGHTS[weight] then usage() end

local town_info = crafting.town_info("tailoring")
if not town_info then
  error("spin: no tailoring facts for " .. crafting.town(), 0)
end
local bag = crafting.bag()

-- Lich ignores the helper's boolean result here and lets the later purchase
-- or material command expose a shortage, so the native port does the same.
crafting.ensure_copper_on_hand(material_info.cost * material_info.count)

local belt = crafting.belt()
crafting.register_graceful_restore({
  belt = belt,
  resume_hint = "spin interrupted: fibers may remain on the spinning "
    .. "wheel or on the floor here — check the room before leaving",
})
local excess_stowed = false
for index = 1, material_info.count do
  crafting.order_item(town_info["stock-room"], material_info.index)
  if index == 1 and material == "silk" then
    support.command("mark my fibers at 10", { "mark it for cutting" })
    crafting.get_crafting_item("scissors", belt)
    -- The game now stows the remainder itself ("...and place the excess
    -- in your backpack", Jang 2026-09-13); only when it does not is the
    -- remainder still in the other hand for Lich's drop/get shuffle.
    local cut = support.command("cut my fibers with my scissors", {
      "You carefully cut off.*place the excess in",
      "You carefully cut off",
    })
    excess_stowed = cut.reason == "match" and cut.pattern_index == 1
    if not crafting.stow_crafting_item("scissors", belt) then
      -- Exact Ruby state transition.  spin.lic does not consult @bag again
      -- after the Silk scissors branch, but it still rewrites the reference.
      bag = "other " .. bag
    end
    if not excess_stowed then
      -- Lich's hand shuffle so "my fibers" is the cut piece. These two
      -- narrow Ruby bput matchers timed out in the 2026-08-25 commandtap
      -- capture even though both commands landed; their results are
      -- deliberately ignored by spin.lic.
      support.command("drop my other fibers", { "You drop some" })
      support.command("get my fibers",
                      { "You pick up the fibers lying at your feet" })
    end
  else
    support.command("combine my fiber")
  end
end

while not crafting.find_wheel() do
  support.command("go door")
  dr.wait_ms(30000)
end

support.command("put fiber on wheel")
support.command("adjust wheel to " .. weight)
dr.wait_ms(1000)

while not held_item() do
  dr.items.waitrt()
  local result = support.command("spin wheel", {
    "shade",
    "twist\\b",
    "bunch",
    "slide",
    "roundtime",
    "Individual strands of the fiber begin twisting",
  })
  local next_command = nil
  if result.reason == "match" and result.pattern_index == 1 then
    next_command = "clean wheel"
  elseif result.reason == "match"
      and (result.pattern_index == 2 or result.pattern_index == 6) then
    next_command = "turn wheel"
  elseif result.reason == "match"
      and (result.pattern_index == 3 or result.pattern_index == 4) then
    next_command = "push wheel"
  end
  dr.wait_ms(1000)
  dr.items.waitrt()
  if next_command then
    -- Wait for the correction's OWN reply and roundtime before the next
    -- spin. Fire-and-forget completed on the next prompt, which a stray
    -- experience update supplied early; the following SPIN then claimed
    -- the correction's Roundtime line, drew a "...wait" rebuff, and the
    -- engine's rebuff retry doubled the spin (Brachius 2026-09-13).
    support.command(next_command, {
      "You push the bundle of fiber back atop your wheel",
      "Using both hands you begin turning the thread's strands",
      "Wetting your fingers, you run them over the fibers",
      "(?i)Roundtime",
    })
    dr.items.waitrt()
  end
end

local thread = held_item()
support.command("stow my " .. tostring(thread or ""))

-- Lich's drop threw the cut's remainder away; the game now stows it in
-- the bag instead (2026-09-13), so take it back out and drop it once
-- every bundle is spun — the only fibers left anywhere are that excess.
if excess_stowed then
  local from_bag = bag ~= "" and (" from my " .. bag) or ""
  local got = support.command("get my fibers" .. from_bag, {
    "(?i)^You get|(?i)^You remove|(?i)^You pick up",
    "(?i)What were you referring to|(?i)I could not find|(?i)referring to",
  })
  if got.reason == "match" and got.pattern_index == 1 then
    support.command("drop my fibers", { "(?i)^You drop" })
  end
end
return { ok=true, status="complete", material=material,
         weight=weight, thread=thread }
