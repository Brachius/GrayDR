-- trading-train -- profit-pouch selling plus Mags task training.

local support = dr.activity_support
local SELL_TARGET, TASK_TARGET = 34, 32
local CLUTTER_FALLBACK_ROOM = 225001
local PORTED = {
  Jang = {
    guild = "Trader",
    profit_pouch_adjectives = {
      "black", "burlap", "blue", "canvas", "fuzzy", "dotted", "green",
      "oxhide", "indigo", "paisley", "purple", "patchwork",
    },
    profit_pouch_containers = { "thigh bag", "duffel bag", "backpack" },
    bags_to_open_and_close = { "thigh bag", "duffel bag" },
    gem_buyer_room = 2010007, gem_buyer_entry = "go door",
    mags_name = "mags", mags_room = 10032,
    forage_room = 203001, combat_abort_room = 2030044,
    task_container = "backpack",
    training_pouch = "suede pouch",
    training_pouch_source = "backpack",
    training_pouch_processed = "haversack",
    finesse_spell = { name = "Finesse", abbrev = "fin", mana = 20,
      cambrinth = { 20, 20, 20, 20, 9, 10 } },
    cast = { cambrinth = "cambrinth prism", cambrinth_cap = 108,
      stored_cambrinth = false, cambrinth_invoke_exact_amount = true },
  },
}

local raw_config = dr.configuration.activity("activities.trading_train", PORTED)
if not raw_config then return { ok = false, status = "not_configured",
  error = "trading-train is not configured for " .. tostring(dr.character()) } end

