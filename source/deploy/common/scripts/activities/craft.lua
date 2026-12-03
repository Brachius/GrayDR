local port=assert(loadfile(dr.paths.scripts.."/activities/crafting-port-data.lua","t"))()
local support,crafting=dr.activity_support,dr.crafting
local a=type(script_args)=="table" and script_args or {}
local discipline=string.lower(tostring(a[1] or "")); local debug=a[2]=="debug"
local skills={forging="Forging",outfitting="Outfitting",engineering="Engineering",alchemy="Alchemy",enchanting="Enchanting"}
if not skills[discipline] then error("craft: use forging|outfitting|engineering|alchemy|enchanting [debug]",0) end
-- storage_containers are no longer opened here (Brachius 2026-09-20: scripts never open containers to recover; a closed container is a hard stop so the closer gets found).
local max=tonumber(port.setting("crafting.craft_max_mindstate",31)) or 31
local mind=support.mindstate(skills[discipline]); if mind>max then return {ok=true,status="mindstate",skill=skills[discipline]} end
local rank=tonumber(support.skill(skills[discipline]).rank) or 0
local belt=crafting.belt()
crafting.register_graceful_restore({ belt = belt })
local rooms=port.setting("crafting.training_rooms",{}); local training=tonumber(port.setting("safe_room",0)) or 0
if type(rooms)=="table" and #rooms>0 then training=tonumber(rooms[math.random(#rooms)]) or training end
local function tier(list) for _,e in ipairs(list) do if rank<=e[1] then return e end end return list[#list] end
-- Short of money is a hard stop inside ensure_copper_on_hand (Brachius 2026-10-06).
local function ensure_money(amount) return crafting.ensure_copper_on_hand(amount) end
local function walk() if training>0 then support.walk(training,"craft training room") end end
local function run(name,args) if debug then port.message("Craft: running "..name.." for "..tostring(args[2] or args[1])) end; return dr.activities.run(name,{argv=args}) end
local outfitting={
 {25,"knitting",5,"socks","socks",0},{50,"knitting",5,"mittens","mittens",0},{100,"knitting",5,"hat","hat",0},{175,"knitting",5,"gloves","gloves",0},{300,"knitting",5,"hose","hose",0},{425,"knitting",5,"cloak","cloak",0},{550,"knitting",5,"blanket","blanket",0},
 {700,"sewing",3,"small cloth rucksack","rucksack",7},{850,"sewing",3,"cloth rucksack","rucksack",8},{1175,"sewing",3,"cloth mining belt","belt",10},{1400,"sewing",3,"cloth survival belt","belt",10},{99999,"sewing",3,"cloth artisan's belt","belt",10},
}
local engineering={{25,7,"wood band","band"},{50,7,"wood bracelet","bracelet"},{100,7,"wood cloak pin","cloak pin"},{175,7,"wood amulet","amulet"},{300,7,"wood brooch","brooch"},{425,7,"wood armband","armband"},{600,7,"wood choker","choker"},{700,7,"articulated wood necklace","necklace"},{850,7,"wood crown","crown"},{1175,7,"wood comb","comb"},{1400,7,"wood haircomb","haircomb"},{99999,6,"ornate wood burin","burin"}}
local forging={{25,"shallow metal cup"},{50,"short metal mug"},{100,"metal back scratcher"},{175,"metal ankle band"},{300,"metal lockpick ring"},{425,"metal armband"},{550,"metal clippers"},{700,"squat knitting needles"},{850,"serrated hide scraper"},{1175,"serrated scissors"},{1400,"thin sewing needles"},{99999,"trapezoidal wire sieve"}}
local alchemy={{25,"blister cream",2000,nil,{}},{50,"moisturizing ointment",2000,nil,{}},{100,"chest salve",2000,"na",{}},{175,"neck potion",2000,"na",{}},{300,"limb salve",2000,"na",{}},{425,"chest unguent",4000,"na",{}},{550,"neck tonic",4000,"na",{}},{700,"eye tonic",4000,"na",{}},{850,"body elixir",4000,"na",{}},{1175,"general elixir",4000,nil,{["belradi moss"]=25}},{1400,"refreshment elixir",4000,nil,{["blue flower"]=25,["belradi moss"]=5}},{99999,"vigor poultices",4000,nil,{["dioica sap"]=5}}}
local enchanting={{25,"radiant trinket",2000,"totem"},{50,"flash trinket",2000,"totem"},{100,"wind trinket",2000,"totem"},{175,"earth trinket",2000,"totem"},{300,"basic holy ritual focus",2000,"totem"},{425,"strange arrow runestone",4000,"runestone"},{550,"gauge flow runestone",4000,"runestone"},{700,"dispel runestone",4000,"runestone"},{850,"lay ward runestone",4000,"runestone"},{1175,"frost focus",4000,"totem"},{99999,"electric focus",4000,"totem"}}
local overrides=port.setting("crafting.craft_overrides",port.setting("craft_overrides",{}))
local override_key={outfitting="Outfitting",engineering="Engineering",forging="Forging",alchemy="Alchemy",enchanting="Enchanting"}
local override=type(overrides)=="table" and (overrides[override_key[discipline]] or overrides[discipline]) or nil
if discipline=="outfitting" then
  local e=tier(outfitting); if type(override)=="table" then e={99999,tostring(override.type or e[2]),tonumber(override.chapter) or e[3],tostring(override.item or override.name or e[4]),tostring(override.noun or override.item or e[5]),tonumber(override.volumes) or e[6]} end
  if e[2]=="sew" then e[2]="sewing" elseif e[2]=="knit" then e[2]="knitting" end
  local mode=e[2]; local stock=mode=="knitting" and "yarn" or "burlap"
  if mode=="knitting" then
    local got=support.command("get my yarn",{"You get","You are already","What were you"}); if got.reason=="match" and got.pattern_index==3 then local info=crafting.town_info("tailoring"); if not ensure_money(3000) then return {ok=false,status="funds"} end; crafting.order_item(info["stock-room"],13) end
  else
    local info=crafting.town_info("tailoring"); if not crafting.get_crafting_item("thread",belt,true) then if not ensure_money(1000) then return {ok=false,status="funds"} end; crafting.order_item(info["stock-room"],6); crafting.stow_crafting_item("thread",belt) end
    if not crafting.get_crafting_item("burlap cloth",belt,true) then if not ensure_money(3000) then return {ok=false,status="funds"} end; crafting.order_item(info["stock-room"],1); crafting.stow_crafting_item("burlap cloth",belt) end
  end
  walk(); local r=run("sew",{"trash",mode,tostring(e[3]),e[4],stock,e[5]}); crafting.stow_crafting_item(mode=="knitting" and "yarn" or "thread",belt); return r
elseif discipline=="engineering" then
  local e=tier(engineering); if type(override)=="table" then e={99999,tonumber(override.chapter) or e[2],tostring(override.item or override.name or e[3]),tostring(override.noun or override.item or e[4])} end
  local info=crafting.town_info("shaping"); if not crafting.get_crafting_item("maple lumber",belt,true) then if not ensure_money(1000) then return {ok=false,status="funds"} end; crafting.order_item(info["stock-room"],10); crafting.stow_crafting_item("lumber",belt) end
  crafting.find_shaping_room(training>0 and training or nil); local r=run("shape",{"trash",tostring(e[2]),e[3],"maple",e[4]}); if crafting.get_crafting_item("lumber",nil,true) then dr.items.dispose_trash("lumber") end; return r
elseif discipline=="forging" then local e=tier(forging); if type(override)=="table" then e={99999,tostring(override.item or override.name or e[2])} end; return run("smith",{"bronze",e[2],"buy"})
elseif discipline=="alchemy" then
  local e=tier(alchemy); local page=dr.game_data.find_recipes({types={"remedies"},name_contains=e[2],limit=100}); local recipe=(page and page.recipes or {})[1]; if not recipe then return {ok=false,status="recipe-missing",recipe=e[2]} end
  if not ensure_money(e[3]) then return {ok=false,status="funds"} end
  local info=crafting.town_info("remedies")
  local function acquire(herb,stock,qty)
    if not herb or herb=="" or herb=="na" or herb=="none" then return true end
    if crafting.get_crafting_item(herb,belt,true) then crafting.stow_crafting_item(herb,belt); return true end
    if stock then crafting.order_item(info["stock-room"],stock); crafting.stow_crafting_item(herb,belt); return true end
    local result=run("alchemy",{herb,"forage",tostring(qty or 25)}); if type(result)=="table" and result.ok==false then return false end
    run("alchemy",{herb,"prepare"}); return true
  end
  if not acquire(recipe.herb1,recipe.herb1_stock,e[5][recipe.herb1]) or not acquire(e[4] or recipe.herb2,recipe.herb2_stock,e[5][e[4] or recipe.herb2]) then return {ok=false,status="ingredients"} end
  local catalyst=tostring(info.catalyst or "coal nugget")
  if not crafting.get_crafting_item(catalyst,belt,true) then crafting.order_item(info["catalyst-room"],info.catalyst_number); crafting.stow_crafting_item(catalyst,belt) else crafting.stow_crafting_item(catalyst,belt) end
  walk(); local r=run("remedy",{"remedies",tostring(recipe.chapter),recipe.name,tostring(recipe.herb1 or ""),tostring(e[4] or recipe.herb2 or "na"),catalyst,tostring(recipe.container or "mortar"),recipe.noun}); if not(type(r)=="table" and r.ok==false) then dr.items.dispose_trash(recipe.noun) end; return r
else
  local e=tier(enchanting); local page=dr.game_data.find_recipes({types={"artificing"},name_contains=e[2],limit=100}); local recipe=(page and page.recipes or {})[1]; if not recipe then return {ok=false,status="recipe-missing",recipe=e[2]} end
  if not ensure_money(e[3]) then return {ok=false,status="funds"} end
  local info=crafting.town_info("artificing"); local base=e[4]
  for index=1,4 do local sigil=recipe["enchant_stock"..index.."_name"]; local stock=recipe["enchant_stock"..index]; if sigil and sigil~="" and not crafting.get_crafting_item(sigil.." sigil-scroll",belt,true) then if not stock then return {ok=false,status="missing-sigil",sigil=sigil} end; crafting.order_item(info["stock-room"],stock); crafting.stow_crafting_item("sigil-scroll",belt) else if sigil and sigil~="" then crafting.stow_crafting_item("sigil-scroll",belt) end end end
  if not crafting.get_crafting_item(base,belt,true) then if base=="runestone" then crafting.buy_item(info["stock-room"],recipe.noun) else crafting.order_item(info["stock-room"],recipe.item) end; crafting.stow_crafting_item(base,belt) end
  local tapped=support.command("tap my fount",{"^You tap","^I could not","^What were"}); if tapped.reason=="match" and tapped.pattern_index>1 then crafting.order_item(info["tool-room"],info.fount); crafting.stow_crafting_item("fount",belt) end
  local room=tonumber(port.setting("crafting.enchanting_room",0)) or 0; if room>0 then support.walk(room,"enchanting room") elseif training>0 then support.walk(training,"craft training room") end
  local r=run("enchant",{tostring(recipe.chapter),recipe.name,recipe.noun}); if type(r)=="table" and r.ok==true then dr.items.dispose_trash(base) end; return r
end
