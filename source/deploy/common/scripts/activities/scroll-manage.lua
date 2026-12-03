-- scroll-manage -- direct behavioral port of Brachius's custom scroll-manage.lic
-- (Lich5 scripts/custom, 452 lines). Ported 2026-09-20.
--
-- Sort Tirax's loose spell scrolls into his two eternity scroll folios.
-- The script never enters or interacts with the vault. It moves to the
-- sorting room, takes scrolls first from the backpack and then from the
-- chest in the backpack, reads each one, puts unwanted scrolls in the
-- bucket, and stacks kept spells in the white folio first. The black
-- folio is tried only when the white folio explicitly reports no more
-- room. Both folios are "scroll folio" to the parser, so the script taps
-- the first folio in the backpack to learn its color, then gets either
-- the first or the second folio.
--
-- Studio field: Magic -> Scroll Manage -> "Scroll spells to keep"
-- (exact spell names or abbreviations; empty = refuse to sort).
--
-- Deliberate GrayDR differences (behavior preserved otherwise):
--  * Lich's "open my backpack" is not sent: the backpack is never opened
--    or closed by anything (container law, 2026-09-20). The chest is.
--  * "While it's closed" is a FATAL naming the container, never a retry.
--  * Lich's error()+return false pairs are loud stops (the port's
--    convention); Lich raised "did not complete successfully" at the end
--    anyway.

local context = ... or {}
local support = dr.activity_support

local SORT_ROOM = 2026011 -- Lich room 9617, Shard Forging Society, Crucible.
local BACKPACK = "backpack"
local SOURCE_CHEST = "chest in my backpack"

local SCROLL_NOUNS = {
  "scroll", "ostracon", "tablet", "leaf", "papyrus", "roll", "parchment",
  "vellum", "bark", "manuscript",
}

-- The Lich patterns, verbatim (support.command matches case-insensitively).
local LABELED_SCROLL = "It is labeled \"([^\"]*)\""
local SPELL_DESCRIPTION = "contains a complete description of the (.+?) spell"
local FOLIO_TAP = "You tap (?:a|an|your) (white|black) leather scroll folio\\b"
local FOLIO_PUSH_NEW = "Not finding a matching section"
local FOLIO_PUSH_EXISTING = "you find room in a matching section"
local FOLIO_FULL = "you realize there(?:'s| is) no more room"
local CONTAINER_REJECTION = "won't fit|\\bfull\\b|no room"
local CLOSED = "While it's closed"

local stats = { processed = 0, white = 0, black = 0, trashed = 0 }
local keep_spells = {}

local function msg(text) dr.log("scroll-manage: " .. text) end
local function warning(text) dr.log("scroll-manage: ***WARNING*** " .. text) end
local function fail(text) error("scroll-manage: ***ERROR*** " .. text, 0) end

local function command(text, patterns)
  return support.command(text, patterns, { timeout_ms = 15000 })
end

local function closed_stop(container, text)
  error("FATAL: scroll-manage: " .. container .. " is closed ('" .. text
    .. "'); nothing opens containers to recover - find what closed it", 0)
end

local function trim(text)
  text = tostring(text or "")
  local first, last = 1, #text
  while first <= last and string.byte(text, first) <= 32 do first = first + 1 end
  while last >= first and string.byte(text, last) <= 32 do last = last - 1 end
  return string.sub(text, first, last)
end

local function show_help()
  dr.log("scroll-manage usage:")
  dr.log("  .scroll-manage       Sort backpack and chest scrolls into the two folios.")
  dr.log("  .scroll-manage help  Show this help.")
  return { ok = true, status = "help" }
end

-- canonical_spell_name: the registry's exact name for a name or an
-- abbreviation (dr.spells.find is case-insensitive), or nil.
local function canonical_spell_name(query)
  local value = trim(query)
  if value == "" then return nil end
  local spec = dr.spells.find(value)
  return spec and spec.name or nil
end

