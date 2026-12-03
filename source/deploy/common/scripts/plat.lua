-- plat.lua - platinum converter (Brachius 2026-10-01). Sends nothing to the game.
--   .plat 30 dokoras   (also dok, doks, doko, dokor, dokora; same for
--                       kronars and lirums - at least the first three
--                       letters, optionally ending in one "s")
-- Shows the amount in copper of that currency, then what it is worth in
-- the other two. 1 platinum = 10,000 copper; the rates are the bank
-- exchange rates in Lich's DRCM money data (EXCHANGE_RATES[from][to]),
-- rounded up the way its convert_currency does with no fee.

local COPPER_PER_PLATINUM = 10000

local RATES = {
  dokoras = { dokoras = 1, kronars = 1.385808991, lirums = 1.108646953 },
  kronars = { dokoras = 0.7216, kronars = 1, lirums = 0.8 },
  lirums  = { dokoras = 0.902, kronars = 1.25, lirums = 1 },
}

local NAMES = { dokoras = "Dokoras", kronars = "Kronars", lirums = "Lirums" }
local SINGULAR = { dokoras = "dokora", kronars = "kronar", lirums = "lirum" }
local DISPLAY_ORDER = { "lirums", "kronars", "dokoras" }

local USAGE = "Usage: .plat <amount> <dokoras|kronars|lirums>   e.g. .plat 30 dok"

-- "dok", "doks", "dokora", "dokoras" -> dokoras; "dokorasss", "do" -> nil.
local function currency_from(word)
  word = string.lower(word or "")
  if string.sub(word, -1) == "s" then word = string.sub(word, 1, -2) end
  if #word < 3 then return nil end
  for key, singular in pairs(SINGULAR) do
    if string.sub(singular, 1, #word) == word then return key end
  end
  return nil
end

local arguments = type(script_args) == "table" and script_args or {}
local amount = tonumber((string.gsub(arguments[1] or "", ",", "")))
local from = currency_from(arguments[2])
if #arguments ~= 2 or not amount or amount <= 0 or not from then
  dr.log(USAGE)
  return
end

local copper = math.ceil(amount * COPPER_PER_PLATINUM - 1e-9)
local separator = "_______________________"
local function line(label, value)
  dr.log(string.format("%16s = %s", label, value))
end

line("Copper " .. NAMES[from], string.format("%.0f", copper))
for _, to in ipairs(DISPLAY_ORDER) do
  if to ~= from then
    local converted = math.ceil(copper * RATES[from][to] - 1e-9)
    dr.log(separator)
    line("Platinum " .. NAMES[to],
         string.format("%.2f", converted / COPPER_PER_PLATINUM))
    line("Copper " .. NAMES[to], string.format("%.0f", converted))
  end
end
