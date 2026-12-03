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
assert(loadfile(dr.paths.scripts .. "/activities/favor.lua", "t"))
assert(loadfile(dr.paths.scripts .. "/favor.lua", "t"))
assert(loadfile(dr.paths.scripts .. "/activities/om.lua", "t"))
assert(loadfile(dr.paths.scripts .. "/om.lua", "t"))
assert(dr.activities.exists("favor"))
assert(dr.activities.exists("om"))

local run_activity = dr.activities.run
dr.character = function() return "Tirax" end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.activity_support.empty_hands = function() return true end
dr.activity_support.fix_standing = function() return true end
dr.activity_support.walk = function() return true end
local favor_town = "Shard"
dr.activity_support.setting = function(name, fallback)
  if name == "activities.favor_town" then return favor_town end
  if name == "water_holder" then return "water skin" end
  if name == "safe_room" then return 2032019 end
  return fallback
end
dr.state = function()
  return { room={ number=2014015, npc_roster={
    { display_name="Sister Imadrail the theurgist", noun="theurgist" },
  } } }
end
dr.money.ensure_copper_on_hand = function(amount)
  assert(amount == 750)
  return true
end
dr.inventory_contains = function() return false end
dr.equipment.drci_inside = function() return true end

-- Every town branch from favor.lic's current town/theurgy data is present;
-- these counts also catch accidental loss of an altar during room-id mapping.
for town, expected in pairs({
  Crossing=39, Riverhaven=4, ["Rossman's Landing"]=4,
  Therenborough=5, ["Muspar'i"]=4, ["Throne City"]=1,
  Ratha=11, Shard=7, ["Boar Clan"]=6, Hibarnhvidar=6,
}) do
  favor_town = town
  local audit = run_activity("favor", { audit_only=true })
  assert(audit.ok and audit.status == "audit" and audit.hometown == town)
  assert(audit.altar_count == expected,
         town .. " altar count " .. tostring(audit.altar_count))
end
favor_town = "Shard"

