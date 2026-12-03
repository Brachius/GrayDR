-- copper -- copper to platinum, a calculator (Brachius 2026-12-01).
--
--   .copper 10000      -> 10,000 copper = 1 platinum
--   .copper 1,234,567  -> 1,234,567 copper = 123.4567 platinum
--
-- 10,000 copper is 1 platinum. No currency names, nothing sent to the game.
local arguments = type(script_args) == "table" and script_args or {}

-- Digits only; commas are allowed and dropped.
local typed = table.concat(arguments, "")
local digits = {}
local bad = typed == ""
for i = 1, #typed do
  local ch = typed:sub(i, i)
  if ch >= "0" and ch <= "9" then
    digits[#digits + 1] = ch
  elseif ch ~= "," then
    bad = true
  end
end
local copper = (not bad and #digits > 0) and math.tointeger(tonumber(table.concat(digits))) or nil
if copper == nil then
  dr.log("[copper] say .copper <amount>, like .copper 10000")
  return
end

local function commas(n)
  local s, out = tostring(n), ""
  while #s > 3 do
    out = "," .. s:sub(-3) .. out
    s = s:sub(1, -4)
  end
  return s .. out
end

local whole, rest = copper // 10000, copper % 10000
local plat = commas(whole)
if rest > 0 then
  local frac = string.format("%04d", rest)
  while frac:sub(-1) == "0" do frac = frac:sub(1, -2) end
  plat = plat .. "." .. frac
end
dr.log("[copper] " .. commas(copper) .. " copper = " .. plat .. " platinum")
