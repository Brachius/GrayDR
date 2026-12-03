-- favor -- complete native port of favor.lic. Lich map ids are converted
-- offline to stable DragonRealms room UIDs; primer purchases retain the
-- catalog-number command used by favor.lic.

local support = dr.activity_support
local equipment = dr.equipment
local context = ... or {}
local args = support.argv(context)
local immortal = args[1]
local theurgy_data = assert(loadfile(dr.paths.scripts
  .. "/activities/theurgy-data.lua", "t"))()
local ASPECTS = {
  Everild="boar", Kertigen="raven", Damaris="panther", Tamsine="cat",
  Meraud="wolf", Truffenyi="ox", Glythtide="ram", Chadatru="lion",
  Faenella="wren", Hodierna="unicorn", Eluned="dolphin", ["Hav'roth"]="cobra",
  ["Urrem'tier"]="scorpion", Aldauth="vulture", Botolf="goshawk", Idon="heron",
  Harawep="spider", ["Be'ort"]="coyote", Drogor="shark", Ushnish="viper",
  Huldah="weasel", Trothfang="centaur", Dergati="shrike",
  Kerenhappuch="shrew", Asketi="adder", Zachriedek="raccoon",
  Eylhaar="jackal", Rutilor="mongoose", Murrula="phoenix", Albreda="dove",
  Saemaus="donkey", Lemicus="albatross", ["Peri'el"]="kingsnake",
  Alamhif="magpie", Kuniyo="wolverine", Phelim="nightingale", Firulf="owl",
  Berengaria="cow", Divyaush="welkin",
}
local PRIMERS = {
  raven=101, unicorn=102, wolf=103, panther=104, boar=105, ox=106,
  cobra=107, dolphin=108, ram=109, cat=110, wren=111, lion=112,
  scorpion=113, welkin=201, cow=202, owl=203, nightingale=204,
  wolverine=205, magpie=206, kingsnake=207, albatross=208, donkey=209,
  dove=210, phoenix=211, mongoose=212, jackal=213, raccoon=301,
  adder=302, shrew=303, shrike=304, centaur=305, weasel=306, viper=307,
  shark=308, coyote=309, spider=310, heron=311, goshawk=312, vulture=313,
}
local FAVOR_TOWNS = {
  Crossing={ puzzle=410010, water={754016,"basin"}, npc="shaman", altars={
    Divyaush={751006,"iron"}, Zachriedek={751006,"rusty"}, Kertigen={751008,""},
    Asketi={751012,"heavy"}, Berengaria={751012,"sandstone"}, Hodierna={751014,"marble"},
    Firulf={751018,"marble"}, Kerenhappuch={751018,"lacquered"}, Meraud={751020,"black"},
    Phelim={751026,"marble"}, Dergati={751026,"alabaster"}, Damaris={751028,"black"},
    Trothfang={751032,"iron"}, Kuniyo={751032,"walnut"}, Everild={751034,"everild"},
    Alamhif={751038,"marble"}, Huldah={751038,"mistwood"}, Truffenyi={751040,"granite"},
    Ushnish={751046,"basalt"}, ["Peri'el"]={751046,"sandalwood"},
    ["Hav'roth"]={751048,"silver"}, Drogor={751052,"crude"},
    Lemicus={751052,"driftwood"}, Eluned={751054,"coral"}, ["Be'ort"]={751058,"metal"},
    Saemaus={751058,"small"}, Glythtide={751060,"grapevine"}, Albreda={751064,"modest"},
    Harawep={751064,"bloodwood"}, Tamsine={751066,"carved"}, Idon={751072,"marble"},
    Murrula={751072,"ash"}, Faenella={751074,""}, Rutilor={751078,"granite"},
    Botolf={751078,"basalt"}, Chadatru={751080,"jade"}, Aldauth={751084,"ironwood"},
    Eylhaar={751084,"lacewood"}, ["Urrem'tier"]={751086,"onyx"},
  }},
  Riverhaven={ puzzle=1440004, water={754016,"basin"}, npc="shaman", altars={
    Divyaush={1018008,"marble"}, Drogor={1012035,"bloodstained"},
    Aldauth={1265100,"tongue"}, Eylhaar={1265107,"obsidian"},
  }},
  ["Rossman's Landing"]={ altars={
    Berengaria={1060250,"cloth-covered"}, Kertigen={1060445,"cloth-covered"},
    Zachriedek={1060445,"Zachriedek"}, Divyaush={1060445,"Divyaush"},
  }},
  Therenborough={ puzzle=1440004, altars={
    Zachriedek={1401111,"crude"}, Kuniyo={1430014,"stone"}, Firulf={1027031,"stone"},
    Chadatru={1023206,"ash"}, Dergati={1232019,"stone"},
  }},
  ["Muspar'i"]={ puzzle=1440004, altars={
    Idon={1285010,"slab"}, ["Be'ort"]={1042085,"quartz"},
    ["Hav'roth"]={1042126,"golden"}, Ushnish={1040103,"construct"},
  }},
  ["Throne City"]={ altars={ Hodierna={1253131,"pearl-white"} } },
  Ratha={ water={3021545,"basin"}, altars={
    Asketi={3021513,"simple"}, Berengaria={3021512,"alabaster"},
    Chadatru={3021614,"white"}, Damaris={3021594,""}, Eluned={3021554,"turquoise"},
    Everild={3021576,"stone"}, Glythtide={3021604,"oak"}, Hodierna={3021511,"marble"},
    Kertigen={3021644,"chrysocolla"}, Phelim={3021525,"marble"},
    ["Urrem'tier"]={3021537,"dark"},
  }},
  Shard={ puzzle=2022009, water={2012106,"fountain"}, npc="theurgist", altars={
    Kuniyo={2102048,"wood"}, Trothfang={2102048,"bone"}, Everild={2102048,"basalt"},
    Kerenhappuch={2107165,"pine"}, Phelim={2220005,""},
    Hodierna={2040063,"rosewood"}, Chadatru={2110111,"ironwood"},
  }},
  ["Boar Clan"]={ puzzle=2022009, water={2012106,"fountain"}, npc="monk", altars={
    Kertigen={4013051,"white"}, Divyaush={4013045,"stone"},
    Zachriedek={4013046,"stone"}, Everild={4041025,"peregan"},
    Murrula={4011106,"altar"}, Alamhif={4121200,"altar"},
  }},
  Hibarnhvidar={ puzzle=2022009, water={2012106,"fountain"}, npc="monk", altars={
    Kertigen={4013051,"white"}, Divyaush={4013045,"stone"},
    Zachriedek={4013046,"stone"}, Everild={4041025,"peregan"},
    Murrula={4011106,"altar"}, Alamhif={4121200,"altar"},
  }},
}

