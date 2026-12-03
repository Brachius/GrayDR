-- dr.combat_engine — the CombatTrainer orchestrator (.lic 4579-4914 +
-- the 6617-6679 before_dying/entry tail), 2026-08-19 combat port.
--
-- FIDELITY CONTRACT: same rules as 62-65.
--
-- Decisions (recorded in PORT-STATE):
-- - The plugin registry is an explicit table of named hook FUNCTIONS
--   (no respond_to? metaprogramming; a plugin is {hook_name = fn, ...}).
--   fire_hook: first non-nil answer wins, false counts, errors isolated
--   (debug-echoed); notify_hook: all plugins, isolated. combat_tick's
--   Ruby :break symbol is the Lua string "break". Hook args are
--   positional (trainer/game_state/counter; room_id/type).
--   Plugin FILE discovery (custom/combat-trainer-plugin-*.rb) is a Lich
--   mechanism — registration is the seam; loading is designed at the
--   hunt/manifest sitting.
-- - Runner args (.lic set_args wrote onto the settings object): engine
--   settings are read-only, so options override the GameState FIELDS
--   post-construct (construct_mode/undead_mode/innocence_mode/
--   dance_threshold/retreat_threshold) — net-identical.
-- - $debug_mode_ct = UserVars.combat_trainer_debug || settings.debug:
--   dr.vars "combat_trainer_debug" or options.debug, mirrored onto the
--   combat modules' debug fields.
-- - stop_script('tendme') -> dr.scripts.stop("tendme") (native).
-- - before_dying -> dr.on_stop registered by engine.run (NOT at library
--   load — libraries load into every script). The .lic 6622
--   `if XMLData.prepared_spell` is ALWAYS truthy ('None' string), so
--   the release-spell fires on every teardown — verbatim quirk.
-- - TEND SEAM implemented here per the recorded design: run_tendme =
--   dr.activities.run("tendme") (synchronous same-coroutine, the
--   wait_for_script_to_complete equivalent); tendme_running = constant
--   false; has_tendable_bleeders scans dr.health.check().bleeders with
--   healme.lua's proven tendable() rule; bind_wound = verbatim
--   DRCH.bind_wound (common-healing.rb:356-377).
--
-- Load order: after 62/63/64/65.

dr.combat_engine = dr.combat_engine or {}
local engine = dr.combat_engine

local equipment = dr.equipment
local combat_state = dr.combat_state
local flags = dr.combat_state.flags
local processes = dr.combat_processes

local function arcana()
  if dr.combat_arcana == nil then
    error("combat-engine: dr.combat_arcana is not loaded", 0)
  end
  return dr.combat_arcana
end

local function debug_enabled()
  return dr.combat_engine.debug == true or dr.combat_state.debug == true
end

local function debug(text)
  local line = "[combat-engine] " .. text
  dr.combat_state.debug_log(line)
  if debug_enabled() then dr.log(line) end
end

-- The one door (lib/05-command-door.lua). With arms: the caller's own
-- patterns, the matched SUBSTRING back, '' on timeout (DRC.bput's
-- contract, chunked under the engine cap). Without arms: a registry
-- send — data/command-messages.yaml supplies the answers and a missing
-- one is a FATAL stop.
local function exchange(command, arms, opts)
  opts = opts or {}
  dr.spells.hold_for_autocast()
  if arms == nil then
    local result = dr.command(command)
    return result.match or ""
end
dr.wait_roundtime()
local result = dr.command(command, equipment.chunk_arms(arms), {
  scope = "line", case_insensitive = true, complete_on_prompt = false,
  timeout_ms = math.floor((opts.timeout_seconds or 15) * 1000 + 0.5),
})
if result.reason == "match" then
  return result.match or ""
elseif result.reason == "timeout" and not opts.suppress_no_match then
  dr.log("No match was found after " .. tostring(opts.timeout_seconds or 15)
         .. " seconds for command '" .. command .. "'")
elseif result.reason == "blocked" then
  error("FATAL: '" .. command .. "' " .. tostring(result.error), 0)
end
return ""
end

local function interp(value)
  if value == nil then return "" end
  return tostring(value)
end

