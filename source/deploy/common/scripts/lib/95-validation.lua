-- dr.validation: file-based checks over a character's configuration.
--
-- Used by `.validate` in the game and by the Configuration Studio's Save
-- check (a throwaway Lua engine over the pending engine.yaml). Everything
-- here reads files only: skill names (data/skills.yaml), the spell
-- registry, the map, the activities folder, the gear list, hunting zones
-- and the crafting-tool list. Nothing waits, nothing is sent to the game,
-- so the Studio can run it on the GUI thread.
--
-- Two kinds of checks:
--   * kind checks, driven by `refers:` tags in the manifests ("this field
--     names a skill / spell / room / activity / hunting zone / gear item"),
--     read through dr.settings.fields(); a new field is covered by tagging
--     it;
--   * cross-field checks written here (hunting info, the master-train plan,
--     the Tarantula cutoff, work order tools, gear sets).
--
-- A finding is { where = "Page > Field > ...", value = <the value>,
-- problem = "is not a skill the game knows" } and is printed as one line.

dr.validation = dr.validation or {}
local V = dr.validation

local DISCIPLINES = {
  "blacksmithing", "armorsmithing", "weaponsmithing", "tailoring", "shaping",
  "carving",
  "tinkering", "remedies", "artificing",
}
local DISCIPLINE_SET = {}
for _, name in ipairs(DISCIPLINES) do DISCIPLINE_SET[name] = true end

local DEFENSES = { ["Shield Usage"] = true, ["Parry Ability"] = true, ["Evasion"] = true }

---------------------------------------------------------------------------
-- Small helpers (Lua patterns are off in scripts; plain finds only).
---------------------------------------------------------------------------

local function trim(text)
  text = tostring(text == nil and "" or text)
  local first, last = 1, #text
  while first <= last and string.byte(text, first) <= 32 do first = first + 1 end
  while last >= first and string.byte(text, last) <= 32 do last = last - 1 end
  return string.sub(text, first, last)
end

local function is_blank(value)
  return value == nil or (type(value) == "string" and trim(value) == "")
end

local function quote(value)
  if value == nil then return "(empty)" end
  return "\"" .. tostring(value) .. "\""
end

local function split_words(text)
  local words = {}
  local current = ""
  for index = 1, #text do
    local char = string.sub(text, index, index)
    if char == " " or char == "\t" then
      if current ~= "" then words[#words + 1] = current end
      current = ""
    else
      current = current .. char
    end
  end
  if current ~= "" then words[#words + 1] = current end
  return words
end

-- "hammer or mallet" -> { "hammer", "mallet" }
local function alternatives(text)
  local parts = {}
  local rest = trim(text)
  while true do
    local at = string.find(rest, " or ", 1, true)
    if not at then break end
    parts[#parts + 1] = trim(string.sub(rest, 1, at - 1))
    rest = string.sub(rest, at + 4)
  end
  parts[#parts + 1] = trim(rest)
  return parts
end

local function contains_plain(haystack, needle)
  return string.find(string.lower(tostring(haystack)),
                     string.lower(tostring(needle)), 1, true) ~= nil
end

local function setting(id)
  local value = dr.settings.get(id)
  return value
end

-- level: "problem" (a value that cannot be right: the dialog opens for
-- these) or "warning" (advice worth a look: printed, never blocks a save).
local function add(findings, where, value, problem, level)
  findings[#findings + 1] = { where = where, value = value, problem = problem,
                              level = level or "problem" }
end

local function warn(findings, where, value, problem)
  add(findings, where, value, problem, "warning")
end

---------------------------------------------------------------------------
-- Kind resolvers: value -> nil (fine) or a problem sentence fragment.
---------------------------------------------------------------------------

local resolvers = {}
V.resolvers = resolvers

function resolvers.skill(value, loose)
  if type(value) ~= "string" then return "must be a skill name" end
  if dr.skill_names.is_skill(value) then return nil end
  local exact = dr.skill_names.canonical(value)
  if exact then
    if loose then return nil end
    return "is written " .. quote(value) .. " but the game prints it "
      .. quote(exact) .. "; the scripts match it letter for letter"
  end
  return "is not a skill the game knows (the list is data/skills.yaml)"
end

function resolvers.skill_loose(value)
  return resolvers.skill(value, true)
end

local function skillset_resolver(set_name, what)
  return function(value)
    local problem = resolvers.skill(value)
    if problem then return problem end
    if dr.skill_names.skillset(value) ~= set_name then
      return "is not " .. what
    end
    return nil
  end
end

resolvers.weapon_skill = skillset_resolver("Weapon", "a weapon skill")
resolvers.armor_skill = skillset_resolver("Armor", "an armor skill")
resolvers.magic_skill = skillset_resolver("Magic", "a magic skill")

function resolvers.defense_skill(value)
  local problem = resolvers.skill(value)
  if problem then return problem end
  if not DEFENSES[value] then
    return "is not a defense (Shield Usage, Parry Ability or Evasion)"
  end
  return nil
end

function resolvers.spell(value)
  if type(value) ~= "string" then return "must be a spell name" end
  if is_blank(value) then return nil end
  if dr.spells.find(value) or dr.spells.ability(value) then return nil end
  return "is not in the spell registry (data/spell-messages.yaml)"
end

-- A buff-set entry: a spell, a Barbarian ability, or a Thief khri line.
function resolvers.buff(value)
  if type(value) ~= "string" then return "must be a spell, ability or khri name" end
  if is_blank(value) then return nil end
  if dr.spells.find(value) or dr.spells.ability(value) then return nil end
  if type(dr.spells.is_khri_entry) == "function" and dr.spells.is_khri_entry(value) then
    return nil
  end
  return "is not a spell, ability or khri in the registry (data/spell-messages.yaml)"
end

function resolvers.activity(value)
  if type(value) ~= "string" then return "must name an activity" end
  local words = split_words(trim(value))
  local name = words[1]
  if name == nil then return nil end
  if dr.activities.exists(name) then return nil end
  return "names no activity (there is no scripts/activities/" .. name .. ".lua)"
end

function resolvers.room(value)
  if value == nil or value == 0 or value == "0" then return nil end
  if type(value) == "string" and trim(value) == "" then return nil end
  local number = tonumber(value)
  if number then
    if number < 0 or number ~= math.floor(number) then
      return "is not a room number"
    end
    if type(dr.travel) ~= "table" or type(dr.travel.room) ~= "function" then
      return "cannot be checked: this engine has no map"
    end
    local room, why = dr.travel.room(math.floor(number))
    if room then return nil end
    if why == "unavailable" then return "cannot be checked: no map is loaded" end
    return "is not a room on the map"
  end
  local resolved, source = dr.activity_support.resolve_room(value)
  if not resolved then return tostring(source) end
  return resolvers.room(resolved)
end

function resolvers.hunt_zone(value)
  if type(value) ~= "string" then return "must be a hunting zone name" end
  if is_blank(value) then return nil end
  if dr.combat_hunt.zone_exists(value) then return nil end
  local custom = setting("custom_hunting_zones")
  if type(custom) == "table" and custom[value] ~= nil then return nil end
  return "is not a hunting zone (the list is data/hunting-zones.yaml)"
end

function resolvers.gear_item(value)
  if is_blank(value) then return nil end
  if type(value) ~= "string" then return "must be an item description" end
  if dr.equipment.item_by_desc(value) then return nil end
  -- A bare noun ("bracer") names the gear item with that noun, whatever
  -- its adjective; the scripts send it that way too.
  local words = split_words(trim(value))
  if #words == 1 then
    local noun = string.lower(words[1])
    for _, item in ipairs(dr.equipment.items()) do
      if string.lower(tostring(item.name or "")) == noun then return nil end
    end
  end
  return "is not in the gear list"
end

function resolvers.discipline(value)
  if type(value) ~= "string" then return "must be a work order discipline" end
  if DISCIPLINE_SET[string.lower(trim(value))] then return nil end
  return "is not a work order discipline (" .. table.concat(DISCIPLINES, ", ") .. ")"
end

---------------------------------------------------------------------------
-- Kind checks over the manifest metadata (dr.settings.fields()).
---------------------------------------------------------------------------

local function check_kind(kind, value, where, findings)
  local resolver = resolvers[kind]
  if not resolver then
    add(findings, where, value, "has an unknown check kind '" .. tostring(kind)
        .. "' in its manifest")
    return
  end
  if type(value) == "table" then
    -- A `type: any` field may hold one name or a list of names (zone).
    for index, item in ipairs(value) do
      check_kind(kind, item, where .. " > " .. index, findings)
    end
    return
  end
  if value == nil then return end
  local problem = resolver(value)
  if problem then add(findings, where, value, problem) end
end

local function label_of(schema, fallback)
  if type(schema) == "table" and type(schema.label) == "string"
      and schema.label ~= "" then
    return schema.label
  end
  return tostring(fallback)
end

local function sorted_keys(map)
  local keys = {}
  for key in pairs(map) do keys[#keys + 1] = tostring(key) end
  table.sort(keys)
  return keys
end

local function walk(schema, value, where, findings)
  if type(schema) ~= "table" or value == nil then return end
  if schema.refers then check_kind(schema.refers, value, where, findings) end
  local kind = tostring(schema.type or "")
  if (kind == "array" or kind == "list") and type(value) == "table"
      and type(schema.items) == "table" then
    for index, item in ipairs(value) do
      walk(schema.items, item,
           where .. " > " .. label_of(schema.items, "item") .. " " .. index,
           findings)
    end
  elseif kind == "object" and type(value) == "table"
      and type(schema.properties) == "table" then
    for _, key in ipairs(sorted_keys(schema.properties)) do
      local property = schema.properties[key]
      if value[key] ~= nil then
        walk(property, value[key], where .. " > " .. label_of(property, key),
             findings)
      end
    end
  elseif kind == "map" and type(value) == "table" then
    for _, key in ipairs(sorted_keys(value)) do
      local item = value[key]
      if schema.keys_refer then
        check_kind(schema.keys_refer, key, where .. " > " .. key, findings)
      end
      if type(schema.values) == "table" then
        walk(schema.values, item, where .. " > " .. key, findings)
      end
    end
  end
end

local function field_list()
  if V.fields_override then return V.fields_override end
  if type(dr.settings) == "table" and type(dr.settings.fields) == "function" then
    local fields, why = dr.settings.fields()
    if type(fields) == "table" then return fields end
    return nil, tostring(why)
  end
  return nil, "this engine has no dr.settings.fields; the kind checks need "
    .. "the 2026-09-28 engine or newer"
end

local function field_where(field)
  local page = field.section_label or field.section or "Settings"
  return page .. " > " .. (field.label or field.id)
end

local function check_fields(findings)
  local fields, why = field_list()
  if not fields then
    add(findings, "Configuration", nil, "kind checks skipped: " .. why)
    return
  end
  for _, field in ipairs(fields) do
    local where = field_where(field)
    local value, reason = dr.settings.get(field.id)
    if value == nil then
      if reason == "invalid_value" then
        add(findings, where, nil, "holds a value of the wrong shape for this "
            .. "setting (open it in the Studio and set it again)")
      elseif field.required and reason ~= "unknown_setting"
          and reason ~= "unavailable" then
        add(findings, where, nil, "is required and empty")
      end
    else
      if field.required and is_blank(value) then
        add(findings, where, value, "is required and empty")
      end
      local schema = field.schema
      if type(schema) ~= "table" then
        schema = { type = field.type, refers = field.refers,
                   keys_refer = field.keys_refer }
      end
      walk(schema, value, where, findings)
    end
  end
end

---------------------------------------------------------------------------
-- Cross-field checks.
---------------------------------------------------------------------------

local function weapon_training_map()
  local training = setting("weapon_training")
  if type(training) ~= "table" then return {} end
  return training
end

-- A weapon-trained skill in a stop list needs a Weapon training entry: a
-- skill with no weapon never locks, so a Stop on list holding one can never
-- end the hunt early and a Tarantula cutoff holding one is never reached.
-- A problem, not a warning (Brachius 2026-09-27).
local function check_trained_skill_list(list, where, findings, consequence)
  local training = weapon_training_map()
  for index, skill in ipairs(list) do
    if type(skill) == "string" and dr.skill_names.trained_with_weapon(skill)
        and training[skill] == nil then
      add(findings, where .. " > " .. index, skill,
          "is trained with a weapon, but Weapon training has no weapon for it, "
          .. "so it never locks and " .. consequence)
    end
  end
end

local function check_hunting_info(prefix, findings)
  local info = setting("hunting_info")
  if type(info) ~= "table" then return end
  for index, entry in ipairs(info) do
    local where = prefix .. "Combat > Hunting info > Hunt entry " .. index
    if type(entry) ~= "table" then
      add(findings, where, entry, "is not a hunt entry")
    else
      local zone = entry.zone
      if zone == nil or (type(zone) == "table" and #zone == 0) or is_blank(zone) then
        add(findings, where .. " > Zone(s)", nil, "is empty; every hunt needs a zone")
      end
      local has_stop = type(entry.stop_on) == "table" and #entry.stop_on > 0
      local has_low = type(entry.stop_on_low) == "table" and #entry.stop_on_low > 0
      if entry.duration == nil and not has_stop and not has_low then
        add(findings, where, nil,
            "has no Duration and no Stop on skills, so it would never end")
      end
      if has_stop then
        check_trained_skill_list(entry.stop_on,
          where .. " > Stop on (skills at mindlock)", findings,
          "this hunt can never end early on skills")
      end
    end
  end
end

-- The dance skill always needs a weapon: the hunt dances whenever the room
-- is EMPTY, whatever the Dance threshold (creatures <= threshold OR none
-- at all, Lich's rule). Draegoth 2026-09-30: threshold 0, dance skill
-- Small Edged with no weapon listed; after a kill the hunt swapped to the
-- dance skill, had nothing to wield, and attacked empty-handed until the
-- three-refusal FATAL. The 2026-09-27 "threshold 0 never dances" skip was
-- wrong. A problem, not a warning.
local function check_dance_skill(findings)
  local skill = setting("dance_skill")
  if is_blank(skill) or type(skill) ~= "string" then return end
  if setting("dynamic_dance_skill") == true then return end
  if dr.skill_names.is_skill(skill) and weapon_training_map()[skill] == nil then
    add(findings, "Combat > Dance skill", skill,
        "has no weapon in Weapon training; the hunt dances with it whenever the"
        .. " room is empty (whatever the Dance threshold) and would attack"
        .. " empty-handed. Add the weapon, pick a listed skill, or turn on"
        .. " Dynamic dance skill")
  end
end

local tools_data_cache = nil

local function crafting_tools_data()
  if tools_data_cache then return tools_data_cache end
  local scripts = tostring(dr.paths.scripts)
  local candidates = {
    scripts .. "/../../../../../data/crafting-tools.yaml",
    scripts .. "/../../../../../../data/crafting-tools.yaml",
    scripts .. "/../game-data/crafting-tools.yaml",
  }
  if V.crafting_tools_path then candidates = { V.crafting_tools_path } end
  for _, path in ipairs(candidates) do
    local data = dr.yaml.load(path)
    if type(data) == "table" and type(data.disciplines) == "table" then
      tools_data_cache = { disciplines = data.disciplines,
                           notes = type(data.notes) == "table" and data.notes or {} }
      return tools_data_cache
    end
  end
  return nil, "data/crafting-tools.yaml was not found"
end

-- The tools on the Gear page (category "tool"): repair-dropoff repairs
-- exactly these, so a tool a crafting script uses that is not here is
-- never repaired (Brachius 2026-09-27). The Forging/Outfitting tool lists and
-- the belt lists say nothing about that: the scripts fetch most tools from
-- the character by name.
local function gear_tools()
  local gear = setting("gear")
  local items = type(gear) == "table" and gear.items or nil
  if type(items) ~= "table" or #items == 0 then items = setting("combat_gear") end
  local tools = {}
  for _, item in ipairs(type(items) == "table" and items or {}) do
    if type(item) == "table" and item.category == "tool" then
      local text = tostring(item.description or "")
      local noun = tostring(item.noun or item.name or "")
      if text == "" then
        text = trim(tostring(item.adjective or "") .. " " .. noun)
      end
      tools[#tools + 1] = { text = text, noun = noun }
    end
  end
  return tools
end

local function check_workorders_discipline(args, where, findings)
  local word = string.lower(trim(split_words(tostring(args or ""))[1] or ""))
  if word == "" or word == "repair" or word == "turnin" or word == "continue" then
    return
  end
  if not DISCIPLINE_SET[word] then
    add(findings, where .. " > Arguments", args,
        "is not a work order discipline (" .. table.concat(DISCIPLINES, ", ") .. ")")
    return
  end
  local data, why = crafting_tools_data()
  if not data then
    warn(findings, where, word, "tool check skipped: " .. tostring(why))
    return
  end
  local tools = gear_tools()
  local note = data.notes[word]
  for _, requirement in ipairs(data.disciplines[word] or {}) do
    local found = false
    for _, option in ipairs(alternatives(requirement)) do
      for _, tool in ipairs(tools) do
        if contains_plain(tool.text, option) or contains_plain(tool.noun, option) then
          found = true
        end
      end
    end
    if not found then
      warn(findings, where, word, "uses a " .. tostring(requirement)
           .. " that is not on the Gear page as a tool, so repair-dropoff never repairs it"
           .. (note and (" (" .. tostring(note) .. ")") or ""))
    end
  end
end

local function known_hunts()
  if type(dr.settings.hunts) ~= "function" then return {} end
  return dr.settings.hunts() or {}
end

local function check_master_train(findings)
  if type(dr.master_train) ~= "table"
      or type(dr.master_train.configuration) ~= "function" then
    return
  end
  local config, why = dr.master_train.configuration()
  if type(config) ~= "table" then
    if why then add(findings, "Master Train", nil, "could not be read: " .. tostring(why)) end
    return
  end
  local sets = setting("gear_sets")
  local hunts = known_hunts()
  for index, row in ipairs(config.plan or {}) do
    if type(row) == "table" then
      local activity = tostring(row.activity or "")
      local where = "Master Train > Step " .. index .. " (" .. activity .. ")"
      if not dr.activities.exists(activity) then
        add(findings, where, activity, "is not an activity")
      end
      for _, hook in ipairs({ { "before", "Before" }, { "after", "After" } }) do
        for hook_index, value in ipairs(row[hook[1]] or {}) do
          local name = type(value) == "table" and value.activity or value
          if type(name) == "string" and not dr.activities.exists(name) then
            add(findings, where .. " > " .. hook[2] .. " " .. hook_index, name,
                "is not an activity")
          end
        end
      end
      if not is_blank(row.room) then
        local problem = resolvers.room(row.room)
        if problem then add(findings, where .. " > Room", row.room, problem) end
      end
      if row.require_gear_set ~= nil and type(sets) == "table"
          and sets[row.require_gear_set] == nil then
        add(findings, where .. " > Require gear set", row.require_gear_set,
            "names no gear set")
      end
      local canonical = dr.activities.canonical_name(activity)
      if canonical == "hunt" and not is_blank(row.args) then
        local name = trim(row.args)
        local found = false
        for _, hunt in ipairs(hunts) do
          if hunt == name then found = true end
        end
        if not found then
          add(findings, where .. " > Arguments", name,
              "names no hunt of this character (Hunt picker at the top of the Studio)")
        end
      end
      if canonical == "workorders" then
        check_workorders_discipline(row.args, where, findings)
      end
      local stop = row.tarantula_stop
      if type(stop) == "table" then
        local skills = type(stop.skills) == "table" and stop.skills or {}
        local cutoff = where .. " > Tarantula cutoff"
        for skill_index, skill in ipairs(skills) do
          local problem = resolvers.skill(skill)
          if problem then
            add(findings, cutoff .. " > " .. skill_index, skill, problem)
          end
        end
        check_trained_skill_list(skills, cutoff, findings,
                                 "the Tarantula cutoff is never reached")
        if stop.threshold ~= nil then
          local threshold = tonumber(stop.threshold)
          if not threshold or threshold < 0 or threshold > 34 then
            add(findings, cutoff .. " > Threshold", stop.threshold,
                "must be a mindstate from 0 to 34")
          end
        end
      end
    end
  end
end

---------------------------------------------------------------------------
-- Entry points.
---------------------------------------------------------------------------

local function run_scope(prefix, findings)
  check_fields(findings)
  check_hunting_info(prefix, findings)
  check_dance_skill(findings)
end

local function key_of(finding)
  return finding.where .. "\1" .. tostring(finding.value) .. "\1" .. finding.problem
end

-- Every finding for the character: the main settings, the master-train
-- plan, then each named hunt's layer (only what the hunt changes: a hunt
-- inherits the main values, so a finding already reported for the main
-- settings is not repeated under the hunt). Sorted by place so the list
-- reads top to bottom.
function V.run()
  local findings = {}
  run_scope("", findings)
  check_master_train(findings)
  local seen = {}
  for _, finding in ipairs(findings) do seen[key_of(finding)] = true end
  if type(dr.settings.activate_hunt) == "function" then
    for _, hunt in ipairs(known_hunts()) do
      local ok = dr.settings.activate_hunt(hunt)
      if ok then
        local hunt_findings = {}
        run_scope("", hunt_findings)
        dr.settings.deactivate_hunt()
        for _, finding in ipairs(hunt_findings) do
          if not seen[key_of(finding)] then
            finding.where = "Hunt '" .. hunt .. "' > " .. finding.where
            findings[#findings + 1] = finding
          end
        end
      end
    end
  end
  -- Problems first, then warnings; each group in page order.
  table.sort(findings, function(a, b)
    if a.level ~= b.level then return a.level == "problem" end
    if a.where ~= b.where then return a.where < b.where end
    return tostring(a.value) < tostring(b.value)
  end)
  local unique = {}
  local kept = {}
  for _, finding in ipairs(findings) do
    local key = key_of(finding)
    if not kept[key] then
      kept[key] = true
      unique[#unique + 1] = finding
    end
  end
  return unique
end

-- One line: a warning starts with "warning: " (the Studio and devlab key
-- on that prefix), a problem has no prefix.
function V.format(finding)
  local value = finding.value
  local shown = ""
  if value ~= nil and not (type(value) == "table") then
    shown = " " .. quote(value)
  end
  local prefix = finding.level == "warning" and "warning: " or ""
  return prefix .. finding.where .. ":" .. shown .. " " .. finding.problem
end

function V.count(findings)
  local problems, warnings = 0, 0
  for _, finding in ipairs(findings) do
    if finding.level == "warning" then warnings = warnings + 1
    else problems = problems + 1 end
  end
  return problems, warnings
end

local function plural(count, word)
  return count .. " " .. word .. (count == 1 and "" or "s")
end

-- A summary line, then one line per finding (problems first). `log`
-- defaults to dr.log.
function V.report(findings, log)
  log = log or dr.log
  local who = "this character"
  if type(dr.character) == "function" then
    local name = dr.character()
    if type(name) == "string" and name ~= "" then who = name end
  end
  local problems, warnings = V.count(findings)
  if problems == 0 and warnings == 0 then
    log("***CONFIG*** " .. who .. "'s configuration: no problems found.")
    return
  end
  local summary
  if problems == 0 then
    summary = "no problems, " .. plural(warnings, "warning")
  elseif warnings == 0 then
    summary = plural(problems, "problem")
  else
    summary = plural(problems, "problem") .. " and " .. plural(warnings, "warning")
  end
  log("***CONFIG*** " .. summary .. " in " .. who .. "'s configuration:")
  for _, finding in ipairs(findings) do
    log("***CONFIG*** " .. V.format(finding))
  end
end
