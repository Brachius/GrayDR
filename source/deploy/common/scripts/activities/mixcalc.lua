-- mixcalc: how much pure metal and how much "magic ingot" (1% main
-- metal, 99% mixing metal) to smelt for a 67/33 ingot of a given size.
-- Elanthipedia Forging guide, "Magic Ingot" method (user request
-- 2026-09-14):
--
--   .mixcalc 20        -> Pure: 14 - Magic: 7            Total volume: 21
--   .mixcalc 4 1       -> Pure: 2 - Magic: 1 - Leftover 67/33: 1
--                         Total volume: 4
--
-- Pure and magic mix 2 to 1: (2 + 0.01) / 3 = 67.00% exactly. That only
-- comes in multiples of 3, so the batch is rounded up to the next
-- multiple of 3. A leftover that is already 67/33 mixes in at any size
-- without changing the ratio, so it counts straight toward the target.
local context = ... or {}
local support = dr.activity_support

local argv = support.argv(context)
local needed = tonumber(argv[1])
local leftover = tonumber(argv[2]) or 0
if needed then needed = math.tointeger(needed) or needed end
leftover = math.tointeger(leftover) or leftover

if needed == nil or needed <= 0 or needed ~= math.floor(needed)
    or leftover < 0 or leftover ~= math.floor(leftover) then
  dr.log("mixcalc: .mixcalc <volumes needed> [volumes of 67/33 you already have]")
  dr.log("  .mixcalc 20     -> pure and magic-ingot volumes for at least 20")
  dr.log("  .mixcalc 4 1    -> the same, counting a 1-volume 67/33 leftover")
  return { ok = true, status = "help" }
end

local remaining = needed - leftover
local pure, magic, batch = 0, 0, 0
if remaining > 0 then
  batch = math.ceil(remaining / 3) * 3
  magic = batch // 3
  pure = batch - magic
end
local total = batch + leftover

local line = "Pure: " .. pure .. " - Magic: " .. magic
if leftover > 0 then line = line .. " - Leftover 67/33: " .. leftover end
dr.log(line)
dr.log("Total volume: " .. total)
if total > needed then
  dr.log("(" .. needed .. " needed; the extra " .. (total - needed)
         .. " is 67/33 and can be cut off and kept for next time)")
end
if remaining <= 0 then
  dr.log("(your leftover already covers " .. needed .. "; cut it to size)")
end

return { ok = true, status = "complete", pure = pure, magic = magic,
         leftover = leftover, total = total }
