-- dr.spells — THE casting library (2026-09-17 cut-over; user decision).
--
-- One implementation of every casting step for every script: prepare,
-- symbiosis, cambrinth charge/invoke, harness, ritual focus, runestone,
-- tattoo, cast, release, Osrel Meraud infusion, cyclic release, Barbarian
-- abilities and Thief khri. The hunt's SpellProcess (64) keeps every
-- decision (what to cast, when, interleaved with attacks) and calls the
-- step functions here; the trainers, buffs, medic, crafting and theurgy
-- scripts call dr.spells.cast for the whole pipeline. Lich had ONE such
-- module (common-arcana); the previous two copies (45 + 65) were a port
-- artifact.
--
-- Spell facts and messages come from ONE hand-edited file,
-- data/spell-messages.yaml (the registry). A name that is not in it stops
-- the script loudly — nothing here guesses.
--
-- THE CAST VERDICT IS POSITIVE: the wait for a cast ends the moment one of
-- THAT spell's success/refresh lines arrives. A failure line (universal
-- list below, plus the spell's own) ends it as a failure. "Should never
-- happen" lines are a hard stop with the game's sentence. Silence for 15 s
-- after the cast is sent is a hard stop too. Nothing else ends the wait —
-- "You feel fully prepared", the gesture line, the cambrinth snap and every
-- other opener just keep it open.
--
-- Underneath, the engine's send layer owns "...wait N seconds" / typeahead
-- resends (one retry owner, user law 2026-09-15) and the roundtime gate;
-- stun is a status flag. Nothing here matches those.

dr.spells = dr.spells or {}
local spells = dr.spells

local function debug(text)
  dr.log("[spells] " .. text)
end

local function trim(text)
  if text == nil then return "" end
  local caps = dr.captures("^\\s*(.*?)\\s*$", tostring(text))
  return caps and caps[2] or tostring(text)
end

local function interp(value)
  if value == nil then return "" end
  return tostring(value)
end

local function copy_list(source)
  local target = {}
  for index, value in ipairs(source or {}) do target[index] = value end
  return target
end

local function array_includes(list, value)
  for _, entry in ipairs(list or {}) do
    if entry == value then return true end
  end
  return false
end

local function command_amount(value)
  local number = tonumber(value)
  if number ~= nil and number == math.floor(number) then
    return string.format("%.0f", number)
  end
  return tostring(value)
end

