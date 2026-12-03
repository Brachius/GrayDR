-- Build a Google Sheets-ready inventory CSV by joining DragonRealms
-- inventory category results to the item IDs the engine already parses.
--
-- Ported from Lich scripts/custom/inventory-spreadsheet.lic (2374 lines,
-- 2026-09-25). The behaviour, command stream and CSV are the Ruby's. What is
-- NOT ported is its raw-XML capture layer: Lich had to scrape `<d cmd=...>`
-- links itself to learn item IDs, depth and parentage. GrayDR's parser
-- already produces exactly that (engine/sessionstate.cpp collection()), so
-- every inventory read here goes through dr.field("inventory").items.
--
--   .inventory-spreadsheet                inventory plus vault
--   .inventory-spreadsheet inventory      carried/worn inventory only
--   .inventory-spreadsheet vault          vault only
--   .inventory-spreadsheet vault-scan     rummage the vault, move nothing
--   .inventory-spreadsheet categories weapon,registered
--   .inventory-spreadsheet pouches|autoloot|containers|quantities
--   .inventory-spreadsheet export|status|resume|stop-cleanup|help
--
-- Options: --limit=N --match=TEXT --skip-special --skip-categories
--          --carousel=ROOM

local support = dr.activity_support

---------------------------------------------------------------------------
-- constants (all from the Ruby; do not "improve" these)
---------------------------------------------------------------------------

local VERSION = 3
local DEFAULT_CAROUSEL_ROOM = 19282
local MAX_VAULT_SCAN_ITEMS = 200
local VAULT_FLOOR_LIMIT = 15

local ARCH_COMMANDS = { "go arch", "go second arch", "go third arch" }
local ARCH_SUCCESS = "(?i)escorts you through the .* arch"
local ARCH_OCCUPIED = "(?i)is using that booth"

local STORE_SUCCESS = "(?i)You (put|tuck|place|stow|slide|slip|drop)"
local RESTORE_SUCCESS = "(?i)You (put|tuck|lower|stow|place|slide|slip|drop)"
local RETRIEVAL_SUCCESS =
  "(?i)You (get|remove|take|pluck|retrieve|pull|draw|extract|lift|pick up)"
local LOWER_SUCCESS = "(?i)You (lower|place|set)"
local LIFT_SUCCESS = "(?i)You (lift|pick up|get|take)"

local COUNT_NEEDS_HOLDING = "(?i)need to be holding( or wearing)?"
local MATERIAL_COUNT = "(?i)You count out .+ (pieces?|yards?) of material there"
local EDDY_NAME = "(?i)effervescent eddy of .* light captured by"
local CONTAINER_REJECTION =
  "(?i)won't fit|can't fit|cannot fit|is(n't| not) (any )?(more )?room|"
  .. "(no|not enough) (more )?room|too [^.]* to fit|\\bfull\\b"

-- A vault name's descriptors start at one of these words; everything before
-- is the parser-addressable part.
local VAULT_DESCRIPTOR_BOUNDARY =
  "(?i)\\s+((plentifully\\s+)?bestrewn|of|with|for|joined|covered|secured|"
  .. "wrapped|bound|tied|set|inlaid|carved|embroidered|topped|marked|"
  .. "reinforced|suspended|entitled|crafted|sealed|painted|filled|dangling|"
  .. "engraved|studded|banded|exposed|lined|outlined|punched|fastened|"
  .. "adorned|bearing|depicting|displaying|featuring|trimmed|decorated|"
  .. "affixed|attached|clasped|branded)\\b"

local VAULT_FIXED_HARDWARE = {
  ["a bottom drawer"] = true, ["a middle drawer"] = true,
  ["a top drawer"] = true, ["a small shelf"] = true,
  ["a steel wire rack"] = true, ["a brass hook"] = true,
  ["a large shelf"] = true,
}

local VAULT_STAGING_CONTAINERS = {
  { name = "a fine cotton carryall", reference = "carryall" },
  { name = "a fine cotton backpack", reference = "backpack" },
  { name = "a fine cotton duffel bag", reference = "duffel bag" },
}

local VAULT_REFERENCE_STOP_WORDS = {}
for word in ([[a an and as at by for from in into its my of on or some the to
with your affixed attached banded bearing bestrewn bound branded carved
clasped covered crafted dangling decorated depicting displaying embroidered
engraved entitled exposed fastened featuring filled inlaid joined lined
marked outlined painted plentifully punched reinforced sealed secured set
studded suspended tied topped trimmed wrapped]]):gmatch("%S+") do
  VAULT_REFERENCE_STOP_WORDS[word] = true
end

local ORDINALS = {
  "second", "third", "fourth", "fifth", "sixth", "seventh", "eighth",
  "ninth", "tenth", "eleventh", "twelfth",
}

local CATEGORY_COMMANDS = {
  { "weapon", "weapon" }, { "melee", "melee" }, { "swappable", "swappable" },
  { "throwable", "throwable" }, { "edged", "edged" }, { "blunts", "blunts" },
  { "pole", "pole" }, { "brawling", "brawling" }, { "ammo", "ammo" },
  { "slings", "slings" }, { "bows", "bows" }, { "crossbows", "crossbows" },
  { "armor", "armor" }, { "shields", "shields" }, { "light", "light armor" },
  { "chain", "chain armor" }, { "brigandine", "brigandine armor" },
  { "plate", "plate armor" }, { "enchanted", "enchanted" },
  { "wands", "wands" }, { "cambrinth", "cambrinth" }, { "foci", "foci" },
  { "scrolls", "scrolls" }, { "training", "training" },
  { "exp", "experience" }, { "guild", "guild" }, { "regen", "regen" },
  { "music", "music" }, { "transport", "transport" },
  { "container", "container" }, { "stackers", "stackers" },
  { "ties", "ties" }, { "home", "home" }, { "tools", "tools" },
  { "quest", "quest" }, { "holloweve", "he gift" },
  { "incidentals", "incidentals" }, { "gems", "gems" }, { "boxes", "boxes" },
  { "feature", "feature" }, { "hiders", "hiders" }, { "books", "books" },
  { "wearables", "wearable" }, { "registered", "registered" },
}

