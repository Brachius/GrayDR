-- dr.services -- one authority for local town services and gem-shop types.
-- Room ids are native GrayDR room keys.  Scripts ask this resolver instead
-- of embedding a hometown table or independently choosing nearby shops.

dr.services = dr.services or {}
local services = dr.services

local TOWNS = {
  Crossing = {
    currency="kronars", currency_label="Kronars", currency_suffix="kron",
    anchor=19104, bank=19104,
    locksmith=15003, locksmith_npc="Ragge",
    normal_gemshop=19302, normal_gemshop_npcs={ "appraiser" },
    pawnshop=13023, pawnshop_npc="Cormyn", thief_bin=501202,
    default_lockpick="ordinary",
    lockpick_costs={ ordinary=125, stout=250, slim=500 },
  },
  Riverhaven = {
    currency="lirums", currency_label="Lirums", currency_suffix="lir",
    anchor=1019141, bank=1019141,
    locksmith=1017470, locksmith_npc="Ss'Thran",
    normal_gemshop=1017450, normal_gemshop_npcs={ "Anthelorm" },
    pawnshop=1017425, pawnshop_npc="Ioun",
    default_lockpick="ordinary",
    lockpick_costs={ ordinary=100, stout=200, slim=400 },
  },
  Shard = {
    currency="dokoras", currency_label="Dokoras", currency_suffix="dok",
    anchor=2014101, bank=2014101,
    locksmith=2014036, locksmith_npc="Kilam",
    normal_gemshop=2014051, normal_gemshop_npcs={ "Fatimi", "Veilex" },
    pawnshop=2014040, pawnshop_npc="Aelik", thief_bin=2017413,
    default_lockpick="stout iron", lockpick_costs={
      ["stout iron"]=270, bronze=451, ["slim ivory"]=1443,
      ["slim copper"]=2706, ["quality copper"]=10824,
      ["slim diamondique"]=27060,
    },
  },
  ["Muspar'i"] = {
    currency="lirums", currency_label="Lirums", currency_suffix="lir",
    anchor=1042207, bank=1042207,
    locksmith=1041901, locksmith_npc="Hekipe",
    normal_gemshop=1041308, normal_gemshop_npcs={ "Mhasulri" },
    thief_bin=1044003,
    default_lockpick="pale beige ordinary", lockpick_costs={
      ["sand-hued stout"]=200, ["spiraling ivory"]=700,
      ["gold-spotted soapstone"]=3200, ["rose-etched bronze"]=600,
      ["pale beige ordinary"]=100, ["earth-toned slim"]=400,
    },
  },
  ["Ain Ghazal"] = {
    currency="dokoras", currency_label="Dokoras", currency_suffix="dok",
    anchor=4122405, bank=4122405,
    locksmith=4122201, locksmith_npc="Sephina",
    default_lockpick="ordinary metal", lockpick_costs={
      ["ordinary metal"]=157, ["stout azure"]=248,
      ["shimmering diamondique"]=13530, ["night-black"]=157,
    },
  },
  Hibarnhvidar = {
    currency="dokoras", currency_label="Dokoras", currency_suffix="dok",
    anchor=4003113, bank=4003113,
    locksmith=4122201, locksmith_npc="Sephina",
    normal_gemshop=4005040, normal_gemshop_npcs={ "Rasiya" },
    pawnshop=4012070, pawnshop_npc="Relf", thief_bin=4005061,
    default_lockpick="ordinary metal", lockpick_costs={
      ["ordinary metal"]=157, ["stout azure"]=248,
      ["shimmering diamondique"]=13530, ["night-black"]=157,
    },
  },
  Ratha = {
    currency="lirums", currency_label="Lirums", currency_suffix="lir",
    anchor=3011502, bank=3011502,
    locksmith=3021030,
    normal_gemshop=3011010, normal_gemshop_npcs={ "Magpie" },
    pawnshop=3011030, pawnshop_npc="Paedraig", thief_bin=3021324,
  },
  Aesry = {
    currency="lirums", currency_label="Lirums", currency_suffix="lir",
    anchor=3102012, bank=3102012,
    normal_gemshop=3103061, normal_gemshop_npcs={ "woman" },
    pawnshop=3103065, pawnshop_npc="Ishh",
  },
  ["Mer'Kresh"] = {
    currency="lirums", currency_label="Lirums", currency_suffix="lir",
    anchor=3077132, bank=3077132,
    pawnshop=3076103, pawnshop_npc="Oweede",
  },
  Therenborough = {
    currency="lirums", currency_label="Lirums", currency_suffix="lir",
    anchor=1028111, bank=1028111,
    normal_gemshop=1028105, normal_gemshop_npcs={ "Gruk" },
    pawnshop=1028104, pawnshop_npc="Dorsot",
  },
  ["Rossman's Landing"] = {
    currency="lirums", currency_label="Lirums", currency_suffix="lir",
    anchor=1060282, bank=1060282,
    normal_gemshop=1060281, normal_gemshop_npcs={ "Barberry" },
  },
  ["Fang Cove"] = {
    currency="dokoras", currency_label="Dokoras", currency_suffix="dok",
    anchor=9798121, bank=9798121,
    normal_gemshop=9798115,
    normal_gemshop_npcs={ "Wickett", "attendant", "gemsmith" },
  },
  ["Raven's Point"] = {
    currency="dokoras", currency_label="Dokoras", currency_suffix="dok",
    anchor=4402401, bank=4402401,
    normal_gemshop=4402312, normal_gemshop_npcs={ "Gimsta" },
  },
  ["Hara'jaal"] = {
    currency="lirums", currency_label="Lirums", currency_suffix="lir",
    anchor=3156025, bank=3156025,
    normal_gemshop=3156051, normal_gemshop_npcs={ "Sohrac" },
    pawnshop=3156041, pawnshop_npc="Dumi",
  },
}