local NPC_SEARCH = {
  shaman={51104,51105,51115,51117,51108,51106,51107,51109,51111,51114,
          52101,51113,51112,51110,52701},
  theurgist={2014015,2010200,2010659,2010658,2010657,2010656,2010655,
    2010110,2010654,2010653,2010652,2010651,2010650,2010300,2010604,
    2010603,2010602,2010601,2010600,2010001,2010002,2010003,2010004,
    2010005,2010006,2010007,2010008,2010009,2010010,2010501,2010500,
    2010309,2010308,2010307,2010305,2010304,2010303,2010302,2010301,
    2010507,2010506,2010100,2010101,2010102,2010103,2010104,2010105,
    2010106,2010107,2010108,2010109,2010350,2010351,2010352,2010353,
    2010355,2010505,2010504,2010209,2010208,2010207,2010206,2010205,
    2010204,2010203,2010202,2010201,2010155,2010154,2010153,2010152,
    2010151,2010150,2010055,2010054,2010053,2010052,2010051,2010050,
    2010607,2010606,2010605,2010608,2010609,2010502,2010503,2010255,
    2010254,2010253,2010252,2010251,2010250,2010673,2010672,2010671,
    2010670},
  monk={4218001,4218002,4218003,4218004,4218005,4218006,4218007,4218008,
        4218009,4218010,4218011,4218012,4218013,4218014,4218015,4218016},
}

local function title_case(value)
  value = tostring(value or "")
  if value == "" then return value end
  return string.upper(string.sub(value, 1, 1)) .. string.lower(string.sub(value, 2))
end

