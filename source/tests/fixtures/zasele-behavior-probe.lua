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
-- Offline replay of the Zasele loop (activities/zasele.lua) against the
-- game lines from Brachius's StormFront scripts and 2026-09-23 pastes. One full
-- turn: no task -> dolphin -> island loop -> Zasele's cooldown -> task
-- (2 netting) -> corral -> bank, buy burlap -> lighthouse: study, cut,
-- push until "Applying the final touches" x2 -> dolphin -> hand in until
-- the sack -> next task -> dock -> barrel: coins, full pouch swapped, a
-- lumium lump deeded into the duffel bag -> corral -> the full pouch is
-- kept when Jang is not running the script.
assert(dr.activities.exists("zasele"), "zasele activity is not registered")
local support = dr.activity_support
local real_log = dr.log
local logs = {}
dr.log = function(text) logs[#logs + 1] = tostring(text) end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.send = function() end
dr.character = function() return "Alaint" end

local settings = {
  gem_pouch_adjective = "blue", gem_pouch_noun = "pouch",
  full_pouch_container = "haversack", spare_gem_pouch_container = "case",
  ["crafting.crafting_container"] = "backpack",
  -- One tool set for the older cases; the two-set runs set "duffel bag".
  ["activities.zasele_second_tool_container"] = "",
}
dr.settings.get = function(id)
  if settings[id] == nil then return nil, "unknown_setting" end
  return settings[id]
end
dr.yaml.load = function() return { keep = { metal = { "lumium", "glaes", "silversteel" }, cloth = { "imperial weave" }, bone = {} }, trash = { "bronze", "steel", "black leucro", "rat-pelt", "gray-scale" }, keepers = {} } end

-- The world.
local CROSSING, SOUTH_DOCK, EXTENSION = "The Crossing Docks, South End", "Andreshlew, South Dock", "Andreshlew, Dock Extension"
local world = { title = CROSSING, npcs = {}, players = "", island_steps = 0, task_reads = 0,
                netting_made = 0, cloth_bought = false, swapped = 0, sacks = 1, asks = 0 }
dr.state = function() return { room = { number = 10190, title = world.title, npc_roster = world.npcs, players = world.players,
  objects = world.cut_here and "You also see a rock, a rock, a rock and some other stuff." or "" } } end
dr.hands = function()
  -- Brachius 2026-11-07: a burst teardrinker's shard caught in the right hand.
  if world.shard_in_hand then
    return { left = { empty = true }, right = { empty = false, noun = "shard", text = "a rose quartz shard", id = "9" } }
  end
  -- A restart mid-piece (Brachius 2026-11-01): the half-made netting and the
  -- needles still in hand.
  if world.netting_in_hand then
    return { left = { empty = false, noun = "needles", text = "some thin steel sewing needles", id = "3" },
             right = { empty = false, noun = "netting", text = "some unfinished burlap reinforced netting", id = "4" } }
  end
  if world.handed_back then
    return { left = { empty = false, noun = "needles", text = "some polished steel knitting needles", id = "1" },
             right = { empty = false, noun = "ticket", text = "a Catrox repair ticket", id = "2" } }
  end
  return { left = { empty = true }, right = { empty = true } }
end
dr.items.hands_empty = function() return true end
dr.items.held = function() return nil end

local sent, walks = {}, {}
local function record(command) sent[#sent + 1] = command end
-- Combat at Zasele (Brachius 2026-11-09): the walk after it, then the 5 s wait
-- with nothing sent in between.
dr.wait_ms = function(ms)
  if world.walk_mark == #sent and ms == 5000 then world.waited_after_combat = true end
end
support.walk = function(room)
  walks[#walks + 1] = room
  if world.combat_seen and not world.walked_after_combat then world.walked_after_combat = true; world.walk_mark = #sent end
  -- Travel on the island (h-named rooms, Brachius 2026-11-01): the walk to
  -- the South Dock lands there, ready for the next loop from position 0.
  if room == "h249" then world.title = SOUTH_DOCK; world.island_steps = 0; world.npcs = {} end
end
support.empty_hands = function() record("<empty hands>") return true end
dr.crafting.belt = function() return nil end
dr.crafting.bag = function() return "backpack" end
dr.crafting.get_crafting_item = function(name) record("get tool " .. name) return true end
dr.crafting.stow_crafting_item = function(name) record("stow tool " .. name) return true end
dr.crafting.order_item = function(room, number) record("order " .. number) return true end
dr.money.deposit_all = function() record("deposit all") return true end
dr.money.withdraw = function(amount) record("withdraw " .. amount) return true end
-- The zasele handoff (Brachius 2026-11-02): notes to Jang's zasele script; a
-- run with Jang running zasele scripts the game lines the waits see.
local notes_sent = {}
dr.workflow.send = function(name, text)
  notes_sent[#notes_sent + 1] = tostring(name) .. ": " .. tostring(text)
  if world.jang_running then return { sent = true, reason = "sent" } end
  return { sent = false, reason = "invalid_request" }
end
dr.workflow.drain = function()
  if world.notes and not world.notes_read then world.notes_read = true; return world.notes end
  return {}
end
dr.workflow.receive = function() return { reason = "timeout" } end
-- .gkaz: the saved flag; flag_when says when gkaz has saved it in this run.
local saved_vars = {}
dr.vars = {
  get = function(key)
    if key == "zasele_end_loop" and world.flag_when and world.flag_when() then return true end
    return saved_vars[key]
  end,
  set = function(key, value) saved_vars[key] = value; return true end,
}
dr.wait_regex = function(patterns, options)
  assert(options and options.scope == "line", "handoff waits go line by line")
  world.waits = (world.waits or 0) + 1
  if world.no_nod then return { reason = "timeout" } end
  local text = (world.wait_lines or {})[world.waits]
  if text == nil then error("PROBE_WAIT: nothing scripted for wait " .. world.waits .. " (" .. tostring(patterns[1]) .. ")", 0) end
  for index, pattern in ipairs(patterns) do
    if dr.match(pattern, text) then return { reason = "match", pattern_index = index, lines = { text } } end
  end
  error("PROBE_WAIT: '" .. text .. "' matches none of " .. table.concat(patterns, " | "), 0)
end
local watches = {}
dr.watch.add = function(name) watches[name] = false end
dr.watch.reset = function(name) watches[name] = false end
dr.watch.get = function(name) return watches[name] and { reason = "match" } or { reason = "pending" } end
local pushes = 0

-- What the game answers. Each command maps to a line (or a sequence).
local function answer_for(command)
  if command == "burgle recall" then
    return world.burgle_cooling and "You should wait at least 20 roisaen for the heat to die down."
      or "The heat has died down from your last caper."
  end
  if command == "get catrox ticket from my backpack" then
    -- Tickets exist only after the drop-off; Catrox hands the tools back.
    if (world.tickets or 0) > 0 then world.tickets = world.tickets - 1; return "You get a Catrox repair ticket from inside your backpack." end
    return "What were you referring to?"
  end
  -- Two tool sets (Brachius 2026-11-16): each set's tickets in its own container.
  if command == "get catrox ticket from my duffel bag" then
    if (world.duffel_tickets or 0) > 0 then world.duffel_tickets = world.duffel_tickets - 1; return "You get a Catrox repair ticket from inside your duffel bag." end
    return "What were you referring to?"
  end
  if command == "tap catrox ticket in my backpack" then
    if (world.tickets or 0) > 0 then return "You tap a Catrox repair ticket inside your backpack." end
    return "I could not find what you were referring to."
  end
  if command == "tap catrox ticket in my duffel bag" then
    if (world.duffel_tickets or 0) > 0 then return "You tap a Catrox repair ticket inside your duffel bag." end
    return "I could not find what you were referring to."
  end
  if command == "put my ticket in my backpack" then world.tickets = (world.tickets or 0) + 1; return "You put your ticket in your backpack." end
  if command == "put my ticket in my duffel bag" then world.duffel_tickets = (world.duffel_tickets or 0) + 1; return "You put your ticket in your duffel bag." end
  if command == "put my knitting needles in my duffel bag" then world.handed_back = false; return "You put your needles in your duffel bag." end
  if command == "touch my bracer" then return "Warm vapor swirls around your head in a misty halo, dissipating as you breathe it in." end
  -- Swap on the same task only (Brachius 2026-11-24): a first-set tool at
  -- Catrox is not in the backpack; first_away clears when the tickets go in.
  if world.first_away then
    local away = dr.captures("^get my (sewing needles|knitting needles|scissors) from my backpack$", command)
    if away and world.first_away[away[2]] then return "What were you referring to?" end
  end
  local tapped = dr.captures("^tap my (sewing needles|knitting needles|scissors) in my duffel bag$", command)
  if tapped then
    if (world.duffel_has or {})[tapped[2]] then return "You tap some " .. tapped[2] .. " inside your duffel bag." end
    return "I could not find what you were referring to."
  end
  -- Brachius 2026-11-07: the named give refused once, the ticket still in hand.
  if command == "give my ticket to catrox" and world.ticket_refused then
    world.ticket_refused, world.ticket_in_hand = false, true
    return "You don't need to specify the object - GIVE <person> assumes you mean to give the object in your right hand!"
  end
  if command == "give catrox" and world.ticket_in_hand then
    world.ticket_in_hand, world.handed_back = false, true
    return "You hand Catrox your ticket and are handed back some scissors with glaes cutting edges and decorative finger rings."
  end
  -- Ten loops on the first set (Brachius 2026-11-24): a repair not finished yet.
  if command == "give my ticket to catrox" and (world.not_ready or 0) > 0 then
    world.not_ready = world.not_ready - 1
    return "Catrox says, \"That isn't gonna be done for a while yet.\""
  end
  if command == "give my ticket to catrox" then world.handed_back = true; world.first_away = nil; return "Catrox takes your ticket and rummages around before he handed back some polished steel knitting needles." end
  if command == "put my burlap cloth in wide barrel" then world.cloth_bought = false; return "You put your cloth in the wide barrel." end
  if command == "put my knitting needles in my backpack" then world.handed_back = false; return "You put your needles in your backpack." end
  if command == "give catrox" and world.unscratched then
    return "Catrox shrugs and says, \"There isn't a scratch on that, and I'm not one to rob you.\""
  end
  if command == "stow cloth" and world.no_cloth then return "Stow what?  Type 'STOW HELP' for details." end
  if command == "give catrox" then
    world.gives = (world.gives or 0) + 1
    if world.gives % 2 == 1 then return "Catrox says, \"That will cost 308 Dokoras to repair.  Just give it to me again if you want, and I'll have it ready in 1 roisaen.\"" end
    -- The ticket counts once it is put in a container.
    return "You hand Catrox 308 Dokoras and he gives you back a repair ticket."
  end
  if command == "whistle for dolphin transport" then world.title = SOUTH_DOCK; world.island_steps = 0; return "[Andreshlew, South Dock]" end
  if command == "go corral" then world.title = CROSSING; return "[The Crossing Docks, South End]" end
  if command == "ask zasele for task" and world.combat_once then
    world.combat_once, world.combat_seen = false, true
    return "You cannot do that while focusing on combat!"
  end
  if command == "drop my shard" then world.shard_in_hand = false; return "You drop a rose quartz shard." end
  if command == "ask zasele for task" and world.already_once then
    world.already_once = false
    return "Seamstress Zasele looks at you and says, \"You are already on a task.  Please complete that task, or you may ask to cancel the job by asking me FOR TASK CANCEL.\""
  end
  if command == "ask zasele for task" then
    world.asks = world.asks + 1
    if world.asks == 1 then return "Zasele says, \"I am sorry, you must wait a while before I can give you another task.\"" end
    return "Zasele says, \"Let me know if you agree by typing ACCEPT TASK, and I will explain.\""
  end
  if command == "accept task" then return "[You can check your progress with the TASK verb.]" end
  -- Brachius 2026-11-01: a half-made netting stowed by an older stop.
  if world.unfinished_bag and dr.match("^get \\w+ netting from my backpack", command) then
    world.unfinished_bag, world.netting_in_hand = false, true
    return "You get some unfinished burlap reinforced netting from inside your backpack."
  end
  if dr.match("^tap (\\w+) netting in my backpack", command) then
    local ordinal = dr.captures("^tap (\\w+) netting", command)[2]
    local n = ({ first = 1, second = 2, third = 3, fourth = 4, fifth = 5, sixth = 6 })[ordinal] or 99
    if n <= world.netting_made then return "You tap some reinforced cloth netting inside your backpack." end
    if world.unfinished_bag and n == world.netting_made + 1 then
      return "You tap some unfinished burlap reinforced netting inside your hitman's backpack."
    end
    return "What were you referring to?"
  end
  -- A rope task with "some bundling rope" in the pack (Brachius 2026-11-01):
  -- bare "rope" answers to it; "reinforced rope" never does.
  if world.rope then
    if dr.match("^tap \\w+ reinforced rope in my backpack", command) then
      local n = ({ first = 1, second = 2, third = 3, fourth = 4, fifth = 5, sixth = 6 })[dr.captures("^tap (\\w+)", command)[2]] or 99
      if n <= (world.ropes or 0) then return "You tap a coil of burlap reinforced rope inside your backpack." end
      return "What were you referring to?"
    end
    if dr.match("^tap \\w+ rope in my backpack", command) then return "You tap some bundling rope inside your backpack." end
    if command == "push my rope with my needles" then
      pushes = pushes + 1
      if pushes % 3 == 0 then
        world.ropes = (world.ropes or 0) + 1
        return "Applying the final touches, you complete working on a coil of burlap reinforced rope."
      end
      return "Roundtime: 8 sec."
    end
    if command == "give my reinforced rope to zasele" then
      world.ropes = world.ropes - 1
      if world.ropes > 0 then return "Zasele takes the rope and says, \"Thank you, but more are needed.\"" end
      return "Zasele hands you a woven sack."
    end
    if command == "give my rope to zasele" then error("GAVE_BUNDLING_ROPE", 0) end
  end
  -- Knitting (Brachius 2026-11-01): only "knit my needles"; the game's
  -- push suggestion is ignored, and "push my needles" is never sent.
  if world.knit then
    if dr.match("^tap \\w+ outfit in my backpack", command) then return "What were you referring to?" end
    -- Tirax 2026-11-01: the half-made outfit on needles stowed in the bag,
    -- needing only the cast (his analyze, word for word).
    if command == "analyze my knitting needles" then
      if world.knit_on_needles then
        return "You analyze both the needles and an unfinished knitted wool outfit on them.  You analyze every minute detail of the knitted outfit and smile knowingly to yourself (6/6).  "
          .. (world.knit_refuses and "" or "The outfit's needles must be cast to finish binding the knit yarn.  ")
          .. "You estimate that it is very nearly done.  Roundtime: 4 sec."
      end
      return "You analyze every minute detail of the knitting needles and smile knowingly to yourself (6/6).  Roundtime: 4 sec."
    end
    if command == "knit my needles" and world.knit_refuses then
      return "The needles doesn't appear suitable for working on an unfinished knitted wool outfit."
    end
    if command == "knit my yarn with my needles" then
      return "First, you tie a slip knot in your yarn and then start casting it onto your knitting needles.  Roundtime: 8 sec."
    end
    if command == "knit my needles" then
      world.knits = (world.knits or 0) + 1
      if world.knits % 3 == 1 then
        return "You wind your yarn over your knitting needles and create another row of stitches.  Next the needles must be pushed to add in some purl stitches.  Roundtime: 8 sec."
      elseif world.knits % 3 == 2 then
        return "Back and forth you move your knitting needles to catch and knit another row of yarn.  Roundtime: 8 sec."
      end
      return "Your hands a blur, each row knits together perfectly.  The garment is nearly complete and now must be cast off.  Roundtime: 8 sec."
    end
    if command == "cast my needles" then
      world.outfits = (world.outfits or 0) + 1
      return "Applying the final touches, you complete working on a knitted wool outfit.  Roundtime: 8 sec."
    end
    if command == "push my needles" or command == "turn my needles" then
      error("KNIT_ONLY: the knitting loop sent " .. command, 0)
    end
    if command == "get outfit from my backpack" then
      if (world.outfits or 0) > 0 then return "You get a knitted wool outfit from inside your backpack." end
      return "What were you referring to?"
    end
    -- Dehaka 2026-11-02: the named give refused once, the outfit still in hand.
    if command == "give my outfit to zasele" and world.give_refused then
      world.give_refused = false
      return "You don't need to specify the object - GIVE <person> assumes you mean to give the object in your right hand!"
    end
    if command == "give my outfit to zasele" or command == "give zasele" then
      world.outfits = world.outfits - 1
      if world.outfits > 0 then return "Zasele takes the outfit and says, \"Thank you, but more are needed.\"" end
      return "Zasele hands you a woven sack."
    end
  end
  if command == "study my instructions" then
    world.studies = (world.studies or 0) + 1
    if world.studies % 2 == 1 then return "[Study the instructions again to proceed.]" end
    return "Roundtime: 8 sec."
  end
  if command == "get burlap cloth from my backpack" then
    if not world.cloth_bought then return "What were you referring to?" end
    return "You get some burlap cloth from inside your backpack."
  end
  if command == "put my burlap cloth in my backpack" then world.cloth_bought = true; return "You put your cloth in your backpack." end
  if command == "cut my cloth with my scissors" then return "Roundtime: 8 sec." end
  if command == "push my netting with my needles" then
    -- Braxa 2026-11-25: the first push of the run finds the needles worn out.
    if world.worn_once then world.worn_once = false; return "The sewing needles is far too damaged to be used for that." end
    pushes = pushes + 1
    if pushes % 3 == 0 then
      world.netting_made = world.netting_made + 1
      world.netting_in_hand = false
      return "Applying the final touches, you complete working on some reinforced cloth netting."
    end
    return "Roundtime: 8 sec."
  end
  if command == "get netting from my backpack" then
    if world.netting_made > 0 then return "You get some reinforced cloth netting from inside your backpack." end
    return "What were you referring to?"
  end
  if command == "give my netting to zasele" then
    world.netting_made = world.netting_made - 1
    if world.netting_made > 0 then return "Zasele takes the netting and says, \"Thank you, but more are needed.\"" end
    if world.shard_on_sack then world.shard_on_sack, world.shard_in_hand = false, true end
    return "Zasele hands you a woven sack."
  end
  if command == "get woven sack from my backpack" then
    if world.sacks > 0 then world.sacks = world.sacks - 1; return "You get a woven sack from inside your backpack." end
    return "What were you referring to?"
  end
  -- Live wording (Brachius 2026-11-02): one pile per get, then "What were".
  if command == "get coin from my sack" then
    world.coins = (world.coins or 0) + 1
    if world.coins <= (world.coin_piles or 2) then return "You pick up 9 bronze Dokoras." end
    return "What were you referring to?"
  end
  if command == "put my sack in wide barrel" then
    if world.barrel_refuses then return "What were you referring to?" end
    return "You drop a woven sack in a wide barrel full of dark water."
  end
  -- A fresh untied pouch (Brachius 2026-11-01): one gem, then the game wants
  -- it tied before more go in.
  if command == "fill my blue pouch with my sack" and world.untied then
    world.fills = (world.fills or 0) + 1
    if not world.tied then
      return "You fill your blue gem pouch with 1 gem from your woven sack.  The blue gem pouch is too valuable to leave untied.  You'll need to tie it up before putting more gems inside."
    end
    return "You open your blue gem pouch and quickly fill it with gems from your woven sack, closing it quickly."
  end
  if command == "tie my blue pouch" and world.sack_runs_out then
    world.empty_ties = (world.empty_ties or 0) + 1
    return "Tie it off when it's empty?  Why?"
  end
  if command == "tie my blue pouch" and world.untied then world.tied = true; return "You tie up the blue gem pouch." end
  if command == "fill my blue pouch with my sack" then
    world.fills = (world.fills or 0) + 1
    -- Braxa 2026-11-02, word for word: a pouch already full.
    if world.fills == 1 then return "The blue gem pouch is too full to fit any more gems!" end
    return "You open your blue gem pouch and quickly fill it with gems from your woven sack, closing it quickly."
  end
  if command == "push my lump with my packet" then return "You push the lump to the side and tear off a claim notice from your packet.  After affixing the form securely to the lump, you record it on a deed for your records." end
  -- A long run (bin_once): one leftover copy binned per loop, the rest kept.
  if command == "put my instructions in wide barrel" and world.bin_once then world.binned = true; return "You drop your instructions in the wide barrel." end
  if command == "get instructions from my backpack" and world.bin_once then
    if world.binned then world.binned = false; return "What were you referring to?" end
    return "You get some instructions from inside your backpack."
  end
  if command == "get instructions from my backpack" then
    world.instructions = (world.instructions or 0) + 1
    -- Once per piece (five), once more for the barrel, then gone.
    -- Brachius 2026-11-01: crashed restarts used copies up, so they ran
    -- out on the fifth piece until Zasele gave more.
    local limit = 6
    if world.instructions_short and not world.asked_instructions then limit = 4 end
    if (world.instructions_short and world.asked_instructions) or world.end_at then limit = 99 end
    if world.instructions <= limit then return "You get some instructions from inside your backpack." end
    return "What were you referring to?"
  end
  -- Brachius 2026-11-02: no deed packet in the bag; one is bought at 44003.
  if command == "get packet from my backpack" and world.no_packet then return "What were you referring to?" end
  -- Brachius 2026-11-02: a spare thread checked at a sewing task's start.
  if command == "tap thread in my backpack" then
    if world.no_thread then return "I could not find what you were referring to." end
    return "You tap some cotton thread inside your backpack."
  end
  -- Yarn counted at a knitting task's start ("You count out 208 yards of
  -- material there", Brachius's paste); a fresh pile when short.
  if command == "get yarn from my backpack" and world.no_yarn then return "What were you referring to?" end
  if command == "count my yarn" then return "You count out " .. (world.yarn_yards or 400) .. " yards of material there" end
  if command == "combine" then return "You combine the yarn together." end
  if command == "drop my yarn" then return "You drop some wool yarn." end
  if command == "stow my yarn" then world.no_yarn = false; return "You put your yarn in your backpack." end
  if command == "ask zasele for instructions" then
    world.asked_instructions = true
    return "Seamstress Zasele frowns.  She holds up one of her signs while handing you some reinforced netting instructions:"
  end
  if command == "get rat-pelt leather from my backpack" then return "What were you referring to?" end
  -- The full pouch: the case is empty, so zastask NOGEMPOUCH buys two.
  if command == "remove my blue pouch" then return "You remove a blue gem pouch from your belt." end
  if command == "get blue pouch from my case" then return "What were you referring to?" end
  if command == "ask appraiser for blue pouch" then return "The appraiser hands you a blue gem pouch." end
  if command == "wear my blue pouch" then return "You attach a blue gem pouch to your belt." end
  if command == "tie my blue pouch" then return "You tie up the blue gem pouch." end
  -- The zasele handoff and Jang's sale (Brachius 2026-11-02; Jang's and
  -- Braxa's lines from the live handoff).
  if command == "rummage /C pouch in my haversack" then
    if (world.full_pouches or 0) > 0 then
      return "You rummage through a haversack and see " .. string.rep("a blue gem pouch, ", world.full_pouches - 1) .. "a blue gem pouch."
    end
    return "You rummage through a haversack and see a lumium shield."
  end
  if command == "put my blue pouch in my haversack" then world.full_pouches = (world.full_pouches or 0) + 1; return "You put your pouch in your haversack." end
  if command == "get my blue pouch from my haversack" then
    if (world.full_pouches or 0) > 0 then world.full_pouches = world.full_pouches - 1; return "You get a blue gem pouch from inside your haversack." end
    return "What were you referring to?"
  end
  if command == "give Jang" then return "Jang puts his pouch in his silk backpack." end
  if command == "nod Jang" or command == "nod Braxa" then return "You nod to " .. string.sub(command, 5) .. "." end
  if command == "accept" then return "You accept Braxa's offer and are now holding a purple gem pouch." end
  if dr.match("^sell my \\w+ pouch$", command) then return "The appraiser scrutinizes the contents of the gem pouch, then hands you 120 Kronars." end
  if dr.match("^drop my \\w+ pouch$", command) then return "You drop a gem pouch." end
  if command == "get lump from my woven sack" then world.lump_out = true; return "You get a lumium lump from inside your woven sack." end
  if command == "look in my sack" then return world.lump_out and "There is nothing in there." or ("In the woven sack you see " .. (world.sack or "a lumium lump") .. ".") end
  if command == "combine my cloth with my cloth" then return "You combine the bolts of cloth together." end
  if command == "rummage /C pouch in my case" then return "You rummage through a case and see a blue gem pouch, a blue gem pouch, a blue gem pouch, a blue gem pouch and a blue gem pouch." end
  if string.find(command, "get ", 1, true) == 1 then return "You get it." end
  if string.find(command, "put ", 1, true) == 1 or string.find(command, "stow ", 1, true) == 1 then return "You put it away." end
  if string.find(command, "exchange all", 1, true) == 1 then return "The clerk hands you some coins." end
  error("the probe has no answer for: " .. command)
end

local function match_answer(command, patterns, text)
  for index, pattern in ipairs(patterns) do
    if dr.match(pattern, text) then
      return { reason = "match", pattern_index = index, match = text, text = text,
               captures = dr.captures(pattern, text), lines = { text } }
    end
  end
  return { reason = "timeout", lines = { text } }
end
local unanswered = {}
-- A character whose crafting bag is a carryall (Dehaka, 2026-11-01): the
-- commands name the carryall; the world answers as for the backpack.
local function as_backpack(command)
  local first, last = string.find(command, "carryall", 1, true)
  if not first then return command end
  return string.sub(command, 1, first - 1) .. "backpack" .. string.sub(command, last + 1)
end
-- Other players' lines from the live pastes (Dehaka at the barrel while
-- Brachius filled, 2026-11-02). Live, a line read takes the FIRST line any
-- answer pattern matches, so no pattern may match one of these.
local STRANGERS = {
  "Maniac Dehaka just arrived.",
  "Dehaka gets some knitted outfit instructions from inside his leather carryall.",
  "Dehaka drops his outfit instructions in a wide barrel full of dark water.",
  "Dehaka gets a woven sack from inside his leather carryall.",
  "Dehaka picks up some copper coins.",
  "Dehaka opens his indigo gem pouch and quickly fills it with gems from his woven sack, closing it quickly.",
  "Dehaka gets some arzumodine cloth from inside his woven sack.",
  "Dehaka drops his woven sack in a wide barrel full of dark water.",
  "Dehaka gets a large packet of deed claim forms from inside his leather carryall.",
  "Dehaka pushes a cloth to the side and attaches a claim notice to it.",
  "Dehaka puts his packet in his leather carryall.",
  "Dehaka puts his deed in his duffel bag.",
  "Maniac Dehaka goes east.",
  "Braxa opens his purple gem pouch and quickly fills it with gems from his woven sack, closing it quickly.",
}
local stranger_matches = {}
support.command = function(command, patterns)
  record(command)
  for _, pattern in ipairs(patterns or {}) do
    for _, line in ipairs(STRANGERS) do
      if dr.match(pattern, line) then stranger_matches[#stranger_matches + 1] = command .. " <- " .. line end
    end
  end
  command = as_backpack(command)
  local text = answer_for(command)
  if patterns == nil or #patterns == 0 then return { reason = "match", kind = "success", text = text } end
  local result = match_answer(command, patterns, text)
  -- Live, an unmatched answer is a 15-second stall.
  if result.reason ~= "match" then unanswered[#unanswered + 1] = command end
  return result
end
local ISLAND = { "Andreshlew, Gate", "Andreshlew, Path", "Andreshlew, Square" }
-- The island loop is 36 moves long and ends back at the dock; Zasele is
-- three moves in. West/east to the barrel are not loop moves.
dr.command = function(command, patterns, options)
  record(command)
  options = options or {}
  -- The search for Zasele: Brachius's MOVE labels, one wait on the room text.
  local searching = type(patterns) == "table" and patterns[1] == "Seamstress Zasele"
  if searching then
    assert(not options.complete_on_prompt and not options.prompt_after and not options.complete_on_room,
           "a search move waits on the room text alone: " .. command)
  end
  if options.complete_on_room or searching then
    if command == "w" and world.title == SOUTH_DOCK then
      world.title = EXTENSION
    elseif command == "e" and world.title == EXTENSION then
      world.title = SOUTH_DOCK
    else
      world.island_steps = world.island_steps + 1
      local at = world.island_steps % 36
      world.npcs = {}
      world.cut_here = false
      if at == 0 then
        world.title = SOUTH_DOCK
      else
        world.title = ISLAND[(at % 3) + 1]
        -- Tirax 2026-11-02: a junk-filled room whose room list the game
        -- cut short, Zasele past the cut (only the room text shows her).
        if at == 3 and world.zasele_cut then world.cut_here = true
        elseif at == 3 then world.npcs = { { display_name = "Seamstress Zasele", noun = "Zasele" } } end
      end
    end
    if searching then
      -- 2026-11-04 Shrine Walk: someone arrives between the send and the room
      -- text; that line must not end the wait.
      local here = world.cut_here or #world.npcs > 0
      for _, line in ipairs({ "Vizier Emeshest just arrived.", "[" .. world.title .. "]",
                              "You also see a rock, a rock" .. (here and ", Seamstress Zasele" or "") .. " and a tent.",
                              "Also here: Vizier Emeshest.", "Obvious paths: south, west." }) do
        for index, pattern in ipairs(patterns) do
          if dr.match(pattern, line) then return { reason = "match", pattern_index = index, lines = { line } } end
        end
      end
      return { reason = "timeout", lines = {} }
    end
    return { reason = "room", lines = {} }
  end
  assert(options.complete_on_prompt == true, "block reads wait on the prompt: " .. command)
  if command == "task" then
    world.task_reads = world.task_reads + 1
    -- Alaint 2026-11-01: another player's line and prompt arrive before
    -- the journal; a read that ends on the first prompt sees only that.
    local stranger = "Larasa works her way into a lumium ring hauberk crafted from tempered links."
    if options.prompt_after == nil then return { reason = "prompt", lines = { stranger } } end
    -- Tirax 2026-11-01: 4 of 5 outfits handed in, the fifth on the needles.
    if world.knit_on_needles then
      if world.task_reads >= 2 then error("PROBE_END", 0) end
      return { reason = "prompt", lines = { stranger, "You look in your task journal and see the following entry:",
        "While visiting Andreshlew for the Hollow Eve festivities, Zasele has asked you to craft some items.  In particular, she wanted you to craft a knitted outfit and indicated that 5 would suffice.  So far, you have returned 4 to her.",
        "You have performed the following tasks:", "4689 crafting tasks" } }
    end
    if world.task_reads == 1 then
      return { reason = "prompt", lines = { stranger, "You are not currently on a task.",
        "You have performed the following tasks:", "4790 crafting tasks" } }
    end
    -- Pieces just made go straight to the turn-in (no re-read): the third
    -- read is the next task's.
    if world.task_reads >= (world.end_at or 3) then error("PROBE_END", 0) end
    if world.rope then
      return { reason = "prompt", lines = { stranger, "You look in your task journal and see the following entry:",
        "While visiting Andreshlew for the Hollow Eve festivities, Zasele has asked you to craft some items.  In particular, she wanted you to craft a coil of reinforced cloth rope and indicated that 5 would suffice.  So far, you have returned 0 to her.",
        "You have performed the following tasks:", "4670 crafting tasks" } }
    end
    if world.knit then
      return { reason = "prompt", lines = { stranger, "You look in your task journal and see the following entry:",
        "While visiting Andreshlew for the Hollow Eve festivities, Zasele has asked you to craft some items.  In particular, she wanted you to craft a knitted outfit and indicated that 2 would suffice.  So far, you have returned 0 to her.",
        "You have performed the following tasks:", "4790 crafting tasks" } }
    end
    return { reason = "prompt", lines = { stranger, "You look in your task journal and see the following entry:",
      "While visiting Andreshlew for the Hollow Eve festivities, Zasele has asked you to craft some items.  In particular, she wanted you to craft some reinforced cloth netting and indicated that 5 would suffice.  So far, you have returned " .. (world.returned or 0) .. " to her.",
      "You have performed the following tasks:", "4790 crafting tasks" } }
  end
  -- Jang 2026-11-02: another player's fill and prompt arrive before the
  -- character's own answer; a read that ends on the first prompt sees only
  -- that. The read must wait for its own first line (prompt_after), and
  -- that start line must match the character's own answer.
  local braxa = "Braxa opens his purple gem pouch and quickly fills it with gems from his woven sack, closing it quickly."
  local function own_reply(lines)
    if options.prompt_after == nil then return { reason = "prompt", lines = { braxa } } end
    -- Brachius 2026-11-02: without scope = "line" the game read tests the
    -- start line against everything since the send, "Maniac Dehaka just
    -- arrived." first, and the own line never counts: a 15 s stop.
    assert(options.scope == "line", "the own-answer read must go line by line: " .. command)
    assert(dr.match(options.prompt_after, lines[1]), "the start line misses the own answer: " .. lines[1])
    assert(not dr.match(options.prompt_after, braxa), "the start line takes another player's fill")
    table.insert(lines, 1, braxa)
    return { reason = "prompt", lines = lines }
  end
  if command == "look in my sack" then
    return own_reply({ world.lump_out and "There is nothing in there." or ("In the woven sack you see " .. (world.sack or "a lumium lump") .. ".") })
  end
  -- Jang's backpack: Braxa's two purple pouches, his own full green one,
  -- his suede training pouches and a black cloak (no black pouch).
  if command == "look in my backpack" then
    if world.backpack_sold then return own_reply({ "There is nothing in there." }) end
    world.backpack_sold = true
    return own_reply({ "In the silk backpack you see a purple gem pouch, a purple gem pouch, a suede gem pouch, a suede gem pouch, a green gem pouch and a black cloak." })
  end
  -- The fill is read to its prompt. Dehaka 2026-11-02: the pouch fills up
  -- partway through a sack; the "too full" line follows the fill line.
  if command == "fill my blue pouch with my sack" then
    if world.fills_up and not world.filled_up then
      world.filled_up = true
      return own_reply({
        "You open your blue gem pouch and quickly fill it with 1 gem from your woven sack, closing it quickly.",
        "The pouch is too full to fit any more, and will need to be sold before using it again." })
    end
    if world.sack_runs_out then return own_reply({ "There aren't any gems in the woven sack." }) end
    return own_reply({ answer_for(command) })
  end
  error("the probe has no block answer for: " .. command)
end

local ok, err = pcall(dr.activities.run, "zasele", { argv = {} })
if not (not ok and string.find(tostring(err), "PROBE_END", 1, true)) then
  local tail = {}
  for i = math.max(1, #sent - 60), #sent do tail[#tail + 1] = sent[i] end
  error("the loop should run until the probe ends it: " .. tostring(err) .. "\nlast sends: "
        .. table.concat(tail, " | ") .. "\nsteps=" .. tostring(world.island_steps), 0)
end

local function count(command)
  local n = 0
  for _, c in ipairs(sent) do if c == command then n = n + 1 end end
  return n
end
local function index_of(command, after)
  for i = (after or 0) + 1, #sent do if sent[i] == command then return i end end
  return nil
end
-- zastask's order: repair drop-off before the second trip (the turn-in),
-- sack before the next task, tickets collected after the corral.
local second_whistle = index_of("whistle for dolphin transport", index_of("whistle for dolphin transport"))
assert(count("give catrox") == 6 and count("withdraw 3 platinum") == 1, "three tools dropped at Catrox with bank coin: " .. count("give catrox"))
assert(count("get my sewing needles from my backpack") >= 1 and count("get my knitting needles from my backpack") >= 1
       and count("get my scissors from my backpack") >= 3, "needles, knitting needles and scissors go to Catrox, nothing else")
assert(count("put my ticket in my backpack") == 3 and count("stow my ticket") == 0, "the tickets are put in the backpack by name")
assert(index_of("give catrox") < second_whistle, "the drop-off comes before the turn-in trip")
assert(index_of("put my sack in wide barrel") < index_of("accept task", second_whistle), "the sack is opened before the next task is taken")
assert(count("give my ticket to catrox") == 3 and index_of("give my ticket to catrox") > index_of("go corral", second_whistle), "tickets collected after the corral")
assert(count("put my knitting needles in my backpack") >= 1, "the knitting needles go back in the backpack")
assert(count("whistle for dolphin transport") == 3, "three dolphin trips (one for the pouches): " .. count("whistle for dolphin transport"))
assert(count("go corral") == 3, "three corral trips (one for the pouches)")
assert(count("ask zasele for task") == 3, "cooldown once, then two tasks: " .. count("ask zasele for task"))
assert(count("accept task") == 2, "two tasks accepted")
-- taskzcloth FIVENETTING: five "order 8" pairs = five purchases (Brachius
-- 2026-11-01: the port bought one short and ran out on the last piece).
assert(count("order 8") == 5 and count("combine my cloth with my cloth") == 4 and count("withdraw 5 platinum") == 1,
       "FIVENETTING: five purchases, a combine after the second and after each one following, coin from the bank once: "
       .. count("order 8") .. "/" .. count("combine my cloth with my cloth"))
assert(index_of("withdraw 5 platinum") < index_of("order 8") and index_of("put my burlap cloth in my backpack") > index_of("order 8"), "bank, buy, the pile into the backpack")
assert(count("cut my cloth with my scissors") == 5 and count("push my netting with my needles") == 15, "five pieces, three pushes each")
assert(count("put my sewing needles in my backpack") == 5 and count("get my scissors from my backpack") == 6,
       "tools back in the backpack by name after each piece (scissors once more for Catrox)")
for _, c in ipairs(sent) do
  assert(not (string.find(c, "stow ", 1, true) == 1 and (string.find(c, "needles", 1, true) or string.find(c, "scissors", 1, true))),
         "a tool was bare-stowed: " .. c)
end
assert(count("give my netting to zasele") == 5, "all five pieces handed over")
local taps = 0
for _, c in ipairs(sent) do if string.find(c, "tap ", 1, true) == 1 and c ~= "tap thread in my backpack" then taps = taps + 1 end end
assert(count("tap thread in my backpack") == 1 and count("order 6") == 0, "spare thread checked once, none bought when there is some")
assert(count("look") == 0, "no LOOK where the room list is whole")
assert(taps == 1, "one tap per new task, none after crafting (Brachius 2026-11-01): " .. taps)
assert(count("get coin from my sack") == 3, "coins out until the sack has none")
assert(count("remove my blue pouch") == 1 and count("put my blue pouch in my haversack") == 1 and count("get blue pouch from my case") == 1,
       "the full pouch comes off into the haversack and the case is tried first")
assert(count("ask appraiser for blue pouch") == 2 and count("put my blue pouch in my case") == 1, "NOGEMPOUCH: two bought, one into the case")
assert(index_of("ask appraiser for blue pouch") < index_of("wear my blue pouch") and count("wear my blue pouch") == 1, "the second one is worn after the trip")
assert(count("fill my blue pouch with my sack") == 3 and index_of("tie my blue pouch") > index_of("fill my blue pouch with my sack", index_of("wear my blue pouch")),
       "the new pouch is filled, tied, and filled again: " .. count("fill my blue pouch with my sack"))
assert(count("push my lump with my packet") == 1 and count("put my deed in my duffel bag") == 1, "the lumium lump was deeded into the duffel bag")
assert(index_of("look in my sack", index_of("get lump from my woven sack")) < index_of("put my sack in wide barrel"), "the sack is looked in after the lump is out and before the barrel")
assert(count("put my sack in wide barrel") == 1 and count("put my instructions in wide barrel") == 1, "sack and instructions in the barrel")
assert(index_of("put my instructions in wide barrel") < index_of("get woven sack from my backpack"),
       "leftover instructions go in the barrel before any sack is opened (Alaint 2026-11-01)")
assert(index_of("w") and index_of("e", index_of("w")), "one west to the barrel and back east")
local kept_message = false
for _, line in ipairs(logs) do if string.find(line, "keeping the full pouch", 1, true) then kept_message = true end end
assert(kept_message, "with Jang not running zasele the full pouch is kept and said so")
assert(#walks >= 4 and walks[1] == 10190, "first walk is to the Crossing dock: " .. tostring(walks[1]))
local by_travel = 0
for _, room in ipairs(walks) do if room == "h249" then by_travel = by_travel + 1 end end
assert(by_travel >= 1, "back to the South Dock by travel (h249), not the rest of the loop")

-- The trash list (Brachius 2026-11-01): a trash sack goes in the barrel
-- unopened; a sack on neither list stops the script with it in hand.
local function rerun(sack, flags)
  world = { title = CROSSING, npcs = {}, players = "", island_steps = 0, task_reads = 0,
            netting_made = 0, cloth_bought = false, swapped = 0, sacks = 1, asks = 0, sack = sack }
  for key, value in pairs(flags or {}) do world[key] = value end
  sent, walks, notes_sent = {}, {}, {}
  return pcall(dr.activities.run, "zasele", { argv = {} })
end
ok, err = rerun("a bronze lump")
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the trash sack run should reach the probe end: " .. tostring(err))
assert(count("put my sack in wide barrel") == 1 and count("get lump from my woven sack") == 0
       and count("push my lump with my packet") == 0, "the bronze sack went in the barrel unopened")
ok, err = rerun("a copper lump")
assert(not ok and string.find(tostring(err), "unknown material in the sack: copper (In the woven sack you see a copper lump.)", 1, true),
       "a sack on neither list stops the script: " .. tostring(err))
assert(count("put my sack in wide barrel") == 0 and count("get lump from my woven sack") == 0, "the unknown sack stays in hand")
-- Exact names (Brachius 2026-11-01): trash "steel" takes a steel sack only;
-- keep "silversteel" never matches it, and blacksteel is on neither list.
-- Brachius 2026-11-01: "Stow what?" (no cloth left) and Catrox's "There
-- isn't a scratch on that" (no repair needed) move on at once, no stall.
unanswered = {}
ok, err = rerun("a steel nugget", { no_cloth = true, unscratched = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the steel sack run should reach the probe end: " .. tostring(err))
assert(count("give catrox") >= 1 and count("stow cloth") >= 1, "the run tried Catrox and the cloth stow: "
       .. count("give catrox") .. "/" .. count("stow cloth"))
assert(#unanswered == 0, "commands with no recognized answer (15 s stalls live): " .. table.concat(unanswered, " | "))
assert(count("put my sack in wide barrel") == 1 and count("get nugget from my woven sack") == 0, "the steel sack went in the barrel unopened")
-- Brachius 2026-11-01: "some heavy felt cloth" is felt; the weight is skipped.
ok, err = rerun("some heavy felt cloth")
assert(not ok and string.find(tostring(err), "unknown material in the sack: felt (", 1, true),
       "the weight word is skipped: " .. tostring(err))
-- Alaint 2026-11-01: "You are already on a task." goes back to make it.
unanswered = {}
ok, err = rerun("a bronze lump", { already_once = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the already-tasked run should reach the probe end: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
assert(count("cut my cloth with my scissors") == 5, "the missed task was made after Zasele's answer")
-- Brachius 2026-11-01: any dye goes in the barrel, whatever its colour words.
ok, err = rerun("some rust dye")
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the dye sack run should reach the probe end: " .. tostring(err))
assert(count("put my sack in wide barrel") == 1, "the dye sack went in the barrel")
ok, err = rerun("some deep forest green dye")
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "a many-word dye goes in the barrel too: " .. tostring(err))
-- Brachius 2026-11-01: a bundling rope in the pack is not a finished task
-- rope: the fresh rope task counts 0, buys cloth, and hands in only
-- reinforced rope.
ok, err = rerun("a bronze lump", { rope = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the rope run should reach the probe end: " .. tostring(err))
assert(count("tap first rope in my backpack") == 0 and count("tap first reinforced rope in my backpack") == 1,
       "counted reinforced rope only")
assert(count("order 8") == 2, "taskzcloth FIVEROPE: two purchases for the fresh rope task: " .. count("order 8"))
assert(count("give my reinforced rope to zasele") == 5 and count("give my rope to zasele") == 0,
       "five reinforced ropes handed in, never the bundling rope")

-- Brachius 2026-11-01: a fresh untied pouch takes one gem; the script ties it
-- right then and fills again, so no gem is left in the sack.
ok, err = rerun("a bronze lump", { untied = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the untied-pouch run should reach the probe end: " .. tostring(err))
local first_fill = index_of("fill my blue pouch with my sack")
local tie_at = index_of("tie my blue pouch", first_fill)
assert(first_fill and tie_at and index_of("fill my blue pouch with my sack", tie_at),
       "one gem, tie, then fill again")
assert(count("put my sack in wide barrel") == 1, "the sack went on to the barrel")

-- Dehaka 2026-11-02: the pouch fills up partway through a sack. It is
-- swapped and the fill goes again, so the rest of the gems go in the new
-- pouch and the sack goes on to the barrel.
ok, err = rerun("a bronze lump", { fills_up = true, fills = 1 })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the filled-up-pouch run should reach the probe end: " .. tostring(err))
local full_fill = index_of("fill my blue pouch with my sack")
local removed_at = index_of("remove my blue pouch", full_fill)
assert(full_fill and removed_at and index_of("wear my blue pouch", removed_at)
       and index_of("fill my blue pouch with my sack", index_of("wear my blue pouch", removed_at)),
       "filled up: the pouch is swapped, then the fill goes again")
assert(count("put my sack in wide barrel") == 1, "the sack went on to the barrel")
-- The last gems fill the pouch: the fresh one stays empty, the tie is refused
-- ("Tie it off when it's empty?  Why?"), and the run goes on (2026-11-04).
ok, err = rerun("a bronze lump", { fills_up = true, sack_runs_out = true, fills = 1 })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the empty-pouch tie run: " .. tostring(err))
assert(world.empty_ties == 1, "one tie tried on the empty pouch: " .. tostring(world.empty_ties))
assert(count("put my sack in wide barrel") == 1, "the sack went on to the barrel")

-- RESUME (Brachius 2026-11-01). A turn-in that stopped after 3 of 5: only 2
-- are made and handed in.
-- The cube touch (Brachius 2026-11-24): every item but the task's last.
settings["crafting.cube_armor_piece"] = "bracer"
ok, err = rerun("a bronze lump", { returned = 3 })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the part-turned-in run: " .. tostring(err))
assert(count("cut my cloth with my scissors") == 2 and count("give my netting to zasele") == 2,
       "two left to make and hand in: " .. count("cut my cloth with my scissors"))
assert(count("touch my bracer") == 1 and index_of("touch my bracer") < index_of("cut my cloth with my scissors"),
       "the bracer touched for the first of two, not the last: " .. count("touch my bracer"))
-- A stop mid-piece: the half-made netting and the needles still in hand.
-- It is finished first (no study, no cut), then the other four.
-- The pile was bought before the stop (Jang 2026-11-16): no bank, no ORDER.
ok, err = rerun("a bronze lump", { netting_in_hand = true, cloth_bought = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the mid-piece run: " .. tostring(err))
assert(count("order 8") == 0, "no cloth bought with the first netting in hand: " .. count("order 8"))
assert(index_of("push my netting with my needles") < index_of("cut my cloth with my scissors"),
       "the piece in hand is finished before any new cut")
assert(count("cut my cloth with my scissors") == 4 and count("give my netting to zasele") == 5,
       "one resumed, four new, five handed in: " .. count("cut my cloth with my scissors"))
-- Brachius 2026-11-01: two finished and one unfinished netting in the
-- bag. The unfinished one is not counted, it is taken out and finished,
-- then two new ones: five handed in.
ok, err = rerun("a bronze lump", { unfinished_bag = true, netting_made = 2 })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the unfinished-in-bag run: " .. tostring(err))
assert(index_of("get third netting from my backpack") and
       index_of("get third netting from my backpack") < (index_of("cut my cloth with my scissors") or 1e9),
       "the unfinished netting is taken out before any new cut")
assert(count("cut my cloth with my scissors") == 2 and count("give my netting to zasele") == 5,
       "two finished + one resumed + two new = five: cuts " .. count("cut my cloth with my scissors"))
-- The first netting stopped half-made in the bag: taken out and finished,
-- and no fresh pile bought for it (Jang 2026-11-16).
ok, err = rerun("a bronze lump", { unfinished_bag = true, netting_made = 0, cloth_bought = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the first-unfinished-in-bag run: " .. tostring(err))
assert(index_of("get first netting from my backpack") and count("order 8") == 0,
       "the first netting taken out, no cloth bought: orders " .. count("order 8"))
assert(count("give my netting to zasele") == 5, "one resumed + four new = five")
-- Tirax 2026-11-02: Zasele in a room the game's list cut short. The room text
-- of the move finds her; no LOOK anywhere.
unanswered = {}
ok, err = rerun("a bronze lump", { zasele_cut = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the cut-list run: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
assert(count("give my netting to zasele") == 5, "found her past the cut and handed in five")
assert(count("look") == 0, "no LOOK on the search: " .. count("look"))
-- Brachius 2026-11-02: a kept lumium lump and no deed packet: the lump stays
-- in hand, over to the Crossing, 4 platinum, order 15 at 44003, back to
-- the Dock Extension, then the push and the deed.
unanswered = {}
ok, err = rerun(nil, { no_packet = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the no-packet run: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
local lump_at = index_of("get lump from my woven sack")
local packet_order = index_of("order 15")
assert(lump_at and packet_order and packet_order > lump_at and index_of("withdraw 4 platinum", lump_at) < packet_order,
       "4 platinum withdrawn, then order 15, after the lump came out")
local walked_shop = false
for _, room in ipairs(walks) do if room == 44003 then walked_shop = true end end
assert(walked_shop, "walked to the packet shop 44003")
assert(index_of("push my lump with my packet") > packet_order and count("put my deed in my duffel bag") == 1,
       "the lump deeded with the new packet into the duffel bag")
assert(index_of("whistle for dolphin transport", packet_order) < index_of("push my lump with my packet"),
       "back over to the island before the push")
-- Brachius 2026-11-01: the instructions ran out on the fifth netting.
-- New ones from Zasele, the fifth made standing at her, all five handed
-- in (the old script went to hand in four and stopped).
unanswered = {}
ok, err = rerun("a bronze lump", { instructions_short = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the short-instructions run: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
local asked_at = index_of("ask zasele for instructions")
assert(asked_at and count("ask zasele for instructions") == 1, "Zasele asked once for instructions")
local cuts_after = 0
for i = asked_at + 1, #sent do if sent[i] == "cut my cloth with my scissors" then cuts_after = cuts_after + 1 end end
assert(cuts_after == 1 and count("cut my cloth with my scissors") == 5, "four at the lighthouse, the fifth at Zasele: after " .. cuts_after)
assert(count("give my netting to zasele") == 5 and index_of("give my netting to zasele") > asked_at,
       "all five handed in after the new instructions: " .. count("give my netting to zasele"))
assert(count("order 8") == 5, "no second cloth buy: " .. count("order 8"))
assert(count("touch my bracer") == 4, "four touches at the lighthouse, none for the last item made at Zasele: " .. count("touch my bracer"))
settings["crafting.cube_armor_piece"] = nil
-- .gka: held mid-errand, let through at the start of a round.
local saved_graceful = dr.graceful_requested
dr.graceful_requested = function() return "full" end
local finished_ok, outcome = rerun("a bronze lump")
dr.graceful_requested = saved_graceful
assert(finished_ok and type(outcome) == "table" and outcome.status == "graceful_stop",
       ".gka ends the run at a safe point: " .. tostring(outcome))
assert(count("task") == 0 and count("ask zasele for task") == 0, "stopped before the round began")

-- .gkaz (Brachius 2026-11-03): the task on hand is finished, handed in and the
-- sack processed, then the dolphin back and the tools from Catrox; no next
-- task. The flag is saved mid-task here, and just after the sack below.
local function gkaz_stopped(where)
  assert(count("give my netting to zasele") == 5, where .. ": the pieces are handed in")
  local barrel = index_of("put my sack in wide barrel")
  assert(barrel, where .. ": the sack is processed")
  local corral = index_of("go corral", barrel)
  assert(corral, where .. ": the dolphin back after the sack")
  local ticket = index_of("give my ticket to catrox", corral)
  assert(ticket and count("give my ticket to catrox") == 3, where .. ": the three tools back from Catrox after the ride")
  assert(index_of("accept task", barrel) == nil and count("accept task") == 1, where .. ": no next task taken")
  assert(index_of("ask zasele for task", barrel) == nil, where .. ": Zasele is not asked again")
  assert(world.task_reads == 2, where .. ": no third round: " .. tostring(world.task_reads))
end
local stop_ok, stopped = rerun("a bronze lump", { flag_when = function() return world.task_reads >= 2 end })
assert(stop_ok and type(stopped) == "table" and stopped.status == "graceful_stop",
       ".gkaz mid-task ends the run: " .. tostring(stopped))
gkaz_stopped("flag saved mid-task")
stop_ok, stopped = rerun("a bronze lump", { flag_when = function() return count("put my sack in wide barrel") > 0 end })
assert(stop_ok and type(stopped) == "table" and stopped.status == "graceful_stop",
       ".gkaz after the sack ends the run: " .. tostring(stopped))
gkaz_stopped("flag saved at the sack")
-- Brachius 2026-11-07: Catrox's named give refused once; "give catrox" hands
-- that ticket over and the other two go by name.
-- Brachius 2026-11-09, in the same run (the probe has one CPU slice): combat
-- blocks the ask for a task: back to the South Dock, 5 seconds there, then
-- Zasele found and asked again; a shard caught as the sack came is dropped
-- at the next walk, once.
stop_ok, stopped = rerun("a bronze lump", { ticket_refused = true, combat_once = true, shard_on_sack = true,
                                            flag_when = function() return world.task_reads >= 2 end })
assert(stop_ok and type(stopped) == "table" and stopped.status == "graceful_stop",
       "the refused ticket give still ends the run cleanly: " .. tostring(stopped))
local refused_at = index_of("give my ticket to catrox", index_of("go corral", index_of("put my sack in wide barrel")))
assert(refused_at and sent[refused_at + 1] == "give catrox", "give catrox right after the refused named give: " .. tostring(sent[(refused_at or 0) + 1]))
assert(count("give my ticket to catrox") == 3 and world.ticket_in_hand == false, "all three tickets handed in")
assert(world.combat_seen and world.walked_after_combat and world.waited_after_combat, "combat: to the dock, then 5 seconds")
local asked_again = index_of("ask zasele for task", world.walk_mark)
assert(asked_again, "Zasele asked again after the dock")
assert(count("drop my shard") == 1 and not world.shard_in_hand, "the shard dropped once: " .. count("drop my shard"))
-- No task at the start of a round: nothing to finish, no trip for a new one.
stop_ok, stopped = rerun("a bronze lump", { flag_when = function() return true end })
assert(stop_ok and type(stopped) == "table" and stopped.status == "graceful_stop",
       ".gkaz with no task ends the run: " .. tostring(stopped))
assert(count("whistle for dolphin transport") == 0 and count("ask zasele for task") == 0, "no trip for a new task")
-- A flag left by an earlier run means nothing: a new run clears it and works.
saved_vars.zasele_end_loop = true
ok, err = rerun("a bronze lump")
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "a leftover flag does not stop a new run: " .. tostring(err))
assert(saved_vars.zasele_end_loop == nil, "the leftover flag is cleared")

-- TWO TOOL SETS (Brachius 2026-11-16), six loops on the first set (Brachius
-- 2026-11-25): eight one-piece tasks in one run. Tasks 1-6 work with the
-- first set and leave nothing at Catrox; the sixth stop leaves the first
-- set's three tools. Task 7 works with the duffel set; at its stop Catrox
-- has not finished, so the ticket waits (no waiting at Catrox) and task 8
-- is the duffel's too. At the eighth stop the first set comes home and the
-- duffel's three tools are left. One stop per task; no tool is ever
-- bare-stowed.
local function no_bare_tool_stows()
  for _, c in ipairs(sent) do
    assert(not (string.find(c, "stow ", 1, true) == 1 and (string.find(c, "needles", 1, true) or string.find(c, "scissors", 1, true))),
           "a tool was bare-stowed: " .. c)
  end
end
local function logged(text)
  local n = 0
  for _, line in ipairs(logs) do if string.find(line, text, 1, true) then n = n + 1 end end
  return n
end
settings["activities.zasele_second_tool_container"] = "duffel bag"
unanswered = {}
logs = {}
ok, err = rerun("a bronze lump", { end_at = 10, returned = 4, not_ready = 1, bin_once = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the two-set run: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
assert(count("give my netting to zasele") == 8, "eight one-piece tasks handed in: " .. count("give my netting to zasele"))
assert(count("put my sewing needles in my backpack") == 6 and count("put my sewing needles in my duffel bag") == 2,
       "six tasks on the first set, two on the duffel set: "
       .. count("put my sewing needles in my backpack") .. "/" .. count("put my sewing needles in my duffel bag"))
assert(count("give catrox") == 12, "the first set's three, then the duffel's three, two gives each: " .. count("give catrox"))
assert(count("put my ticket in my backpack") == 4 and count("put my ticket in my duffel bag") == 3,
       "three first-set tickets plus the unfinished one put back; three duffel tickets: "
       .. count("put my ticket in my backpack") .. "/" .. count("put my ticket in my duffel bag"))
assert(count("give my ticket to catrox") == 4 and logged("not ready yet") == 1,
       "one unfinished ticket kept for the next stop, then all three collected: " .. count("give my ticket to catrox"))
local tenth = index_of("put my ticket in my backpack")
local first_left = 0
for i, c in ipairs(sent) do if c == "give my netting to zasele" and i < tenth then first_left = first_left + 1 end end
assert(first_left == 5, "the first set goes in at the sixth stop, after five turn-ins: " .. first_left)
assert(index_of("put my ticket in my duffel bag") > index_of("give my ticket to catrox", index_of("give my ticket to catrox")),
       "the duffel's tools go in only after the first set is home")
local catrox_stops = 0
-- A walk to Catrox while already there (the ticket hand-in) is no new stop.
for i, room in ipairs(walks) do if room == 13020 and walks[i - 1] ~= 13020 then catrox_stops = catrox_stops + 1 end end
assert(catrox_stops == 8, "one Catrox stop per task: " .. catrox_stops)
assert(world.tickets == 0 and world.duffel_tickets == 3, "the first set home, the duffel set at Catrox at the end")
assert(logged("loops on the first tool set: 5 of 6") == 1, "the loops on the first set are counted")
no_bare_tool_stows()
-- Worn needles (Braxa 2026-11-25): the first push of a first-set task says
-- "far too damaged". The needles go back to the backpack, the duffel's
-- come out, the piece is finished, and the first stop leaves the first
-- set at Catrox on its first loop.
unanswered = {}
logs = {}
ok, err = rerun("a bronze lump", { worn_once = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the worn-needles run: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
local first_push = index_of("push my netting with my needles")
local put_back = index_of("put my sewing needles in my backpack", first_push)
local duffel_get = index_of("get my sewing needles from my duffel bag", first_push)
assert(put_back and duffel_get and put_back < duffel_get
       and index_of("push my netting with my needles", duffel_get) == duffel_get + 1,
       "the worn needles went back and the duffel's took over the same piece")
assert(logged("far too damaged") == 1 and logged("the first tool set left at Catrox") == 1,
       "the first set went to Catrox at the first stop")
assert(world.tickets == 3, "the first set's three tickets in the backpack: " .. tostring(world.tickets))
no_bare_tool_stows()
-- A restart halfway through a netting made with the duffel set (the first
-- set's tickets in the backpack, all three of its tools at Catrox): the
-- needles in hand are found missing from the duffel bag, so they are the
-- duffel's and go back there; the scissors are tried in the backpack once
-- and come from the duffel bag. The stop collects the first set, then
-- leaves the duffel's three tools.
unanswered = {}
ok, err = rerun("a bronze lump", { netting_in_hand = true, cloth_bought = true, tickets = 3,
                                   first_away = { ["sewing needles"] = true, scissors = true, ["knitting needles"] = true } })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the two-set restart run: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
assert(index_of("push my netting with my needles") < (index_of("give my ticket to catrox") or 1e9), "nothing collected before the piece is finished")
assert(count("tap my sewing needles in my duffel bag") == 1, "the needles in hand checked once against the duffel bag")
assert(count("put my sewing needles in my duffel bag") == 5 and count("put my sewing needles in my backpack") == 0,
       "the duffel set finished the task: " .. count("put my sewing needles in my duffel bag"))
assert(count("get my scissors from my backpack") == 1 and count("get my scissors from my duffel bag") == 5,
       "the scissors tried once in the backpack, then the duffel's: " .. count("get my scissors from my backpack"))
assert(count("give my ticket to catrox") == 3 and world.tickets == 0 and world.duffel_tickets == 3,
       "the first set home, the duffel's three tools at Catrox")
no_bare_tool_stows()
-- A restart halfway through a netting made with the first set while the
-- duffel's sewing tools are at Catrox (their tickets in the duffel bag): the
-- needles in hand are the first set's, back to the backpack. The stop
-- collects the duffel's tools and leaves nothing (one loop of ten).
unanswered = {}
ok, err = rerun("a bronze lump", { netting_in_hand = true, cloth_bought = true, duffel_tickets = 2 })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the first-set restart run: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
assert(count("tap my sewing needles in my duffel bag") == 0, "a ticket in the duffel bag settles it with no tap")
assert(count("put my sewing needles in my backpack") == 5 and count("put my sewing needles in my duffel bag") == 0,
       "the first set finished the task: " .. count("put my sewing needles in my backpack"))
assert(count("give my ticket to catrox") == 2 and world.duffel_tickets == 0 and (world.tickets or 0) == 0
       and count("give catrox") == 0, "the duffel's tools home, nothing left at Catrox: tickets given "
       .. count("give my ticket to catrox") .. ", duffel " .. tostring(world.duffel_tickets) .. ", backpack "
       .. tostring(world.tickets) .. ", gives " .. count("give catrox"))
no_bare_tool_stows()
settings["activities.zasele_second_tool_container"] = ""
-- One set: worn needles are a loud stop naming them.
unanswered = {}
ok, err = rerun("a bronze lump", { worn_once = true })
assert(not ok and string.find(tostring(err), "far too damaged", 1, true), "one set, worn needles stop loudly: " .. tostring(err))

-- Dehaka 2026-11-01: the crafting bag is a carryall; no command may name
-- a backpack.
dr.crafting.bag = function() return "carryall" end
ok, err = rerun("a bronze lump")
dr.crafting.bag = function() return "backpack" end
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the carryall run should reach the probe end: " .. tostring(err))
local named_backpack, named_carryall = {}, 0
for _, c in ipairs(sent) do
  if string.find(c, "backpack", 1, true) then named_backpack[#named_backpack + 1] = c end
  if string.find(c, "carryall", 1, true) then named_carryall = named_carryall + 1 end
end
assert(#named_backpack == 0 and named_carryall > 10,
       "commands name the carryall, never a backpack: " .. table.concat(named_backpack, " | "))
dr.crafting.bag = function() return "" end
ok, err = rerun("a bronze lump")
dr.crafting.bag = function() return "backpack" end
assert(not ok and string.find(tostring(err), "no crafting bag is set", 1, true), "no bag set stops at start: " .. tostring(err))

-- Brachius 2026-11-01: a knitting task knits only, ignoring the push line.
unanswered = {}
ok, err = rerun("a bronze lump", { knit = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the knitting run should reach the probe end: " .. tostring(err))
assert(count("knit my needles") == 6 and count("push my needles") == 0 and count("turn my needles") == 0
       and count("cast my needles") == 2, "two outfits: three knits and one cast each, nothing else: "
       .. count("knit my needles") .. "/" .. count("cast my needles"))
assert(count("give my outfit to zasele") == 2, "both outfits handed over")
assert(count("analyze my knitting needles") == 0, "no analyze after the first round of a launch (Brachius 2026-11-01)")
assert(count("count my yarn") == 1 and count("order 13") == 0 and count("drop my yarn") == 0,
       "400 yards make two outfits: counted once, nothing bought")
-- Brachius 2026-11-02: 20 yards will not make two outfits (12 each): dropped,
-- a fresh pile bought before the first piece.
ok, err = rerun("a bronze lump", { knit = true, yarn_yards = 20 })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the short-yarn run: " .. tostring(err))
assert(count("drop my yarn") == 1 and count("order 13") == 4 and index_of("order 13") < index_of("knit my yarn with my needles"),
       "short yarn dropped and four purchases before the first knit: " .. count("order 13"))
-- No yarn at all: a pile bought, nothing dropped.
ok, err = rerun("a bronze lump", { knit = true, no_yarn = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the no-yarn run: " .. tostring(err))
assert(count("drop my yarn") == 0 and count("order 13") == 4 and count("count my yarn") == 0, "no yarn: one pile bought")
-- A sewing task with no spare thread: one bought (item 6) into the bag.
ok, err = rerun("a bronze lump", { no_thread = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the no-thread run: " .. tostring(err))
assert(count("order 6") == 1 and index_of("put my thread in my backpack") > index_of("order 6"), "one thread bought and put in the bag")
-- Tirax 2026-11-01: a launch with the fifth outfit on needles in the bag,
-- needing the cast. One analyze, one cast, no instructions, no yarn.
unanswered = {}
ok, err = rerun("a bronze lump", { knit = true, knit_on_needles = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the outfit-on-needles run: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
assert(count("analyze my knitting needles") == 1 and count("study my instructions") == 0
       and count("knit my yarn with my needles") == 0 and count("knit my needles") == 0 and count("cast my needles") == 1,
       "analyze once, cast at once, no study/yarn/knit: analyze " .. count("analyze my knitting needles")
       .. " study " .. count("study my instructions") .. " knit " .. count("knit my needles") .. " cast " .. count("cast my needles"))
assert(count("give my outfit to zasele") == 1, "the fifth outfit handed in")
-- A knit the game refuses ("doesn't appear suitable") casts instead.
unanswered = {}
ok, err = rerun("a bronze lump", { knit = true, knit_on_needles = true, knit_refuses = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the refused-knit run: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
assert(count("knit my needles") == 1 and count("cast my needles") == 1 and count("give my outfit to zasele") == 1,
       "one refused knit, then the cast: knit " .. count("knit my needles") .. " cast " .. count("cast my needles"))
-- Dehaka 2026-11-02: the game refused "give my outfit to zasele"; "give
-- zasele" hands the outfit in, and the next one goes the usual way.
unanswered = {}
ok, err = rerun("a bronze lump", { knit = true, give_refused = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the refused-give run: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
assert(count("give zasele") == 1 and count("give my outfit to zasele") == 2
       and index_of("give zasele") > index_of("give my outfit to zasele"),
       "refused give, then give zasele, then the second outfit: give zasele " .. count("give zasele")
       .. " named " .. count("give my outfit to zasele"))
-- Brachius 2026-11-01: "huge" and "log" in front are not part of the name.
ok, err = rerun("a huge orichalcum bar")
assert(not ok and string.find(tostring(err), "unknown material in the sack: orichalcum (", 1, true),
       "huge is skipped: " .. tostring(err))
ok, err = rerun("a log willow deed")
assert(not ok and string.find(tostring(err), "unknown material in the sack: willow (", 1, true),
       "log is skipped: " .. tostring(err))
ok, err = rerun("a large nickel nugget")
assert(not ok and string.find(tostring(err), "unknown material in the sack: nickel (", 1, true),
       "large is skipped: " .. tostring(err))
ok, err = rerun("a rock alabaster deed")
assert(not ok and string.find(tostring(err), "unknown material in the sack: alabaster (", 1, true),
       "rock is skipped: " .. tostring(err))
ok, err = rerun("a limb ash deed")
assert(not ok and string.find(tostring(err), "unknown material in the sack: ash (", 1, true),
       "limb is skipped: " .. tostring(err))
-- Elanthipedia's size words, one or two in front (Brachius 2026-11-01).
for sack, name in pairs({ ["a massive acenite nugget"] = "acenite", ["a small rock alabaster deed"] = "alabaster",
                          ["a thick log oak deed"] = "oak", ["a stick ash deed"] = "ash",
                          ["a colossal copper ingot"] = "copper" }) do
  ok, err = rerun(sack)
  assert(not ok and string.find(tostring(err), "unknown material in the sack: " .. name .. " (", 1, true),
         sack .. ": " .. tostring(err))
end
ok, err = rerun("a branch silverwood deed")
assert(not ok and string.find(tostring(err), "unknown material in the sack: silverwood (", 1, true),
       "branch is skipped: " .. tostring(err))
for _, size in ipairs({ "boulder", "pebble" }) do
  ok, err = rerun("a " .. size .. " marble deed")
  assert(not ok and string.find(tostring(err), "unknown material in the sack: marble (", 1, true),
         size .. " is skipped: " .. tostring(err))
end
ok, err = rerun("a blacksteel nugget")
assert(not ok and string.find(tostring(err), "unknown material in the sack: blacksteel", 1, true),
       "trash \"steel\" must not take blacksteel: " .. tostring(err))
assert(count("put my sack in wide barrel") == 0, "the blacksteel sack stays in hand")
ok, err = rerun("a pile of steel")
assert(not ok and string.find(tostring(err), "could not read the material name in the sack: In the woven sack you see a pile of steel.", 1, true),
       "a line with no known shape stops the script: " .. tostring(err))
assert(count("put my sack in wide barrel") == 0, "the unread sack stays in hand")

-- One name, however the game spells it (Brachius 2026-11-05).
for _, sack in ipairs({ "some black-leucro leather", "some rat-skin leather", "some rat-hide leather",
                        "some Grey-Scale leather" }) do
  ok, err = rerun(sack)
  assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), sack .. ": " .. tostring(err))
  assert(count("put my sack in wide barrel") > 0, sack .. " goes in the barrel")
end
-- A different name is still a stop: the whole name has to match.
for sack, name in pairs({ ["some cat-skin leather"] = "cat-skin", ["some ratskin leather"] = "ratskin",
                          ["some black leucro-hide leather"] = "black leucro-hide" }) do
  ok, err = rerun(sack)
  assert(not ok and string.find(tostring(err), "unknown material in the sack: " .. name .. " (", 1, true),
         sack .. ": " .. tostring(err))
  assert(count("put my sack in wide barrel") == 0, sack .. " stays in hand")
end
-- The keep list reads the same way, and keep comes first.
ok, err = rerun("some imperial-weave cloth")
assert(not string.find(tostring(err), "unknown material", 1, true), "imperial-weave is kept: " .. tostring(err))
assert(index_of("get cloth from my woven sack"), "the kept cloth comes out of the sack")

-- Brachius 2026-11-02: twelve coin piles (four metals, three currencies)
-- all come out before the fill; none left to ride the sack to the barrel.
ok, err = rerun("a bronze lump", { coin_piles = 12 })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the twelve-pile run: " .. tostring(err))
assert(count("get coin from my sack") == 13 and index_of("fill my blue pouch with my sack") > index_of("get coin from my sack"),
       "twelve piles and the empty answer before the fill: " .. count("get coin from my sack"))
-- A barrel that does not take the sack stops with the sack in hand,
-- before the next sack comes out of the bag.
ok, err = rerun("a bronze lump", { barrel_refuses = true })
assert(not ok and string.find(tostring(err), "put my sack in wide barrel got no known answer", 1, true),
       "a refused barrel stops: " .. tostring(err))
assert(count("get woven sack from my backpack") == 1, "no second sack out after the refused barrel")
-- The zasele handoff, giver side (Brachius 2026-11-02): two full pouches put
-- away before the start. Start note, the walk to the meeting room, ready
-- note, Jang's nod, each pouch given, the nod back.
unanswered = {}
local nods = {}
for i = 1, 10 do nods[i] = "Jang nods to you." end
ok, err = rerun("a bronze lump", { jang_running = true, full_pouches = 2, wait_lines = nods })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the giver handoff run: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
assert(notes_sent[1] == "Jang: zasele handoff start" and notes_sent[2] == "Jang: zasele handoff ready",
       "start, then ready: " .. table.concat(notes_sent, " | "))
local first_give = index_of("give Jang")
assert(first_give and index_of("give Jang", first_give) and index_of("nod Jang") > index_of("give Jang", first_give),
       "both pouches given, then the nod")
assert(count("rummage /C pouch in my haversack") == 1, "the full pouches are looked for once at the start")
assert(walks[1] == 10190, "to the meeting room first: " .. tostring(walks[1]))
for _, note in ipairs(notes_sent) do
  assert(not string.find(note, "handoff start kinds", 1, true) and note ~= "Jang: handoff start",
         "never the Master Train handoff's notes: " .. note)
end

-- Dehaka 2026-11-16: the notes go through but Jang never comes. One try at
-- the start of each round, none between pieces (it waited after every
-- strap, six times), and every note logs GrayDR's answer.
local saved_time = os.time
local clock = 0
os.time = function() clock = clock + 60; return clock end
logs = {}
ok, err = rerun("a bronze lump", { jang_running = true, full_pouches = 2, no_nod = true })
os.time = saved_time
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the no-show handoff run: " .. tostring(err))
local tries, first_piece, last_piece, between = 0, nil, nil, 0
for index, line in ipairs(logs) do
  if string.find(line, "making netting 1 of", 1, true) then first_piece = index end
  if string.find(line, "making netting 5 of", 1, true) then last_piece = index end
end
for index, line in ipairs(logs) do
  if string.find(line, "note 'zasele handoff start' to Jang: delivered (reason sent", 1, true) then
    tries = tries + 1
    if first_piece and last_piece and index > first_piece and index < last_piece then between = between + 1 end
  end
end
assert(first_piece and last_piece and between == 0, "no handoff try between pieces after a no-show: " .. between)
assert(tries == 3, "one try at the start of each of the three rounds: " .. tries)

-- Jang's side: Braxa's start and ready notes, two offers, Braxa's nod.
-- Then Finesse in the crafting room and every pouch in the backpack whose
-- color is on the Trading page list: the two purple and his own green;
-- the suede training pouches stay, and a black cloak is no black pouch.
local saved_character, saved_gemshop = dr.character, dr.services.normal_gemshop
local saved_active, saved_cast, saved_apply = dr.spells.active, dr.spells.cast, dr.configuration.apply_magic_cast_settings
dr.character = function() return "Jang" end
dr.services.normal_gemshop = function() return { room = 19302, npcs = { "appraiser" } } end
dr.spells.active = function() return {} end
dr.spells.cast = function(spell) record("cast " .. tostring(spell.name)) return true end
dr.configuration.apply_magic_cast_settings = function(value) return value end
settings.full_pouch_container = "backpack"
settings["activities.trading_train"] = {
  profit_pouch_adjectives = { "black", "purple", "green", "indigo" },
  finesse_spell = { name = "Finesse", abbrev = "fin", mana = 34 }, cast = {},
}
unanswered = {}
ok, err = rerun("a bronze lump", {
  notes = { { reason = "message", text = "zasele handoff start", source_owner = { character_id = "Braxa" } },
            { reason = "message", text = "zasele handoff ready", source_owner = { character_id = "Braxa" } } },
  wait_lines = { "Braxa offers you a purple gem pouch.  Enter ACCEPT to accept the offer or DECLINE to decline it.",
                 "Braxa offers you a purple gem pouch.  Enter ACCEPT to accept the offer or DECLINE to decline it.",
                 "Braxa nods to you." },
})
dr.character, dr.services.normal_gemshop = saved_character, saved_gemshop
dr.spells.active, dr.spells.cast, dr.configuration.apply_magic_cast_settings = saved_active, saved_cast, saved_apply
settings.full_pouch_container = "haversack"
settings["activities.trading_train"] = nil
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the Jang handoff run: " .. tostring(err))
assert(#unanswered == 0, "commands with no recognized answer: " .. table.concat(unanswered, " | "))
assert(index_of("nod Braxa") and count("accept") == 2 and count("put my pouch in my backpack") == 2
       and index_of("accept") > index_of("nod Braxa"), "nod, then two accepted into the backpack")
assert(#notes_sent == 0 or not string.find(table.concat(notes_sent, "|"), "Jang:", 1, true), "Jang sends no handoff notes")
local shop_walk
for i, room in ipairs(walks) do if room == 19302 then shop_walk = i; break end end
assert(shop_walk and walks[shop_walk - 1] == 204102 and walks[1] == 10190,
       "the handoff room, then the crafting room, then the gem shop: " .. table.concat(walks, ","))
assert(index_of("cast Finesse") and index_of("cast Finesse") > index_of("accept", index_of("accept"))
       and index_of("cast Finesse") < index_of("sell my purple pouch"), "Finesse after the handoff, before the first sale")
assert(count("sell my purple pouch") == 2 and count("sell my green pouch") == 1 and count("drop my purple pouch") == 2,
       "two purple and one green sold: " .. count("sell my purple pouch") .. "/" .. count("sell my green pouch"))
assert(count("sell my suede pouch") == 0 and count("sell my black pouch") == 0 and count("get my black pouch from my backpack") == 0,
       "no suede, no black")
assert(count("sell my gem pouch") == 0 and count("get my gem pouch from my backpack") == 0, "never 'gem pouch'")

-- Burgle after the sacks (Brachius 2026-11-05). No burgle room: nothing is asked.
assert(count("burgle recall") == 0, "no burgle room, no recall")
local real_run = dr.activities.run
dr.activities.run = function(name, context)
  if name ~= "burgle" then return real_run(name, context) end
  record("<burgle>")
  assert(world.title == CROSSING, "burgle starts from the Crossing, not " .. tostring(world.title))
  assert(context.cooldown_checked and support.has_arg(context, "start"), "burgle's start word and the recall already done")
  world.title = "Steelclaw Clan, Bailey"
  return { ok = true, status = "complete" }
end
settings["activities.burgle_room"] = { 2102001 }
-- Off cooldown: the sack, the recall at the dock, the ride, burgle, the ride
-- back, and only then the next task.
ok, err = rerun("a bronze lump")
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the burgle run: " .. tostring(err))
local sack_done = index_of("put my sack in wide barrel")
assert(sack_done and (index_of("burgle recall") or 0) > sack_done, "the recall comes after the sack")
local ride = index_of("go corral", index_of("burgle recall"))
local caper = ride and index_of("<burgle>", ride)
local ride_back = caper and index_of("whistle for dolphin transport", caper)
assert(ride_back, "the ride, burgle and the ride back: " .. table.concat(sent, " | "))
assert(index_of("ask zasele for task", sack_done) > ride_back, "the next task comes after burgle")
-- On cooldown: one recall at the dock, no ride, straight to the next task.
ok, err = rerun("a bronze lump", { burgle_cooling = true })
assert(not ok and string.find(tostring(err), "PROBE_END", 1, true), "the cooldown run: " .. tostring(err))
sack_done = index_of("put my sack in wide barrel")
assert(count("<burgle>") == 0 and index_of("burgle recall") > sack_done, "cooldown: no burgle")
assert(index_of("ask zasele for task", sack_done) < index_of("go corral", sack_done), "cooldown: no ride first")
-- .gkaz ends the run at the sack: no burgle.
stop_ok, stopped = rerun("a bronze lump", { flag_when = function() return count("put my sack in wide barrel") > 0 end })
assert(stop_ok and stopped.status == "graceful_stop", ".gkaz with a burgle room: " .. tostring(stopped))
assert(count("burgle recall") == 0 and count("<burgle>") == 0, ".gkaz: no burgle")
-- .gkaz saved during burgle stops at the Crossing, not on the island.
stop_ok, stopped = rerun("a bronze lump", { flag_when = function() return count("<burgle>") > 0 end })
assert(stop_ok and stopped.status == "graceful_stop", ".gkaz during burgle: " .. tostring(stopped))
assert(index_of("whistle for dolphin transport", index_of("<burgle>")) == nil, ".gkaz during burgle: no ride back")
dr.activities.run = real_run
settings["activities.burgle_room"] = nil

-- No answer pattern anywhere in the run may take another player's line.
assert(#stranger_matches == 0, "answer patterns that take another player's line: " .. table.concat(stranger_matches, " | "))

dr.log = real_log
dr.log("zasele-behavior-probe: ok")
