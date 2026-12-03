local port=assert(loadfile(dr.paths.scripts.."/activities/crafting-port-data.lua","t"))()
local ingredients=assert(loadfile(dr.paths.scripts.."/activities/alchemy-data.lua","t"))()
local support,crafting=dr.activity_support,dr.crafting
local a=type(script_args)=="table" and script_args or {}
local target=tostring(a[1] or "")
if target=="" then error("alchemy: use <ingredient> [forage] [prepare] [quantity], or <ingredient> craft",0) end
local forage,prepare,craft_only=false,false,false; local quantity=nil
for i=2,#a do local v=string.lower(tostring(a[i])); if v=="forage" then forage=true elseif v=="prepare" then prepare=true elseif v=="craft" then craft_only=true else quantity=tonumber(v) or quantity end end
if craft_only and (forage or prepare) then error("alchemy: craft cannot be combined with forage or prepare",0) end
local ingredient
for _,v in ipairs(ingredients) do if string.find(string.lower(v[1]),string.lower(target),1,true) then ingredient=v; break end end
if not ingredient then return {ok=false,status="unknown-ingredient",ingredient=target} end
if craft_only then return {ok=true,status="craft-only",ingredient=ingredient[1]} end
local raw,output=ingredient[1],ingredient[2]
local storage=tostring(port.setting("alchemy.herb_storage",port.setting("crafting.herb_container","")) or "")
local herb_container=tostring(port.setting("crafting.herb_container",storage) or storage)
local desired=quantity or tonumber(port.setting("alchemy.herb_quantity",6)) or 6
local ord={"first","second","third","fourth","fifth","sixth","seventh","eighth","ninth","tenth","eleventh","twelfth","thirteenth","fourteenth","fifteenth","sixteenth","seventeenth","eighteenth","nineteenth","twentieth"}
local function count(name,container)
  local total=0
  for _,o in ipairs(ord) do
    local r=support.command("count my "..o.." "..name.." in my "..container,{"^I could not find","You count out (\\d+) pieces","There is only one","You can't count that"})
    if r.reason~="match" or r.pattern_index==1 then break end
    if r.pattern_index==2 then total=total+(tonumber(r.captures and r.captures[2]) or 0) else total=total+1 end
    dr.items.waitrt()
  end
  return total
end
if forage then
  local rank=tonumber(support.skill("Outdoorsmanship").rank) or 0
  if rank<ingredient[3] then return {ok=false,status="insufficient-ranks",required=ingredient[3]} end
  local room=tonumber(port.setting("alchemy.forage_override_room",0)) or 0
  if room==0 then local town=tostring(port.setting("alchemy.forage_override_town",crafting.town()) or crafting.town()); room=tonumber(ingredient[4][town]) or 0 end
  if room==0 then return {ok=false,status="no-forage-room",ingredient=raw} end
  port.stow_hands(nil); support.walk(room,"alchemy forage room")
  local need=desired-count(raw,storage)
  local style=tostring(port.setting("alchemy.forage_type","") or "")
  while need>=0 do
    local r=support.command("forage "..raw..(style~="" and (" "..style) or ""),{"^You manage to find","^You forage around and manage to find","^Roundtime","too cluttered","no matter how hard you try","must have an empty hand"})
    if r.reason~="match" or r.pattern_index==5 then break end
    if r.pattern_index==4 then support.command("kick pile") elseif r.pattern_index==6 then support.command("stow right") end
    dr.items.waitrt()
    local held=crafting.right_hand() or crafting.left_hand()
    if held then need=need-6; crafting.stow_crafting_item(held,nil) end
  end
end
if prepare then
  port.stow_hands(nil)
  local prep_qty=quantity or tonumber(port.setting("alchemy.prep_quantity",desired)) or desired
  if count(output,herb_container)>=prep_qty then return {ok=true,status="already-prepared",ingredient=raw} end
  local info=crafting.town_info("remedies")
  local rooms=info and info["press-grinder-rooms"] or {}
  crafting.find_sorted_empty_room(rooms,info and info["idle-room"])
  local device=string.find(output,"dried",1,true) and "press" or "grinder"
  while count(output,herb_container)<prep_qty do
    local got=support.command("get my "..raw.." from my "..storage,{"^You get","^What were","^I could not"})
    if got.reason~="match" or got.pattern_index~=1 then break end
    support.command("put my "..raw.." in "..device,{"^You put","already contains"})
    support.command((device=="press" and "push press" or "turn grinder"),{"^Roundtime","You begin"}); dr.items.waitrt()
    support.command("get "..output.." from "..device,{"^You get","^You pick up"})
    crafting.stow_crafting_item(output,nil)
  end
end
return {ok=true,status="complete",ingredient=raw,output=output}
