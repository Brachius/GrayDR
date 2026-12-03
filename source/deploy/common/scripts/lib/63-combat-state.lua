-- dr.combat_state — GameState for the hunt/combat engine.
-- Port of combat-trainer.lic class GameState (lines 4916-6616, frozen copy
-- in combat-port\port-source\), 2026-08-19 combat port.
--
-- FIDELITY CONTRACT (never-save-time process):
--   * Every method mirrors its Ruby counterpart branch for branch, in the
--     same order. Ruby `case` classification is re-matching/equality on the
--     bput-returned substring, exactly as in 62-equipment.
--   * Lich Flags map to dr.watch: add -> watch.add (Lich compiles flag
--     patterns case-insensitive, so every flag pattern carries (?i)),
--     Flags[x] -> watch.get truthy-match, Flags[x]=true -> watch.set(x,true),
--     reset -> watch.reset, delete -> watch.remove. Reads/resets of flags
--     registered by OTHER combat modules (war-stomp-ready, pounce-ready,
--     ct-powershot-ammo, ct-maneuver-cooldown-reduced, ct-attack-out-of-range)
--     are pcall-guarded so module load order cannot crash a tick — Lich's
--     Flags tolerates unknown keys the same way.
--   * Time.now cooldown math uses os.time() seconds.
--
-- Seams recorded in PORT-STATE (interim by design):
--   * Guild/circle/agility/reflex are NOT in the engine projection (gap
--     confirmed 2026-08-19). Interim: the `character:` config block
--     (guild, circle, agility, reflex) written by the config migration.
--     Durable fix: engine-side quiet char-info bootstrap.
--   * DRCA cambrinth/avtalia/elemental machinery -> dr.combat_arcana,
--     built at the SpellProcess sitting. Calls here error loudly if that
--     module is missing rather than silently skipping.
--   * DRCS/DRCMM summoned-weapon + moonwatch services -> dr.summoning /
--     dr.moons seams (no WM/MM in the roster; dormant, loudly flagged).
--   * Settings arrive via dr.settings.get per key. Yaml-layer defaults are
--     resolved at the config-migration sitting (full base.yaml read there);
--     in-code `|| default` fallbacks from the .lic are ported verbatim.
--
-- Balance: the engine does not track balance; this module owns the watch
-- on the balance status line (drparser BalanceValue regex) and exposes
-- balance() as the 0-11 DR_BALANCE_VALUES index, nil until first seen —
-- matching DRStats.balance which is nil before the first balance line
-- (nil < threshold is falsy under Lich's NilClass patch, so balance_low?
-- is false until known; mirrored here). Position is NOT tracked: verified
-- unused by combat-trainer (drinfomon ledger).
--
-- Load order: after 62-equipment.

dr.combat_state = dr.combat_state or {}
local combat_state = dr.combat_state

local equipment = dr.equipment

local function debug_enabled()
  return dr.combat_state.debug == true
end

-- Always-on decision log (port instrumentation, not Lich behavior):
-- every combat debug line is appended to a per-character file under the
-- user's logging directory regardless of debug mode; debug mode only
-- controls the game-window echo. Lazy-opened on first line; disabled
-- silently for this run when the directory or file is unavailable.
local debug_log_handle = nil
local debug_log_disabled = false
local debug_log_date = nil

function combat_state.debug_log(text)
  if debug_log_disabled then return end
  -- File-per-start plus midnight rollover (user directive 2026-08-28):
  -- every logger start opens its own date+time-named file, and a file
  -- never spans two days — the first write after midnight opens a new one.
  local today = os.date("%Y-%m-%d")
  if debug_log_handle ~= nil and debug_log_date ~= today then
    debug_log_handle:close()
    debug_log_handle = nil
  end
  if debug_log_handle == nil then
    local directory = dr.settings.get("logging.directory")
    if type(directory) ~= "string" or directory == "" then
      debug_log_disabled = true
      return
    end
    local path = string.format("%s\\combat-debug-%s-%s.log",
      directory, tostring(dr.character()), os.date("%Y-%m-%d_%H-%M-%S"))
    local handle = io.open(path, "a")
    if handle == nil then
      debug_log_disabled = true
      return
    end
    handle:setvbuf("line")
    handle:write(os.date("%H:%M:%S"), " --- combat debug log opened ---\n")
    debug_log_handle = handle
    debug_log_date = today
  end
  debug_log_handle:write(os.date("%H:%M:%S"), " ", text, "\n")
end

local function debug(text)
  local line = "[combat-state] " .. text
  combat_state.debug_log(line)
  if debug_enabled() then dr.log(line) end
end

