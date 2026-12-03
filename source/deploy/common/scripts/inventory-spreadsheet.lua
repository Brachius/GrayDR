-- .inventory-spreadsheet [mode] [options]: record what this character is
-- carrying, what is in the eddy, and what is in the vault, then write the
-- CSV for Google Sheets. The activity does the work; this is the typed entry.
-- Ported from Lich scripts/custom/inventory-spreadsheet.lic (2026-09-25).
local arguments = type(script_args) == "table" and script_args or {}
local outcome = dr.activities.run("inventory-spreadsheet", {
  argv = arguments,
  arguments = table.concat(arguments, " "),
})
if not outcome.ok then
  error("inventory-spreadsheet: " .. tostring(outcome.error or outcome.status), 0)
end
