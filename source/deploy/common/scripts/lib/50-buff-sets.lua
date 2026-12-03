-- CONFIG FILE: per-character buff sets, ported 1:1 from the user's
-- Lich profile waggle_sets (2026-08-16). EDIT FREELY - libraries
-- reload every script run, no rebuild needed.
--
-- Spell entry fields (all optional except name):
--   name       exact spell name (matches the Active Spells window)
--   mana       prep amount
--   cambrinth  list of charge amounts for the character's cambrinth
--   recast     recast when this many minutes (or fewer) remain;
--              0 = only when missing/fading; -1 = never recast
--   cyclic     true = one-at-a-time cyclic (auto-releases others)
--   cast       custom cast command (e.g. "cast any", "touch orb")
--   prep_time  fixed prep wait in seconds (rituals)
-- A ritual's focus item is the Magic page's one Ritual focus, never per spell.
-- Barbarians list plain ability names (community data supplies the
-- start command); Thieves list khri strings.
-- Cambrinth items come from each character's Lich yaml and are WORN;
-- they charge and invoke in place (user 2026-08-16).

dr_buff_config = {
  Braxa = {
    guild = "Paladin",
    cambrinth = "prism",
    sets = {
      default = {
        { name = "Aspirant's Aegis", mana = 25, cambrinth = { 25, 25, 25 }, recast = 3 },
        { name = "Sentinel's Resolve", mana = 25, cambrinth = { 25, 25, 25 }, recast = 3 },
        { name = "Divine Armor", mana = 15, cambrinth = { 25, 25, 25 }, recast = 25 },
        { name = "Righteous Wrath", mana = 25, cambrinth = { 25, 25, 25 }, recast = 3 },
        { name = "Manifest Force", mana = 25, cambrinth = { 25, 25, 25 }, recast = 3 },
        { name = "Truffenyi's Rally", mana = 10, cyclic = true, recast = 0 },
      },
    },
  },

  Brachius = {
    guild = "Ranger",
    cambrinth = "belt buckle",
    sets = {
      default = {
        { name = "Hands of Lirisa", mana = 20, cambrinth = { 20, 20, 20, 20 }, recast = 3 },
        { name = "Skein of Shadows", mana = 20, cambrinth = { 20, 20, 20, 20 }, recast = 3 },
        { name = "Senses of the Tiger", mana = 20, cambrinth = { 20, 20, 20, 20 }, recast = 3 },
        { name = "River in the Sky", mana = 20, cambrinth = { 20, 20, 20, 20 }, recast = 3, cast = "cast any" },
        { name = "See the Wind", mana = 20, cambrinth = { 20, 20, 20, 20 }, recast = 3 },
        { name = "Instinct", mana = 20, cambrinth = { 20, 20, 20, 20 }, recast = 3 },
        { name = "Claws of the Cougar", mana = 20, cambrinth = { 20, 20, 20, 20 }, recast = 3 },
        { name = "Oath of the Firstborn", mana = 20, cambrinth = { 20, 20, 20, 20 }, recast = 3 },
        { name = "Bloodthorns", mana = 650, recast = 3 },
        { name = "Cheetah Swiftness", mana = 25, cyclic = true, recast = 0 },
      },
    },
  },

  Tirax = {
    guild = "Cleric",
    cambrinth = "prism",
    sets = {
      default = {
        { name = "Centering", mana = 19, cambrinth = { 18, 18, 18, 18 }, recast = 3 },
        { name = "Manifest Force", mana = 20, cambrinth = { 20, 20, 20, 19 }, recast = 3 },
        { name = "Visage", mana = 20, cambrinth = { 20, 20, 20, 19 }, recast = 3 },
        { name = "Starry Waters", mana = 20, cambrinth = { 20, 20, 20, 19 }, recast = 3 },
        { name = "Shield of Light", mana = 20, cambrinth = { 20, 20, 20, 19 }, recast = 3 },
        { name = "Benediction", mana = 20, cambrinth = { 20, 20, 20, 19 }, recast = 3 },
      },
      create_om = {
        { name = "Osrel Meraud", mana = 100, cambrinth = { 50, 50 }, cast = "cast my orb" },
      },
      -- Full-strength spells linked to Osrel Meraud.
      buff_om = {
        { name = "Persistence of Mana", mana = 700, cast = "touch orb" },
        { name = "Centering", mana = 19, cambrinth = { 18, 18, 18, 18 }, cast = "touch orb" },
        { name = "Shield of Light", mana = 20, cambrinth = { 20, 20, 20, 19 }, cast = "touch orb" },
        { name = "Benediction", mana = 20, cambrinth = { 20, 20, 20, 19 }, cast = "touch orb" },
        { name = "Protection from Evil", mana = 20, cambrinth = { 20, 20, 20, 20 }, cast = "touch orb" },
      },
    },
  },

  Matza = {
    guild = "Bard",
    cambrinth = "armband",
    sets = {
      default = {
        { name = "Manifest Force", mana = 30, cambrinth = { 16, 16, 16 } },
        { name = "Hodierna's Lilt", mana = 5, cyclic = true, recast = 0 },
        { name = "Rage of the Clans", mana = 15, cambrinth = { 11, 11, 11 } },
      },
    },
  },

  Jang = {
    guild = "Trader",
    cambrinth = "prism",
    sets = {
      default = {
        { name = "Blur", mana = 10, cambrinth = { 10, 10, 10, 10, 10, 10, 10, 10, 10 }, recast = 3 },
        { name = "Last Gift of Vithwok IV", mana = 10, cambrinth = { 10, 10, 10, 10, 10, 10, 10, 10, 10 }, recast = 3 },
        { name = "Trabe Chalice", mana = 10, cambrinth = { 10, 10, 10, 10, 10, 10, 10, 10, 10 }, recast = 3 },
        { name = "Noumena", mana = 10, cambrinth = { 10, 10, 10, 10, 10, 10, 10, 10, 10 }, recast = 3 },
        { name = "Finesse", mana = 10, cambrinth = { 10, 10, 10, 10, 10, 10, 10, 10, 10 }, recast = 3 },
        { name = "Manifest Force", mana = 10, cambrinth = { 10, 10, 10, 10, 10, 10, 10, 10, 10 }, recast = 3 },
        { name = "Enrichment", mana = 10, cambrinth = { 10, 10, 10, 10, 10, 10, 10, 10, 10 }, recast = 3 },
      },
    },
  },

  Alaint = {
    guild = "Empath",
    cambrinth = "prism",
    sets = {
      default = {
        { name = "Iron Constitution", mana = 33, cambrinth = { 33, 33 }, recast = 3 },
        { name = "Heal", mana = 33, cambrinth = { 33, 33 }, recast = 3 },
        { name = "Instinct", mana = 33, cambrinth = { 33, 33 }, recast = 3 },
        { name = "Aggressive Stance", mana = 33, cambrinth = { 33, 33 }, recast = 3 },
        { name = "Perseverance of Peri'el", mana = 650, recast = 3 },
      },
      medic_plant = {
        { name = "Embrace of the Vela'Tohr", mana = 800 },
      },
      medic_check = {
        { name = "Heal", mana = 99 },
        { name = "Regenerate", mana = 25 },
      },
      medic_recovery = {
        { name = "Fountain of Creation", mana = 60 },
      },
    },
  },

  Dehaka = {
    guild = "Barbarian",
    inner_fire_threshold = 25,
    sets = {
      default = {
        "Piranha", "Monkey", "Avalanche", "Tornado", "Earthquake", "Wildfire",
      },
    },
  },
}
