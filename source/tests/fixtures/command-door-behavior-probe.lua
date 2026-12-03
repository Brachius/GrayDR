-- The one send door (lib/05-command-door.lua) against the REAL registry
-- file (data/command-messages.yaml): lookup rules, the answer families,
-- the verdict kinds, the FATAL stops on timeout and on a missing entry,
-- block-read and pattern pass-through. The engine underneath the door is
-- replaced by a stand-in that records what the door asked for.
local commands = dr.commands
assert(type(commands) == "table" and type(commands.find) == "function",
       "the door is not installed")
assert(dr.command ~= commands.native, "dr.command is the door, not the native")

-- 1. Registry and lookup.
local registry = commands.registry()
local count = 0
for _ in pairs(registry.entries) do count = count + 1 end
assert(count >= 90, "registry has " .. count .. " commands")
assert(commands.find("stow left").key == "stow left")
assert(commands.find("stow my sword").key == "stow my", "longest whole-word prefix")
assert(commands.find("put my thread on loom").key == "put my thread on loom")
assert(commands.find("put my sieve in my backpack").key == "put my")
assert(commands.find("swap my sword").key == "swap my")
assert(commands.find("swap").key == "swap")
assert(commands.find("swapper") == nil, "a prefix must end at a word boundary")
assert(commands.find("DUMP JUNK").key == "dump junk", "lookup is case-insensitive")
assert(commands.find("get taffelberries").key == "get",
       "an unverified entry falls through to the shorter key")
