-- locksmithing -- reusable training-box Locksmithing parity activity.

local support = dr.activity_support
local context = ... or {}
local MIND_LOCK = 34
local ORDINALS = {
  "first", "second", "third", "fourth", "fifth", "sixth", "seventh",
  "eighth", "ninth", "tenth", "eleventh", "twelfth", "thirteenth",
  "fourteenth", "fifteenth", "sixteenth", "seventeenth", "eighteenth",
  "nineteenth", "twentieth",
}

local PORTED = {
  Braxa = {
    training_box_list = { "training box" },
    consumable_lockboxes = { "keepsake box", "jewelry box" },
    prioritize_consumable_lockboxes = true,
    pick_live_boxes = false,
    picking_worn_lockbox = false,
    use_lockpick_ring = true,
    sell_loot = true,
    safe_room = 2032019,
    loot_container = "hunting pack",
  },
}

local raw_config = dr.configuration.activity("activities.locksmithing", PORTED)
if not raw_config then
  return { ok = false, status = "not_configured",
    error = "locksmithing is not configured for " .. tostring(dr.character()) }
end

local function text_list(value, label)
  local result = {}
  if value ~= nil and type(value) ~= "table" then
    error(label .. " must be an ordered list", 0)
  end
  for index, entry in ipairs(value or {}) do
    local text = dr.configuration.text(entry)
    if text == "" then error(label .. "[" .. index .. "] cannot be blank", 0) end
    result[#result + 1] = text
  end
  return result
end

local cfg = {
  boxes = text_list(raw_config.training_box_list,
    "activities.locksmithing.training_box_list"),
  consumables = text_list(raw_config.consumable_lockboxes,
    "activities.locksmithing.consumable_lockboxes"),
  prioritize_consumables = raw_config.prioritize_consumable_lockboxes == true,
  pick_live_boxes = raw_config.pick_live_boxes ~= false,
  worn_lockbox = raw_config.picking_worn_lockbox == true,
  use_ring = raw_config.use_lockpick_ring ~= false,
  -- One lockpick holder for every script that picks (Brachius 2026-10-04).
  lockpick_container = dr.configuration.text(
    support.setting("activities.pick_lockpick_container", "")),
  sell_loot = raw_config.sell_loot ~= false,
  safe_room = tonumber(raw_config.safe_room) or 0,
  loot_container = dr.configuration.text(raw_config.loot_container),
}
if #cfg.boxes == 0 and #cfg.consumables == 0 then
  error("activities.locksmithing requires at least one training box", 0)
end
if #cfg.consumables > 0 and cfg.loot_container == "" then
  error("activities.locksmithing.loot_container is required for consumable boxes", 0)
end
if not cfg.use_ring and cfg.lockpick_container == "" then
  error("the Lockpick holder (Locksmithing page) is required without a lockpick ring", 0)
end
if cfg.sell_loot and cfg.safe_room <= 0 then
  error("activities.locksmithing.safe_room must be a positive GrayDR room UID", 0)
end

local pick_room = tonumber(support.setting("activities.pick_room", 0)) or 0

local once = support.has_arg(context, "once")
local playing = false
local lowered = nil
local loose_lockpick = false
local cleaned = false
-- The box being worked, so a run that ends early (a graceful stop in the
-- middle of a pick) puts it back where it came from. Master-train's plain
-- STOW sent Braxa's training box to the backpack (2026-09-25).
local held_box = nil
local dispose

local function hand_with(noun)
  noun = string.lower(noun)
  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side]
    if not hand.empty and string.find(string.lower(tostring(hand.text or "")),
        noun, 1, true) then return hand, side end
  end
  return nil
end

local function cleanup()
  if cleaned then return end
  if playing then support.stop_playing() end
  if held_box then
    local box = held_box
    held_box = nil
    dispose(box.name, box.daily)
  end
  if loose_lockpick then
    support.command("put my lockpick in my " .. cfg.lockpick_container,
      { "(?i)^You put|^You stow", "(?i)What were|There is no room" })
    loose_lockpick = false
  end
  if lowered then dr.activity_support.command("lift " .. lowered) end
  cleaned = true
end

dr.activities.set_stop_handler(function()
  if playing then dr.send("stop play") end
  if loose_lockpick then dr.send("put my lockpick in my " .. cfg.lockpick_container) end
  if lowered then dr.send("lift " .. lowered) end
end)

