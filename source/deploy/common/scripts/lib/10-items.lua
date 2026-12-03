-- dr.items — shared item-manipulation helpers (the DRC/DRCI niche).
-- Mechanisms ported from Lich commons + inventory-spreadsheet.lic and
-- proven live 2026-08-15/16:
--   * command: send, match known responses, wait out roundtime rebuffs,
--     retry transients. THE building block for command exchanges.
--   * acquire/restore: verb chosen by item state (worn=remove/wear,
--     tied=untie/tie, else get/stow). THE HAND IS THE VERDICT — the
--     message patterns are only a fast path; unknown success lines
--     must not become false failures.
-- Response patterns live in 00-item-patterns.lua (data; edit freely).

dr.items = dr.items or {}

local patterns = dr_item_patterns

-- Waits until both the announced roundtime and the meter clear.
function dr.items.waitrt()
  dr.wait_roundtime()
end

-- Sends `command`; returns outcome, matched_text.
-- outcome: "success" | "failure" | "timeout" | "error". Universal Lich
-- bput recovery (roundtime, typeahead, posture, etc.) is response-driven and
-- does not consume an item retry. Item-specific transient messages retry up to
-- opts.tries (default 3). opts.timeout_ms per attempt (default 10000).
-- EVERY unexpected completion is logged with its exact reason —
-- nothing fails namelessly (foundational rule, 2026-08-16).
function dr.items.command(command, verb_patterns, opts)
  opts = opts or {}
  local tries = opts.tries or 3
  -- 15s: Lich bput's default timeout (aligned 2026-08-19).
  local timeout_ms = opts.timeout_ms or 15000
  for _ = 1, tries do
    local list = {
      verb_patterns.success,
      (verb_patterns.failure ~= "" and verb_patterns.failure) or "(?!)",
      (verb_patterns.retry ~= "" and verb_patterns.retry) or "(?!)",
    }
    dr.wait_roundtime()
    local result = dr.command(command, list, {
      scope = "line", case_insensitive = true, complete_on_prompt = false,
      timeout_ms = timeout_ms,
    })
    if result.reason == "blocked" then
      error("FATAL: '" .. command .. "' " .. tostring(result.error), 0)
    end
    if result.reason == "match" then
      if result.pattern_index == 1 then
        return "success", result.match
      elseif result.pattern_index == 2 then
        dr.log("[items.command] FAILURE match for '" .. command
               .. "': " .. tostring(result.text))
        return "failure", result.match
      else
        dr.log("[items.command] transient retry for '" .. command .. "'")
        dr.wait_ms(500)
      end
    elseif result.reason == "timeout" then
      dr.log("[items.command] TIMEOUT after " .. timeout_ms .. "ms for '"
             .. command .. "'")
      return "timeout", ""
    else
      dr.log("[items.command] ERROR for '" .. command .. "': reason="
             .. tostring(result.reason) .. " error="
             .. tostring(result.error) .. " pattern_index="
             .. tostring(result.pattern_index))
      return "error", tostring(result.error)
    end
  end
  return "timeout", ""
end

