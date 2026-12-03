-- deed-sort -- the deed sorting party (Brachius 2026-09-23).
--
-- Everyone stands in one room with their sack deeds in the duffel bag.
--   .deed-sort          the sorting party, run on everyone in the room
--                       (".deed-sort cascade" starts it on every character).
--                       Turns in name order: the giver goes through the
--                       deed words in data/zasele.yaml family by family,
--                       "get <word> deed from my duffel bag" until
--                       "referring to", "give my deed to <keeper>", waits
--                       for "<Keeper> puts his deed" (Brachius's sortdeed);
--                       everyone else is his acceptdeed: "offers you",
--                       accept, deed into the bag. The giver nods to the
--                       next name; the last giver nods to everyone, which
--                       ends it. A keeper not in the room keeps nothing.
--   .deed-sort tidy     at a Society hall: one material at a time, its short
--                       deeds in the register and its deeds in the duffel
--                       bag are rebuilt into the fewest full-size deeds; a
--                       deed goes in the register only when it is finished
--                       (at the max, or the last of its material), never to
--                       work from (Brachius 2026-11-09). Deeds with nothing to
--                       rebuild go in last, and every deed with no note is
--                       written up "quantity/max" with the quill. Metal: only
--                       one metal ever goes in the crucible, each piece
--                       checked by name and the crucible looked at before
--                       the first piece and before the stir.
--                       Metal needs the crucible room (it melts the pieces
--                       together with the smelt script); wood, leather and
--                       cloth work in any hall room.
--                       Mixed metal (Brachius 2026-12-01): every metal deed is
--                       read (its register card, or "read my deed" in hand)
--                       before it is tapped, and only a short one that says
--                       "certified pure" is ever tapped. Mixed, 210 and
--                       uncertified deeds go in the register untouched; a
--                       mixed one is noted "2/210 mixed 67% glaes 32.99%
--                       oravir". Loose metal in the bag is melted too: every
--                       ingot out of the bag is analyzed first and only
--                       "100.00% <metal>" is melted, anything else is
--                       deeded untouched (only ingots can be mixed, Brachius
--                       2026-12-01). Each tapped piece goes straight into the
--                       crucible and every 210 is poured and deeded at once
--                       (Brachius 2026-12-01: the bag was "too heavy" at 318
--                       platinum); the bag holds only the leftovers.
--
-- Everything the game says here comes from Brachius's pastes of 2026-09-23:
--   sizes  lumber 75 pieces, leather 100 yards, cloth 400 yards, ingot 210
--   combine over the max refuses ("would be too large and unwieldy"),
--   a full pile refuses ("already full" / "too large to add more to"),
--   so the smaller pile is cut to what fits first (MARK at N, CUT).
--   crucible 22 pieces or 210 volume ("smelting such a volume"/"so many
--   metal pieces ... would be dangerous"). A fresh deed cannot be tapped for
--   9 roisaen ("won't be available ... for another N roisaen"); the tidy
--   does the other materials first and comes back.
--   register: contents "  N -- [Type]   a deed for ... (note)", a deed put
--   from the contents page lands on the first empty page, WRITE while
--   holding the quill, RUB erases, ADJUST sorts by material.

local context = ... or {}
local support = dr.activity_support
local crafting = dr.crafting

-- The shared deed steps (register, cards, tap, count, cut, deed): activities/deed-data.lua,
-- also used by matfetch (Brachius 2026-12-01).
local D = assert(loadfile(dr.paths.scripts .. "/activities/deed-data.lua", "t"))()({ name = "deed-sort", doer = "tidy" })
local log, setting, lower, has, me, bag = D.log, D.setting, D.lower, D.has, D.me, D.bag
local crafting_bag, MAX, CRUCIBLE_PIECES, CRUCIBLE_VOLUME, RECLAIM_WAIT_MS, FAMILY_WORDS = D.crafting_bag, D.MAX, D.CRUCIBLE_PIECES, D.CRUCIBLE_VOLUME, D.RECLAIM_WAIT_MS, D.FAMILY_WORDS
local classify, RAW_WOOD, group_id, REBUILT, FORM_WORDS, material_word = D.classify, D.RAW_WOOD, D.group_id, D.REBUILT, D.FORM_WORDS, D.material_word
local ask, stop, CARD_START, CONTENTS_START, read_register, block = D.ask, D.stop, D.CARD_START, D.CONTENTS_START, D.read_register, D.block
local put_away, container_items, bag_items, tidy_items, is_deed, piece_metal = D.put_away, D.container_items, D.bag_items, D.tidy_items, D.is_deed, D.piece_metal
local crucible_holds, stow_tool, get_tool, TOOLS, MATERIALS, hand_home = D.crucible_holds, D.stow_tool, D.get_tool, D.TOOLS, D.MATERIALS, D.hand_home
local get_register, stow_register, read_contents, pull_page, file_deed, MIX_LINE = D.get_register, D.stow_register, D.read_contents, D.pull_page, D.file_deed, D.MIX_LINE
local PURE_LINE, mix_text, card_facts, metal_verdict, mixed_note, card_info = D.PURE_LINE, D.mix_text, D.card_facts, D.metal_verdict, D.mixed_note, D.card_info
local card_amount, held_card, write_note, open_page_lines, tap_deed, count_pile = D.card_amount, D.held_card, D.write_note, D.open_page_lines, D.tap_deed, D.count_pile
local pile_of, fetch_pile, counted_pile, deed_held, combine_piles, cut_held = D.pile_of, D.fetch_pile, D.counted_pile, D.deed_held, D.combine_piles, D.cut_held
local collect_excess = D.collect_excess

-- data/zasele.yaml: keepers (family -> character) and deeds (family -> the
-- words the giver asks for, from sortdeed).
local function load_party()
  local scripts = tostring(dr.paths and dr.paths.scripts or "")
  for _, path in ipairs({
    scripts .. "/../../../../../data/zasele.yaml",
    scripts .. "/../../../../../../data/zasele.yaml",
    scripts .. "/../game-data/zasele.yaml",
  }) do
    local doc = dr.yaml.load(path)
    if type(doc) == "table" and type(doc.keepers) == "table" then
      local keepers, deeds = {}, {}
      for family, name in pairs(doc.keepers) do keepers[lower(family)] = tostring(name) end
      for family, words in pairs(doc.deeds or {}) do
        local list = {}
        for _, word in ipairs(words) do
          local w = lower(word)
          if w ~= "" then list[#list + 1] = w end
        end
        deeds[lower(family)] = list
      end
      if next(deeds) == nil then error("deed-sort: " .. path .. " has no deeds: section (the words to ask for)", 0) end
      return keepers, deeds
    end
  end
  error("deed-sort: data/zasele.yaml with a keepers: section not found", 0)
end


---------------------------------------------------------------------------
-- The party.
---------------------------------------------------------------------------
-- Who is here, from a fresh LOOK's "Also here:" line (Brachius 2026-11-15:
-- started by cascade right after login, the game had shown him no room yet,
-- only "Jang just arrived."; the old room list said nobody and he sorted
-- alone). No "Also here:" line in the answer = nobody else is here.
local function room_players()
  local index, result = ask("look", { "(?i)^\\s*Obvious (paths|exits):" })
  if index ~= 1 then stop("look", result) end
  for _, line in ipairs(result.lines or {}) do
    if dr.match("(?i)(^|>)\\s*Also here:", tostring(line)) then return tostring(line) end
  end
  return ""
end

-- Everyone taking part: me plus every keeper in the room, in name order.
local function party_order(keepers)
  local players = room_players()
  local names, seen = { me }, { [lower(me)] = true }
  for _, name in pairs(keepers) do
    if not seen[lower(name)] and has(players, name) then
      seen[lower(name)] = true
      names[#names + 1] = name
    end
  end
  table.sort(names, function(a, b) return lower(a) < lower(b) end)
  return names
end

-- acceptdeed until the line `signal` arrives: "offers you" -> accept ->
-- the deed into the bag.
local function accept_until(signal)
  dr.watch.add("deed-offer", { { pattern = "offers you" } })
  dr.watch.add("deed-turn", { { pattern = signal } })
  dr.watch.reset("deed-offer")
  dr.watch.reset("deed-turn")
  local taken, waited = 0, 0
  while waited < 60 * 60 * 1000 do
    local offer = dr.watch.get("deed-offer")
    if offer and offer.reason == "match" then
      dr.watch.reset("deed-offer")
      local index, result = ask("accept", { "(?i)You accept", "(?i)no offers|You have no" })
      if index == 1 then
        put_away("my deed")
        taken = taken + 1
      elseif index == nil then
        stop("accept", result)
      end
    else
      local turn = dr.watch.get("deed-turn")
      if turn and turn.reason == "match" then return taken end
      dr.wait_ms(1000)
      waited = waited + 1000
    end
  end
  error("deed-sort: an hour passed waiting for '" .. signal .. "'", 0)
end

-- sortdeed: word by word, "get <word> deed" until "referring to", give to
-- that family's keeper, wait for "<Keeper> puts his deed".
local function give_turn(keepers, deeds, order)
  local present = {}
  for _, name in ipairs(order) do present[lower(name)] = true end
  local families = {}
  for family in pairs(deeds) do families[#families + 1] = family end
  table.sort(families)
  -- The bag's deeds, from a look and then a rummage (Brachius 2026-12-01: a
  -- full bag's look stopped at "and a lot of other stuff", and every deed
  -- past it, titanese, punka, zenganne, a greenheart branch, was never
  -- given); only those are asked for.
  local held = {}
  for _, item in ipairs(tidy_items()) do
    if is_deed(item) then held[#held + 1] = item end
  end
  local function deeds_named(word)
    local n = 0
    for _, item in ipairs(held) do
      if dr.match("(?i)\\b\\Q" .. word .. "\\E\\b", item) then n = n + 1 end
    end
    return n
  end
  local given = 0
  for _, family in ipairs(families) do
    local keeper = keepers[family]
    if keeper == nil then
      log("no keeper for " .. family .. " in zasele.yaml; those deeds stay")
    elseif lower(keeper) == lower(me) then
      -- Mine already.
    elseif not present[lower(keeper)] then
      log(keeper .. " (" .. family .. ") is not here; those deeds stay")
    else
      for _, word in ipairs(deeds[family]) do
        for _ = 1, deeds_named(word) do
          local get = "get " .. word .. " deed from my " .. bag
          local index, result = ask(get, { "(?i)You get", "(?i)What were you referring" })
          if index == nil then stop(get, result) end
          if index ~= 1 then break end
          local give = "give my deed to " .. keeper
          local gave, answer = ask(give, {
            "(?i)^" .. keeper .. " puts", "(?i)declines|You cancel|Give what|isn't here|What were",
          }, 45000)
          if gave ~= 1 then stop(give, answer) end
          given = given + 1
        end
      end
    end
  end
  return given
end

local function nod_to(name)
  local index, result = ask("nod " .. name, { "(?i)You nod", "(?i)What were|Nod at whom|isn't here" })
  if index ~= 1 then stop("nod " .. name, result) end
end

local function run_party()
  local keepers, deeds = load_party()
  support.empty_hands()
  local order = party_order(keepers)
  local mine
  for i, name in ipairs(order) do if lower(name) == lower(me) then mine = i end end
  log("party: " .. table.concat(order, ", ") .. "; turn " .. mine .. " of " .. #order)
  local taken = 0
  if mine > 1 then
    taken = taken + accept_until("(?i)^" .. order[mine - 1] .. " nods to you")
  end
  local given = give_turn(keepers, deeds, order)
  if mine < #order then
    nod_to(order[mine + 1])
    taken = taken + accept_until("(?i)^" .. order[#order] .. " nods to you")
  else
    for _, name in ipairs(order) do
      if lower(name) ~= lower(me) then nod_to(name) end
    end
  end
  log("gave " .. given .. " deeds, took " .. taken)
  return { ok = true, status = "complete", given = given, taken = taken }
end

---------------------------------------------------------------------------
-- tidy: the register.
---------------------------------------------------------------------------

-- Before tidy: anything a dead run left in hand goes where it belongs. Metal
-- goes last, with the other hand free: a piece the bag refuses as too heavy
-- (Brachius 2026-12-01: a 151 platinum ingot on top of 318 in the bag) goes
-- on a deed and into the register, to be melted when that deed can be tapped.
local METAL_FORMS = { ingot = true, lump = true, bar = true, nugget = true, fragment = true, shard = true, tear = true }
local function clear_hands()
  local hands = dr.hands() or {}
  local metal_in_hand = {}
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side] or {}
    if not hand.empty then
      local noun = lower(hand.noun)
      local home = hand_home(hand)
      if METAL_FORMS[noun] then
        metal_in_hand[#metal_in_hand + 1] = noun
      elseif home == bag then
        put_away("my " .. noun)
      elseif home then
        stow_tool(noun)
      end
    end
  end
  for _, noun in ipairs(metal_in_hand) do
    local put = "put my " .. noun .. " in my " .. bag
    local index, result = ask(put, { "(?i)You put", "(?i)too heavy to go in there", "(?i)closed|What were|no room|too full" })
    if index == 2 then
      log("the " .. noun .. " in hand is too heavy for the " .. bag .. "; it goes on a deed and into the register")
      get_tool("packet")
      local push = "push my " .. noun .. " with my packet"
      local pushed, answer = ask(push, { "(?i)record it on a deed", "(?i)I don't think|What were" })
      if pushed ~= 1 then stop(push, answer) end
      stow_tool("packet")
      file_deed()
    elseif index ~= 1 then
      stop(put, result)
    end
  end
  support.empty_hands()
end

-- Full is a note at the material's max: "75/75", never "10/210" (a deed
-- written up short can still be rebuilt).
local function is_full(entry, family)
  local caps = dr.captures("^(\\d+)/(\\d+)", tostring(entry.note or ""))
  return caps ~= nil and MAX[family] ~= nil and tonumber(caps[2]) >= MAX[family]
end

-- "67% glaes 32.99% oravir --Brachius" -> "67% glaes 32.99% oravir"
local function note_core(note)
  local at = string.find(note, " --", 1, true)
  return at and string.sub(note, 1, at - 1) or note
end
-- A mixed deed's note (Brachius 2026-12-01): its volume and its mix, both, as
-- "2/210 mixed 67% glaes 32.99% oravir". A note already there (Brachius's own
-- mix with no volume, or an old "2/210") is rubbed out first, and the page is
-- read after the rub and after the write: anything but the new note alone
-- is a stop.
local function note_mixed(entry, amount, mix)
  local text = amount .. "/" .. MAX.metal .. " mixed " .. mix
  if entry.note ~= "" then
    local _, said = ask("rub my register", { "(?i)You (?:rub|erase|smudge|wipe|scrub)", "(?i)What were|Rub what" })
    local core = note_core(entry.note)
    for _, line in ipairs(open_page_lines()) do
      if has(line, core) then
        local answer = table.concat((said and said.lines) or {}, " | ")
        error("deed-sort: STOPPED: the note '" .. core .. "' on register page " .. entry.page
              .. " is still there after 'rub my register' (" .. answer .. "); rub it out by hand and restart", 0)
      end
    end
  end
  write_note(text)
  local shown = false
  for _, line in ipairs(open_page_lines()) do if has(line, text) then shown = true end end
  if not shown then
    error("deed-sort: STOPPED: register page " .. entry.page .. " does not show the note '" .. text
          .. "' after writing it; check the page by hand", 0)
  end
  log("register page " .. entry.page .. ": " .. entry.text .. " is mixed; noted " .. text)
end

local function write_up()
  local todo = {}
  for _, entry in ipairs(read_contents()) do
    local family, _, noun = classify(entry.text)
    if family == "metal" then
      -- Every metal page not yet noted as mixed is read: an old "N/210" or a
      -- hand note may be on a mixed deed.
      if not dr.match("^\\d+/\\d+ mixed ", entry.note) then
        todo[#todo + 1] = { page = entry.page, max = MAX.metal, metal = true, note = entry.note, text = entry.text }
      end
    elseif entry.note == "" and MAX[family] and not RAW_WOOD[noun] and noun ~= "hide" then
      todo[#todo + 1] = { page = entry.page, max = MAX[family] }
    end
  end
  if #todo > 0 then get_tool("quill") end
  for _, entry in ipairs(todo) do
    if entry.metal then
      local amount, _, mix, pure = card_info(entry.page)
      if mix then
        note_mixed(entry, amount, mix)
      elseif not pure then
        log("register page " .. entry.page .. ": " .. entry.text .. " shows neither certified pure nor a mix; left as it is")
      elseif entry.note == "" then
        write_note(amount .. "/" .. entry.max)
      end
    else
      write_note(card_amount(entry.page) .. "/" .. entry.max)
    end
  end
  if #todo > 0 then stow_tool("quill") end
  support.command("turn my register to contents", { "(?i)flip your deed register|contents page|already at the table of contents", "(?i)What were" })
  stow_register()
  log("wrote up " .. #todo .. " deed(s)")
end


-- Raw wood (log, branch, limb) becomes lumber: saw until "Finally you
-- complete sawing", scrape until "At last your work completes" (Braxa's
-- darkspine log, 2026-09-23; branches and limbs the same, Brachius 2026-11-15).
local function log_to_lumber(noun)
  noun = noun or "log"
  local cut = "cut my " .. noun .. " with my saw"
  local scrape = "scrape my " .. noun .. " with my drawknife"
  get_tool("saw")
  for _ = 1, 20 do
    local index, result = ask(cut, {
      "(?i)Finally you complete sawing", "(?i)Roundtime", "(?i)Sawing it further wouldn't be productive",
      "(?i)must be holding|What were",
    })
    if index == 1 or index == 3 then break end
    if index ~= 2 then stop(cut, result) end
    dr.wait_roundtime()
  end
  dr.wait_roundtime()
  stow_tool("saw")
  get_tool("drawknife")
  for _ = 1, 20 do
    local index, result = ask(scrape, {
      "(?i)At last your work completes", "(?i)Roundtime", "(?i)What did you want to scrape|What were|must be holding",
    })
    if index == 1 then break end
    if index ~= 2 then stop(scrape, result) end
    dr.wait_roundtime()
  end
  dr.wait_roundtime()
  stow_tool("drawknife")
end

-- Reclaims one metal deed (held): the piece ends up in hand, for the
-- crucible. Returns false and the roisaen when the deed is not ready yet; it
-- stays in hand for the caller to put back where it came from.
local function reclaim_held(noun)
  local where = tap_deed()
  if type(where) == "number" then
    return false, where
  end
  if where == "feet" then
    local index, result = ask("get " .. noun, { "(?i)You pick up|You get", "(?i)What were" })
    if index ~= 1 then stop("get " .. noun, result) end
  end
  return true
end

-- A pile of the type is in hand; `banked` says one is in the bag. Combines
-- them, cutting what goes over the max when the material can be cut, deeds
-- what reaches the max, and returns whether one is in the bag.
local function stack_pile(pile, banked)
  local mine, older = "my " .. pile.noun, "my second " .. pile.noun
  if not banked then
    if counted_pile(mine) >= pile.max then
      deed_held(pile)
      return false
    end
    put_away(mine)
    return true
  end
  fetch_pile(pile)
  local fetched, kept = counted_pile(mine), counted_pile(older)
  if fetched + kept > pile.max then
    if not pile.cuttable or fetched >= pile.max or kept >= pile.max then
      put_away(older)
      deed_held(pile)
      return true
    end
    -- Two full hands cannot take the scissors (Dehaka 2026-11-03: "You need
    -- a free hand"): the older pile goes down and comes straight back.
    put_away(older)
    local where = cut_held(pile, pile.max - kept)
    fetch_pile(pile)
    combine_piles(pile, pile.max - kept, kept)
    deed_held(pile)
    collect_excess(pile, where)
    put_away(mine)
    return true
  end
  combine_piles(pile, fetched, kept)
  if fetched + kept >= pile.max then
    deed_held(pile)
    return false
  end
  put_away(mine)
  return true
end
-- The piles of one type in the bag, down to one. Returns whether one is left.
local function gather_piles(pile, piles)
  local left = piles
  while left > 1 do
    fetch_pile(pile)
    left = left - 1
    if not stack_pile(pile, true) then left = left - 1 end
  end
  return left > 0
end
-- A type with nothing to merge: its piles go on deeds. A hide is one whole
-- skin and goes on a deed by itself.
local function clear_bag_piles(pile, piles)
  if pile.noun == "hide" then
    for _ = 1, piles do
      fetch_pile(pile)
      deed_held(pile)
    end
  elseif gather_piles(pile, piles) then
    fetch_pile(pile)
    deed_held(pile)
  end
end
---------------------------------------------------------------------------
-- Bag deeds (Brachius 2026-11-09): a deed in the duffel bag stays there until its
-- own material's turn; the register only ever gets a finished deed (one at
-- the max, or the last of its material). Nothing is filed to work from.
---------------------------------------------------------------------------
-- A deed that answered to the word but is another material, or one too fresh
-- to tap, waits in the crafting bag while this material is worked, then goes
-- back to the duffel bag.
local parked = {}
local discovered = {}
local function park_deed(word)
  local put = "put my deed in my " .. crafting_bag
  local index, result = ask(put, { "(?i)You put", "(?i)closed|What were|no room|too full|too heavy" })
  if index ~= 1 then stop(put, result) end
  parked[#parked + 1] = word
end
local function unpark()
  for _, word in ipairs(parked) do
    local get = "get " .. word .. " deed from my " .. crafting_bag
    local index, result = ask(get, { "(?i)You get", "(?i)What were" })
    if index ~= 1 then stop(get, result) end
    put_away("my deed")
  end
  parked = {}
end
-- The next deed of `group` from the bag, asked for by `word`, read off the
-- game's get line ("You get a deed for some fine electroweave cloth from
-- inside"): true and its form with the deed in hand, false when none is left.
local function next_bag_deed(group, word)
  for _ = 1, 300 do
    local get = "get " .. word .. " deed from my " .. bag
    local index, result = ask(get, { "(?i)You get (.+?) from inside", "(?i)What were you referring" })
    if index == 2 then return false end
    if index ~= 1 then stop(get, result) end
    local text = tostring(result.captures and result.captures[2] or "")
    local family, key, noun = classify(text)
    if family == group.family and group_id(family, key, noun) == group.id and noun ~= "hide" then return true, noun end
    park_deed(word)
    if family and REBUILT[family] and noun ~= "hide" then
      discovered[#discovered + 1] = { family = family, key = key, noun = noun, id = group_id(family, key, noun), word = word }
    end
  end
  error("deed-sort: more than 300 deeds answered to '" .. word .. "'", 0)
end
-- The bag's deeds by full name, in the bag's order (one RUMMAGE): each
-- { id, family, noun, word }. Grades are different materials ("you can only
-- combine like weights together", Brachius 2026-11-09), so thin, thick, fine,
-- heavy and plain farandine are five materials.
local function bag_deeds()
  local items = container_items("rummage my " .. bag)
  local deeds = {}
  for _, item in ipairs(items) do
    if is_deed(item) then
      local family, key, noun = classify(item)
      deeds[#deeds + 1] = { id = family and group_id(family, key, noun) or item, family = family, noun = noun,
                            word = material_word(key) }
    end
  end
  return deeds
end
local ORDINALS = { "first", "second", "third", "fourth", "fifth", "sixth", "seventh", "eighth", "ninth", "tenth",
                   "eleventh", "twelfth", "thirteenth", "fourteenth", "fifteenth", "sixteenth", "seventeenth",
                   "eighteenth", "nineteenth", "twentieth" }
-- The group's next deed by its place among the deeds answering to `word`
-- ("get third farandine deed"), checked on the get line. Returns true and the
-- form with it in hand; false when the bag has none of the group left; nil
-- when the ordinal cannot reach it (past twentieth) or the game gave another
-- deed (parked), and the caller falls back to asking deed by deed.
local function ordinal_bag_deed(group, word, deeds)
  local place, index = 0, nil
  for i, deed in ipairs(deeds) do
    if deed.word == word then
      place = place + 1
      if deed.id == group.id then index = i; break end
    end
  end
  if not index then return false end
  if place > #ORDINALS then return nil end
  local get = (place == 1 and "get " or ("get " .. ORDINALS[place] .. " ")) .. word .. " deed from my " .. bag
  local found, result = ask(get, { "(?i)You get (.+?) from inside", "(?i)What were you referring" })
  if found == 2 then return nil end
  if found ~= 1 then stop(get, result) end
  table.remove(deeds, index)
  local family, key, noun = classify(tostring(result.captures and result.captures[2] or ""))
  if family == group.family and group_id(family, key, noun) == group.id then return true, noun end
  park_deed(word)
  return nil
end
-- Every deed of the group in the bag, one at a time: `use` gets each one in
-- hand and returns the roisaen when it was too fresh to tap (still in hand).
-- A fresh one is parked to come back to, or filed on the last pass. Returns
-- the roisaen to wait (or nil) and how many deeds really were this material.
local function each_bag_deed(group, last, use)
  local wait, matched = nil, 0
  local function handle(noun, word)
    -- `use` returns true second when it filed the deed instead (a metal deed
    -- read as mixed, full or not certified pure): not counted, never tapped.
    local fresh, filed = use(noun)
    if filed then return end
    matched = matched + 1
    if fresh then
      wait = fresh
      if last then file_deed() else park_deed(word) end
    end
  end
  for _, word in ipairs(group.bag_words or {}) do
    local deeds = bag_deeds()
    local precise = true
    while precise do
      local got, noun = ordinal_bag_deed(group, word, deeds)
      if got == false then break end
      if got == nil then precise = false else handle(noun, word) end
    end
    -- Past twentieth, or a surprise: deed by deed, the rest parked.
    while not precise do
      local got, noun = next_bag_deed(group, word)
      if not got then break end
      handle(noun, word)
    end
  end
  unpark()
  return wait, matched
end

-- Metal in the bag, read before anything is tapped (Brachius 2026-12-01): every
-- deed of this metal is taken out and read. Mixed, full (210) or not
-- certified pure: into the register, untouched. Short and certified pure:
-- set aside and put back. Returns how many pure short deeds are in the bag.
local function screen_bag_metal(group)
  local pure_count = 0
  local mark = #discovered
  for _, word in ipairs(group.bag_words or {}) do
    for _ = 1, 300 do
      local got = next_bag_deed(group, word)
      if not got then break end
      local amount, _, mix, pure = held_card()
      local verdict = metal_verdict(amount, mix, pure)
      if verdict == "pure" then
        pure_count = pure_count + 1
        park_deed(word)
      else
        log("a " .. group.key .. " deed in the " .. bag .. " is " .. verdict .. (mix and (" (" .. mix .. ")") or "")
            .. " at " .. amount .. "; into the register untouched")
        file_deed()
      end
    end
  end
  unpark()
  -- Deeds of other materials met here are found again when they are tapped.
  for i = #discovered, mark + 1, -1 do discovered[i] = nil end
  return pure_count
end

-- One type, start to finish (Brachius 2026-11-04: a pile deeded and then wanted
-- back cannot be tapped for 9 roisaen): the piles in the bag, its short
-- deeds in the register and its deeds in the bag become one pile, one deed at
-- a time, and only then does the pile go on a deed. options: piles = its
-- piles in the bag; bag = its deeds in the bag; comeback = fresh deeds of the
-- type are waiting, so a pile stays in the bag for them; last = no coming
-- back, deed what is left. Returns the roisaen to wait when the type has more
-- to do, and whether a pile is still in the bag.
local function rebuild_type(group, entries, options)
  local has_log = false
  for _, entry in ipairs(entries) do
    local _, _, noun = classify(entry.text)
    if RAW_WOOD[noun] then has_log = true end
  end
  local piles = options.piles or 0
  if #entries + piles + (options.bag or 0) < 2 and not has_log and not options.comeback then return nil, false end
  local pile = pile_of(group.key, group.family == "wood" and "lumber" or group.noun, group.family)
  local banked = gather_piles(pile, piles)
  local wait = options.comeback and (RECLAIM_WAIT_MS / 60000) or nil
  -- The bag's deeds first (Alaint 2026-11-09): the short name says "cloth
  -- farandine" for thin, thick, heavy and plain alike, so only the get line
  -- says which are this material, and a register deed is pulled only when it
  -- has something to mix with (one pulled alone was tapped and deeded back).
  local fresh, matched = each_bag_deed(group, options.last, function(noun)
    local where = tap_deed()
    if type(where) == "number" then return where end
    if where == "feet" then
      support.command("get " .. noun, { "(?i)You pick up|You get", "(?i)What were" })
    end
    if RAW_WOOD[noun] then log_to_lumber(noun) end
    banked = stack_pile(pile, banked)
    return nil
  end)
  if fresh then wait = fresh end
  if #entries + matched + piles < 2 and not has_log and not options.comeback then
    if #entries > 0 then log(group.id .. ": nothing in the bag to mix with; its register deed stays") end
    entries = {}
  end
  for _, entry in ipairs(entries) do
    get_register()
    pull_page(entry.page)
    stow_register()
    local _, _, noun = classify(entry.text)
    local where = tap_deed()
    if type(where) == "number" then
      wait = where
      file_deed()
    else
      if where == "feet" then
        support.command("get " .. noun, { "(?i)You pick up|You get", "(?i)What were" })
      end
      if RAW_WOOD[noun] then log_to_lumber(noun) end
      banked = stack_pile(pile, banked)
    end
  end
  if banked and (options.last or not wait) then
    fetch_pile(pile)
    deed_held(pile)
    banked = false
  end
  return wait, banked
end

-- Metal: melt every piece of one pure metal into 210-volume ingots. One
-- look in the bag says which pieces of `metal` are there and in what form;
-- each is asked for by name ("get selatila shard"), never guessed.
-- One piece of `metal` out of the bag, checked by the game's own get line
-- ("You get a massive selatila shard from inside your duffel bag"): anything
-- else ("get silver ingot" can answer with a silversteel one) goes back and
-- the run stops, with nothing of it in the crucible.
local function fetch_piece(metal, form)
  local get = "get " .. metal .. " " .. form .. " from my " .. bag
  local index, result = ask(get, { "(?i)You get (.+?) from inside", "(?i)What were" })
  if index ~= 1 then stop(get, result) end
  local text = lower(result.captures and result.captures[2] or "")
  local got_metal, got_form = piece_metal(text)
  if got_metal ~= metal or got_form ~= form then
    put_away("my " .. form)
    error("deed-sort: STOPPED: asked for " .. metal .. " " .. form .. " and the game gave '" .. text
          .. "'; it is back in the " .. bag .. " and nothing of it went in the crucible", 0)
  end
end

-- Metal melts as it is tapped (Brachius 2026-12-01: Brachius's duffel bag took
-- a 183 platinum ingot and 25 nuggets, 318 volume, then said "That's too
-- heavy to go in there!" to a 151 ingot). The crucible is the second
-- container: each tapped piece goes straight in, a load of 210 is poured and
-- deeded at once, and the bag only ever holds what is left over between
-- loads (the rest of a cut ingot, a short pour waiting to be topped up, a
-- piece that did not fit), never the whole metal. One piece alone waits in
-- the bag until something comes to melt with it. The pieces of `metal` the
-- bag already holds (left from the first round) are found by one look; each
-- is asked for by name ("get selatila shard"), never guessed.
local function melter(metal)
  local queue = {}
  for _, item in ipairs(tidy_items()) do
    local piece, form = piece_metal(item)
    if piece == metal then queue[#queue + 1] = form end
  end
  if #queue > 0 then log(#queue .. " " .. metal .. " piece(s) in the " .. bag) end
  local finals = {}
  local pieces_in, volume_in = 0, 0
  local function deed_ingot()
    get_tool("packet")
    local push = "push my ingot with my packet"
    local index, result = ask(push, { "(?i)record it on a deed", "(?i)I don't think|What were" })
    if index ~= 1 then stop(push, result) end
    stow_tool("packet")
    file_deed()
  end
  local function to_bag(form)
    put_away("my " .. form)
    queue[#queue + 1] = form
  end
  -- An ingot out of the bag is analyzed in hand before it goes anywhere
  -- (Brachius 2026-12-01: only an ingot can be mixed; nuggets, lumps, bars,
  -- fragments, shards and tears are always pure). "get platinum ingot" takes
  -- whichever comes first, so every ingot is analyzed, tidy's own leftovers
  -- too. Only exactly "100.00% <this metal>" goes in the crucible; anything
  -- else goes on a deed and into the register untouched (the write-up notes
  -- its mix from the card), so it can never come back to a melt.
  local function ingot_pure()
    local analyze = "analyze my ingot"
    local index, result = ask(analyze, { "(?i)composed of:\\s*(.+?)\\.?\\s*$", "(?i)^\\s*Roundtime", "(?i)Analyze what|What were|You need" })
    if index == 3 or index == nil then stop(analyze, result) end
    local said = index == 1 and tostring(result.captures and result.captures[2] or "") or nil
    dr.wait_roundtime()
    if said and lower(mix_text(said)) == "100% " .. metal then return true end
    log("a " .. metal .. " ingot from the " .. bag .. " analyzes as " .. tostring(said or "no composition")
        .. "; it goes on a deed and into the register untouched, never melted")
    deed_ingot()
    return false
  end
  -- One piece out of the bag for the crucible: false when it was an ingot
  -- that is not pure and went on a deed instead.
  local function fetch(form)
    fetch_piece(metal, form)
    if form == "ingot" then return ingot_pure() end
    return true
  end
  -- `final` = nothing of this metal is left to melt. A short ingot poured
  -- before that goes back to the bag as one more piece, so the cutter tops it
  -- up to 210 later (Brachius 2026-11-15: platinum nuggets filled the
  -- crucible to 208, it was deeded, and the rest became a second deed of 72).
  -- Only the last ingot of a metal is deeded under 210.
  local function pour(final)
    if pieces_in == 0 then return end
    -- The last look before the stir: only this metal, and every piece that went in.
    crucible_holds(metal, pieces_in)
    local outcome = dr.activities.run("smelt", { argv = {} })
    if type(outcome) ~= "table" or outcome.ok ~= true then error("deed-sort: the smelt did not finish", 0) end
    -- The new ingot is in hand after the pour.
    local made = count_pile("my ingot") or volume_in
    pieces_in, volume_in = 0, 0
    if not final and made < CRUCIBLE_VOLUME then
      log("a " .. made .. " " .. metal .. " ingot goes back to the " .. bag .. " to be topped up")
      to_bag("ingot")
      return
    end
    finals[#finals + 1] = made
    deed_ingot()
  end
  -- One piece of the metal in hand, the other hand free: into the crucible,
  -- or what does not fit back to the bag. A full load is poured at once.
  local function place(form)
    -- An empty crucible before the first piece of every melt.
    if pieces_in == 0 then crucible_holds(metal, 0) end
    local volume = count_pile("my " .. form) or 0
    if volume_in + volume > CRUCIBLE_VOLUME or pieces_in + 1 > CRUCIBLE_PIECES then
      local room = CRUCIBLE_VOLUME - volume_in
      if room > 0 and pieces_in + 1 <= CRUCIBLE_PIECES and form == "ingot" then
        -- Cut what fits off this ingot (the cut piece is the second ingot).
        support.command("turn cutter to " .. room, { "(?i)You dial the device", "(?i)What were" })
        support.command("push my ingot with cutter", { "(?i)cuts the ingot", "(?i)I don't think|What were" })
        dr.wait_roundtime()
        support.command("put my second ingot in crucible", { "(?i)You put", "(?i)dangerous|What were" })
        to_bag("ingot")  -- the rest of the cut ingot
        pieces_in, volume_in = pieces_in + 1, CRUCIBLE_VOLUME
      elseif pieces_in > 0 then
        -- Back to the bag until the pour empties the crucible.
        to_bag(form)
      else
        put_away("my " .. form)
        log("a " .. metal .. " " .. form .. " is too big for the crucible; left in the " .. bag)
        return
      end
      pour(false)
      return
    end
    local put = "put my " .. form .. " in crucible"
    local index, result = ask(put, { "(?i)You put", "(?i)would be dangerous", "(?i)What were" })
    if index == 2 then
      if pieces_in > 0 then
        to_bag(form)
        pour(false)
      else
        put_away("my " .. form)
        log("the crucible refused a " .. metal .. " " .. form .. " on its own; left in the " .. bag)
      end
      return
    end
    if index ~= 1 then stop(put, result) end
    pieces_in, volume_in = pieces_in + 1, volume_in + volume
    if volume_in >= CRUCIBLE_VOLUME then pour(false) end
  end
  -- The bag's waiting pieces into the crucible, until none is left or one
  -- lies alone beside an empty crucible.
  local function drain()
    for _ = 1, 500 do
      if #queue == 0 or (pieces_in == 0 and #queue == 1) then return end
      local form = table.remove(queue, 1)
      if fetch(form) then place(form) end
    end
    error("deed-sort: " .. metal .. " went round more than 500 pieces; stopping", 0)
  end
  local self = {}
  -- How many pieces of the metal are out of their deeds (bag and crucible).
  function self.waiting() return #queue + pieces_in end
  function self.made() return #finals end
  -- A piece just tapped, in hand.
  function self.take(form)
    if pieces_in == 0 and #queue == 0 then
      to_bag(form)
      return
    end
    place(form)
    drain()
  end
  -- The end of the metal's turn. `final`: nothing more is coming, so what is
  -- melted is deeded whatever its size, and a piece left alone goes on a deed
  -- as it is, never smelted alone. Not final (fresh deeds still to come): the
  -- crucible is emptied and a short pour waits in the bag.
  function self.finish(final)
    drain()
    if pieces_in > 0 then
      pour(final)
    elseif final and #queue == 1 then
      local form = table.remove(queue, 1)
      fetch_piece(metal, form)
      finals[#finals + 1] = count_pile("my " .. form) or 0
      get_tool("packet")
      local push = "push my " .. form .. " with my packet"
      local index, result = ask(push, { "(?i)record it on a deed", "(?i)I don't think|What were" })
      if index ~= 1 then stop(push, result) end
      stow_tool("packet")
      file_deed()
    end
    return finals
  end
  return self
end

-- The deeds left in the bag once every material is done (a lone deed, stone,
-- bone, a hide, a fresh one): each is finished as it is and goes in the
-- register last. A deed of a material someone else keeps stays in the bag
-- for the next party (Brachius 2026-12-01: Brachius's tidy filed the fabric,
-- leather and wood deeds the party had missed). Then each of ours is asked
-- for by its own word from the rummage; one that turns out to be someone
-- else's (a shared word) is set aside and put back.
local function sweep_bag(others_keep)
  local items = tidy_items()
  local theirs = false
  for _, item in ipairs(items) do
    local family = is_deed(item) and classify(item) or nil
    if family and others_keep(family) then theirs = true end
  end
  if not theirs then
    for _ = 1, 300 do
      local index = ask("get deed from my " .. bag, { "(?i)You get", "(?i)What were you referring" })
      if index ~= 1 then return end
      file_deed()
    end
    return
  end
  for _, item in ipairs(items) do
    if is_deed(item) then
      local family, key = classify(item)
      if not (family and others_keep(family)) then
        local word = material_word(key)
        local get = "get " .. word .. " deed from my " .. bag
        local index, result = ask(get, { "(?i)You get (.+?) from inside", "(?i)What were you referring" })
        if index == 1 then
          local got = classify(tostring(result.captures and result.captures[2] or ""))
          if got and others_keep(got) then park_deed(word) else file_deed() end
        elseif index == 2 then
          log("'" .. item .. "' did not answer to '" .. word .. "'; it stays in the " .. bag)
        else
          stop(get, result)
        end
      end
    end
  end
  unpark()
end

local function run_tidy()
  clear_hands()
  parked, discovered = {}, {}
  -- Materials someone else keeps (data/zasele.yaml keepers) are theirs: their
  -- deeds stay in the bag for the next party and theirs in the register are
  -- left as they are (Brachius 2026-12-01).
  local loaded, party_keepers = pcall(load_party)
  local keepers = loaded and party_keepers or {}
  if not loaded then log("no keepers read (" .. tostring(party_keepers) .. "); every material is tidied") end
  local function others_keep(family)
    local keeper = family and keepers[family]
    return keeper ~= nil and lower(keeper) ~= lower(me)
  end
  local left_for = {}
  local function leave(family)
    left_for[family] = (left_for[family] or 0) + 1
  end
  -- 1. The register's deeds, grouped by material. Nothing is moved: a deed in
  -- the bag stays there until its material's turn (Brachius 2026-11-09).
  get_register()
  local deeds = read_contents()
  stow_register()
  local groups, order = {}, {}
  local function ensure_group(family, key, noun)
    local id = group_id(family, key, noun)
    local group = groups[id]
    if not group then
      group = { key = key, id = id, family = family, noun = noun, members = {}, bag = 0, bag_words = {} }
      groups[id] = group
      order[#order + 1] = id
    end
    return group
  end
  -- Deeds tidy does not know (no family word it recognizes) are left as they
  -- are and named at the end, never skipped in silence (Braxa 2026-11-15: 40
  -- branch and limb deeds sat untouched and unmentioned).
  local unknown = {}
  local function report_unknown()
    if #unknown == 0 then return end
    log(#unknown .. " deed(s) left as they are; tidy does not know what they are:")
    for _, text in ipairs(unknown) do log("  " .. text) end
  end
  local function add(entry)
    local family, key, noun = classify(entry.text)
    if not family then unknown[#unknown + 1] = "register page " .. tostring(entry.page) .. ": " .. tostring(entry.text) end
    if not family or not REBUILT[family] or others_keep(family) then return end
    entry.full = is_full(entry, family) or noun == "hide"
    if family == "metal" and mixed_note(entry.note) then
      entry.full = true
      log("register page " .. entry.page .. ": " .. entry.text .. " is noted mixed (" .. entry.note .. "); never touched")
    end
    local group = ensure_group(family, key, noun)
    group.members[#group.members + 1] = entry
  end
  for _, entry in ipairs(deeds) do add(entry) end
  local function add_word(group, word)
    for _, known in ipairs(group.bag_words) do if known == word then return end end
    group.bag_words[#group.bag_words + 1] = word
  end
  -- A bag deed by its full name ("a deed for some fine farandine cloth", from
  -- the rummage) goes with exactly its own material.
  local function add_bag_deed(item)
    local family, key, form = classify(item)
    if not family then unknown[#unknown + 1] = "in the " .. bag .. ": " .. tostring(item) end
    if family and others_keep(family) then leave(family); return end
    if not family or not REBUILT[family] or form == "hide" then return end
    local group = ensure_group(family, key, form)
    group.bag = group.bag + 1
    add_word(group, material_word(key))
  end

  -- What is in the bag: one look, and when it holds deeds one rummage for
  -- their full names. Its deeds, loose metal (a run that died after a tap,
  -- Brachius 2026-11-03: each metal with loose pieces is rebuilt too, with its
  -- deeds or on its own) and loose piles (below).
  local loose_metal, loose_piles, pile_types = {}, {}, {}
  for _, item in ipairs(tidy_items()) do
    if is_deed(item) then add_bag_deed(item) end
    local metal = piece_metal(item)
    if metal and not others_keep("metal") then loose_metal[metal] = (loose_metal[metal] or 0) + 1 end
    local family, key, noun = classify("a deed for " .. item)
    if not is_deed(item) and not others_keep(family) and ((family == "wood" and noun == "lumber") or family == "leather"
                              or (family == "cloth" and noun == "cloth")) then
      local id = group_id(family, key, noun)
      if not loose_piles[id] then
        loose_piles[id] = { key = key, noun = noun, family = family, count = 0 }
        pile_types[#pile_types + 1] = id
      end
      loose_piles[id].count = loose_piles[id].count + 1
    end
  end
  -- Loose metal in the bag is melted with its own metal (Brachius 2026-12-01):
  -- a mixed glaes ingot and a pure one are both "a glaes ingot", so every
  -- ingot out of the bag is analyzed first (the melter); other pieces are
  -- always pure.
  local function piles_of(id) return loose_piles[id] and loose_piles[id].count or 0 end
  for family, n in pairs(left_for) do
    log(n .. " " .. family .. " deed(s) in the " .. bag .. " are " .. tostring(keepers[family])
        .. "'s to keep; they stay in the " .. bag .. " for the next party")
  end

  -- A full deed is never touched, whatever its note says (Brachius 2026-11-04:
  -- "(75 --Braxa)" was tapped), and a fresh one is left until it can be: a
  -- deed that might be pulled is read off its own card first.
  -- Metal too (Brachius 2026-12-01): a deed out of the register loses its note,
  -- and a reclaimed 210 ingot cannot go straight back on a deed (the reclaim
  -- cooldown), so a full metal deed must never be tapped. Its card's Volume
  -- says so before anything is pulled; a 210 stays on its page.
  local to_read = {}
  for _, key in ipairs(order) do
    local group = groups[key]
    local short = {}
    for _, entry in ipairs(group.members) do
      if not entry.full then short[#short + 1] = entry end
    end
    local others = group.family == "metal" and (loose_metal[key] and 1 or 0) or piles_of(key)
    if #short + others + group.bag > 1 then
      for _, entry in ipairs(short) do
        local _, _, noun = classify(entry.text)
        if not RAW_WOOD[noun] then to_read[#to_read + 1] = { entry = entry, max = MAX[group.family], family = group.family } end
      end
    end
  end
  if #to_read > 0 then
    get_register()
    for _, reading in ipairs(to_read) do
      local entry = reading.entry
      local amount, fresh, mix, pure = card_info(entry.page)
      entry.amount = amount
      if reading.family == "metal" then
        -- A fresh metal deed is still handled at its tap, as before. Only a
        -- short certified-pure deed may be pulled; a 210, a mixed deed, or a
        -- card with neither line stays on its page.
        local verdict = metal_verdict(amount, mix, pure)
        if verdict ~= "pure" then
          entry.full = true
          log("register page " .. entry.page .. ": " .. entry.text .. " is " .. verdict
              .. (mix and (" (" .. mix .. ")") or "") .. " at " .. amount .. "; left as it is")
        end
      else
        entry.fresh = fresh
        if amount >= reading.max then entry.full = true end
      end
    end
    stow_register()
  end
  -- Lumber cuts like cloth now (Braxa 2026-11-15), so short lumber deeds of
  -- one wood are combined to exact 75s like every other material.

  -- 2. The plan. A loose pile with deeds of its type to merge goes with them,
  -- so it is deeded once, at the end; those types come first, after the piles
  -- with nothing to merge, to lighten the bag. A deed too fresh to tap is
  -- skipped, and waited for only when it has something to merge with.
  local merging, rest, merged = {}, {}, {}
  for _, key in ipairs(order) do
    local group = groups[key]
    local loose, fresh = {}, 0
    for _, entry in ipairs(group.members) do
      if entry.full then
        -- never touched
      elseif entry.fresh then
        fresh = fresh + 1
      else
        loose[#loose + 1] = entry
      end
    end
    local piles = piles_of(key)
    if group.family == "metal" then
      if #loose + group.bag > 1 or loose_metal[key] then rest[#rest + 1] = { group = group, loose = loose } end
    else
      local comeback = fresh > 0 and #loose + piles + fresh + group.bag > 1
      -- One raw wood deed (log, branch, limb) alone is still work: it becomes lumber.
      local raw = false
      for _, entry in ipairs(loose) do
        local _, _, noun = classify(entry.text)
        if RAW_WOOD[noun] then raw = true end
      end
      local has_work = #loose + piles + group.bag > 1 or comeback or (group.family == "wood" and raw)
      if has_work and (#loose > 0 or comeback or group.bag > 0) then
        local item = { group = group, loose = loose, piles = piles, comeback = comeback }
        if piles > 0 then
          merging[#merging + 1] = item
          merged[key] = true
        else
          rest[#rest + 1] = item
        end
      end
    end
  end
  -- A loose pile whose material word some bag deeds answer to waits: those
  -- deeds may be its material (Alaint 2026-11-09: 100 yards of thick ruazin
  -- wool beside "a cloth ruazin wool deed" of every grade), and it joins
  -- them when theirs is found; what is still loose at the end is deeded then.
  local deferred = {}
  local function waits_for_bag(loose)
    for _, gid in ipairs(order) do
      local group = groups[gid]
      if group.family == loose.family and group.bag > 0 and material_word(group.key) == material_word(loose.key) then return true end
    end
    return false
  end
  local function clear_piles(id)
    local loose = loose_piles[id]
    log("clearing " .. loose.count .. " loose " .. id .. " pile(s) from the " .. bag)
    clear_bag_piles(pile_of(loose.key, loose.noun, loose.family), loose.count)
  end
  for _, id in ipairs(pile_types) do
    if not merged[id] then
      if waits_for_bag(loose_piles[id]) then deferred[#deferred + 1] = id else clear_piles(id) end
    end
  end
  local pending = merging
  for _, item in ipairs(rest) do pending[#pending + 1] = item end
  if #pending == 0 then
    log("nothing to rebuild: every material has at most one loose deed")
    sweep_bag(others_keep)
    get_register()
    write_up()
    report_unknown()
    return { ok = true, status = "complete", rebuilt = 0 }
  end
  for _, item in ipairs(pending) do
    if item.group.family == "metal" then
      local lines = block("look")
      local crucible = false
      for _, line in ipairs(lines) do if has(line, "crucible") then crucible = true end end
      if not crucible then error("deed-sort: metal needs the crucible room of the Forging Society", 0) end
      break
    end
  end

  local rebuilt = 0
  local retry = {}
  for round = 1, 2 do
    local work = round == 1 and pending or retry
    retry = {}
    for _, item in ipairs(work) do
      local group, loose = item.group, item.loose
      log("rebuilding " .. group.key .. " " .. group.noun .. " (" .. #loose .. " deeds)")
      local not_ready = false
      local made_metal = false
      local stacked = group.family ~= "metal"
      local last = round == 2
      if stacked then
        local wait, banked = rebuild_type(group, loose, { piles = item.piles, bag = group.bag, comeback = item.comeback, last = last })
        not_ready = wait or false
        item.piles, item.comeback = banked and 1 or 0, false
      else
        -- Metal (Brachius 2026-12-01: a mixed ingot melted with a pure one would
        -- ruin years of work). Every bag deed of the metal is read before any
        -- is tapped; mixed, full or uncertified ones go in the register
        -- untouched. Then, only when two or more pure short deeds (or pieces
        -- left from the first round) are there to melt together, the bag's
        -- are tapped (each read again in hand) and each register deed is read
        -- once more right before its pull. Each tapped piece goes straight to
        -- the crucible (the melter). One too fresh goes back where it came from.
        local pure_bag = screen_bag_metal(group)
        local melt = melter(group.key)
        if #loose + pure_bag + melt.waiting() < 2 then
          if #loose + pure_bag > 0 then log(group.id .. ": one pure short deed and nothing to melt it with; it stays as it is") end
          -- One piece left from the first round goes on a deed as it is.
          melt.finish(true)
        else
          -- An empty crucible before any deed is tapped: a run that stopped
          -- mid-melt leaves its pieces there (the bag may be clean), and
          -- nothing more comes out of a deed on top of them.
          crucible_holds(group.key, 0)
          local fresh = each_bag_deed(group, last, function(noun)
            local amount, _, mix, pure = held_card()
            local verdict = metal_verdict(amount, mix, pure)
            if verdict ~= "pure" then
              log("a " .. group.key .. " deed in the " .. bag .. " is " .. verdict .. "; into the register untouched")
              file_deed()
              return nil, true
            end
            local ok, wait = reclaim_held(noun)
            if not ok then return wait end
            melt.take(noun)
            return nil
          end)
          if fresh and not last then not_ready = fresh end
          if #loose > 0 then get_register() end
          for _, entry in ipairs(loose) do
            local amount, _, mix, pure = card_info(entry.page)
            local verdict = metal_verdict(amount, mix, pure)
            if verdict ~= "pure" then
              stow_register()
              error("deed-sort: STOPPED: register page " .. entry.page .. " (" .. entry.text .. ") reads " .. verdict
                    .. " right before its pull; it stays where it is and nothing more is melted", 0)
            end
            pull_page(entry.page)
            stow_register()
            -- The piece this deed gives: one metal comes as ingots, shards and
            -- lumps alike (Brachius 2026-11-03: a selatila shard put away as
            -- "my ingot").
            local _, _, noun = classify(entry.text)
            local ok, wait = reclaim_held(noun or group.noun)
            if ok then
              melt.take(noun or group.noun)
            else
              if not last then not_ready = wait end
              file_deed()
            end
            get_register()
          end
          if #loose > 0 then stow_register() end
          -- The new deeds go straight into the register; the write-up at the
          -- end notes their amounts. With fresh deeds still to come, the
          -- crucible is emptied and a short pour waits in the bag.
          melt.finish(not not_ready)
        end
        made_metal = melt.made() > 0
      end
      if not_ready then
        log(group.key .. ": a deed is not ready for " .. tostring(not_ready) .. " roisaen; coming back to it")
        -- What is left over sits in the bag; retry this group after the others.
        retry[#retry + 1] = item
      elseif stacked or made_metal then
        rebuilt = rebuilt + 1
      end
      -- A material met in the bag under another's word: its own turn, when
      -- there is something to merge.
      local found_count = {}
      for _, found in ipairs(discovered) do
        found_count[found.id] = (found_count[found.id] or 0) + 1
      end
      for _, found in ipairs(discovered) do
        local known = groups[found.id]
        if known then
          add_word(known, found.word)
        elseif not others_keep(found.family) and found_count[found.id] + piles_of(found.id) + (loose_metal[found.id] and 1 or 0) > 1 then
          local fresh_group = ensure_group(found.family, found.key, found.noun)
          fresh_group.bag = found_count[found.id]
          add_word(fresh_group, found.word)
          work[#work + 1] = { group = fresh_group, loose = {}, piles = piles_of(found.id), comeback = false }
          if piles_of(found.id) > 0 then merged[found.id] = true end
        end
      end
      discovered = {}
    end
    if #retry > 0 and round == 1 then
      log("waiting " .. (RECLAIM_WAIT_MS / 60000) .. " minutes for the fresh deeds to become reclaimable")
      dr.wait_ms(RECLAIM_WAIT_MS)
      -- The pages moved: read the register again for the retry groups.
      get_register()
      local now = read_contents()
      for _, item in ipairs(retry) do
        item.loose = {}
        for _, entry in ipairs(now) do
          local family, key, noun = classify(entry.text)
          if family == item.group.family and group_id(family, key, noun) == item.group.id
              and not is_full(entry, family) then
            if family == "metal" then
              -- Only a short certified-pure deed (Brachius 2026-12-01).
              if not mixed_note(entry.note) then
                local amount, _, mix, pure = card_info(entry.page)
                if metal_verdict(amount, mix, pure) == "pure" then item.loose[#item.loose + 1] = entry end
              end
            elseif RAW_WOOD[noun] or card_amount(entry.page) < MAX[family] then
              item.loose[#item.loose + 1] = entry
            end
          end
        end
      end
      stow_register()
    end
  end
  for _, id in ipairs(deferred) do
    if not merged[id] then clear_piles(id) end
  end
  sweep_bag(others_keep)
  get_register()
  support.command("adjust my register", { "(?i)shuffle through the deed register", "(?i)What were" })
  dr.wait_roundtime()
  -- After ADJUST: it moves the pages.
  write_up()
  log("rebuilt " .. rebuilt .. " materials")
  report_unknown()
  return { ok = true, status = "complete", rebuilt = rebuilt }
end

---------------------------------------------------------------------------
local argv = support.argv(context)
local mode = lower(argv[1] or "run")
-- A stop handler cannot wait for answers: what the bag refuses stays in hand.
dr.activities.set_stop_handler(function()
  local hands = dr.hands() or {}
  for _, side in ipairs({ "right", "left" }) do
    local hand = hands[side] or {}
    if not hand.empty then
      local home = hand_home(hand)
      if home then
        dr.send("put my " .. lower(hand.noun) .. " in my " .. home)
      else
        dr.send("stow " .. side)
      end
    end
  end
end)
if mode == "run" or mode == "party" then return run_party() end
if mode == "tidy" then return run_tidy() end
for _, line in ipairs({
  ".deed-sort          the sorting party: everyone in the room takes a turn giving, accepts the rest (data/zasele.yaml)",
  ".deed-sort cascade  the same, started on every character at once",
  ".deed-sort tidy     at a Society hall: rebuild every material into full-size deeds and write them up",
}) do dr.log(line) end
return { ok = true, status = "help" }
