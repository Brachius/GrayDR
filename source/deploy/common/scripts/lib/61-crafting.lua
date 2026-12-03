-- dr.crafting -- behavioral port of Lich's DRCC (common-crafting.rb) and the
-- DRCA crafting magic routine, scoped to what the crafting activities use.
-- Town facts live in lib/44-crafting-data.lua. This file must load AFTER
-- 57-activity-support (hence 61): it captures dr.activity_support at
-- load time (load-order crash live-hit 2026-08-18). (converted offline from
-- base-crafting.yaml; GAME room numbers only).
--
-- Configuration (engine.yaml, manifest in activities/sew.manifest.yaml):
--   crafting.crafting_container        bag holding tools/materials
--   crafting.crafting_items_in_container  items fetched "from my <bag>"
--   (tools and tool belts: the Gear page; dr.crafting.tools / .belt)
--   crafting.force_crafting_town       override town for crafting facts
--   crafting.mark_crafted_goods        stamp finished goods
--   crafting.cube_armor_piece          worn Khazar's cube piece or absent
--   crafting.master_crafting_book      master book noun or absent
--   crafting.training_spells           map Skill -> spell def (unregistered,
--                                      read straight from engine.yaml)
--   crafting.training_spells_mana_threshold   skip magic at/below this mana
--   crafting.training_spells_enable_sorcery / _enable_sorcery_forging
--   crafting.use_harness_when_arcana_locked

dr.crafting = dr.crafting or {}

local support = dr.activity_support
local data = dr_crafting_data

local function setting(id, default)
  return support.setting(id, default)
end

-- Lich: settings.force_crafting_town || settings.hometown
function dr.crafting.town()
  local forced = tostring(setting("crafting.force_crafting_town", "") or "")
  if forced ~= "" then return forced end
  return tostring(setting("character.home_town", "") or "")
end

function dr.crafting.town_info(discipline)
  local towns = data[discipline]
  if type(towns) ~= "table" then return nil end
  return towns[dr.crafting.town()]
end

function dr.crafting.bag()
  return tostring(setting("crafting.crafting_container", "") or "")
end

function dr.crafting.bag_items()
  local items = setting("crafting.crafting_items_in_container", nil)
  if type(items) ~= "table" then return {} end
  return items
end

local function right_hand() return dr.hands().right end
local function left_hand() return dr.hands().left end

