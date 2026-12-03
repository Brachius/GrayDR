-- dr.combat_hunt — hunting-buddy.lic (full 730 lines) + the two
-- master-train handoff plugin files, 2026-08-19 combat port (session 5).
-- hunting-buddy IS `hunt`: the engine runs in-process (dr.combat_engine)
-- and the Ruby poll-separate-script monitor loop (.lic 578-672) is a
-- combat_tick plugin on it. NEVER Lich cross-script mechanisms.
--
-- FIDELITY CONTRACT: same rules as 62-66 — branch for branch in source
-- order; Ruby String bput arms carry (?i), Regexp arms keep their own
-- case; NilClass nil-flow reproduced at each site; simplicity is
-- intentional (grown, not designed).
--
-- Decisions (recorded in PORT-STATE, sitting-1 record + this header):
-- - Stop semantics: every monitor stop condition calls engine.stop()
--   (the graceful $COMBAT_TRAINER.stop mirror) and the monitor goes
--   INERT; hunt continues when engine.run returns (Ruby's stop + wait
--   loop collapse). combat_tick "break" is never returned for hunt's
--   own stops — it would skip the trainer's cleanup machine.
-- - DEVIATION: after_hunt fires after engine.run returns (Ruby fires
--   it between monitor-exit and $COMBAT_TRAINER.stop). Plugins only.
-- - health<threshold: fput 'avoid all' + fput 'exit', NO stop (Ruby's
--   loop keeps running until the logout kills it). Verbatim.
-- - Familiar-drag walk-back runs INSIDE the tick hook — the trainer
--   loop is suspended while the hook runs, which IS Ruby's
--   pause_script/walk/unpause_script.
-- - Timing is os.time-based: Ruby's counter (1s pause loop) becomes
--   elapsed seconds; the per-minute block fires when floor(elapsed/60)
--   advances INCLUDING minute 0 (Ruby fires it on the first
--   iteration); `clear` and the 30s $COMBAT_TRAINER.running race-wait
--   are dropped (in-process).
-- - First-zone-only find_hunting_room bug ported verbatim (contracts
--   §A; the .lic documents it in-source at 345-350).
-- - DRRoom.pcs mirror = last \w+ run of each player_roster
--   display_name (Lich strips titles/status the same way,
--   drdefs.rb:124-146); group_members = {} (the engine has no group
--   stream tracking — ENGINE GAP; solo-correct, the buddies flow uses
--   the friends list, not groups).
-- - bescort escort zones error loudly (companion-script seam); the
--   'buff'/'restock'/named-action scripts resolve per name through
--   dr.activities — a missing name MESSAGES AND CONTINUES, mirroring
--   wait_for_script_to_complete's verify_script bold-msg + no-handle
--   path (Lich never dies on a missing action script).
-- - Multi-file hunting_info (hunting_file_list / flex suffixes) is
--   config-migration work: this port reads settings.hunting_info as
--   the one merged list; the runner refuses script args loudly.
-- - $debug_mode_hunting -> dr.vars "hunting_buddy_debug".
-- - UserVars.friends/hunting_nemesis -> dr.vars "friends" /
--   "hunting_nemesis", WRITTEN at find_hunting_room entry.
-- - Handoff plugins: both registered here at load (Ruby glob-loads
--   them at script start); the external trigger is exported as
--   hunt.master_train_request_handoff_stop(); the cross-character
--   transport (dr.workflow) lands with the master-train port.
--
-- Load order: after 62/63/64/65/66 and 46-hunting-data.

dr.combat_hunt = dr.combat_hunt or {}
local hunt = dr.combat_hunt

local equipment = dr.equipment
local combat_state = dr.combat_state
local flags = dr.combat_state.flags
local engine = dr.combat_engine

local function debug_enabled()
  return dr.combat_hunt.debug == true
end

local function debug(text)
  local line = "[hunt] " .. text
  dr.combat_state.debug_log(line)
  if debug_enabled() then dr.log(line) end
end

local function message(text)
  dr.log(text)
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

