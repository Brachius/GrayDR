-- autoaccept.lua - wait for an offer, accept it, stow right, repeat
-- (Brachius 2026-10-01). Accepts from anyone. Run by hand; stop with .kill.

local OFFER = "^\\w+ offers you .+Enter ACCEPT to accept the offer"
local LINE = { case_insensitive = true, scope = "line", complete_on_prompt = false }

while true do
  dr.wait_regex({ OFFER }, { scope = "line" })
  local accepted = dr.command("accept",
    { "^You accept \\w+'s offer and are now holding", "You have no offers to accept" }, LINE)
  if accepted.reason ~= "match" then
    error("FATAL: accept got no known answer: "
          .. tostring((accepted.lines or {})[#(accepted.lines or {})] or accepted.reason), 0)
  end
  if string.find(accepted.text or "", "You accept", 1, true) then
    local stow = dr.command("stow right")
    if stow.kind == "failure" then
      error("FATAL: stow right failed: "
            .. tostring((stow.lines or {})[#(stow.lines or {})] or stow.kind), 0)
    end
  end
end
