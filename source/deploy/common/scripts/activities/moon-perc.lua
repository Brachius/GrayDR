-- moon-perc -- Moon Mage Attunement pass, shaped like trader-perc: one
-- round of the PERCEIVE targets astrology.lic's "attunement" task uses,
-- skipped entirely when Attunement is already mind locked (user request
-- 2026-09-12: "like trader-perc where it doesn't do it if mind-locked").
local support = dr.activity_support
local MIND_LOCK = 34
if support.mindstate("Attunement") >= MIND_LOCK then
  dr.log("[moon-perc] Attunement is already mind locked")
  return { ok = true, status = "already_trained", attempts = 0 }
end
-- Never perceive indoors mid-plan: go to the safe room first (user
-- 2026-09-12), like trader-perc's plan step does.
local safe_room = tonumber(support.setting("safe_room", 0)) or 0
if safe_room > 0 then support.walk(safe_room, "the safe room") end
-- astrology.lic PERCEIVE_TARGETS ('' = plain PERCEIVE).
local TARGETS = { "", "mana", "moons", "planets", "psychic",
                  "transduction", "perception", "moonlight" }
local attempts = 0
for _, target in ipairs(TARGETS) do
  if support.mindstate("Attunement") >= MIND_LOCK then break end
  local command = target == "" and "perceive" or ("perceive " .. target)
  local result = support.command(command, {
    "(?i)Roundtime",
    "(?i)Something in the area is interfering|You should wait"
      .. "|not ready to do that again|unable to sense|cannot perceive"
      .. "|^Usage: PERCEIVE|The following options|You have no sense",
  })
  if result.reason ~= "match" then
    error(command .. " failed: " .. tostring(result.reason), 0)
  end
  attempts = attempts + 1
  if result.pattern_index == 1 then dr.wait_roundtime() end
  dr.handoff.checkpoint("after completing a Moon Mage perceive action")
end
return { ok = true, status = "complete", attempts = attempts,
         mindstate = support.mindstate("Attunement") }
