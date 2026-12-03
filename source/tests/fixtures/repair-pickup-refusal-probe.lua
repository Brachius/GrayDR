-- Jang 2026-10-15: "give my ticket to ylono" was answered first by another
-- player's line, "Chelseah murmurs something under her breath you cannot
-- quite hear ...", which the unanchored "You cannot" refusal matched; the
-- pickup stopped fatally although Ylono then handed back the mallet. The
-- fake dr.command feeds the given game lines, in arrival order, through the
-- script's own patterns, as a line-scoped wait does.
local game_lines = {}
local commands = {}
dr.command = function(command, patterns)
  commands[#commands + 1] = command
  local lines = { "You get a Ylono ticket from inside your backpack." }
  if dr.match("(?i)^give my ticket", command) then lines = game_lines end
  for _, line in ipairs(lines) do
    for index, pattern in ipairs(patterns or {}) do
      if pattern ~= "" and dr.match(pattern, line) then
        return { reason = "match", pattern_index = index, match = line }
      end
    end
  end
  return { reason = "timeout" }
end

local tickets, returned = 0, nil
dr.items.waitrt = function() end
dr.items.hands_empty = function() return true end
dr.items.held = function(noun)
  if noun == "ticket" and tickets > 0 then
    tickets = tickets - 1
    return { id = "1", text = "Ylono ticket" }
  end
  return nil
end
dr.items.restore = function() returned = nil; return true end
dr.hands = function()
  return { right = returned and { empty = false, text = returned, id = "2" }
                   or { empty = true, text = "" },
           left = { empty = true, text = "" } }
end
dr.active_spells = function() return {} end
dr.travel.walk_to = function() return true end
dr.crafting.belt_for_item = function() return nil end
dr.gear.list = function()
  return { items = { { noun = "mallet", adjective = "glaes",
                       category = "weapon",
                       description = "giant glaes mallet" } } }
end
dr.gear.rules = function()
  return { parry_device_nouns = {}, no_damage_categories = {} }
end
dr.wait_ms = function() end

local function pickup(lines, hands_back)
  game_lines, tickets, commands = lines, 1, {}
  returned = nil
  if hands_back then
    -- Ylono's hand-back puts the mallet in hand once the give is answered.
    local real = dr.command
    dr.command = function(command, patterns)
      local result = real(command, patterns)
      if dr.match("(?i)^give my ticket", command) then
        returned = hands_back
      end
      return result
    end
    local ok, value = pcall(dr.activities.run, "repair-pickup", {})
    dr.command = real
    return ok, value
  end
  return pcall(dr.activities.run, "repair-pickup", {})
end

-- The incident: another player's "you cannot" line, then Ylono's hand-back.
local ok, value = pickup({
  "Chelseah murmurs something under her breath you cannot quite hear, "
    .. "and seems to gain strength from it.",
  "You hand Ylono your ticket and are handed back a giant glaes mallet.",
}, "giant glaes mallet")
assert(ok, "pickup stopped on another player's line: " .. tostring(value))
assert(value.status == "complete")

-- Every refusal Brachius saw live is a fatal stop, even after another
-- player's line arrives first.
for _, refusal in ipairs({
    "What is it you're trying to give?",
    "What were you referring to?",
    "Ylono frowns and says, \"I don't repair those here.\"",
    "Ylono shrugs and says, \"I will not repair something that isn't broken.\"",
}) do
  ok, value = pickup({
    "Nahoko gets a steel two-handed sword from inside her duffel bag.",
    refusal,
  })
  assert(not ok, "refusal did not stop the pickup: " .. refusal)
  assert(dr.match("Ylono did not accept the ticket", tostring(value)),
         "wrong stop for " .. refusal .. ": " .. tostring(value))
end

-- Another player saying a refusal's words never matches.
ok, value = pickup({
  "Nahoko says, \"What is it you're trying to give?\"",
  "You hand Ylono your ticket and are handed back a giant glaes mallet.",
}, "giant glaes mallet")
assert(ok, "another player's speech stopped the pickup: " .. tostring(value))