-- Confirmation probe (user directive 2026-08-19): DR scripting's core
-- primitive is "get this one command through before moving on", and
-- every call site defines what counts as confirmation for its command.
-- Roundtime is the FALLBACK receipt for sites with nothing better
-- (attack-family verbs, dance moves, aim fillers — commands whose
-- success always carries roundtime but whose text is too varied to
-- enumerate). Sites with a real confirmation (analyze's combo text,
-- enumerated response arms) should use that instead. Live, the
-- roundTime tag trails the dispatch by ~215ms; bput's pre-send gate
-- consumes any known roundtime BEFORE sending, so a nonzero reading
-- here can only belong to the command just sent. Waits at most
-- grace_ms (default 300) and does NOT consume the roundtime — the
-- caller (or the next command's pre-send gate) decides that.
function combat_state.roundtime_receipt(grace_ms)
  local budget = tonumber(grace_ms) or 300
  local waited = 0
  while true do
    if dr.roundtime() > 0 then return true end
    if waited >= budget then return false end
    dr.wait_ms(50)
    waited = waited + 50
  end
end

-- Debug-only value rendering for the .lic's `echo("  @x: #{@x}")` lines.
-- Ruby interpolation inspect-renders arrays/hashes; this is a close Lua
-- rendering (["a", "b"] / {"k"=>v}), an approximation by design — debug
-- output only, never game commands.
local function inspect(value, depth)
  depth = depth or 0
  if depth > 3 then return "..." end
  if type(value) ~= "table" then return tostring(value) end
  local parts = {}
  local array_len = #value
  if array_len > 0 then
    for index = 1, array_len do
      local entry = value[index]
      if type(entry) == "string" then
        parts[#parts + 1] = '"' .. entry .. '"'
      else
        parts[#parts + 1] = inspect(entry, depth + 1)
      end
    end
    return "[" .. table.concat(parts, ", ") .. "]"
  end
  for key, entry in pairs(value) do
    parts[#parts + 1] = '"' .. tostring(key) .. '"=>' .. inspect(entry, depth + 1)
  end
  return "{" .. table.concat(parts, ", ") .. "}"
end

local function dbg(label, value)
  debug(label .. inspect(value))
end

-- DRC.message / Lich::Messaging bold.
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
local result = dr.command(command, arms, {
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

local function match_any(patterns, text)
  if text == nil or text == "" then return false end
  for _, pattern in ipairs(patterns or {}) do
    if dr.match(pattern, text) then return true end
  end
  return false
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

---------------------------------------------------------------------------
-- Flags mirror (Lich drinfomon Flags on dr.watch).
---------------------------------------------------------------------------

local flags = {}
combat_state.flags = flags

-- Every game line that ends an advance. "You have lost sight of your
-- target, so you stop advancing." (Ratti 2026-09-22) was missing and the
-- latch stayed on for two silent minutes.
combat_state.ADVANCE_STOPPED_PATTERNS = {
  "(?i)^You stop advancing",
  "(?i)^You retreat from combat",
  "(?i)^The .* stops you from advancing any farther",
  "(?i)^You have lost sight of your target, so you stop advancing",
}

-- Patterns arrive fully encoded by the caller: Lich compiles String flag
-- args case-insensitive (write those with a leading "(?i)") but Regexp
-- args keep their own flags (e.g. ct-using-repeating-crossbow mixes /i
-- and case-sensitive regexps) — so no blanket flag is applied here.
-- Registered-name tracking so Ruby's Flags.flags.keys enumeration has a
-- counterpart (hunt's before_dying sweeps the hunting-buddy-* prefix;
-- session-5 addition, recorded).
local registered_flag_names = {}

function flags.add(name, ...)
  local specs = {}
  for _, pattern in ipairs({ ... }) do
    specs[#specs + 1] = { pattern = pattern }
  end
  -- Registration failure must be LOUD: a pcall here buried the 2026-08-19
  -- live bug where the over-length ammo patterns were rejected and the
  -- ammo flags simply never existed (fired ammo left on the ground).
  -- Only reads/resets of foreign flags stay pcall-tolerant.
  local ok, err = pcall(dr.watch.add, name, specs)
  if not ok then
    error("flags.add('" .. tostring(name) .. "') was rejected by dr.watch: "
      .. tostring(err), 0)
  end
  registered_flag_names[name] = true
end

function flags.names()
  local names = {}
  for name in pairs(registered_flag_names) do names[#names + 1] = name end
  table.sort(names)
  return names
end

function flags.active(name)
  -- dr.watch.get -> result table | nil. A pattern hit reports
  -- reason="match"; watch.set(true) reports reason="set" (set(false)
  -- resets to pending). Both are Lich-truthy — requiring only "match"
  -- kept every manually-set flag (war-stomp-ready, pounce-ready)
  -- permanently false.
  local ok, result = pcall(dr.watch.get, name)
  if not ok or result == nil then return false end
  if result == true then return true end
  if result == false then return false end
  if type(result) ~= "table" then return false end
  return result.reason == "match" or result.reason == "set"
end

function flags.set(name, value)
  pcall(dr.watch.set, name, value == true)
end

function flags.reset(name)
  pcall(dr.watch.reset, name)
end

function flags.delete(name)
  pcall(dr.watch.remove, name)
  registered_flag_names[name] = nil
end

---------------------------------------------------------------------------
-- Balance tracker (drparser BalanceValue on the balance status line).
---------------------------------------------------------------------------

-- drvariables DR_BALANCE_VALUES, verbatim order = index 0-11.
local DR_BALANCE_VALUES = {
  "completely", "hopelessly", "extremely", "very badly", "badly",
  "somewhat off", "off", "slightly off", "solidly", "nimbly", "adeptly",
  "incredibly",
}
combat_state.DR_BALANCE_VALUES = DR_BALANCE_VALUES

local BALANCE_ALTERNATION = table.concat({
  "completely", "hopelessly", "extremely", "very badly", "badly",
  "somewhat off", "off", "slightly off", "solidly", "nimbly", "adeptly",
  "incredibly",
}, "|")

-- Longest-first so substring values ('off' in 'slightly off', 'badly' in
-- 'very badly') cannot shadow the real match during extraction.
local BALANCE_EXTRACT_ORDER = {
  "somewhat off", "slightly off", "very badly", "completely", "hopelessly",
  "extremely", "incredibly", "solidly", "nimbly", "adeptly", "badly", "off",
}

local balance_index = nil

local function ensure_balance_watch()
  pcall(dr.watch.add, "ct-balance-line", {
    -- drparser: /^(?:You are|\[You're)(?:.*,)? (balance) balanced?\b/
    -- (case-sensitive in Lich; the watch wrapper is not used here so no (?i))
    { pattern = "^(?:You are|\\[You're)(?:.*,)? (?:" .. BALANCE_ALTERNATION
        .. ") balanced?\\b" },
  })
end

-- DRStats.balance: 0-11 index of the last seen balance word, nil before
-- the first balance line.
function combat_state.balance()
  local ok, result = pcall(dr.watch.get, "ct-balance-line")
  if ok and result ~= nil and result.reason == "match" and result.match then
    for _, value in ipairs(BALANCE_EXTRACT_ORDER) do
      if dr.match("(?:^|[ '])" .. value .. " balanced?\\b", result.match) then
        for index, original in ipairs(DR_BALANCE_VALUES) do
          if original == value then balance_index = index - 1 end
        end
        break
      end
    end
    pcall(dr.watch.reset, "ct-balance-line")
  end
  return balance_index
end

---------------------------------------------------------------------------
-- Engine-state accessors (DRStats/DRSkill/DRSpells/DRRoom mirrors).
---------------------------------------------------------------------------

-- DRStats vitals via dr.vital(id) (open key space; fatigue = stamina in
-- engine naming).
function combat_state.mana() return tonumber(dr.vital("mana")) or 0 end
function combat_state.fatigue() return tonumber(dr.vital("stamina")) or 0 end
function combat_state.health() return tonumber(dr.vital("health")) or 0 end

-- Character info: LIVE from the engine's INFO snapshot (dr.char_info —
-- the connect-time quiet bootstrap, exactly Lich's drinfomon), so guild/
-- circle/agility/reflex come from the game and stay current when the
-- character circles. The migrated `character:` config block remains a
-- FALLBACK for engine builds without the bootstrap or before the INFO
-- response lands. Not cached: stats change mid-session.
local config_char_cache = nil
local function config_char()
  if config_char_cache == nil then
    local block = dr.settings.get("character")
    if type(block) ~= "table" then block = {} end
    config_char_cache = block
  end
  return config_char_cache
end

local warned_no_guild = false
local function char_info()
  if dr.char_info ~= nil then
    local live = dr.char_info()
    if live and live.observed and live.guild ~= "" then return live end
  end
  local block = config_char()
  if (block.guild == nil or block.guild == "") and not warned_no_guild then
    warned_no_guild = true
    message("combat-state: guild is not known yet (no INFO snapshot and no"
            .. " character.guild config); guild-gated combat behavior will"
            .. " not trigger.")
  end
  return block
end

local function guild_is(name)
  return tostring(char_info().guild or "") == name
end

combat_state.barbarian = function() return guild_is("Barbarian") end
combat_state.ranger = function() return guild_is("Ranger") end
combat_state.empath = function() return guild_is("Empath") end
combat_state.trader = function() return guild_is("Trader") end
combat_state.necromancer = function() return guild_is("Necromancer") end
combat_state.moon_mage = function() return guild_is("Moon Mage") end
combat_state.warrior_mage = function() return guild_is("Warrior Mage") end
combat_state.bard = function() return guild_is("Bard") end
combat_state.paladin = function() return guild_is("Paladin") end
combat_state.thief = function() return guild_is("Thief") end
combat_state.cleric = function() return guild_is("Cleric") end
-- Raw guild string (DRStats.guild) for div maps like DRC.set_stance.
combat_state.guild = function() return tostring(char_info().guild or "") end
combat_state.circle = function() return tonumber(char_info().circle) or 0 end
combat_state.agility = function() return tonumber(char_info().agility) or 0 end
combat_state.reflex = function() return tonumber(char_info().reflex) or 0 end

-- DRSkill.getxp / getrank (unknown skill -> 0, matching Lich nil-flow).
-- Lich forces exp=34 whenever rank>=1750 (drskill.rb:26,92) so capped
-- skills always read mind-locked (post-audit fidelity fix, session 5).
local function skill_xp(name)
  if name == nil or name == "" then return 0 end
  local record = dr.skills.get(name)
  if record == nil then return 0 end
  if (tonumber(record.rank) or 0) >= 1750 then return 34 end
  return tonumber(record.mindstate) or 0
end
combat_state.skill_xp = skill_xp

local function skill_rank(name)
  if name == nil or name == "" then return 0 end
  local record = dr.skills.get(name)
  if record == nil then return 0 end
  return tonumber(record.rank) or 0
end
combat_state.skill_rank = skill_rank

-- DRSpells.active_spells[name] truthiness. Names come from the shared
-- Lich percWindow parse (45) — raw entry.name is the whole line for
-- non-roisaen durations (cyclics show "(Indefinite)").
local function spell_active(name)
  for _, entry in ipairs(dr.active_spells() or {}) do
    local parsed = dr.spells.parse_active_entry(entry)
    if parsed and parsed.name == name then return true end
  end
  return false
end
combat_state.spell_active = spell_active

-- Lich npc-name pipeline (drdefs.rb clean_npc_string, ported verbatim
-- 2026-08-19 after live `app a void-black umbral moth quick` was
-- rejected — the game wants the bare noun `app moth quick`, confirmed
-- in every commandtap baseline). EVERY DRRoom.npcs consumer assumes
-- this representation: appraise/face/attack targets, ignored_npcs
-- filtering (nouns like "cat" never matched our display names, so
-- ignored npcs inflated the room count), skin/arrange targets, and the
-- dance-threshold npc counts. Pipeline: canonical-name collapse ->
-- "X and Y" keeps the last -> strip " [glowing] with ..." tails ->
-- final noun ([A-Za-z'-]+$) -> sort -> ordinals on duplicates
-- ("second moth"). drdefs.rb:176-266 + drvariables.rb ORDINALS.
local NPC_ORDINALS = {
  "first", "second", "third", "fourth", "fifth", "sixth", "seventh",
  "eighth", "ninth", "tenth", "eleventh", "twelfth", "thirteenth",
  "fourteenth", "fifteenth", "sixteenth", "seventeenth", "eighteenth",
  "nineteenth", "twentieth",
}

-- DRDefsPattern::CREATURE_NORMALIZATIONS, merged with the profile's
-- custom_creature_normalizations (wired from GameState settings).
local CREATURE_NORMALIZATIONS = {
  "alfar warrior", "sinewy leopard", "lesser naga",
}
local custom_creature_normalizations = {}

function combat_state.set_custom_creature_normalizations(list)
  custom_creature_normalizations = type(list) == "table" and list or {}
end

-- normalize_creature_names: longest canonical name CONTAINED in the
-- original text wins (plain substring check, as in the Ruby hot path).
local function normalize_creature_name(text)
  local best = nil
  local function consider(name)
    if type(name) == "string" and name ~= ""
        and string.find(text, name, 1, true) ~= nil
        and (best == nil or #name > #best) then
      best = name
    end
  end
  for _, name in ipairs(CREATURE_NORMALIZATIONS) do consider(name) end
  for _, name in ipairs(custom_creature_normalizations) do consider(name) end
  return best or text
end

local function clean_npc_names(raw_names)
  local cleaned = {}
  for _, raw in ipairs(raw_names or {}) do
    local text = normalize_creature_name(tostring(raw or ""))
    -- Ruby split(/\sand\s/).last — keep the last segment (bug-faithful
    -- for names that contain " and "). Game text separates with plain
    -- spaces, so a literal " and " find matches the Ruby here.
    while true do
      local _, separator_end = string.find(text, " and ", 1, true)
      if separator_end == nil then break end
      text = string.sub(text, separator_end + 1)
    end
    -- GLOWING_WITH: sub(/(?:\sglowing)?\swith\s.*/, '') — remove from
    -- the leftmost " [glowing] with " to the end.
    local head = dr.captures("^(.*?)(?:\\sglowing)?\\swith\\s", text)
    if head then text = head[2] end
    -- CREATURE_NAME: strip.scan(/[A-Za-z'-]+$/).first — the final noun;
    -- a name with no extractable noun compacts away, as in the Ruby.
    local final = dr.captures("([A-Za-z'-]+)\\s*$", text)
    if final then cleaned[#cleaned + 1] = final[2] end
  end
  table.sort(cleaned)
  -- add_ordinals_to_duplicates: the sorted list groups duplicates, so a
  -- single pass with per-name counts reproduces uniq-then-count.times.
  local result, counted = {}, {}
  for _, name in ipairs(cleaned) do
    counted[name] = (counted[name] or 0) + 1
    local occurrence = counted[name]
    if occurrence == 1 then
      result[#result + 1] = name
    else
      result[#result + 1] =
        (NPC_ORDINALS[occurrence] or (occurrence .. "th")) .. " " .. name
    end
  end
  return result
end
combat_state.clean_npc_names = clean_npc_names

-- DRRoom.npcs: cleaned nouns of LIVE npcs (dead ones are excluded by
-- the parser in Lich; the engine roster carries a dead flag instead).
local function live_room_npcs()
  local names = {}
  for _, npc in ipairs((dr.field("room") or {}).npc_roster or {}) do
    if not npc.dead then names[#names + 1] = npc.display_name end
  end
  return clean_npc_names(names)
end
-- Exported for the pet checks (Commands "Only when in the room", the pet
-- buff, the command after a pet cast): they read the FULL room list, as
-- Lich's DRRoom.npcs does, so a pet on Ignored creatures still counts as
-- present (Alaint 2026-10-07: the hunt manipulated its own warrior; the
-- cure is ignoring it, which must not switch the pet checks off).
combat_state.live_room_npcs = live_room_npcs

-- Unified creature records retain the parser's ordered name/id join. Keep the
-- old cleaned noun labels for policy and fallback, but never use those labels
-- as identity when an observed exist id is available.
local function creature_records()
  local records = {}
  for _, creature in ipairs(dr.creatures() or {}) do
    if creature.display_name ~= "" then
      local cleaned = clean_npc_names({ creature.display_name })
      if #cleaned > 0 then
        records[#records + 1] = {
          id = creature.id ~= "" and creature.id or nil,
          identity_known = creature.identity_known == true,
          display_name = creature.display_name,
          noun = creature.noun ~= "" and creature.noun or cleaned[1],
          target_name = cleaned[1],
          room_uid = creature.room_uid,
          observation_generation = creature.observation_generation,
          flags = creature.flags or {},
        }
      end
    end
  end
  table.sort(records, function(left, right)
    if left.target_name ~= right.target_name then
      return left.target_name < right.target_name
    end
    return tostring(left.id or "") < tostring(right.id or "")
  end)
  local occurrences = {}
  for _, record in ipairs(records) do
    local noun = record.target_name
    occurrences[noun] = (occurrences[noun] or 0) + 1
    if occurrences[noun] > 1 then
      record.target_name =
        (NPC_ORDINALS[occurrences[noun]] or (occurrences[noun] .. "th"))
        .. " " .. noun
    end
  end
  return records
end
combat_state.creature_records = creature_records

local function live_creature_records()
  local records = {}
  for _, creature in ipairs(creature_records()) do
    if not creature.flags.dead then records[#records + 1] = creature end
  end
  return records
end
combat_state.live_creature_records = live_creature_records

-- Array difference preserving order (Ruby Array#-).
local function array_minus(list, remove)
  local removed = {}
  for _, value in ipairs(remove or {}) do removed[value] = true end
  local result = {}
  for _, value in ipairs(list or {}) do
    if not removed[value] then result[#result + 1] = value end
  end
  return result
end
combat_state.array_minus = array_minus

local function array_includes(list, value)
  for _, entry in ipairs(list or {}) do
    if entry == value then return true end
  end
  return false
end
combat_state.array_includes = array_includes

-- A Studio text field holding one or more names ("Small Edged" or
-- "Small Edged; Small Blunt") read as the list the .lic expected. Lich's
-- String#include? made a bare string work by substring; a Lua ipairs over
-- a string matches nothing, so Backstab typed in the Studio never fired
-- (Ratti 2026-09-13). Tables pass through.
local function text_list(value)
  if type(value) == "table" then return value end
  local text = tostring(value or "")
  local values = {}
  local cursor = 1
  while cursor <= #text do
    local comma = string.find(text, ",", cursor, true)
    local semicolon = string.find(text, ";", cursor, true)
    local boundary = comma
    if semicolon and (not boundary or semicolon < boundary) then boundary = semicolon end
    local piece = boundary and string.sub(text, cursor, boundary - 1) or string.sub(text, cursor)
    local captures = dr.captures("^\\s*(.*?)\\s*$", piece)
    piece = captures and captures[2] or piece
    if piece ~= "" then values[#values + 1] = piece end
    if not boundary then break end
    cursor = boundary + 1
  end
  return values
end
combat_state.text_list = text_list

-- DRC.list_to_array: split on ',' / 'and' only when followed by an
-- article (a/an/some/the). The sandbox guards Lua-pattern string functions,
-- so this is a token scan (via equipment.split_words): a separator is a
-- trailing-comma token or an "and" token whose next word is an article.
-- Non-separator commas lose the comma character itself (Ruby keeps it);
-- the consumer takes each item's final noun, so decisions are identical
-- for the game's combo-list grammar. (Lich also skips an optional
-- <pushBold/> at the boundary; analyze lists are plain in the journal.)
local function is_article(word)
  local lowered = string.lower(tostring(word or ""))
  return lowered == "a" or lowered == "an" or lowered == "some"
      or lowered == "the"
end

local function list_to_array(list)
  local tokens = equipment.split_words(tostring(list or ""))
  local items = {}
  local current = {}
  local function close_item()
    if #current > 0 then
      items[#items + 1] = table.concat(current, " ")
      current = {}
    end
  end
  local index = 1
  while index <= #tokens do
    local token = tokens[index]
    local next_token = tokens[index + 1]
    if token == "and" and is_article(next_token) then
      close_item()
    elseif token:sub(-1) == "," then
      local bare = token:sub(1, -2)
      if bare ~= "" then current[#current + 1] = bare end
      if next_token == "and" and is_article(tokens[index + 2]) then
        close_item()
        index = index + 1 -- consume the "and" too
      elseif is_article(next_token) then
        close_item()
      end
    else
      current[#current + 1] = token
    end
    index = index + 1
  end
  close_item()
  return items
end

-- DRC.list_to_nouns.
local function list_to_nouns(list)
  local nouns = {}
  for _, long_name in ipairs(list_to_array(list)) do
    local noun = equipment.get_noun(long_name)
    if noun ~= nil and noun ~= "" then nouns[#nouns + 1] = noun end
  end
  return nouns
end
combat_state.list_to_nouns = list_to_nouns

-- Seam guards for not-yet-ported framework modules.
local function arcana()
  if dr.combat_arcana == nil then
    error("combat-state: dr.combat_arcana (DRCA cambrinth/avtalia machinery)"
          .. " is not loaded — built at the SpellProcess sitting", 0)
  end
  return dr.combat_arcana
end

local function summoning()
  if dr.summoning == nil then
    error("combat-state: dr.summoning (DRCS summoned weapons) is not ported;"
          .. " summoned_weapons config cannot run yet", 0)
  end
  return dr.summoning
end

---------------------------------------------------------------------------
-- Skill-group globals ($martial_skills etc.). Runtime-mutable exactly like
-- the .lic ($aim_skills << 'Brawling' for blowgun; offhand_thrown).
---------------------------------------------------------------------------

local groups = {
  martial_skills = { "Brawling" },
  edged_skills = { "Small Edged", "Large Edged", "Twohanded Edged" },
  blunt_skills = { "Small Blunt", "Large Blunt", "Twohanded Blunt" },
  staff_skills = { "Staves" },
  polearm_skills = { "Polearms" },
  thrown_skills = { "Heavy Thrown", "Light Thrown", "Missile Mastery" },
  twohanded_skills = { "Twohanded Edged", "Twohanded Blunt" },
  aim_skills = { "Bow", "Slings", "Crossbow" },
  tactics_actions = { "bob", "weave", "circle" },
}
groups.melee_skills = flatten(groups.edged_skills, groups.blunt_skills,
                              groups.staff_skills, groups.polearm_skills,
                              { "Melee Mastery" })
groups.ranged_skills = flatten(groups.thrown_skills, groups.aim_skills,
                               { "Missile Mastery" })
groups.non_dance_skills = flatten(groups.ranged_skills,
                                  { "Brawling", "Offhand Weapon" })
combat_state.groups = groups

---------------------------------------------------------------------------
-- GameState.
---------------------------------------------------------------------------

local GameState = {}
GameState.__index = GameState
combat_state.GameState = GameState

-- The one settings reader for the combat libraries (63 to 67 route their
-- local setting() through it). dr.settings.get returns (value, reason). A
-- setting that is simply absent (unknown_setting) or has no settings
-- service behind it (unavailable: the offline harnesses) reads as nil.
-- Any OTHER nil reason is a hard stop naming the setting. Live
-- 2026-10-07 (Alaint): GrayDR, started before a manifest hot-drop, judged
-- the new Commands row "not a supported choice", handed the hunt nil for
-- the whole training_abilities list, and the trainer ran hunt after hunt
-- with no abilities at all (Perc included) and not one line saying so.
function combat_state.read_setting(path)
  local value, reason = dr.settings.get(path)
  if value == nil and reason ~= nil and reason ~= "unknown_setting"
      and reason ~= "unavailable" then
    error("FATAL: the setting '" .. tostring(path) .. "' could not be read ("
          .. tostring(reason) .. "). Its saved value does not pass the checks"
          .. " of the GrayDR that is running. If the Configuration Studio or a"
          .. " script was updated after GrayDR started, restart GrayDR;"
          .. " otherwise fix that setting in the Studio.", 0)
  end
  return value
end

local function setting(key)
  -- read_setting returns only the value, so call sites like
  -- tonumber(setting(x)) never see the reason string.
  local canonical = {
    cambrinth = "magic.cambrinth",
    cambrinth_cap = "magic.cambrinth_cap",
    cambrinth_invoke_exact_amount = "magic.cambrinth_invoke_exact_amount",
  }
  -- The Magic page's cambrinth fields are the only ones (Brachius 2026-10-04:
  -- the old top-level copies were duplicates and are gone).
  return combat_state.read_setting(canonical[key] or key)
end

-- settings.X || default (the .lic's in-code fallbacks, ported verbatim;
-- yaml-layer defaults are the config-migration sitting's job).
local function setting_or(key, default)
  local value = setting(key)
  if value == nil then return default end
  return value
end

function combat_state.new()
  local self = setmetatable({}, GameState)
  debug("New GameState")

  -- public
  self.mob_died = false
  self.last_weapon_skill = nil
  self.danger = false
  self.parrying = false
  self.casting = false
  self.need_bundle = true
  self.cooldown_timers = {}
  self.no_stab_current_mob = false
  self.loaded = false
  self.cast_timer = nil
  self.casting_moonblade = false
  self.casting_sorcery = false
  self.casting_cyclic = false
  self.hide_on_cast = false
  self.casting_regalia = false
  self.regalia_cancel = false
  self.last_regalia_type = nil
  self.swap_regalia_type = nil
  self.starlight_values = nil
  self.casting_weapon_buff = false
  self.casting_consume = false
  self.prepare_consume = false
  self.prepare_nr = false
  self.casting_nr = false
  self.prepare_cfb = false
  self.casting_cfb = false
  self.prepare_cfw = false
  self.casting_cfw = false
  self.use_charged_maneuvers = false
  self.wounds = {}
  self.blessed_room = false
  self.charges_total = nil
  self.skip_all_weapon_max_check = false
  self.current_creature = nil
  self.creature_room_uid = nil
  self.target_face_confirmed = false
  self.implicit_target_fallback = false
  self.advancing_target_id = nil
  self.advancing_started_at = nil

  -- private
  self.clean_up_step = nil
  self.target_weapon_skill = -1
  self.no_skins = {}
  self.no_dissect = {}
  self.constructs = {}
  self.no_stab_mobs = {}
  self.no_loot = {}
  self.dancing = false
  self.retreating = false
  self.action_count = 0
  self.charges = nil
  self.aim_queue = {}
  self.dance_queue = {}
  self.analyze_combo_array = {}
  self.currently_whirlwinding = false
  self.avtalia_cambrinth = {}
  self.barb_analyzes_order = { "accuracy", "damage", "balance", "flame" }
  self.barb_analyzes = { accuracy = 50, damage = 125, balance = 600, flame = 0 }

  self.left_hand_free = setting("left_hand_free")
  dbg("  @left_hand_free: ", self.left_hand_free)
  self.dynamic_dance_skill = setting("dynamic_dance_skill")
  dbg("  @dynamic_dance_skill: ", self.dynamic_dance_skill)
  self.dance_skill = setting("dance_skill")
  dbg("  @dance_skill: ", self.dance_skill)
  self.target_action_count = setting("combat_trainer_action_count")
  dbg("  @target_action_count: ", self.target_action_count)
  self.target_action_count_original = self.target_action_count
  self.dance_threshold = tonumber(setting("dance_threshold")) or 0
  dbg("  @dance_threshold: ", self.dance_threshold)
  self.retreat_threshold = setting("retreat_threshold")
  dbg("  @retreat_threshold: ", self.retreat_threshold)
  self.damaris_weapon_sets = setting("damaris_weapon_sets")
  dbg("  @damaris_weapon_sets: ", self.damaris_weapon_sets)

  -- Identify the current state the damaris weapons are turned to.
  if self.damaris_weapon_sets then
    dr.log("Identifying the current state of your Damaris weapons...")
  end
  self.damaris_weapon_states = {}
  for group, weapons in pairs(self.damaris_weapon_sets or {}) do
    local found = nil
    for _, each_weapon in ipairs(weapons) do
      local item = equipment.item_by_desc(each_weapon)
      -- Lich: DRCI.exists?(item.short_name, item.container) — nil item
      -- flows nil short_name/container through the NilClass patch.
      if item and equipment.drci_exists(item:short_name(), item.container) then
        found = each_weapon
        break
      end
    end
    self.damaris_weapon_states[group] = found
  end
  dbg("  @damaris_weapon_states: ", self.damaris_weapon_states)

  self.summoned_weapons = setting("summoned_weapons")
  dbg("  @summoned_weapons: ", self.summoned_weapons)
  self.target_increment = setting("combat_trainer_target_increment")
  dbg("  @target_increment: ", self.target_increment)
  self.target_increment_original = self.target_increment
  self.ignore_weapon_mindstate = setting("combat_trainer_ignore_weapon_mindstate")
  dbg("  @ignore_weapon_mindstate: ", self.ignore_weapon_mindstate)
  self.gain_check = tonumber(setting("combat_trainer_gain_check")) or 0
  dbg("  @gain_check: ", self.gain_check)
  self.offhand_gain_check = tonumber(setting("combat_trainer_offhand_gain_check")) or 0
  dbg("  @offhand_gain_check: ", self.offhand_gain_check)
  self.strict_weapon_stance_value = setting("strict_weapon_stance")
  dbg("  @strict_weapon_stance: ", self.strict_weapon_stance_value)

  self.stances = setting("stances") or {}
  dbg("  @stances: ", self.stances)
  for key, stance_list in pairs(self.stances) do
    local has_legacy = false
    for _, entry in ipairs(stance_list) do
      if entry == "evasion" or entry == "parry" or entry == "shield" then
        has_legacy = true
      end
    end
    if has_legacy then
      message("Please update to the latest version of stance: settings!")
      local legacy = { parry = "Parry Ability", shield = "Shield Usage",
                       evasion = "Evasion" }
      for index, entry in ipairs(stance_list) do
        stance_list[index] = legacy[entry] or entry
      end
    end
    for _, canonical in ipairs({ "Evasion", "Shield Usage", "Parry Ability" }) do
      if not array_includes(stance_list, canonical) then
        stance_list[#stance_list + 1] = canonical
      end
    end
    if #stance_list ~= 3 then
      message("Error: stance settings for " .. tostring(key)
              .. " include invalid stance.")
      error("combat-state: invalid stances config", 0) -- .lic exits here
    end
  end
  dbg("Modified stances: ", self.stances)

  self.weapons_to_train = setting("weapon_training") or {}
  dbg("  @weapons_to_train: ", self.weapons_to_train)
  if self:is_brawling_ranged() then
    debug("Augmenting ranged groups due to brawling with blowgun")
    groups.aim_skills[#groups.aim_skills + 1] = "Brawling"
    groups.ranged_skills[#groups.ranged_skills + 1] = "Brawling"
  end

  self.last_exp = -1
  self.last_action_count = 0
  self.no_gain_list = {}
  for skill_name in pairs(self.weapons_to_train) do
    self.no_gain_list[skill_name] = 0
  end
  dbg("  @no_gain_list: ", self.no_gain_list)

  self.offhand_last_exp = -1
  self.last_offhand_skill = ""
  self.offhand_blacklist = {}

  -- aiming_trainables ∩ weapon_training keys, then Tactics added back in.
  local intersect = {}
  for _, skill_name in ipairs(setting("aiming_trainables") or {}) do
    if self.weapons_to_train[skill_name] ~= nil then
      intersect[#intersect + 1] = skill_name
    end
  end
  if array_includes(setting("aiming_trainables") or {}, "Tactics") then
    intersect[#intersect + 1] = "Tactics"
  end
  self.aiming_trainables = intersect

  self.offhand_no_gain_list = {}
  for _, skill_name in ipairs(self.aiming_trainables) do
    self.offhand_no_gain_list[skill_name] = 0
  end
  dbg("  @offhand_no_gain_list: ", self.offhand_no_gain_list)
  self.focus_threshold_active = false
  self.focus_threshold = tonumber(setting("combat_trainer_focus_threshold")) or 0
  dbg("  @focus_threshold: ", self.focus_threshold)

  self.use_stealth_attacks = setting("use_stealth_attacks")
  dbg("  @use_stealth_attacks: ", self.use_stealth_attacks)
  self.use_stealth_ranged = setting("use_stealth_ranged")
  dbg("  @use_stealth_ranged: ", self.use_stealth_ranged)
  -- Studio dropdown "Stealth attacks stop when this skill locks" (native
  -- addition 2026-09-14): a Thief whose Stealth sits far above the hunt
  -- never locks it, so Backstab is the gate that matters for them.
  local stop_skill = setting("stealth_attack_stop_skill")
  if type(stop_skill) ~= "string" or stop_skill == "" then stop_skill = "Stealth" end
  self.stealth_stop_skill = stop_skill
  dbg("  @stealth_stop_skill: ", self.stealth_stop_skill)
  self.ambush = setting("ambush")
  dbg("  @ambush: ", self.ambush)
  self.backstab = text_list(setting("backstab"))
  self.backstab_past_mindlock = setting("backstab_past_mindlock")
  dbg("  @backstab: ", self.backstab)
  self.ambush_stun_weapons = text_list(setting("ambush_stun_weapons"))
  -- Native addition 2026-09-14: Ambush Choke as a Backstab trainer, same
  -- box shape as the stun list (any weapon; Choke has no weapon rule).
  self.ambush_choke_weapons = text_list(setting("ambush_choke_weapons"))
  dbg("  @ambush_choke_weapons: ", self.ambush_choke_weapons)

  -- Studio switch "Use charged maneuvers" (native addition 2026-09-01; Lich
  -- has no off switch). No = the feature is absent for this character: the
  -- maneuver list reads as empty, "Charged Maneuver" in training abilities
  -- never arms it, and the Bow/dual-load conflict check below never fires.
  self.charged_maneuvers_enabled = setting("use_charged_maneuvers") ~= false
  dbg("  @charged_maneuvers_enabled: ", self.charged_maneuvers_enabled)
  self.charged_maneuvers = self.charged_maneuvers_enabled
    and (setting("charged_maneuvers") or {}) or {}
  dbg("  @charged_maneuvers: ", self.charged_maneuvers)
  -- Initialize the maneuver timers (future-ready times; see
  -- charged_maneuver_off_cooldown).
  for _, maneuver in pairs(self.charged_maneuvers) do
    self.cooldown_timers[string.lower(maneuver)] = os.time()
  end

  self.prioritize_maneuver_doublestrike = setting("prioritize_maneuver_doublestrike")
  dbg("  @prioritize_maneuver_doublestrike: ", self.prioritize_maneuver_doublestrike)

  self.doublestrike_trainables = {}
  for _, skill_name in ipairs(setting("doublestrike_trainables") or {}) do
    if self.weapons_to_train[skill_name] ~= nil then
      self.doublestrike_trainables[#self.doublestrike_trainables + 1] = skill_name
    end
  end
  dbg("  @doublestrike_trainables: ", self.doublestrike_trainables)

  self.fatigue_regen_threshold = tonumber(setting("fatigue_regen_threshold")) or 0
  dbg("  @fatigue_regen_threshold: ", self.fatigue_regen_threshold)
  self.balance_regen_threshold = tonumber(setting("balance_regen_threshold")) or 0
  dbg("  @balance_regen_threshold: ", self.balance_regen_threshold)
  self.aim_fillers = setting("aim_fillers") or {}
  dbg("  @aim_fillers: ", self.aim_fillers)
  self.aim_fillers_stealth = setting("aim_fillers_stealth") or {}
  dbg("  @aim_fillers_stealth: ", self.aim_fillers_stealth)
  self.dance_actions = setting("dance_actions") or {}
  dbg("  @dance_actions: ", self.dance_actions)
  self.dance_actions_stealth = setting("dance_actions_stealth")
  dbg("  @dance_actions_stealth: ", self.dance_actions_stealth)
  self.ignored_npcs = setting("ignored_npcs")
  dbg("  @ignored_npcs: ", self.ignored_npcs)
  -- Feed the npc-name pipeline's canonical-name merge (Lich reads the
  -- same custom_creature_normalizations setting at parse time).
  combat_state.set_custom_creature_normalizations(
    setting("custom_creature_normalizations"))

  if setting("dual_load") == true and self.charged_maneuvers["Bow"] ~= nil then
    message("Dual load is not compatible with using Bows with"
            .. " charged_maneuvers!  Remove Bow from charged_maneuvers if you"
            .. " want to use dual load.\n\nTurning off Dual Load.")
    self.dual_load = false
  else
    self.dual_load = setting("dual_load")
  end
  dbg("  @dual_load: ", self.dual_load)

  self.summoned_weapons_adjective = setting("summoned_weapons_adjective")
  dbg("  @summoned_weapons_adjective: ", self.summoned_weapons_adjective)
  self.summoned_weapons_element = setting("summoned_weapons_element")
  dbg("  @summoned_weapons_element: ", self.summoned_weapons_element)
  self.summoned_weapons_ingot = setting("summoned_weapons_ingot")
  dbg("  @summoned_weapons_ingot: ", self.summoned_weapons_ingot)
  self.stop_on_bleeding = setting("stop_hunting_if_bleeding")
  dbg("  @stop_on_bleeding: ", self.stop_on_bleeding)
  self.cambrinth = setting("cambrinth")
  dbg("  @cambrinth: ", self.cambrinth)
  self.stored_cambrinth = setting("stored_cambrinth")
  dbg("  @stored_cambrinth: ", self.stored_cambrinth)
  self.cambrinth_cap = setting("cambrinth_cap")
  dbg("  @cambrinth_cap: ", self.cambrinth_cap)
  self.use_weak_attacks = setting("use_weak_attacks")
  dbg("  @use_weak_attacks: ", self.use_weak_attacks)
  self.use_analyze_combos = setting("use_analyze_combos") or setting("use_barb_combos")
  dbg(" @use_analyze_combos: ", self.use_analyze_combos) -- one space, as in the .lic
  self.skip_last_kill = setting("skip_last_kill")
  dbg("  @skip_last_kill: ", self.skip_last_kill)
  self.attack_overrides = setting("attack_overrides") or {}
  dbg("  @attack_overrides: ", self.attack_overrides)
  self.using_light_crossbow = setting("using_light_crossbow")
  dbg("  @using_light_crossbow: ", self.using_light_crossbow)
  self.combat_training_abilities_target =
    tonumber(setting("combat_training_abilities_target")) or 0
  dbg("  @combat_training_abilities_target: ", self.combat_training_abilities_target)
  self.whirlwind_trainables = setting("whirlwind_trainables") or {}
  dbg("  @whirlwind_trainables: ", self.whirlwind_trainables)
  self.flame_inner_fire_threshold = tonumber(setting("flame_inner_fire_threshold")) or 0
  dbg("  @flame_inner_fire_threshold: ", self.flame_inner_fire_threshold)
  -- .lic: !(whirlwind_trainables && charged_maneuvers) — truthiness of the
  -- raw settings values (both non-nil -> false).
  self.flame_for_ww_expertise =
    not (setting("whirlwind_trainables") ~= nil
         and self.charged_maneuvers_enabled and setting("charged_maneuvers") ~= nil)
  dbg("  @flame_for_ww_expertise: ", self.flame_for_ww_expertise)
  self.flame_expertise_training_threshold =
    tonumber(setting("flame_expertise_training_threshold")) or 0
  dbg("  @flame_expertise_training_threshold: ", self.flame_expertise_training_threshold)
  self.stomp_on_cooldown = setting("war_stomp_on_cooldown")
  dbg("  @stomp_on_cooldown: ", self.stomp_on_cooldown)
  self.stomp_to_engage = setting("stomp_to_engage")
  dbg("  @stomp_to_engage: ", self.stomp_to_engage)
  self.pounce_on_cooldown = setting("pounce_on_cooldown")
  dbg("  @pounce_on_cooldown: ", self.pounce_on_cooldown)
  self.pounce_to_engage = setting("pounce_to_engage")
  dbg("  @pounce_to_engage: ", self.pounce_to_engage)
  self.avtalia_array = setting("avtalia_array") or {}
  dbg("  @avtalia_array: ", self.avtalia_array)
  self.cambrinth_invoke_exact_amount = setting("cambrinth_invoke_exact_amount")
  dbg("  @cambrinth_invoke_exact_amount: ", self.cambrinth_invoke_exact_amount)
  self.rush_to_engage = setting("maneuver_rush_to_engage")
  dbg("  @rush_to_engage: ", self.rush_to_engage)
  self.rush_shield = setting("maneuver_rush_shield")
  dbg("  @rush_shield: ", self.rush_shield)
  self.rush_retreat_skip = setting("maneuver_rush_skip_retreat")
  dbg("  @rush_retreat_skip: ", self.rush_retreat_skip)
  self.rush_engage_only = setting("maneuver_rush_engage_only")
  -- .lic 5241 prints this under the @rush_shield label — quirk kept.
  dbg("  @rush_shield: ", self.rush_engage_only)

  if self.use_analyze_combos and combat_state.barbarian() then
    flags.add("ct-accuracy-ready", "(?i)You sense your combat accuracy decrease")
    flags.set("ct-accuracy-ready", true)
    flags.add("ct-damage-ready", "(?i)You sense your ability to land deadly blows decrease")
    flags.set("ct-damage-ready", true)
    flags.add("ct-balance-ready", "(?i)Your enhanced balance escapes")
    flags.set("ct-balance-ready", true)
  end

  if combat_state.barbarian() then
    flags.add("ct-barbarian-whirlwind",
              "(?i)Your inner fire roils with a rising desire to unleash a whirlwind attack!")
    flags.add("ct-barbarian-whirlwind-expired", "(?i)The whirlwind moment passes.")
    debug("Improved whirlwind flags reset")
  end

  -- ENGAGE is asynchronous: the command confirms that advancement began,
  -- then the game reports arrival later. Track that interval so combat
  -- actions do not repeatedly fail out-of-range and resend ENGAGE while the
  -- character is already closing on the same creature.
  flags.add("ct-advance-melee",
            "(?i)^You close to melee range on",
            "(?i)^You are already at melee range")
  flags.add("ct-advance-stopped",
            (table.unpack or unpack)(combat_state.ADVANCE_STOPPED_PATTERNS))

  self.dedicated_camb_use = setting("dedicated_camb_use")
  dbg(" @dedicated_camb_use: ", self.dedicated_camb_use) -- one space, as in the .lic

  if setting("offhand_thrown") then
    groups.thrown_skills[#groups.thrown_skills + 1] = "Offhand Weapon"
  end

  self.is_empath = combat_state.empath()
  dbg("  @is_empath: ", self.is_empath)
  self.construct_mode = setting("construct") or false
  dbg("  @construct_mode: ", self.construct_mode)
  -- field named apart from the is_permashocked() method (Lua shares the
  -- namespace; Ruby @ivar vs method? did not)
  self.permashocked_setting = setting("permashocked")
  dbg("  @is_permashocked: ", self.permashocked_setting)
  self.undead_mode = setting("undead") or false
  dbg("  @undead_mode: ", self.undead_mode)
  self.innocence_mode = setting("innocence") or false
  dbg("  @innocence_mode: ", self.innocence_mode)

  self.import_constructs_list = setting("import_constructs_list") or false
  dbg("  @import_constructs_list: ", self.import_constructs_list)
  self.import_undeads_list = setting("import_undeads_list") or false
  dbg("  @import_undeads_list: ", self.import_undeads_list)
  if self.import_constructs_list then
    self.constructs = flatten(dr_combat_data.constructs)
  else
    self.constructs = {}
  end
  dbg("  @constructs: ", self.constructs)
  if self.import_undeads_list then
    self.undeads = flatten(dr_combat_data.undeads)
  else
    self.undeads = {}
  end
  dbg("  @undeads: ", self.undeads)

  ensure_balance_watch()
  return self
end

---------------------------------------------------------------------------
-- Cleanup state machine.
---------------------------------------------------------------------------

function GameState:next_clean_up_step()
  debug("Changing from clean up step " .. tostring(self.clean_up_step))
  if self.clean_up_step == nil then
    -- Ruby: @stop_on_bleeding && bleeding? (the Lich IconBLEEDING global).
    if self.stop_on_bleeding and dr.status("IconBLEEDING") == "y" then
      self.clean_up_step = "clear_magic"
    elseif self.skip_last_kill then
      self.clean_up_step = "clear_magic"
    else
      self.clean_up_step = "kill"
    end
  elseif self.clean_up_step == "kill" then
    self.clean_up_step = "clear_magic"
  elseif self.clean_up_step == "clear_magic" then
    self.clean_up_step = "dismiss_pet"
  elseif self.clean_up_step == "dismiss_pet" then
    self.clean_up_step = "stow"
  elseif self.clean_up_step == "stow" then
    self.clean_up_step = "done"
  end
end

function GameState:cleaning_up() return self.clean_up_step ~= nil end
function GameState:finish_killing() return self.clean_up_step == "kill" end

function GameState:force_cleanup()
  if self.clean_up_step == "kill" then
    self.clean_up_step = "clear_magic"
  end
end

function GameState:finish_spell_casting() return self.clean_up_step == "clear_magic" end
function GameState:dismiss_pet() return self.clean_up_step == "dismiss_pet" end
function GameState:stowing() return self.clean_up_step == "stow" end
function GameState:done_cleaning_up() return self.clean_up_step == "done" end

---------------------------------------------------------------------------
-- Engagement gates.
---------------------------------------------------------------------------

function GameState:can_engage()
  if not self:can_face() then return false end
  if self:is_retreating() then return false end
  if self:is_advancing() then return false end
  return true
end

function GameState:can_face()
  if self.innocence_mode then return false end
  if #self:npcs() == 0 then return false end
  if not self:target_creature() then return false end
  return true
end

function GameState:is_offense_allowed()
  if self:is_permashocked() then return true end
  if self.construct_mode then return true end
  if self.undead_mode and spell_active("Absolution") then return true end
  return false
end

function GameState:is_permashocked()
  if not self.is_empath then return true end
  if self.permashocked_setting then return true end
  return false
end

---------------------------------------------------------------------------
-- Weapon info.
---------------------------------------------------------------------------

function GameState:update_weapon_info(weapon_skill)
  self.last_weapon_skill = self.current_weapon_skill
  self.current_weapon_skill = weapon_skill
end

function GameState:attack_override(skill)
  if skill ~= nil and skill ~= "" then return self.attack_overrides[skill] end
  return self.attack_overrides[self:weapon_skill()]
end

function GameState:whirlwind_offhand_name()
  return self.weapons_to_train[self.current_whirlwind_offhand_skill]
end

function GameState:update_whirlwind_weapon_info(weapon_skill)
  self.last_whirlwind_offhand_skill = self.current_whirlwind_offhand_skill
  self.current_whirlwind_offhand_skill = weapon_skill
end

function GameState:whirlwind_offhand_skill()
  return self.current_whirlwind_offhand_skill
end

function GameState:whirlwind_trainable()
  if #self.whirlwind_trainables == 0 then return false end
  return array_includes(self.whirlwind_trainables, self:weapon_skill())
end

function GameState:sheath_whirlwind_offhand()
  if not (self.currently_whirlwinding and equipment.left_hand()) then return end
  equipment.stow_weapon(self:whirlwind_offhand_name())
end

function GameState:sheath_offhand_weapon(skill)
  if skill == "Brawling" then return end
  if skill == "Tactics" then return end
  equipment.stow_weapon(self.weapons_to_train[skill])
end

---------------------------------------------------------------------------
-- Engagement actions (engage / rush / stomp / pounce).
---------------------------------------------------------------------------

local ENGAGE_ARMS = {
  "^You (are already|begin to) (stealthily )?(advanc(e|ing)|at melee)",
  "^You spin around to face",
  "^There is nothing else", "is already quite dead",
  "^What do you want to advance towards",
  "^You will have to retreat from your current melee first",
}
local ENGAGE_ADVANCING = {
  "You are already advancing", "You begin to advance",
  "You begin to stealthily advance",
}

local function engage_confirms_face(response)
  return match_any(ENGAGE_ADVANCING, response)
    or dr.match("^You are already .*at melee", response)
    or dr.match("^You spin around to face", response)
end

local function engage_terminal(response)
  return dr.match("^There is nothing else", response)
    or dr.match("is already quite dead", response)
    or dr.match("^What do you want to advance towards", response)
end

local function engage_requires_retreat(response)
  return dr.match("^You will have to retreat from your current melee first",
                  response)
end

function GameState:clear_advancing()
  self.advancing_target_id = nil
  self.advancing_started_at = nil
  self.advancing_baseline_disengaged = nil
  flags.reset("ct-advance-melee")
  flags.reset("ct-advance-stopped")
end

-- The advance latch's key: the creature's ID, or its NAME when the target
-- has none (the bare-name fallback). Croflux 2026-09-22: "no ID, no latch"
-- made the attack pass jab/engage every tick ("already advancing") until
-- the gargoyle reached melee; a name latch waits like an ID latch and the
-- game's own lines end it (close to melee, stops you, lost sight).
local function advance_key(creature)
  if not creature then return nil end
  if creature.id then return tostring(creature.id) end
  local name = creature.target_name or creature.noun
  if name == nil or name == "" then return nil end
  return "name:" .. tostring(name)
end

function GameState:is_advancing()
  if self.advancing_target_id == nil then return false end

  local creature = self:target_creature()
  if creature == nil or advance_key(creature) ~= self.advancing_target_id
      or flags.active("ct-advance-melee")
      or flags.active("ct-advance-stopped") then
    self:clear_advancing()
    return false
  end
  -- ID-backed status clear (contract sentence from the 2026-08-25 wyvern
  -- work, first live-hit by Brachius's umbral moths 2026-08-26): the
  -- selected creature LEAVING "disengaged" is the engagement receipt.
  -- Some creatures reach melee without the player-arrival text at all
  -- (the moth blinks in - "is abruptly before you" - and the player's
  -- own "You close to melee range" never prints because the creature
  -- did the closing), so the latch must read the crtrStatus transition.
  -- Guarded by the mark-time baseline: only a creature that was
  -- disengaged when the advance began can clear this way, so engaging
  -- something already fighting (a buddy's opponent) cannot instant-clear
  -- into an ENGAGE churn loop.
  if self.advancing_baseline_disengaged then
    for _, record in ipairs(self.cached_creatures or {}) do
      if tostring(record.id) == self.advancing_target_id then
        if not record.flags.disengaged then
          self:clear_advancing()
          return false
        end
        break
      end
    end
  end
  return true
end

function GameState:mark_advancing()
  local creature = self:target_creature()
  -- tostring(nil) was the word "nil" and "nil" == "nil" kept the latch on
  -- for good (Ratti 2026-09-22: two silent minutes). A target without an
  -- ID now latches by NAME (advance_key); no name at all, no latch.
  local key = advance_key(creature)
  if key == nil then
    self:clear_advancing()
    debug("advance not latched: target has neither id nor name")
    return
  end
  self.advancing_target_id = key
  self.advancing_started_at = self.advancing_target_id and os.time() or nil
  self.advancing_baseline_disengaged = false
  if self.advancing_target_id then
    for _, record in ipairs(self.cached_creatures or {}) do
      if tostring(record.id) == self.advancing_target_id then
        self.advancing_baseline_disengaged =
          (record.flags.disengaged and true) or false
        break
      end
    end
  end
end

function GameState:engage()
  if not self:can_engage() then return end
  if self:stomp() then return end
  if self:pounce() then return end
  if self:rush() then return end
  flags.reset("ct-advance-melee")
  flags.reset("ct-advance-stopped")
  local response = exchange("engage " .. self:target_reference(), ENGAGE_ARMS)
  self.target_face_confirmed = engage_confirms_face(response)
  if engage_terminal(response) then
    self:clear_advancing()
    self:drop_dead_target()
    self:leave_implicit_fallback("engage answered: " .. tostring(response))
  end
  if match_any(ENGAGE_ADVANCING, response) then
    self:mark_advancing()
  elseif dr.match("^You are already .*at melee", response) then
    self:clear_advancing()
  end
  return self.target_face_confirmed, response
end

function GameState:engage_slow()
  if not self:can_engage() then return end
  flags.reset("ct-advance-melee")
  flags.reset("ct-advance-stopped")
  local response = exchange("engage " .. self:target_reference(), ENGAGE_ARMS)
  self.target_face_confirmed = engage_confirms_face(response)
  if engage_terminal(response) then
    self:clear_advancing()
    self:drop_dead_target()
    self:leave_implicit_fallback("engage answered: " .. tostring(response))
  end
  if match_any(ENGAGE_ADVANCING, response) then
    self:mark_advancing()
    dr.wait_ms(2000)
  elseif dr.match("^You are already .*at melee", response) then
    self:clear_advancing()
  end
  return self.target_face_confirmed, response
end

function GameState:rush()
  if not self:is_offense_allowed() then return false end
  if self:is_retreating() then return end
  if equipment.left_hand() then return false end -- need offhand for the shield
  if self.loaded then return end
  if not self.rush_shield then return false end
  if #self:npcs() == 0 then return false end
  if not (self.rush_to_engage
          and self:charged_maneuver_off_cooldown(self.charged_maneuvers["Shield Usage"])) then
    return false
  end
  return self:use_charged_maneuver(self.charged_maneuvers["Shield Usage"])
end

local STOMP_ARMS = {
  "^As you feel your inner fire",
  "^With a heaving flex of masterfully controlled muscles",
  "You leap forward, kicking in a somersault",
  "You begin sprinting forward, feeling as the wind",
  "You spring lightly into the air. For one frozen moment",
  "Like a dust devil sent by Gizzbolf, you hop spinning wildly into the air",
  "Bringing your prodigious Togpower to bear on",
  "Swift and agile, you handspring into an easy",
  "You crouch for but a heartbeat, and then leap with the acrobatic ease",
  "Like an indefatigable avatar of Coshivi, you lope across the distance",
  "You set yourself, poised for the opportunity that will see you vanquish your adversary",
  "^You barrel forward with the savage momentum of a charging boar",
  "^You rush toward",
  "^Dashing forward with increasing speed and length of stride",
  "^You advance toward",
  "^You surge forward in a storm of destructive fury",
  "^You are not ready to perform another War Stomp",
  "^What are you trying to attack",
  "^You have not yet been taught the proper techniques to perform a War Stomp",
  "^Stomp where",
  "^You are too fatigued to perform a War Stomp",
}

function GameState:stomp()
  if self:is_retreating() then return end
  if not (combat_state.barbarian() and combat_state.circle() >= 100) then return false end
  if #self:npcs() == 0 then return false end
  if not ((self.stomp_to_engage or self.stomp_on_cooldown)
          and flags.active("war-stomp-ready")) then
    return false
  end
  if not self:ensure_target_face() then return false end
  local response = exchange("stomp", STOMP_ARMS)
  if dr.match("You have not yet been taught the proper techniques to perform a War Stomp", response)
      or dr.match("^Stomp where", response) then
    message("You have elected to War Stomp, but you do not know the ability."
            .. " Learn it or remove war_stomp_on_cooldown from your yaml")
    self.stomp_to_engage, self.stomp_on_cooldown = false, false
    flags.delete("war-stomp-ready")
    return false
  elseif dr.match("You are not ready to perform another War Stomp", response)
      or dr.match("You are too fatigued to perform a War Stomp", response) then
    return false
  elseif dr.match("^What are you trying to attack", response) then
    return false
  else
    flags.reset("war-stomp-ready")
    if spell_active("Heitak") then
      dr.wait_roundtime()
      self.target_face_confirmed = false
      if self:ensure_target_face() then
        exchange("stomp")
      end
    end
    return true
  end
end

local POUNCE_ARMS = {
  "You angle yourself to knock .* to the ground",
  "^You spring towards .*, with the",
  "^What are you trying to attack",
  "Doing your best impression of a house cat, you pounce on absolutely nothing at all",
  "You're too tired from the last time you pounced on some prey",
}

function GameState:pounce()
  if self:is_retreating() then return end
  if not combat_state.ranger() then return false end
  if #self:npcs() == 0 then return false end
  if not ((self.pounce_on_cooldown or self.pounce_to_engage)
          and flags.active("pounce-ready")) then
    return false
  end
  if not self:ensure_target_face() then return false end
  local response = exchange("pounce", POUNCE_ARMS)
  if dr.match("Doing your best impression", response) then -- not a ranger
    flags.delete("pounce-ready")
    return false
  elseif dr.match("You're too tired", response) then
    return false
  elseif dr.match("What are you trying to attack", response) then
    return false
  else
    flags.reset("pounce-ready")
    return true
  end
end

---------------------------------------------------------------------------
-- Wielding (incl. Damaris multi-form weapons).
---------------------------------------------------------------------------

function GameState:wield_specific_weapon(weapon_name, skill, equip_main_hand)
  if equip_main_hand == nil then equip_main_hand = not self:offhand() end
  debug("wield_specific_weapon: weapon_name=" .. tostring(weapon_name)
        .. ", skill=" .. tostring(skill)
        .. ", equip_main_hand=" .. tostring(equip_main_hand))
  if self:is_damaris_weapon(weapon_name) then
    return self:wield_damaris_weapon(weapon_name, equip_main_hand)
  end
  if equip_main_hand then
    equipment.wield_weapon(weapon_name, skill)
  else
    equipment.wield_weapon_offhand(weapon_name, skill)
  end
  return weapon_name
end

function GameState:wield_weapon(skill, equip_main_hand)
  if skill == nil then skill = self:weapon_skill() end
  if equip_main_hand == nil then equip_main_hand = not self:offhand() end
  if skill == nil then return end
  if skill == "Brawling" and not self:is_brawling_ranged() then return end
  if skill == "Tactics" then return end
  local weapon_name = self.weapons_to_train[skill]
  return self:wield_specific_weapon(weapon_name, skill, equip_main_hand)
end

function GameState:wield_offhand_weapon(skill)
  if skill == nil then skill = self:weapon_skill() end
  return self:wield_weapon(skill, false)
end

function GameState:wield_damaris_weapon(weapon_name, equip_main_hand)
  if equip_main_hand == nil then equip_main_hand = not self:offhand() end
  local damaris_weapon_group = self:get_damaris_weapon_group(weapon_name)
  local damaris_weapon_state = self:get_damaris_weapon_state(damaris_weapon_group)
  debug("wield_damaris_weapon: weapon_to_wield=" .. tostring(weapon_name)
        .. ", damaris_group=" .. tostring(damaris_weapon_group)
        .. ", damaris_state=" .. tostring(damaris_weapon_state)
        .. ", equip_main_hand=" .. tostring(equip_main_hand))
  if equip_main_hand then
    equipment.wield_weapon(damaris_weapon_state)
  else
    equipment.wield_weapon_offhand(damaris_weapon_state)
  end
  if equipment.turn_to_weapon(equipment.get_noun(damaris_weapon_state),
                              equipment.get_noun(weapon_name)) then
    self:set_damaris_weapon_state(damaris_weapon_group, weapon_name)
    return weapon_name
  else
    message("Unable to turn " .. tostring(damaris_weapon_state) .. " into "
            .. tostring(weapon_name) .. ". Is the transition possible? Does it"
            .. " require an infuser stone? STUDY the weapon for more details.")
    return damaris_weapon_state
  end
end

function GameState:wield_offhand_damaris_weapon(weapon_name)
  return self:wield_damaris_weapon(weapon_name, false)
end

function GameState:wield_whirlwind_offhand()
  if self:twohanded_weapon_skill() then return end
  if not self.currently_whirlwinding then return end
  local weapon_name = self:whirlwind_offhand_name()
  debug("wield_whirlwind_offhand: weapon_name=" .. tostring(weapon_name))
  if self:is_damaris_weapon(weapon_name) then
    return self:wield_offhand_damaris_weapon(weapon_name)
  else
    equipment.wield_weapon_offhand(weapon_name)
  end
  return weapon_name
end

---------------------------------------------------------------------------
-- Whirlwind / analyze verbs.
---------------------------------------------------------------------------

function GameState:determine_whirlwind_action()
  if flags.active("ct-barbarian-whirlwind")
      and not flags.active("ct-barbarian-whirlwind-expired") then
    debug("Performing improved whirlwind")
    flags.reset("ct-barbarian-whirlwind")
    return "whirlwind"
  elseif self:lacking_inner_fire()
      or (self.flame_for_ww_expertise and self:need_expertise()) then
    if #self.analyze_combo_array == 0 then self:update_analyze_array("flame") end
    if #self.analyze_combo_array == 0 then return "attack" end
    return table.remove(self.analyze_combo_array, 1)
  elseif flags.active("ct-accuracy-ready") then
    if #self.analyze_combo_array == 0 then self:update_analyze_array("accuracy") end
    if #self.analyze_combo_array == 0 then return "attack" end
    return table.remove(self.analyze_combo_array, 1)
  elseif #self:npcs() > 2 and not self:balance_low() then
    return "whirlwind"
  else
    if #self:npcs() > 2 then self:action_reduce() end
    local pool = { "jab", "feint" }
    return pool[math.random(1, 2)]
  end
end

function GameState:weapon_skill() return self.current_weapon_skill end

function GameState:twohanded_weapon_skill()
  return array_includes(groups.twohanded_skills, self:weapon_skill())
end

function GameState:melee_weapon_skill()
  return array_includes(groups.melee_skills, self:weapon_skill())
end

function GameState:thrown_skill()
  return array_includes(groups.thrown_skills, self:weapon_skill())
end

function GameState:aimed_skill()
  return array_includes(groups.aim_skills, self:weapon_skill())
end

function GameState:offhand()
  return self:weapon_skill() == "Offhand Weapon"
end

function GameState:brawling()
  return self:weapon_skill() == "Brawling" and not self:is_brawling_ranged()
end

function GameState:is_brawling_ranged()
  local weapon = self.weapons_to_train and self.weapons_to_train["Brawling"]
  if weapon == nil then return false end
  return dr.match("(?i)(?:\\b|^)blowgun(?:\\b|$)", tostring(weapon)) and true or false
end

function GameState:dance()
  -- Recompute the dynamic dance skill at most every few seconds (relative
  -- learning rates barely move in that window; re-picking each tick churns
  -- skill reads and can thrash the wielded weapon).
  if self.dynamic_dance_skill
      and (self.dance_skill_timer == nil or os.time() - self.dance_skill_timer > 5) then
    local filtered_skills = {}
    for skill_name in pairs(self.weapons_to_train) do
      if not array_includes(groups.non_dance_skills, skill_name) then
        filtered_skills[#filtered_skills + 1] = skill_name
      end
    end
    self.dance_skill = self:sort_by_rate_then_rank(filtered_skills)[1]
    self.dance_skill_timer = os.time()
  end
  self:update_weapon_info(self.dance_skill)
end

---------------------------------------------------------------------------
-- skill_done? — the weapon-cycling decision.
---------------------------------------------------------------------------

function GameState:skill_done()
  local current_exp = skill_xp(self:weapon_skill())
  debug("action count: " .. tostring(self.action_count) .. " vs "
        .. tostring(self.target_action_count))
  debug("skill exp: " .. tostring(current_exp) .. " vs "
        .. tostring(self.target_weapon_skill))
  dbg("no_gain_list: ", self.no_gain_list)
  debug("last_exp: " .. tostring(self.last_exp))
  debug("last_action_count: " .. tostring(self.last_action_count))

  -- When ignoring weapon mindstate, cycle weapons purely by action count.
  if self.ignore_weapon_mindstate then
    return self.action_count >= (tonumber(self.target_action_count) or 0)
  end

  -- gain_check: account for a skill that is not gaining any MS at all.
  if self.gain_check > 0 and self:weapon_skill() ~= nil then
    local weapon_count = 0
    for _ in pairs(self.weapons_to_train) do weapon_count = weapon_count + 1 end
    if self.action_count > self.last_action_count then
      if current_exp <= self.last_exp and current_exp ~= 34 and weapon_count > 1 then
        self.no_gain_list[self:weapon_skill()] =
          (self.no_gain_list[self:weapon_skill()] or 0) + 1
      else
        self.no_gain_list[self:weapon_skill()] = 0
      end
    end
    self.last_exp = current_exp
    self.last_action_count = self.action_count

    if (self.no_gain_list[self:weapon_skill()] or 0) > self.gain_check then
      message("***STATUS*** Suppressing " .. tostring(self:weapon_skill())
              .. " due to skill not training")
      self.weapons_to_train[self:weapon_skill()] = nil
      -- suppress for offhand too
      if not array_includes(self.offhand_blacklist, self:weapon_skill()) then
        self.offhand_blacklist[#self.offhand_blacklist + 1] = self:weapon_skill()
      end
      -- kludge: remaining mainhand skills all at 34
      local all_maxed = true
      for skill_name in pairs(self.weapons_to_train) do
        if skill_xp(skill_name) ~= 34 then all_maxed = false end
      end
      if all_maxed then self.skip_all_weapon_max_check = true end
      return true
    end

    if current_exp == 34 then return true end
  end

  -- focus_threshold: focus on a single weapon once all weapons are draining.
  if self.focus_threshold > 1 then
    if not self.focus_threshold_active then
      local all_above = true
      for skill_name in pairs(self.weapons_to_train) do
        if skill_xp(skill_name) <= self.focus_threshold then all_above = false end
      end
      if all_above then
        message("Focussing on single weapon")
        self.target_action_count = 1000
        self.target_increment = 34
        self.focus_threshold_active = true
        return true
      end
    elseif self.focus_threshold_active then
      local any_below = false
      for skill_name in pairs(self.weapons_to_train) do
        if skill_xp(skill_name) < (self.focus_threshold / 2) then any_below = true end
      end
      if any_below then
        message("Spreading attention to all weapons")
        self.target_action_count = self.target_action_count_original
        self.target_increment = self.target_increment_original
        self.focus_threshold_active = false
        return true
      end
    end
  end
  return self.action_count >= (tonumber(self.target_action_count) or 0)
      or current_exp >= self.target_weapon_skill
end

function GameState:update_room_npcs()
  local observed = creature_records()
  local all = {}
  for _, creature in ipairs(observed) do
    if not creature.flags.dead then all[#all + 1] = creature end
  end
  -- A count/order mismatch deliberately yields no identity-known records;
  -- retain the old noun roster only in that genuinely unavailable case.
  if #observed == 0 then
    self.cached_creatures = {}
    self.current_creature = nil
    self.cached_npcs = array_minus(live_room_npcs(), self.ignored_npcs or {})
  else
    local room_uid = tostring(observed[1].room_uid or "")
    if self.creature_room_uid ~= room_uid then
      self.creature_room_uid = room_uid
      self.current_creature = nil
      self.target_face_confirmed = false
      self.implicit_target_fallback = false
    end

    self.cached_creatures = {}
    self.cached_npcs = {}
    for _, creature in ipairs(all) do
      if not array_includes(self.ignored_npcs or {}, creature.target_name) then
        self.cached_creatures[#self.cached_creatures + 1] = creature
        self.cached_npcs[#self.cached_npcs + 1] = creature.target_name
      end
    end

    local selected = nil
    if self.implicit_target_fallback then
      -- Exact switching is impossible while another creature already holds
      -- melee.  Stay on the opponent the game is currently facing and use the
      -- noun form until leaving the room; this avoids retreat churn and does
      -- not pretend that we own an exact corpse.
      local first = self.cached_creatures[1]
      if first then
        selected = {
          target_name = first.noun or "creature", noun = first.noun,
          display_name = first.display_name, identity_known = false,
        }
      end
    else
      -- Claims are GONE (user decision 2026-08-27): the game's own
      -- engagement mechanics distribute creatures between characters, as
      -- they always did under native Lich. Keep the current target while
      -- it lives; otherwise take the first cached creature.
      if self.current_creature then
        for _, creature in ipairs(self.cached_creatures) do
          if creature.id == self.current_creature.id then
            selected = creature
            break
          end
        end
      end
      if not selected then
        selected = self.cached_creatures[1]
      end
    end
    if not self.current_creature or not selected
        or self.current_creature.id ~= selected.id then
      self.target_face_confirmed = false
    end
    self.current_creature = selected
  end
  self.dancing = #self.cached_npcs <= self.dance_threshold or #self.cached_npcs == 0
  self.retreating = (self.retreat_threshold ~= nil and self.retreat_threshold ~= false)
      and #self.cached_npcs >= (tonumber(self.retreat_threshold) or math.huge)
end

-- The ONLY cross-character corpse coordination left (user decision
-- 2026-08-27, replacing the claims/participation/loot-rights system):
-- a room-scoped PROCESSED flag. The engine cannot know who killed a
-- creature -- only the game knows, and it referees skinning with instant
-- refusals. So corpse handling is a free-for-all: every character
-- attempts each corpse once, the game refuses non-owners (one instant
-- failure, no roundtime), and whoever SUCCEEDS sets this flag so the
-- others stop considering the corpse. The lease API has no read-only
-- peek, so checking probes with a short lease and releases on miss.
-- A game receipt said the selected target is dead or absent: drop it so
-- the next snapshot selects a live creature. (Replaces the claim-release
-- side effects after the claims system's removal, 2026-08-27.)
function GameState:drop_dead_target()
  self.current_creature = nil
  self.target_face_confirmed = false
end

function GameState:corpse_processed_elsewhere(id)
  if not id then return false end
  local resource = "corpse-processed:"
    .. tostring(self.creature_room_uid or "") .. ":" .. tostring(id)
  local probe = dr.workflow.acquire(resource, { ttl_ms = 1000 })
  if probe.reason == "acquired" then
    dr.workflow.release(probe.fencing_token)
    return false
  end
  return probe.reason == "busy"
end

-- Held, never released: the lease outlives corpse decay (5 minutes) and
-- expires on its own.
function GameState:mark_corpse_processed(id)
  if not id then return end
  local resource = "corpse-processed:"
    .. tostring(self.creature_room_uid or "") .. ":" .. tostring(id)
  dr.workflow.acquire(resource, { ttl_ms = 300000 })
  debug("corpse processed flag set for #" .. tostring(id))
end

function GameState:target_creature()
  if self.current_creature then return self.current_creature end
  if self.cached_creatures and #self.cached_creatures > 0 then
    if not self.cached_creatures[1].identity_known then
      return self.cached_creatures[1]
    end
    return nil
  end
  if self.cached_npcs and #self.cached_npcs > 0 then
    return { target_name = self.cached_npcs[1], identity_known = false }
  end
  return nil
end

function GameState:target_reference(creature)
  creature = creature or self:target_creature()
  if not creature then return "" end
  if creature.identity_known and creature.id then return "#" .. creature.id end
  return tostring(creature.target_name or creature.noun or "")
end

function GameState:creature_for_name(name)
  for _, creature in ipairs(self.cached_creatures or {}) do
    if creature.target_name == name or creature.noun == name
        or creature.display_name == name then
      return creature
    end
  end
  return nil
end

function GameState:reference_for_name(name)
  return self:target_reference(self:creature_for_name(name)
    or { target_name = name, identity_known = false })
end

-- The game auto-faces on any attack (user directive 2026-08-23): trust
-- auto-face exactly as Lich's combat-trainer did. With the claims system
-- removed (2026-08-27) there is no contention mode left that forced
-- exact FACE commands; this now only verifies a target exists.
function GameState:ensure_target_face()
  local creature = self:target_creature()
  if not creature then
    debug("target-face ensure failed: no selected creature")
    return false
  end
  return true
end

-- Leave bare-name mode once the game proves that opponent is gone (a
-- dead/absent receipt), the way aim already does. Staying in it re-seated
-- "troll" from every roster update and "engage troll" hit the corpse until
-- it dissolved (Ratti 2026-09-22: 19 s of backstab/engage pairs).
function GameState:leave_implicit_fallback(reason)
  if not self.implicit_target_fallback then return end
  debug("leaving implicit current-opponent fallback: " .. tostring(reason))
  self.implicit_target_fallback = false
  self.current_creature = nil
  self.target_face_confirmed = false
  self:update_room_npcs()
end

function GameState:use_implicit_target_fallback(creature)
  local noun = creature and creature.noun or nil
  local display_name = creature and creature.display_name or nil
  self.implicit_target_fallback = true
  self.target_face_confirmed = false
  self.current_creature = {
    -- Strip duplicate ordinals ("second wyvern") as well as the XML ID.
    -- The noun lets the game keep its already-faced melee opponent.
    target_name = noun or "creature",
    noun = noun, display_name = display_name, identity_known = false,
  }
  debug("target-face exact switch requires retreat; using current implicit target="
    .. tostring(self.current_creature.target_name) .. " until room change")
end

local FACE_SUCCESS = {
  "(?i)^You turn to face", "(?i)^You are already facing",
}
local FACE_RETREAT_REQUIRED = {
  "(?i)You must retreat", "(?i)too closely engaged",
  "(?i)will have to retreat first", "(?i)because you cannot face",
}
local FACE_TERMINAL = {
  "(?i)Face what", "(?i)is already quite dead",
}

function GameState:face_creature(creature, retreat_attempts)
  retreat_attempts = tonumber(retreat_attempts) or 0
  if not creature then return false end
  if not creature.identity_known then return true end
  local reference = "#" .. creature.id
  local response = exchange("face " .. reference,
    flatten(FACE_SUCCESS, FACE_RETREAT_REQUIRED, FACE_TERMINAL))
  debug("target-face command=" .. reference
    .. " attempt=" .. tostring(retreat_attempts + 1)
    .. " response=" .. tostring(response ~= "" and response or "<no-match>"))
  local confirmed = dr.match("(?i)^You turn to face", response)
    or dr.match("(?i)^You are already facing", response)
  if self.current_creature and self.current_creature.id == creature.id then
    self.target_face_confirmed = confirmed
  else
    self.target_face_confirmed = false
  end
  if not confirmed and match_any(FACE_RETREAT_REQUIRED, response) then
    debug("target-face recovery switching with exact engage id="
      .. tostring(creature.id))
    flags.reset("ct-advance-melee")
    flags.reset("ct-advance-stopped")
    local engage_response = exchange("engage " .. reference, ENGAGE_ARMS)
    confirmed = engage_confirms_face(engage_response)
    self.target_face_confirmed = confirmed
    if engage_requires_retreat(engage_response) then
      self:use_implicit_target_fallback(creature)
      return true
    end
    if engage_terminal(engage_response) then
      self:drop_dead_target()
      self:leave_implicit_fallback("engage answered: " .. tostring(engage_response))
      return false
    end
    if match_any(ENGAGE_ADVANCING, engage_response) then
      self:mark_advancing()
      dr.wait_ms(2000)
    elseif dr.match("^You are already .*at melee", engage_response) then
      self:clear_advancing()
    end
    return confirmed
  elseif not confirmed and match_any(FACE_TERMINAL, response) then
    self:drop_dead_target()
    return false
  end
  return confirmed
end

function GameState:retreat_weapons()
  local selected = {}
  for skill_name, weapon in pairs(self.weapons_to_train) do
    if array_includes(groups.ranged_skills, skill_name) then
      selected[skill_name] = weapon
    end
  end
  return selected
end

function GameState:summoned_info(weapon_skill)
  for _, summoned_skill in ipairs(self.summoned_weapons or {}) do
    if summoned_skill["name"] == weapon_skill then return summoned_skill end
  end
  return nil
end

function GameState:weapon_is_summoned()
  return self:summoned_info(self:weapon_skill()) ~= nil
end

function GameState:update_target_weapon_skill()
  self.target_weapon_skill =
    math.min(34, skill_xp(self.current_weapon_skill) + (tonumber(self.target_increment) or 0))
end

function GameState:strict_weapon_stance() return self.strict_weapon_stance_value end
function GameState:current_weapon_stance() return self.stances[self:weapon_skill()] end

---------------------------------------------------------------------------
-- Mob bookkeeping.
---------------------------------------------------------------------------

function GameState:skinnable(mob_noun)
  return not array_includes(self.no_skins, mob_noun)
end

function GameState:unskinnable(mob_noun)
  debug("adding " .. tostring(mob_noun) .. " to no skin list")
  self.no_skins[#self.no_skins + 1] = mob_noun
end

function GameState:dissectable(mob_noun)
  return not array_includes(self.no_dissect, mob_noun)
end

function GameState:undissectable(mob_noun)
  debug("adding " .. tostring(mob_noun) .. " to no dissect list")
  self.no_dissect[#self.no_dissect + 1] = mob_noun
end

function GameState:is_construct(mob_noun)
  if mob_noun then return array_includes(self.constructs, mob_noun) end
  return array_includes(self.constructs, self:npcs()[1])
end

function GameState:add_construct(mob_noun)
  self.constructs[#self.constructs + 1] = mob_noun
end

function GameState:is_undead(mob_noun)
  if mob_noun then return array_includes(self.undeads, mob_noun) end
  return array_includes(self.undeads, self:npcs()[1])
end

function GameState:add_undead(mob_noun)
  self.undeads[#self.undeads + 1] = mob_noun
end

function GameState:stabbable(mob_noun)
  return not array_includes(self.no_stab_mobs, mob_noun)
end

function GameState:unstabbable(mob_noun)
  self.no_stab_mobs[#self.no_stab_mobs + 1] = mob_noun
end

function GameState:lootable(item)
  return not array_includes(self.no_loot, string.lower(tostring(item)))
end

function GameState:unlootable(item)
  self.no_loot[#self.no_loot + 1] = string.lower(tostring(item))
end

function GameState:weapon_training() return self.weapons_to_train end
function GameState:weapon_name() return self.weapons_to_train[self:weapon_skill()] end

-- Hard rule (user 2026-09-14, after a second master-train threw an
-- irreplaceable recade into a wyvern): a throwing verb never leaves the
-- script unless the weapon ACTUALLY IN HAND is one configured for a
-- thrown skill, and a ranged shot never leaves unless the hand holds
-- the configured weapon for the skill being trained. The hand is read
-- at the last instant, so stale weapon state, a wrong override, or a
-- second script cannot get past it.
local THROWING_VERBS = { throw = true, lob = true, hurl = true }

local function name_words(name)
  local words = {}
  local rest = tostring(name or "")
  while rest ~= "" do
    local caps = dr.captures("^\\s*(\\S+)\\s*(.*)$", rest)
    if not caps then break end
    words[#words + 1] = string.lower(caps[2])
    rest = caps[3] or ""
  end
  return words
end

function combat_state.command_verb(command)
  local caps = dr.captures("^\\s*([A-Za-z]+)", tostring(command or ""))
  return caps and string.lower(caps[2]) or ""
end

function combat_state.throwing_verb(command)
  return THROWING_VERBS[combat_state.command_verb(command)] == true
end

-- A configured weapon name ("serrated recade", "throwing hammer",
-- "blades") matches a hand when the hand's noun is the name's last word
-- (plural tolerated: "blades" vs noun "blade") and every other word of
-- the name appears in the hand's text.
function combat_state.hand_matches_weapon(hand, name)
  if type(hand) ~= "table" or hand.empty then return false end
  local words = name_words(name)
  if #words == 0 then return false end
  local noun = string.lower(tostring(hand.noun or ""))
  local text = string.lower(tostring(hand.text or ""))
  local last = words[#words]
  local noun_ok = noun ~= "" and (noun == last or last == noun .. "s"
    or noun == last .. "s")
  if not noun_ok and not string.find(text, last, 1, true) then return false end
  for index = 1, #words - 1 do
    if not string.find(text, words[index], 1, true) then return false end
  end
  return true
end

local function hand_description(hand)
  if type(hand) ~= "table" or hand.empty then return "nothing" end
  local text = tostring(hand.text or "")
  if text ~= "" then return text end
  return tostring(hand.noun or "?")
end

function GameState:configured_thrown_weapons()
  local names = {}
  for _, skill in ipairs(groups.thrown_skills) do
    local name = self.weapons_to_train[skill]
    if type(name) == "string" and name ~= "" then names[#names + 1] = name end
  end
  return names
end

-- true, name when the attacking hand holds a configured thrown weapon;
-- false, what-is-held otherwise.
function GameState:hand_holds_configured_thrown(side)
  side = side or (self:offhand() and "left" or "right")
  local hands = (type(dr.hands) == "function" and dr.hands()) or {}
  local hand = hands[side]
  for _, name in ipairs(self:configured_thrown_weapons()) do
    if combat_state.hand_matches_weapon(hand, name) then return true, name end
  end
  return false, hand_description(hand)
end

-- true, name when the attacking hand holds the weapon configured for the
-- skill being trained; false, what-is-held otherwise.
function GameState:hand_holds_current_weapon(side)
  side = side or (self:offhand() and "left" or "right")
  local hands = (type(dr.hands) == "function" and dr.hands()) or {}
  local hand = hands[side]
  local name = self:weapon_name()
  if combat_state.hand_matches_weapon(hand, name) then return true, name end
  return false, hand_description(hand)
end
function GameState:last_weapon_name() return self.weapons_to_train[self.last_weapon_skill] end

function GameState:use_stealth_attack()
  return (self.use_stealth_attacks and self:use_stealth()) and true or false
end

function GameState:use_stealth_ranged_attack()
  return (self.use_stealth_ranged and self:use_stealth()) and true or false
end

function GameState:is_ambush()
  return (self.ambush and skill_xp("Backstab") < 34 and not self:brawling())
      and true or false
end

function GameState:is_backstab()
  if self.backstab_past_mindlock then
    return array_includes(self.backstab, self:weapon_skill())
  end
  return array_includes(self.backstab, self:weapon_skill())
      and skill_xp("Backstab") < 34
end

-- User rule 2026-09-14: every ambush trainer (stun, choke) exists to
-- train Backstab. Once Backstab is mind locked the hunt fights in the
-- open until it drops again; "Backstab past mindlock" keeps them going.
function GameState:ambush_training_open()
  if self.backstab_past_mindlock then return true end
  return skill_xp("Backstab") < 34
end

function GameState:ambush_stun_training()
  return array_includes(self.ambush_stun_weapons, self:weapon_skill())
      and self:ambush_training_open()
end

function GameState:ambush_choke_training()
  return array_includes(self.ambush_choke_weapons, self:weapon_skill())
      and self:ambush_training_open()
end

function GameState:is_dancing() return self.dancing end
function GameState:is_retreating() return self.retreating end

---------------------------------------------------------------------------
-- Charged maneuvers.
---------------------------------------------------------------------------

function GameState:charged_maneuver_off_cooldown(maneuver)
  if not maneuver then return false end -- a missing maneuver is not "off cooldown"
  -- The stored timer is the FUTURE time the maneuver is ready.
  local timer = self.cooldown_timers[string.lower(maneuver)]
  return timer == nil or os.time() > timer
end

function GameState:determine_charged_maneuver()
  if not self.use_charged_maneuvers then return nil end

  local maneuver = nil
  local can_dual_wield_whirlwind =
    self.currently_whirlwinding and not self:twohanded_weapon_skill()
  local can_dual_wield_doublestrike =
    self.prioritize_maneuver_doublestrike and self:doublestrikable_weapon_skill()
  local can_shield_rush =
    self.rush_shield and not self:aimed_skill() and not equipment.left_hand()

  if self:charged_maneuver_off_cooldown(self.charged_maneuvers["Dual Wield"])
      and (can_dual_wield_whirlwind or can_dual_wield_doublestrike) then
    maneuver = self.charged_maneuvers["Dual Wield"]
  elseif self:charged_maneuver_off_cooldown(self.charged_maneuvers[self:weapon_skill()]) then
    maneuver = self.charged_maneuvers[self:weapon_skill()]
  elseif self:charged_maneuver_off_cooldown(self.charged_maneuvers["Shield Usage"])
      and can_shield_rush and not self.rush_engage_only then
    maneuver = self.charged_maneuvers["Shield Usage"]
  end

  debug("***Determined next available charged maneuver: " .. tostring(maneuver) .. "***")
  return maneuver
end

local MANEUVER_SUCCESS = {
  "^You angle your .* towards .* and charge forwards",
  "^You raise your weapons before you and prepare to strike",
  "^Taking a full step back",
  "^You take a step back",
  "^You lower your shoulders",
  "^You angle to the side",
  "^You square up your feet",
  "^You crouch down",
  "^You step to the side",
  "^Swiftly, you attempt to",
  "^You brace your .* to increase the power of the next shot",
}

local MANEUVER_FAILURE = {
  "^There is nothing else to face",
  "^What are you trying to attack",
  "^Face what",
  "^You prepare the shot, but stop when you realize",
  "^You must rest a bit longer before attempting that maneuver again",
  "^You must first be grappled with an enemy",
  "^You must free up your left hand first",
  "^This works best when you use a suitable weapon",
  "^This works best when you are dual wielding suitable weapons",
  "^With your fist? That might hurt",
  "^You are unable to focus on performing a maneuver while aiming at an enemy",
  "^You must be holding a shield in your left hand to accomplish this maneuver",
}

local MANEUVER_RETREAT_RETRY = {
  "^You are already engaged",
  "is already engaged to you",
}

local function casecmp(a, b)
  if a == nil or b == nil then return false end
  return string.lower(tostring(a)) == string.lower(tostring(b))
end

function GameState:use_charged_maneuver(maneuver, attempts)
  attempts = attempts or 0
  if not maneuver then return false end
  if attempts >= 3 then return false end
  if not self:ensure_target_face() then return false end

  flags.reset("ct-powershot-ammo")
  flags.reset("ct-maneuver-cooldown-reduced")
  flags.reset("ct-attack-out-of-range")

  local is_shield_rush = casecmp(maneuver, self.charged_maneuvers["Shield Usage"])
  if is_shield_rush then
    self:wield_specific_weapon(self.rush_shield, "Shield Usage", false)
  end

  local attempt = exchange("maneuver " .. tostring(maneuver),
    flatten(MANEUVER_SUCCESS, MANEUVER_FAILURE, MANEUVER_RETREAT_RETRY))
  dr.wait_roundtime()

  if is_shield_rush then equipment.stow_weapon(self.rush_shield) end

  if flags.active("ct-attack-out-of-range") then
    self:engage()
    return self:use_charged_maneuver(maneuver, attempts + 1)
  end

  if dr.match("^You must rest a bit longer before attempting that maneuver again", attempt) then
    -- We optimistically assumed a 45s reduced cooldown; wait 15 more.
    local key = string.lower(maneuver)
    self.cooldown_timers[key] = (self.cooldown_timers[key] or os.time()) + 15
    return false
  elseif match_any(MANEUVER_FAILURE, attempt) then
    return false
  elseif match_any(MANEUVER_RETREAT_RETRY, attempt) then
    if casecmp(maneuver, "rush") then
      if self.rush_retreat_skip then
        self.cooldown_timers[string.lower(maneuver)] = os.time() + 10
        dr.log("Rush failed due to engagement. Skipping retreat and retrying"
               .. " in 10 seconds.")
        return true
      else
        equipment.retreat()
        return self:use_charged_maneuver(maneuver, attempts + 1)
      end
    else
      return false
    end
  elseif match_any(MANEUVER_SUCCESS, attempt) then
    if flags.active("ct-maneuver-cooldown-reduced") then
      -- New cooldown is 45-55s; be optimistic.
      self.cooldown_timers[string.lower(maneuver)] = os.time() + 45
      flags.reset("ct-maneuver-cooldown-reduced")
    else
      self.cooldown_timers[string.lower(maneuver)] = os.time() + 90
    end
    -- Toggle off until the training-ability process re-arms it.
    self.use_charged_maneuvers = false
    return true
  end
end

---------------------------------------------------------------------------
-- Vitals / action count / queues.
---------------------------------------------------------------------------

function GameState:fatigue_low()
  debug("***Fatigue: " .. tostring(combat_state.fatigue()) .. "***")
  debug("***Target: " .. tostring(self.fatigue_regen_threshold) .. "***")
  return combat_state.fatigue() < self.fatigue_regen_threshold
end

function GameState:balance_low()
  local balance = combat_state.balance()
  debug("***Balance: " .. tostring(balance) .. "***")
  debug("***Target: " .. tostring(self.balance_regen_threshold) .. "***")
  -- nil balance (never seen a balance line) is falsy in Lich's nil-flow.
  if balance == nil then return false end
  return balance < self.balance_regen_threshold
end

function GameState:reset_action_count()
  self.action_count = 0
  debug("Action Count reset")
end

function GameState:action_taken(count)
  self.action_count = self.action_count + (count or 1)
  debug("Action Count incremented to " .. tostring(self.action_count))
end

function GameState:action_reduce(count)
  self.action_count = self.action_count - (count or 1)
  debug("Action Count reduced to " .. tostring(self.action_count))
end

local function copy_list(list)
  local copy = {}
  for index, value in ipairs(list or {}) do copy[index] = value end
  return copy
end

function GameState:set_aim_queue()
  if debug_enabled() then
    debug("set_aim_queue " .. inspect(self.aim_fillers) .. ":"
          .. inspect(self.aim_fillers_stealth))
  end
  if self:aim_stealth() then
    self.aim_queue = copy_list(self.aim_fillers_stealth[self:weapon_skill()])
  else
    self.aim_queue = copy_list(self.aim_fillers[self:weapon_skill()])
  end
end

function GameState:clear_aim_queue() self.aim_queue = {} end
function GameState:done_aiming() return #self.aim_queue == 0 end
function GameState:next_aim_action() return table.remove(self.aim_queue, 1) end

function GameState:set_dance_queue()
  if #self.dance_queue > 0 then return end
  if debug_enabled() then
    debug("set_dance_queue " .. inspect(self.dance_actions) .. ":"
          .. inspect(self.dance_actions_stealth))
  end
  if self:dance_stealth() then
    self.dance_queue = copy_list(self.dance_actions_stealth)
  else
    self.dance_queue = copy_list(self.dance_actions)
  end
end

function GameState:next_dance_action() return table.remove(self.dance_queue, 1) end

function GameState:necro_casting()
  if not combat_state.necromancer() then return false end
  if self.prepare_nr then return true end
  if self.casting_nr then return true end
  if self.prepare_cfb then return true end
  if self.casting_cfb then return true end
  if self.prepare_cfw then return true end
  if self.casting_cfw then return true end
  if self.prepare_consume then return true end
  if self.casting_consume then return true end
  return false
end

---------------------------------------------------------------------------
-- Cambrinth / avtalia / harness (DRCA seam: dr.combat_arcana).
---------------------------------------------------------------------------

function GameState:cambrinth_charges(charges)
  local cambrinth
  if type(charges) == "table" and type(charges[1]) == "table" then
    cambrinth = charges[1]
  else
    cambrinth = charges
  end
  self.charges = nil
  if cambrinth == nil or #cambrinth == 0 then return end
  local total = 0
  for _, amount in ipairs(cambrinth) do total = total + (tonumber(amount) or 0) end
  self.charges_total = total
  self.charges = copy_list(cambrinth)
end

function GameState:check_charging()
  if self.charges == nil then return false end

  if #self.charges == 0 then
    debug("check_charging?: done")
    self:cambrinth_charges(nil)
    return false
  end

  local next_charge = table.remove(self.charges) -- Array#pop
  next_charge = self:avtalia_charge(next_charge)
  debug("check_charging?: " .. tostring(next_charge))

  if next_charge == 0 then return true end

  dr.spells.find_cambrinth(self.cambrinth, self.stored_cambrinth, self.cambrinth_cap)
  if not dr.spells.charge(self.cambrinth, next_charge) then
    self.charges = {}
  end
  dr.spells.stow_cambrinth(self.cambrinth, self.stored_cambrinth, self.cambrinth_cap)
  return true
end

-- Sources mana from filled avtalia cambrinth, returns the amount left
-- uncharged (trader exact-amount path).
--
-- Ruby's DRCA.choose_avtalia is a Hash#max_by, which returns a PAIR array
-- [name, data] (or {} when nothing qualifies): .first = cambrinth name,
-- .last = its data hash. The dr.combat_arcana seam contract mirrors that:
-- choose_avtalia returns { name, {mana=, cap=} } or {}.
function GameState:avtalia_charge(charge_num)
  if not combat_state.trader() then return charge_num end
  if not self.cambrinth_invoke_exact_amount then return charge_num end
  if #self.avtalia_array == 0 then return charge_num end
  if not (combat_state.mana() < 80) then return charge_num end

  local remaining_charge = charge_num
  for _, amount in ipairs(self.charges) do
    remaining_charge = remaining_charge + (tonumber(amount) or 0)
  end
  if self.avtalia_cambrinth[1] == nil then
    self.avtalia_cambrinth = self:find_avtalia(remaining_charge) or {}
  end
  if self.avtalia_cambrinth[1] == nil then return charge_num end

  local camb_name = self.avtalia_cambrinth[1]
  local camb_data = self.avtalia_cambrinth[2]
  local camb_mana = tonumber(camb_data and camb_data["mana"]) or 0

  -- Keep pulling in more charge entries until camb cap or all of it.
  if charge_num < math.min(camb_mana, remaining_charge) then
    return self:avtalia_charge(charge_num + (table.remove(self.charges) or 0))
  end

  local charge_avta = math.min(charge_num, camb_mana)
  arcana().invoke_avtalia(camb_name, self.dedicated_camb_use, charge_avta)
  self.charges_total = self.charges_total - charge_avta
  self.avtalia_cambrinth = {}
  debug("avtalia_charge: pulled " .. tostring(charge_avta) .. " mana")
  return charge_num - charge_avta
end

function GameState:avtalia_cyclic(prep_mana)
  if not combat_state.trader() then return end
  if self.dedicated_camb_use ~= "spell" then return end
  if #self.avtalia_array == 0 then return end

  if self.avtalia_cambrinth[1] == nil then
    self.avtalia_cambrinth = self:find_avtalia(prep_mana * 10) or {}
  end
  if self.avtalia_cambrinth[1] == nil then return end

  local camb_name = self.avtalia_cambrinth[1]
  local camb_data = self.avtalia_cambrinth[2]
  arcana().invoke_avtalia(camb_name, "cyclic", camb_data and camb_data["cap"])
  self.avtalia_cambrinth = {}
end

function GameState:find_avtalia(charge_needed)
  local mana = combat_state.mana()
  -- Ruby 0..60 / 60..80 / 80..100 ranges (inclusive; first match wins).
  if mana >= 0 and mana <= 60 then
    return arcana().choose_avtalia(charge_needed, 0)
  elseif mana <= 80 then
    return arcana().choose_avtalia(charge_needed, 80)
  elseif mana <= 100 then
    return {}
  end
end

function GameState:check_harness()
  if self.charges == nil then return end
  if #self.charges == 0 then
    debug("check_harness?: done")
    self:cambrinth_charges(nil)
    return
  end
  dr.spells.harness_mana(flatten(self.charges))
  self.charges = {}
end

---------------------------------------------------------------------------
-- NPCs / dual load / summoned weapons.
---------------------------------------------------------------------------

function GameState:npcs()
  return self.cached_npcs or array_minus(live_room_npcs(), self.ignored_npcs or {})
end

function GameState:is_dual_load()
  return (self.dual_load and self:weapon_skill() == "Bow"
      and skill_rank("Bow") >= 201
      and combat_state.agility() >= 30 and combat_state.reflex() >= 30
      and (spell_active("See the Wind") or spell_active("Eagle")
           or spell_active("Khri Steady"))) and true or false
end

function GameState:prepare_summoned_weapon(weapon_already_summoned)
  local info = self:summoned_info(self:weapon_skill())
  local adj = { summoned_weapons_adjective = self.summoned_weapons_adjective }

  if not weapon_already_summoned then
    local moons = dr.moons and dr.moons.visible and dr.moons.visible()
    summoning().summon_weapon(moons and moons[1], self.summoned_weapons_element,
                              self.summoned_weapons_ingot, self:weapon_skill())
  end
  if weapon_already_summoned or combat_state.moon_mage() then
    summoning().shape_summoned_weapon(self:weapon_skill(),
                                      self.summoned_weapons_ingot, adj)
  end
  if info and info["turn"] then summoning().turn_summoned_weapon() end
  if info and info["push"] then summoning().push_summoned_weapon() end
  if info and info["pull"] then summoning().pull_summoned_weapon() end
end

-- Summoned-weapon-aware "put the current training weapon away" (a summoned
-- weapon's name is not a gear-list item, so stow_weapon can never match it).
function GameState:stow_or_store_weapon()
  if self:summoned_info(self:weapon_skill()) then
    if combat_state.moon_mage() then
      if dr.moonmagic == nil then
        error("combat-state: dr.moonmagic (DRCMM) is not ported", 0)
      end
      dr.moonmagic.wear_moon_weapon()
    else
      summoning().break_summoned_weapon(self:weapon_name())
    end
  else
    equipment.stow_weapon(self:weapon_name())
  end
end

function GameState:restore_weapon()
  if self:summoned_info(self:weapon_skill()) then
    self:prepare_summoned_weapon(false)
  else
    equipment.wield_weapon(self:weapon_name(), self:weapon_skill())
  end
end

function GameState:can_ambush_stun()
  return #self:npcs() > 0 and not self:aimed_skill()
end

function GameState:can_use_barrage_attack()
  if not combat_state.warrior_mage() then return false end
  if not self:melee_weapon_skill() then return false end
  if not (arcana().check_elemental_charge() >= 5) then return false end
  return true
end

function GameState:use_weak_attacks_enabled() return self.use_weak_attacks end
function GameState:stop_weak_attacks() self.use_weak_attacks = false end
function GameState:stop_analyze_combo() self.use_analyze_combos = false end
function GameState:set_barb_accuracy_flag() flags.reset("ct-accuracy-ready") end
function GameState:set_barb_damage_flag() flags.reset("ct-damage-ready") end

function GameState:reset_barb_whirlwind_flags_if_needed()
  if flags.active("ct-barbarian-whirlwind-expired") then
    flags.reset("ct-barbarian-whirlwind")
    flags.reset("ct-barbarian-whirlwind-expired")
  end
end

function GameState:lacking_inner_fire()
  if not (combat_state.barbarian() and self.use_analyze_combos) then return false end
  if not (combat_state.mana() < self.flame_inner_fire_threshold) then return false end
  return true
end

function GameState:need_expertise()
  if not (combat_state.barbarian() and self.use_analyze_combos) then return false end
  if not (skill_xp("Expertise") < self.flame_expertise_training_threshold) then
    return false
  end
  return true
end

---------------------------------------------------------------------------
-- Attack verbs.
---------------------------------------------------------------------------

function GameState:melee_attack_verb()
  if self.currently_whirlwinding then
    return self:determine_whirlwind_action()
  elseif (self:lacking_inner_fire() or self:need_expertise()) and not self:brawling() then
    if #self.analyze_combo_array == 0 then self:update_analyze_array("flame") end
    if #self.analyze_combo_array == 0 then return "attack" end
    return table.remove(self.analyze_combo_array, 1)
  elseif self:attack_override() then
    return self:attack_override()
  elseif self.use_weak_attacks then
    if self:brawling() then return "gouge" end
    return "jab"
  elseif self.use_analyze_combos and not self:offhand() and not self:brawling()
      and skill_xp("Tactics") <= self.combat_training_abilities_target then
    if #self.analyze_combo_array == 0 then self:update_analyze_array() end
    if #self.analyze_combo_array == 0 then return "attack" end
    return table.remove(self.analyze_combo_array, 1)
  else
    return "attack"
  end
end

function GameState:thrown_attack_verb()
  if self:attack_override() then
    return self:attack_override()
  elseif self:bound_weapon() and not self.use_weak_attacks then
    return "hurl"
  elseif self.use_weak_attacks or self:lodging_weapon() then
    return "lob"
  else
    return "throw"
  end
end

function GameState:thrown_retrieve_verb()
  if self:bound_weapon() then
    return "invoke"
  else
    return "get my " .. tostring(self:weapon_name())
  end
end

function GameState:cfb_active() return spell_active("Call from Beyond") end
function GameState:cfw_active() return spell_active("Call from Within") end
function GameState:is_construct_mode() return self.construct_mode end

---------------------------------------------------------------------------
-- Weapon-property helpers (Ruby private; default to the current weapon).
---------------------------------------------------------------------------

-- Is the weapon swappable, like a riste?
function GameState:swappable_weapon(name)
  if name == nil then name = self:weapon_name() end
  local item = equipment.item_by_desc(name)
  return (item ~= nil and item.swappable) and true or false
end

-- Does the weapon lodge when thrown? Assume it lodges unless the config
-- says otherwise.
function GameState:lodging_weapon(name)
  if name == nil then name = self:weapon_name() end
  local item = equipment.item_by_desc(name)
  return item == nil or item.lodges
end

-- Is the weapon bound such that `invoke {weapon}` retrieves it?
function GameState:bound_weapon(name)
  if name == nil then name = self:weapon_name() end
  local item = equipment.item_by_desc(name)
  return (item ~= nil and item.bound) and true or false
end

---------------------------------------------------------------------------
-- Offhand / doublestrike / whirlwind skill selection.
---------------------------------------------------------------------------

local function weapon_training_keys_where(weapons_to_train, predicate)
  local keys = {}
  for skill_name, weapon in pairs(weapons_to_train) do
    if predicate(skill_name, weapon) then keys[#keys + 1] = skill_name end
  end
  return keys
end

function GameState:determine_aiming_skill()
  local damaris_weapon_options = self:get_damaris_weapon_options(self:weapon_name()) or {}
  local options = copy_list(self.aiming_trainables)
  options = array_minus(options, { self:weapon_skill() })
  options = array_minus(options, groups.twohanded_skills)
  options = array_minus(options, groups.aim_skills)
  if self:weapon_skill() == "Bow"
      or (self:weapon_skill() == "Crossbow" and not self.using_light_crossbow) then
    options = array_minus(options, groups.melee_skills)
  end
  if self:weapon_skill() == "Bow" and self.left_hand_free then
    options = array_minus(options, groups.thrown_skills)
  end
  local mainhand_weapon = self.weapons_to_train[self:weapon_skill()]
  options = array_minus(options, weapon_training_keys_where(self.weapons_to_train,
    function(_skill, weapon) return weapon == mainhand_weapon end))
  options = array_minus(options, weapon_training_keys_where(self.weapons_to_train,
    function(_skill, weapon) return array_includes(damaris_weapon_options, weapon) end))
  options = array_minus(options, weapon_training_keys_where(self.weapons_to_train,
    function(_skill, weapon) return self:swappable_weapon(weapon) end))
  local summoned_names = {}
  for _, info in ipairs(self.summoned_weapons or {}) do
    summoned_names[#summoned_names + 1] = info["name"]
  end
  options = array_minus(options, summoned_names)

  -- offhand_gain_check: stop training an offhand weapon that gains nothing.
  if self.offhand_gain_check > 0 then
    if #array_minus(options, self.offhand_blacklist) == 0 then return nil end

    local offhand_current_exp = skill_xp(self.last_offhand_skill)
    if offhand_current_exp <= self.offhand_last_exp and offhand_current_exp ~= 34 then
      self.offhand_no_gain_list[self.last_offhand_skill] =
        (self.offhand_no_gain_list[self.last_offhand_skill] or 0) + 1
    else
      self.offhand_no_gain_list[self.last_offhand_skill] = 0
    end

    if (self.offhand_no_gain_list[self.last_offhand_skill] or 0) > self.offhand_gain_check then
      message("***STATUS*** Suppressing " .. tostring(self.last_offhand_skill)
              .. " in offhand due to skill not training")
      if not array_includes(self.offhand_blacklist, self.last_offhand_skill) then
        self.offhand_blacklist[#self.offhand_blacklist + 1] = self.last_offhand_skill
      end
    end
    options = array_minus(options, self.offhand_blacklist)

    -- temporarily lock out skill if mindlocked
    if not (offhand_current_exp < 34) then
      options = array_minus(options, { self.last_offhand_skill })
    end
  end

  debug("determine_aiming_skill::options: " .. table.concat(options, ", "))
  return self:sort_by_rate_then_rank(options)[1]
end

function GameState:determine_doublestrike_skill()
  local damaris_weapon_options = self:get_damaris_weapon_options(self:weapon_name()) or {}
  local options = copy_list(self.doublestrike_trainables)
  options = array_minus(options, { self:weapon_skill() })
  options = array_minus(options, groups.twohanded_skills)
  options = array_minus(options, groups.aim_skills)
  options = array_minus(options, groups.martial_skills)
  local mainhand_weapon = self.weapons_to_train[self:weapon_skill()]
  options = array_minus(options, weapon_training_keys_where(self.weapons_to_train,
    function(_skill, weapon) return weapon == mainhand_weapon end))
  options = array_minus(options, weapon_training_keys_where(self.weapons_to_train,
    function(_skill, weapon) return array_includes(damaris_weapon_options, weapon) end))
  options = array_minus(options, weapon_training_keys_where(self.weapons_to_train,
    function(_skill, weapon) return self:swappable_weapon(weapon) end))
  local summoned_names = {}
  for _, info in ipairs(self.summoned_weapons or {}) do
    summoned_names[#summoned_names + 1] = info["name"]
  end
  options = array_minus(options, summoned_names)
  debug("determine_doublestrike_skill::options: " .. table.concat(options, ", "))
  return self:sort_by_rate_then_rank(options)[1]
end

function GameState:doublestrikable_weapon_skill()
  return (array_includes(self.doublestrike_trainables, self:weapon_skill())
      and (self:melee_weapon_skill() or self:thrown_skill())
      and not self:twohanded_weapon_skill()
      and self:determine_doublestrike_skill() ~= nil) and true or false
end

function GameState:determine_whirlwind_weapon_skill()
  if self:twohanded_weapon_skill() then return end
  local damaris_weapon_options = self:get_damaris_weapon_options(self:weapon_name()) or {}
  local options = copy_list(self.whirlwind_trainables)
  options = array_minus(options, { self:weapon_skill() })
  options = array_minus(options, groups.twohanded_skills)
  local mainhand_weapon = self.weapons_to_train[self:weapon_skill()]
  options = array_minus(options, weapon_training_keys_where(self.weapons_to_train,
    function(_skill, weapon) return weapon == mainhand_weapon end))
  options = array_minus(options, weapon_training_keys_where(self.weapons_to_train,
    function(_skill, weapon) return array_includes(damaris_weapon_options, weapon) end))
  options = array_minus(options, weapon_training_keys_where(self.weapons_to_train,
    function(_skill, weapon) return self:swappable_weapon(weapon) end))
  local summoned_names = {}
  for _, info in ipairs(self.summoned_weapons or {}) do
    summoned_names[#summoned_names + 1] = info["name"]
  end
  options = array_minus(options, summoned_names)
  debug("determine_whirlwind_weapon_skill::options: " .. table.concat(options, ", "))
  return self:sort_by_rate_then_rank(options)[1]
end

---------------------------------------------------------------------------
-- Damaris helpers.
---------------------------------------------------------------------------

function GameState:is_damaris_weapon(weapon_name)
  return self:get_damaris_weapon_group(weapon_name) ~= nil
end

function GameState:get_damaris_weapon_group(weapon_name)
  for group, weapons in pairs(self.damaris_weapon_sets or {}) do
    for _, weapon in ipairs(weapons) do
      if weapon == weapon_name then return group end
    end
  end
  return nil
end

function GameState:get_damaris_weapon_options(weapon_name)
  local group = self:get_damaris_weapon_group(weapon_name)
  if group == nil then return nil end
  return (self.damaris_weapon_sets or {})[group]
end

function GameState:get_damaris_weapon_state(group)
  return self.damaris_weapon_states[group]
end

function GameState:set_damaris_weapon_state(group, weapon_name)
  self.damaris_weapon_states[group] = weapon_name
end

function GameState:use_stealth()
  return skill_xp(self.stealth_stop_skill or "Stealth")
      < self.combat_training_abilities_target
end

-- Sorts skills first by learning rate, then priority, then rank.
function GameState:sort_by_rate_then_rank(skills, priorities)
  priorities = priorities or {}
  local decorated = {}
  for index, skill_name in ipairs(skills or {}) do
    decorated[#decorated + 1] = {
      skill = skill_name,
      xp = skill_xp(skill_name),
      priority = array_includes(priorities, skill_name) and -1 or 0,
      rank = skill_rank(skill_name),
      index = index, -- stable tie-break (Ruby sort_by is stable)
    }
  end
  table.sort(decorated, function(a, b)
    if a.xp ~= b.xp then return a.xp < b.xp end
    if a.priority ~= b.priority then return a.priority < b.priority end
    if a.rank ~= b.rank then return a.rank < b.rank end
    return a.index < b.index
  end)
  local sorted = {}
  for _, entry in ipairs(decorated) do sorted[#sorted + 1] = entry.skill end
  return sorted
end

---------------------------------------------------------------------------
-- Analyze combos.
---------------------------------------------------------------------------

local ANALYZE_ARMS = {
  "(?i)cannot repeat", "(?i)Analyze what\\?", "(?i)by landing an? .*",
  "(?i)You need to hold", "(?i)You must be closer", "(?i)You fail to find any",
  "(?i)What are you trying to attack\\?",
}
local FACE_ARMS = {
  "(?i)There is nothing else", "(?i)You turn", "(?i)What are you trying",
  "(?i)Face what",
}

function GameState:perform_analyze(combo_type, expertise_requirement)
  if combo_type ~= "flame" and not flags.active("ct-" .. combo_type .. "-ready")
      and combat_state.barbarian() then
    return false
  end
  if skill_rank("Expertise") < expertise_requirement then return false end
  if not self:can_engage() then return false end
  if not self:ensure_target_face() then return false end

  local result = exchange("analyze " .. tostring(combo_type), ANALYZE_ARMS)
  dr.wait_roundtime()

  if result == "cannot repeat" then
    flags.reset("ct-" .. combo_type .. "-ready")
    return false
  elseif result == "You must be closer" then
    self:engage()
  elseif result == "You fail to find any" then
    return self:perform_analyze(combo_type, expertise_requirement)
  elseif result == "Analyze what?" then
    self.target_face_confirmed = false
    self:ensure_target_face()
    return true
  elseif result == "What are you trying to attack?" then
    return true
  end

  local capture = dr.captures("by landing an? (.*)\\.$", tostring(result))
  self.analyze_combo_array = list_to_nouns(capture and capture[2])
  return true
end

function GameState:update_analyze_array(combo_type)
  if combat_state.barbarian() then
    if combo_type
        and (self:perform_analyze(combo_type, self.barb_analyzes[combo_type])
             or self.currently_whirlwinding) then
      return
    end
    for _, combo in ipairs(self.barb_analyzes_order) do
      if self:perform_analyze(combo, self.barb_analyzes[combo]) then break end
    end
  else
    self:perform_analyze("", 0)
  end
end

function GameState:dance_stealth()
  return (self.dance_actions_stealth ~= nil and #self.dance_actions_stealth > 0
      and self:use_stealth()) and true or false
end

function GameState:aim_stealth()
  return (self.aim_fillers_stealth ~= nil
      and self.aim_fillers_stealth[self:weapon_skill()] ~= nil
      and self:use_stealth()) and true or false
end

return combat_state
