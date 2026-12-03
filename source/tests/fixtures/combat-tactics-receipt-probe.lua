dr.roundtime = function() return 1 end
dr.wait_roundtime = function() end

local queued = true
local state = {
  loaded = true,
  aiming_trainables = {},
}
function state:update_room_npcs() end
function state:target_reference() return "#101" end
function state:next_aim_action()
  if not queued then return nil end
  queued = false
  return "bob; weave; circle"
end

local attack = dr.combat_processes.new_attack()
attack.firing_timer = os.time() + 30
attack.aimed_reference = "#101"

attack:attack_aimed(nil, state)
dr.log("combat-tactics-receipt-probe: ok")
