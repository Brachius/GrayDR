-- Native activity port of weave-cloth.lic.  Loads two thread items onto a
-- tailoring-society loom and works them into one cloth item.

local support = dr.activity_support
local crafting = dr.crafting

local function held_item()
  return crafting.right_hand() or crafting.left_hand()
end

crafting.register_graceful_restore({
  resume_hint = "weave-cloth interrupted: thread may remain on the loom "
    .. "or on the floor here — the next weave-cloth run clears the loom",
})

crafting.find_loom_room(nil)

local loom = support.command("look on loom", {
  "loom is loaded with some \\w+ thread\\.$",
  "loom is loaded with some \\w+ thread and some \\w+ thread\\.$",
  "loom is not loaded",
})
if loom.reason == "match"
    and (loom.pattern_index == 1 or loom.pattern_index == 2) then
  while true do
    local pulled = support.command("pull loom", {
      "You pull some (\\w+) thread off from",
      "You see nothing to pull",
    })
    if pulled.reason ~= "match" or pulled.pattern_index ~= 1 then break end
    local material = pulled.captures and pulled.captures[2]
    if not material or material == false then break end
    -- weave-cloth.lic ignores the DROP result and continues clearing.
    support.command("drop my " .. tostring(material) .. " thread",
                    { "You drop" })
  end
end

for _ = 1, 2 do
  support.command("get my thread")
  support.command("put my thread on loom")
  if held_item() then support.command("drop thread") end
end

local command = "weave loom"
while held_item() do dr.wait_ms(500) end

while not held_item() do
  dr.items.waitrt()
  local result = support.command(command, {
    "dust and debris",
    "unravel",
    "bunch",
    "needs pushing together",
    "need pushing together",
    "roundtime",
  })
  if result.reason == "match" and result.pattern_index == 1 then
    command = "clean loom"
  elseif result.reason == "match" and result.pattern_index == 3 then
    command = "turn loom"
  elseif result.reason == "match"
      and (result.pattern_index == 2
           or result.pattern_index == 4
           or result.pattern_index == 5) then
    command = "push loom"
  else
    command = "weave loom"
  end
  dr.wait_ms(1000)
  dr.items.waitrt()
end

local cloth = held_item()
support.command("stow my cloth")
return { ok=true, status="complete", cloth=cloth }
