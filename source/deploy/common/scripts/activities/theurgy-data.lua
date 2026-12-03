-- Gray-native facts and configuration adapter for the native Theurgy family.
-- Lich map-array ids were resolved offline to stable DragonRealms room UIDs.

local M = {}

M.immortal_to_aspect = {
  Everild="boar", Kertigen="raven", Damaris="panther", Tamsine="cat",
  Meraud="wolf", Truffenyi="ox", Glythtide="ram", Chadatru="lion",
  Faenella="wren", Hodierna="unicorn", Eluned="dolphin", ["Hav'roth"]="cobra",
  ["Urrem'tier"]="scorpion", Aldauth="vulture", Botolf="goshawk",
  Idon="heron", Harawep="spider", ["Be'ort"]="coyote", Drogor="shark",
  Ushnish="viper", Huldah="weasel", Trothfang="centaur", Dergati="shrike",
  Kerenhappuch="shrew", Asketi="adder", Zachriedek="raccoon",
  Eylhaar="jackal", Rutilor="mongoose", Murrula="phoenix", Albreda="dove",
  Saemaus="donkey", Lemicus="albatross", ["Peri'el"]="kingsnake",
  Alamhif="magpie", Kuniyo="wolverine", Phelim="nightingale", Firulf="owl",
  Berengaria="cow", Divyaush="welkin",
}

M.aspect_to_primer = {
  raven=101, unicorn=102, wolf=103, panther=104, boar=105, ox=106,
  cobra=107, dolphin=108, ram=109, cat=110, wren=111, lion=112,
  scorpion=113, welkin=201, cow=202, owl=203, nightingale=204,
  wolverine=205, magpie=206, kingsnake=207, albatross=208, donkey=209,
  dove=210, phoenix=211, mongoose=212, jackal=213, raccoon=301,
  adder=302, shrew=303, shrike=304, centaur=305, weasel=306,
  viper=307, shark=308, coyote=309, spider=310, heron=311,
  goshawk=312, vulture=313,
}

local function shop(id, price, sort_id, extra)
  local value = { id=id, price=price, sort_id=sort_id }
  for key, item in pairs(extra or {}) do value[key] = item end
  return value
end

