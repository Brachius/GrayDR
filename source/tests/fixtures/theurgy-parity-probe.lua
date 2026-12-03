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
local root = dr.paths.scripts
for _, path in ipairs({
  "/activities/theurgy-data.lua", "/activities/theurgy.lua",
  "/activities/tithe.lua", "/activities/carve-bead.lua",
  "/theurgy.lua", "/tithe.lua", "/carve-bead.lua",
}) do
  assert(loadfile(root .. path, "t"), path .. " does not compile")
end
assert(dr.activities.exists("theurgy"))
assert(dr.activities.exists("tithe"))
assert(dr.activities.exists("carve-bead"))

local data = assert(loadfile(root .. "/activities/theurgy-data.lua", "t"))()
assert(data.towns.Crossing.altar.id == 226215)
assert(data.towns.Crossing.holy_water.id == 754016)
assert(data.towns.Shard.altar.id == 2012125)
assert(data.towns.Shard.holy_water.id == 2012106)
assert(data.towns.Shard.flint_shop.sort_id == 9747)
assert(data.towns.Shard.wine_shop.sort_id == 9753)
assert(data.towns.Shard.oil_shop.sort_id == 11602)
assert(data.towns.Shard.incense_shop.sort_id == 13161)
assert(data.towns.Ratha.bath.id == 3021554)
assert(data.towns.Hibarnhvidar.oil_shop.method == "buy_oil_hib")
assert(data.crossing.wall_start == 754042 and data.crossing.refectory == 17030)
assert(data.immortal_to_aspect["Urrem'tier"] == "scorpion")
assert(data.aspect_to_primer.vulture == 313)

dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.skills.ensure = function() return true end
-- Plain sends (no patterns) go the way the old blind sends went: commune
-- through dr.command, everything else through dr.send. Every later
-- support.command stand-in in this probe is wrapped as it is assigned.
do
  local support = dr.activity_support
  local blind = function(command)
    if command == "commune" then return dr.command(command) end
    dr.send(command)
    return { reason = "match", kind = "success" }
  end
  local current = rawget(support, "command")
  local function wrap(stub)
    return function(command, patterns, options)
      if patterns == nil then return blind(command) end
      return stub(command, patterns, options)
    end
  end
  current = wrap(current)
  rawset(support, "command", nil)
  setmetatable(support, {
    __index = function(_, key) if key == "command" then return current end end,
    __newindex = function(table, key, value)
      if key == "command" then current = wrap(value) else rawset(table, key, value) end
    end,
  })
end
dr.equipment.drci_get_item = function(item, container)
  local command = container and ("get my " .. item .. " from my " .. container)
    or ("get my " .. item .. " ")
  local result = dr.activity_support.command(command)
  return result.reason == "match" and result.pattern_index == 1
end
dr.equipment.drci_put_away_item = function(item, container)
  local command = container and ("put my " .. item .. " in my " .. container)
    or ("stow my " .. item)
  local result = dr.activity_support.command(command)
  return result.reason == "match" and result.pattern_index == 1
end
dr.activity_support.skill = function(name)
  return { name=name, rank=name == "Engineering" and 200 or 100, mindstate=0 }
end
dr.activity_support.mindstate = function() return 0 end
dr.character = function() return "Tirax" end
dr.settings.get = function() return nil, "unknown_setting" end
local live_info = { observed=true, guild="Cleric", circle=200 }
dr.char_info = function() return live_info end
local live_known = {
  observed=true, Bless=true, ["Glythtide's Gift"]=true, feats={},
}
dr.known_abilities = function() return live_known end

local result = dr.activities.run("theurgy", { audit_only=true })
assert(result.ok and result.status == "audit" and result.hometown == "Shard")
assert(table.concat(result.rituals, ",") ==
  "sirese_seed,pray_badge,clean_altar,recite_prayer,dance,incense,wine,clean_anloral")
assert(table.concat(result.communes, ",") ==
  "commune_eluned,commune_truffenyi,commune_tamsine,commune_kertigen")
assert(result.config.favor_god == "Hodierna")
assert(result.config.known_spells.Bless == true)
assert(result.config.known_spells["Glythtide's Gift"] == true)

