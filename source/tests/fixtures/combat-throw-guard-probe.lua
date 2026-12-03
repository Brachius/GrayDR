-- User rule 2026-09-14 (an irreplaceable recade thrown into a wyvern by
-- a second master-train): a throwing verb never leaves the script unless
-- the weapon actually in hand is configured for a thrown skill, and a
-- shot never leaves unless the hand holds the configured weapon for the
-- skill being trained. The hand is read at the last instant.
local settings = {
  weapon_training = {
    ["Large Edged"] = "serrated recade",
    ["Heavy Thrown"] = "throwing hammer",
    ["Light Thrown"] = "blades",
    ["Bow"] = "nisha shortbow",
  },
}
dr.settings.get = function(id) return settings[id] end
dr.char_info = function()
  return { observed = true, guild = "Barbarian" }
end
dr.character = function() return "Tirax" end
dr.active_spells = function() return {} end

local hands = { right = { empty = true }, left = { empty = true } }
dr.hands = function() return hands end

local combat_state = dr.combat_state
local state = combat_state.new()

-- verb detection
assert(combat_state.throwing_verb("throw"))
assert(combat_state.throwing_verb("lob left"))
assert(combat_state.throwing_verb("  hurl"))
assert(not combat_state.throwing_verb("jab"))
assert(not combat_state.throwing_verb("attack left"))

-- hand matching
local recade = { empty = false, noun = "recade", text = "serrated glaes recade", id = "1" }
local hammer = { empty = false, noun = "hammer", text = "steel throwing hammer", id = "2" }
local blade = { empty = false, noun = "blade", text = "throwing blade", id = "3" }
local bow = { empty = false, noun = "shortbow", text = "nisha shortbow", id = "4" }
assert(combat_state.hand_matches_weapon(recade, "serrated recade"))
assert(not combat_state.hand_matches_weapon(recade, "throwing hammer"))
assert(combat_state.hand_matches_weapon(hammer, "throwing hammer"))
assert(combat_state.hand_matches_weapon(hammer, "hammer"))
assert(combat_state.hand_matches_weapon(blade, "blades"), "plural configured name")
assert(not combat_state.hand_matches_weapon({ empty = true }, "throwing hammer"))
assert(not combat_state.hand_matches_weapon(nil, "throwing hammer"))

-- configured thrown list
local thrown = state:configured_thrown_weapons()
assert(#thrown == 2, "thrown weapons " .. tostring(#thrown))

-- the recade incident: recade in hand, throw must be refused
hands.right = recade
local ok, held = state:hand_holds_configured_thrown()
assert(not ok, "recade must never count as a thrown weapon")
assert(held == "serrated glaes recade", tostring(held))

-- the configured hammer in hand is allowed
hands.right = hammer
ok, held = state:hand_holds_configured_thrown()
assert(ok and held == "throwing hammer", tostring(held))

-- empty hand refuses
hands.right = { empty = true }
ok, held = state:hand_holds_configured_thrown()
assert(not ok and held == "nothing", tostring(held))

-- ranged: the shot needs the configured weapon for the skill in hand
state:update_weapon_info("Bow")
hands.right = bow
ok, held = state:hand_holds_current_weapon()
assert(ok and held == "nisha shortbow", tostring(held))
hands.right = recade
ok, held = state:hand_holds_current_weapon()
assert(not ok and held == "serrated glaes recade", tostring(held))

-- offhand mode reads the left hand
state:update_weapon_info("Heavy Thrown")
state.offhand_weapon_skill = nil
hands.right = recade
hands.left = hammer
ok = state:hand_holds_configured_thrown("left")
assert(ok, "explicit left hand")

-- protected items: training weapons and Gear-page items never get
-- disposed of, dropped as junk, or given away
settings.gear = { items = {
  { noun = "shield", adjective = "battle-worn", worn = true },
  { noun = "targe", adjective = "puffy-white" },
  { noun = "pants", adjective = "quilted", worn = true },
} }
assert(dr.items.is_protected("recade"))
assert(dr.items.is_protected("serrated recade"))
assert(dr.items.is_protected("serrated glaes recade"))
assert(not dr.items.is_protected("jagged recade"), "adjective disagrees")
assert(dr.items.is_protected("hammer"), "bare noun of a training weapon")
assert(dr.items.is_protected("battle-worn shield"))
assert(dr.items.is_protected("targe"))
assert(dr.items.is_protected("blade"), "plural configured name")
assert(not dr.items.is_protected("caddy"))
assert(not dr.items.is_protected("rock"))
assert(not dr.items.is_protected(""))
local disposed, why = dr.items.dispose_trash("recade")
assert(disposed == nil and why == "protected item", tostring(why))
disposed, why = dr.items.dispose_trash("serrated recade")
assert(disposed == nil and why == "protected item", tostring(why))


-- Live 2026-09-14 (pick.lua pulled a "calico pants" out of a caddy while
-- "quilted pants" is worn Gear): the dispose reference must carry the
-- adjective. A bare noun stays refused ON PURPOSE -- refusing to trash a
-- junk "hammer" is the cheap side of that mistake -- but an adjective+noun
-- that disagrees names a DIFFERENT item and must stay disposable, or the
-- pick loop errors out still holding the loot.
assert(dr.items.is_protected("pants"), "bare noun stays protected")
assert(dr.items.is_protected("quilted pants"), "same adjective, worn pair")
assert(not dr.items.is_protected("calico pants"),
       "looted calico pants are not the worn quilted pair")
disposed, why = dr.items.dispose_trash("pants")
assert(disposed == nil and why == "protected item", tostring(why))


-- kb law: a game reference is ONE adjective + ONE noun. Live 2026-09-14 the
-- disposer was handed a whole description, "grimy marble pestle" became
-- "get my grimy marble pestle", the game answered "Please rephrase that
-- command", the pick loop stalled 15 s holding the pestle and the casket,
-- and all fourteen pieces of the re-equip pass then failed with "You need a
-- free hand". dr.items.reference is the ONLY thing allowed to build a
-- reference, so nothing longer than two words can reach the game.
assert(dr.items.reference("grimy marble pestle") == "marble pestle",
       dr.items.reference("grimy marble pestle"))
assert(dr.items.reference({ noun = "grimy marble pestle" }) == "marble pestle",
       "a description smuggled in as a noun is still capped")
assert(dr.items.reference("pestle") == "pestle")
assert(dr.items.reference("a grimy marble pestle") == "marble pestle")
assert(dr.items.reference("some calico pants") == "calico pants")
assert(dr.items.reference("a tiny electrum nugget") == "electrum nugget")
assert(dr.items.reference("some steel spiked footwraps") == "spiked footwraps")
assert(dr.items.reference("a pestle") == "pestle", "an article is never the adjective")
assert(dr.items.reference("a pair of gloves") == "gloves", "'of' is never the adjective")
assert(dr.items.reference({ noun = "recade", adjective = "serrated" })
       == "serrated recade", "an already-legal reference is unchanged")
assert(dr.items.reference({ noun = "blades" }) == "blades")
local rnoun, radjective = dr.items.reference_parts("a grimy marble pestle")
assert(rnoun == "pestle" and radjective == "marble", tostring(radjective))

dr.log("combat-throw-guard-probe: ok")
