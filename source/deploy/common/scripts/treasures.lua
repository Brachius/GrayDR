-- treasures.lua - wait for Gortik to open the door, go in, buy wings, look at
-- the three stands, end (Brachius 2026-11-04). Run by hand; stop with .kill.
-- Brachius's call: this one does not check what the game answers.
local DOOR = "The deathfiber curtain flutters in the doorway as Gortik disables its defense mechanisms"

-- Sometimes the unlocking isn't seen, only Gortik going in (Brachius 2026-11-06).
dr.wait_regex({ DOOR, "^Merchant Gortik went through a curtained door" }, { scope = "line" })  -- no timeout
dr.send("go door")
dr.send("buy wings")
dr.send("look on stand")
dr.send("look on second stand")
dr.send("look on third stand")
