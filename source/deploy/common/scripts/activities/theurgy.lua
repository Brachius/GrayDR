-- Complete native theurgy.lic behavior using GrayDR travel, state, and activities.

local context = ... or {}
local support = dr.activity_support
local equipment = dr.equipment
local data = assert(loadfile(dr.paths.scripts
  .. "/activities/theurgy-data.lua", "t"))()
local config, config_error = data.configuration()
if not config then
  return { ok=false, status=config_error or "not_configured",
    error="theurgy has no projected or ported character configuration" }
end

local active_watches = {}
local cleaned = false
local mat_unrolled = false
local research_topic = nil

local function watch(name, patterns)
  dr.watch.add(name, patterns)
  active_watches[#active_watches + 1] = name
end

local function remove_watches()
  for _, name in ipairs(active_watches) do pcall(dr.watch.remove, name) end
  active_watches = {}
end

local function get_from(item, container)
  return equipment.drci_get_item(item, container)
end

local function get_any(item)
  local result = support.command("get " .. item, {
    "(?i)^You get|already holding", "(?i)What were you referring to|I could not find",
  })
  return result.reason == "match" and result.pattern_index == 1
end

local function put_in(item, container)
  return equipment.drci_put_away_item(item, container)
end

local function item_inside(item, container)
  return equipment.drci_inside(item, container)
end

local function item_exists(item)
  return equipment.drci_exists(item)
end

local function literal_count(text, item)
  text = string.lower(tostring(text or ""))
  item = string.lower(tostring(item or ""))
  local count, cursor = 0, 1
  while cursor <= #text do
    local found = string.find(text, " " .. item, cursor, true)
    if not found then break end
    local after = string.sub(text, found + #item + 1, found + #item + 1)
    if after == "" or not dr.match("[A-Za-z0-9]", after) then count = count + 1 end
    cursor = found + #item + 1
  end
  return count
end

local function count_items_in_container(item, container)
  local noun = dr.captures("([^\\s]+)$", item)
  noun = noun and noun[2] or item
  local result = dr.commands.read("rummage /C " .. noun .. " in my " .. container,
    "(?i)^You rummage through", {
      failure = "(?i)I could not find what you were referring to|What were you referring to",
    })
  return literal_count(" " .. table.concat(result.lines or {}, " \n"), item)
end

local ORDINALS = {
  "first", "second", "third", "fourth", "fifth", "sixth", "seventh",
  "eighth", "ninth", "tenth", "eleventh", "twelfth", "thirteenth",
  "fourteenth", "fifteenth", "sixteenth", "seventeenth", "eighteenth",
  "nineteenth", "twentieth",
}
local NUMBER_WORDS = {
  zero=0, one=1, two=2, three=3, four=4, five=5, six=6, seven=7,
  eight=8, nine=9, ten=10, eleven=11, twelve=12, thirteen=13,
  fourteen=14, fifteen=15, sixteen=16, seventeen=17, eighteen=18,
  nineteen=19, twenty=20, thirty=30, forty=40, fifty=50, sixty=60,
  seventy=70, eighty=80, ninety=90,
}

local function text_number(value)
  value = string.lower(tostring(value or ""))
  local direct = tonumber(value)
  if direct then return direct end
  local total, current, token = 0, 0, ""
  local function consume()
    if token == "" then return end
    local number = NUMBER_WORDS[token]
    if number then current = current + number
    elseif token == "hundred" then current = math.max(current, 1) * 100
    elseif token == "thousand" then
      total = total + math.max(current, 1) * 1000; current = 0
    end
    token = ""
  end
  for index = 1, #value do
    local char = string.sub(value, index, index)
    if dr.match("[a-z]", char) then token = token .. char else consume() end
  end
  consume()
  return total + current
end

local function count_stack_parts(item, container)
  local count = 0
  for _, ordinal in ipairs(ORDINALS) do
    local result = support.command("count my " .. ordinal .. " " .. item
      .. " in my " .. container, {
      "(?i)I could not find what you were referring to",
      "(?i)tell you much of anything",
      "(?i)and see there (?:is|are) (?<count>.+) left\\.",
      "(?i)There (?:is|are) (?:only )?(?<count>.+) parts? left",
      "(?i)There's (?:only )?(?<count>.+) parts? left",
      "(?i)has (?<count>.+) uses remaining",
      "(?i)enough left to create (?<count>.+) more",
      "(?i)count out (?<count>.+) pieces? of material",
      "(?i)(?<count>.+) scrolls? left for use with crafting",
    })
    if result.reason ~= "match" or result.pattern_index == 1 then break end
    if result.pattern_index == 2 then return count_items_in_container(item, container) end
    local captured = result.named and result.named.count
    if not captured and result.captures then captured = result.captures[2] end
    count = count + text_number(captured)
    dr.wait_roundtime()
  end
  return count
end

local function count_item(item)
  if item.stackable then
    return count_stack_parts(item.name, config.supply_container)
  end
  if item.any_container then return dr.inventory_contains(item.name) and 1 or 0 end
  return count_items_in_container(item.name, config.supply_container)
end

local function holy_water()
  if config.water_holder == "" then return false end
  get_from(config.water_holder, config.supply_container)
  local present = equipment.drci_inside("holy water", config.water_holder)
  put_in(config.water_holder, config.supply_container)
  return present
end

local function complete_or_interrupt_research()
  local result = support.command("research status", {
    "(?i) (?<percent>\\d+)% complete with a portion .*\\.",
    "(?i)not researching anything", "(?i)project about",
  })
  if result.reason ~= "match" or result.pattern_index == 2 then return end
  local matched = tostring(result.match or result.text or "")
  for _, topic in ipairs({ "Fundamental", "Augmentation", "Stream",
    "Sorcery", "Utility", "Warding" }) do
    if string.find(string.lower(matched), string.lower(topic), 1, true) then
      research_topic = topic
      break
    end
  end
  if result.pattern_index ~= 1 then return end
  -- Ruby uses project_match[1, 2].to_i, including its 100% -> 10 quirk.
  local first_two = dr.captures("^(\\d+)", string.sub(matched, 2, 3))
  local percent = tonumber(first_two and first_two[2]) or 0
  if percent >= 60 then
    pcall(dr.watch.reset, "theurgy-research-done")
    dr.wait_ms((101 - percent) * 3000)
  else
    dr.log("[theurgy] stopping research")
    support.command("RESEARCH CANCEL")
  end
end

local function continue_research()
  if not research_topic then return end
  local value = dr.watch.get("theurgy-research-done")
  if value and value.reason == "match" then return end
  support.command("RESEARCH " .. string.upper(research_topic) .. " 300")
end

local function bless(item, cast_command)
  complete_or_interrupt_research()
  local ok, why = dr.spells.cast({ name="Bless", abbrev="bless", mana=1,
    prep_time=2, cast=cast_command or ("cast my " .. item) }, {})
  continue_research()
  if not ok then
    dr.log("[theurgy] could not bless " .. item .. ": " .. tostring(why))
  end
  return ok
end

local function roll_prayer_mat()
  if not mat_unrolled then return end
  support.empty_hands()
  support.command("roll " .. config.prayer_mat, {
    "(?i)carefully gather up", "(?i)need to be holding that first|not on the ground",
  })
  put_in(config.prayer_mat, config.prayer_mat_container)
  mat_unrolled = false
end

local function cleanup()
  if cleaned then return end
  remove_watches()
  cleaned = true
end

dr.activities.set_stop_handler(function()
  remove_watches()
end)

-- A single movement command: the new room's exits line is the answer
-- (always the room block's last line); a refusal or 20 s of nothing is a
-- FATAL stop (Brachius 2026-09-27, was a prompt read).
local function move(command)
  local result = support.command(command, {
    "(?i)^Obvious (exits|paths):",
    "(?i)You can't go there|What were you referring to|You can't just leave",
  }, { timeout_ms = 20000 })
  if result.reason ~= "match" or result.pattern_index ~= 1 then
    error("FATAL: '" .. command .. "' did not reach a new room: "
          .. tostring((result.lines or {})[#(result.lines or {})] or result.reason), 0)
  end
  return result
end

local function safe_walk(room, label)
  roll_prayer_mat()
  support.walk(room, label)
end

local function walk_to_altar_or_mat()
  if mat_unrolled then return true end
  if config.prayer_mat then
    local room = type(config.prayer_mat_room) == "table"
      and config.prayer_mat_room.id or config.prayer_mat_room
    if tonumber(room) then
      support.walk(tonumber(room), "the configured prayer-mat room")
    else
      dr.log("***WARNING*** theurgy_prayer_mat_room is invalid; unrolling here")
    end
    support.empty_hands()
    get_from(config.prayer_mat, config.prayer_mat_container)
    support.command("unroll " .. config.prayer_mat, {
      "(?i)reverently lay your", "(?i)need to be holding that first",
    })
    mat_unrolled = true
    return true
  end
  if not config.town.altar then return false end
  support.walk(config.town.altar.id, "the altar")
  return true
end

local function method_enabled(name)
  if data.contains(config.blacklist, name) then return false end
  return #config.whitelist == 0 or data.contains(config.whitelist, name)
end

local function ritual(name, items)
  return { method=name, items=items or {} }
end

local function commune(name, method, items)
  return { name=name, method=method, items=items or {} }
end

local function build_actions()
  local rituals = {}
  local town = config.town
  if config.tithe == true and (tonumber(config.tithe_almsbox)
      or (town.almsbox and town.almsbox.id)) then
    rituals[#rituals + 1] = ritual("tithe")
  end
  if config.hometown == "Crossing" then
    if config.circle >= 30 then rituals[#rituals + 1] = ritual("study_wall") end
    rituals[#rituals + 1] = ritual("refectory")
  end
  local engineering = support.skill("Engineering").rank
  if engineering > 140 and config.immortal_aspect
      and data.knows(config, "Bless") then
    rituals[#rituals + 1] = ritual("carve_bead")
  end
  if town.gather_sirese and town.plant_sirese then
    rituals[#rituals + 1] = ritual("sirese_seed")
  end
  if town.bath then
    local items = {}
    for _, herb in ipairs(town.herbs or { "sage", "lavender" }) do
      items[#items + 1] = { name=herb, shop=town.herb_shop }
    end
    rituals[#rituals + 1] = ritual("bathe", items)
  end
  rituals[#rituals + 1] = ritual("pray_badge")
  if town.altar and not config.prayer_mat then
    if config.immortal_aspect then
      rituals[#rituals + 1] = ritual("meditate_bead", {
        { name="prayer chain", any_container=true },
      })
    end
    rituals[#rituals + 1] = ritual("clean_altar")
    rituals[#rituals + 1] = ritual("recite_prayer")
  end
  if town.altar or config.prayer_mat then
    rituals[#rituals + 1] = ritual("kiss_altar")
    if config.circle >= 10 then rituals[#rituals + 1] = ritual("dance") end
    rituals[#rituals + 1] = ritual("incense", {
      { name="incense", shop=town.incense_shop, stackable=true, parts=10 },
      { name="flint", shop=town.flint_shop },
    })
    rituals[#rituals + 1] = ritual("wine", {
      { name="wine", shop=town.wine_shop },
    })
  end
  rituals[#rituals + 1] = ritual("clean_anloral")
  rituals[#rituals + 1] = ritual("embarass_myself", {
    { name="golden parchment", shop=town.parchment_shop },
  })
  local filtered = {}
  for _, action in ipairs(rituals) do
    if method_enabled(action.method) then filtered[#filtered + 1] = action end
  end

  local communes = {}
  if config.circle > 3 and support.skill("Outdoorsmanship").rank > 20
      and town.dirt_foraging and data.contains(config.communes, "Eluned") then
    communes[#communes + 1] = commune("eluned", "commune_eluned")
  end
  if config.circle > 60 and data.contains(config.communes, "Truffenyi") then
    local items = {}
    if not data.knows(config, "Glythtide's Gift") then
      items[#items + 1] = { name="taffelberries", shop=town.taffelberry_shop }
    end
    communes[#communes + 1] = commune("truffenyi", "commune_truffenyi", items)
  end
  if config.circle > 2 and data.contains(config.communes, "Tamsine") then
    communes[#communes + 1] = commune("tamsine", "commune_tamsine")
  end
  if config.circle > 8 and data.contains(config.communes, "Kertigen") then
    communes[#communes + 1] = commune("kertigen", "commune_kertigen", {
      { name="oil", shop=town.oil_shop, stackable=true, parts=5 },
    })
  end
  return filtered, communes
end

local function collect_item_info(actions)
  local info = {}
  local sequence = 0
  for _, action in ipairs(actions) do
    for _, item in ipairs(action.items or {}) do
      if not info[item.name] then
        sequence = sequence + 1
        local count = count_item(item)
        local levels = config.supply_levels[item.name] or {}
        local parts = (item.shop and item.shop.parts) or item.parts or 1
        info[item.name] = {
          name=item.name, shop=item.shop, stackable=item.stackable == true,
          parts=parts, count=count, on_hand=count > 0,
          restock=count < (tonumber(levels.min) or 1),
          target=tonumber(levels.target) or 1, sequence=sequence,
        }
      end
    end
  end
  return info
end

local function filter_missing(actions, info)
  local result = {}
  for _, action in ipairs(actions) do
    local missing = false
    for _, item in ipairs(action.items or {}) do
      local found = info[item.name]
      if found and not found.on_hand and not found.shop then missing = true end
    end
    if not missing then result[#result + 1] = action end
  end
  return result
end

local function audit_names(actions)
  local names = {}
  for _, action in ipairs(actions) do names[#names + 1] = action.method end
  return names
end

local rituals, communes = build_actions()
if context.audit_only == true then
  return { ok=true, status="audit", hometown=config.hometown,
    rituals=audit_names(rituals), communes=audit_names(communes),
    config=config }
end

local all_actions = {}
for _, action in ipairs(rituals) do all_actions[#all_actions + 1] = action end
for _, action in ipairs(communes) do all_actions[#all_actions + 1] = action end
local item_info = collect_item_info(all_actions)
rituals = filter_missing(rituals, item_info)
communes = filter_missing(communes, item_info)

local PURCHASE_METHODS = {
  buy_taffelberries=true, buy_parchment=true,
  buy_wine_shard=true, buy_oil_hib=true,
}

local function buy_taffelberries()
  local bought = support.command("order 14", {
    "(?i)puts some sugar-dipped taffelberries on the bar",
    "(?i)don't have enough money",
  })
  support.command("get taffelberries")
  return bought.reason == "match" and bought.pattern_index == 1
end

local function buy_parchment()
  support.command("read placard", { "(?i)The placard reads" })
  dr.wait_ms(1000)
  local bought = support.command("order 4 from monk", {
    "(?i)You decide to purchase the parchment", "(?i)don't have enough",
  })
  support.command("unroll my parchment", {
    "(?i)You reverently unroll", "(?i)I could not find|What were you referring to",
  })
  return bought.reason == "match" and bought.pattern_index == 1
end

local function buy_wine_shard()
  local bought = support.command("order 10", {
    "(?i)publican places a flute", "(?i)don't have enough money",
  })
  local got = support.command("get wine on bar", {
    "(?i)^You get a flute", "(?i)What were you referring",
  })
  return got.reason == "match" and got.pattern_index == 1
end

local function buy_oil_hib()
  local result = support.command("buy oil in chest", {
    "(?i)You decide to purchase", "(?i)don't have enough",
  })
  return result.reason == "match" and result.pattern_index == 1
end

local CUSTOM_BUYS = {
  buy_taffelberries=buy_taffelberries, buy_parchment=buy_parchment,
  buy_wine_shard=buy_wine_shard, buy_oil_hib=buy_oil_hib,
}

local BUY_PRICE_PATTERNS = {
  "prepared to offer it to you for (?<amount>.*) (?:kronar|lirum|dokora)s?",
  "Let me but ask the humble sum of (?<amount>.*) coins",
  "it would be just (?<amount>\\d*) (?:kronar|lirum|dokora)s?",
  "for a (?:mere )?(?<amount>\\d*) (?:kronar|lirum|dokora)s?",
  "I can let that go for\\.\\.\\.(?<amount>.*) (?:kronar|lirum|dokora)s?",
  "cost you (?:just )?(?<amount>.*) (?:kronar|lirum|dokora)s?",
  "it may be yours for just (?<amount>.*) (?:kronar|lirum|dokora)s?",
  "I'll give that to you for (?<amount>.*) (?:kronar|lirum|dokora)s?",
  "(?i)I'll let you have it for (?<amount>.*) (?:kronar|lirum|dokora)s?",
  "I ask that you give (?<amount>.*) copper (?:kronar|lirum|dokora)s?",
  "it'll be (?<amount>.*) (?:kronar|lirum|dokora)s?",
  "the price of (?<amount>.*) coins? is all I ask",
  "tis only (?<amount>.*) (?:kronar|lirum|dokora)s?",
  "That will be (?<amount>.*) copper (?:kronar|lirum|dokora)s? please",
  "That'll be (?<amount>.*) copper (?:kronar|lirum|dokora)s?",
  "to you for (?<amount>.*) (?:kronar|lirum|dokora)s?",
  "I ask (?<amount>.*) copper (?:kronar|lirum|dokora)s or if you would prefer",
  "(?i)Cost you just (?<amount>.*) (?:kronar|lirum|dokora)s?, okie dokie\\?",
  "(?i)It will cost just (?<amount>.*) (?:kronar|lirum|dokora)s?",
  "(?i)I would suggest (?<amount>.*) (?:kronar|lirum|dokora)s?",
  "(?i)to you for (?<amount>.*) (?:kronar|lirum|dokora)s?",
  "(?i)asking (?<amount>.*) (?:kronar|lirum|dokora)s?",
}

local function generic_buy(item)
  local patterns = {}
  for _, pattern in ipairs(BUY_PRICE_PATTERNS) do patterns[#patterns + 1] = pattern end
  patterns[#patterns + 1] = "You decide to purchase"
  patterns[#patterns + 1] = "Buy what"
  local result = support.command("buy " .. item, patterns)
  if result.reason ~= "match" then return false end
  if result.pattern_index <= #BUY_PRICE_PATTERNS then
    local amount = result.named and result.named.amount
    if amount and amount ~= "" then support.command("offer " .. amount) end
  end
  return true
end

local function buy_single(item, shop)
  if shop.method then CUSTOM_BUYS[shop.method]()
  else generic_buy(item.name) end
  if shop.needs_bless and data.knows(config, "Bless") then bless(item.name) end
  return true
end

local function dispose_burnt_incense()
  if not get_from("burnt incense", config.supply_container) then return false end
  dr.items.dispose_trash("burnt incense")
  return true
end

local function fill_holy_water()
  if holy_water() then return true end
  local source = config.town.holy_water
  if not source then error("theurgy town has no holy-water source", 0) end
  safe_walk(source.id, "the holy-water source")
  get_from(config.water_holder, config.supply_container)
  while true do
    local result = support.command("fill " .. config.water_holder
      .. " with water from " .. source.noun, {
      "(?i)^You fill", "(?i)There is no more room",
    })
    if result.reason ~= "match" then return false end
    if result.pattern_index == 2 then break end
    dr.wait_ms(100)
  end
  put_in(config.water_holder, config.supply_container)
  support.empty_hands()
  return true
end

local function buy_supplies()
  local to_buy = {}
  local total = 0
  for _, item in pairs(item_info) do
    if item.restock and item.shop then
      to_buy[#to_buy + 1] = item
      total = total + (tonumber(item.shop.price) or 0)
    end
  end
  table.sort(to_buy, function(a, b)
    local a_id, b_id = a.shop.sort_id or a.shop.id, b.shop.sort_id or b.shop.id
    if a_id == b_id then return a.sequence < b.sequence end
    return a_id < b_id
  end)
  if #to_buy > 0 then
    dr.money.ensure_copper_on_hand(total + 300, config.town.bank,
      config.town.currency)
  end
  fill_holy_water()

  for _, item in ipairs(to_buy) do
    local shop = item.shop
    if shop.method and not PURCHASE_METHODS[shop.method] then
      dr.log("***WARNING*** Theurgy purchase method not allowed: " .. shop.method)
    else
      if item.name == "incense"
          and item_inside("burnt incense", config.supply_container) then
        if dispose_burnt_incense() then item.count = 0 end
      end
      local number = math.ceil((item.target - item.count) / item.parts)
      safe_walk(shop.id, "the " .. item.name .. " shop")
      if item.stackable then
        for _ = 1, number do
          buy_single(item, shop)
          get_from(item.name, config.supply_container)
          support.command("combine " .. item.name .. " with " .. item.name, {
            "(?i)You combine", "(?i)can't combine|must be holding",
          })
          put_in(item.name, config.supply_container)
        end
      else
        for _ = 1, item.target - item.count do
          buy_single(item, shop)
          put_in(item.name, config.supply_container)
        end
      end
      item.count = item.count + number * item.parts
    end
  end
end

local function favor_aspect()
  local result = support.command("favor", {
    "(?i)Your most recent favor was granted by (?<god>.*)\\.",
    "(?i)You are not currently favored",
  })
  if result.reason ~= "match" or result.pattern_index ~= 1 then return nil end
  local god = result.named and result.named.god
    or (result.captures and result.captures[2])
  return data.immortal_to_aspect[god]
end

local ritual_methods = {}
local commune_methods = {}

function ritual_methods.tithe()
  local result = dr.activities.run("tithe", { coordinator="theurgy" })
  return result and result.ok == true
end

function ritual_methods.carve_bead()
  local result = dr.activities.run("carve-bead", { coordinator="theurgy" })
  return result and result.ok == true
end

function ritual_methods.study_wall()
  for name in pairs(dr.spells.active()) do
    local info = dr.spells.info(name)
    if info and info.cyclic == true then return false end
  end
  safe_walk(data.crossing.wall_start, "the Crossing temple stairs")
  support.command("go stair", { "(?i)Four beautifully detailed figures" },
    { timeout_ms=20000 })
  safe_walk(data.crossing.wall_inner, "the temple candlestick")
  local candle = support.command("pull candle", {
    "(?i)You tug at the silver candlestick but it",
    "(?i)You grasp hold of the silver candlestick and pull it back",
  })
  if candle.reason == "match" and candle.pattern_index == 2 then
    local studied = support.command("study wall", {
      "(?i)Turning your attention to the sigils", "(?i)interrupt your research",
    })
    if studied.reason == "match" and studied.pattern_index == 1 then
      dr.wait_regex("(?i)as your understanding of the sigils gradually slips away\\.",
        { scope="line", timeout_ms=0, complete_on_prompt=false })
    elseif studied.reason == "match" and studied.pattern_index == 2 then
      dr.log("[theurgy] Researching - skipping Study")
    end
    dr.wait_ms(100)
    move("go small hatch")
  end
  safe_walk(data.crossing.wall_end, "the Crossing temple relief")
  support.command("go stair", { "(?i)A low relief has been carefully carved" },
    { timeout_ms=20000 })
  return true
end

function ritual_methods.refectory()
  safe_walk(data.crossing.refectory, "the Cleric guild refectory")
  support.command("meditate", { "(?i)You bow your head and contemplate" })
  dr.wait_roundtime()
  return true
end

-- Non-nil while the prayer chain is out of its home mid-ritual; the
-- value records whether it was worn (graceful restore re-wears it).
local chain_out_worn = nil

local function get_prayer_chain()
  local result = support.command("get prayer chain", {
    "(?i)^You get", "(?i)I could not find|What were you referring to",
    "(?i)already in your inventory",
  })
  if result.reason == "match" and result.pattern_index == 2 then
    return false, false
  end
  if result.pattern_index == 3 then
    support.command("remove my prayer chain")
    return true, true
  end
  return true, false
end

local function count_prayer_beads()
  local result = support.command("look at my chain", {
    "(?i)^Strung on to the prayer bead chain you see (?<beads>.*)\\.",
    "(?i)There are currently no beads on it\\.",
  })
  if result.reason ~= "match" or result.pattern_index == 2 then return 0 end
  local list = tostring(result.named and result.named.beads
    or (result.captures and result.captures[2]) or "")
  local commas = 0
  local cursor = 1
  while true do
    local found = string.find(list, ",", cursor, true)
    if not found then break end
    commas = commas + 1; cursor = found + 1
  end
  if commas > 0 then return commas + 1 end
  if string.find(string.lower(list), " and ", 1, true) then return 2 end
  return list ~= "" and 1 or 0
end

local function replace_prayer_chain(worn)
  if worn then
    support.command("wear prayer chain", {
      "(?i)You attach", "(?i)already wearing|Wear what",
    })
  else
    put_in("prayer chain", config.supply_container)
  end
  chain_out_worn = nil
end

function ritual_methods.meditate_bead()
  local got, worn = get_prayer_chain()
  if not got then return false end
  chain_out_worn = worn
  if count_prayer_beads() == 0 then replace_prayer_chain(worn); return false end
  safe_walk(config.town.altar.id, "the altar for prayer beads")
  support.command("kneel")
  support.command("meditate my prayer chain", { "(?i)You clutch" })
  dr.wait_regex("(?i)suddenly detaches from your prayer bead chain", {
    scope="line", timeout_ms=0, complete_on_prompt=false })
  support.fix_standing()
  replace_prayer_chain(worn)
  dr.wait_roundtime()
  return true
end

local function invasion_present()
  local roster = (dr.field("room") or {}).npc_roster or {}
  for _, npc in ipairs(roster) do
    if not npc.dead
        and not data.contains(config.ignored_npcs, npc.display_name) then
      return true
    end
  end
  return false
end

function ritual_methods.sirese_seed()
  if not holy_water() then return false end
  safe_walk(config.town.gather_sirese.id, "the sirese grove")
  if invasion_present() then error("sirese grove occupied by an invasion NPC", 0) end
  while true do
    local gathered = support.command("gather seed", {
      "(?i)You find a tiny", "(?i)This is not a good", "(?i)You come up empty",
    })
    if gathered.reason ~= "match" then break end
    if gathered.pattern_index ~= 3 then break end
    dr.wait_roundtime()
  end
  dr.wait_roundtime()
  safe_walk(config.town.plant_sirese.id, "the sirese planting room")
  support.command("plant seed", { "(?i)You carefully dig a hole" })
  get_from(config.water_holder, config.supply_container)
  support.command("sprinkle " .. config.water_holder .. " on room",
    { "(?i)You sprinkle some holy water" })
  put_in(config.water_holder, config.supply_container)
  return true
end

function ritual_methods.bathe()
  safe_walk(config.town.bath.id, "the holy bath")
  for _, command in ipairs(config.town.bath.path_in or {}) do move(command) end
  for _, herb in ipairs(config.town.herbs or { "sage", "lavender" }) do
    get_from(herb, config.supply_container)
    support.command("rub my " .. herb)
    dr.wait_ms(1000)
  end
  dr.wait_regex("(?i)You wake up once more, blinking dazedly\\.", {
    scope="line", timeout_ms=0, complete_on_prompt=false })
  support.fix_standing()
  for _, command in ipairs(config.town.bath.path_out or {}) do move(command) end
  return true
end

function ritual_methods.pray_badge()
  local removed = support.command("remove pilgrim badge", {
    "(?i)You take off", "(?i)Remove what",
  })
  local worn = removed.reason == "match" and removed.pattern_index == 1
  if removed.reason ~= "match" then return true end
  if not worn and not get_any("badge") then return false end
  support.command("pray pilgrim badge")
  dr.wait_ms(2000)
  dr.wait_roundtime()
  if worn then
    support.command("wear pilgrim badge", { "(?i)You put on a|already" })
  else
    put_in("pilgrim badge", config.supply_container)
  end
  return true
end

function ritual_methods.dance()
  if not walk_to_altar_or_mat() then return false end
  local target = config.prayer_mat or ""
  while true do
    local result = support.command("dance " .. target, {
      "(?i)flawless performance to those on high|In your condition|Your dance reaches its conclusion",
      "(?i)You begin to dance|Your actions grow|Your dance|but you falt",
    })
    if result.reason == "match" and result.pattern_index == 1 then return true end
    dr.wait_ms(1000); dr.wait_roundtime(); support.fix_standing()
  end
end

function ritual_methods.incense()
  if not walk_to_altar_or_mat() then return false end
  get_any(config.flint_lighter)
  local incense = item_inside("burnt incense", config.supply_container)
    and "burnt incense" or "incense"
  get_from(incense, config.supply_container)
  local dropped = false
  if not item_exists("flint") then
    support.command("lower my incense to ground", { ".*" })
    get_from("flint", config.supply_container)
    dropped = true
  end
  while true do
    local lit = support.command("light my incense with flint", {
      "(?i)nothing happens", "(?i)bursts into flames", "(?i)much too dark",
    })
    if lit.reason ~= "match" then break end
    if lit.pattern_index ~= 1 then break end
    dr.wait_roundtime()
  end
  dr.wait_roundtime()
  if dropped then
    put_in("flint", config.supply_container)
    support.command("get my incense", { "(?i)^You", "(?i)What were" })
  end
  support.command("wave incense at " .. (config.prayer_mat or "altar"))
  support.command("snuff incense")
  put_in("incense", config.supply_container)
  support.empty_hands()
  dr.wait_ms(1000)
  return true
end

function ritual_methods.wine()
  if not walk_to_altar_or_mat() then return false end
  if not get_from("wine", config.supply_container) then return false end
  if config.prayer_mat then
    support.fix_standing()
    support.command("kneel " .. config.prayer_mat, { "(?i)You humbly kneel" })
  end
  bless("wine")
  local result = support.command("pour wine on "
    .. (config.prayer_mat or "altar"), {
      "(?i)You quietly pour", "(?i)Pour what",
    })
  support.fix_standing()
  put_in("wine", config.supply_container)
  return result.reason == "match" and result.pattern_index == 1
end

function ritual_methods.recite_prayer()
  safe_walk(config.town.altar.id, "the altar for recitation")
  support.command("recite Meraud, power the holy fires that unleash my righteous vengeance;Chadatru, guide my sword to swing in justice;Everild, give me the power to conquer my enemies;Truffenyi, let me not lose sight of compassion and mercy;Else, I will become like those I despise;Urrem'tier, receive into your fetid grasp these wicked souls;May the Tamsine's realms never know their evil ways again;May all the Immortals guide your faithful soldier " .. dr.character() .. ".")
  dr.wait_ms(1000)
  dr.wait_roundtime()
  return true
end

function ritual_methods.clean_altar()
  if not holy_water() then return false end
  safe_walk(config.town.altar.id, "the altar to clean")
  get_from(config.water_holder, config.supply_container)
  local result = support.command("clean altar with holy water", { "(?i)Roundtime" })
  dr.wait_regex("(?i)You finish your job", {
    scope="line", timeout_ms=0, complete_on_prompt=false })
  put_in(config.water_holder, config.supply_container)
  dr.wait_roundtime()
  return true
end

function ritual_methods.kiss_altar()
  if not walk_to_altar_or_mat() then return false end
  if config.prayer_mat then
    support.fix_standing()
    support.command("kneel " .. config.prayer_mat, { "(?i)You humbly kneel" })
  else
    support.command("kneel", { "(?i)You kneel down|Subservient type" })
  end
  local result = support.command("kiss " .. (config.prayer_mat or "altar"),
    { "(?i)You bend forward to kiss" })
  support.fix_standing()
  return result.reason == "match"
end

function ritual_methods.clean_anloral()
  local aspect = favor_aspect()
  if not aspect then return false end
  local description = aspect .. " pin"
  local looked = support.command("look my " .. description, {
    "(?i)It is clean|I could not find",
    "(?i)A thin layer of dust|streaks of clumped dust|thickly caked grime",
  })
  if looked.reason ~= "match" or looked.pattern_index ~= 2 then return false end
  if not holy_water() then return false end
  get_from(config.water_holder, config.supply_container)
  support.command("clean " .. description .. " with holy water", {
    "(?i)You pour some holy water|The immaculate anloral",
    "(?i)You need to be holding|That doesn't appear",
  })
  dr.wait_roundtime()
  put_in(config.water_holder, config.supply_container)
  return true
end

function ritual_methods.embarass_myself()
  if not item_inside("parchment", config.supply_container) then return false end
  safe_walk(config.safe_room, "the safe room for the golden parchment")
  get_from("golden parchment", config.supply_container)
  support.command("invoke my parchment")
  dr.wait_regex("(?i)You conclude", {
    scope="line", timeout_ms=0, complete_on_prompt=false })
  put_in("golden parchment", config.supply_container)
  return true
end

local function watch_has(name, phrase)
  local value = dr.watch.get(name)
  if not value or value.reason ~= "match" then return false end
  return not phrase or string.find(string.lower(tostring(value.match or "")),
    string.lower(phrase), 1, true) ~= nil
end

local function can_commune()
  if #communes == 0 then return false end
  local value = dr.watch.get("theurgy-commune")
  if not value or value.reason ~= "match" then return true end
  return watch_has("theurgy-commune",
    "fully prepared to seek assistance from the Immortals once again")
end

local function hand_snapshot()
  local hands = dr.hands()
  return tostring(hands.right.text or "") .. tostring(hands.left.text or "")
end

local function kick_pile()
  support.fix_standing()
  local found = false
  for _, object in ipairs((dr.field("room") or {}).object_roster or {}) do
    if string.find(string.lower(tostring(object.display_name or "")),
        "pile", 1, true) then found = true; break end
  end
  if not found then return false end
  local result = support.command("kick pile", {
    "(?i)I could not find",
    "(?i)take a step back and run up to",
    "(?i)Now what did the .* ever do to you",
    "(?i)You lean back and kick your feet",
  })
  return result.reason == "match" and result.pattern_index == 2
end

local function forage(item, tries)
  local before = hand_snapshot()
  tries = tries or 5
  while before == hand_snapshot() do
    if tries <= 0 then return false end
    tries = tries - 1
    local result = support.command("forage " .. item, {
      "(?i)Roundtime",
      "(?i)The room is too cluttered to find anything here",
      "(?i)You really need to have at least one hand free to forage properly",
      "(?i)You survey the area and realize that any foraging efforts would be futile",
    })
    if result.reason ~= "match" then return false end
    if result.pattern_index == 2 and not kick_pile() then return false end
    if result.pattern_index == 3
        and not equipment.drci_stow_hand("right") then return false end
    if result.pattern_index == 4 then return false end
    dr.wait_roundtime()
  end
  return true
end

function commune_methods.commune_eluned()
  safe_walk(config.town.dirt_foraging.id, "the Eluned commune room")
  if not forage("dirt", 5) then return false end
  get_from(config.water_holder, config.supply_container)
  local result = support.command("commune eluned", {
    "(?i)completed this commune too recently|You struggle to commune|attempted a commune too recently",
    "(?i)You grind some dirt in your fist",
  })
  put_in(config.water_holder, config.supply_container)
  local hands = dr.hands()
  if (not hands.left.empty and string.find(string.lower(hands.left.text), "dirt", 1, true))
      or (not hands.right.empty and string.find(string.lower(hands.right.text), "dirt", 1, true)) then
    support.command("drop dirt", { "(?i)You drop some|aren't holding|What were" })
  end
  return result.reason == "match" and result.pattern_index == 2
end

function commune_methods.commune_tamsine()
  if not holy_water() then return false end
  dr.wait_ms(1000); dr.wait_roundtime()
  get_from(config.water_holder, config.supply_container)
  support.command("sprinkle " .. config.water_holder .. " on " .. dr.character(),
    { "(?i)You sprinkle yourself", "(?i)Sprinkle what" })
  local result = support.command("commune tamsine", {
    "(?i)completed this commune too recently|You struggle to commune|attempted a commune too recently",
    "(?i)You feel warmth spread throughout your body",
  })
  put_in(config.water_holder, config.supply_container)
  return result.reason == "match" and result.pattern_index == 2
end

function commune_methods.commune_truffenyi()
  support.empty_hands()
  local offered = nil
  if item_inside("taffelberries", config.supply_container) then
    offered = "taffelberries"
    get_from(offered, config.supply_container)
  elseif data.knows(config, "Glythtide's Gift") then
    complete_or_interrupt_research()
    dr.watch.add("theurgy-gg-drink", {
      { pattern="(?i)hearty chuckle as .*?(?<item>\\w+) appears in your (?:right|left) hand!" },
      { pattern="(?i)Both your hands are full!" },
    })
    local casted = dr.spells.cast({ name="Glythtide's Gift", abbrev="gg",
      mana=5, prep_time=2, cast="cast drink" }, {})
    local value = dr.watch.get("theurgy-gg-drink")
    if casted and value and value.reason == "match"
        and not string.find(string.lower(tostring(value.match or "")),
          "both your hands are full", 1, true) then
      offered = value.named and value.named.item
    end
    dr.watch.remove("theurgy-gg-drink")
    if not offered then return false end
    continue_research()
  else
    return false
  end
  support.command("commune truffenyi", {
    "(?i)completed this commune too recently|You struggle to commune|attempted a commune too recently",
    "(?i)The power of Truffenyi has answered your prayer",
  })
  dr.wait_ms(1000)
  local hands = dr.hands()
  if not hands.right.empty
      and string.find(string.lower(hands.right.text), "orb", 1, true) then
    support.command("drop orb")
    return true
  end
  if offered == "taffelberries" then
    support.command("get taffelberries")
    put_in("taffelberries", config.supply_container)
  else
    support.command("drop " .. offered, { "(?i)You drop", "(?i)What were|aren't holding" })
  end
  return false
end

function commune_methods.commune_kertigen()
  if item_inside("holy oil", config.supply_container) then
    get_from("holy oil", config.supply_container)
  elseif data.knows(config, "Bless") then
    get_from("some oil", config.supply_container)
    bless("oil", "cast oil")
  else
    return false
  end
  local hands = dr.hands()
  if hands.right.empty
      or not string.find(string.lower(hands.right.text), "holy oil", 1, true) then
    support.empty_hands()
    return false
  end
  support.command("sprinkle oil on " .. dr.character(), {
    "(?i)You sprinkle yourself", "(?i)Sprinkle what",
  })
  put_in("oil", config.supply_container)
  local result = support.command("commune kertigen", {
    "(?i)completed this commune too recently|You struggle to commune|attempted a commune too recently",
    "(?i)The thick smell of ozone fills your nostrils",
  })
  return result.reason == "match" and result.pattern_index == 2
end

local function perform_next_commune()
  for _ = 1, #communes do
    if not can_commune() then return false end
    local action = table.remove(communes, 1)
    communes[#communes + 1] = action
    if not watch_has("theurgy-" .. action.name) then
      support.empty_hands()
      local supplies = true
      for _, item in ipairs(action.items or {}) do
        if count_item(item) == 0 then supplies = false; break end
      end
      if supplies and commune_methods[action.method]() then return true end
    end
  end
  return false
end

local function opening_prayer()
  dr.wait_roundtime()
  if config.favor_god then
    support.command("pray " .. config.favor_god, {
      "(?i)" .. config.favor_god
        .. "|Lady of healing|reward of hard effort|sign with your hand|god of the Void|bane of accursed|blessing be upon your love|honorable and true|glory shine on us|fire across the lands|madness and pain|floods strike down|Lady of supreme beauty",
    })
  else
    support.command("pray meraud", { "(?i)meraud" })
  end
  dr.wait_roundtime()
end

local function install_watches()
  watch("theurgy-commune", {
    "fully prepared to seek assistance from the Immortals once again",
    "You will not be able to open another divine conduit yet",
    "You grind some dirt in your fist", "You feel warmth spread throughout your body",
    "The power of Truffenyi has answered your prayer",
    "The thick smell of ozone fills your nostrils",
    "You stop as you realize that you have attempted a commune too recently in the past.",
  })
  watch("theurgy-eluned", {
    "You grind some dirt in your fist", "The waters of Eluned are still in your thoughts" })
  watch("theurgy-tamsine", {
    "You feel warmth spread throughout your body", "You have been recently enlightened by Tamsine" })
  watch("theurgy-truffenyi", {
    "The power of Truffenyi has answered your prayer", "You are still captivated by Truffenyi's favor" })
  watch("theurgy-kertigen", {
    "The thick smell of ozone fills your nostrils", "The sounds of Kertigen's forge still ring in your ears" })
  watch("theurgy-research-done", { "^Breakthrough!" })
end

-- Graceful kill: put the physical world back — snuff burning incense,
-- stand, roll and stow the prayer mat, return devotional items to the
-- supply container, and put the prayer chain back where it lived.
-- Yield-capable: this runs in the pcall catch path after the checkpoint
-- latch is set.
local function graceful_restore()
  dr.wait_roundtime()
  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    if not hands[side].empty and string.find(
        string.lower(tostring(hands[side].text or "")), "incense", 1, true) then
      support.command("snuff my incense", {
        "(?i)You snuff|goes out", "(?i)Snuff what|What were you referring",
      })
    end
  end
  support.fix_standing()
  roll_prayer_mat()
  if chain_out_worn ~= nil then
    local held = dr.items.held("chain", 1000)
    if held then replace_prayer_chain(chain_out_worn) end
  end
  hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    local noun = tostring(hands[side].noun or "")
    if not hands[side].empty and noun ~= "" then
      put_in(noun, config.supply_container)
    end
  end
end

local ok, outcome = pcall(function()
  local ready, why = dr.skills.ensure()
  if not ready then error(tostring(why), 0) end
  install_watches()
  opening_prayer()
  buy_supplies()
  while #rituals > 0
      and (config.threshold <= 0
        or support.mindstate("Theurgy") < config.threshold) do
    if not perform_next_commune() then
      local action = table.remove(rituals, 1)
      local method = ritual_methods[action.method]
      if method then method() end
    end
  end
  roll_prayer_mat()
  support.command("commune")
  return { ok=true, status="complete", mindstate=support.mindstate("Theurgy") }
end)

local cleanup_ok, cleanup_error = pcall(cleanup)
if not cleanup_ok then
  dr.log("***WARNING*** theurgy cleanup failed: " .. tostring(cleanup_error))
end
if ok then return outcome end
if support.graceful_stop_error(outcome) then
  local restore_ok, restore_error = pcall(graceful_restore)
  if not restore_ok then
    error("theurgy graceful restore failed: " .. tostring(restore_error)
          .. " (while unwinding: " .. tostring(outcome) .. ")", 0)
  end
  error(outcome, 0)
end
-- Say it in the window: as a standalone script this result is only
-- "finished", and a FATAL inside a commune was invisible (Tirax
-- 2026-09-27, Glythtide's Gift with no registry line).
dr.log("***FAILED*** theurgy: " .. tostring(outcome))
return { ok=false, status="failed", error=tostring(outcome) }