-- Standing rule (user 2026-09-14, after an irreplaceable recade was
-- lost): configured training weapons and Gear-page items are NEVER
-- disposed of, dropped as junk, or given away by any helper. Names come
-- from the weapon_training map (skill -> "adjective noun") and the Gear
-- page (gear.items, legacy combat_gear).
local function split_name_words(text)
  local words = {}
  local rest = tostring(text or "")
  while rest ~= "" do
    local caps = dr.captures("^\\s*(\\S+)\\s*(.*)$", rest)
    if not caps then break end
    words[#words + 1] = string.lower(caps[2])
    rest = caps[3] or ""
  end
  return words
end

function dr.items.protected_names()
  local names = {}
  if not dr.settings then return names end
  local training = select(1, dr.settings.get("weapon_training"))
  if type(training) == "table" then
    for _, name in pairs(training) do
      if type(name) == "string" and name ~= "" then names[#names + 1] = name end
    end
  end
  local gear = select(1, dr.settings.get("gear"))
  local items = type(gear) == "table" and gear.items or nil
  if type(items) ~= "table" or #items == 0 then
    items = select(1, dr.settings.get("combat_gear"))
  end
  if type(items) == "table" then
    for _, fields in ipairs(items) do
      if type(fields) == "table" then
        local noun = fields.noun or fields.name
        if type(noun) == "string" and noun ~= "" then
          local adjective = fields.adjective
          if type(adjective) == "string" and adjective ~= "" then
            names[#names + 1] = adjective .. " " .. noun
          else
            names[#names + 1] = noun
          end
        end
      end
    end
  end
  return names
end

-- True (and the protected name) when `text` -- a noun, an "adjective
-- noun" reference, or the full description of a held item -- names a
-- protected item: the last words agree (plural tolerated) and, when
-- both sides carry adjectives, at least one adjective agrees. A bare
-- noun that matches a protected noun is protected: refusing to trash a
-- junk "hammer" is the cheap side of that mistake.
function dr.items.is_protected(text)
  local words = split_name_words(text)
  if #words == 0 then return false end
  local noun = words[#words]
  for _, name in ipairs(dr.items.protected_names()) do
    local parts = split_name_words(name)
    local last = parts[#parts]
    if last and (last == noun or last == noun .. "s" or noun == last .. "s") then
      local agree = true
      if #words > 1 and #parts > 1 then
        agree = false
        for i = 1, #parts - 1 do
          for j = 1, #words - 1 do
            if parts[i] == words[j] then agree = true end
          end
        end
      end
      if agree then return true, name end
    end
  end
  return false
end

-- Words that can never serve as the adjective in a reference.
local REFERENCE_STOPWORDS = {
  ["a"] = true, ["an"] = true, ["the"] = true, ["some"] = true,
  ["my"] = true, ["your"] = true, ["his"] = true, ["her"] = true,
  ["their"] = true, ["this"] = true, ["that"] = true, ["these"] = true,
  ["those"] = true, ["of"] = true, ["pair"] = true, ["and"] = true,
  ["several"] = true, ["many"] = true, ["few"] = true, ["with"] = true,
}

-- Reduce ANY name -- a bare noun, a reference, or a full item description
-- -- to the kb law: ONE adjective + ONE noun. The noun is the last word,
-- the adjective is the word before it, never an article or quantifier.
--
-- Live 2026-09-14: pick.lua handed the disposer the whole description
-- "grimy marble pestle". It became "get my grimy marble pestle", the game
-- answered "Please rephrase that command", the loop stalled 15 s holding
-- the pestle and the casket, and every piece of the re-equip pass then
-- failed with "You need a free hand". The game's own hand tag carries the
-- short name too, so the long description never matched the hand either.
--
-- Nothing may hand-build a reference. Every reference comes from here, so
-- more than one adjective cannot reach the game.
function dr.items.reference_parts(text)
  local words = split_name_words(text)
  if #words == 0 then return "", "" end
  local noun = words[#words]
  local adjective = ""
  if #words > 1 then
    local candidate = words[#words - 1]
    if not REFERENCE_STOPWORDS[candidate] then adjective = candidate end
  end
  return noun, adjective
end

-- Reference phrase: ONE adjective + ONE noun, always (kb law). Accepts an
-- item table {noun=, adjective=} or a plain string; the result is capped
-- at two words whatever it was given.
function dr.items.reference(item)
  local text
  if type(item) == "table" then
    text = tostring(item.noun or "")
    if item.adjective and item.adjective ~= "" then
      text = tostring(item.adjective) .. " " .. text
    end
  else
    text = tostring(item or "")
  end
  local noun, adjective = dr.items.reference_parts(text)
  if noun == "" then return "" end
  if adjective ~= "" then return adjective .. " " .. noun end
  return noun
end

-- Matches a requested name against a held hand: exact noun, full-text
-- substring, or ORDERED WORD SUBSET. Game references collapse to
-- "first-word last-word" (fix_dr_bullshit: "jagged wood shaper" ->
-- "jagged shaper") and the game resolves them fine, so the hand check
-- must too — live Jang 2026-08-26: disposing an untied "jagged wood
-- shaper" by its collapsed name never saw it in hand, so work orders
-- looped on Serric forever.
local function last_word(text)
  local last = text
  local from = 1
  while true do
    local space = string.find(text, " ", from, true)
    if not space then break end
    last = string.sub(text, space + 1)
    from = space + 1
  end
  return last
end

local function hand_matches(noun, hand)
  if noun == nil or noun == "" then return true end
  if hand.noun == noun then return true end
  local wanted = string.lower(noun)
  -- The game binds a reference by its LAST word to the item's noun:
  -- "lockpick" can never mean a "lockpick ring" (noun ring). Matza
  -- 2026-09-22 (Kilam's): the substring test below took the ring in the
  -- right hand for the new pick and sent "put <ring> on my lockpick ring".
  if hand.noun and hand.noun ~= "" then
    if last_word(wanted) ~= string.lower(hand.noun) then return false end
  end
  local text = string.lower(hand.text or "")
  if string.find(text, wanted, 1, true) then return true end
  -- Plain scanning only: the engine's CPU-safety sandbox forbids Lua
  -- pattern syntax (string.gmatch crashed live 2026-08-27); every find
  -- here is plain=true.
  local position = 1
  local index = 1
  local length = #wanted
  while index <= length do
    while index <= length and string.sub(wanted, index, index) == " " do
      index = index + 1
    end
    if index > length then break end
    local space = string.find(wanted, " ", index, true)
    local word
    if space then
      word = string.sub(wanted, index, space - 1)
      index = space + 1
    else
      word = string.sub(wanted, index)
      index = length + 1
    end
    local _, finish = string.find(text, word, position, true)
    if not finish then return false end
    position = finish + 1
  end
  return true
end

-- Polls the hands for a newly held item matching `noun`; returns the
-- hand table entry (with .id) or nil. The .lic's item_held? shape.
function dr.items.held(noun, timeout_ms)
  local deadline = (timeout_ms or 3000)
  local waited = 0
  while waited <= deadline do
    local hands = dr.hands()
    for _, side in ipairs({ "right", "left" }) do
      local hand = hands[side]
      if not hand.empty and hand_matches(noun, hand) then
        return hand, side
      end
    end
    dr.wait_ms(250)
    waited = waited + 250
  end
  return nil
end

function dr.items.hands_empty()
  local hands = dr.hands()
  return hands.right.empty and hands.left.empty
end

-- Waits until no hand holds an item matching `noun` (the put-away
-- verdict: the hand emptying is the truth, the message is a hint).
-- Returns true when gone, false if still held at timeout.
function dr.items.gone(noun, timeout_ms)
  local deadline = timeout_ms or 5000
  local waited = 0
  while waited <= deadline do
    local held = nil
    local hands = dr.hands()
    for _, side in ipairs({ "right", "left" }) do
      local hand = hands[side]
      if not hand.empty and hand_matches(noun, hand) then
        held = hand
      end
    end
    if not held then return true end
    dr.wait_ms(250)
    waited = waited + 250
  end
  return false
end

-- Retrieves an item into a hand by its state: worn -> REMOVE-by-phrase,
-- tied -> UNTIE-by-phrase, otherwise GET-by-phrase. Verdict = the hand.
-- item: {noun, adjective, worn=bool, tied=bool}
-- Returns held_hand (with .id) or nil, reason.
function dr.items.acquire(item)
  local ref = dr.items.reference(item)
  local command, verb
  if item.worn then
    command, verb = "remove my " .. ref, patterns.remove
  elseif item.tied then
    command, verb = "untie my " .. ref, patterns.untie
  else
    command, verb = "get my " .. ref, patterns.get
  end
  local outcome, text = dr.items.command(command, verb)
  if outcome == "failure" then return nil, text end
  -- Success OR timeout: poll the hand — an unrecognized success line
  -- must not become a false failure (plate armor: "You work your way
  -- out of ...", live 2026-08-15).
  local hand = dr.items.held(item.noun,
                             outcome == "success" and 4000 or 2000)
  if hand then return hand end
  return nil, (text ~= "" and text) or "nothing arrived in hand"
end

-- Returns a held item by state: worn -> WEAR-by-id, tied -> TIE-by-id
-- back to its belt, otherwise STOW-by-id (iron rule: store routing
-- decides the destination). Verdict = the hand emptying.
-- item: {worn=, tied=, belt_noun=}; hand_id: exist id currently held.
function dr.items.restore(item, hand_id)
  local command, verb
  if item.worn then
    command, verb = "wear #" .. hand_id, patterns.wear
  elseif item.tied and item.belt_noun and item.belt_noun ~= "" then
    command = "tie #" .. hand_id .. " to my " .. item.belt_noun
    verb = patterns.tie
  else
    command, verb = "stow #" .. hand_id, patterns.stow
  end
  for attempt = 1, 3 do
    local outcome, text = dr.items.command(command, verb)
    -- Hand check regardless of the message.
    local waited = 0
    while waited <= 3000 do
      local hands = dr.hands()
      if hands.right.id ~= hand_id and hands.left.id ~= hand_id then
        return true
      end
      dr.wait_ms(250)
      waited = waited + 250
    end
    if outcome == "failure" and attempt == 3 then
      return false, text
    end
  end
  return false, "item is still in hand"
end

-- Unloads a launcher before giving/storing; "isn't loaded" is fine.
function dr.items.unload(item)
  local outcome, text =
    dr.items.command("unload my " .. dr.items.reference(item),
                  patterns.unload)
  return outcome ~= "timeout", text
end

local function item_ref(value)
  value = tostring(value or "")
  if string.sub(string.lower(value), 1, 3) == "my "
      or string.sub(value, 1, 1) == "#" then
    return value
  end
  return "my " .. value
end

local function current_room_tags()
  local here = dr.field("room")
  local tags = (here and here.tags) or {}
  if #tags > 0 then return tags end
  local room_id = tonumber(here and here.number)
  if room_id and dr.travel and type(dr.travel.room) == "function" then
    local room = dr.travel.room(room_id)
    if room then return room.tags or {} end
  end
  return {}
end

local function disposal_exchange(command, item, options, retries)
  dr.items.waitrt()
  local result = dr.command(command, {
    patterns.dispose.success,
    patterns.dispose.failure,
    patterns.dispose.retry,
    patterns.dispose.not_held,
  }, { scope = "line", timeout_ms = options.timeout_ms or 10000,
       complete_on_prompt = false })
  if result.reason ~= "match" then return false, result.reason end
  if result.pattern_index == 1 then return true end
  if result.pattern_index == 2 then return false, result.match end
  if retries <= 1 then return false, "dispose retry limit reached" end
  if result.pattern_index == 4 then
    local held = dr.items.acquire({ noun = item })
    if not held then return false, "item could not be reacquired" end
  end
  return dr.items.dispose_trash(item, options, retries - 1)
end

local trash_nouns = {
  "arms", "barrel", "basin", "basket", "bin", "birdbath", "bucket",
  "chamberpot", "gloop", "hole", "log", "puddle", "statue", "stump",
  "tangle", "tree", "turtle", "urn", "gelapod",
}

local function visible_trashcan(display)
  local text = string.lower(tostring(display or ""))
  if dr.match("azure \\w+ tree", text) then return nil end
  for _, noun in ipairs(trash_nouns) do
    if dr.match("(?i)\\b" .. noun .. "\\b", text) then
      if noun == "gloop" and string.find(text, "bucket of viscous gloop", 1, true) then
        return "bucket"
      elseif noun == "gloop" and string.find(text, "cauldron of viscous gloop", 1, true) then
        return "cauldron"
      elseif noun == "bucket" and string.find(text, "sturdy bucket", 1, true) then
        return "sturdy bucket"
      elseif noun == "basket" and string.find(text, "waste basket", 1, true) then
        return "waste basket"
      elseif noun == "bin" and string.find(text, "waste bin", 1, true) then
        return "waste bin"
      elseif noun == "bin" and string.find(text, "small bin concealed", 1, true) then
        return "small bin"
      elseif noun == "arms" then return "statue"
      elseif noun == "birdbath" then return "alabaster birdbath"
      elseif noun == "turtle" then return "stone turtle"
      elseif noun == "tree" and string.find(text, "darkened hollow", 1, true) then
        return "hollow"
      elseif noun == "basin" and string.find(text, "hollow stone basin", 1, true) then
        return "stone basin"
      elseif noun == "tangle" and string.find(text, "dark gap", 1, true) then
        return "dark gap"
      end
      return noun
    end
  end
  return nil
end

-- DRCI.dispose_trash-compatible routing. Policy stays in Lua/data: worn
-- receptacle, map metadata, structured room objects, guarded drop fallback.
function dr.items.dispose_trash(item, options, retries)
  if item == nil or tostring(item) == "" then return nil end
  options = options or {}
  retries = retries or 3
  if retries <= 0 then return false, "dispose retry limit reached" end
  -- Two readers, opposite needs. The PROTECTION guard keeps every word it
  -- was given: more words is a MORE specific match, so a full description
  -- is the safest thing to hand it.
  local described = tostring(item)
  local protected, protected_name = dr.items.is_protected(described)
  if protected then
    dr.log("REFUSED dispose of '" .. described
           .. "': it matches the protected item '"
           .. tostring(protected_name) .. "'")
    return nil, "protected item"
  end
  -- Anything that reaches the GAME is the opposite: the kb law caps it at
  -- ONE adjective + ONE noun, and dr.items.reference is the only thing
  -- allowed to build it. The game's hand tag carries the short name too,
  -- so the long description never matched the hand either (live
  -- 2026-09-14, "grimy marble pestle").
  local ref_noun, ref_adjective = dr.items.reference_parts(described)
  local noun = dr.items.reference({ noun = ref_noun, adjective = ref_adjective })
  local held = dr.items.held(noun, 0)
  if not held then
    held = dr.items.acquire({ noun = ref_noun, adjective = ref_adjective })
    if not held then return nil, "item is not held" end
  end
  protected, protected_name = dr.items.is_protected(held.text or held.noun)
  if protected then
    dr.log("REFUSED dispose of '" .. tostring(held.text or held.noun)
           .. "': it matches the protected item '" .. tostring(protected_name) .. "'")
    return nil, "protected item"
  end
  local held_ref = held.id and ("#" .. held.id) or item_ref(noun)

  local worn = tostring(options.worn_trashcan or "")
  local verb = tostring(options.worn_trashcan_verb or "")
  if worn == "" and dr.settings then
    worn = tostring(select(1, dr.settings.get(
      options.worn_field or "character.trash_container")) or "")
    verb = tostring(select(1, dr.settings.get(
      options.worn_verb_field or "character.trash_container_verb")) or "")
    if worn == "" and options.worn_field == nil then
      worn = tostring(select(1, dr.settings.get(
        "activities.tendme_worn_trashcan")) or "")
      verb = tostring(select(1, dr.settings.get(
        "activities.tendme_worn_trashcan_verb")) or "")
    end
  end
  if worn ~= "" then
    local ok = disposal_exchange("put " .. held_ref .. " in " .. item_ref(worn),
                                 noun, options, retries)
    if ok then
      if verb ~= "" then
        for _ = 1, 2 do
          dr.items.command(verb .. " " .. item_ref(worn), patterns.trashcan_verb)
        end
      end
      return true
    end
  end

  for _, tag in ipairs(current_room_tags()) do
    local trashcan = nil
    if string.sub(tag, 1, 14) == "meta:trashcan:" then
      trashcan = string.sub(tag, 15)
    end
    if trashcan then
      local command
      if trashcan == "gelapod" then
        for _, object in ipairs((dr.field("room") or {}).object_roster or {}) do
          if string.find(string.lower(object.display_name or ""), "gelapod", 1, true) then
            command = "feed " .. held_ref .. " to gelapod"
            break
          end
        end
      else
        command = "put " .. held_ref .. " in " .. trashcan
      end
      if command then
        local ok = disposal_exchange(command, noun, options, retries)
        if ok then return true end
      end
      break
    end
  end

  local room = dr.field("room") or {}
  for _, object in ipairs(room.object_roster or {}) do
    local trashcan = visible_trashcan(object.display_name)
    if trashcan then
      local command = trashcan == "gelapod"
        and ("feed " .. held_ref .. " to gelapod")
        or ("put " .. held_ref .. " in " .. trashcan)
      local ok = disposal_exchange(command, noun, options, retries)
      if ok then return true end
    end
  end
  return disposal_exchange("drop " .. held_ref, noun, options, retries)
end

local function normalized(value)
  local source = string.lower(tostring(value or ""))
  local pieces = {}
  local current = ""
  for index = 1, #source do
    local character = string.sub(source, index, index)
    if (character >= "a" and character <= "z")
        or (character >= "0" and character <= "9") or character == "'" then
      current = current .. character
    elseif current ~= "" then
      pieces[#pieces + 1] = current
      current = ""
    end
  end
  if current ~= "" then pieces[#pieces + 1] = current end
  return table.concat(pieces, " ")
end

local function refresh_inventory()
  -- Plain command class: a non-general class needs a dispatch lease the
  -- gear callers never hold (live-caught 2026-08-22: "missing inventory
  -- lease" killed master-train after a burgle pawn sale; same fix as
  -- get_combat_items in 62-equipment).
  -- Anchored on the listing's own first line (live 2026-08-15); a
  -- timeout is a FATAL stop inside the door.
  dr.commands.read("inv list full",
    "(?i)^You take a moment and rummage about your person")
  return true
end

local function configured_sets()
  local sets, reason = dr.settings.get("gear_sets")
  if sets == nil then return nil, reason or "gear_sets is not configured" end
  return sets
end

dr.gear = dr.gear or {}

function dr.gear.verify_set(name, refresh)
  local sets, reason = configured_sets()
  if not sets then return false, reason end
  local wanted = sets[tostring(name)]
  if type(wanted) ~= "table" or #wanted == 0 then
    return false, "gear set '" .. tostring(name) .. "' is not configured"
  end
  if refresh ~= false then refresh_inventory() end
  local worn = {}
  for _, item in ipairs((dr.field("inventory") or {}).items or {}) do
    if item.worn == true then worn[normalized(item.display_name)] = true end
  end
  local missing = {}
  for _, description in ipairs(wanted) do
    if not worn[normalized(description)] then missing[#missing + 1] = description end
  end
  if #missing > 0 then return false, "missing worn gear: " .. table.concat(missing, "; ") end
  return true
end

function dr.gear.wear_set(name)
  local sets, reason = configured_sets()
  if not sets then return false, reason end
  local wanted = sets[tostring(name)]
  if type(wanted) ~= "table" or #wanted == 0 then
    return false, "gear set '" .. tostring(name) .. "' is not configured"
  end
  refresh_inventory()
  local target = {}
  for _, description in ipairs(wanted) do target[normalized(description)] = description end
  local gear, gear_error = dr.gear.list()
  if not gear then return false, gear_error end
  local configured = {}
  for _, item in ipairs(gear.items or {}) do configured[normalized(item.description)] = item end
  local combat = { armor = true, shield = true, weapon = true, brawling = true }

  for _, observed in ipairs((dr.field("inventory") or {}).items or {}) do
    local key = normalized(observed.display_name)
    local definition = configured[key]
    if observed.worn == true and definition and combat[definition.category]
        and not target[key] and observed.observed_id then
      local outcome = dr.items.command("remove #" .. observed.observed_id,
                                    patterns.remove)
      if outcome == "failure" then return false, "could not remove " .. observed.display_name end
      local hand = dr.items.held(definition.noun, 3000)
      if not hand then return false, "removed gear did not arrive in hand" end
      local stowed = dr.items.restore({ noun = definition.noun }, hand.id)
      if not stowed then return false, "could not stow " .. observed.display_name end
    end
  end

  refresh_inventory()
  for key, description in pairs(target) do
    local present = false
    local candidate
    for _, observed in ipairs((dr.field("inventory") or {}).items or {}) do
      if normalized(observed.display_name) == key then
        if observed.worn == true then present = true else candidate = observed end
      end
    end
    if not present then
      local definition = configured[key] or {}
      local held = dr.items.held(definition.noun or description, 0)
      if not held and candidate and candidate.retrieval_command then
        dr.items.command(candidate.retrieval_command, patterns.get)
        held = dr.items.held(definition.noun or description, 3000)
      end
      if not held then
        held = dr.items.acquire({ noun = definition.noun or description,
                                  adjective = definition.adjective })
      end
      if not held then return false, "could not retrieve " .. description end
      local outcome = dr.items.command("wear #" .. held.id, patterns.wear)
      if outcome == "failure" then return false, "could not wear " .. description end
    end
  end
  refresh_inventory()
  return dr.gear.verify_set(name, false)
end
