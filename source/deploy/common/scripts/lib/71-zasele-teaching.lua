-- dr.zasele_teaching -- the class at the lighthouse (Brachius 2026-10-11).
--
-- One character teaches (Events page, Zasele: "Teacher"), everyone else
-- running the Zasele loop listens. The skills taught are a list in the
-- settings ("Skills taught"); they need not be what anyone is training. Each
-- new class teaches the next one, then back to the first (Brachius 2026-11-05).
-- The teacher's saved vars name the skill of the last class, which is how the
-- turn survives a restart; a skill no longer listed starts the list again.
--
-- How a class starts when none is open: the teacher, at the lighthouse,
-- invites every student standing there (TEACH <skill> TO <name>, no
-- roundtime). A student answers an invite with LISTEN TO <teacher>; the
-- first listener opens the class ("Your class is currently open") and from
-- then on nobody needs an invite.
--
-- The class flag (Brachius 2026-11-06): the teacher owns it, and only what the
-- game says moves it. Yes on "Your class is currently open" or "X begins to
-- listen to you teach"; no on "All of your students have left, so you stop
-- teaching" or "You stop teaching". It reaches every student's running script
-- as the note "zasele class open" or "zasele class closed", and a student
-- announcing itself is told the flag at once. "X is already listening to you"
-- moves nothing: the game says that about a student left over from a class
-- that has ended (Braxa 2026-11-06), so it only means skip that student.
-- A student listens on its own invite or a yes flag, nothing else. A yes that
-- turns out stale ("isn't teaching a class", "isn't teaching you anymore") is
-- dropped and crafting carries on.
--
-- news() reads the game's lines and sends no game command, so the caller can
-- run it anywhere (on the road too). Call it BEFORE reading notes: a class
-- ending and the next class's yes note can land in one roundtime, and the
-- line is the older of the two.
--
-- Every answer below is from Brachius's logs of 2026-10-11:
--   teach:   "You begin to lecture X on the proper use of the Y skill."
--            "X is already listening to you.  He needs to STOP LISTENING..."
--            "I could not find who you were referring to."
--            "You have already offered to teach X something." (2026-11-06)
--   listen:  "You begin to listen to X teach the Y skill."
--            "You are already listening to someone.  You may wish to STOP LISTENING."
--            "X isn't teaching a class."
--            "X isn't teaching you anymore." (2026-11-06)
--            "I could not find who you were referring to."
--   teacher sees: "X begins to listen to you teach the Y skill."
--                 "Your class is currently open."
--                 "All of your students have left, so you stop teaching."
--                 "You stop teaching."
--   student sees: "X begins to lecture you on the proper usage of the Y skill."
--                 "X stops teaching."
--
-- The module sends nothing on its own: `ask` is the caller's command door
-- (support.command with patterns), run only at the caller's own gaps, so
-- the one-sender rule holds.

dr.zasele_teaching = dr.zasele_teaching or {}

local INVITE_AGAIN_SECONDS = 30
local LAST_SKILL = "zasele_teach_last"

local function lower(s) return string.lower(tostring(s or "")) end

local function take(name)
  local result = dr.watch.get(name)
  if type(result) ~= "table" or result.reason ~= "match" then return nil end
  dr.watch.reset(name)
  return result
end

local function captured(result)
  return tostring(result and result.captures and result.captures[2] or "")
end

