-- @id: flora
-- @short: 赛博养花
-- @name: 赛博养花 · 奇异生态箱
-- @ktip: 切换昼夜荧光
-- @ptip: 浇水滋养 / 催花绽放
-- @stip: 切换奇异植物
-- Cybobox Lua 5.4 · 赛博养花全息 3D 生态温室版 (全曲线 B-Spline 精雕版 · 无折线段感)

local PI = math.pi
local TAU = PI * 2
local D2R = PI / 180.0
local R2D = 180.0 / PI
local GOLDEN_ANGLE = 2.39996323
local SWAP_DURATION = 1.05
local RIB_COUNT = 14

local sin, cos, abs, floor, min, max, sqrt, exp, atan =
  math.sin, math.cos, math.abs, math.floor, math.min, math.max, math.sqrt, math.exp, math.atan
local function clamp(v, a, b) return v < a and a or (v > b and b or v) end
local function lerp(a, b, t) return a + (b - a) * t end
local function vnorm(x, y, z)
  local l = sqrt(x * x + y * y + z * z)
  if l < 1e-5 then return 0, 1, 0 end
  return x / l, y / l, z / l
end
local function vcross(ax, ay, az, bx, by, bz)
  return ay * bz - az * by, az * bx - ax * bz, ax * by - ay * bx
end
local function makeBasis(fx, fy, fz, hx, hy, hz)
  fx, fy, fz = vnorm(fx, fy, fz)
  local rx, ry, rz = vcross(hx, hy, hz, fx, fy, fz)
  if rx * rx + ry * ry + rz * rz < 1e-5 then rx, ry, rz = vcross(1, 0, 0, fx, fy, fz) end
  rx, ry, rz = vnorm(rx, ry, rz)
  local ux, uy, uz = vnorm(vcross(fx, fy, fz, rx, ry, rz))
  return fx, fy, fz, rx, ry, rz, ux, uy, uz
end

local SPECIES = {
  { id = "orchid", petal = "#ffad9a", petalAlt = "#ffe7cc", lip = "#ff37ae", core = "#ffd966",
    leaf = "#4de8b8", leafDark = "#125e50", stem = "#3dd4a0", glow = "#ff9684",
    surfaceY = -20.2, dropR = 23.0, planter = 0 },
  { id = "lotus", petal = "#ff7ec4", petalAlt = "#ffd8f0", lip = "#ff4da6", core = "#ffe478",
    leaf = "#3fe0c8", leafDark = "#11525a", stem = "#2dc8b4", glow = "#ff8cd0",
    surfaceY = -30.0, dropR = 36.0, planter = 1 },
  { id = "sunflower", petal = "#ffd048", petalAlt = "#fff1a8", lip = "#ff8a30", core = "#ff6e2b",
    leaf = "#66eb80", leafDark = "#1a5d36", stem = "#4bcf68", glow = "#ffc842",
    surfaceY = -8.0, dropR = 27.0, planter = 2 },
  { id = "tulip", petal = "#9c86ff", petalAlt = "#c8f5ff", lip = "#5ce8ff", core = "#ffe68c",
    leaf = "#46e6c4", leafDark = "#125456", stem = "#34ccad", glow = "#84b8ff",
    surfaceY = 13.0, dropR = 13.0, planter = 3 },
}

local STAGES = { [0] = "SEED", [1] = "SPROUT", [2] = "BUD", [3] = "BLOOM" }

local PLANTERS = {
  { rows = { {-28,62},{-31,63},{-35,59},{-44,48},{-51,33},{-54,31} },
    sides = 16, flut = 0.043, inside = 57.0, edge = "#5eeefa", accent = "#b6fff9", face = "#156878", isWater = true },
  { rows = { {-5,39},{-9,42},{-14,41},{-48,29},{-54,26} },
    sides = 6, flut = 0.0, inside = 35.0, edge = "#e8a955", accent = "#ffda95", face = "#5d3820", isWater = false },
  { rows = { {17,19},{13,21},{8,19},{-8,14},{-21,11},{-34,13},{-49,21},{-54,20} },
    sides = 10, flut = 0.105, inside = 16.0, edge = "#8baaff", accent = "#d4d8ff", face = "#4b4ab5", isWater = false },
}

local POT_PROF = {
  { 3.0, 26.5 }, { 0.0, 24.0 }, { -4.5, 26.5 }, { -11.5, 36.2 }, { -21.0, 43.2 },
  { -31.5, 44.0 }, { -41.0, 39.2 }, { -49.0, 29.8 }, { -54.0, 21.5 },
}

local PEBBLES = {
  {-16,-20.5,11,7.2,4.4}, {15,-20.5,12,6.8,4.1}, {-2,-19.5,15,7.6,4.6},
  {-18,-21,-10,6.6,4.0}, {17,-21,-9,7.0,4.2}, {2,-20,-16,6.4,3.9},
  {-8,-19,2,5.8,3.6}, {9,-19.2,3,6.2,3.8}, {0,-19.5,-5,5.4,3.4},
}

local ROOTS = {
  { 0.25, 24, -46, 0.55 }, { 1.15, 27, -43, 0.48 }, { 2.08, 22, -47, 0.62 },
  { 3.10, 26, -44, 0.50 }, { 4.15, 25, -46, 0.58 }, { 5.18, 23, -45, 0.52 }, { 5.85, 18, -48, 0.44 },
}

-- Reusable scratch buffers (zero per-petal/per-leaf GC!)
local _poly, _left, _right, _spine, _veinL, _veinR, _dots = {}, {}, {}, {}, {}, {}, {}
local function clr(t) for i = #t, 1, -1 do t[i] = nil end end

-- Cached rgba() converter blended over dark occlusion shell rgba(4,9,14,0.62) for 1:1 3D petal depth!
local _rgbaCache = {}
local function hexAlphaDark(hex, a, darkBase)
  local q = floor(clamp(a, 0.0, 1.0) * 100.0 + 0.5)
  local key = hex .. q .. (darkBase and "d" or "")
  local cached = _rgbaCache[key]
  if cached then return cached end
  local r = tonumber(string.sub(hex, 2, 3), 16) or 0
  local g = tonumber(string.sub(hex, 4, 5), 16) or 0
  local b = tonumber(string.sub(hex, 6, 7), 16) or 0
  if darkBase then
    local al = clamp(a, 0.0, 1.0)
    local outA = al + 0.62 * (1.0 - al)
    r = floor((r * al + 4.0 * 0.62 * (1.0 - al)) / outA + 0.5)
    g = floor((g * al + 9.0 * 0.62 * (1.0 - al)) / outA + 0.5)
    b = floor((b * al + 14.0 * 0.62 * (1.0 - al)) / outA + 0.5)
    q = floor(outA * 100.0 + 0.5)
  end
  local res = string.format("rgba(%d,%d,%d,%.2f)", r, g, b, q * 0.01)
  _rgbaCache[key] = res
  return res
end
-- Smooth quadratic B-spline 3D panel with optional dark occlusion shell + 2-pass holographic neon glow
local function bsplineFillStroke(pts, fillHex, fillA, strokeHex, lw, strokeA, zBias, darkBase)
  local sa = max(0.05, strokeA)
  local fa = fillA / (sa * 0.90)
  holo.bspline3d(pts, strokeHex, true, hexAlphaDark(fillHex, fa, darkBase), lw, sa, zBias or 0.0)
end
-- Crisp polygonal 3D panel (for faceted crystal / serrated edges) with holographic glow option
local function polyFillStroke(pts, fillHex, fillA, strokeHex, lw, strokeA, zBias, darkBase, singlePass)
  local sa = max(0.05, strokeA)
  local fa = fillA / sa
  holo.poly3d(pts, hexAlphaDark(fillHex, fa, darkBase), true, true, lw, sa, zBias or 0.0, strokeHex, singlePass or false)
end

-- LUA_32BITS-safe 31-bit integer LCG
local rng = 0x51F15EED
local function randf()
  rng = (rng * 1103515245 + 12345) & 0x7FFFFFFF
  return (rng >> 8) / 8388607.0
end

-- Persisted state (kv)
local function loadNum(k, def, lo, hi)
  local v = tonumber(kv.get(k, def))
  if not v then return def end
  return clamp(v, lo, hi)
end
local speciesIdx = floor(loadNum("species", 1, 1, 4) + 0.5)
local stageIdx   = floor(loadNum("stage",   3, 0, 3) + 0.5)
local moisture   = loadNum("moisture", 78.0, 12.0, 100.0)
local sunAngle   = loadNum("sun", -24.0, -42.0, 42.0)
local night      = (tonumber(kv.get("night", 0)) == 1)

local function saveState()
  kv.set("species", speciesIdx)
  kv.set("stage", stageIdx)
  kv.set("moisture", floor(moisture * 10 + 0.5) * 0.1)
  kv.set("sun", floor(sunAngle * 10 + 0.5) * 0.1)
  kv.set("night", night and 1 or 0)
end

-- Simulation state
local tNow = 0.0
local leafBounce = 0.0
local wateringUntil = 0.0
local kettleAlpha = 0.0
local sunBoost = 0.0
local rotY = 0.36
local tiltX = 0.27
local spinBoost = 0.0
local swapAnim = 0.0
local prevYawDeg = 0.0
local hasPrevYaw = false
local wasTiltWater = false

local drops, ripples, pollen, spores, petals = {}, {}, {}, {}, {}
local bf = { ang = 0.55, rad = 56.0, y = 74.0, x = 0, z = 0, vx = 0, vz = 0, yaw = 2.1, pitch = 0, ph = 0, tRad = 54.0, tY = 74.0, spd = 0.62 }

-- Unified pot->world transform cache per frame
local camCosY, camSinY, camCosP, camSinP, camPop, camYOff = 1.0, 0.0, 1.0, 0.0, 1.0, 0.0
local function p2w(x, y, z)
  local yy = -54.0 + (y + camYOff + 54.0) * camPop
  return (x * camCosY + z * camSinY) * camPop, yy, (z * camCosY - x * camSinY) * camPop
end
local function v2w(x, y, z)
  return x * camPop, -54.0 + (y + 54.0) * camPop, z * camPop
end
local function dirToCamZ(x, y, z)
  local rz = -x * camSinY + z * camCosY
  return y * camSinP + rz * camCosP
end

