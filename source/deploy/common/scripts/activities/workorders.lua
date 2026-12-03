-- workorders -- direct behavioral port of dr-scripts workorders.lic.
--
-- Coordinator: requests a work order from the discipline NPC, buys stock,
-- runs the per-discipline crafting activity per item, bundles into the
-- logbook, turns it in, and optionally repairs tools. All eight Lich
-- disciplines are ported structurally; a discipline whose crafting
-- activity has not been ported yet stops with a clear error naming it.
-- Currently runnable end-to-end: tailoring (sew/knit via the sew port).
--
-- GrayDR plumbing differences (behavior preserved):
--  * Delegated scripts run via dr.activities.run in this coroutine.
--  * Lich Flags become watches; UserVars.immune_list lives in dr.vars.
--  * Crafting/recipe/town facts come from lib/44-crafting-data.lua and
--    lib/47-recipe-data.lua (offline conversions, game room numbers).
--  * workorders.lic swaps hands before carving when @noun is nil (an
--    always-true regex); ported as "swap when right hand is full".

local context = ... or {}
local support = dr.activity_support
local crafting = dr.crafting

-- Run fn with the graceful checkpoint suppressed, releasing it even when
-- fn throws: a span that must not be cut in half. Kept LOCAL on purpose --
-- a running master-train holds its old libs until it restarts, so a
-- hot-dropped activity must not depend on a new shared-lib function.
-- Keep the span as SMALL as the damage requires: one that also covers the
-- set-up swallows a stop that arrived before any work began and starts a
-- whole piece anyway (shaping, live 2026-09-19).
local function without_graceful_break(fn)
  support.suppress_graceful_checkpoint(true)
  local ok, result = pcall(fn)
  support.suppress_graceful_checkpoint(false)
  if not ok then error(result, 0) end
  return result
end
local data = dr_crafting_data