local FINANCED_GEMSHOPS = {
  { town="Blackthorn Canyon", room=2110046, npc="Mhar" },
  { town="Throne City", room=1153020, npc="appraiser" },
  { town="Zaldi Taipa", room=2117036, npc="Kurtz" },
  { town="Rossman's Landing", room=1060281, npc="Barberry" },
  { town="Ilaya Taipa", room=471302, npc="appraiser" },
  { town="M'Riss", room=3093066, npc="Zhendil" },
}

local function copy(record)
  local result = {}
  for key, value in pairs(record or {}) do result[key] = value end
  return result
end

local function named(name)
  local wanted = string.lower(tostring(name or ""))
  if wanted == "" then return nil end
  for town, record in pairs(TOWNS) do
    if string.lower(town) == wanted then
      local result = copy(record); result.town = town; return result
    end
  end
  return nil
end

local function usable(record, required)
  for _, field in ipairs(required or {}) do
    if record[field] == nil then return false end
  end
  return true
end

local function nearest(records, room_field)
  local here = tonumber((dr.field("room") or {}).number)
  if not here then return nil, "current GrayDR room is not observed" end
  local best, best_cost
  for _, candidate in ipairs(records) do
    local destination = tonumber(candidate[room_field])
    if destination then
      local route = dr.travel.route({ from=here, to=destination })
      if type(route) == "table" and route.ok then
        local cost = tonumber(route.total_cost_ms) or math.huge
        if not best or cost < best_cost
            or (cost == best_cost and destination < best[room_field]) then
          best, best_cost = candidate, cost
        end
      end
    end
  end
  if not best then return nil, "no required service area is reachable from room " .. here end
  local result = copy(best)
  result.route_cost_ms = best_cost
  return result
end

function services.town(name)
  local result = named(name)
  if not result then return nil, "unknown service town '" .. tostring(name) .. "'" end
  return result
end

