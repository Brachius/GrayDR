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
-- .handofftest kinds (Brachius 2026-09-20): the words on the command line, the
-- notice text that carries them to Jang, and the way back.
local handoff = dr.handoff
assert(type(handoff.parse_kinds) == "function", "parse_kinds is not exported")

-- No words, or all three, means every kind (nil).
assert(handoff.parse_kinds({}) == nil, "no words = every kind")
assert(handoff.parse_kinds(nil) == nil)
assert(handoff.parse_kinds({ "pouches", "scrolls", "boxes" }) == nil,
       "all three words = every kind")
assert(handoff.parse_kinds({ "boxes", "Scrolls", "POUCHES" }) == nil,
       "case and order do not matter")

-- One or two words limit the pass.
local one = handoff.parse_kinds({ "Pouches" })
assert(one and one.pouches == true and one.scrolls == nil and one.boxes == nil)
local two = handoff.parse_kinds({ "scrolls", "boxes", "scrolls" })
assert(two and two.scrolls == true and two.boxes == true and two.pouches == nil,
       "a repeated word counts once")

-- A typo is a FATAL, never "everything".
local ok, err = pcall(handoff.parse_kinds, { "pouch" })
assert(not ok and string.find(tostring(err), "FATAL", 1, true)
       and string.find(tostring(err), "pouch", 1, true),
       "unexpected error: " .. tostring(err))

-- The notice text and the way back.
assert(handoff.kinds_notice(nil) == "handoff start",
       "every kind = the plain start notice")
assert(handoff.kinds_notice(two) == "handoff start kinds=scrolls,boxes",
       "kinds ride in the notice in a fixed order: " .. handoff.kinds_notice(two))
assert(handoff.kinds_notice(one) == "handoff start kinds=pouches")
local back = handoff.notice_kinds("handoff start kinds=scrolls,boxes")
assert(back and back.scrolls == true and back.boxes == true and back.pouches == nil)
assert(handoff.notice_kinds("handoff start kinds=pouches,scrolls,boxes") == nil,
       "all three in a notice = every kind")
assert(handoff.notice_kinds("handoff ready") == false,
       "a non-kinds notice is not a kinds notice")
assert(handoff.notice_kinds("handoff start") == false)
assert(handoff.kinds_text(nil) == "pouches, scrolls, boxes")
assert(handoff.kinds_text(two) == "scrolls, boxes")

-- The public test entries exist on the library.
assert(type(handoff.run_test) == "function")
assert(type(handoff.run_receiver_now) == "function")

-- Boxes before handoff (Brachius 2026-10-06): jewelry and keepsake boxes in
-- the full pouch container count together; five of any mix call a
-- handoff even with no full pouch. Four do not.
do
  local values = {
    handoff_pouch_threshold = 1, handoff_box_threshold = 5,
    full_pouch_container = "backpack", gem_pouch_adjective = "blue",
    ["activities.pick_box_pouch_adjective"] = "canvas",
  }
  local saved = { character = dr.character, config = dr.config.get,
                  send = dr.workflow.send, command = dr.command, state = dr.state }
  dr.character = function() return "Alaint" end
  dr.state = function() return { room = { number = "111" } } end
  dr.config.get = function(key)
    if values[key] == nil then return nil, "unknown_setting" end
    return values[key]
  end
  local notices = {}
  dr.workflow.send = function(target, text)
    notices[#notices + 1] = target .. ":" .. text
    return { reason = "sent", sent = true }
  end
  local boxes_line = "You rummage through a backpack and see a small anli jewelry box, "
    .. "a small haon keepsake box, a small teak jewelry box, a small lacewood keepsake box."
  dr.command = function(text)
    if text == "rummage /C pouch in my backpack" then
      return { reason = "prompt", lines = { "There is nothing like that." } }
    elseif text == "rummage /C box in my backpack" then
      return { reason = "prompt", lines = { boxes_line } }
    end
    return { reason = "prompt", lines = {} }
  end
  assert(handoff.check_threshold_after_completed_hunt("test") == false,
         "four boxes and no pouch called a handoff")
  assert(#notices == 0)
  boxes_line = boxes_line .. " You also see a small silverwillow keepsake box."
  assert(handoff.check_threshold_after_completed_hunt("test") == true,
         "five boxes did not call a handoff")
  assert(notices[1] == "Jang:handoff start", tostring(notices[1]))
  assert(handoff.pending())
  dr.character, dr.config.get = saved.character, saved.config
  dr.workflow.send, dr.command, dr.state = saved.send, saved.command, saved.state
end

dr.log("handoff-kinds-probe: ok")
