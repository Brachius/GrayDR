-- Tarantula game-message data. These are the established Lich response
-- families; the helper logic lives separately in 55-tarantula.lua.

dr_tarantula_patterns = {

  study = {
    { key = "skillset", pattern = "knowledge of (.*) techniques" },
    { key = "current", pattern = "currently set to consume .* experience\\." },
  },

  turn = {
    { key = "success", pattern = "your changes snap into place" },
    { key = "same_skillset", pattern = "^\\[You need to vary which skillset" },
    { key = "athletics", pattern = "^You should stop practicing your Athletics" },
    { key = "immobile", pattern = "^You don't seem to be able to move to do that" },
    { key = "climbing", pattern = "^You need to concentrate on your climbing, not that" },
  },

  rub = {
    { key = "success", pattern = "The .* comes alive in your hand" },
    { key = "cooldown", pattern = "(\\d+) roisae?n to generate enough venom" },
    { key = "no_experience", pattern = "But you currently aren.t learning any" },
    { key = "same_skillset", pattern = "^\\[You need to vary which skillset" },
    { key = "athletics", pattern = "You should stop practicing your Athletics" },
  },
}
