local support = dr.activity_support
local context = ... or {}

local function f2p_module()
  local path = dr.paths.scripts .. "/activities/sell-loot-f2p.lua"
  local chunk, load_error = loadfile(path, "t")
  if not chunk then error("could not load F2P sell-loot support: "
                          .. tostring(load_error), 0) end
  return chunk()
end

if support.has_arg(context, "vault") then
  return f2p_module().run_vault(support)
end

local hometown = support.setting("activities.sell_town", "")
if hometown == "" then
  hometown = support.setting("character.home_town", "Crossing")
end
local argv = support.argv(context)
local arg_index = 1
if argv[1] and not tonumber(argv[1]) then
  hometown = argv[1]
  arg_index = 2
end

local town = dr.services.town(hometown)
if town and town.town == "Shard" then
  -- Services not yet consumed outside Sell Loot stay with this activity;
  -- shared destinations and identity come from dr.services.
  town.exchange = 2014102
  town.tannery = 2014542
  town.gemshop = town.normal_gemshop
  town.gem_clerks = town.normal_gemshop_npcs
  town.locksmith_clerks = { town.locksmith_npc }
end
if not town then
  error("sell-loot does not yet have shop facts for " .. tostring(hometown), 0)
end

local sell_bundle = support.setting("activities.sell_bundle", true)
-- The Trader kiosk (Brachius 2026-09-20): a hunter's full bundle goes to the
-- kiosk room first and is GIVEn to the kiosk; the owner leaves this off.
local kiosk_bundles = support.setting("activities.sell_bundle_to_kiosk", false) == true
local kiosk_room = tonumber(support.setting("activities.kiosk_room", 0)) or 0
-- The markup a seller accepts: exactly this when strict, at or below it
-- otherwise (0 takes 0%, -5% and -10%). Anything else is not our kiosk.
local kiosk_markup = tonumber(support.setting("activities.sell_kiosk_markup", 0)) or 0
local kiosk_strict = support.setting("activities.sell_kiosk_strict_markup", false) == true
local sell_pouch = support.setting("activities.sell_gem_pouch", false)
local pouch_adjective = support.setting("gem_pouch_adjective",
  support.setting("activities.gem_pouch_adjective", ""))
local pouch_noun = support.setting("gem_pouch_noun",
  support.setting("activities.gem_pouch_noun", "pouch"))
local spare_container = support.setting("activities.spare_pouch_container", "")
local spare_target = support.setting("activities.spare_pouch_target", 5)
-- Platinum kept after banking: whole platinum only (Brachius 2026-10-06).
local keep_amount = tonumber(argv[arg_index])
  or tonumber(support.setting("activities.keep_platinum", 20)) or 20
if keep_amount < 0 or keep_amount % 1 ~= 0 then
  error("FATAL: platinum kept after selling must be a whole number of platinum, not "
        .. tostring(keep_amount), 0)
end
if argv[arg_index + 1] and string.lower(argv[arg_index + 1]) ~= "platinum" then
  error("FATAL: sell-loot keeps platinum only; '" .. argv[arg_index + 1]
        .. "' is not platinum", 0)
end
local skip_bank = support.setting("activities.sell_skip_bank", false)
local skip_exchange = support.setting("activities.sell_skip_exchange", false)
-- Which foreign currencies to exchange (Brachius 2026-09-22): "all" is the old
-- behavior and wins over the three boxes; otherwise only the checked ones.
-- The town's own currency is never exchanged. Jang banks his Kronars in
-- Shard as they are and saves the exchange fee.
local exchange_all = support.setting("activities.sell_exchange_all", true) == true
local exchange_wanted = {
  kronars = support.setting("activities.sell_exchange_kronars", false) == true,
  lirums = support.setting("activities.sell_exchange_lirums", false) == true,
  dokoras = support.setting("activities.sell_exchange_dokoras", false) == true,
}
local skip_pouch_close = support.setting(
  "activities.sell_skip_pouch_close", false)
local sell_metals = support.setting(
  "activities.sell_metals_and_stones", false)
local metal_containers = support.split(support.setting(
  "activities.sell_metals_and_stones_containers", ""))
