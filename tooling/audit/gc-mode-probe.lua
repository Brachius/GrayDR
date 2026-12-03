-- Efficiency-audit probe: Lua collector behaviour with the full shared
-- library set resident. Every script actor loads ~2 MiB of libraries into its
-- own state, so each GC cycle has to traverse that live set. This compares the
-- default incremental collector against Lua 5.4 generational mode for the
-- allocate-many-short-lived-tables pattern that dr.state() produces.
--
-- Run: EngineDevLab check-libraries --libraries <scripts/lib> --probe this.lua

local function kib()
  return collectgarbage("count")
end

collectgarbage("collect")
local baseline = kib()

-- A throwaway table shaped like one dr.state() projection: a room block,
-- an inventory array of records, and a skills array of records.
local function make_projection(items, skills)
  local t = {
    schema_version = 1, sequence = 1, prompt_visible = true,
    roundtime_ms = 0, combat_text = "",
    world = { server_time = 0, daylight = true, time_period = "day" },
    room = { title = "[Crossing, Hodierna Way]", number = "2030020",
             description = string.rep("x", 180), objects = "", players = "",
             exits = "", exit_directions = { "north", "east" },
             player_roster = {}, npc_roster = {}, object_roster = {},
             tags = {} },
    inventory = { kind = "inventory", items = {} },
    container = { kind = "container", items = {} },
    vitals = {}, statuses = {}, skills = { skills = {} },
  }
  for i = 1, items do
    t.inventory.items[i] = {
      display_name = "a slender steel lockpick " .. i,
      observed_id = tostring(100000 + i), noun = "lockpick",
      quantity = 1, parent_observed_id = nil, worn = false, held = false,
      depth = 0, retrieval_command = "get #" .. (100000 + i), closed = false,
      schema_version = 1, source_sequence = 1, provenance = "x",
      complete = true,
    }
  end
  for i = 1, skills do
    t.skills.skills[i] = {
      name = "Skill" .. i, rank = 1200 + i, percent = 53, mindstate = 34,
      mindstate_name = "clear", capped = false, modifier = 0,
      modified_rank = 1200 + i, schema_version = 1, source_sequence = 1,
      provenance = "x", complete = true,
    }
  end
  return t
end

local function timed(reps, items, skills)
  local start = os.clock()
  local sink = 0
  for _ = 1, reps do
    local p = make_projection(items, skills)
    sink = sink + #p.inventory.items
  end
  return (os.clock() - start) * 1000, sink
end

-- warm
timed(20, 100, 60)

collectgarbage("collect")
collectgarbage("incremental")
local incremental_ms = timed(150, 100, 60)
local incremental_live = kib()

collectgarbage("collect")
collectgarbage("generational")
local generational_ms = timed(150, 100, 60)
local generational_live = kib()
collectgarbage("incremental")

collectgarbage("collect")
local before = kib()
local held = make_projection(100, 60)
local after = kib()
local _ = held

-- Cost of one full collection over the resident library set.
held = nil
collectgarbage("collect")
local sweep_start = os.clock()
for _ = 1, 5 do collectgarbage("collect") end
local sweep_ms = (os.clock() - sweep_start) * 1000 / 5

dr.log("libraries-live-kib", string.format("%.1f", baseline))
dr.log("projection-table-kib", string.format("%.1f", after - before))
dr.log("incremental-150x-ms", string.format("%.1f", incremental_ms))
dr.log("generational-150x-ms", string.format("%.1f", generational_ms))
dr.log("incremental-live-kib", string.format("%.1f", incremental_live))
dr.log("generational-live-kib", string.format("%.1f", generational_live))
dr.log("full-collect-ms", string.format("%.3f", sweep_ms))