-- Known spells come from the live ABILITY snapshot, never configuration.
dr.settings.get = function(id)
  if id == "character.guild" then return "Cleric" end
  if id == "character.circle" then return 0 end
  return nil, "unknown_setting"
end
live_known = { observed=true, Benediction=true, feats={} }
result = dr.activities.run("theurgy", { audit_only=true })
assert(result.config.circle == 200)
assert(result.config.known_spells.Benediction == true)
assert(result.config.known_spells.Bless == nil)

-- Empty/zero activity overrides must not hide the migrated Lich-style roots.
local legacy_settings = {
  ["activities.theurgy_hometown"]="", hometown="Shard",
  safe_room=2032019,
  ["activities.water_holder"]="", water_holder="chalice",
  ["activities.flint_lighter"]="", flint_lighter="blade",
  theurgy_supply_container="satchel", prayer_mat_container="satchel",
  ["character.guild"]="Cleric", ["character.circle"]=200,
}
dr.character = function() return "LegacyProjected" end
dr.settings.get = function(id)
  if legacy_settings[id] ~= nil then return legacy_settings[id] end
  return nil, "unknown_setting"
end
live_known = { observed=true, Bless=true, feats={} }
result = dr.activities.run("theurgy", { audit_only=true })
assert(result.ok and result.hometown == "Shard")
assert(result.config.safe_room == 2032019)
assert(result.config.water_holder == "chalice")
assert(result.config.flint_lighter == "blade")
assert(result.config.supply_container == "satchel")
assert(result.config.prayer_mat_container == "satchel")
assert(result.config.known_spells.Bless == true)

-- A fully projected Crossing Cleric exposes every native ritual and commune.
local settings = {
  ["activities.theurgy_hometown"]="Crossing",
  safe_room=205005,
  ["character.guild"]="Cleric", ["character.circle"]=80,
  ["activities.favor_god"]="Meraud",
  ["activities.theurgy_supply_container"]="backpack",
  ["activities.water_holder"]="chalice", ["activities.flint_lighter"]="blade",
  ["activities.crafting_container"]="backpack",
  ["crafting.engineering_belt"]={
    name="toolbelt", items={ "carving knife", "jagged shaper" },
  },
  ["activities.immortal_aspect"]="wolf",
  ["activities.theurgy_communes"]={ "Eluned", "Truffenyi", "Tamsine", "Kertigen" },
  ["activities.theurgy_whitelist"]={}, ["activities.theurgy_blacklist"]={},
  ["activities.theurgy_exp_threshold"]=0, ["activities.tithe"]=true,
}
live_info.guild, live_info.circle = "Cleric", 80
dr.character = function() return "Projected" end
dr.settings.get = function(id)
  if settings[id] ~= nil then return settings[id] end
  return nil, "unknown_setting"
end
live_known = { observed=true, Bless=true, feats={} }
result = dr.activities.run("theurgy", { audit_only=true })
assert(result.ok and result.hometown == "Crossing")
assert(table.concat(result.rituals, ",") ==
  "tithe,study_wall,refectory,carve_bead,sirese_seed,bathe,pray_badge,meditate_bead,clean_altar,recite_prayer,kiss_altar,dance,incense,wine,clean_anloral,embarass_myself")
assert(table.concat(result.communes, ",") ==
  "commune_eluned,commune_truffenyi,commune_tamsine,commune_kertigen")

assert(result.config.engineering_belt == "toolbelt")
assert(result.config.engineering_belt_items[1] == "carving knife")

-- Prayer-mat selection suppresses only altar-exclusive actions.
settings["activities.theurgy_use_prayer_mat"] = true
settings["activities.prayer_mat"] = "mat"
settings["activities.theurgy_prayer_mat_room"] = 205005
result = dr.activities.run("theurgy", { audit_only=true })
local joined = "," .. table.concat(result.rituals, ",") .. ","
assert(not string.find(joined, ",meditate_bead,", 1, true))
assert(not string.find(joined, ",clean_altar,", 1, true))
assert(not string.find(joined, ",recite_prayer,", 1, true))
assert(string.find(joined, ",kiss_altar,", 1, true))

