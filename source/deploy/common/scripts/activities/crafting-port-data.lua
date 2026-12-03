local M = {}

local support = dr.activity_support
local crafting = dr.crafting

function M.setting(id, default) return support.setting(id, default) end
function M.message(text) dr.log(text) end

function M.load()
  local path = dr.paths.scripts .. "/activities/crafting-port-data.lua"
  return assert(loadfile(path, "t"))()
end

function M.argv()
  return type(script_args) == "table" and script_args or {}
end

function M.belt()
  return crafting.belt()
end

-- The Gear tool of this craft whose name holds `fragment` ("saw" ->
-- "serrated saw"); the fragment itself when the Gear page has none.
function M.tool_name(fragment, discipline)
  for _, tool in ipairs(crafting.tools(discipline)) do
    if string.find(string.lower(tostring(tool)),
                   string.lower(tostring(fragment)), 1, true) then
      return tostring(tool)
    end
  end
  return fragment
end

function M.swap_tool(fragment, belt, discipline, skip)
  local tool = M.tool_name(fragment, discipline)
  if crafting.in_hands(tool) then return tool end
  crafting.stow_crafting_item(crafting.right_hand(), belt)
  if not crafting.get_crafting_item(tool, belt, skip == true) then return nil end
  return tool
end

function M.check_left(item, cleanup)
  if crafting.in_left_hand(item) then return true end
  if crafting.in_right_hand(item) then
    support.command("swap", { "^You move", "^You have nothing" })
    return crafting.in_left_hand(item)
  end
  M.message("***Please hold the item or material you wish to work on.***")
  if cleanup then cleanup() end
  return false
end

function M.stow_hands(belt)
  local right = crafting.right_hand()
  if right then crafting.stow_crafting_item(right, belt) end
  local left = crafting.left_hand()
  if left then crafting.stow_crafting_item(left, belt) end
end

function M.watch(name)
  local value = dr.watch.get(name)
  if value == true then return { reason = "match", captures = {} } end
  if value == false then return nil end
  if value == nil or value.reason == "pending" then return nil end
  if value.reason == "match" then return value end
  error(name .. " watch failed: " .. tostring(value.reason), 0)
end

function M.capture_words(value, separator)
  local words = {}
  for index = 2, #(value.captures or {}) do
    local capture = value.captures[index]
    if capture and capture ~= false and tostring(capture) ~= "" then
      words[#words + 1] = tostring(capture)
    end
  end
  return table.concat(words, separator or " ")
end

function M.training_spells()
  local spells = M.setting("crafting.training_spells", {})
  return type(spells) == "table" and next(spells) ~= nil
end

function M.cleanup(kind)
  if not M.training_spells() then return end
  if kind == "tinker" then
    support.command("prepare symbiosis", {
      "^You recall the exact details of the", "^But you've already prepared",
      "^Please don't do that here",
    })
    support.command("release symbiosis", {
      "^You release", "^But you haven't prepared",
    })
  end
  -- Sends "release spell" only when the game state shows one prepared
  -- (junk-command audit 2026-09-27).
  dr.spells.release_prepared()
  if dr.spells.harnessing_enabled() then
    support.command("release mana", {
      "^You release all", "^You aren't harnessing any mana",
    })
  end
  if kind == "carve" or kind == "remedy" then
    support.command("release symb", {
      "^But you haven't", "^You release", "^Repeat this command",
    })
  end
end

function M.finish(mode, noun, logbook, belt)
  if mode == "log" then
    crafting.logbook_item(logbook, noun, crafting.bag())
  elseif mode == "stow" then
    crafting.stow_crafting_item(noun, belt)
  elseif mode == "trash" then
    dr.items.dispose_trash(noun)
  else
    M.message(noun .. " complete!")
  end
end

return M