-- Elanthipedia's autolooter nouns. Matching only selects candidates; STUDY
-- still has to confirm AUTOLOOT support.
local AUTOLOOT_NOUNS = {}
for word in ([[bag bags basket belt box carryall case clutch creel feedbag
greatcloak hamper handbag kit knapsack lootbag lootbelt lootboots lootpouch
lootsack packet packete pannier pocket poke portfolio pouch purse quit quiver
receptacle reliquary reticule sack satchel teacup tin tote tube wallet
workbag]]):gmatch("%S+") do
  AUTOLOOT_NOUNS[#AUTOLOOT_NOUNS + 1] = word
end

local STORE_CATEGORY_EXPORTS = {
  { "store_ammunition", "ammunition" }, { "store_armor", "armor" },
  { "store_gems", "gems" }, { "store_herbs", "herbs" },
  { "store_instruments", "instruments" }, { "store_lockpicks", "lockpicks" },
  { "store_melee_weapons", "melee weapons" },
  { "store_ranged_weapons", "ranged weapons" },
  { "store_shields", "shields" }, { "store_skins", "skins" },
  { "store_thrown_weapons", "thrown weapons" }, { "store_boxes", "boxes" },
  { "store_default", "default" },
}

local TAG_EXPORTS = {}
for _, pair in ipairs(CATEGORY_COMMANDS) do
  TAG_EXPORTS[#TAG_EXPORTS + 1] = { (pair[2]:gsub(" ", "_")), pair[2] }
end
for _, pair in ipairs({
  { "unregistered", "unregistered" }, { "crafting_belt", "crafting belt" },
  { "gem_pouch", "gem pouch" }, { "eddy", "eddy" }, { "autoloot", "autoloot" },
}) do
  TAG_EXPORTS[#TAG_EXPORTS + 1] = pair
end

local CSV_COLUMNS = {
  "character", "source", "item_name", "quantity", "location", "worn_slot",
  "stored_in",
}
for _, pair in ipairs(STORE_CATEGORY_EXPORTS) do
  CSV_COLUMNS[#CSV_COLUMNS + 1] = pair[1]
end
for _, pair in ipairs(TAG_EXPORTS) do
  CSV_COLUMNS[#CSV_COLUMNS + 1] = pair[1]
end
for _, column in ipairs({
  "container_capacity", "hold_any_capacity", "gem_count", "gem_tied",
  "gem_empty", "closed", "scanned_at",
}) do
  CSV_COLUMNS[#CSV_COLUMNS + 1] = column
end

---------------------------------------------------------------------------
-- small helpers
---------------------------------------------------------------------------

local function message(text) dr.log("[inventory-spreadsheet] " .. tostring(text)) end
local function warn(text) message("WARNING: " .. tostring(text)) end

local function trim(text)
  return (tostring(text or ""):gsub("^%s+", ""):gsub("%s+$", ""))
end

local function normalize(text)
  return (trim(text):lower():gsub("%s+", " "))
end

local function add_unique(list, value)
  for _, existing in ipairs(list) do
    if existing == value then return end
  end
  list[#list + 1] = value
end

local function includes(list, value)
  for _, existing in ipairs(list or {}) do
    if existing == value then return true end
  end
  return false
end

local function now_stamp()
  return os.date("!%Y-%m-%dT%H:%M:%SZ")
end

-- COUNT answers in words ("You count out twenty-two pieces"). Same shape as
-- the helper in medic-plant.lua and theurgy.lua.
local WORD_NUMBERS = {
  zero = 0, one = 1, two = 2, three = 3, four = 4, five = 5, six = 6,
  seven = 7, eight = 8, nine = 9, ten = 10, eleven = 11, twelve = 12,
  thirteen = 13, fourteen = 14, fifteen = 15, sixteen = 16, seventeen = 17,
  eighteen = 18, nineteen = 19, twenty = 20, thirty = 30, forty = 40,
  fifty = 50, sixty = 60, seventy = 70, eighty = 80, ninety = 90,
}

local function text_number(text)
  local direct = tonumber(trim(text))
  if direct ~= nil then return direct end
  local total, seen = 0, false
  for word in tostring(text or ""):lower():gmatch("%a+") do
    local value = WORD_NUMBERS[word]
    if value then
      total = total + value
      seen = true
    elseif word == "hundred" then
      total = (total == 0 and 1 or total) * 100
      seen = true
    end
  end
  if not seen then return nil end
  return total
end

---------------------------------------------------------------------------
-- JSON (state files; the CSV export reads every character's state)
---------------------------------------------------------------------------

local json = {}

local JSON_ESCAPES = {
  ['"'] = '\\"', ["\\"] = "\\\\", ["\b"] = "\\b", ["\f"] = "\\f",
  ["\n"] = "\\n", ["\r"] = "\\r", ["\t"] = "\\t",
}

local function json_quote(text)
  return '"' .. tostring(text):gsub('[%c"\\]', function(character)
    return JSON_ESCAPES[character]
      or string.format("\\u%04x", character:byte())
  end) .. '"'
end

local function is_array(value)
  if next(value) == nil then return true end
  local count = 0
  for _ in pairs(value) do count = count + 1 end
  return #value == count
end

function json.encode(value)
  local kind = type(value)
  if value == nil then return "null" end
  if kind == "boolean" then return tostring(value) end
  if kind == "number" then
    if value ~= value or value == math.huge or value == -math.huge then
      return "null"
    end
    if value == math.floor(value) then return string.format("%d", value) end
    return tostring(value)
  end
  if kind == "string" then return json_quote(value) end
  if kind ~= "table" then return "null" end

  local parts = {}
  if is_array(value) then
    for _, entry in ipairs(value) do parts[#parts + 1] = json.encode(entry) end
    return "[" .. table.concat(parts, ",") .. "]"
  end
  local keys = {}
  for key in pairs(value) do keys[#keys + 1] = tostring(key) end
  table.sort(keys)
  for _, key in ipairs(keys) do
    parts[#parts + 1] = json_quote(key) .. ":" .. json.encode(value[key])
  end
  return "{" .. table.concat(parts, ",") .. "}"
end

local decode_value

local function skip_space(text, position)
  local _, stop = text:find("^[ \t\r\n]*", position)
  return (stop or position - 1) + 1
end

local function decode_string(text, position)
  local out = {}
  position = position + 1
  while position <= #text do
    local character = text:sub(position, position)
    if character == '"' then return table.concat(out), position + 1 end
    if character == "\\" then
      local escape = text:sub(position + 1, position + 1)
      local simple = ({ ['"'] = '"', ["\\"] = "\\", ["/"] = "/", b = "\b",
                        f = "\f", n = "\n", r = "\r", t = "\t" })[escape]
      if simple then
        out[#out + 1] = simple
        position = position + 2
      elseif escape == "u" then
        local hex = text:sub(position + 2, position + 5)
        local code = tonumber(hex, 16) or 63
        out[#out + 1] = (code < 128) and string.char(code) or "?"
        position = position + 6
      else
        out[#out + 1] = escape
        position = position + 2
      end
    else
      out[#out + 1] = character
      position = position + 1
    end
  end
  error("unterminated JSON string")
end

decode_value = function(text, position)
  position = skip_space(text, position)
  local character = text:sub(position, position)
  if character == '"' then return decode_string(text, position) end
  if character == "{" then
    local object = {}
    position = skip_space(text, position + 1)
    if text:sub(position, position) == "}" then return object, position + 1 end
    while true do
      local key, value
      position = skip_space(text, position)
      key, position = decode_string(text, position)
      position = skip_space(text, position)
      position = position + 1 -- ':'
      value, position = decode_value(text, position)
      object[key] = value
      position = skip_space(text, position)
      local separator = text:sub(position, position)
      position = position + 1
      if separator == "}" then return object, position end
    end
  end
  if character == "[" then
    local array = {}
    position = skip_space(text, position + 1)
    if text:sub(position, position) == "]" then return array, position + 1 end
    while true do
      local value
      value, position = decode_value(text, position)
      array[#array + 1] = value
      position = skip_space(text, position)
      local separator = text:sub(position, position)
      position = position + 1
      if separator == "]" then return array, position end
    end
  end
  if text:sub(position, position + 3) == "true" then return true, position + 4 end
  if text:sub(position, position + 4) == "false" then return false, position + 5 end
  if text:sub(position, position + 3) == "null" then return nil, position + 4 end
  local number = text:match("^%-?%d+%.?%d*[eE]?[%+%-]?%d*", position)
  if number then return tonumber(number), position + #number end
  error("unexpected JSON at " .. tostring(position))
end

function json.decode(text)
  local ok, value = pcall(function()
    local result = decode_value(text, 1)
    return result
  end)
  if not ok then return nil end
  return value
end

---------------------------------------------------------------------------
-- options, paths, state
---------------------------------------------------------------------------

local options, character, safe_character
local data_dir, state_path, stop_path, csv_path, carousel_room
local state
local successful_references = {}
local stackability_by_name = {}
local restoration_attempted = false
local in_booth, in_chamber, vault_open = false, false, false
local vault_record_sequence = 0

local function parse_args(argv)
  local parsed = {
    mode = "all", limit = nil, match = nil, skip_special = false,
    skip_categories = false, carousel = nil, subject = nil,
  }
  local positional = {}
  for _, token in ipairs(argv or {}) do
    token = tostring(token)
    if token == "--skip-special" then parsed.skip_special = true
    elseif token == "--skip-categories" then parsed.skip_categories = true
    elseif token:match("^%-%-limit=%d+$") then
      parsed.limit = tonumber(token:match("=(%d+)$"))
    elseif token:match("^%-%-carousel=%d+$") then
      parsed.carousel = tonumber(token:match("=(%d+)$"))
    elseif token:match("^%-%-match=") then
      parsed.match = token:match("^%-%-match=(.+)$")
    elseif token:match("^%-%-") then
      -- --debug existed in Lich to dump raw XML; the engine parses for us.
      message("Ignoring unsupported option " .. token)
    else
      positional[#positional + 1] = token
    end
  end
  if positional[1] then
    parsed.mode = positional[1]:lower()
    table.remove(positional, 1)
  end
  if #positional > 0 then parsed.subject = table.concat(positional, " ") end
  return parsed
end

local function blank_state()
  return {
    version = VERSION, character = character, updated_at = nil,
    items = {}, store_settings = {},
    vault_checkpoint = { active = false, items = {} },
    warnings = {},
  }
end

local function read_file(path)
  local handle = io.open(path, "r")
  if not handle then return nil end
  local content = handle:read("*a")
  handle:close()
  return content
end

local function write_file(path, content)
  local handle, why = io.open(path, "w")
  if not handle then
    error("Could not write " .. path .. ": " .. tostring(why), 0)
  end
  handle:write(content)
  handle:close()
end

local function load_state()
  local content = read_file(state_path)
  if not content then return blank_state() end
  local decoded = json.decode(content)
  if type(decoded) ~= "table" then
    warn("Could not read " .. state_path .. "; starting fresh.")
    return blank_state()
  end
  decoded.items = decoded.items or {}
  decoded.store_settings = decoded.store_settings or {}
  decoded.vault_checkpoint = decoded.vault_checkpoint or { active = false, items = {} }
  decoded.vault_checkpoint.items = decoded.vault_checkpoint.items or {}
  return decoded
end

local function save_state()
  state.version = VERSION
  state.character = character
  state.updated_at = now_stamp()
  write_file(state_path, json.encode(state))
end

local function cleanup_stop_requested()
  return read_file(stop_path) ~= nil
end

local function clear_cleanup_stop_request()
  os.remove(stop_path)
end

local function staged_count()
  local count = 0
  for _, item in ipairs(state.vault_checkpoint.items or {}) do
    if item.status == "staged" or item.status == "packed"
        or item.status == "held" then
      count = count + 1
    end
  end
  return count
end

local function check_cleanup_stop()
  if not cleanup_stop_requested() then return end
  error("Cleanup stopped by request with " .. staged_count()
        .. " checkpointed item(s) remaining.", 0)
end

---------------------------------------------------------------------------
-- talking to the game
---------------------------------------------------------------------------

-- One send whose WHOLE answer we want. These are multi-line listings
-- (STORE LIST, RUMMAGE, STUDY), so this is a block read to the prompt, not a
-- line match: a line matcher would return on the first line and lose the
-- rest. The door hands the block back as result.lines.
local function capture(command, timeout_ms)
  dr.wait_roundtime()
  local result = dr.command(command, {}, {
    complete_on_prompt = true, timeout_ms = timeout_ms or 15000,
  })
  return table.concat(result.lines or {}, "\n")
end

-- Every send that must do something. The failure arms are the Ruby's.
local function action(command, success_pattern, description)
  dr.wait_roundtime()
  local result = support.command(command, {
    success_pattern,
    "(?i)What were you referring to\\?",
    "(?i)What did you want to try",
    "(?i)Please rephrase that command",
    "(?i)I could not find",
    "(?i)While .* closed|But that's closed|That is closed",
    "(?i)locked",
    "(?i)You need a free hand",
    "(?i)That would accomplish nothing",
    "(?i)That can't be picked up",
    "(?i)You (can't|cannot|could not)",
    "(?i)too (heavy|burdened)",
    "(?i)area near your feet is too cluttered",
    CONTAINER_REJECTION,
  })
  local text = tostring(result.text or result.match or "")
  if result.reason == "match" and result.pattern_index == 1 then return text end
  error("Could not " .. description .. ": " .. text, 0)
end

local function held_items()
  local hands = dr.hands() or {}
  local out = {}
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side]
    local name = hand and tostring(hand.display_name or hand.name or "")
    if name and name ~= "" and name ~= "Empty" then out[#out + 1] = hand end
  end
  return out
end

local function first_held() return held_items()[1] end

local function item_held(item_id)
  for _, hand in ipairs(held_items()) do
    if tostring(hand.observed_id or hand.id or "") == tostring(item_id) then
      return true
    end
  end
  return false
end

local function wait_for_held(timeout_ms)
  local waited, step = 0, 50
  while waited <= (timeout_ms or 2000) do
    local held = first_held()
    if held then return held end
    dr.wait_ms(step)
    waited = waited + step
  end
  return nil
end

local function ensure_hands_empty()
  if #held_items() == 0 then return end
  error("Empty both hands before running item inspection or vault staging.", 0)
end

---------------------------------------------------------------------------
-- reading the engine's parsed inventory
---------------------------------------------------------------------------

-- Send an inventory listing and take the engine's parsed result. Each
-- listing REPLACES the projection (engine/sessionstate.cpp), so the caller
-- keeps whatever it needs before sending the next one.
local function read_listing(command)
  dr.wait_roundtime()
  dr.send(command)
  dr.wait_inventory()
  local field = dr.field("inventory") or {}
  return field.items or {}
end

local function blank_record(source)
  return {
    source = source, depth = 0, parent_id = nil, parent_name = nil,
    container_path = {}, location = "carried", worn_slot = nil, quantity = 1,
    tags = {}, store_categories = {}, container = false, autoloot = nil,
    gem_pouch = false, gem_count = nil, gem_tied = nil, gem_empty = nil,
    container_capacity = nil, hold_any_capacity = nil, scan_status = "full",
    scanned_at = now_stamp(), warnings = {},
  }
end

local function container_path_for(item, index)
  local names, parent_id, seen = {}, item.parent_id, {}
  while parent_id and not seen[parent_id] do
    seen[parent_id] = true
    local parent = index[parent_id]
    if not parent then break end
    table.insert(names, 1, parent.name)
    parent_id = parent.parent_id
  end
  return names
end

local function records_from_listing(parsed, source)
  local records, index = {}, {}
  for _, entry in ipairs(parsed) do
    local id = entry.observed_id and tostring(entry.observed_id) or nil
    if id and id ~= "" then
      local record = blank_record(source)
      local display = tostring(entry.display_name or "")
      record.id = id
      record.raw_name = display
      record.name = (display:gsub("%s*%(closed%)$", ""))
      record.closed = entry.closed and true or false
      record.raw_command = tostring(entry.retrieval_command or ("get #" .. id))
      record.depth = tonumber(entry.depth) or 0
      record.parent_id = entry.parent_observed_id
        and tostring(entry.parent_observed_id) or nil
      record.noun = entry.noun and tostring(entry.noun) or nil
      if entry.worn then
        record.location = "worn"
      elseif record.depth > 0 then
        record.location = "container"
      end
      record.gem_pouch = dr.match("(?i)\\bgem pouch\\b", record.name) and true or false
      if record.gem_pouch then
        add_unique(record.tags, "gem pouch")
        record.gem_tied = record.closed
      end
      if dr.match(EDDY_NAME, record.name) then add_unique(record.tags, "eddy") end
      records[#records + 1] = record
      index[id] = record
    end
  end
  for _, record in ipairs(records) do
    record.parent_name = record.parent_id and index[record.parent_id]
      and index[record.parent_id].name or nil
    record.container_path = container_path_for(record, index)
  end
  return records, index
end

local function item_index()
  local index = {}
  for _, item in ipairs(state.items) do index[item.id] = item end
  return index
end

local function portable_source(item)
  return item.source == "inventory" or item.source == "eddy"
end

local function classify_eddy_sources(records)
  for _, item in ipairs(records) do
    if portable_source(item) then
      local inside = includes(item.tags, "eddy")
      if not inside then
        for _, name in ipairs(item.container_path or {}) do
          if dr.match(EDDY_NAME, name) then inside = true break end
        end
      end
      item.source = inside and "eddy" or "inventory"
    end
  end
end

local function replace_source(source, records)
  local kept = {}
  for _, item in ipairs(state.items) do
    if item.source ~= source then kept[#kept + 1] = item end
  end
  for _, item in ipairs(records) do kept[#kept + 1] = item end
  state.items = kept
end

local function replace_portable_sources(records)
  local kept = {}
  for _, item in ipairs(state.items) do
    if not portable_source(item) then kept[#kept + 1] = item end
  end
  for _, item in ipairs(records) do kept[#kept + 1] = item end
  state.items = kept
end

---------------------------------------------------------------------------
-- store settings, worn slots, categories
---------------------------------------------------------------------------

local function apply_store_settings(text, records)
  state.store_settings = {}
  local by_name = {}
  for _, item in ipairs(records) do
    local key = normalize(item.name)
    by_name[key] = by_name[key] or {}
    table.insert(by_name[key], item)
  end

  for line in tostring(text):gmatch("[^\r\n]+") do
    local category, target = line:match("^%s*([^:]+):%s+(.-)%s*$")
    if category and target then
      category = trim(category):lower()
      target = trim((target:gsub("%s+%*$", "")))
      if category ~= "custom" and not dr.match("(?i)%-%-not set%-%-", target) then
        state.store_settings[category] = target
        local candidates = by_name[normalize(target)] or {}
        for _, item in ipairs(candidates) do
          add_unique(item.store_categories, category)
        end
        if #candidates > 1 then
          for _, item in ipairs(candidates) do
            add_unique(item.warnings, "ambiguous store-list name for " .. category)
          end
        end
      end
    end
  end
end

-- INV SLOTS FULL prints "Items worn <slot>: [n/m]" headers between the
-- items. The engine's parser keeps the headers as entries with no id, so the
-- slot is read off the listing order.
local function apply_slots(parsed)
  local index = item_index()
  local current_slot = nil
  for _, entry in ipairs(parsed) do
    local display = tostring(entry.display_name or "")
    local slot = display:match("^Items worn (.-):%s*%[%d+/%d+%]")
    if slot then
      current_slot = trim(slot)
    else
      local id = entry.observed_id and tostring(entry.observed_id) or nil
      if id and current_slot and index[id] then
        index[id].worn_slot = current_slot
        index[id].location = "worn"
      end
    end
  end
end

local function apply_category_tag(item, tag)
  add_unique(item.tags, tag)
  if tag == "container" then item.container = true end
  if tag == "ties" and dr.match("(?i)\\b(toolbelt|belt)\\b", item.name) then
    add_unique(item.tags, "crafting belt")
  end
end

local function scan_categories(records, selected)
  local wanted = nil
  if selected then
    wanted = {}
    for _, name in ipairs(selected) do wanted[normalize(name)] = true end
  end

  local commands = {}
  for _, pair in ipairs(CATEGORY_COMMANDS) do
    if not wanted or wanted[normalize(pair[1])] or wanted[normalize(pair[2])] then
      commands[#commands + 1] = pair
    end
  end
  if #commands == 0 then
    error("No recognized categories in " .. tostring(options.subject), 0)
  end

  local index = {}
  for _, item in ipairs(records) do index[item.id] = item end

  for position, pair in ipairs(commands) do
    message("Category " .. position .. "/" .. #commands .. ": " .. pair[1])
    local parsed = read_listing("inv " .. pair[1] .. " full")
    for _, entry in ipairs(parsed) do
      local id = entry.observed_id and tostring(entry.observed_id) or nil
      if id and index[id] then apply_category_tag(index[id], pair[2]) end
    end
  end

  for _, item in ipairs(records) do
    if includes(item.tags, "registered") then
      for position = #item.tags, 1, -1 do
        if item.tags[position] == "unregistered" then
          table.remove(item.tags, position)
        end
      end
    else
      add_unique(item.tags, "unregistered")
    end
  end
end

---------------------------------------------------------------------------
-- holding things while we look at them
---------------------------------------------------------------------------

local function ancestors_for(item, index)
  local result, parent_id, seen = {}, item.parent_id, {}
  while parent_id and not seen[parent_id] do
    seen[parent_id] = true
    local parent = index[parent_id]
    if not parent then break end
    table.insert(result, 1, parent)
    parent_id = parent.parent_id
  end
  return result
end

local function with_ancestor_containers_open(item, body)
  local opened = {}
  for _, container in ipairs(ancestors_for(item, item_index())) do
    if container.closed then
      action("open #" .. container.id, "(?i)You open|already open",
             "open " .. container.name)
      opened[#opened + 1] = container
    end
  end
  local ok, err = pcall(body)
  for position = #opened, 1, -1 do
    pcall(action, "close #" .. opened[position].id,
          "(?i)You close|already closed", "close " .. opened[position].name)
  end
  if not ok then error(err, 0) end
end

local function acquire_item(item)
  if item.location == "worn" then
    pcall(action, "remove #" .. item.id, RETRIEVAL_SUCCESS, "remove " .. item.name)
    if item_held(item.id) then return end
    error("Could not acquire " .. item.name, 0)
  end
  local command = "get #" .. item.id
  if item.location ~= "at feet" and dr.match("(?i)^get\\b", item.raw_command or "") then
    command = item.raw_command
  end
  local ok, err = pcall(action, command, RETRIEVAL_SUCCESS, "acquire " .. item.name)
  if item_held(item.id) then return end
  error(ok and ("Could not acquire " .. item.name) or err, 0)
end

local function restore_item(item)
  if item.location == "worn" then
    pcall(action, "wear #" .. item.id, "(?i)You (put|attach|sling|wear)|Fluidly, you sling",
          "wear " .. item.name)
    if not item_held(item.id) then return end
    error("Could not restore " .. item.name, 0)
  end
  local command
  if item.parent_id then
    command = "put #" .. item.id .. " in #" .. item.parent_id
  elseif item.location == "at feet" then
    command = "lower #" .. item.id .. " to ground"
  else
    command = "stow #" .. item.id
  end
  local ok, err = pcall(action, command, RESTORE_SUCCESS, "restore " .. item.name)
  if not item_held(item.id) then return end
  error(ok and ("Could not restore " .. item.name) or err, 0)
end

local function with_item_in_hand(item, body)
  local index = item_index()
  local ancestors = (item.location == "at feet") and {} or ancestors_for(item, index)
  local opened = {}
  for _, container in ipairs(ancestors) do
    if container.closed then
      action("open #" .. container.id, "(?i)You open|already open",
             "open " .. container.name)
      opened[#opened + 1] = container
    end
  end

  acquire_item(item)
  local ok, err = pcall(body)
  local restored_ok, restore_err = pcall(restore_item, item)
  if not restored_ok then
    add_unique(item.warnings, "restore failed: " .. tostring(restore_err))
  end
  for position = #opened, 1, -1 do
    local closed_ok, close_err = pcall(action, "close #" .. opened[position].id,
      "(?i)You close|already closed", "close " .. opened[position].name)
    if not closed_ok then
      add_unique(item.warnings, "container restore failed: " .. tostring(close_err))
    end
  end
  if not ok then error(err, 0) end
  if not restored_ok then error(restore_err, 0) end
end

---------------------------------------------------------------------------
-- inspections
---------------------------------------------------------------------------

local function limited(items)
  if not options.limit then return items end
  local out = {}
  for position, item in ipairs(items) do
    if position > options.limit then break end
    out[#out + 1] = item
  end
  return out
end

local function count_command_for(item)
  if item.parent_id then
    return "count #" .. item.id .. " in #" .. item.parent_id
  end
  return "count #" .. item.id
end

local function inspect_gem_pouches(items)
  local pending = limited(items)
  for position, item in ipairs(pending) do
    message("Gem pouch " .. position .. "/" .. #pending .. ": " .. item.name)
    local text
    with_ancestor_containers_open(item, function()
      text = capture(count_command_for(item))
    end)
    local count = text and text:match("find%s+(%d+)%s+gems?%s+in it")
    if count then
      item.gem_count = tonumber(count)
      item.gem_empty = false
    elseif text and dr.match("(?i)gem pouch is empty", text) then
      item.gem_count = 0
      item.gem_empty = true
    else
      add_unique(item.warnings, "COUNT response did not report a gem quantity")
    end
    if text and dr.match("(?i)It is tied", text) then item.gem_tied = true end
    if text and dr.match("(?i)not tied|isn't tied", text) then item.gem_tied = false end
    save_state()
  end
end

local function container_capacity_from_study(text)
  local capacity = text:match(
    "can c[ae]rry a maximum of%s+(%d+)%s+items?")
    or text:match("can hold up to%s+(%d+)%s+items?")
    or text:match("maximum capacity is%s+(%d+)%s+items?")
    or text:match("can hold a maximum of%s+(%d+)%s+items?")
    or text:match("can carry up to%s+(%d+)%s+items?")
  return capacity and tonumber(capacity) or nil
end

local function flexible_container_study(text)
  return dr.match("(?is)size and weight.*?somehow manage to fit", text) and true or false
end

local function container_candidate(item)
  return item.container or includes(item.tags, "container")
end

local function autoloot_candidate(item)
  if item.gem_pouch then return false end
  if not container_candidate(item) then return false end
  for _, noun in ipairs(AUTOLOOT_NOUNS) do
    if dr.match("(?i)\\b" .. noun .. "\\b", item.name) then return true end
  end
  return false
end

local function inspect_container_details(items)
  local pending = limited(items)
  for position, item in ipairs(pending) do
    message("Container study " .. position .. "/" .. #pending .. ": " .. item.name)
    with_item_in_hand(item, function()
      local text = capture("study #" .. item.id)
      item.autoloot = dr.match("(?i)enables you to use the AUTOLOOT", text) and true or false
      if item.autoloot then
        add_unique(item.tags, "autoloot")
      else
        for index = #item.tags, 1, -1 do
          if item.tags[index] == "autoloot" then table.remove(item.tags, index) end
        end
      end
      item.container_capacity = container_capacity_from_study(text)
      item.hold_any_capacity = flexible_container_study(text)
        and item.container_capacity or nil
    end)
    save_state()
  end
end

local function quantity_obviously_one(item)
  if item.location == "worn" then return true end
  if dr.match("(?i)^remove\\b|\\bon #%d+", item.raw_command or "") then return true end
  return dr.match("(?i)^pair of\\b",
                  (normalize(item.name):gsub("^(a|an|some|the) ", ""))) and true or false
end

local function quantity_candidate(item)
  if quantity_obviously_one(item) then return false end
  local noun = item.noun or ""
  return noun ~= "" and noun:lower():sub(-1) == "s"
end

local function count_item_stack(item)
  dr.wait_roundtime()
  local result = support.command(count_command_for(item), {
    "(?i)I could not find what you were referring to\\.",
    "(?i)tell you much of anything\\.",
    "(?i)You are unable to count that\\.",
    COUNT_NEEDS_HOLDING,
    "(?i)What were you referring to\\?",
    "(?i)While .* closed|But that's closed|That is closed",
    "(?i)You should .* first",
    "(?i)That would accomplish nothing",
    "(?i)You count out (.+?) (pieces?|yards?)",
  })
  local text = tostring(result.text or result.match or "")
  dr.wait_roundtime()
  if dr.match("(?i)tell you much of anything", text) then return "not_stackable" end
  if dr.match("(?i)You are unable to count that", text) then return "not_stackable" end
  if dr.match(COUNT_NEEDS_HOLDING, text) then return "not_stackable" end
  if includes(item.tags, "armor") and dr.match(MATERIAL_COUNT, text) then
    return "not_stackable"
  end
  if dr.match("(?i)I could not find|What were you referring|closed|You should .* first|That would accomplish nothing", text) then
    return nil
  end
  local count = text:match("You count out ([%w%-%s]-)%s+pieces?")
    or text:match("You count out ([%w%-%s]-)%s+yards?")
  if not count then return nil end
  return text_number(count)
end

local function inspect_quantities(items)
  local pending = limited(items)
  for position, item in ipairs(pending) do
    local key = normalize(item.name)
    if stackability_by_name[key] ~= false then
      message("Quantity check " .. position .. "/" .. #pending .. ": " .. item.name)
      local result
      with_ancestor_containers_open(item, function()
        result = count_item_stack(item)
      end)
      if result == "not_stackable" then
        stackability_by_name[key] = false
        item.quantity = 1
      elseif type(result) == "number" then
        stackability_by_name[key] = true
        item.quantity = result
      else
        item.quantity = 1
        add_unique(item.warnings, "COUNT response did not establish a stack quantity")
      end
      save_state()
    end
  end
end

local function inspect_records(records)
  local inspectable = {}
  for _, item in ipairs(records) do
    if not item.vault_staging_container then inspectable[#inspectable + 1] = item end
  end

  local quantities, containers, pouches = {}, {}, {}
  for _, item in ipairs(inspectable) do
    if quantity_candidate(item) then quantities[#quantities + 1] = item end
    if container_candidate(item) then containers[#containers + 1] = item end
    if item.gem_pouch then pouches[#pouches + 1] = item end
  end
  if #containers > 0 then ensure_hands_empty() end
  inspect_quantities(quantities)
  inspect_gem_pouches(pouches)
  inspect_container_details(containers)
end

---------------------------------------------------------------------------
-- CSV export (every character's state file, one sheet)
---------------------------------------------------------------------------

local function boolean_cell(value) return value and "TRUE" or "FALSE" end

local function csv_value(item, owner, column)
  if column == "character" then return owner end
  if column == "item_name" then return item.name end
  if column == "quantity" then return item.quantity or 1 end
  if column == "stored_in" then
    return table.concat(item.container_path or {}, " > ")
  end
  for _, pair in ipairs(TAG_EXPORTS) do
    if pair[1] == column then return boolean_cell(includes(item.tags, pair[2])) end
  end
  for _, pair in ipairs(STORE_CATEGORY_EXPORTS) do
    if pair[1] == column then
      return boolean_cell(includes(item.store_categories, pair[2]))
    end
  end
  return item[column]
end

local function csv_escape(value)
  if value == nil then return "" end
  if type(value) == "boolean" then return value and "TRUE" or "FALSE" end
  local text = tostring(value)
  if text:find('[",\r\n]') then
    return '"' .. text:gsub('"', '""') .. '"'
  end
  return text
end

local function state_files()
  local paths = {}
  -- No directory listing from Lua: the states we know about are this
  -- character's plus any recorded in the sidecar index.
  local index = json.decode(read_file(data_dir .. "/characters.json") or "") or {}
  index[safe_character] = character
  write_file(data_dir .. "/characters.json", json.encode(index))
  for safe_name in pairs(index) do
    paths[#paths + 1] = data_dir .. "/" .. safe_name .. ".json"
  end
  table.sort(paths)
  return paths
end

local function export_csv()
  local rows = { }
  rows[#rows + 1] = table.concat(CSV_COLUMNS, ",")

  for _, path in ipairs(state_files()) do
    local content = read_file(path)
    local other = content and json.decode(content) or nil
    if type(other) == "table" and type(other.items) == "table" then
      classify_eddy_sources(other.items)
      local items = {}
      for _, item in ipairs(other.items) do items[#items + 1] = item end
      table.sort(items, function(left, right)
        local left_key = tostring(left.source) .. "\1"
          .. table.concat(left.container_path or {}, "/") .. "\1"
          .. tostring(left.name)
        local right_key = tostring(right.source) .. "\1"
          .. table.concat(right.container_path or {}, "/") .. "\1"
          .. tostring(right.name)
        return left_key < right_key
      end)
      for _, item in ipairs(items) do
        local cells = {}
        for _, column in ipairs(CSV_COLUMNS) do
          cells[#cells + 1] = csv_escape(csv_value(item, other.character, column))
        end
        rows[#rows + 1] = table.concat(cells, ",")
      end
    end
  end

  write_file(csv_path, table.concat(rows, "\r\n") .. "\r\n")
  message("CSV: " .. csv_path)
  return csv_path
end

---------------------------------------------------------------------------
-- inventory
---------------------------------------------------------------------------

local function scan_inventory()
  message("Scanning carried inventory...")
  if not options.skip_special then ensure_hands_empty() end

  local store_text = capture("store list")
  local records = records_from_listing(read_listing("inv list full"), "inventory")
  if #records == 0 then
    error("INV LIST FULL returned no item IDs", 0)
  end

  classify_eddy_sources(records)
  replace_portable_sources(records)
  apply_store_settings(store_text, records)
  apply_slots(read_listing("inv slots full"))
  if not options.skip_categories then scan_categories(records) end
  if not options.skip_special then inspect_records(records) end
  save_state()
  export_csv()
end

local function scan_selected_categories()
  local selected = nil
  if options.subject and options.subject ~= "" then
    selected = {}
    for part in options.subject:gmatch("[^,]+") do
      selected[#selected + 1] = trim(part)
    end
  end
  local records = {}
  for _, item in ipairs(state.items) do
    if portable_source(item) then records[#records + 1] = item end
  end
  if #records == 0 then
    error("Run inventory mode first; no inventory master list is saved.", 0)
  end
  scan_categories(records, selected)
  save_state()
  export_csv()
end

local function inspect_special(kind)
  local records = {}
  for _, item in ipairs(state.items) do
    if portable_source(item) then records[#records + 1] = item end
  end
  if #records == 0 then error("No saved inventory scan exists.", 0) end

  local selected = {}
  if kind == "pouches" then
    for _, item in ipairs(records) do
      if item.gem_pouch then selected[#selected + 1] = item end
    end
    inspect_gem_pouches(selected)
  elseif kind == "autoloot" then
    ensure_hands_empty()
    for _, item in ipairs(records) do
      if autoloot_candidate(item) then selected[#selected + 1] = item end
    end
    inspect_container_details(selected)
  elseif kind == "containers" then
    ensure_hands_empty()
    for _, item in ipairs(records) do
      if container_candidate(item) then selected[#selected + 1] = item end
    end
    inspect_container_details(selected)
  elseif kind == "quantities" then
    for _, item in ipairs(records) do
      if quantity_candidate(item) then selected[#selected + 1] = item end
    end
    inspect_quantities(selected)
  end
  save_state()
  export_csv()
end

local function show_status()
  classify_eddy_sources(state.items)
  local counts = { inventory = 0, eddy = 0, vault = 0 }
  for _, item in ipairs(state.items) do
    counts[item.source] = (counts[item.source] or 0) + 1
  end
  message(character .. ": inventory=" .. counts.inventory
          .. ", eddy=" .. counts.eddy .. ", vault=" .. counts.vault
          .. ", staged=" .. staged_count())
  message("State: " .. state_path)
  message("CSV: " .. csv_path)
end

local function request_cleanup_stop()
  if not state.vault_checkpoint.active then
    message("There is no active vault cleanup to stop.")
    return
  end
  write_file(stop_path, now_stamp())
  message("Cleanup stop requested; the active cleanup will stop between items. "
          .. staged_count() .. " checkpointed item(s) currently remain.")
end

local function show_help()
  for _, line in ipairs({
    ".inventory-spreadsheet                inventory plus vault",
    ".inventory-spreadsheet inventory      carried and worn only",
    ".inventory-spreadsheet vault          vault only",
    ".inventory-spreadsheet vault-scan     rummage the vault, move nothing",
    ".inventory-spreadsheet categories weapon,registered",
    ".inventory-spreadsheet pouches|autoloot|containers|quantities",
    ".inventory-spreadsheet export|status|resume|stop-cleanup|help",
    "Options: --limit=N --match=TEXT --skip-special --skip-categories --carousel=ROOM",
  }) do message(line) end
end

---------------------------------------------------------------------------
-- vault: names and parser references (battle-tested; do not "improve")
---------------------------------------------------------------------------

local function list_to_array(text)
  local out = {}
  text = tostring(text):gsub("%s+and%s+", ", ")
  for part in text:gmatch("[^,]+") do
    part = trim(part)
    if part ~= "" then out[#out + 1] = part end
  end
  return out
end

local function reference_words(name)
  local words = {}
  for word in tostring(name):gmatch("[A-Za-z0-9]+['%-]?[A-Za-z0-9]*") do
    words[#words + 1] = word
  end
  return words
end

local function canonical_item_name(name)
  return (normalize(name):gsub("^(a|an|some|the) ", ""))
end

local function base_name_of(name)
  local captures = dr.captures(VAULT_DESCRIPTOR_BOUNDARY, tostring(name))
  if captures and captures[1] then
    local cut = tostring(name):find(captures[1], 1, true)
    if cut and cut > 1 then return trim(tostring(name):sub(1, cut - 1)) end
  end
  return trim(name)
end

local function noun_candidates(name)
  local out, seen = {}, {}
  for _, candidate in ipairs({ base_name_of(name), tostring(name) }) do
    local words = reference_words(candidate)
    local noun = words[#words]
    if noun and noun ~= "" and not seen[normalize(noun)] then
      seen[normalize(noun)] = true
      out[#out + 1] = noun
    end
  end
  return out
end

-- Every parser phrase worth trying for a vault item, best first. Never more
-- than two words: the Ruby refuses anything longer as unsafe.
local function vault_get_phrases(name)
  local base = base_name_of(name):gsub("^[Aa]n? ", ""):gsub("^[Ss]ome ", "")
    :gsub("^[Tt]he ", "")
  local words = reference_words(base)
  local nouns = noun_candidates(name)

  local noun
  for _, candidate in ipairs(nouns) do
    for _, word in ipairs(words) do
      if normalize(word) == normalize(candidate) then noun = candidate break end
    end
    if noun then break end
  end
  noun = noun or words[#words]
  if not noun then error("Unsafe vault reference generated for " .. tostring(name), 0) end

  local noun_index = #words
  for position = #words, 1, -1 do
    if normalize(words[position]) == normalize(noun) then noun_index = position break end
  end

  local preferred = {}
  for position = noun_index - 1, 1, -1 do preferred[#preferred + 1] = words[position] end
  table.sort(preferred, function(left, right)
    local function rank(word)
      if word:match("'s$") then return 0 end
      if word:find("%-") then return 1 end
      return 2
    end
    return rank(left) < rank(right)
  end)

  local all_words, seen_word = {}, {}
  for _, word in ipairs(reference_words(name)) do
    local key = normalize(word)
    if not VAULT_REFERENCE_STOP_WORDS[key] and not seen_word[key] then
      seen_word[key] = true
      all_words[#all_words + 1] = word
    end
  end

  local adjectives = {}
  for _, word in ipairs(preferred) do adjectives[#adjectives + 1] = word end
  for position = #all_words, 1, -1 do
    local word = all_words[position]
    local duplicate = normalize(word) == normalize(noun)
    for _, existing in ipairs(preferred) do
      if normalize(existing) == normalize(word) then duplicate = true end
    end
    if not duplicate then adjectives[#adjectives + 1] = word end
  end

  local phrases, seen_phrase = {}, {}
  local function push(phrase)
    phrase = trim(phrase)
    if phrase == "" then return end
    if #reference_words(phrase) > 2 then
      error("Unsafe vault reference generated for " .. tostring(name), 0)
    end
    local key = normalize(phrase)
    if not seen_phrase[key] then
      seen_phrase[key] = true
      phrases[#phrases + 1] = phrase
    end
  end

  for _, adjective in ipairs(adjectives) do push(adjective .. " " .. noun) end
  push(noun)
  for _, alternate in ipairs(all_words) do
    if normalize(alternate) ~= normalize(noun) then
      for _, adjective in ipairs(all_words) do
        if normalize(adjective) ~= normalize(alternate) then
          push(adjective .. " " .. alternate)
        end
      end
      push(alternate)
    end
  end
  return phrases
end

---------------------------------------------------------------------------
-- vault: entries and batches
---------------------------------------------------------------------------

local function vault_record(name, index)
  local record = blank_record("vault")
  record.id = string.format("vault-rummage-%04d", index)
  record.raw_name = name
  record.name = name
  record.closed = nil
  record.location = "vault"
  record.scan_status = "rummage only"
  local nouns = noun_candidates(name)
  record.noun = nouns[1]
  record.raw_command = "get " .. tostring(nouns[1] or "") .. " from vault"
  record.gem_pouch = dr.match("(?i)\\bgem pouch\\b", name) and true or false
  if record.gem_pouch then add_unique(record.tags, "gem pouch") end
  return record
end

local function parse_vault_rummage(text)
  local body = text:match(
    "You rummage through [Aa]? ?[Tt]?[Hh]?[Ee]? ?[Ss]?e?c?u?r?e? ?vault and see (.+)%.")
  if not body then
    body = text:match("You rummage through .- vault and see (.+)%.")
  end
  if not body then return {} end
  local names = list_to_array(body)
  if #names == 1 and dr.match("(?i)^nothing$", names[1]) then return {} end

  local records = {}
  for index, name in ipairs(names) do
    local nouns = noun_candidates(name)
    if nouns[1] and nouns[1] ~= "" then
      records[#records + 1] = vault_record(name, index)
    end
  end
  return records
end

local function parse_container_rummage_names(text)
  if dr.match("(?i)(there is|see) nothing", text) then return {} end
  local body = text:match("You rummage through .- and see (.+)%.")
    or text:match("In the .- you see (.+)%.")
  if not body then
    error("Could not parse container rummage response: " .. text:sub(1, 200), 0)
  end
  return list_to_array(body)
end

local function vault_staging_container_name(name)
  for _, spec in ipairs(VAULT_STAGING_CONTAINERS) do
    if normalize(name) == normalize(spec.name) then return true end
  end
  return false
end

local function vault_fixed_hardware(item)
  return VAULT_FIXED_HARDWARE[normalize(item.name)] and true or false
end

local function vault_candidates(entries)
  local candidates = entries
  if options.match then
    local needle = normalize(options.match)
    local filtered = {}
    for _, item in ipairs(candidates) do
      if normalize(item.name):find(needle, 1, true) then
        filtered[#filtered + 1] = item
      end
    end
    if #filtered == 0 then
      error("No top-level vault item matched " .. options.match, 0)
    end
    candidates = filtered
  end
  local cap = math.min(options.limit or MAX_VAULT_SCAN_ITEMS, MAX_VAULT_SCAN_ITEMS)
  local out = {}
  for position, item in ipairs(candidates) do
    if position > cap then break end
    out[#out + 1] = item
  end
  return out
end

local function build_vault_batches(candidates)
  local order, groups = {}, {}
  for _, item in ipairs(candidates) do
    local key = vault_get_phrases(item.name)[1]
    if not groups[key] then
      groups[key] = {}
      order[#order + 1] = key
    end
    table.insert(groups[key], item)
  end
  for _, key in ipairs(order) do
    if #groups[key] > VAULT_FLOOR_LIMIT then
      error(#groups[key] .. " vault items share parser reference " .. key
            .. "; cannot safely fit them in one " .. VAULT_FLOOR_LIMIT
            .. "-item batch.", 0)
    end
  end
  local batches = {}
  for _, key in ipairs(order) do
    local group = groups[key]
    if #batches == 0 or (#batches[#batches] + #group) > VAULT_FLOOR_LIMIT then
      batches[#batches + 1] = {}
    end
    for _, item in ipairs(group) do
      table.insert(batches[#batches], item)
    end
  end
  return batches
end

local function begin_vault_checkpoint()
  restoration_attempted = false
  state.vault_checkpoint = {
    active = true, started_at = now_stamp(),
    carousel_room = carousel_room, items = {},
  }
  save_state()
end

local function records_under_staged_items(records, staged_ids)
  local index, staged = {}, {}
  for _, item in ipairs(records) do index[item.id] = item end
  for _, id in ipairs(staged_ids) do staged[id] = true end
  local out = {}
  for _, item in ipairs(records) do
    local current, seen = item, {}
    while current and current.parent_id and not seen[current.id] do
      seen[current.id] = true
      current = index[current.parent_id]
    end
    if current and staged[current.id] then out[#out + 1] = item end
  end
  return out
end

local function checkpoint_index()
  local index = {}
  for _, item in ipairs(state.vault_checkpoint.items or {}) do
    index[item.id] = item
  end
  return index
end

local function mark_vault_batch_records(records, staged_ids)
  local parents, staged = {}, {}
  for _, item in ipairs(records) do
    if item.parent_id then parents[item.parent_id] = true end
  end
  for _, id in ipairs(staged_ids) do staged[id] = true end
  local checkpoint = checkpoint_index()

  for _, item in ipairs(records) do
    local checkpoint_item = checkpoint[item.id]
    if checkpoint_item and checkpoint_item.status == "packed" then
      item.location = "container"
    elseif staged[item.id] then
      item.location = "at feet"
    else
      item.location = "container"
    end
    item.scan_status = "staged and classified"
    if parents[item.id] then item.container = true end
    if checkpoint_item then
      if checkpoint_item.role == "staging_container" then
        item.vault_staging_container = true
      end
      if item.container or checkpoint_item.role == "staging_container" then
        checkpoint_item.container = true
      end
      if not checkpoint_item.preserve_original_closed then
        checkpoint_item.original_closed = item.closed
      end
    end
  end
  save_state()
end

---------------------------------------------------------------------------
-- vault: moving items
---------------------------------------------------------------------------

local function silent_timeout(err)
  local text = tostring(err)
  return text:match(":%s*$") ~= nil or dr.match("(?i)No match was found", text)
end

local function store_from_hand(command, description, item_id)
  if not item_held(item_id) then
    error("Cannot " .. description .. "; item #" .. tostring(item_id)
          .. " is not in either hand", 0)
  end
  local ok, err = pcall(action, command, STORE_SUCCESS, description)
  if not item_held(item_id) then return end
  error(ok and ("Could not " .. description) or err, 0)
end

local function vault_store_commands(item)
  local destination = item.parent_id and ("#" .. item.parent_id) or "vault"
  local commands = { "put #" .. item.id .. " in " .. destination }
  local seen = {}
  for _, list in ipairs({ noun_candidates(item.name), vault_get_phrases(item.name) }) do
    for _, reference in ipairs(list) do
      local key = normalize(reference)
      if reference ~= "" and not seen[key] then
        seen[key] = true
        commands[#commands + 1] = "put my " .. reference .. " in " .. destination
      end
    end
  end
  return commands
end

local function store_vault_checkpoint_item(item)
  local destination = item.parent_id and item.parent_name or "vault"
  local description = "return " .. item.name .. " to " .. tostring(destination)
  local last_error
  for position, command in ipairs(vault_store_commands(item)) do
    local attempts = 0
    while true do
      attempts = attempts + 1
      local ok, err = pcall(store_from_hand, command, description, item.id)
      if ok then return end
      last_error = err
      if position == 1 and attempts == 1 and silent_timeout(err)
          and item_held(item.id) then
        warn("No response while returning " .. item.name
             .. " by exact ID; retrying once.")
      else
        break
      end
    end
    if not item_held(item.id) then return end
  end
  error(last_error or ("Could not " .. description), 0)
end

local function expected_item(held, expected_name, reference, response, exact_name)
  local held_name = canonical_item_name(held.display_name or held.name or "")
  local expected = canonical_item_name(expected_name)
  response = tostring(response or "")
  if dr.match("(?i)^You (get|remove|take|pluck|retrieve|pull|draw|extract|lift|pick up)\\b", response) then
    if normalize(response):find(expected, 1, true) then return true end
  end
  if exact_name then return held_name == expected end
  if reference and held_name == canonical_item_name(reference) then return true end
  if held_name == expected then return true end
  if #reference_words(held_name) < 2 then return false end
  return expected:find(held_name, 1, true) ~= nil
end

local function retrieve_to_hand(command, description, checkpoint_item)
  local response, failure
  local ok, err = pcall(function()
    response = action(command, RETRIEVAL_SUCCESS, description)
  end)
  if not ok then failure = err end
  if failure and not silent_timeout(failure) then
    checkpoint_item.status = "not_retrieved"
    save_state()
    error(failure, 0)
  end

  local held = wait_for_held(2000)
  local held_id = held and tostring(held.observed_id or held.id or "") or ""
  if held and held_id ~= "" then
    checkpoint_item.id = held_id
    checkpoint_item.status = "held"
    save_state()
    return held, response
  end
  checkpoint_item.status = "not_retrieved"
  save_state()
  error(failure or (description .. " succeeded, but the item is not in either hand"), 0)
end

local function return_mismatched_item(held, source, expected_name)
  local held_id = tostring(held.observed_id or held.id or "")
  store_from_hand("put #" .. held_id .. " in " .. source,
    "return mismatched " .. tostring(held.display_name or held.name)
    .. " while looking for " .. expected_name, held_id)
end

local function retrieve_named_item_to_hand(item, source, checkpoint_item, opts)
  opts = opts or {}
  local original_id = item.id
  local key = normalize(item.name)
  local references, seen = {}, {}
  local function push(reference)
    reference = trim(reference or "")
    if reference ~= "" and not seen[normalize(reference)] then
      seen[normalize(reference)] = true
      references[#references + 1] = reference
    end
  end
  if opts.exclusive_reference then
    push(opts.preferred_reference)
  else
    push(opts.preferred_reference)
    push(successful_references[key])
    for _, phrase in ipairs(vault_get_phrases(item.name)) do push(phrase) end
  end
  if #references == 0 then
    error("Could not determine how to retrieve " .. item.name, 0)
  end

  local last_error
  for _, reference in ipairs(references) do
    local command = "get " .. reference .. " from " .. source
    checkpoint_item.raw_command = command
    checkpoint_item.status = "retrieving"
    save_state()
    local ok, err = pcall(function()
      local held, response = retrieve_to_hand(command,
        "get " .. item.name .. " from " .. source, checkpoint_item)
      if expected_item(held, item.name, reference, response, opts.exact_name) then
        successful_references[key] = reference
        return held
      end
      warn(command .. " retrieved " .. tostring(held.display_name or held.name)
           .. ", not " .. item.name .. "; returning it and trying a more specific reference.")
      return_mismatched_item(held, source, item.name)
      checkpoint_item.id = original_id
      checkpoint_item.status = "retrieving"
      save_state()
      error("Retrieved " .. tostring(held.display_name or held.name)
            .. ", not " .. item.name, 0)
    end)
    if ok then
      local held = first_held()
      if held then return held end
    end
    last_error = err
  end
  error(last_error or ("Could not retrieve " .. item.name), 0)
end

local function retrieve_vault_item(item, opts)
  local checkpoint_item = {
    id = item.id, name = item.name, raw_command = item.raw_command,
    status = "retrieving", parent_id = nil, parent_name = nil, depth = 0,
    container = false, original_closed = false,
  }
  table.insert(state.vault_checkpoint.items, checkpoint_item)
  save_state()

  local held = retrieve_named_item_to_hand(item, "vault", checkpoint_item, opts)
  item.rummage_id = item.id
  item.id = tostring(held.observed_id or held.id or item.id)
  item.raw_command = "get #" .. item.id
  checkpoint_item.id = item.id
  checkpoint_item.status = "held"
  save_state()
  return held, checkpoint_item
end

local function lower_retrieved_vault_item(item, checkpoint_item)
  local ok, err = pcall(action, "lower #" .. item.id .. " to ground",
    LOWER_SUCCESS, "lower " .. item.name .. " to the ground")
  if ok then
    checkpoint_item.status = "staged"
    item.location = "at feet"
    save_state()
    return
  end
  store_from_hand("put #" .. item.id .. " in vault",
    "return " .. item.name .. " to vault", item.id)
  checkpoint_item.status = "returned"
  save_state()
  error(err, 0)
end

local function stage_vault_item(item)
  local _held, checkpoint_item = retrieve_vault_item(item)
  lower_retrieved_vault_item(item, checkpoint_item)
end

local function prepare_vault_container_for_staging(item, checkpoint_item)
  local text = capture("rummage #" .. item.id)
  local originally_closed =
    dr.match("(?i)(But that's|That is|While it's) closed", text) and true or false
  checkpoint_item.container = true
  checkpoint_item.original_closed = originally_closed
  checkpoint_item.preserve_original_closed = true
  if originally_closed then
    action("open #" .. item.id, "(?i)You open|already open", "open " .. item.name)
    text = capture("rummage #" .. item.id)
  end
  return #parse_container_rummage_names(text) == 0
end

local function staging_container_reference(entries, target, base_reference)
  local matching = {}
  for _, item in ipairs(entries) do
    if (" " .. canonical_item_name(item.name) .. " ")
        :find(" " .. normalize(base_reference) .. " ", 1, true) then
      matching[#matching + 1] = item
    end
  end
  local position
  for index, item in ipairs(matching) do
    if item == target then position = index break end
  end
  if not position then
    error("Could not determine the vault position of " .. target.name, 0)
  end
  if position == 1 then return base_reference end
  local ordinal = ORDINALS[position - 1]
  if not ordinal then
    error("Too many " .. base_reference
          .. " items in the vault to address " .. target.name .. " safely.", 0)
  end
  return ordinal .. " " .. base_reference
end

local function stage_vault_staging_containers(staging_entries, vault_entries)
  local selected = {}
  for _, spec in ipairs(VAULT_STAGING_CONTAINERS) do
    local found = false
    for _, item in ipairs(staging_entries) do
      if normalize(item.name) == normalize(spec.name) then
        local reference = staging_container_reference(vault_entries, item, spec.reference)
        local _held, checkpoint_item = retrieve_vault_item(item, {
          preferred_reference = reference, exact_name = true,
          exclusive_reference = true,
        })
        local empty = prepare_vault_container_for_staging(item, checkpoint_item)
        if empty and not found then
          checkpoint_item.role = "staging_container"
          checkpoint_item.staging_reference = reference
          item.vault_staging_container = true
          item.staging_reference = reference
          selected[#selected + 1] = item
          found = true
        end
        lower_retrieved_vault_item(item, checkpoint_item)
      end
    end
    if not found then
      error("No empty " .. spec.name .. " was found in the vault.", 0)
    end
  end
  return selected
end

local function stage_vault_item_with_containers(item, staging_containers, allow_floor)
  local _held, checkpoint_item = retrieve_vault_item(item)
  for _, container in ipairs(staging_containers) do
    local ok, err = pcall(store_from_hand,
      "put #" .. item.id .. " in #" .. container.id,
      "pack " .. item.name .. " in " .. container.name, item.id)
    if ok then
      checkpoint_item.status = "packed"
      checkpoint_item.staging_parent_id = container.id
      checkpoint_item.staging_parent_name = container.name
      item.location = "container"
      save_state()
      return "packed"
    end
    if not item_held(item.id) then error(err, 0) end
  end

  if allow_floor then
    lower_retrieved_vault_item(item, checkpoint_item)
    return "staged"
  end
  store_vault_checkpoint_item(checkpoint_item)
  checkpoint_item.status = "returned"
  save_state()
  return "deferred"
end

---------------------------------------------------------------------------
-- vault: putting everything back
---------------------------------------------------------------------------

local function retrieve_staged_checkpoint_item(item)
  if item.status == "packed" then
    local ok, err = pcall(action,
      "get #" .. item.id .. " from #" .. item.staging_parent_id,
      LIFT_SUCCESS, "get " .. item.name .. " from " .. tostring(item.staging_parent_name))
    if not ok and not item_held(item.id) then error(err, 0) end
    return
  end
  local ok = pcall(action, "get #" .. item.id, LIFT_SUCCESS,
                   "get " .. item.name .. " from your feet")
  if ok or item_held(item.id) then return end
  local nouns = noun_candidates(item.name)
  if not nouns[1] then error("Could not pick up " .. item.name, 0) end
  action("lift " .. nouns[1], LIFT_SUCCESS, "lift " .. item.name .. " from your feet")
end

local function restore_vault_staging_containers(items, restored_count, total_count)
  for _, item in ipairs(items) do
    if item.container and item.original_closed then
      action("close #" .. item.id, "(?i)You close|already closed", "close " .. item.name)
    end
  end

  local remaining = {}
  for _, item in ipairs(items) do remaining[#remaining + 1] = item end
  while #remaining > 0 do
    check_cleanup_stop()
    local ok, err = pcall(action, "lift", LIFT_SUCCESS,
                          "lift the next staging container from your feet")
    local held = first_held()
    if not held then error(ok and "LIFT did not place a staging container in either hand" or err, 0) end
    local held_id = tostring(held.observed_id or held.id or "")

    local found_index
    for index, candidate in ipairs(remaining) do
      if tostring(candidate.id) == held_id then found_index = index break end
    end
    if not found_index then
      error("LIFT picked up " .. tostring(held.display_name or held.name)
            .. " (#" .. held_id .. "), which is not one of the remaining staging containers.", 0)
    end

    local item = remaining[found_index]
    restored_count = restored_count + 1
    message("Vault restore " .. restored_count .. "/" .. total_count .. ": " .. item.name)
    item.status = "held"
    save_state()
    store_vault_checkpoint_item(item)
    item.status = "returned"
    save_state()
    table.remove(remaining, found_index)
  end
end

local function restore_staged_vault_items()
  restoration_attempted = true
  local items = {}
  for _, item in ipairs(state.vault_checkpoint.items or {}) do
    if item.status == "staged" or item.status == "packed" or item.status == "held" then
      items[#items + 1] = item
    end
  end

  local staging, ordinary = {}, {}
  for _, item in ipairs(items) do
    if item.role == "staging_container" then
      staging[#staging + 1] = item
    else
      ordinary[#ordinary + 1] = item
    end
  end

  local restored = 0
  for position = #ordinary, 1, -1 do
    local item = ordinary[position]
    check_cleanup_stop()
    restored = restored + 1
    message("Vault restore " .. restored .. "/" .. #items .. ": " .. item.name)
    if item.container and item.original_closed then
      action("close #" .. item.id, "(?i)You close|already closed", "close " .. item.name)
    end
    if item.status ~= "held" then
      retrieve_staged_checkpoint_item(item)
      item.status = "held"
      save_state()
    end
    store_vault_checkpoint_item(item)
    item.status = "returned"
    save_state()
  end

  restore_vault_staging_containers(staging, restored, #items)
  state.vault_checkpoint.active = false
  state.vault_checkpoint.completed_at = now_stamp()
  save_state()
end

local function unrestored_vault_items()
  if state.vault_checkpoint.active and first_held() then return true end
  for _, item in ipairs(state.vault_checkpoint.items or {}) do
    if item.status == "staged" or item.status == "packed" or item.status == "held" then
      return true
    end
  end
  return false
end

local function reconcile_held_vault_item()
  local held = first_held()
  if not held then return end
  local held_id = tostring(held.observed_id or held.id or "")
  if held_id == "" then return end
  local items = state.vault_checkpoint.items or {}
  for position = #items, 1, -1 do
    if items[position].status == "retrieving" then
      items[position].id = held_id
      items[position].status = "held"
      save_state()
      warn("Recovered unexpected held item as " .. items[position].name
           .. " for automatic vault restoration.")
      return
    end
  end
end

---------------------------------------------------------------------------
-- vault: the booth
---------------------------------------------------------------------------

local function enter_available_booth()
  while true do
    local all_occupied = true
    for _, command in ipairs(ARCH_COMMANDS) do
      local result = support.command(command, {
        ARCH_SUCCESS, ARCH_OCCUPIED, "(?i)What were you referring to\\?",
        "(?i)You can't go there", "(?i)You must be standing",
      })
      local text = tostring(result.text or result.match or "")
      if dr.match(ARCH_SUCCESS, text) then
        in_booth = true
        return true
      end
      if not dr.match(ARCH_OCCUPIED, text) then
        all_occupied = false
        error("Could not enter Carousel arch with " .. command .. ": " .. text, 0)
      end
    end
    if all_occupied then
      message("All three Carousel booths are occupied; waiting for an exit.")
      dr.wait_ms(5000)
    end
  end
end

local function open_vault_chamber()
  local lever = support.command("pull lever", {
    "(?i)door pops open", "(?i)door is already open",
    "(?i)What were you referring to\\?", "(?i)You can't|You cannot",
  })
  local lever_text = tostring(lever.text or lever.match or "")
  if not dr.match("(?i)door pops open|already open", lever_text) then return false end

  local door = support.command("go door", {
    "(?i)\\[[^\\]]*, Carousel Chamber\\]",
    "(?i)must pull the lever|door is closed", "(?i)You can't go there",
  })
  if not dr.match("(?i)Carousel Chamber", tostring(door.text or door.match or "")) then
    return false
  end
  in_booth, in_chamber = false, true

  local vault = support.command("open vault", {
    "(?i)The vault opens", "(?i)already open", "(?i)rent|payment|owe",
    "(?i)I could not find|What were you referring to",
  })
  if not dr.match("(?i)The vault opens|already open",
                  tostring(vault.text or vault.match or "")) then
    return false
  end
  vault_open = true
  return true
end

local function prepare_current_vault_chamber()
  local room = dr.field("room") or {}
  if not dr.match("(?i)Carousel Chamber", tostring(room.title or "")) then
    return false
  end
  in_booth, in_chamber = false, true
  local vault = support.command("open vault", {
    "(?i)The vault opens", "(?i)already open", "(?i)rent|payment|owe",
    "(?i)I could not find|What were you referring to",
  })
  local text = tostring(vault.text or vault.match or "")
  if not dr.match("(?i)The vault opens|already open", text) then
    error("Could not confirm the vault is open for restoration: " .. text, 0)
  end
  vault_open = true
  return true
end

local function leave_vault_area()
  local success = true
  if vault_open then
    local result = support.command("close vault", {
      "(?i)You close the vault", "(?i)already closed",
      "(?i)I could not find|What were you referring to",
    })
    local text = tostring(result.text or result.match or "")
    if dr.match("(?i)You close|already closed", text) then
      vault_open = false
    else
      warn("Could not close the vault: " .. text)
      success = false
    end
  end
  if in_chamber then
    local result = support.command("go door", {
      "(?i)\\[[^\\]]*, Carousel Booth\\]", "(?i)must close the vault",
      "(?i)door is closed",
    })
    local text = tostring(result.text or result.match or "")
    if dr.match("(?i)Carousel Booth", text) then
      in_chamber, in_booth = false, true
    else
      warn("Could not leave the Carousel chamber: " .. text)
      success = false
    end
  end
  if in_booth then
    local result = support.command("go arch", {
      "(?i)The door slams closed", "(?i)\\[[^\\]]*, The Carousel\\]",
      "(?i)You can't go there",
    })
    local text = tostring(result.text or result.match or "")
    if dr.match("(?i)door slams closed|The Carousel", text) then
      in_booth = false
    else
      warn("Could not leave the Carousel booth: " .. text)
      success = false
    end
  end
  return success
end

---------------------------------------------------------------------------
-- vault: the two staging strategies
---------------------------------------------------------------------------

local function reopen_for_next_batch()
  if not leave_vault_area() then
    error("Could not leave the vault between batches.", 0)
  end
  if not (enter_available_booth() and open_vault_chamber()) then
    error("Could not reopen the vault for the next batch.", 0)
  end
end

local function classify_batch(staged_ids, label)
  local parsed = read_listing("inv list full")
  local all_records = records_from_listing(parsed, "vault")
  local batch_records = records_under_staged_items(all_records, staged_ids)

  local present = {}
  for _, item in ipairs(batch_records) do present[item.id] = true end
  local missing = {}
  for _, id in ipairs(staged_ids) do
    if not present[id] then missing[#missing + 1] = id end
  end
  if #missing > 0 then
    error("INV LIST FULL omitted staged vault IDs: " .. table.concat(missing, ", "), 0)
  end

  mark_vault_batch_records(batch_records, staged_ids)
  message(label .. ": " .. #batch_records .. " items staged.")
  return batch_records
end

local function process_vault_entries_in_floor_batches(vault_entries)
  local candidates = vault_candidates(vault_entries)
  local chosen = {}
  for _, item in ipairs(candidates) do chosen[item] = true end
  local unstaged = {}
  for _, item in ipairs(vault_entries) do
    if not chosen[item] then unstaged[#unstaged + 1] = item end
  end

  local batches = build_vault_batches(candidates)
  local classified = {}

  for batch_index, batch in ipairs(batches) do
    begin_vault_checkpoint()
    message("Vault batch " .. batch_index .. "/" .. #batches
            .. ": staging " .. #batch .. " top-level items.")
    for item_index, item in ipairs(batch) do
      message("Vault stage " .. item_index .. "/" .. #batch .. ": " .. item.name)
      stage_vault_item(item)
    end

    local staged_ids = {}
    for _, item in ipairs(batch) do staged_ids[#staged_ids + 1] = item.id end
    local batch_records = classify_batch(staged_ids,
      "Vault batch " .. batch_index .. "/" .. #batches)

    for _, item in ipairs(batch_records) do classified[#classified + 1] = item end
    local combined = {}
    for _, item in ipairs(classified) do combined[#combined + 1] = item end
    for _, item in ipairs(unstaged) do combined[#combined + 1] = item end
    replace_source("vault", combined)
    if not options.skip_categories then scan_categories(batch_records) end
    if not options.skip_special then inspect_records(batch_records) end
    save_state()

    restore_staged_vault_items()
    for _, item in ipairs(batch_records) do
      item.location = item.parent_id and "container" or "vault"
    end
    replace_source("vault", combined)
    save_state()
    export_csv()

    if batch_index ~= #batches then reopen_for_next_batch() end
  end
end

local function process_vault_entries_with_staging_containers(vault_entries)
  local candidates = vault_candidates(vault_entries)
  local staging_entries, remaining = {}, {}
  for _, item in ipairs(candidates) do
    if vault_staging_container_name(item.name) then
      staging_entries[#staging_entries + 1] = item
    else
      remaining[#remaining + 1] = item
    end
  end

  local missing = {}
  for _, spec in ipairs(VAULT_STAGING_CONTAINERS) do
    local found = false
    for _, item in ipairs(staging_entries) do
      if normalize(item.name) == normalize(spec.name) then found = true end
    end
    if not found then missing[#missing + 1] = spec.name end
  end
  if #missing > 0 then
    error("Missing empty vault staging container(s): "
          .. table.concat(missing, ", "), 0)
  end

  local chosen = {}
  for _, item in ipairs(candidates) do chosen[item] = true end
  local unstaged = {}
  for _, item in ipairs(vault_entries) do
    if not chosen[item] then unstaged[#unstaged + 1] = item end
  end

  local classified_order, classified_by_id = {}, {}
  local batch_index, first_batch = 0, true

  while first_batch or #remaining > 0 do
    first_batch = false
    batch_index = batch_index + 1
    begin_vault_checkpoint()
    local staging_containers = stage_vault_staging_containers(staging_entries, vault_entries)

    local floor_count = 0
    for _, item in ipairs(state.vault_checkpoint.items) do
      if item.status == "staged" then floor_count = floor_count + 1 end
    end

    local processed = 0
    while #remaining > 0 do
      local result = stage_vault_item_with_containers(
        remaining[1], staging_containers, floor_count < VAULT_FLOOR_LIMIT)
      if result == "deferred" then break end
      table.remove(remaining, 1)
      processed = processed + 1
      if result == "staged" then floor_count = floor_count + 1 end
    end

    if processed == 0 and #remaining > 0 then
      error("The three staging containers and "
            .. (VAULT_FLOOR_LIMIT - floor_count)
            .. " remaining floor slots could not accept " .. remaining[1].name, 0)
    end

    local staged_ids = {}
    for _, item in ipairs(state.vault_checkpoint.items) do
      if item.status == "staged" or item.status == "packed" or item.status == "held" then
        staged_ids[#staged_ids + 1] = item.id
      end
    end

    message("Vault container batch " .. batch_index .. ": "
            .. #staging_containers .. " packing containers, "
            .. processed .. " additional top-level items.")
    local batch_records = classify_batch(staged_ids,
      "Vault container batch " .. batch_index)

    local function combined()
      local out = {}
      for _, id in ipairs(classified_order) do out[#out + 1] = classified_by_id[id] end
      for _, item in ipairs(unstaged) do out[#out + 1] = item end
      return out
    end

    local with_batch = combined()
    for _, item in ipairs(batch_records) do with_batch[#with_batch + 1] = item end
    replace_source("vault", with_batch)
    if not options.skip_categories then scan_categories(batch_records) end
    if not options.skip_special then inspect_records(batch_records) end
    for _, item in ipairs(batch_records) do
      if not classified_by_id[item.id] then classified_order[#classified_order + 1] = item.id end
      classified_by_id[item.id] = item
    end
    replace_source("vault", combined())
    save_state()

    restore_staged_vault_items()
    for _, item in ipairs(batch_records) do
      item.location = item.parent_id and "container" or "vault"
    end
    replace_source("vault", combined())
    save_state()
    export_csv()
    message("Vault container batch " .. batch_index .. " complete: "
            .. #batch_records .. " items classified; " .. #remaining
            .. " top-level items remain.")

    if #remaining > 0 then reopen_for_next_batch() end
  end
end

local function scan_vault(rummage_only)
  if not rummage_only then ensure_hands_empty() end
  local entered = false
  local failure

  local ok, err = pcall(function()
    -- support.walk raises on failure and returns nothing on success.
    support.walk(carousel_room, "Shard Carousel")
    entered = enter_available_booth() and open_vault_chamber()
    if not entered then error("Could not open the vault.", 0) end

    local entries = parse_vault_rummage(capture("rummage vault"))
    if #entries == 0 then
      error("RUMMAGE VAULT returned no recognizable item names", 0)
    end

    local fixtures, keep = {}, {}
    for _, item in ipairs(entries) do
      if vault_fixed_hardware(item) then
        fixtures[#fixtures + 1] = item.name
      else
        keep[#keep + 1] = item
      end
    end
    if #fixtures > 0 then
      message("Ignoring " .. #fixtures .. " fixed vault fixtures: "
              .. table.concat(fixtures, ", "))
    end

    if rummage_only then
      replace_source("vault", keep)
    elseif options.match then
      process_vault_entries_in_floor_batches(keep)
    else
      process_vault_entries_with_staging_containers(keep)
    end
    save_state()
    export_csv()
    message("Vault scan complete: " .. #keep .. " top-level entries found.")
  end)
  if not ok then
    failure = err
    warn("Vault operation stopped: " .. tostring(err))
  end

  if state.vault_checkpoint.active and vault_open and not restoration_attempted
      and not cleanup_stop_requested() then
    local restored_ok, restore_err = pcall(function()
      reconcile_held_vault_item()
      restore_staged_vault_items()
    end)
    if not restored_ok then
      failure = failure or restore_err
      warn("Vault restoration stopped: " .. tostring(restore_err))
    end
  end

  if unrestored_vault_items() then
    warn("Unrestored items remain staged at your feet or inside the packing "
         .. "containers; staying in the vault chamber for manual recovery or RESUME.")
  elseif entered or in_booth or in_chamber or vault_open then
    leave_vault_area()
  end
  save_state()
  if failure then error(failure, 0) end
end

local function resume_vault_restore()
  if not state.vault_checkpoint.active then
    error("There is no active vault restoration checkpoint.", 0)
  end

  local allowed = {}
  for _, item in ipairs(state.vault_checkpoint.items or {}) do
    if item.status == "held" then allowed[tostring(item.id)] = true end
  end
  local unexpected = {}
  for _, hand in ipairs(held_items()) do
    local id = tostring(hand.observed_id or hand.id or "")
    if not allowed[id] then
      unexpected[#unexpected + 1] = tostring(hand.display_name or hand.name)
    end
  end
  if #unexpected > 0 then
    error("Empty both hands before resuming, except for the checkpointed held "
          .. "item: " .. table.concat(unexpected, ", "), 0)
  end

  if not prepare_current_vault_chamber() then
    support.walk(carousel_room, "Shard Carousel")
    if not (enter_available_booth() and open_vault_chamber()) then
      error("Could not reopen the vault for restoration.", 0)
    end
  end

  restore_staged_vault_items()
  leave_vault_area()
  message("Vault restoration checkpoint completed.")
end

---------------------------------------------------------------------------
-- entry point
---------------------------------------------------------------------------

local function main(argv)
  options = parse_args(argv)
  character = tostring(dr.character() or "Unknown")
  if character == "" then character = "Unknown" end
  safe_character = (character:gsub("[^A-Za-z0-9_-]+", "_"))

  data_dir = (support.setting("activities.inventory_spreadsheet.data_directory", "")
              or "")
  if data_dir == "" then
    -- The scripts folder exists on every install (scripts cannot make folders).
    data_dir = tostring(dr.paths.scripts)
  end
  state_path = data_dir .. "/" .. safe_character .. ".json"
  stop_path = data_dir .. "/" .. safe_character .. ".stop-cleanup"
  csv_path = data_dir .. "/inventory-spreadsheet.csv"
  carousel_room = options.carousel or DEFAULT_CAROUSEL_ROOM
  state = load_state()

  local mode = options.mode
  if mode == "all" then
    clear_cleanup_stop_request()
    scan_inventory()
    scan_vault(false)
  elseif mode == "inventory" then
    scan_inventory()
  elseif mode == "vault" then
    clear_cleanup_stop_request()
    scan_vault(false)
  elseif mode == "vault-scan" then
    scan_vault(true)
  elseif mode == "categories" then
    scan_selected_categories()
  elseif mode == "pouches" or mode == "autoloot" or mode == "containers"
      or mode == "quantities" then
    inspect_special(mode)
  elseif mode == "export" then
    export_csv()
  elseif mode == "status" then
    show_status()
  elseif mode == "resume" then
    clear_cleanup_stop_request()
    resume_vault_restore()
  elseif mode == "stop-cleanup" then
    request_cleanup_stop()
  elseif mode == "help" then
    show_help()
  else
    warn("Unknown mode " .. tostring(mode) .. ".")
    show_help()
    return { ok = false, status = "unknown-mode" }
  end

  return { ok = true, status = "complete" }
end

return main(support.argv(context))