-- Low circle preserves Crossing refectory but removes circle-gated work.
settings["activities.theurgy_use_prayer_mat"] = false
live_info.circle = 2
result = dr.activities.run("theurgy", { audit_only=true })
joined = "," .. table.concat(result.rituals, ",") .. ","
assert(string.find(joined, ",refectory,", 1, true))
assert(not string.find(joined, ",study_wall,", 1, true))
assert(not string.find(joined, ",dance,", 1, true))
assert(#result.communes == 0)

-- No profile and no projected hometown remains an explicit non-configuration.
dr.character = function() return "Nobody" end
dr.settings.get = function() return nil, "unknown_setting" end
result = dr.activities.run("theurgy", { audit_only=true })
assert(not result.ok and result.status == "not_configured")

-- Standalone tithe retains Cleric cooldown and the exact 5-silver exchange.
dr.character = function() return "Projected" end
live_info.circle = 80
settings["activities.theurgy_use_prayer_mat"] = false
dr.settings.get = function(id)
  if settings[id] ~= nil then return settings[id] end
  return nil, "unknown_setting"
end
local variables = { tithe_timer=os.time() }
dr.vars.get = function(key) return variables[key] end
dr.vars.set = function(key, value) variables[key]=value return true end
local commands, walks = {}, {}
dr.activity_support.walk = function(room) walks[#walks + 1] = room end
dr.activity_support.command = function(command)
  commands[#commands + 1] = command
  return { reason="match", pattern_index=1, match="ok" }
end
result = dr.activities.run("tithe", {})
assert(result.ok and not result.tithed and result.tithe_status == "cooldown")
variables.tithe_timer = os.time() - 1000
result = dr.activities.run("tithe", {})
assert(result.ok and result.tithed)
assert(walks[1] == 19104 and walks[2] == 10016)
assert(commands[1] == "withdraw 5 silver")
assert(commands[2] == "put 5 silver kronars in almsbox")

-- Exact withdrawals preserve the native bankbot route before teller fallback.
settings["activities.bankbot_enabled"] = true
settings["activities.bankbot_name"] = "Banker"
settings["activities.bankbot_room_id"] = 777
variables.tithe_timer = os.time() - 1000
commands, walks = {}, {}
dr.state = function() return { room={ players="Also here: Banker." } } end
dr.spells.release_invisibility = function() return true end
dr.activity_support.command = function(command)
  commands[#commands + 1] = command
  if string.find(command, "whisper Banker withdraw 500 kronars", 1, true) then
    return { reason="match", pattern_index=1, match="offers you" }
  end
  return { reason="match", pattern_index=1, match="ok" }
end
result = dr.activities.run("tithe", {})
assert(result.ok and result.tithed)
assert(walks[1] == 777 and walks[2] == 10016)
assert(commands[1] == "whisper Banker withdraw 500 kronars")
assert(commands[2] == "accept tip")
assert(commands[3] == "put 5 silver kronars in almsbox")

-- Paladins retain their independent four-hour tithe and hourly Chadatru prayer.
settings["activities.bankbot_enabled"] = false
settings["activities.tithe"] = false
live_info.guild = "Paladin"
settings["activities.pray_to_chadatru"] = true
variables.chadatru_prayer_last = os.time() - 3601
commands, walks = {}, {}
dr.wait_regex = function() return { reason="match", pattern_index=1 } end
dr.activity_support.command = function(command)
  commands[#commands + 1] = command
  return { reason="match", pattern_index=1, match="ok" }
end
result = dr.activities.run("tithe", {})
assert(result.ok and not result.tithed and result.prayed)
assert(walks[1] == 751080)
assert(commands[1] == "kneel" and commands[2] == "pray chadatru")
settings["activities.tithe"] = true
live_info.guild = "Cleric"
settings["activities.pray_to_chadatru"] = false

-- The delegated bead routine remains independently invokable and documents args.
result = dr.activities.run("carve-bead", { argv={ "help" } })
assert(result.ok and result.status == "help")

-- Held-block bead carving uses the native shaping loop and restores the shaper.
local held_block, held_tool, shaped = true, false, 0
dr.hands = function()
  return {
    right=held_block
      and { empty=false, id="block-1", noun="block", text="a wood block" }
      or { empty=true, id="", noun="", text="" },
    left=held_tool
      and { empty=false, id="tool-1", noun="shaper", text="a jagged shaper" }
      or { empty=true, id="", noun="", text="" },
  }
end
dr.activity_support.empty_hands = function() return true end
dr.activity_support.command = function(command)
  if command == "untie my shaper from my toolbelt" then held_tool = true
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "shape my block to wolf" then
    shaped = shaped + 1; held_block = false
    return { reason="match", pattern_index=2, match="Roundtime" }
  elseif command == "tie my shaper to my toolbelt" then held_tool = false
    return { reason="match", pattern_index=1, match="You tie" }
  end
  error("unexpected held-block carve command: " .. command)
end
result = dr.activities.run("carve-bead", { argv={ "wolf" } })
assert(result.ok and result.status == "complete" and shaped == 1)

-- The formerly broken no-held-block path forages, blesses, carves, and shapes.
held_block, held_tool = false, false
local held_limb, holder = false, false
local prepared, casted, carved = 0, 0, 0
dr.hands = function()
  return {
    right=held_limb
      and { empty=false, id="limb-1", noun="limb", text="a tree limb" }
      or (held_block
        and { empty=false, id="block-1", noun="block", text="a wood block" }
        or { empty=true, id="", noun="", text="" }),
    left=held_tool
      and { empty=false, id="tool-1", noun="tool", text="a crafting tool" }
      or (holder
        and { empty=false, id="holder-1", noun="chalice", text="a chalice" }
        or { empty=true, id="", noun="", text="" }),
  }
end
dr.activity_support.command = function(command)
  if command == "get my chalice from my backpack" then holder=true
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "put my chalice in my backpack" then holder=false
    return { reason="match", pattern_index=1, match="You put" }
  elseif command == "forage limb" then held_limb=true
    return { reason="match", pattern_index=1, match="Roundtime" }
  elseif command == "sprinkle chalice on my limb" then
    return { reason="match", pattern_index=1, match="You sprinkle" }
  elseif command == "untie my carving knife from my toolbelt" then held_tool=true
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "carve my limb with my knife" then
    carved=carved+1; held_limb=false; held_block=true
    return { reason="match", pattern_index=1, match="With a final deep cut" }
  elseif command == "tie my carving knife to my toolbelt" then held_tool=false
    return { reason="match", pattern_index=1, match="You tie" }
  elseif command == "untie my shaper from my toolbelt" then held_tool=true
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "shape my block to wolf" then held_block=false
    return { reason="match", pattern_index=2, match="Roundtime" }
  elseif command == "tie my shaper to my toolbelt" then held_tool=false
    return { reason="match", pattern_index=1, match="You tie" }
  end
  error("unexpected forage carve command: " .. command)
end
dr.command = function(command)
  assert(command == "look in my chalice")
  return { reason="prompt", lines={ "The chalice contains holy water." } }
end
dr.activity_support.walk = function(room) assert(room == 225101) end
dr.spells.prepare_only = function(def)
  assert(def.name == "Bless" and def.mana == 1); prepared=prepared+1; return true
end
dr.spells.cast_prepared = function(def)
  assert(def.cast == "cast my limb"); casted=casted+1; return true
end
result = dr.activities.run("carve-bead", { argv={ "wolf" } })
assert(result.ok and prepared == 1 and casted == 1 and carved == 1,
  tostring(result.error))

-- A successful commune owns its whole loop iteration. If it reaches the
-- threshold, the queued ritual remains untouched just as in the Ruby source.
local sequence_settings = {
  ["activities.theurgy_hometown"]="Shard",
  safe_room=2032019,
  ["character.guild"]="Cleric", ["character.circle"]=200,
  ["activities.theurgy_supply_container"]="backpack",
  ["activities.water_holder"]="chalice",
  ["activities.flint_lighter"]="blade",
  ["activities.theurgy_whitelist"]={ "pray_badge" },
  ["activities.theurgy_blacklist"]={},
  ["activities.theurgy_communes"]={ "Tamsine" },
  ["activities.theurgy_exp_threshold"]=1,
}
live_info.guild, live_info.circle = "Cleric", 200
dr.character = function() return "SequenceProjected" end
dr.settings.get = function(id)
  if sequence_settings[id] ~= nil then return sequence_settings[id] end
  return nil, "unknown_setting"
end
live_known = { observed=true, Bless=true, feats={} }
local commune_done, badge_started = false, false
dr.activity_support.mindstate = function(name)
  assert(name == "Theurgy")
  return commune_done and 1 or 0
end
dr.equipment.drci_inside = function(item, container)
  return item == "holy water" and container == "chalice"
end
dr.activity_support.empty_hands = function() return true end
dr.activity_support.command = function(command)
  if command == "pray meraud"
      or command == "get my chalice from my backpack"
      or command == "put my chalice in my backpack"
      or string.find(command, "sprinkle chalice on SequenceProjected", 1, true) then
    return { reason="match", pattern_index=1, match="ok" }
  elseif command == "commune tamsine" then
    commune_done = true
    return { reason="match", pattern_index=2,
      match="You feel warmth spread throughout your body" }
  elseif command == "remove pilgrim badge" then
    badge_started = true
    return { reason="match", pattern_index=1, match="You take off" }
  end
  error("unexpected commune-sequencing command: " .. command)
end
dr.watch.add = function() end
dr.watch.get = function() return nil end
dr.watch.reset = function() end
dr.watch.remove = function() end
dr.command = function(command)
  if command == "commune" then return { reason="prompt", lines={} } end
  error("unexpected commune-sequencing raw command: " .. command)
end
result = dr.activities.run("theurgy", {})
assert(result.ok and commune_done and not badge_started, tostring(result.error))

-- Prayer-mat-only ritual paths unroll at the configured UID and always roll up.
dr.character = function() return "Projected" end
settings["activities.theurgy_hometown"] = "Crossing"
settings["activities.theurgy_use_prayer_mat"] = true
settings["activities.prayer_mat"] = "mat"
settings["activities.theurgy_prayer_mat_room"] = 205005
settings["activities.theurgy_whitelist"] = { "kiss_altar" }
settings["activities.theurgy_blacklist"] = {}
settings["activities.theurgy_communes"] = {}
settings["activities.tithe"] = false
live_info.circle = 80
dr.settings.get = function(id)
  if settings[id] ~= nil then return settings[id] end
  return nil, "unknown_setting"
end
local mat_commands, mat_walks = {}, {}
dr.hands = function()
  local empty = { empty=true, id="", noun="", text="" }
  return { right=empty, left=empty }
end
dr.activity_support.empty_hands = function() return true end
dr.activity_support.fix_standing = function() return true end
dr.activity_support.mindstate = function() return 0 end
dr.equipment.drci_inside = function(item, container)
  return item == "holy water" and container == "chalice"
end
dr.activity_support.walk = function(room) mat_walks[#mat_walks+1]=room end
dr.activity_support.command = function(command)
  mat_commands[#mat_commands+1]=command
  return { reason="match", pattern_index=1, match="ok" }
end
dr.watch.add = function() end
dr.watch.get = function() return nil end
dr.watch.reset = function() end
dr.watch.remove = function() end
dr.command = function(command)
  if command == "commune" then return { reason="prompt", lines={} } end
  error("unexpected prayer-mat raw command: " .. command)
end
result = dr.activities.run("theurgy", {})
assert(result.ok and mat_walks[1] == 205005)
joined = "," .. table.concat(mat_commands, ",") .. ","
assert(string.find(joined, ",unroll mat,", 1, true))
assert(string.find(joined, ",kneel mat,", 1, true))
assert(string.find(joined, ",kiss mat,", 1, true))
assert(string.find(joined, ",roll mat,", 1, true))

-- Blessing a ritual supply preserves cancel/resume research around the cast.
settings["activities.theurgy_hometown"] = "Shard"
settings["activities.theurgy_use_prayer_mat"] = false
settings["activities.theurgy_whitelist"] = { "wine" }
settings["activities.theurgy_communes"] = {}
local sent, spell_casts = {}, 0
dr.send = function(command) sent[#sent+1]=command end
dr.spells.cast = function(def)
  assert(def.name == "Bless" and def.cast == "cast my wine")
  spell_casts=spell_casts+1; return true
end
dr.activity_support.walk = function(room) assert(room == 2012125) end
dr.activity_support.command = function(command)
  if command == "pray Meraud" then
    return { reason="match", pattern_index=1, match="Meraud" }
  elseif command == "get my chalice from my backpack"
      or command == "put my chalice in my backpack"
      or command == "get my wine from my backpack"
      or command == "put my wine in my backpack" then
    return { reason="match", pattern_index=1, match="ok" }
  elseif command == "research status" then
    return { reason="match", pattern_index=1,
      match=" 100% complete with a portion of Utility remaining.",
      named={ percent="100" } }
  elseif command == "pour wine on altar" then
    return { reason="match", pattern_index=1, match="You quietly pour" }
  end
  error("unexpected research/wine command: " .. command)
end
dr.command = function(command)
  if command == "rummage /C wine in my backpack" then
    return { reason="prompt", lines={ "You rummage and see some wine." } }
  elseif command == "commune" then return { reason="prompt", lines={} } end
  error("unexpected research/wine raw command: " .. command)
end
result = dr.activities.run("theurgy", {})
assert(result.ok and spell_casts == 1, tostring(result.error))
assert(table.concat(sent, ",") == "RESEARCH CANCEL,RESEARCH UTILITY 300")

-- Current Tirax threshold path still prays, verifies supplies, and communes.
dr.character = function() return "Tirax" end
dr.settings.get = function() return nil, "unknown_setting" end
dr.activity_support.mindstate = function(name)
  return name == "Theurgy" and 33 or 0
end
local empty = { empty=true, id="", noun="", text="" }
dr.hands = function() return { right=empty, left=empty } end
dr.inventory_contains = function() return false end
local watched = {}
dr.watch.add = function(name) watched[name]=true end
dr.watch.get = function() return nil end
dr.watch.reset = function() end
dr.watch.remove = function(name) watched[name]=nil end
local prayed = nil
dr.activity_support.command = function(command)
  if command == "pray Hodierna" then prayed = command
    return { reason="match", pattern_index=1, match="Hodierna" }
  elseif string.find(command, "count my first incense", 1, true) then
    return { reason="match", pattern_index=3, match="there are 10 left.",
      named={ count="10" } }
  elseif string.find(command, "count my second incense", 1, true) then
    return { reason="match", pattern_index=1, match="not found" }
  elseif string.find(command, "count my first oil", 1, true) then
    return { reason="match", pattern_index=3, match="there are 5 left.",
      named={ count="5" } }
  elseif string.find(command, "count my second oil", 1, true) then
    return { reason="match", pattern_index=1, match="not found" }
  elseif command == "get my chalice from my backpack"
      or command == "put my chalice in my backpack" then
    return { reason="match", pattern_index=1, match="ok" }
  end
  error("unexpected Tirax Theurgy command: " .. command)
end
dr.command = function(command)
  if command == "rummage /C flint in my backpack" then
    return { reason="prompt", lines={ "You rummage and see a flint." } }
  elseif command == "rummage /C wine in my backpack" then
    return { reason="prompt", lines={ "You rummage and see some wine." } }
  elseif command == "rummage /C taffelberries in my backpack" then
    return { reason="prompt", lines={ "You rummage but find nothing." } }
  elseif command == "commune" then
    return { reason="prompt", lines={} }
  end
  error("unexpected Tirax raw command: " .. command)
end
result = dr.activities.run("theurgy", {})
assert(result.ok and result.status == "complete", tostring(result.error))
assert(prayed == "pray Hodierna")
assert(next(watched) == nil)

dr.log("theurgy-parity-probe: ok")
