-- dr.equipment — combat-grade gear manager.
-- Port of Lich lib/dragonrealms/commons/equipmanager.rb (EquipmentManager)
-- plus the DRC::Item record (common.rb) and the DRCI delegates/pattern
-- families the manager consumes, for the hunt/combat engine
-- (2026-08-19 combat port; rewritten same day after arm-by-arm source
-- verification — the first draft's index-span classifier was structurally
-- wrong and is gone).
--
-- FIDELITY CONTRACT (never-save-time process):
--   * Classification mirrors Ruby case/when: the bput arm list is passed
--     verbatim (same patterns, same order), then the RETURNED substring is
--     re-matched against separate exhausted/failure/recovery pattern lists
--     in the same order the Ruby case tests them. Lich does NOT classify
--     by which arm matched; neither do we.
--   * Ruby String arms compile case-insensitive in Lich's bput; every
--     ported string arm therefore carries an explicit (?i). Ruby Regexp
--     arms keep their own case behavior. Ruby `when 'literal string'`
--     comparisons are String equality; ported as ==.
--   * Command text matches Lich exactly: EquipmentManager paths reference
--     items as "adj.noun" (Item#short_name, baseline-confirmed
--     "get my throwing.club"); DRCI text paths use item_ref ("my " prefix,
--     space-joined words, never dots).
--   * Lich's NilClass patch swallows nil derefs; every site that leaned on
--     it is ported as an explicit nil-guard with the same result.
--   * The pattern families are the FULL DRCI constants (common-items.rb),
--     carried locally per the standing decision (no 00-item-patterns
--     changes mid-port; consolidation is a separate approved cleanup).
--
-- Preserved Lich quirks (deliberate, do not "fix"):
--   * unload_weapon's release-string ground path is dead code upstream:
--     bput returns only the substring "As you release the string", so the
--     "the X tumbles" extraction never matches and the in-hand stow branch
--     handles it instead. Ported as-is.
--   * turn_to_weapon's /^Turn what?/ has an unescaped '?' (optional 't').
--   * verb_data with a nil transform_verb: Lich would send " my item";
--     we return false without sending. Same result (config error), one
--     fewer garbage command. Only deliberate command-stream deviation.
--   * notify_missing: Lich beeps (\a to the FE) around the bold lines;
--     GrayDR has no bell API yet, so the messages + 1s pause carry it.
--   * UserVars.equipmanager_debug plain-messaging is not ported (Lich
--     debug tooling, not behavior); dr.equipment.debug gates our own.
--
-- Load order: after 57-activity-support (uses lich_compat like 61-crafting).


dr.equipment = dr.equipment or {}
local equipment = dr.equipment

local function debug_enabled()
  return dr.equipment.debug == true
end

local function debug(text)
  local line = "[equipment] " .. text
  -- 62 loads before 63; the shared file logger exists by call time, but
  -- guard in case equipment debug ever fires outside the combat stack.
  if dr.combat_state ~= nil and dr.combat_state.debug_log ~= nil then
    dr.combat_state.debug_log(line)
  end
  if debug_enabled() then dr.log(line) end
end

-- Bold user-facing line (Lich::Messaging.msg("bold", ...)).
local function message(text)
  dr.log(text)
end

---------------------------------------------------------------------------
-- DRCI pattern families (common-items.rb constants, verified verbatim
-- 2026-08-19). Ordered arrays of PCRE strings. Ruby /.../i becomes (?i),
-- plain /.../ stays case-sensitive.
---------------------------------------------------------------------------

local P = {}
equipment.patterns = P

P.get_success = {
  "(?i)you draw (?!\\w+'s wounds)", "^You get", "^You pick", "^You pluck",
  "^You slip", "^You scoop", "^You deftly remove", "^You are already holding",
  "^You fade in for a moment as you", "^You carefully lift",
  "^You carefully remove .* from the bundle",
  "^With a flick of your wrist, you stealthily unsheath",
}
P.get_failure = {
  "^A magical force keeps you from grasping", "^You'll need both hands free",
  "^You need both hands free", "^You need a free hand",
  "^You can't pick that up with your hand that damaged",
  "^Your (left|right) hand is too injured", "^You just can't",
  "^You stop as you realize the .* is not yours",
  "^You can't reach that from here", "^You don't seem to be able to move",
  "^You should untie", "^You can't do that", "^Get what", "^I could not",
  "^What were you", "already in your inventory",
  "needs to be tended to be removed", "push you over the item limit",
  "rapidly decays away", "cracks and rots away",
  "^You should stop practicing your Athletics skill before you do that",
}
P.wear_success = {
  "^You put", "^You pull", "^You sling", "^You attach", "^You strap",
  "^You slide", "^You spin", "^You slip", "^You place", "^You hang",
  "^You tug", "^You struggle", "^You squeeze", "^You manage",
  "^You gently place", "^You toss one strap", "^You carefully loop",
  "^You work your way into", "^You are already wearing",
  "^Gritting your teeth, you grip", "^You expertly sling the",
  "put it on", "slide effortlessly onto your", "^You carefully arrange",
  "^A brisk chill rushes through you as you wear", "^You drape",
  "You lean over and slip your feet into the boots.",
  "^You reach down and step into", "Gritting your teeth",
}
P.wear_failure = {
  "^You can't wear", "^You (need to|should) unload", "close the fan",
  "^You don't seem to be able to move", "^Wear what", "^I could not",
  "^What were you",
}
P.tie_success = {
  "^You .*tie", "^You attach", "has already been tied off",
  "Tie it off when it's empty\\?",
}
P.tie_failure = {
  "^There's no more free ties", "^Tie what", "^You are a little too busy",
  "^You don't seem to be able to move", "^You must be holding",
  "^Your wounds hinder your ability to do that", "close the fan",
  "doesn't seem to fit",
}
P.untie_success = { "^You remove", "(?i)you untie" }
P.untie_failure = {
  "^You don't seem to be able to move", "^You fumble with the ties",
  "^You are a little too busy", "^You are a bit too busy", "^Untie what",
  "^What were you referring",
}
-- equipmanager.rb UNTIE_EXHAUSTED_PATTERNS: every UNTIE failure EXCEPT the
-- recoverable "too busy" pair (those live in the :tied failures list).
P.untie_exhausted = {
  "^You don't seem to be able to move", "^You fumble with the ties",
  "^Untie what", "^What were you referring",
}
P.remove_success = {
  "^Dropping your shoulder", "^The .* slide", "^Without any effort",
  "^You .* slide", "^You detach", "^You loosen", "^You pull",
  "^You.*remove", "^You slide", "^You sling", "^You slip", "^You struggle",
  "^You take", "(?i)you tug", "^You untie", "as you remove",
  "slide themselves off of your", "you manage to loosen", "you unlace",
  "^You slam the heels", "^You work your way out",
  "^Grunting with momentary exertion", "^With masterful grace, you ready",
  "^A brisk chill leaves you as you",
}
P.remove_failure = {
  "^You'll need both hands free", "^You need a free hand",
  "^You aren't wearing", "^You don't seem to be able to move",
  "^Remove what", "^I could not", "^What were you",
}
P.sheath_success = {
  "^Sheathing", "^You sheath", "^You secure your", "^You slip", "^You hang",
  "^You (easily )?strap", "^With a flick of your wrist,? you stealthily sheath",
  "^With fluid and stealthy movements you slip", "^The .* slides easily",
}
P.sheath_failure = {
  "^Sheath your .* where", "^There's no room", "is too small to hold that",
  "is too wide to fit", "^Your (left|right) hand is too injured",
}
P.put_away_success = {
  "^You put your .* in", "^You hold out", "^You stuff", "^You tuck",
  "^You open your pouch and put", "(?i)^You guide your", "(?i)^You nudge your",
  "^As you open your hand to release the",
  "nods toward you as your .* falls into the .* bin", "^You add",
  "^You rearrange", "^You combine the stacks", "^You secure",
  "(?i)^You drop", "(?i)^You set", "(?i)^You put",
  "^You carefully fit .* into your bundle", "^You gently set",
  -- SHEATH successes spliced in here by DRCI itself (STOW can route to a
  -- sheath); same order as the Ruby constant.
  "^Sheathing", "^You sheath", "^You secure your", "^You slip", "^You hang",
  "^You (easily )?strap", "^With a flick of your wrist,? you stealthily sheath",
  "^With fluid and stealthy movements you slip", "^The .* slides easily",
  "^You toss .* into",
}
P.put_away_failure = {
  "^Stow what", "^I can't find your container for stowing things in",
  "^Please rephrase that command", "^What were you referring to",
  "^I could not find what you were referring to",
  "^There isn't any more room in", "^There's no room",
  "^(The|That).* too heavy to go in there", "^You (need to|should) unload",
  "^You can't do that", "^You just can't get", "^You can't put items",
  "^You can only take items out", "^You don't seem to be able to move",
  "^Perhaps you should be holding that first",
  "^Containers can't be placed in",
  "^The .* is not designed to carry anything", "^You can't put that.*there",
  "^Weirdly, you can't manage .* to fit",
  "^\\[Containers can't be placed in", "even after stuffing it",
  "is too .* to (fit|hold)", "no matter how you arrange it", "close the fan",
  "to fit in the", "doesn't seem to want to leave you",
  "Oddly, when you attempt to stash it away safely", "completely full",
  "That doesn't belong in there!", "exerts a steady force preventing",
}
P.put_away_retry = {
  "Something appears different about", "perhaps try doing that again",
}
P.wield_success = {
  "(?i)you draw (?!\\w+'s wounds)", "^You deftly remove", "^You slip",
  "^With a flick of your wrist,? you stealthily unsheath",
  "^With fluid and stealthy movements you draw", "^The .* slides easily out",
}
P.wield_failure = { "^Wield what", "^Your (left|right) hand is too injured" }
P.swap_success = { "^You move" }
P.swap_failure = { "^Will alone cannot conquer the paralysis" }
P.unload_success = {
  -- Optional <dialogData> prefix: the game can prepend an AimTimer tag.
  "^(?:<dialogData.*?</dialogData>)?You unload",
  "^Your .* fall.*to your feet\\.$", "As you release the string",
  "^(?:<dialogData.*?</dialogData>)?You .* unloading",
}
P.unload_failure = {
  "But your .* isn't loaded", "You can't unload such a weapon",
  "You don't have a ranged weapon to unload",
  "You must be holding the weapon to do that",
  "You are a little too busy", "You don't seem to be able to move",
}
P.container_closed = { "^But that's closed", "^That is closed", "^While it's closed" }
P.open_success = {
  "^You open", "^You slowly open", "^The .* opens", "^You unbutton",
  "(It's|is) already open",
  "^You spread your arms, carefully holding your bag well away from your body",
}
P.open_failure = {
  "^Please rephrase that command", "^What were you referring to",
  "^I could not find what you were referring to",
  "^You don't want to ruin your spell just for that do you",
  "^It would be a shame to disturb the silence of this place for that",
  "^This is probably not the time nor place for that",
  "^You don't seem to be able to move", "^There is no way to do that",
  "^You can't do that", "^Open what",
}
P.tap_success = {
  "^You tap\\s(?!into).*", "^You (thump|drum) your finger", "^As you tap",
  "^The orb is delicate", "^You .* on the shoulder",
  "^You suddenly forget what you were doing",
}
P.tap_failure = {
  "^You don't seem to be able to move", "^I could not find",
  "^I don't know what you are referring to", "^What were you referring to",
}
P.lower_success = { "^You lower", "^As you open your hand to release the" }
P.lower_failure = {
  "^You don't seem to be able to move", "^But you aren't holding anything",
  "^Please rephrase that command", "^What were you referring to",
  "^I could not find what you were referring to",
}
P.braid_too_long = "The braided (.+) is too long"

