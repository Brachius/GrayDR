-- safe-room -- select PC/Empath/self/NPC/Necromancer healing routes.

local support = dr.activity_support
local context = ... or {}
local skip = support.has_arg(context, "skip") or support.has_arg(context, "s")
local force = support.has_arg(context, "force") or support.has_arg(context, "f")

local raw_config = select(1, dr.configuration.activity(
  "activities.safe_room_healing")) or {}
local buff_config = select(1, dr.configuration.buff_configuration()) or {}
local guild = dr.configuration.text(raw_config.guild or buff_config.guild)
if guild == "" then
  return { ok = false, status = "not_configured",
    error = "safe-room has no projected guild for " .. tostring(dr.character()) }
end

local function configured(name, legacy, fallback)
  if raw_config[name] ~= nil then return raw_config[name] end
  return support.setting(legacy, fallback)
end

local function configured_list(name, legacy)
  if raw_config[name] == nil then return support.split(support.setting(legacy, "")) end
  if type(raw_config[name]) ~= "table" then
    error("activities.safe_room_healing." .. name .. " must be an ordered list", 0)
  end
  local result = {}
  for index, value in ipairs(raw_config[name]) do
    local text = dr.configuration.text(value)
    if text == "" then
      error("activities.safe_room_healing." .. name .. "[" .. index
        .. "] cannot be blank", 0)
    end
    result[#result + 1] = text
  end
  return result
end

local threshold = tonumber(configured(
  "health_threshold", "activities.saferoom_health_threshold", 7)) or 7
local safe_room = tonumber(support.setting("safe_room", 0)) or 0
local pc_room = tonumber(configured(
  "pc_room", "activities.safe_room_id", 0)) or 0
local pc_name = dr.configuration.text(configured(
  "pc_empath", "activities.safe_room_empath", ""))
local give_items = configured_list("give_items", "activities.safe_room_give")
local take_items = configured_list("take_items", "activities.safe_room_take")
local use_charm = configured(
  "use_divine_charm", "activities.heal_with_divine_charm", false) == true
local force_necro = configured(
  "force_necromancer", "activities.necro_force_safe_room", false) == true
local use_devour = configured(
  "use_devour", "activities.necro_safe_room_use_devour", false) == true
local harvest_container = dr.configuration.text(configured(
  "harvest_container", "activities.necro_harvest_container", ""))
local withdraw_platinum
if raw_config.withdraw_platinum ~= nil then
  withdraw_platinum = tonumber(raw_config.withdraw_platinum)
elseif raw_config.withdraw_amount ~= nil then
  -- Transitional read for pre-migration structured profiles. The Studio
  -- migration rewrites this copper value to platinum on save.
  withdraw_platinum = tonumber(raw_config.withdraw_amount)
  -- Rounded up to whole platinum, as the migration does (Brachius 2026-10-06).
  if withdraw_platinum then withdraw_platinum = math.ceil(withdraw_platinum / 10000) end
else
  withdraw_platinum = tonumber(support.setting(
    "activities.safe_room_withdraw_platinum", 1))
end
withdraw_platinum = withdraw_platinum or 1
-- Money is whole platinum only (Brachius 2026-10-06).
if withdraw_platinum < 1 or withdraw_platinum % 1 ~= 0 then
  error("FATAL: NPC-healing platinum must be a whole number of platinum (1 or more), not "
        .. tostring(withdraw_platinum), 0)
end
local withdraw_amount = withdraw_platinum * 10000
local devour_mana_threshold = tonumber(raw_config.devour_mana_threshold) or 40
local healer_room = tonumber(raw_config.npc_healer_room) or 2014200
local shard_bank = tonumber(raw_config.npc_bank_room) or 2014101
local bank_npc = dr.configuration.text(raw_config.npc_bank_name or "Dokoras")
local bank_currency = dr.configuration.text(raw_config.npc_currency or "copper dok")
local is_empath = guild == "Empath"
local is_necromancer = guild == "Necromancer"
if threshold < 0 or pc_room < 0 or withdraw_amount < 0
    or healer_room <= 0 or healer_room % 1 ~= 0
    or shard_bank <= 0 or shard_bank % 1 ~= 0
    or bank_npc == "" or bank_currency == ""
    or devour_mana_threshold < 0 or devour_mana_threshold > 100 then
  error("activities.safe_room_healing thresholds or rooms are invalid", 0)
end
local watch_names = { "safe-healthy", "safe-moved", "safe-idle", "safe-npc-idle" }
local playing = false

local function health_score(health)
  local score = 0
  for _, wound in ipairs(health.wounds or {}) do
    local severity = tonumber(wound.severity) or 0
    score = score + severity * severity
  end
  return score
end

local function bleeding(health)
  for _, wound in ipairs(health.bleeders or {}) do
    if tostring(wound.rate or "") ~= "(tended)" then return true end
  end
  return false
end

local function need_healing()
  local health = dr.health.check()
  if bleeding(health) or (health.poisoned and not dr.spells.active()["Devour"]) then
    dr.log("***STATUS*** Bleeding: " .. tostring(bleeding(health))
      .. ", poison: " .. tostring(health.poisoned == true))
    return true, health
  end
  if #(health.wounds or {}) == 0 then
    dr.log("***STATUS*** No wounds, skipping healing")
    return false, health
  end
  local score = health_score(health)
  dr.log("***STATUS*** Current health score is " .. score
    .. ", threshold is " .. threshold)
  return score > threshold, health
end

local function start_idle()
  if support.setting("activities.performance_while_healing", false) == true then
    local instrument = tostring(support.setting("activities.performance_instrument", "zills"))
    if instrument ~= "" and dr.inventory_contains(instrument) then
      playing = dr.performance.play_song({ instrument = instrument, worn = true,
        cloth = tostring(support.setting("activities.performance_cleaning_cloth", "chamois cloth")),
      }, { skip_clean = true }) == true
    end
  end
  if support.setting("activities.tome_while_healing", false) == true then
    dr.log("***WARNING*** Tome-while-healing awaits GrayDR background-activity plumbing.")
  end
end

local function stop_idle()
  if playing then support.stop_playing(); playing = false end
end

local function use_divine_charm()
  if not dr.inventory_contains("divine charm") then return false end
  local looked = support.command("look my divine charm", {
    "(?i)is currently .facing. left", "(?i)^Suspended along a rawhide cord",
  })
  if looked.reason ~= "match" then return false end
  if looked.pattern_index ~= 1 then
    while true do
      local turned = support.command("turn my divine charm", {
        "(?i)will now heal you if invoked", "(?i)^You turn|intuitive sense",
      })
      if turned.reason ~= "match" then return false end
      if dr.match("(?i)will now heal you if invoked", tostring(turned.match or "")) then break end
    end
  end
  local invoked = support.command("invoke my divine charm", {
    "(?i)However, nothing happens",
    "(?i)A helix of blue and white light swirls around you",
    "(?i)charm shimmers .* disappears entirely",
  })
  if invoked.reason == "match" and invoked.pattern_index == 2 then return true end
  if invoked.reason == "match" and invoked.pattern_index == 3 then
    dr.log("Your divine charm has gone. Be sure to unset heal_with_divine_charm")
  end
  return false
end

local function use_pc_empath()
  if pc_room <= 0 or pc_name == "" then return false end
  support.walk(pc_room, "the configured PC Empath")
  local room = dr.field("room") or {}
  local present = false
  if room.complete == true and type(room.player_roster) == "table" then
    for _, player in ipairs(room.player_roster) do
      if string.lower(dr.configuration.text(player.display_name))
          == string.lower(pc_name) then
        present = true
        break
      end
    end
  else
    present = support.roster_has(tostring(room.players or room.pcs or ""), pc_name)
  end
  if not present then return false end
  local needed = need_healing()
  if not needed and not force then return true end
  dr.command("whisper " .. pc_name .. " heal")
  dr.command("listen to " .. pc_name, {}, {
    timeout_ms = 12000, complete_on_prompt = true })
  dr.watch.add("safe-pc-done", { { pattern = '(?i)"Done!"|All set|not even injured|in good enough shape|All better' } })
  start_idle()
  for _ = 1, 24 do
    if dr.watch.get("safe-pc-done") then break end
    local still_needed = need_healing()
    if not still_needed then break end
    dr.wait_ms(5000)
  end
  dr.watch.remove("safe-pc-done")
  stop_idle()
  return not need_healing()
end

local function devour_healing()
  if harvest_container == "" then return false end
  if not skip then support.walk(safe_room, "the safe room") end
  support.empty_hands()
  while need_healing() do
    while (tonumber(dr.vital("mana")) or 0) < devour_mana_threshold do
      dr.log("Waiting on mana...")
      dr.wait_ms(10000)
    end
    if not dr.items.acquire({ noun = "material", container = harvest_container }) then break end
    if not dr.spells.active()["Devour"] then
      local definition = { name = "Devour" }
      local ok, why = dr.spells.cast(definition, { force_cambrinth = true })
      if not ok then error("Devour failed: " .. tostring(why), 0) end
    end
    dr.wait_ms(5000)
  end
  if not dr.items.hands_empty() then
    support.command("put my material in my " .. harvest_container,
      { "(?i)^You put", "(?i)What were" })
  end
  return not need_healing()
end

local function install_npc_watches()
  dr.watch.add("safe-healthy", { { pattern = "(?i)Dokt waves a large hand at you|The last of your wounds knit shut|Dokt gives you a quick glance|go have yourself a birthday party|you are well|have other patients|you look fine and healthy to me|A little rest and exercise|There is nothing I can do for you|Up and out|What are you doing lying there with the wounded|Come along.  Leave room for the others|I think you don't really need healing|I can't do anything more for you now|You're in good enough shape|Gaktrhn bends down as if to touch you|After a quick diagnosis|Kaiva crosses your name off the waiting list" } })
  dr.watch.add("safe-moved", { { pattern = "(?i)grabs you and drags you|grabs your arm and drags you" } })
  dr.watch.add("safe-idle", { { pattern = "(?i)you have been idle too long" } })
  dr.watch.add("safe-npc-idle", { { pattern = "^Dokt glances around the room" } })
end

local function remove_watches()
  for _, name in ipairs(watch_names) do dr.watch.remove(name) end
end

local function lie_down()
  if dr.status("IconSTANDING") == "y" then
    support.command("lie", { "(?i)You lie" })
  end
end

local function npc_heal()
  support.walk(healer_room, "the Shard NPC Empath")
  local room = dr.field("room") or {}
  local objects = string.lower(tostring(room.objects or ""))
  for _, noun in ipairs({ "briar", "bush", "plant", "shrub", "thicket", "thornbush" }) do
    local found = false
    if room.complete == true and type(room.object_roster) == "table" then
      for _, object in ipairs(room.object_roster) do
        if string.find(string.lower(tostring(object.display_name or "")),
            noun, 1, true) then
          found = true
          break
        end
      end
    else
      found = string.find(objects, noun, 1, true) ~= nil
    end
    if found then
      dr.command("touch " .. noun, {}, { timeout_ms = 12000, complete_on_prompt = true })
      break
    end
  end
  start_idle()
  install_npc_watches()
  while true do
    dr.watch.reset("safe-healthy")
    dr.watch.reset("safe-moved")
    lie_down()
    if dr.activities.exists("tendme") then
      local health = dr.health.check()
      if bleeding(health) then dr.activities.run("tendme", { coordinator = "safe-room" }) end
    end
    while not dr.watch.get("safe-healthy") and not dr.watch.get("safe-moved") do
      if dr.watch.get("safe-idle") then
        dr.watch.reset("safe-idle")
        dr.command("tdp")
      end
      dr.wait_ms(1000)
    end
    if not dr.watch.get("safe-moved") then break end
  end
  remove_watches()
  stop_idle()
  support.fix_standing()
  return true
end

local function give_and_take()
  if pc_room <= 0 or (#give_items == 0 and #take_items == 0) then return end
  support.walk(pc_room, "the safe-room exchange room")
  for _, item in ipairs(give_items) do
    local protected, protected_name = dr.items.is_protected(item)
    if protected then
      dr.log("REFUSED give of protected item '" .. tostring(item) .. "' (matches '"
             .. tostring(protected_name) .. "')")
    else
      while true do
        local got = support.command("get my " .. item,
          { "(?i)^You get", "(?i)What were you referring" })
        if got.reason ~= "match" or got.pattern_index ~= 1 then break end
        local dropped = dr.command("drop " .. item)
        if dropped.kind == "failure" then
          error("FATAL: could not drop " .. item .. " for the exchange: "
                .. tostring((dropped.lines or {})[#(dropped.lines or {})] or dropped.kind), 0)
        end
      end
    end
  end
  for _, item in ipairs(take_items) do
    while true do
      local stowed = support.command("stow " .. item,
        { "(?i)^You put|^You stow", "(?i)What were you referring|Could not find" })
      if stowed.reason ~= "match" or stowed.pattern_index ~= 1 then break end
    end
  end
end

dr.activities.set_stop_handler(function()
  dr.send("stand")
  if playing then dr.send("stop play") end
  for _, name in ipairs(watch_names) do pcall(dr.watch.remove, name) end
  pcall(dr.watch.remove, "safe-pc-done")
end)

-- Graceful kill on the devour route: the harvested material goes back
-- into its own container, not wherever the generic stow lands it.
dr.activities.set_restore_handler(function()
  if harvest_container ~= "" and not dr.items.hands_empty() then
    dr.wait_roundtime()
    support.command("put my material in my " .. harvest_container,
      { "(?i)^You put", "(?i)What were" })
  end
end)

local ok, outcome = pcall(function()
  local needed = need_healing()
  if not force and not needed then return { ok = true, status = "not_needed" } end
  if use_charm and use_divine_charm() then
    give_and_take()
    return { ok = true, status = "divine_charm" }
  end
  if use_pc_empath() then
    give_and_take()
    return { ok = true, status = "pc_empath" }
  end
  if is_empath then
    if not skip then support.walk(safe_room, "the Empath safe room") end
    local result = dr.activities.run("healme", { coordinator = "safe-room" })
    give_and_take()
    return result
  end
  if not is_necromancer or force_necro then
    dr.money.ensure_copper_on_hand(withdraw_amount, shard_bank, bank_npc,
                                   withdraw_platinum)
    npc_heal()
    give_and_take()
    return { ok = true, status = "npc_healed" }
  end
  if use_devour then
    local healed = devour_healing()
    give_and_take()
    return { ok = healed, status = healed and "devour_healed" or "not_healed" }
  end
  give_and_take()
  return { ok = true, status = "no_route" }
end)

remove_watches()
stop_idle()
if ok then return outcome end
-- A graceful kill must reach the coordinator as a graceful stop, not a
-- spurious step failure.
if support.graceful_stop_error(outcome) then error(outcome, 0) end
return { ok = false, status = "failed", error = tostring(outcome) }