-- Ruby interpolation: nil renders as "" (NilClass#to_s).
local function interp(value)
  if value == nil then return "" end
  return tostring(value)
end

-- Ruby "#{array}" renders inspect form: ["a", "b"].
local function render_list(list)
  if type(list) ~= "table" then return interp(list) end
  local parts = {}
  for _, value in ipairs(list) do
    parts[#parts + 1] = "\"" .. tostring(value) .. "\""
  end
  return "[" .. table.concat(parts, ", ") .. "]"
end

local function setting(key)
  -- One reader (63): a value the running GrayDR rejects is a hard stop.
  return combat_state.read_setting(key)
end

-- Ruby bare `pause` = 1 second (global_defs.rb:1399).
local function pause(seconds)
  dr.wait_ms(math.floor((seconds or 1) * 1000))
end

local function waitrt()
  dr.wait_roundtime()
end

-- Dormant DRCMM seam (65's pattern): loud error, never a silent skip.
local function moonmagic()
  if dr.moonmagic == nil then
    error("combat-hunt: dr.moonmagic is not built (moon settings need " ..
      "the moonwatch seam)", 0)
  end
  return dr.moonmagic
end

-- bleeding? = XMLData IconBLEEDING == 'y' (global_defs.rb:335).
local function bleeding()
  return dr.status("IconBLEEDING") == "y"
end

local function current_room_number()
  return tonumber(((dr.field("room") or {}).number)) or 0
end

local array_minus = combat_state.array_minus
local array_includes = combat_state.array_includes

-- Ruby Array#& used as (a & b).any? — first common element or nil.
local function first_common(list_a, list_b)
  for _, value in ipairs(list_a or {}) do
    if array_includes(list_b, value) then return value end
  end
  return nil
end

-- Ruby Array#flatten for the stop_on skill lists.
local function flatten_list(list, into)
  into = into or {}
  for _, value in ipairs(list or {}) do
    if type(value) == "table" then
      flatten_list(value, into)
    else
      into[#into + 1] = value
    end
  end
  return into
end

---------------------------------------------------------------------------
-- DRRoom mirrors.
---------------------------------------------------------------------------

-- DRRoom.pcs: bare character names. Lich's extract_pcs chain
-- (drdefs.rb:124-146): strip the status clause (PLAYER_STATUS), strip
-- the parenthetical, keep the last \w+ run (PLAYER_NAME) — so
-- "Empath Alaint who is sitting" -> "Alaint". Mirrored in full even
-- though the engine roster usually splits status_text off already.
local function room_pcs()
  local names = {}
  for _, player in ipairs(((dr.field("room") or {}).player_roster)
                          or {}) do
    local text = tostring(player.display_name or "")
    -- PLAYER_STATUS = / (who|whose body)? ?(has|is|appears|glows) .+/
    local status = dr.captures(
      "^(.*?) (?:who |whose body )?(?:has|is|appears|glows) .+$", text)
    if status then text = status[2] end
    -- PARENTHETICAL = / \(.+\)/
    local parenthetical = dr.captures("^(.*?) \\(.+\\)", text)
    if parenthetical then text = parenthetical[2] end
    local capture = dr.captures("(\\w+)$", text)
    if capture then names[#names + 1] = capture[2] end
  end
  return names
end

-- DRRoom.group_members: the Lich group pushStream has no engine
-- equivalent (ENGINE GAP, recorded) — empty list. Solo-correct;
-- groupmates in the room read as strangers to the room checks.
local function group_members()
  return {}
end

---------------------------------------------------------------------------
-- DRSkill mirrors (getxp via 63; skillsets + guild aliases verbatim,
-- drvariables.rb:90-186 — Ruby CONSTANT order, not sorted).
---------------------------------------------------------------------------

local SKILLSETS = {
  { name = "Armor", skills = { "Shield Usage", "Light Armor",
      "Chain Armor", "Brigandine", "Plate Armor", "Defending",
      "Conviction" } },
  { name = "Lore", skills = { "Alchemy", "Appraisal", "Enchanting",
      "Engineering", "Forging", "Outfitting", "Performance",
      "Scholarship", "Tactics", "Empathy", "Bardic Lore", "Trading",
      "Mechanical Lore" } },
  { name = "Weapon", skills = { "Parry Ability", "Small Edged",
      "Large Edged", "Twohanded Edged", "Small Blunt", "Large Blunt",
      "Twohanded Blunt", "Slings", "Bow", "Crossbow", "Staves",
      "Polearms", "Light Thrown", "Heavy Thrown", "Brawling",
      "Offhand Weapon", "Melee Mastery", "Missile Mastery",
      "Expertise" } },
  { name = "Magic", skills = { "Primary Magic", "Arcana", "Attunement",
      "Augmentation", "Debilitation", "Targeted Magic", "Utility",
      "Warding", "Sorcery", "Astrology", "Summoning", "Theurgy",
      "Inner Magic", "Inner Fire", "Lunar Magic", "Elemental Magic",
      "Holy Magic", "Arcane Magic" } },
  { name = "Survival", skills = { "Evasion", "Athletics", "Perception",
      "Stealth", "Locksmithing", "Thievery", "First Aid",
      "Outdoorsmanship", "Skinning", "Instinct", "Backstab",
      "Thanatology" } },
}

-- Every guild aliases only 'Primary Magic' (drvariables.rb:173-185).
local GUILD_SKILL_ALIASES = {
  ["Cleric"] = "Holy Magic",
  ["Necromancer"] = "Arcane Magic",
  ["Warrior Mage"] = "Elemental Magic",
  ["Thief"] = "Inner Magic",
  ["Barbarian"] = "Inner Fire",
  ["Ranger"] = "Life Magic",
  ["Bard"] = "Elemental Magic",
  ["Paladin"] = "Holy Magic",
  ["Empath"] = "Life Magic",
  ["Trader"] = "Lunar Magic",
  ["Moon Mage"] = "Lunar Magic",
}

local function lookup_alias(skill)
  if skill == "Primary Magic" then
    local aliased = GUILD_SKILL_ALIASES[combat_state.guild()]
    if aliased then return aliased end
  end
  return skill
end

local function getxp(skill)
  return combat_state.skill_xp(lookup_alias(skill))
end

-- DRSkill.getskillset: bucket scan of the alias-resolved name; nil for
-- unknown skills (Ruby result&.first).
local function getskillset(skill)
  local resolved = lookup_alias(skill)
  for _, skillset in ipairs(SKILLSETS) do
    if array_includes(skillset.skills, resolved) then
      return skillset.name
    end
  end
  return nil
end

---------------------------------------------------------------------------
-- DRC.check_encumbrance (common.rb:674-683) + ENC_MAP
-- (drvariables.rb:276-289, verbatim).
---------------------------------------------------------------------------

local ENC_MAP = {
  ["None"] = 0,
  ["Light Burden"] = 1,
  ["Somewhat Burdened"] = 2,
  ["Burdened"] = 3,
  ["Heavy Burden"] = 4,
  ["Very Heavy Burden"] = 5,
  ["Overburdened"] = 6,
  ["Very Overburdened"] = 7,
  ["Extremely Overburdened"] = 8,
  ["Tottering Under Burden"] = 9,
  ["Are you even able to move?"] = 10,
  ["It's amazing you aren't squashed!"] = 11,
}

-- DRStats.encumbrance mirror: the last parsed WORD (status messages
-- print the word; comparisons use the mapped number).
local encumbrance_word = nil

local ENCUMBRANCE_PATTERN = "(?:Encumbrance)\\s:\\s(.*)"

local function check_encumbrance()
  local result = exchange("encumbrance", { ENCUMBRANCE_PATTERN })
  local capture = dr.captures(ENCUMBRANCE_PATTERN, result)
  if capture then encumbrance_word = capture[2] end
  if encumbrance_word == nil then return nil end
  return ENC_MAP[encumbrance_word]
end

---------------------------------------------------------------------------
-- DRCT slice consumed by hunting-buddy (common-travel.rb).
---------------------------------------------------------------------------

-- DRCT.walk_to on the native travel service (the go2-monitor machinery
-- is engine-owned). nil target -> false (Ruby target_room.nil?).
local function walk_to(target_room)
  local room_number = tonumber(target_room)
  if room_number == nil then return false end
  return dr.travel.walk_to(room_number)
end

-- The native travel helper already verifies final shared room state. A failed
-- route must remain fatal here: waiting for a destination after walk_to
-- returned false stranded Braxa forever when one moth-area edge was
-- unsupported.
local function require_walk(target_room, purpose)
  local arrived, why = walk_to(target_room)
  if arrived ~= true then
    error("combat-hunt: travel to " .. tostring(purpose or "room")
          .. " " .. tostring(target_room) .. " failed: "
          .. tostring(why or "unknown travel failure"), 0)
  end
end

-- DRCT.ask_for_item? (111-120): ASK_SUCCESS /hands you/ +
-- ASK_FAILURE(4), Regexp arms, own case.
local ASK_SUCCESS = { "hands you" }
local ASK_FAILURE = {
  "does not seem to know anything about that",
  "All I know about",
  "To whom are you speaking",
  "Usage: ASK",
}

local function ask_for_item(room, name, item)
  walk_to(room)
  local result = exchange("ask " .. interp(name) .. " for " .. interp(item),
    { ASK_SUCCESS[1], ASK_FAILURE[1], ASK_FAILURE[2], ASK_FAILURE[3],
      ASK_FAILURE[4] })
  for _, pattern in ipairs(ASK_SUCCESS) do
    if dr.match(pattern, result) then return true end
  end
  return false
end

-- DRCT.find_empty_room (314-363), verbatim. The arrival wait after
-- walk_to has NO timeout in Ruby — kept.
local function find_empty_room(search_rooms, idle_room, predicate,
                               min_mana, strict_mana, max_search_attempts,
                               prioritize_buddies)
  min_mana = min_mana or 0
  max_search_attempts = max_search_attempts or math.huge
  local search_attempt = 0
  local check_mana = min_mana > 0
  local rooms_searched = 0
  while true do
    search_attempt = search_attempt + 1
    message("DRCT: Search attempt " .. search_attempt .. " of "
      .. interp(max_search_attempts) .. " to find a suitable room.")
    local found_empty = false
    for _, room_id in ipairs(search_rooms) do
      require_walk(room_id, "hunting room")

      rooms_searched = rooms_searched + 1

      local suitable_room
      if prioritize_buddies and rooms_searched <= #search_rooms then
        local pcs = room_pcs()
        local friends = dr.vars.get("friends") or {}
        local nemesis = dr.vars.get("hunting_nemesis") or {}
        suitable_room = first_common(pcs, friends) ~= nil
          and first_common(pcs, nemesis) == nil
        if rooms_searched == #search_rooms
            and first_common(pcs, friends) == nil
            and first_common(pcs, nemesis) == nil then
          message("DRCT: Reached last room in list, and found no "
            .. "buddies. Retrying for empty room.")
          return find_empty_room(search_rooms, idle_room, predicate,
            min_mana, strict_mana, max_search_attempts, false)
        end
      else
        if predicate then
          suitable_room = predicate(search_attempt)
        else
          suitable_room =
            #array_minus(room_pcs(), group_members()) == 0
        end
      end
      if suitable_room and check_mana
          and not (combat_state.moon_mage() or combat_state.trader()) then
        found_empty = true
        local mana = dr.combat_arcana.perc_mana()
        suitable_room = mana ~= nil and mana >= min_mana
      end
      if suitable_room then return true end
    end

    if found_empty and check_mana and not strict_mana then
      check_mana = false
      message("DRCT: Empty rooms found, but not with the right mana. "
        .. "Going to use those anyway.")
    else
      check_mana = min_mana > 0

      if idle_room and search_attempt < max_search_attempts then
        local idle_target = idle_room
        if type(idle_room) == "table" then
          idle_target = idle_room[math.random(#idle_room)]
        end
        require_walk(idle_target, "hunting waiting room")
        local wait_time = math.random(20, 40)
        message("DRCT: Failed to find an empty room, pausing "
          .. wait_time .. " seconds.")
        pause(wait_time)
      else
        message("DRCT: Failed to find an empty room, stopping the "
          .. "search.")
        return false
      end
    end
  end
end
hunt.find_empty_room = find_empty_room

---------------------------------------------------------------------------
-- Plugin registry (HuntingBuddy class-level, .lic 5-53): 66 semantics —
-- explicit tables of named hook functions, first non-nil wins for
-- decision hooks (false counts), pcall isolation, positional args.
---------------------------------------------------------------------------

hunt.registered_plugins = {}

function hunt.register_plugin(plugin)
  hunt.registered_plugins[#hunt.registered_plugins + 1] = plugin
  return hunt.registered_plugins
end

function hunt.fire_hook(hook_name, ...)
  for _, plugin in ipairs(hunt.registered_plugins) do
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

function hunt.notify_hook(hook_name, ...)
  for _, plugin in ipairs(hunt.registered_plugins) do
    local hook = plugin[hook_name]
    if type(hook) == "function" then
      local ok, err = pcall(hook, ...)
      if not ok and debug_enabled() then
        debug("Plugin error in " .. hook_name .. ": " .. tostring(err))
      end
    end
  end
end

---------------------------------------------------------------------------
-- HuntingBuddy state (initialize, .lic 57-126).
---------------------------------------------------------------------------

-- Per-run stop state. ONE record of why a hunt ended (hunt_stop_reason)
-- and one of what the pre-hunt phase decided (prehunt_result_reason);
-- both are reset at the top of hunt.run, the single reset point. Ruby's
-- separate @stopped_for_bleeding was a second copy of the "bleeding"
-- reason and was retired 2026-09-02: it was never cleared, so after one
-- real bleeding stop every later hunt in the same actor stopped at its
-- first tick (Tirax, 25 hunts in a row). Ruby's my_room_claim /
-- need_relocation attrs had no writer or reader here and are gone too.
hunt.hunt_stop_reason = nil
hunt.prehunt_result_reason = nil

-- The Ruby attr_readers (settings/hunting_data/hunting_zones/
-- hunting_info) — plugin-facing surface.
function hunt.settings()
  return dr.settings
end

function hunt.hunting_data()
  return dr_hunting_data or {}
end

function hunt.hunting_zones()
  return (dr_hunting_data or {}).hunting_zones or {}
end

local stop_hunting_requested = false
local next_hunt_requested = false
local disable_room_descriptions = nil
local hunting_info = {}
local skillset_exp_thresholds = {}
local exit_escort = nil

function hunt.hunting_info()
  return hunting_info
end

-- User zones (data/hunting-zones.yaml, shipped as game-data/, user
-- 2026-09-13): "name: 1, 2, 3" or "name:" followed by "  - room" lines.
-- Parsed with PCRE (Lua patterns are disabled). A user zone REPLACES a
-- base zone of the same name. Loaded once per hunt start.
local user_zones_cache = nil

function hunt.parse_hunting_zone_lines(lines)
  local zones = {}
  local current = nil
  local function add_rooms(name, text)
    local rest = text
    while rest and rest ~= "" do
      local found = dr.captures("(\\d+)(.*)$", rest)
      if not found then break end
      zones[name][#zones[name] + 1] = tonumber(found[2])
      rest = found[3]
    end
  end
  for _, raw in ipairs(lines) do
    local line = tostring(raw)
    local comment = string.find(line, "#", 1, true)
    if comment then line = string.sub(line, 1, comment - 1) end
    local header = dr.captures("^\\s*([A-Za-z0-9_\\-]+)\\s*:\\s*(.*?)\\s*$", line)
    if header then
      current = header[2]
      zones[current] = {}
      add_rooms(current, header[3])
    else
      local item = dr.captures("^\\s*-\\s*(\\d+)\\s*$", line)
      if item and current then
        zones[current][#zones[current] + 1] = tonumber(item[2])
      end
    end
  end
  for name, rooms in pairs(zones) do
    if #rooms == 0 then zones[name] = nil end
  end
  return zones
end

function hunt.load_hunting_zone_file(path)
  local handle = io.open(path, "r")
  if not handle then return {} end
  local lines = {}
  for line in handle:lines() do lines[#lines + 1] = line end
  handle:close()
  return hunt.parse_hunting_zone_lines(lines)
end

local function user_hunting_zones()
  if user_zones_cache == nil then
    -- The file the user edits lives in the project data folder
    -- (<project>/data/hunting-zones.yaml); the package copy under
    -- game-data/ is only the fallback. Live 2026-09-14 (Matza): an edit
    -- to the project file never reached the running package, so the hunt
    -- walked the stale package order.
    local scripts = tostring(dr.paths.scripts)
    local candidates = {
      scripts .. "/../../../../../data/hunting-zones.yaml",
      scripts .. "/../game-data/hunting-zones.yaml",
    }
    user_zones_cache = {}
    for _, path in ipairs(candidates) do
      local handle = io.open(path, "r")
      if handle then
        handle:close()
        user_zones_cache = hunt.load_hunting_zone_file(path)
        message("hunting zones read from " .. path)
        break
      end
    end
  end
  return user_zones_cache
end

local merged_zones_cache = nil

local function hunting_zones_data()
  if merged_zones_cache then return merged_zones_cache end
  local base = (dr_hunting_data or {}).hunting_zones or {}
  local user = user_hunting_zones()
  if next(user) == nil then
    merged_zones_cache = base
    return base
  end
  -- No log line per replaced zone (Ratti 2026-10-05: a few hundred
  -- line-flushed writes here, with no pause between them, ran past the
  -- engine's 250 ms limit and stopped the hunt). The zone in use gets
  -- its own "Aggregated hunting room list" line.
  local merged = {}
  for name, rooms in pairs(base) do merged[name] = rooms end
  for name, rooms in pairs(user) do merged[name] = rooms end
  merged_zones_cache = merged
  return merged
end

-- True when a zone name is in the base data or data/hunting-zones.yaml
-- (the configuration check reads this; custom_hunting_zones is the
-- caller's third source).
function hunt.zone_exists(name)
  if type(name) ~= "string" then return false end
  return hunting_zones_data()[name] ~= nil
end

-- Test seam and per-start reset: forget both caches so an edited file is
-- read on the next hunt start.
function hunt.reset_hunting_zone_cache()
  user_zones_cache = nil
  merged_zones_cache = nil
end

local function escort_zones_data()
  return (dr_hunting_data or {}).escort_zones or {}
end

function hunt.initialize()
  hunt.debug = dr.vars.get("hunting_buddy_debug") and true or false
  hunt.reset_hunting_zone_cache()

  -- get_settings(args.flex): flex profiles are config-migration work;
  -- the runner refuses args. get_data('town')[hometown]: only the
  -- tannery entry is consumed — 46's converted table.

  debug("  @stop_on_familiar_drag: "
    .. interp(setting("stop_on_familiar_drag")))
  debug("  @stop_to_burgle: " .. interp(setting("stop_to_burgle")))
  debug("  @stop_on_low_threshold: "
    .. interp(setting("stop_on_low_threshold")))
  debug("  @stop_on_high_threshold: "
    .. interp(setting("stop_on_high_threshold")))

  skillset_exp_thresholds = {
    ["Armor"] = setting("armor_exp_training_max_threshold"),
    ["Weapon"] = setting("weapon_exp_training_max_threshold"),
    ["Magic"] = setting("magic_exp_training_max_threshold"),
    ["Survival"] = setting("survival_exp_training_max_threshold"),
    ["Lore"] = setting("lore_exp_training_max_threshold"),
  }
  if debug_enabled() then
    debug("  @skillset_exp_thresholds: {\"Armor\"=>"
      .. interp(skillset_exp_thresholds["Armor"]) .. ", \"Weapon\"=>"
      .. interp(skillset_exp_thresholds["Weapon"]) .. ", \"Magic\"=>"
      .. interp(skillset_exp_thresholds["Magic"]) .. ", \"Survival\"=>"
      .. interp(skillset_exp_thresholds["Survival"]) .. ", \"Lore\"=>"
      .. interp(skillset_exp_thresholds["Lore"]) .. "}")
  end

  debug("  @hunting_buddies_max: " .. interp(setting("hunting_buddies_max")))
  debug("  @buffing_room: " .. interp(setting("activities.buffing_room")))

  disable_room_descriptions = setting("hunting_disable_room_descriptions")
  debug("  @disable_room_descriptions: "
    .. interp(disable_room_descriptions))

  -- Multi-file hunting_info loop (.lic 101-123) replaced by the one
  -- merged list (recorded config-migration decision).
  hunting_info = setting("hunting_info") or {}

  hunt.notify_hook("after_initialize", hunt)
end

---------------------------------------------------------------------------
-- Action lists (.lic 277-302).
---------------------------------------------------------------------------

local function split_action(action)
  local words = equipment.split_words(tostring(action))
  local script_name = words[1]
  local script_arguments = {}
  for index = 2, #words do
    script_arguments[#script_arguments + 1] = words[index]
  end
  return script_name, script_arguments
end

-- Blocking actions: DRC.wait_for_script_to_complete -> the same-
-- coroutine activity run. Lich's missing-script path is verify_script's
-- bold message THEN CONTINUE (no handle, no wait) — mirrored: a name
-- with no activity messages and skips, it does not kill the hunt
-- (Alaint's live config carries "release cyclic", a script that does
-- not exist in Lich either).
-- DRC.wait_for_script_to_complete mirror (verify + run + wait).
local function wait_for_script(script_name, script_arguments)
  if dr.activities.exists(script_name) then
    dr.activities.run(script_name, { argv = script_arguments or {} })
  else
    message("combat-hunt: script does not exist: "
      .. tostring(script_name))
  end
end

local function execute_actions(actions)
  for _, action in ipairs(actions or {}) do
    message("***STATUS*** EXECUTE " .. tostring(action))
    local script_name, script_arguments = split_action(action)
    wait_for_script(script_name, script_arguments)
  end
end

local function execute_nonblocking_actions(actions)
  for _, action in ipairs(actions or {}) do
    message("***STATUS*** EXECUTE " .. tostring(action))
    local script_name, script_arguments = split_action(action)
    local ok, start_error = dr.scripts.start(script_name, script_arguments)
    if not ok then
      message("combat-hunt: script does not exist: "
        .. tostring(script_name) .. " (" .. tostring(start_error) .. ")")
    end
  end
end

local function stop_actions(actions)
  for _, action in ipairs(actions or {}) do
    message("***STATUS*** STOP " .. tostring(action))
    local script_name = split_action(action)
    -- Ruby guards Script.running?; stopping a non-running script is
    -- harmless here (returns 0).
    dr.scripts.stop(script_name)
  end
end

---------------------------------------------------------------------------
-- Bundling rope + prehunt buffs (.lic 307-326).
---------------------------------------------------------------------------

local function check_bundling_rope()
  if not ((setting("skinning") or {}).skin) then return end
  if equipment.drci_wearing("bundle") then return end
  if equipment.drci_exists("bundling rope") then return end

  -- get_data('town')[hometown]['tannery'] {id,name}: a missing
  -- hometown/tannery nil-flows in Ruby — walk_to(nil) fails, then the
  -- ask still goes out with a blank name (trailing-space mirror).
  local hometown = setting("character.home_town") or setting("hometown")
  local tannery = ((dr_hunting_data or {}).tannery or {})[hometown] or {}
  ask_for_item(tannery.room, tannery.name, "bundling rope")
  equipment.drci_stow_item("bundling rope")
end

local function check_prehunt_buffs()
  -- The Buff users table (Brachius 2026-09-30) says whether the hunt buffs
  -- and with which set; off = no walk, no cast, no complaint.
  local set_name = dr.buffs and dr.buffs.set_for("hunt") or "default"
  if not set_name then return end
  local config = select(1, dr.configuration.buff_configuration())
  if type(config) ~= "table" or type(config.sets) ~= "table"
      or type(config.sets[set_name]) ~= "table" then return end
  local room_ref = setting("activities.buffing_room")
  if room_ref == nil or tostring(room_ref) == "" then return end
  local room, room_source = dr.activity_support.resolve_room(room_ref)
  if not room then
    error("combat-hunt: unable to resolve buffing room '"
          .. tostring(room_ref) .. "': " .. tostring(room_source), 0)
  end
  require_walk(room, "buffing room")
  -- .gka during the pre-hunt buffs was ignored (Alaint 2026-09-21): hunt.run
  -- suppresses the command-boundary checkpoint for its whole run and the
  -- combat graceful plugin only fires once fighting starts. Buffs checks
  -- between casts; let those checks fire here. The marker error climbs out
  -- of hunt.run to master-train, which halts gracefully.
  dr.activity_support.with_graceful_checkpoints(function()
    wait_for_script("buffs", { set_name })
  end)
end
hunt.check_prehunt_buffs = check_prehunt_buffs

---------------------------------------------------------------------------
-- Zones (.lic 330-450).
---------------------------------------------------------------------------

-- Sorted-name iteration (B-15): Ruby walks the YAML hash in author
-- order, unrecoverable through the data table; overlapping zones can
-- pick a different name than Lich would.
local function sorted_zone_names()
  local names = {}
  for name in pairs(hunting_zones_data()) do names[#names + 1] = name end
  table.sort(names)
  return names
end

local function current_hunting_zone(room_id)
  room_id = room_id or current_room_number()
  for _, name in ipairs(sorted_zone_names()) do
    if array_includes(hunting_zones_data()[name], room_id) then
      return name
    end
  end
  -- Ruby: hash.find -> nil, nil.first nil-flows to nil.
  return nil
end

-- The room-check predicate (.lic 390-442).
local function room_check_predicate(avoid_buddies)
  return function(_search_attempt)
    local pcs = room_pcs()
    local friends = dr.vars.get("friends") or {}
    local nemesis = dr.vars.get("hunting_nemesis") or {}

    -- Skip room if has more people than your max limit
    if #pcs > setting("hunting_buddies_max") then return false end
    -- Skip if one of your nemesis is in the room
    if first_common(pcs, nemesis) ~= nil then return false end

    if not avoid_buddies then
      -- Continue if one of your friends is in the room
      if first_common(pcs, friends) ~= nil then return true end
    end
    -- Skip if anyone not in your group is in the room
    if #array_minus(pcs, group_members()) > 0 then return false end

    -- No visible friends in the room and no visible people
    for _, friend in ipairs(friends) do
      -- String patterns compile /i in Lich Flags.add.
      flags.add("hunting-buddy-room-check-" .. friend, "(?i)" .. friend)
    end
    -- Regexp patterns keep their own case (none carry /i).
    flags.add("hunting-buddy-room-check",
      "says?, ",
      "You hear",
      "Someone snipes a",
      "leaps from hiding and ambushes",
      "[A-Z][a-z]+ begins to advance",
      "[A-Z][a-z]+ (jabs|slices|draws|chops|sweeps|lunges|thrusts|claws"
        .. "|gouges|elbows|kicks|punches|knees|shoves|lobs|throws|hurls"
        .. "|fires|shoots|feints) (a|an|some|his|her|their)")
    local result = exchange("search", { "(?i)roundtime",
      "(?i)You're not in any condition to be searching around" })
    if dr.match("(?i)roundtime", result) then
      -- reget(40).reverse.take_while { |x| x !~ /You search around/ }
      local lines = dr.history({ maximum_lines = 40 }).lines or {}
      local data = {}
      for index = #lines, 1, -1 do
        if dr.match("You search around", lines[index]) then break end
        data[#data + 1] = lines[index]
      end
      local hidden_signs = false
      for _, line in ipairs(data) do
        if dr.match("vague silhouette|You notice \\w+, who is"
            .. "|see signs that", line) then
          hidden_signs = true
          break
        end
      end
      if hidden_signs then
        pause()
        waitrt()
        for _, friend in ipairs(friends) do
          if flags.active("hunting-buddy-room-check-" .. friend) then
            return friend
          end
        end
        return nil
      end
      -- No message configured -> say NOTHING. Baseline-corrected
      -- 2026-08-19 (user + zero `say` lines in all six commandtap hunt
      -- recordings): live Lich never sends the bare "say " my nil-flow
      -- reading predicted — the effective default list is empty and
      -- Lich's .empty? guard skips it.
      local say_messages = setting("empty_hunting_room_messages")
      if say_messages ~= nil and #say_messages > 0 then
        exchange("say " .. say_messages[math.random(#say_messages)])
      end
      local room_is_empty = true
      for _ = 1, 20 do
        pause(0.5)
        for _, friend in ipairs(friends) do
          if flags.active("hunting-buddy-room-check-" .. friend) then
            return true
          end
        end
        if flags.active("hunting-buddy-room-check") then return false end

        room_is_empty = #array_minus(array_minus(room_pcs(),
          group_members()), friends) == 0
      end
      return room_is_empty
    elseif dr.match(
        "(?i)You're not in any condition to be searching around",
        result) then
      message("***STATUS*** You're too injured to hunt!")
      stop_hunting_requested = true
      -- The stop REASON is the one record of why a hunt ended (Lich kept
      -- a separate @stopped_for_bleeding; it was a second copy of this).
      if bleeding() then hunt.hunt_stop_reason = "bleeding" end
      -- Ironically, return true so the search for a suitable hunting
      -- room stops and then the hunting buddy loop will detect that
      -- you need help sooner rather than later.
      return true
    end
    return nil
  end
end

local function find_hunting_room(zones_to_search, waiting_room,
                                 prefer_buddies, avoid_buddies)
  dr.vars.set("friends", setting("hunting_buddies") or {})
  dr.vars.set("hunting_nemesis", setting("hunting_nemesis") or {})

  -- Let plugins handle room finding first
  local plugin_result = hunt.fire_hook("find_room", hunt,
    zones_to_search, waiting_room)
  if plugin_result ~= nil then return plugin_result end

  -- FIRST-ZONE-ONLY BUG, verbatim (.lic 345-350, documented in-source):
  -- the inner `return`s exit on the first iteration, so only the first
  -- zone is ever processed. The aggregation loop inside it still spans
  -- ALL zones, which is why zone lists half-work.
  local zone_to_search = zones_to_search[1]
  if zone_to_search == nil then return false end

  local escort_info = escort_zones_data()[zone_to_search]
  if escort_info then
    walk_to(escort_info.base)
    -- DRC.wait_for_script_to_complete('bescort', [area, enter]):
    -- companion-script seam, loud (travel-behavior evidence memory).
    error("combat-hunt: escort zone '" .. tostring(zone_to_search)
      .. "' needs the bescort companion port (area="
      .. interp(escort_info.area) .. ", enter="
      .. interp(escort_info.enter) .. ")", 0)
  else
    exit_escort = nil
    local rooms_to_search = {}

    -- Preserve :zone: list priority order while aggregating rooms;
    -- custom_hunting_zones overrides base data per zone.
    for _, zone in ipairs(zones_to_search) do
      local custom = (setting("custom_hunting_zones") or {})[zone]
      if custom then
        if hunting_zones_data()[zone] then
          message("Overriding base-hunting.yaml's " .. zone)
        end
        for _, room_id in ipairs(custom) do
          rooms_to_search[#rooms_to_search + 1] = room_id
        end
      else
        if hunting_zones_data()[zone] then
          for _, room_id in ipairs(hunting_zones_data()[zone]) do
            rooms_to_search[#rooms_to_search + 1] = room_id
          end
        else
          message("Unable to find hunting zone: " .. tostring(zone))
        end
      end
    end

    debug("Aggregated hunting room list: "
      .. render_list(rooms_to_search))

    if #rooms_to_search == 0 then
      message("Unable to look up any hunting rooms for your "
        .. "yaml-specified hunting :zone: list.")
      message("Check your yaml syntax and ensure your :zone:'s name "
        .. "matches base-hunting.yaml or your custom zone name.")
      -- Ruby `exit` ends the script (before_dying runs via on_stop).
      error("combat-hunt: no hunting rooms resolved", 0)
    end

    return find_empty_room(rooms_to_search, waiting_room,
      room_check_predicate(avoid_buddies),
      setting("hunting_room_min_mana"),
      setting("hunting_room_strict_mana"),
      setting("hunting_room_max_searches"),
      prefer_buddies)
  end
end

---------------------------------------------------------------------------
-- Skill thresholds (.lic 456-513).
---------------------------------------------------------------------------

local function get_skillset_exp_high_threshold(skillset)
  return setting("stop_on_high_threshold")
    or skillset_exp_thresholds[skillset]
end

local function get_skill_exp_high_threshold(skill)
  return get_skillset_exp_high_threshold(getskillset(skill))
end

local function get_skill_exp_low_threshold(_skill)
  return setting("stop_on_low_threshold")
end

local function should_stop_for_high_skills(stop_on_high_skills)
  if not stop_on_high_skills then return false end
  local skills = flatten_list(stop_on_high_skills)
  if #skills == 0 then return false end
  for _, skill in ipairs(skills) do
    if not (getxp(skill) >= get_skill_exp_high_threshold(skill)) then
      return false
    end
  end
  return true
end

local function should_stop_for_low_skills(stop_on_low_skills)
  if not stop_on_low_skills then return false end
  local skills = flatten_list(stop_on_low_skills)
  if #skills == 0 then return false end
  for _, skill in ipairs(skills) do
    if getxp(skill) <= get_skill_exp_low_threshold(skill) then
      return true
    end
  end
  return false
end

-- NOTE: Ruby selects with <= here (not the inverse of the stop check) —
-- verbatim.
local function get_skills_below_high_threshold(stop_on_high_skills)
  local below = {}
  for _, skill in ipairs(flatten_list(stop_on_high_skills)) do
    if getxp(skill) <= get_skill_exp_high_threshold(skill) then
      below[#below + 1] = skill
    end
  end
  return below
end

-- Public in Ruby (no .lic caller today); ported for the surface.
local function get_skills_below_low_threshold(stop_on_low_skills)
  local below = {}
  for _, skill in ipairs(flatten_list(stop_on_low_skills)) do
    if getxp(skill) <= get_skill_exp_low_threshold(skill) then
      below[#below + 1] = skill
    end
  end
  return below
end
hunt.get_skills_below_low_threshold = get_skills_below_low_threshold

---------------------------------------------------------------------------
-- yiamura / encumbrance / boxes (.lic 516-549).
--
-- The observer lifecycle is native GrayDR design (user decision 2026-08-25):
-- Lich split it across Combat Trainer (RAISE), Hunting Buddy (this hold),
-- and T2 chores (`yiamura observe`). GrayDR keeps one command owner — the
-- checkpoint plugin registered below (after Tarantula's) raises the
-- observer, lets it gather while combat continues, and re-raises after the
-- Lich two-hour interval. Hunt never claims: OBSERVE is the yiamura-claim
-- step's job, run after the hunt's skills drain (Brachius 2026-10-06).
---------------------------------------------------------------------------

local YIAMURA_OBSERVER_SECONDS = 600 -- the hb hold window (.lic 516-549)
local YIAMURA_RAISE_INTERVAL = 7200  -- combat-trainer's re-raise gate
local YIAMURA_DEPARTED_FLAG = "yiamura-observer-departed"
-- Live-captured departure line (Brachius 2026-08-25): "You sense the tether
-- binding your frosty observer falter, and it immediately blips out of
-- existence."
local YIAMURA_DEPARTED_PATTERN =
  "(?i)tether binding your frosty observer falter"

local yiamura_runtime = {
  enabled = false,
  initialized = false,
  available = false,
  departed = false,
}

local function yiamura_sync_flags()
  if flags.active(YIAMURA_DEPARTED_FLAG) then
    yiamura_runtime.departed = true
    flags.reset(YIAMURA_DEPARTED_FLAG)
  end
end

-- Pure lifecycle decision, exported for offline probes: "hold" while the
-- observer gathers, "raise" when the game's cooldown allows a new observer
-- (an unclaimed batch never blocks it — storage keeps, live 2026-08-25),
-- "observe" while stored knowledge is unclaimed, else "wait".
function hunt.yiamura_decision(state, departed, now)
  state = type(state) == "table" and state or {}
  now = tonumber(now) or os.time()
  local last = tonumber(state.last_raised)
  local elapsed = last and (now - last) or nil
  if elapsed and elapsed >= 0 and elapsed <= YIAMURA_OBSERVER_SECONDS
      and not departed then
    return "hold"
  end
  local available = tonumber(state.raise_available)
  if (not available or now >= available)
      and (not elapsed or elapsed > YIAMURA_RAISE_INTERVAL) then
    return "raise"
  end
  if state.last_raised ~= nil
      and state.observe_done_for ~= state.last_raised then
    return "observe"
  end
  return "wait"
end

local function yiamura_all_done()
  local yiamura = dr.vars.get("ct_yiamura")
  if type(yiamura) ~= "table" then return true end
  if yiamura.last_raised_room_id ~= current_room_number() then
    return true
  end
  yiamura_sync_flags()
  return hunt.yiamura_decision(yiamura, yiamura_runtime.departed, os.time())
    ~= "hold"
end

-- Threshold 0 (None) .. 11; nil threshold -> false without a command.
local function encumbered(threshold)
  if not threshold then return false end

  local clamped = math.min(math.max(0,
    math.floor(tonumber(threshold) or 0)), 11)
  local encumbrance = check_encumbrance()
  return encumbrance ~= nil and encumbrance >= clamped
end

local function need_boxes()
  if not setting("box_hunt_minimum") then return false end

  return equipment.count_all_boxes() <= setting("box_hunt_minimum")
end

local function over_box_limit()
  return engine.get_process("loot"):at_box_limit()
end

---------------------------------------------------------------------------
-- The hunt itself (.lic 553-680): engine in-process, the monitor loop
-- as a combat_tick plugin.
---------------------------------------------------------------------------

-- "A hunt is running" for the afk script (Brachius 2026-09-22): afk never
-- sends beside another script, and while a hunt that has its own vitality
-- stop is running, afk leaves low vitality to the hunt. The record is a
-- workflow lease (in-process, per character) that afk probes. Held only
-- when the hunt's vitality stop is set - otherwise afk stays the safeguard.
local HUNT_LEASE_TTL_MS = 300000
local hunt_lease = nil
local hunt_lease_renewed_at = 0
function hunt.lease_resource()
  return "hunt-active:" .. tostring(dr.character() or "")
end
local function hold_hunt_lease()
  if (tonumber(setting("stop_hunting_below_vitality")) or 0) <= 0 then return end
  local lease = dr.workflow.acquire(hunt.lease_resource(),
    { ttl_ms = HUNT_LEASE_TTL_MS })
  if lease.reason == "acquired" then
    hunt_lease = lease.fencing_token
    hunt_lease_renewed_at = os.time()
  else
    message("***WARNING*** hunt-active lease not acquired ("
      .. tostring(lease.reason) .. "); afk keeps its own vitality logout")
  end
end
local function renew_hunt_lease()
  if hunt_lease == nil or os.time() - hunt_lease_renewed_at < 60 then return end
  dr.workflow.renew(hunt_lease, { ttl_ms = HUNT_LEASE_TTL_MS })
  hunt_lease_renewed_at = os.time()
end
local function drop_hunt_lease()
  if hunt_lease == nil then return end
  dr.workflow.release(hunt_lease)
  hunt_lease = nil
end

-- Per-hunt monitor state, consulted by the (once-registered) plugin.
local monitor = {
  active = false,
}

local function request_stop(reason)
  if reason ~= nil then hunt.hunt_stop_reason = reason end
  monitor.active = false
  engine.stop()
end

-- Master Train's Lich supervisor inferred these reasons from Hunting Buddy's
-- pre-combat status lines. Keep the same result explicitly in-process. An
-- already-trained skip has priority over every other fallback reason.
local function record_prehunt_result(reason)
  if hunt.prehunt_result_reason == "already_trained" then return end
  if reason == "already_trained" or hunt.prehunt_result_reason == nil then
    hunt.prehunt_result_reason = reason
  end
end

-- One monitor tick — the body of the Ruby loop (.lic 578-672), in
-- source order. Runs inside the trainer's combat_tick.
local function monitor_tick()
  if not monitor.active then return nil end
  renew_hunt_lease()

  if dr.handoff and dr.handoff.hunt_stop_requested() then
    hunt.master_train_request_handoff_stop()
  end

  local elapsed = os.time() - monitor.start_time

  -- Let plugins inject checks into the hunt loop
  local plugin_break = hunt.fire_hook("hunt_tick", hunt, elapsed)
  if plugin_break == "break" then
    -- The plugin set its own stop reason and called stop_hunting().
    request_stop(nil)
    return nil
  end

  if (tonumber(dr.vital("health")) or 0)
      < setting("health_threshold") then
    message("***STATUS*** Exiting because low health: "
      .. interp(dr.vital("health")) .. " < "
      .. interp(setting("health_threshold")))
    exchange("avoid all")
    exchange("exit")
  end
  if setting("stop_hunting_if_bleeding") and bleeding() then
    message("***STATUS*** Stopping because bleeding")
    request_stop("bleeding")
    return nil
  end
  if monitor.stop_on_boxes and over_box_limit() then
    message("***STATUS*** Stopping hunt because have enough boxes")
    request_stop("boxes_full")
    return nil
  end
  if monitor.stop_on_no_moons and not moonmagic().moons_visible() then
    message("***STATUS*** Stopping because no moons")
    request_stop("no_moons")
    return nil
  end
  if should_stop_for_high_skills(monitor.stop_on_high_skills)
      and yiamura_all_done() then
    message("***STATUS*** Stopping because skills reached learning "
      .. "threshold: " .. render_list(monitor.stop_on_high_skills))
    request_stop("high_skills")
    return nil
  end
  if should_stop_for_low_skills(monitor.stop_on_low_skills)
      and yiamura_all_done() then
    message("***STATUS*** Stopping because skills dropped below "
      .. "learning threshold: " .. render_list(monitor.stop_on_low_skills))
    request_stop("low_skills")
    return nil
  end
  if stop_hunting_requested or next_hunt_requested then
    -- A stop that already named its reason (low_vitality, from the
    -- SafetyProcess) keeps it; only a bare stop is "manual".
    if hunt.hunt_stop_reason ~= nil then
      message("***STATUS*** Stopping because " .. tostring(hunt.hunt_stop_reason))
      next_hunt_requested = false
      request_stop(nil)
      return nil
    end
    message("***STATUS*** Stopping because manual intervention")
    next_hunt_requested = false
    request_stop("manual_stop")
    return nil
  end
  if monitor.duration
      and math.floor(elapsed / 60) >= monitor.duration
      and yiamura_all_done() then
    message("***STATUS*** Stopping because time")
    request_stop("duration")
    return nil
  end
  if flags.active("hunting-buddy-stop-to-burgle")
      and (setting("stop_to_burgle") or monitor.stop_on_burgle_cooldown)
      and yiamura_all_done() then
    message("***STATUS*** Stopping because it's burgle time!")
    flags.reset("hunting-buddy-stop-to-burgle")
    request_stop("burgle_time")
    return nil
  end
  if flags.active("hunting-buddy-familiar-drag")
      and setting("stop_on_familiar_drag") then
    message("***STATUS*** Stopping because familiar drug while stunned")
    flags.reset("hunting-buddy-familiar-drag")
    request_stop("familiar_drag")
    return nil
  end
  if flags.active("hunting-buddy-familiar-drag")
      and not setting("stop_on_familiar_drag") then
    message("***STATUS*** Heading back to room because familiar drug "
      .. "while stunned")
    -- The trainer loop is suspended while this hook runs — the
    -- pause_script/unpause_script pair is implicit.
    walk_to(monitor.hunting_room)
    if monitor.disable_room_descriptions then
      exchange("flag description off")
    end
    flags.reset("hunting-buddy-familiar-drag")
  end
  -- A skill learning poorly (data/skill-gain-rules.yaml): one warning per
  -- rule per hunt, printed the moment the low gain arrives.
  for _, line in ipairs(dr.skill_gains.check(monitor.gain_watch)) do
    message(line)
  end
  local minute = math.floor(elapsed / 60)
  -- The same sentence feeds the once-a-minute printout and the
  -- `.master-train status` line (Brachius 2026-09-29).
  local waiting
  if monitor.duration then
    waiting = (monitor.duration - minute) .. " minutes of hunting remaining"
    if monitor.stop_on_high_skills then
      waiting = waiting .. " or waiting on " .. table.concat(
        get_skills_below_high_threshold(monitor.stop_on_high_skills), ", ")
    end
  else
    waiting = minute .. " minutes of hunting"
    if monitor.stop_on_high_skills then
      waiting = waiting .. ", still waiting on " .. table.concat(
        get_skills_below_high_threshold(monitor.stop_on_high_skills), ", ")
    end
  end
  local low_skills = flatten_list(monitor.stop_on_low_skills or {})
  if #low_skills > 0 then
    waiting = waiting .. "; stops if any of " .. table.concat(low_skills, ", ")
      .. " drops low"
  end
  if waiting ~= monitor.last_status_text then
    monitor.last_status_text = waiting
    if dr.master_train and type(dr.master_train.detail) == "function" then
      dr.master_train.detail(waiting)
    end
  end
  if minute ~= monitor.last_status_minute then
    monitor.last_status_minute = minute
    hunt.notify_hook("hunt_status", hunt, elapsed, monitor.duration)
    -- Encumbrance checks ride the once-a-minute status update.
    if encumbered(monitor.stop_on_encumbrance) then
      message("***STATUS*** Stopping because encumbrance: "
        .. interp(encumbrance_word) .. ", threshold: "
        .. interp(monitor.stop_on_encumbrance))
      request_stop("encumbrance")
      return nil
    end
    message("***STATUS*** " .. waiting)
  end
  return nil
end

-- Registered once on the engine; consults per-hunt monitor state.
local monitor_plugin = {
  combat_tick = function(_engine, _game_state, _tick)
    return monitor_tick()
  end,
}
engine.register_plugin(monitor_plugin)

-- Tarantula is command-producing background work in Lich. GrayDR keeps one
-- command owner: the combat actor pauses naturally at this between-actions
-- plugin boundary, performs at most one sacrifice inline, then resumes its
-- normal loop. A separately started .tarantula sees the combat actor and
-- waits, so the two paths cannot interleave commands.
local tarantula_runtime = {
  active = false,
  initialized = false,
  available = false,
  ready_epoch = 0,
  ready_published = false,
  disabled_for_cycle = false,
}

-- Active Scripts row for Hunt's inline Tarantula capability. Parent is
-- Master Train's "activity" row when embedded; standalone hunts render
-- the row directly under the actor. Cleared at hunt cleanup so no stale
-- row survives between hunts (list_issues.md).
local function publish_tarantula(state_name, detail, deadline_ms)
  if type(dr.status_publish) ~= "function" then return end
  dr.status_publish({ id = "tarantula", label = "Tarantula",
                      parent = "activity", state = state_name,
                      detail = detail or "", deadline_ms = deadline_ms })
end

local function clear_tarantula()
  if type(dr.status_clear) ~= "function" then return end
  dr.status_clear("tarantula")
end

local tarantula_plugin = {
  after_initialize = function()
    local context = type(hunt.run_context) == "table"
      and hunt.run_context or {}
    local stop = type(context.tarantula_stop) == "table"
      and context.tarantula_stop or {}
    local config = dr.tarantula.config_from_settings({
      enabled = context.tarantula == true,
      hunt_stop_threshold = stop.threshold,
      hunt_stop_skills = stop.skills,
    })
    tarantula_runtime.config = config
    tarantula_runtime.active = false
    tarantula_runtime.disabled_for_cycle =
      type(hunt.run_context) == "table"
      and hunt.run_context.tarantula_disabled == true
    if config.enabled ~= true then
      clear_tarantula()
      return
    end
    if tarantula_runtime.disabled_for_cycle then
      publish_tarantula("disabled", "for this Master Train Hunt cycle")
      return
    end
    if not tarantula_runtime.initialized then
      tarantula_runtime.initialized = true
      tarantula_runtime.available = dr.tarantula.exists(config.noun)
      if not tarantula_runtime.available then
        message("[tarantula] " .. tostring(config.noun)
          .. " not found; combat Tarantula disabled for this run")
        publish_tarantula("disabled",
                          tostring(config.noun) .. " not found")
        return
      end
      dr.tarantula.ensure_last_skillset(config.noun)
      tarantula_runtime.ready_epoch = os.time()
        + math.max(0, math.floor(config.startup_delay or 0))
    end
    tarantula_runtime.active = tarantula_runtime.available
    if tarantula_runtime.active then
      if os.time() < tarantula_runtime.ready_epoch then
        tarantula_runtime.ready_published = false
        publish_tarantula("waiting", "startup delay",
                          tarantula_runtime.ready_epoch * 1000)
      else
        tarantula_runtime.ready_published = true
        publish_tarantula("ready")
      end
    end
  end,
  combat_tick = function(_engine, game_state)
    if not tarantula_runtime.active then return nil end
    if game_state and game_state:cleaning_up() then return nil end
    if monitor.active and hunt.hunt_stop_reason ~= nil then return nil end

    if monitor.active
        and dr.tarantula.hunt_stop_reached(tarantula_runtime.config) then
      local threshold = tarantula_runtime.config.hunt_stop_threshold
      tarantula_runtime.active = false
      tarantula_runtime.disabled_for_cycle = true
      message("***STATUS*** All Tarantula cutoff skills reached "
        .. tostring(threshold) .. "/34; Tarantula disabled for the rest "
        .. "of this Master Train Hunt cycle")
      publish_tarantula("disabled", "cutoff skills reached "
        .. tostring(threshold) .. "/34 for this Hunt cycle")
      return nil
    end

    if os.time() < tarantula_runtime.ready_epoch then return nil end
    -- The startup delay used to end silently, so the row kept saying
    -- "waiting - startup delay" for the whole hunt (KB 2026-08-31).
    if not tarantula_runtime.ready_published then
      tarantula_runtime.ready_published = true
      publish_tarantula("ready")
    end

    local outcome = dr.tarantula.run_ambient(
      tarantula_runtime.config, "combat")
    if outcome and outcome.ok then
      message("[tarantula] sacrificed " .. tostring(outcome.skill)
        .. " (" .. tostring(outcome.skillset) .. ")")
      publish_tarantula("ready", "last sacrificed "
        .. tostring(outcome.skill))
    end
    return nil
  end,
  cleanup = function()
    tarantula_runtime.active = false
    clear_tarantula()
  end,
}
engine.register_plugin(tarantula_plugin)

-- Yiamura shares the same single-command-owner boundary as Tarantula. The
-- ten-minute room hold (yiamura_all_done above) is unchanged; this plugin
-- adds the raise at the combat checkpoint. The claim is yiamura-claim's.
local function publish_yiamura(state_name, detail, deadline_ms)
  if type(dr.status_publish) ~= "function" then return end
  dr.status_publish({ id = "yiamura", label = "Yiamura",
                      parent = "activity", state = state_name,
                      detail = detail or "", deadline_ms = deadline_ms })
end

local function clear_yiamura()
  if type(dr.status_clear) ~= "function" then return end
  dr.status_clear("yiamura")
end

-- One lifecycle step: at most one yiamura exchange, then back to combat.
local function yiamura_service()
  if not (yiamura_runtime.enabled and yiamura_runtime.available) then return end
  yiamura_sync_flags()
  local state = dr.vars.get("ct_yiamura")
  state = type(state) == "table" and state or {}
  local decision = hunt.yiamura_decision(
    state, yiamura_runtime.departed, os.time())

  if decision == "hold" then
    publish_yiamura("observing", "observer gathering",
      ((tonumber(state.last_raised) or 0) + YIAMURA_OBSERVER_SECONDS) * 1000)
    return
  end

  if decision == "observe" then
    -- Stored knowledge waits for the yiamura-claim step; hunt never sends
    -- OBSERVE.
    publish_yiamura("cooldown", "claim waiting (yiamura-claim)")
    return
  end

  if decision == "wait" then
    local next_epoch = math.max(
      (tonumber(state.last_raised) or 0) + YIAMURA_RAISE_INTERVAL,
      tonumber(state.raise_available) or 0)
    publish_yiamura("cooldown", "next raise", next_epoch * 1000)
    return
  end

  -- decision == "raise"
  local outcome = dr.activities.run("yiamura", {
    argv = { "raise" }, coordinator = "hunt",
  })
  if type(outcome) ~= "table" then
    error("hunt: yiamura raise returned " .. tostring(outcome), 0)
  end
  if outcome.status == "missing_item" then
    yiamura_runtime.available = false
    message("[yiamura] yiamura not present; disabled for this run")
    publish_yiamura("disabled", "yiamura not found")
    return
  end
  if outcome.ok ~= true then
    error("hunt: yiamura raise failed: "
          .. tostring(outcome.error or outcome.status), 0)
  end
  if outcome.status == "raise_cooldown" then
    publish_yiamura("cooldown", "next raise",
      (tonumber(outcome.raise_available) or 0) * 1000)
    return
  end
  yiamura_runtime.departed = false
  local raised = tonumber(outcome.last_raised) or os.time()
  publish_yiamura("observing", "observer gathering",
    (raised + YIAMURA_OBSERVER_SECONDS) * 1000)
end

local yiamura_plugin = {
  after_initialize = function()
    yiamura_runtime.enabled = setting("combat_trainer_use_yiamura") == true
    if not yiamura_runtime.enabled then
      clear_yiamura()
      return
    end
    if not yiamura_runtime.initialized then
      yiamura_runtime.initialized = true
      yiamura_runtime.available = equipment.drci_exists("yiamura")
      if yiamura_runtime.available then
        flags.add(YIAMURA_DEPARTED_FLAG, YIAMURA_DEPARTED_PATTERN)
      end
    end
    if not yiamura_runtime.available then
      message("[yiamura] yiamura not present; combat Yiamura disabled")
      publish_yiamura("disabled", "yiamura not found")
      return
    end
    publish_yiamura("ready")
  end,
  combat_tick = function(_engine, game_state)
    if not (yiamura_runtime.enabled and yiamura_runtime.available) then
      return nil
    end
    if game_state and game_state:cleaning_up() then return nil end
    if monitor.active and hunt.hunt_stop_reason ~= nil then return nil end
    yiamura_service()
    return nil
  end,
  cleanup = function()
    clear_yiamura()
  end,
}
engine.register_plugin(yiamura_plugin)

-- The .lic runner-args parser lives in 66 (engine.parse_script_args) so
-- hunt and the standalone runner share one implementation.
local function do_hunt(args, duration, stop_on_high_skills,
                       stop_on_low_skills, stop_on_boxes,
                       stop_on_no_moons, stop_on_encumbrance,
                       stop_on_burgle_cooldown)
  local hunting_room = current_room_number()

  hunt.notify_hook("before_hunt", hunt, hunting_room)
  hunting_room = current_room_number() -- in case a plugin relocated us
  if stop_hunting_requested then return end

  -- Regexp flag patterns, own case.
  flags.add("hunting-buddy-familiar-drag",
    "^Your .+ grabs ahold of you and drags you .+, out of combat.+$")
  flags.add("hunting-buddy-stop-to-burgle",
    "^A tingling on the back of your neck draws attention to itself by "
      .. "disappearing, making you believe the heat is off from your "
      .. "last break in")

  hunt.hunt_stop_reason = nil
  if setting("stop_to_burgle") or stop_on_burgle_cooldown then
    local on_cooldown, recall = dr.activity_support.burgle_on_cooldown()
    if on_cooldown == nil then
      error("Hunt Burgle recall failed: " .. tostring(recall.reason), 0)
    end
    if not on_cooldown then
      message("***STATUS*** Skipping hunt because it's burgle time!")
      flags.reset("hunting-buddy-stop-to-burgle")
      hunt.hunt_stop_reason = "burgle_time"
      return
    end
  end

  message("***STATUS*** Beginning hunt '" .. render_list(args)
    .. "' for '" .. interp(duration) .. "' minutes")

  if disable_room_descriptions then exchange("flag description off") end

  -- verify_script + start_script('combat-trainer', args) + the 30s
  -- $COMBAT_TRAINER.running race-wait collapse into the in-process
  -- construction inside engine.run.
  monitor.stop_on_high_skills = stop_on_high_skills
  monitor.stop_on_low_skills = stop_on_low_skills
  monitor.stop_on_boxes = stop_on_boxes
  monitor.stop_on_no_moons = stop_on_no_moons
  monitor.stop_on_encumbrance = stop_on_encumbrance
  monitor.stop_on_burgle_cooldown = stop_on_burgle_cooldown
  monitor.duration = duration
  monitor.hunting_room = hunting_room
  monitor.disable_room_descriptions = disable_room_descriptions
  monitor.start_time = os.time()
  monitor.last_status_minute = -1
  monitor.last_status_text = nil
  -- The skill-gain warnings (data/skill-gain-rules.yaml, First Aid) only
  -- watch a NAMED hunt; the main hunt, a bare `hunt` step with the
  -- character's own settings, never warns (Brachius 2026-10-10: the main hunt
  -- teaching First Aid poorly does not matter).
  local named_hunt = type(dr.settings) == "table"
    and type(dr.settings.active_hunt) == "function"
    and dr.settings.active_hunt() or nil
  if named_hunt then
    monitor.gain_watch = dr.skill_gains.watch("hunt")
  else
    monitor.gain_watch = nil
  end

  local engine_options = engine.parse_script_args(args)
  engine_options.standard_gear_verified = true
  hold_hunt_lease()
  monitor.active = true
  engine.run(engine_options)
  monitor.active = false
  drop_hunt_lease()

  -- DEVIATION (recorded): Ruby fires after_hunt between monitor-exit
  -- and $COMBAT_TRAINER.stop; in-process it fires once the trainer has
  -- fully cleaned up and engine.run returned.
  hunt.notify_hook("after_hunt", hunt, hunting_room,
    os.time() - monitor.start_time)

  if disable_room_descriptions then exchange("flag description on") end
  equipment.retreat()
end

function hunt.stop_hunting()
  stop_hunting_requested = true
end

-- A stop that names its reason (the SafetyProcess vitality stop): the
-- reason is the one record of why the hunt ended; stop_hunting() follows.
function hunt.stop_hunting_for(reason)
  hunt.hunt_stop_reason = reason
end


function hunt.next_hunt()
  next_hunt_requested = true
end

---------------------------------------------------------------------------
-- main (.lic 128-275).
---------------------------------------------------------------------------

-- One hunting_info entry; returns "break", "next", or nil.
local function process_hunting_info(index, info)
  local args = info.args
  local before_actions = info.before
  local after_actions = info.after
  local during_actions = info.during
  local duration = info.duration
  local stop_on_high_skills = info.stop_on
  local stop_on_low_skills = info.stop_on_low
  local stop_on_boxes = info.boxes or info.stop_on_boxes
  local stop_on_no_moons = info.moons or info.stop_on_moons
  local stop_on_encumbrance = info.stop_on_encumbrance
  local stop_on_burgle_cooldown = info.stop_on_burgle_cooldown
  if info.disable_room_descriptions ~= nil then
    disable_room_descriptions = info.disable_room_descriptions
  else
    disable_room_descriptions = setting("hunting_disable_room_descriptions")
  end
  -- [info[:zone]].flatten.compact
  local zones = {}
  if type(info.zone) == "table" then
    for _, zone in ipairs(info.zone) do
      if zone ~= nil then zones[#zones + 1] = zone end
    end
  elseif info.zone ~= nil then
    zones[1] = info.zone
  end
  local waiting_room = info.full_waiting_room
    or setting("safe_room")
  local prefer_buddies = info.prefer_buddies
  local avoid_buddies = info.avoid_buddies

  if debug_enabled() then
    debug("Processing hunting info number " .. index)
    debug("  args: " .. render_list(args))
    debug("  before_actions: " .. render_list(before_actions))
    debug("  after_actions: " .. render_list(after_actions))
    debug("  during_actions: " .. render_list(during_actions))
    debug("  duration: " .. interp(duration))
    debug("  stop_on_high_skills: " .. render_list(stop_on_high_skills))
    debug("  stop_on_low_skills: " .. render_list(stop_on_low_skills))
    debug("  stop_on_boxes: " .. interp(stop_on_boxes))
    debug("  stop_on_no_moons: " .. interp(stop_on_no_moons))
    debug("  stop_on_encumbrance: " .. interp(stop_on_encumbrance))
    debug("  stop_on_burgle_cooldown: "
      .. interp(stop_on_burgle_cooldown))
    debug("  disable_room_descriptions: "
      .. interp(disable_room_descriptions))
    debug("  hunting_zones: " .. render_list(zones))
    debug("  waiting_room: " .. interp(waiting_room))
    debug("  prefer_buddies: " .. interp(prefer_buddies))
    debug("  avoid_buddies: " .. interp(avoid_buddies))
  end

  if hunt.hunt_stop_reason == "low_vitality" then
    message("***STATUS*** Stopping all hunting because vitality is low")
    stop_actions(during_actions)
    execute_actions(after_actions)
    return "break"
  end

  if stop_hunting_requested then
    message("***STATUS*** Stopping all hunting because manual "
      .. "intervention")
    stop_actions(during_actions)
    execute_actions(after_actions)
    record_prehunt_result("manual_stop")
    return "break"
  end

  if hunt.hunt_stop_reason == "bleeding" then
    message("***STATUS*** Stopping all hunting because bleeding")
    equipment.retreat()
    dr.scripts.stop("tendme")
    stop_actions(during_actions)
    execute_actions(after_actions)
    record_prehunt_result("bleeding")
    return "break"
  end

  if stop_on_boxes and not need_boxes() then
    message("***STATUS*** Skipping hunt because have enough boxes")
    -- This purposefully does not perform any actions as an efficiency
    -- to move into the next hunt as quickly as possible.
    record_prehunt_result("boxes_full")
    return "next"
  end

  -- Execute scripts to run before the hunt
  execute_actions(before_actions)

  if stop_on_no_moons and not moonmagic().moons_visible() then
    message("***STATUS*** Skipping hunt because no moons")
    stop_actions(during_actions)
    execute_actions(after_actions)
    record_prehunt_result("no_moons")
    return "next"
  end

  if encumbered(stop_on_encumbrance) then
    message("***STATUS*** Skipping hunt because encumbrance: "
      .. interp(encumbrance_word) .. ", threshold: "
      .. interp(stop_on_encumbrance))
    stop_actions(during_actions)
    execute_actions(after_actions)
    record_prehunt_result("encumbrance")
    return "next"
  end

  if should_stop_for_high_skills(stop_on_high_skills) then
    message("***STATUS*** Skipping hunt because skills reached "
      .. "learning threshold: " .. render_list(stop_on_high_skills))
    stop_actions(during_actions)
    execute_actions(after_actions)
    record_prehunt_result("already_trained")
    return "next"
  end

  if should_stop_for_low_skills(stop_on_low_skills) then
    message("***STATUS*** Skipping hunt because skills dropped below "
      .. "learning threshold: " .. render_list(stop_on_low_skills))
    stop_actions(during_actions)
    execute_actions(after_actions)
    record_prehunt_result("low_skills")
    return "next"
  end

  check_prehunt_buffs()

  -- Only move when this hunt's zones don't cover where we already are.
  if index == 1 or not array_includes(zones, current_hunting_zone()) then
    if not find_hunting_room(zones, waiting_room, prefer_buddies,
        avoid_buddies) then
      return "next"
    end
  end

  if hunt.hunt_stop_reason == "bleeding" then
    message("***STATUS*** Stopping all hunting because bleeding")
    equipment.retreat()
    dr.scripts.stop("tendme")
    stop_actions(during_actions)
    execute_actions(after_actions)
    return "break"
  end

  -- Execute background scripts to run during the hunt
  execute_nonblocking_actions(during_actions)

  do_hunt(args, duration, stop_on_high_skills, stop_on_low_skills,
    stop_on_boxes, stop_on_no_moons, stop_on_encumbrance,
    stop_on_burgle_cooldown)

  -- Stop background scripts that ran during the hunt
  stop_actions(during_actions)

  if equipment.right_hand() and equipment.left_hand() then
    equipment.drci_stow_hand("left")
  end
  while dr.match("You pick up",
      exchange("stow feet", { "You pick up", "Stow what" })) do
  end

  if exit_escort then
    -- Unreachable while the escort seam errors at find time; kept for
    -- the structure (bescort exit leg).
    error("combat-hunt: bescort exit leg needs the bescort companion "
      .. "port", 0)
  end
  dr.spells.release_cyclics(setting("cyclic_no_release"))

  -- Execute scripts to run after the hunt
  execute_actions(after_actions)
  return nil
end

function hunt.main()
  check_bundling_rope()
  if not setting("sell_loot_skip_bank") then
    wait_for_script("restock")
  end

  for index, info in ipairs(hunting_info) do
    local outcome = process_hunting_info(index, info)
    if outcome == "break" then break end
  end

  local safe_room = setting("safe_room")
  message("***STATUS*** Returning to safe room: " .. interp(safe_room))
  walk_to(safe_room)
  local worngear = setting("combat_trainer_gear_set") or "standard"
  equipment.wear_equipment_set(worngear)
end

---------------------------------------------------------------------------
-- Master-train handoff plugins (the two plugin files, ported together;
-- registration replaces Ruby's custom/*-plugin-*.rb glob load).
---------------------------------------------------------------------------

-- combat-trainer-plugin-master-train-handoff.rb
local handoff_trainer = nil
local handoff_game_state = nil

local function master_train_skip_last_kill_for_handoff()
  if not (handoff_trainer and handoff_trainer.running) then return false end
  if not handoff_game_state then return false end
  if handoff_game_state.skip_last_kill == nil then return false end

  handoff_game_state.skip_last_kill = true
  if handoff_game_state:finish_killing() then
    handoff_game_state:force_cleanup()
  end
  return true
end

local ct_handoff_plugin = {
  before_combat = function(trainer, game_state)
    handoff_trainer = trainer
    handoff_game_state = game_state
  end,
  cleanup = function(_trainer)
    handoff_trainer = nil
    handoff_game_state = nil
  end,
}
engine.register_plugin(ct_handoff_plugin)

-- hunting-buddy-plugin-master-train-handoff.rb
local handoff_stop_requested = false

local hb_handoff_plugin = {
  after_initialize = function(_buddy)
    handoff_stop_requested = false
  end,
  hunt_tick = function(buddy, _counter)
    if not handoff_stop_requested then return nil end

    if not master_train_skip_last_kill_for_handoff() then return nil end

    handoff_stop_requested = false
    buddy.hunt_stop_reason = "handoff"
    buddy.stop_hunting()
    message("***STATUS*** Stopping because pouch handoff")
    return "break"
  end,
  cleanup = function(_buddy)
    handoff_stop_requested = false
  end,
}
hunt.register_plugin(hb_handoff_plugin)

-- Graceful stop (.gk/.gka 2026-08-30): identical shape to the handoff
-- stop above — finish the current kill via the combat-trainer plugin
-- seam, then hunting-buddy's native cleanup and safe-room return run.
-- Only a "full" request interrupts a hunt mid-activity; "boundary"
-- (.gk master-train) deliberately lets the whole hunt play out.
local graceful_stop_started = false

local graceful_stop_plugin = {
  after_initialize = function(_buddy)
    graceful_stop_started = false
  end,
  hunt_tick = function(buddy, _counter)
    if graceful_stop_started then return nil end
    local requested = dr.graceful_requested and dr.graceful_requested()
    if requested ~= "full" then return nil end

    -- User decision 2026-08-31: a .gka ALWAYS skips the last kill —
    -- unconditionally, not via the handoff helper's precondition chain
    -- (live that evening, one of its runtime gates silently failed for
    -- Dehaka and his stop fell through to the finish-the-kill road
    -- while Braxa/Tirax skipped; which road you got was luck). Natural
    -- hunt ends are untouched: nothing here runs without a "full"
    -- graceful request.
    if handoff_game_state then
      handoff_game_state.skip_last_kill = true
      if handoff_game_state:finish_killing() then
        handoff_game_state:force_cleanup()
      end
    end

    graceful_stop_started = true
    buddy.hunt_stop_reason = "graceful"
    buddy.stop_hunting()
    message("***STATUS*** Stopping because graceful stop requested")
    return "break"
  end,
  cleanup = function(_buddy)
    graceful_stop_started = false
  end,
}
hunt.register_plugin(graceful_stop_plugin)

-- The external trigger (Ruby: master-train calls it through
-- $HUNTING_BUDDY method_missing). The cross-character transport lands
-- with the master-train port; until then this is the exported seam.
function hunt.master_train_request_handoff_stop()
  handoff_stop_requested = true
  master_train_skip_last_kill_for_handoff()
  return true
end

---------------------------------------------------------------------------
-- before_dying (.lic 707-718) + entry.
---------------------------------------------------------------------------

local function hunt_teardown()
  drop_hunt_lease()
  if disable_room_descriptions then exchange("flag description on") end
  -- Ruby kills the combat-trainer script first (its before_dying runs);
  -- in-process that is the engine teardown, guarded to once per run.
  engine.teardown()
  dr.spells.release_cyclics(setting("cyclic_no_release"))
  -- Ruby sweeps Flags.flags.keys for the 'hunting-buddy-' prefix —
  -- catches plugin-created flags too (63's registered-name tracking).
  for _, name in ipairs(flags.names()) do
    if dr.captures("^hunting-buddy-", name) then
      flags.delete(name)
    end
  end
  -- Let plugins clean up ($HUNTING_BUDDY&.send ... rescue nil)
  pcall(hunt.notify_hook, "cleanup", hunt)
end

-- hunt.run fires once per hunting step; on_stop registers once (66's
-- guarded pattern, applied here 2026-09-01).
local teardown_registered = false

-- Gear at the repairer (Brachius 2026-09-25, Matza): a graceful stop during
-- master-train's after-hunt repair-pickup left the armor at Ylono, and the
-- next run restarted the hunt step, whose gear boundary stopped it. The one
-- normal reason configured gear is not worn is that it is at the repairer,
-- so a failed boundary runs repair-pickup inline in gear-recovery mode.
-- That run re-checks the gear at its end and is the hard stop when anything
-- is still missing: never a second pickup, never a loop.
local function ensure_gear_or_recover()
  local worn, gear_error = pcall(equipment.ensure_standard_combat_gear)
  if worn then return end
  if dr.activity_support.graceful_stop_error(gear_error) then
    error(gear_error, 0)
  end
  message("***STATUS*** Combat gear is not all worn (" .. tostring(gear_error)
          .. "); running repair-pickup to collect it")
  dr.activities.run("repair-pickup", { gear_recovery = true })
end

-- The runner entry: $HUNTING_BUDDY = HuntingBuddy.new; main.
function hunt.run(context)
  -- Graceful stop (.gka): combat owns its own graceful path (the
  -- handoff-shaped plugin above: finish the current kill, native
  -- cleanup, safe-room return), so the generic command-boundary
  -- checkpoint is suppressed for the whole hunt including teardown.
  dr.activity_support.suppress_graceful_checkpoint(true)
  local run_ok, run_result = pcall(function()
    -- Hunt travels into creature rooms before combat-trainer starts, so its
    -- safety boundary must run before initialization, pre-hunt work, or travel.
    ensure_gear_or_recover()
    hunt.run_context = type(context) == "table" and context or {}
    -- THE single reset point for per-run stop state. hunt.run fires per
    -- hunting step forever under master-train (Ruby restarted
    -- hunting-buddy fresh each hunt, so nothing there ever needed
    -- clearing). Anything not reset here carries into the next hunt:
    -- live 2026-08-31 a stale "handoff" reason looped all night, live
    -- 2026-09-02 a stale bleeding flag stopped 25 hunts in a row. Add
    -- new per-run state HERE, never as a module-level flag on its own.
    hunt.prehunt_result_reason = nil
    hunt.hunt_stop_reason = nil
    stop_hunting_requested = false
    next_hunt_requested = false
    -- Register once per world, like 66's guarded twin: hunt.run fires
    -- per hunting step forever under master-train, and an unguarded
    -- dr.on_stop grew the engine's callback list without bound
    -- (found in the 2026-09-01 leak audit).
    if not teardown_registered then
      dr.on_stop(hunt_teardown)
      teardown_registered = true
    end
    hunt.initialize()
    -- SafetyProcess's $HUNTING_BUDDY.stop_hunting seam (recorded at the
    -- SafetyProcess sitting): hunt injects its stop function.
    dr.combat_processes.safety.stop_hunting = hunt.stop_hunting
    dr.combat_processes.safety.stop_hunting_for = hunt.stop_hunting_for
    hunt.main()
    local reason = hunt.prehunt_result_reason == "already_trained"
      and "already_trained"
      or hunt.hunt_stop_reason or hunt.prehunt_result_reason or "complete"
    hunt_teardown()
    local outcome = {
      ok = true, status = "complete", reason = reason,
      tarantula_disabled = tarantula_runtime.disabled_for_cycle == true,
    }
    hunt.run_context = nil
    return outcome
  end)
  dr.activity_support.suppress_graceful_checkpoint(false)
  if not run_ok then error(run_result, 0) end
  return run_result
end

return hunt
