-- Tornado controls and weather. TornadoPhysics.asi scans and lifts entities.
-- The bridge must be installed beside ViceHook.dll before enabling the mod.
local INTENSITIES = {
  {label = "Calm breeze", wind = 3, rain = 0,   weather = "am_clear",         modifier = nil},
  {label = "Storm",       wind = 9, rain = 0.4, weather = "am_thunder_storm", modifier = "w_mod_precip_40_rain"},
  {label = "Tornado",     wind = 12,rain = 1,   weather = "am_convection",    modifier = "w_mod_precip_100_heavyrain"},
}

local function boolean_setting(key, default)
  local value = vh.store.get(key, default)
  if type(value) == "boolean" then return value end
  return default
end

local intensity = vh.store.get("intensity", 3)
if type(intensity) ~= "number" or intensity % 1 ~= 0 or
    intensity < 1 or intensity > #INTENSITIES then intensity = 3 end
local follow = boolean_setting("follow", true)
local lift_peds = boolean_setting("lift_peds", true)
local lift_vehicles = boolean_setting("lift_vehicles", true)
local deform_scale = vh.store.get("deform_scale", 18)
if type(deform_scale) ~= "number" or deform_scale % 1 ~= 0 or
    deform_scale < 1 or deform_scale > 64 then deform_scale = 18 end
local lift_objects = boolean_setting("lift_objects", true)
local size = vh.store.get("size", 1.0)
if type(size) ~= "number" or size ~= size or size < 0.5 or size > 3.0 then size = 1.0 end
local density = vh.store.get("density", 1.4)
if type(density) ~= "number" or density ~= density or
    density < 0.7 or density > 2.0 then density = 1.4 end
local height_scale = vh.store.get("height_scale", 1.5)
if type(height_scale) ~= "number" or height_scale ~= height_scale or
    height_scale < 0.8 or height_scale > 3.0 then height_scale = 1.5 end
local bright = boolean_setting("bright", true)
-- Leave enough room to see both ends of the funnel from street level.
-- A zero distance keeps the original centered follow mode available.
local distance = vh.store.get("distance", 75)
if type(distance) ~= "number" or distance ~= distance or
    distance < 0 or distance > 150 then distance = 75 end
local pending_active = boolean_setting("active", false)
local active, bridge_ready = false, false
local old_bridge = false
local started_waiting, last_ready = vh.ticks(), 0
local tornado = {x = 0, y = 0, z = 0}
local offset = {x = 0, y = 0}
local ground_out, normal_out = vh.buffer(16), vh.buffer(16)
local ground, probe, ground_hint
local next_collision_request = 0
local height, wind_dir, lifted_count = 0, 0, 0
local last_frame, last_apply, last_sent = vh.ticks(), 0, 0
local previous_weather, previous_forced, rain_modifier_index
local menu_open, page_dirty, page = false, false, nil
local show_settings, combo_latched = false, false
local refresh_page = function() end
local failed_natives = {}

local function native(name, ...)
  local ok, result = pcall(vh.native, name, ...)
  if not ok and not failed_natives[name] then
    failed_natives[name] = true
    vh.log("Tornado native " .. name .. " failed: " .. tostring(result))
  end
  return ok and result or nil
end

local function player_pos()
  local player = native("PLAYER::PLAYER_PED_ID")
  if player then return native("ENTITY::GET_ENTITY_COORDS", player, true) end
end

local function place_ahead(p)
  -- Camera rotations on this build are radians. Capture the bearing once so
  -- turning the camera never drags the vortex sideways across the street.
  local rot = native("CAM::GET_GAMEPLAY_CAM_ROT", 2)
  local yaw = rot and rot.z or 0
  offset.x, offset.y = -math.sin(yaw) * distance, math.cos(yaw) * distance
  tornado.x, tornado.y = p.x + offset.x, p.y + offset.y
  tornado.z = p.z + height
  ground, probe, ground_hint = nil, nil, p.z
end

local function sample_ground(z_start)
  local at = {x = tornado.x, y = tornado.y, z = z_start}
  if native("MISC::GET_GROUND_Z_AND_NORMAL_FOR_3D_COORD", at, ground_out, normal_out) then
    local z = ground_out:f32(0)
    if z <= z_start + 0.5 and z > z_start - 200 then
      return {x = at.x, y = at.y, z = z, normal = normal_out:vector(0)}
    end
  end
end

