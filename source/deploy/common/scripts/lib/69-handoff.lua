-- Cooperative cross-character pouch handoff for Master Train.
--
-- The engine mailbox is only transport.  Jang owns one start/ready pair per
-- configured giver, and activities call checkpoint only at their established
-- safe boundaries.  There is no background scanner, worker script, or queue
-- policy here.

dr.handoff = dr.handoff or {}

local handoff = dr.handoff
local support = dr.activity_support
local equipment = dr.equipment

local COORDINATOR = "Jang"
local ROOM = 2032019 -- Lich room 2800, Lake of Tears East Gate Road.
local DEFAULT_PARTICIPANTS = { "Alaint", "Brachius", "Dehaka", "Tirax", "Braxa" }
local START = "handoff start"
local START_TEST = "handoff start test"
-- .handofftest (Brachius 2026-09-20): a real handoff limited to some kinds.
-- The notice carries them: "handoff start kinds=pouches,boxes".
local START_KINDS = "handoff start kinds="
local READY = "handoff ready"
local KINDS = { pouches = true, scrolls = true, boxes = true }
local KIND_ORDER = { "pouches", "scrolls", "boxes" }
local RENDEZVOUS_TIMEOUT = 4 * 60
local ACTIVE_TIMEOUT = 2 * 60
local GIVER_TIMEOUT = 6 * 60

-- "antelope vellum" (Brachius 2026-09-25): looted as a scroll by the hunt but
-- missing here, so they piled up in Jang's backpack instead of reaching
-- Tirax.
local SCROLL_REFS = {
  "hhr'lav'geluhh bark", "smudged parchment", "tattered papyrus",
  "faded vellum", "antelope vellum", "moldering scroll", "tattered scroll",
  "yellowed scroll", "illuminated scroll", "fine scroll", "clay tablet",
  "wax tablet", "papyrus roll", "ostracon", "seishaka leaf",
}
local BOX_REFS = { "jewel box", "keepsake box" }
-- The GET reference vs. the words the game prints: "get my jewel box"
-- works, but a rummage lists "a small anli jewelry box ...", which never
-- contains "jewel box". The rummage-first check (2026-08-31) therefore
-- skipped every jewelry box until 2026-09-08 (Braxa got only the keepsake).
local BOX_TEXT = { ["jewel box"] = "jewelry box", ["keepsake box"] = "keepsake box" }

local state = {
  initialized = false,
  flags = {},
  tests = {},
  kinds = {},              -- per giver: nil = every kind, or a set of KINDS
  giver_pending = false,
  giver_test = false,
  giver_kinds = nil,       -- this giver's own limit for the pending handoff
  received_scrolls = 0,    -- Tirax: scrolls Jang handed over this pass
  deferred_control = nil,
}

-- Kind words -> a set, nil for "every kind". Unknown words are a FATAL
-- (a typo must never silently mean "everything").
local function parse_kinds(words)
  local set, count = {}, 0
  for _, word in ipairs(words or {}) do
    local kind = string.lower(tostring(word or ""))
    if kind ~= "" then
      if not KINDS[kind] then
        error("FATAL: unknown handoff kind '" .. tostring(word)
          .. "' (use pouches, scrolls, boxes)", 0)
      end
      if not set[kind] then
        set[kind] = true
        count = count + 1
      end
    end
  end
  if count == 0 or count == #KIND_ORDER then return nil end
  return set
end

