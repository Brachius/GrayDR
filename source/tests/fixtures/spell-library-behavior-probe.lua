-- The casting library (lib/45-spells.lua) against the REAL registry file
-- (data/spell-messages.yaml): registry lookups, the positive cast verdict,
-- the failure / retry / hard-stop arms, the prepare classification, and
-- the ability registry. dr.command is replaced by a stand-in that answers
-- scripted lines and matches them against the caller's patterns in
-- arrival order, exactly as the engine does.
local spells = dr.spells

-- 1. Registry.
local registry = spells.registry()
local count = 0
for _ in pairs(registry.by_lower) do count = count + 1 end
assert(count >= 76, "registry has " .. count .. " spells")
-- Level 2 (2026-09-29): a script holds only the spells it asked for.
local held = 0
for _ in pairs(registry.spells) do held = held + 1 end
assert(held == 0, "no spell is held before one is asked for: " .. held)
assert(spells.ability("Avalanche"), "abilities load on demand")
local abilities = 0
for _ in pairs(registry.abilities) do abilities = abilities + 1 end
assert(abilities >= 37, "registry has " .. abilities .. " abilities")

local ec = spells.lookup("Eillie's Cry")
assert(ec.abbrev == "ECRY" and ec.skill == "Augmentation" and ec.guild == "Bard")
assert(spells.find("ecry") == ec, "abbreviation lookup is case-insensitive")
assert(spells.find("eillie's cry") == ec, "name lookup is case-insensitive")
assert(spells.canonical_name("ecry") == "Eillie's Cry")
assert(#ec.success == 1 and #ec.refresh == 1)
local regen = spells.lookup("Regenerate")
assert(regen.cyclic == true and regen.refresh[1] == regen.success[1],
       "refresh: same copies the success lines")
assert(spells.lookup("Stun Foe").targeted == true)
assert(spells.lookup("Manifest Force").targeted == false)
assert(spells.lookup("Bloodthorns").ritual == true)
assert(spells.info("Not A Spell").abbrev == nil, "info() is empty for unknowns")
local unknown_ok, unknown_error = pcall(spells.lookup, "Not A Spell")
assert(not unknown_ok and string.find(tostring(unknown_error), "not in the spell registry", 1, true),
       tostring(unknown_error))
assert(spells.kind("Avalanche") == "ability" and spells.kind("Heal") == "spell"
       and spells.kind("dampen") == nil)
local row = spells.lich_row("Truffenyi's Rally")
assert(row.abbrev == "TR" and row.cyclic == true and row.recast == -1
       and row.mana_type == "holy" and row.name == "Truffenyi's Rally")

-- 2. Fragment matching: literal, anywhere in the line, whitespace-flexible.
local frag = spells.fragment_pattern("Crackling waves of  light swirl over the surface of the")
assert(dr.match(frag, "Crackling waves of light swirl over the surface of the Kerenhappuch orb!"))
assert(dr.match(frag, "  Crackling   waves of light swirl over the surface of the memory orb!"))
assert(not dr.match(frag, "Crackling waves of light swirl over the top of the orb"))
assert(dr.match(spells.fragment_pattern("It looks like it just might fall over!"),
                "It looks like it just might fall over!"))

-- 3. The dr.command stand-in.
local commands = {}
local answers = {}      -- command prefix -> queue of line lists
local function answer(prefix, lines)
  answers[prefix] = answers[prefix] or {}
  table.insert(answers[prefix], lines)
end
local function lines_for(command)
  for prefix, queue in pairs(answers) do
    if string.sub(command, 1, #prefix) == prefix and #queue > 0 then
      return table.remove(queue, 1)
    end
  end
  return {}
end
dr.command = function(command, patterns, options)
  commands[#commands + 1] = command
  local lines = lines_for(command)
  if type(patterns) ~= "table" or #patterns == 0 then
    return { reason = "prompt", lines = lines }
  end
  for _, line in ipairs(lines) do
    for index, pattern in ipairs(patterns) do
      if dr.match(pattern, line) then
        return { reason = "match", pattern_index = index, match = line, lines = lines }
      end
    end
  end
  return { reason = "timeout", lines = lines }
end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.wait_prep = function() end
dr.prepared_spell = function() return "None" end
-- AUTOCAST (2026-09-24): a plain cast is never sent; the library waits for
-- the outcome. The stand-in answers that wait with the lines queued for
-- "cast", matched in arrival order like the engine.
dr.wait_regex = function(patterns, options)
  for _, line in ipairs(lines_for("cast")) do
    for index, pattern in ipairs(patterns) do
      if dr.match(pattern, line) then
        return { reason = "match", pattern_index = index, match = line, text = line }
      end
    end
  end
  return { reason = "timeout" }
end
dr.watch = { add = function() return true end, get = function() return nil end,
             remove = function() return true end, reset = function() return true end,
             set = function() return true end }
dr.skills.get = function() return { rank = 1000, mindstate = 0 } end
local function count_commands(text)
  local n = 0
  for _, command in ipairs(commands) do if command == text then n = n + 1 end end
  return n
end
local function reset()
  commands = {}
  answers = {}
  answer("release spell", { "You aren't preparing a spell." })
  answer("release mana", { "You aren't harnessing any mana." })
  answer("release mana", { "You aren't harnessing any mana." })
  answer("release symbiosis", { "You release the symbiosis." })
end

-- 4. Cast verdicts.
-- Success on the initial line, with the openers before it.
reset()
answer("cast", { "You feel fully prepared to cast your spell.",
                 "You gesture.",
                 "The spell leaves you oddly moved, as though a sublime utterance is within your grasp, yet not easily expressed." })
assert(spells.cast_prepared_spell("Eillie's Cry", {}) == true)
assert(count_commands("release mana") == 0, "a clean cast releases nothing")

-- Success on the refresh line.
reset()
answer("cast", { "You gesture.", "The potential cry within you shifts and longs for expression." })
assert(spells.cast_prepared_spell("ecry", {}) == true)

-- Auto-release then the same success line (Sure Footing).
reset()
answer("cast", { "You feel less steady, and realize that your Sure Footing spell has worn off.",
                 "You feel steadier." })
assert(spells.cast_prepared_spell("Sure Footing", {}) == true)

-- Orb link: the link line is the success for a "touch orb" cast.
reset()
answer("touch", { "You reach up with open palms and cradle the floating rainbow orb, allowing its light to ripple over your entire body.",
                  "You successfully weave the Centering spell into the receptive aura of the orb, and feel the energies seeping down into the magic of its core!" })
assert(spells.cast_prepared_spell("Centering", { cast = "touch orb" }) == true)

-- Backfire: the reason carries the game's sentence; mana and symbiosis released.
reset()
answer("cast", { "You gesture.",
                 "Your cambrinth prism emits a loud *snap* as it discharges all its power to aid your spell.",
                 "Your spell barely backfires." })
local ok, why = spells.cast_prepared_spell("Divine Armor", { symbiosis = true })
assert(ok == false and why == "BACKFIRE: Your spell barely backfires.", tostring(why))
-- Mana harnessing is off by default (Brachius 2026-09-24): no "release mana".
assert(count_commands("release mana") == 0 and count_commands("release symbiosis") == 1,
       "harnessing off: the backfire releases the symbiosis, never mana")
-- With the switch on, the release goes out as before.
local saved_settings_get = dr.settings.get
dr.settings.get = function(id)
  if id == "magic.mana_harnessing" then return true end
  return saved_settings_get(id)
end
reset()
answer("cast", { "You gesture.", "Your spell barely backfires." })
ok, why = spells.cast_prepared_spell("Divine Armor", { symbiosis = true })
assert(ok == false and count_commands("release mana") == 1, "harnessing on: mana released on a backfire")
dr.settings.get = saved_settings_get

-- Target lost applies to targeted spells only.
reset()
answer("cast", { "Your target pattern dissipates because the granite gargoyle is dead, but the main spell remains intact." })
ok, why = spells.cast_prepared_spell("Fire Shards", {})
assert(ok == false and string.find(why, "target lost", 1, true), tostring(why))
reset()
answer("cast", { "There is nothing else to face." })
local buff_ok, buff_error = pcall(spells.cast_prepared_spell, "Manifest Force", {})
assert(not buff_ok and string.find(tostring(buff_error), "no answer", 1, true),
       "a buff has no target arms: " .. tostring(buff_error))

-- Cyclic gap: retried once a second until the success line.
reset()
answer("cast", { "The mental strain of initiating a cyclic spell so recently prevents you from formulating the spell pattern." })
answer("cast", { "Rutilant sparks of light encircle you, bathing you in a warm glow as your body begins to tingle with energy." })
assert(spells.cast_prepared_spell("Regenerate", {}) == true)
assert(count_commands("cast") == 2)

-- Universal failure.
reset()
answer("cast", { "You don't have a spell prepared!" })
ok, why = spells.cast_prepared_spell("Heal", {})
assert(ok == false and why == "cast failed: You don't have a spell prepared!", tostring(why))

-- Should-never-happen lines are a hard stop with the sentence.
for _, line in ipairs({ "You strain, but are too mentally fatigued to cast the spell.",
                        "Currently lacking the skill to complete the pattern, you allow it to fade.",
                        "Something is interfering with the spell." }) do
  reset()
  answer("cast", { line })
  local fatal_ok, fatal_error = pcall(spells.cast_prepared_spell, "Heal", {})
  assert(not fatal_ok and string.find(tostring(fatal_error), "FATAL", 1, true)
         and string.find(tostring(fatal_error), line, 1, true), tostring(fatal_error))
end

-- Silence (no success, no failure) is a hard stop naming the registry.
reset()
answer("cast", { "You gesture." })
local silent_ok, silent_error = pcall(spells.cast_prepared_spell, "Heal", {})
assert(not silent_ok and string.find(tostring(silent_error), "no answer", 1, true)
       and string.find(tostring(silent_error), "spell-messages.yaml", 1, true), tostring(silent_error))

-- A registry spell without a success line cannot be judged: hard stop.
reset()
local none_ok, none_error = pcall(spells.cast_prepared_spell, "Read the Ripples", {})
assert(not none_ok and string.find(tostring(none_error), "no success line", 1, true), tostring(none_error))

-- 5. Prepare classification.
reset()
answer("prepare", { "You trace an angular sigil in the air, shaping the pattern of the Heal spell." })
local prepared, text = spells.prepare({ abbrev = "heal", mana = 15 })
assert(prepared == true and commands[#commands] == "prepare heal 15")
reset()
answer("target", { "Your desire to prepare this offensive spell suddenly slips away." })
answer("target", { "You begin to weave mana lines into a target pattern around a granite gargoyle." })
prepared = spells.prepare({ abbrev = "fs", mana = 5, command = "target" })
assert(prepared == true and count_commands("target fs 5") == 2, "the slip-away answer is retried")
reset()
answer("prepare", { "Something in the area interferes with your spell preparations." })
prepared, text = spells.prepare({ abbrev = "heal", mana = 15 })
assert(prepared == false and string.find(text, "prepare refused", 1, true), tostring(text))
reset()
answer("prepare", { "You have no idea how to cast that spell." })
local prep_ok, prep_error = pcall(spells.prepare, { abbrev = "aewo", mana = 5 })
assert(not prep_ok and string.find(tostring(prep_error), "cannot cast 'aewo'", 1, true), tostring(prep_error))
reset()
local silent_prep_ok, silent_prep_error = pcall(spells.prepare, { abbrev = "heal", mana = 15 })
assert(not silent_prep_ok and string.find(tostring(silent_prep_error), "no answer", 1, true),
       tostring(silent_prep_error))
reset()
answer("prepare", { "You are already preparing a spell." })
assert(spells.prepare({ abbrev = "heal", mana = 15 }) == true)

-- 6. Whole pipeline: prepare, cambrinth, then the game casts (AUTOCAST);
--    the abbreviation and mana come from the registry when the definition
--    gives none. No cast is sent.
reset()
answer("prepare", { "You trace an angular sigil in the air, shaping the pattern of the Heal spell." })
answer("charge my", { "The cambrinth prism absorbs all of the energy." })
answer("charge my", { "The cambrinth prism absorbs all of the energy." })
answer("invoke my", { "You reach for its center and invoke the cambrinth prism." })
answer("cast", { "A wave of feverish heat settles into your flesh, the momentary surge of discomfort subsiding slowly into a warm feeling of heightened sensation." })
ok, why = spells.cast({ name = "Heal", cambrinth = { 20, 20 } },
                      { cambrinth = "cambrinth prism", cambrinth_cap = 108,
                        cambrinth_invoke_exact_amount = true })
assert(ok == true, tostring(why))
assert(count_commands("prepare heal 15") == 1 and count_commands("charge my cambrinth prism 20") == 2
       and count_commands("invoke my cambrinth prism 40") == 1 and count_commands("cast") == 0,
       "autocast: no cast sent: " .. table.concat(commands, " | "))

-- 7. Abilities: the registry, not a guild flag, routes an activation.
local command_calls = {}
local items_command = dr.items.command
dr.items.command = function(command, verbs)
  command_calls[#command_calls + 1] = command
  return "success", "You stand back up."
end
dr.active_spells = function() return {} end
reset()
answer("berserk", { "The rage of the avalanche replenishes your energy!" })
assert(spells.activate_barb("Avalanche", {}) == true)
assert(count_commands("berserk avalanche") == 1)
-- "But you are already ..." is authoritative: on, sent once.
reset()
answer("berserk", { "But you are already enraged!" })
assert(spells.activate_barb("Tornado", {}) == true)
assert(count_commands("berserk tornado") == 1)
local ability_ok, ability_error = pcall(spells.activate_barb, "Heal", {})
assert(not ability_ok and string.find(tostring(ability_error), "not a Barbarian ability", 1, true),
       tostring(ability_error))
dr.items.command = items_command

-- 8. Khri: a damage type is the ARGUMENT of the khri before it, sent as
--    its own command after the plain stack; bare Adaptation is a failure.
local saved_active = spells.active
spells.active = function() return {} end
reset()
answer("Khri Focus Sight", { "Centering your mind, you focus your sight." })
answer("Khri Adaptation slice", { "You carefully relax your mind through your expert training, allowing you to adapt your body to survive against slice damage." })
assert(spells.activate_khri("Khri Focus Adaptation Slice Sight", {}) == true)
assert(count_commands("Khri Focus Sight") == 1 and count_commands("Khri Adaptation slice") == 1
       and count_commands("Khri Slice") == 0, "the damage type never becomes a khri name")
reset()
answer("Khri Adaptation", { "You must specify a damage type of PUNCTURE, SLICE, IMPACT, FIRE, COLD, or ELECTRIC to start this Khri." })
local khri_ok, khri_why = spells.activate_khri("Adaptation", {})
assert(khri_ok == false and string.find(tostring(khri_why), "must specify a damage type", 1, true), tostring(khri_why))
-- Already active: nothing is sent, argument or not.
spells.active = function() return { ["Khri Adaptation"] = true } end
reset()
assert(spells.activate_khri("Khri Adaptation Slice", {}) == true and #commands == 0)
spells.active = saved_active

-- 9. AUTOCAST (Brachius 2026-09-24): AUTOCAST is on by hand on every character,
--    so a plain cast is never sent; the library waits for the outcome line.
--    A cast with an argument still goes out by hand (Brachius sets those spells
--    to never himself). Nothing here sends an autocast command.
local saved_wait_regex, saved_watch = dr.wait_regex, dr.watch
local saved_prep_remaining, saved_roundtime = dr.prep_remaining, dr.roundtime
local watch_result = nil
dr.watch = { add = function() return true end, get = function() return watch_result end,
             remove = function() return true end, reset = function() return true end,
             set = function() return true end }
dr.prep_remaining = function() return 3000 end
dr.roundtime = function() return 0 end
local ecry_spec = spells.lookup("Eillie's Cry")
local ecry_success = "The spell leaves you oddly moved, as though a sublime utterance is within your grasp, yet not easily expressed."
local waited_options = nil
local function wait_regex_answering(line)
  return function(patterns, options)
    waited_options = options
    for index, pattern in ipairs(patterns) do
      if dr.match(pattern, line) then
        return { reason = "match", pattern_index = index, text = line, match = line }
      end
    end
    return { reason = "timeout" }
  end
end

-- (a) A plain cast fires by itself: nothing sent, judged by the success line,
--     and the wait has no timer (Brachius 2026-10-06: the list is trusted).
reset()
assert(spells.autocast_mode(ecry_spec, { cast = "cast" }) == "auto", "a plain cast is auto")
dr.wait_regex = wait_regex_answering(ecry_success)
assert(spells.await_autocast(ecry_spec, {}) == true, "the success line is the verdict")
assert(count_commands("cast") == 0 and #commands == 0, "no cast and nothing else sent: " .. table.concat(commands, " | "))
assert(waited_options.timeout_ms == nil and waited_options.complete_on_prompt == true,
       "no timer; the wait wakes on each prompt: " .. tostring(waited_options.timeout_ms))

-- (b) The outcome landed early (during the charges): the watch has it. A
--     backfire reads like a sent cast's and releases mana.
reset()
local arms = spells.cast_arms_for(ecry_spec)
local backfire_index = nil
for index, pattern in ipairs(arms.patterns) do
  if dr.match(pattern, "Your spell barely backfires.") then backfire_index = index; break end
end
assert(backfire_index, "the backfire arm exists")
watch_result = { reason = "match", pattern_index = backfire_index, text = "Your spell barely backfires." }
dr.wait_regex = function() error("the watch already had the line; no wait should start") end
local auto_ok, auto_why = spells.await_autocast(ecry_spec, { symbiosis = true })
assert(auto_ok == false and auto_why == "BACKFIRE: Your spell barely backfires.", tostring(auto_why))
assert(count_commands("release mana") == 0 and count_commands("release symbiosis") == 1, "backfire cleanup as for a sent cast (harnessing off: no release mana)")
watch_result = nil

-- (c) Tirax 2026-10-06: Sanyu Lyba stayed prepared through a 19 s lag and
--     the old 18.7 s ceiling stopped the trainer ("did not autocast"); the
--     cast landed 3 s later. Now prompts may come and go with the spell
--     still prepared; the wait goes on until the line, and nothing is sent.
reset()
local saved_prepared = dr.prepared_spell
local sl_spec = spells.lookup("Sanyu Lyba")
local sl_slot = "Sanyu Lyba"
dr.prepared_spell = function() return sl_slot end
local prompts = 0
dr.wait_regex = function(patterns, options)
  assert(options.timeout_ms == nil, "no timer on the autocast wait")
  prompts = prompts + 1
  if prompts < 6 then return { reason = "prompt" } end
  sl_slot = "None"
  local line = "You reestablish your link to a bright-eyed watchsoul."
  for index, pattern in ipairs(patterns) do
    if dr.match(pattern, line) then return { reason = "match", pattern_index = index, text = line } end
  end
  return { reason = "prompt" }
end
assert(spells.await_autocast(sl_spec, {}) == true, "the late refresh line is the verdict")
assert(prompts == 6 and #commands == 0, "waited through the lag, sent nothing: " .. table.concat(commands, " | "))

-- (c2) The lag delivers the prepare's answer and the cast in ONE burst: the
--      watch starts after them, so the lines since the prepare's answer are
--      judged. The previous cast's trailing line, before the answer, is not.
local prep_line = "You begin chanting a mantra to invoke the Sanyu Lyba spell."
local saved_history = dr.history
dr.history = function() return { lines = {
  "You reestablish your link to a bright-eyed watchsoul.",
  prep_line,
  "You feel fully prepared to cast your spell.",
  "Familiar streams of magic blend with the weave of your Sanyu Lyba spell and you feel your reflex increase.",
  "You reestablish your link to a bright-eyed watchsoul.",
} } end
sl_slot = "None"
spells.autocast_watch_start(sl_spec, prep_line)
dr.wait_regex = function() error("the burst already held the outcome; no wait should start") end
assert(spells.await_autocast(sl_spec, {}) == true, "the outcome from the burst is the verdict")
dr.history = function() return { lines = {
  "You reestablish your link to a bright-eyed watchsoul.",
  prep_line,
} } end
sl_slot = "Sanyu Lyba"
prompts = 0
local early_waits = 0
dr.wait_regex = function(patterns)
  early_waits = early_waits + 1
  sl_slot = "None"
  local line = "You reestablish your link to a bright-eyed watchsoul."
  for index, pattern in ipairs(patterns) do
    if dr.match(pattern, line) then return { reason = "match", pattern_index = index, text = line } end
  end
end
spells.autocast_watch_start(sl_spec, prep_line)
assert(spells.await_autocast(sl_spec, {}) == true and early_waits == 1,
       "the previous cast's line before the prepare's answer is not taken; the wait runs")
dr.history = saved_history

-- (c3) The slot emptied (the game cast) and the next prompt brought no known
--      line: a new wording, a loud stop naming where to add it.
reset()
sl_slot = "None"
dr.wait_regex = function() return { reason = "prompt" } end
local new_ok, new_error = pcall(spells.await_autocast, sl_spec, {})
assert(not new_ok and string.find(tostring(new_error), "neither a success line", 1, true)
       and string.find(tostring(new_error), "by the next prompt", 1, true), tostring(new_error))
assert(count_commands("cast") == 0, "no cast is ever sent by hand: " .. table.concat(commands, " | "))
dr.prepared_spell = saved_prepared

-- (d) A cast with an argument, before-actions, or autocast: false in the
--     registry: manual, and nothing is sent to decide it.
reset()
assert(spells.autocast_mode(spells.lookup("Osrel Meraud"), { cast = "cast my orb" }) == "manual" and #commands == 0)
assert(spells.autocast_mode(ecry_spec, { cast = "cast", before = { { message = "kneel" } } }) == "manual" and #commands == 0)
local flagged = {}
for key, value in pairs(ecry_spec) do flagged[key] = value end
flagged.autocast = false
assert(spells.autocast_mode(flagged, { cast = "cast" }) == "manual" and #commands == 0, "autocast: false is manual, nothing sent")

-- (e) The hold before a combat send while a spell is in flight: nothing
--     while the prep counts; once it is done, the roundtime is waited out and
--     the send waits for the prepared slot to empty (the game casts at the
--     end of the roundtime), capped at two seconds.
local slot = "Swarm"
local prep_left = 4000
dr.prepared_spell = function() return slot end
dr.prep_remaining = function() return prep_left end
local rt_waits, polls = 0, 0
dr.wait_roundtime = function() rt_waits = rt_waits + 1 end
dr.wait_ms = function() polls = polls + 1; if polls == 3 then slot = "None" end end
assert(spells.hold_for_autocast() == false and rt_waits == 0, "no spell pending: no hold")
spells.set_autocast_pending(true)
assert(spells.hold_for_autocast() == false and rt_waits == 0, "prep still counting: send freely")
-- The last stretch of the prep is a cast moment: wait it out, then hold.
prep_left = 500
assert(spells.hold_for_autocast() == true and rt_waits == 1 and polls == 3, "prep nearly done: waited out, roundtime out, then held until the slot emptied")
assert(spells.autocast_pending() == false, "the slot emptied: nothing pending any more")
slot = "Swarm"; polls = 0; rt_waits = 0
spells.set_autocast_pending(true)
prep_left = 0
assert(spells.hold_for_autocast() == true and rt_waits == 1 and polls == 3, "prep done: roundtime out, then held until the slot emptied")
assert(spells.autocast_pending() == false, "the slot emptied: nothing pending any more")
slot = "Swarm"; polls = 0
spells.set_autocast_pending(true)
dr.wait_ms = function() polls = polls + 1 end
assert(spells.hold_for_autocast() == true and polls == 20, "the hold is capped at 20 polls")
spells.set_autocast_pending(false)
dr.prepared_spell = function() return "None" end
dr.wait_ms = function() end
dr.wait_roundtime = function() end

-- (f) The outcome watch is armed right AFTER the prepare is answered, never
--     before it (Alaint/Braxa/Jang 2026-09-25: a watch armed before the
--     prepare swallowed the previous cast's trailing line as this cast's
--     outcome, the trainer released the still-prepared spell at roundtime
--     end and the game's queued cast fired the fresh prepare). A refused
--     prepare arms nothing.
reset()
local watch_added_after = nil
dr.watch.add = function() watch_added_after = commands[#commands]; return true end
answer("prepare", { "You trace an angular sigil in the air, shaping the pattern of the Heal spell." })
answer("charge my", { "The cambrinth prism absorbs all of the energy." })
answer("charge my", { "The cambrinth prism absorbs all of the energy." })
answer("invoke my", { "You reach for its center and invoke the cambrinth prism." })
dr.wait_regex = wait_regex_answering("A wave of feverish heat settles into your flesh, the momentary surge of discomfort subsiding slowly into a warm feeling of heightened sensation.")
local order_ok, order_why = spells.cast({ name = "Heal", cambrinth = { 20, 20 } },
  { cambrinth = "cambrinth prism", cambrinth_cap = 108, cambrinth_invoke_exact_amount = true })
assert(order_ok == true, tostring(order_why))
assert(watch_added_after == "prepare heal 15",
       "the watch is armed once the prepare is answered, not before: " .. tostring(watch_added_after))
reset()
watch_added_after = nil
answer("prepare", { "You seem to have forgotten this spell." })
spells.cast({ name = "Heal" }, {})
assert(watch_added_after == nil, "a refused prepare arms no watch")
dr.watch.add = function() return true end

-- (g) A registry line longer than the engine's watch pattern limit (256
--     bytes) is cut to its leading words; the cut pattern still matches the
--     game's line (Sanyu Lyba, Tirax 2026-09-25).
local sl_line = spells.lookup("Sanyu Lyba").success[1]
assert(#sl_line > 256, "the Sanyu Lyba summon line is the long case: " .. #sl_line)
local sl_pattern = spells.fragment_pattern(sl_line)
assert(#sl_pattern <= 240, "cut under the cap: " .. #sl_pattern)
assert(string.sub(sl_pattern, -3) ~= "\\s+" and string.sub(sl_pattern, -1) ~= "\\",
       "the cut ends on a whole word: " .. sl_pattern)
local sl_game = "A sheet of lustrous silver liquid snaps into being vertically in front of you, its pristine surface"
  .. " animated with placid ripples and bubbles.  You take a single step through it, guiding the beckoned entity"
  .. " beyond the planar boundary with you.  As the silvery sheet is dragged along with the incomer, it wraps and"
  .. " defines the vaguely humanoid form of a bright-eyed watchsoul."   -- Tirax 2026-09-25, double-spaced as the game sends it
assert(dr.match(sl_pattern, sl_game), "the cut pattern matches the double-spaced game line")
assert(not dr.match(sl_pattern, "You reestablish your link to a bright-eyed watchsoul."))

-- (h) A watch that cannot start is a loud stop, never "the wait alone judges".
dr.watch.add = function() error("dr.watch pattern must contain at most 256 UTF-8 bytes") end
local watch_ok, watch_error = pcall(spells.autocast_watch_start, ecry_spec)
assert(not watch_ok and string.find(tostring(watch_error), "FATAL: the outcome watch for 'Eillie's Cry' could not start", 1, true)
       and string.find(tostring(watch_error), "256 UTF-8 bytes", 1, true), tostring(watch_error))

dr.wait_regex, dr.watch = saved_wait_regex, saved_watch
dr.prep_remaining, dr.roundtime = saved_prep_remaining, saved_roundtime

dr.log("spell-library-behavior-probe: ok")
