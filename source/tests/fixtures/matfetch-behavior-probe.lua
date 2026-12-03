-- Offline replay of matfetch (activities/matfetch.lua, Brachius 2026-12-01).
-- A model of the register, two hands (the newest thing picked up is "my X",
-- the older "my second X"), the duffel bag, the backpack, the floor, the
-- crucible and the ingot cutter. Every game line here is one deed-sort's
-- probe already uses (Brachius's, Alaint's and Dehaka's pastes).
assert(dr.activities.exists("matfetch"), "matfetch activity is not registered")
local support = dr.activity_support
local real_log = dr.log
local logged = {}
dr.log = function(text) logged[#logged + 1] = tostring(text) end
dr.wait_ms = function() end
dr.wait_roundtime = function() end
dr.send = function() end
dr.character = function() return "Brachius" end
dr.settings.get = function(id)
  if id == "crafting.crafting_container" then return "backpack" end
  return nil, "unknown_setting"
end
dr.crafting.belt = function() return nil end
dr.crafting.bag = function() return "backpack" end
local real_commands_read = dr.commands.read
local real_run = dr.activities.run

local PURE = "This ingot is certified pure by the MAMAS Company."
local KIND = { cloth = "Fabric", leather = "Skin", wood = "Lumber", metal = "Metal" }

-- setup.pages = { [page] = { material=, noun=, family=, size=, fresh=, mix=, note= } }
-- setup.held = items in hand at the start; setup.cut_second = the cut piece
-- is "my second ingot" (false: it is "my ingot"); setup.bad_cut = the cutter
-- answers counts that do not add up; setup.excess_feet = the scissors drop
-- the excess at your feet.
local function model(setup, argv)
  local m = { pages = {}, held = {}, duffel = {}, backpack = {}, feet = {}, crucible = {}, sent = {}, open = nil,
              melts = 0, cut_at = nil, mark = nil }
  for page, deed in pairs(setup.pages or {}) do
    local copy = {}
    for k, v in pairs(deed) do copy[k] = v end
    copy.note = copy.note or ""
    m.pages[page] = copy
  end
  for _, item in ipairs(setup.held or {}) do m.held[#m.held + 1] = item end
  local function deed_text(d)
    if d.family == "metal" then return "a deed for a " .. d.material .. " " .. d.noun end
    return "a deed for some " .. d.material .. " " .. d.noun
  end
  local function card(d)
    local lines = { "A" .. string.sub(deed_text(d), 2) .. " reads:" }
    if d.family == "metal" then
      lines[#lines + 1] = "       Volume:       " .. d.size
      if d.mix then lines[#lines + 1] = "The metal appears to be composed of: " .. d.mix .. "." else lines[#lines + 1] = PURE end
    else
      lines[#lines + 1] = "        Yards:       " .. d.size
    end
    if d.fresh then
      lines[#lines + 1] = "You think it will still take another " .. d.fresh .. " roisaen before the item is ready for reclaiming in any Society Hall."
    else
      lines[#lines + 1] = "You think the item is ready for reclaiming in any Society Hall by now."
    end
    if d.note ~= "" then lines[#lines + 1] = d.note end
    return lines
  end
  local function contents()
    local lines = { "Stored Deeds:", "   Page -- [Type]       Deed" }
    for page = 1, 80 do
      local d = m.pages[page]
      if d then
        lines[#lines + 1] = string.format("%7d -- [%s]     %s%s", page, KIND[d.family], deed_text(d),
                                          d.note ~= "" and (" (" .. d.note .. ")") or "")
      end
    end
    return lines
  end
  local function holding(noun)
    for _, item in ipairs(m.held) do if item.noun == noun then return item end end
    return nil
  end
  -- "my X" is the newest X picked up, "my second X" the older one.
  local function find(noun, second)
    local seen = 0
    for i = #m.held, 1, -1 do
      if m.held[i].noun == noun then
        seen = seen + 1
        if (second and seen == 2) or (not second and seen == 1) then return m.held[i], i end
      end
    end
    return nil
  end
  local function take(item)
    for i, held in ipairs(m.held) do if held == item then table.remove(m.held, i); return end end
  end
  local function give(item)
    if #m.held >= 2 then error("both hands are full: " .. tostring(m.held[1].noun) .. " and " .. tostring(m.held[2].noun), 0) end
    m.held[#m.held + 1] = item
  end
  local function name_of(item)
    if item.family == "metal" then return "a " .. item.material .. " " .. item.noun end
    return "some " .. item.material .. " " .. item.noun
  end
  local function reference(text)
    local caps = dr.captures("^my (second )?(\\S+)$", text)
    if not caps then return nil end
    return find(caps[3], caps[2] ~= nil and caps[2] ~= "")
  end
  local TOOLS = { packet = true, quill = true, scissors = true }
  local function answer(command)
    if command == "get my register from my backpack" then
      if holding("register") then return "You are already holding that." end
      give({ noun = "register" })
      return "You get a snakeskin deed register from inside your backpack."
    end
    if command == "put my register in my backpack" then take(holding("register")); return "You put your register in your backpack." end
    local tool = dr.captures("^get my (\\S+) from my backpack$", command)
    if tool and TOOLS[tool[2]] then give({ noun = tool[2] }); return "You get a " .. tool[2] .. " from inside your backpack." end
    local stowed = dr.captures("^put my (\\S+) in my backpack$", command)
    if stowed and TOOLS[stowed[2]] then take(holding(stowed[2])); return "You put your " .. stowed[2] .. " in your backpack." end
    if command == "turn my register to contents" then
      assert(holding("register"), "turned the register without holding it")
      m.open = nil
      return "You flip your deed register to the contents page."
    end
    local turned = dr.captures("^turn my register to page (\\d+)$", command)
    if turned then
      assert(holding("register"), "turned the register without holding it")
      m.open = tonumber(turned[2])
      return "You flip your deed register to page " .. turned[2] .. "."
    end
    if command == "pull my register" then
      local d = m.pages[m.open]
      if not d then return "There is nothing on that page." end
      m.pages[m.open] = nil
      m.pulled = m.pulled or {}
      m.pulled[#m.pulled + 1] = m.open
      give({ noun = "deed", deed = d })
      return "You remove " .. deed_text(d) .. " from your deed register."
    end
    if command == "put my deed in my register" then
      assert(holding("register"), "filed a deed without the register")
      local item = holding("deed")
      assert(item, "no deed in hand to file")
      take(item)
      for page = 1, 80 do
        if not m.pages[page] then m.pages[page] = item.deed; m.filed = page; break end
      end
      return "You place your deed inside a snakeskin deed register embossed with a crafting Human."
    end
    local written = dr.captures("^write (.+)$", command)
    if written then
      assert(holding("quill"), "wrote without the quill")
      m.pages[m.open].note = written[2] .. " --Brachius"
      return "You write \"" .. written[2] .. "\" on page " .. m.open .. " of your deed register with your seagull quill."
    end
    if command == "tap my deed" then
      local item = holding("deed")
      assert(item, "tapped with no deed in hand")
      local d = item.deed
      if setup.not_hall then return "This deed is redeemable only in one of the Crafting Society Halls." end
      if d.fresh then return "The worker explains that item won't be available in the Society's depot for another " .. d.fresh .. " roisaen." end
      take(item)
      m.tapped = m.tapped or {}
      m.tapped[#m.tapped + 1] = d.size
      local piece = { noun = d.noun, family = d.family, material = d.material, size = setup.short_tap and (d.size - 1) or d.size }
      if d.noun == "ingot" or setup.tap_to_feet then
        m.feet[#m.feet + 1] = piece
        return "The workers carefully load it onto a sled and drag it over in front of you.  The " .. d.noun .. " rests safely at your feet."
      end
      give(piece)
      return "An attendant arrives, takes your deed and hands it over.  You pick up the " .. d.noun .. "."
    end
    local floor = dr.captures("^get (\\S+)$", command)
    if floor then
      for i, item in ipairs(m.feet) do
        if item.noun == floor[2] then give(table.remove(m.feet, i)); return "You pick up the " .. floor[2] .. " lying at your feet." end
      end
      return "What were you referring to?"
    end
    local counted = dr.captures("^count (my (?:second )?\\S+)$", command)
    if counted then
      local item = reference(counted[2])
      if not item then return "I could not find what you were referring to." end
      local size = item.size
      if setup.bad_cut and item.cut then size = item.size + 1 end
      if item.family == "metal" then return "About " .. size .. " volumes of material make up the " .. item.material .. " " .. item.noun .. "." end
      return "You count out " .. size .. " yards of material there."
    end
    local to_duffel = dr.captures("^put (my (?:second )?\\S+) in my duffel bag$", command)
    if to_duffel then
      local item = reference(to_duffel[2])
      assert(item and item.family, "put away: not a material in hand: " .. command)
      take(item)
      m.duffel[#m.duffel + 1] = item
      return "You put your " .. item.noun .. " in your duffel bag."
    end
    local from_duffel = dr.captures("^get (\\S+) (\\S+) from my duffel bag$", command)
    if from_duffel then
      for i, item in ipairs(m.duffel) do
        if item.noun == from_duffel[3] and string.find(item.material, from_duffel[2], 1, true) then
          give(table.remove(m.duffel, i))
          return "You get " .. name_of(item) .. " from inside your duffel bag."
        end
      end
      return "What were you referring to?"
    end
    local from_pack = dr.captures("^get (\\S+) (\\S+) from my backpack$", command)
    if from_pack then
      for i, item in ipairs(m.backpack) do
        if item.noun == from_pack[3] then give(table.remove(m.backpack, i)); return "You get " .. name_of(item) .. " from inside your backpack." end
      end
      return "What were you referring to?"
    end
    local mark = dr.captures("^mark my (\\S+) at (\\d+)$", command)
    if mark then
      local item = find(mark[2], false)
      assert(item, "mark: nothing in hand")
      m.mark = { item = item, at = tonumber(mark[3]) }
      return "You count out " .. mark[3] .. " yards of the cloth and mark it for cutting."
    end
    local cut = dr.captures("^cut my (\\S+) with my scissors$", command)
    if cut then
      assert(holding("scissors"), "cut without scissors")
      local item = m.mark.item
      local excess = { noun = item.noun, family = item.family, material = item.material, size = item.size - m.mark.at }
      item.size = m.mark.at
      m.cuts = (m.cuts or 0) + 1
      if setup.excess_feet then
        m.feet[#m.feet + 1] = excess
        return "You carefully cut off " .. m.mark.at .. " pieces from " .. name_of(item) .. " and place the excess at your feet."
      end
      m.backpack[#m.backpack + 1] = excess
      return "You carefully cut off " .. m.mark.at .. " pieces from " .. name_of(item) .. " and place the excess in your backpack."
    end
    if command == "combine" then
      assert(#m.held == 2 and m.held[1].noun == m.held[2].noun and m.held[1].material == m.held[2].material, "combine without two like piles")
      local total = m.held[1].size + m.held[2].size
      assert(total <= 400, "combine over the max")
      m.held[1].size = total
      table.remove(m.held, 2)
      m.combines = (m.combines or 0) + 1
      return "You combine the two piles together."
    end
    local pushed = dr.captures("^push my (\\S+) with my packet$", command)
    if pushed then
      assert(holding("packet"), "push without the packet")
      local item = find(pushed[2], false)
      assert(item and item.family, "push: no " .. pushed[2] .. " in hand")
      assert(not find(pushed[2], true), "push with two " .. pushed[2] .. " in hand")
      take(item)
      give({ noun = "deed", deed = { family = item.family, material = item.material, noun = item.noun, size = item.size, fresh = 9, note = "" } })
      m.deeded = m.deeded or {}
      m.deeded[#m.deeded + 1] = item.size
      return "You push the " .. pushed[2] .. " to the side and tear off a claim notice from your packet.  After affixing the form securely to the " .. pushed[2] .. ", you record it on a deed for your records."
    end
    local dial = dr.captures("^turn cutter to (\\d+)$", command)
    if dial then m.cut_at = tonumber(dial[2]); return "You dial the device to " .. dial[2] .. " and ready it for cutting." end
    if command == "push my ingot with cutter" then
      local item, index = find("ingot", false)
      assert(item and not find("ingot", true) and m.cut_at and m.cut_at < item.size, "a cut that cannot be made")
      local piece = { noun = "ingot", family = "metal", material = item.material, size = m.cut_at, cut = true }
      local rest = { noun = "ingot", family = "metal", material = item.material, size = item.size - m.cut_at, cut = true }
      table.remove(m.held, index)
      -- Which one is "second" is the game's business (Brachius: never assume).
      if setup.cut_second then m.held[#m.held + 1] = piece; m.held[#m.held + 1] = rest
      else m.held[#m.held + 1] = rest; m.held[#m.held + 1] = piece end
      m.cutter = (m.cutter or 0) + 1
      return "The ingot cutter cuts the ingot into two pieces."
    end
    local into = dr.captures("^put (my (?:second )?\\S+) in crucible$", command)
    if into then
      local item = reference(into[2])
      assert(item and item.family == "metal", "into the crucible: no metal in hand")
      take(item)
      m.crucible[#m.crucible + 1] = item
      return "You put your " .. item.noun .. " in the crucible."
    end
    error("the matfetch model has no answer for: " .. command, 0)
  end
  local saved = { support.command, dr.command, dr.commands.read, dr.activities.run, dr.hands }
  dr.hands = function()
    local function hand(item)
      if not item then return { empty = true } end
      return { empty = false, noun = item.noun, text = item.family and name_of(item) or ("a " .. item.noun) }
    end
    return { right = hand(m.held[1]), left = hand(m.held[2]) }
  end
  support.command = function(command, patterns)
    m.sent[#m.sent + 1] = command
    local text = answer(command)
    for index, pattern in ipairs(patterns or {}) do
      if dr.match(pattern, text) then
        return { reason = "match", pattern_index = index, match = text, text = text, captures = dr.captures(pattern, text), lines = { text } }
      end
    end
    return { reason = "timeout", lines = { text } }
  end
  dr.command = function(command, _, options)
    m.sent[#m.sent + 1] = command
    assert(command == "read my register", "only the register is read: " .. command)
    assert(holding("register"), "read the register without holding it")
    if not (options and options.prompt_after) then return { reason = "prompt", lines = { ">" } } end
    if m.open then
      local d = m.pages[m.open]
      if not d then return { reason = "prompt", lines = { "That page is blank." } } end
      return { reason = "prompt", lines = card(d) }
    end
    return { reason = "prompt", lines = contents() }
  end
  dr.commands.read = function(command, start, options)
    if command == "read my register" then return real_commands_read(command, start, options) end
    m.sent[#m.sent + 1] = command
    assert(command == "look in crucible", "matfetch looks only in the crucible: " .. command)
    if setup.no_crucible then return { ok = false, lines = { "I could not find what you were referring to." } } end
    if #m.crucible == 0 then return { ok = true, lines = { "There is nothing in there." } } end
    local names = {}
    for _, item in ipairs(m.crucible) do names[#names + 1] = name_of(item) end
    local line = names[#names]
    if #names > 1 then line = table.concat(names, ", ", 1, #names - 1) .. " and " .. line end
    return { ok = true, lines = { "In the crucible you see " .. line .. "." } }
  end
  dr.activities.run = function(name, options)
    if name ~= "smelt" then return real_run(name, options) end
    assert(#m.held == 0, "smelt started with full hands")
    local total = 0
    for _, item in ipairs(m.crucible) do total = total + item.size end
    m.melts = m.melts + 1
    m.melted = m.melted or {}
    m.melted[#m.melted + 1] = total
    m.held[1] = { noun = "ingot", family = "metal", material = m.crucible[1].material, size = total }
    m.crucible = {}
    return { ok = true, status = "complete" }
  end
  logged = {}
  local ran, outcome = pcall(real_run, "matfetch", { argv = argv })
  support.command, dr.command, dr.commands.read, dr.activities.run, dr.hands = saved[1], saved[2], saved[3], saved[4], saved[5]
  m.ran, m.outcome = ran, outcome
  m.why = tostring(type(outcome) == "table" and outcome.error or outcome)
  m.ok = ran and type(outcome) == "table" and outcome.ok == true
  return m
end
local function sent(m, command)
  local n = 0
  for _, c in ipairs(m.sent) do if c == command then n = n + 1 end end
  return n
end
local function index_of(m, command)
  for i, c in ipairs(m.sent) do if c == command then return i end end
  return nil
end
local function hide(size, extra)
  local d = { family = "leather", material = "mammoth-hide", noun = "leather", size = size }
  for k, v in pairs(extra or {}) do d[k] = v end
  return d
end
local function plat(size, noun, extra)
  local d = { family = "metal", material = "platinum", noun = noun or "ingot", size = size }
  for k, v in pairs(extra or {}) do d[k] = v end
  return d
end
local function only_held(m)
  assert(#m.held == 1, "one thing in hand at the end, not " .. #m.held)
  return m.held[1]
end
local function empty_everywhere(m)
  assert(#m.duffel == 0, "nothing left in the duffel bag")
  assert(#m.backpack == 0, "nothing left in the backpack")
  assert(#m.feet == 0, "nothing left at your feet")
  assert(#m.crucible == 0, "nothing left in the crucible")
end

-- Brachius's example: a 10 and a 100 yard deed, 20 asked for. The 10 is tapped
-- first and waits in the duffel bag; the 100 is cut to 10; the piles are
-- combined; the 90 goes back on a deed noted 90/100.
local m = model({ pages = { [3] = hide(100), [7] = hide(10), [9] = { family = "leather", material = "punka", noun = "leather", size = 40 } } },
                { "20", "mammoth-hide" })
assert(m.ok, m.why)
local pile = only_held(m)
assert(pile.material == "mammoth-hide" and pile.size == 20, "20 yards in hand: " .. tostring(pile.size))
empty_everywhere(m)
assert(m.pulled[1] == 7 and m.pulled[2] == 3 and #m.pulled == 2, "the smallest deed pulled first")
assert(index_of(m, "put my leather in my duffel bag") < index_of(m, "mark my leather at 10"), "the 10 waits in the duffel bag before the cut")
assert(sent(m, "mark my leather at 10") == 1 and sent(m, "combine") == 1, "the 100 cut to 10, then combined")
assert(m.pages[3] == nil or m.pages[3].size == 90, "page 3 was pulled")
local leftover = m.pages[m.filed]
assert(leftover and leftover.size == 90 and leftover.note == "90/100 --Brachius", "the 90 noted on its page: " .. tostring(leftover and leftover.note))
assert(m.pages[9] and m.pages[9].size == 40, "the punka is never touched")
assert(m.outcome.leftover == 90 and m.outcome.leftover_page == m.filed, "the result names the leftover page")

-- Exactly enough: no cut, no leftover deed.
m = model({ pages = { [1] = hide(10), [2] = hide(10) } }, { "20", "mammoth-hide" })
assert(m.ok, m.why)
assert(only_held(m).size == 20 and not m.cuts and not m.deeded, "10 + 10 combined, nothing cut")
empty_everywhere(m)

-- One deed bigger than asked: tapped, cut, the rest deeded; the excess at
-- your feet this time.
m = model({ pages = { [4] = hide(100) }, excess_feet = true }, { "30", "mammoth-hide" })
assert(m.ok, m.why)
assert(only_held(m).size == 30 and m.pages[m.filed].note == "70/100 --Brachius", "30 in hand, 70 noted")
empty_everywhere(m)

-- Three piles: 5 + 10 + 100 for 50 (5 waits, 10 joins it, 100 cut to 35).
m = model({ pages = { [1] = hide(100), [2] = hide(5), [3] = hide(10) } }, { "50", "mammoth-hide" })
assert(m.ok, m.why)
assert(only_held(m).size == 50 and m.combines == 2 and m.pages[m.filed].size == 65, "50 in hand, 65 back")
empty_everywhere(m)

-- A fresh deed is skipped for the next smallest.
m = model({ pages = { [1] = hide(10), [2] = hide(15, { fresh = 9 }), [3] = hide(100) } }, { "20", "mammoth-hide" })
assert(m.ok, m.why)
assert(only_held(m).size == 20 and m.pages[2] and m.pages[2].size == 15, "the fresh 15 stays")
-- Not enough without it: exits before anything is pulled.
m = model({ pages = { [1] = hide(10), [2] = hide(100, { fresh = 7 }) } }, { "20", "mammoth-hide" })
assert(not m.ok and string.find(m.why, "try again in 7 roisaen", 1, true), m.why)
assert(sent(m, "pull my register") == 0 and #m.held == 0, "nothing pulled, the register put back")

-- Not in a hall: the tap refuses, the deed goes back with its note, both
-- hands end empty (the register is never left in hand).
m = model({ pages = { [1] = hide(10, { note = "10/100 --Brachius" }) }, not_hall = true }, { "5", "mammoth-hide" })
assert(not m.ok and string.find(m.why, "must run inside a Crafting Society hall", 1, true), m.why)
assert(string.find(m.why, "the deed from page 1 is back in the register", 1, true), m.why)
assert(m.pages[1] and m.pages[1].note == "10/100 --Brachius" and #m.held == 0, "the deed back with its note, hands empty")
-- A stop with the register in hand (the tapped pile counts short of its
-- card) puts the register away and names the pile.
m = model({ pages = { [1] = hide(10), [2] = hide(100) }, short_tap = true }, { "20", "mammoth-hide" })
assert(not m.ok and string.find(m.why, "counts 9 yards where 10 was expected", 1, true), m.why)
assert(#m.held == 1 and m.held[1].noun == "leather", "only the pile left in hand")
assert(string.find(m.why, "your right hand holds some mammoth-hide leather", 1, true), m.why)
assert(not string.find(m.why, "holds a register", 1, true), m.why)

-- Over the size, not enough, a full hand, a shared name, a hide: stops.
m = model({ pages = { [1] = hide(100), [2] = hide(100) } }, { "150", "mammoth-hide" })
assert(not m.ok and string.find(m.why, "you can't fetch more than 100 yards of mammoth-hide leather", 1, true), m.why)
assert(sent(m, "pull my register") == 0 and #m.held == 0, "over the size: nothing pulled")
m = model({ pages = { [1] = hide(10) } }, { "20", "mammoth-hide" })
assert(not m.ok and string.find(m.why, "you only have 10 yards", 1, true), m.why)
m = model({ pages = { [1] = hide(10) }, held = { { noun = "sword" } } }, { "5", "mammoth-hide" })
assert(not m.ok and string.find(m.why, "empty both hands before starting matfetch (right hand: a sword)", 1, true), m.why)
assert(#m.sent == 0, "a full hand stops before any command")
local THICK = { family = "cloth", material = "thick farandine", noun = "cloth", size = 200 }
local THIN = { family = "cloth", material = "thin farandine", noun = "cloth", size = 300 }
m = model({ pages = { [1] = THICK, [2] = THIN } }, { "20", "farandine" })
assert(not m.ok and string.find(m.why, "matches thick farandine cloth, thin farandine cloth", 1, true), m.why)
m = model({ pages = { [1] = THICK, [2] = THIN } }, { "20", "thin", "farandine" })
assert(m.ok, m.why)
assert(only_held(m).material == "thin farandine" and m.pages[1].size == 200, "thin farandine fetched, the thick left")
m = model({ pages = { [1] = { family = "leather", material = "mammoth", noun = "hide", size = 1 } } }, { "1", "mammoth" })
assert(not m.ok and string.find(m.why, "does not fetch whole hides", 1, true), m.why)

-- Metal, one ingot cut: both counts read, the piece that counts 30 kept,
-- whichever name the game gives it.
for _, second in ipairs({ true, false }) do
  m = model({ pages = { [5] = plat(100) }, cut_second = second }, { "30", "platinum" })
  assert(m.ok, m.why)
  local ingot = only_held(m)
  assert(ingot.noun == "ingot" and ingot.size == 30, "a 30 ingot in hand (cut piece second = " .. tostring(second) .. "): " .. tostring(ingot.size))
  assert(m.pages[m.filed].size == 70 and m.pages[m.filed].note == "70/210 --Brachius", "the 70 noted")
  assert(m.melts == 0 and sent(m, "count my second ingot") == 1, "no smelt; both ingots counted")
  empty_everywhere(m)
end
-- A cut whose counts do not add up stops and says where everything is.
m = model({ pages = { [5] = plat(100) }, cut_second = true, bad_cut = true }, { "30", "platinum" })
assert(not m.ok and string.find(m.why, "after the cut the ingots count", 1, true), m.why)
assert(string.find(m.why, "Out of the register now:", 1, true), m.why)

-- Metal, several pieces: 10 nugget + 15 ingot + 200 ingot for 50. The 200
-- is cut to 25 first, the 25 goes in the crucible, the 175 is deeded, then
-- the nugget and the 15 go in and one 50 ingot is smelted.
m = model({ pages = { [1] = plat(200), [2] = plat(10, "nugget"), [3] = plat(15) }, cut_second = false }, { "50", "platinum" })
assert(m.ok, m.why)
assert(only_held(m).size == 50 and m.melts == 1 and m.melted[1] == 50, "one 50 ingot smelted")
assert(m.pages[m.filed].size == 175 and m.pages[m.filed].note == "175/210 --Brachius", "the 175 noted")
empty_everywhere(m)
-- A lump that would go over is melted into an ingot first, then cut.
m = model({ pages = { [2] = plat(100, "lump") }, cut_second = true }, { "30", "platinum" })
assert(m.ok, m.why)
assert(only_held(m).size == 30 and m.melts == 1 and m.cutter == 1, "the lump melted, then cut")
-- A mixed deed is never used; an exact single piece is handed over as is.
m = model({ pages = { [1] = plat(40, "ingot", { mix = "67.00% platinum, and 32.99% oravir" }), [2] = plat(25, "nugget") } }, { "25", "platinum" })
assert(m.ok, m.why)
assert(only_held(m).noun == "nugget" and m.pages[1] and m.melts == 0, "the 25 nugget handed over, the mixed 40 untouched")
-- Melting needs the crucible room: checked before anything is pulled.
m = model({ pages = { [1] = plat(10), [2] = plat(15) }, no_crucible = true }, { "25", "platinum" })
assert(not m.ok and sent(m, "pull my register") == 0 and #m.held == 0, "no crucible: nothing pulled " .. m.why)

dr.log = real_log
dr.log("matfetch-behavior-probe: ok")