local function kinds_text(kinds)
  if kinds == nil then return "pouches, scrolls, boxes" end
  local listed = {}
  for _, kind in ipairs(KIND_ORDER) do
    if kinds[kind] then listed[#listed + 1] = kind end
  end
  return table.concat(listed, ", ")
end

local function kinds_notice(kinds)
  if kinds == nil then return START end
  local listed = {}
  for _, kind in ipairs(KIND_ORDER) do
    if kinds[kind] then listed[#listed + 1] = kind end
  end
  return START_KINDS .. table.concat(listed, ",")
end

-- The kinds a notice carries, or nil for every kind; false when the text
-- is not a kinds notice at all.
local function notice_kinds(text)
  if string.sub(text, 1, #START_KINDS) ~= START_KINDS then return false end
  local rest = string.sub(text, #START_KINDS + 1)
  local words = {}
  local cursor = 1
  while cursor <= #rest do
    local comma = string.find(rest, ",", cursor, true)
    local word
    if comma then
      word = string.sub(rest, cursor, comma - 1)
      cursor = comma + 1
    else
      word = string.sub(rest, cursor)
      cursor = #rest + 1
    end
    if word ~= "" then words[#words + 1] = word end
  end
  return parse_kinds(words)
end

local function wants(kinds, kind)
  return kinds == nil or kinds[kind] == true
end

local function message(text)
  dr.log("[handoff] " .. text)
end

local function setting(id, default)
  local value, why = dr.config.get(id)
  if value == nil then
    if why == "unknown_setting" or why == "unavailable" then return default end
    error("handoff could not read " .. id .. ": " .. tostring(why), 0)
  end
  return value
end

local function same(a, b)
  return string.lower(tostring(a or "")) == string.lower(tostring(b or ""))
end

local function current_room()
  return tonumber((dr.field("room") or {}).number)
end

local function participants()
  local configured = setting("handoff_participants", nil)
  local values = type(configured) == "table" and configured or DEFAULT_PARTICIPANTS
  local result, seen = {}, {}
  for _, value in ipairs(values) do
    local name = tostring(value or "")
    if dr.match("^[A-Za-z][A-Za-z'-]*$", name) and not same(name, COORDINATOR) then
      local key = string.lower(name)
      if not seen[key] then
        seen[key] = true
        result[#result + 1] = name
      end
    end
  end
  if #result == 0 then return DEFAULT_PARTICIPANTS end
  return result
end

-- Active Scripts row: the role this character actually owns (receiver on
-- the coordinator, giver on configured participants) and its current
-- protocol phase. idle when loaded with no request (list_issues.md).
-- restart_clock: the row's clock restarts, so after a completed handoff it
-- reads "how long since the last handoff" (user 2026-09-08).
local function publish_role(state_name, detail, restart_clock)
  if type(dr.status_publish) ~= "function" then return end
  if not (state.coordinator or state.giver) then return end
  dr.status_publish({
    id = "handoff",
    label = state.coordinator and "Handoff receiver" or "Handoff giver",
    state = state_name, detail = detail or "",
    restart_clock = restart_clock == true,
  })
end

local function initialize()
  if state.initialized then return end
  state.initialized = true
  state.character = tostring(dr.character() or "")
  state.coordinator = same(state.character, COORDINATOR)
  state.threshold = tonumber(setting("handoff_pouch_threshold", nil))
  state.giver = not state.coordinator and state.threshold ~= nil
  state.participants = participants()
  for _, name in ipairs(state.participants) do
    state.flags[name] = { start = false, ready = false }
    state.tests[name] = false
    state.kinds[name] = nil
  end
  publish_role("idle")
end

local function participant_name(value)
  for _, name in ipairs(state.participants) do
    if same(name, value) then return name end
  end
  return nil
end

local function record_notice(notice)
  if not state.coordinator or type(notice) ~= "table"
      or notice.reason ~= "message" then return end
  local owner = notice.source_owner or {}
  local sender = participant_name(owner.character_id)
  if not sender then return end
  local text = string.lower(tostring(notice.text or ""))
  if text == START or text == START_TEST then
    state.flags[sender].start = true
    state.tests[sender] = text == START_TEST
    state.kinds[sender] = nil
  elseif text == READY then
    state.flags[sender].ready = true
  else
    local kinds = notice_kinds(text)
    if kinds ~= false then
      state.flags[sender].start = true
      state.tests[sender] = false
      state.kinds[sender] = kinds
    end
  end
end

local function drain_notices()
  if not state.coordinator then return end
  for _, notice in ipairs(dr.workflow.drain()) do record_notice(notice) end
end

local function any_start()
  for _, name in ipairs(state.participants) do
    if state.flags[name].start then return true end
  end
  return false
end

-- Every notice is addressed to the script on Jang that reads it: his
-- Master Train, or the receiver script the tester starts. Never "whatever
-- script started last" (Brachius 2026-09-21: an afk restart on Jang made afk
-- the last-started script and a night of requests went to its mailbox
-- unread while the givers timed out).
local RECEIVER_MASTER_TRAIN = "master-train"
state.receiver_script = RECEIVER_MASTER_TRAIN

local function send_notice(text)
  local result = dr.workflow.send(COORDINATOR, text, {
    ttl_ms = 60 * 60 * 1000, script = state.receiver_script,
  })
  return type(result) == "table" and result.reason == "sent"
end

local function request_test()
  initialize()
  if state.coordinator then
    message("handoff-test is giver-only; run Jang's Master Train normally.")
    return false
  end
  if not state.giver then
    message("handoff-test is unavailable because this character has no handoff threshold.")
    return false
  end
  if state.giver_pending then return true end
  if not send_notice(START_TEST) then
    message("Could not notify Jang; make sure Jang's Master Train is running.")
    return false
  end
  state.giver_pending = true
  state.giver_test = true
  publish_role("waiting", "test handoff requested")
  message("Test handoff requested; waiting for the next safe boundary.")
  return true
end

local function poll_control()
  if type(dr.master_train) ~= "table"
      or type(dr.master_train.take_control) ~= "function" then return end
  local control = dr.master_train.take_control()
  if control == "handoff-test" then
    request_test()
  elseif control ~= nil then
    state.deferred_control = control
  end
end

function handoff.take_control()
  initialize()
  if state.deferred_control ~= nil then
    local value = state.deferred_control
    state.deferred_control = nil
    return value
  end
  poll_control()
  if state.deferred_control ~= nil then
    local value = state.deferred_control
    state.deferred_control = nil
    return value
  end
  return nil
end

function handoff.poll()
  initialize()
  poll_control()
  drain_notices()
end

function handoff.pending()
  handoff.poll()
  if state.coordinator then return any_start() end
  return state.giver_pending == true
end

function handoff.hunt_stop_requested()
  return handoff.pending()
end

local function literal_count(text, needle)
  text, needle = string.lower(tostring(text or "")), string.lower(tostring(needle or ""))
  local count, cursor = 0, 1
  while needle ~= "" do
    local found = string.find(text, needle, cursor, true)
    if not found then break end
    count = count + 1
    cursor = found + #needle
  end
  return count
end

local function pouch_adjectives()
  local hunting = tostring(setting("gem_pouch_adjective", "") or "")
  local picking = tostring(setting("activities.pick_box_pouch_adjective", "") or "")
  local result = {}
  for _, adjective in ipairs({ hunting, picking }) do
    if adjective ~= "" then
      local duplicate = false
      for _, existing in ipairs(result) do
        if same(existing, adjective) then duplicate = true end
      end
      if not duplicate then result[#result + 1] = adjective end
    end
  end
  if #result < 2 then
    error("handoff needs both hunting and box-picking pouch adjectives", 0)
  end
  return result
end

local function pouch_ref(adjective)
  return same(adjective, "gem") and "gem pouch" or adjective .. " pouch"
end

local function pouch_description(adjective)
  return same(adjective, "gem") and "gem pouch" or adjective .. " gem pouch"
end

local function count_pouches(container)
  local result = dr.commands.read("rummage /C pouch in my " .. container,
    "(?i)^You rummage through", {
      failure = "(?i)I could not find what you were referring to|What were you referring to",
    })
  local text = table.concat(result.lines or {}, " \n")
  local count = 0
  for _, adjective in ipairs(pouch_adjectives()) do
    count = count + literal_count(text, pouch_description(adjective))
  end
  return count
end

-- Jewelry and keepsake boxes in the same container, any mix (Brachius
-- 2026-10-06: five of them call a handoff as a full pouch does).
local function count_boxes(container)
  local result = dr.commands.read("rummage /C box in my " .. container,
    "(?i)^You rummage through", {
      failure = "(?i)I could not find what you were referring to|What were you referring to",
    })
  local text = table.concat(result.lines or {}, " \n")
  local count = 0
  for _, ref in ipairs(BOX_REFS) do
    count = count + literal_count(text, BOX_TEXT[ref])
  end
  return count
end

function handoff.check_threshold_after_completed_hunt(reason)
  initialize()
  if not state.giver or state.giver_pending then return false end
  if not state.threshold or state.threshold <= 0 then return false end
  local container = tostring(setting("full_pouch_container", "") or "")
  if container == "" then error("handoff full pouch container is not configured", 0) end
  local pouches = count_pouches(container)
  local box_threshold = tonumber(setting("handoff_box_threshold", nil))
  local boxes = (box_threshold and box_threshold > 0) and count_boxes(container) or 0
  local due = pouches >= state.threshold
    or (box_threshold and box_threshold > 0 and boxes >= box_threshold)
  if not due then return false end
  message(pouches .. " full pouch(es) and " .. boxes .. " jewelry/keepsake box(es) in "
          .. container .. ": handoff requested.")
  if not send_notice(START) then
    message("Pouch threshold reached, but Jang's Master Train is not available.")
    return false
  end
  state.giver_pending = true
  state.giver_test = false
  publish_role("waiting", "handoff requested")
  message("Pouch threshold reached after " .. tostring(reason)
    .. "; handoff requested and waiting for the next safe boundary.")
  return true
end

local function walk_to(room, label)
  local ok, why = dr.travel.walk_to(room, label)
  if not ok then error("handoff travel failed: " .. tostring(why), 0) end
end

local function clean_hands()
  dr.wait_roundtime()
  if not equipment.empty_hands() then error("handoff could not empty both hands", 0) end
end

local function command(command_text, patterns, timeout_ms)
  return support.command(command_text, patterns, { timeout_ms = timeout_ms or 15000 })
end

-- Every handoff store goes through the library's DRCI put-away (Lich's
-- put_away_item? patterns: closed-container open-and-retry, item-update
-- retry, anchored success/failure lines).  The homemade two-line pattern
-- that lived here matched the bare word "full", so "You feel fully rested."
-- arriving before "You put your tablet..." read as a failed store
-- (Jang, 2026-09-17).
local function put_held(reference, container)
  return equipment.drci_put_away_item(reference, container)
end

local function give_held(receiver, reference)
  local result = command("give " .. receiver, {
    "(?i)^" .. receiver .. " puts",
    "(?i)declines|not here|don't see",
  }, 20000)
  if result.reason == "match" and result.pattern_index == 1 then return true end
  equipment.drci_stow_item(reference)
  error(receiver .. " did not accept " .. reference, 0)
end

local function give_one_from(refs, container, receiver)
  for _, ref in ipairs(refs) do
    if equipment.drci_get_item(ref, container) then
      give_held(receiver, ref)
      return true
    end
  end
  return false
end

local function give_all_from(ref, container, receiver)
  while equipment.drci_get_item(ref, container) do give_held(receiver, ref) end
end

-- Rummage-first (2026-08-31, fixes the measured handoff slowness): every
-- drci_get_item MISS costs ~1.1s (the library's Ruby-faithful settle
-- poll), and the giver used to blind-probe every scroll/box/pouch type —
-- ~15s of misses for a character with no scrolls. One rummage names what
-- the container actually holds (Lich's DRCI counts the same way); only
-- types that appear are probed. Real match pattern per the 2026-08-28
-- prompt-race rule.
local function container_listing(container)
  local result = support.command("rummage my " .. container, {
    "(?i)^You rummage .*",
    "(?i)That would accomplish nothing|What were you referring",
  }, { timeout_ms = 15000, maximum_buffer_characters = 32768,
       maximum_diagnostic_lines = 80 })
  if result.reason ~= "match" or result.pattern_index ~= 1 then
    error("handoff could not rummage " .. container .. ": "
          .. tostring(result.match or result.reason), 0)
  end
  return string.lower(tostring(result.text or result.match or ""))
end

local function listing_has(listing, description)
  return string.find(listing, string.lower(description), 1, true) ~= nil
end

local function held_reference()
  return equipment.right_hand() or equipment.left_hand()
end

local function received_ref(held)
  local lower = string.lower(tostring(held or ""))
  for _, ref in ipairs(BOX_REFS) do
    if string.find(lower, BOX_TEXT[ref], 1, true) then return ref end
  end
  for _, ref in ipairs(SCROLL_REFS) do
    if string.find(lower, ref, 1, true) then return ref end
  end
  return equipment.get_noun(held)
end

local function accept_item()
  local result = command("accept", {
    "(?i)^You accept", "(?i)not being offered|no one is offering",
  })
  if result.reason ~= "match" or result.pattern_index ~= 1 then
    error("handoff could not accept the offered item", 0)
  end
  dr.wait_ms(150)
  local held = held_reference()
  if not held then error("accepted handoff item did not arrive in hand", 0) end
  return held
end

local function wait_game_event(other, deadline)
  while os.time() < deadline do
    local remaining = math.max(1, deadline - os.time())
    local event = dr.wait_regex({
      "(?i)^" .. other .. " offers you",
      "(?i)^" .. other .. " nods to you\\b",
    }, { scope = "line", timeout_ms = math.min(remaining * 1000, 1000),
         complete_on_prompt = false, maximum_buffer_characters = 8192,
         maximum_diagnostic_lines = 50 })
    if event.reason == "match" then return event.pattern_index end
    if event.reason ~= "timeout" then
      error("handoff wait ended: " .. tostring(event.reason), 0)
    end
  end
  return nil
end

local function store_jang_item(held, test_mode)
  local lower = string.lower(held)
  if string.find(lower, "pouch", 1, true) then
    if test_mode then
      if not put_held("pouch", "backpack") then
        error("Jang could not store the test pouch", 0)
      end
    elseif not put_held("pouch", "thigh bag")
        and not put_held("pouch", "backpack") then
      error("Jang could not store the received pouch", 0)
    end
  else
    local ref = received_ref(held)
    if not ref or not put_held(ref, "backpack") then
      error("Jang could not store received " .. tostring(held), 0)
    end
  end
end

local function prepare_tirax_chest()
  if not equipment.drci_get_item("chest", "backpack") then
    error("Tirax could not get his scroll chest from backpack", 0)
  end
  if not equipment.open_container("my chest") then
    error("Tirax could not open his scroll chest", 0)
  end
  local result = command("swap", { "(?i)^You move", "(?i)nothing to swap|nothing in" })
  if result.reason ~= "match" or result.pattern_index ~= 1 then
    error("Tirax could not move his scroll chest to the left hand", 0)
  end
  return true
end

local function finish_tirax_chest(active)
  if not active then return end
  command("close my chest", { "(?i)^You close|already closed", "(?i)What were" })
  if not put_held("chest", "backpack") then
    error("Tirax could not return his scroll chest to backpack", 0)
  end
end

-- `chest` is prepared by the caller BEFORE the ready notice (Brachius
-- 2026-09-20): Jang offers the moment he has start + ready, so any chest
-- work after the notice races his offer and the offer is missed.
local function wait_for_jang(deadline, chest)
  local timed_out = false
  local ok, problem = pcall(function()
    -- The ready notice is the LAST thing before the wait for the offer
    -- (Brachius 2026-09-20): it is what makes Jang offer, so nothing may sit
    -- between it and the wait.
    if not send_notice(READY) then error("could not send Jang the ready notice", 0) end
    while true do
      local event = wait_game_event(COORDINATOR, deadline)
      if not event then timed_out = true break end
      if event == 2 then break end
      local held = accept_item()
      if chest then
        local ref = received_ref(held)
        if not ref or not put_held(ref, "chest") then
          error("Tirax could not store received scroll " .. tostring(held), 0)
        end
        state.received_scrolls = state.received_scrolls + 1
      elseif same(state.character, "Braxa") then
        if not put_held("box", "pack") then error("Braxa could not store received box", 0) end
      elseif not equipment.drci_stow_item(held) then
        error("could not stow item received from Jang", 0)
      end
    end
  end)
  finish_tirax_chest(chest)
  if not ok then error(problem, 0) end
  return not timed_out
end

local function test_container()
  local full = tostring(setting("full_pouch_container", "") or "")
  if full == "" then error("handoff full pouch container is not configured", 0) end
  if count_pouches(full) > 0 then return full end
  local spare = tostring(setting("spare_gem_pouch_container", "") or "")
  if spare == "" then
    error("handoff-test found no full pouch and no spare pouch container", 0)
  end
  if count_pouches(spare) > 0 then return spare end
  error("handoff-test found no configured pouch in " .. full .. " or " .. spare, 0)
end

-- kinds: nil = every kind (a normal handoff), or the set the tester
-- chose. A kind with nothing on hand simply gives nothing; the motions
-- around it are unchanged.
local function give_payload(test_mode, kinds)
  local source = tostring(setting("full_pouch_container", "") or "")
  if source == "" then error("handoff full pouch container is not configured", 0) end
  local refs = {}
  for _, adjective in ipairs(pouch_adjectives()) do refs[#refs + 1] = pouch_ref(adjective) end
  if test_mode then
    if not give_one_from(refs, test_container(), COORDINATOR) then
      error("handoff-test could not retrieve its test pouch", 0)
    end
    return
  end
  local listing = container_listing(source)
  if wants(kinds, "pouches") then
    for _, adjective in ipairs(pouch_adjectives()) do
      -- Rummage shows the full description ("suede gem pouch"); the get
      -- command uses the shorter ref ("suede pouch").
      if listing_has(listing, pouch_description(adjective)) then
        give_all_from(pouch_ref(adjective), source, COORDINATOR)
      end
    end
  end
  if wants(kinds, "boxes") and not same(state.character, "Braxa") then
    for _, ref in ipairs(BOX_REFS) do
      if listing_has(listing, BOX_TEXT[ref]) then give_all_from(ref, source, COORDINATOR) end
    end
  end
  if wants(kinds, "scrolls") and not same(state.character, "Tirax") then
    for _, ref in ipairs(SCROLL_REFS) do
      if listing_has(listing, ref) then give_all_from(ref, source, COORDINATOR) end
    end
  end
end

-- F2P banking through the handoff (Brachius 2026-09-22): after the pouches
-- the giver hands Jang its platinum Dokoras above the keep amount, in ONE
-- give. Free-to-play allows one coin handoff per cooldown; the limit line
-- means keep it this time, never an error. Dokoras only; gold, silver and
-- copper stay. No accept on Jang's side: "give <name> N platinum dokoras"
-- answers "You give N platinum Dokoras to <name>." (sell-loot-f2p, live).
local function platinum_dokoras_on_hand()
  -- `wealth dokoras` answers with the one Dokoras line; no line = FATAL.
  local copper, why = dr.money.wealth_copper("Dokoras")
  if copper == nil then
    error("FATAL: handoff could not read WEALTH: " .. tostring(why), 0)
  end
  return math.floor(copper / 10000)
end

local function give_platinum(receiver)
  if setting("handoff_give_platinum", false) ~= true then return end
  local keep = tonumber(setting("handoff_keep_platinum", 20)) or 20
  local held = platinum_dokoras_on_hand()
  if held == nil then
    message("No Dokoras on hand; nothing to give " .. receiver .. ".")
    return
  end
  local amount = held - keep
  if amount <= 0 then
    message("Platinum on hand (" .. held .. ") is within the keep amount ("
      .. keep .. "); nothing to give " .. receiver .. ".")
    return
  end
  local result = command("give " .. receiver .. " " .. amount .. " platinum dokoras", {
    "(?i)^You give " .. amount .. " platinum Dokoras? to " .. receiver .. "\\.",
    "(?i)exceeded your coin handoff limit",
    "(?i)not interested in taking coins|I don't know who|don't have (?:that many|that much)",
  })
  if result.reason == "match" and result.pattern_index == 1 then
    message("Gave " .. receiver .. " " .. amount .. " platinum dokoras; kept " .. keep .. ".")
  elseif result.reason == "match" and result.pattern_index == 2 then
    message("F2P coin handoff limit is in effect; keeping the platinum this time.")
  else
    error("FATAL: giving " .. amount .. " platinum dokoras to " .. receiver
      .. " failed: " .. tostring(result.match or result.reason), 0)
  end
end

-- Tirax's scroll management (Lich: scroll-manage after the giver's nod,
-- only when this pass handed him at least one scroll). Loud on failure.
local function sort_tirax_scrolls()
  local count = state.received_scrolls
  state.received_scrolls = 0
  if not same(state.character, "Tirax") or count <= 0 then return end
  message("Sorting " .. count .. " scroll(s) received this handoff.")
  local outcome = dr.activities.run("scroll-manage", {})
  if type(outcome) ~= "table" or outcome.ok ~= true then
    error("FATAL: scroll-manage after the handoff did not complete: "
      .. tostring(type(outcome) == "table" and (outcome.error or outcome.status)
                  or "no result"), 0)
  end
end

local function run_giver(context, options)
  local origin = current_room()
  if not origin then error("handoff cannot determine giver origin room", 0) end
  local test_mode = state.giver_test
  local kinds = state.giver_kinds
  message("Starting " .. (test_mode and "test " or "") .. "handoff with Jang"
    .. (kinds and (" (" .. kinds_text(kinds) .. ")") or "") .. ".")
  clean_hands()
  walk_to(ROOM, "the handoff room")
  state.received_scrolls = 0
  -- Everything the receiver needs in hand comes BEFORE the ready notice;
  -- the notice itself is sent inside wait_for_jang, right before the wait.
  local chest = same(state.character, "Tirax") and prepare_tirax_chest() or false
  if not wait_for_jang(os.time() + GIVER_TIMEOUT, chest) then
    message("Handoff timed out waiting for Jang; skipping it and continuing.")
    state.giver_pending, state.giver_test, state.giver_kinds = false, false, nil
    publish_role("idle", "handoff timed out")
    clean_hands()
    local return_room = tonumber(options and options.return_room) or origin
    if current_room() ~= return_room then walk_to(return_room, "the pre-handoff room") end
    return false
  end
  give_payload(test_mode, kinds)
  if not test_mode then give_platinum(COORDINATOR) end
  support.command("nod " .. COORDINATOR)
  message("Handoff with Jang complete.")
  state.giver_pending, state.giver_test, state.giver_kinds = false, false, nil
  publish_role("idle", "last handoff complete", true)
  clean_hands()
  -- Jang is no longer waiting on this pair: Tirax sorts what he received
  -- before going back (the sorting room is his own walk).
  sort_tirax_scrolls()
  local return_room = tonumber(options and options.return_room) or origin
  if current_room() ~= return_room then walk_to(return_room, "the pre-handoff room") end
  return true
end

local function receive_from(giver, test_mode, deadline)
  equipment.open_container("my thigh bag")
  local timed_out = false
  while true do
    local event = wait_game_event(giver, deadline)
    if not event then timed_out = true break end
    if event == 2 then break end
    store_jang_item(accept_item(), test_mode)
  end
  command("close my thigh bag", {
    "(?i)^You close|already closed", "(?i)What were",
  })
  return not timed_out
end

local function give_forwarded(giver, kinds)
  if same(giver, "Tirax") and wants(kinds, "scrolls") then
    local listing = container_listing("backpack")
    for _, ref in ipairs(SCROLL_REFS) do
      if listing_has(listing, ref) then give_all_from(ref, "backpack", giver) end
    end
  elseif same(giver, "Braxa") and wants(kinds, "boxes") then
    local listing = container_listing("backpack")
    for _, ref in ipairs(BOX_REFS) do
      if listing_has(listing, BOX_TEXT[ref]) then give_all_from(ref, "backpack", giver) end
    end
  end
end

local function wait_for_ready(deadline)
  while os.time() < deadline do
    drain_notices()
    for _, name in ipairs(state.participants) do
      if state.flags[name].start and state.flags[name].ready then return true end
    end
    local remaining = math.max(1, deadline - os.time())
    record_notice(dr.workflow.receive({ timeout_ms = math.min(remaining * 1000, 1000) }))
  end
  return false
end

local function coordinate_jang(context, options)
  local origin = current_room()
  if not origin then error("handoff cannot determine Jang origin room", 0) end
  message("Handoff starting; moving to the rendezvous.")
  clean_hands()
  walk_to(ROOM, "the handoff room")
  local deadline = os.time() + RENDEZVOUS_TIMEOUT
  if not wait_for_ready(deadline) then
    message("Handoff timed out before a giver was ready; continuing without it.")
    for _, name in ipairs(state.participants) do
      state.flags[name].start, state.flags[name].ready = false, false
      state.tests[name] = false
    end
    clean_hands()
    local return_room = tonumber(options and options.return_room) or origin
    if current_room() ~= return_room then walk_to(return_room, "the pre-handoff room") end
    return false
  end

  while true do
    drain_notices()
    local processed = false
    for _, giver in ipairs(state.participants) do
      local flags = state.flags[giver]
      if flags.start and flags.ready then
        processed = true
        local kinds = state.kinds[giver]
        message("Starting handoff with " .. giver
          .. (kinds and (" (" .. kinds_text(kinds) .. ")") or "") .. ".")
        local pair_deadline = os.time() + ACTIVE_TIMEOUT
        give_forwarded(giver, kinds)
        support.command("nod " .. giver)
        if receive_from(giver, state.tests[giver], pair_deadline) then
          message("Handoff with " .. giver .. " complete.")
        else
          message("Handoff with " .. giver .. " timed out; skipping them and continuing.")
        end
        flags.start, flags.ready = false, false
        state.tests[giver] = false
        state.kinds[giver] = nil
      end
    end
    drain_notices()
    if not any_start() then break end
    if not processed and not wait_for_ready(deadline) then
      message("Handoff timed out waiting for a giver's ready notice; continuing without them.")
      for _, name in ipairs(state.participants) do
        state.flags[name].start, state.flags[name].ready = false, false
        state.tests[name] = false
      end
      break
    end
  end

  clean_hands()
  local return_room = tonumber(options and options.return_room) or origin
  if current_room() ~= return_room then walk_to(return_room, "the pre-handoff room") end
  message("Handoff pass complete.")
  publish_role("idle", "last handoff complete", true)
  return true
end

function handoff.checkpoint(context, options)
  handoff.poll()
  if state.coordinator and any_start() then
    -- Graceful stop (.gka): a handoff in progress must complete — an
    -- interrupted exchange strands items mid-offer. The generic
    -- command-boundary checkpoint is suppressed for the whole exchange;
    -- the graceful halt lands at the next master-train boundary instead.
    dr.activity_support.suppress_graceful_checkpoint(true)
    local ok, result = pcall(coordinate_jang, context, options)
    dr.activity_support.suppress_graceful_checkpoint(false)
    if not ok then error(result, 0) end
    return result
  elseif state.giver and state.giver_pending then
    dr.activity_support.suppress_graceful_checkpoint(true)
    local ok, result = pcall(run_giver, context, options)
    dr.activity_support.suppress_graceful_checkpoint(false)
    if not ok then error(result, 0) end
    return result
  end
  return false
end

handoff.room = ROOM

-- ---- .handofftest (Brachius 2026-09-20) ------------------------------------
-- A REAL handoff on demand, run from an idle giver, limited to the kinds
-- named on the command line (none = all three). Jang running Master
-- Train gets the notice and does it at his next safe boundary like any
-- handoff; an idle Jang gets the receiver script started on his session
-- first (dr.scripts.start_on), then the notice. Never an empty pouch:
-- that is `.master-train handoff-test`, which is unchanged.
local RECEIVER_SCRIPT = "handoff-receive"
local RECEIVER_WAIT = 60

handoff.parse_kinds = parse_kinds
handoff.kinds_notice = kinds_notice
handoff.notice_kinds = notice_kinds
handoff.kinds_text = kinds_text

function handoff.run_test(words)
  initialize()
  if state.coordinator then
    error("FATAL: .handofftest runs from a giver, not from Jang", 0)
  end
  if not state.giver then
    error("FATAL: " .. state.character .. " has no handoff threshold"
      .. " configured, so he is not a giver", 0)
  end
  if type(dr.scripts.start_on) ~= "function" then
    error("FATAL: this GrayDR has no dr.scripts.start_on; relaunch onto the"
      .. " package that has it", 0)
  end
  local kinds = parse_kinds(words)
  message("Test handoff (" .. kinds_text(kinds) .. ") with Jang.")

  -- Who answers on Jang's side.
  local status, why = dr.scripts.start_on(COORDINATOR, RECEIVER_SCRIPT, {},
                                          { unless_running = "master-train" })
  if status == nil then
    error("FATAL: could not reach Jang: " .. tostring(why), 0)
  elseif status == "started" then
    state.receiver_script = RECEIVER_SCRIPT
    message("Jang is idle: his receiver script is started; he ends where he stands.")
  elseif status == "busy:master-train" then
    state.receiver_script = RECEIVER_MASTER_TRAIN
    message("Jang's Master Train is running: he does the handoff at his next"
      .. " safe boundary and carries on.")
  elseif status == "already_running" then
    state.receiver_script = RECEIVER_SCRIPT
    message("Jang's receiver script is already running.")
  else
    -- "busy:<script>": some other script owns Jang's mailbox.
    error("FATAL: Jang is running " .. string.sub(tostring(status), 6)
      .. "; stop it or start his Master Train first", 0)
  end

  if not send_notice(kinds_notice(kinds)) then
    error("FATAL: could not send Jang the start notice", 0)
  end
  state.giver_pending, state.giver_test, state.giver_kinds = true, false, kinds
  publish_role("waiting", "test handoff requested")
  dr.activity_support.suppress_graceful_checkpoint(true)
  local ok, result = pcall(run_giver, nil, nil)
  dr.activity_support.suppress_graceful_checkpoint(false)
  if not ok then error(result, 0) end
  if result ~= true then
    error("FATAL: the test handoff did not complete (Jang never offered)", 0)
  end
  return true
end

-- Jang's side when he is idle: wait for the giver's start notice, do the
-- pass exactly as the Master Train checkpoint would, end where he stands.
function handoff.run_receiver_now()
  initialize()
  if not state.coordinator then
    error("FATAL: " .. RECEIVER_SCRIPT .. " runs on Jang only", 0)
  end
  for _, script in ipairs(dr.scripts.list()) do
    local name = tostring(type(script) == "table" and script.name or script)
    if string.find(string.lower(name), "master-train", 1, true) then
      message("Master Train is running; it owns the handoff. Nothing to do.")
      return false
    end
  end
  local deadline = os.time() + RECEIVER_WAIT
  while not any_start() and os.time() < deadline do
    drain_notices()
    if not any_start() then
      record_notice(dr.workflow.receive({ timeout_ms = 1000 }))
    end
  end
  if not any_start() then
    error("FATAL: no giver sent a start notice within " .. RECEIVER_WAIT
      .. " seconds", 0)
  end
  dr.activity_support.suppress_graceful_checkpoint(true)
  local ok, result = pcall(coordinate_jang, nil, nil)
  dr.activity_support.suppress_graceful_checkpoint(false)
  if not ok then error(result, 0) end
  return result
end

return handoff