local function nonblank_setting(names, fallback)
  for _, name in ipairs(names) do
    local value = support.setting(name, nil)
    if value ~= nil and tostring(value) ~= "" then return tostring(value) end
  end
  return fallback
end

local ported = theurgy_data.ported_profiles[dr.character()] or {}
-- A caller may name the town (autofavor's "crossing"/"shard" word,
-- 2026-09-30); otherwise the settings decide as before.
local hometown = tostring(context.hometown or "")
if hometown == "" then
  hometown = nonblank_setting({
    "activities.favor_town", "favor_town",
    "activities.fang_cove_override_town", "fang_cove_override_town",
    "character.home_town", "character.hometown",
  }, tostring(ported.hometown or ""))
end
local town = FAVOR_TOWNS[hometown]
if not town then
  return { ok=false, status="failed",
    error="No favor data is available for hometown '" .. hometown .. "'" }
end
if context.audit_only == true then
  local altar_count = 0
  for _ in pairs(town.altars or {}) do altar_count = altar_count + 1 end
  return { ok=true, status="audit", hometown=hometown,
           altar_count=altar_count, puzzle=town.puzzle,
           water=town.water and town.water[1] or nil, npc=town.npc }
end

local function get_water(holder)
  if not town.water then
    error("No holy-water source is configured for " .. hometown, 0)
  end
  support.walk(town.water[1], "the " .. hometown .. " holy-water source")
  local got = support.command("get my " .. holder,
    { "(?i)^You get|already holding", "(?i)What were" })
  if got.reason ~= "match" or got.pattern_index ~= 1 then error("Could not get " .. holder, 0) end
  for _ = 1, 3 do
    local filled = support.command("fill " .. holder .. " with water from " .. town.water[2],
      { "(?i)^You fill", "(?i)There is no more room" })
    if filled.reason ~= "match" then error("Could not fill " .. holder, 0) end
  end
end

local function npc_here(name)
  for _, npc in ipairs(((dr.field("room") or {}).npc_roster) or {}) do
    local text = tostring(npc.display_name or npc.noun or "")
    if dr.match("(?i)(?:^|[^A-Za-z'-])" .. name
        .. "(?:$|[^A-Za-z'-])", text) then return true end
  end
  return false
end

