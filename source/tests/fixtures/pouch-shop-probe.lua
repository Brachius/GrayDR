-- Test shim (2026-10-14): scripts read dr.field("room") etc.; when this
-- probe fakes dr.state, dr.field answers from the fake.
do
  local native_state, native_field = dr.state, dr.field
  dr.field = function(path)
    if dr.state == native_state then return native_field(path) end
    local value, rest = dr.state(), tostring(path)
    while value ~= nil and rest ~= "" do
      if type(value) ~= "table" then return nil end
      local dot = string.find(rest, ".", 1, true)
      local key = dot and string.sub(rest, 1, dot - 1) or rest
      rest = dot and string.sub(rest, dot + 1) or ""
      value = value[key]
    end
    return value
  end
end
-- Gem pouch colors decide the shop (user 2026-09-13): the normal gem shop
-- sells the plain colors, the financed shop the fancy ones, and "plain" is
-- bought as "linen".
local services = dr.services
assert(type(services.pouch_shop) == "function")
assert(type(services.pouch_shop_for) == "function")

local function shop(adjective)
  local entry = services.pouch_shop(adjective)
  return entry and (entry.shop .. ":" .. entry.ask) or "none"
end

assert(shop("black") == "normal:black", shop("black"))
assert(shop("Suede") == "normal:suede", "case-insensitive: " .. shop("Suede"))
assert(shop("yak-hair") == "financed:yak-hair", shop("yak-hair"))
assert(shop("oxhide") == "financed:oxhide", shop("oxhide"))
assert(shop("plain") == "financed:linen", "plain is asked for as linen: " .. shop("plain"))
assert(shop("linen") == "none", "linen is the ask word, not an adjective")
assert(shop("gem") == "none")
assert(shop("") == "none")

-- Resolution: the normal shop comes from the named town, the financed
-- shop from the nearest catalog entry (travel stubbed to a fixed cost).
dr.travel = dr.travel or {}
dr.travel.route = function(options)
  return { ok = true, total_cost_ms = (options.to == 2117036) and 10 or 1000 }
end
dr.state = function() return { room = { number = 2117000 } } end

local financed, why = services.pouch_shop_for("yak-hair")
assert(financed, tostring(why))
assert(financed.shop == "financed" and financed.npc == "Kurtz"
       and financed.room == 2117036 and financed.ask == "yak-hair",
       tostring(financed.npc) .. " " .. tostring(financed.room))
local plain = services.pouch_shop_for("plain")
assert(plain and plain.ask == "linen" and plain.npc == "Kurtz")

local normal, normal_why = services.pouch_shop_for("black", { town = "Crossing" })
assert(normal, tostring(normal_why))
assert(normal.shop == "normal" and normal.ask == "black"
       and type(normal.npcs) == "table" and #normal.npcs >= 1
       and tonumber(normal.room) ~= nil, tostring(normal.room))

local unknown, unknown_why = services.pouch_shop_for("velvet")
assert(unknown == nil and string.find(unknown_why, "velvet", 1, true),
       tostring(unknown_why))

-- Spare-pouch counting in a RUMMAGE listing: the color anywhere in the
-- entry, whole word, "gem pouch" required; "plain" is described as
-- "plain linen gem pouch" (user 2026-09-13).
local count = dr.equipment.count_gem_pouches
local listing = "You rummage through a duffel bag and see a black gem pouch, "
  .. "a plain linen gem pouch, a yak-hair gem pouch, a blackened iron key, "
  .. "some black thread and a black gem pouch."
assert(count(listing, "black") == 2, "black: " .. count(listing, "black"))
assert(count(listing, "plain") == 1, "plain: " .. count(listing, "plain"))
assert(count(listing, "yak-hair") == 1, "yak-hair: " .. count(listing, "yak-hair"))
assert(count(listing, "linen") == 1, "linen word inside the plain entry")
assert(count(listing, "gem") == 4, "gem counts every pouch: " .. count(listing, "gem"))
assert(count(listing, "blue") == 0)
assert(count("That would accomplish nothing.", "black") == 0)

dr.log("pouch-shop-probe: ok")
