-- lichroom: translate GrayDR room uids <-> Lich map numbers (user
-- 2026-09-16). The table comes from the offline conversion
-- `engine_lab_tool.rb lich-rooms` (scripts/data/lich-rooms.lua, built from
-- the newest Lich map corpus); GrayDR itself never opens a Lich file, and
-- the table is read only when this command runs, never at startup.
--
--   .lichroom                -> this room
--   .lichroom <uid>          -> Lich number(s) for that uid
--   .lichroom lich <number>  -> uid(s) that Lich room carries
--   .lichroom <number> lich  -> same

local arguments = type(script_args) == "table" and script_args or {}

local function say(text) dr.log("[lichroom] " .. text) end

local function load_table()
  local path = tostring(dr.paths and dr.paths.scripts or ".") .. "/data/lich-rooms.lua"
  local ok, rooms = pcall(dofile, path)
  if not ok or type(rooms) ~= "table" then
    error("lichroom: the uid table is missing or unreadable (" .. path
      .. "). Build it with: engine_lab_tool.rb lich-rooms", 0)
  end
  return rooms
end

local function as_list(value)
  if type(value) == "table" then return value end
  return { value }
end

local function join(list)
  local parts = {}
  for _, entry in ipairs(list) do parts[#parts + 1] = tostring(entry) end
  return table.concat(parts, ", ")
end

local function lich_for_uid(rooms, uid)
  local hit = rooms[uid]
  if hit == nil then
    say("uid " .. uid .. ": no Lich room carries this uid")
    return
  end
  say("uid " .. uid .. " -> Lich room " .. join(as_list(hit)))
end

local function uids_for_lich(rooms, number)
  local uids = {}
  for uid, value in pairs(rooms) do
    for _, id in ipairs(as_list(value)) do
      if id == number then uids[#uids + 1] = uid end
    end
  end
  table.sort(uids)
  if #uids == 0 then
    say("Lich room " .. number .. ": no uid recorded (unmapped or instanced)")
    return
  end
  say("Lich room " .. number .. " -> uid " .. join(uids))
end

local want_lich = false
local numbers = {}
for _, argument in ipairs(arguments) do
  local word = string.lower(tostring(argument))
  if word == "lich" or word == "l" then
    want_lich = true
  else
    local number = tonumber(word)
    if number == nil then
      error("lichroom: usage: .lichroom [<uid>] | .lichroom lich <number>", 0)
    end
    numbers[#numbers + 1] = math.floor(number)
  end
end

if #numbers == 0 then
  if want_lich then
    error("lichroom: usage: .lichroom lich <number>", 0)
  end
  local here = tonumber((dr.field("room") or {}).number)
  if here == nil then
    error("lichroom: the current room has no uid yet", 0)
  end
  numbers[1] = here
end

local rooms = load_table()
for _, number in ipairs(numbers) do
  if want_lich then uids_for_lich(rooms, number) else lich_for_uid(rooms, number) end
end
