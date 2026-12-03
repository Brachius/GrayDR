-- one-shot: show what the hammer legs resolve to from here
for _, text in ipairs({ "shard", "therenborough", "boar clan" }) do
  local found = dr.travel.search({ text = text, limit = 3 })
  if found and found.ok then
    for index, c in ipairs(found.candidates) do
      dr.log(string.format("%s [%d]: %s (%d) matched=%s steps=%s", text,
                           index, c.title, c.room_id, tostring(c.matched),
                           tostring(c.step_count)))
    end
  else
    dr.log(text .. ": failed " .. tostring(found and found.reason))
  end
end