local autoloot_container = support.setting("activities.autoloot_container", "")
local autoloot_metals = support.setting("activities.autoloot_metals", false)
local ignored_materials = support.split(support.setting(
  "activities.sell_ignored_metals_and_stones", ""))
local sell_traps = support.setting("activities.sell_traps", false)
local component_container = support.setting(
  "activities.pick_component_container", "")
local bankbot_enabled = support.setting("activities.bankbot_enabled", false)
local bankbot_name = support.setting("activities.bankbot_name", "")
local bankbot_room = tonumber(support.setting(
  "activities.bankbot_room", 0)) or 0
-- Platinum-denominated (user convention 2026-08-22): every Studio money
-- field is local platinum; copper exists only at the payment boundary.
local bankbot_keep = (tonumber(support.setting(
  "activities.bankbot_keep_platinum", 0)) or 0) * 10000

if sell_metals and autoloot_metals and autoloot_container ~= "" then
  local found = false
  for _, container in ipairs(metal_containers) do
    if container == autoloot_container then found = true end
  end
  if not found then metal_containers[#metal_containers + 1] = autoloot_container end
end

local MATERIALS = {
  "brass", "bronze", "copper", "covellite", "iron", "lead", "nickel",
  "oravir", "pewter", "silver", "steel", "tin", "zinc", "agonite",
  "aldamdin", "animite", "audrualm", "coralite", "damite", "darkstone",
  "electrum", "glaes", "haledroth", "haralun", "icesteel", "indurium",
  "kadepa", "kelpzyte", "kertig", "kiralan", "loimic", "lumium",
  "muracite", "niello", "niniam", "orichalcum", "platinum", "quelium",
  "silversteel", "telothian", "tomiek", "tyrium", "vardite", "gold",
  "yellow gold", "alabaster", "andesite", "basalt", "breccia", "dolomite",
  "gabbro", "granite", "jade", "limestone", "marble", "obsidian", "onyx",
  "pumice", "quartzite", "sandstone", "schist", "serpentine", "soapstone",
  "travertine", "anjisis", "belzune", "blackwater jet", "diamondique",
  "felstone", "fulginode", "senci", "xenomite",
}

local function list_has(values, wanted)
  wanted = string.lower(tostring(wanted or ""))
  for _, value in ipairs(values or {}) do
    if string.lower(tostring(value)) == wanted then return true end
  end
  return false
end

local function release_invisibility()
  dr.spells.release_invisibility()
end

-- DRRoom.npcs.include?(clerk): exact NPC noun, like Lich.
local function room_has_npc(name)
  return support.room_has_npc(name)
end

local function wait_for_clerk(candidates)
  if #candidates == 1 then return candidates[1] end
  for attempt = 1, 5 do
    for _, name in ipairs(candidates) do
      if room_has_npc(name) then return name end
    end
    if attempt < 5 then
      dr.log("[sell-loot] no gem clerk present (attempt " .. attempt
             .. "/5); waiting 60 seconds for the rotation")
      dr.wait_ms(60000)
    end
  end
  dr.log("[sell-loot] no configured gem clerk appeared after 5 attempts; skipping gem sales")
  return nil
end

local function wealth_total()
  -- `wealth <currency>` answers with the one "(N copper <Currency>)" line
  -- (bare WEALTH is one chunk holding every currency); no line = FATAL.
  local copper, why = dr.money.wealth_copper(town.currency_label or town.currency)
  if copper == nil then
    error("FATAL: sell-loot could not read WEALTH: " .. tostring(why), 0)
  end
  return copper
end

-- Interrupt-state flags: what a kill mid-run would strand. Declared
-- here so every function below can set them; the restore/stop handlers
-- registered further down read them.
local tip_pending = false
local bundle_out = false
local pouch_open = false
local component_out = false

local function give_bankbot(keep)
  if bankbot_name == "" or bankbot_room <= 0 then
    error("bankbot is enabled but its name or room is not configured", 0)
  end
  local amount = wealth_total() - (tonumber(keep) or 0)
  if amount <= 0 then return false end
  support.walk(bankbot_room, "the bankbot")
  local players = tostring((dr.field("room") or {}).players or "")
  if not support.roster_has(players, bankbot_name) then
    dr.log("[sell-loot] bankbot " .. bankbot_name .. " is not present; skipping")
    return false
  end
  local offered = support.command("tip " .. bankbot_name .. " " .. amount
    .. " " .. town.currency, {
    "(?i)You offer", "(?i)I don't know who|should keep every bronze"
      .. "|tip offer outstanding|already has a tip offer pending"
      .. "|don't have that much",
  })
  if offered.reason ~= "match" or offered.pattern_index ~= 1 then return false end
  tip_pending = true
  local answer = dr.wait_regex({
    "(?i)accepts your tip", "(?i)declines your tip|tip offer .* expired",
  }, { scope = "line", timeout_ms = 120000, complete_on_prompt = false })
  tip_pending = false
  return answer.reason == "match" and answer.pattern_index == 1
end

if not support.empty_hands() then error("sell-loot requires empty hands", 0) end

-- The restore handler puts stranded state back with verified commands
-- on the graceful unwind; the stop handler is the blind-send backstop
-- for hard stops.
dr.activities.set_restore_handler(function()
  dr.wait_roundtime()
  if tip_pending then
    support.command("cancel tip", {
      "(?i)^You cancel your offer",
      "(?i)no tip offers? outstanding|don't have a tip offer"
        .. "|do not have a tip offer|aren't offering anyone a tip",
    })
    tip_pending = false
  end
  if bundle_out then
    local worn = support.command("wear my bundle", {
      "(?i)You wear|You sling|You attach|You drape|You put .*bundle",
      "(?i)Wear what|can't wear|What were you referring",
    })
    if worn.reason ~= "match" or worn.pattern_index ~= 1 then
      error("could not re-wear the skin bundle", 0)
    end
    bundle_out = false
  end
  if component_out then
    local worn = support.command("wear my " .. component_container, {
      "(?i)You attach|already wearing",
      "(?i)Wear what|What were you referring",
    })
    if worn.reason ~= "match" or worn.pattern_index ~= 1 then
      error("could not re-wear " .. component_container, 0)
    end
    component_out = false
  end
  if pouch_open and not skip_pouch_close then
    dr.activity_support.command("close my " .. pouch_adjective .. " " .. pouch_noun)
    pouch_open = false
  end
end)

dr.activities.set_stop_handler(function()
  if tip_pending then dr.send("cancel tip") end
  if bundle_out then dr.send("wear my bundle") end
  if component_out then dr.send("wear my " .. component_container) end
  if pouch_open and not skip_pouch_close then
    dr.send("close my " .. pouch_adjective .. " " .. pouch_noun)
  end
end)

-- Selling the bundle to the Trader kiosk (Brachius 2026-09-20). Every send
-- waits on a line the game says only to us and stops on anything else:
--   remove my bundle -> "You remove a tight bundle from your shoulders."
--   give kiosk       -> the quote ("...will purchase the bundle for ...
--                       based on the markdown of -10%") + the 10-second
--                       confirm; the number in the quote is the kiosk's
--                       markup, checked against the accepted setting
--   give kiosk       -> the sale ("You place your bundle into the
--                       crystalline kiosk ... Retrieving your now empty bundle")
--   wear my bundle   -> "You drape a lumpy bundle around your shoulders."
-- No rope comes back; the bundle keeps its settings. A partial sale
-- ("Partial acquisition authorized"), an empty reserve ("Acquisition
-- cannot proceed"), no kiosk in the room ("What were you referring
-- to?") or a markup outside the accepted range means the hunter cannot
-- sell here: the bundle stays in hand and goes to the furrier as always.
-- The kiosk being short is the Trader's problem, never a stop for the
-- hunter. No STUDY: the quote itself shows the markup (Brachius 2026-09-20).
-- A bundle worth under 1 gold ("The assessed value of this asset is within
-- range of empty-null ... minimum of 1 gold Kronar", live 2026-09-22) is
-- not worth the furrier either: the bundle goes back on, skins kept, and
-- the bundle sale is skipped (Brachius 2026-09-22).
local KIOSK_PARTIAL = "(?i)Partial acquisition authorized"
local KIOSK_WORTHLESS = "(?i)The assessed value of this asset is within range of empty-null"
local KIOSK_DRY = "(?i)Acquisition cannot proceed without additional allocation"
-- The game's bare GIVE answer, when no kiosk stands there (Draegoth 2026-11-05):
-- "What is it you're trying to give?"
local KIOSK_ABSENT = "(?i)^What were you referring to\\?|^I could not find what you were referring to|^What is it you're trying to give\\?"
local KIOSK_QUOTE = "(?i)The crystalline kiosk will purchase the bundle for .*Kronars based on the mark(?:up|down) of (-?\\d+)%"
local KIOSK_SALE = "(?i)You place your bundle into the crystalline kiosk"

local function kiosk_stop(step, result)
  error("give kiosk (" .. step .. ") got no known answer within 15 s (" .. tostring(result.reason)
        .. "); the game printed something sell-loot does not know. Stopping.", 0)
end

-- Accepted: exactly the setting when strict, at or below it otherwise
-- (0 takes 0%, -5% and -10%). Anything else is not our kiosk.
local function markup_accepted(markup)
  if kiosk_strict then return markup == kiosk_markup end
  return markup <= kiosk_markup
end

-- Returns "sold", "furrier" or "keep" (worth under 1 gold: wear it back
-- on, sell nothing); an unknown answer stops.
local function give_bundle_to_kiosk()
  local quote = support.command("give kiosk", {
    KIOSK_PARTIAL, KIOSK_DRY, KIOSK_ABSENT, KIOSK_QUOTE, KIOSK_WORTHLESS,
  })
  if quote.reason ~= "match" then kiosk_stop("quote", quote) end
  if quote.pattern_index == 5 then
    dr.log("[sell-loot] the kiosk says the bundle is worth under 1 gold; keeping the skins, not selling the bundle")
    return "keep"
  elseif quote.pattern_index == 1 then
    dr.log("[sell-loot] the kiosk can only pay for part of the bundle; selling it at the furrier")
    return "furrier"
  elseif quote.pattern_index == 2 then
    dr.log("[sell-loot] the kiosk's reserve is under 1 gold; selling the bundle at the furrier")
    return "furrier"
  elseif quote.pattern_index == 3 then
    dr.log("[sell-loot] no kiosk in room " .. kiosk_room .. "; selling the bundle at the furrier")
    return "furrier"
  end
  local markup = tonumber(quote.captures and quote.captures[2])
  if markup == nil then
    error("the kiosk quote showed a markup sell-loot could not read: " .. tostring(quote.match), 0)
  end
  if not markup_accepted(markup) then
    dr.log("[sell-loot] the kiosk's markup is " .. markup .. "%, "
           .. (kiosk_strict and "not the " or "above the ") .. kiosk_markup
           .. "% accepted; not our kiosk, selling the bundle at the furrier")
    return "furrier"
  end
  -- The confirm: the same command again, within 10 seconds of the quote.
  local sale = support.command("give kiosk", {
    KIOSK_PARTIAL, KIOSK_DRY, KIOSK_ABSENT, KIOSK_QUOTE, KIOSK_SALE, KIOSK_WORTHLESS,
  })
  if sale.reason ~= "match" then kiosk_stop("confirm", sale) end
  if sale.pattern_index ~= 5 then
    -- Short between the two gives, vanished, or a re-quote (a second kiosk
    -- with another markup in the room): not sold here, the furrier takes it.
    dr.log("[sell-loot] the kiosk did not buy on the confirm (" .. tostring(sale.match) .. "); selling the bundle at the furrier")
    return "furrier"
  end
  dr.wait_roundtime()
  return "sold"
end

local sold_bundle = false
if sell_bundle then
  local count = support.command("count my bundle", {
    "(?i)You flip through .* bundle and find (\\d+) skins? in it",
    "(?i)I could not find|no skins"
  })
  local skins = count.reason == "match" and count.pattern_index == 1
    and tonumber(count.captures and count.captures[2]) or 0
  if skins > 0 and kiosk_bundles then
    if kiosk_room <= 0 then
      error("selling bundles to the kiosk is on but the Trader kiosk room is not set", 0)
    end
    support.walk(kiosk_room, "the Trader kiosk")
    release_invisibility()
    local removed = support.command("remove my bundle", {
      -- "from your shoulders" (Braxa), "from your belt", "from around your
      -- waist" (Matza): the placement varies, the shape does not (2026-09-20)
      "(?i)^You remove .*bundle from ",
      "(?i)^Remove what\\?|^What were you referring to\\?",
    })
    if removed.reason ~= "match" or removed.pattern_index ~= 1 then
      error("could not remove the bundle for the kiosk: " .. tostring(removed.match or removed.reason), 0)
    end
    bundle_out = true
    local kiosk_result = give_bundle_to_kiosk()
    if kiosk_result == "sold" or kiosk_result == "keep" then
      local worn = support.command("wear my bundle", {
        -- the game's wear lines for the bundle: "You drape ... around your
        -- shoulders", "You attach ... to your belt", "You put ... around your
        -- waist" (Matza 2026-09-20)
        "(?i)^You (?:drape|attach|sling|wear|put) .*bundle",
        "(?i)^Wear what\\?|can't wear|^What were you referring to\\?",
      })
      if worn.reason ~= "match" or worn.pattern_index ~= 1 then
        error("could not wear the bundle again after the kiosk sale: " .. tostring(worn.match or worn.reason), 0)
      end
      bundle_out = false
      sold_bundle = kiosk_result == "sold"
      skins = 0
    end
  end
  if skins > 0 then
    support.walk(town.tannery, "the tannery")
    release_invisibility()
    local removed
    if bundle_out then
      -- Already in hand: the kiosk was not there.
      removed = { reason = "match", pattern_index = 1 }
    else
      removed = support.command("remove my bundle", {
        "(?i)You remove|You sling|You take", "(?i)Remove what|What were"
      })
    end
    if removed.reason == "match" and removed.pattern_index == 1 then
      bundle_out = true
      -- Anchored on the second person (user law 2026-09-07: nothing may
      -- match what someone else is doing). The tanner's reply to US ends
      -- "...then hands you N Dokoras, along with your rope"; the reply to
      -- another seller at the same counter ends "hands Edryn some coins".
      -- Lich's bare "sorts through it" took Edryn's line as Dehaka's sale,
      -- read the hands while the bundle was still there, sent
      -- `wear #<sold bundle>` -> "Wear what?", and never stowed the rope.
      local sold = support.command("sell my bundle", {
        "(?i)(?:ponders over the bundle|sorts through it|gives it a close inspection"
          .. "|takes the bundle).*\\byou\\b",
        "(?i)worthless thing|not interested"
      })
      sold_bundle = sold.reason == "match" and sold.pattern_index == 1
    end
    local hands = dr.hands()
    for _, side in ipairs({ "right", "left" }) do
      local hand = hands[side]
      if not hand.empty and hand.noun == "rope" then
        support.command("stow #" .. hand.id, {
          "(?i)You put|You stow|You tuck|You sling", "(?i)Stow what"
        })
      elseif not hand.empty and hand.noun == "bundle" then
        local worn = support.command("wear #" .. hand.id, {
          "(?i)You wear|You sling|You attach", "(?i)Wear what|can't wear"
        })
        if worn.reason ~= "match" or worn.pattern_index ~= 1 then
          dr.activity_support.command("stow #" .. hand.id)
        end
      end
    end
    bundle_out = false
  end
end

local gems_sold = 0
if sell_pouch then
  if pouch_adjective == "" then
    error("gem-pouch selling is enabled but its adjective is blank", 0)
  end
  local pouch = pouch_adjective .. " " .. pouch_noun
  local opened = support.command("open my " .. pouch, {
    "(?i)You open|already open", "(?i)tied off|What were you referring"
  })
  if opened.reason == "match" and opened.pattern_index == 1 then
    pouch_open = true
    support.walk(town.gemshop, "the gemshop")
    release_invisibility()
    local clerk = wait_for_clerk(town.gem_clerks)
    while clerk do
      local got = support.command("get gem from my " .. pouch, {
        "(?i)You get", "(?i)What were you referring|I could not find"
      })
      if got.reason ~= "match" then error("gem retrieval failed", 0) end
      if got.pattern_index == 2 then break end
      local hand = dr.items.held(nil, 2000)
      if not hand then error("a gem was retrieved but no hand changed", 0) end
      -- "takes the" alone could be the clerk taking ANOTHER seller's gem;
      -- require the second person on that variant too (user law 2026-09-07).
      local sold = support.command("sell #" .. hand.id .. " to " .. clerk, {
        "(?i)You sell|hands you|offers you|takes the .*\\byou\\b",
        "(?i)I could not find|not interested|Sell to whom"
      })
      if sold.reason ~= "match" or sold.pattern_index ~= 1 then
        error("no gemshop clerk accepted " .. hand.text, 0)
      end
      gems_sold = gems_sold + 1
    end
    if not skip_pouch_close then dr.activity_support.command("close my " .. pouch) end
    pouch_open = false
  end
end

local function material_items(container)
  local listing = dr.commands.read("rummage my " .. container, "(?i)^You rummage through", {
    failure = "(?i)I could not find what you were referring to|What were you referring to",
  })
  local items = {}
  local seen = {}
  for _, line in ipairs(listing.lines or {}) do
    local lower = string.lower(line)
    for _, material in ipairs(MATERIALS) do
      if not list_has(ignored_materials, material)
          and string.find(lower, string.lower(material), 1, true) then
        for _, noun in ipairs({ "nugget", "bar" }) do
          if dr.match("(?i)\\b" .. material .. " " .. noun .. "\\b", line) then
            local item = material .. " " .. noun
            if not seen[item] then
              seen[item] = true
              items[#items + 1] = item
            end
          end
        end
      end
    end
  end
  return items
end

local metals_sold = 0
if sell_metals then
  for _, container in ipairs(metal_containers) do
    local items = material_items(container)
    if #items > 0 then
      support.walk(town.gemshop, "the gemshop for metals and stones")
      release_invisibility()
      local clerk = wait_for_clerk(town.gem_clerks)
      if clerk then
        for _, item in ipairs(items) do
          while true do
            local got = support.command("get my " .. item .. " from my " .. container, {
              "(?i)You get|You pick", "(?i)What were|I could not find",
            })
            if got.reason ~= "match" or got.pattern_index ~= 1 then break end
            local hand = dr.items.held(nil, 2000)
            if hand then
              local sold = support.command("sell #" .. hand.id .. " to " .. clerk, {
                "(?i)You sell|hands you|offers you|takes the .*\\byou\\b",
                "(?i)not interested|I could not find|Sell to whom",
              })
              if sold.reason == "match" and sold.pattern_index == 1 then
                metals_sold = metals_sold + 1
              else
                error("gem clerk did not buy " .. hand.text, 0)
              end
            end
          end
        end
      end
    end
  end
end

local traps_sold = false
-- Guild from the engine's INFO bootstrap, never configuration.
local char_info = dr.char_info and dr.char_info() or {}
local guild = tostring(char_info.guild or "")
if sell_traps and guild == "Thief" and component_container ~= "" then
  local looked = support.command("look in my " .. component_container, {
    "(?i)There is nothing in there", "(?i)you see",
  })
  if looked.reason == "match" and looked.pattern_index == 2 then
    release_invisibility()
    local removed = support.command("remove my " .. component_container, {
      "(?i)You remove", "(?i)What were|aren't wearing|Remove what",
    })
    if removed.reason == "match" and removed.pattern_index == 1 then
      component_out = true
      support.walk(town.locksmith, "the locksmith for trap components")
      for _ = 1, 5 do
        local players = tostring((dr.field("room") or {}).players or "")
        if players == "" then break end
        dr.wait_ms(5000)
      end
      local clerk = town.locksmith_clerks[1]
      local sold = support.command("give my " .. component_container
        .. " to " .. clerk, {
        "(?i)hands it back to you along with some coins",
        "(?i)There's nothing in there|What is it you're trying to give"
          .. "|not interested in|doesn't appear to be interested"
          .. "|I don't have that in stock right now",
      })
      traps_sold = sold.reason == "match" and sold.pattern_index == 1
      support.command("wear my " .. component_container, {
        "(?i)You attach|already wearing", "(?i)Wear what",
      })
      component_out = false
    end
  end
end

local pouches_bought = 0
if spare_container ~= "" and pouch_adjective ~= "" and spare_target > 0 then
  -- Lich DRCI.count_items_in_container: block on the rummage response
  -- itself, never on a prompt — async room text races a prompt-completed
  -- rummage and the count comes back empty.
  local listing = support.command("rummage /C pouch in my " .. spare_container, {
    "(?i)^You rummage .*", "(?i)That would accomplish nothing",
  })
  local current = 0
  if listing.reason == "match" and listing.pattern_index == 1 then
    -- Color anywhere in the entry ("plain linen gem pouch"), shared with
    -- pick's box-pouch count (2026-09-13).
    current = dr.equipment.count_gem_pouches(
      listing.text or listing.match or "", pouch_adjective)
  end
  if current < spare_target then
    -- The pouch's color decides the shop (user 2026-09-13): plain colors
    -- at the town gem shop, fancy ones at the nearest financed shop.
    local shop, shop_error = dr.services.pouch_shop_for(pouch_adjective,
                                                        { town = hometown })
    if not shop then
      error("cannot restock spare pouches: " .. tostring(shop_error), 0)
    end
    support.walk(shop.room, "the " .. shop.shop .. " gem shop for spare pouches")
    release_invisibility()
    local clerk = wait_for_clerk(shop.npcs)
    if not clerk then error("no gemshop clerk available for spare pouches", 0) end
    for _ = current + 1, spare_target do
      local bought = support.command("ask " .. clerk .. " for "
                               .. shop.ask .. " pouch", {
        "(?i)hands you|gives you|You accept|You take",
        "(?i)I could not find|Ask whom|not here"
      })
      if bought.reason ~= "match" or bought.pattern_index ~= 1 then
        error("could not buy a spare " .. pouch_adjective .. " pouch", 0)
      end
      local stored = support.command("put my pouch in my " .. spare_container, {
        "(?i)You put|You drop", "(?i)no room|too full|What were"
      })
      if stored.reason ~= "match" or stored.pattern_index ~= 1 then
        error("could not store a spare pouch in " .. spare_container, 0)
      end
      pouches_bought = pouches_bought + 1
    end
  end
end

-- Preserve Lich ordering: exchange before the selected banking path.
if not skip_exchange then
  support.walk(town.exchange, "the coin exchange")
  release_invisibility()
  local local_currency = string.lower(tostring(town.currency))
  for _, currency in ipairs({ "kronars", "dokoras", "lirums" }) do
    if currency ~= local_currency
        and (exchange_all or exchange_wanted[currency]) then
      -- Native sell-loot blindly fputs every foreign currency.  The
      -- exchanger's success/refusal text is intentionally irrelevant: fput
      -- only handles roundtime rebuffs and returns at the prompt, so a tiny
      -- balance can be left for a later run without a matcher timeout.
      support.command("exchange all " .. currency .. " for " .. town.currency)
    end
  end
end

if skip_bank and not bankbot_enabled then
  return { ok = true, status = "complete", sold_bundle = sold_bundle,
           gems_sold = gems_sold, metals_sold = metals_sold,
           traps_sold = traps_sold, pouches_bought = pouches_bought,
           bank_skipped = true }
elseif bankbot_enabled and support.setting("character.subscription_tier", "standard") ~= "f2p" then
  give_bankbot(bankbot_keep)
elseif support.setting("character.subscription_tier", "standard") == "f2p" then
  local result = f2p_module().run_client(support, {
    bank_room = town.bank,
    keep_platinum = keep_amount,
  })
  result.sold_bundle = sold_bundle
  result.gems_sold = gems_sold
  result.pouches_bought = pouches_bought
  result.metals_sold = metals_sold
  result.traps_sold = traps_sold
  return result
else
  support.walk(town.bank, "the bank")
  release_invisibility()
  if keep_amount > 0 then
    -- DEPOSIT ALL, then WITHDRAW <keep> PLATINUM; a refusal is a hard stop.
    dr.money.top_up_platinum(keep_amount)
  else
    local deposited, why = dr.money.deposit_all()
    if not deposited then error("FATAL: DEPOSIT ALL failed: " .. tostring(why), 0) end
  end
end

return { ok = true, status = "complete", sold_bundle = sold_bundle,
         gems_sold = gems_sold, metals_sold = metals_sold,
         traps_sold = traps_sold, pouches_bought = pouches_bought,
         keep_amount = keep_amount, keep_denomination = "platinum" }