-- DRC.fix_dr_bullshit (common.rb): game commands accept one adjective +
-- one noun, so any hand name longer than two words collapses to its
-- first and last words ("jagged wood shaper" -> "jagged shaper").
-- "ball and chain" drops " and chain" first, exactly like Lich.
local function split_words(text)
  local words = {}
  local start = 1
  local length = #text
  while start <= length do
    local space = string.find(text, " ", start, true)
    local word
    if space then
      word = string.sub(text, start, space - 1)
      start = space + 1
    else
      word = string.sub(text, start)
      start = length + 1
    end
    if word ~= "" then words[#words + 1] = word end
  end
  return words
end

local function fix_dr_bullshit(text)
  text = tostring(text)
  local words = split_words(text)
  if #words <= 2 then return text end
  if string.find(text, "ball and chain", 1, true) then
    local at = string.find(text, " and chain", 1, true)
    text = string.sub(text, 1, at - 1) .. string.sub(text, at + 10)
    words = split_words(text)
    if #words <= 2 then return text end
  end
  return words[1] .. " " .. words[#words]
end

-- DRC.right_hand / DRC.left_hand: the fixed display name, nil when empty.
-- EVERY item reference pasted into a game command must come from these
-- (or a caller-supplied plain tool name), never from raw hand text.
function dr.crafting.right_hand()
  local hand = right_hand()
  if hand.empty then return nil end
  return fix_dr_bullshit(hand.text ~= "" and hand.text or hand.noun)
end

function dr.crafting.left_hand()
  local hand = left_hand()
  if hand.empty then return nil end
  return fix_dr_bullshit(hand.text ~= "" and hand.text or hand.noun)
end

-- DRCI.in_hand? via DRC::Item#short_regex: a one-word name matches
-- \bname; a longer name matches \bfirst.*\blast, so the shortened
-- "pair pliers" finds the hand's "pair of pliers". The old literal
-- substring test failed on every tool with a middle word (forge:
-- "Failed to get pair pliers" after a successful get, 2026-09-12).
local PLAIN_CHARACTERS =
  "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 "
local function regex_escape(text)
  local out = {}
  for index = 1, #text do
    local character = string.sub(text, index, index)
    if string.find(PLAIN_CHARACTERS, character, 1, true) then
      out[#out + 1] = character
    else
      out[#out + 1] = "\\" .. character
    end
  end
  return table.concat(out)
end

local function hand_has(hand, name)
  if hand.empty then return false end
  local text = tostring(hand.text or "")
  local words = split_words(tostring(name or ""))
  if #words == 0 then return false end
  local pattern
  if #words == 1 then
    pattern = "(?i)\\b" .. regex_escape(words[1])
  else
    pattern = "(?i)\\b" .. regex_escape(words[1]) .. ".*\\b"
      .. regex_escape(words[#words])
  end
  return dr.match(pattern, text) and true or false
end

function dr.crafting.in_hands(name)
  local hands = dr.hands()
  return hand_has(hands.right, name) or hand_has(hands.left, name)
end

function dr.crafting.in_right_hand(name) return hand_has(right_hand(), name) end
function dr.crafting.in_left_hand(name) return hand_has(left_hand(), name) end

---------------------------------------------------------------------------
-- Tools and tool belts come from the Gear page only (Brachius 2026-10-04).
-- A row typed Tool is the tool; its Belt column names the belt it is tied
-- to; the belt's own row gives the two words commands use for the belt.
-- The Crafting page no longer lists tools or belts. Which tools a craft
-- uses is game content: data/crafting-tools.yaml (`disciplines` = fetched
-- on every order, `optional` = fetched for some pieces).
---------------------------------------------------------------------------
local tools_data_cache = nil

local function tools_data()
  if tools_data_cache then return tools_data_cache end
  local scripts = tostring(dr.paths.scripts)
  local candidates = {
    scripts .. "/../../../../../data/crafting-tools.yaml",
    scripts .. "/../../../../../../data/crafting-tools.yaml",
    scripts .. "/../game-data/crafting-tools.yaml",
  }
  if dr.crafting.tools_data_path then
    candidates = { dr.crafting.tools_data_path }
  end
  for _, path in ipairs(candidates) do
    local loaded = dr.yaml.load(path)
    if type(loaded) == "table" and type(loaded.disciplines) == "table" then
      tools_data_cache = loaded
      return loaded
    end
  end
  error("data/crafting-tools.yaml was not found; it says which Gear tools "
        .. "each craft uses", 0)
end

-- Read fresh every time: a Gear save takes effect at the next tool fetch.
local function gear()
  local list, why = dr.gear.list()
  if type(list) ~= "table" then
    error("the Gear page could not be read: " .. tostring(why), 0)
  end
  return list
end

-- "hammer or mallet" -> { "hammer", "mallet" }
local function alternatives(text)
  local parts = {}
  local rest = tostring(text)
  while true do
    local at = string.find(rest, " or ", 1, true)
    if not at then break end
    parts[#parts + 1] = string.sub(rest, 1, at - 1)
    rest = string.sub(rest, at + 4)
  end
  parts[#parts + 1] = rest
  return parts
end

-- Does this Gear row satisfy one line of the data file? The line's last
-- word is the tool's noun; any words before it must be among the row's
-- adjective and description words ("carving knife" is not a "skinning
-- knife"; "polish" is not a "polished slickstone").
local function requirement_matches(requirement, item)
  local noun = string.lower(tostring(item.noun or ""))
  local have = {}
  for _, word in ipairs(split_words(string.lower(
      tostring(item.adjective or "") .. " "
      .. tostring(item.description or "")))) do
    have[word] = true
  end
  for _, option in ipairs(alternatives(requirement)) do
    local need = split_words(string.lower(option))
    if #need > 0 and need[#need] == noun then
      local every = true
      for index = 1, #need - 1 do
        if not have[need[index]] then every = false end
      end
      if every then return true end
    end
  end
  return false
end

-- The names of the Gear tools a work-order discipline uses (blacksmithing,
-- weaponsmithing, tailoring, shaping, carving, tinkering, remedies,
-- artificing, smelting), in Gear order: what the Crafting page's tool
-- lists used to hold. Each name is the row's adjective + noun.
function dr.crafting.tools(discipline)
  local data_file = tools_data()
  local requirements = {}
  for _, section in ipairs({ data_file.disciplines, data_file.optional }) do
    local lines = type(section) == "table" and section[tostring(discipline)]
    for _, requirement in ipairs(type(lines) == "table" and lines or {}) do
      requirements[#requirements + 1] = tostring(requirement)
    end
  end
  local names, seen = {}, {}
  for _, item in ipairs(gear().items or {}) do
    if item.category == "tool" then
      for _, requirement in ipairs(requirements) do
        if requirement_matches(requirement, item) then
          local reference = dr.items.reference(item)
          if reference ~= "" and not seen[reference] then
            seen[reference] = true
            names[#names + 1] = reference
          end
          break
        end
      end
    end
  end
  return names
end

-- The words a command names a Gear belt by: its own row's adjective +
-- noun, or the name as the tool rows give it when the row has neither.
local function belt_reference(name)
  for _, belt in ipairs(gear().belts or {}) do
    if belt.name == name then
      local typed = tostring(belt.reference or "")
      if typed ~= "" then return typed end
    end
  end
  return name
end

-- The tool belts: every Gear tool that is tied to a belt, with the words
-- typed for that belt. nil when no tool is tied to anything. The crafting
-- scripts hand this to get_crafting_item / stow_crafting_item, which look
-- the tool up in it.
function dr.crafting.belt()
  local tied = {}
  for _, item in ipairs(gear().items or {}) do
    local belt = tostring(item.belt or "")
    if item.category == "tool" and belt ~= "" then
      local reference = dr.items.reference(item)
      if reference ~= "" then
        tied[#tied + 1] = { tool = reference, belt = belt_reference(belt) }
      end
    end
  end
  if #tied == 0 then return nil end
  return { tied = tied }
end

-- Lich belt['items'] match: item word-prefix matches name or vice versa.
local function names_match(item, name)
  return (dr.match("(?i)\\b" .. item, name)
          or dr.match("(?i)\\b" .. name, item)) and true or false
end

-- The words for the belt `name` is tied to, or nil when it is not on one.
-- `belt` is dr.crafting.belt()'s table (or a plain { name, items } belt).
local function belt_name_for(belt, name)
  if type(belt) ~= "table" then return nil end
  for _, entry in ipairs(belt.tied or {}) do
    if names_match(entry.tool, name) then return entry.belt end
  end
  for _, item in ipairs(belt.items or {}) do
    if names_match(item, name) then return belt.name end
  end
  return nil
end

-- The belt a tool is tied to, for scripts that tie and untie by hand.
function dr.crafting.belt_for_tool(name)
  return belt_name_for(dr.crafting.belt(), tostring(name or ""))
end

-- The belt a Gear row is tied to (repair drop-off and pickup): the words
-- typed for it, or nil when the row names no belt.
function dr.crafting.belt_for_item(item)
  local belt = type(item) == "table" and tostring(item.belt or "") or ""
  if belt == "" then return nil end
  return belt_reference(belt)
end

-- DRC.wait_for_script_to_complete('safe-room', ['force']) + walk back.
local function heal_and_return()
  local room = dr.field("room") or {}
  local craft_room = tonumber(room.number)
  dr.activities.run("safe-room", { argv = { "force" } })
  if craft_room then support.walk(craft_room, "crafting room") end
end

-- DRCC.get_crafting_item. Returns true when held; false when missing and
-- skip_exit was requested; raises when missing and the caller cannot skip.
function dr.crafting.get_crafting_item(name, belt, skip_exit)
  dr.items.waitrt()
  local bag = dr.crafting.bag()
  local function unavailable(reason)
    dr.log("crafting: Cannot get " .. name .. ": " .. reason)
    if skip_exit then return false end
    error("cannot continue crafting without " .. name .. ": " .. reason, 0)
  end
  local belt_name = belt_name_for(belt, name)
  if belt_name then
    local result = support.command(
      "untie my " .. name .. " from my " .. belt_name, {
        "^You (?:remove|untie)",
        "^You are already",
        "^Untie what",
        "^Your wounds hinder your ability to do that",
        "need a free hand",
      })
    if result.reason == "match"
        and (result.pattern_index == 1 or result.pattern_index == 2) then
      return true
    end
    if result.reason == "match" and result.pattern_index == 4 then
      heal_and_return()
      return dr.crafting.get_crafting_item(name, belt, skip_exit)
    end
    if result.reason == "match" and result.pattern_index == 5 then
      return unavailable("a free hand is required to untie it")
    end
  end
  local command = "get my " .. name
  if support.contains(dr.crafting.bag_items(), name) then
    command = command .. " from my " .. bag
  end
  local result = support.command(command, {
    "^You get|^You pick up",
    "^You are already",
    "^What do you|^What were you",
    "can't quite lift it",
    "^You should untie",
  })
  if result.reason ~= "match" then
    error("get_crafting_item answered nothing for " .. name, 0)
  end
  if result.pattern_index == 3 then
    dr.wait_ms(2000)
    if dr.crafting.in_hands(name) then return true end
    dr.log("crafting: You seem to be missing: " .. name)
    if skip_exit then return false end
    error("cannot continue crafting without " .. name, 0)
  elseif result.pattern_index == 4 then
    return dr.crafting.get_crafting_item(name, belt, skip_exit)
  elseif result.pattern_index == 5 then
    local untie = support.command("untie my " .. name, {
      "^You (?:remove|untie)",
      "^Untie what",
      "^Your wounds hinder your ability to do that",
      "need a free hand",
    })
    if untie.reason ~= "match" then
      return unavailable("the untie command received no recognized response")
    elseif untie.pattern_index == 1 then
      return true
    elseif untie.pattern_index == 3 then
      heal_and_return()
      return dr.crafting.get_crafting_item(name, belt, skip_exit)
    elseif untie.pattern_index == 4 then
      return unavailable("a free hand is required to untie it")
    else
      return unavailable("it could not be found on the configured belt")
    end
  end
  return true
end

-- DRCC.stow_crafting_item.
function dr.crafting.stow_crafting_item(name, belt)
  if not name or name == "" then return true end
  dr.items.waitrt()
  local bag = dr.crafting.bag()
  local belt_name = belt_name_for(belt, name)
  if belt_name then
    -- DRCI.tie_item? success/failure patterns, verbatim from
    -- common-items.rb TIE_ITEM_SUCCESS_PATTERNS / TIE_ITEM_FAILURE_PATTERNS.
    local result = support.command(
      "tie my " .. name .. " to my " .. belt_name, {
        "^You .*tie",
        "^You attach",
        "has already been tied off",
        "Tie it off when it's empty\\?",
        "^There's no more free ties",
        "^Tie what",
        "^You are a little too busy",
        "^You don't seem to be able to move",
        "^You must be holding",
        "^Your wounds hinder your ability to do that",
        "close the fan",
        "doesn't seem to fit",
      })
    if result.reason == "match" and result.pattern_index <= 4 then
      return true
    end
    dr.log("crafting: Failed to tie " .. name .. " to " .. belt_name .. ".")
    heal_and_return()
    return dr.crafting.stow_crafting_item(name, belt)
  end
  local result = support.command("put my " .. name .. " in my " .. bag, {
    "You tuck|You put your|You combine",
    "What were you referring to",
    "is too \\w+ to fit|Weirdly, you can't manage|There's no room",
    "You can't put that there",
  })
  if result.reason == "match" and result.pattern_index == 3 then
    support.command("stow my " .. name)
  elseif result.reason == "match" and result.pattern_index == 4 then
    support.command("put my " .. name .. " in my other " .. bag)
    return false
  end
  return true
end

-- Graceful-kill restoration shared by the crafting activities: on the
-- .gk/.gka unwind put both hands away belt-aware (belt tools are TIED
-- back, never container-stowed — stow_crafting_item owns that routing),
-- drop the activity's watches, release magic, and loudly name the
-- resume command for any work in progress. Register at activity start,
-- once the belt is known. options: belt (table, or function returning
-- one when it changes mid-run), watches (list of names), cleanup
-- (yield-capable magic release, e.g. the port module's), resume_hint.
function dr.crafting.register_graceful_restore(options)
  options = options or {}
  dr.activities.set_restore_handler(function()
    dr.items.waitrt()
    local belt = options.belt
    if type(belt) == "function" then belt = belt() end
    local right = dr.crafting.right_hand()
    if right then dr.crafting.stow_crafting_item(right, belt) end
    local left = dr.crafting.left_hand()
    if left then dr.crafting.stow_crafting_item(left, belt) end
    for _, name in ipairs(options.watches or {}) do
      pcall(dr.watch.remove, name)
    end
    if options.cleanup then options.cleanup() end
    if options.resume_hint then
      dr.log("graceful stop: " .. tostring(options.resume_hint))
    end
    local held = dr.equipment.right_hand() or dr.equipment.left_hand()
    if held then
      error("crafting restore left '" .. tostring(held) .. "' in hand", 0)
    end
  end)
end

-- DRCC.find_recipe2: turn book to discipline/chapter, find the page by
-- reading, turn to it, study.
function dr.crafting.find_recipe(chapter, match_string, book, discipline)
  book = book or "book"
  if discipline then
    support.command("turn my " .. book .. " to discipline " .. discipline, {
      "^You turn the .* to the section on",
    })
  end
  local turned = support.command(
    "turn my " .. book .. " to chapter " .. tostring(chapter), {
      "^You turn your .* to chapter",
      "^The .* is already turned to chapter",
      "You are too distracted to be doing that right now",
    })
  if turned.reason == "match" and turned.pattern_index == 3 then
    dr.log("crafting: Cannot turn book, assuming engaged in combat.")
    error("cannot turn book while engaged", 0)
  end
  local read = support.command("read my " .. book, {
    "Page \\d+:\\s(?:some|a|an)?\\s*" .. match_string,
  }, { timeout_ms = 15000 })
  if read.reason ~= "match" then
    error("recipe '" .. match_string .. "' not found in chapter "
          .. tostring(chapter), 0)
  end
  local page = nil
  for _, line in ipairs(read.lines or {}) do
    local captures = dr.captures(
      "(?i)Page (\\d+):\\s*(?:some|a|an)?\\s*" .. match_string, line)
    if captures then page = captures[2] end
  end
  if not page then
    local captures = dr.captures("(\\d+):", tostring(read.match or ""))
    page = captures and captures[2]
  end
  if not page then
    error("could not read a page number for " .. match_string, 0)
  end
  support.command("turn my " .. book .. " to page " .. page, {
    "^You turn your .* to page", "^You are already on page",
  })
  support.command("study my " .. book, { "^Roundtime" })
end

-- DRCT.order_item.
-- ORDER N names the price and the same ORDER N again buys, but either
-- answer can come on either send: a run stopped between the two leaves the
-- price standing, and the next ORDER buys at once (Jang 2026-11-16: the
-- first "order 8" bought, the wait for the price ran 15 s, the second got
-- the price, its wait ran out too, and both were let pass). So each answer
-- is read for what it is, and anything else stops the script.
function dr.crafting.order_item(room, item_number)
  support.walk(room, "shop")
  local command = "order " .. tostring(item_number)
  for _ = 1, 2 do
    local got = support.command(command, {
      "Just order it again", "you don't have enough coins", "takes some coins from you",
      "your hands are full",
    })
    if got.reason ~= "match" then
      error("FATAL: '" .. command .. "' got no known answer (" .. tostring(got.reason) .. ")", 0)
    end
    if got.pattern_index == 2 then
      -- A hard stop (Brachius 2026-10-06): callers that ignored a false here
      -- looped "count, order, combine" for ever on Tirax.
      error("FATAL: not enough coins to order item " .. tostring(item_number)
            .. ": " .. tostring(got.text or got.match), 0)
    end
    if got.pattern_index == 3 then return true end
    if got.pattern_index == 4 then
      error("FATAL: '" .. command .. "': your hands are full, so nothing was bought", 0)
    end
  end
  error("FATAL: '" .. command .. "' named the price twice and never sold", 0)
end

-- DRCC.check_consumables: keep at least `count` uses of a consumable in the
-- crafting bag, reordering from the given shop room when low or missing.
function dr.crafting.check_consumables(name, room, number, belt, count)
  count = count or 3
  local current = tonumber((dr.field("room") or {}).number)
  local bag = dr.crafting.bag()
  local got = support.command("get my " .. name .. " from my " .. bag, {
    "You get", "What were",
  })
  if got.reason == "match" and got.pattern_index == 1 then
    local counted = support.command("count my " .. name, {
      "The .* has (\\d+) uses remaining",
      "You count out (\\d+) yards of material there",
    })
    local uses = nil
    if counted.reason == "match" then
      uses = tonumber(counted.captures and (counted.captures[2]
                                            or counted.captures[3]))
    end
    if uses and uses < count then
      dr.items.dispose_trash(name)
      dr.crafting.check_consumables(name, room, number, belt, count)
    end
    dr.crafting.stow_crafting_item(name, belt)
  else
    dr.crafting.order_item(room, number)
    dr.crafting.stow_crafting_item(name, belt)
  end
  if current then support.walk(current, "crafting room") end
end

-- DRCC.logbook_item: bundle a finished item with the discipline logbook.
function dr.crafting.logbook_item(logbook, noun, container)
  dr.crafting.get_crafting_item(logbook .. " logbook", nil, true)
  local patterns = {
    "You notate the",
    "This work order has expired",
    "The work order requires items of a higher quality",
    "That isn't the correct type of item for this work order\\.",
    "You need to be holding",
  }
  local result = support.command(
    "bundle my " .. noun .. " with my logbook", patterns)
  if result.reason == "match"
      and result.pattern_index >= 2 and result.pattern_index <= 4 then
    dr.items.dispose_trash(noun)
  elseif result.reason == "match" and result.pattern_index == 5 then
    local fetched = support.command(
      "get my " .. noun .. " from my " .. container, { "You get|You pick up" })
    if fetched.reason == "match" then
      local again = support.command(
        "bundle my " .. noun .. " with my logbook", patterns)
      if again.reason == "match"
          and again.pattern_index >= 2 and again.pattern_index <= 4 then
        dr.items.dispose_trash(noun)
      end
    end
  end
  if not dr.crafting.stow_crafting_item(logbook .. " logbook", nil) then
    support.command("stow my logbook")
  end
end

-- DRCA.crafting_magic_routine. Trains Warding/Utility/Augmentation (and
-- optionally Sorcery) spells between crafting actions. Plumbing difference
-- from Lich: casting a prepared spell waits for the prep countdown here
-- instead of returning early each pass; the same cast happens, slightly
-- earlier in wall-clock order.
function dr.crafting.magic_routine()
  local spells = setting("crafting.training_spells", nil)
  if type(spells) ~= "table" or next(spells) == nil then return end
  local threshold = tonumber(setting(
    "crafting.training_spells_mana_threshold", 40)) or 40
  if (tonumber(dr.vital("mana")) or 0) <= threshold then return end

  local prepared = dr.prepared_spell()
  if prepared ~= "" and prepared ~= "None" then
    local def = nil
    for _, info in pairs(spells) do
      if info.name == prepared then def = info end
    end
    if def then
      if def.cambrinth then
        local arcana = support.mindstate("Arcana")
        if setting("crafting.use_harness_when_arcana_locked", false)
            and dr.spells.harnessing_enabled() and arcana >= 34 then
          local amounts = {}
          for _, amount in ipairs(def.cambrinth) do
            if type(amount) == "table" then
              for _, inner in ipairs(amount) do
                amounts[#amounts + 1] = inner
              end
            else
              amounts[#amounts + 1] = amount
            end
          end
          dr.spells.harness_mana(amounts)
        else
          dr.spells.charge_cambrinth(def.cambrinth, {})
          dr.spells.drain_cambrinth(def.cambrinth, {})
        end
      end
      dr.spells.cast_prepared(def, {})
    end
    return
  end

  local candidates = { "Warding", "Utility", "Augmentation" }
  local sorcery = setting("crafting.training_spells_enable_sorcery", false)
  local sorcery_forging = setting(
    "crafting.training_spells_enable_sorcery_forging", false)
  if sorcery then
    local forge_running = false
    for _, script in ipairs(dr.scripts.list()) do
      if tostring(script.name):find("forge", 1, true) then
        forge_running = true
      end
    end
    if not forge_running or sorcery_forging then
      candidates[#candidates + 1] = "Sorcery"
    end
  end

  local best, best_xp, best_rank = nil, nil, nil
  for _, skill in ipairs(candidates) do
    if spells[skill] then
      local xp = support.mindstate(skill)
      if xp < 31 then
        local rank = tonumber(support.skill(skill).rank) or 0
        if best == nil or xp < best_xp
            or (xp == best_xp and rank < best_rank) then
          best, best_xp, best_rank = skill, xp, rank
        end
      end
    end
  end
  if not best then return end

  local def = spells[best]
  if def.cyclic then dr.spells.release_cyclics({}) end
  -- Sends "release spell" only when the game state shows one prepared
  -- (junk-command audit 2026-09-27).
  dr.spells.release_prepared()
  if dr.spells.harnessing_enabled() then
    support.command("release mana", {
      "You release all", "You aren't harnessing any mana",
    })
  end
  dr.spells.prepare_only(def, {})
end

-- The Crafting page's "Platinum kept on hand for stock": whole platinum.
function dr.crafting.cash_on_hand_platinum()
  local platinum = tonumber((dr.settings.get("workorders.cash_on_hand_platinum"))) or 1
  if platinum < 1 or platinum % 1 ~= 0 then
    error("FATAL: Platinum kept on hand for stock must be a whole number of"
          .. " platinum (1 or more), not " .. tostring(platinum), 0)
  end
  return platinum
end

-- Crafting needs `amount` copper on hand: short = at the crafting town's
-- bank, DEPOSIT ALL, WITHDRAW <cash on hand> PLATINUM (more when the need
-- itself is larger). Not getting it is a hard stop (Brachius 2026-10-06).
function dr.crafting.ensure_copper_on_hand(amount)
  local town_facts = (data.town or {})[dr.crafting.town()]
  if not town_facts or not town_facts["bank-room"] then
    error("FATAL: no bank facts for crafting town " .. dr.crafting.town(), 0)
  end
  local currency = tostring(town_facts.currency or "kronars")
  return dr.money.ensure_copper_on_hand(amount, town_facts["bank-room"],
    currency, dr.crafting.cash_on_hand_platinum())
end

-- DRCT.find_empty_room via find_sorted_empty_room: walk candidate rooms in
-- travel-cost order; a room qualifies when no other player is present (and
-- the optional predicate agrees); otherwise idle and retry.
function dr.crafting.find_sorted_empty_room(rooms, idle_room, predicate)
  -- state room.number is a STRING; dr.travel.route requires integers
  -- (live-hit 2026-08-18, find_anvil crash).
  local here = tonumber((dr.field("room") or {}).number)
  local costed = {}
  for _, room_id in ipairs(rooms or {}) do
    local entry = { room = room_id, cost = math.huge }
    if room_id == here then
      entry.cost = 0
    elseif here == nil then
      -- Current room unknown (fresh arrival through a door): keep the
      -- configured order, matching Lich's sort_destinations fallback.
      entry.cost = #costed
    else
      local route = dr.travel.route({ from = here, to = room_id })
      if type(route) == "table" and route.ok and route.step_count then
        entry.cost = route.step_count
      end
    end
    costed[#costed + 1] = entry
  end
  table.sort(costed, function(a, b) return a.cost < b.cost end)

  local attempt = 0
  while true do
    attempt = attempt + 1
    for _, entry in ipairs(costed) do
      if entry.cost < math.huge then
        support.walk(entry.room, "crafting room search")
        local room = dr.field("room") or {}
        local empty = tostring(room.players or "") == ""
        -- What the check read (Tirax 2026-12-02: the Copper Workroom showed
        -- "Also here: Calahaan." yet passed as empty). One line per room.
        dr.log("crafting: room search at " .. tostring(room.number)
          .. " (wanted " .. tostring(entry.room) .. "), players read: '"
          .. tostring(room.players or "") .. "'")
        local suitable = empty
        if predicate then suitable = predicate(attempt) end
        if suitable then return true end
      end
    end
    if not idle_room then
      dr.log("crafting: failed to find an empty room, stopping the search.")
      return false
    end
    support.walk(idle_room, "idle room")
    local wait_seconds = 20 + math.random(0, 20)
    dr.log("crafting: Failed to find an empty room, pausing "
      .. wait_seconds .. " seconds.")
    dr.wait_ms(wait_seconds * 1000)
  end
end

-- DRCC.clean_brazier? (moved from workorders 2026-12-02 so a probe can drive
-- it): the room's brazier is usable when empty or cleaned.
function dr.crafting.brazier_clean(belt)
  local looked = support.command("look on brazier", {
    "There is nothing on there", "On the (?:.*)brazier you see (.*)\\.",
  })
  if looked.reason == "match" and looked.pattern_index == 1 then return true end
  if looked.reason ~= "match" then return false end
  -- "<name> is actively working on that!": another player's enchanting is
  -- on this brazier (Tirax 2026-12-02, Calahaan in the Copper Workroom), so
  -- the room is taken and the search moves on. Nothing on it is ours.
  local cleaned = support.command("clean brazier", {
    "You prepare to clean off the brazier", "There is nothing", "The brazier is not currently lit",
    "^(.+) is actively working on that",
  })
  if cleaned.reason == "match" and cleaned.pattern_index == 4 then
    dr.log("crafting: " .. tostring(cleaned.captures and cleaned.captures[2] or "someone")
      .. " is working at this brazier; trying another room")
    return false
  end
  if cleaned.reason == "match" and cleaned.pattern_index == 1 then
    support.command("clean brazier", { "a massive ball of flame jets forward and singes everything nearby" })
  end
  local again = support.command("look on brazier", {
    "There is nothing", "On the (?:.*)brazier you see (.*)\\.",
  })
  if again.reason == "match" and again.pattern_index == 2 then
    local text = tostring(again.captures and again.captures[2] or "")
    while true do
      local s, e = string.find(text, " and ", 1, true)
      local entry = s and string.sub(text, 1, s - 1) or text
      local noun = entry
      for index = #entry, 1, -1 do
        if string.sub(entry, index, index) == " " then noun = string.sub(entry, index + 1); break end
      end
      local got = support.command("get my " .. noun .. " from brazier", {
        "^You get", "^You pick up", "^What were", "^I could not",
      })
      if got.reason == "match" and got.pattern_index <= 2 then dr.crafting.stow_crafting_item(noun, belt) end
      if not s then break end
      text = string.sub(text, e + 1)
    end
  end
  return true
end

function dr.crafting.find_sewing_room(override)
  if override then return support.walk(override, "sewing room") end
  local info = dr.crafting.town_info("tailoring")
  if not info then error("no tailoring facts for " .. dr.crafting.town(), 0) end
  return dr.crafting.find_sorted_empty_room(
    info["sewing-rooms"], info["idle-room"])
end

-- DRCC.find_wheel / find_loom_room: use the effective crafting town and
-- search its nearest empty society workstation room.  Unlike the old
-- weave-cloth.lic call site, both paths honor crafting.force_crafting_town.
function dr.crafting.find_wheel()
  local info = dr.crafting.town_info("tailoring")
  if not info then error("no tailoring facts for " .. dr.crafting.town(), 0) end
  return dr.crafting.find_sorted_empty_room(
    info["spinning-rooms"], info["idle-room"])
end

function dr.crafting.find_loom_room(override)
  if override then return support.walk(override, "loom room") end
  local info = dr.crafting.town_info("tailoring")
  if not info then error("no tailoring facts for " .. dr.crafting.town(), 0) end
  return dr.crafting.find_sorted_empty_room(
    info["loom-rooms"], info["idle-room"])
end

function dr.crafting.find_shaping_room(override)
  if override then return support.walk(override, "shaping room") end
  local info = dr.crafting.town_info("shaping")
  if not info then error("no shaping facts for " .. dr.crafting.town(), 0) end
  return dr.crafting.find_sorted_empty_room(
    info["shaping-rooms"], info["idle-room"])
end

-- DRCT.buy_item: buy at a shop room, offering the quoted price when asked.
function dr.crafting.buy_item(room, item)
  support.walk(room, "shop")
  local result = support.command("buy " .. item, {
    "will cost you (\\d+)",
    "You decide",
    "You hand over",
    "You can't afford",
    "just buy it again",
  })
  if result.reason == "match" and result.pattern_index == 1 then
    local amount = result.captures and result.captures[2]
    if amount then support.command("offer " .. amount) end
  end
end

-- workorders order_parts: buy or order recipe parts per town facts.
function dr.crafting.order_parts(parts, quantity, belt)
  for _, part in ipairs(parts or {}) do
    local towns = (data.recipe_parts or {})[part]
    local facts = towns and towns[dr.crafting.town()]
    if not facts then
      error("no part facts for '" .. part .. "' in " .. dr.crafting.town(), 0)
    end
    for _ = 1, quantity do
      if facts["part-number"] then
        dr.crafting.order_item(facts["part-room"], facts["part-number"])
      else
        dr.crafting.buy_item(facts["part-room"], part)
      end
      dr.crafting.stow_crafting_item(part, belt)
    end
  end
end

-- DRCC.repair_own_tools: wire brush + oil each eligible tool. The
-- proper-repair immunity list persists in dr.vars (Lich UserVars).
function dr.crafting.repair_own_tools(info, tools, belt)
  local immune = dr.vars.get("crafting_repair_immune")
  if type(immune) ~= "table" then immune = {} end
  local now = os.time()
  local eligible = {}
  for _, tool in ipairs(tools or {}) do
    local until_time = tonumber(immune[tool])
    if not until_time or until_time < now then
      eligible[#eligible + 1] = tool
    end
  end
  if #eligible == 0 then return end

  dr.watch.add("crafting-proper-repair", {
    { pattern = "Your excellent training in the ways of tool repair" },
  })
  dr.crafting.check_consumables("oil", info["finisher-room"],
    info["finisher-number"], belt, #eligible)
  dr.crafting.check_consumables("wire brush", info["finisher-room"],
    info["wire-brush-number"] or 10, belt, #eligible)

  for _, tool in ipairs(eligible) do
    if dr.crafting.get_crafting_item(tool, belt, true) then
      for _, repairer in ipairs({ "wire brush", "oil" }) do
        dr.crafting.get_crafting_item(repairer, belt)
        local command
        if repairer == "wire brush" then
          command = "rub my " .. tool .. " with my wire brush"
        else
          command = "pour my oil on my " .. tool
        end
        local result = support.command(command, {
          "Roundtime",
          "not damaged enough",
          "You cannot do that while engaged!",
          "cannot figure out how",
          "Pour what",
        })
        dr.crafting.stow_crafting_item(repairer, belt)
        if result.reason ~= "match" or result.pattern_index ~= 1 then
          break
        end
      end
      local proper = dr.watch.get("crafting-proper-repair")
      if proper and proper.reason == "match" then
        immune[tool] = now + 7000
        dr.vars.set("crafting_repair_immune", immune)
      end
      dr.watch.reset("crafting-proper-repair")
      dr.crafting.stow_crafting_item(tool, belt)
    end
  end
  dr.watch.remove("crafting-proper-repair")
end

-- DRCC.recipe_lookup: match a recipe by name fragment; exact name wins on
-- ambiguity. (The interactive chooser is Lich-only; ambiguity errors here.)
function dr.crafting.recipe_lookup(recipes, item_name)
  local matches = {}
  local exact = nil
  for _, recipe in ipairs(recipes) do
    if recipe.name then
      if recipe.name == item_name then exact = recipe end
      if dr.match("(?i)" .. item_name, recipe.name) then
        matches[#matches + 1] = recipe
      end
    end
  end
  if #matches == 0 then
    dr.log("crafting: No recipe matches " .. tostring(item_name))
    return nil
  end
  if #matches == 1 then return matches[1] end
  if exact then return exact end
  dr.log("crafting: '" .. tostring(item_name) .. "' matches " .. #matches
    .. " recipes — use the full name (e.g. 'a metal pike')")
  error("crafting: ambiguous recipe name " .. tostring(item_name), 0)
end

-- Parses the rental notice expiry ("Sun Dec 28 23:39:15 ET 2025", the
-- format forge.lic documents) and returns minutes remaining, or nil.
-- ET offset uses the exact US DST rule (second Sunday of March 07:00 UTC
-- to first Sunday of November 06:00 UTC), as forge.lic computes it.
local MONTHS = { Jan = 1, Feb = 2, Mar = 3, Apr = 4, May = 5, Jun = 6,
                 Jul = 7, Aug = 8, Sep = 9, Oct = 10, Nov = 11, Dec = 12 }

local function nth_sunday_utc(year, month, first_day, last_day)
  for day = first_day, last_day do
    local probe = os.time({ year = year, month = month, day = day,
                            hour = 12 })
    if tonumber(os.date("!%w", probe)) == 0 then return day end
  end
  return first_day
end

function dr.crafting.rental_minutes_remaining(expire_text)
  local captures = dr.captures(
    "(?i)\\b(Jan|Feb|Mar|Apr|May|Jun|Jul|Aug|Sep|Oct|Nov|Dec)\\b\\s+(\\d+)"
      .. "\\s+(\\d+):(\\d+):(\\d+)\\s+ET\\s+(\\d+)", tostring(expire_text))
  if not captures then return nil end
  local month = MONTHS[captures[2]]
  local day = tonumber(captures[3])
  local hour = tonumber(captures[4])
  local minute = tonumber(captures[5])
  local second = tonumber(captures[6])
  local year = tonumber(captures[7])
  if not (month and day and hour and year) then return nil end

  -- Interpret the wall-clock fields as UTC, then shift by the ET offset.
  local now = os.time()
  local local_minus_utc = os.difftime(now, os.time(os.date("!*t", now)))
  local as_utc = os.time({ year = year, month = month, day = day,
                           hour = hour, min = minute, sec = second })
    + local_minus_utc

  local march_sunday = nth_sunday_utc(year, 3, 8, 14)
  local november_sunday = nth_sunday_utc(year, 11, 1, 7)
  local dst_start = os.time({ year = year, month = 3, day = march_sunday,
                              hour = 7 }) + local_minus_utc
  local dst_end = os.time({ year = year, month = 11, day = november_sunday,
                            hour = 6 }) + local_minus_utc
  local offset_hours = 5
  if as_utc >= dst_start and as_utc < dst_end then offset_hours = 4 end

  local expire_epoch = as_utc + offset_hours * 3600
  return math.floor(os.difftime(expire_epoch, now) / 60)
end

-- DRCC.get_adjust_tongs?: manage adjustable tongs that convert between
-- tongs form and shovel form. Tracks the last set form per actor.
local tongs_status = nil

function dr.crafting.get_adjust_tongs(usage, belt, adjustable_tongs)
  local function have_tongs()
    return dr.crafting.in_hands("tongs")
  end
  local function adjust(expect_shovel)
    local result = support.command("adjust my tongs", {
      "You lock the tongs",
      "With a yank you fold the shovel",
      "You cannot adjust",
      "You have no idea how",
    })
    if result.reason ~= "match" then return "none" end
    if result.pattern_index >= 3 then return "cannot" end
    return result.pattern_index == 1 and "shovel" or "tongs"
  end

  if usage == "reset shovel" or usage == "reset tongs" then
    tongs_status = nil
    local wanted = usage == "reset shovel" and "shovel" or "tongs"
    return dr.crafting.get_adjust_tongs(wanted, belt, true)
  end

  if usage == "shovel" then
    if tongs_status == "shovel" then
      if not have_tongs() then
        dr.crafting.get_crafting_item("tongs", belt)
      end
      return true
    end
    if not adjustable_tongs then return false end
    if not have_tongs() then dr.crafting.get_crafting_item("tongs", belt) end
    local form = adjust(true)
    if form == "cannot" then
      dr.log("crafting: Tongs are not adjustable. Please set"
        .. " adjustable_tongs: false")
      dr.crafting.stow_crafting_item("tongs", belt)
      return false
    elseif form == "tongs" then
      form = adjust(true)
    end
    if form == "shovel" then
      tongs_status = "shovel"
      return true
    end
    return false
  end

  if usage == "tongs" then
    if not have_tongs() then dr.crafting.get_crafting_item("tongs", belt) end
    if tongs_status == "tongs" then return true end
    if not adjustable_tongs then return false end
    local form = adjust(false)
    if form == "cannot" then
      dr.log("crafting: Tongs are not adjustable. Please set"
        .. " adjustable_tongs: false")
      return false
    elseif form == "shovel" then
      form = adjust(false)
    end
    if form == "tongs" then
      tongs_status = "tongs"
      return true
    end
    return false
  end
end

-- DRCC.empty_crucible?: look in the crucible, tilting out molten metal and
-- discarding clutter until it is empty.
function dr.crafting.empty_crucible()
  local result = support.command("look in cruc", {
    "^There is nothing in there",
    "^I could not find",
    "crucible you see some molten",
    "^In the .* crucible you see (.*)\\.",
  })
  if result.reason ~= "match" then return false end
  if result.pattern_index == 1 then return true end
  if result.pattern_index == 2 then return false end
  if result.pattern_index == 3 then
    support.command("tilt crucible")
    support.command("tilt crucible")
    return dr.crafting.empty_crucible()
  end
  local items = tostring(result.captures and result.captures[2] or "")
  -- Clutter: take each listed item and dispose of it, then re-check.
  local clutter = {}
  local current = ""
  -- split on ", " and " and " boundaries without Lua patterns
  local lowered = items
  local index = 1
  while index <= #lowered do
    local rest = string.sub(lowered, index)
    local comma = string.find(rest, ", ", 1, true)
    local conjunction = string.find(rest, " and ", 1, true)
    local cut = comma
    local skip = 2
    if conjunction and (not cut or conjunction < cut) then
      cut = conjunction
      skip = 5
    end
    if cut then
      clutter[#clutter + 1] = string.sub(rest, 1, cut - 1)
      index = index + cut + skip - 1
    else
      clutter[#clutter + 1] = rest
      break
    end
  end
  for _, junk in ipairs(clutter) do
    local words = support.split(junk)
    local noun = words[#words]
    if noun and noun ~= "" then
      support.command("get " .. noun .. " from crucible", { "You get" })
      dr.items.dispose_trash(noun)
    end
  end
  return dr.crafting.empty_crucible()
end

-- DRCC.clean_anvil?: look on the anvil and clean or clear it.
function dr.crafting.clean_anvil()
  local result = support.command("look on anvil", {
    "surface looks clean and ready",
    "^I could not find",
    "anvil you see (.*)\\.",
  })
  if result.reason ~= "match" then return false end
  if result.pattern_index == 1 then return true end
  if result.pattern_index == 2 then return false end
  local words = support.split(tostring(result.captures
    and result.captures[2] or ""))
  local clutter = words[#words]
  local cleaned = support.command("clean anvil", {
    "You drag the", "remove them yourself",
  })
  if cleaned.reason == "match" and cleaned.pattern_index == 1 then
    support.command("clean anvil")
    dr.wait_ms(1000)
    dr.items.waitrt()
  else
    local got = support.command("get " .. tostring(clutter) .. " from anvil", {
      "You get", "is not yours",
    })
    if got.reason == "match" and got.pattern_index == 2 then
      support.command("clean anvil")
      support.command("clean anvil")
    elseif got.reason == "match" then
      support.command("put " .. tostring(clutter) .. " in bucket",
                      { "You drop" })
    else
      return false
    end
  end
  return true
end

-- DRCC.find_anvil / find_grindstone: tap first; search rooms when absent.
function dr.crafting.find_anvil()
  local tapped = support.command("tap anvil", {
    "You tap.*anvil", "I could not",
  })
  local room = dr.field("room") or {}
  if tapped.reason == "match" and tapped.pattern_index == 1
      and tostring(room.players or "") == ""
      and dr.crafting.clean_anvil() then
    return true
  end
  local info = dr.crafting.town_info("blacksmithing")
  if not info then
    error("no blacksmithing facts for " .. dr.crafting.town(), 0)
  end
  local found = dr.crafting.find_sorted_empty_room(
    info["anvils"], info["idle-room"],
    function()
      local here = dr.field("room") or {}
      return tostring(here.players or "") == "" and dr.crafting.clean_anvil()
    end)
  if not found then return false end
  -- Lich ends find_anvil with DRCC.empty_crucible? -- the mirror of
  -- find_empty_crucible ending with clean_anvil? -- which only does real
  -- work in a room holding BOTH stations: a private forge, or Crossing
  -- 44012. In Shard, where these characters forge, the anvil rooms and
  -- crucible rooms never overlap, so that call could only ever answer
  -- "I could not find" and burn a command on every arrival. Removed at
  -- the user's direction 2026-09-15; every script that genuinely needs a
  -- crucible calls find_empty_crucible by name instead.
  return true
end

-- DRCC.find_empty_crucible (common-crafting.rb): tap first; when the
-- crucible is here, the room is otherwise empty and the crucible can be
-- emptied, stay. Otherwise search the town's crucible rooms and clean the
-- anvil on arrival, exactly like Lich.
function dr.crafting.find_empty_crucible()
  local tapped = support.command("tap crucible", {
    "You tap.*crucible", "I could not",
  })
  local room = dr.field("room") or {}
  if tapped.reason == "match" and tapped.pattern_index == 1
      and tostring(room.players or "") == ""
      and dr.crafting.empty_crucible() then
    return true
  end
  local info = dr.crafting.town_info("blacksmithing")
  if not info then
    error("no blacksmithing facts for " .. dr.crafting.town(), 0)
  end
  local found = dr.crafting.find_sorted_empty_room(
    info["crucibles"], info["idle-room"],
    function()
      local here = dr.field("room") or {}
      return tostring(here.players or "") == ""
        and dr.crafting.empty_crucible()
    end)
  if not found then return false end
  dr.crafting.clean_anvil()
  return true
end

function dr.crafting.find_grindstone()
  local tapped = support.command("tap grindstone", {
    "You tap.*grindstone", "I could not",
  })
  if tapped.reason == "match" and tapped.pattern_index == 1 then return true end
  local info = dr.crafting.town_info("blacksmithing")
  if not info then
    error("no blacksmithing facts for " .. dr.crafting.town(), 0)
  end
  return dr.crafting.find_sorted_empty_room(info["grindstones"],
                                            info["idle-room"])
end

-- sew.lic magic_cleanup.
function dr.crafting.magic_cleanup()
  local spells = setting("crafting.training_spells", nil)
  if type(spells) ~= "table" or next(spells) == nil then return end
  -- Sends "release spell" only when the game state shows one prepared
  -- (junk-command audit 2026-09-27).
  dr.spells.release_prepared()
  if dr.spells.harnessing_enabled() then
    support.command("release mana", {
      "You release all", "You aren't harnessing any mana",
    })
  end
  support.command("release symb", {
    "But you haven't", "You release", "Repeat this command",
  })
end