-- Only facts consumed by theurgy.lic, tithe.lic, and carve-bead.lic are
-- retained. Favor-altar facts belong to the separate Favor activity.
M.towns = {
  Crossing = {
    currency="Kronars", withdraw_suffix="copper kronar", bank=19104,
    almsbox={ id=10016, noun="almsbox" },
    herbs={ "sage", "lavender" }, herb_shop=shop(19501, 50, 19073),
    wine_shop=shop(19501, 250, 19073, { parts=5 }),
    incense_shop=shop(19501, 62, 19073),
    oil_shop=shop(19701, 125, 19076, { needs_bless=true }),
    flint_shop=shop(15019, 150, 8265),
    parchment_shop=shop(755088, 6000, 5735, { method="buy_parchment" }),
    taffelberry_shop=shop(13002, 15, 8280, { method="buy_taffelberries" }),
    altar={ id=226215 }, dirt_foraging={ id=205005 },
    limb_foraging={ id=225101 },
    bath={ id=226215, path_in={ "go pool" }, path_out={ "out" } },
    gather_sirese={ id=226209 }, plant_sirese={ id=225102 },
    chadatru_altar={ id=751080 }, holy_water={ id=754016, noun="basin" },
    primer_npc="shaman",
  },
  Riverhaven = {
    currency="Lirums", withdraw_suffix="copper lirum", bank=1019141,
    wine_shop=shop(1017430, 300, 12048, { parts=5 }),
    incense_shop=shop(1017430, 50, 12048),
    oil_shop=shop(1017430, 1000, 12048, { needs_bless=true }),
    flint_shop=shop(1019125, 115, 7792), altar={ id=1018008 },
    holy_water={ id=754016, noun="basin" }, primer_npc="shaman",
  },
  ["Rossman's Landing"] = {
    currency="Lirums", withdraw_suffix="copper lirum", bank=1060282,
  },
  Therenborough = {
    currency="Lirums", withdraw_suffix="copper lirum", bank=1028111,
  },
  ["Muspar'i"] = {
    currency="Lirums", withdraw_suffix="copper lirum", bank=1042207,
  },
  ["Throne City"] = {
    currency="Lirums", withdraw_suffix="copper lirum", bank=1152036,
  },
  Ratha = {
    currency="Lirums", withdraw_suffix="copper lirum", bank=3011502,
    almsbox={ id=3021400, noun="almsbox" },
    herbs={ "chamomile", "lavender" }, herb_shop=shop(3021015, 80, 13108),
    wine_shop=shop(3021015, 100, 13108),
    incense_shop=shop(3021015, 50, 13108),
    oil_shop=shop(3011005, 100, 7203, { needs_bless=true }),
    flint_shop=shop(3010110, 100, 4665), gather_sirese={ id=3040066 },
    plant_sirese={ id=3021624 },
    bath={ id=3021554, path_in={ "go pool" }, path_out={ "climb edge" } },
    altar={ id=3021554 }, dirt_foraging={ id=3021624 },
    holy_water={ id=3021545, noun="basin" },
  },
  Shard = {
    currency="Dokoras", withdraw_suffix="copper dok", bank=2014101,
    almsbox={ id=2012115, noun="almsbox" },
    herbs={ "sage", "lavender" }, herb_shop=shop(2014015, 90, 13161),
    incense_shop=shop(2014015, 45, 13161),
    wine_shop=shop(2013201, 35, 9753,
      { needs_bless=true, method="buy_wine_shard" }),
    oil_shop=shop(2014530, 90, 11602, { needs_bless=true }),
    flint_shop=shop(2014020, 36, 9747), altar={ id=2012125 },
    dirt_foraging={ id=2010208 }, limb_foraging={ id=2032008 },
    gather_sirese={ id=2032008 }, plant_sirese={ id=2020376 },
    chadatru_altar={ id=2017026 },
    holy_water={ id=2012106, noun="fountain" }, primer_npc="theurgist",
  },
  Aesry = {
    currency="Lirums", withdraw_suffix="copper lirum", bank=3102012,
    herb_shop=shop(3103025, 100, 13469),
    wine_shop=shop(3103025, 1800, 13469),
    incense_shop=shop(3103025, 50, 13469),
    oil_shop=shop(3103005, 100, 13289, { needs_bless=true }),
    flint_shop=shop(3103075, 50, 13290), altar={ id=3104108 },
    dirt_foraging={ id=3104108 },
  },
  ["Fang Cove"] = {
    currency="Dokoras", withdraw_suffix="copper dok", bank=9798121,
  },
  ["Boar Clan"] = {
    currency="Dokoras", withdraw_suffix="copper dok", bank=4003113,
    wine_shop=shop(4012110, 40, 13292, { needs_bless=true }),
    incense_shop=shop(4012110, 45, 13292),
    flint_shop=shop(4012090, 9, 11609),
    oil_shop=shop(4012090, 22, 11609,
      { needs_bless=true, method="buy_oil_hib" }),
    altar={ id=4041025 }, dirt_foraging={ id=4040015 },
    holy_water={ id=2012106, noun="fountain" }, primer_npc="monk",
  },
  Hibarnhvidar = {
    currency="Dokoras", withdraw_suffix="copper dok", bank=4003113,
    wine_shop=shop(4012110, 40, 13292, { needs_bless=true }),
    incense_shop=shop(4012110, 45, 13292),
    flint_shop=shop(4012090, 9, 11609),
    oil_shop=shop(4012090, 22, 11609,
      { needs_bless=true, method="buy_oil_hib" }),
    altar={ id=4041025 }, dirt_foraging={ id=4040015 },
    holy_water={ id=2012106, noun="fountain" }, primer_npc="monk",
  },
  ["Mer'Kresh"] = {
    currency="Lirums", withdraw_suffix="copper lirum", bank=3077132,
  },
}

M.crossing = {
  wall_start=754042, wall_inner=751086, wall_end=754024,
  refectory=17030,
}

M.default_whitelist = {
  "tithe", "study_wall", "refectory", "carve_bead", "sirese_seed",
  "bathe", "pray_badge", "meditate_bead", "dance", "incense", "wine",
  "recite_prayer", "clean_altar", "clean_anloral", "embarass_myself",
}

M.default_blacklist = { "embarass_myself" }
M.default_communes = { "Eluned", "Kertigen", "Tamsine", "Truffenyi" }

-- Checked-in profile facts used until Configuration Studio projects them.
M.ported_profiles = {
  Tirax = {
    hometown="Shard", safe_room=2032019, guild="Cleric", circle=200,
    favor_god="Hodierna", supply_container="backpack",
    prayer_mat_container="backpack", water_holder="chalice",
    flint_lighter="blade", crafting_container="backpack",
    crafting_items_in_container={},
    prayer_mat="mat", use_prayer_mat=false, prayer_mat_room=nil,
    immortal_aspect=nil, communes=M.default_communes,
    whitelist=M.default_whitelist, blacklist=M.default_blacklist,
    supply_levels={}, threshold=33, tithe=false, pray_to_chadatru=false,
    known_spells={}, ignored_npcs={},
    carve_bead={ debug=false, primer=false, knife_adjective="carving" },
  },
}