local function update_ground(now)
  local x, y = tornado.x, tornado.y
  local z = ground_hint
  if ground then
    local dx, dy = x - ground.x, y - ground.y
    local d2 = dx * dx + dy * dy
    if d2 < 40 * 40 then z = ground.z end
    -- Follow the local slope between samples. Never extrapolate a wall or
    -- project a stale normal across an intersection.
    local n = ground.normal
    if d2 < 16 and n and n.z > 0.65 and n.z <= 1.01
        and math.abs(n.x) <= 1 and math.abs(n.y) <= 1 then
      z = z - (n.x * dx + n.y * dy) / n.z
    end
  end
  local moved2 = probe and (x - probe.x)^2 + (y - probe.y)^2
  if not probe or moved2 >= 16 or now - probe.time >= 2000
      or ((not probe.hit or moved2 >= 1) and now - probe.time >= 300) then
    -- Start just above the street to avoid catching an overhead sign or
    -- an upper deck. A second pass covers uphill placements.
    local hit = sample_ground(z + 2) or sample_ground(z + 32)
    probe = {x = x, y = y, time = now, hit = hit ~= nil}
    if hit then
      ground, z = hit, hit.z
    elseif now >= next_collision_request then
      native("STREAMING::REQUEST_COLLISION_AT_COORD", {x = x, y = y, z = z})
      next_collision_request = now + 1000
    end
  end
  -- A streaming miss keeps the last street level. The PageUp offset is
  -- applied exactly once and never feeds back into the next ground query.
  tornado.z = z + height
end

local function recenter()
  local p = player_pos()
  if p then place_ahead(p) end
end

local function restore_rain()
  if rain_modifier_index and
      native("GRAPHICS::GET_TIMECYCLE_MODIFIER_INDEX") == rain_modifier_index then
    native("GRAPHICS::CLEAR_TIMECYCLE_MODIFIER")
  end
  rain_modifier_index = nil
end

local function set_rain()
  restore_rain()
  local modifier = INTENSITIES[intensity].modifier
  if modifier then
    native("GRAPHICS::SET_TRANSITION_TIMECYCLE_MODIFIER", vh.joaat(modifier), 0.5)
    rain_modifier_index = native("GRAPHICS::GET_TIMECYCLE_MODIFIER_INDEX")
  end
end

local function restore_weather()
  restore_rain()
  native("MISC::CLEAR_OVERRIDE_WEATHER")
  native("MISC::CLEAR_WEATHER_TYPE_PERSIST")
  if previous_forced and previous_forced ~= 0 then
    native("MISC::SET_WEATHER_TYPE", previous_forced, true, true, false, 0.0, 2, false)
  elseif previous_weather and previous_weather ~= 0 then
    native("MISC::SET_WEATHER_TYPE", previous_weather, true, false, false, 0.0, 0, false)
  end
  native("MISC::SET_WIND_SPEED", -1.0)
  native("MISC::SET_WIND_DIRECTION", -1.0)
  native("MISC::SET_RAIN", -1.0)
  previous_weather = nil
  previous_forced = nil
end

local function apply_weather()
  local spec = INTENSITIES[intensity]
  native("MISC::SET_WEATHER_TYPE", vh.joaat(spec.weather), true, true, false, 0.0, 2, false)
  set_rain()
end

local function apply_wind()
  local spec = INTENSITIES[intensity]
  native("MISC::SET_WIND_SPEED", spec.wind)
  native("MISC::SET_WIND_DIRECTION", wind_dir)
end

local function set_active(on, quiet)
  pending_active = on
  vh.store.set("active", on)
  page_dirty = true
  if on then
    if active then return end
    started_waiting = vh.ticks()
    if not bridge_ready then
      if not quiet then
        vh.notify(old_bridge and "Tornado updated. Press Insert once to reload plugins."
          or "Tornado: waiting for physics bridge")
      end
      return
    end
    local p = player_pos()
    if not p then return end
    place_ahead(p)
    previous_weather = native("MISC::GET_NEXT_WEATHER_TYPE_HASH_NAME")
    local forced = vh.buffer(16)
    local other = vh.buffer(16)
    native("MISC::_GET_FORCED_WEATHER", forced, other)
    previous_forced = forced:u32(0)
    active = true
    apply_weather()
    apply_wind()
    vh.notify("Tornado: " .. INTENSITIES[intensity].label)
  else
    if active then restore_weather() end
    active = false
    lifted_count = 0
    vh.emit("jamie.tornado.state", "0,3,0,0,0,0,0,0,1,1.4,1.5,0")
    if not quiet then vh.notify("Tornado off") end
  end
end

local function set_follow(on)
  follow = on
  if on and active then recenter() end
  vh.store.set("follow", on)
  page_dirty = true
  vh.notify("Tornado follow: " .. (on and "ON" or "OFF"))
end

local function set_intensity(level)
  intensity = level
  vh.store.set("intensity", level)
  page_dirty = true
  if active then apply_weather() apply_wind() end
  vh.notify("Intensity: " .. INTENSITIES[level].label)
end