function services.current(options)
  options = options or {}
  local required = options.required or {}
  if tostring(options.town or "") ~= "" then
    local result, why = services.town(options.town)
    if not result then return nil, why end
    if not usable(result, required) then
      return nil, result.town .. " lacks a required local service"
    end
    return result
  end
  local candidates = {}
  for town, record in pairs(TOWNS) do
    if usable(record, required) then
      local candidate = copy(record)
      candidate.town = town
      candidates[#candidates + 1] = candidate
    end
  end
  table.sort(candidates, function(left, right) return left.town < right.town end)
  return nearest(candidates, "anchor")
end

function services.financed_gemshop()
  return nearest(FINANCED_GEMSHOPS, "room")
end

-- The town whose `field` room (pawnshop, thief_bin, ...) is the closest walk
-- from here, by that room itself, not by the town.
function services.closest(field)
  local candidates = {}
  for town, record in pairs(TOWNS) do
    if record[field] ~= nil then
      local candidate = copy(record)
      candidate.town = town
      candidates[#candidates + 1] = candidate
    end
  end
  table.sort(candidates, function(left, right) return left.town < right.town end)
  return nearest(candidates, field)
end

-- The closest of a list of room numbers.
function services.closest_room(rooms)
  local candidates = {}
  for _, room in ipairs(rooms or {}) do candidates[#candidates + 1] = { room=room } end
  local best, why = nearest(candidates, "room")
  if not best then return nil, why end
  return best.room
end

-- Gem pouches by shop (user 2026-09-13). The normal gem shop sells the
-- plain colors; the financed shop (Kurtz and company) sells the fancy
-- ones. "plain" is bought as "linen pouch" but is "plain pouch" once
-- owned, so the ask word differs from the adjective. Keyed by lowercase
-- adjective; value = { shop = "normal"|"financed", ask = word }.
local POUCH_SHOPS = {}
for _, adjective in ipairs({ "black", "blue", "dark", "fuzzy", "green",
                             "indigo", "purple", "red", "soft", "suede" }) do
  POUCH_SHOPS[adjective] = { shop = "normal", ask = adjective }
end
for _, adjective in ipairs({ "burlap", "canvas", "dotted", "oxhide",
                             "paisley", "patchwork", "plaid", "striped",
                             "wool", "yak-hair" }) do
  POUCH_SHOPS[adjective] = { shop = "financed", ask = adjective }
end
POUCH_SHOPS["plain"] = { shop = "financed", ask = "linen" }

-- Which shop sells a pouch of this adjective, and the word to ask for.
-- nil for an adjective neither shop sells.
function services.pouch_shop(adjective)
  local entry = POUCH_SHOPS[string.lower(tostring(adjective or ""))]
  if not entry then return nil end
  return { shop = entry.shop, ask = entry.ask }
end

-- Resolve the room and clerk(s) that sell this pouch: the current/named
-- town's normal gem shop, or the nearest financed gem shop. Returns
-- { shop, ask, room, npc, npcs } or nil, reason.
function services.pouch_shop_for(adjective, options)
  local entry = services.pouch_shop(adjective)
  if not entry then
    return nil, "no gem shop sells a '" .. tostring(adjective) .. "' pouch"
  end
  local resolved, why
  if entry.shop == "normal" then
    resolved, why = services.normal_gemshop(options)
  else
    resolved, why = services.financed_gemshop()
  end
  if not resolved then return nil, why end
  return {
    shop = entry.shop, ask = entry.ask, room = resolved.room,
    npc = resolved.npc, npcs = resolved.npcs or { resolved.npc },
  }
end

function services.normal_gemshop(options)
  options = options or {}
  local town, why = services.current({
    town=options.town, required={ "normal_gemshop", "normal_gemshop_npcs" },
  })
  if not town then return nil, why end
  return {
    town=town.town, room=town.normal_gemshop,
    npc=town.normal_gemshop_npcs[1], npcs=town.normal_gemshop_npcs,
  }
end

function services.catalog()
  return TOWNS
end