local function flatten(...)
  local arms = {}
  for _, family in ipairs({ ... }) do
    if type(family) == "table" then
      for _, pattern in ipairs(family) do arms[#arms + 1] = pattern end
    else
      arms[#arms + 1] = family
    end
  end
  return arms
end

local function match_any(patterns, text)
  if text == nil or text == "" then return false end
  for _, pattern in ipairs(patterns or {}) do
    if dr.match(pattern, text) then return true end
  end
  return false
end

local function setting(key)
  -- One reader (63): a value the running GrayDR rejects is a hard stop.
  return combat_state.read_setting(key)
end

---------------------------------------------------------------------------
-- Plugin registry (CombatTrainer class-level, .lic 4695-4758).
---------------------------------------------------------------------------

engine.registered_plugins = {}

function engine.register_plugin(plugin)
  engine.registered_plugins[#engine.registered_plugins + 1] = plugin
  return engine.registered_plugins
end

-- Decision hook: first non-nil answer wins (false counts); errors are
-- isolated and debug-echoed.
function engine.fire_hook(hook_name, ...)
  for _, plugin in ipairs(engine.registered_plugins) do
    local hook = plugin[hook_name]
    if type(hook) == "function" then
      local ok, result = pcall(hook, ...)
      if ok then
        if result ~= nil then return result end
      elseif debug_enabled() then
        debug("Plugin error in " .. hook_name .. ": " .. tostring(result))
      end
    end
  end
  return nil
end

-- Notification hook: every implementing plugin runs; errors isolated.
function engine.notify_hook(hook_name, ...)
  for _, plugin in ipairs(engine.registered_plugins) do
    local hook = plugin[hook_name]
    if type(hook) == "function" then
      local ok, err = pcall(hook, ...)
      if not ok and debug_enabled() then
        debug("Plugin error in " .. hook_name .. ": " .. tostring(err))
      end
    end
  end
  return nil
end

-- Wire the AbilityProcess warhorn seam through the registry.
processes.warhorn_hooks.cooldown_active = function(room_id)
  return engine.fire_hook("warhorn_cooldown_active", room_id)
end
processes.warhorn_hooks.applied = function(room_id, kind)
  engine.notify_hook("warhorn_applied", room_id, kind)
end

---------------------------------------------------------------------------
-- Tend seam implementation (PORT-STATE open-item resolution).
---------------------------------------------------------------------------

-- common-healing-data.rb:242-259 (Regexp literals, own case).
local TEND_SUCCESS = {
  "You work carefully at tending", "You work carefully at binding",
  "That area has already been tended to", "That area is not bleeding",
}
local TEND_FAILURE = {
  "You fumble", "too injured for you to do that",
  "TEND allows for the tending of wounds", "^You must have a hand free",
}
local TEND_DISLODGE = {
  "^You \\w+ remove (a|the|some) (.*) from",
  "^As you reach for the clay fragment",
}

local function shared_trash_setting(primary, legacy)
  local value = tostring(setting(primary) or "")
  if value == "" then value = tostring(setting(legacy) or "") end
  return value
end

-- DRCH.bind_wound (common-healing.rb:356-377), verbatim.
local function bind_wound(body_part, person)
  person = person or "my"
  local result = exchange("tend " .. interp(person) .. " " .. interp(body_part),
                      flatten(TEND_SUCCESS, TEND_FAILURE, TEND_DISLODGE))
  dr.wait_roundtime()
  if match_any(TEND_DISLODGE, result) then
    local capture =
      dr.captures("^You \\w+ remove (?:a|the|some) (.+) from", result)
    -- Only dispose the item the tend just removed, and only while it is
    -- in hand (the maze can clear hands the instant it drops; a blind
    -- dispose would GET a same-named item from a worn container) (.lic
    -- comment).
    if capture and equipment.in_hands(capture[2]) then
      dr.items.dispose_trash(capture[2], {
        worn_trashcan = shared_trash_setting(
          "character.trash_container", "worn_trashcan"),
        worn_trashcan_verb = shared_trash_setting(
          "character.trash_container_verb", "worn_trashcan_verb"),
      })
    end
    return bind_wound(body_part, person)
  elseif match_any(TEND_FAILURE, result) then
    return false
  end
  return true
end

-- healme.lua's proven tendable() rule (276-283) over check() bleeders
-- (Lich has_tendable_bleeders? scans the bleeders only).
local function has_tendable_bleeders()
  local health = dr.health.check()
  for _, wound in ipairs((health and health.bleeders) or {}) do
    local tendable = true
    if wound.kind == "parasite" or wound.kind == "lodged" then
      tendable = true
    elseif string.find(tostring(wound.body_part or ""), "skin", 1, true) then
      tendable = false
    else
      local rate = tostring(wound.rate or "")
      if rate == "" or string.find(rate, "tended", 1, true)
          or string.find(rate, "clotted", 1, true) then
        tendable = false
      else
        tendable = combat_state.skill_rank("First Aid")
          >= (tonumber(wound.skill_to_tend) or 99999)
      end
    end
    if tendable then return true end
  end
  return false
end

processes.tend.has_tendable_bleeders = has_tendable_bleeders
processes.tend.run_tendme = function()
  -- Synchronous same-coroutine run: the wait_for_script_to_complete
  -- equivalent.
  return dr.activities.run("tendme", {})
end
processes.tend.tendme_running = function() return false end
processes.tend.bind_wound = bind_wound

---------------------------------------------------------------------------
-- Orchestrator state.
---------------------------------------------------------------------------

engine.running = false
local stop_requested = false
local game_state = nil
local safety_process = nil
local combat_processes = nil
local process_map = nil
local kill_phase_start = nil
local loop_tick = 0.1

function engine.stop()
  debug("Received stop signal")
  stop_requested = true
end

function engine.game_state()
  return game_state
end

function engine.setup(options)
  flags.add("ct-spellcast",
    "(?i)^Your formation of a targeting pattern around .+ has completed\\.",
    "(?i)Your target pattern has finished forming around the area",
    "(?i)^You feel fully prepared to cast your spell\\.",
    "(?i)^Your spell pattern snaps into shape with little preparation!")
  flags.add("last-stance",
    "^Setting your Evasion stance to (\\d+)%,.*your Parry stance to (\\d+)%,.*your Shield stance to (\\d+)%.*?You have (\\d+) stance points left")

  exchange("stance set " .. interp(setting("default_stance")),
       { "(?i)Setting your" })

  stop_requested = false
  engine.running = true
  loop_tick = tonumber(setting("combat_trainer_loop_tick")) or 0.1
  local debug_mode = dr.vars.get("combat_trainer_debug") or options.debug
  dr.combat_state.debug = debug_mode and true or false
  dr.combat_processes.debug = dr.combat_state.debug
  dr.combat_arcana.debug = dr.combat_state.debug
  dr.combat_engine.debug = dr.combat_state.debug
  game_state = combat_state.new()
  -- Runner-arg overrides (recorded decision — see the header).
  if options.construct then game_state.construct_mode = true end
  if options.undead then game_state.undead_mode = true end
  if options.innocence then game_state.innocence_mode = true end
  if options.dance then game_state.dance_threshold = options.dance end
  if options.retreat then game_state.retreat_threshold = options.retreat end
  safety_process = processes.new_safety()
  combat_processes = engine.make_processes()
end

-- make_processes ORDER (.lic 4838-4849): setup, spell, pet, ability,
-- loot, manipulate (only if threshold), trainer, attack.
function engine.make_processes()
  process_map = {}
  local ordered = {}
  local function add(name, process)
    process_map[name] = process
    ordered[#ordered + 1] = process
  end
  add("setup", processes.new_setup())
  add("spell", processes.new_spell())
  add("pet", processes.new_pet())
  add("ability", processes.new_ability())
  add("loot", processes.new_loot())
  if setting("manipulate_threshold") then
    add("manipulate", processes.new_manipulate())
  end
  add("trainer", processes.new_trainer())
  add("attack", processes.new_attack())
  return ordered
end

-- get_process map ('loot' is consumed by hunt's at_box_limit check).
function engine.get_process(name)
  return process_map and process_map[name]
end

function engine.initialize(options)
  options = options or {}
  equipment.empty_hands()
  engine.setup(options)
  -- storage_containers are no longer opened here (Brachius 2026-09-20: scripts never open containers to recover; a closed container is a hard stop so the closer gets found).

  -- Notify plugins that the trainer is fully constructed and ready.
  engine.notify_hook("after_initialize", engine)
end

function engine.start_combat()
  equipment.empty_hands()
  engine.notify_hook("before_combat", engine, game_state)
  local tick = 0
  while true do
    dr.wait_roundtime()
    safety_process:execute(game_state)
    for _, process in ipairs(combat_processes) do
      if process:execute(game_state) then break end
    end
    tick = tick + 1
    -- Per-iteration plugin seam; "break" (Ruby :break) stops combat.
    if engine.fire_hook("combat_tick", engine, game_state, tick)
        == "break" then
      break
    end

    dr.wait_ms(math.floor(loop_tick * 1000))
    if game_state:done_cleaning_up() then
      debug("CombatTrainer::clean_up")
      engine.running = false
      dr.scripts.stop("tendme")
      break
    end
    if game_state:finish_killing() and kill_phase_start
        and os.time() - kill_phase_start > 120 then
      debug("Kill phase timed out after 120s, forcing cleanup")
      game_state:force_cleanup()
    end
    if stop_requested and not game_state:cleaning_up() then
      game_state:next_clean_up_step()
      if game_state:finish_killing() then kill_phase_start = os.time() end
      game_state:stop_weak_attacks()
      game_state:stop_analyze_combo()
    end
  end
  engine.notify_hook("after_combat", engine, game_state)
end

-- before_dying (.lic 6618-6663).
local BEFORE_DYING_FLAGS = {
  "using-corpse", "pouch-full", "pouch-needs-tie", "container-full",
  "ct-successful-skin", "ct-lodged", "ct-parasite", "ct-engaged",
  "active-mitigation", "ct-spelllost", "need-tkt-ammo", "ct-spellcast",
  "glyph-mana-expired", "ct-face-what", "ct-aim-failed",
  "ct-powershot-ammo", "ct-ranged-ammo", "ct-ranged-loaded",
  "ct-using-repeating-crossbow", "ct-ranged-ready", "ct-accuracy-ready",
  "ct-damage-ready", "ct-need-bless", "last-stance", "ct-regalia-expired",
  "ct-starlight-depleted", "ct-regalia-succeeded", "ct-germshieldlost",
  "ct-itemdropped", "ct-shock-warning", "ct-maneuver-cooldown-reduced",
  "ct-attack-out-of-range", "ct-battle-cry-not-facing",
  "ct-barbarian-whirlwind", "ct-barbarian-whirlwind-expired",
  "war-stomp-ready", "pounce-ready",
}

-- One teardown per trainer instance (session-5 hunt-sitting change,
-- recorded in PORT-STATE): Ruby's before_dying runs at combat-trainer
-- SCRIPT exit — once per hunt when hunting-buddy drives it, whether the
-- run completed or was killed. run() fires it at completion; dr.on_stop
-- covers kills; the guard keeps it to exactly one per run.
local teardown_done = false

-- Stop-safe combat hand restoration.  This deliberately does not call the
-- broad empty_hands()/stow_weapon() path: combat can be killed between a LOAD
-- receipt and the Lua assignment that records `game_state.loaded`, and the
-- generic path can send its first cleanup command while roundtime is active.
-- The held-item XML and one inventory receipt are authoritative here.  Every
-- command is gated by current roundtime, and a failed stow is repeated only
-- when that receipt established fresh roundtime (a causal state transition,
-- not a timed retry policy).
function engine.cleanup_held_combat_gear()
  local clean = true

  -- Reuse the same clear-magic -> dismiss-pet -> stow process methods used by
  -- a completed hunt.  External kill skips only the normal "finish one last
  -- creature" phase; it does not get a second equipment-cleanup design.
  local graceful, graceful_error = pcall(function()
    if game_state == nil or process_map == nil then return end
    game_state.clean_up_step = "clear_magic"
    if process_map.spell and game_state:finish_spell_casting() then
      process_map.spell:execute(game_state)
    end
    if process_map.pet and game_state:dismiss_pet() then
      process_map.pet:execute(game_state)
    end
    if process_map.setup and game_state:stowing() then
      process_map.setup:execute(game_state)
    end
    if not game_state:done_cleaning_up() then
      error("graceful cleanup state did not reach done", 0)
    end
  end)
  if not graceful then
    clean = false
    debug("combat graceful forced-stop cleanup failed: "
      .. tostring(graceful_error))
  end

  -- The one forced-stop-only addition: FIRE can place ammo on the floor before
  -- the killed coroutine reaches its normal recovery.  Ask the game once and
  -- stow only what it explicitly reports at this character's feet.  The same
  -- receipt also covers a THROW interrupted before the graceful stow step.
  dr.wait_roundtime()
  local inventory = dr.command("i", {
    "Use INVENTORY HELP for more options",
  }, {
    scope = "line",
    complete_on_prompt = false,
    timeout_ms = 10000,
  })
  if inventory.reason ~= "match" then
    clean = false
    debug("combat cleanup inventory receipt failed: "
      .. tostring(inventory.reason))
  else
    for _, line in ipairs(inventory.lines or {}) do
      local capture = dr.captures(
        "(?i)^\\s*Lying at your feet is (.+)\\.\\s*$", tostring(line))
      if capture then
        local noun = equipment.get_noun(tostring(capture[2]))
        dr.wait_roundtime()
        if noun == "" or not equipment.drci_put_away_item(noun, nil, 1) then
          clean = false
          debug("combat cleanup could not stow item at feet: "
            .. tostring(capture[2]))
        end
      end
    end
  end
  if game_state then game_state.loaded = false end
  return clean
end

function engine.teardown()
  if teardown_done then return end
  teardown_done = true
  if game_state and game_state.release_creature_claims then
    game_state:release_creature_claims()
  end
  dr.spells.release_cyclics(setting("cyclic_no_release"))
  arcana().shatter_regalia()
  if combat_state.warrior_mage() then
    for _, obj in ipairs((dr.field("room") or {}).object_roster
                         or {}) do
      if dr.match("fissure", tostring(obj.display_name or "")) then
        exchange("close fissure")
        break
      end
    end
  end
  -- .lic 6622 checks `if XMLData.prepared_spell`, but 'None' is truthy
  -- in Ruby so Lich fired this on every teardown. That is a Lich bug,
  -- not a behavior: only release when a spell is actually prepared
  -- (user directive 2026-08-22: no spell commands for non-casters).
  local prepared = dr.prepared_spell()
  if prepared ~= "" and prepared ~= "None" then
    exchange("release spell")
  end
  for _, name in ipairs(BEFORE_DYING_FLAGS) do
    flags.delete(name)
  end
  -- Let plugins release any resources they acquired.
  engine.notify_hook("cleanup", engine)
end

-- External kill/error path only.  A completed hunt reaches the trainer's
-- existing graceful cleanup state machine before engine.teardown(); it must not
-- receive this interrupt-recovery inventory sweep a second time.
function engine.stop_teardown()
  if teardown_done then return end
  local cleaned, cleanup_error = pcall(engine.cleanup_held_combat_gear)
  if not cleaned then
    debug("combat forced-stop cleanup failed safely: "
      .. tostring(cleanup_error))
  end
  engine.teardown()
end

-- The .lic set_args parser (arg_definitions 4769-4777): debug |
-- construct | undead | innocence | d<N> | r<N>. One implementation
-- shared by the standalone runner and hunt (session-5 move; hunting
-- info `args` lists pass through here too).
function engine.parse_script_args(arguments)
  local options = {}
  for _, argument in ipairs(arguments or {}) do
    local lowered = string.lower(tostring(argument))
    if lowered == "debug" then
      options.debug = true
    elseif lowered == "construct" then
      options.construct = true
    elseif lowered == "undead" then
      options.undead = true
    elseif lowered == "innocence" then
      options.innocence = true
    else
      local dance = dr.captures("(?i)^d(\\d+)$", tostring(argument))
      local retreat = dr.captures("(?i)^r(\\d+)$", tostring(argument))
      if dance then
        options.dance = tonumber(dance[2])
      elseif retreat then
        options.retreat = tonumber(retreat[2])
      end
    end
  end
  return options
end

-- The runner entry: teardown registration, construction, combat.
-- hunt calls run() once per hunting_info entry; on_stop registers once.
local on_stop_registered = false

function engine.run(options)
  options = options or {}
  -- Standalone combat-trainer owns its one fail-closed boundary. Hunt checks
  -- before it can travel into a creature room and passes the internal proof
  -- marker so the in-process trainer does not repeat the same query.
  if options.standard_gear_verified ~= true then
    equipment.ensure_standard_combat_gear()
  end
  if not on_stop_registered then
    dr.on_stop(engine.stop_teardown)
    on_stop_registered = true
  end
  teardown_done = false
  engine.initialize(options)
  -- SafetyProcess's stop chain: standalone supplies the combat stop; hunt
  -- additionally injects its outer stop callback.
  processes.safety.stop_combat = engine.stop
  engine.start_combat()
  -- Ruby: the combat-trainer script exits here and its before_dying
  -- runs before the caller continues.
  engine.teardown()
end

return engine