-- The altar path must retain favor.lic's numeric catalog order and preserve
-- its ordering through primer placement, prayer, and orb collection.
local favor_commands = {}
dr.activity_support.command = function(command)
  favor_commands[#favor_commands + 1] = command
  if command == "order 303 from theurgist" then
    return { reason="match", pattern_index=1, match="You decide to purchase" }
  elseif command == "clean pine altar with water in water skin" then
    return { reason="match", pattern_index=1, match="But the altar is perfectly clean" }
  elseif command == "get my shrew primer" then
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "put my shrew primer on pine altar" then
    return { reason="match", pattern_index=1, match="You reverently" }
  elseif command == "pray" then
    return { reason="match", pattern_index=1, match="You begin" }
  elseif command == "get orb from pine altar" then
    return { reason="match", pattern_index=1, match="You get" }
  end
  error("unexpected favor command: " .. command)
end
dr.wait_regex = function(pattern)
  assert(string.find(pattern, "contentment", 1, true))
  return { reason="match", pattern_index=1,
           match="An overwhelming sense of contentment" }
end
local result = run_activity("favor", { argv={"Kerenhappuch"} })
assert(result.ok and result.status == "altar_favor", tostring(result.error))
assert(favor_commands[1] == "order 303 from theurgist")
for _, command in ipairs(favor_commands) do
  assert(command ~= "order parchment shrew primer from theurgist")
end
assert(favor_commands[#favor_commands] == "get orb from pine altar")

-- A rejected catalog order is fatal immediately and preserves the game's
-- response in the activity result.
dr.activity_support.command = function(command)
  if command == "order 303 from theurgist" then
    return { reason="match", pattern_index=4,
      match="I'm afraid I don't carry that." }
  end
  error("unexpected rejected-order command: " .. command)
end
result = run_activity("favor", { argv={"Kerenhappuch"} })
assert(not result.ok and result.status == "failed")
assert(string.find(result.error, "don't carry that", 1, true))

-- OM requests only the configured deity orb, invokes Favor for a replacement,
-- retries creation, applies every configured link, and verifies those links.
local om_active, om_links, orb_owned = false, false, false
local om_guild = "Cleric"
local om_commands, om_children, om_events = {}, {}, {}
dr.char_info = function() return { guild=om_guild } end
dr.configuration.buff_configuration = function()
  return {
    guild=om_guild,
    osrel_favor_god="Kerenhappuch",
    sets={
      create_om={{name="Osrel Meraud"}},
      buff_om={{name="Centering"},{name="Shield of Light"}},
    },
  }
end
dr.spells.active = function()
  local active = om_active and { ["Osrel Meraud"]=100 } or {}
  if om_links then
    active.Centering=1000
    active["Shield of Light"]=1000
  end
  return active
end
dr.activity_support.command = function(command)
  om_events[#om_events + 1] = "command:" .. command
  om_commands[#om_commands + 1] = command
  assert(command == "get my Kerenhappuch orb")
  return { reason="match", pattern_index=1 }
end
-- A deity orb is commonly stowed inside a backpack.  OM must use the
-- tap-based DRCI.exists? port; the shallow inventory API is not equivalent.
dr.inventory_contains = function(name)
  error("OM must not use shallow inventory_contains for " .. tostring(name))
end
dr.equipment.drci_exists = function(name)
  assert(name == "Kerenhappuch orb")
  om_events[#om_events + 1] = "exists:" .. name
  return orb_owned
end
dr.activity_support.walk = function(room)
  om_events[#om_events + 1] = "walk:" .. tostring(room)
  return true
end
dr.activities.exists = function(name) return name == "favor" or name == "buffs" end
dr.activities.run = function(name, child_context)
  om_children[#om_children + 1] = name .. ":"
    .. tostring(child_context.arguments or "")
  if name == "favor" then
    assert(child_context.arguments == "Kerenhappuch")
    orb_owned = true
    return {ok=true, status="altar_favor"}
  elseif name == "buffs" and child_context.arguments == "create_om" then
    om_active = true
  elseif name == "buffs" and child_context.arguments == "buff_om" then
    om_links = true
  else
    error("unexpected OM child: " .. name)
  end
  return {ok=true, status="complete"}
end
result = run_activity("om", {})
assert(result.ok and result.status == "created", tostring(result.error))
assert(table.concat(om_commands, ",") == "get my Kerenhappuch orb")
assert(table.concat(om_events, ",") ==
       "exists:Kerenhappuch orb,exists:Kerenhappuch orb,"
       .. "walk:2032019,command:get my Kerenhappuch orb")
assert(table.concat(om_children, ",") ==
       "favor:Kerenhappuch,buffs:create_om,buffs:buff_om")

-- Successful child scripts are insufficient: absent links remain a fatal OM
-- failure so Master Train cannot continue with an incomplete defensive state.
om_active, om_links, orb_owned = false, false, true
dr.activity_support.command = function(command)
  assert(command == "get my Kerenhappuch orb")
  return { reason="match", pattern_index=1 }
end
dr.activities.run = function(name, child_context)
  if name == "buffs" and child_context.arguments == "create_om" then
    om_active = true
  end
  return {ok=true, status="complete"}
end
result = run_activity("om", {})
assert(not result.ok and result.status == "failed")
assert(string.find(result.error, "missing link", 1, true))

-- om.lic is Cleric-only; fail before Favor, travel, or casting for any other
-- guild instead of relying on configuration to imply eligibility.
om_guild = "Paladin"
result = run_activity("om", {})
assert(not result.ok and result.status == "failed")
assert(string.find(result.error, "requires a Cleric", 1, true))

-- autofavor (2026-09-30): the favor loop. Stubbed game answers drive it
-- through count -> puzzle -> rub -> train -> rub -> altar -> count.
assert(loadfile(dr.paths.scripts .. "/activities/autofavor.lua", "t"))
assert(loadfile(dr.paths.scripts .. "/autofavor.lua", "t"))
dr.activities.register("autofavor", { file = "autofavor.lua" })
dr.activities.exists = function(name)
  return name == "favor" or name == "autofavor"
end
dr.activity_support.setting = function(name, fallback)
  if name == "activities.favor_town" then return "Shard" end
  if name == "favor_god" then return "Hodierna" end
  return fallback
end
local af_events = {}
local af_favors = 28
local af_orb = false
local af_rubs = {}          -- scripted rub answers, consumed in order
local af_utility = 12
dr.equipment.drci_exists = function(name)
  assert(name == "Hodierna orb", name)
  af_events[#af_events + 1] = "exists"
  return af_orb
end
dr.activity_support.walk = function(room)
  af_events[#af_events + 1] = "walk:" .. tostring(room)
  return true
end
dr.activity_support.mindstate = function(skill)
  assert(skill == "Utility")
  return af_utility
end
dr.magic_training.run = function(skill, train_context)
  assert(skill == "Utility")
  af_events[#af_events + 1] = "train:" .. tostring((train_context or {}).room)
  af_utility = 34
  return { ok = true, status = "complete" }
end
dr.activities.run = function(name, child_context)
  if name == "favor" and child_context.audit_only then
    return { ok = true, status = "audit", hometown = "Shard" }
  elseif name == "favor" then
    af_events[#af_events + 1] = "puzzle:" .. tostring(child_context.hometown)
    af_orb = true
    return { ok = true, status = "puzzle_favor" }
  end
  error("unexpected autofavor child: " .. name)
end
dr.activity_support.command = function(command)
  af_events[#af_events + 1] = command
  if command == "favor" then
    return { reason = "match", pattern_index = 1,
             match = "You currently have " .. af_favors .. " favors with Hodierna." }
  elseif command == "rub my Hodierna orb" then
    local answer = table.remove(af_rubs, 1)
    assert(answer, "rubbed with no scripted answer")
    return { reason = "match", pattern_index = answer }
  elseif command == "get my Hodierna orb" then
    return { reason = "match", pattern_index = 1, match = "You get" }
  elseif command == "put my Hodierna orb on altar" then
    af_favors = af_favors + 1
    af_orb = false
    return { reason = "match", pattern_index = 1, match = "You put" }
  end
  error("unexpected autofavor command: " .. command)
end

-- 28 -> 30: no orb, puzzle; rub says empty; train; rub ready; altar; new
-- orb; rub ready straight away; altar; count reached.
af_rubs = { 2, 3, 3 }
result = run_activity("autofavor", { argv = { "30" } })
assert(result.ok and result.status == "complete" and result.favors == 30,
       tostring(result.error))
assert(table.concat(af_events, ",") ==
  "favor,exists,puzzle:Shard,exists,rub my Hodierna orb,train:nil,rub my Hodierna orb,"
  .. "walk:2012119,get my Hodierna orb,put my Hodierna orb on altar,"
  .. "favor,exists,puzzle:Shard,exists,rub my Hodierna orb,"
  .. "walk:2012119,get my Hodierna orb,put my Hodierna orb on altar,favor",
  table.concat(af_events, ","))

-- "crossing" as the town word: Crossing puzzle, Crossing training room,
-- Crossing altar, whatever the settings say.
af_events, af_rubs, af_utility, af_orb, af_favors = {}, { 2, 3 }, 10, false, 30
result = run_activity("autofavor", { argv = { "31", "crossing" } })
assert(result.ok and result.favors == 31, tostring(result.error))
assert(table.concat(af_events, ",") ==
  "favor,exists,puzzle:Crossing,exists,rub my Hodierna orb,train:204103,"
  .. "rub my Hodierna orb,walk:754028,get my Hodierna orb,"
  .. "put my Hodierna orb on altar,favor", table.concat(af_events, ","))
result = run_activity("autofavor", { argv = { "drain", "riverhaven" } })
assert(not result.ok and string.find(result.error, "unknown town", 1, true))

-- Utility already locked when the orb still asks for experience = hard stop.
af_events, af_rubs, af_utility, af_orb = {}, { 2 }, 34, true
result = run_activity("autofavor", { argv = { "40" } })
assert(not result.ok and string.find(result.error, "already mind locked", 1, true),
       tostring(result.error))

-- drain: orb on hand, two "not yet", then empty -> stow and stop.
af_events, af_rubs, af_orb = {}, { 1, 1, 2 }, true
result = run_activity("autofavor", { argv = { "drain" } })
assert(result.ok and result.status == "drained", tostring(result.error))
assert(table.concat(af_events, ",") ==
  "exists,rub my Hodierna orb,rub my Hodierna orb,rub my Hodierna orb",
  table.concat(af_events, ","))

-- drain: fills -> turned in, then stop (no second orb).
af_events, af_rubs, af_orb = {}, { 3 }, true
result = run_activity("autofavor", { argv = { "drain" } })
assert(result.ok and result.status == "turned_in", tostring(result.error))
assert(table.concat(af_events, ",") ==
  "exists,rub my Hodierna orb,walk:2012119,get my Hodierna orb,"
  .. "put my Hodierna orb on altar", table.concat(af_events, ","))

-- No argument and a blank deity are both refused before any send.
result = run_activity("autofavor", { argv = {} })
assert(not result.ok and string.find(result.error, "usage", 1, true))
dr.activity_support.setting = function(_, fallback) return fallback end
result = run_activity("autofavor", { argv = { "5" } })
assert(not result.ok and string.find(result.error, "Favor god is not set", 1, true))

dr.log("favor-om-behavior-probe: ok")
