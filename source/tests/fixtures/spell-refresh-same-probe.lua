-- Draegoth 2026-10-16 23:58: Shadowling's refresh is "same" (the Data
-- Editor's help: "The single word same means the game prints the normal
-- line"), saved by the editor as a one-item list. The loader searched for
-- the text "same", and Tirax's "...wavering like gossamer robes in the
-- wind." read as Shadowling cast. Against the real registry file: a listed
-- "same" means the success lines, and no refresh line matches Tirax's.
local TIRAX = "Tendrils of ghostly flame trail errantly behind Tirax, wavering like gossamer robes in the wind."
local CAST = {
  Shadowling = "Coagulated shadows pool into existence swiftly shaping into the diminutive form of a shadowling.",
}

for _, name in ipairs({ "Shadowling", "Gam Irnan" }) do
  local spec = dr.spells.lookup(name)
  assert(#spec.refresh == #spec.success and #spec.refresh > 0,
         name .. " refresh is not its success lines")
  for index, line in ipairs(spec.refresh) do
    assert(line == spec.success[index], name .. " refresh line " .. index)
    assert(string.lower(line) ~= "same", name .. " still searches for 'same'")
    assert(not string.find(TIRAX, line, 1, true),
           name .. " refresh line matches Tirax's: " .. line)
  end
end

local cast_seen = false
for _, line in ipairs(dr.spells.lookup("Shadowling").success) do
  if string.find(CAST.Shadowling, line, 1, true) then cast_seen = true end
end
assert(cast_seen, "Shadowling's real cast line no longer matches")

-- The plain-text form (`refresh: same`, 22 spells written by hand) still
-- means the success lines.
local vela = dr.spells.lookup("Embrace of the Vela'Tohr")
assert(#vela.refresh == #vela.success and vela.refresh[1] == vela.success[1],
       "plain-text refresh: same no longer means the success lines")