local function set_lift(kind, on)
  if kind == "peds" then lift_peds = on
  elseif kind == "vehicles" then lift_vehicles = on
  else lift_objects = on end
  vh.store.set("lift_" .. kind, on)
  page_dirty = true
  vh.notify("Lift " .. kind .. ": " .. (on and "ON" or "OFF"))
end

local function set_size(value)
  size = math.max(0.5, math.min(3.0, math.floor(value * 10 + 0.5) / 10))
  vh.store.set("size", size)
  vh.notify(string.format("Tornado size: %.1fx", size))
end

local function set_density(value)
  density = math.max(0.7, math.min(2.0, math.floor(value * 10 + 0.5) / 10))
  vh.store.set("density", density)
  vh.notify(string.format("Funnel thickness: %.1fx", density))
end

local function set_height_scale(value)
  height_scale = math.max(0.8, math.min(3.0, math.floor(value * 10 + 0.5) / 10))
  vh.store.set("height_scale", height_scale)
  page_dirty = true
  vh.notify(string.format("Funnel height: %.1fx", height_scale))
end

page = vh.page(vh.mod.name)
refresh_page = function()
  page:clear()
  page:toggle("Tornado active", pending_active, set_active)
  page:choice("Intensity", {"Calm breeze", "Storm", "Tornado"}, intensity, set_intensity)
  page:toggle("Follow player", follow, set_follow)
  page:toggle("Lift peds", lift_peds, function(on) set_lift("peds", on) end)
  page:toggle("Lift vehicles", lift_vehicles, function(on) set_lift("vehicles", on) end)
  page:toggle("Lift objects", lift_objects, function(on) set_lift("objects", on) end)
  page:info(string.format("Size %.1fx — LB + D-pad Right opens settings", size))
  page:info(string.format("Funnel height %.1fx", height_scale))
  page:info(string.format("Funnel thickness %.1fx", density))
  page:info("F13 tornado  F14 follow  F15-17 lift types")
  page:info("Arrows move  PgUp/PgDn height  Q/E intensity")
  page_dirty = false
end
refresh_page()

vh.on("jamie.tornado.status", function(_, status)
  if status == "ready:0.2.13" then
    bridge_ready, last_ready, old_bridge = true, vh.ticks(), false
  elseif status == "ready" or (type(status) == "string" and status:match("^ready:0%.2%.%d+$")) then
    if not old_bridge then vh.notify("Tornado updated. Press Insert once to reload plugins.") end
    bridge_ready, old_bridge = false, true
  elseif status == "unavailable" then
    bridge_ready = false
    if pending_active then
      set_active(false, true)
      vh.notify("Tornado: world scan unavailable in this game build")
    end
  end
end)
vh.on("jamie.tornado.count", function(_, count)
  if type(count) == "number" and count >= 0 then lifted_count = count end
end)
vh.on("menu_opened", function() menu_open = true end)
vh.on("menu_closed", function() menu_open = false end)

