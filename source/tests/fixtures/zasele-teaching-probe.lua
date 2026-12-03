-- Offline probe for lib/71-zasele-teaching.lua (Brachius 2026-10-11): the
-- lighthouse class. Brachius teaches Locksmithing; Ratti and Matza listen.
-- Every game answer is from Brachius's logs of 2026-10-11.

-- Watches: a queue per name, so a probe can feed lines in order.
local queues = {}
dr.watch.add = function(name) queues[name] = {} end
dr.watch.get = function(name)
  local queue = queues[name]
  if not queue or #queue == 0 then return { reason = "pending" } end
  return queue[1]
end
dr.watch.reset = function(name) if queues[name] then table.remove(queues[name], 1) end end
local function line(name, text, capture)
  table.insert(queues[name], { reason = "match", captures = { text, capture } })
end

local saved_vars = {}
dr.vars = {
  get = function(key) return saved_vars[key] end,
  set = function(key, value) saved_vars[key] = value; return true end,
}

local clock = 1000
local function now() return clock end

-- One character's world: who is here, where they stand, what they send.
local function world(me, opts)
  local w = { me = me, here = {}, at_lighthouse = true, commands = {}, notes = {}, answers = opts.answers or {}, logs = {} }
  local function ask(command, patterns)
    w.commands[#w.commands + 1] = command
    local answer = w.answers[command]
    if type(answer) == "function" then answer = answer() end
    assert(answer, me .. " has no answer for: " .. command)
    for index, pattern in ipairs(patterns) do
      if dr.match(pattern, answer) then return index, { reason = "match", text = answer } end
    end
    return nil, { reason = "timeout", lines = { answer } }
  end
  w.class = dr.zasele_teaching.new({
    me = me, teacher = "Brachius", skills = opts.skills or { "Locksmithing" },
    ask = ask,
    player_here = function(name) return w.here[string.lower(name)] == true end,
    at_lighthouse = function() return w.at_lighthouse end,
    send = function(name, text) w.notes[#w.notes + 1] = name .. ": " .. text; return true end,
    log = function(text) w.logs[#w.logs + 1] = text end,
    stop = function(what, result) error(me .. ": " .. what .. " got no known answer: " .. tostring(result and result.lines and result.lines[1]), 0) end,
    now = now,
  })
  return w
end
local function count(list, text)
  local n = 0
  for _, entry in ipairs(list) do if entry == text then n = n + 1 end end
  return n
end

---------------------------------------------------------------------------
-- The teacher.
---------------------------------------------------------------------------
local teach_answer = "You begin to lecture Ratti on the proper use of the Locksmithing skill."
local brachius = world("Brachius", { answers = {
  ["teach Locksmithing to Ratti"] = function() return teach_answer end,
  ["teach Locksmithing to Matza"] = "I could not find who you were referring to.",
} })
assert(brachius.class.i_teach, "Brachius teaches")
assert(brachius.class:note("zasele student Ratti") and brachius.class:note("zasele student Matza"), "student notes are ours")
assert(not brachius.class:note("zasele pouch Alaint"), "a pouch note is not ours")

-- No class, Ratti here: one invite, and not again for 30 s.
brachius.here.ratti = true
brachius.class:tick()
brachius.class:tick()
assert(count(brachius.commands, "teach Locksmithing to Ratti") == 1, "one invite to Ratti: " .. #brachius.commands)
assert(count(brachius.commands, "teach Locksmithing to Matza") == 0, "Matza is not here, no invite")
assert(not brachius.class.open, "an invite is not a class")

-- Ratti listens: the class opens, every student is told.
line("zasele-teach-joined", "Ratti begins to listen to you teach the Locksmithing skill.", "Ratti")
line("zasele-teach-opened", "Your class is currently open.  You may close it to all students by using TEACH CLOSE.")
brachius.class:tick()
assert(brachius.class.open, "class open after the first listener")
assert(count(brachius.notes, "Ratti: zasele class open") == 1 and count(brachius.notes, "Matza: zasele class open") == 1,
       "both students told once: " .. table.concat(brachius.notes, " | "))

-- Open class: no more invites, and a student walking in is told again.
brachius.here.matza = true
clock = clock + 60
brachius.class:tick()
assert(#brachius.commands == 1, "no invite while the class is open")
line("zasele-teach-arrived", "Matza just arrived.", "Matza")
brachius.class:tick()
assert(count(brachius.notes, "Matza: zasele class open") == 2, "the arrival is told the class is open")
line("zasele-teach-arrived", "Lelly just arrived.", "Lelly")
brachius.class:tick()
assert(count(brachius.notes, "Lelly: zasele class open") == 0, "a stranger is not a student")

-- The game ends the class: everyone is told, and with both students still
-- here the invites go out again in the same tick.
line("zasele-teach-stopped", "All of your students have left, so you stop teaching.")
brachius.class:tick()
-- (Twice: the first "closed" answered his announcement at the start.)
assert(not brachius.class.open and count(brachius.notes, "Ratti: zasele class closed") == 2, "closed and told")
assert(count(brachius.commands, "teach Locksmithing to Ratti") == 2 and count(brachius.commands, "teach Locksmithing to Matza") == 1,
       "both present students invited again: " .. table.concat(brachius.commands, " | "))
brachius.class:tick()
assert(#brachius.commands == 3, "and not again within 30 s")

-- "already listening" skips that student and moves no flag.
clock = clock + 60
teach_answer = "Ratti is already listening to you.  He needs to STOP LISTENING before you can teach him."
brachius.class:tick()
assert(not brachius.class.open, "already listening is not a class")
local asked = count(brachius.commands, "teach Locksmithing to Ratti")
clock = clock + 60
brachius.class:tick()
assert(count(brachius.commands, "teach Locksmithing to Ratti") == asked, "and that student is left alone")

-- Not at the lighthouse: no invites.
line("zasele-teach-stopped", "You stop teaching.")
brachius.class:tick()
brachius.at_lighthouse = false
clock = clock + 60
local before = #brachius.commands
brachius.class:tick()
assert(#brachius.commands == before, "no invites away from the lighthouse")

---------------------------------------------------------------------------
-- A student.
---------------------------------------------------------------------------
local listen_answer = "You begin to listen to Brachius teach the Locksmithing skill."
local ratti = world("Ratti", { answers = { ["listen to Brachius"] = function() return listen_answer end } })
assert(not ratti.class.i_teach, "Ratti listens")
ratti.here.brachius = true

-- Nothing known: no listen. An open note: listen once.
ratti.class:tick()
assert(#ratti.commands == 0, "no listen without an invite or an open class")
assert(ratti.class:note("zasele class open"))
ratti.class:tick()
ratti.class:tick()
assert(count(ratti.commands, "listen to Brachius") == 1 and ratti.class.listening, "one listen on the open note")

-- Back at the lighthouse after a trip: listen again; "already listening" is fine.
ratti.class:arrived()
assert(count(ratti.notes, "Brachius: zasele student Ratti") == 1, "the student tells the teacher on arrival")
listen_answer = "You are already listening to someone.  You may wish to STOP LISTENING."
ratti.class:tick()
assert(count(ratti.commands, "listen to Brachius") == 2 and ratti.class.listening, "already listening counts as in")

-- Closed note: wait. An invite line: listen; a stale class says so.
assert(ratti.class:note("zasele class closed"))
ratti.class:tick()
assert(#ratti.commands == 2, "nothing after a closed note")
line("zasele-teach-invite", "Brachius begins to lecture you on the proper usage of the Locksmithing skill.")
listen_answer = "Brachius isn't teaching a class."
ratti.class:tick()
assert(#ratti.commands == 3 and not ratti.class.open and not ratti.class.listening, "a stale class is not open")
ratti.class:tick()
assert(#ratti.commands == 3, "the invite was used up")

-- Teacher not in the room, or not at the lighthouse: no listen.
assert(ratti.class:note("zasele class open"))
ratti.here.brachius = false
ratti.class:tick()
assert(#ratti.commands == 3, "no listen when the teacher is not here")
ratti.here.brachius = true
ratti.at_lighthouse = false
ratti.class:tick()
assert(#ratti.commands == 3, "no listen away from the lighthouse")
ratti.at_lighthouse = true
listen_answer = "I could not find who you were referring to."
ratti.class:tick()
assert(#ratti.commands == 4 and not ratti.class.listening, "a vanished teacher is not a stop")

-- "Brachius stops teaching." drops everything.
assert(ratti.class:note("zasele class open"))
listen_answer = "You begin to listen to Brachius teach the Locksmithing skill."
ratti.class:tick()
assert(ratti.class.listening)
line("zasele-teach-stops", "Brachius stops teaching.")
ratti.class:tick()
assert(not ratti.class.listening and not ratti.class.open, "stops teaching ends it")

-- The incident of 2026-11-06, 11:34: the class ends and the next invite lands
-- less than a second later, both inside one crafting roundtime, so the
-- student reads them at the same tick. The invite stands.
line("zasele-teach-stops", "Brachius stops teaching.")
line("zasele-teach-invite", "Brachius begins to lecture you on the proper usage of the Evasion skill.")
local listens = count(ratti.commands, "listen to Brachius")
ratti.class:tick()
assert(count(ratti.commands, "listen to Brachius") == listens + 1 and ratti.class.listening,
       "the invite after a stop in the same roundtime gets its listen")

-- The teacher's side of it, 40 s later: the re-invite finds the first one
-- still out, and that is not a stop. Once the game drops it, invites resume.
saved_vars = {}
local offered_answer = "You begin to lecture Ratti on the proper use of the Evasion skill."
local offering = world("Brachius", { skills = { "Evasion" }, answers = {
  ["teach Evasion to Ratti"] = function() return offered_answer end,
} })
offering.class:note("zasele student Ratti")
offering.here.ratti = true
offering.class:tick()
clock = clock + 40
offered_answer = "You have already offered to teach Ratti something."
offering.class:tick()
assert(count(offering.commands, "teach Evasion to Ratti") == 2 and not offering.class.open, "already offered is no class")
offering.class:tick()
assert(count(offering.commands, "teach Evasion to Ratti") == 2, "and not asked again within 30 s")
clock = clock + 40
offered_answer = "You begin to lecture Ratti on the proper use of the Evasion skill."
offering.class:tick()
assert(count(offering.commands, "teach Evasion to Ratti") == 3, "the next invite goes out")

---------------------------------------------------------------------------
-- The class flag (Brachius 2026-11-06): the incident of 15:06. The class ended
-- with Brachius out on an errand, Braxa was left marked as listening, and
-- "already listening" raised a false yes. Alaint opened the class 2 s later.
---------------------------------------------------------------------------
saved_vars = {}
local out_on_errand = world("Brachius", { skills = { "Evasion" }, answers = {
  ["teach Evasion to Braxa"] = "Braxa is already listening to you.  He needs to STOP LISTENING before you can teach him.",
  ["teach Evasion to Alaint"] = "You begin to lecture Alaint on the proper use of the Evasion skill.",
} })
out_on_errand.class:note("zasele student Braxa")
out_on_errand.class:note("zasele student Alaint")
out_on_errand.here.braxa = true
out_on_errand.here.alaint = true
out_on_errand.at_lighthouse = false
line("zasele-teach-joined", "Braxa begins to listen to you teach the Evasion skill.", "Braxa")
out_on_errand.class:tick()
assert(out_on_errand.class.open, "a class to end")

-- The news on the road: the students hear it now, and no game command goes out.
line("zasele-teach-stopped", "All of your students have left, so you stop teaching.")
local sent_before = #out_on_errand.commands
out_on_errand.class:news()
assert(not out_on_errand.class.open and #out_on_errand.commands == sent_before, "closed from the road, nothing sent")
assert(count(out_on_errand.notes, "Braxa: zasele class closed") == 2, "Braxa told on the road")

-- Back at the lighthouse: Alaint is invited, Braxa's answer raises no flag.
out_on_errand.at_lighthouse = true
clock = clock + 60
out_on_errand.class:tick()
assert(count(out_on_errand.commands, "teach Evasion to Alaint") == 1, "Alaint invited, whichever came first")
assert(count(out_on_errand.commands, "teach Evasion to Braxa") == 1, "Braxa asked once")
assert(not out_on_errand.class.open, "no class yet")
assert(count(out_on_errand.notes, "Braxa: zasele class open") == 1, "only the yes from the class that ended")

-- Alaint takes the invite: the game says the class is open, and the yes goes out.
line("zasele-teach-joined", "Alaint begins to listen to you teach the Evasion skill.", "Alaint")
line("zasele-teach-opened", "Your class is currently open.  You may close it to all students by using TEACH CLOSE.")
out_on_errand.class:tick()
assert(out_on_errand.class.open, "now it is open")
assert(count(out_on_errand.notes, "Braxa: zasele class open") == 2, "and Braxa hears it now")
assert(saved_vars.zasele_teach_last == "Evasion", "this class counts as this skill's turn")

-- Braxa's side: no flag, no listen. A yes, then the normal join.
local braxa_answer = "You begin to listen to Brachius teach the Evasion skill."
local braxa = world("Braxa", { answers = { ["listen to Brachius"] = function() return braxa_answer end } })
braxa.here.brachius = true
braxa.class:tick()
assert(#braxa.commands == 0, "no flag, no listen")
braxa.class:note("zasele class open")
braxa.class:tick()
assert(#braxa.commands == 1 and braxa.class.listening, "the yes gets the normal join")

-- A yes gone stale: the game's "anymore" line drops it, Zasele carries on, and
-- no second listen goes out until the next yes.
braxa.class:note("zasele class closed")
braxa.class:note("zasele class open")
braxa_answer = "Brachius isn't teaching you anymore."
braxa.class:tick()
braxa.class:tick()
assert(#braxa.commands == 2 and not braxa.class.open and not braxa.class.listening, "a stale yes is dropped")

-- A class ending and the next class's yes in one roundtime: the line is read
-- first (news, then notes), so the yes stands.
line("zasele-teach-stops", "Brachius stops teaching.")
braxa_answer = "You begin to listen to Brachius teach the Evasion skill."
braxa.class:news()
braxa.class:note("zasele class open")
braxa.class:act()
assert(#braxa.commands == 3 and braxa.class.listening, "the yes after a stop in one roundtime gets its listen")

-- A student announcing itself is told the flag, whichever way it stands.
local told = world("Brachius", { skills = { "Evasion" }, answers = {} })
told.class:note("zasele student Tirax")
assert(count(told.notes, "Tirax: zasele class closed") == 1, "told no")
told.class.open = true
told.class:note("zasele student Tirax")
assert(count(told.notes, "Tirax: zasele class open") == 1, "told yes")

-- No teacher configured: nothing happens at all.
local nobody = dr.zasele_teaching.new({ me = "Ratti", teacher = "", skill = "Locksmithing",
  ask = function() error("must not send") end, player_here = function() return true end,
  at_lighthouse = function() return true end, send = function() error("must not send") end })
nobody:tick()
nobody:arrived()
assert(not nobody:note("zasele class open"), "disabled: notes are not ours")

---------------------------------------------------------------------------
-- Several skills (Brachius 2026-11-05): each class the next one, round and round.
---------------------------------------------------------------------------
local function teacher(skills, listening)
  local answers = {}
  for _, skill in ipairs(skills) do
    answers["teach " .. skill .. " to Ratti"] = listening and "Ratti is already listening to you."
      or ("You begin to lecture Ratti on the proper use of the " .. skill .. " skill.")
  end
  local w = world("Brachius", { skills = skills, answers = answers })
  w.class:note("zasele student Ratti")
  w.here.ratti = true
  return w
end
local function close_class(w)
  line("zasele-teach-stopped", "All of your students have left, so you stop teaching.")
  w.class:tick()
  assert(not w.class.open, "the class ends")
end
local function one_class(w, skill)
  clock = clock + 60
  w.class:tick()
  assert(w.commands[#w.commands] == "teach " .. skill .. " to Ratti",
         "this class is " .. skill .. ", sent: " .. tostring(w.commands[#w.commands]))
  line("zasele-teach-joined", "Ratti begins to listen to you teach the skill.", "Ratti")
  w.class:tick()
  assert(w.class.open, "the class opens")
  close_class(w)
end

-- Two skills, and only his one starts it: the first is the first class.
saved_vars = {}
local two = teacher({ "Locksmithing", "Evasion" })
one_class(two, "Locksmithing")
one_class(two, "Evasion")
one_class(two, "Locksmithing")
-- Three go round the same way.
saved_vars = {}
local three = teacher({ "Locksmithing", "Evasion", "Athletics" })
for _, skill in ipairs({ "Locksmithing", "Evasion", "Athletics", "Locksmithing" }) do one_class(three, skill) end
-- One skill stays that skill.
saved_vars = {}
local one = teacher({ "Locksmithing" })
one_class(one, "Locksmithing")
one_class(one, "Locksmithing")
-- An invite nobody took is not a class: the same skill next time.
saved_vars = {}
local untaken = teacher({ "Locksmithing", "Evasion" })
untaken.class:tick()
clock = clock + 60
untaken.class:tick()
assert(untaken.commands[2] == "teach Locksmithing to Ratti", "still Locksmithing: " .. tostring(untaken.commands[2]))
-- The turn survives a restart between classes.
saved_vars = {}
local before = teacher({ "Locksmithing", "Evasion" })
one_class(before, "Locksmithing")
local after = teacher({ "Locksmithing", "Evasion" })
one_class(after, "Evasion")
-- A restart during a class: Evasion is running, the script finds it, and the
-- skill after Evasion is still the next class.
saved_vars = { zasele_teach_last = "Evasion" }
local found = teacher({ "Locksmithing", "Evasion" }, true)
clock = clock + 60
found.class:tick()
assert(not found.class.open and saved_vars.zasele_teach_last == "Evasion", "the running class changes nothing")
close_class(found)
assert(found.class.skill == "Locksmithing", "Locksmithing is still next: " .. tostring(found.class.skill))
-- A skill taken off the list starts it again.
saved_vars = { zasele_teach_last = "Evasion" }
local shorter = teacher({ "Locksmithing", "Athletics" })
one_class(shorter, "Locksmithing")
-- A student's list means nothing to the class: he just listens.
saved_vars = {}
local student = world("Ratti", { skills = { "Evasion" }, answers = {} })
assert(student.class.enabled and not student.class.i_teach, "a student is enabled by the teacher's name")

dr.log("zasele-teaching-probe: ok")
