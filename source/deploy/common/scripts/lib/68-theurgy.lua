-- dr.theurgy — DRCTH parity (common-theurgy.rb, 2026-08-19 combat port
-- session 5). CONSUMED SURFACE ONLY (parity-as-consumed): the
-- TrainerProcess Meraud commune calls sprinkle_holy_water /
-- wave_incense / empty_cleric_hands (64-combat-processes:6237,6295).
-- Not ported (no combat consumer): commune_sense/devotion parsing and
-- its constants (COMMUNE_ERRORS, DEVOTION_LEVELS, COMMUNE_SENSE_START,
-- CommuneSenseResult), buy_cleric_item/bless machinery, holy oil/balm
-- appliers, the ? variants of sprinkle_holy_water/oil,
-- has_holy_water/oil/balm. (64's commune bput carries the .lic's own
-- verbatim arms, not these constants.)
--
-- FIDELITY CONTRACT: same rules as 62-67 — Ruby String bput arms carry
-- (?i); String case arms are ==; the loose sprinkle_holy_water variant
-- deliberately ignores its get/sprinkle results and RETURNS the
-- put-away result (the .lic's `and` chain consumes exactly that).
--
-- Load order: 68 — after 62-equipment (load-time capture of
-- dr.equipment); 64 resolves dr.theurgy at call time.

dr.theurgy = dr.theurgy or {}
local theurgy = dr.theurgy

local equipment = dr.equipment

local function message(text)
  dr.log(text)
end

-- The one door (lib/05-command-door.lua). With arms: the caller's own
-- patterns, the matched SUBSTRING back, '' on timeout (DRC.bput's
-- contract, chunked under the engine cap). Without arms: a registry
-- send — data/command-messages.yaml supplies the answers and a missing
-- one is a FATAL stop.
local function exchange(command, arms, opts)
  opts = opts or {}
  if arms == nil then
    local result = dr.command(command)
    return result.match or ""
end
dr.wait_roundtime()
local result = dr.command(command, equipment.chunk_arms(arms), {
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

local function interp(value)
  if value == nil then return "" end
  return tostring(value)
end

-- Items used by clerics for theurgy rituals (CLERIC_ITEMS, verbatim).
local CLERIC_ITEMS = {
  "holy water", "holy oil", "wine", "incense", "flint", "chamomile",
  "sage", "jalbreth balm",
}
theurgy.CLERIC_ITEMS = CLERIC_ITEMS

-- DRCI.item_ref: 'my ' unless already my-/#-prefixed (contracts §C).
local function item_ref(value)
  local text = tostring(value or "")
  if dr.captures("(?i)^(my |#)", text) then return text end
  return "my " .. text
end

-- DRCI.have_item_by_look? (common-items.rb:924-940), verbatim: look at
-- the item in the container; the item's own name doubles as a match arm.
local function have_item_by_look(item, container)
  if item == nil or item == false then return false end

  local text = tostring(item)
  local stripped = dr.captures("^my (.*)$", text)
  if stripped then text = stripped[2] end
  local preposition = ""
  if container ~= nil then
    local container_text = tostring(container)
    if dr.captures("^#", container_text) then
      if not dr.captures("(?i)^(in|on|under|behind|from) ",
                         container_text) then
        preposition = "in"
      end
    else
      if not dr.captures("(?i)^((in|on|under|behind|from) )?my ",
                         container_text) then
        preposition = "in my"
      end
    end
  end
  -- Arm case rule: the item name is a Ruby String arm (compiles /i);
  -- the other three are Regexps with NO /i — own case kept.
  local result = exchange("look at " .. item_ref(text) .. " "
      .. preposition .. " " .. interp(container),
    { "(?i)" .. text, "^You see nothing unusual",
      "^I could not find", "^What were you referring to" })
  -- Ruby classification: `when /You see nothing unusual/, item` — the
  -- regex re-match, then EXACT String equality against the matched
  -- substring (case-sensitive; a differently-cased game hit falls to
  -- the else, as in Lich).
  if dr.match("^You see nothing unusual", result) or result == text then
    return true
  end
  return false
end
theurgy.have_item_by_look = have_item_by_look

local function has_flint(theurgy_supply_container)
  return have_item_by_look("flint", theurgy_supply_container)
end

local function has_incense(theurgy_supply_container)
  return have_item_by_look("incense", theurgy_supply_container)
end

-- empty_cleric_hands (155-183): the explicit glance is load-bearing —
-- lit incense changes its display name (fragrant -> burnt) and the
-- stale hand text would build a failing put command (.lic comment).
local function empty_cleric_hand(hand_text, theurgy_supply_container)
  if hand_text == nil then return end

  local container = nil
  for _, item in ipairs(CLERIC_ITEMS) do
    if dr.match("(?i)" .. item, hand_text) then
      container = theurgy_supply_container
      break
    end
  end
  equipment.drci_put_away_item(hand_text, container)
end

function theurgy.empty_cleric_hands(theurgy_supply_container)
  exchange("glance", { "(?i)You glance" })
  empty_cleric_hand(equipment.right_hand(), theurgy_supply_container)
  empty_cleric_hand(equipment.left_hand(), theurgy_supply_container)
end

-- sprinkle? (225-228): String arms (?i); equality against the matched
-- substring.
local function sprinkle(item, target)
  local result = exchange("sprinkle " .. interp(item) .. " on "
      .. interp(target),
    { "(?i)You sprinkle", "(?i)Sprinkle (what|that)",
      "(?i)What were you referring to" })
  -- Ruby: result == 'You sprinkle' (String case arms are exact ==).
  return result == "You sprinkle"
end

-- sprinkle_holy_water (213-217), the LOOSE variant the commune uses:
-- get and sprinkle results are deliberately ignored; the return value
-- is the put-away result.
function theurgy.sprinkle_holy_water(theurgy_supply_container,
                                     water_holder, target)
  equipment.drci_get_item(water_holder, theurgy_supply_container)
  sprinkle(water_holder, target)
  return equipment.drci_put_away_item(water_holder,
    theurgy_supply_container)
end

-- wave_incense? (236-277), verbatim.
function theurgy.wave_incense(theurgy_supply_container, flint_lighter,
                              target)
  theurgy.empty_cleric_hands(theurgy_supply_container)

  if not has_flint(theurgy_supply_container) then
    message("DRCTH: Can't find flint to light")
    return false
  end

  if not has_incense(theurgy_supply_container) then
    message("DRCTH: Can't find incense to light")
    return false
  end

  if not equipment.drci_get_item(flint_lighter) then
    message("DRCTH: Can't get " .. interp(flint_lighter)
      .. " to light incense")
    return false
  end

  if not equipment.drci_get_item("incense", theurgy_supply_container) then
    message("DRCTH: Can't get incense to light")
    theurgy.empty_cleric_hands(theurgy_supply_container)
    return false
  end

  local lighting_attempts = 0
  -- Ruby loop condition is exact equality against the matched
  -- substring (== 'nothing happens').
  while exchange("light my incense with my flint",
        { "(?i)nothing happens", "(?i)bursts into flames",
          "(?i)much too dark in here to do that",
          "(?i)What were you referring to?" }) == "nothing happens" do
    dr.wait_roundtime()

    lighting_attempts = lighting_attempts + 1
    if lighting_attempts >= 5 then
      message("DRCTH: Can't light your incense for some reason."
        .. " Tried 5 times, giving up.")
      theurgy.empty_cleric_hands(theurgy_supply_container)
      return false
    end
  end
  exchange("wave my incense at " .. interp(target), { "(?i)You wave" })
  if equipment.in_hands("incense") then
    exchange("snuff my incense", { "(?i)You snuff out" })
  end

  equipment.drci_put_away_item(flint_lighter)
  theurgy.empty_cleric_hands(theurgy_supply_container)
  return true
end

return theurgy
