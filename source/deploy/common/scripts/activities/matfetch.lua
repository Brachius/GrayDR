-- matfetch -- an exact amount of one material out of the deed register
-- (Brachius 2026-12-01).
--
--   .matfetch 20 mammoth-hide      20 yards of mammoth-hide leather in your hand
--   .matfetch 20 thick farandine   a name several grades share needs the grade
--   .matfetch 50 platinum          a 50-volume platinum ingot in your hand
--
-- Register only: nothing already in a hand or a container is counted or
-- used, and a full hand at the start is a stop. Deeds are taken smallest
-- first until there is enough; only the last one is cut, and what is cut off
-- goes on a deed, back into the register, with its page noted "90/100".
-- Cloth, leather, lumber: the first pile waits in the duffel bag while the
-- next is tapped, the last is cut (MARK, CUT) and the piles combined. Metal:
-- only certified pure deeds; one piece that is enough is handed over as it
-- is; more than one is melted in the crucible into one ingot; only ingots are
-- cut (the ingot cutter); a nugget, lump or other piece that would go over is
-- melted into an ingot first. After a cut both ingots are counted and the
-- one that counts the amount is kept, "my ingot" or "my second ingot", never
-- by which hand it is in (Brachius 2026-12-01). Over the material's size (100
-- yards of leather, 400 of cloth, 75 lumber, 210 metal) is refused. A deed too
-- fresh to tap is skipped for the next smallest; when that is not enough it
-- exits before touching anything, "try again in N roisaen". Logs, branches,
-- limbs, whole hides, stone and bone are not fetched.
--
-- Every check that can fail is made before the first deed is pulled; a stop
-- after that names every piece that is out of the register and where it is.

local context = ... or {}
local support = dr.activity_support
local crafting = dr.crafting
local D = assert(loadfile(dr.paths.scripts .. "/activities/deed-data.lua", "t"))()({ name = "matfetch", doer = "matfetch" })
local log, lower, ask, stop, MAX = D.log, D.lower, D.ask, D.stop, D.MAX
local classify, material_word, group_id, FORM_WORDS = D.classify, D.material_word, D.group_id, D.FORM_WORDS
local get_register, stow_register, read_contents, pull_page, file_deed = D.get_register, D.stow_register, D.read_contents, D.pull_page, D.file_deed
local card_info, write_note, open_page_lines, tap_deed, count_pile = D.card_info, D.write_note, D.open_page_lines, D.tap_deed, D.count_pile
local cut_held, combine_piles, fetch_pile, collect_excess, put_away = D.cut_held, D.combine_piles, D.fetch_pile, D.collect_excess, D.put_away
local get_tool, stow_tool, crucible_holds, piece_metal, metal_verdict, mixed_note = D.get_tool, D.stow_tool, D.crucible_holds, D.piece_metal, D.metal_verdict, D.mixed_note
local bag = D.bag

local UNITS = { cloth = "yards", leather = "yards", wood = "pieces", metal = "volume" }
local function fail(text) error("matfetch: " .. text, 0) end