local function find_primer_npc(name)
  if npc_here(name) then return end
  local rooms = NPC_SEARCH[name] or {}
  local current = tonumber(((dr.field("room") or {}).number))
  local start = 1
  for index, room in ipairs(rooms) do
    if room == current then start = index break end
  end
  for offset = 0, #rooms - 1 do
    local room = rooms[((start + offset - 1) % #rooms) + 1]
    support.walk(room, "searching for the " .. name)
    if npc_here(name) then return end
  end
  error("Failed to find the primer " .. name, 0)
end

local function clean_altar(altar, holder, room)
  while true do
    local result = support.command("clean " .. altar .. " altar with water in " .. holder, {
      "(?i)^But the altar is perfectly clean", "(?i)^You finish your job",
      "(?i)^You begin to wash|^You diligently work", "(?i)^Wash the altar with what",
      "(?i)altar does not look any cleaner",
    })
    if result.reason ~= "match" then error("Could not clean altar", 0) end
    if result.pattern_index == 1 or result.pattern_index == 2 then return end
    if result.pattern_index == 3 then
      local done = dr.wait_regex("(?i)You finish your job|altar does not look any cleaner", {
        scope = "line", timeout_ms = 0, complete_on_prompt = false })
      if done.reason == "match"
          and dr.match("(?i)You finish your job", tostring(done.match or "")) then return end
    elseif result.pattern_index == 4 then
      get_water(holder)
      support.walk(room, "the favor altar")
    end
  end
end

local function altar_favor(name)
  name = title_case(name)
  local altar = town.altars and town.altars[name]
  local aspect = ASPECTS[name]
  if not altar or not aspect then
    local valid = {}
    for god in pairs(town.altars or {}) do valid[#valid + 1] = god end
    table.sort(valid)
    error("No usable " .. name .. " altar in " .. hometown .. ". Valid Immortals: "
      .. table.concat(valid, ", "), 0)
  end
  local holder = nonblank_setting({ "water_holder" },
                                  tostring(ported.water_holder or ""))
  if holder == "" then error("water_holder must be configured for altar favors", 0) end
  support.empty_hands()
  local primer_number = PRIMERS[aspect]
  local price = primer_number > 300 and 750 or (primer_number > 200 and 500 or 250)
  local money_town = theurgy_data.towns[hometown]
  if not money_town or not money_town.bank then
    error("No bank/currency data is configured for " .. hometown, 0)
  end
  dr.money.ensure_copper_on_hand(price, money_town.bank, money_town.currency)
  if not dr.inventory_contains(aspect .. " primer") then
    if not town.npc then
      error("No primer seller is configured for " .. hometown, 0)
    end
    find_primer_npc(town.npc)
    local primer_name = aspect .. " primer"
    local bought = support.command("order " .. primer_number .. " from " .. town.npc, {
      "(?i)You decide to purchase",
      "(?i)not enough|cannot afford|need more coin",
      "(?i)everything I sell listed right here|order it by its full name",
      "(?i)I (?:do not|don't) (?:sell|carry)|What were you referring to|I could not find",
    })
    if bought.reason ~= "match" or bought.pattern_index ~= 1 then
      error("Could not purchase the " .. primer_name .. ": "
        .. tostring(bought.match or bought.reason), 0)
    end
    support.empty_hands()
  end
  -- Lich preserves already-prepared holy water and only visits the fountain
  -- when the configured holder does not actually contain it.
  if not equipment.drci_inside("holy water", holder) then get_water(holder) end
  support.walk(altar[1], "the " .. name .. " favor altar")
  clean_altar(altar[2], holder, altar[1])
  support.empty_hands()
  local got = support.command("get my " .. aspect .. " primer",
    { "(?i)^You get", "(?i)What were" })
  if got.reason ~= "match" or got.pattern_index ~= 1 then error("Somehow you lost your primer", 0) end
  local adjective = altar[2] ~= "" and altar[2] .. " " or ""
  -- The primer and earned orb sit on a public altar mid-ritual; a
  -- graceful kill must not land between placing the primer and taking
  -- the orb, or both are abandoned where anyone can take them.
  support.suppress_graceful_checkpoint(true)
  local ritual_ok, ritual_error = pcall(function()
    support.expect("put my " .. aspect .. " primer on " .. adjective .. "altar",
      { "(?i)You reverently" }, "placing primer")
    support.expect("pray", { "(?i)You begin" }, "favor prayer")
    local contentment = dr.wait_regex("(?i)An overwhelming sense of contentment", {
      scope = "line", timeout_ms = 0, complete_on_prompt = false })
    if contentment.reason ~= "match" then error("Favor prayer never completed", 0) end
    support.expect("get orb from " .. adjective .. "altar", { "(?i)^You get" }, "taking favor orb")
  end)
  support.suppress_graceful_checkpoint(false)
  if not ritual_ok then error(ritual_error, 0) end
  support.fix_standing()
  support.empty_hands()
  return { ok = true, status = "altar_favor", immortal = name }
end

local do_puzzle
local function leave_room()
  dr.wait_ms(1000)
  local stair = support.command("go stair", {
    "(?i)more than eager to step into the inviting world",
    "(?i)braziers on either side suddenly flare greatly",
  })
  if stair.reason == "match" and stair.pattern_index == 1 then
    local door = support.command("go door", {
      "(?i)engulfed in a flash of light|difficult to go through the door",
      "(?i)A soft voice echoes in your mind|You feel giddy all over",
    })
    if door.reason == "match" and door.pattern_index == 1 then do_puzzle() end
  elseif stair.reason == "match" and stair.pattern_index == 2 then do_puzzle() end
end

local function window()
  while true do
    local result = support.command("open window", {
      "(?i)thickness of the paint|Shaking the frame of the glass once more",
      "(?i)^That is already open|slides open with jerking movements",
    })
    if result.reason ~= "match" then error("Could not open favor-puzzle window", 0) end
    if result.pattern_index == 1 then dr.wait_roundtime(); dr.wait_ms(1000)
    else
      support.command("go window", {
        "(?i)cannot go through a closed window", "(?i)hoist yourself off the floor",
      })
      do_puzzle()
      return
    end
  end
end

local function vase()
  support.expect("pick flowers", { "(?i)carefully pick some of the lovely blossoms" }, "picking flowers")
  dr.wait_ms(1000)
  support.expect("go tree", { "(?i)Having filled the vase with flowers" }, "filling vase")
  do_puzzle()
end

do_puzzle = function()
  dr.wait_ms(1000)
  local result = support.command("look", {
    "(?i)water jug on it", "(?i)some tinders, several candles",
    "(?i)a small sponge", "(?i)A table sits against one wall, directly opposite an ancient window",
    "(?i)vase on top of the altar", "(?i)The view atop the raised dais is impressive",
    "(?i)You cannot go through a closed window",
  })
  if result.reason ~= "match" then error("Unknown favor-puzzle room", 0) end
  if result.pattern_index == 1 then
    support.expect("fill font with jug",
      { "(?i)pour out the water .* until the basin is filled" }, "filling font")
    leave_room()
  elseif result.pattern_index == 2 then
    support.expect("light candle with tinders",
      { "(?i)set it on fire .* light the candles" }, "lighting candles")
    leave_room()
  elseif result.pattern_index == 3 then
    support.expect("clean altar with sponge",
      { "(?i)removed all the soot" }, "cleaning puzzle altar")
    leave_room()
  elseif result.pattern_index == 4 or result.pattern_index == 7 then window()
  elseif result.pattern_index == 5 then vase() end
end

local function puzzle_favor()
  support.empty_hands()
  if not town.puzzle then
    error("No favor puzzle is configured for " .. hometown, 0)
  end
  support.walk(town.puzzle, "the " .. hometown .. " favor puzzle")
  while true do
    local result = support.command("pray", {
      "(?i)^You feel a sense of peace settle over you|^You close your eyes and pray|^As you continue to pray",
      "(?i)^The gods ignore the pleas of your decaying spirit",
      "(?i)if you have come seeking the favor of your god, declare that name now",
    })
    if result.reason ~= "match" then error("Favor prayer failed", 0) end
    if result.pattern_index == 2 then
      error("The gods ignore the pleas of your decaying spirit", 0)
    end
    if result.pattern_index == 3 then break end
  end
  local god = nonblank_setting({ "favor_god" },
                               tostring(ported.favor_god or ""))
  if god == "" then error("favor_god is not configured", 0) end
  local said = support.command("say " .. god, {
    "(?i)unknown god with the name", "(?i)rise and seek your favor",
  })
  if said.reason ~= "match" then error("Favor god declaration failed", 0) end
  if said.pattern_index == 1 then
    error("Only neutral aspects can be used with favor puzzles", 0)
  end
  support.fix_standing()
  -- Registry send (data/command-messages.yaml `get`): "You get" carries
  -- on; "What were you referring to?" and every other refusal is a FATAL
  -- stop here, never a walk to the arch with empty hands (Brachius 2026-09-27).
  local orb = dr.command("get " .. god .. " orb from altar")
  if orb.kind == "failure" then
    error("FATAL: could not take the " .. god .. " orb from the altar: "
          .. tostring((orb.lines or {})[#(orb.lines or {})] or orb.kind), 0)
  end
  -- Not anchored: the game glued the room's item list onto the arrival
  -- ("...a granite altar.You step through the granite arch..."), Jang
  -- 2026-09-30.
  support.expect("go arch", { "(?i)You step through" }, "entering favor puzzle")
  -- Inside the temple puzzle rooms there is no path the safe-room walk
  -- can use; a graceful kill waits until the puzzle chain is done.
  support.suppress_graceful_checkpoint(true)
  local puzzle_ok, puzzle_error = pcall(do_puzzle)
  support.suppress_graceful_checkpoint(false)
  if not puzzle_ok then error(puzzle_error, 0) end
  return { ok = true, status = "puzzle_favor" }
end

local ok, outcome = pcall(function()
  if immortal and immortal ~= "" then return altar_favor(immortal) end
  return puzzle_favor()
end)
if ok then return outcome end
-- A graceful kill must reach the coordinator as a graceful stop, not a
-- spurious step failure.
if support.graceful_stop_error(outcome) then error(outcome, 0) end
return { ok = false, status = "failed", error = tostring(outcome) }
