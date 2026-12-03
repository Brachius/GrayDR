-- deed-data -- the deed steps deed-sort and matfetch both use (moved out of
-- deed-sort unchanged, Brachius 2026-12-01): material names, the register
-- (contents, pull, file, cards, notes), tap, count, mark and cut, combine,
-- push onto a deed, and the crucible look. Not an activity: each script
-- loads it once per run,
--   local D = assert(loadfile(dr.paths.scripts .. "/activities/deed-data.lua", "t"))()({ name = "matfetch" })
-- so nothing is held between runs. `name` starts every log line and stop;
-- `doer` names who needs the hall or the crucible ("tidy" for deed-sort).
-- Every game call goes through dr.activity_support at call time, never a
-- copy taken at load, so the test probes' fakes are always the ones called.

return function(options)
  options = options or {}
  local NAME = tostring(options.name or "deeds")
  local DOER = tostring(options.doer or NAME)
  local support = dr.activity_support
  local crafting = dr.crafting

  local function log(text) dr.log("[" .. NAME .. "] " .. text) end
  local function setting(id, default) return support.setting(id, default) end
  local function lower(s) return string.lower(tostring(s or "")) end
  local function has(text, word) return string.find(lower(text), lower(word), 1, true) ~= nil end

  local me = tostring(dr.character() or "")
  local bag = setting("activities.zasele_deed_container", "duffel bag")
  local crafting_bag = crafting.bag()
  local MAX = { wood = 75, leather = 100, cloth = 400, metal = 210 }
  local CRUCIBLE_PIECES, CRUCIBLE_VOLUME = 22, 210
  local RECLAIM_WAIT_MS = 9 * 60 * 1000

  ---------------------------------------------------------------------------
  -- Families and keepers.
  ---------------------------------------------------------------------------
  local FAMILY_WORDS = {
    { "lumber", "wood" }, { "log", "wood" }, { "branch", "wood" }, { "limb", "wood" },
    { "leather", "leather" }, { "hide", "leather" },
    { "cloth", "cloth" }, { "fibers", "cloth" }, { "ingot", "metal" }, { "lump", "metal" },
    { "bar", "metal" }, { "nugget", "metal" }, { "fragment", "metal" }, { "shard", "metal" },
    { "tear", "metal" }, { "boulder", "stone" }, { "rock", "stone" }, { "bone", "bone" },
  }
  -- "a deed for some fine electroweave cloth" -> family, material key, noun
  local function classify(deed_text)
    local text = lower(deed_text)
    local caps = dr.captures("deed for (?:some |an? )?(.+?)\\s*(?:\\(.*\\))?\\s*$", text)
    local name = caps and caps[2] or text
    for _, pair in ipairs(FAMILY_WORDS) do
      if dr.match("\\b" .. pair[1] .. "s?\\b", name) then
        local noun = pair[1]
        -- material key: the name without its form word ("lelori lumber" -> "lelori",
        -- "fine electroweave cloth" -> "fine electroweave", "darkspine log" -> "darkspine")
        local key = dr.captures("^(.*?)\\s*\\b" .. noun .. "s?\\b", name)
        key = key and key[2] or name
        -- The size is not the material: "a large selatila shard" and "a huge
        -- selatila shard" are both selatila (Brachius's register, 2026-11-03).
        local sized = dr.captures("^(?:medium|large|huge|massive)\\s+(.+)$", key)
        if sized then key = sized[2] end
        return pair[2], key, noun
      end
    end
    return nil, name, nil
  end
  -- Raw wood: a log, branch or limb becomes lumber the same way, saw then
  -- drawknife (Brachius 2026-11-15: branches and limbs "cut into lumber the exact
  -- same way as a log"; Braxa's register held 40 of them that tidy skipped).
  local RAW_WOOD = { log = true, branch = true, limb = true }
  -- One type: lumber and logs of a wood go together (a log becomes lumber), one
  -- metal whatever its form; leather, hide and cloth stay apart.
  local function group_id(family, key, noun)
    if family == "leather" or family == "cloth" then return key .. " " .. noun end
    return key
  end
  local REBUILT = { wood = true, leather = true, cloth = true, metal = true }
  -- The word the game answers to for a material: the material's own name, its
  -- last word, never a trailing form word ("get wool deed" and "get wool cloth"
  -- find nothing; "get ruazin deed" gets "a deed for some thick ruazin wool
  -- cloth", Alaint 2026-11-09; "get weave deed" finds nothing and "get
  -- imperial deed" gets "a deed for some thick Imperial weave cloth",
  -- Alaint/Braxa/Dehaka 2026-11-15; Brachius: "always use the noun that is the
  -- material's name. Not skin, leather, etc."). A one-word name is kept as it
  -- is. Hyphenated names are one word ("get puffy-white leather" works).
  local FORM_WORDS = { wool = true, weave = true, skin = true, pelt = true, hide = true, fur = true, leather = true }
  local function material_word(text)
    local words, cursor, s = {}, 1, lower(text)
    while cursor <= #s do
      local space = string.find(s, " ", cursor, true)
      local word = string.sub(s, cursor, (space or (#s + 1)) - 1)
      if word ~= "" then words[#words + 1] = word end
      cursor = space and (space + 1) or (#s + 1)
    end
    while #words > 1 and FORM_WORDS[words[#words]] do words[#words] = nil end
    return words[#words] or s
  end

  ---------------------------------------------------------------------------
  -- Game helpers.
  ---------------------------------------------------------------------------
  local function ask(command, patterns, timeout_ms)
    local result = support.command(command, patterns, { timeout_ms = timeout_ms or 15000 })
    if result.reason ~= "match" then return nil, result end
    return result.pattern_index, result
  end
  local function stop(what, result)
    local seen = {}
    for _, line in ipairs((result and result.lines) or {}) do seen[#seen + 1] = "  | " .. tostring(line) end
    error(NAME .. ": " .. what .. " got no known answer (" .. tostring(result and result.reason)
          .. "). Lines seen:\n" .. table.concat(seen, "\n"), 0)
  end
  -- The register read through the shared door: it ends on the prompt AFTER the
  -- answer's own first line, so a prompt left over from the page turn cannot
  -- end it with no card (Brachius 2026-11-09: "read my register" saw only ">"
  -- and the glaes card with "Volume: 20" came after the stop). A card starts
  -- "A deed for an agonite ingot reads:", the contents "Stored Deeds:".
  local CARD_START = "(?i)^\\s*An? deed for .+ reads:"
  local CONTENTS_START = "(?i)^\\s*Stored Deeds:"
  local function read_register(known_start)
    local result = dr.commands.read("read my register", known_start,
                                    { maximum_buffer_characters = 65536, maximum_diagnostic_lines = 400 })
    return result.lines or {}, result
  end
  local function block(command, timeout_ms)
    local result = dr.command(command, {}, { complete_on_prompt = true, timeout_ms = timeout_ms or 15000,
                                              maximum_buffer_characters = 65536, maximum_diagnostic_lines = 400 })
    return result.lines or {}, result
  end
  local function put_away(reference)
    local index, result = ask("put " .. reference .. " in my " .. bag, { "(?i)You put", "(?i)closed", "(?i)What were|no room|too full", "(?i)too heavy to go in there" })
    if index == 2 then error(NAME .. ": the " .. bag .. " is closed; open it and restart", 0) end
    if index == 4 then error(NAME .. ": " .. reference .. " is too heavy to go in the " .. bag .. "; empty the bag and restart", 0) end
    if index ~= 1 then stop("put " .. reference .. " in my " .. bag, result) end
  end
  -- One look in the bag: every item on its "you see" line, lowercased, split
  -- on ", " and the list's last " and a/an/some/the " (trading-train's split).
  -- The second result says whether the game answered at all: a look with
  -- neither line is never read as empty. RUMMAGE lists the same things by their
  -- full names, grade and all, in the bag's own order ("You rummage through a
  -- heavy burlap duffel bag and see some thick ruazin wool cloth, a deed for
  -- some farandine cloth, a deed for some fine farandine cloth, ...", Alaint
  -- 2026-11-09).
  local function container_items(command)
    local rummage = string.find(lower(command), "rummage", 1, true) == 1
    local start = rummage and "(?i)^\\s*You rummage through .+ and see "
                           or "(?i)^\\s*(?:In the .+ you see|There is nothing in there)"
    local looked = dr.commands.read(command, start, {
      failure = "(?i)I could not find what you were referring to|What were you referring to",
      maximum_diagnostic_lines = 400,
      maximum_buffer_characters = 65536,
    })
    local contents, answered, marker = "", false, rummage and " and see " or " you see "
    for _, line in ipairs(looked.lines or {}) do
      if rummage and dr.match("(?i)^\\s*You rummage through .+ and see ", tostring(line)) then contents, answered = lower(line), true end
      if not rummage and dr.match("(?i)^\\s*In the .+ you see ", tostring(line)) then contents, answered = lower(line), true end
      if dr.match("(?i)^\\s*There is nothing in there", tostring(line)) then answered = true end
    end
    local at = string.find(contents, marker, 1, true)
    if not at then return {}, answered end
    local body, items, cursor = string.sub(contents, at + #marker), {}, 1
    if string.sub(body, -1) == "." then body = string.sub(body, 1, -2) end
    while cursor <= #body do
      local comma = string.find(body, ", ", cursor, true)
      items[#items + 1] = string.sub(body, cursor, (comma or (#body + 1)) - 1)
      cursor = comma and (comma + 2) or (#body + 1)
    end
    local last = items[#items]
    if last then
      local split
      for _, joiner in ipairs({ " and a ", " and an ", " and some ", " and the " }) do
        local j = string.find(last, joiner, 1, true)
        if j and (split == nil or j < split) then split = j end
      end
      if split then
        items[#items] = string.sub(last, 1, split - 1)
        items[#items + 1] = string.sub(last, split + 5)
      end
    end
    return items, true
  end
  local function bag_items() return (container_items("look in my " .. bag)) end
  -- Tidy's view of the bag: a look says whether it is empty; anything in it
  -- and the rummage lists it all (a look stops at "and a lot of other stuff",
  -- Brachius 2026-11-09), by full name and in the bag's order.
  local function tidy_items()
    local looked = bag_items()
    if #looked == 0 then return looked end
    return (container_items("rummage my " .. bag))
  end
  -- In a bag a deed is listed by its short name, "a ingot selatila deed"
  -- (Brachius's look, 2026-11-03), not "a deed for a selatila ingot".
  local function is_deed(item) return dr.match("^(?:an? |some |the )?deed\\b|\\bdeeds?$", item) and true or false end
  -- A loose metal piece on the bag's list: "a huge kertig tear" -> "kertig",
  -- "tear" (the size dropped, as classify does); nil for anything else.
  local function piece_metal(item)
    if is_deed(item) then return nil end
    local caps = dr.captures("^(?:an? |some |the )?(?:(?:medium|large|huge|massive) )?(.+?)\\s+(ingot|lump|bar|nugget|fragment|shard|tear)s?$", item)
    if not caps then return nil end
    return caps[2], caps[3]
  end

  -- The crucible (Brachius 2026-11-09: "you NEVER put anything but the same metal
  -- type in the crucible ... that would be catastrophic"). Every piece going in
  -- is named by the game's own get line, and the crucible is looked at before
  -- the first piece (it must be empty) and before every smelt (every piece in
  -- it must be this one metal). Anything else is a hard stop before the stir.
  local function crucible_holds(metal, expected)
    local items, answered = container_items("look in crucible")
    if not answered then error(NAME .. ": no answer to 'look in crucible'; stopped before the crucible was used", 0) end
    if expected == 0 and #items > 0 then
      error(NAME .. ": the crucible is not empty (" .. table.concat(items, ", ")
            .. "); empty it by hand before " .. DOER .. " melts " .. metal, 0)
    end
    for _, item in ipairs(items) do
      if piece_metal(item) ~= metal then
        error(NAME .. ": STOPPED BEFORE SMELTING: the crucible holds " .. item .. ", which is not " .. metal
              .. " (" .. table.concat(items, ", ") .. "); take it out by hand", 0)
      end
    end
    if #items ~= expected then
      error(NAME .. ": STOPPED BEFORE SMELTING: " .. expected .. " " .. metal .. " piece(s) went in but the crucible shows "
            .. #items .. " (" .. table.concat(items, ", ") .. ")", 0)
    end
  end

  local function stow_tool(name)
    support.command("put my " .. name .. " in my " .. crafting_bag, { "(?i)You put", "(?i)What were" })
  end
  local function get_tool(name)
    local index = ask("get my " .. name .. " from my " .. crafting_bag, { "(?i)You get", "(?i)What were you referring|should untie" })
    if index ~= 1 then
      -- On a belt: the crafting library knows which one.
      local belt = crafting.belt()
      if belt and crafting.get_crafting_item(name, belt, true) then return end
      error(NAME .. ": no " .. name .. " in the " .. crafting_bag .. " or on a belt", 0)
    end
  end

  -- Where a held thing belongs (Brachius 2026-11-04: a dead run stowed Braxa's
  -- lumber in the backpack and Dehaka's leather in the carryall). Material and
  -- deeds go to the deed bag, tools to the crafting bag; nil = not ours.
  local TOOLS = { saw = true, drawknife = true, scissors = true, packet = true, quill = true, register = true }
  local MATERIALS = { deed = true }
  for _, pair in ipairs(FAMILY_WORDS) do MATERIALS[pair[1]] = true end
  local function hand_home(hand)
    local noun = lower(hand.noun)
    if MATERIALS[noun] then return bag end
    if TOOLS[noun] then return crafting_bag end
    return nil
  end

  local function get_register()
    local index = ask("get my register from my " .. crafting_bag, { "(?i)You get", "(?i)What were you referring|already holding" })
    if index ~= 1 then error(NAME .. ": no deed register in the " .. crafting_bag, 0) end
  end
  local function stow_register()
    support.command("put my register in my " .. crafting_bag, { "(?i)You put", "(?i)What were" })
  end

  -- { {page=, family=, text=, note=}, ... } from the contents page.
  local function read_contents()
    support.command("turn my register to contents", { "(?i)flip your deed register|contents page|already at the table of contents", "(?i)What were|must be holding" })
    local lines = read_register(CONTENTS_START)
    local deeds = {}
    for _, line in ipairs(lines) do
      local caps = dr.captures("^\\s*(\\d+) -- \\[(\\w+)\\]\\s+(a deed for .*?)\\s*(?:\\((.*)\\))?\\s*$", tostring(line))
      if caps then
        deeds[#deeds + 1] = { page = tonumber(caps[2]), family = lower(caps[3]), text = caps[4],
                              note = caps[5] or "" }
      end
    end
    return deeds
  end

  local function pull_page(page)
    support.command("turn my register to page " .. page, { "(?i)flip your deed register|already on page", "(?i)What were|no such page" })
    local index, result = ask("pull my register", { "(?i)You remove a deed", "(?i)nothing|blank|What were" })
    if index ~= 1 then stop("pull my register (page " .. page .. ")", result) end
  end

  local function file_deed()
    get_register()
    support.command("turn my register to contents", { "(?i)flip your deed register|contents page|already at the table of contents", "(?i)What were" })
    local index, result = ask("put my deed in my register", { "(?i)You place", "(?i)already a deed|What were|full" })
    if index ~= 1 then stop("put my deed in my register", result) end
    stow_register()
  end

  -- The amount on a deed's own card, register in hand: Amount (wood), Yards
  -- (leather, cloth) or Volume (metal). The second result is the roisaen left
  -- on a fresh deed ("You think it will still take another 9 roisaen before
  -- the item is ready for reclaiming"), nil when it can be tapped now.
  -- Mixed metal (Brachius 2026-12-01: melting a mixed ingot with a pure one "would
  -- be catastrophic and could erase years of work"). Every metal card Brachius
  -- read that day says one of two things: "This ingot is certified pure by the
  -- MAMAS Company." or "The metal appears to be composed of: 67.00% glaes, and
  -- 32.99% oravir." Pure is only ever the first line; a card with neither is
  -- never touched.
  local MIX_LINE = "(?i)^\\s*The metal appears to be composed of:\\s*(.+?)\\.?\\s*$"
  local PURE_LINE = "certified pure"
  -- "67.00% glaes, and 32.99% oravir" -> "67% glaes 32.99% oravir" (Brachius's own
  -- note on page 25); the game's own words when a part is not "N% name".
  local function mix_text(said)
    local parts, rest = {}, said
    for _ = 1, 20 do
      local at = string.find(rest, ",", 1, true)
      local part = at and string.sub(rest, 1, at - 1) or rest
      local bits = dr.captures("^\\s*(?:and\\s+)?([0-9.]+)%\\s*(.+?)\\s*$", part)
      if not bits then return said end
      local number, value = bits[2], tonumber(bits[2])
      if value and value == math.floor(value) then number = string.format("%d", value) end
      parts[#parts + 1] = number .. "% " .. bits[3]
      if not at then return table.concat(parts, " ") end
      rest = string.sub(rest, at + 1)
    end
    return said
  end
  -- A card's lines: the amount, the roisaen left on a fresh deed, the mix
  -- (nil when the card shows none) and whether it says certified pure.
  local function card_facts(lines)
    local amount, fresh, mix, pure = nil, nil, nil, false
    for _, line in ipairs(lines) do
      local text = tostring(line)
      local caps = dr.captures("^\\s*(?:Amount|Yards|Volume):\\s*(\\d+)", text)
      if caps and amount == nil then amount = tonumber(caps[2]) end
      local left = dr.captures("(?i)take another (\\d+) roisaen", text)
      if left then fresh = tonumber(left[2]) end
      local mixed = dr.captures(MIX_LINE, text)
      if mixed then mix = mix_text(mixed[2]) end
      if has(text, PURE_LINE) then pure = true end
    end
    return amount, fresh, mix, pure
  end
  -- What tidy may do with a metal deed: "pure" (short and certified pure: it
  -- may be tapped and melted), "full" (210), "mixed", or "unknown" (neither
  -- line on the card). Only "pure" is ever tapped.
  local function metal_verdict(amount, mix, pure)
    if mix then return "mixed" end
    if not pure then return "unknown" end
    if (amount or 0) >= MAX.metal then return "full" end
    return "pure"
  end
  -- A note that names a mix (Brachius's "67% glaes 32.99% oravir", or tidy's
  -- "2/210 mixed ..."): that deed is never pulled, whatever its card says.
  local function mixed_note(note) return has(note, "%") or has(note, "mixed") end

  -- The register's open page card, register in hand.
  local function card_info(page)
    local turn = "turn my register to page " .. page
    local index, result = ask(turn, { "(?i)flip your deed register|already on page", "(?i)What were|no such page" })
    if index ~= 1 then stop(turn, result) end
    local lines, card = read_register(CARD_START)
    local amount, fresh, mix, pure = card_facts(lines)
    if amount == nil then stop("read my register (page " .. page .. "): no amount on the card", card) end
    return amount, fresh, mix, pure
  end
  local function card_amount(page)
    local amount, fresh = card_info(page)
    return amount, fresh
  end

  -- The deed in hand, read before it is tapped (Brachius 2026-12-01: "read my
  -- deed" shows the same card as the register page).
  local function held_card()
    local result = dr.commands.read("read my deed", CARD_START,
                                    { maximum_buffer_characters = 65536, maximum_diagnostic_lines = 400 })
    local amount, fresh, mix, pure = card_facts(result.lines or {})
    if amount == nil then stop("read my deed: no amount on the card", result) end
    return amount, fresh, mix, pure
  end

  -- The last step, register in hand (Brachius 2026-11-03): every deed with no note
  -- gets its quantity and the max, "3/210", read off the deed's own card. Stone,
  -- bone, log and hide deeds have no max here and stay blank.
  local function write_note(text)
    local write = "write " .. text
    local wrote, answer = ask(write, { "(?i)You write|studiously write", "(?i)can't write|must specify|What were" })
    if wrote ~= 1 then stop(write, answer) end
  end
  -- The open page's card lines, register in hand (no page turn).
  local function open_page_lines() return (read_register(CARD_START)) end

  -- Tap the held deed at a hall. Returns "hand", "feet" or the roisaen to wait.
  -- Under a roisan left the game says "should be available ... any moment now"
  -- (Braxa 2026-11-04): the deed stays in hand and is tapped again, for about
  -- two minutes; after that it counts as one more roisan to wait.
  local function tap_deed()
    for _ = 1, 12 do
      local index, result = ask("tap my deed", {
        "(?i)You pick up the", "(?i)rests safely at your feet",
        "(?i)for another (\\d+) roisaen", "(?i)redeemable only in one of the Crafting Society Halls|What were",
        "(?i)any moment now",
      }, 20000)
      if index == 1 then return "hand" end
      if index == 2 then return "feet" end
      if index == 3 then return tonumber(result.captures and result.captures[2]) or 9 end
      if index == 4 then error(NAME .. ": " .. DOER .. " must run inside a Crafting Society hall", 0) end
      if index ~= 5 then stop("tap my deed", result) end
      dr.wait_ms(10000)
    end
    return 1
  end

  -- Amount in the held pile of `noun` ("count my <noun>").
  local function count_pile(reference)
    local index, result = ask("count " .. reference, {
      "(?i)You count out (\\d+)", "(?i)About (\\d+) volumes? of (?:material|metal)", "(?i)What were|I could not find",
    })
    if index == 1 or index == 2 then return tonumber(result.captures and result.captures[2]) or 0 end
    return nil
  end

  -- Piles by name (Brachius 2026-11-04): lumber, leather and cloth all go one way.
  -- The bag cannot carry much ("That's too heavy to go in there!") and a bare
  -- "get leather" takes whatever is on top (Dehaka: puffy-white into the
  -- shadowleaf), so each type is done alone, asked for by name, with one pile of
  -- it in the bag at most and every deed filed at once. With two piles in hand
  -- "my leather" is the one picked up last and "my second leather" the older
  -- one (Dehaka: "count my second leather" said 93 for the shadowleaf held).
  -- Lumber cuts like cloth (Braxa 2026-11-15): "mark my lumber at 1" -> "You
  -- count out 1 lengths of lumber and mark two portions of string for
  -- repackaging it with."; "cut my lumber with my scissors" -> "You carefully
  -- cut apart 1 length from the lumber pile and place the excess in your plated
  -- backpack."
  local function pile_of(key, noun, family)
    return { word = material_word(key), noun = noun, max = MAX[family], cuttable = true }
  end
  local function fetch_pile(pile)
    local get = "get " .. pile.word .. " " .. pile.noun .. " from my " .. bag
    local index, result = ask(get, { "(?i)You get", "(?i)What were" })
    if index ~= 1 then stop(get, result) end
  end
  local function counted_pile(reference)
    local amount = count_pile(reference)
    if amount == nil then error(NAME .. ": could not count " .. reference, 0) end
    return amount
  end
  -- The pile in hand goes on a deed and the deed into the register.
  local function deed_held(pile)
    get_tool("packet")
    local push = "push my " .. pile.noun .. " with my packet"
    local index, result = ask(push, { "(?i)record it on a deed", "(?i)I don't think|What were" })
    if index ~= 1 then stop(push, result) end
    stow_tool("packet")
    file_deed()
  end
  local function combine_piles(pile, first_amount, second_amount)
    local combined = ask("combine", { "(?i)You combine", "(?i)too large|already full|You fumble around with the", "(?i)must be holding" })
    if combined ~= 1 then
      error(NAME .. ": combine refused with " .. first_amount .. " + " .. second_amount .. " " .. pile.noun, 0)
    end
  end
  -- One pile in hand, the other hand free: cuts it down to `amount` and returns
  -- where the excess landed, "feet" or a container.
  local function cut_held(pile, amount)
    get_tool("scissors")
    local mark = "mark my " .. pile.noun .. " at " .. amount
    local marked, marking = ask(mark, { "(?i)You count out|mark it for cutting", "(?i)How much|What were" })
    if marked ~= 1 then stop(mark, marking) end
    local cut = "cut my " .. pile.noun .. " with my scissors"
    local sliced, result = ask(cut, { "(?i)You carefully cut", "(?i)must be holding|What were" })
    if sliced ~= 1 then stop(cut, result) end
    local said = tostring(result.text or result.match or "")
    local where = nil
    if has(said, "at your feet") then
      where = "feet"
    else
      local into = dr.captures("(?i)excess in your (?:\\S+ )*(\\S+?)\\.", said)
      if into then where = into[2] end
    end
    if where == nil then stop(cut .. ": where the excess went", result) end
    local belt = crafting.belt()
    if belt then crafting.stow_crafting_item("scissors", belt) else stow_tool("scissors") end
    return where
  end
  local function collect_excess(pile, where)
    local get = where == "feet" and ("get " .. pile.noun)
      or ("get " .. pile.word .. " " .. pile.noun .. " from my " .. where)
    local index, result = ask(get, { "(?i)You get|You pick up", "(?i)What were" })
    if index ~= 1 then stop(get, result) end
  end

  return {
    log = log, setting = setting, lower = lower, has = has,
    me = me, bag = bag, crafting_bag = crafting_bag, MAX = MAX,
    CRUCIBLE_PIECES = CRUCIBLE_PIECES, CRUCIBLE_VOLUME = CRUCIBLE_VOLUME, RECLAIM_WAIT_MS = RECLAIM_WAIT_MS, FAMILY_WORDS = FAMILY_WORDS,
    classify = classify, RAW_WOOD = RAW_WOOD, group_id = group_id, REBUILT = REBUILT,
    FORM_WORDS = FORM_WORDS, material_word = material_word, ask = ask, stop = stop,
    CARD_START = CARD_START, CONTENTS_START = CONTENTS_START, read_register = read_register, block = block,
    put_away = put_away, container_items = container_items, bag_items = bag_items, tidy_items = tidy_items,
    is_deed = is_deed, piece_metal = piece_metal, crucible_holds = crucible_holds, stow_tool = stow_tool,
    get_tool = get_tool, TOOLS = TOOLS, MATERIALS = MATERIALS, hand_home = hand_home,
    get_register = get_register, stow_register = stow_register, read_contents = read_contents, pull_page = pull_page,
    file_deed = file_deed, MIX_LINE = MIX_LINE, PURE_LINE = PURE_LINE, mix_text = mix_text,
    card_facts = card_facts, metal_verdict = metal_verdict, mixed_note = mixed_note, card_info = card_info,
    card_amount = card_amount, held_card = held_card, write_note = write_note, open_page_lines = open_page_lines,
    tap_deed = tap_deed, count_pile = count_pile, pile_of = pile_of, fetch_pile = fetch_pile,
    counted_pile = counted_pile, deed_held = deed_held, combine_piles = combine_piles, cut_held = cut_held,
    collect_excess = collect_excess,
  }
end
