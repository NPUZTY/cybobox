-- @id: lua_solar_orrery
-- @short: 星轨仪
-- @name: 全息太阳系星轨仪 · 社区示例
-- @ktip: 时间加速脉冲
-- @ptip: 切换观测仰角
-- @stip: 切换星系光谱

local t_orb = 0
local warp = 0
local cam_mode = kv.get("cam_mode", 1)
local pal_idx  = kv.get("pal_idx", 1)

local cam_pitches = { 22, 48, 6 }
local palettes = {
  -- { 恒星暗壳, 恒星亮核, 恒星边缘, 轨道色, 行星1, 行星2, 行星3 }
  { "#261103", "#d96b00", "#ffd166", "#2a6f97", "#4ef7ff", "#ff8fa3", "#9bf6ff" },
  { "#190726", "#7b2cbf", "#ff70f8", "#5a189a", "#6ef8ff", "#ffd166", "#c77dff" },
  { "#051e16", "#1b9e5a", "#6fffe9", "#1d7874", "#ffd166", "#5effa3", "#72efdd" },
}

function on_knock()
  warp = 1.6
  sfx.tone("sine", 130, 520, 1240, 0.85)
end

function on_primary()
  cam_mode = (cam_mode % #cam_pitches) + 1
  kv.set("cam_mode", cam_mode)
  sfx.play("enter")
end

function on_secondary()
  pal_idx = (pal_idx % #palettes) + 1
  kv.set("pal_idx", pal_idx)
  sfx.play("switch")
end

function on_tilt(dir)
  pal_idx = ((pal_idx - 1 + dir) % #palettes) + 1
  kv.set("pal_idx", pal_idx)
  sfx.play("switch")
end

function step(dt, inp)
  t_orb = t_orb + dt * (1.0 + warp * 3.8)
  if warp > 0 then
    warp = math.max(0, warp - dt * 1.4)
  end
end

function render(inp)
  -- 纯黑背景：让行星与轨道在分光棱镜中悬浮于空气中央
  gfx.clear()

  local p = palettes[pal_idx]
  local base_pitch = cam_pitches[cam_mode]
  holo.camera(inp.yaw * 0.55 + inp.roll * 0.75, base_pitch + inp.pitch * 0.65, 0, 360, 330)

  -- 底部柔和星云光池
  holo.pool(0, -48, 0, 88, 34, p[3], 0.20)

  -- 中心恒星 + 日冕交错环
  local pulse = 1.0 + 0.05 * math.sin(inp.t * 3.2) + warp * 0.12
  holo.orb3d(0, 0, 0, 22 * pulse, 22 * pulse, 22 * pulse, p[1], p[2], p[3], p[3], t_orb * 28, 10, 0.94, 2)
  holo.ring3d(0, 0, 0, 30 * pulse, 30 * pulse, 16, -t_orb * 40, -10, p[3], 1.1, 0.55)

  -- 三层行星公转轨道环（自动远弧压暗、近弧打亮）
  holo.ring3d(0, 0, 0, 48, 48, 0, 0, 0, p[4], 0.9, 0.48)
  holo.ring3d(0, 0, 0, 74, 74, 4, 0, -3, p[4], 0.95, 0.52)
  holo.ring3d(0, 0, 0, 102, 102, -5, 0, 4, p[4], 0.9, 0.45)

  -- 内圈高速行星
  local a1 = t_orb * 1.65
  local x1, z1 = math.cos(a1) * 48, math.sin(a1) * 48
  holo.orb3d(x1, 0, z1, 6.5, 6.5, 6.5, "#061826", "#1d7aa6", p[5], p[5], t_orb * 80, 0, 0.92, 2)

  -- 中圈带星环巨行星 + 环绕卫星
  local a2 = t_orb * 0.92 + 2.1
  local x2, y2, z2 = math.cos(a2) * 74, math.sin(a2) * 4.5, math.sin(a2) * 74
  holo.orb3d(x2, y2, z2, 10.5, 10.5, 10.5, "#1a0a1e", "#8f3985", p[6], p[6], -t_orb * 60, 12, 0.92, 1)
  holo.ring3d(x2, y2, z2, 19, 19, 24, t_orb * 50, -14, p[3], 1.25, 0.85)
  local am = t_orb * 3.6
  holo.dot3d(x2 + math.cos(am) * 23, y2 + 2.5, z2 + math.sin(am) * 23, 2.2, "#ffffff", 0.95)

  -- 外圈冰巨星
  local a3 = t_orb * 0.54 + 4.2
  local x3, y3, z3 = math.cos(a3) * 102, -math.sin(a3) * 6.0, math.sin(a3) * 102
  holo.orb3d(x3, y3, z3, 8.0, 8.0, 8.0, "#051a24", "#1b7a8c", p[7], p[7], t_orb * 45, 0, 0.90, 2)

  holo.flush()

  if not inp.thumbnail then
    gfx.text("SOLAR ORRERY", 160, 223, 11, "center", p[3], 0.72)
  end
end
