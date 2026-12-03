-- enchant: port of enchant.lic (Lich 5). Rewritten 2026-10-09 to Lich's
-- choreography after the remedies lessons (Brachius): arguments from the
-- activity context, the burin lives in the LEFT hand and is stowed only
-- from there, watchers are cleared on every exit, "already enchanted"
-- bins the totem and starts over, and the resume form scribes on after
-- an imbue. Deviation: Lich's Imbue-by-spell read waggle_sets, which the
-- Studio removed; imbuing is by wand or rod only.
local context = ... or {}
local port=assert(loadfile(dr.paths.scripts.."/activities/crafting-port-data.lua","t"))()
local support,crafting=dr.activity_support,dr.crafting
local a=support.argv(context)
if #a==0 and type(script_args)=="table" then a=script_args end
local resume=string.lower(tostring(a[1] or ""))=="resume"
local chapter,recipe,item,base
if resume then item=tostring(a[2] or ""); base=item
else chapter=tonumber(a[1]); recipe=tostring(a[2] or ""); item=tostring(a[3] or ""); base=tostring(a[4] or item) end
if item=="" or (not resume and (not chapter or recipe=="")) then error("enchant: use <chapter> <recipe> <noun> [base noun], or resume <noun>",0) end

local belt=crafting.belt()
local stamp=port.setting("crafting.mark_crafted_goods",false)==true
local tools=crafting.tools("artificing")
local function tool(fragment,default)
  if type(tools)=="table" then for _,v in ipairs(tools) do if string.find(string.lower(tostring(v)),fragment,1,true) then return tostring(v) end end end
  return default
end
local brazier, fount = tool("brazier","brazier"), tool("fount","fount")
local loop, wand, burin = tool("loop","aug loop"), tool("wand",tool("rod","rod")), tool("burin","burin")
-- A society brazier in the room is used instead of your own (DRRoom.room_objs).
local own=true
local room_objects=string.lower(tostring((dr.field("room") or {}).objects or ""))
if string.find(room_objects,"enchanter's brazier",1,true) then brazier="enchanter's brazier"; own=false end
local bref=own and ("my "..brazier) or brazier
local cube=tostring(port.setting("crafting.cube_armor_piece","") or "")

