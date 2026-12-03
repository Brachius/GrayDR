-- GrayDR Engine Lab inventory/container report.
-- This demonstrates parsed inventory state and simple item queries.

dr.send("inventory")
dr.wait_inventory()
local inventory = dr.field("inventory").items
local container = dr.field("container").items
dr.log("inventory_count", #inventory)
for index, item in ipairs(inventory) do
    dr.log("inventory_item", index, item.display_name)
end
dr.log("container_count", #container)
for index, item in ipairs(container) do
    dr.log("container_item", index, item.display_name)
end
dr.log("contains_sword", dr.inventory_contains("sword"))
dr.log("contains_shield", dr.inventory_contains("shield"))
dr.log("container_contains_gem", dr.container_contains("gem"))