local function potRadiusAt(y)
  for i = 1, 8 do
    local y0, r0 = POT_PROF[i][1], POT_PROF[i][2]
    local y1, r1 = POT_PROF[i + 1][1], POT_PROF[i + 1][2]
    if y <= y0 and y >= y1 then return lerp(r0, r1, (y0 - y) / (y0 - y1)) end
  end
  return (y > 3.0) and 26.5 or 21.5
end
local function flutedR(y, th)
  local r = potRadiusAt(y)
  local bw = clamp(sin(clamp((3.0 - y) / 57.0, 0.0, 1.0) * PI), 0.0, 1.0)
  return r * (1.0 + 0.026 * bw * cos(RIB_COUNT * th))
end

local function spawnDrop(fromSpout)
  if #drops >= 28 then return end
  local sp = SPECIES[speciesIdx]
  local a = randf() * TAU
  local r = 3.0 + randf() * max(2.0, sp.dropR - 3.0)
  local tx, tz = cos(a) * r, sin(a) * r
  if fromSpout then
    local ft = 0.85 + randf() * 0.25
    local sx, sy, sz = -33.0 + (randf() - 0.5) * 3.5, 96.0 + (randf() - 0.5) * 3.5, 6.0 + (randf() - 0.5) * 3.5
    drops[#drops + 1] = { x = sx, y = sy, z = sz, vx = (tx - sx) / ft, vy = 36.0 + randf() * 24.0, vz = (tz - sz) / ft, r = 1.85 + randf() * 1.15, life = 2.6, bounced = false }
  else
    drops[#drops + 1] = { x = tx, y = 122.0 + randf() * 20.0, z = tz, vx = 0, vy = 74.0 + randf() * 36.0, vz = 0, r = 1.9 + randf() * 1.2, life = 2.6, bounced = false }
  end
end

local function waterPlant(amt)
  moisture = min(100.0, moisture + (amt or 12.0))
  wateringUntil = tNow + 1.25
  kettleAlpha = max(kettleAlpha, 0.65)
  leafBounce = min(1.0, leafBounce + 0.55)
  for i = 1, 6 do spawnDrop(true) end
  if stageIdx < 3 and moisture >= 65.0 then stageIdx = min(3, stageIdx + 1) end
  saveState()
end

local function setSpeciesByIdx(idx)
  speciesIdx = clamp(idx, 1, 4)
  swapAnim = 1.0
  leafBounce = max(leafBounce, 0.45)
  saveState()
end

local function knockBurst()
  leafBounce = 1.0
  spinBoost = min(2.0, spinBoost + 0.9)
  local sp = SPECIES[speciesIdx]
  for i = 1, 12 do
    if #petals >= 32 then break end
    local a = randf() * TAU; local r = 8.0 + randf() * 34.0
    petals[#petals + 1] = {
      x = cos(a) * r, y = 42.0 + randf() * 54.0, z = sin(a) * r,
      vx = (randf() - 0.5) * 26.0, vy = -(12.0 + randf() * 16.0), vz = (randf() - 0.5) * 26.0,
      rot = randf() * TAU, vrot = (randf() - 0.5) * 4.2, tilt = randf() * TAU, vtilt = (randf() - 0.5) * 3.4,
      life = 2.6 + randf() * 1.5, col = (i % 2 == 0) and sp.petal or sp.petalAlt
    }
  end
  for i = 1, 12 do
    if #spores >= 32 then break end
    local a = randf() * TAU; local r = 6.0 + randf() * 30.0
    local sc = (i % 3 == 0) and "#7ef9ff" or ((i % 3 == 1) and sp.glow or "#ffe98a")
    local lf = 2.4 + randf() * 1.6
    spores[#spores + 1] = {
      x = cos(a) * r, y = 12.0 + randf() * 48.0, z = sin(a) * r,
      vx = (randf() - 0.5) * 18.0, vy = 14.0 + randf() * 18.0, vz = (randf() - 0.5) * 18.0,
      ph = randf() * TAU, r = 1.2 + randf() * 1.2, life = lf, maxLife = lf, col = sc
    }
  end
  bf.tRad = 46.0 + randf() * 30.0; bf.tY = 58.0 + randf() * 44.0
  bf.spd = (randf() < 0.5 and 1.0 or -1.0) * (0.95 + randf() * 0.45)
end

local function resetScene()
  tNow = 0.0; leafBounce = 0.0; wateringUntil = 0.0; kettleAlpha = 0.0; sunBoost = 0.0
  rotY = 0.36; tiltX = 0.27; spinBoost = 0.0; swapAnim = 0.0; hasPrevYaw = false; wasTiltWater = false
  drops = {}; ripples = {}; spores = {}; petals = {}; pollen = {}
  for i = 1, 20 do
    local a = randf() * TAU; local r = 24.0 + randf() * 68.0
    pollen[i] = { x = cos(a) * r, y = -18.0 + randf() * 132.0, z = sin(a) * r, vy = 5.0 + randf() * 7.0, ph = randf() * TAU, r = 0.8 + randf() * 1.1 }
  end
  bf.ang = 0.55; bf.rad = 56.0; bf.y = 74.0; bf.x = cos(0.55) * 56.0; bf.z = sin(0.55) * 56.0
end

function init()
  if gfx.autoClear then gfx.autoClear(false) end
  if sys and sys.budget then sys.budget(700000) end
  resetScene()
end

function on_primary()
  waterPlant(12.0)
  sunBoost = 1.0
  sfx.play("flora_water")
end

function on_secondary()
  setSpeciesByIdx((speciesIdx % 4) + 1)
  sfx.play("flora_plant")
end

function on_knock()
  night = not night
  saveState()
  knockBurst()
  sfx.play("flora_glow")
end

function on_tilt(dir)
  -- flora_scene.h uses continuous IMU rotation/sunAngle/auto-water (no discrete species jump)
end

function on_command(cmd, val)
  if not cmd then return end
  val = val or ""
  if cmd == "water" then on_primary()
  elseif cmd == "species" then
    local found = false
    for i = 1, 4 do if SPECIES[i].id == val then setSpeciesByIdx(i); found = true; break end end
    if not found then on_secondary() end
  elseif cmd == "stage" then
    stageIdx = (stageIdx + 1) % 4; saveState()
  elseif cmd == "night" then
    night = not night; saveState(); sfx.play("flora_glow")
  elseif cmd == "sun" then
    sunAngle = clamp(tonumber(val) or sunAngle, -42.0, 42.0); saveState()
  elseif cmd == "reset" then
    speciesIdx = 1; stageIdx = 3; moisture = 78.0; sunAngle = -24.0; night = false
    resetScene(); saveState()
  end
end

function step(dt, inp)
  if dt <= 0 or dt > 0.1 then dt = 0.033 end
  tNow = tNow + dt
  moisture = max(12.0, moisture - dt * 0.08)
  leafBounce = max(0.0, leafBounce - dt * 1.75)
  spinBoost = max(0.0, spinBoost - dt * 1.6)
  sunBoost = max(0.0, sunBoost - dt * 0.62)

  local prevSwap = swapAnim
  swapAnim = max(0.0, swapAnim - dt / SWAP_DURATION)
  local swapSpin = TAU * (prevSwap * prevSwap - swapAnim * swapAnim)

  local rollDeg  = inp and (inp.roll or 0.0) or 0.0
  local pitchDeg = inp and (inp.pitch or 0.0) or 0.0
  local yawDeg   = inp and (inp.yaw or 0.0) or 0.0

  local yawDelta = 0.0
  if hasPrevYaw then
    local dy = yawDeg - prevYawDeg
    if dy > 180 then dy = dy - 360 elseif dy < -180 then dy = dy + 360 end
    if abs(dy) > 0.45 then yawDelta = dy * D2R end
  end
  prevYawDeg = yawDeg; hasPrevYaw = true

  if abs(rollDeg) > 6.0 or abs(pitchDeg) > 6.0 or abs(yawDelta) > 0.008 then
    local rollRate = (abs(rollDeg) > 6.0) and ((rollDeg / 38.0) * 1.45) or 0.0
    rotY = (rotY + swapSpin + yawDelta + dt * (0.20 + rollRate + spinBoost * 0.75)) % TAU
    tiltX = lerp(tiltX, clamp(0.26 + pitchDeg * D2R * 0.35, 0.08, 0.56), 1.0 - exp(-dt * 3.2))
    sunAngle = lerp(sunAngle, clamp(rollDeg * 0.85, -38.0, 38.0), 1.0 - exp(-dt * 2.6))
  else
    rotY = (rotY + swapSpin + dt * (0.38 + spinBoost * 0.75)) % TAU
    tiltX = lerp(tiltX, 0.26, 1.0 - exp(-dt * 3.0))
  end

  local tiltWater = (rollDeg < -12.5 or pitchDeg > 12.5)
  if tiltWater and not wasTiltWater then sfx.play("flora_water") end
  wasTiltWater = tiltWater
  if tiltWater then
    wateringUntil = max(wateringUntil, tNow + 0.38)
    if #drops < 26 and randf() < dt * 14.0 then
      moisture = min(100.0, moisture + dt * 10.0)
      leafBounce = min(0.85, leafBounce + 0.14)
      spawnDrop(true)
      if stageIdx < 3 and moisture >= 65.0 then stageIdx = min(3, stageIdx + 1) end
    end
  end
  local pouring = (tNow < wateringUntil)
  kettleAlpha = lerp(kettleAlpha, pouring and 1.0 or 0.0, min(1.0, dt * (pouring and 8.5 or 3.6)))

  local sp = SPECIES[speciesIdx]
  local i = 1
  while i <= #drops do
    local d = drops[i]
    d.x = d.x + d.vx * dt; d.z = d.z + d.vz * dt
    d.vy = d.vy + 155.0 * dt; d.y = d.y - d.vy * dt; d.life = d.life - dt
    if not d.bounced and stageIdx >= 1 and d.y <= 36.0 and d.y >= 12.0 and d.vy > 20.0 then
      if sqrt(d.x * d.x + d.z * d.z) <= sp.dropR * 1.05 then
        d.bounced = true; d.vy = -d.vy * 0.32
        d.vx = d.vx * 0.35 + (randf() - 0.5) * 32.0
        d.vz = d.vz * 0.35 + (randf() - 0.5) * 32.0
        leafBounce = min(1.0, leafBounce + 0.06)
      end
    end
    if d.y <= sp.surfaceY and d.life > 0 then
      if #ripples < 18 then ripples[#ripples + 1] = { x = d.x * 0.7, z = d.z * 0.7, age = 0, maxAge = 0.65 } end
      d.life = 0
    end
    if d.life <= 0 then table.remove(drops, i) else i = i + 1 end
  end

  i = 1
  while i <= #ripples do
    ripples[i].age = ripples[i].age + dt
    if ripples[i].age >= ripples[i].maxAge then table.remove(ripples, i) else i = i + 1 end
  end

  for k = 1, #pollen do
    local p = pollen[k]
    p.y = p.y + p.vy * dt
    p.x = p.x + sin(tNow * 1.4 + p.ph) * 5.5 * dt
    p.z = p.z + cos(tNow * 1.2 + p.ph) * 5.5 * dt
    if p.y > 118.0 then
      local a = randf() * TAU; local r = 22.0 + randf() * 64.0
      p.x = cos(a) * r; p.y = -24.0; p.z = sin(a) * r
    end
  end

  i = 1
  while i <= #spores do
    local s = spores[i]
    s.x = s.x + (s.vx + sin(tNow * 2.6 + s.ph) * 10.0) * dt
    s.y = s.y + s.vy * dt
    s.z = s.z + (s.vz + cos(tNow * 2.3 + s.ph) * 10.0) * dt
    s.life = s.life - dt
    if s.life <= 0 then table.remove(spores, i) else i = i + 1 end
  end

  i = 1
  while i <= #petals do
    local pt = petals[i]
    pt.x = pt.x + (pt.vx + sin(tNow * 2.4 + pt.rot) * 11.0) * dt
    pt.y = pt.y + pt.vy * dt
    pt.z = pt.z + (pt.vz + cos(tNow * 2.1 + pt.tilt) * 11.0) * dt
    pt.rot = pt.rot + pt.vrot * dt; pt.tilt = pt.tilt + pt.vtilt * dt; pt.life = pt.life - dt
    if pt.life <= 0 or pt.y <= -64.0 then table.remove(petals, i) else i = i + 1 end
  end

  bf.ph = bf.ph + dt * 13.5
  local ds = (bf.spd >= 0) and 1.0 or -1.0
  bf.spd = lerp(bf.spd, ds * 0.58, min(1.0, dt * 1.1))
  bf.ang = (bf.ang + bf.spd * dt) % TAU
  bf.rad = lerp(bf.rad, bf.tRad, min(1.0, dt * 1.4))
  bf.y = lerp(bf.y, bf.tY + sin(tNow * 2.3) * 11.0, min(1.0, dt * 1.8))
  if abs(bf.rad - bf.tRad) < 3.0 and randf() < dt * 0.4 then
    bf.tRad = 44.0 + randf() * 28.0; bf.tY = 52.0 + randf() * 44.0
  end
  local nx, nz = cos(bf.ang) * bf.rad, sin(bf.ang) * bf.rad
  bf.vx = (nx - bf.x) / max(0.001, dt); bf.vz = (nz - bf.z) / max(0.001, dt)
  bf.x, bf.z = nx, nz; bf.yaw = atan(bf.vz, bf.vx); bf.pitch = cos(tNow * 2.3) * 0.25
end

-- ===== Botanical 3D Builders (fused poly3d + dark occlusion shell for 1:1 depth!) =====
local function emitStem(pts, r0, r1, col, hiCol)
  clr(_poly)
  for i = 1, #pts, 3 do
    local wx, wy, wz = p2w(pts[i], pts[i + 1], pts[i + 2])
    _poly[#_poly + 1] = wx; _poly[#_poly + 1] = wy; _poly[#_poly + 1] = wz
  end
  holo.polyline3d(_poly, col, (r0 + r1) * 0.55, 0.90, false, 0.0, true)
  if hiCol and r0 >= 1.5 then holo.polyline3d(_poly, hiCol, r0 * 0.28, 0.42, false, 0.3, true) end
end

local function emitPetal3D(ox, oy, oz, fx, fy, fz, rx, ry, rz, ux, uy, uz, len, maxW, cupD, arch, recurve, fillHex, edgeCol, fillA, lw, zBias, shape)
  local steps = (shape == 2) and 6 or 4
  clr(_left); clr(_right); clr(_spine)
  for i = 0, steps do
    local t = i / steps
    local wf
    if shape == 1 then wf = sin((t ^ 0.68) * PI) * (0.82 + 0.36 * sin(t * PI * 0.85))
    elseif shape == 2 then wf = (max(0, sin(PI * t)) ^ 0.68) * (0.55 + t) * (1.0 + 0.22 * sin(t * TAU * 3.0))
    elseif shape == 3 then wf = sin((t ^ 0.55) * PI) * (1.0 - 0.35 * t * t)
    else wf = sin((t ^ 0.72) * PI) * (1.02 - 0.08 * t) end
    local hw = maxW * 0.5 * wf; local fw = t * len
    local up = (sin(t * PI) * arch - (t ^ 2.3) * recurve) * len
    local ec = cupD * maxW * sin(t * PI)
    local cx, cy, cz = ox + fx * fw + ux * up, oy + fy * fw + uy * up, oz + fz * fw + uz * up
    local lx, ly, lz = p2w(cx - rx * hw + ux * ec, cy - ry * hw + uy * ec, cz - rz * hw + uz * ec)
    local rpx, rpy, rpz = p2w(cx + rx * hw + ux * ec, cy + ry * hw + uy * ec, cz + rz * hw + uz * ec)
    _left[#_left + 1] = lx; _left[#_left + 1] = ly; _left[#_left + 1] = lz
    _right[#_right + 1] = rpx; _right[#_right + 1] = rpy; _right[#_right + 1] = rpz
    if i < steps then
      local sx, sy, sz = p2w(cx, cy, cz)
      _spine[#_spine + 1] = sx; _spine[#_spine + 1] = sy; _spine[#_spine + 1] = sz
    end
  end
  clr(_poly)
  for i = 1, #_left do _poly[i] = _left[i] end
  for i = #_right - 2, 1, -3 do _poly[#_poly + 1] = _right[i]; _poly[#_poly + 1] = _right[i + 1]; _poly[#_poly + 1] = _right[i + 2] end
  local zb = zBias or 0.0
  polyFillStroke(_poly, fillHex, fillA, edgeCol, lw or 0.90, 0.92, zb, true)
  if #_spine >= 6 and maxW >= 11.0 then
    holo.polyline3d(_spine, "#ffffff", 0.44, 0.34, false, zb + 0.2, true)
  end
end

local function emitLeaf3D(ox, oy, oz, dx, dy, dz, len, w, arch, droop, twist, style, sp, phase)
  if style == 1 then
    local fx, fy, fz, rx, ry, rz, ux, uy, uz = makeBasis(dx * 0.25, 1.0, dz * 0.25, 0, 0, 1)
    local rad = len * 0.52; clr(_poly)
    for i = 0, 13 do
      local a = i * TAU / 14.0; local ca = max(0.0, cos(a))
      local cr = rad * (1.0 - (ca ^ 16) * 0.22 + 0.045 * sin(a * 6.0 + (phase or 0)))
      local cup = rad * 0.09
      local px, py, pz = p2w(ox + rx*cos(a)*cr + ux*sin(a)*cr + fx*cup,
                             oy + ry*cos(a)*cr + uy*sin(a)*cr + fy*cup,
                             oz + rz*cos(a)*cr + uz*sin(a)*cr + fz*cup)
      _poly[#_poly + 1] = px; _poly[#_poly + 1] = py; _poly[#_poly + 1] = pz
    end
    local cx, cy, cz = p2w(ox, oy, oz)
    polyFillStroke(_poly, sp.leafDark, 0.80, sp.leaf, 0.95, 0.90, 0.0, false)
    for i = 1, #_poly, 6 do
      holo.line3d(cx, cy, cz, lerp(cx, _poly[i], 0.86), lerp(cy, _poly[i + 1], 0.86), lerp(cz, _poly[i + 2], 0.86), "#b8fff0", 0.45, 0.45, true)
    end
    return
  end

  local fx, fy, fz, rx, ry, rz, ux, uy, uz = makeBasis(dx, dy, dz, 0, 1, 0)
  local steps = (style == 3) and 6 or 5
  clr(_left); clr(_right); clr(_spine)
  for i = 0, steps do
    local t = i / steps; local lift = sin(t * PI) * arch * len - t * t * droop * len
    local cx, cy, cz = ox + fx*(t*len) + ux*lift, oy + fy*(t*len) + uy*lift, oz + fz*(t*len) + uz*lift
    local tw = twist * t; local ct, st = cos(tw), sin(tw)
    local lx, ly, lz = rx*ct + ux*st, ry*ct + uy*st, rz*ct + uz*st
    local upx, upy, upz = ux*ct - rx*st, uy*ct - ry*st, uz*ct - rz*st
    local wf
    if style == 2 then wf = sin((t ^ 0.72) * PI) * (1.0 - 0.18 * t)
    elseif style == 3 then wf = sin((t ^ 0.58) * PI) * ((i > 0 and i < steps and i % 2 == 1) and 1.18 or 0.90)
    else wf = sin((t ^ 0.75) * PI) * (1.0 + 0.14 * sin(t * PI)) end
    local hw = w * 0.5 * wf; local fold = w * wf * ((style == 2) and 0.44 or 0.24)
    local lpx, lpy, lpz = p2w(cx - lx*hw + upx*fold, cy - ly*hw + upy*fold, cz - lz*hw + upz*fold)
    local rpx, rpy, rpz = p2w(cx + lx*hw + upx*fold, cy + ly*hw + upy*fold, cz + lz*hw + upz*fold)
    local spx, spy, spz = p2w(cx, cy, cz)
    _left[#_left + 1] = lpx; _left[#_left + 1] = lpy; _left[#_left + 1] = lpz
    _right[#_right + 1] = rpx; _right[#_right + 1] = rpy; _right[#_right + 1] = rpz
    _spine[#_spine + 1] = spx; _spine[#_spine + 1] = spy; _spine[#_spine + 1] = spz
  end
  if style == 2 then
    clr(_poly)
    for i = 1, #_left do _poly[i] = _left[i] end
    for i = #_spine - 2, 1, -3 do _poly[#_poly+1]=_spine[i]; _poly[#_poly+1]=_spine[i+1]; _poly[#_poly+1]=_spine[i+2] end
    polyFillStroke(_poly, sp.leafDark, 0.65, sp.leaf, 0.85, 0.80, 0.0, false)
    clr(_poly)
    for i = 1, #_right do _poly[i] = _right[i] end
    for i = #_spine - 2, 1, -3 do _poly[#_poly+1]=_spine[i]; _poly[#_poly+1]=_spine[i+1]; _poly[#_poly+1]=_spine[i+2] end
    polyFillStroke(_poly, sp.leaf, 0.24, "#a0ffef", 0.80, 0.84, 0.0, false)
  else
    clr(_poly)
    for i = 1, #_left do _poly[i] = _left[i] end
    for i = #_right - 2, 1, -3 do _poly[#_poly+1]=_right[i]; _poly[#_poly+1]=_right[i+1]; _poly[#_poly+1]=_right[i+2] end
    polyFillStroke(_poly, sp.leafDark, 0.62, sp.leaf, 0.92, 0.88, 0.0, false)
  end
  holo.polyline3d(_spine, "#c6ffec", 0.56, 0.65, false, 0.2, true)
end

local function drawBud(px, py, pz, dx, dy, dz, sz, sp, col1, col2)
  local fx, fy, fz, rx, ry, rz, ux, uy, uz = makeBasis(dx, dy, dz, 0, 1, 0)
  for k = 0, 2 do
    local a = k * TAU / 3.0; local ca, sa = cos(a), sin(a)
    emitPetal3D(px, py, pz, fx, fy, fz, rx*ca+ux*sa, ry*ca+uy*sa, rz*ca+uz*sa,
      ux*ca-rx*sa, uy*ca-ry*sa, uz*ca-rz*sa, sz, sz*0.56, 0.36, 0.28, -0.05, col1 or sp.petal, col2 or sp.petalAlt, 0.48, 0.80, 0.0, 0)
  end
end

-- ===== Species 1: Orchid =====
local function drawOrchidBloom(px, py, pz, fx, fy, fz, rad, sp)
  local open = night and 0.84 or 1.0
  local bx, by, bz, rx, ry, rz, ux, uy, uz = makeBasis(fx, fy, fz, 0, 1, 0)
  local function dir2d(ang, ft)
    return vnorm(rx*cos(ang)+ux*sin(ang)+bx*ft, ry*cos(ang)+uy*sin(ang)+by*ft, rz*cos(ang)+uz*sin(ang)+bz*ft)
  end
  for _, ang in ipairs({ PI * 0.5, PI * 1.18, PI * 1.82 }) do
    local pf1, pf2, pf3 = dir2d(ang, -0.22)
    local pr1, pr2, pr3 = vnorm(vcross(pf1, pf2, pf3, bx, by, bz))
    local pu1, pu2, pu3 = vnorm(vcross(pr1, pr2, pr3, pf1, pf2, pf3))
    emitPetal3D(px, py, pz, pf1, pf2, pf3, pr1, pr2, pr3, pu1, pu2, pu3, rad*0.96*open, rad*0.48*open, 0.14, 0.14, 0.18, sp.petal, sp.petal, 0.28, 0.82, -2.0, 0)
  end
  for side = -1, 1, 2 do
    local pf1, pf2, pf3 = dir2d(side > 0 and 0.14 or (PI - 0.14), 0.12)
    local pr1, pr2, pr3 = vnorm(vcross(pf1, pf2, pf3, bx, by, bz))
    local pu1, pu2, pu3 = vnorm(vcross(pr1, pr2, pr3, pf1, pf2, pf3))
    emitPetal3D(px, py, pz, pf1, pf2, pf3, pr1, pr2, pr3, pu1, pu2, pu3, rad*1.18*open, rad*1.02*open, 0.16, 0.18, 0.12, sp.petalAlt, sp.petalAlt, 0.36, 0.98, 0.8, 1)
  end
  local lf1, lf2, lf3 = vnorm(bx*0.84 - ux*0.54, by*0.84 - uy*0.54, bz*0.84 - uz*0.54)
  local lr1, lr2, lr3 = vnorm(vcross(lf1, lf2, lf3, ux, uy, uz))
  local lu1, lu2, lu3 = vnorm(vcross(lr1, lr2, lr3, lf1, lf2, lf3))
  emitPetal3D(px + bx*1.5, py + by*1.5, pz + bz*1.5, lf1, lf2, lf3, lr1, lr2, lr3, lu1, lu2, lu3, rad*0.91*open, rad*0.66*open, 0.42, 0.26, 0.34, sp.lip, sp.lip, 0.50, 1.0, 3.5, 2)
  local cx, cy, cz = p2w(px + bx*3.6, py + by*3.6, pz + bz*3.6)
  holo.dot3d(cx, cy, cz, 2.2, sp.core, 0.96)
end

local function buildOrchid(sp, sc, sway, bounce)
  local lc = (stageIdx == 1) and 3 or 5
  for i = 0, lc - 1 do
    local a = i * TAU / lc + 0.35
    emitLeaf3D(cos(a)*3.5, 2.0, sin(a)*3.5, cos(a), 0.32 + (i%2)*0.18 + sin(tNow*1.4+i)*0.04, sin(a),
      (36 + (i%2)*8)*sc, 17.5*sc, 0.48+bounce*0.08, 0.38, (i%2==0 and 1 or -1)*0.26, 0, sp, 0)
  end
  if stageIdx == 1 then return end
  local sp1 = holo.curve(0,-2,0, -6+sway*0.2,48*sc,-4, 19+sway*0.6,129*sc+bounce*3,12, 68+sway,73*sc+bounce*4,24, 8)
  emitStem(sp1, 2.0, 0.9, sp.stem)
  local sp2 = holo.curve(0,-2,0, 4+sway*0.15,38*sc,5, -28+sway*0.5,85*sc+bounce*2.5,-26, -43+sway*0.8,49*sc+bounce*3,-43, 7)
  emitStem(sp2, 1.8, 0.9, sp.stem)
  local function bloomAt(arr, idx, fx, fy, fz, r)
    local nx, ny, nz = arr[idx], arr[idx+1], arr[idx+2]
    local dx, dy, dz = vnorm(fx, fy, fz)
    local tx, ty, tz = nx + dx*5.5*sc, ny + dy*5.5*sc, nz + dz*5.5*sc
    local nwx, nwy, nwz = p2w(nx, ny, nz); local twx, twy, twz = p2w(tx, ty, tz)
    holo.line3d(nwx, nwy, nwz, twx, twy, twz, sp.stem, 0.85, 0.88, true)
    if stageIdx == 2 then drawBud(tx, ty, tz, dx, dy, dz, 10*sc, sp)
    else drawOrchidBloom(tx, ty, tz, dx, dy, dz, r*sc, sp) end
  end
  bloomAt(sp1, 10, 0.12, 0.22, 0.97, 20.0); bloomAt(sp1, 16, 0.26, 0.22, 0.94, 18.8); bloomAt(sp1, 22, 0.80, 0.10, 0.58, 13.5)
  bloomAt(sp2, 10, -0.72, 0.24, 0.66, 18.0); bloomAt(sp2, 19, -0.56, 0.28, -0.78, 15.0)
  drawBud(sp1[#sp1-2], sp1[#sp1-1], sp1[#sp1], 0.8, -0.5, 0.2, 9.5*sc, sp)
  drawBud(sp2[#sp2-2], sp2[#sp2-1], sp2[#sp2], -0.4, -0.5, -0.5, 9.0*sc, sp)
end

-- ===== Species 2: Lotus =====
local function drawLotusChalice(cx, cy, cz, rad, sp)
  local open = night and 0.76 or 1.0
  local ax, ay, az, rx, ry, rz, ux, uy, uz = makeBasis(0.08, 0.92, 0.38, 0, 0, 1)
  for _, rc in ipairs({
    { 8, 0.0, 1.28, 1.12, 0.56, 0.23, "#e93696", "#ff64b7" },
    { 8, PI/8, 0.89, 0.96, 0.49, 0.09, "#ff74c0", "#ffb2df" },
    { 6, 0.25, 0.52, 0.77, 0.38, -0.06, "#ffb0da", "#ffeaf8" },
  }) do
    for i = 0, rc[1] - 1 do
      local a = i * TAU / rc[1] + rc[2]
      local d1, d2, d3 = rx*cos(a)+ux*sin(a), ry*cos(a)+uy*sin(a), rz*cos(a)+uz*sin(a)
      local tilt = rc[3] * open
      local pf1, pf2, pf3 = vnorm(ax*cos(tilt)+d1*sin(tilt), ay*cos(tilt)+d2*sin(tilt), az*cos(tilt)+d3*sin(tilt))
      local pr1, pr2, pr3 = vnorm(vcross(ax, ay, az, d1, d2, d3))
      local pu1, pu2, pu3 = vnorm(vcross(pr1, pr2, pr3, pf1, pf2, pf3))
      emitPetal3D(cx+d1*2.2, cy+d2*2.2, cz+d3*2.2, pf1, pf2, pf3, pr1, pr2, pr3, pu1, pu2, pu3,
        rc[4]*rad, rc[5]*rad, 0.35, 0.24, rc[6], rc[7], rc[8], 0.44, 0.96, 0.0, 0)
    end
  end
  local ptx, pty, ptz = cx + ax*rad*0.53, cy + ay*rad*0.53, cz + az*rad*0.53
  clr(_poly)
  for i = 0, 11 do
    local a = i * TAU / 12.0; local d1, d2, d3 = rx*cos(a)+ux*sin(a), ry*cos(a)+uy*sin(a), rz*cos(a)+uz*sin(a)
    local bx, by, bz = ptx + d1*rad*0.15, pty + d2*rad*0.15, ptz + d3*rad*0.15
    local tx, ty, tz = bx + ax*rad*(0.16+(i%2)*0.05) + d1*rad*0.12, by + ay*rad*(0.16+(i%2)*0.05) + d2*rad*0.12, bz + az*rad*(0.16+(i%2)*0.05) + d3*rad*0.12
    local wx0, wy0, wz0 = p2w(bx, by, bz); local wx1, wy1, wz1 = p2w(tx, ty, tz)
    _poly[#_poly + 1] = wx0; _poly[#_poly + 1] = wy0; _poly[#_poly + 1] = wz0
    holo.line3d(wx0, wy0, wz0, wx1, wy1, wz1, sp.core, 0.55, 0.72, true)
  end
  polyFillStroke(_poly, "#573218", 0.94, "#ffcf55", 0.85, 0.94, 3.0, false)
  local px, py, pz = p2w(ptx, pty, ptz)
  holo.dot3d(px, py, pz, 3.0, sp.core, 0.94)
end

local function buildLotus(sp, sc, sway, bounce)
  local pads = { {0.16,53,6,64},{1.57,40,8,52},{3.00,54,6,62},{4.74,48,8,58} }
  local pc = (stageIdx == 1) and 3 or 4
  for i = 1, pc do
    local pd = pads[i]
    emitLeaf3D(cos(pd[1])*pd[2]*sc + sway*0.12, (pd[3]+3)*sc + sin(tNow*1.4+i) + bounce, sin(pd[1])*pd[2]*sc,
      cos(pd[1]), 0.1, sin(pd[1]), pd[4]*sc, 0, 0, 0, 0, 1, sp, i*1.3)
  end
  if stageIdx == 1 then return end
  local hx, hy, hz = sway*0.45, 93*sc+bounce*3, 2.0
  emitStem(holo.curve(0,-2,0, -3,32*sc,1, sway*0.2,65*sc,2, hx,hy,hz, 6), 2.35, 1.5, sp.stem)
  if stageIdx == 2 then drawBud(hx, hy, hz, 0, 0.92, 0.38, 22*sc, sp)
  else drawLotusChalice(hx, hy, hz, 39*sc, sp) end
  local bx, by, bz = 45*sc+sway*0.4, 54*sc+bounce*2.5, 17*sc
  emitStem(holo.curve(0,-2,0, 10,20*sc,4, 24*sc,40*sc,11*sc, bx,by,bz, 5), 1.55, 0.95, sp.stem)
  drawBud(bx, by, bz, 0.26, 0.94, 0.18, 23*sc, sp)
end

-- ===== Species 3: Sunflower (Vogel seeds batched via gfx.addDots — huge FPS win!) =====
local _sunSeedsPending = false
local _sunSeedData = { cx=0, cy=0, cz=0, discR=22, nx=0, ny=0, nz=1, rx=1, ry=0, rz=0, ux=0, uy=1, uz=0 }

local function drawSunflowerHead(cx, cy, cz, discR, sp)
  local open = night and 0.86 or 1.0
  local sr = sunAngle * D2R
  local nx, ny, nz, rx, ry, rz, ux, uy, uz = makeBasis(sin(sr)*0.38+0.14, 0.53, 0.84, 0, 1, 0)

  for i = 0, 9 do
    local a = i * TAU / 10.0; local d1, d2, d3 = rx*cos(a)+ux*sin(a), ry*cos(a)+uy*sin(a), rz*cos(a)+uz*sin(a)
    local pf1, pf2, pf3 = vnorm(d1*0.82 - nx*0.56, d2*0.82 - ny*0.56, d3*0.82 - nz*0.56)
    local pr1, pr2, pr3 = vnorm(vcross(pf1, pf2, pf3, nx, ny, nz))
    local pu1, pu2, pu3 = vnorm(vcross(pr1, pr2, pr3, pf1, pf2, pf3))
    emitPetal3D(cx-nx*2.5, cy-ny*2.5, cz-nz*2.5, pf1, pf2, pf3, pr1, pr2, pr3, pu1, pu2, pu3,
      discR*0.92, discR*0.44, 0.22, 0.20, 0.14, sp.leafDark, sp.leaf, 0.56, 0.78, -3.2, 3)
  end
  for ring = 1, 2 do
    local off = (ring == 2) and (PI / 10) or 0
    local len = discR * ((ring == 1) and 1.48 or 1.36) * open
    local w = discR * ((ring == 1) and 0.44 or 0.40)
    local fc = (ring == 1) and sp.lip or sp.petal
    local ec = (ring == 1) and sp.petal or sp.petalAlt
    for i = 0, 9 do
      local a = i * TAU / 10.0 + off
      local d1, d2, d3 = rx*cos(a)+ux*sin(a), ry*cos(a)+uy*sin(a), rz*cos(a)+uz*sin(a)
      local pf1, pf2, pf3 = vnorm(d1+nx*(ring==1 and -0.08 or 0.14), d2+ny*(ring==1 and -0.08 or 0.14), d3+nz*(ring==1 and -0.08 or 0.14))
      local pr1, pr2, pr3 = vnorm(vcross(pf1, pf2, pf3, nx, ny, nz))
      local pu1, pu2, pu3 = vnorm(vcross(pr1, pr2, pr3, pf1, pf2, pf3))
      emitPetal3D(cx+d1*discR*0.78, cy+d2*discR*0.78, cz+d3*discR*0.78,
        pf1, pf2, pf3, pr1, pr2, pr3, pu1, pu2, pu3, len, w, 0.14, 0.12, 0.18, fc, ec, 0.42, 0.90, ring == 1 and -0.9 or 0.5, 3)
    end
  end

  local frontFacing = (dirToCamZ(nx, ny, nz) >= -0.03)
  clr(_poly)
  for i = 0, 15 do
    local a = i * TAU / 16.0
    local px, py, pz = p2w(cx+rx*cos(a)*discR+ux*sin(a)*discR, cy+ry*cos(a)*discR+uy*sin(a)*discR, cz+rz*cos(a)*discR+uz*sin(a)*discR)
    _poly[#_poly + 1] = px; _poly[#_poly + 1] = py; _poly[#_poly + 1] = pz
  end
  local zb = frontFacing and 1.8 or -1.8
  polyFillStroke(_poly, frontFacing and "#261006" or "#103a20", 0.94, frontFacing and "#ffaa46" or sp.leaf, 1.05, 0.94, zb, false)
  if frontFacing then
    _sunSeedsPending = true
    local d = _sunSeedData
    d.cx, d.cy, d.cz, d.discR = cx, cy, cz, discR
    d.nx, d.ny, d.nz, d.rx, d.ry, d.rz, d.ux, d.uy, d.uz = nx, ny, nz, rx, ry, rz, ux, uy, uz
  else
    _sunSeedsPending = false
    local pcx, pcy, pcz = p2w(cx, cy, cz)
    for i = 1, #_poly, 9 do holo.line3d(pcx, pcy, pcz, _poly[i], _poly[i + 1], _poly[i + 2], sp.leaf, 0.55, 0.55, true) end
  end
end

local function buildSunflower(sp, sc, sway, bounce)
  _sunSeedsPending = false
  local tx, ty, tz = sway*0.5, 83*sc+bounce*2.5, 2.0
  local stalk = holo.curve(0,-3,0, -4+sway*0.15,28*sc,-2, 4+sway*0.45,58*sc,3, tx,ty,tz, 7)
  emitStem(stalk, 4.5, 2.8, sp.stem, "#c8ffba")
  local lc = (stageIdx == 1) and 3 or 5
  for i = 0, lc - 1 do
    local u = 0.18 + i * 0.145; local ni = 1 + floor(u * 6) * 3
    local nx, ny, nz = stalk[ni], stalk[ni+1], stalk[ni+2]
    local a = i * GOLDEN_ANGLE + 0.45; local ls = (1.16 - i * 0.08) * sc
    local px, py, pz = p2w(nx, ny, nz); local ex, ey, ez = p2w(nx + cos(a)*11*sc, ny + 2, nz + sin(a)*11*sc)
    holo.line3d(px, py, pz, ex, ey, ez, sp.stem, 1.15, 0.90, true)
    emitLeaf3D(nx + cos(a)*11*sc, ny + 2, nz + sin(a)*11*sc, cos(a), 0.22 - i*0.02 + sin(tNow*1.5+i)*0.04, sin(a),
      39*ls, 33*ls, 0.25+bounce*0.06, 0.26, (i%2==0 and 1 or -1)*0.22, 3, sp, 0)
  end
  if stageIdx == 1 then return end
  if stageIdx == 2 then drawBud(tx, ty + 3, tz + 3, 0.14, 0.53, 0.84, 18*sc, sp, sp.leaf, sp.petal)
  else drawSunflowerHead(tx, ty + 3, tz + 3, 22*sc, sp) end
end

-- ===== Species 4: Tulip =====
local function drawTulipGoblet(bx, by, bz, ax, ay, az, hLen, sp, closedBud)
  local open = closedBud and 0.56 or (night and 0.82 or 1.0)
  local fx, fy, fz, rx, ry, rz, ux, uy, uz = makeBasis(ax, ay, az, 0, 0, 1)
  if not closedBud then
    local bwx, bwy, bwz = p2w(bx, by, bz)
    local pwx, pwy, pwz = p2w(bx + fx*hLen*0.66, by + fy*hLen*0.66, bz + fz*hLen*0.66)
    holo.line3d(bwx, bwy, bwz, pwx, pwy, pwz, "#ffe89a", 0.85, 0.72, true)
    for i = 0, 5 do
      local a = i * TAU / 6.0; local d1, d2, d3 = rx*cos(a)+ux*sin(a), ry*cos(a)+uy*sin(a), rz*cos(a)+uz*sin(a)
      local sx, sy, sz = p2w(bx + fx*hLen*0.62 + d1*hLen*0.16, by + fy*hLen*0.62 + d2*hLen*0.16, bz + fz*hLen*0.62 + d3*hLen*0.16)
      holo.line3d(bwx, bwy, bwz, sx, sy, sz, "#ffd976", 0.48, 0.56, true)
    end
    holo.dot3d(pwx, pwy, pwz, 1.8, "#ffffff", 0.92)
  end
  local prof = { {0,0.07,0.30},{0.22,0.25,0.55},{0.53,0.40,0.57},{0.80,0.39,0.53},{0.94,0.33,0.38},{1,0.29,0} }
  for i = 0, 5 do
    local a = i * TAU / 6.0; local inner = (i % 2 == 1)
    local ht = hLen * (inner and 0.95 or 1.0); local half = closedBud and 0.82 or 1.0
    local function pt(t, rad, ang)
      local r = rad * hLen * open * (inner and 0.91 or 1.0)
      local d1, d2, d3 = rx*cos(ang)+ux*sin(ang), ry*cos(ang)+uy*sin(ang), rz*cos(ang)+uz*sin(ang)
      return p2w(bx+fx*t*ht+d1*r, by+fy*t*ht+d2*r, bz+fz*t*ht+d3*r)
    end
    clr(_poly); clr(_spine)
    for k = 1, 6 do
      local pr = prof[k]
      local lx, ly, lz = pt(pr[1], pr[2]*0.94, a - pr[3]*half)
      _poly[#_poly+1]=lx; _poly[#_poly+1]=ly; _poly[#_poly+1]=lz
      local sx, sy, sz = pt(pr[1], pr[2], a); _spine[#_spine+1]=sx; _spine[#_spine+1]=sy; _spine[#_spine+1]=sz
    end
    for k = 5, 1, -1 do
      local pr = prof[k]; local rpx, rpy, rpz = pt(pr[1], pr[2]*0.94, a + pr[3]*half)
      _poly[#_poly+1]=rpx; _poly[#_poly+1]=rpy; _poly[#_poly+1]=rpz
    end
    polyFillStroke(_poly, inner and "#5549af" or "#8057dc", 0.54, inner and "#a8efff" or "#c8a7ff", 1.02, 0.94, 0.0, true)
    holo.polyline3d(_spine, inner and sp.petalAlt or "#bbbfff", 0.62, 0.72, false, 0.2, true)
  end
end

local function buildTulip(sp, sc, sway, bounce)
  local lc = (stageIdx == 1) and 4 or 6
  for i = 0, lc - 1 do
    local a = i * TAU / lc + 0.28; local spread = 0.28 + (i % 2) * 0.14
    emitLeaf3D(cos(a)*5.5, -1, sin(a)*5.5, cos(a)*spread, 0.94, sin(a)*spread,
      (45 + (i%3)*8)*sc, 15.5*sc, 0.16 + sin(tNow*1.2+i)*0.03, 0.24 + bounce*0.04, (i%2==0 and 1 or -1)*0.32, 2, sp, 0)
  end
  if stageIdx == 1 then return end
  for _, tp in ipairs({
    { {sway*0.5,66*sc+bounce*3,-11*sc}, {-2,26*sc,-2}, {sway*0.25,54*sc,-4*sc}, {0.06,0.97,0.20}, 31*sc },
    { {-27*sc+sway*0.4,45*sc+bounce*2.4,14*sc}, {-8,22*sc,5}, {-19*sc,33*sc,12*sc}, {-0.30,0.93,0.20}, 26.5*sc },
    { {25*sc+sway*0.45,55*sc+bounce*2.2,17*sc}, {8,20*sc,4}, {21*sc,39*sc,11*sc}, {0.32,0.92,0.18}, 25.5*sc },
  }) do
    emitStem(holo.curve(0,-2,0, tp[2][1],tp[2][2],tp[2][3], tp[3][1],tp[3][2],tp[3][3], tp[1][1],tp[1][2],tp[1][3], 6), 2.0, 1.35, sp.stem, "#b8fff2")
    drawTulipGoblet(tp[1][1], tp[1][2], tp[1][3], tp[4][1], tp[4][2], tp[4][3], tp[5], sp, stageIdx == 2)
  end
end

-- ===== Vessels: Planters & Ribbed Glass Terrarium (1:1 radial Fresnel & soil gradient!) =====
local function emitPlanter(pl, sp)
  local segs = pl.sides
  local rings = {}
  for ri = 1, #pl.rows do
    local y, r0 = pl.rows[ri][1], pl.rows[ri][2]
    local ring = {}
    for i = 0, segs do
      local a = i * TAU / segs; local r = r0 * (1.0 - pl.flut * cos(a * pl.sides))
      local wx, wy, wz = p2w(r * cos(a), y, r * sin(a))
      ring[i + 1] = { wx, wy, wz }
    end
    rings[ri] = ring
  end
  local lastR = #pl.rows
  for side = 1, segs do
    local p1, p2 = rings[1][side], rings[1][side + 1]
    local r1, r2 = rings[2][side], rings[2][side + 1]
    local b1, b2 = rings[lastR][side], rings[lastR][side + 1]
    local a = (side - 0.5) * TAU / segs
    local near = (sin(a) * camCosY - cos(a) * camSinY >= 0)
    local panel = { p1[1],p1[2],p1[3], p2[1],p2[2],p2[3], b2[1],b2[2],b2[3], b1[1],b1[2],b1[3] }
    polyFillStroke(panel, pl.face, near and 0.62 or 0.28, pl.edge, near and 0.85 or 0.52, near and 0.64 or 0.26, near and 2.0 or -18.0, false)
    holo.line3d(p1[1],p1[2],p1[3], p2[1],p2[2],p2[3], pl.accent, near and 1.15 or 0.72, near and 0.88 or 0.42, true)
    holo.line3d(r1[1],r1[2],r1[3], r2[1],r2[2],r2[3], pl.accent, near and 0.90 or 0.58, near and 0.74 or 0.34, true)
  end
  clr(_poly)
  for i = 0, 15 do
    local a = i * TAU / 16.0
    local wx, wy, wz = p2w(pl.inside * cos(a), sp.surfaceY, pl.inside * sin(a))
    _poly[#_poly + 1] = wx; _poly[#_poly + 1] = wy; _poly[#_poly + 1] = wz
  end
  polyFillStroke(_poly, pl.isWater and "#083449" or "#19121a", 0.85, pl.edge, 0.62, 0.58, -8.0, false)
  if pl.isWater then
    for i = 0, 2 do
      local rad = (15.0 + i * 17.0 + sin(tNow * 1.7 - i) * 1.8) * camPop
      local _, wy, _ = p2w(0, sp.surfaceY + 0.2, 0)
      holo.ring3d(0, wy, 0, rad, rad, 0, 0, 0, "#60ebff", 0.62, 0.46 - i * 0.07)
    end
  end
end

-- Exact 1:1 floor glow + radial Fresnel glass body + vertical soil gradient (drawn behind queue!)
local function drawTerrariumBackGradients(dry)
  local bx, by = holo.project(v2w(0, -56, 0))
  gfx.save(); gfx.translate(bx, by + 3.0); gfx.scale(1.0, 9.5 / 46.0)
  local fg = gfx.radialGrad(0, 0, 3.0, 0, 0, 48.0, {
    { 0.00, "rgba(110,240,214,0.24)" }, { 0.55, "rgba(255,212,128,0.09)" }, { 1.00, "rgba(0,0,0,0)" }
  })
  gfx.circle(0, 0, 46.0, true, fg, 1.0, 1.0); gfx.restore()

  -- Glass silhouette radial Fresnel gradient
  clr(_poly)
  for i = 1, #POT_PROF do local sx, sy = holo.project(v2w(-POT_PROF[i][2], POT_PROF[i][1], 0)); _poly[#_poly+1]=sx; _poly[#_poly+1]=sy end
  for i = #POT_PROF, 1, -1 do local sx, sy = holo.project(v2w(POT_PROF[i][2], POT_PROF[i][1], 0)); _poly[#_poly+1]=sx; _poly[#_poly+1]=sy end
  local cx, cy = holo.project(v2w(0, -26, 0))
  local bg = gfx.radialGrad(cx - 14, cy - 10, 4, cx, cy, 52, {
    { 0.00, "rgba(130,248,228,0.14)" }, { 0.55, "rgba(32,130,118,0.11)" },
    { 0.90, "rgba(14,52,54,0.22)" }, { 1.00, "rgba(110,240,220,0.24)" }
  })
  gfx.beginPath(); gfx.moveTo(_poly[1], _poly[2])
  for i = 3, #_poly, 2 do gfx.lineTo(_poly[i], _poly[i + 1]) end
  gfx.closePath(); gfx.fill(bg, 1.0)

  -- Vertical linear soil gradient
  local soilRows = { {-21.5,39.2},{-31.5,40.5},{-41.0,36.2},{-49.0,27.6},{-52.8,20.0} }
  clr(_poly)
  for i = 1, 5 do local sx, sy = holo.project(v2w(-soilRows[i][2], soilRows[i][1], 0)); _poly[#_poly+1]=sx; _poly[#_poly+1]=sy end
  for i = 5, 1, -1 do local sx, sy = holo.project(v2w(soilRows[i][2], soilRows[i][1], 0)); _poly[#_poly+1]=sx; _poly[#_poly+1]=sy end
  local _, ty = holo.project(v2w(0, -21, 0)); local _, botY = holo.project(v2w(0, -53, 0))
  local sg = gfx.linearGrad(0, ty, 0, botY, {
    { 0.00, dry > 0.45 and "rgba(204,146,72,0.34)" or "rgba(48,170,114,0.30)" },
    { 0.45, "rgba(138,96,48,0.34)" }, { 1.00, "rgba(62,42,22,0.46)" }
  })
  gfx.beginPath(); gfx.moveTo(_poly[1], _poly[2])
  for i = 3, #_poly, 2 do gfx.lineTo(_poly[i], _poly[i + 1]) end
  gfx.closePath(); gfx.fill(sg, 1.0)
end

local function emitGlassTerrarium(sp)
  local dry = clamp(1.0 - moisture / 75.0, 0.0, 1.0)
  drawTerrariumBackGradients(dry)

  local _, py1, _ = v2w(0, -59, 0)
  holo.ring3d(0, py1, 0, 23 * camPop, 23 * camPop, 0, 0, 0, "#68e8cf", 0.65, 0.24)

  clr(_poly)
  for i = 0, 15 do
    local a = i * TAU / 16.0
    local wx, wy, wz = p2w(cos(a) * 38.5, -21.5, sin(a) * 38.5)
    _poly[#_poly+1] = wx; _poly[#_poly+1] = wy; _poly[#_poly+1] = wz
  end
  polyFillStroke(_poly, (dry > 0.45) and "#8a6030" or "#267050", 0.44, (dry > 0.45) and "#e6b86a" or "#64e8b0", 0.65, 0.56, -14.0, false)

  for pass = 0, 1 do
    local wantFront = (pass == 1); local seg = {}
    for i = 0, 18 do
      local th = i * TAU / 18.0; local yw = -35.5 + sin(th * 3.0 + 0.6) * 3.4
      local r = potRadiusAt(yw) * 0.92; local wx, wy, wz = p2w(cos(th) * r, yw, sin(th) * r)
      if (wz >= 0) == wantFront then seg[#seg+1]=wx; seg[#seg+1]=wy; seg[#seg+1]=wz
      elseif #seg >= 6 then holo.polyline3d(seg, "#ffd172", wantFront and 1.05 or 0.65, wantFront and 0.78 or 0.25, false, wantFront and 14.0 or -16.0, true); seg = {} end
    end
    if #seg >= 6 then holo.polyline3d(seg, "#ffd172", wantFront and 1.05 or 0.65, wantFront and 0.78 or 0.25, false, wantFront and 14.0 or -16.0, true) end
  end

  for _, rt in ipairs(ROOTS) do
    clr(_poly); clr(_left)
    for s = 0, 4 do
      local u = s / 4.0; local r = (u ^ 0.85) * rt[2]; local tw = rt[1] + sin(u * 4.5 + rt[1]) * 0.24
      local y = lerp(-2.0, rt[3], u); local wx, wy, wz = p2w(cos(tw) * r, y, sin(tw) * r)
      _poly[#_poly+1]=wx; _poly[#_poly+1]=wy; _poly[#_poly+1]=wz
      if u >= rt[4] then
        local fu = (u - rt[4]) / (1.0 - rt[4]); local fa = tw + 0.42 * fu; local fr = r + fu * 7.5
        local fx, fy, fz = p2w(cos(fa) * fr, y - fu * 3.5, sin(fa) * fr)
        _left[#_left+1]=fx; _left[#_left+1]=fy; _left[#_left+1]=fz
      end
    end
    holo.polyline3d(_poly, "#ffe086", 0.88, 0.72, false, -10.0, true)
    if #_left >= 6 then holo.polyline3d(_left, "#ffd170", 0.56, 0.56, false, -10.0, true) end
  end

  for _, rc in ipairs({ {3,"#9efbe8",1.10,0.88}, {0.4,"#74ebd4",0.70,0.52}, {-12,"#5be2c6",0.52,0.34}, {-27.5,"#5ee4ca",0.55,0.35}, {-54,"#86f2dc",0.92,0.72} }) do
    local rr = potRadiusAt(rc[1]) * camPop; local _, wy, _ = v2w(0, rc[1], 0)
    holo.ring3d(0, wy, 0, rr, rr, 0, 0, 0, rc[2], rc[3], rc[4])
  end
  for k = 0, RIB_COUNT - 1 do
    local th = k * TAU / RIB_COUNT; local midR = flutedR(-27.0, th)
    local _, _, mz = p2w(cos(th) * midR, -27.0, sin(th) * midR); local front = (mz >= 0)
    clr(_poly)
    for s = 0, 4 do
      local y = lerp(2.5, -53.8, s / 4.0); local r = flutedR(y, th)
      local wx, wy, wz = p2w(cos(th) * r, y, sin(th) * r); _poly[#_poly+1]=wx; _poly[#_poly+1]=wy; _poly[#_poly+1]=wz
    end
    holo.polyline3d(_poly, front and "#a8fff0" or "#6cead0", front and 0.72 or 0.42, front and 0.46 or 0.16, false, front and 16.0 or -22.0, true)
  end
  holo.bspline3d({ -22,-6,18, -34,-18,22, -35,-33,21, -24,-46,16 }, "#e6fffb", false, nil, 1.35, 0.48, 17.0)
  holo.bspline3d({  23,-8,17,  34,-21,20,  32,-36,19,  22,-47,15 }, "#baf8ef", false, nil, 0.85, 0.28, 17.0)
end

local function emitKettle()
  if kettleAlpha <= 0.02 then return end
  local bob = sin(tNow * 5.2) * 1.5
  local tiltDeg = (-0.56 + sin(tNow * 3.8) * 0.05) * R2D
  local ax, ay, az = -64.0, 106.0 + bob, 6.0
  holo.loft({
    ax-9.8, ay, az, 6.4, 6.4, ax-7.6, ay, az, 8.8, 8.8, ax, ay, az, 9.4, 9.4,
    ax+7.4, ay, az, 7.5, 7.5, ax+9.6, ay, az, 4.8, 4.8,
  }, "#062530", "#5cf2ff", "#86f9ff", "#48d8f0", 0.84 * kettleAlpha, 1, 6.0, 0.0, 0.0, tiltDeg, ax, ay, az)
  local ct, st = cos(tiltDeg * D2R), sin(tiltDeg * D2R)
  local function ml(lx, ly, lz) return ax + lx*ct - ly*st, ay + lx*st + ly*ct, az + lz end
  local s1,s2,s3=ml(8,-3.8,0); local s4,s5,s6=ml(18,-0.5,0); local s7,s8,s9=ml(30.5,8,0)
  holo.tube({ s1,s2,s3, s4,s5,s6, s7,s8,s9 }, 2.7, 1.45, "#062530", "#5cf2ff", "#86f9ff", "#48d8f0", 0.86*kettleAlpha, 2, 6.5)
  local h1,h2,h3=ml(-3.2,8.2,0); local h4,h5,h6=ml(-14,12,0); local h7,h8,h9=ml(-9.5,-3,0)
  holo.tube({ h1,h2,h3, h4,h5,h6, h7,h8,h9 }, 1.35, 1.35, "#062530", "#5cf2ff", "#86f9ff", "#48d8f0", 0.78*kettleAlpha, 0, 5.8)
  holo.dot3d(s7, s8, s9, 2.5, "#aefcff", 0.94 * kettleAlpha)
end

local function emitButterfly()
  local bx, by, bz, rx, ry, rz, ux, uy, uz = makeBasis(cos(bf.yaw), bf.pitch, sin(bf.yaw), 0, 1, 0)
  local flap = sin(bf.ph) * 0.92 + 0.18; local cf, sf = cos(flap), sin(flap)
  for side = -1, 1, 2 do
    local wx, wy, wz = rx*side*cf + ux*sf, ry*side*cf + uy*sf, rz*side*cf + uz*sf
    local function wp(al, sp) return bf.x + bx*al + wx*sp, bf.y + by*al + wy*sp, bf.z + bz*al + wz*sp end
    local x1,y1,z1=wp(1.2,0.3); local x2,y2,z2=wp(6.5,4.8); local x3,y3,z3=wp(5.8,9.6)
    local x4,y4,z4=wp(1.4,9.0); local x5,y5,z5=wp(-1.2,4.5); local x6,y6,z6=wp(-4.8,6.4); local x7,y7,z7=wp(-6.6,3.6)
    polyFillStroke({ x1,y1,z1, x2,y2,z2, x3,y3,z3, x4,y4,z4, x5,y5,z5 }, "#165066", 0.56, "#7ef6ff", 0.85, 0.90, 2.0, false)
    polyFillStroke({ x1,y1,z1, x5,y5,z5, x6,y6,z6, x7,y7,z7 }, "#1d3b66", 0.48, "#9ceeff", 0.72, 0.82, 1.9, false)
    local va1,va2,va3=wp(0.8,0.6); local vb1,vb2,vb3=wp(4.4,6.8); holo.line3d(va1,va2,va3, vb1,vb2,vb3, "#d8fbff", 0.45, 0.62, true)
    local vc1,vc2,vc3=wp(-0.5,0.6); local vd1,vd2,vd3=wp(-3.8,4.6); holo.line3d(vc1,vc2,vc3, vd1,vd2,vd3, "#d8fbff", 0.45, 0.62, true)
  end
  local hx, hy, hz = bf.x + bx*4.2, bf.y + by*4.2, bf.z + bz*4.2
  holo.line3d(bf.x-bx*4.5, bf.y-by*4.5, bf.z-bz*4.5, hx, hy, hz, "#d4fdff", 1.1, 0.95, true)
  holo.line3d(hx, hy, hz, hx+bx*2.8-rx*1.6+ux*1.4, hy+by*2.8-ry*1.6+uy*1.4, hz+bz*2.8-rz*1.6+uz*1.4, "#8ef5ff", 0.5, 0.78, true)
  holo.line3d(hx, hy, hz, hx+bx*2.8+rx*1.6+ux*1.4, hy+by*2.8+ry*1.6+uy*1.4, hz+bz*2.8+rz*1.6+uz*1.4, "#8ef5ff", 0.5, 0.78, true)
end

local function drawConservatoryFrame(isNight)
  gfx.clear()
  local col = isNight and "#4094b2" or "#40baa8"
  gfx.beginPath()
  for _, r in ipairs({ 72.0, 62.0 }) do
    gfx.moveTo(160 - r, 212); gfx.lineTo(160 - r, 96); gfx.arcPath(160, 96, r, PI, 0, false); gfx.lineTo(160 + r, 212)
  end
  for i = 1, 5 do
    local a = PI + i * PI / 6.0
    gfx.moveTo(160 + cos(a) * 62, 96 + sin(a) * 62); gfx.lineTo(160 + cos(a) * 72, 96 + sin(a) * 72)
  end
  for _, mx in ipairs({ 28, 58, 262, 292 }) do gfx.moveTo(mx, 18); gfx.lineTo(mx, 212) end
  for _, ry in ipairs({ 66, 136, 190, 212 }) do gfx.moveTo(16, ry); gfx.lineTo(304, ry) end
  gfx.stroke(col, 0.75, 0.16)
end

function render(inp)
  local sp = SPECIES[speciesIdx]
  local mirrored = inp and inp.mirror
  local cacheKey = night and 202 or 101

  gfx.save()
  if mirrored then
    gfx.translate(0, H); gfx.scale(1, -1)
    drawConservatoryFrame(night)
  elseif not (gfx.bgCache and gfx.bgCache(cacheKey)) then
    drawConservatoryFrame(night)
    if gfx.bgSave then gfx.bgSave(cacheKey) end
  end

  if not night then
    local sr = sunAngle * D2R; local srcX, srcY = 160 + sin(sr) * 44, 30; local x1 = 160 - sin(sr) * 24
    local ba = 0.07 + 0.14 * sunBoost
    local lg = gfx.linearGrad(srcX, srcY, x1, 182, { {0, "#ffe28a"}, {0.65, "#6ef0c6"}, {1, "rgba(0,0,0,0)"} })
    gfx.poly({ srcX-12, srcY, srcX+12, srcY, x1+32, 182, x1-32, 182 }, true, true, lg, 1.0, ba)
    gfx.glowDot(srcX, srcY, 3.2 + sunBoost * 1.8, "#ffe89c", 0.48 + 0.42 * sunBoost)
  else
    clr(_dots)
    for i = 0, 15 do
      local sx = (i * 53 + 23) % 300 + 10
      local sy = (i * 29 + 11) % 72 + 10
      local a = 0.22 + 0.35 * (0.5 + 0.5 * sin(tNow * 2.2 + i * 1.9))
      _dots[#_dots+1]=sx; _dots[#_dots+1]=mirrored and (H - sy) or sy; _dots[#_dots+1]=0xcceeff; _dots[#_dots+1]=a
    end
    gfx.addDots(_dots, 0xcceeff, 0.85, 1.0, 4)
    local h = (inp and inp.hour or 22) + (inp and inp.minute or 0) / 60.0 + (inp and inp.second or 0) / 3600.0
    local nightU = ((h + 6.0) % 24.0) / 12.0; if nightU > 1.0 then nightU = 0.5 end
    holo.moon(44.0 + nightU * 232.0, 56.0 - sin(nightU * PI) * 30.0, 11.0, inp and inp.unix or 0, "#d8f0ff")
  end

  gfx.beginPath()
  for _, v in ipairs({ {24, 86, 0.3}, {46, 62, 1.7} }) do
    local sw = sin(tNow * 1.05 + v[3]) * 2.8
    gfx.moveTo(v[1], 6); gfx.lineTo(v[1] + sw * 0.65, 6 + v[2] * 0.5); gfx.lineTo(v[1] + sw, 6 + v[2])
    local k = 0
    for y = 18, 6 + v[2] - 1, 13 do
      local lx = v[1] + sw * ((y - 6) / v[2]); local side = (k % 2 == 0) and 1.0 or -1.0
      gfx.moveTo(lx, y); gfx.lineTo(lx + side*4.2, y - 3.0); gfx.lineTo(lx + side*8.0, y); gfx.lineTo(lx + side*4.5, y + 3.2); gfx.lineTo(lx, y)
      k = k + 1
    end
  end
  gfx.stroke("#52e4b4", 0.72, 0.34)

  local fSway = sin(tNow * 0.9 + 2.1) * 2.4
  gfx.beginPath()
  gfx.moveTo(300, 8); gfx.lineTo(276 + fSway * 0.5, 38); gfx.lineTo(256 + fSway, 74)
  for i = 1, 7 do
    local u = i / 8.0; local fx, fy, sz = lerp(300, 256 + fSway, u), lerp(8, 74, u), (1.0 - u * 0.52) * 11.0
    gfx.moveTo(fx, fy); gfx.lineTo(fx - sz, fy - sz * 0.12); gfx.moveTo(fx, fy); gfx.lineTo(fx + sz * 0.35, fy + sz * 0.85)
  end
  gfx.stroke("#4ee0b6", 0.72, 0.32)

  local sw2 = swapAnim * swapAnim; local u = 1.0 - swapAnim
  camPop = 1.0 - 0.23 * (sw2 * sw2) + 0.26 * sin(PI * swapAnim) * (u * u)
  camCosY, camSinY = cos(rotY), sin(rotY)
  camCosP, camSinP = cos(tiltX), sin(tiltX)
  camYOff = 0.0
  _sunSeedsPending = false

  holo.camera(0.0, tiltX * R2D, 0.0, 285.0, 285.0, 160.0, 148.0, 0.0, 0.0)
  if sp.planter > 0 then emitPlanter(PLANTERS[sp.planter], sp)
  else emitGlassTerrarium(sp) end

  for i = 1, #ripples do
    local rp = ripples[i]; local prog = rp.age / rp.maxAge; local rr = (3.0 + prog * 18.0) * camPop
    local wx, wy, wz = p2w(rp.x, sp.surfaceY + 0.3, rp.z)
    holo.ring3d(wx, wy, wz, rr, rr, 0, 0, 0, "#9cf8ff", 0.82, (1.0 - prog) * 0.78)
  end

  camYOff = (sp.planter > 0) and sp.surfaceY or 0.0
  local scale = (stageIdx == 1) and 0.50 or ((stageIdx == 2) and 0.82 or 1.0)
  local sway = (sunAngle / 42.0) * 4.2 + sin(tNow * 1.15) * 0.95
  local bounce = sin(tNow * 8.0) * leafBounce * 1.5

  if stageIdx == 0 then
    local sy = (sp.planter > 0) and 4.0 or -14.0; local wx, wy, wz = p2w(0, sy, 0)
    holo.orb3d(wx, wy, wz, 5.8, 4.0, 4.4, "#0c2b24", sp.leaf, sp.leaf, sp.core, 0, 0)
    holo.ring3d(wx, wy, wz, 11.0 + sin(tNow * 3.5) * 2.5, 11.0 + sin(tNow * 3.5) * 2.5, 0, 0, 0, sp.core, 0.72, 0.62)
  elseif speciesIdx == 2 then buildLotus(sp, scale, sway, bounce)
  elseif speciesIdx == 3 then buildSunflower(sp, scale, sway, bounce)
  elseif speciesIdx == 4 then buildTulip(sp, scale, sway, bounce)
  else buildOrchid(sp, scale, sway, bounce) end

  emitKettle()
  emitButterfly()
  holo.flush()

  -- Crisp 2D mossy pebbles (fast ellipses instead of 9 holo.dot3d queue items!)
  if sp.planter == 0 then
    camYOff = 0.0
    local dry = clamp(1.0 - moisture / 75.0, 0.0, 1.0)
    local pFill = (dry > 0.5) and "#242012" or "#0e2e28"
    local pRim  = (dry > 0.5) and "#e0cf84" or "#7ef2be"
    for i = 1, #PEBBLES do
      local pb = PEBBLES[i]; local sx, sy, sc = holo.project(p2w(pb[1], pb[2], pb[3]))
      gfx.ellipse(sx, sy, pb[4] * sc, pb[5] * 0.72 * sc, 0.0, true, pFill, 0.7, 0.72)
      gfx.ellipse(sx, sy, pb[4] * sc, pb[5] * 0.72 * sc, 0.0, false, pRim, 0.7, 0.62)
    end
  end

  -- 89 Vogel Fibonacci sunflower seeds batched into 1 single gfx.addDots call (instant 3x FPS!)
  if _sunSeedsPending then
    camYOff = sp.surfaceY
    local d = _sunSeedData; clr(_dots)
    for i = 1, 89 do
      local frac = i / 89.0; local r = sqrt(frac) * d.discR * 0.92; local th = i * GOLDEN_ANGLE
      local lift = d.discR * 0.34 * cos((r / d.discR) * PI * 0.5)
      local sx, sy = holo.project(p2w(d.cx + d.rx*cos(th)*r + d.ux*sin(th)*r + d.nx*lift,
                                      d.cy + d.ry*cos(th)*r + d.uy*sin(th)*r + d.ny*lift,
                                      d.cz + d.rz*cos(th)*r + d.uz*sin(th)*r + d.nz*lift))
      local col = (frac < 0.28) and 0xff762e or ((frac < 0.72) and 0xffb83c or 0xffe878)
      _dots[#_dots+1]=sx; _dots[#_dots+1]=mirrored and (H - sy) or sy; _dots[#_dots+1]=col; _dots[#_dots+1]=lerp(0.76, 1.0, frac)
    end
    gfx.addDots(_dots, 0xffb83c, 1.05, 1.0, 4)
  end

  -- Batch pollen, spores & swap burst into 1 single gfx.addDots call (mirror-safe!)
  clr(_dots)
  if swapAnim > 0.0 then
    local t = 1.0 - swapAnim; local al = sin(PI * t) * (1.0 - t)
    for i = 0, 15 do
      local a = i * GOLDEN_ANGLE; local r = 25.0 + t * (47.0 + (i % 4) * 8.0)
      local sx, sy = holo.project(cos(a) * r, 19.0 + (i % 9) * 8.0 + t * 23.0, sin(a) * r)
      _dots[#_dots+1]=sx; _dots[#_dots+1]=mirrored and (H - sy) or sy; _dots[#_dots+1]=0xffe98a; _dots[#_dots+1]=al
    end
  end
  for i = 1, #pollen do
    local p = pollen[i]; local sx, sy = holo.project(p.x, p.y, p.z)
    local pulse = (0.35 + 0.65 * (0.5 + 0.5 * sin(tNow * 2.8 + p.ph))) * 0.85
    _dots[#_dots+1]=sx; _dots[#_dots+1]=mirrored and (H - sy) or sy
    _dots[#_dots+1]=(night and p.ph > 3.1) and 0x8ceeff or 0xffe896; _dots[#_dots+1]=pulse
  end
  for i = 1, #spores do
    local s = spores[i]; local sx, sy = holo.project(s.x, s.y, s.z)
    local al = clamp(s.life / max(0.2, s.maxLife * 0.45), 0.0, 1.0) * 0.92
    _dots[#_dots+1]=sx; _dots[#_dots+1]=mirrored and (H - sy) or sy; _dots[#_dots+1]=s.col; _dots[#_dots+1]=al
  end
  if #_dots >= 4 then gfx.addDots(_dots, 0xffe896, 1.25, 1.0, 4) end

  -- Teardrop water droplets
  for i = 1, #drops do
    local d = drops[i]; local px, py, sc = holo.project(d.x, d.y, d.z); local r = d.r * sc
    gfx.beginPath()
    gfx.moveTo(px, py - r * 2.1)
    gfx.quadTo(px + r * 1.05, py, px, py + r)
    gfx.quadTo(px - r * 1.05, py, px, py - r * 2.1)
    gfx.fill("#72f0ff", 0.34); gfx.stroke("#7cf2ff", 0.85, 0.92)
    gfx.glowDot(px - r * 0.25, py + r * 0.1, r * 0.28, "#e8ffff", 0.90)
  end

  -- Tumbling elliptical falling petals
  for i = 1, #petals do
    local pk = petals[i]; local px, py, sc = holo.project(pk.x, pk.y, pk.z)
    local al = clamp(pk.life, 0.0, 1.0) * 0.86; local rx = 3.8 * sc; local ry = max(0.8, 2.2 * abs(cos(pk.tilt))) * sc
    gfx.ellipse(px, py, rx, ry, pk.rot, true, pk.col, 0.72, 0.45 * al)
    gfx.ellipse(px, py, rx, ry, pk.rot, false, pk.col, 0.72, al)
  end

  gfx.text(string.format("%d%%", floor(moisture + 0.5)), 12, 227, 10, "left", "#88eee4", 0.85, -1, "middle", "mono")
  gfx.text(STAGES[stageIdx] or "BLOOM", W - 12, 227, 10, "right", "#daf4ec", 0.80, -1, "middle", "mono")
  gfx.restore()
end