local function load_keep_spells()
  local configured = support.setting("activities.scroll_manage_keep", nil)
  local entries = {}
  for _, entry in ipairs(type(configured) == "table" and configured or {}) do
    local value = trim(entry)
    if value ~= "" then entries[#entries + 1] = value end
  end
  if #entries == 0 then
    fail("the scroll keep list (Studio: Scroll spells to keep) is empty or"
      .. " missing. Refusing to sort because that would make every scroll"
      .. " disposable.")
  end
  local unknown, seen = {}, {}
  for _, entry in ipairs(entries) do
    local canonical = canonical_spell_name(entry)
    if not canonical then
      unknown[#unknown + 1] = entry
    elseif not seen[canonical] then
      seen[canonical] = true
      keep_spells[#keep_spells + 1] = canonical
    end
  end
  if #unknown > 0 then
    fail("Unknown scroll keep value(s): " .. table.concat(unknown, ", ")
      .. ". No scrolls were touched.")
  end
end

local function kept(canonical)
  for _, name in ipairs(keep_spells) do
    if name == canonical then return true end
  end
  return false
end

local function held_items()
  local hands = dr.hands()
  local items = {}
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side]
    if not hand.empty then
      items[#items + 1] = { id = tostring(hand.id or ""), noun = hand.noun,
                            text = hand.text }
    end
  end
  return items
end

local function held_item_by_id(id)
  for _, item in ipairs(held_items()) do
    if item.id == tostring(id) then return item end
  end
  return nil
end

local function held_folio()
  for _, item in ipairs(held_items()) do
    if string.lower(tostring(item.noun or "")) == "folio" then return item end
  end
  return nil
end

local function open_chest()
  local result = command("open my " .. SOURCE_CHEST, {
    "You open", "already open", "You can't open|You cannot open",
    "I could not find|What were you referring to",
  })
  if result.reason == "match" and result.pattern_index <= 2 then return end
  fail("Could not open " .. SOURCE_CHEST .. ": "
    .. tostring(result.match or result.reason))
end

local function prepare_sorting()
  if not support.empty_hands() then fail("could not empty both hands") end
  -- Lich opened the backpack here; the backpack is never opened (law).
  open_chest()
end

-- "success" with the held scroll, or "missing".
local function get_from_source(noun, source)
  local result = command("get " .. noun .. " from my " .. source, {
    "You get", "What were you referring to\\?", "I could not find", CLOSED,
    "You need a free hand",
  })
  if result.reason == "match"
      and (result.pattern_index == 2 or result.pattern_index == 3) then
    return "missing", nil
  end
  if result.reason == "match" and result.pattern_index == 4 then
    closed_stop("my " .. source, tostring(result.match))
  end
  if result.reason ~= "match" or result.pattern_index ~= 1 then
    fail("Could not get " .. noun .. " from " .. source .. ": "
      .. tostring(result.match or result.reason))
  end
  dr.wait_ms(100)
  local scroll = held_items()[1]
  if not scroll then
    fail("The retrieved " .. noun .. " was not found in either hand.")
  end
  return "success", scroll
end

local function spell_from_result(result)
  if result.reason ~= "match" then return nil end
  if result.pattern_index == 1 or result.pattern_index == 2 then
    local spell = result.captures and result.captures[2]
    if not spell then return nil end
    spell = tostring(spell)
    if string.sub(spell, -1) == "." then spell = string.sub(spell, 1, -2) end
    return trim(spell)
  end
  return nil
end

local function read_held_scroll(scroll)
  local result = command("read #" .. scroll.id, {
    SPELL_DESCRIPTION, LABELED_SCROLL, "I could not find",
    "What were you referring to\\?", "You can't read", "You cannot read",
  })
  dr.wait_roundtime()
  return spell_from_result(result)
end

local function return_scroll_to_source(scroll)
  if not held_item_by_id(scroll.id) then
    warning("Scroll #" .. scroll.id .. " is no longer in hand; its state is ambiguous.")
    return false
  end
  local result = command("put #" .. scroll.id .. " in my " .. SOURCE_CHEST, {
    "You put", CONTAINER_REJECTION, CLOSED, "What were you referring to\\?",
    "I could not find",
  })
  if result.reason == "match" and result.pattern_index == 1 then return true end
  if result.reason == "match" and result.pattern_index == 3 then
    closed_stop("my " .. SOURCE_CHEST, tostring(result.match))
  end
  warning("Could not return scroll #" .. scroll.id .. " to the source chest: "
    .. tostring(result.match or result.reason))
  return false
end

local function put_folio_in_backpack()
  if not held_folio() then return true end
  local result = command("put my folio in my " .. BACKPACK, {
    "You put", CONTAINER_REJECTION, CLOSED, "What were you referring to\\?",
    "I could not find",
  })
  if result.reason == "match" and result.pattern_index == 1 then return true end
  if result.reason == "match" and result.pattern_index == 3 then
    closed_stop("my " .. BACKPACK, tostring(result.match))
  end
  warning("Could not return the held scroll folio to the backpack: "
    .. tostring(result.match or result.reason))
  return false
end

-- "success" | "full" | "failure"
local function push_into_folio(color, scroll)
  local tapped = command("tap my folio in my " .. BACKPACK, {
    FOLIO_TAP, "What were you referring to\\?", "I could not find", CLOSED,
  })
  if tapped.reason == "match" and tapped.pattern_index == 4 then
    closed_stop("my " .. BACKPACK, tostring(tapped.match))
  end
  if tapped.reason ~= "match" or tapped.pattern_index ~= 1 then
    fail("Could not identify the first scroll folio in the backpack: "
      .. tostring(tapped.match or tapped.reason))
  end
  local first_color = string.lower(tostring(tapped.captures and tapped.captures[2] or ""))
  local folio_reference = first_color == color and "folio" or "second folio"
  local got = command("get my " .. folio_reference .. " from my " .. BACKPACK, {
    "You get a " .. color .. " leather scroll folio\\b",
    "What were you referring to\\?", "I could not find", "You need a free hand",
    CLOSED,
  })
  if got.reason == "match" and got.pattern_index == 5 then
    closed_stop("my " .. BACKPACK, tostring(got.match))
  end
  if got.reason ~= "match" or got.pattern_index ~= 1 then
    fail("Could not retrieve the " .. color .. " scroll folio: "
      .. tostring(got.match or got.reason))
  end

  local status = "failure"
  local ok, problem = pcall(function()
    local opened = command("open my folio", {
      "You open", "already open", "What were you referring to\\?",
      "I could not find", "You can't open|You cannot open",
    })
    if opened.reason ~= "match" or opened.pattern_index > 2 then
      warning("Could not open the " .. color .. " scroll folio: "
        .. tostring(opened.match or opened.reason))
      status = "failure"
      return
    end
    local pushed = command("push my folio with #" .. scroll.id, {
      FOLIO_PUSH_NEW, FOLIO_PUSH_EXISTING, FOLIO_FULL, "scroll is not labelled",
      "What were you referring to\\?", "I could not find",
      "You should open|must be open|is closed",
    })
    dr.wait_roundtime()
    if pushed.reason == "match"
        and (pushed.pattern_index == 1 or pushed.pattern_index == 2) then
      status = "success"
    elseif pushed.reason == "match" and pushed.pattern_index == 3 then
      status = "full"
    else
      warning("The " .. color .. " folio rejected the scroll: "
        .. tostring(pushed.match or pushed.reason))
      status = "failure"
    end
  end)
  -- Lich's `ensure`: the folio goes back whatever happened.
  if not put_folio_in_backpack() then status = "failure" end
  if not ok then error(problem, 0) end
  return status
end

local function stack_kept_scroll(scroll, spell_name)
  local primary = push_into_folio("white", scroll)
  if primary == "success" then
    stats.white = stats.white + 1
    return
  end
  if primary ~= "full" then
    local returned = return_scroll_to_source(scroll)
    fail("Could not stack " .. spell_name .. " in the white folio. The scroll was "
      .. (returned and "returned to the source chest" or "not safely restored")
      .. ", and sorting stopped.")
  end
  local backup = push_into_folio("black", scroll)
  if backup == "success" then
    stats.black = stats.black + 1
    return
  end
  local returned = return_scroll_to_source(scroll)
  local location = returned and "returned to the source chest" or "not safely restored"
  if backup == "full" then
    fail("Both scroll folios rejected " .. spell_name .. " for lack of room. The"
      .. " scroll was " .. location .. ", and sorting stopped.")
  end
  fail("The white folio was full and the black folio could not store "
    .. spell_name .. ". The scroll was " .. location .. ", and sorting stopped.")
end

local function discard_scroll(scroll, noun)
  local result = command("put #" .. scroll.id .. " in bucket", {
    "You drop|You put", "I could not find|What were you referring to",
    "You can't|You cannot",
  })
  if result.reason == "match" and result.pattern_index == 1 then return end
  local returned = return_scroll_to_source(scroll)
  fail("Could not put unwanted " .. noun .. " in the bucket. "
    .. (returned and "It was returned to the source chest." or "It remains in hand.")
    .. " " .. tostring(result.match or result.reason))
end

local function sort_incoming_scrolls()
  for _, source in ipairs({ BACKPACK, SOURCE_CHEST }) do
    for _, noun in ipairs(SCROLL_NOUNS) do
      while true do
        local status, scroll = get_from_source(noun, source)
        if status == "missing" then break end
        local spell_name = read_held_scroll(scroll)
        if not spell_name then
          return_scroll_to_source(scroll)
          fail("Could not identify the " .. noun .. ". It was returned to the"
            .. " source chest, and sorting stopped.")
        end
        stats.processed = stats.processed + 1
        local canonical = canonical_spell_name(spell_name) or spell_name
        if kept(canonical) then
          stack_kept_scroll(scroll, canonical)
        else
          discard_scroll(scroll, noun)
          stats.trashed = stats.trashed + 1
        end
      end
    end
  end
end

-- ---- main ----------------------------------------------------------------
local argv = support.argv(context)
local first = argv[1] and string.lower(tostring(argv[1])) or ""
if first == "help" then return show_help() end
if first ~= "" then
  fail("This script only sorts incoming scrolls. Run .scroll-manage help.")
end

load_keep_spells()
support.walk(SORT_ROOM, "the scroll sorting room")
prepare_sorting()
sort_incoming_scrolls()

msg("Finished: " .. stats.processed .. " processed, " .. stats.white
  .. " stacked in the white folio, " .. stats.black
  .. " stacked in the black folio, and " .. stats.trashed .. " discarded.")
return { ok = true, status = "complete", processed = stats.processed,
         white = stats.white, black = stats.black, trashed = stats.trashed }