local function copy(value)
  if type(value) ~= "table" then return value end
  local result = {}
  for key, child in pairs(value) do result[key] = copy(child) end
  return result
end

local function read_first(ids, skip)
  for _, id in ipairs(ids) do
    local value, why = dr.settings.get(id)
    local ignored = type(skip) == "function" and skip(value)
      or skip == true and type(value) == "string" and value == ""
    if value ~= nil then
      if not ignored then return value, true end
    elseif why ~= "unknown_setting" and why ~= "unavailable" then
      error("unable to read " .. id .. ": " .. tostring(why), 0)
    end
  end
  return nil, false
end

local function words(value)
  if type(value) == "table" then return copy(value) end
  if type(value) == "string" then return dr.activity_support.split(value) end
  return {}
end

local function override(config, key, ids, transform, skip_blank)
  local value, present = read_first(ids, skip_blank)
  if not present then return false end
  config[key] = transform and transform(value) or value
  return true
end

local function blank(value)
  return type(value) == "string" and value == ""
end

local function blank_or_zero(value)
  return blank(value) or tonumber(value) == 0
end

-- The spells this character knows, read from the game itself with one
-- ABILITY at every theurgy load (Brachius 2026-09-27: the engine's login
-- snapshot had Tirax NOT knowing Glythtide's Gift while the game's own
-- list had it, so Truffenyi went shopping for berries Shard does not
-- sell; the game's printed answer is the truth, read fresh, never a
-- cached copy). Chapter lines look like:
--   In the chapter entitled "Divine Intervention", you have notes on the
--   Aesrela Everild [ae], Resurrection [rezz], Glythtide's Gift [gg], and
--   Fire of Ushnish [fou] spells.
-- The read ends on the prompt after the list's first line (the whole
-- answer arrives as one chunk before that prompt); a character with no
-- magic answers one of the "no training" lines and knows nothing.
local ABILITY_START = "^You recall the spells you have learned"
  .. "|^You have no training in the magical arts"
  .. "|^You have yet to receive any training in the magical arts"
  .. "|^You have no desire to soil yourself with magical trickery"
local SPELL_LINE = "^(?:In the chapter entitled \"[^\"]+\", you have notes on the "
  .. "|You have temporarily memorized the "
  .. "|From your apprenticeship you remember practicing with the )(.*?) spells?\\.$"

-- Plain string work only (Lua patterns are disabled in the engine).
local function trim(text)
  local first, last = 1, #text
  while first <= last and string.sub(text, first, first) == " " do first = first + 1 end
  while last >= first and string.sub(text, last, last) == " " do last = last - 1 end
  return string.sub(text, first, last)
end