-- THE CRAFTING RECORD (Brachius, 2026-09-20/21). One entry in the character's
-- persistent store saying only that a piece is IN PROGRESS and who owns
-- it: the activity, the discipline, the script doing the strokes, the
-- recipe and its noun, the material, the logbook, the mode and the room
-- it started in. It is written by the crafting script right before its
-- first irreversible send and cleared here only after the logbook is put
-- away following the bundle. It never records PROGRESS (finished, where):
-- the drop can land one command after anything written down, so the state
-- of the piece is read from the GAME when the character comes back (the
-- check below), through the piece's own printed name - the game says
-- "unfinished" until the finishing line and drops it after. Nothing else
-- may bundle, fetch or guess a piece; with no record workorders bundles
-- NOTHING (the old bag probe pulled Matza's tool needles out every cycle
-- and Jang's finished sieve spun the grindstone for 2.5 days). Kept LOCAL
-- on purpose: a running master-train holds its old libs until it restarts.
local RECORD_KEY = "craft_in_progress"

local function record_get()
  local record = dr.vars.get(RECORD_KEY)
  if type(record) ~= "table" then return nil end
  return record
end

local function record_clear()
  local ok, why = dr.vars.set(RECORD_KEY, nil)
  if ok ~= true then
    error("FATAL: the crafting record could not be cleared: "
      .. tostring(why), 0)
  end
end

local ARTICLES = { a = true, an = true, some = true, the = true }

-- Plain split on spaces: the sandbox rejects Lua pattern syntax.
local function words_of(text)
  text = tostring(text or "")
  local words = {}
  local cursor = 1
  while cursor <= #text do
    local space = string.find(text, " ", cursor, true)
    local word
    if space then
      word = string.sub(text, cursor, space - 1)
      cursor = space + 1
    else
      word = string.sub(text, cursor)
      cursor = #text + 1
    end
    if word ~= "" then words[#words + 1] = word end
  end
  return words
end

local function strip_period(word)
  if string.sub(word, -1) == "." then return string.sub(word, 1, -2) end
  return word
end

-- A configured tool of this discipline, by its words (last word plus the
-- first when there are two).
local function is_tool(text, tools)
  for _, tool in ipairs(tools or {}) do
    local tool_words = words_of(tool)
    local last = tool_words[#tool_words]
    if last and dr.match("(?i)\\b" .. last .. "\\b", tostring(text)) then
      local first = tool_words[1]
      if #tool_words == 1
          or dr.match("(?i)\\b" .. first, tostring(text)) then
        return true
      end
    end
  end
  return false
end

-- Is this printed name the piece? Its noun (last word) is the recipe's
-- noun and it is not a configured tool of this discipline (Matza's
-- polished steel knitting needles are a tailoring tool; a shaping order
-- FOR knitting needles has no shaping tool called needles).
local function name_is_piece(name, record, tools)
  local words = words_of(name)
  if #words == 0 then return false end
  local last = string.lower(strip_period(words[#words]))
  if last ~= string.lower(tostring(record.noun or "")) then return false end
  return not is_tool(name, tools)
end

-- The game's own verdict: "unfinished" is in the name until the finishing
-- line and gone after it.
local function name_unfinished(name)
  return string.find(string.lower(tostring(name or "")), "unfinished", 1, true)
    ~= nil
end

-- Recipes come from the shared game-data pack (dr.game_data.find_recipes),
-- not a per-script data table: zero per-actor memory, no startup parse
-- (moved 2026-08-18 after the per-run recipe file made every script slow).
local function collect_recipes(options)
  local collected = {}
  local continuation = nil
  repeat
    local page, why = dr.game_data.find_recipes({
      types = options.types,
      work_order = options.work_order,
      name_contains = options.name_contains,
      material = options.material,
      limit = 100,
      continuation = continuation,
    })
    if not page then
      error("workorders: recipe data unavailable: " .. tostring(why), 0)
    end
    for _, recipe in ipairs(page.recipes) do
      collected[#collected + 1] = recipe
    end
    continuation = page.continuation
  until not continuation
  return collected
end

local FORGE_ATTEMPT_BUFFER = 5
local MATERIAL_NOUNS = { "deed", "pebble", "stone", "rock", "rock", "boulder" }

local DISCIPLINES = {
  blacksmithing = true, armorsmithing = true, weaponsmithing = true,
  tailoring = true,
  shaping = true, carving = true, remedies = true, artificing = true,
  tinkering = true,
}

local state = { belt = nil }

crafting.register_graceful_restore({
  belt = function() return state.belt end,
  resume_hint = "if a repair ticket or tools are outstanding at the "
    .. "repair NPC, rerun workorders for that discipline to collect",
})

local function message(text) dr.log("WorkOrders: " .. text) end

-- Loud, never a stop (Brachius 2026-09-27: "print a warning so I can review it
-- later"). An order that cannot be turned in used to go round in silence:
-- Matza's quality refusals binned seven pieces in one session (09-18),
-- Jang's logbook sat at "deliver 3 more" for two and a half days (09-17
-- to 09-19). Every signal below is a line the game already prints.
local function warn(text) dr.log("***WARNING*** WorkOrders: " .. text) end

-- Per-run order bookkeeping (this file is loaded fresh for every run).
local order_disposals = 0     -- pieces binned at the bundle this order
local bundled_since_read = false -- a "You notate" happened since the last
                                 -- logbook read: the count MUST drop
local last_remaining = nil

-- Low learning (Brachius 2026-09-27): the skill's mindstate is noted when a
-- piece's crafting starts and again when the piece is bundled. A piece
-- that ended below the cap (30+) and gained 5 or less is warned about,
-- one line per piece, never a stop. Live runs 2026-09-27: every healthy
-- piece on every character taught 6 to 13.
local LOW_LEARNING_GAIN = 5
local piece_start_ms = nil
local pieces_bundled = 0

local function piece_started()
  local skill = state.skill
  piece_start_ms = (skill and skill ~= "") and support.mindstate(skill) or nil
end

local function piece_bundled(noun)
  pieces_bundled = pieces_bundled + 1
  local skill = state.skill
  if piece_start_ms == nil or not skill or skill == "" then return end
  local now = support.mindstate(skill)
  local gain = now - piece_start_ms
  if now < 30 and gain <= LOW_LEARNING_GAIN then
    warn("low learning: " .. tostring(noun) .. " piece " .. pieces_bundled
      .. " of " .. tostring(state.quantity or "?") .. " gained " .. gain
      .. " " .. skill .. " (" .. piece_start_ms .. " to " .. now .. ")")
  end
  piece_start_ms = nil
end

local function setting(id, default) return support.setting(id, default) end

local function show_help()
  dr.log("SCRIPT CALL FORMAT: .workorders <discipline> [repair] [turnin]"
    .. " [continue]")
  dr.log("  disciplines: blacksmithing armorsmithing weaponsmithing tailoring"
    .. " shaping carving remedies artificing tinkering")
  dr.log("  repair   repair tools instead of crafting")
  dr.log("  turnin   get a work order and turn in items already on hand")
  dr.log("  continue resume an in-progress work order from the logbook")
  dr.log("  resume   finish the piece the crafting record describes (no"
    .. " discipline word; master-train runs this at startup)")
  return { ok = true, status = "help" }
end

local function parse_arguments()
  local argv = {}
  for _, value in ipairs(support.argv(context)) do
    argv[#argv + 1] = string.lower(tostring(value))
  end
  if #argv == 0 then return nil end
  -- `resume` takes its discipline from the crafting record.
  if argv[1] == "resume" and #argv == 1 then return { resume = true } end
  if not DISCIPLINES[argv[1]] then return nil end
  local args = { discipline = argv[1] }
  for index = 2, #argv do
    if argv[index] == "repair" then args.repair = true end
    if argv[index] == "turnin" then args.turnin = true end
    if argv[index] == "continue" then args.continue = true end
  end
  return args
end

local function require_activity(name, discipline)
  if not dr.activities.exists(name) then
    error("workorders: the '" .. name .. "' crafting activity is not ported"
      .. " yet; the " .. discipline .. " discipline needs it", 0)
  end
end

-- workorders.lic uses DRC.right_hand/left_hand — the FIXED names (one
-- adjective + noun), never raw hand text.
local function right_text() return crafting.right_hand() end

local function left_text() return crafting.left_hand() end

local function stow_hands()
  return support.empty_hands()
end

local function handoff_after_item()
  if not dr.handoff.pending() then return end
  stow_hands()
  dr.handoff.checkpoint("after bundling the current workorder item")
end

local function get_tool(name)
  return crafting.get_crafting_item(name, state.belt, true)
end

local function stow_tool(name)
  if name then crafting.stow_crafting_item(name, state.belt) end
end

-- DRCI.get_item?
local function get_item(name, container)
  local command = "get my " .. name
  if container and container ~= "" then
    command = command .. " from my " .. container
  end
  local result = support.command(command, {
    "You get|You pick up|You are already holding",
    "What were you|What do you|I could not find",
  })
  return result.reason == "match" and result.pattern_index == 1
end

local function put_away(name)
  local result = support.command("stow my " .. name, {
    "You put|You tuck",
    "What were you|I could not find|Stow what",
  })
  return result.reason == "match" and result.pattern_index == 1
end

-- DRRoom.npcs.include?(npc): exact NPC noun, like Lich (see
-- support.room_has_npc for the live misfire this replaced).
local function room_has_npc(npc)
  return support.room_has_npc(npc)
end

-- Walk the NPC's rooms, moving on only when the NPC is not in the current
-- one. No check after the last walk (Brachius 2026-10-10): the walk returns on
-- the room NUMBER, a few milliseconds before the room's "You also see"
-- list is in, and the check read the previous room's list (Tirax, Shard
-- artificing, 17:51: the Trainer was in the room, the turn-in was skipped).
-- The give or the ask that follows is the real test; the game's answer
-- says whether anyone was there.
local function find_npc(room_list, npc_last_name)
  for _, room_id in ipairs(room_list or {}) do
    if room_has_npc(npc_last_name) then return true end
    support.walk(room_id, "work order NPC")
  end
  return true
end

local function logbook_remaining(logbook)
  local result = support.command("read my " .. logbook .. " logbook", {
    "This work order appears to be complete\\.",
    "You must bundle and deliver (\\d+) more",
  })
  if result.reason ~= "match" then return nil end
  local remaining = 0
  if result.pattern_index ~= 1 then
    remaining = tonumber(result.captures and result.captures[2])
  end
  -- The general catch: a piece was bundled, yet the logbook still owes
  -- the same number. Whatever the cause, the order is not progressing.
  if bundled_since_read and remaining ~= nil and last_remaining ~= nil
      and remaining >= last_remaining then
    warn("the " .. logbook .. " logbook still needs " .. remaining
      .. " after a piece was bundled - this order is not progressing")
  end
  bundled_since_read = false
  last_remaining = remaining
  return remaining
end

-- workorders.lic 1.0.1 resume_work_order: `continue` reads the discipline
-- logbook and carries on with the order it is already tracking instead of
-- asking the NPC for a new one. Returns (recipe name, remaining); the
-- name is nil when the logbook only says the order is complete. Lich's
-- `exit` sites become loud errors (the port's convention for exit).
-- RESUME_LOGBOOK_PATTERNS order = bput arm order; the item arm captures
-- the whole line because the item and the remaining count often share it.
-- Automatic resume (user 2026-09-15): after a graceful stop, a crash, or a
-- relaunch, master-train lands back on this step with its ordinary
-- arguments, and Lich's answer -- type `continue` yourself -- is not
-- available to it. The logbook is the order's memory and lives in the
-- game, so read it FIRST on every run: an order still being tracked, or
-- one already complete, takes the continue path; nothing tracked, or an
-- expired order, asks the NPC for a fresh one exactly as before.
local function logbook_has_order(logbook)
  if not get_item(logbook .. " logbook") then return false end
  local result = support.command("read my " .. logbook .. " logbook", {
    "(?i)This logbook is tracking a work order requiring you to craft",
    "This work order appears to be complete\\.",
    "is not currently tracking",
    "has expired",
    "You must bundle and deliver (\\d+) more",
  })
  stow_tool("logbook")
  if result.reason ~= "match" then return false end
  if result.pattern_index == 4 then
    warn("the " .. logbook .. " logbook's order EXPIRED undelivered;"
      .. " requesting a new one")
    return false
  end
  -- 1 tracking, 2 complete, 5 items still owed: all resumable.
  return result.pattern_index == 1 or result.pattern_index == 2
    or result.pattern_index == 5
end

local function resume_work_order(logbook, recipes)
  if not get_item(logbook .. " logbook") then
    message("Failed to get " .. logbook .. " logbook")
    error("workorders: failed to get the " .. logbook .. " logbook", 0)
  end

  local result = support.command("read my " .. logbook .. " logbook", {
    "(?i)This logbook is tracking a work order requiring you to craft"
      .. " (.+?) from any",
    "This work order appears to be complete\\.",
    "is not currently tracking",
    "has expired",
    "You must bundle and deliver (\\d+) more",
  })

  if result.reason == "match" and result.pattern_index == 2 then
    stow_tool("logbook")
    message("Logbook order complete - turning in")
    return nil, 0
  end

  if result.reason == "match"
      and (result.pattern_index == 3 or result.pattern_index == 4) then
    stow_tool("logbook")
    message("No in-progress work order in " .. logbook .. " logbook")
    error("workorders: no in-progress work order in the " .. logbook
      .. " logbook", 0)
  end

  local item_desc = nil
  if result.reason == "match" and result.pattern_index == 1 then
    item_desc = result.captures and result.captures[2] or nil
  end
  if not item_desc then
    stow_tool("logbook")
    message("Could not parse item from " .. logbook .. " logbook")
    error("workorders: could not parse the item from the " .. logbook
      .. " logbook", 0)
  end

  local recipe = nil
  for _, candidate in ipairs(recipes) do
    if candidate.name == item_desc then recipe = candidate break end
  end
  if not recipe then
    stow_tool("logbook")
    message("Could not match logbook item '" .. tostring(item_desc)
      .. "' to a recipe")
    error("workorders: logbook item '" .. tostring(item_desc)
      .. "' matches no recipe", 0)
  end

  local remaining = logbook_remaining(logbook)
  stow_tool("logbook")

  if remaining == nil then
    message("Could not read remaining count from " .. logbook .. " logbook")
    error("workorders: could not read the remaining count from the "
      .. logbook .. " logbook", 0)
  end

  if remaining == 0 then
    message("Logbook order complete - turning in")
    return recipe.name, 0
  end

  message("Continuing work order for " .. remaining .. " " .. recipe.name)
  return recipe.name, remaining
end

local function bundle_item(noun, logbook)
  if noun == "small sphere" then noun = "fount" end
  if not get_item(logbook .. " logbook") then
    message("Failed to get " .. logbook .. " logbook for bundling")
    return false
  end
  local result = support.command("bundle my " .. noun .. " with my logbook", {
    "You notate the",
    "This work order has expired",
    "The work order requires items of a higher quality"
      .. "|Only undamaged enchanted items may be used with workorders\\.",
    "That's not going to work",
  })
  if result.reason == "match" and result.pattern_index == 1 then
    bundled_since_read = true
    piece_bundled(noun)
  elseif result.reason == "match" and result.pattern_index == 3 then
    order_disposals = order_disposals + 1
    warn("the " .. logbook .. " order refused the " .. noun .. " (\""
      .. tostring(result.match) .. "\"); binning it. " .. order_disposals
      .. " piece(s) binned this order - the Work order difficulty setting"
      .. " on the workorders page is too high for this character")
    dr.items.dispose_trash(noun)
  end
  stow_hands()
end

-- The forging path's bundle: the piece the RECORD names, by its bare noun
-- exactly as the normal path sends it ("bundle my sieve with my logbook";
-- the game refused the adjective form live 2026-09-21), nothing else. The
-- record is cleared only once the logbook is back in the pack (the "You
-- notate" reply, then stow_hands' hand-empty verdict). A missing record
-- after a forge run is a FATAL; so is a refusal - a refused piece is
-- never stowed (that is how Jang's sieve ended up loose in his pack).
local function bundle_recorded(logbook)
  local record = record_get()
  if not record then
    error("FATAL: no crafting record after the piece was made; nothing is"
      .. " bundled without one", 0)
  end
  local noun = tostring(record.noun or "")
  message("Bundling the recorded piece: " .. noun)
  if not get_item(logbook .. " logbook") then
    error("FATAL: could not get the " .. logbook .. " logbook to bundle "
      .. noun, 0)
  end
  local result = support.command("bundle my " .. noun .. " with my logbook", {
    "You notate the",
    "This work order has expired",
    "The work order requires items of a higher quality"
      .. "|Only undamaged enchanted items may be used with workorders\\.",
    "That's not going to work",
    "You need to be holding",
    "That isn't the correct type of item for this work order",
  })
  if result.reason ~= "match" then
    error("FATAL: no recognized reply to bundling " .. noun .. " ("
      .. tostring(result.reason) .. ")", 0)
  end
  if result.pattern_index == 1 then
    bundled_since_read = true
    piece_bundled(noun)
  elseif result.pattern_index == 3 then
    order_disposals = order_disposals + 1
    warn("the " .. logbook .. " order refused the " .. noun .. " (\""
      .. tostring(result.match) .. "\"); binning it. " .. order_disposals
      .. " piece(s) binned this order - the Work order difficulty setting"
      .. " on the workorders page is too high for this character")
    dr.items.dispose_trash(noun)
  elseif result.pattern_index >= 4 then
    error("FATAL: the game refused to bundle " .. noun .. ": "
      .. tostring(result.match) .. "; the piece stays in hand", 0)
  end
  if not stow_hands() then
    error("FATAL: hands still full after bundling " .. noun, 0)
  end
  record_clear()
end

local function request_work_order(recipes, info, discipline, diff)
  local match_names = {}
  for _, recipe in ipairs(recipes) do match_names[recipe.name] = true end
  diff = diff or "challenging"
  local logbook = info["logbook"]
  local min_items = tonumber(setting("workorders.min_items", 2)) or 2
  local max_items = tonumber(setting("workorders.max_items", 2)) or 2
  stow_hands()

  for _ = 1, 500 do
    if not find_npc(info["npc-rooms"], info["npc_last_name"]) then
      message("Could not find NPC " .. tostring(info["npc_last_name"])
        .. " - will retry")
    else
      if not left_text() and not right_text() then
        if not get_item(logbook .. " logbook") then
          -- A hard stop, never an ask without the logbook (Brachius 2026-10-10).
          error("FATAL: could not get the " .. logbook
            .. " logbook for the work order request", 0)
        end
      end
      local result = support.command(
        "ask " .. info["npc"] .. " for " .. diff .. " " .. discipline
          .. " work", {
          "^To whom",
          "order for (.*)\\. I need (\\d+) stacks \\(5 uses each\\) of .*"
            .. " quality",
          "order for (.*)\\. I need (\\d+) ",
          "You realize you have items bundled with the logbook",
          "You want to ask about shadowlings",
        }, { timeout_ms = 15000 })
      if result.reason == "match" and result.pattern_index == 5 then
        dr.wait_ms(10000)
        support.command("say Hmm.")
      elseif result.reason == "match"
          and (result.pattern_index == 2 or result.pattern_index == 3) then
        local item = result.captures and result.captures[2]
        local quantity = tonumber(result.captures and result.captures[3]) or 0
        if item and min_items <= quantity and quantity <= max_items
            and match_names[item] then
          stow_tool("logbook")
          message("Accepted work order for " .. quantity .. " " .. item)
          return item, quantity
        end
      elseif result.reason == "match" and result.pattern_index == 4 then
        support.command("untie my logbook", {
          "You (?:remove|untie)", "Untie what",
        })
        local left = left_text()
        if left and string.find(string.lower(left), "logbook", 1, true) then
          local right = right_text()
          if right then dr.items.dispose_trash(right) end
        else
          if left then dr.items.dispose_trash(left) end
        end
        local holding_logbook = false
        for _, text in ipairs({ left_text(), right_text() }) do
          if text and string.find(string.lower(text), "logbook", 1, true) then
            holding_logbook = true
          end
        end
        if not holding_logbook then
          if not get_item("logbook") then
            message("Failed to get logbook after untying")
          end
        end
      end
    end
  end
  stow_tool("logbook")
  message("Failed to get a suitable work order after 500 attempts")
  error("workorders: no suitable work order", 0)
end

local function complete_work_order(info)
  stow_hands()
  while true do
    if not find_npc(info["npc-rooms"], info["npc_last_name"]) then
      message("Could not find NPC " .. tostring(info["npc_last_name"])
        .. " in any of the expected rooms")
      return
    end
    if not get_item(info["logbook"] .. " logbook") then
      -- A hard stop, never a quiet move-on with the order still open
      -- (Brachius 2026-10-10).
      error("FATAL: could not get the " .. info["logbook"]
        .. " logbook for the turn-in", 0)
    end
    dr.spells.release_invisibility()
    local result = support.command("give logbook to " .. info["npc"], {
      "You hand",
      "The work order isn't yet complete",
      "You can",
      "What were you",
      "Apparently the work order time limit has expired",
      "What is it you're trying to give",
    }, { timeout_ms = 15000 })
    if result.reason == "match" and result.pattern_index == 2 then
      local remaining = logbook_remaining(info["logbook"])
      local detail = remaining and ("still needs " .. remaining .. " more")
        or "is not complete"
      warn("the " .. info["logbook"] .. " order " .. detail
        .. " - NOT turned in")
      stow_tool("logbook")
      return
    end
    if result.reason == "match" and result.pattern_index == 5 then
      -- Used to fall through to "completed and turned in" (nothing was).
      warn("the " .. info["logbook"] .. " order EXPIRED before it could be"
        .. " turned in - NOT turned in")
      stow_tool("logbook")
      return
    end
    if result.reason == "match"
        and result.pattern_index ~= 3 and result.pattern_index ~= 4
        and result.pattern_index ~= 6 then
      break
    end
  end
  stow_tool("logbook")
  message("Work order completed and turned in")
end

local function repair_items(info, tools)
  local skip = setting("workorders.no_repair_tools", nil)
  if type(skip) == "table" and #skip > 0 then
    local kept = {}
    for _, tool in ipairs(tools) do
      local excluded = false
      for _, name in ipairs(skip) do
        if string.find(tool, name, 1, true) then excluded = true end
      end
      if not excluded then kept[#kept + 1] = tool end
    end
    tools = kept
  end

  if setting("workorders.repair_own_tools", false) then
    local here = tonumber((dr.field("room") or {}).number)
    crafting.ensure_copper_on_hand(1500)
    if here then support.walk(here, "crafting room") end
    crafting.repair_own_tools(
      (data.blacksmithing or {})[crafting.town()] or {}, tools, state.belt)
    message("Tool repair using own materials completed")
    return
  end

  support.walk(info["repair-room"], "repair room")

  for _, tool in ipairs(tools) do
    get_tool(tool)
    local result = support.command("give " .. info["repair-npc"], {
      "cost [\\d,]+ \\w+ to repair.*give it to me again",
      "Just give it to me again",
      "There isn't a scratch on that",
      "I will not",
      "They only have so many uses",
      "I don't repair those here",
      "What is it",
    }, { timeout_ms = 15000, case_insensitive = true })
    if result.reason == "match"
        and result.pattern_index >= 3 and result.pattern_index <= 5 then
      stow_tool(tool)
    elseif result.reason == "match" and result.pattern_index <= 2 then
      -- Read the quoted cost so a short purse can be topped up.
      local cost = nil
      local captures = dr.captures("([\\d,]+)", tostring(result.match or ""))
      if captures then
        local digits = ""
        for index = 1, #captures[2] do
          local character = string.sub(captures[2], index, index)
          if character ~= "," then digits = digits .. character end
        end
        cost = tonumber(digits)
      end
      local attempts = 0
      while true do
        local confirm = support.command("give " .. info["repair-npc"], {
          "repair ticket", "more coin",
        }, { timeout_ms = 15000 })
        if confirm.reason == "match" and confirm.pattern_index == 1 then
          if not put_away("ticket") then
            message("Failed to stow repair ticket")
          end
          break
        elseif confirm.reason == "match" and confirm.pattern_index == 2 then
          attempts = attempts + 1
          if not cost or attempts > 3 then
            -- Short of money is a hard stop (Brachius 2026-10-06).
            error("FATAL: still short of coin for the repair of " .. tool
                  .. " after " .. attempts .. " bank trips", 0)
          end
          message("Short on coin; withdrawing " .. (cost * 10) .. " for "
            .. tool .. " repair.")
          stow_tool(tool)
          crafting.ensure_copper_on_hand(cost * 10)
          support.walk(info["repair-room"], "repair room")
          get_tool(tool)
        else
          message("Unexpected response finalizing " .. tool
            .. " repair; skipping.")
          break
        end
      end
    end
  end

  while get_item(info["repair-npc"] .. " ticket") do
    while true do
      local looked = support.command("look at my ticket", {
        "should be ready by now", "Looking at the",
      })
      if looked.reason == "match" and looked.pattern_index == 1 then break end
      dr.wait_ms(30000)
    end
    support.command("give " .. info["repair-npc"], { "You hand" },
                    { timeout_ms = 15000 })
    dr.wait_ms(1000)
    stow_tool(right_text())
    stow_tool(left_text())
  end
  message("Tool repair at NPC completed")
end

local function find_recipe_stock(materials_info, recipe, quantity)
  local items_per_stock =
    math.floor(materials_info["stock-volume"] / recipe.volume)
  local spare = (materials_info["stock-volume"] % recipe.volume) ~= 0
  local scrap = spare or (items_per_stock > 0
    and (quantity % items_per_stock) ~= 0)
  return items_per_stock, spare, scrap
end

local function order_fabric(stock_room, stock_needed, stock_number, kind)
  local bag = crafting.bag()
  for _ = 1, stock_needed do
    crafting.order_item(stock_room, stock_number)
    support.command("get my " .. kind .. " from my " .. bag, {
      "What were", "You get",
    })
    if left_text() and right_text() then
      support.command("combine " .. kind .. " with " .. kind,
                      { "You combine" })
    end
  end
  stow_tool(kind)
end

-- What the crafting script receives so it can write the record: the
-- owning activity, the discipline, the script doing the strikes, the
-- recipe name and noun, the logbook, and (tailoring) the mode.
local function record_context(craft, recipe, info, mode, material)
  return {
    activity = "workorders", discipline = state.discipline, craft = craft,
    recipe = recipe.name, noun = recipe.noun, chapter = recipe.chapter,
    logbook = info["logbook"], mode = mode, material = material,
  }
end

local function run_sew(mode, recipe, stock_name, info)
  piece_started()
  dr.activities.run("sew", { argv = {
    "log", mode, tostring(recipe.chapter), recipe.name, stock_name,
    recipe.noun,
  }, record = record_context("sew", recipe, info, mode, stock_name) })
end

local function room_has_others()
  local room = dr.field("room") or {}
  return tostring(room.players or "") ~= ""
end

-- THE CHECK (Brachius 2026-09-21): runs when master-train starts and a record
-- exists. The record says only WHICH piece; the GAME says where it is and
-- whether it is finished, through the names it prints itself:
--   look on anvil  "On the ... anvil you see X." / "...clean and ready..."
--   glance         "You glance down to see X in your right hand and Y in
--                  your left hand." (full names; the hand slot is short)
--   stow feet      "You pick up the X lying at your feet." / "Stow what?"
--   the name       "unfinished" in it = not finished; absent = finished
-- ANVIL FIRST (forge), because the anvil is one thing and the hands are
-- two things with anything in them; a clean anvil makes the hand check
-- simple. A piece on the anvil is always unfinished (it is picked up and
-- oiled to finish), so anything of ours there is the forge resume.
--   1. Stand. Someone else in the room: never look, clear, the order
--      restarts elsewhere.
--   2. Look on anvil: our piece -> tools away, forge resume; an ingot ->
--      tools away, study, forge from it; no anvil -> FATAL (wrong room);
--      clean or not ours -> the hands.
--   3. Hands (glance): unfinished piece -> the rest away, resume;
--      finished piece -> everything but it and the logbook away, bundle,
--      logbook away, clear; logbook alone -> away, clear (it was bundled);
--      both empty -> clear (bundled and put away); tools only -> tools
--      away, one feet check, else gone (clear; the order remakes it).
-- Sew and shape have no anvil: 1 without the look, then 3.
-- The game is always told the bare noun (bundle my sieve, get my sieve
-- from anvil); the full name is read only for finished / unfinished.
local GLANCE_TWO = "You glance down to see (.+?) in your (right|left) hand"
  .. " and (.+?) in your (right|left) hand"
local GLANCE_ONE = "You glance down to see (.+?) in your (right|left) hand"

-- Both hands' full names by side ({ right = name, left = name }; nil for
-- an empty hand). The engine's hand slots decide empty; the glance
-- supplies the names.
local function hand_names()
  local hands = dr.hands()
  local names = { right = nil, left = nil }
  if hands.right.empty and hands.left.empty then return names end
  local result = support.command("glance", { GLANCE_TWO, GLANCE_ONE })
  if result.reason ~= "match" then
    error("FATAL: no recognized reply to 'glance' ("
      .. tostring(result.reason) .. ")", 0)
  end
  local caps = result.captures or {}
  local function assign(name, side)
    if not name or not side then return end
    if string.lower(tostring(name)) == "nothing" then return end
    names[string.lower(tostring(side))] = tostring(name)
  end
  assign(caps[2], caps[3])
  if result.pattern_index == 1 then assign(caps[4], caps[5]) end
  return names
end

-- The piece among the hand names: side, name; nil when it is not there.
-- Knitting before the cast-off: the needles carry the work, so needles
-- in hand with no piece count as the (unfinished) piece.
local function piece_in_hands(names, record, tools)
  for _, side in ipairs({ "left", "right" }) do
    local name = names[side]
    if name and name_is_piece(name, record, tools) then return side, name end
  end
  if record.mode == "knitting" then
    for _, side in ipairs({ "left", "right" }) do
      local name = names[side]
      if name and dr.match("(?i)\\bneedles\\b", name) then
        return side, name, true
      end
    end
  end
  return nil
end

local function logbook_side(names)
  for _, side in ipairs({ "left", "right" }) do
    if names[side] and dr.match("(?i)\\blogbook\\b", names[side]) then
      return side
    end
  end
  return nil
end

-- Everything in a hand that is not kept goes away, through the
-- belt-aware tool stow.
local function stow_hand_tools(names, keep)
  keep = keep or {}
  for _, side in ipairs({ "right", "left" }) do
    if names[side] and not keep[side] then
      local fixed = side == "right" and right_text() or left_text()
      message("Putting away " .. tostring(names[side]) .. " (" .. side .. " hand)")
      crafting.stow_crafting_item(fixed, state.belt)
    end
  end
end

local function stow_all_hand_items()
  stow_hand_tools(hand_names(), nil)
end

-- "anvil", name | "clean" | "absent"
local function look_on_anvil()
  local looked = support.command("look on anvil", {
    "anvil you see (.+)\\.", "clean and ready",
    "I could not find|What were you referring to",
  })
  if looked.reason ~= "match" then
    error("FATAL: no recognized reply to 'look on anvil' ("
      .. tostring(looked.reason) .. ")", 0)
  end
  if looked.pattern_index == 1 then
    return "anvil", tostring(looked.captures and looked.captures[2] or "")
  elseif looked.pattern_index == 2 then
    return "clean", nil
  end
  return "absent", nil
end

-- "stow feet" until the feet are empty; true when something with the
-- piece's noun came up (it is in the pack now).
local function stow_feet_for_piece(record)
  local found = false
  for _ = 1, 20 do
    local result = support.command("stow feet", {
      "You pick up (.+?) lying at your feet",
      "Stow what|There are no items lying at your feet",
    })
    if result.reason ~= "match" then
      error("FATAL: no recognized reply to 'stow feet' ("
        .. tostring(result.reason) .. ")", 0)
    end
    if result.pattern_index == 2 then return found end
    local picked = tostring(result.captures and result.captures[2] or "")
    message("Picked up from the feet: " .. picked)
    local words = words_of(picked)
    if #words > 0 and string.lower(strip_period(words[#words]))
        == string.lower(tostring(record.noun or "")) then
      found = true
    end
  end
  error("FATAL: the feet still hold items after 20 stows", 0)
end

-- The piece went from the feet into the pack: bring it back by material
-- and noun (never the bare noun - a tool can share it).
local function get_piece_from_pack(record)
  local reference = tostring(record.material or "") ~= ""
    and (tostring(record.material) .. " " .. tostring(record.noun))
    or tostring(record.noun)
  local bag = crafting.bag()
  local got = support.command("get my " .. reference .. " from my " .. bag, {
    "You get|You pick up|You are already holding",
    "What were you|What do you|I could not find",
  })
  if got.reason ~= "match" or got.pattern_index ~= 1 then
    error("FATAL: " .. reference .. " went from the feet into the " .. bag
      .. " but could not be taken back out ("
      .. tostring(got.match or got.reason) .. ")", 0)
  end
end

-- The forge book is the order's discipline: blacksmithing, armorsmithing
-- or weaponsmithing (all three share the blacksmithing town facts).
local FORGE_BOOKS = {
  blacksmithing = true, armorsmithing = true, weaponsmithing = true,
}
local function forge_book(record)
  local book = tostring(record.discipline or "")
  return FORGE_BOOKS[book] and book or "blacksmithing"
end

-- Forge (hold finish) hands the finished piece back: the tools away,
-- bundle, clear.
local function finish_forge_and_bundle(record, info)
  local names = hand_names()
  local side = piece_in_hands(names, record, {})
  if not side then
    error("FATAL: forge ended without " .. tostring(record.noun)
      .. " in hand", 0)
  end
  stow_hand_tools(names, { [side] = true })
  bundle_recorded(info["logbook"])
  handoff_after_item()
end

-- The first pound never happened: the ingot is on the recorded anvil and
-- the room is empty (Brachius 2026-09-21). Get the book out, study the
-- recipe, and craft from THAT ingot; nothing is fetched or bought.
local function craft_from_ingot_on_anvil(record, info)
  message("The ingot is still on the anvil: the first pound never happened;"
    .. " studying the recipe and forging from it")
  local outcome = dr.activities.run("forge", {
    argv = { forge_book(record), tostring(record.chapter or 1),
             tostring(record.recipe), tostring(record.material),
             tostring(record.noun) },
    record = record, ingot_on_anvil = true,
  })
  if type(outcome) ~= "table" or outcome.ok ~= true then
    error("FATAL: forging " .. tostring(record.recipe)
      .. " from the ingot on the anvil did not complete", 0)
  end
  finish_forge_and_bundle(record, info)
  if record_get() then
    error("FATAL: the crafting record is still present after forging "
      .. tostring(record.noun), 0)
  end
end

local function resume_craft(record, info)
  local outcome
  if record.craft == "forge" then
    outcome = dr.activities.run("forge", {
      argv = { "resume", forge_book(record), tostring(record.noun) },
      record = record,
    })
  elseif record.craft == "sew" then
    outcome = dr.activities.run("sew", {
      argv = { "resume", tostring(record.noun), "log" }, record = record,
    })
  elseif record.craft == "shape" then
    local engineering_room = tonumber(setting("crafting.engineering_room", 0))
    if engineering_room == 0 then engineering_room = nil end
    crafting.find_shaping_room(engineering_room)
    outcome = dr.activities.run("shape", {
      argv = { "resume", tostring(record.noun), "log" }, record = record,
    })
  else
    error("FATAL: the crafting record names an unknown craft '"
      .. tostring(record.craft) .. "'", 0)
  end
  if type(outcome) ~= "table" or outcome.ok ~= true then
    error("FATAL: " .. tostring(record.craft) .. " resume of "
      .. tostring(record.noun) .. " did not complete", 0)
  end
  -- sew and shape bundle inside their finish (log mode) and clear the
  -- record themselves; forge hands the piece back for the bundle here.
  if record.craft == "forge" then finish_forge_and_bundle(record, info) end
  if record_get() then
    error("FATAL: the crafting record is still present after resuming "
      .. tostring(record.noun), 0)
  end
  handoff_after_item()
end

-- Step 3: the piece is in hand (`name` is its full printed name).
local function settle_piece_in_hand(record, info, names, side, name, on_needles)
  if on_needles or name_unfinished(name) then
    stow_hand_tools(names, { [side] = true })
    message("Resuming the unfinished " .. tostring(name))
    resume_craft(record, info)
    return
  end
  -- Finished: everything but the piece and the logbook goes away; the
  -- bundle takes the logbook from the hand or the pack.
  local keep = { [side] = true }
  local book = logbook_side(names)
  if book then keep[book] = true end
  stow_hand_tools(names, keep)
  message("The finished " .. tostring(name) .. " is in hand: bundling")
  bundle_recorded(info["logbook"])
  handoff_after_item()
end

local function resume_piece(record, info, tools)
  local room = tonumber(record.room)
  if room then room = math.floor(room) end
  message("Crafting record found: " .. tostring(record.discipline) .. " "
    .. tostring(record.recipe) .. " (" .. tostring(record.craft) .. ")"
    .. (room and (", started in room " .. tostring(room)) or ""))
  support.fix_standing()

  -- 1 + 2. The anvil (forge only).
  if record.craft == "forge" and room then
    support.walk(room, "the recorded anvil room")
    if room_has_others() then
      message("Someone else is in the anvil room: never looking. The "
        .. tostring(record.noun) .. " is treated as gone; record cleared, the"
        .. " order's next cycle makes it again.")
      record_clear()
      return
    end
    local verdict, shown = look_on_anvil()
    if verdict == "absent" then
      error("FATAL: no anvil in room " .. tostring(room)
        .. " where the record placed " .. tostring(record.noun), 0)
    elseif verdict == "anvil" and dr.match("(?i)\\bingot\\b", shown) then
      stow_all_hand_items()
      craft_from_ingot_on_anvil(record, info)
      return
    elseif verdict == "anvil" and name_is_piece(shown, record, tools) then
      stow_all_hand_items()
      message("Resuming " .. shown .. " on the anvil")
      resume_craft(record, info)
      return
    elseif verdict == "anvil" then
      message("The anvil holds " .. shown .. ", not ours; checking the hands")
    end
  end

  -- 3. The hands.
  local names = hand_names()
  local side, name, on_needles = piece_in_hands(names, record, tools)
  if side then
    settle_piece_in_hand(record, info, names, side, name, on_needles)
    return
  end
  local book = logbook_side(names)
  local other = book == "left" and "right" or "left"
  if book and names[other] == nil then
    message("Only the logbook is out: the " .. tostring(record.noun)
      .. " was bundled; putting the logbook away. Record cleared.")
    stow_hand_tools(names, nil)
    record_clear()
    return
  end
  if names.left == nil and names.right == nil then
    message("Hands empty and nothing on the anvil: the " .. tostring(record.noun)
      .. " was bundled and the logbook put away. Record cleared.")
    record_clear()
    return
  end
  -- Tools only: away, then the one feet check.
  stow_hand_tools(names, nil)
  if stow_feet_for_piece(record) then
    get_piece_from_pack(record)
    local back = hand_names()
    local back_side, back_name, back_needles = piece_in_hands(back, record, tools)
    if not back_side then
      error("FATAL: the " .. tostring(record.noun) .. " came up from the feet"
        .. " but is not in hand after the get", 0)
    end
    settle_piece_in_hand(record, info, back, back_side, back_name, back_needles)
    return
  end
  message("Tools were out but the " .. tostring(record.noun)
    .. " is nowhere: treated as gone. Record cleared; the order's next cycle"
    .. " makes it again.")
  record_clear()
end

local function sew_or_knit_items(info, materials_info, recipe, quantity, mode)
  crafting.ensure_copper_on_hand(
    crafting.cash_on_hand_platinum() * 10000)
  local bag = crafting.bag()
  local kind = mode == "knitting" and "yarn"
    or (materials_info["stock-name"] .. " cloth")
  local per_order = mode == "knitting" and 100.0 or 10.0

  local existing = 0
  local got = support.command("get " .. kind .. " from my " .. bag, {
    "What were", "You get",
  })
  if got.reason == "match" and got.pattern_index == 2 then
    while true do
      local again = support.command("get " .. kind .. " from my " .. bag, {
        "What were", "You get",
      })
      if again.reason ~= "match" or again.pattern_index ~= 2 then break end
      support.command("combine " .. kind .. " with " .. kind,
                      { "You combine" })
    end
    local counted = support.command("count my " .. kind, {
      "You count out (\\d+) yards",
    })
    if counted.reason == "match" then
      existing = tonumber(counted.captures and counted.captures[2]) or 0
    end
  end
  local stock_needed = math.ceil(
    (quantity * recipe.volume - existing) / per_order)
  if stock_needed > 0 then
    order_fabric(info["stock-room"], stock_needed,
                 materials_info["stock-number"], kind)
  else
    stow_tool(kind)
  end
  if mode ~= "knitting" and recipe.part then
    crafting.order_parts(recipe.part, quantity, state.belt)
  end

  local outfitting_room = tonumber(setting("crafting.outfitting_room", 0))
  if outfitting_room == 0 then outfitting_room = nil end
  crafting.find_sewing_room(outfitting_room)

  -- An interrupted piece is resumed ONLY through the crafting record at
  -- master-train startup (resume_piece); nothing here probes the bag.
  for count = 1, quantity do
    run_sew(mode, recipe, materials_info["stock-name"], info)
    local remaining = logbook_remaining("outfitting")
    handoff_after_item()
    if remaining and (count + remaining) ~= quantity then break end
  end

  local leftover = (quantity * recipe.volume) % 10 ~= 0
  local retain = setting("workorders.retain_crafting_materials", false)
  if leftover and not retain then
    dr.items.dispose_trash(kind)
  end
  if retain then
    stow_tool(left_text())
    stow_tool(right_text())
  end
end

local function run_smith(material, recipe, info)
  piece_started()
  local result = dr.activities.run("smith", {
    argv = { material, recipe.name },
    record = record_context("forge", recipe, info, nil, material),
  })
  if type(result) == "table" and result.ok == false then
    error("workorders: smith did not complete successfully", 0)
  end
  return result
end

-- COUNT on a held ingot has no roundtime (ANALYZE does): "About 50
-- volumes of material make up the tin ingot." (Brachius 2026-09-30).
local function count_ingot_volume(ingot)
  local result = support.command("count my " .. ingot, {
    "About (\\d+) volumes? of material",
    "What were you|I could not find",
  })
  if result.reason ~= "match" or result.pattern_index ~= 1 then
    error("FATAL: 'count my " .. ingot .. "' gave no volume: "
      .. tostring(result.match or result.reason), 0)
  end
  return tonumber(result.captures and result.captures[2]) or 0
end

-- The 50/100/200-volume ingots ("bulk" in the stock data) are sold at the
-- society's Bulk Materials room (Shard 2026019), not the stock stand: the
-- stand answered "order 16" with "we only have 13 items for sale here"
-- (Jang 2026-09-30). Lich's workorders.lic never bought them anywhere.
local function forging_stock_room(info, materials_info)
  if not materials_info["bulk"] then return info["stock-room"] end
  local room = info["bingots-room"]
  if not room then
    error("FATAL: " .. tostring(materials_info["stock-volume"]) .. "-volume "
      .. tostring(materials_info["stock-name"]) .. " ingots are sold at a Bulk"
      .. " Materials room and this town has none recorded; choose a smaller"
      .. " Forging metal stock in the Studio.", 0)
  end
  return room
end

local function forge_items(info, materials_info, recipe, quantity)
  local stock_ingot = materials_info["stock-name"] .. " ingot"
  local stock_room = forging_stock_room(info, materials_info)
  -- Stock is kept between orders (Brachius 2026-09-30, replacing
  -- workorders.lic's junk-at-the-end): an ingot already in the pack is
  -- counted and used first, and whatever is left when the order is done
  -- stays there for the next one. Only a stub too small for the next
  -- piece is junked, right before the replacement is bought. The game
  -- splits the ingot on the first pound and leaves the unused part in
  -- the pack, so the leftover is always one separate ingot.
  local remaining_volume = 0
  if get_item(stock_ingot) then
    remaining_volume = count_ingot_volume(stock_ingot)
    crafting.stow_crafting_item(stock_ingot, state.belt)
    message("Using the " .. stock_ingot .. " on hand: " .. remaining_volume
      .. " volumes.")
  end
  -- An interrupted piece is resumed ONLY through the crafting record at
  -- master-train startup (resume_piece); nothing here probes the bag or
  -- the anvil.
  crafting.ensure_copper_on_hand(
    crafting.cash_on_hand_platinum() * 10000)

  local max_attempts = quantity + 5
  local attempts = 0
  while attempts < max_attempts do
    local remaining = logbook_remaining(info["logbook"])
    if remaining == nil then
      message("Could not read forging logbook remaining count")
      break
    end
    if remaining == 0 then break end

    if remaining_volume < recipe.volume then
      if remaining_volume > 0 then
        dr.items.dispose_trash(stock_ingot)
      end
      crafting.order_item(stock_room, materials_info["stock-number"])
      crafting.stow_crafting_item(stock_ingot, state.belt)
      remaining_volume = materials_info["stock-volume"]
    end

    run_smith(materials_info["stock-name"], recipe, info)
    without_graceful_break(function()
      bundle_recorded(info["logbook"])
    end)
    handoff_after_item()

    remaining_volume = remaining_volume - recipe.volume
    attempts = attempts + 1
  end

  local remaining = logbook_remaining(info["logbook"])
  if remaining and remaining > 0 then
    message("Forging finished but logbook still needs " .. remaining
      .. " more")
  end
  if remaining_volume > 0 then
    message("Keeping the " .. stock_ingot .. ": " .. remaining_volume
      .. " volumes left for the next order.")
  end
end

-- workorders.lic go_door: fput open door, fix standing, fput go door.
local function go_door()
  support.command("open door")
  support.fix_standing()
  support.command("go door")
end

local function in_workshop()
  local title = tostring((dr.field("room") or {}).title or "")
  return title:find("Workshop", 1, true) ~= nil
end

local function run_shape(recipe, stock_name, info)
  piece_started()
  dr.activities.run("shape", { argv = {
    "log", tostring(recipe.chapter), recipe.name, stock_name, recipe.noun,
  }, record = record_context("shape", recipe, info, nil, stock_name) })
end

-- workorders.lic shape_items: buy lumber to the recipe's volume (order +
-- combine), park it, buy parts, find an empty shaping room, then one
-- shape run per item with the logbook remaining count as the loop gate.
local function shape_items(info, materials_info, recipe, quantity)
  crafting.ensure_copper_on_hand(
    crafting.cash_on_hand_platinum() * 10000)
  local stock_name = materials_info["stock-name"]
  local items_per_stock, spare_stock, scrap =
    find_recipe_stock(materials_info, recipe, quantity)
  local retain = setting("workorders.retain_crafting_materials", false)
  local engineering_room = tonumber(setting("crafting.engineering_room", 0))
  if engineering_room == 0 then engineering_room = nil end

  local function combine_scraps()
    support.command("stow feet", { "You put", "What", "Stow what?" })
    support.command("get my " .. stock_name .. " lumber",
                    { "What were", "You get" })
    support.command("get my other " .. stock_name .. " lumber",
                    { "What were", "You get" })
    support.command("combine", { "combine" })
    stow_tool(left_text())
    stow_tool(right_text())
  end

  -- An interrupted piece is resumed ONLY through the crafting record at
  -- master-train startup (resume_piece); nothing here probes the bag.
  local resumed = 0

  local function count_lumber()
    local counted = support.command(
      "count my " .. stock_name .. " lumber",
      { "You count.*?(\\d+)", "I could not" })
    if counted.reason == "match" and counted.pattern_index == 1 then
      return tonumber(counted.captures and counted.captures[2]) or 0
    end
    return 0
  end

  -- The lumber in hand must hold the recipe's volume BEFORE every piece,
  -- not only when the arithmetic says a fresh stock is due (Tirax
  -- 2026-09-17: the graceful stop's "stow feet" put the small leftover
  -- ahead of the good lumber, so the resumed order's next "get my lumber"
  -- came up short). Short: take the other lumber first; only then order.
  -- Returns true when lumber was bought (the walk left the workshop).
  local function ensure_lumber()
    support.command("get my " .. stock_name .. " lumber",
                    { "What were", "You get" })
    local bought = false
    local looked_for_other = false
    while count_lumber() < recipe.volume do
      if not looked_for_other then
        looked_for_other = true
        local other = support.command(
          "get my other " .. stock_name .. " lumber", { "What were", "You get" })
        if other.reason == "match" and other.pattern_index == 2 then
          support.command("combine", { "combine" })
        else
          if in_workshop() then go_door() end
          crafting.order_item(info["stock-room"], materials_info["stock-number"])
          support.command("combine", { "combine" })
          bought = true
        end
      else
        if in_workshop() then go_door() end
        crafting.order_item(info["stock-room"], materials_info["stock-number"])
        support.command("combine", { "combine" })
        bought = true
      end
    end
    stow_tool("lumber")
    return bought
  end

  for count = resumed, quantity - 1 do
    local new_stock = items_per_stock == 0 or (count % items_per_stock) == 0
    if new_stock then
      if count > 0 and spare_stock and not retain then
        dr.items.dispose_trash(stock_name .. " lumber")
      elseif count > 0 and spare_stock and retain then
        combine_scraps()
      end
      if count > 0 and in_workshop() then go_door() end
    end

    local bought = ensure_lumber()

    if new_stock and recipe.part then
      for _, part in ipairs(recipe.part) do
        crafting.buy_item(info["part-room"], part)
        stow_tool(part)
      end
    end
    if new_stock or bought or not in_workshop() then
      crafting.find_shaping_room(engineering_room)
    end

    run_shape(recipe, stock_name, info)
    local remaining = logbook_remaining(info["logbook"])
    handoff_after_item()
    if remaining and (count + 1 + remaining) ~= quantity then break end
  end

  if scrap and not retain then
    dr.items.dispose_trash(stock_name .. " lumber")
  end
  if retain then
    stow_tool(left_text())
    stow_tool(right_text())
    if scrap then combine_scraps() end
  end
  if in_workshop() then go_door() end
end

local function ingot_volume()
  local result = support.command("analyze my ingot",
                                 { "About (\\d+) volume" })
  if result.reason ~= "match" then return 0 end
  return tonumber(result.captures and result.captures[2]) or 0
end

local function deed_ingot_volume()
  local result = support.command("read my deed", { "Volume:\\s*(\\d+)" })
  if result.reason ~= "match" then return 0 end
  return tonumber(result.captures and result.captures[2]) or 0
end

local function forge_items_with_own_ingot(info, _materials_info, recipe,
                                          quantity)
  local ingot_type = tostring(setting("crafting.use_own_ingot_type", ""))
  local volume = nil

  if not get_item(ingot_type .. " ingot") then
    if not get_item(ingot_type .. " deed") then
      message("Out of material/deeds for forging")
      error("workorders: out of forging material", 0)
    end
    volume = deed_ingot_volume()
    support.command("tap my deed")
    dr.wait_ms(1000)
    if not crafting.in_hands("ingot") then get_item(ingot_type .. " ingot") end
  end
  volume = volume or ingot_volume()
  stow_hands()

  local smelt = false
  if volume < quantity * recipe.volume then
    smelt = true
    if not get_item(ingot_type .. " deed") then
      message("Out of material/deeds for forging (need more volume)")
      stow_hands()
      error("workorders: out of forging material", 0)
    end
    deed_ingot_volume()
    support.command("tap my deed")
    dr.wait_ms(1000)
    if not crafting.in_hands("ingot") then get_item(ingot_type .. " ingot") end
    volume = ingot_volume()
  end
  stow_hands()

  if volume < quantity * recipe.volume then
    message("Insufficient material volume (have " .. volume .. ", need "
      .. (quantity * recipe.volume) .. ")")
    error("workorders: insufficient forging volume", 0)
  end

  local max_attempts = quantity + 5
  local attempts = 0
  while attempts < max_attempts do
    local remaining = logbook_remaining(info["logbook"])
    if remaining == nil then
      message("Could not read forging logbook remaining count")
      break
    end
    if remaining == 0 then break end
    run_smith(ingot_type, recipe, info)
    without_graceful_break(function()
      bundle_recorded(info["logbook"])
    end)
    handoff_after_item()
    attempts = attempts + 1
  end

  local remaining = logbook_remaining(info["logbook"])
  if remaining and remaining > 0 then
    message("Forging finished but logbook still needs " .. remaining
      .. " more")
  end

  if smelt then
    require_activity("smelt", "own-ingot forging")
    crafting.find_anvil()
    crafting.empty_crucible()
    for _ = 1, 2 do
      if not get_item(ingot_type .. " ingot") then
        message("Failed to get " .. ingot_type .. " ingot for smelting")
        break
      end
      support.command("put my ingot in crucible")
    end
    dr.activities.run("smelt", { argv = {} })
    stow_hands()
  end

  if not setting("crafting.deed_own_ingot", false) then return end
  local looked = support.command("look my deed packet", {
    "You count (\\d+) deed claim forms remaining",
    "I could not find what you were referring to",
  })
  if not (looked.reason == "match" and looked.pattern_index == 1) then
    crafting.ensure_copper_on_hand(
      crafting.cash_on_hand_platinum() * 10000)
    local deeds = (data.deeds or {})[crafting.town()]
    if deeds then
      crafting.order_item(deeds["room"], deeds["medium_number"])
      if not put_away("packet") then
        message("Failed to stow deed packet after ordering")
      end
    end
  end
  if not get_item(ingot_type .. " ingot") then
    message("Failed to get " .. ingot_type .. " ingot for deeding")
    return
  end
  if not get_item("packet") then
    message("Failed to get deed packet for deeding")
    return
  end
  support.command("push my ingot with packet")
  if not put_away("packet") then message("Failed to stow deed packet") end
  if not put_away("deed") then message("Failed to stow deed") end
end

local function turnin_items(info, recipe, quantity)
  for _ = 1, quantity do
    get_item(recipe.noun,
             tostring(setting("character.default_container", "") or ""))
    bundle_item(recipe.noun, info["logbook"])
    handoff_after_item()
  end
end

local function carve_items(info, materials_info, recipe, quantity)
  crafting.ensure_copper_on_hand(
    crafting.cash_on_hand_platinum() * 10000)
  local bone = recipe.material == "bone"
  local engineering_room = tonumber(setting("crafting.engineering_room", 0))
  if engineering_room == 0 then engineering_room = nil end
  if recipe.part then crafting.order_parts(recipe.part, quantity, state.belt) end
  for _ = 1, quantity do
    if bone then
      crafting.order_item(info["stock-room"], materials_info["stock-number"])
      crafting.stow_crafting_item(materials_info["stock-name"] .. " stack", state.belt)
    else
      crafting.order_item(info["stock-room"], materials_info["stock-number"])
    end
    crafting.find_shaping_room(engineering_room)
    piece_started()
    local result = dr.activities.run("carve", { argv = {
      tostring(recipe.chapter), recipe.name, materials_info["stock-name"],
      bone and "stack" or "deed", recipe.noun,
    } })
    if type(result) ~= "table" or result.ok ~= true then
      error("workorders: carve failed (" .. tostring(result.status) .. ")", 0)
    end
    bundle_item(recipe.noun, info["logbook"])
    handoff_after_item()
  end
end

local function tinker_items(info, materials_info, recipe, quantity)
  crafting.ensure_copper_on_hand(
    crafting.cash_on_hand_platinum() * 10000)
  local mats = setting("workorders.materials", {})
  local engineering_room = tonumber(setting("crafting.engineering_room", 0))
  if engineering_room == 0 then engineering_room = nil end
  local mechanism = type(mats) == "table"
    and tostring(mats.mechanism_ingot_type or "bronze") or "bronze"
  if recipe.part then
    local ordinary, mechanism_count = {}, 0
    for _, part in ipairs(recipe.part) do
      if tostring(part):find("mechanism", 1, true) then mechanism_count = mechanism_count + 1
      else ordinary[#ordinary + 1] = part end
    end
    crafting.order_parts(ordinary, quantity, state.belt)
    if mechanism_count > 0 then
      local made = dr.activities.run("tinker", { argv = {
        "mechanisms", mechanism,
        tostring(math.ceil(mechanism_count * quantity / 3)), "s5",
      } })
      if type(made) ~= "table" or made.ok ~= true then
        error("workorders: mechanism creation failed", 0)
      end
    end
  end
  for _ = 1, quantity do
    crafting.order_item(info["stock-room"], materials_info["stock-number"])
    crafting.stow_crafting_item(materials_info["stock-name"] .. " lumber", state.belt)
    crafting.find_shaping_room(engineering_room)
    piece_started()
    local result = dr.activities.run("tinker", { argv = {
      tostring(recipe.chapter), recipe.name, materials_info["stock-name"],
      recipe.noun, "skip", mechanism,
    } })
    if type(result) ~= "table" or result.ok ~= true then
      error("workorders: tinker failed (" .. tostring(result.status) .. ")", 0)
    end
    bundle_item(recipe.noun, info["logbook"])
    handoff_after_item()
  end
end

-- Remedies: Lich's workorders.lic 692-856, ported literally 2026-10-09
-- (Brachius: the first live remedies orders). Herb stacks in the crafting bag
-- are tapped, counted and combined (neighbours up to 75), and only the
-- shortfall is bought, in stacks of 25: herb 1 needs 25 volume per item,
-- herb 2 needs 2. Gathering a herb with no shop stock number (Lich's
-- alchemy forage/prepare) is not ported and stops loudly.
local HERB_ORDINALS = {
  "first", "second", "third", "fourth", "fifth", "sixth", "seventh",
  "eighth", "ninth", "tenth", "eleventh", "twelfth", "thirteenth",
  "fourteenth", "fifteenth", "sixteenth", "seventeenth", "eighteenth",
  "nineteenth", "twentieth",
}

local function count_combine_rem(stock_room, quantity, herb, herb_stock, is_herb2)
  local bag = crafting.bag()
  local found_stack = true
  local herb_volume_total, last_herb_volume, last_descriptor = 0, 0, ""
  -- Only the last word of a multi-word herb is tapped/counted ("red
  -- flower" vs "blue flower": the game refuses "count third red flower").
  local herb_for_tapping = herb
  do
    local words, current = {}, ""
    for index = 1, #tostring(herb) do
      local ch = string.sub(tostring(herb), index, index)
      if ch == " " then
        if current ~= "" then words[#words + 1] = current end
        current = ""
      else
        current = current .. ch
      end
    end
    if current ~= "" then words[#words + 1] = current end
    if #words > 0 then herb_for_tapping = words[#words] end
  end
  local need_herb_volume = is_herb2 and (quantity * 2) or (quantity * 25)
  local ordinals = {}
  for index, ordinal in ipairs(HERB_ORDINALS) do ordinals[index] = ordinal end
  while true do
    local stack_descriptor = table.remove(ordinals, 1)
    local tapped = support.command("tap " .. stack_descriptor .. " "
      .. herb_for_tapping .. " in my " .. bag, {
      "You tap (.*) inside your", "I could not find", "You lightly tap",
    })
    local herb_volume = 0
    if tapped.reason == "match" and tapped.pattern_index == 1 then
      local tap_item = tostring(tapped.captures and tapped.captures[2] or "")
      if string.find(tap_item, herb, 1, true) then
        local counted = support.command("count " .. stack_descriptor .. " "
          .. herb_for_tapping .. " in my " .. bag, {
          "I could not find", "You count out (\\d+) pieces",
        })
        if counted.reason == "match" and counted.pattern_index == 2 then
          herb_volume = tonumber(counted.captures and counted.captures[2]) or 0
        end
      end
    else
      found_stack = false
    end
    if herb_volume > 0 then
      herb_volume_total = herb_volume_total + herb_volume
      if (herb_volume + last_herb_volume) <= 75 and last_herb_volume > 0 then
        support.command("get " .. stack_descriptor .. " " .. herb_for_tapping
          .. " from my " .. bag, { "You get" })
        support.command("get " .. last_descriptor .. " " .. herb_for_tapping
          .. " from my " .. bag, { "You get" })
        local combined = support.command("combine", {
          "You combine", "That stack of herbs",
        })
        if combined.reason == "match" and combined.pattern_index == 1 then
          last_herb_volume = herb_volume + last_herb_volume
          table.insert(ordinals, 1, stack_descriptor)
        end
        stow_tool(crafting.left_hand())
        stow_tool(crafting.right_hand())
      else
        last_descriptor = stack_descriptor
        last_herb_volume = herb_volume
      end
    end
    if not (found_stack and #ordinals > 0) then break end
  end

  local herb_volume_to_purchase = need_herb_volume - herb_volume_total
  if herb_volume_to_purchase <= 0 then return end
  local herb_to_purchase = math.ceil(herb_volume_to_purchase / 25)
  if not herb_stock then
    error("FATAL: the herb '" .. tostring(herb) .. "' has no shop stock number"
      .. " in the crafting data, and gathering it (Lich's alchemy forage/"
      .. "prepare) is not ported; " .. herb_volume_to_purchase
      .. " volume short", 0)
  end
  for _ = 1, herb_to_purchase do
    crafting.order_item(stock_room, herb_stock)
    stow_tool(crafting.left_hand())
    stow_tool(crafting.right_hand())
  end
end

-- The game counts liquids in words ("There are forty parts left of the
-- water", "one hundred", "ninety-three").
local NUMBER_WORDS = {
  zero = 0, one = 1, two = 2, three = 3, four = 4, five = 5, six = 6,
  seven = 7, eight = 8, nine = 9, ten = 10, eleven = 11, twelve = 12,
  thirteen = 13, fourteen = 14, fifteen = 15, sixteen = 16, seventeen = 17,
  eighteen = 18, nineteen = 19, twenty = 20, thirty = 30, forty = 40,
  fifty = 50, sixty = 60, seventy = 70, eighty = 80, ninety = 90,
}
-- Plain-text word split (the engine disables Lua pattern matching;
-- spaces and hyphens separate words: "ninety-three", "one hundred").
local function plain_words(text)
  local words, current = {}, ""
  text = tostring(text or "")
  for index = 1, #text do
    local ch = string.sub(text, index, index)
    if ch == " " or ch == "-" then
      if current ~= "" then words[#words + 1] = current end
      current = ""
    else
      current = current .. ch
    end
  end
  if current ~= "" then words[#words + 1] = current end
  return words
end

local function number_from_words(text)
  local current = 0
  for _, word in ipairs(plain_words(string.lower(tostring(text or "")))) do
    if word == "hundred" then
      current = (current == 0 and 1 or current) * 100
    elseif NUMBER_WORDS[word] then
      current = current + NUMBER_WORDS[word]
    elseif word ~= "and" then
      return nil
    end
  end
  return current
end

-- Water and alcohol for remedies (Brachius 2026-10-09, GrayDR-native: Lich
-- never bought them). ONE stack of each lives in the crafting bag; before
-- a remedies order it is counted and topped up with whole tens from the
-- alchemy stock shop, never past the Crafting page's "Water and alcohol
-- to keep" (a stack holds 100): 53 on hand = buy four, combine four, 93.
local function top_up_liquid(info, noun, stock_number)
  if not stock_number then
    error("FATAL: the crafting data has no shop stock number for " .. noun
      .. " in this town; the remedies order cannot top it up", 0)
  end
  local keep = tonumber(setting("crafting.water_alcohol_keep", 100)) or 100
  local bag = crafting.bag()
  local counted = support.command("count " .. noun .. " in my " .. bag, {
    "There (?:are|is) (.+) parts? left of the", "I could not find",
  })
  local have = 0
  if counted.reason == "match" and counted.pattern_index == 1 then
    have = number_from_words(counted.captures and counted.captures[2])
    if have == nil then
      error("FATAL: could not read the " .. noun .. " count from \""
        .. tostring(counted.text or counted.match) .. "\"", 0)
    end
  end
  local tens = math.floor((keep - have) / 10)
  if tens <= 0 then
    message(noun .. ": " .. have .. " parts on hand; nothing to buy")
    return
  end
  message(noun .. ": " .. have .. " parts on hand; buying " .. tens .. " x 10")
  stow_hands()
  if have > 0 then get_item(noun, bag) end
  for _ = 1, tens do
    crafting.order_item(info["stock-room"], stock_number)
    if have > 0 then
      -- "combine water", never "combine my water" (live 2026-10-09: the
      -- "my" form answers "You must be holding both substances").
      local combined = support.command("combine " .. noun, {
        "You combine", "too bulky|would become unwieldy",
        "You must be holding both substances",
      })
      if combined.reason ~= "match" or combined.pattern_index ~= 1 then
        error("FATAL: combining the " .. noun .. " failed: \""
          .. tostring(combined.text or combined.match or "no answer") .. "\"", 0)
      end
    end
    have = have + 10
  end
  crafting.stow_crafting_item(noun, state.belt)
  message(noun .. ": " .. have .. " parts after the top-up")
end

-- Bin every stack of a herb left in the pack (Lich: dispose while exists?).
local function dispose_herb_stacks(herb)
  if not herb or herb == "" then return end
  for _ = 1, 20 do
    if not get_item(herb) then return end
    dr.items.dispose_trash(herb)
  end
end

-- The catalyst (Brachius 2026-10-09): one remedy scrapes ONE volume off the
-- nugget, an empty nugget vanishes without a word, and `count coal nugget
-- in my backpack` answers "About N volumes of material make up the coal
-- nugget." So at the START, with the water and alcohol, the nuggets in
-- the bag are counted (first and second, added up) and one more is bought
-- when the order needs more volumes than they hold; the leftover is kept
-- for the next order. Shard buys the gigantic nugget (100 volumes).
local function count_catalyst_volumes(catalyst, bag)
  local total = 0
  for _, ordinal in ipairs({ "first", "second" }) do
    local counted = support.command(
      "count " .. ordinal .. " " .. catalyst .. " in my " .. bag, {
        "About (\\d+) volumes? of material makes? up", "I could not find",
      })
    if counted.reason ~= "match" then
      error("FATAL: counting the " .. catalyst .. " answered nothing", 0)
    end
    if counted.pattern_index == 2 then return total end
    total = total + (tonumber(counted.captures and counted.captures[2]) or 0)
  end
  return total
end

local function stock_catalyst(info, quantity)
  if not info.catalyst then return end
  local have = count_catalyst_volumes(info.catalyst, crafting.bag())
  if have >= quantity then
    message(info.catalyst .. ": " .. have .. " volumes on hand; nothing to buy")
    return
  end
  message(info.catalyst .. ": " .. have .. " volumes on hand, " .. quantity
    .. " needed; buying one")
  stow_hands()
  crafting.order_item(info["catalyst-room"], info.catalyst_number)
  crafting.stow_crafting_item(info.catalyst, state.belt)
end

local function remedy_items(info, recipe, quantity)
  crafting.ensure_copper_on_hand(
    crafting.cash_on_hand_platinum() * 10000)
  stock_catalyst(info, quantity)
  top_up_liquid(info, "water", info["stock-number"])
  top_up_liquid(info, "alcohol", info["stock-number-a"])
  local herb2_needed = tostring(recipe.herb2 or "")
  count_combine_rem(info["stock-room"], quantity, recipe.herb1, recipe.herb1_stock, false)
  if herb2_needed == "" then
    herb2_needed = "na"
  else
    count_combine_rem(info["stock-room"], quantity, recipe.herb2, recipe.herb2_stock, true)
  end
  local alchemy_room = tonumber(setting("crafting.alchemy_room", 0)) or 0
  if alchemy_room > 0 then support.walk(alchemy_room, "alchemy room") end

  local retain = setting("workorders.retain_crafting_materials", false) == true
  local leftovers = 0
  for _ = 1, quantity do
    piece_started()
    local result = dr.activities.run("remedy", { argv = {
      "remedies", tostring(recipe.chapter), recipe.name,
      tostring(recipe.herb1 or ""), herb2_needed,
      tostring(info.catalyst or "coal nugget"),
      tostring(recipe.container or "mortar"), recipe.noun,
    } })
    if type(result) ~= "table" or result.ok ~= true then
      error("workorders: remedy failed (" .. tostring(result.status) .. ")", 0)
    end
    if not get_item(info["logbook"] .. " logbook") then
      message("Failed to get " .. info["logbook"] .. " logbook for bundling remedy")
      break
    end
    local bundled = support.command("bundle my " .. recipe.noun .. " with logbook", {
      "You notate", "You put", "You notice the workorder",
      "The work order requires items of a higher quality",
    })
    local answer = bundled.reason == "match" and bundled.pattern_index or 0
    if answer == 3 then
      -- The order wants a 5-use portion: split one off and bundle that.
      stow_tool(crafting.right_hand())
      support.command("Mark my " .. recipe.noun .. " at 5", { "You measure" })
      support.command("Break my " .. recipe.noun, { "You carefully" })
      local counted = support.command("count my first " .. recipe.noun, {
        "You count out (\\d+) uses remaining",
      })
      local count_value = counted.reason == "match"
        and tonumber(counted.captures and counted.captures[2]) or 0
      if count_value == 5 then
        if not put_away("second " .. recipe.noun) then
          message("Failed to stow second " .. recipe.noun)
        end
      else
        if not put_away("first " .. recipe.noun) then
          message("Failed to stow first " .. recipe.noun)
        end
      end
      leftovers = leftovers + 1
      bundle_item(recipe.noun, info["logbook"])
    elseif answer == 1 or answer == 2 then
      bundled_since_read = true
      piece_bundled(recipe.noun)
      if not put_away("logbook") then
        message("Failed to stow logbook after bundling remedy")
      end
    elseif answer == 4 then
      message("Work order requires higher quality items. Disposing and stopping.")
      dr.items.dispose_trash(recipe.noun)
      if not retain then
        dispose_herb_stacks(recipe.herb1)
        dispose_herb_stacks(recipe.herb2)
      end
      stow_tool(crafting.left_hand())
      stow_tool(crafting.right_hand())
      break
    else
      error("FATAL: no recognized reply to bundling the " .. tostring(recipe.noun)
        .. " with the " .. tostring(info["logbook"]) .. " logbook", 0)
    end
    handoff_after_item()
  end
  for _ = 1, leftovers do dr.items.dispose_trash(recipe.noun) end
  if retain then return end
  dispose_herb_stacks(recipe.herb1)
  dispose_herb_stacks(recipe.herb2)
end

-- Artificing: Lich's workorders.lic 1128-1230 and DRCC's sigil, fount
-- and brazier-room helpers, ported literally 2026-10-09 (Brachius: the first
-- live artificing orders).

-- DRCI.count_items_in_container: "rummage /C <noun> in my <bag>", then
-- count " <item>" followed by a non-word character in the answer.
local function last_word(text)
  text = tostring(text or "")
  local word = text
  for index = #text, 1, -1 do
    if string.sub(text, index, index) == " " then word = string.sub(text, index + 1); break end
  end
  return word
end
local function count_in_bag(item)
  local bag = crafting.bag()
  local rummaged = support.command("rummage /C " .. last_word(item) .. " in my " .. bag, {
    "^You rummage", "That would accomplish nothing",
  })
  if not (rummaged.reason == "match" and rummaged.pattern_index == 1) then return 0 end
  local text = tostring(rummaged.text or rummaged.match or "")
  local needle, count, from = " " .. item, 0, 1
  while true do
    local s, e = string.find(text, needle, from, true)
    if not s then break end
    local after = string.sub(text, e + 1, e + 1)
    local word_char = after ~= "" and (string.find("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_", after, 1, true) ~= nil)
    if not word_char then count = count + 1 end
    from = e + 1
  end
  return count
end

-- DRCC.order_enchant: order N times, stowing both hands after each.
local function order_enchant(stock_room, stock_needed, stock_number)
  for _ = 1, stock_needed do
    crafting.order_item(stock_room, stock_number)
    stow_tool(crafting.left_hand())
    stow_tool(crafting.right_hand())
  end
end

-- DRCC.check_for_existing_sigil?: enough scrolls in the bag, or buy the
-- shortfall when the sigil is sold; a hunted sigil that is short is a
-- loud stop naming it.
local function check_sigil(info, sigil, stock_number, quantity)
  if not sigil or sigil == "" then return end
  local have = count_in_bag(sigil .. " sigil-scroll")
  if have >= quantity then return end
  local more = quantity - have
  if stock_number then
    message("Need " .. more .. " more " .. sigil .. " sigil-scroll(s); buying")
    order_enchant(info["stock-room"], more, stock_number)
    return
  end
  error("FATAL: not enough " .. sigil .. " sigil-scrolls: have " .. have
    .. ", the order needs " .. quantity .. ", and " .. sigil
    .. " is not sold (it is hunted)", 0)
end

-- DRCC.fount: a fount with too few uses is binned and replaced.
local function check_fount(info, quantity)
  local tap = support.command("tap my fount", {
    "You tap .* inside your", "You tap .*your", "I could not find what you were referring to",
  })
  local uses_pattern = "This appears to be a crafting tool and it has approximately (\\d+) uses remaining"
  if tap.reason == "match" and tap.pattern_index <= 2 then
    local analyzed = support.command("analyze my fount", { uses_pattern })
    local uses = analyzed.reason == "match" and tonumber(analyzed.captures and analyzed.captures[2]) or nil
    if uses and uses < quantity + 1 then
      message("fount has " .. uses .. " uses; replacing it")
      crafting.get_crafting_item("fount", state.belt)
      dr.items.dispose_trash("fount")
      stow_hands()
      order_enchant(info["tool-room"], 1, info.fount)
    end
  elseif tap.reason == "match" then
    local on_brazier = support.command("tap my fount on my brazier", {
      "You tap", "I could not find what you were referring to",
    })
    if on_brazier.reason == "match" and on_brazier.pattern_index == 1 then
      local analyzed = support.command("analyze my fount on my brazier", { uses_pattern })
      local uses = analyzed.reason == "match" and tonumber(analyzed.captures and analyzed.captures[2]) or nil
      if uses and uses < quantity then stow_hands(); order_enchant(info["tool-room"], 1, info.fount) end
    else
      order_enchant(info["tool-room"], 1, info.fount)
    end
  end
end

-- DRCC.clean_brazier? lives in lib/61-crafting.lua (dr.crafting.brazier_clean).
local function brazier_clean() return crafting.brazier_clean(state.belt) end

local function enchanting_items(info, recipe, quantity)
  crafting.ensure_copper_on_hand(
    crafting.cash_on_hand_platinum() * 10000)
  -- Sigils: the same sigil named twice (three, four times) needs that
  -- many scrolls per piece. Lich's partial-match branches compare a name
  -- with a boolean and never fire; only the all-equal ones do.
  local names = {}
  for index = 1, 4 do names[index] = recipe["enchant_stock" .. index .. "_name"] end
  check_sigil(info, names[1], recipe.enchant_stock1, quantity)
  if names[2] and names[2] ~= "" then
    check_sigil(info, names[2], recipe.enchant_stock2,
      names[2] == names[1] and quantity * 2 or quantity)
  end
  if names[3] and names[3] ~= "" then
    check_sigil(info, names[3], recipe.enchant_stock3,
      (names[3] == names[1] and names[3] == names[2]) and quantity * 3 or quantity)
  end
  if names[4] and names[4] ~= "" then
    check_sigil(info, names[4], recipe.enchant_stock4,
      (names[4] == names[1] and names[4] == names[2] and names[4] == names[3]) and quantity * 4 or quantity)
  end
  -- Components (the totems) and parts: count what the bag holds, buy the rest.
  if recipe.item then
    local have = count_in_bag(last_word(recipe.noun))
    if have < quantity then
      message("Need " .. (quantity - have) .. " more enchanting components")
      order_enchant(info["stock-room"], quantity - have, recipe.item)
    end
  end
  if recipe.part then
    for _, part in ipairs(recipe.part) do
      local have = count_in_bag(part)
      if have < quantity then
        message("Need " .. (quantity - have) .. " more parts: " .. part)
        crafting.order_parts({ last_word(part) }, quantity - have, state.belt)
      end
    end
  end
  check_fount(info, quantity)
  stow_hands()
  -- DRCC.find_enchanting_room: the override, else the first brazier room
  -- with nobody else in it and a clean brazier.
  local room = tonumber(setting("crafting.enchanting_room", 0)) or 0
  if room > 0 then
    support.walk(room, "enchanting room")
  elseif type(info["brazier-rooms"]) == "table" and #info["brazier-rooms"] > 0 then
    local found = crafting.find_sorted_empty_room(info["brazier-rooms"], info["idle-room"], function()
      if tostring((dr.field("room") or {}).players or "") ~= "" then return false end
      return brazier_clean()
    end)
    if not found then error("FATAL: no free enchanting room found", 0) end
  end
  for count = 1, quantity do
    piece_started()
    local result = dr.activities.run("enchant", { argv = {
      tostring(recipe.chapter), recipe.name, recipe.noun,
    } })
    if type(result) ~= "table" or result.ok ~= true then
      error("workorders: enchant failed (" .. tostring(result and result.status) .. ")", 0)
    end
    local product = recipe.name:find("fount", 1, true) and "fount"
      or last_word(recipe.noun)
    bundle_item(product, info["logbook"])
    local remaining = logbook_remaining(info["logbook"])
    if remaining and count + remaining ~= quantity then break end
    handoff_after_item()
  end
end

-- ---- main -------------------------------------------------------------

local args = parse_arguments()
if not args then return show_help() end
-- `resume`: the discipline is the record's. No record = nothing to do.
local resume_record = nil
if args.resume then
  resume_record = record_get()
  if not resume_record then
    message("No crafting record: nothing to resume")
    return { ok = true, status = "not_needed" }
  end
  if not DISCIPLINES[tostring(resume_record.discipline)] then
    error("FATAL: the crafting record names an unknown discipline '"
      .. tostring(resume_record.discipline) .. "'", 0)
  end
  args.discipline = tostring(resume_record.discipline)
end
local discipline = args.discipline
state.discipline = discipline

if setting("workorders.force_heal", false) then
  dr.activities.run("safe-room", { argv = { "force" } })
end

local town = crafting.town()
local info_key = discipline
if discipline == "weaponsmithing" or discipline == "armorsmithing" then
  info_key = "blacksmithing"
end
if discipline == "tinkering" then info_key = "shaping" end
local info = (data[info_key] or {})[town]
if not info then
  message("No crafting settings found for discipline: " .. discipline)
  error("workorders: no town facts for " .. discipline .. " in " .. town, 0)
end

local carving_type = tostring(
  setting("workorders.carving_material_type", "") or "")
local overrides = setting("workorders.recipes", nil)
local override_names = type(overrides) == "table" and overrides[discipline]

local recipes = {}
local carving_material = discipline == "carving" and carving_type or nil
if override_names then
  local seen = {}
  for _, name in ipairs(override_names) do
    for _, recipe in ipairs(collect_recipes({
      types = { discipline }, name_contains = tostring(name),
      material = carving_material,
    })) do
      if not seen[recipe.name] then
        seen[recipe.name] = true
        recipes[#recipes + 1] = recipe
      end
    end
  end
else
  recipes = collect_recipes({
    types = { discipline }, work_order = true,
    material = carving_material,
  })
end

local item_name, quantity
if not args.repair and not args.continue and not args.resume
    and logbook_has_order(info["logbook"]) then
  message("Logbook is tracking an order; continuing it")
  args.continue = true
end
if args.continue then
  item_name, quantity = resume_work_order(info["logbook"], recipes)
elseif not args.repair and not args.resume then
  local diff_setting = setting("workorders.diff", nil)
  local diff = nil
  if type(diff_setting) == "table" then
    diff = diff_setting[discipline] or diff_setting.default
  elseif diff_setting ~= nil then
    diff = tostring(diff_setting)
  end
  item_name, quantity = request_work_order(recipes, info, discipline, diff)
end
local item = nil
for _, recipe in ipairs(recipes) do
  if recipe.name == item_name then item = recipe end
end

local materials = setting("workorders.materials", nil)
if type(materials) ~= "table" then materials = {} end
-- Lich base.yaml workorders_materials defaults; user values override.
local MATERIAL_DEFAULTS = {
  bone_type = "wolf", fabric_type = "burlap", knit_type = "yarn",
  metal_type = "bronze", stone_type = "alabaster", wood_type = "maple",
  mechanism_ingot_type = "bronze",
}
for key, value in pairs(MATERIAL_DEFAULTS) do
  if materials[key] == nil or materials[key] == "" then
    materials[key] = value
  end
end

local tools = {}
local skill = ""
local materials_info = nil
local craft = nil

if discipline == "blacksmithing" or discipline == "weaponsmithing"
    or discipline == "armorsmithing" then
  require_activity("smith", discipline)
  require_activity("forge", discipline)
  materials_info = (data.stock or {})[materials["metal_type"]]
  skill = "Forging"
  tools = crafting.tools(discipline)
  state.belt = crafting.belt()
  if setting("crafting.use_own_ingot_type", "") ~= "" then
    craft = function()
      forge_items_with_own_ingot(info, materials_info, item, quantity)
    end
  else
    craft = function() forge_items(info, materials_info, item, quantity) end
  end
elseif discipline == "tailoring" then
  materials_info = (data.stock or {})[materials["fabric_type"]]
  skill = "Outfitting"
  tools = crafting.tools(discipline)
  state.belt = crafting.belt()
  -- workorders.lic 1.0.1: `if item` (repair has none; continue may carry
  -- a complete order's recipe and still gets its chapter checked).
  if item then
    local chapter = item.chapter
    if chapter == 2 or chapter == 3 or chapter == 4 then
      craft = function()
        sew_or_knit_items(info, materials_info, item, quantity, "sewing")
      end
    elseif chapter == 5 then
      materials_info = (data.stock or {})[materials["knit_type"]]
      craft = function()
        sew_or_knit_items(info, materials_info, item, quantity, "knitting")
      end
    else
      message("Unknown chapter for tailoring item: " .. tostring(item_name))
      error("workorders: unknown tailoring chapter", 0)
    end
  end
elseif discipline == "shaping" then
  require_activity("shape", discipline)
  materials_info = (data.stock or {})[materials["wood_type"]]
  skill = "Engineering"
  tools = crafting.tools(discipline)
  state.belt = crafting.belt()
  craft = function() shape_items(info, materials_info, item, quantity) end
elseif discipline == "carving" or discipline == "tinkering" then
  local needed = discipline == "carving" and "carve" or "tinker"
  require_activity(needed, discipline)
  skill = "Engineering"
  tools = crafting.tools(discipline)
  state.belt = crafting.belt()
  if discipline == "carving" then
    local key = (item and item.material == "bone")
      and materials["bone_type"] or materials["stone_type"]
    materials_info = (data.stock or {})[key]
    craft = function() carve_items(info, materials_info, item, quantity) end
  else
    materials_info = (data.stock or {})[materials["wood_type"]]
    craft = function() tinker_items(info, materials_info, item, quantity) end
  end
elseif discipline == "remedies" then
  require_activity("remedy", discipline)
  skill = "Alchemy"
  tools = crafting.tools(discipline)
  state.belt = crafting.belt()
  craft = function() remedy_items(info, item, quantity) end
elseif discipline == "artificing" then
  require_activity("enchant", discipline)
  skill = "Enchanting"
  tools = crafting.tools(discipline)
  state.belt = crafting.belt()
  craft = function() enchanting_items(info, item, quantity) end
end

if args.repair then
  repair_items(info, tools)
  return { ok = true, status = "repaired" }
end

-- The resume entry (master-train's startup): the check, then done. The
-- order itself continues when the plan reaches its workorders step (the
-- logbook still tracks it).
if args.resume then
  resume_piece(resume_record, info, tools)
  return { ok = true, status = "complete", resumed = true,
           item = resume_record.recipe }
end

-- workorders.lic 1.0.1: a `continue` whose logbook is already complete
-- goes straight to the turn-in (before the mindstate gate, like Lich).
if args.continue and quantity == 0 then
  complete_work_order(info)
  if setting("workorders.repair", false) then
    repair_items(info, tools)
  end
  return { ok = true, status = "complete", item = item_name, quantity = 0,
           continued = true }
end

local max_mindstate = tonumber(
  setting("workorders.craft_max_mindstate", 34)) or 34
state.skill = skill
state.quantity = quantity
local mindstate = support.mindstate(skill)
if mindstate > max_mindstate then
  message("Exiting because your current mindstate for " .. skill .. " ("
    .. mindstate .. ") is over the set maximum craft_max_mindstate: "
    .. max_mindstate)
  return { ok = true, status = "mindstate" }
end

if not item then
  message("Accepted order for '" .. tostring(item_name)
    .. "' but no recipe matches it")
  error("workorders: no recipe for accepted order", 0)
end

-- workorders.lic 1.0.1: `turnin && !continue_order`.
if args.turnin and not args.continue then
  turnin_items(info, item, quantity)
else
  craft()
end

complete_work_order(info)

if setting("workorders.repair", false) then
  repair_items(info, tools)
end

return { ok = true, status = "complete", item = item_name,
         quantity = quantity, continued = args.continue and true or false }