-- Escapes a literal fragment into a PCRE that matches it anywhere in a
-- line with flexible whitespace (the game double-spaces after some
-- periods; a hand-typed registry line may not).
-- The engine takes at most 256 bytes per watch pattern: a long registry
-- line (Sanyu Lyba's summon, 330 characters) used to leave the autocast
-- watch unstarted and the cast unseen (Tirax 2026-09-25). A fragment is
-- unanchored, so its leading words match the same line: the pattern is
-- cut at the last word that keeps it under the cap.
local FRAGMENT_PATTERN_CAP = 240
local function fragment_pattern(text)
  local out = {}
  local index = 1
  local length = #text
  local in_space = false
  while index <= length do
    local char = string.sub(text, index, index)
    if char == " " or char == "\t" then
      if not in_space then out[#out + 1] = "\\s+" end
      in_space = true
    else
      in_space = false
      if dr.match("[A-Za-z0-9]", char) then
        out[#out + 1] = char
      else
        out[#out + 1] = "\\" .. char
      end
    end
    index = index + 1
  end
  local bytes = 0
  local last_word_end = nil
  for position, token in ipairs(out) do
    if token == "\\s+" and bytes > 0 then last_word_end = position - 1 end
    bytes = bytes + #token
    if bytes > FRAGMENT_PATTERN_CAP then
      local cut = last_word_end or (position - 1)
      local kept = {}
      for keep = 1, cut do kept[keep] = out[keep] end
      return table.concat(kept)
    end
  end
  return table.concat(out)
end
spells.fragment_pattern = fragment_pattern

---------------------------------------------------------------------------
-- Registry: data/spell-messages.yaml
---------------------------------------------------------------------------

local registry_cache = nil
local registry_override_path = nil

-- Test seam: point the library at a specific registry file.
function spells.set_registry_path(path)
  registry_override_path = path
  registry_cache = nil
end

local function registry_candidates()
  if registry_override_path then return { registry_override_path } end
  local scripts = tostring(dr.paths.scripts)
  return {
    -- The file Brachius edits (<project>/data/...): five levels up from a
    -- package's scripts dir, six from the source tree's.
    scripts .. "/../../../../../data/spell-messages.yaml",
    scripts .. "/../../../../../../data/spell-messages.yaml",
    -- The package copy (game-data/) is the fallback.
    scripts .. "/../game-data/spell-messages.yaml",
  }
end

local function as_list(value)
  if value == nil then return {} end
  if type(value) == "table" then return copy_list(value) end
  return { value }
end

local function normalize_spell(name, raw)
  local spec = {}
  for key, value in pairs(raw) do spec[key] = value end
  spec.name = name
  spec.success = as_list(raw.success)
  -- "same" = the success lines. The Data Editor's lines box saves it as a
  -- one-item list, which was searched for as text: "gossamer" in another
  -- player's line read as Shadowling cast (Draegoth 2026-10-16 23:58).
  local refresh = raw.refresh
  if type(refresh) == "table" and #refresh == 1 then refresh = refresh[1] end
  if type(refresh) == "string" and string.lower(trim(refresh)) == "same" then
    spec.refresh = copy_list(spec.success)
  else
    spec.refresh = as_list(raw.refresh)
  end
  spec.failure = as_list(raw.failure)
  spec.hunt_suppress = as_list(raw.hunt_suppress)
  spec.wear_off = as_list(raw.wear_off)
  spec.prep = raw.prep or "prepare"
  spec.targeted = raw.targeted == true
  spec.cyclic = raw.cyclic == true
  spec.ritual = raw.ritual == true
  spec.release_after_training = raw.release_after_training == true
  spec.release_word = type(raw.release_word) == "string" and raw.release_word ~= ""
    and raw.release_word or nil
  return spec
end

-- The registry is read by the ENGINE (dr.data, one parsed copy per process,
-- shared by every window, re-read when the file changes). A script fetches
-- one spell at a time and keeps only the ones it asked for; the name and
-- abbreviation indexes are small maps of strings (2026-09-29: the Lua
-- reader ran at every script start and sat at the 250 ms limit). Without
-- dr.data (an older engine) the Lua reader still loads the whole file.
local function load_registry()
  if registry_cache then return registry_cache end
  local path, why = nil, nil
  for _, candidate in ipairs(registry_candidates()) do
    local handle = io.open(candidate, "r")
    if handle then
      handle:close()
      path = candidate
      break
    end
  end
  if not path then
    error("FATAL: the spell registry data/spell-messages.yaml could not be read ("
          .. "no copy found next to the project or the package"
          .. "). Nothing can be cast without it.", 0)
  end
  local registry = { spells = {}, by_lower = {}, by_abbrev = {},
                     abilities = nil, abilities_lower = nil,
                     modifiers = nil, khri_lower = nil, path = path }
  local native = dr.data and type(dr.data.get) == "function"
  if native then
    local names, names_error = dr.data.keys(path, "spells")
    if names == nil then
      error("FATAL: the spell registry could not be read: "
            .. tostring(names_error) .. ". Nothing can be cast without it.", 0)
    end
    if #names == 0 then
      error("FATAL: " .. path .. " has no `spells:` section.", 0)
    end
    for _, name in ipairs(names) do registry.by_lower[string.lower(name)] = name end
    registry.by_abbrev = dr.data.index(path, "spells", "abbrev") or {}
    -- registry.spells caches the normalised specs a script asked for.
    registry.fetch = function(name)
      local raw = dr.data.get(path, "spells", name)
      if type(raw) ~= "table" then return nil end
      local spec = normalize_spell(name, raw)
      registry.spells[name] = spec
      return spec
    end
    registry.section = function(key)
      return dr.data.get(path, key)
    end
  else
    local data
    data, why = dr.yaml.load(path)
    if not data then
      error("FATAL: the spell registry could not be read (" .. tostring(why)
            .. "). Nothing can be cast without it.", 0)
    end
    if type(data.spells) ~= "table" then
      error("FATAL: " .. path .. " has no `spells:` section.", 0)
    end
    for name, raw in pairs(data.spells) do
      if type(raw) ~= "table" then
        error("FATAL: spell '" .. tostring(name) .. "' in " .. path
              .. " is not a map of fields.", 0)
      end
      registry.by_lower[string.lower(name)] = name
      if raw.abbrev then
        registry.by_abbrev[string.lower(tostring(raw.abbrev))] = name
      end
    end
    registry.fetch = function(name)
      local raw = data.spells[name]
      if type(raw) ~= "table" then return nil end
      local spec = normalize_spell(name, raw)
      registry.spells[name] = spec
      return spec
    end
    registry.section = function(key) return data[key] end
  end
  registry_cache = registry
  debug("registry read from " .. path)
  return registry
end

-- The spec for an exact registry name, cached per script start.
local function spec_for(registry, name)
  return registry.spells[name] or registry.fetch(name)
end

local function abilities_of(registry)
  if registry.abilities == nil then
    registry.abilities, registry.abilities_lower = {}, {}
    for name, raw in pairs(registry.section("abilities") or {}) do
      local ability = {}
      for key, value in pairs(raw) do ability[key] = value end
      ability.name = name
      registry.abilities[name] = ability
      registry.abilities_lower[string.lower(name)] = ability
    end
  end
  return registry
end

local function khri_of(registry)
  if registry.khri_lower == nil then
    -- Thief khri names (the `khri:` list): only the configuration check
    -- reads them; the game itself refuses a wrong khri name loudly.
    registry.khri_lower = {}
    local list = registry.section("khri")
    for _, name in ipairs(type(list) == "table" and list or {}) do
      registry.khri_lower[string.lower(trim(tostring(name)))] = trim(tostring(name))
    end
  end
  return registry.khri_lower
end

function spells.registry()
  return load_registry()
end

-- Per-start reset (libraries reload on every script start anyway; this is
-- the explicit seam for long-lived actors and tests).
function spells.reset_registry()
  registry_cache = nil
end

-- The spec for a name or abbreviation (case-insensitive), or nil.
function spells.find(term)
  if term == nil or term == "" then return nil end
  local registry = load_registry()
  local key = string.lower(trim(tostring(term)))
  local name = registry.by_lower[tostring(term) == term and string.lower(term) or key]
      or registry.by_lower[key] or registry.by_abbrev[key]
  if name == nil then return nil end
  return spec_for(registry, name)
end

-- The spec, or a loud stop naming the file to edit.
function spells.lookup(term)
  local spec = spells.find(term)
  if spec then return spec end
  error("FATAL: '" .. tostring(term) .. "' is not in the spell registry ("
        .. load_registry().path .. "). Add it under spells: (or abilities:)"
        .. " before a script can cast it.", 0)
end

-- Spell facts (empty table when unknown so callers can index freely — the
-- compatibility shape; casting paths use lookup()).
function spells.info(name)
  return spells.find(name) or {}
end

function spells.ability(name)
  if name == nil then return nil end
  local registry = abilities_of(load_registry())
  return registry.abilities[name] or registry.abilities_lower[string.lower(tostring(name))]
end

-- The khri's registry spelling for one khri name (case-insensitive), or nil.
function spells.khri(name)
  if name == nil then return nil end
  return khri_of(load_registry())[string.lower(trim(tostring(name)))]
end

-- Which registry a configured name lives in: "spell", "ability" or nil.
function spells.kind(name)
  if spells.find(name) then return "spell" end
  if spells.ability(name) then return "ability" end
  return nil
end

-- Resolves a configured abbreviation back to the canonical Active Spells
-- name (custom utility/ward/sorcery trainers use this for exit cleanup).
function spells.canonical_name(abbrev)
  local spec = spells.find(abbrev)
  if spec then return spec.name end
  return tostring(abbrev or "")
end

-- The Lich-shaped row the hunt's settings enrichment merges under a
-- configured entry (settings on top). A copy; nil when unknown.
function spells.lich_row(term)
  local spec = spells.find(term)
  if not spec then return nil end
  local row = {
    name = spec.name, abbrev = spec.abbrev, skill = spec.skill,
    guild = spec.guild, mana = spec.mana, mana_type = spec.mana_type,
    prep = spec.prep, recast = spec.recast, expire = spec.expire,
    starlight_threshold = spec.starlight_threshold,
  }
  if spec.cyclic then row.cyclic = true end
  if spec.ritual then row.ritual = true end
  if spec.harmless == true then row.harmless = true end
  if spec.invisibility == true then row.invisibility = true end
  if spec.triggers_justice == true then row.triggers_justice = true end
  return row
end

---------------------------------------------------------------------------
-- Message families the library owns (folded from the Lich community data;
-- these describe the GAME, not any one spell, so they are not per-spell
-- registry entries).
---------------------------------------------------------------------------

-- What the game says when a preparation STARTS (every guild's flavour).
local PREP_STARTED = {
  "With rigid movements you prepare your body for the Embed the Cycle spell",
  "You lick the tip of your finger and trace a sigil in the air",
  "You begin to draw your focus on",
  "You feel a tension build up in your body",
  "Leaping from your finger",
  "You are bathed in a bruised ivory glow",
  "When you reopen them",
  "With no small amount of effort",
  "Images of streaking stars falling from the heavens",
  "Your eyes darken to black as a starless",
  "Icy blue frost crackles up your arms",
  "Tiny tendrils of lightning jolt between your",
  "Turning your focus solemnly inward",
  "With (calm|meditative|rigid|tense) movements you",
  "With (tense|calm) movements",
  "You trace (an|a) (.*) sigil in the air",
  "Slow, rich tones form",
  "You begin chanting( a)? (catechisms|mantra|prayer|psalm)",
  "You raise (your|an) (arm|arms|hands|head|palms) skyward",
  "You raise one hand before you and concentrate on forming",
  "With a sharp cut to your voice",
  "With a resounding \"POP\"",
  "Your skin briefly withers and tightens, becoming gaunt as the energies of",
  "The first gentle notes of Blessing of the Fae",
  "You begin to hum the",
  "The wailing of lost souls accompanies your preparation",
  "You briskly utter a few sharp words",
  "You mutter incoherently",
  "You are already preparing",
  "But you're already preparing",
  "You have already fully prepared",
  "In a low tone you begin",
  "You begin to chant a",
  "You mutter blasphemies to yourself",
  "You hear the (gentle|slow|low|spirited|soothing|mesmerizing|sharp|first|warm|soft|darkly|frigid)",
  "Heatless orange flames blaze between your fingertips",
  "You mutter a foul-sounding phrase",
  "You begin to sing",
  "Low, hummed tones form a soft backdrop",
  "You weave the soft melody",
  "You produce an illusory coin and begin rolling it across your knuckles",
  "You( begin to)? softly whisper the words for the",
  "Though softly humming at first",
  "Darkly gleaming motes of sanguine light",
  "You raise your hand commandingly",
  "You take up a handful of dirt",
  "A hazy mist swirls up your arms like undulating waves as you prepare",
  "You begin to weave",
  "Wrapped in winter you begin to chant the Phoenix's Pyre",
  "You make a careless gesture as you chant the words",
  "You focus your sense of touch on the energies in the air while chanting the mantra",
  "Smiling slyly, you murmur the words of",
  "You giggle to yourself as you move through the syncopated gestures that accompany",
  "A soft breeze surrounds your body as you confidently prepare",
  "You bring your hand slowly to your forehead as you begin chanting the words of",
  "You rock back and forth, humming tunelessly as you invoke",
  "You trace an intricate rune in the air with your finger, illusory lines lingering",
  "You begin reciting a solemn incantation, causing familiar patterns of geometric shapes",
  "You adeptly sing the incantations for the",
  "You steeple your fingers together and mutter an arcane phrase",
  "You perform a complex rotation of detailed gestures as you softly chant",
  "You slowly crack your knuckles, focusing on the",
  "Drawing yourself up to your full height, you recite the words",
  "With a mnemonic tune in your mind, you trace out the symbols",
  "You spread your hands apart then slowly bring them together, fingers interlocked",
  "Closing your eyes, you carefully bend some mana streams through the tattoo on your",
  "Closing your eyes and concentrating intensely on the task at hand",
  "You deftly waggle your fingers in the precise motions",
  "You direct your attention toward the heavens and trace the lunar sigils",
  "With great force, you slap your hands together before",
  "You whistle an intricate sequence of notes",
  "You start frantically flailing your hands and shouting nonsensical",
  "You gaze skyward and trace the planetary alignments",
  "Shadow and light collide wildly around you as you prepare",
  "Light withdraws from around you as you speak arcane words",
  "In one fluid motion, you bring your palms close together",
  "Glowing geometric patterns arc between your upturned palms as you prepare",
  "Calmly reaching out with one hand, a silvery-blue beam of light descends",
  "A strong wind swirls around you as you prepare",
  "A radiant glow wreathes your hands as you weave lines of light",
  "With a casual wave of your hand, you begin to murmur an esoteric incantation",
  "You spin about wildly, whirling around with a feral grace as you prepare",
  "Throwing your head back, you release a savage roar and growl words",
  "You gaze at your hands, touching your thumb to each opposing digit, whilst preparing",
  "Accompanied with a flash of light, you clap your hands sharply together in preparation",
  "Droplets of water coalesce around your fingertips as your arms undulate",
  "Turning your head slightly and gazing directly ahead with a calculating stare",
  "Inhaling deeply, you adopt a cyclical rhythm in your breaths to reflect",
  "You clasp your silvery-white flame shrouded hands together prayerfully",
  "Focusing intently, you slice seven straight lines through the air as you invoke",
  "You exhale softly, your breath flowing into a shimmering cloud of iridescent air",
  "Eschewing motions and sound, you painstakingly focus your mind solely on creating",
  "You inhale sharply, invoking the",
  "You focus your thoughts on the immolation of the skies.",
  "You are now prepared to cast",
  "You already have a cantrip prepared!",
  "You weave delicate lines of light",
  "Kaleidoscopic ribbons of light swirl between your outstretched hands",
  "You bring your hands together and slowly spread them apart",
  "Focusing intently, you trace a",
  "As you attempt to prepare the spell, a sense of overwhelming peace washes over you",
  "With a chirurgeon's care, you press your fingertips against the side of your neck",
}

-- Preparation refused for THIS attempt (returns false; the caller decides).
local PREP_REFUSED = {
  "Something in the area interferes with your spell preparations",
  "You shouldn't disrupt the area right now",
  "Please don't do that here",
  "You cannot use the tattoo while maintaining the effort to stay hidden",
  "You'll have to hold it",
  "Something in the area is interfering with the magical device",
  "You are still too fatigued from your previous efforts to manifest another major feat of offensive magic",
  "You seem to have forgotten this spell",
  "There is nothing else to face",
  "Invoke what",
}
local PREP_RETRY = "Your desire to prepare this offensive spell suddenly slips away"
local PREP_USELESS_RUNESTONE = "Well, that was fun"

-- Lines that mean the character cannot cast this spell at all, or the
-- caster is in a state casting never reaches with our thresholds:
-- misconfiguration, so a HARD STOP with the game's sentence (Brachius).
local FATAL_LINES = {
  "You have no idea how to cast that spell",
  "You have yet to receive any training in the magical arts",
  "You strain, but are too mentally fatigued",
  "Currently lacking the skill to complete the pattern",
  "Something is interfering with the spell",
}

-- Universal cast failures.
local CAST_FAILED = {
  "You don't have a spell prepared!",
  "You need to specify a body part to consume",
  -- "The spell pattern resists the influx of Life mana and fails completely."
  -- (Brachius symbiosis Eillie's Cry, live 2026-09-17; Lich only knew the
  -- "unfocused mana" wording). The prepared spell is gone; the caller
  -- prepares and casts again.
  "The spell pattern resists the influx of",
  -- A second cyclic while one is still up (Braxa, live 2026-09-17: the
  -- release answered "I could not find what you were referring to" and
  -- Truffenyi's Rally stayed active; the recast dissipated with this).
  "Maintaining two cyclic spells at once is beyond your mental comprehension",
}
local BACKFIRE = "\\bbackfires\\b"
-- Only for spells the registry marks `targeted`.
local TARGET_LOST = {
  "There is nothing else to face",
  "Your target pattern dissipates because",
  "You can't cast that at yourself",
}
-- Retry once a second (current behaviour): the cyclic gap (cyclic spells
-- only) and the full-preparation gate.
local CYCLIC_TOO_SOON = "The mental strain of initiating a cyclic spell so recently"
local FULL_PREP_ONLY = "This pattern may only be cast with full preparation"
-- Warrior Mage BARRAGE refused: fall back to a plain cast.
local BARRAGE_FAILED = {
  "Please rephrase that command",
  "That was an invalid attack choice",
  "Wouldn't it be better if you used a melee weapon",
  "You'll need to be using a weapon to BARRAGE your target",
  "You must have a fully developed target matrix to make a barrage attack",
  "You are unable to muster the energy to do that",
  "You do not know how to manipulate that pathway",
  "You cannot BARRAGE with that spell",
}
-- Linking a prepared spell into an Osrel Meraud orb (cast form "touch
-- orb"): the ORB LINK line is the success, not the spell's own line.
local ORB_LINK_SUCCESS = "You successfully weave the"

local CHARGE_ANSWERS = {
  "You'll have to hold it",
  "You are in no condition to do that",
  "(absorb|absorbs) all of the energy",
  "only absorbing part of the energy",
  "already holding as much power",
  "lack the mental stamina to charge",
  "resists your efforts to charge it",
  "You fail to channel",
  "you find it too clumsy to charge",
  "How much do you want to charge",
  "Something in the area is interfering with your magical senses",
  "I could not find",
}
local CHARGE_SUCCESS = "absorbs? all of the energy"

local INVOKE_ANSWERS = {
  "Before you in a contemplative posture",
  "Closing your eyes",
  "Images of streaking stars falling from the heavens flash",
  "Invoke what",
  "Kneeling down, you draw the spell pattern's shadow with",
  "Something in the area is interfering with the magical device",
  "Well, that was fun",
  "You are in no condition to do that",
  "You draw the spell pattern's shadow with",
  "You gently brush your finger against",
  "You lift your \\w+ (?:toward|reverently)",
  "You make a series of cryptic fluttering motions",
  "You make a series of slicing motions",
  "You make dramatic swooping gestures",
  "You make some subtle swaying gestures",
  "You make sweeping gestures through the air",
  "You mutter unintelligibly beneath your breath while you twirl",
  "You pluck one of the cracked rubies",
  "You prick your finger with the tip of your athame",
  "You raise the (\\w+) up, and a (\\w+) glow surrounds it",
  "You reach for its center",
  "You reach for their centers",
  "You stare intently at your",
  "As you run the delicate chain through your hands, you remind",
  "You'll have to hold it",
  "Your link to the",
  "almost magically null",
  "intact",
  "shows signs of having been charged",
  "you find it too clumsy to invoke",
}

local HARNESS_SUCCESS = "You tap into"
local HARNESS_FAILURE = "Strain though you may"

local INFUSE_OM_SUCCESS = {
  "having reached its full capacity",
  "A sense of fullness",
  "Something in the area is interfering with your attempt to harness",
}
local INFUSE_OM_FAILURE = {
  "as if it hungers for more",
  "Your infusion fails completely",
  "You don't have enough harnessed mana to infuse that much",
  "You have no harnessed",
}

local SYMBIOSIS_PREPARE = { "You recall the exact details of the",
                            "But you've already prepared",
                            "Please don't do that here" }
local SYMBIOSIS_RELEASE = { "You release the", "But you haven't" }
local RELEASE_SPELL = { "You let your concentration lapse",
                        "You aren't preparing a spell" }
local RELEASE_MANA = { "You release all", "You aren't harnessing any mana" }

local SEGUE_ANSWERS = {
  "^You must be performing a cyclic spell to segue from",
  "^It is too soon to segue",
  "^You are lacking the bardic flair",
  "^You are already performing",
  "^You let your voice fade even as the pace",
  "^You release an accompaniment of elemental",
  "^A few fleeting, soporific notes",
  "^You sing, purposely warbling",
  "^The final, quiet notes",
  "^The final words of the",
  "^The aethereal static subsides",
  "^As your rendition of",
}
local SEGUE_REFUSED = {
  "You must be performing a cyclic spell to segue from",
  "It is too soon to segue",
  "You are lacking the bardic flair",
}

-- Cyclic release confirmations (all guilds) plus the no-op answers.
local CYCLIC_RELEASE = {
  "^The world seems to accelerate around you as the spirit of the cheetah escapes you",
  "^You feel distinctly frail and vulnerable as the spirit of the bear leaves you",
  "^The forces of nature that you roused are no longer with you",
  "^Aesandry Darlaeth loses cohesion, returning your reaction time to normal",
  "^You sense your hold on your Guardian Spirit weaken, then evaporate entirely",
  "^The signs of empathic atrocity escape to the deepest pits of your personality",
  "^The tingling across your body diminishes as you feel the motes of energy fade away",
  "^You sing, purposely warbling some of the held notes for effec",
  "^The final tones of your enchante end with an abrupt flourish that leaves stark silence in its wake",
  "^With a rising crescendo in your voice, you reprise the strong lines of the chorus of Albreda's Balm",
  "^The final, quiet notes of Blessing of the Fae stir the air gently, and die away",
  "^The warm air swirling around you stills and begins to cool",
  "^A few fleeting, soporific notes tarry in the air before your lullaby slowly dies down",
  "^You no longer feel the clarity of vision you had, as shadows creep across the area",
  "^You let your voice fade even as the pace of Faenella's Grace slows, winding down to a quiet conclusion",
  "^The aethereal static subsides, returning your spellcasting abilities to normal",
  "^As your rendition of Hodierna's Lilt winds down to a close",
  "^You build the final notes of Phoenix's Pyre with an upward scale that rises into a steep crescendo",
  "^The dome of light extinguishes as the final notes of music die away",
  "^The dark mantle of aether surrounding you fades away",
  "^You release your connection to the Elemental Plane of Electricity",
  "^Your link to the Fire Rain matrix has been severed",
  "^The chilling vapor surrounding you dissipates slowly",
  "^The frost-covered blade circling around you shatters into a fine icy mist",
  "^The jagged stone spears surrounding you at .* range tremble slightly",
  "^The deadening murk around you subsides",
  "^The dark patch of grime around you subsides",
  "^You sense the dark presence depart",
  "^The heightened sense of spiritual awareness leaves you",
  "^The swirling fog dissipates from around you",
  "^The holy golden radiance of your soul subsides, retreating into your body",
  "^Truffenyi's Rally ends, leaving behind a momentary sensation of something stuck in your throat",
  "^The web of shadows twitches one last time and then goes inert",
  "^You release your mental hold on the lunar energy that sustains your moongate",
  "^The refractive field surrounding you fades away",
  "^A .* sphere suddenly flares with a cold light and vaporizes",
  "^Your calligraphy of light assailing",
  "^The .* moonsmoke blows away from your face",
  "^The Rite of Contrition matrix loses cohesion, leaving your aura naked",
  "^The Rite of Forbearance matrix loses cohesion, leaving you to wallow in temptation",
  "^The Rite of Grace matrix loses cohesion, leaving your body exposed",
  "^The greenish hues about you vanish as the Universal Solvent matrix loses its cohesion",
  "^You sense your Call from Within spell weaken and disperse",
  "Release what\\?",
  -- "I could not find what you were referring to." is what the game answers
  -- `release TR` with in Braxa's picking room (2026-09-06); user decision
  -- 2026-09-08: a successful release.
  "I could not find what you were referring to",
  "You have no cyclic spell active to release",
}

local KHRI_ANSWERS = {
  "Releasing a deep breath, you focus on your ability to survive the",
  "With deep breaths", "Taking a few deep breaths", "Centering your mind",
  "Focusing your mind", "Remembering the mantra of",
  "Turning inwards, you find the", "Darkness is no bar to a",
  "Taking a deep breath", "Placing all of your thoughts",
  "Your hand twitches slightly", "With but a quick thought",
  "You calm your body and mind", "Letting your thoughts fall into",
  "You calm yourself with a deep breath",
  "Tapping into the well of mental power within",
  "Knowing that a dose of paranoia is healthy",
  "Willing your body to meet the heightened",
  "Purging yourself of all distractions",
  "Your dedicated training lends you grace",
  "You carefully relax your mind through",
  "Honing your mind and body to a single purpose",
  "Nothing happens", "Your body is willing", "Your mind and body are willing",
  "You have not recovered", "You're already using",
  "With but a moment's focus", "With mental effort, you center",
  "Several rapid blinks help to establish",
  "Your mind, under the influence of your meditation",
  "Slipping into the proper mindset, you feel",
  "Preparing your voice, you concentrate",
  "Drawing upon your inner strength",
  "You attempt to relax your mind from all of its meditative states",
  "After a deep breath, your meditation bears fruit",
  "Briefly shutting your eyes", "Deep within yourself you call forth",
  "You begin to draw your focus", "Reaching within, you prepare",
  "You focus inward, attempting to increase your stamina and slow your heartbeat",
  "You find your second self in the abyss of your mindspace",
  -- Adaptation without its damage type (2026-09-19): a misconfiguration.
  "You must specify a damage type of",
  -- A misspelled / unknown khri name (Ratti 2026-09-19: "adaption").
  "You need to either START, DELAY start, STOP, or CHECK your khri",
  -- A stacked start where some khri did not take: the ones that did print
  -- their own line after this; the next buff pass re-checks the list.
  "You attempt to blend a number of meditations to start simultaneously",
}
local KHRI_FAILURE = "Your mind and body are willing|Your body is willing|You have not recovered"
  .. "|You must specify a damage type of|You need to either START, DELAY start, STOP, or CHECK"
-- The refusal kneeling fixes (Ratti 2026-10-16, Khri Sagacity standing).
local KHRI_NEEDS_KNEEL = "^Your mind and body are willing, but you feel you lack the skill to begin that khri"
-- Khri Adaptation takes a damage type after its name (`khri adaptation
-- slice`); the game refuses it bare: "You must specify a damage type of
-- PUNCTURE, SLICE, IMPACT, FIRE, COLD, or ELECTRIC to start this Khri."
-- These words are ARGUMENTS of the khri before them, never khri names.
local KHRI_ARGUMENTS = { puncture = true, slice = true, impact = true,
                         fire = true, cold = true, electric = true }

-- Is a buff-set entry a Thief khri line? "hasten", "Khri Focus Sight",
-- "Delay Hasten", "adaptation slice": every word must be a khri name (the
-- registry's `khri:` list), a damage type argument, or the leading
-- khri/delay word. The configuration check reads this.
function spells.is_khri_entry(entry)
  if type(entry) ~= "string" then return false end
  local words = {}
  local rest = trim(entry)
  while rest ~= "" do
    local caps = dr.captures("^(\\S+)(?:\\s+(.*))?$", rest)
    if not caps then break end
    words[#words + 1] = string.lower(caps[2])
    rest = caps[3] and trim(caps[3]) or ""
  end
  if #words == 0 then return false end
  if words[1] == "khri" then table.remove(words, 1) end
  if words[1] == "delay" then table.remove(words, 1) end
  if #words == 0 then return false end
  local khri_lower = khri_of(load_registry())
  for _, word in ipairs(words) do
    if not khri_lower[word] and not KHRI_ARGUMENTS[word] then
      return false
    end
  end
  return true
end

---------------------------------------------------------------------------
-- Arm sets: a list of patterns plus the kind of each, so the matched
-- pattern_index classifies the answer.
---------------------------------------------------------------------------

local PATTERN_LIMIT = 3800 -- the engine caps one pattern at 4096 chars

local Arms = {}
Arms.__index = Arms

local function new_arms()
  return setmetatable({ patterns = {}, kinds = {} }, Arms)
end

function Arms:add(kind, pattern)
  self.patterns[#self.patterns + 1] = pattern
  self.kinds[#self.kinds + 1] = kind
end

-- Adds a family of alternations as as few patterns as fit the cap.
function Arms:add_family(kind, list)
  local current = ""
  for _, message in ipairs(list) do
    if current == "" then
      current = message
    elseif #current + #message + 1 > PATTERN_LIMIT then
      self:add(kind, current)
      current = message
    else
      current = current .. "|" .. message
    end
  end
  if current ~= "" then self:add(kind, current) end
end

function Arms:add_fragments(kind, list)
  for _, line in ipairs(list or {}) do
    if type(line) == "string" and trim(line) ~= "" then
      self:add(kind, fragment_pattern(trim(line)))
    end
  end
end

function Arms:kind_of(index)
  return self.kinds[index or 0]
end

---------------------------------------------------------------------------
-- Sending: one shape for every exchange. Waits out known roundtime before
-- the send (Lich's bput), sends, waits for the first matching arm (never a
-- prompt), waits out the roundtime the command itself caused.
---------------------------------------------------------------------------

local function exchange(command, arms, timeout_ms)
  dr.wait_roundtime()
  local result = dr.command(command, copy_list(arms.patterns),
    { scope = "line", timeout_ms = timeout_ms or 15000,
      complete_on_prompt = false })
  if result.reason == "match" then
    dr.wait_roundtime()
    -- The whole line, not the matched fragment: reasons like "BACKFIRE: Your
    -- spell barely backfires." must carry the game's sentence.
    return arms:kind_of(result.pattern_index), result.text or result.match or "", result
  elseif result.reason == "timeout" then
    return "timeout", "", result
  elseif result.reason == "blocked" then
    -- The engine's send layer holds a cast through stuns, webs and posture
    -- refusals and sends it again; when that recovery fails it ends the wait
    -- as blocked with the game's line (user 2026-09-18: stop loud, look why).
    error("FATAL: '" .. command .. "' " .. tostring(result.error), 0)
  end
  return "error", tostring(result.error or result.reason), result
end

-- A plain exchange with one family of answers: returns "answered", text /
-- "timeout" / "error". Used for the small yes-or-no steps.
local function simple_exchange(command, answers, timeout_ms)
  local arms = new_arms()
  arms:add_family("answered", answers)
  local kind, text = exchange(command, arms, timeout_ms)
  if kind == "answered" then return "answered", text end
  if kind == "timeout" then
    debug("TIMEOUT for '" .. command .. "'")
    return "timeout", ""
  end
  debug("ERROR for '" .. command .. "': " .. text)
  return "error", text
end
spells.exchange = simple_exchange

-- The Studio's "Commands before/after each cast": plain lines, each sent
-- through the command door's registry (data/command-messages.yaml), so the
-- script waits for the game's real answer and the roundtime that comes
-- with it; an answer the list does not know is a hard stop naming the
-- line (Brachius 2026-10-07: "invoke shadowling" accepted the next line of
-- anything and the trainer sent its prepare into the invoke's roundtime).
-- Lich's YAML shape { {message=, matches=}, ... } is still read for
-- converted data.
local function command_actions(actions)
  if type(actions) ~= "table" then return true end
  for _, action in ipairs(actions) do
    if type(action) == "string" and action ~= "" then
      -- "release <spell>" in a before/after list is that spell release,
      -- so its own release and wear-off lines count as the answer
      -- (Draegoth 2026-10-13: release shadowling stopped sorcery-train).
      local lowered = string.lower(action)
      local target = nil
      if string.find(lowered, "release ", 1, true) == 1 then
        target = string.sub(action, 9)
      end
      if target and target ~= "" and spells.find(target) then
        spells.release(target)
      else
        dr.command(action)
      end
    elseif type(action) == "table" and action.message then
      local matches = action.matches
      if type(matches) == "string" then matches = { matches } end
      if type(matches) ~= "table" or #matches == 0 then matches = { "." } end
      local outcome = simple_exchange(interp(action.message), matches)
      if outcome ~= "answered" then return false end
    end
  end
  return true
end

---------------------------------------------------------------------------
-- Active spells (the Lich percWindow parse, shared by every consumer).
---------------------------------------------------------------------------

-- One percWindow entry -> { name, remaining, line[, stellar_percentage] }
-- or nil (plus a second return marking Moon Mage slivers). The engine's
-- raw entry.name is only reliable for "(N roisaen)" lines — for anything
-- else it is the WHOLE line (live 2026-08-19: cyclics report
-- "(Indefinite)"). Lich semantics: Indefinite/OM = 1000, Fading = 0,
-- "N%"/"N roisaen" = N, Stellar Collector anlaen = N*30, vague paren
-- verbiage = 1000, no parens = not a spell entry.
function spells.parse_active_entry(entry)
  local line = trim(tostring((entry and entry.line) or ""))
  if line == "" then return nil end
  if dr.match("(?i)orbiting sliver", line) then return nil, true end
  local stellar = dr.captures(
    "(Stellar Collector)\\s+\\((\\d+)%,\\s*(\\d+)?\\s*(roisae?n|anlaen|fading)",
    line)
  if stellar then
    local minutes = tonumber(stellar[4]) or 0
    if stellar[5] == "anlaen" then minutes = minutes * 30 end
    return { name = "Stellar Collector", remaining = minutes, line = line,
             stellar_percentage = tonumber(stellar[3]) or 0 }
  end
  local caps = dr.captures(
    "(?i)^([^(]+)\\((\\d+|Indefinite|OM|Fading)\\s*(?:%|roisae?n)?\\)", line)
  if caps then
    local duration = caps[3]
    local minutes
    if dr.match("(?i)^(Indefinite|OM)$", duration) then
      minutes = 1000
    elseif dr.match("(?i)^Fading$", duration) then
      minutes = 0
    else
      minutes = tonumber(duration) or 1000
    end
    return { name = trim(caps[2]), remaining = minutes, line = line }
  end
  local vague = dr.captures("(?i)^([^(]+)\\(.+\\)", line)
  if vague then
    return { name = trim(vague[2]), remaining = 1000, line = line }
  end
  return nil
end

-- { [name] = minutes } with the Lich semantics above. Second return:
-- slivers present (Moon Mage).
function spells.active()
  local out = {}
  local slivers = false
  for _, entry in ipairs(dr.active_spells() or {}) do
    local parsed, sliver = spells.parse_active_entry(entry)
    if sliver then slivers = true end
    if parsed and parsed.name ~= "" then out[parsed.name] = parsed.remaining end
  end
  return out, slivers
end

function spells.active_entry(name)
  for _, entry in ipairs(dr.active_spells() or {}) do
    local parsed = spells.parse_active_entry(entry)
    if parsed and parsed.name == name then return parsed end
  end
  return nil
end

-- Osrel Meraud shows a percent ("Osrel Meraud  (94%)"); nil when absent.
function spells.om_percent()
  local entry = spells.active_entry("Osrel Meraud")
  if not entry then return nil end
  if entry.remaining ~= nil then return tonumber(entry.remaining) end
  local capture = dr.captures("\\((\\d+)%\\)", tostring(entry.line or ""))
  return capture and tonumber(capture[2]) or nil
end

-- The Lich skip rule: a buff needs casting when it is not active, or its
-- remaining minutes are inside the recast window. recast < 0 with no
-- cyclic flag means "never recast".
function spells.needs(name, def, active)
  active = active or spells.active()
  local info = spells.info(name)
  local recast = def.recast
  if recast and recast < 0 and not (def.cyclic or info.cyclic) then
    return active[name] == nil
  end
  local minutes = active[name]
  if minutes == nil then return true end
  if recast == nil then return false end
  return minutes <= recast
end

-- Waits until mana/concentration are above the thresholds (Lich waits
-- indefinitely; we do too, loudly). Missing vitals never block.
function spells.wait_for_resources(mana_floor, concentration_floor)
  mana_floor = mana_floor or 0
  concentration_floor = concentration_floor or 0
  while true do
    local mana = tonumber(dr.vital("mana")) or 100
    local conc = tonumber(dr.vital("concentration")) or 100
    if mana >= mana_floor and conc >= concentration_floor then return end
    debug("waiting on mana " .. mana .. "/" .. mana_floor
          .. " or concentration " .. conc .. "/" .. concentration_floor)
    dr.wait_ms(15000)
  end
end

---------------------------------------------------------------------------
-- Release steps.
---------------------------------------------------------------------------

local function prepared_spell_none()
  local prepared = dr.prepared_spell()
  return prepared == nil or prepared == "None" or prepared == ""
end

function spells.release_prepared(force)
  if force == true or not prepared_spell_none() then
    return simple_exchange("release spell", RELEASE_SPELL)
  end
  return "answered", "You aren't preparing a spell"
end

-- MANA HARNESSING (Brachius 2026-09-24): off on every character by default
-- (Studio, Magic page, "Mana harnessing"). Nobody harnesses, so every
-- "release mana" was junk ("You aren't harnessing any mana", 2026-09-22
-- audit). With the switch off nothing here harnesses or releases mana;
-- the code stays for the day it is wanted again.
function spells.harnessing_enabled()
  local ok, value = pcall(function() return dr.settings.get("magic.mana_harnessing") end)
  return ok and value == true
end

function spells.release_mana()
  if not spells.harnessing_enabled() then
    return "answered", "You aren't harnessing any mana"
  end
  return simple_exchange("release mana", RELEASE_MANA)
end

function spells.release_spell_and_mana()
  spells.release_prepared(false)
  spells.release_mana()
end

function spells.release_symbiosis()
  return simple_exchange("release symbiosis", SYMBIOSIS_RELEASE)
end

-- Cyclics we already released whose disappearance the Active Spells
-- projection has not yet confirmed (it refreshes on its own cadence, so
-- two cleanup layers would otherwise re-release a spell that is already
-- gone and earn a junk "Release what?"). An entry leaves this set when
-- the projection stops listing the spell, bounded at 60 s.
local cyclics_released_pending_confirm = {}

-- What RELEASE is told for a spell: its name, unless the registry gives a
-- release_word (Essence of Yew answers only to "ey"; Sanyu Lyba only to
-- its name - Brachius 2026-09-22). Live spells not in the registry go by name.
function spells.release_reference(name)
  local spec = name and spells.find(name) or nil
  if spec and spec.release_word then return spec.release_word end
  return string.lower(tostring(spec and spec.name or name))
end

-- RELEASE of one spell through the command registry, with the spell's own
-- wear-off line (registry `wear_off:`) accepted as the answer. The line is
-- written once, in the spell entry (Brachius 2026-09-29: Cage of Light's
-- release stopped the trainer because only spell-messages.yaml had it).
function spells.release(name)
  local spec = name and spells.find(name) or nil
  -- The spell entry release: lines (Data Editor field, Brachius 2026-10-13)
  -- and its wear_off: lines both mean the release worked.
  local lines = {}
  for _, field in ipairs({ "release", "wear_off" }) do
    if spec and type(spec[field]) == "table" then
      for _, line in ipairs(spec[field]) do lines[#lines + 1] = line end
    end
  end
  local also = nil
  if #lines > 0 then also = { success = lines } end
  return dr.command("release " .. spells.release_reference(name), nil,
                    { also = also })
end

-- Releases every active cyclic except names in `keep` (the game allows
-- one cyclic at a time).
function spells.release_cyclics(keep)
  keep = keep or {}
  local listed = {}
  for _, entry in ipairs(dr.active_spells() or {}) do
    local parsed = spells.parse_active_entry(entry)
    local name = parsed and parsed.name or nil
    local spec = name and spells.find(name) or nil
    if name then listed[name] = true end
    local released_at = name and cyclics_released_pending_confirm[name] or nil
    local still_pending = released_at and (os.time() - released_at) < 60
    if spec and spec.cyclic and not array_includes(keep, name)
        and not still_pending then
      -- RELEASE by the spell's NAME: `release TR` answers "I could not find
      -- what you were referring to" (the item lookup) and leaves the spell
      -- up; `release truffenyi's rally` ends it (Braxa, live probe
      -- 2026-09-17). Lich's abbreviation was the bug behind the 09-06
      -- "picking room" quirk.
      debug("releasing cyclic " .. name)
      local outcome = simple_exchange("release " .. spells.release_reference(name), CYCLIC_RELEASE)
      if outcome == "answered" then
        cyclics_released_pending_confirm[name] = os.time()
      end
    end
  end
  for name in pairs(cyclics_released_pending_confirm) do
    if not listed[name] then cyclics_released_pending_confirm[name] = nil end
  end
end

-- Releases ONE cyclic by name (the spell's full name goes to the game) and
-- records it, so a later release_cyclics sweep (hunt teardown, cast of
-- another cyclic) does not send it again while the Active Spells window
-- still lists it (medic-check + master-train stop, live 2026-09-17:
-- "release regenerate" twice, the second answered "Release what?").
function spells.release_cyclic(name)
  local spec = spells.find(name)
  local label = spec and spec.name or tostring(name)
  if not spells.active()[label] then return true end
  local outcome = simple_exchange("release " .. string.lower(label), CYCLIC_RELEASE)
  if outcome == "answered" then cyclics_released_pending_confirm[label] = os.time() end
  return outcome == "answered"
end

function spells.release_invisibility()
  local active = spells.active()
  for name in pairs(active) do
    local info = spells.info(name)
    if info.invisibility and info.abbrev then
      dr.command("release " .. info.abbrev)
    end
  end
  if active["Khri Silence"] then dr.command("khri stop silence") end
  if dr.status("IconINVISIBLE") == "y" then dr.command("khri stop vanish") end
end

---------------------------------------------------------------------------
-- Harness / cambrinth / Osrel Meraud infusion.
---------------------------------------------------------------------------

function spells.harness(mana)
  if not spells.harnessing_enabled() then
    return false, "mana harnessing is off (Studio, Magic page: Mana harnessing)"
  end
  local arms = new_arms()
  arms:add("success", HARNESS_SUCCESS)
  arms:add("failure", HARNESS_FAILURE)
  local kind, text = exchange("harness " .. command_amount(mana), arms)
  return kind == "success", text
end

-- Harnesses each amount in turn; stops at the first refusal.
function spells.harness_mana(amounts)
  for _, amount in ipairs(amounts or {}) do
    local ok, text = spells.harness(amount)
    if not ok then return false, text end
  end
  return true
end

local function equipment()
  return dr.equipment
end

-- Whether the character can charge a worn cambrinth in place
-- (Lich: Arcana >= cap * 2 + 100).
function spells.skilled_to_charge_while_worn(cambrinth_cap)
  local rank = tonumber((dr.skills.get("Arcana") or {}).rank) or 0
  return rank >= ((tonumber(cambrinth_cap) or 0) * 2 + 100)
end

-- Brings the cambrinth to where it can be charged: a stored one is taken
-- in hand; a worn one stays worn when skilled enough, else is removed.
function spells.find_cambrinth(cambrinth, stored, cap)
  local eq = equipment()
  if stored then
    return eq.drci_get_item_if_not_held(cambrinth) or eq.drci_remove_item(cambrinth)
  elseif not spells.skilled_to_charge_while_worn(cap) then
    return eq.in_hands(cambrinth) or eq.drci_remove_item(cambrinth)
        or eq.drci_get_item(cambrinth)
  end
  return true
end

function spells.stow_cambrinth(cambrinth, stored, _cap)
  local eq = equipment()
  if stored then
    if not eq.drci_get_item_if_not_held(cambrinth) then
      eq.drci_remove_item(cambrinth)
    end
    return eq.drci_stow_item(cambrinth)
  elseif eq.in_hands(cambrinth) then
    return eq.drci_wear_item(cambrinth) or eq.drci_stow_item(cambrinth)
  end
  return true
end

-- One CHARGE. Only a full absorb counts. "In no condition" (a Trader/
-- locked path) harnesses instead; "hold it"/"too clumsy" fetches the item
-- to hand and charges once more.
function spells.charge(cambrinth, mana)
  local arms = new_arms()
  arms:add_family("answered", CHARGE_ANSWERS)
  local kind, text = exchange("charge my " .. cambrinth .. " " .. command_amount(mana), arms)
  if kind ~= "answered" then
    debug("charge answered nothing (" .. kind .. ")")
    return false, text
  end
  if dr.match(CHARGE_SUCCESS, text) then return true, text end
  if dr.match("You are in no condition to do that", text) then
    return spells.harness(mana)
  end
  if dr.match("You'll have to hold it", text) or dr.match("you find it too clumsy", text) then
    local eq = equipment()
    if not eq.in_hands(cambrinth) then
      spells.find_cambrinth(cambrinth, false, 999)
      if eq.in_hands(cambrinth) then
        local ok, why = spells.charge(cambrinth, mana)
        spells.stow_cambrinth(cambrinth, false, 999)
        return ok, why
      end
    end
    return false, text
  end
  debug("charge stopped: " .. text)
  return false, text
end

-- One INVOKE ("invoke my <item> [amount] [dedicated use]").
function spells.invoke(cambrinth, dedicated_use, amount)
  if not cambrinth or cambrinth == "" then return false, "no cambrinth" end
  local parts = { "invoke my", cambrinth }
  if amount ~= nil then parts[#parts + 1] = command_amount(amount) end
  if type(dedicated_use) == "string" and dedicated_use ~= "" then
    parts[#parts + 1] = dedicated_use
  end
  local arms = new_arms()
  arms:add_family("answered", INVOKE_ANSWERS)
  local kind, text = exchange(table.concat(parts, " "), arms)
  if kind ~= "answered" then return false, text end
  if dr.match("Invoke what", text) then return false, text end
  if dr.match("you find it too clumsy", text) then
    local eq = equipment()
    if not eq.in_hands(cambrinth) then
      spells.find_cambrinth(cambrinth, false, 999)
      if eq.in_hands(cambrinth) then
        local ok, why = spells.invoke(cambrinth, dedicated_use, amount)
        spells.stow_cambrinth(cambrinth, false, 999)
        return ok, why
      end
    end
    return false, text
  end
  return true, text
end

local function cambrinth_groups(charges)
  if type(charges) ~= "table" or #charges == 0 then return {} end
  if type(charges[1]) == "table" then return charges end
  return { charges }
end

local function configured_cambrinth_items(cfg)
  local items = {}
  for _, item in ipairs(cfg.cambrinth_items or {}) do
    if type(item) == "table" and type(item.name) == "string" and item.name ~= "" then
      items[#items + 1] = item
    end
  end
  if #items == 0 and type(cfg.cambrinth) == "string" and cfg.cambrinth ~= "" then
    items[1] = { name = cfg.cambrinth, cap = cfg.cambrinth_cap, stored = cfg.stored_cambrinth }
  end
  return items
end

-- Charges one item with each amount, then invokes it (exact total when
-- configured). Returns ok, why.
local function charge_and_invoke(item, amounts, cfg)
  spells.find_cambrinth(item.name, item.stored == true, item.cap)
  local completed = true
  local problem = nil
  for _, amount in ipairs(amounts) do
    local ok, why = spells.charge(item.name, amount)
    if not ok then
      completed = false
      problem = why
      break
    end
  end
  local invoke_amount = nil
  if cfg.cambrinth_invoke_exact_amount == true then
    invoke_amount = 0
    for _, amount in ipairs(amounts) do invoke_amount = invoke_amount + (tonumber(amount) or 0) end
  end
  local invoked, why = spells.invoke(item.name, cfg.dedicated_camb_use, invoke_amount)
  spells.stow_cambrinth(item.name, item.stored == true, item.cap)
  if not invoked then return false, why end
  if not completed then return false, "cambrinth would not fully charge: " .. tostring(problem) end
  return true
end

-- charges: flat list (one item) or one list per configured item.
function spells.charge_cambrinth(charges, cfg)
  cfg = cfg or {}
  local groups = cambrinth_groups(charges)
  if #groups == 0 then return true end
  local items = configured_cambrinth_items(cfg)
  if #items ~= #groups then
    return false, "cambrinth charge groups do not match configured items"
  end
  local all_ok, problem = true, nil
  for index, group in ipairs(groups) do
    local ok, why = charge_and_invoke(items[index], group, cfg)
    if not ok then all_ok = false; problem = problem or why end
  end
  return all_ok, problem
end

-- Cleanup: invoke WITHOUT an amount so a partial charge left by an
-- interruption is spent before harnessed mana.
function spells.drain_cambrinth(charges, cfg)
  cfg = cfg or {}
  local groups = cambrinth_groups(charges)
  if #groups == 0 then return true end
  local items = configured_cambrinth_items(cfg)
  local all_ok = #items == #groups
  for index in ipairs(groups) do
    local item = items[index]
    if item then
      spells.find_cambrinth(item.name, item.stored == true, item.cap)
      local ok, why = spells.invoke(item.name, cfg.dedicated_camb_use, nil)
      if not ok then
        all_ok = false
        debug("WARNING: cleanup could not drain " .. item.name .. ": " .. tostring(why))
      end
      spells.stow_cambrinth(item.name, item.stored == true, item.cap)
    end
  end
  return all_ok
end

-- Infuses an active, sub-90% Osrel Meraud orb until the game reports it
-- full. "hungers for more" is a retry answer. Returns ok, why.
function spells.infuse_om(harness, amount)
  local om = spells.om_percent()
  if om == nil or om >= 90 then return true end
  amount = tonumber(amount)
  if not amount then return false, "osrel_amount is not configured" end
  local arms = new_arms()
  arms:add_family("success", INFUSE_OM_SUCCESS)
  arms:add_family("failure", INFUSE_OM_FAILURE)
  for attempt = 1, 20 do
    spells.wait_for_resources(40, 0)
    if harness and spells.harnessing_enabled() then spells.harness_mana({ amount }) end
    local kind, text = exchange("infuse om " .. command_amount(amount), arms)
    if kind == "success" then return true end
    debug("Osrel Meraud infusion " .. attempt .. " did not fill the orb: " .. tostring(text))
    dr.wait_ms(500)
  end
  return false, "infuse_om exhausted 20 retries"
end

---------------------------------------------------------------------------
-- Ritual focus and runestones.
---------------------------------------------------------------------------

-- The ONE ritual focus (Brachius 2026-10-06): the Magic page's "Ritual focus"
-- (magic.ritual_focus {adjective, noun, stored}). Worn (remove, invoke,
-- wear) or stored in a container (get, invoke, stow) - nothing else. Every
-- ritual spell - buffs, magic training, healing, the hunt - goes through
-- it; no spell carries its own. Returns the item ("platinum owl") and
-- whether it is stored, or nil when no noun is set (cast without a focus).
function spells.ritual_focus()
  local value = dr.settings.get("magic.ritual_focus")
  if type(value) ~= "table" then return nil end
  local noun = trim(tostring(value.noun or ""))
  if noun == "" then return nil end
  local adjective = trim(tostring(value.adjective or ""))
  return adjective ~= "" and (adjective .. " " .. noun) or noun, value.stored == true
end

function spells.find_focus(focus, stored)
  if not focus then return false end
  if stored then return equipment().drci_get_item(focus) end
  return equipment().drci_remove_item(focus)
end

function spells.stow_focus(focus, stored)
  if not focus then return true end
  if stored then return equipment().drci_stow_item(focus) end
  return equipment().drci_wear_item(focus)
end

-- Take the focus out, invoke it, put it back, as ONE unit a graceful stop
-- cannot split. Alaint 2026-10-04: the stop arrived in the invoke
-- roundtime, the stop check in front of "wear my platinum owl" ended the
-- buff step, and the wind-down's "stow right" put the worn owl in the
-- backpack. A stop already asked for lands before the focus comes off;
-- one asked for later lands at the first send after it is back.
-- Returns found, invoked, restored.
function spells.focus_ceremony(item, stored)
  local support = dr.activity_support
  if support and support.graceful_checkpoint then support.graceful_checkpoint() end
  if support then support.suppress_graceful_checkpoint(true) end
  local ok, found, invoked, restored = pcall(function()
    if not spells.find_focus(item, stored) then return false end
    local did_invoke = spells.invoke(item, nil, nil)
    return true, did_invoke, spells.stow_focus(item, stored)
  end)
  if support then support.suppress_graceful_checkpoint(false) end
  if not ok then error(found, 0) end
  return found, invoked, restored
end

-- The whole focus ceremony: take it out, invoke it, put it back.
function spells.use_focus(item, stored)
  if not item then return true end
  local found, invoked, restored = spells.focus_ceremony(item, stored)
  if not found then
    return false, "could not get the ritual focus " .. item
  end
  if not invoked then return false, "could not invoke the ritual focus " .. item end
  if not restored then return false, "the ritual focus " .. item .. " is still in hand" end
  return true
end

function spells.get_runestone(runestone, storage, trash_container)
  local eq = equipment()
  if eq.in_hands(runestone) then return true end
  if not storage or storage == "" then
    return false, "the Magic page's Runestone storage container is not configured"
  end
  local answers = { PREP_USELESS_RUNESTONE, "^You get", "^You pick up",
                    "^What were you referring to", "^I could not find" }
  local outcome, text = simple_exchange("get my " .. runestone .. " from my " .. storage, answers)
  if outcome ~= "answered" then return false, "could not get " .. runestone end
  if dr.match(PREP_USELESS_RUNESTONE, text) then
    dr.items.dispose_trash(runestone)
    return false, "useless runestone"
  end
  if dr.match("What were you referring to|I could not find", text) then
    return false, "could not find " .. runestone .. " in " .. storage
  end
  return true
end

function spells.put_runestone_away(runestone, storage)
  local eq = equipment()
  if runestone and storage and storage ~= "" and eq.in_hands(runestone) then
    eq.drci_put_away_item(runestone, storage)
  end
end

-- The hunt's pre-check: the runestone must be in its storage.
function spells.prepare_to_cast_runestone(runestone, storage, trash_container)
  local eq = equipment()
  if eq.drci_inside(runestone, storage) then
    return spells.get_runestone(runestone, storage, trash_container)
  end
  dr.log("[spells] out of " .. tostring(runestone) .. "!")
  return false
end

---------------------------------------------------------------------------
-- PREPARE
---------------------------------------------------------------------------

local function prep_arms(custom_prep, runestone)
  local arms = new_arms()
  -- Specific answers first so they win over the broad "prepared" family
  -- when a line matches both.
  arms:add_family("fatal", FATAL_LINES)
  arms:add("retry", PREP_RETRY)
  arms:add("useless_runestone", PREP_USELESS_RUNESTONE)
  arms:add_family("refused", PREP_REFUSED)
  -- A runestone is INVOKED; its answers are the invoke family.
  arms:add_family("prepared", runestone and INVOKE_ANSWERS or PREP_STARTED)
  if type(custom_prep) == "string" and custom_prep ~= "" then
    arms:add("prepared", custom_prep)
  end
  return arms
end

-- Prepares a spell. opts:
--   abbrev (required unless runestone_name), mana (omitted when nil or
--   omit_mana), command ("prepare" | "target" | "invoke" ...), symbiosis,
--   runestone_name (command .. " my <runestone>"), tattoo_tm / runestone_tm
--   (a TARGET follows the invoke), target_ref, custom_prep.
-- Returns true, matched_text on success; false, reason when the game
-- refused this attempt. An unknown/untrained spell is a HARD STOP.
function spells.prepare(opts)
  opts = opts or {}
  -- Commands before each prepare (Brachius 2026-10-13): run before PREPARE and,
  -- unlike the before-cast list, leave autocast on.
  if not command_actions(opts.before_prep) then return false, "before-prepare action failed" end
  local command = opts.command or "prepare"
  local text
  if opts.runestone_name then
    text = command .. " my " .. interp(opts.runestone_name)
  else
    if not opts.abbrev or opts.abbrev == "" then
      return false, "no abbreviation to prepare"
    end
    text = command .. " " .. interp(opts.abbrev)
    if opts.mana ~= nil and opts.omit_mana ~= true then
      text = text .. " " .. command_amount(opts.mana)
    end
  end
  if opts.symbiosis then
    simple_exchange("prepare symbiosis", SYMBIOSIS_PREPARE)
  end
  local arms = prep_arms(opts.custom_prep, opts.runestone_name ~= nil)
  local label = interp(opts.abbrev ~= nil and opts.abbrev or opts.runestone_name)
  for _ = 1, 3 do
    local kind, matched = exchange(text, arms)
    if kind == "prepared" then
      if opts.tattoo_tm or opts.runestone_tm then
        simple_exchange("target" .. (opts.target_ref and (" " .. opts.target_ref) or ""),
                        PREP_STARTED)
      end
      return true, matched
    elseif kind == "retry" then
      debug("prep slipped away; retrying")
      dr.wait_ms(1000)
    elseif kind == "fatal" then
      if opts.symbiosis then spells.release_symbiosis() end
      error("FATAL: the game says this character cannot cast '" .. label
            .. "' (\"" .. matched .. "\"). Remove it from this character's spell"
            .. " configuration.", 0)
    elseif kind == "useless_runestone" then
      if opts.runestone_name then dr.items.dispose_trash(opts.runestone_name) end
      return false, "useless runestone"
    elseif kind == "refused" then
      if opts.symbiosis then spells.release_symbiosis() end
      return false, "prepare refused: " .. matched
    elseif kind == "timeout" then
      error("FATAL: no answer to '" .. text .. "' within 15 s: no preparation"
            .. " line, no refusal. If the game printed a new wording, add it"
            .. " to the preparation lines in lib/45-spells.lua.", 0)
    else
      return false, "prepare failed: " .. tostring(matched)
    end
  end
  return false, "prepare kept slipping away"
end

---------------------------------------------------------------------------
-- CAST — the positive verdict.
---------------------------------------------------------------------------

local function cast_arms(spec, cast_command)
  local arms = new_arms()
  local touching = dr.match("(?i)^touch\\b", cast_command)
  -- Fatal and failure lines first: the game prints at most one of these
  -- per cast, and none of them shares a line with a success fragment.
  arms:add_family("fatal", FATAL_LINES)
  arms:add("backfire", BACKFIRE)
  arms:add_family("failed", CAST_FAILED)
  arms:add_fragments("failed", spec.failure)
  -- A failed cast everywhere; the hunt also drops the spell for the rest of
  -- that hunt (64-combat-processes finish_autocast).
  arms:add_fragments("hunt_suppress", spec.hunt_suppress)
  if spec.targeted then arms:add_family("target_lost", TARGET_LOST) end
  if spec.cyclic then arms:add("retry", CYCLIC_TOO_SOON) end
  arms:add("retry", FULL_PREP_ONLY)
  if dr.match("(?i)\\bbarrage\\b", cast_command) then
    arms:add_family("barrage_failed", BARRAGE_FAILED)
  end
  if touching then arms:add("success", fragment_pattern(ORB_LINK_SUCCESS)) end
  arms:add_fragments("success", spec.success)
  arms:add_fragments("success", spec.refresh)
  return arms
end

-- Casts the ALREADY PREPARED spell `spell` (a registry name/abbrev or a
-- spec). opts: cast (the command, default "cast"), symbiosis, before,
-- after. Returns true on the spell's own success line; false, reason on a
-- failure line ("BACKFIRE: <line>" for backfires); HARD STOP on the
-- should-never-happen lines and on 15 s of silence.
function spells.cast_arms_for(spec)
  return cast_arms(spec, "cast")
end

function spells.cast_prepared_spell(spell, opts)
  opts = opts or {}
  local spec = type(spell) == "table" and spell or spells.lookup(spell)
  local cast_command = trim(opts.cast or "cast")
  if cast_command == "" then cast_command = "cast" end
  if #spec.success == 0 and not dr.match("(?i)^touch\\b", cast_command) then
    error("FATAL: '" .. spec.name .. "' has no success line in the spell"
          .. " registry (" .. load_registry().path .. "), so a cast cannot be"
          .. " judged. Add the line the game prints when it lands.", 0)
  end
  if not command_actions(opts.before) then return false, "before-cast action failed" end

  local function fail_cleanup()
    spells.release_prepared(false)
    spells.release_mana()
    if opts.symbiosis then spells.release_symbiosis() end
  end

  local arms = cast_arms(spec, cast_command)
  for _ = 1, 3 do
    local kind, matched = exchange(cast_command, arms)
    if kind == "success" then
      command_actions(opts.after)
      return true
    elseif kind == "retry" then
      debug("cast gated (" .. matched .. "); retrying")
      dr.wait_ms(1000)
    elseif kind == "barrage_failed" then
      debug("barrage refused (" .. matched .. "); casting plainly")
      cast_command = "cast"
      arms = cast_arms(spec, cast_command)
    elseif kind == "backfire" then
      command_actions(opts.after)
      fail_cleanup()
      return false, "BACKFIRE: " .. matched
    elseif kind == "failed" or kind == "hunt_suppress" then
      command_actions(opts.after)
      fail_cleanup()
      return false, "cast failed: " .. matched
    elseif kind == "target_lost" then
      command_actions(opts.after)
      fail_cleanup()
      return false, "target lost: " .. matched
    elseif kind == "fatal" then
      fail_cleanup()
      error("FATAL: casting '" .. spec.name .. "' answered \"" .. matched
            .. "\". Casting never reaches this state with the configured"
            .. " thresholds; fix the configuration.", 0)
    elseif kind == "timeout" then
      fail_cleanup()
      error("FATAL: no answer to '" .. cast_command .. "' for '" .. spec.name
            .. "' within 15 s: neither a success line from " .. load_registry().path
            .. " nor a failure line arrived. If the game printed a new wording,"
            .. " add it under success: for this spell.", 0)
    else
      fail_cleanup()
      return false, "cast failed: " .. tostring(matched)
    end
  end
  return false, "cast kept being gated"
end

---------------------------------------------------------------------------
-- AUTOCAST (Brachius 2026-09-24). The game setting is ON on every character,
-- set by hand once (AUTOCAST ON; the game remembers), so a prepared spell
-- fires by itself the moment its preparation completes, or when the
-- roundtime that was running ends. A plain "cast" is therefore never sent:
-- the library waits for the spell's own outcome line instead. A cast that
-- carries an argument ("cast my orb", "cast <body part>", barrage) cannot
-- be given by the game; Brachius sets those spells to never by hand (AUTOCAST
-- <abbrev> OFF) and the library still sends their cast. A registry entry
-- may say autocast: false for a spell the game does not fire. Nothing here
-- ever sends an autocast command, and the wait for the outcome has no timer
-- (await_autocast): the list is trusted.
---------------------------------------------------------------------------

-- "auto" when the game casts the prepared spell itself, "manual" when the
-- library must send the cast. opts: cast (the command), before (the
-- pre-cast actions), manual (the caller has its own reason).
function spells.autocast_mode(spec, opts)
  opts = opts or {}
  local command = trim(opts.cast or "cast")
  if command == "" then command = "cast" end
  if string.lower(command) ~= "cast" or spec.autocast == false
      or opts.before ~= nil or opts.manual == true then
    return "manual"
  end
  return "auto"
end

-- The collision (Brachius 2026-09-24, moth loot): the game fires the pending
-- spell the instant a roundtime ends, and a command sent at that same
-- instant lands on the cast's fresh roundtime ("...wait 3 seconds"). The
-- hunt marks a spell in flight; every combat send then asks here first.
-- Prep still counting: the cast comes when the prep ends, send freely.
-- Prep done: the cast comes at the end of the running roundtime, or now;
-- wait the roundtime out, then hold until the prepared slot empties,
-- capped at two seconds. Nothing is held when no spell is pending.
local autocast_pending = false
local AUTOCAST_PREP_MARGIN_MS = 1500
function spells.set_autocast_pending(value)
  autocast_pending = value == true
end
function spells.autocast_pending()
  return autocast_pending
end
function spells.hold_for_autocast()
  if not autocast_pending then return false end
  if prepared_spell_none() then
    autocast_pending = false
    return false
  end
  -- The prep ending is a cast moment too (Brachius 2026-09-25, wyvern put
  -- landing on Strange Arrow's roundtime): a send in the last stretch of
  -- the prep arrives after the cast. Only real prep time left is safe.
  local prep = type(dr.prep_remaining) == "function" and dr.prep_remaining() or 0
  if prep > AUTOCAST_PREP_MARGIN_MS then return false end
  if prep > 0 then dr.wait_ms(prep) end
  dr.wait_roundtime()
  for _ = 1, 20 do
    if prepared_spell_none() then
      autocast_pending = false
      return true
    end
    dr.wait_ms(100)
  end
  return true
end

-- The outcome patterns for an autocast wait, as a watch list. The watch
-- starts right AFTER the prepare is answered: early enough that an outcome
-- landing during the charges or a post-prep action is caught, and late
-- enough that the PREVIOUS cast's trailing lines are all in (Heal prints a
-- refresh line then a success line; Divine Armor one line per armor
-- piece; a watch armed before the prepare swallowed the second line as
-- the next cast's outcome, the trainer released the still-prepared spell
-- at roundtime end, and the game's queued cast fired the fresh prepare:
-- "Currently lacking the skill" on Alaint, Braxa, Jang 2026-09-25). A
-- reply to a later command never precedes an earlier reply's lines.
-- A watch that cannot start is a loud stop: "the wait alone judges" left
-- Sanyu Lyba's cast unseen when it fired during a roundtime.
local AUTOCAST_WATCH = "spells-autocast"
-- An outcome line that arrived before the watch started (see below).
local autocast_early = nil

-- A lag spike delivers the prepare's answer and the autocast in ONE burst
-- (Tirax 2026-10-06: 19 s of silence, then "You begin chanting..." and the
-- cast lines together); a watch started after the answer is already past
-- them. Look back from the prepare's answer line: anything after it belongs
-- to this cast, and the previous cast's trailing lines all come before it.
local function outcome_since(arms, prepare_line)
  if type(prepare_line) ~= "string" or prepare_line == "" then return nil end
  -- The whole retained window: a lag burst in a busy room can be long.
  local history = dr.history({ maximum_lines = 1024 })
  local lines = type(history) == "table" and history.lines or {}
  local start = nil
  for index = #lines, 1, -1 do
    if string.find(tostring(lines[index]), prepare_line, 1, true) then
      start = index
      break
    end
  end
  if not start then return nil end
  for index = start + 1, #lines do
    local line = tostring(lines[index])
    for pattern_index, pattern in ipairs(arms.patterns) do
      if dr.match(pattern, line) then
        return { pattern_index = pattern_index, text = line }
      end
    end
  end
  return nil
end

-- prepare_line: the prepare's answer (spells.prepare's second return);
-- given, the lines since it are judged too.
function spells.autocast_watch_start(spec, prepare_line)
  local arms = cast_arms(spec, "cast")
  local list = {}
  for _, pattern in ipairs(arms.patterns) do list[#list + 1] = { pattern = pattern } end
  local ok, why = pcall(dr.watch.add, AUTOCAST_WATCH, list, { case_insensitive = false })
  if not ok then
    error("FATAL: the outcome watch for '" .. tostring(spec.name) .. "' could not start ("
          .. tostring(why) .. "), so an autocast could not be judged. Fix the spell's"
          .. " lines in " .. load_registry().path .. " (" .. #list .. " patterns).", 0)
  end
  autocast_early = outcome_since(arms, prepare_line)
  return arms
end

local function autocast_watch_stop()
  autocast_early = nil
  pcall(dr.watch.remove, AUTOCAST_WATCH)
end

-- Waits for the prepared spell to fire on its own and judges it by the same
-- lines a sent cast is judged by. Returns like cast_prepared_spell.
-- No timer (Brachius 2026-10-06): the autocast list is trusted, so a prepared
-- spell WILL fire; a lag spike only makes the wait longer. The old ceiling
-- (prep + roundtime + 15 s) called a cast that landed 3 s after a 19 s lag
-- "not autocast" and stopped Tirax. The one stop left is evidence, not
-- time: the game emptied the prepared slot (it casts) and the next prompt
-- came with no known line, so the game used a wording the registry lacks.
function spells.await_autocast(spec, opts)
  opts = opts or {}
  local arms = opts.arms or cast_arms(spec, "cast")
  local function fail_cleanup()
    spells.release_prepared(false)
    spells.release_mana()
    if opts.symbiosis then spells.release_symbiosis() end
  end
  local function judge(kind, matched)
    if kind == "success" then
      command_actions(opts.after)
      return true
    elseif kind == "backfire" then
      command_actions(opts.after)
      fail_cleanup()
      return false, "BACKFIRE: " .. matched
    elseif kind == "failed" or kind == "hunt_suppress" then
      command_actions(opts.after)
      fail_cleanup()
      return false, "cast failed: " .. matched
    elseif kind == "target_lost" then
      command_actions(opts.after)
      fail_cleanup()
      return false, "target lost: " .. matched
    elseif kind == "fatal" then
      fail_cleanup()
      error("FATAL: '" .. spec.name .. "' fired by autocast and answered \"" .. matched
            .. "\". Casting never reaches this state with the configured"
            .. " thresholds; fix the configuration.", 0)
    end
    return nil
  end
  -- The outcome already in hand: the line seen with the prepare's answer,
  -- else the watch (it ran through the charges and post-prep actions).
  local function caught()
    if autocast_early then return autocast_early.pattern_index, autocast_early.text end
    local early = dr.watch.get(AUTOCAST_WATCH)
    if type(early) == "table" and early.reason == "match" and early.pattern_index then
      return early.pattern_index, early.text or early.match or ""
    end
    return nil
  end
  -- Sleeps until an outcome line or the next prompt; no timeout.
  local function next_line()
    local result = dr.wait_regex(copy_list(arms.patterns),
      { scope = "line", complete_on_prompt = true })
    if result.reason == "match" then
      return result.pattern_index, result.text or result.match or ""
    elseif result.reason ~= "prompt" then
      autocast_watch_stop()
      error("FATAL: the wait for '" .. spec.name .. "' after autocast ended with "
            .. tostring(result.reason) .. " " .. tostring(result.error or ""), 0)
    end
    return caught()
  end
  local gated = 0
  while true do
    local index, text = caught()
    if not index then
      if prepared_spell_none() then
        -- The game cast it (<spell>None</spell> comes just before the cast
        -- lines); its lines are all in by the next prompt.
        index, text = next_line()
        if not index then
          autocast_watch_stop()
          fail_cleanup()
          error("FATAL: no answer for '" .. spec.name .. "' after autocast: the spell left"
                .. " the prepared slot but neither a success line from "
                .. load_registry().path .. " nor a failure line arrived by the next prompt."
                .. " If the game printed a new wording, add it under success: for this spell.", 0)
        end
      else
        index, text = next_line()
      end
    end
    if index then
      autocast_watch_stop()
      dr.wait_roundtime()
      local ok, why = judge(arms:kind_of(index), text)
      if ok ~= nil then return ok, why end
      -- "retry" (a gated line): the game tries again on its own.
      gated = gated + 1
      if gated >= 3 then return false, "autocast kept being gated" end
      spells.autocast_watch_start(spec)
    end
  end
end

---------------------------------------------------------------------------
-- The whole pipeline for one spell definition (buffs, trainers, medic,
-- crafting, theurgy): release other cyclics / stale prep / stale mana,
-- prepare (with symbiosis, runestone, tattoo), ritual focus, cambrinth,
-- wait out preparation, cast, clean up on failure.
--   def: { name (or abbrev), mana, cambrinth={n,...} | {{..},{..}},
--          cast, prep/prep_type, prep_time, symbiosis,
--          runestone_name, runestone_tm, tattoo_tm, omit_mana, before, after,
--          custom_prep, cyclic, ritual }  (a ritual uses spells.ritual_focus)
--   cfg: { cambrinth, cambrinth_cap, stored_cambrinth, cambrinth_items,
--          cambrinth_invoke_exact_amount, dedicated_camb_use,
--          custom_spell_prep, runestone_storage, trash_container,
--          cyclic_no_release, cast_lifecycle=function(phase, def, cfg) }
-- Returns ok, reason.
---------------------------------------------------------------------------

local function resolve_spec(def)
  local spec = spells.find(def.name) or spells.find(def.abbrev)
  if spec then return spec end
  return spells.lookup(def.name or def.abbrev)
end

function spells.cast(def, cfg)
  cfg = cfg or {}
  local spec = resolve_spec(def)
  local cyclic = def.cyclic or spec.cyclic
  local ritual = def.ritual or spec.ritual
  local lifecycle = cfg.cast_lifecycle
  local function phase(name)
    if not ritual and type(lifecycle) == "function" then lifecycle(name, def, cfg) end
  end

  local runestone = def.runestone_name
  if runestone then
    local ok, why = spells.get_runestone(runestone, cfg.runestone_storage, cfg.trash_container)
    if not ok then return false, why end
  end

  phase("pre-prep")
  if cyclic then spells.release_cyclics(cfg.cyclic_no_release) end
  spells.release_spell_and_mana()

  -- AUTOCAST: decided before the prepare; the outcome watch starts once
  -- the prepare is answered (see autocast_watch_start).
  local autocast = spells.autocast_mode(spec, { cast = def.cast, before = def.before }) == "auto"
  local autocast_arms = nil

  local prep_command = def.prep_type or def.prep or spec.prep or "prepare"
  if runestone and not (def.prep_type or def.prep) then prep_command = "invoke" end
  local prepared, why = spells.prepare({
    abbrev = def.abbrev or spec.abbrev,
    mana = def.mana or spec.mana or 1,
    before_prep = def.before_prep,
    omit_mana = def.omit_mana == true,
    command = prep_command,
    symbiosis = def.symbiosis,
    runestone_name = runestone,
    runestone_tm = def.runestone_tm,
    tattoo_tm = def.tattoo_tm,
    custom_prep = def.custom_prep or cfg.custom_spell_prep,
    trash_container = cfg.trash_container,
  })
  if runestone then spells.put_runestone_away(runestone, cfg.runestone_storage) end
  if not prepared then return false, why end
  if autocast then autocast_arms = spells.autocast_watch_start(spec, why) end

  local focus, focus_stored = nil, false
  if ritual then focus, focus_stored = spells.ritual_focus() end
  if focus then
    local ok, focus_why = spells.use_focus(focus, focus_stored)
    if not ok then
      if autocast then autocast_watch_stop() end
      spells.release_spell_and_mana()
      return false, focus_why
    end
  end

  if def.harness and spells.harnessing_enabled() then
    -- The hunt's "harness instead of cambrinth when Arcana is locked" path.
    spells.harness_mana(def.harness)
  elseif (def.cambrinth or def.harness) and not ritual then
    if def.harness and not def.cambrinth then def.cambrinth = def.harness end
    -- Configured cambrinth is used, always (user 2026-09-17).
    local ok, camb_why = spells.charge_cambrinth(def.cambrinth, cfg)
    if not ok then
      debug("cambrinth problem: " .. tostring(camb_why) .. " - casting on prepared mana anyway")
    end
  end
  phase("post-prep")

  if autocast then
    -- The game casts it; the library only watches the outcome.
    phase("pre-cast")
    local ok, reason = spells.await_autocast(spec, {
      arms = autocast_arms, symbiosis = def.symbiosis, after = def.after,
    })
    phase("post-cast")
    return ok, reason
  end

  if def.prep_time then
    dr.wait_ms(def.prep_time * 1000)
  else
    dr.wait_prep()
  end

  phase("pre-cast")
  local ok, reason = spells.cast_prepared_spell(spec, {
    cast = def.cast, symbiosis = def.symbiosis, before = def.before, after = def.after,
  })
  phase("post-cast")
  return ok, reason
end

-- Starts an ordinary preparation without waiting or casting (the medic
-- routine advances one prepare/cast action per patient step).
function spells.prepare_only(def, cfg)
  cfg = cfg or {}
  local spec = resolve_spec(def)
  if def.runestone_name or def.tattoo_tm or def.ritual or spec.ritual then
    return false, "prepare_only supports ordinary prepared spells only"
  end
  spells.release_spell_and_mana()
  local autocast = spells.autocast_mode(spec, { cast = def.cast, before = def.before }) == "auto"
  local prepared, why = spells.prepare({
    abbrev = def.abbrev or spec.abbrev,
    mana = def.mana or spec.mana or 1,
    before_prep = def.before_prep,
    omit_mana = def.omit_mana == true,
    command = def.prep_type or def.prep or spec.prep or "prepare",
    custom_prep = def.custom_prep or cfg.custom_spell_prep,
  })
  if prepared and autocast then spells.autocast_watch_start(spec, why) end
  return prepared, why
end

-- Completes a spell started by prepare_only.
function spells.cast_prepared(def, cfg)
  cfg = cfg or {}
  local spec = resolve_spec(def)
  local lifecycle = cfg.cast_lifecycle
  if spells.autocast_mode(spec, { cast = def.cast, before = def.before }) == "auto" then
    -- Prepared by prepare_only with the game casting it: wait for the
    -- outcome (an early one sits in the watch).
    if type(lifecycle) == "function" then lifecycle("pre-cast", def, cfg) end
    local ok, reason = spells.await_autocast(spec, {
      symbiosis = def.symbiosis, after = def.after,
    })
    if type(lifecycle) == "function" then lifecycle("post-cast", def, cfg) end
    return ok, reason
  end
  if prepared_spell_none() then return false, "no spell is prepared" end
  dr.wait_roundtime()
  dr.wait_prep()
  if type(lifecycle) == "function" then lifecycle("pre-cast", def, cfg) end
  local ok, reason = spells.cast_prepared_spell(spec, {
    cast = def.cast, symbiosis = def.symbiosis, before = def.before, after = def.after,
  })
  if type(lifecycle) == "function" then lifecycle("post-cast", def, cfg) end
  return ok, reason
end

-- The hunt's ritual shape: retreat, release invisibility, shield stance,
-- prepare, focus ceremony, retreat, wait out prep, cast, retreat.
-- data: { name/abbrev, mana, symbiosis, prep/prep_type, prep_time, cast,
--         before, after, skip_retreat, tattoo_tm, runestone_name,
--         runestone_tm }. The focus is the Magic page's one Ritual focus.
function spells.ritual(data, cfg)
  cfg = cfg or {}
  local eq = equipment()
  local spec = resolve_spec(data)
  if not data.skip_retreat then eq.retreat(cfg.ignored_npcs) end
  spells.release_invisibility()
  if not data.skip_retreat and dr.combat_arcana and dr.combat_arcana.set_stance then
    dr.combat_arcana.set_stance("shield")
  end
  local prepared = spells.prepare({
    abbrev = data.abbrev or spec.abbrev,
    mana = data.mana or spec.mana,
    before_prep = data.before_prep,
    command = data.prep_type or data.prep or spec.prep or "prepare",
    symbiosis = data.symbiosis,
    runestone_name = data.runestone_name, runestone_tm = data.runestone_tm,
    tattoo_tm = data.tattoo_tm,
    custom_prep = cfg.custom_spell_prep,
  })
  if not prepared then return false end
  local prepare_time = os.time()
  local focus, focus_stored = spells.ritual_focus()
  -- The spell IS prepared here: release it and the mana unconditionally
  -- on an aborted ceremony (Lich's shape).
  local function abort_release()
    spells.release_prepared(true)
    spells.release_mana()
  end
  if focus then
    local found, invoked, restored = spells.focus_ceremony(focus, focus_stored)
    if not found then
      dr.log("[spells] could not acquire ritual focus '" .. focus
             .. "'; aborting the prepared ritual")
      abort_release()
      return false
    end
    if not invoked or not restored then
      dr.log("[spells] ritual focus ceremony failed for '" .. focus
             .. "'; aborting the prepared ritual")
      abort_release()
      return false
    end
  end
  if not data.skip_retreat then eq.retreat(cfg.ignored_npcs) end
  if data.prep_time then
    while os.time() - prepare_time < data.prep_time do dr.wait_ms(1000) end
  else
    dr.wait_prep()
  end
  local ok = spells.cast_prepared_spell(spec, {
    cast = data.cast, symbiosis = data.symbiosis, before = data.before, after = data.after,
  })
  if not ok then return false end
  if not data.skip_retreat then eq.retreat(cfg.ignored_npcs) end
  return true
end

-- Bard SEGUE: true when the segue took (or answered anything but a refusal).
function spells.segue(abbrev, mana)
  local outcome, text = simple_exchange("segue " .. interp(abbrev) .. " " .. interp(mana), SEGUE_ANSWERS)
  if outcome ~= "answered" then return false end
  for _, refusal in ipairs(SEGUE_REFUSED) do
    if dr.match(refusal, text) then return false end
  end
  return true
end

-- Cleanup after an interrupted trainer: finish a prepared cast (drain the
-- cambrinth first), release leftovers, release the active training spell.
function spells.cleanup_training(def, cfg, active_spell_name)
  cfg = cfg or {}
  dr.wait_roundtime()
  if def and not prepared_spell_none() then
    dr.wait_prep()
    spells.drain_cambrinth(def.cambrinth, cfg)
    dr.wait_roundtime()
    local spec = spells.find(def.name) or spells.find(def.abbrev)
    if spec then
      pcall(spells.cast_prepared_spell, spec, { cast = def.cast })
    else
      local cast = dr.command(def.cast or "cast")
      if cast.kind == "failure" then
        error("FATAL: '" .. (def.cast or "cast") .. "' failed: "
              .. tostring((cast.lines or {})[#(cast.lines or {})] or cast.kind), 0)
      end
    end
    dr.wait_roundtime()
  end
  spells.release_spell_and_mana()

  if type(active_spell_name) ~= "string" or active_spell_name == "" then return end
  -- Only a spell the registry marks release_after_training is released
  -- here; the rest stay up (Brachius 2026-09-22: most training spells are
  -- worth keeping, and Heal was being released on every .gka).
  local spec = spells.find(active_spell_name)
  if not (spec and spec.release_after_training) then
    debug("keeping training spell " .. tostring(active_spell_name) .. " up")
    return
  end
  local wanted = string.lower(active_spell_name)
  for name in pairs(spells.active()) do
    if string.lower(name) == wanted then
      debug("releasing active training spell " .. name)
      spells.release(name)
      return
    end
  end
end

---------------------------------------------------------------------------
-- Abilities: Barbarian forms/berserks/meditations, Thief khri.
---------------------------------------------------------------------------

-- Activates a Barbarian ability from the registry. cfg: {
-- sit_to_meditate, meditation_pause_timer (seconds, default 20),
-- retreat (default true: retreat before sitting / when unengaged is
-- required) }. Returns ok, why.
function spells.activate_barb(name, cfg, retries)
  cfg = cfg or {}
  if retries == nil then retries = 3 end
  local ability = spells.ability(name)
  if not ability then
    error("FATAL: '" .. tostring(name) .. "' is not a Barbarian ability in the"
          .. " spell registry (" .. load_registry().path .. "). Add it under"
          .. " abilities: before a script can use it.", 0)
  end
  if spells.active()[ability.name] then return true end
  if retries <= 0 then return false, "kept being refused" end
  local eq = equipment()
  local may_retreat = cfg.retreat ~= false and eq ~= nil
  local function retreat() if may_retreat then eq.retreat() end end
  -- Posture from the status flag, never a blind STAND (junk commands are
  -- defects).
  local function stand()
    if dr.status("IconSTANDING") == "y" then return end
    dr.items.command("stand", { success = "You stand|You are already standing|You rise",
                             failure = "", retry = "" })
  end
  local function sit()
    return dr.items.command("sit", { success = "You sit|You are already|You rise",
                                  failure = "While swimming", retry = "" })
  end
  if ability.kind == "meditation" and cfg.sit_to_meditate then
    retreat()
    sit()
  end
  -- One send, every answer classified here (a plain retry list would
  -- RESEND the command before the posture fix ran).
  local arms = new_arms()
  arms:add("activated", ability.activated)
  arms:add("already", "But you are already")
  arms:add("unengaged", "You must be unengaged")
  arms:add("sitting", "You must be sitting")
  arms:add("standing", "You should stand")
  arms:add_family("failure", { "You have not been trained", "Your inner fire lacks",
                               "find yourself lacking the inner fire", "While swimming" })
  local kind, text = exchange(ability.start, arms)
  if kind == "activated" then
    if ability.kind == "meditation" then
      dr.wait_ms((tonumber(cfg.meditation_pause_timer) or 20) * 1000)
    end
    dr.wait_roundtime()
    stand()
    return true
  elseif kind == "already" then
    -- Authoritative: the ability is on (its expiry watch would otherwise
    -- resend the command every pass).
    stand()
    return true
  elseif kind == "unengaged" then
    retreat()
    return spells.activate_barb(name, cfg, retries - 1)
  elseif kind == "sitting" then
    retreat()
    local sat, sit_text = sit()
    if sat ~= "success" or dr.match("While swimming", tostring(sit_text)) then
      return false, "cannot sit to activate " .. ability.name
    end
    return spells.activate_barb(name, cfg, retries - 1)
  elseif kind == "standing" then
    stand()
    return spells.activate_barb(name, cfg, retries - 1)
  elseif kind == "failure" then
    stand()
    return false, text
  end
  stand()
  return false, kind == "timeout" and ("no answer to '" .. ability.start .. "'") or tostring(text)
end

-- A buff's "Kneel if the khri is refused" (Brachius 2026-10-16): the khri was
-- sent standing and the game said "you lack the skill to begin that khri"
-- (it follows that with "[Sitting, kneeling, or lying down can make
-- starting this khri easier.]"; all 247 of Ratti's refusals that day
-- carried it). Retreat (equipment.retreat sends nothing with no live
-- creature in the room), kneel, send the same khri once, stand. Never
-- under 75% health: Lich's combat skipped kneel khri in that danger.
-- Returns "answered" | "refused_kneeling" | the exchange's failure, text.
local function kneel_and_retry_khri(command, refusal)
  local health = tonumber(dr.vital("health")) or 100
  if health < 75 then
    return "answered", refusal .. " (not kneeling at " .. health .. "% health)"
  end
  local eq = equipment()
  if eq then eq.retreat() end
  local knelt, kneel_text = dr.items.command("kneel", {
    success = "You kneel|You are already kneeling|You rise",
    failure = "While swimming", retry = "" })
  if knelt ~= "success" then
    return "answered", refusal .. " (could not kneel: " .. tostring(kneel_text) .. ")"
  end
  local outcome, text = simple_exchange(command, KHRI_ANSWERS)
  dr.wait_roundtime()
  if dr.status("IconSTANDING") ~= "y" then
    dr.items.command("stand", { success = "You stand|You are already standing|You rise",
                             failure = "", retry = "" })
  end
  if outcome == "answered" and dr.match(KHRI_FAILURE, text) then
    return "refused_kneeling", text
  end
  return outcome, text
end

-- Thief khri: entry is a string like "Khri Focus Sight" or "Delay Hasten".
-- cfg.kneel_if_refused: the buff's "Kneel if the khri is refused". Returns
-- true, or false, reason, refused_kneeling (refused even while kneeling).
function spells.activate_khri(entry, cfg)
  cfg = cfg or {}
  local words = {}
  local rest = trim(entry)
  while rest ~= "" do
    local caps = dr.captures("^(\\S+)(?:\\s+(.*))?$", rest)
    if not caps then break end
    words[#words + 1] = caps[2]
    rest = caps[3] and trim(caps[3]) or ""
  end
  if #words == 0 then return true end
  -- Lich capitalizes each name before the Active Spells check ("Khri
  -- Dampen" in the list, "dampen" in the settings).
  for index, word in ipairs(words) do
    words[index] = string.upper(string.sub(word, 1, 1)) .. string.lower(string.sub(word, 2))
  end
  if string.lower(words[1]) == "khri" then table.remove(words, 1) end
  local delay = words[1] and string.lower(words[1]) == "delay"
  if delay then table.remove(words, 1) end

  -- Fold damage-type words into the khri before them (Adaptation Slice ->
  -- one khri, "Adaptation", argument "slice").
  local khris = {}
  for _, word in ipairs(words) do
    if KHRI_ARGUMENTS[string.lower(word)] and #khris > 0 then
      khris[#khris].argument = string.lower(word)
    else
      khris[#khris + 1] = { name = word }
    end
  end

  local active = spells.active()
  local needed, needed_with_argument = {}, {}
  for _, khri in ipairs(khris) do
    if not active["Khri " .. khri.name] then
      if khri.argument then
        needed_with_argument[#needed_with_argument + 1] = khri
      else
        needed[#needed + 1] = khri.name
      end
    end
  end
  if #needed == 0 and #needed_with_argument == 0 then return true end

  -- One command for the plain stack, one per khri that carries an
  -- argument (the argument must follow ITS khri, so it never rides in
  -- the middle of a stack).
  local commands = {}
  if #needed > 0 then
    commands[#commands + 1] = "Khri " .. (delay and "Delay " or "") .. table.concat(needed, " ")
  end
  for _, khri in ipairs(needed_with_argument) do
    commands[#commands + 1] = "Khri " .. (delay and "Delay " or "") .. khri.name .. " " .. khri.argument
  end
  local failed, refused_kneeling
  for _, command in ipairs(commands) do
    local outcome, text = simple_exchange(command, KHRI_ANSWERS)
    if outcome == "answered" and cfg.kneel_if_refused == true
        and dr.match(KHRI_NEEDS_KNEEL, text) then
      outcome, text = kneel_and_retry_khri(command, text)
      if outcome == "refused_kneeling" then refused_kneeling = true end
    end
    if outcome ~= "answered" and outcome ~= "refused_kneeling" then
      failed = failed or ("'" .. command .. "' answered nothing")
    elseif dr.match(KHRI_FAILURE, text) then
      failed = failed or ("'" .. command .. "': " .. text)
    end
    dr.wait_roundtime()
  end
  if failed then return false, failed, refused_kneeling == true end
  return true
end
