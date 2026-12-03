-- GrayDR Engine Lab room-state report.
-- This demonstrates that Lua receives parsed state rather than raw XML.

dr.send("look")
dr.wait_prompt()
local room = dr.field("room")
dr.log("title", room.title)
dr.log("number", room.number)
dr.log("description", room.description)
dr.log("objects", room.objects)
dr.log("players", room.players)
dr.log("exits", room.exits)
dr.log("extra", room.extra)