local function retrieve(box, daily, ordinal)
  local command
  if daily then
    command = "get my " .. ordinal .. " " .. box
  else
    command = "get my " .. box .. " from my " .. cfg.loot_container
  end
  local result = support.command(command, {
    "(?i)^You get|already holding", "(?i)What were you referring to|Could not find|not in there",
  })
  return result.reason == "match" and result.pattern_index == 1
end

dispose = function(box, daily)
  held_box = nil
  local hand = hand_with("box")
  if not hand then return end
  if daily and cfg.worn_lockbox then
    support.command("wear my " .. box, { "(?i)^You .*wear|already wearing" })
  else
    support.command("put my " .. box .. " in my " .. cfg.loot_container,
      { "(?i)^You put|^You drop|not enough room" })
  end
end

local function work_box(box, daily, ordinal)
  if not retrieve(box, daily, ordinal) then return false, false end
  held_box = { name = box, daily = daily }
  local opened = false
  local destroyed = false
  while support.mindstate("Locksmithing") < MIND_LOCK do
    -- Retreat only; the ENGAGE that Lich sent after it is gone (Brachius
    -- 2026-09-27: nobody engages while lockpicking).
    if once then
      support.command("retreat", {
        "(?i)You retreat|already as far away|You try to back away",
        "(?i)You are unable to retreat",
      })
    end
    local result = support.command("pick my box", {
      "(?i)need .*lockpick|without a lockpick|What are you going to pick",
      "(?i)should close|isn't locked|is not locked",
      "(?i)You .*open|lock gives a soft click|lock clicks open",
      "(?i)lock feels warm|too hot|burned out|charges? remaining: 0",
      -- Lich locksmithing.lic 118/132: the game says "The lock LOOKS
      -- weak, and rather than risk breaking it, you stop your attempt"
      -- when a trainer wears out ("feels weak" never fires —
      -- live-caught 2026-08-23, aborted Braxa's session on a timeout).
      "(?i)lock looks weak|lock feels weak|about to break|box .* worn out",
      "(?i)not holding|need to be holding",
      "(?i)^Why bother|Pick what",
      "(?i)Roundtime",
      "(?i)not making any progress",
    })
    if result.reason ~= "match" then error("picking training box failed", 0) end
    local index = result.pattern_index
    if index == 1 then
      dr.log("***ERROR*** Locksmithing needs a usable lockpick.")
      dispose(box, daily)
      return false, true
    elseif index == 2 then
      -- Lich locksmithing.lic 123-124: 'You close'/'already closed'/
      -- "You can't close that"; lock is 'You quickly lock' (the game's
      -- actual success line — a bare ^You lock never fires and cost a
      -- 15s timeout per cycle, live-caught 2026-08-23 on Braxa).
      support.command("close my box",
        { "(?i)You close|already closed|You can't close that" })
      support.command("lock my box",
        { "(?i)You quickly lock|already locked" })
    elseif index == 3 then
      opened = true
      support.command("close my box",
        { "(?i)You close|already closed|You can't close that" })
      support.command("lock my box",
        { "(?i)You quickly lock|already locked" })
      if once then break end
    elseif index == 4 then
      dr.log("Locksmithing trainer charges are exhausted.")
      break
    elseif index == 5 then
      dr.log("Locksmithing trainer is worn out.")
      -- Lich locksmithing.lic 133: DRCI.dispose_trash(trainer,
      -- @worn_trashcan, @worn_trashcan_verb) — worn trashcan first
      -- (with its activation verb), plain drop as the fallback.
      local trashcan =
        dr.configuration.text(dr.settings.get("character.trash_container"))
      local disposed = false
      if trashcan ~= "" then
        local put = support.command("put my box in my " .. trashcan, {
          "(?i)You put|You drop|disappears into|vanishes into",
          "(?i)perhaps try|would damage|can't put|What were you",
        })
        if put.reason == "match" and put.pattern_index == 1 then
          disposed = true
          local verb = dr.configuration.text(
            dr.settings.get("character.trash_container_verb"))
          if verb ~= "" then
            support.command(verb .. " my " .. trashcan, {
              "(?i)You |already|nothing happens|What were you",
            }, { timeout_ms = 5000 })
          end
        end
      end
      if not disposed then
        support.command("drop my box", {
          "(?i)^You drop|^You let go", "(?i)What were|aren't holding",
        })
      end
      destroyed = true
      held_box = nil
      break
    elseif index == 6 or index == 7 then
      dr.log("***WARNING*** No usable training box is held.")
      break
    end
    dr.wait_roundtime()
  end
  if not destroyed then dispose(box, daily) end
  return opened, false
end

local function run()
  local ready, why = dr.skills.ensure()
  if not ready then error(tostring(why), 0) end

  if once then
    local hands = dr.hands()
    local right_text = string.lower(tostring(hands.right.text or ""))
    if string.find(right_text, "bow", 1, true)
        or string.find(right_text, "sling", 1, true)
        or string.find(right_text, "arbalest", 1, true) then
      return { ok = true, status = "ranged_weapon_held" }
    end
    if not hands.right.empty and not hands.left.empty then
      lowered = "left"
      support.command("lower left", { "(?i)^You lower|already lowered" })
    end
  else
    if cfg.pick_live_boxes then
      dr.activities.run("pick", { coordinator = "locksmithing" })
    end
    if cfg.sell_loot and dr.activities.exists("sell-loot") then
      dr.activities.run("sell-loot", { coordinator = "locksmithing" })
    end
    -- The Picking room setting (Locksmithing page) is where the training
    -- happens, as in the pick activity (Brachius 2026-09-29: a Before row has
    -- no room of its own). Not set: the old safe-room walk after selling.
    if pick_room > 0 then
      support.walk(pick_room, "the configured picking room")
    elseif cfg.sell_loot then
      support.walk(cfg.safe_room, "the Locksmithing safe room")
    end
    if support.mindstate("Locksmithing") >= MIND_LOCK then
      return { ok = true, status = "already_mind_locked" }
    end
    playing = dr.performance.play_song({
      instrument = tostring(support.setting("activities.performance_instrument", "zills")),
      worn = true,
      cloth = tostring(support.setting("activities.performance_cleaning_cloth", "chamois cloth")),
    }, { skip_clean = true }) == true
    dr.wait_ms(3000)
    support.empty_hands()
  end

  if not cfg.use_ring then
    local got = support.command("get my lockpick from my " .. cfg.lockpick_container,
      { "(?i)^You get|already holding", "(?i)What were you referring to|Could not find" })
    loose_lockpick = got.reason == "match" and got.pattern_index == 1
  end

  -- Daily training boxes: the list says how many there are (Brachius
  -- 2026-10-06). "training box" listed twice = the first and the second
  -- box, both tried every run before the keepsake and jewelry boxes, even
  -- when the first is already used up for the day; listed once = never a
  -- second. Consumable boxes come out of their container until none is left.
  local queue = {}
  local listed = {}
  for _, box in ipairs(cfg.boxes) do
    local key = string.lower(box)
    listed[key] = (listed[key] or 0) + 1
    queue[#queue + 1] = { box, true, listed[key] }
  end
  for _, box in ipairs(cfg.consumables) do queue[#queue + 1] = { box, false } end
  if cfg.prioritize_consumables then
    local reversed = {}
    for index = #queue, 1, -1 do reversed[#reversed + 1] = queue[index] end
    queue = reversed
  end

  local function done()
    return { ok = true, status = "complete",
             mindstate = support.mindstate("Locksmithing") }
  end
  for _, entry in ipairs(queue) do
    if support.mindstate("Locksmithing") >= MIND_LOCK then break end
    if entry[2] then
      local ordinal = ORDINALS[entry[3]] or tostring(entry[3])
      local opened, fatal = work_box(entry[1], true, ordinal)
      if fatal or (once and opened) then return done() end
    else
      while support.mindstate("Locksmithing") < MIND_LOCK do
        local opened, fatal = work_box(entry[1], false, ORDINALS[1])
        if not opened and not fatal then break end
        if fatal or (once and opened) then return done() end
      end
    end
  end
  return { ok = true, status = "complete",
    mindstate = support.mindstate("Locksmithing") }
end

local ok, outcome = pcall(run)
local cleanup_ok, cleanup_error = pcall(cleanup)
if not cleanup_ok then dr.log("***WARNING*** Locksmithing cleanup failed: "
  .. tostring(cleanup_error)) end
if ok then return outcome end
return { ok = false, status = "failed", error = tostring(outcome) }
