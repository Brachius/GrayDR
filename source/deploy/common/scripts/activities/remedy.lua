-- remedy: port of remedy.lic (Lich 5). Rewritten 2026-10-09 after the
-- first live remedies work orders (Jang): the hand choreography is Lich's,
-- step for step. The mortar is lowered to the ground while the herb goes
-- in, picked back up (RIGHT hand), then the pestle (LEFT hand); every
-- ingredient the game asks for stows the LEFT hand, adds, stows the LEFT
-- hand and takes the pestle back; the finished product ends in the LEFT
-- hand for the work order to bundle.
--
-- Deliberate deviations (Brachius 2026-10-09): nothing is bought here (work
-- orders top up water, alcohol and the catalyst); water/alcohol containers
-- that make their own liquid (Lich's rub/refill) are not ported, plain
-- stacks only; "red flower"/"blue flower" are the shop's "dried flower"/
-- "crushed flower" outright (herbs only come from the shop).
local context = ... or {}
local port=assert(loadfile(dr.paths.scripts.."/activities/crafting-port-data.lua","t"))()
local support,crafting=dr.activity_support,dr.crafting
local a=support.argv(context)
if #a==0 and type(script_args)=="table" then a=script_args end
local continuing=string.lower(tostring(a[1] or ""))=="continue"
local chapter,recipe,herb1,herb2,catalyst,container,noun
if continuing then herb2,catalyst,container,noun=tostring(a[2] or ""),tostring(a[3] or ""),tostring(a[4] or ""),tostring(a[5] or "")
else chapter=tonumber(a[2]); recipe=tostring(a[3] or ""); herb1=tostring(a[4] or ""); herb2=tostring(a[5] or ""); catalyst=tostring(a[6] or ""); container=tostring(a[7] or ""); noun=tostring(a[8] or "") end
if noun=="" or container=="" or (not continuing and (string.lower(tostring(a[1] or ""))~="remedies" or not chapter or recipe=="" or herb1=="")) then error("remedy: use remedies <chapter> <recipe> <herb1> <herb2|na> <catalyst> <container> <noun>, or continue <herb2> <catalyst> <container> <noun>",0) end

local belt=crafting.belt()
local stamp=port.setting("crafting.mark_crafted_goods",false)==true
local tools=crafting.tools("remedies")
local function tool(fragment,default) if type(tools)=="table" then for _,v in ipairs(tools) do if string.find(string.lower(tostring(v)),fragment,1,true) then return tostring(v) end end end return default end
-- resolve_container: a cauldron answers a recipe that asks for a bowl.
if string.find(string.lower(container),"bowl",1,true) then container=tool("cauldron",tool("bowl",container)) else container=tool(string.lower(container),container) end
local mortar=string.find(string.lower(container),"mortar",1,true)~=nil
-- Lich @pestle/@verb: a mortar is crushed with the pestle, anything else
-- is mixed with the mixing stick.
local stirrer=mortar and tool("pestle","pestle") or tool("mixing","mixing stick")
local verb=mortar and "crush" or "mix"
local herb_container=tostring(port.setting("crafting.herb_container","") or "")
local cube=tostring(port.setting("crafting.cube_armor_piece","") or "")
local water=tostring(port.setting("crafting.water_container","") or ""); local water_verb="pour"; if water=="" then water="water"; water_verb="put" end
local alcohol=tostring(port.setting("crafting.alcohol_container","") or ""); local alcohol_verb="pour"; if alcohol=="" then alcohol="alcohol"; alcohol_verb="put" end

local watches={
 {"remedy-water",{{pattern="You need another splash of water"}}}, {"remedy-alcohol",{{pattern="You need another splash of alcohol"}}},
 {"remedy-catalyst",{{pattern="You need another catalyst material"}}}, {"remedy-herb",{{pattern="You need another prepared herb"}}},
 {"remedy-turn",{{pattern="Clumps of material stick to the sides"},{pattern="Once finished you notice clumps of material"}}},
 {"remedy-smell",{{pattern="begins to transition colors"},{pattern="you should smell the mixture"},{pattern="smell the mixture"}}},
 {"remedy-sieve",{{pattern="Upon completion you see some particulate clouding up the mixture\\."},{pattern="with a sieve"}}},
}
for _,w in ipairs(watches) do dr.watch.add(w[1],w[2]) end
do
  local watch_names={}
  for _,w in ipairs(watches) do watch_names[#watch_names+1]=w[1] end
  crafting.register_graceful_restore({
    belt=belt,
    watches=watch_names,
    cleanup=function() port.cleanup("remedy") end,
    resume_hint="the mixture survives in its container; resume with: remedy continue "
      ..tostring(herb2).." "..tostring(catalyst).." "..tostring(container).." "..tostring(noun),
  })
end

-- Lich stow_item: herbs go to the herb container when one is set, all
-- else to the crafting bag (belt tools tie back).
local function stow_item(name)
  if name==nil or name=="" then return end
  if (name==herb1 or name==herb2) and herb_container~="" then
    support.command("put my "..name.." in my "..herb_container,{"^You put","^What were","^I could not"})
  else crafting.stow_crafting_item(name,belt) end
end
local function stow_left() stow_item(crafting.left_hand()) end
local function stow_right() stow_item(crafting.right_hand()) end
-- Lich get_item for the belt tools and the mortar at the feet: untie from
-- the belt, else "get my <name>" (the ground answers that too).
local function get_tool(name) crafting.get_crafting_item(name,belt) end
-- Lich get_item for herbs and liquids: herbs from the herb container when
-- set, liquids from the crafting bag, else a bare "get my <name>".
local function get_item(name)
  if name=="" or string.lower(name)=="na" or string.lower(name)=="none" then return false end
  local from=(string.find(name,"water",1,true) or string.find(name,"alcohol",1,true)) and crafting.bag() or herb_container
  local cmd="get my "..name..(from~="" and (" from my "..from) or "")
  local r=support.command(cmd,{"^You get","^You pick up","^You are already holding","^What were","^I could not","need a free hand"})
  if r.reason=="match" and r.pattern_index==6 then error("remedy: no free hand to get "..name,0) end
  return r.reason=="match" and r.pattern_index<=3
end
local function count_pieces(what)
  local c=support.command("count "..what,{"^You count out (\\d+)"})
  return c.reason=="match" and tonumber(c.captures and c.captures[2]) or 0
end

local function finish()
  dr.items.waitrt(); stow_left()
  support.command("get my "..noun.." from my "..container,{"^You get","^What were","^I could not"})
  stow_right()
  if stamp then
    crafting.get_crafting_item("stamp",belt)
    support.command("mark my "..noun.." with my stamp",{"carefully hammer the stamp","You cannot figure out how to do that","too badly damaged","score the surface with the stamp"})
    crafting.stow_crafting_item("stamp",belt)
  end
  for _,w in ipairs(watches) do pcall(dr.watch.remove,w[1]) end
  port.cleanup("remedy"); return {ok=true,status="complete",noun=noun}
end

-- Lich add_water/add_alcohol/add_catalyst/add_herb/sieve: stow the LEFT
-- hand, do the thing, stow the LEFT hand, take the pestle back.
local function with_free_left(action)
  dr.items.waitrt(); stow_left(); action(); dr.items.waitrt(); stow_left(); get_tool(stirrer)
end
local function add_liquid(name,liquid_verb,plain)
  get_item(name)
  local r=support.command(liquid_verb.." "..name.." in my "..container,{"Roundtime","You toss","You cannot find a way to add that as an ingredient"})
  if r.reason=="match" and r.pattern_index==3 then
    stow_left(); get_item(plain)
    support.command("put my "..plain.." in my "..container,{"^You put","Roundtime","^You cannot"})
  end
end

local function craft_command(first)
  if mortar then return verb.." my "..(first and herb1 or noun).." with my "..stirrer end
  return verb.." my "..container.." with my "..stirrer
end
local function work(command)
  while true do
    dr.items.waitrt(); crafting.magic_routine()
    if port.watch("remedy-water") then dr.watch.reset("remedy-water"); with_free_left(function() add_liquid(water,water_verb,"water") end)
    elseif port.watch("remedy-alcohol") then dr.watch.reset("remedy-alcohol"); with_free_left(function() add_liquid(alcohol,alcohol_verb,"alcohol") end)
    elseif port.watch("remedy-catalyst") then dr.watch.reset("remedy-catalyst"); with_free_left(function()
      -- A missing catalyst is a loud stop (Alaint live 2026-10-09: the coal
      -- nugget's tenth use consumed it without a word; the failed get was
      -- ignored and the put then waited 15 s for nothing).
      if not get_item(catalyst) then error("remedy: missing "..catalyst.." (the catalyst is used up; buy one, then: remedy continue "..tostring(herb2).." "..tostring(catalyst).." "..tostring(container).." "..tostring(noun)..")",0) end
      support.command("put my "..catalyst.." in my "..container,{"Roundtime","You vigorously"}) end)
    elseif port.watch("remedy-herb") then dr.watch.reset("remedy-herb"); with_free_left(function() if not get_item(herb2) then error("remedy: missing second herb",0) end; support.command("put my "..herb2.." in my "..container,{"Roundtime","You vigorously"}) end)
    elseif port.watch("remedy-sieve") then dr.watch.reset("remedy-sieve"); with_free_left(function() get_tool("sieve"); support.command("push my "..noun.." with my sieve",{"Roundtime"}) end)
    elseif port.watch("remedy-turn") then dr.watch.reset("remedy-turn"); support.command("turn my "..container,{"Roundtime"}); dr.items.waitrt()
    elseif port.watch("remedy-smell") then dr.watch.reset("remedy-smell"); support.command("smell my "..noun,{"Roundtime"}); dr.items.waitrt()
    else
      local r=support.command(command,{"Applying the final touches","Interesting thought really\\.\\.\\. but no\\.","you just can't mix","Try as you might","Roundtime:"})
      if r.reason~="match" then error("remedy: unrecognized craft response",0) end
      if r.pattern_index<=4 then return finish() end
      dr.items.waitrt()
      command=craft_command(false)
    end
  end
end

dr.buffs.run_for("remedy")
if continuing then get_tool(stirrer); return work("analyze my "..noun) end

-- create_item (remedy.lic 170-258).
crafting.magic_routine(); port.stow_hands(belt)
local master=tostring(port.setting("crafting.master_crafting_book","") or "")
if master~="" then crafting.find_recipe(chapter,recipe,master,"remedies") else crafting.get_crafting_item("remedies book",belt); crafting.find_recipe(chapter,recipe); crafting.stow_crafting_item("book",belt) end
if cube~="" then support.command("touch my "..cube,{"^Warm vapor swirls","^A thin cloud","^Touch what"}) end
-- remedy.lic 193-196: which name THIS stack answers to. A freshly bought
-- stack is "red flower"; one that has been counted off or combined is
-- "dried flower" (Alaint live 2026-10-09, both seen in one order). Same
-- for "blue flower" / "crushed flower". One tap per remedy.
local function tapped(name)
  local r=support.command("tap my "..name,{"^You tap","^I could not find|^What were you"})
  return r.reason=="match" and r.pattern_index==1
end
if string.find("red flower",herb1,1,true) then
  if not tapped("red flower") then herb1="dried flower" end
elseif string.find("blue flower",herb1,1,true) then
  if not tapped("blue flower") then herb1="crushed flower" end
end
get_tool(container)
dr.equipment.lower_item(container)
-- One stack of at least 25 of the herb in hand: count, combine the stacks
-- (a lone stack answers "must be holding both" and that is enough).
local count=0
while count<25 do
  if not get_item(herb1) then error("remedy: missing "..herb1,0) end
  local pieces=count_pieces("my "..herb1)
  if pieces==0 then error("remedy: could not count the "..herb1,0) end
  count=count+pieces
  local comb=support.command("combine my "..herb1,{"You combine","too large to add","You must be holding both"})
  if comb.reason=="match" and comb.pattern_index==2 then
    local f_stack=count_pieces("my first "..herb1)
    local s_stack=count_pieces("my second "..herb1)
    if f_stack==75 then support.command("stow my second "..herb1,{"^You put","^What were"})
    elseif s_stack==75 then support.command("stow my first "..herb1,{"^You put","^What were"}) end
  end
end
local put=support.command("put "..herb1.." in my "..container,{"You put","already has something","can only hold","You realize the","You vigorously rub"})
if put.reason=="match" and (put.pattern_index==2 or put.pattern_index==4) then
  support.command("tilt my "..container,{"You grab"})
  support.command("tilt my "..container,{"You grab","Roundtime"})
  support.command("put "..herb1.." in my "..container,{"You put","can only hold"})
end
stow_item(herb1)
get_tool(container)   -- back up off the ground (RIGHT hand)
get_tool(stirrer)     -- LEFT hand
return work(craft_command(true))
