-- tendme -- direct behavioral port of dr-scripts tendme.lic.
--
-- The activity deliberately retains the Lich policy: only parasites,
-- lodged objects, and skill-safe active bleeders are tended; locations are
-- handled most-severe-first; and monitor/train are opt-in arguments.

local context = ... or {}
local support = dr.activity_support

local TEND_SUCCESS = "You work carefully at tending"
  .. "|You work carefully at binding"
  .. "|That area has already been tended to"
  .. "|That area is not bleeding"
local TEND_FAILURE = "You fumble"
  .. "|too injured for you to do that"
  .. "|TEND allows for the tending of wounds"
  .. "|^You must have a hand free"
local TEND_DISLODGE = "^You \\w+ remove (?:a|the|some) (.*) from"
  .. "|^As you reach for the clay fragment"

local DISPOSE_SUCCESS = "^You drop|^You put"
  .. "|^You spread .* on the ground|smashing it to bits"
  .. "|^As you open your hand to release the"
  .. "|^You toss .* at the domesticated gelapod"
  .. "|^You feed .* a bit warily to the domesticated gelapod"
local DISPOSE_FAILURE = "^What were you referring to|^I could not find"
  .. "|^But you aren't holding that|^Perhaps you should be holding that first"
  .. "|^You're kidding, right|^You can't do that|No littering"
  .. "|^Where do you want to put that|^You can't put that there"
  .. "|^The domesticated gelapod glances warily at"
  .. "|^You should empty it out, first\\."
local DISPOSE_RETRY = "^If you still wish to drop it|would damage it"
  .. "|^Something appears different about|perhaps try doing that again"
local TRASHCAN_VERB = "^You drum your fingers|^You pull a lever"
  .. "|^You poke your finger around"

local LOWER_SUCCESS = "^You lower|^As you open your hand to release the"
local LOWER_FAILURE = "^You don't seem to be able to move"
  .. "|^But you aren't holding anything|^Please rephrase that command"
  .. "|^What were you referring to|^I could not find what you were referring to"
local LIFT_SUCCESS = "^You pick up"
local LIFT_FAILURE = "^There are no items lying at your feet"
  .. "|^What did you want to try and lift|can't quite lift it"
  .. "|^You are not strong enough to pick that up"

local worn_trashcan = tostring(support.setting(
  "character.trash_container", "") or "")
if worn_trashcan == "" then
  worn_trashcan = tostring(support.setting(
    "activities.tendme_worn_trashcan", "") or "")
end
local worn_trashcan_verb = tostring(support.setting(
  "character.trash_container_verb", "") or "")
if worn_trashcan_verb == "" then
  worn_trashcan_verb = tostring(support.setting(
    "activities.tendme_worn_trashcan_verb", "") or "")
end

-- DRC.bput supplies these recoveries to every command used by tendme. Keep
-- them local so this port does not alter the behavior of unrelated activities.
local function exchange(command, expected)
  while true do
    -- tendme's private bput bypasses support.command, so wire the
    -- graceful command-boundary checkpoint in here explicitly (it
    -- honors the same latch/suppress state as everything else).
    support.graceful_checkpoint()
    dr.wait_roundtime()
    local patterns = {}
    for index, pattern in ipairs(expected) do patterns[index] = pattern end
    local expected_count = #patterns
    local frozen = #patterns + 1
    patterns[frozen] = "^For some strange reason you are unable to do that\\.  The world somehow seems frozen in place"
    local asleep = #patterns + 1
    patterns[asleep] = "^You can't do that while you are asleep\\."
    local performing = #patterns + 1
    patterns[performing] = "^You are a bit too busy performing to do that"
      .. "|^You should stop playing before you do that"
    local hidden = #patterns + 1
    patterns[hidden] = "would give away your hiding place"
    local stunned = #patterns + 1
    patterns[stunned] = "^You are still stunned"
    local webbed = #patterns + 1
    patterns[webbed] = "^You can't do that while entangled in a web"
    local posture = #patterns + 1
    patterns[posture] = "^You must be standing|^You should stand up first"
      .. "|^You'll need to stand up first"
      .. "|^You can't do that while (?:sitting|kneeling|lying)"
      .. "|^You should be sitting up|^You really should be standing to play"
      .. "|^After failing to draw a breath for what feels like forever"

    local result = dr.command(command, patterns, {
      scope = "line",
      timeout_ms = 15000,
      complete_on_prompt = false,
      maximum_buffer_characters = 8192,
      maximum_diagnostic_lines = 60,
    })
    if result.reason ~= "match" then return result end
    local matched = result.pattern_index
    if matched <= expected_count then return result end
    if matched == frozen then
      dr.wait_ms(1000)
    elseif matched == asleep then
      dr.activity_support.command("wake")
      dr.wait_ms(500)
    elseif matched == performing then
      dr.activity_support.command("stop play")
      dr.wait_ms(500)
    elseif matched == hidden then
      if dr.spells and dr.spells.release_invisibility then
        dr.spells.release_invisibility()
      end
      dr.activity_support.command("unhide")
      dr.wait_ms(500)
    elseif matched == stunned then
      while dr.status("IconSTUNNED") == "y" do dr.wait_ms(500) end
      dr.wait_ms(500)
    elseif matched == webbed then
      while dr.status("IconWEBBED") == "y" do dr.wait_ms(500) end
      dr.wait_ms(500)
    elseif matched == posture then
      support.fix_standing()
      dr.wait_roundtime()
    end
  end