assert(commands.find("say Hmm.").key == "say")
assert(commands.find("bob").key == "bob")
assert(commands.find("no such command at all") == nil)
local stow_left = commands.find("stow left")
assert(#stow_left.success == 2 and #stow_left.failure == 1)

-- 2. Fragments: literal, anywhere, whitespace-flexible, case-insensitive
-- once the family prefix is on.
local arms = commands.entry_arms(stow_left)
assert(#arms.patterns == 2 and arms.kinds[1] == "success" and arms.kinds[2] == "failure")
assert(string.sub(arms.patterns[1], 1, 4) == "(?i)")
assert(dr.match(arms.patterns[1], "You put your marble in your firesilk quiver."))
assert(dr.match(arms.patterns[1], "you  come out of hiding."), "double space and case")
assert(dr.match(arms.patterns[2], "Stow what?  Type 'STOW HELP' for details."))
assert(not dr.match(arms.patterns[2], "Stow left?"))

-- 3. The engine stand-in.
local calls = {}
local reply = nil
local roundtime_waits = 0
dr.wait_roundtime = function() roundtime_waits = roundtime_waits + 1 end
commands.native = function(text, patterns, options)
  calls[#calls + 1] = { text = text, patterns = patterns or {}, options = options or {} }
  local answer = reply
  if type(answer) == "function" then answer = answer(text, patterns, options) end
  -- Like the engine: a prompt only ends a wait that asked for prompt completion.
  if type(answer) == "table" and answer.reason == "prompt" and (options or {}).complete_on_prompt ~= true then
    return { reason = "timeout", lines = answer.lines or {} }
  end
  if type(answer) == "string" then
    for index, pattern in ipairs(patterns or {}) do
      if dr.match(pattern, answer) then
        local captured = dr.captures(pattern, answer)
        return { reason = "match", pattern_index = index, text = answer,
                 match = captured and captured[1] or answer, lines = { answer } }
      end
    end
    return { reason = "timeout", lines = { answer } }
  end
  return answer
end
local function last() return calls[#calls] end

-- 4. A registry send: success, failure, confirm.
reply = "You put your marble in your firesilk quiver."
local result = dr.command("stow left")
assert(result.reason == "match" and result.kind == "success", tostring(result.kind))
assert(result.entry == "stow left")
assert(roundtime_waits == 1, "roundtime is waited out before the send")
assert(last().text == "stow left" and #last().patterns == 2)
assert(last().options.complete_on_prompt == false and last().options.scope == "line")
assert(last().options.timeout_ms == 15000)

reply = "Stow what? Type 'STOW HELP' for details."
result = dr.command("stow left")
assert(result.kind == "failure", "a known refusal is recognised, not a stop")

reply = "[Do you really want to clean off the anvil?  Clean it one more time to destroy the contents.]"
result = dr.command("clean anvil")
assert(result.kind == "confirm", tostring(result.kind))

reply = "Roundtime: 3 sec."
assert(dr.command("bob").kind == "success", "the fatigue action answers like Tactics")
reply = "Face what?"
assert(dr.command("bob").kind == "failure")

local ok, err
-- 4b. A silent-capable entry (stop play) may end on the prompt after the
-- send; a known line in the chunk still wins.
reply = { reason = "prompt", lines = {} }
result = dr.command("stop play")
assert(result.kind == "silent", tostring(result.kind))
assert(last().options.complete_on_prompt == true, "silence arms the prompt")
reply = "In the name of love?"
assert(dr.command("stop play").kind == "failure")
reply = { reason = "prompt", lines = {} }
ok, err = pcall(dr.command, "stow left")
assert(not ok, "a prompt never satisfies an entry that is not silent")

-- 4c. The caller's own answers ride on top of the registry's (`also`):
-- `release col` is answered by Cage of Light's wear-off line from the spell
-- library, which the release entry itself never lists (2026-09-29).
reply = "Your barrier of light dims and gently fades away."
ok, err = pcall(dr.command, "release col")
assert(not ok, "the registry alone does not know the barrier line")
local also_ok, also_result = pcall(dr.command, "release col", nil, { also = { success = {
  "Your barrier of light dims and gently fades away" } } })
assert(also_ok, "also send raised: " .. tostring(also_result))
result = also_result
assert(type(result) == "table", "also send returned " .. tostring(result))
assert(result.kind == "success" and result.entry == "release", tostring(result.kind))
reply = "You let your concentration lapse and feel the spell's energies dissipate."
result = dr.command("release col", nil, { also = { success = { "barrier of light dims" } } })
assert(result.kind == "success", "the registry's own lines still count")
-- spells.release wires the wear_off line in by itself.
reply = "Your barrier of light dims and gently fades away."
local release_ok, release_result = pcall(dr.spells.release, "Cage of Light")
assert(release_ok, "spells.release raised: " .. tostring(release_result))
result = release_result
assert(type(result) == "table" and result.kind == "success",
       "spells.release: " .. tostring(type(result) == "table" and result.kind or result))
assert(last().text == "release col", "release_word col from the registry: " .. tostring(last().text))

-- 5. Unrecognised = FATAL, casting-style: the command, the file, the lines.
reply = "Something the registry has never heard."
ok, err = pcall(dr.command, "stow left")
assert(not ok, "an unknown answer must stop")
err = tostring(err)
assert(string.find(err, "FATAL: no answer to 'stow left' within 15 s", 1, true), err)
assert(string.find(err, "`stow left`", 1, true) and string.find(err, "command-messages.yaml", 1, true), err)
assert(string.find(err, "Something the registry has never heard.", 1, true), "the lines seen are shown")
assert(string.find(err, "add it under success: or failure:", 1, true), err)

-- 6. No entry at all = FATAL naming the entry to add; the send still goes
-- out once so the answer is captured for the copy-paste.
reply = "The game answered this somehow."
ok, err = pcall(dr.command, "frobnicate my widget")
assert(not ok)
err = tostring(err)
assert(string.find(err, "has no entry in the command registry", 1, true), err)
assert(string.find(err, "`frobnicate my widget:`", 1, true), err)
assert(string.find(err, "The game answered this somehow.", 1, true), err)
assert(#last().patterns == 0 and last().options.complete_on_prompt == false,
       "a no-entry send waits for nothing but the timeout")

-- 7. The send layer's blocked verdict is a FATAL too.
reply = { reason = "blocked", error = "refused: You are still stunned." }
ok, err = pcall(dr.command, "stow left")
assert(not ok and string.find(tostring(err), "FATAL: 'stow left' refused", 1, true), tostring(err))

-- 8. A block read never closes on a bare prompt: the door arms it on text.
reply = { reason = "prompt", lines = { "You have 4 platinum Kronars." } }
result = dr.command("wealth", {}, { complete_on_prompt = true, timeout_ms = 12000 })
assert(result.reason == "prompt")
assert(last().options.prompt_after == "^.+$" and last().options.complete_on_prompt == true)
assert(last().options.timeout_ms == 12000, "the caller's options pass through")
reply = { reason = "prompt", lines = {} }
dr.command("health", {}, { complete_on_prompt = true, prompt_after = "^Your body feels" })
assert(last().options.prompt_after == "^Your body feels", "a caller's own start line wins")

-- 9. Caller patterns and room completion pass straight through, untouched.
roundtime_waits = 0
reply = "You bob and weave."
result = dr.command("weave", { "(?i)roundtime", "(?i)You bob and weave" },
                    { scope = "line", timeout_ms = 3000, complete_on_prompt = false })
assert(result.reason == "match" and result.pattern_index == 2 and result.kind == nil)
assert(roundtime_waits == 0, "the door adds no wait to a patterned send")
assert(#last().patterns == 2 and last().options.timeout_ms == 3000)
reply = { reason = "room" }
result = dr.command("north", {}, { complete_on_room = true, complete_on_prompt = false })
assert(result.reason == "room" and last().options.complete_on_room == true)

-- 10. The activity door: no patterns = registry, patterns = the caller's.
local support = dr.activity_support
reply = "You put your sieve in your silk backpack."
result = support.command("stow right")
assert(result.kind == "success" and last().text == "stow right")
reply = "You get a suede gem pouch from inside your silk backpack."
result = support.command("get my pouch", { "(?i)You get", "(?i)What were you referring to" })
assert(result.reason == "match" and result.pattern_index == 1 and result.kind == nil)
assert(last().options.case_insensitive == true and last().options.timeout_ms == 15000)

dr.log("command-door-behavior-probe: ok")