---------------------------------------------------------------------------
-- What was asked for.
---------------------------------------------------------------------------
local argv = support.argv(context)
local amount = nil
if dr.match("^\\d+$", tostring(argv[1] or "")) then amount = tonumber(argv[1]) end
local typed_words = {}
for i = 2, #argv do
  local word = lower(argv[i])
  if word ~= "" then typed_words[#typed_words + 1] = word end
end
local typed = table.concat(typed_words, " ")
if amount == nil or amount < 1 or typed == "" then
  fail("usage: .matfetch <amount> <material>, like .matfetch 20 mammoth-hide")
end

-- "thick-farandine" and "thick farandine" are the same ask; "mammoth-hide"
-- stays one word because the material's own name has the hyphen.
local function spaced(text)
  local out, cursor = {}, 1
  while cursor <= #text do
    local dash = string.find(text, "-", cursor, true)
    out[#out + 1] = string.sub(text, cursor, (dash or (#text + 1)) - 1)
    cursor = dash and (dash + 1) or (#text + 1)
  end
  return table.concat(out, " ")
end
-- "thick ruazin wool" -> "thick ruazin" (the form word dropped)
local function core_key(key)
  local words, cursor = {}, 1
  while cursor <= #key do
    local space = string.find(key, " ", cursor, true)
    local word = string.sub(key, cursor, (space or (#key + 1)) - 1)
    if word ~= "" then words[#words + 1] = word end
    cursor = space and (space + 1) or (#key + 1)
  end
  while #words > 1 and FORM_WORDS[words[#words]] do words[#words] = nil end
  return table.concat(words, " ")
end
local function answers_to(key)
  for _, name in ipairs({ key, core_key(key), material_word(key) }) do
    if name == typed or spaced(name) == spaced(typed) then return true end
  end
  return false
end
-- What matfetch fetches: cloth, leather, lumber and metal. Nil and why for
-- the rest.
local function kind_of(family, noun)
  if noun == "hide" then return nil, "whole hides" end
  if family == "wood" then
    if noun == "lumber" then return "wood" end
    return nil, "logs, branches or limbs"
  end
  if family == "cloth" or family == "leather" or family == "metal" then return family end
  return nil, tostring(family) .. " deeds"
end
local function material_name(text)
  local caps = dr.captures("(?i)deed for (?:some |an? )?(.+?)\\s*$", tostring(text))
  return caps and caps[2] or tostring(text)
end

---------------------------------------------------------------------------
-- Before anything is touched.
---------------------------------------------------------------------------
if not dr.items.hands_empty() then
  local hands, held = dr.hands() or {}, {}
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side] or {}
    if not hand.empty then held[#held + 1] = side .. " hand: " .. tostring(hand.text or hand.noun or "something") end
  end
  fail("empty both hands before starting matfetch (" .. table.concat(held, ", ") .. ")")
end

-- The plan, read off the register with it in hand. Returns everything the
-- run needs; any stop here puts the register back first.
local function plan()
  local entries = read_contents()
  local groups, order, refused = {}, {}, {}
  for _, entry in ipairs(entries) do
    local family, key, noun = classify(entry.text)
    if family and answers_to(key) then
      local kind, why = kind_of(family, noun)
      if kind then
        local id = group_id(family, key, noun)
        if not groups[id] then
          groups[id] = { family = family, key = key, noun = family == "wood" and "lumber" or noun, entries = {},
                         name = material_name(entry.text) }
          order[#order + 1] = id
        end
        local list = groups[id].entries
        list[#list + 1] = { page = entry.page, text = entry.text, note = entry.note, noun = noun }
      else
        refused[#refused + 1] = why
      end
    end
  end
  if #order == 0 then
    if #refused > 0 then fail("matfetch does not fetch " .. refused[1] .. " ('" .. typed .. "')") end
    fail("no deed in your register answers to '" .. typed .. "'")
  end
  if #order > 1 then
    local names = {}
    for _, id in ipairs(order) do names[#names + 1] = groups[id].name end
    fail("'" .. typed .. "' matches " .. table.concat(names, ", ") .. "; type the whole name, like .matfetch "
         .. amount .. " " .. core_key(groups[order[1]].key))
  end
  local group = groups[order[1]]
  local family, unit = group.family, UNITS[group.family]
  if amount > MAX[family] then fail("you can't fetch more than " .. MAX[family] .. " " .. unit .. " of " .. group.name) end

  -- Each deed's own card: its size, whether it can be tapped yet, and for
  -- metal whether it is certified pure.
  local ready, waiting = {}, {}
  for _, entry in ipairs(group.entries) do
    if family == "metal" and mixed_note(entry.note) then
      log("page " .. entry.page .. " is noted as mixed (" .. entry.note .. "); never used")
    else
      local size, fresh, mix, pure = card_info(entry.page)
      local usable = true
      if family == "metal" then
        local verdict = metal_verdict(size, mix, pure)
        usable = verdict == "pure" or verdict == "full"
        if not usable then log("page " .. entry.page .. " is " .. verdict .. (mix and (" (" .. mix .. ")") or "") .. "; never used") end
      end
      if usable then
        local deed = { page = entry.page, size = size, noun = entry.noun, text = entry.text, fresh = fresh }
        if fresh then waiting[#waiting + 1] = deed else ready[#ready + 1] = deed end
      end
    end
  end
  local function smallest_first(a, b)
    if a.size ~= b.size then return a.size < b.size end
    return a.page < b.page
  end
  table.sort(ready, smallest_first)
  local picks, total = {}, 0
  for _, deed in ipairs(ready) do
    if total >= amount then break end
    picks[#picks + 1] = deed
    total = total + deed.size
  end
  if total < amount then
    table.sort(waiting, function(a, b) return a.fresh < b.fresh end)
    local all, wait = total, nil
    for _, deed in ipairs(waiting) do
      if all >= amount then break end
      all = all + deed.size
      wait = deed.fresh
    end
    if all >= amount then
      fail("not enough " .. group.name .. " can be tapped yet (" .. total .. " " .. unit
           .. " ready); try again in " .. wait .. " roisaen")
    end
    fail("you only have " .. all .. " " .. unit .. " of " .. group.name .. " in your register (" .. amount .. " asked for)")
  end
  local overshoot = total > amount
  local job = { group = group, family = family, unit = unit, picks = picks, total = total, overshoot = overshoot,
                need_last = picks[#picks].size - (total - amount), remaining = {} }
  -- The pages in the register, each dropped as it is pulled: the
  -- leftover's new page is the one not among them (a filed deed lands on the
  -- first empty page, which can be one just pulled; metal deeds its leftover
  -- before the other picks are pulled).
  for _, entry in ipairs(entries) do job.remaining[entry.page] = true end
  if family == "metal" then
    local last = picks[#picks]
    job.melt = #picks > 1 or (overshoot and last.noun ~= "ingot")
    if #picks > 22 then fail("that takes " .. #picks .. " pieces; the crucible holds 22 at most") end
    -- The crucible room, with an empty crucible, before any deed is pulled.
    if job.melt or overshoot then crucible_holds(group.key, 0) end
  end
  return job
end

get_register()
local planned, job = pcall(plan)
if not planned then
  stow_register()
  error(job, 0)
end

-- The tools the run will need, looked for before the first deed is pulled.
local function belt_or_bag(name)
  local belt = crafting.belt()
  if name == "scissors" and belt then crafting.stow_crafting_item("scissors", belt) else stow_tool(name) end
end
if job.overshoot then
  local tools = { "packet", "quill" }
  if job.family ~= "metal" then tools[#tools + 1] = "scissors" end
  local checked, why = pcall(function()
    for _, name in ipairs(tools) do
      get_tool(name)
      belt_or_bag(name)
    end
  end)
  if not checked then
    stow_register()
    error(why, 0)
  end
end

---------------------------------------------------------------------------
-- The run.
---------------------------------------------------------------------------
local group, family, unit = job.group, job.family, job.unit
local picks = job.picks
local out = {}            -- what is out of the register, for any stop
local register_out = true -- the register is in hand from the plan

local function out_text()
  local parts = {}
  for _, key in ipairs({ "duffel", "crucible", "excess" }) do
    if out[key] then parts[#parts + 1] = out[key] end
  end
  local hands = dr.hands() or {}
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side] or {}
    if not hand.empty then parts[#parts + 1] = "your " .. side .. " hand holds " .. tostring(hand.text or hand.noun) end
  end
  if #parts == 0 then return "" end
  return " Out of the register now: " .. table.concat(parts, "; ") .. "."
end
local function hold_register()
  if not register_out then get_register(); register_out = true end
end
local function drop_register()
  if register_out then stow_register(); register_out = false end
end
local function counted(reference, expected, where)
  local size = count_pile(reference)
  if size ~= expected then
    fail(reference .. " counts " .. tostring(size) .. " " .. unit .. " where " .. expected .. " was expected (" .. where .. ")")
  end
end

-- One deed out of the register and tapped: its material in hand, counted
-- against its card.
local function reclaim(deed)
  hold_register()
  pull_page(deed.page)
  job.remaining[deed.page] = nil
  -- A tap that fails (not in a hall, an answer never seen) leaves the deed
  -- in hand: it goes back in the register, note and all, before the stop.
  local tapped, where = pcall(tap_deed)
  if not tapped then
    local hands = dr.hands() or {}
    local deed_held = false
    for _, side in ipairs({ "right", "left" }) do
      local hand = hands[side] or {}
      if not hand.empty and lower(hand.noun) == "deed" then deed_held = true end
    end
    if not deed_held then error(where, 0) end
    drop_register()
    file_deed()
    error(tostring(where) .. "; the deed from page " .. deed.page .. " is back in the register", 0)
  end
  if type(where) == "number" then
    drop_register()
    file_deed()
    fail("the deed from page " .. deed.page .. " cannot be tapped for another " .. where
         .. " roisaen; it is back in the register")
  end
  if where == "feet" then
    local get = "get " .. deed.noun
    local index, result = ask(get, { "(?i)You pick up|You get", "(?i)What were" })
    if index ~= 1 then stop(get, result) end
  end
  counted("my " .. deed.noun, deed.size, "page " .. deed.page .. "'s card")
end

-- The piece in hand goes on a deed, into the register, and its new page is
-- noted "size/max".
local function deed_leftover(noun, size)
  drop_register()
  get_tool("packet")
  local push = "push my " .. noun .. " with my packet"
  local index, result = ask(push, { "(?i)record it on a deed", "(?i)I don't think|What were" })
  if index ~= 1 then stop(push, result) end
  stow_tool("packet")
  out.excess = nil
  file_deed()
  hold_register()
  local new = {}
  for _, entry in ipairs(read_contents()) do
    if not job.remaining[entry.page] then new[#new + 1] = entry end
  end
  if #new ~= 1 then
    fail("the leftover " .. size .. " " .. unit .. " went in the register but " .. #new
         .. " new pages show; write its note by hand")
  end
  local page = new[1].page
  local on_card = card_info(page)
  if on_card ~= size then
    fail("register page " .. page .. " shows " .. tostring(on_card) .. " " .. unit .. ", not the leftover " .. size
         .. "; write its note by hand")
  end
  local note = size .. "/" .. MAX[family]
  get_tool("quill")
  write_note(note)
  stow_tool("quill")
  local shown = false
  for _, line in ipairs(open_page_lines()) do
    if string.find(lower(line), lower(note), 1, true) then shown = true end
  end
  if not shown then fail("register page " .. page .. " does not show the note '" .. note .. "' after writing it") end
  support.command("turn my register to contents", { "(?i)flip your deed register|contents page|already at the table of contents", "(?i)What were" })
  drop_register()
  job.remaining[page] = true
  log("the leftover " .. size .. " " .. unit .. " of " .. group.name .. " is on register page " .. page .. ", noted " .. note)
  return page
end

-- Cloth, leather, lumber (Brachius's order): each pile but the last waits in
-- the duffel bag; the last is cut to what is still needed and the piles are
-- combined; the leftover is deeded with the amount waiting in the bag.
local function fetch_piles()
  local pile = D.pile_of(group.key, group.noun, family)
  local stashed, excess = 0, nil
  local function get_stashed()
    fetch_pile(pile)
    counted("my " .. pile.noun, stashed, "the pile matfetch put in the " .. bag)
  end
  for i, deed in ipairs(picks) do
    reclaim(deed)
    local last = i == #picks
    local have = deed.size
    if last and job.overshoot then
      drop_register()
      local where = cut_held(pile, job.need_last)
      excess = { where = where, size = deed.size - job.need_last }
      out.excess = excess.size .. " " .. unit .. " of " .. group.name .. (where == "feet" and " at your feet" or (" in your " .. where))
      have = job.need_last
      counted("my " .. pile.noun, have, "the cut")
    end
    if stashed > 0 then
      drop_register()
      get_stashed()
      combine_piles(pile, have, stashed)
      have, stashed, out.duffel = have + stashed, 0, nil
      counted("my " .. pile.noun, have, "the combine")
    end
    if not last then
      put_away("my " .. pile.noun)
      stashed = have
      out.duffel = stashed .. " " .. unit .. " of " .. group.name .. " in your " .. bag
    end
  end
  drop_register()
  local page = nil
  if excess then
    put_away("my " .. pile.noun)
    stashed = amount
    out.duffel = amount .. " " .. unit .. " of " .. group.name .. " in your " .. bag
    collect_excess(pile, excess.where)
    counted("my " .. pile.noun, excess.size, "the cut-off piece")
    page = deed_leftover(pile.noun, excess.size)
    get_stashed()
    out.duffel = nil
  end
  return page, excess and excess.size or nil
end

-- Metal.
local function fetch_metal()
  local metal = group.key
  local pieces_in = 0
  local function into_crucible(reference, form)
    local put = "put " .. reference .. " in crucible"
    local index, result = ask(put, { "(?i)You put", "(?i)would be dangerous", "(?i)What were" })
    if index ~= 1 then stop(put, result) end
    pieces_in = pieces_in + 1
    out.crucible = pieces_in .. " " .. metal .. " piece(s) in the crucible, not yet smelted"
  end
  local function smelt(expected)
    drop_register()
    crucible_holds(metal, pieces_in)
    local outcome = dr.activities.run("smelt", { argv = {} })
    if type(outcome) ~= "table" or outcome.ok ~= true then fail("the smelt did not finish") end
    pieces_in, out.crucible = 0, nil
    local made = count_pile("my ingot")
    if made == nil then fail("after the smelt no ingot counts in your hand; look in the crucible") end
    if made ~= expected then fail("the smelt made a " .. made .. " ingot where " .. expected .. " was expected") end
  end
  local leftover_page, leftover = nil, nil
  local count = #picks
  if job.overshoot then
    local deed = picks[count]
    reclaim(deed)
    if deed.noun ~= "ingot" then
      -- Only ingots can be cut (Brachius 2026-12-01): the piece is melted alone.
      log("a " .. deed.size .. " " .. metal .. " " .. deed.noun .. " is melted into an ingot to be cut")
      into_crucible("my " .. deed.noun)
      smelt(deed.size)
    end
    drop_register()
    local dial = "turn cutter to " .. job.need_last
    local dialed, dial_result = ask(dial, { "(?i)You dial the device", "(?i)What were|cannot|can't" })
    if dialed ~= 1 then stop(dial, dial_result) end
    local cut = "push my ingot with cutter"
    local sliced, cut_result = ask(cut, { "(?i)cuts the ingot", "(?i)I don't think|What were" })
    if sliced ~= 1 then stop(cut, cut_result) end
    dr.wait_roundtime()
    -- Both pieces counted; the one that counts the amount still needed is
    -- kept, first or second, whichever hand it is in (Brachius 2026-12-01).
    local first, second = count_pile("my ingot"), count_pile("my second ingot")
    if first == nil or second == nil or first + second ~= deed.size then
      fail("after the cut the ingots count " .. tostring(first) .. " and " .. tostring(second) .. ", not "
           .. job.need_last .. " and " .. (deed.size - job.need_last) .. " out of " .. deed.size)
    end
    local keep = nil
    if second == job.need_last then keep = "my second ingot" elseif first == job.need_last then keep = "my ingot" end
    if not keep then
      fail("after the cut neither ingot counts " .. job.need_last .. " (" .. first .. " and " .. second .. ")")
    end
    leftover = deed.size - job.need_last
    out.excess = "a " .. leftover .. " " .. metal .. " ingot in your hand, cut off"
    if count > 1 then
      into_crucible(keep)
    else
      put_away(keep)
      out.duffel = "a " .. job.need_last .. " " .. metal .. " ingot in your " .. bag
    end
    counted("my ingot", leftover, "the cut-off piece")
    leftover_page = deed_leftover("ingot", leftover)
    count = count - 1
  end
  for i = 1, count do
    local deed = picks[i]
    reclaim(deed)
    if #picks > 1 then into_crucible("my " .. deed.noun) end
  end
  drop_register()
  if #picks > 1 then
    smelt(amount)
  elseif job.overshoot then
    local get = "get " .. metal .. " ingot from my " .. bag
    local index, result = ask(get, { "(?i)You get (.+?) from inside", "(?i)What were" })
    if index ~= 1 then stop(get, result) end
    local got_metal, got_form = piece_metal(lower(result.captures and result.captures[2] or ""))
    if got_metal ~= metal or got_form ~= "ingot" then
      fail("asked the " .. bag .. " for the " .. metal .. " ingot and got '" .. tostring(result.captures and result.captures[2]) .. "'")
    end
    counted("my ingot", amount, "the ingot matfetch put in the " .. bag)
    out.duffel = nil
  end
  return leftover_page, leftover
end

local ran, page, leftover = pcall(family == "metal" and fetch_metal or fetch_piles)
if not ran then
  -- The register never stays in hand after a stop: it would block the rerun.
  local hands = dr.hands() or {}
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side] or {}
    if not hand.empty and lower(hand.noun) == "register" then pcall(stow_register) end
  end
  error(tostring(page) .. out_text(), 0)
end

local what = amount .. " " .. unit .. " of " .. group.name
if family == "metal" then
  local held = dr.hands() or {}
  local form = "piece"
  for _, side in ipairs({ "right", "left" }) do
    local hand = held[side] or {}
    if not hand.empty and hand.noun then form = lower(hand.noun) end
  end
  what = "a " .. amount .. "-volume " .. group.key .. " " .. form
end
log(what .. " is in your hand" .. (leftover and ("; the other " .. leftover .. " went back to register page " .. page) or ""))
return { ok = true, status = "complete", fetched = amount, material = group.name, leftover = leftover, leftover_page = page,
         deeds = #picks }
