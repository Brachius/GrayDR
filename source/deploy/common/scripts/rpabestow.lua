-- .rpabestow  bestow 3 RPA on each character (".rpabestow cascade" runs it
-- on every character). Blind sends: any answer moves on at the prompt.
local names = { "alaint", "brachius", "tirax", "dehaka", "jang", "braxa",
  "croflux", "matza", "ratti", "draegoth" }
for _, name in ipairs(names) do
  dr.wait_roundtime()
  dr.command("rpa bestow " .. name .. " 3", {},
    { complete_on_prompt = true, timeout_ms = 15000 })
end
return { ok = true }