-- equipmanager.rb STOW_RECOVERY_PATTERNS (appended to every stow_helper call).
P.stow_recovery = {
  "unload", "close the fan", "You are a little too busy",
  "You don't seem to be able to move", "is too small to hold that",
  "Your wounds hinder your ability to do that", "Sheath your .* where",
}

---------------------------------------------------------------------------
-- bput/fput wrappers + classification helpers.
---------------------------------------------------------------------------

-- The platform caps a bput call at 63 response patterns (Lich has no such
-- limit; DRCI stow families reach 96). When a call would exceed it, arms
-- are joined into ordered (?:...)|(?:...) alternation chunks. Family order
-- is preserved across chunks; within a chunk a same-position tie resolves
-- by alternative order, which matches Lich's arm-order tie-break for these
-- disjoint families. Classification is unaffected — it re-matches the
-- returned substring, never the arm index.
local BPUT_ARM_LIMIT = 60
local BPUT_CHUNK = 10

local function chunk_arms(arms)
  if #arms <= BPUT_ARM_LIMIT then return arms end
  local chunked = {}
  local piece = {}
  for _, pattern in ipairs(arms) do
    piece[#piece + 1] = "(?:" .. pattern .. ")"
    if #piece == BPUT_CHUNK then
      chunked[#chunked + 1] = table.concat(piece, "|")
      piece = {}
    end
  end
  if #piece > 0 then chunked[#chunked + 1] = table.concat(piece, "|") end
  return chunked
end
-- Exported for dr.combat_arcana's bput: the prep/cast message families
-- (114/111 arms) exceed the platform cap the same way the stow families
-- do, and chunking is safe for the same reason (classification always
-- re-matches the returned substring, never the arm index).
equipment.chunk_arms = chunk_arms

-- The one door (lib/05-command-door.lua). With arms: the caller's own
-- patterns, the matched SUBSTRING back, '' on timeout (DRC.bput's
-- contract, chunked under the engine cap). Without arms: a registry
-- send — data/command-messages.yaml supplies the answers and a missing
-- one is a FATAL stop.
local function exchange(command, arms, opts)
  -- Graceful stop (.gka): commands are the safe interruption points.
  -- Suppressed during combat and handoff execution; see 57's checkpoint.
  dr.activity_support.graceful_checkpoint()
  opts = opts or {}
  dr.spells.hold_for_autocast()
  if arms == nil then
    local result = dr.command(command)
    return result.match or ""
end
dr.wait_roundtime()
local result = dr.command(command, chunk_arms(arms), {
  scope = "line", case_insensitive = true, complete_on_prompt = false,
  timeout_ms = math.floor((opts.timeout_seconds or 15) * 1000 + 0.5),
})
if result.reason == "match" then
  return result.match or ""
elseif result.reason == "timeout" and not opts.suppress_no_match then
  dr.log("No match was found after " .. tostring(opts.timeout_seconds or 15)
         .. " seconds for command '" .. command .. "'")
elseif result.reason == "blocked" then
  error("FATAL: '" .. command .. "' " .. tostring(result.error), 0)
end
return ""
end

-- One flat arm list from families, order preserved (splat equivalent).
local function flatten(...)
  local arms = {}
  for _, family in ipairs({ ... }) do
    if type(family) == "table" then
      for _, pattern in ipairs(family) do arms[#arms + 1] = pattern end
    else
      arms[#arms + 1] = family
    end
  end
  return arms
end

-- Ruby `when *PATTERN_LIST` equivalent: re-match the returned substring.
local function match_any(patterns, text)
  if text == nil or text == "" then return false end
  for _, pattern in ipairs(patterns or {}) do
    if dr.match(pattern, text) then return true end
  end
  return false
end

-- Whitespace word split. The sandbox guards string.gmatch/match/find/gsub
-- against Lua pattern syntax (CPU safety), so this scans plainly; regex
-- extraction goes through dr.captures.
local function split_words(text)
  local words = {}
  local current = ""
  for i = 1, #text do
    local ch = text:sub(i, i)
    if ch == " " or ch == "\t" then
      if current ~= "" then
        words[#words + 1] = current
        current = ""
      end
    else
      current = current .. ch
    end
  end
  if current ~= "" then words[#words + 1] = current end
  return words
end
equipment.split_words = split_words

---------------------------------------------------------------------------
-- DRC::Item (common.rb). Records come from the character's one shared
-- `gear.items` list used by every equipment consumer.
---------------------------------------------------------------------------

local COMMON_RANGED =
  "^(bow|shortbow|longbow|crossbow|stonebow|latchbow|slurbow|lockbow"
  .. "|pelletbow|arbalest|sling|slingshot|blowgun)$"
local RACIAL_RANGED =
  "^(jranoki|uku'uan|uku'uanstaho|chunenguti|hhr'ibu|guti|mahil"
  .. "|taisgwelduan|chyeb|sverfil|tangara|alaer|kari|wami|usus|srigos"
  .. "|href|vrope|falocisana|stof|dzelt)$"

local function ranged_weapon(noun)
  if noun == nil or noun == "" then return false end
  return dr.match("(?i)" .. COMMON_RANGED, noun)
    or dr.match("(?i)" .. RACIAL_RANGED, noun)
end

local Item = {}
Item.__index = Item
equipment.Item = Item

function Item.new(fields)
  local item = setmetatable({}, Item)
  item.name = fields.name
  item.leather = fields.is_leather
  item.worn = fields.is_worn == true
  item.hinders_lockpicking = fields.hinders_lockpicking
  item.container = fields.container
  item.swappable = fields.swappable == true
  item.tie_to = fields.tie_to
  item.adjective = fields.adjective
  item.bound = fields.bound == true
  item.wield = fields.wield == true
  item.transforms_to = fields.transforms_to
  item.transform_verb = fields.transform_verb
  item.transform_text = fields.transform_text
  if fields.lodges == nil then item.lodges = true else item.lodges = fields.lodges == true end
  item.skip_repair = fields.skip_repair == true
  if fields.ranged == nil then item.ranged = ranged_weapon(item.name)
  else item.ranged = fields.ranged == true end
  if fields.needs_unloading == nil then item.needs_unloading = item.ranged
  else item.needs_unloading = fields.needs_unloading == true end
  return item
end

-- "adj.noun" command reference (baseline-confirmed dot form).
function Item:short_name()
  if self.adjective and self.adjective ~= "" then
    return self.adjective .. "." .. self.name
  end
  return self.name
end

-- /\badj.*\bnoun/i without the flag prefix, for embedding inside a larger
-- case-sensitive pattern as (?i:...) — Ruby regex interpolation preserves
-- the inner /i the same way.
function Item:short_regex_body()
  if self.adjective and self.adjective ~= "" then
    return "\\b" .. self.adjective .. ".*\\b" .. self.name
  end
  return "\\b" .. tostring(self.name)
end

function Item:short_regex()
  return "(?i)" .. self:short_regex_body()
end

function Item:embedded_regex()
  return "(?i:" .. self:short_regex_body() .. ")"
end

function Item:matches(description)
  if description == nil or description == "" then return false end
  return dr.match(self:short_regex(), tostring(description))
end

-- Item.from_text: Ruby sub('.', ' ') converts only the FIRST dot; then
-- squeeze/strip/split; >1 word -> first=adjective + last=noun.
function Item.from_text(text)
  if text == nil then return nil end
  local normalized = tostring(text)
  local dot = normalized:find(".", 1, true)
  if dot then
    normalized = normalized:sub(1, dot - 1) .. " " .. normalized:sub(dot + 1)
  end
  local words = split_words(normalized)
  if #words == 0 then return nil end
  if #words > 1 then
    return Item.new({ adjective = words[1], name = words[#words] })
  end
  return Item.new({ name = words[1] })
end

---------------------------------------------------------------------------
-- Hands (DRC.left_hand/right_hand): display text collapsed by
-- fix_dr_bullshit — one adjective + one noun, 'ball and chain' special.
-- Same algorithm as the live-proven dr.crafting mirror, on dr.hands().
---------------------------------------------------------------------------

local function fix_dr_bullshit(text)
  if text == nil or text == "" then return nil end
  local words = split_words(tostring(text))
  if #words <= 2 then return text end
  local collapsed = tostring(text)
  local at = collapsed:find(" and chain", 1, true)
  if collapsed:find("ball and chain", 1, true) and at then
    collapsed = collapsed:sub(1, at - 1) .. collapsed:sub(at + #" and chain")
    words = split_words(collapsed)
    if #words <= 2 then return collapsed end
  end
  return words[1] .. " " .. words[#words]
end

function equipment.right_hand()
  local hand = dr.hands().right
  if hand.empty then return nil end
  return fix_dr_bullshit(hand.text)
end

function equipment.left_hand()
  local hand = dr.hands().left
  if hand.empty then return nil end
  return fix_dr_bullshit(hand.text)
end

function equipment.right_hand_noun()
  local hand = dr.hands().right
  if hand.empty then return nil end
  return hand.noun
end

function equipment.left_hand_noun()
  local hand = dr.hands().left
  if hand.empty then return nil end
  return hand.noun
end

local function hands_snapshot()
  return { equipment.left_hand(), equipment.right_hand() }
end

-- Ruby `[left, right].compact`: a dense list of the held items only.
-- `ipairs({ left, right })` is NOT that — with an empty LEFT hand the
-- array is { [2] = right } and ipairs stops at index 1, so the right
-- hand was silently skipped (caught 2026-09-12 by the reconnect-recovery
-- probe: a bow held right-hand-only was never returned to its home and
-- empty_hands reported success with the bow still in hand).
local function compact_hands(left, right)
  local held = {}
  if left then held[#held + 1] = left end
  if right then held[#held + 1] = right end
  return held
end

local function hands_changed(snapshot)
  local now = hands_snapshot()
  return now[1] ~= snapshot[1] or now[2] ~= snapshot[2]
end

-- DRCI.in_hand? by short_regex against the collapsed hand text.
function equipment.in_hand(item, which)
  if item == nil then return false end
  if type(item) == "string" then item = Item.from_text(item) end
  if item == nil then return false end
  which = string.lower(tostring(which or "either"))
  local left, right = equipment.left_hand(), equipment.right_hand()
  if which == "left" then return left ~= nil and item:matches(left) end
  if which == "right" then return right ~= nil and item:matches(right) end
  if which == "both" then
    return left ~= nil and item:matches(left)
      and right ~= nil and item:matches(right)
  end
  if which == "either" then
    return (left ~= nil and item:matches(left))
      or (right ~= nil and item:matches(right))
  end
  message("DRCI: Unknown hand: " .. which
          .. ". Valid options are: left, right, either, both")
  return false
end

function equipment.in_hands(item) return equipment.in_hand(item, "either") end

-- DRC.get_noun: last a-z/-/' run. Lich strips flavor text first; inputs
-- here are short_names and collapsed hand text, which never carry flavor.
function equipment.get_noun(text)
  if text == nil then return nil end
  local capture = dr.captures("(?i)([a-z'-]+)\\s*$", tostring(text))
  return capture and capture[2] or nil
end

-- XML-feed hand check (equipmanager#item_noun_in_hands?).
local function item_noun_in_hands(noun)
  if noun == nil then return false end
  local hands = dr.hands()
  return hands.left.noun == noun or hands.right.noun == noun
end

-- DRCI.item_ref: 'my ' prefix unless already my-prefixed or an #id.
local function item_ref(text)
  if text == nil then return nil end
  if dr.match("(?i)^(my |#)", tostring(text)) then return tostring(text) end
  return "my " .. tostring(text)
end

---------------------------------------------------------------------------
-- Gear list + gear sets from configuration (settings.gear / gear_sets).
---------------------------------------------------------------------------

local state = { items = nil, gear_sets = nil }

-- gear_list.flatten.uniq, order preserved (Lich allows nested set lists).
local function flatten_set(list, flat, seen)
  for _, entry in ipairs(list or {}) do
    if type(entry) == "table" then
      flatten_set(entry, flat, seen)
    elseif type(entry) == "string" and not seen[entry] then
      seen[entry] = true
      flat[#flat + 1] = entry
    end
  end
end

local function load_items()
  if state.items then return state.items end
  local gear_config = dr.settings.get("gear")
  local gear = type(gear_config) == "table" and gear_config.items or nil
  -- Read-only migration fallback for profiles not yet saved through the Gear
  -- page. The Studio hides this obsolete key and removes it on the next Gear
  -- save; new configuration is never written here.
  if type(gear) ~= "table" or #gear == 0 then
    gear = dr.settings.get("combat_gear")
  end
  state.items = {}
  if type(gear) == "table" then
    for _, fields in ipairs(gear) do
      if type(fields) == "table" then
        state.items[#state.items + 1] = Item.new({
          name = fields.noun or fields.name,
          adjective = fields.adjective,
          is_worn = fields.worn == true or fields.is_worn == true,
          hinders_lockpicking = fields.hinders_lockpicking,
          container = fields.container,
          tie_to = fields.belt or fields.tie_to,
          swappable = fields.swappable,
          skip_repair = fields.repair == "never" or fields.skip_repair,
        })
      end
    end
  end
  local sets = dr.settings.get("gear_sets")
  state.gear_sets = {}
  if type(sets) == "table" then
    for name, list in pairs(sets) do
      local flat = {}
      flatten_set(list, flat, {})
      state.gear_sets[name] = flat
    end
  end
  return state.items
end

function equipment.items() return load_items() end

-- Flattened description list for one configured gear set (nil if absent).
function equipment.gear_set(name)
  load_items()
  return state.gear_sets[name]
end

function equipment.item_by_desc(description)
  if description == nil or description == "" then return nil end
  for _, item in ipairs(load_items()) do
    if item:matches(description) then return item end
  end
  return nil
end

-- EquipmentManager#listed_item? (combat-trainer calls is_listed_item?).
equipment.listed_item = equipment.item_by_desc

function equipment.desc_to_items(descriptions)
  local items = {}
  for _, description in ipairs(descriptions or {}) do
    local item = equipment.item_by_desc(description)
    if item then items[#items + 1] = item end
  end
  return items
end

---------------------------------------------------------------------------
-- INV COMBAT snapshot (get_combat_items). Lich issues it via the quiet
-- issue_command utility; the command still reaches the game (it is in the
-- baselines) with only the echo hidden. We send it as an engine command
-- and read the response lines from the transaction.
---------------------------------------------------------------------------
function equipment.get_combat_items()
  -- Plain command class: a non-general class needs a dispatch lease the
  -- combat scripts never hold (live-caught 2026-08-19: "missing
  -- inventory lease" killed the first hunt at wear_equipment_set).
  local result = dr.command("inv combat", {
    "Use INVENTORY HELP for more options",
  }, { scope = "line", timeout_ms = 10000, complete_on_prompt = false })
  if result.reason ~= "match" then
    debug("inv combat yielded no terminator: " .. tostring(result.reason))
    return {}
  end
  local combat_items = {}
  local saw_header = false
  for _, line in ipairs(result.lines or {}) do
    local trimmed = dr.captures("^\\s*(.*?)\\s*$", tostring(line))
    local text = trimmed and trimmed[2] or ""
    if text == "All of your worn combat equipment:" then
      saw_header = true
    elseif saw_header and text ~= ""
        and text ~= "You aren't wearing anything like that."
        and not text:find("Use INVENTORY HELP", 1, true)
        and dr.match("(?i)^(?:a|an|some|the)\\s", text) then
      combat_items[#combat_items + 1] = text
    end
  end
  return combat_items
end

-- matching_combat_items / worn_items: worn combat items matching the list.
-- Accepting an existing snapshot lets a safety boundary both repair and
-- verify against one authoritative INV COMBAT response when no repair was
-- needed.
local function matching_worn_items(descriptions, combat_items)
  local filter = equipment.desc_to_items(descriptions)
  local worn = equipment.desc_to_items(combat_items or {})
  local matched = {}
  for _, item in ipairs(worn) do
    for _, wanted in ipairs(filter) do
      if item == wanted then
        matched[#matched + 1] = item
        break
      end
    end
  end
  return matched
end

function equipment.worn_items(descriptions)
  return matching_worn_items(descriptions, equipment.get_combat_items())
end

---------------------------------------------------------------------------
-- DRC posture/combat helpers (common.rb, verbatim arms).
---------------------------------------------------------------------------

local CANNOT_STAND = "unconscious|plummeting to your death"
  .. "|prevents you from standing|don't seem to be able to move"
  .. "|overburdened and cannot|weight of all your possessions"
  .. "|no room to do much of anything"

-- DRC.fix_standing: loop until standing; every arm is a Ruby String, so
-- (?i). A timeout ('') matches nothing and loops again — Lich behavior.
function equipment.fix_standing()
  while true do
    if dr.status("IconSTANDING") == "y" then return end
    local response = exchange("stand", {
      "(?i)You stand", "(?i)You are so unbalanced", "(?i)As you stand",
      "(?i)You are already", "(?i)weight of all your possessions",
      "(?i)You are overburdened and cannot", "(?i)You're unconscious",
      "(?i)You swim back up into a vertical position",
      "(?i)You don't seem to be able to move to do that",
      "(?i)prevents you from standing", "(?i)You're plummeting to your death",
      "(?i)There's no room to do much of anything here",
    })
    if dr.match(CANNOT_STAND, response) then return end
  end
end

local RETREAT_ESCAPE = {
  "You are already as far away as you can get", "You retreat from combat",
  "You sneak back out of combat", "Retreat to where",
  "There's no place to retreat to",
}
local RETREAT_PROGRESS = {
  "retreat", "sneak", "grip on you", "grip remains solid", "You try to back",
  "You must stand first", "You stop advancing", "You are already",
}

-- DRC.retreat: gate on live NPCs minus the ignored list, then loop
-- retreat/fix_standing until an escape message — forever, like Lich.
-- combat-trainer calls it with no args; DRCA.ritual passes
-- settings.ignored_npcs (the reason the parameter exists here).
function equipment.retreat(ignored)
  local roster = (dr.field("room") or {}).npc_roster or {}
  local live = 0
  for _, npc in ipairs(roster) do
    if not npc.dead then
      local skip = false
      for _, name in ipairs(ignored or {}) do
        if npc.display_name == name then
          skip = true
          break
        end
      end
      if not skip then live = live + 1 end
    end
  end
  if live == 0 then return end
  while true do
    local response = exchange("retreat", flatten(RETREAT_ESCAPE, RETREAT_PROGRESS))
    if match_any(RETREAT_ESCAPE, response) then return true end
    equipment.fix_standing()
  end
end

-- DRC.stop_playing (verbatim String arms).
local function stop_playing()
  exchange("stop play", {
    "(?i)You stop playing your song", "(?i)In the name of",
    "(?i)But you're not performing",
  })
end

---------------------------------------------------------------------------
-- DRCI delegates (common-items.rb, text-reference layer).
---------------------------------------------------------------------------

-- DRCI.lower_item?: gate on held, pick the hand, LOWER GROUND <hand>.
function equipment.lower_item(description)
  local item = Item.from_text(description)
  if not equipment.in_hands(item) then return false end
  local hand = equipment.in_hand(item, "left") and "left" or "right"
  local response = exchange("lower ground " .. hand,
                        flatten(P.lower_success, P.lower_failure))
  return match_any(P.lower_success, response)
end

-- DRCI.tap: "tap my X [from my Y]" (nil container leaves Lich's trailing
-- space); returns the bput substring.
function equipment.drci_tap(text, container)
  if text == nil then return nil end
  local from = ""
  if container then
    if dr.match("(?i)^(in|on|under|behind|from) ", tostring(container)) then
      from = tostring(container)
    else
      from = "from " .. item_ref(container)
    end
  end
  return exchange("tap " .. item_ref(text) .. " " .. from,
              flatten(P.tap_success, P.tap_failure))
end

-- DRCI.inside?: !!(tap =~ /inside/) (common-items.rb:815-817).
function equipment.drci_inside(text, container)
  local response = equipment.drci_tap(text, container)
  return response ~= nil and dr.match("inside", response) or false
end

-- DRCI.wearing?: !!(tap =~ /wearing/) (common-items.rb:806-808).
function equipment.drci_wearing(text)
  local response = equipment.drci_tap(text)
  return response ~= nil and dr.match("wearing", response) or false
end

-- DRCI.exists?: tap-based existence check.
function equipment.drci_exists(text, container)
  local response = equipment.drci_tap(text, container)
  return match_any(P.tap_success, response)
end

-- DRCI.open_container? (container text arrives already qualified).
function equipment.open_container(container)
  local response = exchange("open " .. tostring(container),
                        flatten(P.open_success, P.open_failure))
  return match_any(P.open_success, response)
end

-- DRCI.stow_hand: braid disposal + retry patterns; STOW families are
-- GET+PUT_AWAY combined (STOW_ITEM_*).
local function drci_stow_hand(side, retries)
  retries = retries or 3
  if retries <= 0 then
    message("DRCI: stow_hand exceeded max retries")
    return false
  end
  local stow_success = flatten(P.get_success, P.put_away_success)
  local response = exchange("stow " .. side,
    flatten({ P.braid_too_long }, P.container_closed, stow_success,
            P.get_failure, P.put_away_failure, P.put_away_retry))
  local braid = dr.captures("The braided (.+) is too long", tostring(response))
  if braid then
    return dr.items.dispose_trash(equipment.get_noun(braid[2]))
  elseif match_any(P.put_away_retry, response) then
    return drci_stow_hand(side, retries - 1)
  elseif match_any(stow_success, response) then
    return true
  end
  return false
end
equipment.drci_stow_hand = drci_stow_hand

-- DRCI.get_item / get_item_safe / get_item_unsafe: "get my X [from my Y]",
-- failure arms first, then verify by hand REGEX (in_hands?) with a 10x0.1s
-- poll; eddy-portal fallback when the container mentions "portal".
local function drci_get_item(text, container)
  if text == nil then return false end
  if type(container) == "table" then
    for _, each in ipairs(container) do
      if drci_get_item(text, each) then return true end
    end
    return false
  end
  local ref = item_ref(text)
  local from = nil
  if container then
    local cref = container
    if not dr.match("(?i)^(in|on|under|behind|from) ", tostring(container)) then
      cref = item_ref(container)
      from = "from " .. cref
    else
      from = cref
    end
  end
  local noun = equipment.get_noun(ref)
  -- Ruby builds "get #{item} #{from}"; a nil container interpolates to a
  -- trailing space. Mirrored for command-stream fidelity.
  local command = "get " .. ref .. " " .. (from or "")
  exchange(command, flatten(P.get_failure, P.get_success))
  for _ = 1, 10 do
    if equipment.in_hands(noun) then break end
    dr.wait_ms(100)
  end
  if equipment.in_hands(noun) then return true end
  if container and dr.match("(?i)\\bportal\\b", tostring(container)) then
    -- DRCI.get_item_from_eddy_portal?: open the eddy, LOOK to force the
    -- contents to load, then one more get (success classified by arms).
    if not equipment.open_container("my eddy") then return false end
    local look = exchange("look in portal in my eddy",
      flatten(P.container_closed,
              { "^You rummage through .* and see (.*)\\.",
                "^In the .* you see (.*)\\.", "(?i)there is nothing" },
              { "^You don't seem to be able to move", "^I could not find",
                "^I don't know what you are referring to",
                "^What were you referring to" }))
    if look == "" then return false end
    local retry = exchange("get " .. ref .. " " .. tostring(from),
                       flatten(P.get_success, P.get_failure))
    return match_any(P.get_success, retry)
  end
  return false
end
equipment.drci_get_item = drci_get_item

-- DRCI.get_item_if_not_held?.
local function drci_get_item_if_not_held(text, container)
  if text == nil then return false end
  if equipment.in_hands(text) then return true end
  return drci_get_item(text, container)
end
equipment.drci_get_item_if_not_held = drci_get_item_if_not_held

-- DRCI.put_away_item? (nil container -> "stow my X"): closed-container
-- open-and-retry, item-update retry patterns, 3 retries.
local function drci_put_away_item(text, container, retries, preposition)
  retries = retries or 3
  preposition = preposition or "in"
  if type(container) == "table" then
    for _, each in ipairs(container) do
      if drci_put_away_item(text, each, retries, preposition) then return true end
    end
    return false
  end
  if retries <= 0 then
    message("DRCI: put_away_item_unsafe? exceeded max retries")
    return false
  end
  local ref = item_ref(text)
  local cref = container and item_ref(container) or nil
  local command = cref and ("put " .. ref .. " " .. preposition .. " " .. cref)
    or ("stow " .. ref)
  local response = exchange(command,
    flatten(P.container_closed, P.put_away_success, P.put_away_failure,
            P.put_away_retry))
  if match_any(P.container_closed, response) then
    -- (Brachius 2026-09-20: scripts never open containers to recover; a closed container is a hard stop so the closer gets found)
    error("FATAL: " .. tostring(container or "the container") .. " is closed; " .. command .. " was refused. Nothing opens containers any more: find what closed it.", 0)
  elseif match_any(P.put_away_retry, response) then
    return drci_put_away_item(text, container, retries - 1, preposition)
  elseif match_any(P.put_away_success, response) then
    return true
  end
  return false
end
equipment.drci_put_away_item = drci_put_away_item

---------------------------------------------------------------------------
-- unload_weapon: unload, then recover the ammo exactly as equipmanager.rb
-- does (ground path preserved as upstream dead code — see header).
---------------------------------------------------------------------------
function equipment.unload_weapon(name)
  local response = exchange("unload my " .. tostring(name),
                        flatten(P.unload_success, P.unload_failure))
  dr.wait_roundtime()

  local ammo = nil
  local fell = dr.captures("^Your (.*?) fall.* from your .* to your feet\\.$",
                           tostring(response))
  if fell then
    local words = split_words(fell[2])
    ammo = words[#words]
  end
  if ammo == nil and response:find("As you release the string", 1, true) then
    local tumbled = dr.captures("the (\\w+) tumbles", tostring(response))
    ammo = tumbled and tumbled[2] or nil
  end

  if ammo then
    if not equipment.lower_item(name) then
      message("EquipmentManager: Unable to lower " .. tostring(name)
              .. " to pick up ammo")
      return false, response
    end
    drci_put_away_item(ammo)
    if not drci_get_item(name) then
      message("EquipmentManager: Unable to pick " .. tostring(name)
              .. " back up after unloading")
      return false, response
    end
    return true, response
  end

  if match_any(P.unload_success, response) then
    -- Ammo landed in a hand: stow whichever hand is NOT the weapon,
    -- comparing by noun (robust to the AimTimer tag and to ammo nouns
    -- containing the weapon noun).
    local weapon_noun = equipment.get_noun(name)
    local held = { left = equipment.left_hand(), right = equipment.right_hand() }
    for _, side in ipairs({ "left", "right" }) do
      local text = held[side]
      if text ~= nil and equipment.get_noun(text) ~= weapon_noun then
        if not drci_stow_hand(side) then
          message("EquipmentManager: Unable to stow ammo from " .. side .. " hand")
          return false, response
        end
      end
    end
    return true, response
  end
  return false, response
end

---------------------------------------------------------------------------
-- stow_helper + stow_by_type + stow_weapon
---------------------------------------------------------------------------
local STOW_HELPER_MAX_RETRIES = 10
local stow_by_type -- forward declaration (used by remove_item above its def)

-- Classification follows the Ruby case ORDER: recovery arms first (so a
-- response like "close the fan" that also sits in a failure family RECOVERS
-- rather than failing), then the recovery catch-all, then failures.
local function stow_helper(action, weapon_name, accept, failure, retries)
  retries = retries or STOW_HELPER_MAX_RETRIES
  if retries <= 0 then
    message("EquipmentManager: stow_helper exceeded max retries for '"
            .. action .. "'")
    return false
  end
  local response = exchange(action, flatten(accept, failure or {}, P.stow_recovery))
  if response == "" then
    message("EquipmentManager: stow_helper got no response for '" .. action .. "'")
    return false
  end
  if dr.match("unload", response) then
    equipment.unload_weapon(weapon_name)
    return stow_helper(action, weapon_name, accept, failure, retries - 1)
  elseif dr.match("close the fan", response) then
    exchange("close my " .. tostring(weapon_name))
    return stow_helper(action, weapon_name, accept, failure, retries - 1)
  elseif dr.match("You are a little too busy", response) then
    equipment.retreat()
    return stow_helper(action, weapon_name, accept, failure, retries - 1)
  elseif dr.match("You don't seem to be able to move", response) then
    dr.wait_ms(1000)
    return stow_helper(action, weapon_name, accept, failure, retries - 1)
  elseif dr.match("is too small to hold that", response) then
    exchange("swap my " .. tostring(weapon_name))
    return stow_helper(action, weapon_name, accept, failure, retries - 1)
  elseif dr.match("Your wounds hinder your ability to do that", response)
      or dr.match("Sheath your .* where", response) then
    return stow_helper("stow my " .. tostring(weapon_name), weapon_name,
                       P.put_away_success, P.put_away_failure, retries - 1)
  elseif match_any(P.stow_recovery, response) then
    message("EquipmentManager: stow_helper unhandled recovery for '" .. action
            .. "': " .. response)
    return false
  end
  if match_any(failure or {}, response) then
    message("EquipmentManager: stow_helper failed for '" .. action .. "': "
            .. response)
    return false
  end
  return true
end

stow_by_type = function(item)
  if item.tie_to then
    return stow_helper("tie my " .. item:short_name() .. " to my " .. tostring(item.tie_to),
                       item:short_name(), P.tie_success, P.tie_failure)
  elseif item.wield then
    return stow_helper("sheath my " .. item:short_name(), item:short_name(),
                       P.sheath_success, P.sheath_failure)
  elseif item.container then
    return stow_helper("put my " .. item:short_name() .. " in my " .. tostring(item.container),
                       item:short_name(), P.put_away_success, P.put_away_failure)
  end
  return stow_helper("stow my " .. item:short_name(), item:short_name(),
                     P.put_away_success, P.put_away_failure)
end
equipment.stow_by_type = stow_by_type

-- stow_weapon(nil) stows both hands; unknown items are silently left
-- (Lich behavior: item_by_desc nil -> return; summoned weapons and
-- combat-trainer's `stow_weapon(x) || put_away_item?(x)` fallbacks
-- rely on that nil return).
function equipment.stow_weapon(description, transform_depth)
  transform_depth = transform_depth or 3
  if description == nil then
    local right, left = equipment.right_hand(), equipment.left_hand()
    if right == nil and left == nil then return end
    if right then equipment.stow_weapon(right) end
    if left then equipment.stow_weapon(left) end
    return
  end
  local weapon = equipment.item_by_desc(description)
  if weapon == nil then return end
  if weapon.needs_unloading then equipment.unload_weapon(weapon:short_name()) end
  if weapon.worn then
    return stow_helper("wear my " .. weapon:short_name(), weapon:short_name(),
                       P.wear_success, P.wear_failure)
  elseif weapon.transforms_to then
    if transform_depth <= 0 then
      message("EquipmentManager: stow_weapon exceeded max transform depth for "
              .. weapon:short_name())
      return
    end
    stow_helper(tostring(weapon.transform_verb) .. " my " .. weapon:short_name(),
                weapon:short_name(), { weapon.transform_text or "(?!)" }, {})
    return equipment.stow_weapon(weapon.transforms_to, transform_depth - 1)
  end
  return stow_by_type(weapon)
end

---------------------------------------------------------------------------
-- get_item_helper verb machinery (equipmanager.rb verb_data).
-- arms = the exact Ruby :matches array (bput list); exhausted/failures are
-- SEPARATE classification lists re-matched against the response.
---------------------------------------------------------------------------

local function verb_data_for(item, kind)
  local embedded = item:embedded_regex()
  if kind == "worn" then
    return {
      verb = "remove",
      arms = flatten(
        { "^You .*" .. embedded,
          "^You (get|sling|pull|work|loosen|slide|remove|yank|unbuckle).*" .. tostring(item.name) },
        P.remove_success, P.remove_failure),
      exhausted = P.remove_failure,
      failures = { "^You (get|sling|pull|work|slide|remove|yank|unbuckle) $" },
      recover = function(_response)
        -- Ruby: exchange("wear my #{noun}", '^You ') with noun = item.name.
        exchange("wear my " .. tostring(item.name), { "(?i)^You " })
      end,
    }
  elseif kind == "tied" then
    return {
      verb = "untie",
      arms = flatten(
        { "^You .*" .. embedded,
          "^You remove.*" .. tostring(item.name),
          "^.*you untie your .*" .. embedded .. " from it." },
        P.untie_success, P.untie_failure),
      exhausted = P.untie_exhausted,
      -- /^You remove$/ catches the bare truncated echo only (the game's
      -- success lines carry the item text and match the arms above).
      failures = { "^You remove$", "^You are a little too busy",
                   "^You are a bit too busy" },
      recover = function(response)
        if dr.match("You are a little too busy", response) then
          equipment.retreat()
          equipment.get_item(item)
        elseif dr.match("You are a bit too busy", response) then
          stop_playing()
          equipment.get_item(item)
        else
          equipment.stow_weapon(nil)
        end
      end,
    }
  elseif kind == "transform" then
    local data
    data = {
      verb = item.transform_verb,
      arms = flatten(
        { item.transform_text or "(?!)",
          "You'll need a free hand to do that!", "You don't seem to be holding" },
        P.get_failure),
      exhausted = P.get_failure,
      failures = { "You'll need a free hand to do that!",
                   "You don't seem to be holding" },
      recover = function(_response)
        local noun = tostring(item.name)
        local function hand_blocks(side)
          local hand = dr.hands()[side]
          return not hand.empty and not dr.match("(?i)" .. noun, hand.text)
        end
        if hand_blocks("left") then drci_stow_hand("left") end
        if hand_blocks("right") then drci_stow_hand("right") end
        if hand_blocks("left") or hand_blocks("right") then
          message("EquipmentManager: Unable to free hands for transform")
          return
        end
        if item.worn then exchange("remove my " .. noun, { "(?i)^You" })
        else exchange("get my " .. noun, { "(?i)^You" }) end
        exchange(tostring(item.transform_verb) .. " my " .. item:short_name(),
             data.arms)
      end,
    }
    return data
  end
  -- stowed
  return {
    verb = "get",
    arms = flatten(
      { "^You .*" .. embedded, "^You .*" .. tostring(item.name) },
      P.get_success, P.get_failure,
      { "^The.* slides easily out", "But that is already" }),
    exhausted = P.get_failure,
    failures = { "^You get$", "But that is already" },
    recover = function(_response)
      exchange("stow my " .. tostring(item.name),
           { "(?i)You put", "(?i)But that is already in" })
    end,
  }
end

local function get_item_helper(item, kind)
  if item == nil then return false end
  local data = verb_data_for(item, kind)
  if data.verb == nil or data.verb == "" then return false end

  local snapshot = hands_snapshot()
  dr.wait_roundtime()
  local response = exchange(tostring(data.verb) .. " my " .. item:short_name(),
                        data.arms)
  dr.wait_roundtime()

  if response == "" then
    message("EquipmentManager: No response from game for '" .. tostring(data.verb)
            .. " my " .. item:short_name() .. "' - command may have been lost")
    return false
  end

  -- Non-transform: the hand is the verdict (XML-feed noun verification;
  -- transform excluded because the item changes identity).
  if kind ~= "transform" then
    local noun = equipment.get_noun(item:short_name())
    -- A plain refusal ("Remove what?", "What were you referring to?")
    -- puts nothing in a hand: no half-second hand watch after it (Brachius
    -- 2026-10-04, weargear paused after every "Remove what?").
    if not match_any(data.exhausted, response) then
      for _ = 1, 10 do
        if item_noun_in_hands(noun) then break end
        dr.wait_ms(50)
      end
    end
    if item_noun_in_hands(noun) then return true end
  end

  -- Ruby case order: literal equality, then exhausted, then failures.
  if response == "You are already holding" then return true end
  if match_any(data.exhausted, response) then return false end
  if match_any(data.failures, response) then
    data.recover(response)
    -- Ruby ignores the recovery proc's return and reports whether hands
    -- changed from the pre-command snapshot.
    return hands_changed(snapshot)
  end

  -- Success family: wait up to 5s for hands to change.
  local waited = 0
  while not hands_changed(snapshot) and waited < 5000 do
    dr.wait_ms(50)
    waited = waited + 50
  end
  if not hands_changed(snapshot) then
    message("EquipmentManager: Hands did not change after '" .. tostring(data.verb)
            .. " my " .. item:short_name() .. "' - item may not have been retrieved")
    return false
  end
  return true
end

---------------------------------------------------------------------------
-- get_item? — retrieve from wield/transform/tie/worn/container/stow.
---------------------------------------------------------------------------
-- options.not_worn: the caller has just read the worn list and the item is
-- not on it, so the "remove my ..." try is skipped (weargear).
function equipment.get_item(item, options)
  if item == nil then return false end
  if equipment.in_hands(item) then return true end

  if item.wield then
    local response = exchange("wield my " .. item:short_name(),
                          flatten(P.wield_success, P.wield_failure))
    if match_any(P.wield_success, response) then return true end
    message("EquipmentManager: Unable to wield " .. item:short_name())
    return false
  end

  if item.transforms_to then
    local transform_item = equipment.item_by_desc(item.transforms_to)
    if transform_item == nil then
      message("EquipmentManager: Could not find transformed item matching '"
              .. tostring(item.transforms_to) .. "' in gear list")
      return false
    end
    local fetched
    if transform_item.worn then fetched = get_item_helper(transform_item, "worn")
    else fetched = get_item_helper(transform_item, "stowed") end
    if not fetched then
      message("EquipmentManager: Unable to retrieve "
              .. transform_item:short_name() .. " for transform")
      return false
    end
    return get_item_helper(transform_item, "transform")
  end

  -- (tie_to && :tied) || (worn && :worn) || (container && DRCI.get_item)
  -- || :stowed — a fallback cascade, exactly as the Ruby boolean chain.
  if item.tie_to and get_item_helper(item, "tied") then return true end
  if item.worn and not (options and options.not_worn)
      and get_item_helper(item, "worn") then
    return true
  end
  if item.container and drci_get_item(item:short_name(), item.container) then
    return true
  end
  if get_item_helper(item, "stowed") then return true end
  message("EquipmentManager: Could not find " .. item:short_name() .. " anywhere")
  return false
end

---------------------------------------------------------------------------
-- wear_item? / wear_items / notify_missing / remove_item
---------------------------------------------------------------------------
function equipment.wear_item(item, options)
  if item == nil then
    message("EquipmentManager: Failed to match an item, check gear config")
    return false
  end
  if not equipment.get_item(item, options) then return false end
  -- DRCI.wear_item?(short_name): "wear my adj.noun", success-family bool.
  local response = exchange("wear my " .. item:short_name(),
                        flatten(P.wear_success, P.wear_failure))
  return match_any(P.wear_success, response) and true or false
end

function equipment.wear_items(items_list)
  for _, item in ipairs(items_list or {}) do
    equipment.wear_item(item)
  end
end

local function notify_missing(lost_items)
  if lost_items == nil or #lost_items == 0 then return end
  local names = {}
  for _, item in ipairs(lost_items) do names[#names + 1] = item:short_name() end
  -- Lich beeps here (\a to the FE); no GrayDR bell yet — see header.
  message("EquipmentManager: MISSING EQUIPMENT - Please verify these items are"
          .. " in a closed container and not lost:")
  message("EquipmentManager: " .. table.concat(names, ", "))
  dr.wait_ms(1000)
end

function equipment.remove_item(item, retries)
  retries = retries or 2
  if retries <= 0 then
    message("EquipmentManager: remove_item exceeded max retries for "
            .. item:short_name())
    return false
  end
  local response = exchange("remove my " .. item:short_name(),
    flatten(P.remove_success, P.remove_failure,
            { "then constricts tighter around your" }))
  dr.wait_roundtime()

  -- Ruby case order: constricts, then FAILURE, then SUCCESS.
  if dr.match("then constricts tighter around your", response) then
    -- Auto-repair items (exoskeletal armor) may have a removal timer.
    message("EquipmentManager: The " .. item:short_name()
            .. " is not ready to be removed yet. Try again later.")
    return false
  end

  if match_any(P.remove_failure, response) then
    -- May need empty hands (e.g. two-handed removal). Lower held items
    -- (preserves loaded bows), retry, then restore hands in order.
    local left, right = equipment.left_hand(), equipment.right_hand()
    local lowered = true
    for _, held in ipairs(compact_hands(left, right)) do
      lowered = lowered and equipment.lower_item(held)
    end
    if lowered then
      return equipment.remove_item(item, retries - 1)
    else
      message("EquipmentManager: Unable to empty your hands to remove "
              .. item:short_name())
      return false
    end
    if right then drci_get_item_if_not_held(right) end
    if left then drci_get_item_if_not_held(left) end
    if equipment.left_hand() ~= left or equipment.right_hand() ~= right then
      local swap_response = exchange("swap", flatten(P.swap_success, P.swap_failure))
      if not match_any(P.swap_success, swap_response) then
        message("EquipmentManager: Unable to restore hand order after removing "
                .. item:short_name())
      end
    end
    dr.wait_roundtime()
    return true
  end

  if match_any(P.remove_success, response) then
    local target = item
    if target.transforms_to and equipment.in_hands(target.transforms_to) then
      local transformed = equipment.item_by_desc(target.transforms_to)
      if transformed == nil then
        message("EquipmentManager: Could not find transformed item matching '"
                .. tostring(target.transforms_to) .. "' in gear list")
        return false
      end
      target = transformed
    end
    if target.tie_to or target.wield or target.container then
      return stow_by_type(target)
    else
      local stow_response = exchange("stow my " .. target:short_name(),
        flatten(P.put_away_success, P.put_away_failure,
                { "(?i)There isn't any more room", "(?i)straps have all been used",
                  "(?i)is too long to fit" }))
      if dr.match("more room|too long to fit", stow_response) then
        return equipment.wear_item(target)
      end
      if match_any(P.put_away_failure, stow_response) then return false end
      return true
    end
  end
  dr.wait_roundtime()
  return false
end

---------------------------------------------------------------------------
-- swap_to_skill? / turn_to_weapon?
---------------------------------------------------------------------------
function equipment.swap_to_skill(noun, skill)
  if dr.match("(?i)\\bfan\\b", tostring(noun)) then
    local command = dr.match("(?i)edged", tostring(skill)) and "open" or "close"
    exchange(command .. " my fan", { "(?i)you snap", "(?i)already" })
    return true
  end
  local skill_text = tostring(skill or "")
  local proper
  if dr.match("(?i)^he$|heavy edge|large edge|one-handed", skill_text) then proper = "heavy edged"
  elseif dr.match("(?i)^2he$|^the$|twohanded edge|two-handed edge", skill_text) then proper = "two-handed edged"
  elseif dr.match("(?i)^hb$|heavy blunt|large blunt", skill_text) then proper = "heavy blunt"
  elseif dr.match("(?i)^2hb$|^thb$|twohanded blunt|two-handed blunt", skill_text) then proper = "two-handed blunt"
  elseif dr.match("(?i)^se$|small edged|light edge|medium edge", skill_text) then proper = "(light edged|medium edged)"
  elseif dr.match("(?i)^sb$|small blunt|light blunt|medium blunt", skill_text) then proper = "(light blunt|medium blunt)"
  elseif dr.match("(?i)^lt$|light thrown", skill_text) then proper = "light thrown"
  elseif dr.match("(?i)^ht$|heavy thrown", skill_text) then proper = "heavy thrown"
  elseif dr.match("(?i)stave", skill_text) then proper = "(short|quarter) staff"
  elseif dr.match("(?i)polearms", skill_text) then proper = "(halberd|pike)"
  elseif dr.match("(?i)^ow$|offhand weapon", skill_text) then
    return true -- just use the weapon in your left hand
  else
    message("EquipmentManager: Unsupported weapon swap: " .. tostring(noun)
            .. " to " .. tostring(skill))
    return false
  end

  local weapon_skills = "light edged|medium edged|heavy edged|two-handed edged"
    .. "|light blunt|medium blunt|heavy blunt|two-handed blunt"
    .. "|light thrown|heavy thrown|short staff|quarter staff|halberd|pike"
  local skill_match = "(?i) " .. proper .. " " -- deliberate spaces (Lich)
  local failures = {
    "You have nothing to swap", "Your (left|right) hand is too injured",
    "Will alone cannot conquer the paralysis that has wracked your body",
    "^You move a .* to your (left|right) hand",
  }
  local swapped = 0
  while true do
    dr.wait_ms(250)
    if swapped > 14 then return false end -- weapon_skills.length
    swapped = swapped + 1
    local response = exchange("swap my " .. tostring(noun),
      flatten({ skill_match },
              { "\\b" .. tostring(noun) .. "\\b.*(" .. weapon_skills .. ")" },
              { "(?i)You must have two free hands" }, failures))
    if response == "You must have two free hands" then
      local function hand_blocks(side)
        local hand = dr.hands()[side]
        return not hand.empty and not dr.match("(?i)" .. tostring(noun), hand.text)
      end
      if hand_blocks("left") then drci_stow_hand("left") end
      if hand_blocks("right") then drci_stow_hand("right") end
      if hand_blocks("left") or hand_blocks("right") then
        message("EquipmentManager: Unable to free hands for weapon swap")
        return false
      end
    elseif match_any(failures, response) then
      return false
    elseif dr.match(skill_match, response) then
      return true
    end
    -- progress pattern (or timeout): loop and swap again
  end
end

function equipment.turn_to_weapon(old_noun, new_noun)
  if old_noun == new_noun then return true end
  local response = exchange("turn my " .. tostring(old_noun) .. " to " .. tostring(new_noun), {
    "(?i)^Turn what?", "(?i)^Which weapon did you want to pull out",
    "(?i)^Your .*\\b" .. tostring(old_noun) .. ".* shifts .*",
  })
  dr.wait_roundtime()
  return dr.match("(?i)^Your .*\\b" .. tostring(old_noun)
                  .. ".* shifts .* before resolving itself into .*\\b"
                  .. tostring(new_noun), response) and true or false
end

---------------------------------------------------------------------------
-- wield_weapon? / wield_weapon_offhand?
---------------------------------------------------------------------------
function equipment.wield_weapon(description, skill)
  if description == nil or description == "" then return nil end
  local offhand = skill == "Offhand Weapon"
  local weapon = equipment.item_by_desc(description)
  if weapon == nil then
    message("EquipmentManager: Failed to match a weapon for "
            .. tostring(description) .. ":" .. tostring(skill))
    return false
  end
  if equipment.in_hands(weapon) then equipment.stow_weapon(nil) end
  if not equipment.get_item(weapon) then return false end
  if skill and weapon.swappable then equipment.swap_to_skill(weapon.name, skill) end
  if offhand and equipment.in_hand(weapon, "right") then
    local response = exchange("swap", flatten(P.swap_success, P.swap_failure))
    return match_any(P.swap_success, response) and true or false
  end
  return true
end

function equipment.wield_weapon_offhand(description, skill)
  if description == nil or description == "" then return nil end
  local weapon = equipment.item_by_desc(description)
  if weapon == nil then
    message("EquipmentManager: Failed to match a weapon for "
            .. tostring(description) .. ":" .. tostring(skill))
    return false
  end
  if not equipment.get_item(weapon) then return false end
  if skill and weapon.swappable then equipment.swap_to_skill(weapon.name, skill) end
  if equipment.in_hand(weapon, "right") then
    local response = exchange("swap", flatten(P.swap_success, P.swap_failure))
    return match_any(P.swap_success, response) and true or false
  end
  return equipment.in_hand(weapon, "left")
end

---------------------------------------------------------------------------
-- return_held_gear / empty_hands
---------------------------------------------------------------------------
function equipment.return_held_gear(gear_set)
  gear_set = gear_set or "standard"
  load_items()
  local right, left = equipment.right_hand(), equipment.left_hand()
  if right == nil and left == nil then return nil end
  local set_items = equipment.desc_to_items(state.gear_sets[gear_set] or {})
  -- Ruby todo.all? short-circuits: the first failed hand stops the sweep.
  for _, held in ipairs(compact_hands(left, right)) do
    local info = nil
    for _, item in ipairs(set_items) do
      if item:matches(held) then info = item break end
    end
    if info then
      if info.needs_unloading then equipment.unload_weapon(info:short_name()) end
      if not stow_helper("wear my " .. info:short_name(), info:short_name(),
                         P.wear_success, P.wear_failure) then
        return false
      end
    else
      info = equipment.item_by_desc(held)
      if info then
        if info.needs_unloading then equipment.unload_weapon(info:short_name()) end
        if not stow_by_type(info) then return false end
      else
        return false
      end
    end
  end
  return true
end

function equipment.empty_hands()
  -- Shield of Light first (see activity-support): its shield only leaves
  -- the hand when the spell is released.
  dr.activity_support.release_shield_of_light()
  if equipment.return_held_gear() then return true end
  -- DRCI.stow_hands: (!left || stow_hand(left)) && (!right || stow_hand(right))
  if equipment.left_hand() and not drci_stow_hand("left") then return false end
  if equipment.right_hand() and not drci_stow_hand("right") then return false end
  return true
end

---------------------------------------------------------------------------
-- Repair ticket gate (user 2026-08-26, their Wrayth CHECKARMOR loop; shared
-- here 2026-09-16). A Ylono ticket in inventory means the repair items are
-- at the shop, so any "get my <item>" / "wear my <item>" for them would
-- fail: repair-dropoff skips the run and reconnect-recovery skips the
-- standard set (Matza sat idle after a reconnect because the recovery
-- treated his armor at Ylono's as unwearable). Asks the game, never saved
-- state: LOOK at the ticket wherever it is stowed. "Looking at the Ylono"
-- = ticket present; "referring to" (either punctuation) = no ticket.
-- Returns true, false, or nil + reason when the game did not answer.
---------------------------------------------------------------------------
function equipment.repair_ticket_held()
  local list = {
    "(?i)Looking at the Ylono",  -- 1: ticket exists
    "(?i)referring to",          -- 2: no ticket
  }
  dr.items.waitrt()
  local result = dr.command("look my ylono ticket", list,
                            { scope = "line", timeout_ms = 10000,
                              complete_on_prompt = false })
  if result.reason ~= "match" then
    return nil, "no response while checking for a Ylono repair ticket"
  end
  if result.pattern_index == 1 then return true end
  if result.pattern_index == 2 then return false end
  return nil, "unexpected Ylono ticket response: " .. tostring(result.match)
end

---------------------------------------------------------------------------
-- wear_equipment_set?
---------------------------------------------------------------------------
function equipment.wear_equipment_set(set_name, combat_items)
  if set_name == nil then return false end
  load_items()
  local set_list = state.gear_sets[set_name]
  if set_list == nil then
    message("EquipmentManager: Could not find gear set '" .. tostring(set_name) .. "'")
    return false
  end
  -- Resolve the complete target before changing anything.  Silently dropping
  -- an unresolved entry makes the safety check smaller than the configured
  -- set and can remove a real combat item as "unmatched".
  local gear_set_items = {}
  local unresolved = {}
  for _, description in ipairs(set_list) do
    local item = equipment.item_by_desc(description)
    if item then
      gear_set_items[#gear_set_items + 1] = item
    else
      unresolved[#unresolved + 1] = tostring(description)
    end
  end
  if #unresolved > 0 then
    local reason = "gear set '" .. tostring(set_name)
      .. "' has unresolved configured item(s): " .. table.concat(unresolved, ", ")
    message("EquipmentManager: " .. reason)
    return false, reason
  end
  if type(combat_items) ~= "table" then
    combat_items = equipment.get_combat_items()
  end
  local gear_changed = false

  -- remove_unmatched_items: worn combat gear not in the target set.
  for _, description in ipairs(combat_items) do
    local in_target = false
    for _, item in ipairs(gear_set_items) do
      if item:matches(description) then in_target = true break end
    end
    if not in_target then
      local worn_item = equipment.item_by_desc(description)
      if worn_item and not equipment.remove_item(worn_item) then
        local reason = "could not remove unmatched combat item " .. tostring(description)
        message("EquipmentManager: " .. reason)
        return false, reason
      end
      if worn_item then gear_changed = true end
    end
  end

  -- wear_missing_items: target items not currently worn; in-hand items are
  -- stowed and treated as handled (Lich: stow_weapon(short_name) || true).
  local missing = {}
  for _, item in ipairs(gear_set_items) do
    local worn = false
    for _, description in ipairs(combat_items) do
      if item:matches(description) then worn = true break end
    end
    if not worn then
      if item:matches(equipment.right_hand() or "")
          or item:matches(equipment.left_hand() or "") then
        if not equipment.stow_weapon(item:short_name()) then
          local reason = "could not stow held gear " .. item:short_name()
          message("EquipmentManager: " .. reason)
          return false, reason
        end
        gear_changed = true
      else
        missing[#missing + 1] = item
      end
    end
  end
  local lost = {}
  for _, item in ipairs(missing) do
    -- The .lic wears a worn=false dup so the retrieval path is 'stowed'.
    local copy = Item.new({ name = item.name, adjective = item.adjective,
                            is_leather = item.leather,
                            hinders_lockpicking = item.hinders_lockpicking,
                            container = item.container, tie_to = item.tie_to,
                            swappable = item.swappable, bound = item.bound,
                            wield = item.wield, transforms_to = item.transforms_to,
                            transform_verb = item.transform_verb,
                            transform_text = item.transform_text,
                            lodges = item.lodges, skip_repair = item.skip_repair,
                            ranged = item.ranged,
                            needs_unloading = item.needs_unloading })
    if not equipment.wear_item(copy) then
      lost[#lost + 1] = item
    else
      gear_changed = true
    end
  end
  notify_missing(lost)
  if #lost > 0 then
    local names = {}
    for _, item in ipairs(lost) do names[#names + 1] = item:short_name() end
    return false, "could not wear configured item(s): " .. table.concat(names, ", ")
  end
  return true, nil, gear_changed, combat_items
end

-- Fail-closed combat boundary. Every configured item must resolve and the
-- authoritative INV COMBAT snapshot must contain the complete set. A correct
-- set needs one snapshot; a repaired set gets one fresh post-repair snapshot.
function equipment.ensure_combat_gear_set(set_name)
  local required = tostring(set_name or "")
  if required == "" then
    error("unsafe to enter combat: no required gear set was named", 0)
  end
  local equipped, equipment_error, gear_changed, combat_items =
    equipment.wear_equipment_set(required)
  if equipped ~= true then
    error("unsafe to enter combat: required gear set '" .. required
          .. "' could not be matched exactly: "
          .. tostring(equipment_error or "equipment manager failed"), 0)
  end
  local descriptions = equipment.gear_set(required)
  local expected = equipment.desc_to_items(descriptions or {})
  if #expected == 0 then
    error("unsafe to enter combat: gear set '" .. required
          .. "' did not resolve to any configured gear items", 0)
  end
  local worn
  if gear_changed == false and type(combat_items) == "table" then
    worn = matching_worn_items(descriptions, combat_items)
  else
    -- A successful repair must be proven by a fresh authoritative snapshot.
    -- Legacy/test delegates that do not return snapshot metadata also take
    -- this conservative path.
    worn = equipment.worn_items(descriptions)
  end
  if #worn ~= #expected then
    local counts = {}
    for _, item in ipairs(worn) do counts[item] = (counts[item] or 0) + 1 end
    local missing = {}
    for _, item in ipairs(expected) do
      local left = counts[item] or 0
      if left > 0 then
        counts[item] = left - 1
      else
        missing[#missing + 1] = item:short_name()
      end
    end
    error("unsafe to enter combat: gear set '" .. required
          .. "' is incomplete: " .. (#expected - #worn) .. " of "
          .. #expected .. " configured item(s) are not worn: "
          .. table.concat(missing, ", "), 0)
  end
  return true
end

function equipment.ensure_standard_combat_gear()
  return equipment.ensure_combat_gear_set("standard")
end

-- Reload gear config (long-lived combat engine instances after a Studio save).
function equipment.reload()
  state.items, state.gear_sets = nil, nil
  load_items()
end

---------------------------------------------------------------------------
-- Loot-cluster DRCI/DRC delegates (LootProcess sitting, .lic 448-1328).
-- common-items.rb: stow_item?/tie_item?/untie_item?/remove_item? string
-- forms, the gem-pouch machine, count_all_boxes; common.rb: rummage +
-- box_list_to_adj_and_noun. GIVE/ACCEPT families have no consumer in this
-- range — they land with their consuming module. Scroll conversion
-- (rummage /SC) has NO combat consumer anywhere: that branch errors
-- loudly rather than carrying the scroll-substitution machinery unused.
---------------------------------------------------------------------------

-- Ruby interpolation: nil renders as "" (NilClass#to_s), never "nil".
local function interp(value)
  if value == nil then return "" end
  return tostring(value)
end

-- Plain-text global replace (string.gsub is pattern-guarded).
local function plain_replace(text, from, to)
  local result, position = "", 1
  while true do
    local start_at, end_at = text:find(from, position, true)
    if not start_at then return result .. text:sub(position) end
    result = result .. text:sub(position, start_at - 1) .. to
    position = end_at + 1
  end
end

-- FILL POUCH families (common-items.rb:618-634; Regexp literals, own case).
P.fill_pouch_success = {
  "^You open", "^You fill your", "^There aren't any gems",
}
P.fill_pouch_needs_tie = {
  "^You'd better tie it up before putting",
  "^You'll need to tie it up before",
}
P.fill_pouch_full = { "is too full to fit" }
P.fill_pouch_failure = {
  "^Please rephrase that command", "^What were you referring to",
}

-- DRCI.stow_item? (common-items.rb:1433-1469): "stow my X"; the families
-- are the GET+PUT_AWAY unions (STOW_ITEM_*); retry arm classifies first
-- (Ruby case order); retries 3.
P.stow_item_success = flatten(P.get_success, P.put_away_success)
P.stow_item_failure = flatten(P.get_failure, P.put_away_failure)
function equipment.drci_stow_item(text, retries)
  if retries == nil then retries = 3 end
  if retries <= 0 then
    message("DRCI: stow_item_unsafe? exceeded max retries")
    return false
  end
  local result = exchange("stow " .. item_ref(interp(text)),
    flatten(P.container_closed, P.stow_item_success, P.stow_item_failure,
            P.put_away_retry))
  if match_any(P.put_away_retry, result) then
    return equipment.drci_stow_item(text, retries - 1)
  end
  if match_any(P.stow_item_success, result) then return true end
  return false
end

-- DRCI.tie_item? / untie_item? (common-items.rb:1306-1331). A nil
-- container leaves Ruby's trailing space ("tie my pouch ") — mirrored.
function equipment.drci_tie_item(text, container)
  local place = container and ("to " .. item_ref(interp(container))) or ""
  local result = exchange("tie " .. item_ref(interp(text)) .. " " .. place,
                      flatten(P.tie_success, P.tie_failure))
  return match_any(P.tie_success, result)
end

function equipment.drci_untie_item(text, container)
  local place = container and ("from " .. item_ref(interp(container))) or ""
  local result = exchange("untie " .. item_ref(interp(text)) .. " " .. place,
                      flatten(P.untie_success, P.untie_failure))
  return match_any(P.untie_success, result)
end

-- DRCI.remove_item? (common-items.rb:1390-1415): "remove my X" vs the
-- REMOVE_ITEM families.
function equipment.drci_remove_item(text)
  local result = exchange("remove " .. item_ref(interp(text)),
                      flatten(P.remove_success, P.remove_failure))
  return match_any(P.remove_success, result)
end

-- DRCI.wear_item? (common-items.rb:1348-1389): "wear my X" vs the
-- WEAR_ITEM families. (64-combat-processes carries a local copy from the
-- SafetyProcess sitting; same verbatim source.)
function equipment.drci_wear_item(text)
  local result = exchange("wear " .. item_ref(interp(text)),
                      flatten(P.wear_success, P.wear_failure))
  return match_any(P.wear_success, result)
end

-- DRCI.check_belt_for_pouch? (common-items.rb:1875-1891): quiet "inv belt"
-- captured between INV_BELT_START (included) and INV_BELT_END (excluded);
-- empty capture -> false; else any captured line vs /adj.*gem.*noun/i.
-- Engine-side echo suppression deferred (same decision as 'inv combat').
function equipment.drci_check_belt_for_pouch(gem_pouch_adjective, gem_pouch_noun)
  -- Plain command class (same missing-lease fix as get_combat_items).
  local result = dr.command("inv belt", {
    "^\\[Use INVENTORY HELP",
  }, { scope = "line", timeout_ms = 3000, complete_on_prompt = false })
  local belt_contents = {}
  local started = false
  for _, line in ipairs(result.lines or {}) do
    local text = tostring(line)
    if not started
        and dr.match("^All of your items worn attached to the belt:", text) then
      started = true
    end
    if started and not dr.match("^\\[Use INVENTORY HELP", text) then
      belt_contents[#belt_contents + 1] = text
    end
  end
  if #belt_contents == 0 then return false end
  local pouch_pattern = interp(gem_pouch_adjective) .. ".*gem.*"
    .. interp(gem_pouch_noun)
  for _, line in ipairs(belt_contents) do
    if dr.match(pouch_pattern, line, true) then return true end
  end
  return false
end

-- DRCI.tie_gem_pouch? (common-items.rb:1899-1901).
function equipment.drci_tie_gem_pouch(gem_pouch_adjective, gem_pouch_noun)
  return equipment.drci_tie_item(interp(gem_pouch_adjective) .. " "
                                 .. interp(gem_pouch_noun))
end

-- DRCI.remove_and_stow_pouch? (common-items.rb:1917-1924).
function equipment.drci_remove_and_stow_pouch(gem_pouch_adjective, gem_pouch_noun, full_pouch_container)
  local pouch = interp(gem_pouch_adjective) .. " " .. interp(gem_pouch_noun)
  if not equipment.drci_remove_item(pouch) then
    message("DRCI: Unable to remove existing pouch.")
    return false
  end
  return equipment.drci_put_away_item(pouch, full_pouch_container)
      or equipment.drci_stow_item(pouch)
end

-- DRCI.swap_out_full_gempouch? (common-items.rb:1937-1973).
function equipment.drci_swap_out_full_gempouch(gem_pouch_adjective, gem_pouch_noun, full_pouch_container, spare_gem_pouch_container, should_tie_gem_pouches)
  if not (equipment.left_hand() == nil or equipment.right_hand() == nil) then
    message("DRCI: No free hand. Not swapping pouches now.")
    return false
  end
  if not equipment.drci_remove_and_stow_pouch(gem_pouch_adjective,
      gem_pouch_noun, full_pouch_container) then
    message("DRCI: Remove and stow pouch routine failed.")
    return false
  end
  local pouch = interp(gem_pouch_adjective) .. " " .. interp(gem_pouch_noun)
  -- An existing spare on the belt wins over the spare container.
  if equipment.drci_check_belt_for_pouch(gem_pouch_adjective, gem_pouch_noun) then
    message("DRCI: Found existing " .. pouch .. " on belt, using that.")
    if not equipment.drci_untie_item(pouch) then
      message("DRCI: Could not untie existing pouch on belt.")
      return false
    end
  elseif not equipment.drci_get_item(pouch, spare_gem_pouch_container) then
    message("DRCI: No spare pouch found in "
            .. tostring(spare_gem_pouch_container or "default container")
            .. ".")
    return false
  end
  if not equipment.drci_wear_item(pouch) then
    message("DRCI: Could not wear new pouch.")
    return false
  end
  if should_tie_gem_pouches
      and not equipment.drci_tie_gem_pouch(gem_pouch_adjective, gem_pouch_noun) then
    message("DRCI: Could not tie new pouch.")
    -- Not a fatal error - pouch is worn, just not tied.
  end
  return true
end

-- DRCI.fill_gem_pouch_with_container (common-items.rb:1993-2055).
-- QUIRK ported as-is: this registers 'pouch-full' OVER LootProcess's flag
-- of the same name and deletes it on the way out (Ruby ensure) — after
-- the first autoloot fill, LootProcess's own pouch-full watcher is gone
-- (its pcall-guarded reads then see nil). Lich behaves identically.
-- The Ruby recursion sits inside the begin/ensure; here each level
-- registers, runs one attempt, deletes, then recurses — the same flag
-- lifecycle and command stream.
-- `tie_after_fill` (default: same as should_tie_gem_pouches) controls only
-- the blind "tie my pouch" after a successful fill. The ties that matter
-- (when the game asks, and on every fresh pouch after a swap) follow
-- should_tie_gem_pouches regardless, so pick can tie once per run instead
-- of after every box ("already been tied off", Matza 2026-09-11) without
-- losing the tie on a pouch swapped in mid-pick.
function equipment.drci_fill_gem_pouch_with_container(gem_pouch_adjective, gem_pouch_noun, source_container, full_pouch_container, spare_gem_pouch_container, should_tie_gem_pouches, retries, tie_after_fill)
  if retries == nil then retries = 10 end
  if tie_after_fill == nil then tie_after_fill = should_tie_gem_pouches end
  if retries <= 0 then
    message("DRCI: fill_gem_pouch_with_container exceeded max retries")
    return
  end
  local flags = dr.combat_state.flags
  flags.add("pouch-full", P.fill_pouch_full[1])
  local function attempt()
    local pouch = interp(gem_pouch_adjective) .. " " .. interp(gem_pouch_noun)
    local result = exchange(
      "fill " .. item_ref(pouch) .. " with "
        .. item_ref(interp(source_container)),
      flatten(P.fill_pouch_success, P.fill_pouch_full,
              P.fill_pouch_needs_tie, P.fill_pouch_failure))
    if match_any(P.fill_pouch_failure, result) then
      message("DRCI: Fill failed - " .. result)
      return nil
    end
    if match_any(P.fill_pouch_needs_tie, result) then
      if should_tie_gem_pouches then
        if not equipment.drci_tie_gem_pouch(gem_pouch_adjective,
                                            gem_pouch_noun) then
          message("DRCI: Could not tie " .. interp(gem_pouch_adjective)
                  .. " " .. interp(gem_pouch_noun) .. ".")
          return nil
        end
        return "retry"
      end
      -- Treat as full - swap out the pouch.
      if not equipment.drci_swap_out_full_gempouch(gem_pouch_adjective,
          gem_pouch_noun, full_pouch_container, spare_gem_pouch_container,
          should_tie_gem_pouches) then
        message("DRCI: Could not swap gem pouches.")
        return nil
      end
      return "retry"
    end
    if match_any(P.fill_pouch_full, result) then
      if not equipment.drci_swap_out_full_gempouch(gem_pouch_adjective,
          gem_pouch_noun, full_pouch_container, spare_gem_pouch_container,
          should_tie_gem_pouches) then
        message("DRCI: Could not swap gem pouches.")
        return nil
      end
      return "retry"
    end
    -- Mid-fill full pouch: the watch caught it during the fill.
    if flags.active("pouch-full") then
      flags.reset("pouch-full")
      if not equipment.drci_swap_out_full_gempouch(gem_pouch_adjective,
          gem_pouch_noun, full_pouch_container, spare_gem_pouch_container,
          should_tie_gem_pouches) then
        message("DRCI: Could not swap gem pouches.")
        return nil
      end
      return "retry"
    end
    -- Optionally tie the pouch after a successful fill.
    if tie_after_fill then
      equipment.drci_tie_gem_pouch(gem_pouch_adjective, gem_pouch_noun)
    end
    return nil
  end
  local ok, verdict = pcall(attempt)
  flags.delete("pouch-full")
  if not ok then error(verdict, 0) end
  if verdict == "retry" then
    return equipment.drci_fill_gem_pouch_with_container(gem_pouch_adjective,
      gem_pouch_noun, source_container, full_pouch_container,
      spare_gem_pouch_container, should_tie_gem_pouches, retries - 1,
      tie_after_fill)
  end
end

-- DRC.rummage (common.rb:281-301). String arms (?i); the no-result
-- classifications are String-case equality on the returned substring.
function equipment.rummage(parameter, container)
  local result = exchange(
    "rummage /" .. interp(parameter) .. " my " .. interp(container), {
      "(?i)but there is nothing in there like that\\.",
      "(?i)looking for .* and see .*",
      "(?i)While it's closed",
      "(?i)I don't know what you are referring to",
      "(?i)You feel about",
      "(?i)That would accomplish nothing",
    })
  if result == "You feel about" then
    dr.spells.release_invisibility()
    return equipment.rummage(parameter, container)
  end
  if result == "but there is nothing in there like that."
      or result == "While it's closed"
      or result == "I don't know what you are referring to"
      or result == "That would accomplish nothing" then
    return {}
  end
  local capture = dr.captures("looking for .* and see (.*)\\.$", result)
  local text = capture and capture[2] or nil
  if parameter == "B" then
    return equipment.box_list_to_adj_and_noun(text)
  elseif parameter == "SC" then
    error("equipment.rummage: /SC scroll conversion is not ported"
          .. " (no combat consumer)", 0)
  end
  return dr.combat_state.list_to_nouns(text)
end

-- DRC.box_list_to_adj_and_noun (common.rb:347-357) with the
-- CustomSubstitutions.resolve semantics (custom_substitutions.rb:77-83):
-- defaults EXTENDED by the custom_* settings arrays (validated entries
-- only), uniq'd. The Ruby box_regex split is realized as an adjacent
-- word-pair scan — identical decisions for the game's rummage list
-- grammar (same deviation class as the B-1 list_to_array token scan).
local BOX_WOODS = { -- drvariables.rb:325
  "brass", "copper", "deobar", "driftwood", "iron", "ironwood", "mahogany",
  "oaken", "pine", "steel", "wooden",
}
local BOX_CONTAINERS = { -- drvariables.rb:328
  "box", "caddy", "casket", "chest", "coffer", "crate", "skippet",
  "strongbox", "trunk",
}
local DEFAULT_BOX_SUBSTITUTIONS = { { "ironwood", "iron" } } -- common.rb:328

local function resolve_names(setting_key, defaults)
  local resolved, seen = {}, {}
  for _, name in ipairs(defaults) do
    if not seen[name] then
      seen[name] = true
      resolved[#resolved + 1] = name
    end
  end
  local custom = select(1, dr.settings.get(setting_key))
  if type(custom) == "table" then
    for _, entry in ipairs(custom) do
      if type(entry) == "string" and entry ~= "" and not seen[entry] then
        seen[entry] = true
        resolved[#resolved + 1] = entry
      end
    end
  end
  return resolved
end

local function resolve_pairs(setting_key, defaults)
  local resolved, seen = {}, {}
  local function push(from, to)
    local key = from .. "\0" .. to
    if not seen[key] then
      seen[key] = true
      resolved[#resolved + 1] = { from, to }
    end
  end
  for _, pair in ipairs(defaults) do push(pair[1], pair[2]) end
  local custom = select(1, dr.settings.get(setting_key))
  if type(custom) == "table" then
    for _, entry in ipairs(custom) do
      if type(entry) == "table" and type(entry[1]) == "string"
          and entry[1] ~= "" and type(entry[2]) == "string"
          and entry[1] ~= entry[2] then
        push(entry[1], entry[2])
      end
    end
  end
  return resolved
end

local function member(list, word)
  for _, entry in ipairs(list) do
    if entry == word then return true end
  end
  return false
end

local function strip_trailing_punct(word)
  local last = word:sub(-1)
  while last == "," or last == "." or last == ";" do
    word = word:sub(1, -2)
    last = word:sub(-1)
  end
  return word
end

function equipment.box_list_to_adj_and_noun(list)
  if list == nil then return {} end
  local woods = resolve_names("custom_box_woods", BOX_WOODS)
  local containers = resolve_names("custom_box_containers", BOX_CONTAINERS)
  local substitutions = resolve_pairs("custom_box_substitutions",
                                      DEFAULT_BOX_SUBSTITUTIONS)
  local words = split_words(tostring(list))
  local boxes = {}
  for index = 1, #words - 1 do
    local wood = strip_trailing_punct(words[index])
    local container = strip_trailing_punct(words[index + 1])
    if member(woods, wood) and member(containers, container) then
      local box = wood .. " " .. container
      for _, pair in ipairs(substitutions) do
        box = plain_replace(box, pair[1], pair[2])
      end
      boxes[#boxes + 1] = box
    end
  end
  return boxes
end

-- DRCI.count_all_boxes (common-items.rb:1078-1093). The engine's settings
-- are global — the Ruby settings parameter is dropped; keys read directly.
-- Ruby flatten/uniq/reject-empty over the four candidate sources.
function equipment.count_all_boxes()
  local candidates = {}
  local function add(value)
    if type(value) == "table" then
      for _, entry in ipairs(value) do add(entry) end
    elseif value ~= nil and tostring(value) ~= "" then
      candidates[#candidates + 1] = tostring(value)
    end
  end
  add(dr.activity_support.split(select(1,
    dr.settings.get("activities.pick_box_sources"))))
  add(select(1, dr.settings.get("activities.pick_blacklist_container")))
  add(select(1, dr.settings.get("activities.pick_too_hard_container")))
  local counted, seen = 0, {}
  for _, container in ipairs(candidates) do
    if not seen[container] then
      seen[container] = true
      counted = counted + #equipment.rummage("B", container)
    end
  end
  return counted
end

-- Count gem pouches of one color in a RUMMAGE listing ("You rummage
-- through a duffel bag and see a black gem pouch, a plain linen gem pouch
-- and a black gem pouch."). Each entry is one pouch; it counts when it
-- says "gem pouch" and carries the color as a whole word ANYWHERE in the
-- description — "plain" is described as "plain linen gem pouch" (user
-- 2026-09-13), so a strict "plain gem pouch" search counted zero and
-- sell-loot rebought spares every run. Adjective "gem" counts every pouch.
-- Sandbox note: no Lua patterns; plain finds and byte tests only.
function equipment.count_gem_pouches(listing, adjective)
  local text = string.lower(tostring(listing or ""))
  adjective = string.lower(tostring(adjective or ""))
  local function is_letter(byte)
    return byte ~= nil and ((byte >= 97 and byte <= 122) or byte == 45)
  end
  local function has_word(segment, word)
    local position = 1
    while true do
      local first, last = string.find(segment, word, position, true)
      if not first then return false end
      local before = first > 1 and string.byte(segment, first - 1) or nil
      local after = last < #segment and string.byte(segment, last + 1) or nil
      if not is_letter(before) and not is_letter(after) then return true end
      position = last + 1
    end
  end
  -- Split entries on "," and " and ".
  local segments = {}
  local cursor = 1
  while cursor <= #text do
    local comma = string.find(text, ",", cursor, true)
    local conj = string.find(text, " and ", cursor, true)
    local boundary, width = nil, 0
    if comma and (not conj or comma < conj) then boundary, width = comma, 1
    elseif conj then boundary, width = conj, 5 end
    if boundary then
      segments[#segments + 1] = string.sub(text, cursor, boundary - 1)
      cursor = boundary + width
    else
      segments[#segments + 1] = string.sub(text, cursor)
      break
    end
  end
  local count = 0
  for _, segment in ipairs(segments) do
    if string.find(segment, "gem pouch", 1, true)
        and (adjective == "gem" or adjective == "" or has_word(segment, adjective)) then
      count = count + 1
    end
  end
  return count
end

return equipment
