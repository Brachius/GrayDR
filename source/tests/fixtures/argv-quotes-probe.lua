-- support.argv glues quoted words a space-splitting caller (multi) tore
-- apart, like Lich's Script#initialize scan (user 2026-09-11).
local support = dr.activity_support
local function join(list) return table.concat(list, "|") end

-- multi -> sew: the recipe name arrives in two pieces.
local argv = support.argv({ argv = { "stow", "sewing", "3", "\"duffel", "bag\"", "burlap", "duffel.bag" } })
assert(join(argv) == "stow|sewing|3|duffel bag|burlap|duffel.bag", join(argv))

-- Three-word quoted name.
argv = support.argv({ argv = { "log", "sewing", "3", "\"cloth", "survival", "belt\"", "burlap", "belt" } })
assert(join(argv) == "log|sewing|3|cloth survival belt|burlap|belt", join(argv))

-- workorders passes the name whole, no quotes: untouched.
argv = support.argv({ argv = { "log", "sewing", "3", "cloth duffel bag", "burlap", "duffel.bag" } })
assert(join(argv) == "log|sewing|3|cloth duffel bag|burlap|duffel.bag", join(argv))

-- A whole quoted word loses only its quotes; plain words never change.
argv = support.argv({ argv = { "\"backpack\"", "burlap" } })
assert(join(argv) == "backpack|burlap", join(argv))
argv = support.argv({ argv = { "hunt", "first-aid" } })
assert(join(argv) == "hunt|first-aid", join(argv))

-- An unclosed quote keeps its words with the quote stripped.
argv = support.argv({ argv = { "\"duffel", "bag" } })
assert(join(argv) == "duffel bag", join(argv))

-- The string form still splits on spaces.
argv = support.argv({ arguments = "stow sewing 3" })
assert(join(argv) == "stow|sewing|3", join(argv))

dr.log("argv-quotes-probe: ok")
