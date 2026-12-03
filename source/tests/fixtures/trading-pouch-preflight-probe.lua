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
local run_activity = dr.activities.run
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.wait_prep = function() end
dr.log = function() end
dr.skills.ensure = function() return true end
dr.character = function() return "Nobody" end
dr.activity_support.empty_hands = function() return true end

local config = {
  guild = "Trader",
  profit_pouch_adjectives = { "black", "blue" },
  profit_pouch_containers = { "profit bag" },
  bags_to_open_and_close = { "profit bag" },
  gem_buyer_room = 700001, gem_buyer_entry = "go arch",
  mags_name = "trainer", mags_room = 700002,
  forage_room = 700003, combat_abort_room = 700004,
  task_container = "task pack",
  training_pouch = "practice pouch",
  training_pouch_source = "task pack",
  training_pouch_processed = "used bag",
  finesse_spell = { name="Finesse", abbrev="fin", mana=20,
    cambrinth={20} },
  cast = { cambrinth="cambrinth orb", cambrinth_cap=20,
    stored_cambrinth=false, cambrinth_invoke_exact_amount=true },
}
dr.settings.get = function(id)
  if id == "activities.trading_train" then return config, nil end
  return nil, "unknown_setting"
end

local empty = { empty=true, id="", noun="", text="" }
local function install_sale_scenario(inventory, expected_pouch, look_lines)
  local mindstate, pouch_held, casts = 0, false, 0
  local commands, walks = {}, {}
  dr.activity_support.mindstate = function() return mindstate end
  dr.activity_support.walk = function(room) walks[#walks + 1] = room end
  dr.spells.active = function() return {} end
  dr.spells.cast = function() casts = casts + 1 return true end
  dr.hands = function()
    local right = pouch_held
      and { empty=false, id="pouch-1", noun="pouch",
        text="a " .. expected_pouch .. " gem pouch" }
      or empty
    return { right=right, left=empty }
  end
  dr.state = function() return { inventory=inventory } end
  dr.command = function(command)
    commands[#commands + 1] = command
    assert(command == "look in my profit bag", command)
    return { reason="prompt", lines=look_lines or {} }
  end
  -- The sale goes through the activity door and waits for the payout
  -- (Jang 2026-09-27); this probe predated that and was never run.
  dr.activity_support.command = function(command)
    if command == "sell my " .. expected_pouch .. " pouch" then
      commands[#commands + 1] = command
      mindstate = 34
      return { reason="match", pattern_index=1,
        match="then hands you 50 Dokoras" }
    elseif command == "open my profit bag" or command == "close my profit bag"
        or command == "go arch" then
      return { reason="match", pattern_index=1, match="ok" }
    elseif command == "get my " .. expected_pouch .. " pouch from my profit bag" then
      pouch_held = true
      return { reason="match", pattern_index=1, match="You get" }
    elseif command == "drop my " .. expected_pouch .. " pouch" then
      pouch_held = false
      return { reason="match", pattern_index=1, match="You drop" }
    end
    error("unexpected sale command: " .. command)
  end
  local result = run_activity("trading-train", {})
  assert(result.ok and result.status == "sell_target", tostring(result.error))
  assert(casts == 1 and walks[1] == 700001 and #walks == 1)
  return commands
end

local commands = install_sale_scenario({ complete=true, items={
  { display_name="a profit bag", observed_id="profit-1", depth=0 },
  { display_name="a black gem pouch", observed_id="pouch-1",
    parent_observed_id="profit-1", depth=1 },
} }, "black")
assert(#commands == 1 and commands[1] == "sell my black pouch",
  "complete cached inventory unexpectedly used LOOK or a speculative GET")

commands = install_sale_scenario({ complete=false, items={} }, "blue",
  { "In the profit bag you see a medium blue gem pouch." })
assert(#commands == 2 and commands[1] == "look in my profit bag"
    and commands[2] == "sell my blue pouch",
  "incomplete inventory did not use exactly one bounded container LOOK")

local mindstate, casts, stems_given = 0, 0, 0
local direct_commands, walks = {}, {}
dr.activity_support.mindstate = function() return mindstate end
dr.activity_support.walk = function(room) walks[#walks + 1] = room end
dr.spells.active = function() return {} end
dr.spells.cast = function() casts = casts + 1 return true end
dr.hands = function() return { right=empty, left=empty } end
dr.state = function()
  return { inventory={ complete=true, items={
    { display_name="a profit bag", observed_id="profit-1", depth=0 },
    { display_name="a task pack", observed_id="pack-1", depth=0 },
    { display_name="a nuloe stem", observed_id="stem-1",
      parent_observed_id="pack-1", quantity=1, depth=1 },
    { display_name="a nuloe stem", observed_id="stem-2",
      parent_observed_id="pack-1", quantity=1, depth=1 },
    { display_name="a nuloe stem", observed_id="stem-3",
      parent_observed_id="pack-1", quantity=1, depth=1 },
  } } }
end
dr.command = function(command)
  direct_commands[#direct_commands + 1] = command
  error("unexpected no-pouch direct command: " .. command)
end
dr.activity_support.command = function(command)
  if command == "open my profit bag" or command == "close my profit bag"
      or command == "open my task pack" then
    return { reason="match", pattern_index=1, match="ok" }
  elseif command == "ask trainer for task" then
    return { reason="match", pattern_index=2, match="already on a task" }
  elseif command == "task" then
    return { reason="match", pattern_index=1,
      match="retrieve 3 nuloe stems", captures={ false, "3" } }
  elseif command == "get my nuloe stem from my task pack" then
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "give my nuloe stem to trainer" then
    stems_given = stems_given + 1
    if stems_given == 3 then
      mindstate = 32
      return { reason="match", pattern_index=2,
        match="thank you so much for your help" }
    end
    return { reason="match", pattern_index=1, match="more" }
  end
  error("unexpected no-pouch support command: " .. command)
end
local result = run_activity("trading-train", {})
assert(result.ok and result.status == "complete" and stems_given == 3,
  tostring(result.error))
assert(casts == 0 and walks[1] == 700002 and walks[2] == 700002
    and #walks == 2, "no-pouch preflight walked to buyer or cast Finesse")
assert(#direct_commands == 0,
  "complete no-pouch inventory unexpectedly used LOOK")

-- Jang 2026-10-16: another player's line arrives inside each LOOK. Only
-- the container's own "In the ... you see" line is contents: Andaris's
-- black gem pouch is not ours, her nuloe stems are not ours, and every
-- stem listed in our pack counts. Task 3, one stem in the pack: forage 2.
-- Our own bag's "a black cloak and a suede gem pouch" is no black pouch:
-- the adjective and "pouch" must be in one item.
mindstate, stems_given = 0, 0
local stems_in_pack, foraged, looks = 1, 0, 0
walks = {}
dr.state = function() return { inventory={ complete=false, items={} } } end
dr.command = function(command)
  looks = looks + 1
  if command == "look in my profit bag" then
    return { reason="prompt", lines={
      "Andaris gets a black gem pouch from inside her golden haversack.",
      "In the profit bag you see a black cloak and a suede gem pouch." } }
  elseif command == "look in my task pack" then
    return { reason="prompt", lines={
      "Andaris gets some nuloe stems from inside her golden haversack.",
      "In the task pack you see a clear tessera and some nuloe stems." } }
  end
  error("unexpected look: " .. command)
end
dr.activity_support.command = function(command)
  if command == "open my profit bag" or command == "close my profit bag" then
    return { reason="match", pattern_index=1, match="ok" }
  elseif command == "ask trainer for task" then
    return { reason="match", pattern_index=2, match="already on a task" }
  elseif command == "task" then
    return { reason="match", pattern_index=1,
      match="retrieve 3 nuloe stems", captures={ false, "3" } }
  elseif command == "forage nuloe stem" then
    foraged = foraged + 1
    return { reason="match", pattern_index=1, match="Roundtime" }
  elseif command == "put my nuloe stem in my task pack" then
    stems_in_pack = stems_in_pack + 1
    return { reason="match", pattern_index=1, match="You put" }
  elseif command == "get my nuloe stem from my task pack" then
    if stems_in_pack == 0 then
      return { reason="match", pattern_index=3,
        match="What were you referring to?" }
    end
    stems_in_pack = stems_in_pack - 1
    return { reason="match", pattern_index=1, match="You get" }
  elseif command == "give my nuloe stem to trainer" then
    stems_given = stems_given + 1
    if stems_given == 3 then
      mindstate = 32
      return { reason="match", pattern_index=2,
        match="thank you so much for your help" }
    end
    return { reason="match", pattern_index=1, match="more" }
  end
  error("unexpected other-player support command: " .. command)
end
result = run_activity("trading-train", {})
assert(result.ok and result.status == "complete",
  "other player's lines broke the count: " .. tostring(result.error))
assert(foraged == 2 and stems_given == 3,
  "foraged " .. foraged .. ", gave " .. stems_given)
assert(casts == 0, "Andaris's pouch was taken for ours")

dr.log("trading-pouch-preflight-probe: ok")