local function skill_list(given)
  if type(given) ~= "table" then given = { given } end
  local skills = {}
  for _, skill in ipairs(given) do
    if dr.match("\\S", tostring(skill)) then skills[#skills + 1] = tostring(skill) end
  end
  return skills
end

-- The skill after `skill` on the list, or the first when it is not listed.
local function skill_after(skills, skill)
  for index, listed in ipairs(skills) do
    if lower(listed) == lower(skill) then return skills[index % #skills + 1] end
  end
  return skills[1]
end

-- deps: me, teacher, skills (list), ask(command, patterns) -> index, result;
--       player_here(name), at_lighthouse(), send(name, text) -> bool,
--       log(text), stop(what, result), now() -> seconds.
function dr.zasele_teaching.new(deps)
  local self = {
    me = tostring(deps.me or ""), teacher = tostring(deps.teacher or ""),
    skills = skill_list(deps.skills or deps.skill),
    ask = deps.ask, player_here = deps.player_here, at_lighthouse = deps.at_lighthouse,
    send = deps.send, log = deps.log or function() end, stop = deps.stop,
    now = deps.now or os.time,
    open = false, listening = false, invited = false,
    students = {}, members = {}, invited_at = {},
    lectured = false, adopted = false,
  }
  self.enabled = self.teacher ~= "" and #self.skills > 0
  self.i_teach = self.enabled and lower(self.me) == lower(self.teacher)
  if not self.enabled then return setmetatable(self, { __index = dr.zasele_teaching }) end
  local t = self.teacher
  if self.i_teach then
    self.skill = skill_after(self.skills, dr.vars.get(LAST_SKILL))
    dr.watch.add("zasele-teach-joined", { { pattern = "^(\\S+) begins to listen to you teach" } })
    dr.watch.add("zasele-teach-opened", { { pattern = "^Your class is currently open" } })
    dr.watch.add("zasele-teach-stopped", { { pattern = "All of your students have left, so you stop teaching|^You stop teaching" } })
    dr.watch.add("zasele-teach-arrived", { { pattern = "^(\\S+) just arrived" } })
  else
    dr.watch.add("zasele-teach-invite", { { pattern = "^" .. t .. " begins to lecture you" } })
    dr.watch.add("zasele-teach-stops", { { pattern = "^" .. t .. " stops teaching" } })
  end
  return setmetatable(self, { __index = dr.zasele_teaching })
end

-- A note from another character's Zasele script. True when it was one of
-- ours (the caller routes the rest).
function dr.zasele_teaching:note(text)
  text = tostring(text or "")
  if not self.enabled then return false end
  if text == "zasele class open" then
    self.open = true
    return true
  elseif text == "zasele class closed" then
    self.open = false
    self.listening = false
    return true
  end
  local caps = dr.captures("^zasele student (\\S+)", text)
  if caps then
    self.students[lower(caps[2])] = caps[2]
    -- A student announcing itself is told the flag, so no script guesses.
    if self.i_teach then
      self.send(caps[2], self.open and "zasele class open" or "zasele class closed")
    end
    return true
  end
  return false
end

-- The caller has just walked to the lighthouse.
function dr.zasele_teaching:arrived()
  if not self.enabled or self.i_teach then return end
  -- Whatever was true before the walk is not true now; a class still
  -- running answers the listen with "already listening".
  self.listening = false
  self.invited = false
  self.send(self.teacher, "zasele student " .. self.me)
end

function dr.zasele_teaching:tell_students(text)
  for _, name in pairs(self.students) do self.send(name, text) end
end

function dr.zasele_teaching:class_opened()
  if self.open then return end
  self.open = true
  if self.adopted then
    self.log("class open: one still running from before the restart")
  else
    dr.vars.set(LAST_SKILL, self.skill)
    self.log("class open: teaching " .. self.skill)
  end
  self:tell_students("zasele class open")
end

function dr.zasele_teaching:class_closed()
  self.open = false
  self.members = {}
  -- A class found running after a restart was not this skill's turn: this
  -- skill is still next.
  if not self.adopted then self.skill = skill_after(self.skills, self.skill) end
  self.adopted = false
  self.lectured = false
  self.saw_close = true
  self.log("class closed")
  self:tell_students("zasele class closed")
end

function dr.zasele_teaching:teacher_news()
  local joined = take("zasele-teach-joined")
  if joined then
    self.members[lower(captured(joined))] = true
    self:class_opened()
  end
  if take("zasele-teach-opened") then self:class_opened() end
  if take("zasele-teach-stopped") then self:class_closed() end
  local arrived = take("zasele-teach-arrived")
  if arrived and self.open then
    local name = self.students[lower(captured(arrived))]
    if name then self.send(name, "zasele class open") end
  end
end

function dr.zasele_teaching:teacher_act()
  if self.open or not self.at_lighthouse() then return end
  for key, name in pairs(self.students) do
    if self.player_here(name) and not self.members[key]
        and self.now() - (self.invited_at[key] or 0) >= INVITE_AGAIN_SECONDS then
      local index, result = self.ask("teach " .. self.skill .. " to " .. name, {
        "(?i)^You begin to lecture",
        "(?i)is already listening to you",
        "(?i)I could not find who you were referring to",
        -- The last invite is still out (Brachius 2026-11-06): nothing to do,
        -- the student has it, and the game drops it on its own.
        "(?i)You have already offered to teach",
      })
      self.invited_at[key] = self.now()
      if index == 1 then
        self.lectured = true
        self.log("invited " .. name .. " to " .. self.skill)
      elseif index == 2 then
        -- Skip this student; the flag does not move. Listening with no invite
        -- from this run and no close seen: the class is an old one, so its
        -- skill is not this turn's.
        self.members[key] = true
        if not self.lectured and not self.saw_close then self.adopted = true end
      elseif index == nil then
        self.stop("teach " .. self.skill .. " to " .. name, result)
      end
    end
  end
end

function dr.zasele_teaching:student_news()
  -- Stops first: a class ending and the next invite can land in one roundtime
  -- (Brachius 2026-11-06, "stops teaching" then the invite under a second
  -- apart), and the invite is the newer line. The teacher only invites with
  -- no class running, so an invite never comes before a stop in that gap.
  if take("zasele-teach-stops") then
    self.open = false
    self.listening = false
    self.invited = false
  end
  if take("zasele-teach-invite") then self.invited = true end
end

function dr.zasele_teaching:student_act()
  if self.listening or not (self.invited or self.open) then return end
  if not self.at_lighthouse() or not self.player_here(self.teacher) then return end
  local index, result = self.ask("listen to " .. self.teacher, {
    "(?i)^You begin to listen to",
    "(?i)You are already listening to someone",
    "(?i)isn't teaching a class|isn't teaching you anymore",
    "(?i)I could not find who you were referring to",
  })
  self.invited = false
  if index == 1 or index == 2 then
    self.listening = true
    self.log("listening to " .. self.teacher)
  elseif index == 3 then
    self.open = false
  elseif index == nil then
    self.stop("listen to " .. self.teacher, result)
  end
end

-- Reads the game's class lines. Sends no game command.
function dr.zasele_teaching:news()
  if not self.enabled then return end
  if self.i_teach then self:teacher_news() else self:student_news() end
end

-- The commands the class needs now: invites or a listen. Only at the
-- caller's gaps between its own commands.
function dr.zasele_teaching:act()
  if not self.enabled then return end
  if self.i_teach then self:teacher_act() else self:student_act() end
end

function dr.zasele_teaching:tick()
  self:news()
  self:act()
end
