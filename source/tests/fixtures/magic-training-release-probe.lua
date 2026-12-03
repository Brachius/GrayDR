-- Magic training wind-down (Brachius 2026-09-22): the trainer releases its own
-- training spell only when the registry marks it release_after_training.
-- Heal was being released on every .gka; most training spells are worth
-- keeping up.
local sent = {}
dr.command = function(text)
  sent[#sent + 1] = text
  return { reason = "match", match = "", pattern_index = 1 }
end
dr.wait_roundtime = function() end
dr.prepared_spell = function() return "None" end
dr.active_spells = function() return {} end

local specs = {
  ["Heal"] = { name = "Heal", release_after_training = false },
  ["Blend"] = { name = "Blend", release_after_training = true },
  ["Essence of Yew"] = { name = "Essence of Yew", release_after_training = true,
                         release_word = "ey" },
}
dr.spells.find = function(name) return specs[name] end
dr.spells.active = function() return { Heal = true, Blend = true } end

-- RELEASE goes out lowercase (the cyclic path always did; the training
-- path now shares release_reference).
local function released(name)
  for _, command in ipairs(sent) do
    if string.lower(command) == "release " .. string.lower(name) then return true end
  end
  return false
end

-- Heal: not marked, stays up.
sent = {}
dr.spells.cleanup_training(nil, {}, "Heal")
assert(not released("Heal"), "Heal was released without the flag")

-- Blend: marked, released.
sent = {}
dr.spells.cleanup_training(nil, {}, "Blend")
assert(released("Blend"), "Blend was not released despite the flag")

-- Essence of Yew answers only to "ey" (Brachius 2026-09-22): the registry's
-- release_word is what RELEASE is told.
dr.spells.active = function() return { ["Essence of Yew"] = true } end
sent = {}
dr.spells.cleanup_training(nil, {}, "Essence of Yew")
assert(released("ey"), "Essence of Yew must be released as 'ey', sent: "
  .. table.concat(sent, ","))
assert(not released("Essence of Yew"), "the full name was sent for Essence of Yew")
dr.spells.active = function() return { Heal = true, Blend = true } end

-- Marked but not active: nothing to release, nothing sent for it.
dr.spells.active = function() return { Heal = true } end
sent = {}
dr.spells.cleanup_training(nil, {}, "Blend")
assert(not released("Blend"), "released a spell that was not active")

-- A spell the registry does not know stays up too.
sent = {}
dr.spells.cleanup_training(nil, {}, "Nowhere Spell")
assert(#sent == 0 or not released("Nowhere Spell"), "released an unknown spell")

print("magic-training-release-probe: ok")
