-- .validate: check this character's whole configuration against the files
-- (skill names, spell registry, map, activities, gear list, hunting zones,
-- crafting tools) and print every value that cannot be right. Reads only;
-- nothing is sent to the game.

local findings = dr.validation.run()
dr.validation.report(findings)