vh.hotkey("F13", function() set_active(not pending_active) end)
vh.hotkey("F14", function() set_follow(not follow) end)
vh.hotkey("F15", function() set_lift("peds", not lift_peds) end)
vh.hotkey("F16", function() set_lift("vehicles", not lift_vehicles) end)
vh.hotkey("F17", function() set_lift("objects", not lift_objects) end)
vh.hotkey("Q", function() set_intensity(intensity > 1 and intensity - 1 or #INTENSITIES) end)
vh.hotkey("E", function() set_intensity(intensity < #INTENSITIES and intensity + 1 or 1) end)

vh.on_frame(function()
  local now = vh.ticks()
  local dt = math.min(0.05, math.max(0, (now - last_frame) / 1000))
  last_frame = now
  if page_dirty then refresh_page() end
  local pad = vh.pad()
  local combo = pad and pad.lb and pad.right
  if combo and not combo_latched and not menu_open then
    show_settings = not show_settings
    vh.ui.focus(show_settings and "Tornado controls" or nil)
  end
  combo_latched = not not combo
  if show_settings then
    local open = vh.ui.window("Tornado controls", 0.05, 0.12, 0.34, function()
      vh.ui.label("Funnel size, height, and weather")
      local selected = vh.ui.checkbox("Tornado active", pending_active)
      if selected ~= pending_active then set_active(selected) end
      local changed_size = vh.ui.slider("Size", size, 0.5, 3.0, 0.1)
      if math.abs(changed_size - size) > 0.01 then set_size(changed_size) end
      local changed_density = vh.ui.slider("Thickness", density, 0.7, 2.0, 0.1)
      if math.abs(changed_density - density) > 0.01 then set_density(changed_density) end
      local changed_height = vh.ui.slider("Height", height_scale, 0.8, 3.0, 0.1)
      if math.abs(changed_height - height_scale) > 0.01 then set_height_scale(changed_height) end
      local next_bright = vh.ui.checkbox("Bright lightning", bright)
      if next_bright ~= bright then
        bright = next_bright
        vh.store.set("bright", bright)
      end
      local changed_intensity = vh.ui.list("Intensity",
        {"Calm breeze", "Storm", "Tornado"}, intensity)
      if changed_intensity ~= intensity then set_intensity(changed_intensity) end
      local changed_follow = vh.ui.checkbox("Follow player", follow)
      if changed_follow ~= follow then set_follow(changed_follow) end
      local changed_distance = vh.ui.slider("Distance (m)", distance, 0, 150, 5)
      if changed_distance ~= distance then
        distance = changed_distance
        vh.store.set("distance", distance)
        if active then recenter() end
      end
      if vh.ui.button("Place ahead") and active then recenter() end
      local peds = vh.ui.checkbox("Lift peds", lift_peds)
      if peds ~= lift_peds then set_lift("peds", peds) end
      local vehicles = vh.ui.checkbox("Lift vehicles", lift_vehicles)
      if vehicles ~= lift_vehicles then set_lift("vehicles", vehicles) end
      local next_deform = vh.ui.slider("Car deformation", deform_scale, 1, 64, 1)
      if next_deform ~= deform_scale then
        deform_scale = math.max(1, math.min(64, math.floor(next_deform + 0.5)))
        vh.store.set("deform_scale", deform_scale)
      end
      local objects = vh.ui.checkbox("Lift objects", lift_objects)
      if objects ~= lift_objects then set_lift("objects", objects) end
      if vh.ui.button("Close") then show_settings = false end
    end)
    if not open or not show_settings then
      show_settings = false
      vh.ui.focus(nil)
    end
  end
  if bridge_ready and now - last_ready > 2500 then
    bridge_ready = false
    if active then set_active(false, true) vh.notify("Tornado: physics bridge disconnected") end
  end
  if pending_active and not active then
    if bridge_ready and player_pos() then
      set_active(true)
    elseif not old_bridge and now - started_waiting > 60000 then
      set_active(false, true)
      vh.notify("Tornado: physics bridge unavailable")
    end
  end
  if not active then return end

  if follow then
    local p = player_pos()
    if p then tornado.x, tornado.y, ground_hint = p.x + offset.x, p.y + offset.y, p.z end
  end
  if not menu_open and not show_settings then
    local move = 14 * dt
    if vh.key_down("LEFT") then
      if follow then offset.x = offset.x - move else tornado.x = tornado.x - move end
    end
    if vh.key_down("RIGHT") then
      if follow then offset.x = offset.x + move else tornado.x = tornado.x + move end
    end
    if vh.key_down("UP") then
      if follow then offset.y = offset.y + move else tornado.y = tornado.y + move end
    end
    if vh.key_down("DOWN") then
      if follow then offset.y = offset.y - move else tornado.y = tornado.y - move end
    end
    if vh.key_down("PAGEUP") then
      local amount = math.min(30 - height, 10 * dt)
      height = height + amount
    end
    if vh.key_down("PAGEDOWN") then
      local amount = math.min(height, 10 * dt)
      height = height - amount
    end
  end
  if now - last_apply >= 500 then
    last_apply = now
    wind_dir = (wind_dir + 0.12) % (2 * math.pi)
    apply_wind()
    if INTENSITIES[intensity].modifier and rain_modifier_index and
        native("GRAPHICS::GET_TIMECYCLE_MODIFIER_INDEX") ~= rain_modifier_index then
      set_rain()
    end
  end
  if now - last_sent >= 100 then
    last_sent = now
    update_ground(now)
    -- Keep positions 12 and 13 reserved for older bridge versions.
    vh.emit("jamie.tornado.state", string.format("%d,%d,%d,%d,%d,%.3f,%.3f,%.3f,%.1f,%.1f,%.1f,0,0,%d,%d",
      1, intensity, lift_peds and 1 or 0, lift_vehicles and 1 or 0,
      lift_objects and 1 or 0, tornado.x, tornado.y, tornado.z, size, density,
      height_scale, bright and 1 or 0, deform_scale))
  end
  local spec = INTENSITIES[intensity]
  vh.draw.text(string.format("TORNADO  %s  size %.1fx  height %.1fx  thick %.1fx  wind %.0f  rain %.0f%%  lifting %d  (%.0f, %.0f, %.0f)",
    spec.label, size, height_scale, density, spec.wind, spec.rain * 100, lifted_count,
    tornado.x, tornado.y, tornado.z), 0.02, 0.02, 0.025, 0xFFD24AFF, 0)
end)

if vh.has("on_unload") then
  vh.on_unload(function()
    if active then restore_weather() end
    vh.emit("jamie.tornado.state", "0,3,0,0,0,0,0,0,1,1.4,1.5,0")
  end)
end
vh.log("Tornado 0.2.13 controls loaded")
