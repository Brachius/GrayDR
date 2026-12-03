dr.send("look")
dr.wait_text("Obvious paths:")
dr.log("matched_text", dr.field("room.exits"))
