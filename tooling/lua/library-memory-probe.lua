collectgarbage("collect")
dr.log("lua-memory-kib", string.format("%.3f", collectgarbage("count")))
