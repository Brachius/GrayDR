-- configprobe: one-shot diagnostic dump of the configuration and
-- char-info paths the combat scripts depend on. Safe: reads only,
-- sends nothing to the game. Type `.configprobe` and paste the output.

local function render(value, depth)
  depth = depth or 0
  if type(value) ~= "table" or depth > 2 then return tostring(value) end
  local parts = {}
  for key, entry in pairs(value) do
    parts[#parts + 1] = tostring(key) .. "=" .. render(entry, depth + 1)
  end
  table.sort(parts)
  return "{" .. table.concat(parts, ", ") .. "}"
end

local function probe(label, key)
  local ok, value, reason = pcall(dr.settings.get, key)
  if not ok then
    dr.log("[configprobe] " .. label .. ": ERROR " .. tostring(value))
    return
  end
  dr.log("[configprobe] " .. label .. ": value=" .. render(value)
         .. " reason=" .. tostring(reason))
end

dr.log("[configprobe] character name: " .. tostring(dr.character()))
probe("safe_room", "safe_room")
probe("gear_sets", "gear_sets")
probe("character block", "character")
probe("hometown", "character.home_town")
probe("hunting_info", "hunting_info")
probe("crafting gear.adjustable_tongs", "gear.adjustable_tongs")
probe("global loot_delay", "loot_delay")
if dr.char_info ~= nil then
  dr.log("[configprobe] char_info: " .. render(dr.char_info()))
else
  dr.log("[configprobe] char_info: MISSING (old engine binary)")
end

-- Equipment chain: shared gear.items read -> item construction -> desc match.
probe("gear (raw)", "gear")
local ok_items, items = pcall(dr.equipment.items)
if ok_items then
  dr.log("[configprobe] equipment.items count: " .. tostring(#items))
else
  dr.log("[configprobe] equipment.items ERROR: " .. tostring(items))
end
local ok_match, item = pcall(dr.equipment.item_by_desc, "damaris sling")
if ok_match then
  dr.log("[configprobe] item_by_desc('damaris sling'): "
         .. (item and (tostring(item.adjective) .. "/" .. tostring(item.name))
             or "nil"))
else
  dr.log("[configprobe] item_by_desc ERROR: " .. tostring(item))
end