-- "Aesrela Everild [ae], Resurrection [rezz], Glythtide's Gift [gg], and
-- Fire of Ushnish [fou]" -> the four names without their [abbreviations].
local function split_spell_names(list)
  local names = {}
  local rest = list
  while rest ~= "" do
    local comma = string.find(rest, ",", 1, true)
    local conjunction = string.find(rest, " and ", 1, true)
    local cut, width = nil, 0
    if comma and (not conjunction or comma < conjunction) then
      cut, width = comma, 1
    elseif conjunction then
      cut, width = conjunction, 5
    end
    local piece = cut and string.sub(rest, 1, cut - 1) or rest
    rest = cut and string.sub(rest, cut + width) or ""
    local open = string.find(piece, "[", 1, true)
    if open then piece = string.sub(piece, 1, open - 1) end
    local name = trim(piece)
    if name ~= "" then names[#names + 1] = name end
  end
  return names
end

function M.read_known_spells()
  local known = {}
  local result = dr.commands.read("ability", ABILITY_START)
  for _, line in ipairs(result.lines or {}) do
    local captured = dr.captures(SPELL_LINE, tostring(line))
    if captured and captured[2] then
      for _, name in ipairs(split_spell_names(captured[2])) do
        known[name] = true
      end
    end
  end
  return known
end

function M.configuration()
  local character = dr.character()
  local profile = M.ported_profiles[character]
  local config = copy(profile or {})
  local projected = false

  projected = override(config, "hometown", {
    "activities.theurgy_hometown", "character.home_town",
    "character.hometown" }, nil, true) or projected
  override(config, "safe_room", { "safe_room" },
    nil, blank_or_zero)
  local live = dr.char_info and dr.char_info() or nil
  if type(live) ~= "table" or live.observed ~= true then
    return nil, "live character INFO is not observed"
  end
  config.guild = tostring(live.guild or "")
  config.circle = tonumber(live.circle) or 0
  -- One field per item (Brachius 2026-10-04): the same fields the hunt reads.
  override(config, "favor_god", { "favor_god" }, nil, blank)
  override(config, "supply_container", { "theurgy_supply_container" }, nil, blank)
  override(config, "prayer_mat_container", { "prayer_mat_container" }, nil, blank)
  override(config, "water_holder", { "water_holder" }, nil, blank)
  override(config, "flint_lighter", { "flint_lighter" }, nil, blank)
  override(config, "crafting_container", {
    "activities.crafting_container", "crafting_container" }, nil, blank)
  override(config, "crafting_items_in_container", {
    "activities.crafting_items_in_container", "crafting_items_in_container" }, words)
  override(config, "prayer_mat", { "prayer_mat" }, nil, blank)
  override(config, "use_prayer_mat", {
    "activities.theurgy_use_prayer_mat", "theurgy_use_prayer_mat" })
  override(config, "prayer_mat_room", {
    "activities.theurgy_prayer_mat_room", "theurgy_prayer_mat_room" },
    nil, blank_or_zero)
  override(config, "immortal_aspect", {
    "activities.immortal_aspect", "immortal_aspect" }, nil, blank)
  override(config, "communes", { "activities.theurgy_communes", "communes" }, words)
  override(config, "whitelist", {
    "activities.theurgy_whitelist", "theurgy_whitelist" }, words)
  override(config, "blacklist", {
    "activities.theurgy_blacklist", "theurgy_blacklist" }, words)
  override(config, "supply_levels", {
    "activities.theurgy_supply_levels", "theurgy_supply_levels" })
  override(config, "threshold", {
    "activities.theurgy_exp_threshold", "theurgy_exp_threshold" })
  override(config, "tithe", { "activities.tithe", "tithe" })
  override(config, "tithe_almsbox", {
    "activities.tithe_almsbox", "tithe_almsbox" }, nil, blank)
  override(config, "pray_to_chadatru", {
    "activities.pray_to_chadatru", "pray_to_chadatru" })
  override(config, "ignored_npcs", { "ignored_npcs" }, words)
  override(config, "bankbot_enabled", { "activities.bankbot_enabled" })
  override(config, "bankbot_name", { "activities.bankbot_name" })
  override(config, "bankbot_room", { "activities.bankbot_room_id" })
  config.carve_bead = type(config.carve_bead) == "table"
    and config.carve_bead or { debug=false, primer=false, knife_adjective="carving" }
  override(config.carve_bead, "debug", { "activities.carve_bead_debug" })
  override(config.carve_bead, "primer", { "activities.carve_bead_primer" })
  override(config.carve_bead, "knife_adjective", {
    "activities.carve_bead_knife_adjective" })
  config.known_spells = M.read_known_spells()

  local forced_town = read_first({
    "activities.fang_cove_override_town", "fang_cove_override_town" }, true)
  if forced_town ~= nil and forced_town ~= "" then config.hometown = forced_town end
  if not profile and not projected then return nil, "not_configured" end

  config.hometown = tostring(config.hometown or "")
  if config.hometown == "" then return nil, "not_configured" end
  config.safe_room = tonumber(config.safe_room) or 0
  config.circle = tonumber(config.circle) or 0
  config.guild = tostring(config.guild or "")
  config.favor_god = config.favor_god and tostring(config.favor_god) or nil
  config.supply_container = tostring(config.supply_container or "backpack")
  config.prayer_mat_container = tostring(config.prayer_mat_container
    or config.supply_container)
  config.water_holder = tostring(config.water_holder or "")
  config.flint_lighter = tostring(config.flint_lighter or "")
  config.crafting_container = tostring(config.crafting_container or "backpack")
  config.crafting_items_in_container = words(config.crafting_items_in_container)
  config.prayer_mat = config.use_prayer_mat == true
    and tostring(config.prayer_mat or "mat") or nil
  config.communes = words(config.communes or M.default_communes)
  config.whitelist = words(config.whitelist or M.default_whitelist)
  config.blacklist = words(config.blacklist or M.default_blacklist)
  config.supply_levels = type(config.supply_levels) == "table"
    and config.supply_levels or {}
  config.threshold = tonumber(config.threshold) or 33
  config.known_spells = type(config.known_spells) == "table"
    and config.known_spells or {}
  config.ignored_npcs = words(config.ignored_npcs)
  config.bankbot_enabled = config.bankbot_enabled == true
  config.bankbot_name = tostring(config.bankbot_name or "")
  config.bankbot_room = tonumber(config.bankbot_room) or 0
  config.town = M.towns[config.hometown]
  if not config.town then return nil, "unsupported_hometown" end
  return config
end

function M.knows(config, spell)
  return config.known_spells[spell] == true
end

function M.contains(values, wanted)
  for _, value in ipairs(values or {}) do
    if tostring(value) == wanted then return true end
  end
  return false
end

return M