end

local function parse_arguments()
  local remaining = {}
  for _, value in ipairs(support.argv(context)) do
    remaining[#remaining + 1] = tostring(value)
  end
  if #remaining == 1 then
    local only = string.lower(remaining[1])
    if only == "help" or only == "?" or only == "h" then return nil end
  end

  local function take_matching(needle)
    local found = nil
    for _, value in ipairs(remaining) do
      if string.find(string.lower(value), needle, 1, true) then
        found = value
        break
      end
    end
    if not found then return false end
    local kept = {}
    for _, value in ipairs(remaining) do
      if value ~= found then kept[#kept + 1] = value end
    end
    remaining = kept
    return true
  end

  -- Native parse_args evaluates the optional definitions in this order.
  local train = take_matching("train")
  local monitor = take_matching("monitor")
  if #remaining > 0 then return nil end
  return { train = train, monitor = monitor }
end

local function show_help()
  dr.log("SCRIPT CALL FORMAT: .tendme [train] [monitor]")
  dr.log("  train    unwrap and rebind wounds for optimum learning")
  dr.log("  monitor  run continuously to keep bleeders tended")
  return { ok = true, status = "help", tended = 0 }
end

local function hand_has_id(id)
  if not id or id == "" then return false end
  local hands = dr.hands()
  return hands.right.id == id or hands.left.id == id
end

local function new_held_item(item_text, before)
  local wanted = string.lower(tostring(item_text or ""))
  local hands = dr.hands()
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side]
    if not hand.empty and not before[hand.id]
        and string.find(string.lower(hand.text), wanted, 1, true) then
      return hand
    end
  end
  return nil
end

local function dispose_exchange(command, hand_id)
  for _ = 1, 3 do
    local result = exchange(command, {
      DISPOSE_SUCCESS, DISPOSE_FAILURE, DISPOSE_RETRY,
    })
    dr.wait_ms(250)
    if not hand_has_id(hand_id) then return true end
    if result.reason ~= "match" or result.pattern_index ~= 3 then
      return false
    end
  end
  return not hand_has_id(hand_id)
end

local function room_disposal_commands(hand_id)
  local room = dr.field("room") or {}
  local objects = tostring(room.objects or "")
  local title = tostring(room.title or "")
  local commands = {}
  local seen = {}

  local function add(key, command)
    if not seen[key] then
      seen[key] = true
      commands[#commands + 1] = command
    end
  end

  if string.find(objects, "domesticated gelapod", 1, true) then
    add("gelapod", "feed #" .. hand_id .. " to gelapod")
  end
  if string.find(objects, "bucket of viscous gloop", 1, true) then
    add("gloop", "put #" .. hand_id .. " in bucket")
  end
  if string.find(objects, "small bubbling cauldron of viscous gloop", 1, true) then
    add("gloop", "put #" .. hand_id .. " in cauldron")
  end
  if string.find(objects, "sturdy bucket", 1, true) then
    add("bucket", "put #" .. hand_id .. " in sturdy bucket")
  end
  if string.find(objects, "waste basket", 1, true) then
    add("basket", "put #" .. hand_id .. " in waste basket")
  end
  if string.find(objects, "waste bin", 1, true) then
    add("bin", "put #" .. hand_id .. " in waste bin")
  end
  if string.find(objects, "small bin concealed with some nearby brush", 1, true) then
    add("bin", "put #" .. hand_id .. " in small bin")
  end
  if string.find(objects, "birdbath", 1, true) then
    add("birdbath", "put #" .. hand_id .. " in alabaster birdbath")
  end
  if string.find(objects, "turtle", 1, true) then
    add("turtle", "put #" .. hand_id .. " in stone turtle")
  end
  if string.find(objects, "dead tree with a darkened hollow near its base", 1, true) then
    add("tree", "put #" .. hand_id .. " in hollow")
  end
  if string.find(objects, "hollow stone basin", 1, true) then
    add("basin", "put #" .. hand_id .. " in stone basin")
  end
  if string.find(objects, "tangle of thick roots forming a dark gap", 1, true) then
    add("tangle", "put #" .. hand_id .. " in dark gap")
  end
  if string.find(title, "A Junk Yard", 1, true) then
    add("bin", "put #" .. hand_id .. " in bin")
  end

  local nouns = {
    "arms", "barrel", "basin", "basket", "bin", "birdbath", "bucket",
    "chamberpot", "gloop", "hole", "log", "puddle", "statue", "stump",
    "tangle", "tree", "turtle", "urn",
  }
  for _, noun in ipairs(nouns) do
    local rejected_azure_tree = noun == "tree"
      and dr.match("(?i)azure \\w+ tree", objects)
    if not rejected_azure_tree
        and dr.match("(?i)(?:^|\\b)" .. noun .. "(?:\\b|$)", objects) then
      local target = noun == "arms" and "statue" or noun
      add(noun, "put #" .. hand_id .. " in " .. target)
    end
  end
  return commands
end

local function dispose_held_item(hand)
  if worn_trashcan ~= "" then
    if dispose_exchange("put #" .. hand.id .. " in my " .. worn_trashcan,
                        hand.id) then
      if worn_trashcan_verb ~= "" then
        for _ = 1, 2 do
          exchange(worn_trashcan_verb .. " my " .. worn_trashcan,
               { TRASHCAN_VERB })
        end
      end
      return true
    end
  end

  for _, command in ipairs(room_disposal_commands(hand.id)) do
    if dispose_exchange(command, hand.id) then return true end
  end
  return dispose_exchange("drop #" .. hand.id, hand.id)
end

-- Visible to the emergency stop handler: the item lowered to the ground
-- during two-handed tending, until it is lifted back.
local lowered_outstanding = nil

local function lower_left_if_needed()
  local hands = dr.hands()
  if hands.left.empty or hands.right.empty then return nil end
  local lowered = {
    id = hands.left.id,
    noun = hands.left.noun,
    text = hands.left.text,
  }
  local result = exchange("lower ground left", {
    LOWER_SUCCESS, LOWER_FAILURE,
  })
  if result.reason == "match" and result.pattern_index == 1 then
    lowered_outstanding = lowered
    return lowered
  end
  return nil
end

local function lift_lowered_item(lowered)
  if not lowered then return end
  local noun = tostring(lowered.noun or "")
  if noun == "" then
    local captures = dr.captures("(\\S+)$", tostring(lowered.text or ""))
    noun = captures and captures[2] or ""
  end
  if noun ~= "" then
    exchange("lift " .. noun, { LIFT_SUCCESS, LIFT_FAILURE })
  end
  lowered_outstanding = nil
end

dr.activities.set_stop_handler(function()
  for _, name in ipairs({ "tendme-new-lodge", "tendme-bind-lodged",
      "tendme-bind-wound", "tendme-rewrap-wound" }) do
    pcall(dr.watch.remove, name)
  end
  if lowered_outstanding then
    local noun = tostring(lowered_outstanding.noun or "")
    if noun ~= "" then dr.send("lift " .. noun) end
  end
end)

local function tend_wound_safely(body_part)
  local before = {}
  local hands = dr.hands()
  if not hands.right.empty then before[hands.right.id] = true end
  if not hands.left.empty then before[hands.left.id] = true end

  local result = exchange("tend my " .. body_part, {
    TEND_SUCCESS, TEND_FAILURE, TEND_DISLODGE,
  })
  -- The tend response and roundtime state can arrive in one packet. Give the
  -- state projection a moment to catch up before waiting on its deadline.
  dr.wait_ms(300)
  dr.wait_roundtime()

  if result.reason == "match" and result.pattern_index == 3 then
    local captures = dr.captures(
      "^You \\w+ remove (?:a|the|some) (.+) from", tostring(result.text or ""))
    if captures then
      local dislodged = new_held_item(captures[2], before)
      if dislodged then dispose_held_item(dislodged) end
    end
    return tend_wound_safely(body_part)
  end
  if result.reason == "match" and result.pattern_index == 2 then return false end

  -- DRC.bput returns an empty string after its timeout, and the native case
  -- statement consequently treats that unclassified result as success.
  return true
end

local function wound_is_tendable(wound, first_aid_rank)
  if wound.kind == "parasite" or wound.kind == "lodged" then return true end
  if wound.kind ~= "bleeder" then return false end
  if string.find(tostring(wound.body_part or ""), "skin", 1, true) then
    return false
  end
  local rate = tostring(wound.rate or "")
  if rate == "" or string.find(rate, "tended", 1, true)
      or string.find(rate, "clotted", 1, true) then
    return false
  end
  local needed = tonumber(wound.skill_to_tend)
  return needed ~= nil and first_aid_rank ~= nil and first_aid_rank >= needed
end

local function tendable_wounds(health)
  local ordered = {}
  local ordinal = 0
  local first_aid_rank = nil
  for _, source in ipairs({ health.lodged, health.parasites, health.bleeders }) do
    for _, wound in ipairs(source or {}) do
      ordinal = ordinal + 1
      if wound.kind == "bleeder" and first_aid_rank == nil
          and not string.find(tostring(wound.body_part or ""), "skin", 1, true)
          and not string.find(tostring(wound.rate or ""), "tended", 1, true)
          and not string.find(tostring(wound.rate or ""), "clotted", 1, true)
          and tonumber(wound.skill_to_tend) ~= nil then
        first_aid_rank = tonumber(support.skill("First Aid").rank)
      end
      if wound_is_tendable(wound, first_aid_rank) then
        wound._tendme_ordinal = ordinal
        ordered[#ordered + 1] = wound
      end
    end
  end
  table.sort(ordered, function(left, right)
    if left.severity ~= right.severity then
      return left.severity > right.severity
    end
    return left._tendme_ordinal < right._tendme_ordinal
  end)
  return ordered
end

local function bind_open_wounds()
  local lowered = lower_left_if_needed()
  -- While an item lies lowered on the ground a graceful kill must not
  -- land — the wind-down would walk away and abandon it. Suppress the
  -- checkpoint for the tend span and always lift before unwinding.
  if lowered then support.suppress_graceful_checkpoint(true) end
  local ok, tended, count = pcall(function()
    local health = dr.health.check()
    local seen = {}
    local found = false
    local bound = 0
    for _, wound in ipairs(tendable_wounds(health)) do
      local body_part = tostring(wound.body_part or "")
      if body_part ~= "" and not seen[body_part] then
        seen[body_part] = true
        if tend_wound_safely(body_part) then
          found = true
          bound = bound + 1
        end
      end
    end
    return found, bound
  end)
  local lift_ok, lift_error = pcall(lift_lowered_item, lowered)
  if lowered then support.suppress_graceful_checkpoint(false) end
  if not ok then error(tended, 0) end
  if not lift_ok then error(lift_error, 0) end
  return tended, count
end

local function unwrap_wound(body_part)
  exchange("unwrap my " .. body_part, {
    "You unwrap .* bandages|That area is not tended"
      .. "|You may undo the affects of TENDing",
  })
  dr.wait_ms(300)
  dr.wait_roundtime()
end

local function setup_watches()
  dr.watch.add("tendme-new-lodge", {
    { pattern = "lodges .* in your .*!" },
  })
  dr.watch.add("tendme-bind-lodged", {
    { pattern = "You feel a slight pain from the (?<item>.*) lodged in your (?<body_part>.*)\\." },
  })
  dr.watch.add("tendme-bind-wound", {
    { pattern = "The bandages (?:binding|compressing) your (?<body_part>.*) (?:become|come|soak)" },
  })
  dr.watch.add("tendme-rewrap-wound", {
    { pattern = "You feel like now might be a good time to change the (?:bandages|bindings) on your (?<body_part>.*)\\." },
  })
end

local function watched(name)
  local value = dr.watch.get(name)
  if value.reason == "match" then return value end
  if value.reason == "pending" then return nil end
  error("tendme watch " .. name .. " failed: " .. tostring(value.reason), 0)
end

local function monitor_health(train)
  setup_watches()
  while true do
    -- Monitor mode idles between events; without this poll a graceful
    -- kill could never land while quiet.
    support.graceful_checkpoint()
    dr.wait_ms(500)
    local tend_wounds = false
    local unwrapped = false
    local iteration_ok, iteration_error = pcall(function()
      local rewrap = watched("tendme-rewrap-wound")
      if rewrap and train and support.mindstate("First Aid") < 30 then
        tend_wounds = true
        local body_part = rewrap.named and rewrap.named.body_part or ""
        dr.watch.reset("tendme-rewrap-wound")
        if body_part ~= "" then
          -- Unwrapping deliberately restarts the bleed; the re-tend
          -- must complete before a graceful kill may land.
          support.suppress_graceful_checkpoint(true)
          unwrapped = true
          unwrap_wound(body_part)
        end
      end
      if watched("tendme-bind-wound") then
        tend_wounds = true
        dr.watch.reset("tendme-bind-wound")
      end
      if watched("tendme-bind-lodged") or watched("tendme-new-lodge") then
        tend_wounds = true
        dr.watch.reset("tendme-bind-lodged")
        dr.watch.reset("tendme-new-lodge")
      end
      if tend_wounds then bind_open_wounds() end
    end)
    if unwrapped then support.suppress_graceful_checkpoint(false) end
    if not iteration_ok then error(iteration_error, 0) end
  end
end

local arguments = parse_arguments()
if not arguments then return show_help() end

local total = 0
while true do
  local tended, count = bind_open_wounds()
  total = total + count
  if not tended then break end
  dr.wait_roundtime()
end

if arguments.monitor then monitor_health(arguments.train) end
return { ok = true, status = "complete", tended = total }
