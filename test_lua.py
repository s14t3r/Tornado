"""Run the Tornado controls under Lua 5.4 with a stubbed ViceLua host."""
from pathlib import Path
from lupa.lua54 import LuaRuntime

source = Path(__file__).with_name("main.lua").read_text(encoding="utf-8")
lua = LuaRuntime(unpack_returned_tuples=True)
lua.execute(r'''
now, store, events, calls, notes, hotkeys, hooks, frames = 0, {}, {}, {}, {}, {}, {}, {}
page_toggles, labels = {}, {}
-- Legacy values must have no effect after upgrading.
store.cloud_funnel, store.thunder = true, 95
forced_weather = 0
player_coords, camera_yaw, ground_height = {x=10,y=20,z=5}, 0, 2
ground_normal, ground_queries, keys = {x=0,y=0,z=1}, 0, {}
pad_state, slider_next, checkbox_next, focus_title, force_close = nil, nil, nil, nil, false
local function record(name, ...)
  calls[#calls+1] = {name=name, args={...}}
end
vh = {
  mod={name="Tornado"},
  store={get=function(k, d) if store[k] == nil then return d else return store[k] end end,
         set=function(k,v) store[k]=v end},
  ticks=function() return now end,
  pad=function() return pad_state end,
  key_down=function(k) return keys[k] end,
  notify=function(t) notes[#notes+1]=t end,
  log=function() end,
  joaat=function(t) return #t end,
  buffer=function() return {
    u32=function() return forced_weather end,
    f32=function() return ground_height end,
    vector=function() return ground_normal end,
  } end,
  has=function() return true end,
  on_unload=function(f) hooks["unload"]=f end,
  on=function(name,f) hooks[name]=f end,
  hotkey=function(key,f) hotkeys[key]=f end,
  on_frame=function(f) frames[#frames+1]=f end,
  emit=function(name,value) events[#events+1]={name=name,value=value}; return true end,
  draw={text=function() end},
  page=function()
    return {clear=function() end,
      toggle=function(_,label,value,callback)
        page_toggles[label]={value=value,callback=callback}
      end,
      choice=function() end,info=function() end}
  end,
  ui={
    focus=function(title) focus_title=title end,
    window=function(_,_,_,_,fn) fn(); return not force_close end,
    label=function(label) labels[#labels+1]=label end,
    checkbox=function(label,v)
      assert(label~="Cloud funnel")
      if checkbox_next and checkbox_next[label] ~= nil then
        local n=checkbox_next[label]; checkbox_next[label]=nil; return n
      end
      return v
    end,
    slider=function(label,v)
      assert(label~="Thunder volume")
      if slider_next and slider_next[label] then
        local n=slider_next[label]; slider_next[label]=nil; return n
      end
      return v
    end,
    list=function(_,_,v) return v end,
    button=function() return false end,
  },
}
vh.native=function(name, ...)
  record(name,...)
  if name=="PLAYER::PLAYER_PED_ID" then return {id=1} end
  if name=="ENTITY::GET_ENTITY_COORDS" then return player_coords end
  if name=="CAM::GET_GAMEPLAY_CAM_ROT" then return {x=0,y=0,z=camera_yaw} end
  if name=="MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD" then
    ground_queries=ground_queries+1
    local at=...
    return ground_height~=nil and ground_height<=at.z
  end
  if name=="MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME" then return 42 end
  if name=="GRAPHICS::GET_TIMECYCLE_MODIFIER_INDEX" then return 7 end
end
function fire(name,value) hooks[name](name,value) end
function frame(t) now=t; for _,f in ipairs(frames) do f() end end
function last_call(name)
  for i=#calls,1,-1 do if calls[i].name==name then return calls[i] end end
end
function last_event(name)
  for i=#events,1,-1 do if events[i].name==name then return events[i] end end
end
function state_values()
  local state = last_event("jamie.tornado.state").value
  local values = {}
  for part in state:gmatch("[^,]+") do values[#values+1] = tonumber(part) end
  return values
end
function near(actual, expected)
  assert(math.abs(actual-expected)<0.001, tostring(actual).." ~= "..tostring(expected))
end
''')
lua.execute(source)
lua.execute(r'''
assert(hotkeys["F13"] and hotkeys["F14"] and hotkeys["F15"])
assert(page_toggles["Cloud funnel"]==nil)
frame(100)
assert(last_call("MISC::SET_WEATHER_TYPE")==nil)
fire("jamie.tornado.status", "ready:0.2.7")
hotkeys.F13()
assert(store.active==true and last_event("jamie.tornado.state")==nil)
assert(notes[#notes]:match("reload plugins"), notes[#notes])
frame(150)
assert(last_call("MISC::SET_WEATHER_TYPE")==nil)
fire("jamie.tornado.status", "ready:0.2.6")
frame(180)
assert(last_call("MISC::SET_WEATHER_TYPE")==nil)
fire("jamie.tornado.status", "ready")
frame(210)
assert(last_call("MISC::SET_WEATHER_TYPE")==nil)
fire("jamie.tornado.status", "ready:0.2.11")
frame(230)
assert(last_call("MISC::SET_WEATHER_TYPE")==nil)
fire("jamie.tornado.status", "ready:0.2.12")
frame(240)
assert(last_call("MISC::SET_WEATHER_TYPE")==nil)
fire("jamie.tornado.status", "ready:0.2.13")
frame(250)
local weather = last_call("MISC::SET_WEATHER_TYPE")
assert(weather and weather.args[2]==true and weather.args[3]==true
  and weather.args[4]==false and weather.args[6]==2)
local state = state_values()
assert(state[1]==1 and state[2]==3 and state[3]==1 and state[4]==1 and state[5]==1)
assert(#state==15 and state[15]==18)
near(state[6],10); near(state[7],95); near(state[8],2)
near(state[9],1); near(state[10],1.4); near(state[11],1.5)
assert(state[12]==0 and state[13]==0 and state[14]==1)
local probe = last_call("MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD")
near(probe.args[1].x,10); near(probe.args[1].y,95); near(probe.args[1].z,7)
-- Following retains the original bearing even when the camera turns.
camera_yaw = math.pi/2
player_coords = {x=12,y=30,z=5}
ground_height = 3 -- a large move invalidates the cached ground even within 300 ms
frame(400)
state = state_values()
near(state[6],12); near(state[7],105); near(state[8],3)
frame(600)
state = state_values()
near(state[6],12); near(state[7],105); near(state[8],3)
pad_state={lb=true,right=true}
slider_next={Size=2.5,Thickness=1.8,Height=2.2,["Distance (m)"]=0,["Car deformation"]=64}
checkbox_next={["Bright lightning"]=false}
frame(700)
assert(focus_title=="Tornado controls" and store.size==2.5 and
  store.density==1.8 and store.height_scale==2.2 and
  store.bright==false and store.distance==0)
assert(labels[1]=="Funnel size, height, and weather")
state = state_values()
near(state[6],12); near(state[7],30); near(state[8],3)
near(state[9],2.5); near(state[10],1.8); near(state[11],2.2)
assert(state[12]==0)
assert(state[13]==0 and state[14]==0)
assert(state[15]==64 and store.deform_scale==64)
pad_state={lb=false,right=false}
frame(800)
assert(page_toggles["Cloud funnel"]==nil)
force_close=true
frame(900)
assert(focus_title==nil)
-- The lower probe misses uphill, then the higher probe finds the road.
player_coords = {x=19,y=30,z=5}
ground_height, ground_normal = 10, {x=-0.6,y=0,z=0.8}
local queries=ground_queries
frame(1000)
near(state_values()[8],10)
assert(ground_queries==queries+2)
-- Follow a slope between samples, even when the player jumps.
player_coords = {x=20,y=30,z=18}
frame(1100)
near(state_values()[8],10.75)
assert(ground_queries==queries+2)
-- Keep the last valid floor through a streaming miss and retry promptly.
player_coords.x = 24
ground_height = nil
frame(1200)
near(state_values()[8],10)
near(last_call("STREAMING::REQUEST_COLLISION_AT_COORD").args[1].x,24)
ground_height = 11
frame(1400)
near(state_values()[8],10)
frame(1500)
near(state_values()[8],11)
-- Pin the base in place. The manual offset must not contaminate the
-- terrain measurement or depend on subsequent changes in player height.
hotkeys.F14()
keys.PAGEUP=true
player_coords.z=30
frame(1600)
near(state_values()[8],11.5)
keys.PAGEUP=nil
keys.RIGHT=true
frame(1700)
near(state_values()[8],12.025)
ground_height=12
frame(1800)
near(state_values()[8],12.5)
near(last_call("MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD").args[1].z,14.05)
keys.RIGHT=nil
keys.PAGEDOWN=true
frame(1900)
near(state_values()[8],12)
keys.PAGEDOWN=nil
hotkeys.F13()
assert(last_call("MISC::CLEAR_OVERRIDE_WEATHER"))
assert(last_call("MISC::CLEAR_WEATHER_TYPE_PERSIST"))
assert(last_call("MISC::SET_WIND_SPEED").args[1]==-1.0)
assert(last_event("jamie.tornado.state").value:match('^0,'))
assert(#state_values()==12)
local restored_default = last_call("MISC::SET_WEATHER_TYPE")
assert(restored_default.args[1]==42 and restored_default.args[3]==false)
forced_weather = 99
hotkeys.F13()
hotkeys.F13()
local restored = last_call("MISC::SET_WEATHER_TYPE")
assert(restored.args[1]==99 and restored.args[3]==true)
forced_weather = 0
hotkeys.F13()
frame(4000)
assert(store.active==false, tostring(store.active))
assert(notes[#notes]:match("disconnected"), notes[#notes])
print("Lua 5.4 tornado placement, bridge, height, lightning, controls, and weather checks passed")
''')
