-- @id: lua_hello_cube
-- @short: 全息魔方
-- @name: 全息旋转立方体 · Lua入门示例
-- @ktip: 脉冲弹跳
-- @ptip: 加速旋转
-- @stip: 切换颜色

local spin = 0
local pulse = 0
local palette_idx = 1
local palettes = {
  { "#061624", "#1d7aa6", "#4ef7ff", "#ffd166" },
  { "#1a0826", "#8a2be2", "#ff6ef8", "#6ef8ff" },
  { "#072215", "#1b9e5a", "#5effa3", "#ffb703" },
}

function on_knock()
  pulse = 1.0
  sfx.tone("sine", 120, 600, 1180, 0.85)
end

function on_primary()
  pulse = 1.4
  sfx.play("enter")
end

function on_secondary()
  palette_idx = (palette_idx % #palettes) + 1
  sfx.play("switch")
end

function step(dt)
  spin = spin + dt * (42 + pulse * 130)
  if pulse > 0 then
    pulse = math.max(0, pulse - dt * 1.6)
  end
end

function render(inp)
  -- 纯黑底色（分光棱镜全息悬浮必备）
  gfx.clear()

  -- 跟随六轴陀螺仪倾斜转动 3D 相机视角
  holo.camera(inp.yaw * 0.6 + inp.roll * 0.8, 16 + inp.pitch * 0.7, 0, 360, 320)

  local c = palettes[palette_idx]
  local s = 1.0 + pulse * 0.22
  holo.box3d(0, 0, 0, 54 * s, 54 * s, 54 * s, spin * 0.6, spin, 15, c[1], c[2], c[3], 0.92)
  holo.ring3d(0, 0, 0, 72 * s, 72 * s, 22, -spin * 0.5, -14, c[4], 1.4, 0.88)
  holo.flush()

  gfx.text("HELLO CYBOBOX", 160, 222, 12, "center", c[3], 0.85)
end