local function text_list(value, label)
  local result = {}
  if type(value) ~= "table" then error(label .. " must be an ordered list", 0) end
  for index, entry in ipairs(value) do
    local text = dr.configuration.text(entry)
    if text == "" then error(label .. "[" .. index .. "] cannot be blank", 0) end
    result[#result + 1] = text
  end
  if #result == 0 then error(label .. " cannot be empty", 0) end
  return result
end

local function room(value, label)
  local result = tonumber(value)
  if not result or result % 1 ~= 0 or result <= 0 then
    error(label .. " must be a positive GrayDR room UID", 0)
  end
  return result
end

if type(raw_config.finesse_spell) ~= "table" then
  error("activities.trading_train requires a Finesse spell object", 0)
end
local cfg = {
  guild = dr.configuration.text(raw_config.guild),
  profit_pouch_adjectives = text_list(raw_config.profit_pouch_adjectives,
    "activities.trading_train.profit_pouch_adjectives"),
  profit_pouch_containers = text_list(raw_config.profit_pouch_containers,
    "activities.trading_train.profit_pouch_containers"),
  bags_to_open_and_close = text_list(raw_config.bags_to_open_and_close,
    "activities.trading_train.bags_to_open_and_close"),
  gem_buyer = room(raw_config.gem_buyer_room,
    "activities.trading_train.gem_buyer_room"),
  gem_buyer_entry = dr.configuration.text(raw_config.gem_buyer_entry),
  mags_name = dr.configuration.text(raw_config.mags_name),
  mags = room(raw_config.mags_room, "activities.trading_train.mags_room"),
  forage = room(raw_config.forage_room,
    "activities.trading_train.forage_room"),
  combat_abort = room(raw_config.combat_abort_room,
    "activities.trading_train.combat_abort_room"),
  task_container = dr.configuration.text(raw_config.task_container),
  training_pouch = dr.configuration.text(raw_config.training_pouch),
  training_source = dr.configuration.text(raw_config.training_pouch_source),
  training_processed = dr.configuration.text(raw_config.training_pouch_processed),
  finesse_name = dr.configuration.text(raw_config.finesse_spell.name),
  finesse_spell = raw_config.finesse_spell,
  cast = dr.configuration.apply_magic_cast_settings(raw_config.cast or {}),
}
if cfg.guild ~= "Trader" then error("trading-train requires a Trader", 0) end
for _, field in ipairs({ "gem_buyer_entry", "mags_name", "task_container",
                         "training_pouch", "training_source",
                         "training_processed", "finesse_name" }) do
  if cfg[field] == "" then
    error("activities.trading_train." .. field .. " is required", 0)
  end
end
if cfg.training_source == cfg.training_processed then
  error("Trading training-pouch source and processed containers must differ", 0)
end
-- The Trader kiosk (Brachius 2026-09-20): when it is enabled the kiosk service
-- runs first, regardless of mindstate, and the crystalline pouches it taps
-- sell with the profit pouches.
-- (Tapped kiosk items are sold straight from the hand by the kiosk
-- activity; nothing crystalline is ever discovered here. "crystalline" is
-- not an adjective the game accepts - a crystalline gem pouch is "gem
-- pouch", Brachius 2026-09-20.)
local kiosk_enabled = raw_config.kiosk_enabled == true

local held_profit, held_source, training_state = nil, nil, nil
local opened = {}
local cleaned = false

local function open_container(container)
  local result = support.command("open my " .. container, {
    "(?i)^You open|already open", "(?i)^What were you referring to|has been tied off",
  })
  if result.reason ~= "match" or result.pattern_index ~= 1 then
    error("Could not open container '" .. container .. "'.", 0)
  end
  opened[container] = true
end

-- No open before a move (Brachius 2026-09-20: scripts never open containers to recover; a closed container is a hard stop so the closer gets found). The backpack is never opened or closed.
local function put(item, container)
  local result = support.command("put my " .. item .. " in my " .. container, {
    "(?i)^You put", "(?i)That is closed", "(?i)What were you referring to|There is no room",
  })
  if result.reason == "match" and result.pattern_index == 2 then
    error("FATAL: " .. container .. " is closed; could not put " .. item .. " away. Nothing opens containers any more: find what closed it.", 0)
  end
  if result.reason ~= "match" or result.pattern_index ~= 1 then
    error("Could not put " .. item .. " in " .. container, 0)
  end
end

local function held(noun)
  noun = string.lower(noun)
  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    if not hands[side].empty then
      local text = string.lower(tostring(hands[side].text or ""))
      if string.find(text, noun, 1, true) then return true end
      local all_words = true
      local word_start = 1
      while word_start <= #noun do
        local separator = string.find(noun, " ", word_start, true)
        local word = string.sub(noun, word_start,
          separator and separator - 1 or #noun)
        if word ~= "" and not string.find(text, word, 1, true) then
          all_words = false
          break
        end
        if not separator then break end
        word_start = separator + 1
      end
      if all_words then return true end
    end
  end
  return false
end

local function cleanup()
  if cleaned then return end
  if training_state and held(cfg.training_pouch) then
    put(cfg.training_pouch, training_state == "unappraised"
      and cfg.training_source or cfg.training_processed)
  end
  if held_profit and held(held_profit) then put(held_profit, held_source) end
  while held("nuloe stem") do put("nuloe stem", cfg.task_container) end
  for _, container in ipairs(cfg.bags_to_open_and_close) do
    support.command("close my " .. container,
      { "(?i)^You close|already closed|What were you referring to" })
  end
  cleaned = true
end

dr.activities.set_stop_handler(function()
  if training_state then dr.send("put my " .. cfg.training_pouch .. " in my "
    .. (training_state == "unappraised"
      and cfg.training_source or cfg.training_processed)) end
  if held_profit then dr.send("put my " .. held_profit .. " in my " .. held_source) end
  dr.send("put my nuloe stem in my " .. cfg.task_container)
  -- Release only what the game state shows (junk-command audit 2026-09-27).
  local prepared = dr.prepared_spell()
  if prepared and prepared ~= "None" and prepared ~= "" then dr.send("release spell") end
  if dr.spells.harnessing_enabled() then dr.send("release mana") end
  for _, container in ipairs(cfg.bags_to_open_and_close) do
    dr.send("close my " .. container)
  end
end)

local function copy(value)
  if type(value) ~= "table" then return value end
  local result = {}
  for key, child in pairs(value) do result[key] = copy(child) end
  return result
end

local function ensure_finesse()
  if dr.spells.active()[cfg.finesse_name] then return end
  local ok, why = dr.spells.cast(copy(cfg.finesse_spell), copy(cfg.cast))
  if not ok then error("Could not cast " .. cfg.finesse_name .. ": "
    .. tostring(why), 0) end
end

local function pouch_name_matches(display_name, adjective)
  local name = string.lower(tostring(display_name or ""))
  return string.find(name, string.lower(adjective), 1, true) ~= nil
    and string.find(name, "pouch", 1, true) ~= nil
end

-- The container's own answer line ("In the silk backpack you see ..."),
-- lowercased, or "" when it is empty. Other players' lines arrive inside
-- the same read and are never contents (Jang 2026-10-16: "Andaris gets
-- some nuloe stems from inside her golden haversack" was counted as one
-- of his stems).
local function container_contents(lines)
  for _, line in ipairs(lines or {}) do
    if dr.match("^In the .+ you see ", line) then return string.lower(line) end
  end
  return ""
end

-- A pouch with this adjective is listed in the contents line: the
-- adjective and "pouch" inside ONE item. Items are split by ", " and by
-- the list's last " and a/an/some/the " ("a black cloak and a suede gem
-- pouch" is no black pouch; "a black and gold pouch" still is).
local function contents_list_pouch(contents, adjective)
  return dr.match("(?i)\\b\\Q" .. adjective .. "\\E\\b"
    .. "(?:(?!, | and (?:a|an|some|the) ).)*?\\bpouch\\b", contents) and true
    or false
end

local function structured_profit_pouches()
  local inventory = dr.field("inventory") or {}
  if inventory.complete ~= true or type(inventory.items) ~= "table" then
    return nil
  end

  local parent_ids = {}
  for _, container in ipairs(cfg.profit_pouch_containers) do
    local wanted = string.lower(container)
    for _, item in ipairs(inventory.items) do
      if item.observed_id and (item.depth == nil or item.depth == 0)
          and string.find(string.lower(tostring(item.display_name or "")),
            wanted, 1, true) then
        parent_ids[container] = tostring(item.observed_id)
        break
      end
    end
    if not parent_ids[container] then return nil end
  end

  local found = {}
  for _, container in ipairs(cfg.profit_pouch_containers) do
    for _, adjective in ipairs(cfg.profit_pouch_adjectives) do
      for _, item in ipairs(inventory.items) do
        if tostring(item.parent_observed_id or "") == parent_ids[container]
            and pouch_name_matches(item.display_name, adjective) then
          found[#found + 1] = {
            pouch = adjective .. " pouch", container = container,
          }
        end
      end
    end
  end
  return found
end

local function listed_profit_pouches()
  local found = {}
  -- Containers are not opened here (Brachius 2026-09-20: the backpack is never
  -- closed; the two loot bags were opened at the start). Just look.
  for _, container in ipairs(cfg.profit_pouch_containers) do
    local result = dr.commands.read("look in my " .. container,
      "(?i)^In the .+ you see|^There is nothing in there", {
        failure = "(?i)I could not find what you were referring to|What were you referring to",
      })
    local contents = container_contents(result.lines)
    for _, adjective in ipairs(cfg.profit_pouch_adjectives) do
      if contents_list_pouch(contents, adjective) then
        found[#found + 1] = {
          pouch = adjective .. " pouch", container = container,
        }
      end
    end
  end
  return found
end

local function discover_profit_pouches()
  local found = structured_profit_pouches()
  if found ~= nil then return found end
  return listed_profit_pouches()
end

local function get_profit_pouch(candidate)
  for _ = 1, 2 do
    local result = support.command("get my " .. candidate.pouch
      .. " from my " .. candidate.container, {
      "(?i)^You get|already holding", "(?i)That is closed",
      "(?i)^What were you referring to|^I could not find", "(?i)free hand",
    })
    if result.reason == "match" and result.pattern_index == 1 then
      held_profit, held_source = candidate.pouch, candidate.container
      return true
    elseif result.reason == "match" and result.pattern_index == 3 then
      return false
    elseif result.reason == "match" and result.pattern_index == 4 then
      if not support.empty_hands() then error("Could not free a hand", 0) end
    elseif result.reason == "match" and result.pattern_index == 2 then
      error("FATAL: " .. candidate.container .. " is closed; could not get " .. candidate.pouch .. ". Nothing opens containers any more: find what closed it.", 0)
    else
      error("Could not get " .. candidate.pouch .. " from "
        .. candidate.container, 0)
    end
  end
  return false
end

local function sell_pouches(candidates)
  support.walk(cfg.gem_buyer, "the gem buyer")
  ensure_finesse()
  support.command(cfg.gem_buyer_entry, { "(?i)You go|You step|Obvious exits" })
  for _, candidate in ipairs(candidates) do
    if support.mindstate("Trading") >= SELL_TARGET then break end
    if get_profit_pouch(candidate) then
      -- Jang live 2026-09-27: "You ask Veilex to buy a black gem pouch."
      -- then "Veilex scrutinizes the contents ... then hands you N Dokoras."
      -- The payout line is the one that matters (the empty pouch is back
      -- in hand by then); a refusal or silence is a FATAL stop.
      local result = support.command("sell my " .. held_profit, {
        "(?i)then hands you \\d+ \\w+",
        "(?i)What were you referring to",
      })
      if result.reason ~= "match" or result.pattern_index ~= 1 then
        error("FATAL: 'sell my " .. held_profit .. "' did not pay out: "
              .. tostring((result.lines or {})[#(result.lines or {})] or result.reason), 0)
      end
      if not held(held_profit) then
        error("The empty " .. held_profit .. " was not returned after sale", 0)
      end
      local drop = support.command("drop my " .. held_profit,
        { "(?i)^You drop|^You let go", "(?i)What were you referring to|aren't holding" })
      if drop.reason ~= "match" or drop.pattern_index ~= 1 then error("Could not drop empty pouch", 0) end
      held_profit, held_source = nil, nil
      dr.handoff.checkpoint("after completing a gem-pouch sale")
    end
  end
end

local function structured_inventory_count(noun, container)
  local inventory = dr.field("inventory") or {}
  if inventory.complete ~= true or type(inventory.items) ~= "table" then
    return nil
  end
  local wanted_container = string.lower(container)
  local parent_id = nil
  for _, item in ipairs(inventory.items) do
    if item.observed_id and (item.depth == nil or item.depth == 0)
        and string.find(string.lower(tostring(item.display_name or "")),
          wanted_container, 1, true) then
      parent_id = tostring(item.observed_id)
      break
    end
  end
  if not parent_id then return nil end
  local wanted_noun = string.lower(noun)
  local count = 0
  for _, item in ipairs(inventory.items) do
    if tostring(item.parent_observed_id or "") == parent_id
        and string.find(string.lower(tostring(item.display_name or "")),
          wanted_noun, 1, true) then
      count = count + (tonumber(item.quantity) or 1)
    end
  end
  return count
end

local function inventory_count(noun, container)
  local projected = structured_inventory_count(noun, container)
  if projected ~= nil then
    dr.log("Using structured inventory count for " .. noun .. ": " .. projected)
    return projected
  end
  local result = dr.commands.read("look in my " .. container,
    "(?i)^In the .+ you see|^There is nothing in there", {
      failure = "(?i)I could not find what you were referring to|What were you referring to",
    })
  -- Every one listed counts ("some nuloe stems, some nuloe stems" is two).
  local contents, wanted = container_contents(result.lines), string.lower(noun)
  local count, at = 0, 1
  while true do
    local first, last = string.find(contents, wanted, at, true)
    if not first then break end
    count = count + 1
    at = last + 1
  end
  return count
end

local function cooldown_tick()
  local result = support.command("perc mana",
    { "(?i)Roundtime", "(?i)unable to sense|cannot perceive" })
  if result.reason == "match" and result.pattern_index == 1 then dr.wait_roundtime() end
end

local function obtain_task()
  support.walk(cfg.mags, cfg.mags_name)
  while true do
    local result = support.command("ask " .. cfg.mags_name .. " for task", {
      "(?i)nuloe stems?\\.", "(?i)already on a task",
      "(?i)must wait before I can give you a task", "(?i)^What were you referring to",
    })
    if result.reason ~= "match" then error(cfg.mags_name .. " did not answer", 0) end
    if result.pattern_index == 1 then
      local accepted = support.command("accept task",
        { "(?i)nuloe stems?\\.|already accepted", "(?i)not currently being offered" })
      if accepted.reason ~= "match" or accepted.pattern_index ~= 1 then
        error("Could not accept " .. cfg.mags_name .. " task", 0)
      end
      return
    elseif result.pattern_index == 2 then return
    elseif result.pattern_index == 3 then cooldown_tick()
    else error("Unexpected response from " .. cfg.mags_name, 0) end
  end
end

local function task_count()
  local result = support.command("task", {
    "(?i)retrieve (\\d+) nuloe stems?", "(?i)not currently on a task|You are not currently",
  })
  if result.reason ~= "match" or result.pattern_index ~= 1 then error("Could not determine task count", 0) end
  local count = tonumber(result.captures and result.captures[2]) or 0
  if count < 3 or count > 18 then error("Unexpected nuloe-stem task count: " .. count, 0) end
  return count
end

-- Returns false when combat entered the forage room: the character has
-- already retreated to the combat-abort room, and the step ends with a
-- warning so Master Train moves on (Jang, invasion 2026-10-20).
local function forage(count)
  if count <= 0 then return true end
  support.walk(cfg.forage, "the nuloe forage room")
  for _ = 1, count do
    while true do
      local result = support.command("forage nuloe stem", {
        "(?i)Roundtime", "(?i)while in combat", "(?i)too cluttered",
        "(?i)free hand", "(?i)foraging efforts would be futile",
      })
      if result.reason ~= "match" then error("Foraging nuloe failed", 0) end
      if result.pattern_index == 1 then dr.wait_roundtime(); break
      elseif result.pattern_index == 2 then
        support.command("retreat", { "(?i)You retreat|already as far away" })
        support.walk(cfg.combat_abort, "the combat-abort room")
        return false
      elseif result.pattern_index == 3 and cfg.forage ~= CLUTTER_FALLBACK_ROOM then
        -- Any room grows nuloe; a cluttered one is left for the rest of
        -- this run instead of waiting on the janitor (Jang 2026-10-31).
        dr.log("The forage room is too cluttered; foraging in room "
          .. CLUTTER_FALLBACK_ROOM .. " for the rest of this run.")
        cfg.forage = CLUTTER_FALLBACK_ROOM
        support.walk(cfg.forage, "the nuloe forage room")
      elseif result.pattern_index == 3 then
        local dumped = dr.command("dump junk")
        if dumped.kind == "failure" then
          error("FATAL: the forage room could not be cleared: "
                .. tostring((dumped.lines or {})[#(dumped.lines or {})] or dumped.kind), 0)
        end
        dr.wait_roundtime()
      elseif result.pattern_index == 4 then
        if not support.empty_hands() then error("Could not free a hand", 0) end
      else error("Nuloe stems cannot be foraged here", 0) end
    end
    put("nuloe stem", cfg.task_container)
    dr.handoff.checkpoint("after stowing a foraged nuloe stem")
  end
  return true
end

local function turn_in(count)
  support.walk(cfg.mags, cfg.mags_name)
  for _ = 1, count do
    local got = support.command("get my nuloe stem from my " .. cfg.task_container,
      { "(?i)^You get", "(?i)That is closed", "(?i)^What were you referring to|^I could not find" })
    if got.reason == "match" and got.pattern_index == 2 then error("FATAL: " .. cfg.task_container .. " is closed during the turn-in. Nothing opens containers any more: find what closed it.", 0) end
    if got.reason ~= "match" or got.pattern_index ~= 1 then error("Missing nuloe stem during turn-in", 0) end
    local given = support.command("give my nuloe stem to " .. cfg.mags_name, {
      "(?i)more", "(?i)thank you so much for your help",
      "(?i)^What were you referring to|does not seem interested",
    })
    if given.reason ~= "match" then
      error(cfg.mags_name .. " did not accept nuloe stem", 0)
    end
    if given.pattern_index == 2 then return end
    if given.pattern_index ~= 1 then
      error("Unexpected " .. cfg.mags_name .. " turn-in response", 0)
    end
    dr.handoff.checkpoint("after giving Mags a nuloe stem")
  end
  error(cfg.mags_name .. " still requested more stems after the requested count", 0)
end

local function get_training(container)
  local result = support.command("get my " .. cfg.training_pouch
    .. " from my " .. container, {
    "(?i)^You get", "(?i)That is closed", "(?i)^What were you referring to|^I could not find",
  })
  if result.reason == "match" and result.pattern_index == 2 then
    error("FATAL: " .. container .. " is closed; could not get " .. cfg.training_pouch .. ". Nothing opens containers any more: find what closed it.", 0)
  end
  return result.reason == "match" and result.pattern_index == 1
end

local function recycle()
  local moved = 0
  while get_training(cfg.training_processed) do
    training_state = "appraised"
    put(cfg.training_pouch, cfg.training_source)
    training_state = nil
    moved = moved + 1
  end
  return moved
end

local function appraise_three()
  local completed = 0
  while completed < 3 do
    if not get_training(cfg.training_source) then
      if recycle() == 0 then
        error("No " .. cfg.training_pouch .. " found in " .. cfg.training_source
          .. " or " .. cfg.training_processed, 0)
      end
    else
      training_state = "unappraised"
      local result = support.command("appraise my " .. cfg.training_pouch,
        { "(?i)Roundtime", "(?i)^What were you referring to|cannot appraise" })
      if result.reason ~= "match" or result.pattern_index ~= 1 then
        error("Could not appraise " .. cfg.training_pouch, 0)
      end
      training_state = "appraised"
      dr.wait_roundtime()
      put(cfg.training_pouch, cfg.training_processed)
      training_state = nil
      completed = completed + 1
      dr.handoff.checkpoint("after appraising and stowing a trading pouch")
    end
  end
end

local function run()
  local ready, why = dr.skills.ensure()
  if not ready then error(tostring(why), 0) end
  if not kiosk_enabled then
    dr.log("[trading-train] Trader kiosk is not enabled; selling the old way")
  else
    if not dr.activities.exists("kiosk") then error("the kiosk activity is unavailable", 0) end
    local outcome = dr.activities.run("kiosk", { argv = { "service" }, arguments = "service" })
    if type(outcome) ~= "table" or outcome.ok ~= true then
      error("kiosk service did not complete: " .. tostring(type(outcome) == "table" and (outcome.error or outcome.status) or "no result"), 0)
    end
  end
  for _, container in ipairs(cfg.bags_to_open_and_close) do open_container(container) end
  if support.mindstate("Trading") >= SELL_TARGET then
    return { ok = true, status = "already_at_sell_target" }
  end
  local profit_pouches = discover_profit_pouches()
  if #profit_pouches > 0 then sell_pouches(profit_pouches) end
  if support.mindstate("Trading") >= SELL_TARGET then
    return { ok = true, status = "sell_target" }
  end
  local known = nil
  while support.mindstate("Trading") < TASK_TARGET do
    obtain_task()
    local required = task_count()
    if known == nil then known = inventory_count("nuloe stem", cfg.task_container) end
    local needed = math.max(required - known, 0)
    dr.log(cfg.mags_name .. " requested " .. required .. " nuloe stems; " .. known
      .. " already in " .. cfg.task_container .. ", foraging " .. needed .. ".")
    if not forage(needed) then
      dr.log("***WARNING*** " .. cfg.mags_name
        .. " task stopped because combat entered the forage room; moving on")
      return { ok = true, status = "combat_abort" }
    end
    turn_in(required)
    known = known + needed - required
    if support.mindstate("Trading") >= TASK_TARGET then break end
    appraise_three()
    cooldown_tick()
    dr.handoff.checkpoint("during the trading cooldown")
  end
  return { ok = true, status = "complete", mindstate = support.mindstate("Trading") }
end

local ok, outcome = pcall(run)
local cleanup_ok, cleanup_error = pcall(cleanup)
if not cleanup_ok then dr.log("***WARNING*** trading-train cleanup problem: "
  .. tostring(cleanup_error)) end
if ok then return outcome end
return { ok = false, status = "failed", error = tostring(outcome) }