local watches={
 {"enchant-focus",{{pattern="material struggles to accept the sigil scribing"}}},
 {"enchant-meditate",{{pattern="The traced sigil pattern blurs before your eyes"}}},
 {"enchant-imbue",{{pattern="Once finished you sense an imbue spell will be required to continue enchanting"}}},
 {"enchant-push",{{pattern="You notice many of the scribed sigils are slowly merging back"}}},
 {"enchant-sigil",{{pattern="You need another ([\\w ]*)(primary|secondary) sigil to continue the enchanting process"}}},
 {"enchant-complete",{{pattern="With the enchanting process completed, you believe it is safe to collect your things once more\\."},{pattern="With the enchantment complete"},{pattern="With enchanting complete"},{pattern="^You collect the \\w+ and place it at your feet"}}},
 {"imbue-failed",{{pattern="The streams collide, rending the space before you and disrupting the enchantment"}}},
 {"imbue-backlash",{{pattern="Suddenly the streams slip through your grasp and cascade violently against each other"}}},
}
for _,w in ipairs(watches) do dr.watch.add(w[1],w[2]) end
local function clear_watches() for _,w in ipairs(watches) do pcall(dr.watch.remove,w[1]) end end
do
  local watch_names={}
  for _,w in ipairs(watches) do watch_names[#watch_names+1]=w[1] end
  crafting.register_graceful_restore({
    belt=belt,
    watches=watch_names,
    cleanup=function()
      if item~="fount" and crafting.get_crafting_item(fount,belt,true) then crafting.stow_crafting_item(fount,belt) end
      port.cleanup(nil)
    end,
    resume_hint="the "..item.." may remain on the brazier; recover with: enchant resume "..item,
  })
end

-- Lich hand helpers: tools come from the belt; the burin is checked in
-- the LEFT hand before it is stowed (DRC.left_hand.include?).
local function get_tool(name) crafting.get_crafting_item(name,belt) end
local function stow(name) if name and name~="" then crafting.stow_crafting_item(name,belt) end end
local function left_has(name)
  return string.find(string.lower(tostring(crafting.left_hand() or "")),string.lower(name),1,true)~=nil
end
local function stow_both() stow(crafting.right_hand()); stow(crafting.left_hand()) end

local function cleanup()
  stow_both()
  if item~="fount" and crafting.get_crafting_item(fount,belt,true) then stow(fount) end
  if crafting.get_crafting_item(item,nil,true) then stow(item); crafting.get_crafting_item(item,nil,true) end
end

local function imbue()
  if not left_has(wand) then get_tool(wand) end
  while true do
    local r=support.command("wave "..wand.." at "..item.." on "..bref,{"^Roundtime","^You need another .* sigil to continue the enchanting process","The streams collide, rending the space before you and disrupting the enchantment"})
    if r.reason~="match" then error("enchant: no answer to waving the "..wand,0) end
    if r.pattern_index~=3 then break end
    port.message("Enchant: Imbue wand failed. Retrying.")
  end
  if left_has(wand) then stow(wand) end
  dr.watch.reset("enchant-imbue")
end

local function trace(sigil)
  local got=support.command("get my "..sigil.." sigil",{"^You get","^You pick up","^You are already holding","^What were","^I could not"})
  if not(got.reason=="match" and got.pattern_index<=3) then error("enchant: Failed to get "..sigil.." sigil",0) end
  support.command("study my "..sigil.." sigil",{"^You study the sigil-scroll and commit the design to memory"}); dr.items.waitrt()
  support.command("trace "..item.." on "..bref,{"^Recalling the intricacies of the sigil, you trace its form"})
end

local function finish()
  port.message("Enchant: Enchanting complete!")
  stow_both(); cleanup()
  if stamp then
    get_tool("stamp")
    support.command("mark my "..item.." with my stamp",{"carefully hammer the stamp","You cannot figure out how to do that","too badly damaged","You lazily wave the stamp over the freshly enchanted"})
    stow("stamp")
  end
  clear_watches()
  return {ok=true,status="complete",noun=item}
end

-- Lich scribe: flags first, in this order, else scribe.
local function scribe()
  while true do
    local sig=port.watch("enchant-sigil")
    if sig then
      local kind=string.lower(tostring((sig.captures or {})[2] or "")); local compact=""
      for index=1,#kind do local char=string.sub(kind,index,index); if char~=" " then compact=compact..char end end
      if compact=="" then compact="congruence" end
      dr.watch.reset("enchant-sigil"); stow(burin); trace(compact); get_tool(burin)
    elseif port.watch("enchant-focus") then dr.watch.reset("enchant-focus"); support.command("focus "..item.." on "..bref,{"Once finished you sense an imbue spell will be required","^Roundtime","^You need another .* sigil"}); dr.items.waitrt()
    elseif port.watch("enchant-meditate") then dr.watch.reset("enchant-meditate"); support.command("meditate fount on "..bref,{"^Roundtime","^You need another .* sigil"}); dr.items.waitrt()
    elseif port.watch("enchant-push") then
      dr.watch.reset("enchant-push"); if left_has("burin") then stow(burin) end; get_tool(loop)
      support.command("push "..item.." on "..bref.." with my "..loop,{"^Roundtime","^You need another .* sigil"}); dr.items.waitrt()
      stow(loop); get_tool(burin)
    elseif port.watch("enchant-imbue") then dr.watch.reset("enchant-imbue"); if left_has("burin") then stow(burin) end; imbue(); get_tool(burin)
    elseif port.watch("imbue-backlash") then
      port.message("Enchant: Imbue backlash occurred! Cleaning up and heading to safe room.")
      stow_both(); cleanup(); clear_watches()
      dr.activities.run("safe-room",{argv={"force"}})
      return {ok=false,status="backlash"}
    elseif port.watch("enchant-complete") then return finish()
    else support.command("scribe "..item.." on "..bref.." with my "..burin,{"^Roundtime","^You need another .* sigil to continue the enchanting process"}); dr.items.waitrt() end
  end
end

local function wave_fount()
  if item=="fount" then return end
  if not crafting.get_crafting_item(fount,belt,true) then cleanup(); clear_watches(); error("enchant: "..fount.." not found in inventory. Cannot proceed.",0) end
  local r=support.command("wave my "..fount.." at "..item.." on "..bref,{"^You slowly wave","The fragile mana fount is not required"})
  if r.reason=="match" and r.pattern_index==2 then stow(fount) end
end

-- Lich clean_brazier / empty_brazier.
local function clean_brazier()
  -- "<name> is actively working on that!": another player's work is on this
  -- brazier (Tirax 2026-12-02, Calahaan). Nothing on it is ours to take, and
  -- enchant has no other room: a hard stop that names them.
  local cleaned=support.command("clean "..bref,{"You prepare to clean off the brazier","There is nothing","The brazier is not currently lit","^(.+) is actively working on that"})
  if cleaned.reason=="match" and cleaned.pattern_index==4 then
    stow_both(); clear_watches()
    error("enchant: "..tostring(cleaned.captures and cleaned.captures[2] or "someone").." is working at the "..brazier.."; it is not ours to clean",0)
  end
  if cleaned.reason=="match" and cleaned.pattern_index==1 then
    support.command("clean "..bref,{"a massive ball of flame jets forward and singes everything nearby"})
  elseif cleaned.reason=="match" and cleaned.pattern_index==3 then stow(crafting.left_hand()) end
end
local function empty_brazier()
  stow(crafting.left_hand())
  local looked=support.command("look on "..bref,{"On the (?:\\w+ )?brazier you see (.*)\\.","There is nothing"})
  if not(looked.reason=="match" and looked.pattern_index==1) then return end
  local text=tostring(looked.captures and looked.captures[2] or "")
  -- Lich: split on " and ", each item's last word is its noun.
  local items={}
  while true do
    local s,e=string.find(text," and ",1,true)
    if not s then items[#items+1]=text; break end
    items[#items+1]=string.sub(text,1,s-1); text=string.sub(text,e+1)
  end
  for _,entry in ipairs(items) do
    local noun=entry
    for word_start=#entry,1,-1 do if string.sub(entry,word_start,word_start)==" " then noun=string.sub(entry,word_start+1); break end end
    local got=support.command("get my "..noun.." from "..bref,{"^You get","^You pick up","^What were","^I could not"})
    if got.reason=="match" and got.pattern_index<=2 then stow(noun) else port.message("Enchant: Failed to get "..noun.." from "..brazier..".") end
  end
end

local function get_base()
  local got=support.command("get my "..base.." from my "..crafting.bag(),{"You get","That is far too dangerous"})
  if got.reason=="match" and got.pattern_index==2 then
    clean_brazier(); empty_brazier()
    local again=support.command("get my "..base.." from my "..crafting.bag(),{"^You get","^What were","^I could not"})
    if not(again.reason=="match" and again.pattern_index==1) then error("enchant: Failed to get "..base.." from "..crafting.bag(),0) end
  elseif got.reason~="match" then error("enchant: failed to get base item "..base,0) end
end

local function study_recipe()
  local master=tostring(port.setting("crafting.master_crafting_book","") or "")
  if master~="" then crafting.find_recipe(chapter,recipe,master,"artificing") else crafting.get_crafting_item("artificing book",belt); crafting.find_recipe(chapter,recipe); crafting.stow_crafting_item("book",belt) end
  if own then get_tool(brazier) end
  get_base()
end

-- Lich place_item_on_brazier: two tries; "already enchanted" bins the
-- totem and starts the recipe over; "must first clean" cleans and places.
local function place_item()
  for _=1,2 do
    local placed=support.command("put my "..base.." on "..bref,{"^The totem is already enchanted","^You glance down","^You must first clean","With a flick","^You put"})
    if placed.reason=="match" and (placed.pattern_index==4 or placed.pattern_index==5) then dr.items.waitrt(); return true end
    if placed.reason=="match" and placed.pattern_index==1 then
      port.message("Enchant: Totem already enchanted, disposing and retrying.")
      dr.items.dispose_trash("totem"); study_recipe(); return place_item()
    end
    if placed.reason=="match" and placed.pattern_index==3 then
      clean_brazier(); empty_brazier()
      local again=support.command("get my "..base.." from my "..crafting.bag(),{"^You get","^What were","^I could not"})
      if not(again.reason=="match" and again.pattern_index==1) then error("enchant: Failed to get "..base.." from "..crafting.bag().." after cleaning.",0) end
      for _=1,2 do
        local inner=support.command("put my "..base.." on "..bref,{"^You glance down","With a flick","^You put"})
        if inner.reason=="match" and inner.pattern_index>=2 then dr.items.waitrt(); return true end
      end
      return false
    end
  end
  return false
end

support.empty_hands(); dr.buffs.run_for("enchant")
if resume then
  if own then get_tool(brazier) end
  local r=support.command("analyze "..item.." on "..bref,{"scribing additional sigils onto the fount\\.","ready for additional scribing\\.","free of problems that would impede further sigil scribing\\.","You do not see anything that would prevent scribing additional sigils","application of an imbue spell to advance the enchanting process\\."})
  if r.reason~="match" then clear_watches(); return {ok=false,status="unexpected-analyze"} end
  if r.pattern_index<=4 then get_tool(burin); return scribe() end
  local look=support.command("look on "..bref,{"On the.*brazier you see.*and a.*","There is nothing"})
  if look.reason=="match" and look.pattern_index==2 then wave_fount() end
  imbue(); get_tool(burin); return scribe()
end

-- handle_new_enchant (enchant.lic).
study_recipe()
if not place_item() then clear_watches(); return {ok=false,status="place-failed"} end
if item=="small sphere" then item="fount" end
wave_fount()
if cube~="" then support.command("touch my "..cube,{"^Warm vapor swirls","^A thin cloud of vapor","^Touch what"}) end
imbue()
get_tool(burin)
return scribe()
