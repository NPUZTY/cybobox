-- @id: aquarium
-- @short: 赛博鱼缸
-- @name: 赛博鱼缸 · 五缸生态旗舰版
-- @ktip: 随机投喂 / 1敲上鱼
-- @ptip: 随机抛竿 / 提竿
-- @stip: 轻敲惊鱼吐泡
-- Cyber Aquarium Lua 5.4 — 5 Tanks, 17 Holo3D Species, 6 Marine Plants
-- Powered by native C++ HoloBioAccel (holo.aquaSync/Step/Render/Act/Pull/Busy)

local PI, TAU = math.pi, math.pi * 2.0
local sin, cos, exp, floor, min, max, abs = math.sin, math.cos, math.exp, math.floor, math.min, math.max, math.abs
local format, concat, gmatch, match = string.format, table.concat, string.gmatch, string.match

local WIDTH, HEIGHT = W or 320, H or 240
local FLOOR_Y = 218.0
local BED_Y = FLOOR_Y + 8.0
local CAPACITY = 18
local MAX_MARINE_PLANTS = 6
local TANK_COUNT = 5
local FOCAL_LEN = 205.0
local VANISH_Y = 112.0

local TANK_NAMES = {
  "深海珊瑚缸",
  "水下森林草缸",
  "南美埃及神仙缸",
  "青龙石溪流缸",
  "海洋馆巨幕缸",
}

local PLANT_SLOTS = { 31, 62, 99, 136, 177, 211, 280, 302 }

-- 0-based species indices matching C++ FishKind / HoloBioAccel::BioKind
local SPECIES = {
  [0]  = { id = "tetra",      name = "红绿灯鱼",   size = 1.00, speed = 32.0, y =  92.0, range = 54.0, max = 10, depth = 47.0, swim = true  },
  [1]  = { id = "tang",       name = "蓝倒吊",     size = 1.20, speed = 20.0, y = 120.0, range = 56.0, max =  4, depth = 53.0, swim = true  },
  [2]  = { id = "ray",        name = "魔鬼鱼",     size = 1.20, speed = 28.0, y = 126.0, range = 58.0, max =  3, depth = 45.0, swim = false },
  [3]  = { id = "jelly",      name = "水母",       size = 1.00, speed =  8.0, y =  64.0, range = 40.0, max =  2, depth = 43.0, swim = false },
  [4]  = { id = "puffer",     name = "河豚",       size = 1.12, speed = 16.0, y = 128.0, range = 50.0, max =  3, depth = 44.0, swim = true  },
  [5]  = { id = "clown",      name = "小丑鱼",     size = 1.06, speed = 20.0, y = 165.0, range = 30.0, max =  4, depth = 30.0, swim = true  },
  [6]  = { id = "seahorse",   name = "海马",       size = 1.00, speed = 10.0, y = 150.0, range = 46.0, max =  4, depth = 25.0, swim = true  },
  [7]  = { id = "crab",       name = "螃蟹",       size = 1.05, speed = 15.0, y = FLOOR_Y, range = 0.0, max = 2, depth = 14.0, swim = false },
  [8]  = { id = "betta",      name = "斗鱼",       size = 1.15, speed = 17.0, y =  88.0, range = 54.0, max =  3, depth = 49.0, swim = true  },
  [9]  = { id = "shrimp",     name = "医生虾",     size = 1.00, speed = 12.0, y = 194.0, range = 16.0, max =  8, depth = 18.0, swim = true  },
  [10] = { id = "altum",      name = "埃及神仙鱼", size = 0.92, speed = 12.0, y = 112.0, range = 52.0, max = 12, depth = 44.0, swim = true  },
  [11] = { id = "blacktail",  name = "黑尾大勾",   size = 0.78, speed = 54.0, y =  96.0, range = 54.0, max = 18, depth = 48.0, swim = true  },
  [12] = { id = "shark",      name = "远洋大白鲨", size = 1.78, speed = 36.0, y = 110.0, range = 76.0, max =  5, depth = 56.0, swim = true  },
  [13] = { id = "whaleshark", name = "星斑鲸鲨",   size = 2.02, speed = 18.0, y = 112.0, range = 72.0, max =  2, depth = 58.0, swim = true  },
  [14] = { id = "hammerhead", name = "双髻锤头鲨", size = 1.74, speed = 28.5, y = 114.0, range = 76.0, max =  4, depth = 54.0, swim = true  },
  [15] = { id = "whale",      name = "深海蓝鲸",   size = 2.92, speed = 12.5, y = 116.0, range = 62.0, max =  2, depth = 44.0, swim = true  },
  [16] = { id = "tuna",       name = "蓝鳍金枪鱼", size = 1.38, speed = 78.0, y = 108.0, range = 82.0, max =  6, depth = 56.0, swim = true  },
}
local FISH_KIND_COUNT = 17

local FISH_ID_TO_KIND = {}
for k = 0, FISH_KIND_COUNT - 1 do
  FISH_ID_TO_KIND[SPECIES[k].id] = k
end

-- 0-based plant indices matching C++ PlantKind
local PLANT_SPECIES = {
  [0] = { id = "kelp",     name = "海带",         max = 3 },
  [1] = { id = "seaGrape", name = "海葡萄",       max = 3 },
  [2] = { id = "kajime",   name = "甘苔",         max = 3 },
  [3] = { id = "gelidium", name = "石花菜",       max = 3 },
  [4] = { id = "kombu",    name = "昆布",         max = 2 },
  [5] = { id = "bullKelp", name = "南部黄牛昆布", max = 2 },
}
local PLANT_KIND_COUNT = 6

local PLANT_ID_TO_KIND = {}
for p = 0, PLANT_KIND_COUNT - 1 do
  PLANT_ID_TO_KIND[PLANT_SPECIES[p].id] = p
end

local function clamp(v, lo, hi)
  if v < lo then return lo end
  if v > hi then return hi end
  return v
end

local function isSharkKind(k)
  return k == 12 or k == 13 or k == 14
end

-- Deterministic xorshift32 PRNG matching AquariumScene
local rngState = 0xC7BE2026
local function rand01()
  local x = rngState
  if x == 0 then x = 0xC7BE2026 end
  x = x ~ ((x << 13) & 0xFFFFFFFF)
  x = x ~ (x >> 17)
  x = x ~ ((x << 5) & 0xFFFFFFFF)
  rngState = x & 0xFFFFFFFF
  return (rngState & 0x00FFFFFF) / 16777216.0
end

local function between(lo, hi)
  return lo + (hi - lo) * rand01()
end

-- 1:1 coordinate projection matching HoloBioAccel::projectSpace
local function projectSpace(x, yScreen, z)
  local d = FOCAL_LEN - z
  if d < 24.0 then d = 24.0 end
  local sc = FOCAL_LEN / d
  return 160.0 + (x - 160.0) * sc, VANISH_Y + (yScreen + z * 0.24 - VANISH_Y) * sc, z, sc
end

-- Maps screen-Y aquascape coordinates into Holo3D camera space (up = VANISH_Y - (y + z * 0.24))
local function toHolo(x, yScreen, z)
  return x, VANISH_Y - (yScreen + z * 0.24), z
end

local function aquasoilY(x, z)
  local dxL = (x - 68.0) / 62.0
  local dxR = (x - 252.0) / 58.0
  local leftMound = 16.0 * exp(-(dxL * dxL))
  local rightMound = 14.0 * exp(-(dxR * dxR))
  local backSlope = clamp(-z, -24.0, 48.0) * 0.12
  return FLOOR_Y + 6.0 - leftMound - rightMound - backSlope
end

local function glowPathStroke(css, lw, alpha)
  if alpha <= 0.004 or lw <= 0.01 then return end
  gfx.glowStroke(css, lw, alpha, 0.95, 0.20)
end

-- ===== Scene State =====
local tankMode = 0
local tankSlide = 0.0
local reefX, reefY = 253.0, 215.0
local eaten = 0
local caughtCount = 0
local lastSavedEaten = 0
local lastSavedCaught = 0
local nextFishId = 1
local initialized = false
local savePendingTimer = 0.0
local periodicSaveTimer = 0.0
local lastKnownFishCount = -1
local autoClearOff = false

local tankSlots = {
  [0] = { fish = {}, plants = {} },
  [1] = { fish = {} },
  [2] = { fish = {} },
  [3] = { fish = {} },
  [4] = { fish = {} },
}

local motes = {}
local scapeStems = {}
local scapeCarpet = {}
local scapeMoss = {}
local altumRoots = {}
local altumLeaves = {}
local streamStones = {}

-- ===== Static Biotope Geometry Builders (1:1 AquariumScene) =====
local function buildMotes()
  motes = {}
  local saved = rngState
  rngState = 0xC7BE2026
  for i = 0, 13 do
    motes[i + 1] = {
      x = between(0.0, WIDTH),
      y = between(0.0, HEIGHT),
      z = -69.0 + 122.0 * ((i * 5) % 14) / 13.0,
      speed = between(2.0, 7.0),
      phase = between(0.0, TAU),
    }
  end
  rngState = saved
end

local function buildPlantedAquascape()
  local s = 0x51A7E202
  local function rnd()
    s = (s ~ ((s << 13) & 0xFFFFFFFF)) & 0xFFFFFFFF
    s = (s ~ (s >> 17)) & 0xFFFFFFFF
    s = (s ~ ((s << 5) & 0xFFFFFFFF)) & 0xFFFFFFFF
    return (s & 0x00FFFFFF) / 16777216.0
  end
  local function btw(lo, hi) return lo + (hi - lo) * rnd() end

  scapeStems = {}
  for i = 0, 33 do
    local frac = i / 33.0
    local x = 10.0 + frac * 300.0 + btw(-3.2, 3.2)
    local backRow = (i % 2 == 0)
    local z = backRow and btw(-40.0, -18.0) or btw(-14.0, 10.0)
    local h = backRow and btw(148.0, 190.0) or btw(118.0, 162.0)
    scapeStems[i + 1] = {
      x = x, z = z, baseY = 220.0, height = h,
      curve = btw(-3.0, 3.0), phase = btw(0.0, TAU),
      flex = btw(0.88, 1.18), bend = 0.0, velocity = 0.0,
      nodes = backRow and 3 or 2,
    }
  end

  scapeCarpet = {}
  for i = 0, 27 do
    local x = clamp(8.0 + (i / 27.0) * 304.0 + btw(-2.5, 2.5), 8.0, 312.0)
    local z = btw(8.0, 36.0)
    scapeCarpet[i + 1] = {
      x = x, z = z, baseY = 222.0,
      height = btw(10.0, 16.0), spread = btw(16.0, 26.0),
      phase = btw(0.0, TAU), bend = 0.0, blades = 7,
    }
  end
  scapeMoss = {}
end

local function buildAltumBiotope()
  altumRoots = {
    { {  6.0,  16.0, -18.0 }, {  48.0,  68.0, -10.0 }, {  86.0, 134.0,  -2.0 }, { 108.0, 214.0,   4.0 }, 5.4, 1.5 },
    { { 42.0,  58.0, -12.0 }, {  86.0,  84.0, -16.0 }, { 132.0, 114.0, -18.0 }, { 162.0, 148.0, -14.0 }, 3.4, 0.8 },
    { { 66.0, 102.0,  -6.0 }, {  46.0, 140.0,   2.0 }, {  30.0, 178.0,   8.0 }, {  18.0, 214.0,  12.0 }, 3.0, 0.9 },
    { { 88.0,  80.0, -15.0 }, { 114.0,  58.0, -18.0 }, { 140.0,  46.0, -20.0 }, { 164.0,  42.0, -18.0 }, 2.1, 0.7 },
    { {312.0,  18.0, -16.0 }, { 272.0,  74.0,  -8.0 }, { 244.0, 140.0,   0.0 }, { 232.0, 214.0,   6.0 }, 5.2, 1.4 },
    { {278.0,  66.0, -10.0 }, { 236.0,  96.0, -15.0 }, { 198.0, 126.0, -18.0 }, { 172.0, 158.0, -14.0 }, 3.2, 0.8 },
    { {256.0, 122.0,  -2.0 }, { 278.0, 156.0,   6.0 }, { 294.0, 186.0,  12.0 }, { 304.0, 216.0,  16.0 }, 2.8, 0.9 },
    { {236.0,  92.0, -14.0 }, { 212.0,  66.0, -18.0 }, { 190.0,  52.0, -20.0 }, { 170.0,  48.0, -18.0 }, 1.9, 0.7 },
  }
  altumLeaves = {
    { x = 126.0, y = 220.0, z =  12.0, rx = 9.5, ry = 4.0, yaw =  0.34 },
    { x = 188.0, y = 221.0, z =  16.0, rx = 9.0, ry = 3.8, yaw = -0.42 },
    { x =  64.0, y = 222.0, z =  20.0, rx = 8.8, ry = 3.8, yaw =  0.62 },
    { x = 258.0, y = 222.0, z =  18.0, rx = 8.5, ry = 3.6, yaw = -0.35 },
    { x = 156.0, y = 219.0, z =  -6.0, rx = 8.2, ry = 3.5, yaw =  0.14 },
    { x =  98.0, y = 221.0, z =  24.0, rx = 7.6, ry = 3.3, yaw = -0.25 },
    { x = 218.0, y = 220.0, z =   8.0, rx = 8.0, ry = 3.4, yaw =  0.48 },
  }
end

local function buildStreamBiotope()
  streamStones = {
    { x = 164.0, baseY = 218.0, z = -4.0, w = 44.0, h = 114.0, d = 32.0, lean =  14.0, rotY =  0.22, seed = 1 },
    { x = 112.0, baseY = 218.0, z =  6.0, w = 32.0, h =  72.0, d = 24.0, lean =  18.0, rotY =  0.45, seed = 2 },
    { x =  54.0, baseY = 220.0, z = 14.0, w = 34.0, h =  58.0, d = 24.0, lean =   8.0, rotY = -0.28, seed = 3 },
    { x = 226.0, baseY = 218.0, z =  2.0, w = 36.0, h =  76.0, d = 26.0, lean =  -8.0, rotY = -0.36, seed = 4 },
    { x = 266.0, baseY = 219.0, z = -6.0, w = 38.0, h =  86.0, d = 28.0, lean = -12.0, rotY =  0.52, seed = 5 },
    { x = 302.0, baseY = 222.0, z = 12.0, w = 22.0, h =  42.0, d = 18.0, lean =  -6.0, rotY = -0.18, seed = 6 },
  }
end

-- ===== Fish & Plant Factory =====
local function makeFish(kind, x, y, heading, scaleMul, isCherry, zOverride, goalXOverride)
  local sp = SPECIES[kind] or SPECIES[0]
  local id = nextFishId
  nextFishId = nextFishId + 1
  local phase = between(0.0, TAU)
  local f = {
    id = id,
    kind = kind,
    x = x,
    y = y,
    z = 0.0,
    vx = heading * sp.speed * 0.65,
    vy = 0.0,
    vz = 0.0,
    ax = 0.0,
    ay = 0.0,
    az = 0.0,
    facing = heading,
    bend = 0.0,
    inflate = 0.0,
    perch = 0.0,
    hunger = 0.65,
    fright = 0.0,
    fleeX = heading,
    fleeY = 0.0,
    size = sp.size * (scaleMul or between(0.89, 1.13)),
    phase = phase,
    rhythm = between(0.86, 1.17),
    goal = {
      x = goalXOverride or clamp(x + 85.0 * heading, 30.0, WIDTH - 30.0),
      y = (kind == 9) and (FLOOR_Y - 8.0) or y,
      z = 0.0,
      perch = false,
      depthCruise = false,
      plantIdx = -1,
    },
    nextGoal = between(3.0, 6.0),
    beat = phase,
    yaw = (heading < 0.0) and PI or 0.0,
    yawRate = 0.0,
    pitch = 0.0,
    roll = 0.0,
    speed = abs(heading * sp.speed * 0.65),
    effort = 0.65,
    feedSide = 1.0,
    bell = 0.0,
    trailX = 0.0,
    trailZ = 0.0,
    trailStretch = 0.0,
    hasStride = (kind == 7 or kind == 9),
    stride = 0.0,
    tailEscape = 0.0,
    isCherryShrimp = isCherry and true or false,
    hasManta = (kind == 2),
  }

  if sp.swim then
    f.goal.z = sin(phase) * sp.depth * 0.8
  end
  if kind == 3 or kind == 7 then
    local dep = (kind == 3) and 43.0 or 14.0
    f.z = sin(phase) * dep * 0.6
    f.goal.z = -cos(phase) * dep
    f.yaw = 0.0
  end
  if zOverride ~= nil then
    f.z = zOverride
    f.goal.z = zOverride
  end
  if kind == 2 then
    local mz = (zOverride ~= nil) and zOverride or -25.0
    f.z = mz
    f.manta = {
      yaw = (heading < 0.0) and (PI - 0.64) or 0.64,
      yawRate = 0.0,
      pitch = -0.12,
      roll = heading * 0.16,
      z = mz,
      speed = 24.0,
      phase = 0.45 + phase * 0.12,
      effort = 0.81,
      turnBias = 0.0,
      cadence = 2.6 + phase * 0.12,
      turnSide = heading,
      goalX = goalXOverride or ((heading < 0.0) and 44.0 or (WIDTH - 44.0)),
      goalY = y - 22.0,
      goalZ = 29.0,
    }
  end
  return f
end

local function makeDefaultTank(t)
  local list = {}
  if t == 0 then
    local starters = {
      { 0,  44.0,  62.0,  1.0 },
      { 0,  28.0,  76.0,  1.0 },
      { 0,  64.0,  86.0,  1.0 },
      { 2, 246.0, 112.0, -1.0 },
      { 3, 274.0,  54.0, -1.0 },
      { 1,  86.0, 138.0,  1.0 },
      { 5, 256.0, 169.0, -1.0 },
      { 6,  52.0, 158.0,  1.0 },
      { 7, 168.0, FLOOR_Y, 1.0 },
      { 4, 214.0, 121.0, -1.0 },
    }
    for i = 1, #starters do
      local s = starters[i]
      list[i] = makeFish(s[1], s[2], s[3], s[4])
    end
  elseif t == 1 then
    local starters = {
      { 0,  74.0, 116.0,  1.0 }, { 0,  96.0, 128.0,  1.0 },
      { 0, 118.0, 108.0,  1.0 }, { 0, 144.0, 134.0,  1.0 },
      { 0, 168.0, 120.0, -1.0 }, { 0, 196.0, 138.0, -1.0 },
      { 0, 224.0, 114.0, -1.0 }, { 0, 248.0, 130.0, -1.0 },
      { 0, 136.0, 152.0,  1.0 }, { 0, 206.0, 156.0, -1.0 },
      { 9,  92.0, FLOOR_Y - 6.0,  1.0, 0.92, true },
      { 9, 166.0, FLOOR_Y - 8.0,  1.0, 0.92, true },
      { 9, 232.0, FLOOR_Y - 6.0, -1.0, 0.92, true },
    }
    for i = 1, #starters do
      local s = starters[i]
      list[i] = makeFish(s[1], s[2], s[3], s[4], s[5], s[6])
    end
  elseif t == 2 then
    local starters = {
      { 10,  48.0,  74.0,  1.0, 1.06 }, { 10,  96.0, 118.0,  1.0, 0.98 },
      { 10, 146.0,  78.0,  1.0, 1.04 }, { 10, 198.0, 128.0, -1.0, 0.96 },
      { 10, 248.0,  84.0, -1.0, 1.02 }, { 10, 276.0, 146.0, -1.0, 0.92 },
      { 10,  72.0, 152.0,  1.0, 0.90 }, { 10, 134.0, 148.0,  1.0, 0.94 },
      { 10, 178.0,  96.0, -1.0, 1.00 }, { 10, 224.0, 158.0, -1.0, 0.92 },
    }
    for i = 1, #starters do
      local s = starters[i]
      list[i] = makeFish(s[1], s[2], s[3], s[4], s[5])
    end
  elseif t == 3 then
    local starters = {
      { 11,  32.0,  52.0,  1.0, 1.04 }, { 11,  54.0,  72.0,  1.0, 0.96 },
      { 11,  76.0,  46.0,  1.0, 1.02 }, { 11,  62.0,  98.0,  1.0, 0.94 },
      { 11,  92.0,  66.0,  1.0, 1.00 }, { 11, 114.0,  88.0,  1.0, 0.98 },
      { 11,  84.0, 122.0,  1.0, 0.92 }, { 11, 128.0,  54.0,  1.0, 1.02 },
      { 11, 146.0, 108.0,  1.0, 0.95 }, { 11, 168.0,  74.0,  1.0, 1.00 },
      { 11, 192.0,  92.0,  1.0, 0.96 }, { 11, 214.0,  58.0,  1.0, 1.02 },
      { 11, 236.0, 102.0, -1.0, 0.94 }, { 11, 260.0,  76.0, -1.0, 0.98 },
      { 11, 282.0,  60.0, -1.0, 1.00 }, { 11, 104.0, 142.0,  1.0, 0.95 },
      { 11, 182.0, 126.0, -1.0, 0.97 }, { 11, 248.0, 130.0, -1.0, 0.93 },
    }
    for i = 1, #starters do
      local s = starters[i]
      list[i] = makeFish(s[1], s[2], s[3], s[4], s[5])
    end
  elseif t == 4 then
    local starters = {
      { 15, 138.0, 114.0,  1.0, 1.00,  -8.0 },
      { 12, 274.0,  52.0, -1.0, 0.96, -34.0 },
      { 12, -96.0, 178.0,  1.0, 0.90,  24.0 },
      { 14,  66.0, 184.0,  1.0, 0.94,  10.0 },
      { 13, 408.0,  68.0, -1.0, 0.94, -22.0 },
      {  2, 242.0, 162.0, -1.0, 1.12,  30.0 },
      {  2, -56.0,  58.0,  1.0, 0.98, -18.0 },
      { 16, -34.0,  86.0,  1.0, 1.04,  16.0 },
      { 16, 362.0, 146.0, -1.0, 0.96, -28.0 },
    }
    for i = 1, #starters do
      local s = starters[i]
      local k, x, y, h, sc, z = s[1], s[2], s[3], s[4], s[5], s[6]
      local offGoal = (k == 15) and 240.0 or (isSharkKind(k) and 180.0 or ((k == 16) and 130.0 or 160.0))
      local gx = (h > 0.0) and (WIDTH + offGoal) or -offGoal
      local f = makeFish(k, x, y, h, sc, false, z, gx)
      if k == 2 and f.manta then
        f.manta.yaw = (h > 0.0) and 0.0 or PI
      end
      if k ~= 2 then
        f.goal.y = between(38.0, 192.0)
      end
      list[i] = f
    end
  end
  return list
end

local function makeDefaultMarinePlants()
  local layout = {
    { 0,  36.0, 0.48 },
    { 1,  92.0, 0.54 },
    { 4, 222.0, 0.50 },
    { 2, 292.0, 0.52 },
  }
  local out = {}
  for i = 1, #layout do
    local p = layout[i]
    out[i] = {
      kind = p[1],
      seed = floor(rand01() * 2147483000) + 17 + i * 131,
      x = p[2],
      y = between(222.0, 228.0),
      progress = p[3],
      bend = 0.0,
      velocity = 0.0,
    }
  end
  return out
end

-- ===== Native BioWorld Synchronization =====
local function syncActiveTank()
  local slot = tankSlots[tankMode]
  if not slot then return end
  local stateTbl = { eaten = eaten, caughtCount = caughtCount }
  if tankMode == 0 then
    holo.aquaSync(0, slot.fish, tankSlots[0].plants, nil, nil, nil, motes, reefX, reefY, stateTbl)
  elseif tankMode == 1 then
    holo.aquaSync(1, slot.fish, nil, scapeStems, scapeCarpet, scapeMoss, motes, reefX, reefY, stateTbl)
  else
    holo.aquaSync(tankMode, slot.fish, nil, nil, nil, nil, motes, reefX, reefY, stateTbl)
  end
  lastKnownFishCount = #slot.fish
end

local function pullActiveTank()
  local slot = tankSlots[tankMode]
  if not slot then return end
  local st
  if tankMode == 0 then
    st = holo.aquaPull(slot.fish, tankSlots[0].plants)
  else
    st = holo.aquaPull(slot.fish)
  end
  if st then
    if st.eaten ~= nil then eaten = max(0, floor(st.eaten)) end
    if st.caughtCount ~= nil then caughtCount = max(0, floor(st.caughtCount)) end
    if st.reefX ~= nil then reefX = st.reefX end
    if st.reefY ~= nil then reefY = st.reefY end
  end
end

-- ===== Compact KV Persistence (12 slots total, each strictly < 256B) =====
local function encodeFishSlice(list, sIdx, eIdx)
  local parts = {}
  local n = 0
  for i = sIdx, min(#list, eIdx) do
    local f = list[i]
    local sp = SPECIES[f.kind] or SPECIES[0]
    local fl = ((f.facing and f.facing < 0.0) and 1 or 0) + (f.isCherryShrimp and 2 or 0)
    local x10 = floor(clamp(f.x * 10.0, -2600.0, 5800.0) + 0.5)
    local y10 = floor(clamp(f.y * 10.0, 0.0, 2400.0) + 0.5)
    local szPct = floor(clamp((f.size / max(0.1, sp.size)) * 100.0, 40.0, 220.0) + 0.5)
    local hungerPct = floor(clamp((f.hunger or 0.65) * 100.0, 0.0, 100.0) + 0.5)
    n = n + 1
    parts[n] = format("%d,%d,%d,%d,%d,%d", f.kind, x10, y10, szPct, fl, hungerPct)
  end
  return concat(parts, ";")
end

local function decodeFishStr(str, t, outList)
  if not str or str == "" then return end
  for rec in gmatch(str, "[^;]+") do
    if #outList >= CAPACITY then break end
    local ks, xs, ys, ss, fs, hs = match(rec, "^(%d+),(-?%d+),(%d+),(%d+),(%d+),(%d+)$")
    if not ks then
      ks, xs, ys, ss, fs = match(rec, "^(%d+),(-?%d+),(%d+),(%d+),(%d+)$")
    end
    if ks then
      local k = tonumber(ks) or 0
      if k >= 0 and k < FISH_KIND_COUNT then
        local minX = (t == 4) and -235.0 or 12.0
        local maxX = (t == 4) and (WIDTH + 235.0) or (WIDTH - 12.0)
        local fx = clamp((tonumber(xs) or 1600) * 0.1, minX, maxX)
        local fy = clamp((tonumber(ys) or 1200) * 0.1, 24.0, FLOOR_Y)
        local szMul = clamp((tonumber(ss) or 100) * 0.01, 0.4, 2.2)
        local fl = tonumber(fs) or 0
        local heading = ((k == 15 and t == 4) and 1.0) or (((fl & 1) ~= 0) and -1.0 or 1.0)
        local isCherry = ((fl & 2) ~= 0)
        local idx = #outList
        local zOv, gxOv = nil, nil
        if t == 4 then
          zOv = -46.0 + ((idx * 29) % 92)
          local offG = (k == 15) and 226.0 or (isSharkKind(k) and 168.0 or 128.0)
          gxOv = (heading > 0.0) and (WIDTH + offG) or -offG
        end
        local nf = makeFish(k, fx, fy, heading, szMul, isCherry, zOv, gxOv)
        if hs then nf.hunger = clamp((tonumber(hs) or 65) * 0.01, 0.0, 1.0) end
        outList[idx + 1] = nf
      end
    end
  end
end

local function saveTankToKv(t)
  local list = tankSlots[t].fish
  kv.set("t" .. t .. "a", encodeFishSlice(list, 1, 9))
  kv.set("t" .. t .. "b", encodeFishSlice(list, 10, CAPACITY))
end

local function savePlantsToKv()
  local plist = tankSlots[0].plants or {}
  local parts = {}
  local n = min(#plist, 8)
  for i = 1, n do
    local p = plist[i]
    local progPct = floor(clamp((p.progress or 0.5) * 100.0, 5.0, 100.0) + 0.5)
    parts[i] = format("%d,%d", p.kind, progPct)
  end
  kv.set("pl", concat(parts, ";"))
end

local function saveMetaToKv()
  local rx10 = floor(clamp(reefX * 10.0, 0.0, 3200.0) + 0.5)
  local ry10 = floor(clamp(reefY * 10.0, 0.0, 2400.0) + 0.5)
  kv.set("meta", format("%d,%d,%d,%d,%d", tankMode, eaten, caughtCount, rx10, ry10))
  lastSavedEaten = eaten
  lastSavedCaught = caughtCount
end

local function saveAllToKv()
  saveMetaToKv()
  for t = 0, TANK_COUNT - 1 do
    saveTankToKv(t)
  end
  savePlantsToKv()
end

local function importFromNvs()
  if not holo.aquaLoadNvs then return false end
  if tostring(kv.get("nvs_imported_v1") or "") == "1" then return false end
  local nvs = holo.aquaLoadNvs()
  if not nvs or not nvs.ok then return false end

  if nvs.tankMode ~= nil then
    local m = floor(tonumber(nvs.tankMode) or 0)
    if m >= 0 and m < TANK_COUNT then tankMode = m else tankMode = 0 end
  else
    tankMode = 0
  end
  eaten = max(0, floor(tonumber(nvs.eaten) or 0))
  caughtCount = max(0, floor(tonumber(nvs.caughtCount) or 0))
  if nvs.reefX ~= nil then reefX = clamp(tonumber(nvs.reefX) or 253.0, 20.0, WIDTH - 20.0) end
  if nvs.reefY ~= nil then reefY = clamp(tonumber(nvs.reefY) or 215.0, 140.0, FLOOR_Y + 12.0) end

  local tanks = nvs.tanks
  local tZero = (tanks ~= nil and tanks[0] ~= nil)
  for t = 0, TANK_COUNT - 1 do
    local src = tanks and (tZero and tanks[t] or tanks[t + 1]) or nil
    if src ~= nil then
      local out = {}
      local fZero = (src[0] ~= nil)
      local fi = fZero and 0 or 1
      while #out < CAPACITY do
        local r = src[fi]
        if r == nil then break end
        fi = fi + 1
        local k = tonumber(r.kind)
        if k ~= nil then
          k = floor(k)
          if k >= 0 and k < FISH_KIND_COUNT then
            local sp = SPECIES[k] or SPECIES[0]
            local minX = (t == 4) and -235.0 or 12.0
            local maxX = (t == 4) and (WIDTH + 235.0) or (WIDTH - 12.0)
            local fx = clamp(tonumber(r.x) or 160.0, minX, maxX)
            local fy = clamp(tonumber(r.y) or sp.y, 24.0, FLOOR_Y)
            local rawFace = tonumber(r.facing) or 1.0
            local heading = (k == 15 and t == 4) and 1.0 or ((rawFace < 0.0) and -1.0 or 1.0)
            local szVal = tonumber(r.size)
            local szMul = szVal and clamp(szVal / max(0.1, sp.size), 0.4, 2.2) or 1.0
            local isCherry = (r.isCherryShrimp == true) or (r.isCherryShrimp == 1)
            local idx = #out
            local zOv, gxOv = nil, nil
            if t == 4 then
              zOv = (r.z ~= nil) and tonumber(r.z) or (-46.0 + ((idx * 29) % 92))
              local offG = (k == 15) and 226.0 or (isSharkKind(k) and 168.0 or 128.0)
              gxOv = (heading > 0.0) and (WIDTH + offG) or -offG
            end
            local nf = makeFish(k, fx, fy, heading, szMul, isCherry, zOv, gxOv)
            if r.hunger ~= nil then nf.hunger = clamp(tonumber(r.hunger) or 0.65, 0.0, 1.0) end
            out[idx + 1] = nf
          end
        end
      end
      tankSlots[t].fish = out
    else
      tankSlots[t].fish = makeDefaultTank(t)
    end
  end

  local srcPlants = nvs.plants
  if srcPlants ~= nil then
    local out = {}
    local pZero = (srcPlants[0] ~= nil)
    local pi = pZero and 0 or 1
    while #out < 8 do
      local pr = srcPlants[pi]
      if pr == nil then break end
      pi = pi + 1
      local pk = tonumber(pr.kind)
      if pk ~= nil then
        pk = floor(pk)
        if pk >= 0 and pk < PLANT_KIND_COUNT then
          local idx = #out
          out[idx + 1] = {
            kind = pk,
            seed = (pr.seed ~= nil) and floor(tonumber(pr.seed) or 17) or (floor(rand01() * 2147483000) + 17 + idx * 131),
            x = (pr.x ~= nil) and clamp(tonumber(pr.x) or 160.0, 10.0, WIDTH - 10.0) or -1.0,
            y = (pr.y ~= nil) and clamp(tonumber(pr.y) or 225.0, 200.0, 236.0) or between(222.0, 228.0),
            progress = clamp(tonumber(pr.progress) or 0.5, 0.08, 1.0),
            bend = 0.0,
            velocity = 0.0,
          }
        end
      end
    end
    local pn = #out
    for i = 1, pn do
      if out[i].x < 0.0 then
        local slotIdx = (pn <= 1) and 4 or (floor(((i - 1) * 7) / (pn - 1)) + 1)
        slotIdx = clamp(slotIdx, 1, 8)
        out[i].x = PLANT_SLOTS[slotIdx] + between(-2.0, 2.0)
      end
    end
    tankSlots[0].plants = out
  else
    tankSlots[0].plants = makeDefaultMarinePlants()
  end

  saveAllToKv()
  kv.set("nvs_imported_v1", "1")
  return true
end

local function loadAllFromKv()
  if importFromNvs() then return end
  local rawMeta = kv.get("meta")
  tankMode, eaten, caughtCount, reefX, reefY = 0, 0, 0, 253.0, 215.0
  if rawMeta ~= nil then
    local ms = tostring(rawMeta)
    local tm, ea, cc, rx, ry = match(ms, "^(%d+),(%d+),(%d+),(%d+),(%d+)$")
    if tm then
      local m = tonumber(tm) or 0
      if m >= 0 and m < TANK_COUNT then tankMode = floor(m) end
      eaten = max(0, floor(tonumber(ea) or 0))
      caughtCount = max(0, floor(tonumber(cc) or 0))
      reefX = clamp((tonumber(rx) or 2530) * 0.1, 20.0, WIDTH - 20.0)
      reefY = clamp((tonumber(ry) or 2150) * 0.1, 140.0, FLOOR_Y + 12.0)
    else
      local m = tonumber(ms)
      if m and m >= 0 and m < TANK_COUNT then tankMode = floor(m) end
    end
  end
  lastSavedEaten = eaten
  lastSavedCaught = caughtCount

  local hasAnySaved = (kv.get("t0a") ~= nil) or (kv.get("t1a") ~= nil) or (kv.get("meta") ~= nil)
  for t = 0, TANK_COUNT - 1 do
    if hasAnySaved then
      local a = kv.get("t" .. t .. "a")
      local b = kv.get("t" .. t .. "b")
      if a ~= nil or b ~= nil then
        local out = {}
        decodeFishStr(a and tostring(a) or "", t, out)
        decodeFishStr(b and tostring(b) or "", t, out)
        tankSlots[t].fish = out
      else
        tankSlots[t].fish = makeDefaultTank(t)
      end
    else
      tankSlots[t].fish = makeDefaultTank(t)
    end
  end

  local plStr = hasAnySaved and kv.get("pl") or nil
  if plStr ~= nil then
    local out = {}
    local raw = tostring(plStr)
    if raw ~= "" then
      for rec in gmatch(raw, "[^;]+") do
        if #out >= 8 then break end
        local ks, ps = match(rec, "^(%d+),(%d+)$")
        if ks then
          local pk = tonumber(ks) or 0
          if pk >= 0 and pk < PLANT_KIND_COUNT then
            out[#out + 1] = {
              kind = pk,
              seed = floor(rand01() * 2147483000) + 17 + #out * 131,
              x = 160.0,
              y = between(222.0, 228.0),
              progress = clamp((tonumber(ps) or 50) * 0.01, 0.08, 1.0),
              bend = 0.0,
              velocity = 0.0,
            }
          end
        end
      end
      local pn = #out
      for i = 1, pn do
        local slotIdx = (pn <= 1) and 4 or (floor(((i - 1) * 7) / (pn - 1)) + 1)
        slotIdx = clamp(slotIdx, 1, 8)
        out[i].x = PLANT_SLOTS[slotIdx] + between(-2.0, 2.0)
      end
    end
    tankSlots[0].plants = out
  else
    tankSlots[0].plants = makeDefaultMarinePlants()
  end
end

-- ===== Tank Switching & Web Config API =====
local function switchTank(targetMode, dir)
  holo.aquaAct("cancel")
  local nextMode = (targetMode >= 0 and targetMode < TANK_COUNT) and targetMode or ((tankMode + 1) % TANK_COUNT)
  if nextMode ~= tankMode then
    pullActiveTank()
    saveTankToKv(tankMode)
    if tankMode == 0 then savePlantsToKv() end
    tankMode = nextMode
    syncActiveTank()
    saveMetaToKv()
  end
  tankSlide = ((dir or 1) >= 0 and 1.0 or -1.0) * 42.0
end

local function populateTankFish(targetTank, counts)
  local total = 0
  for k = 0, FISH_KIND_COUNT - 1 do total = total + (counts[k] or 0) end
  if total > CAPACITY then total = CAPACITY end
  local out = {}
  local placed = 0
  for k = 0, FISH_KIND_COUNT - 1 do
    local c = counts[k] or 0
    local sp = SPECIES[k]
    for _ = 1, c do
      if placed >= total then break end
      local frac = (total <= 1) and 0.5 or (placed / (total - 1))
      local fx = clamp(34.0 + frac * 252.0 + between(-14.0, 14.0), 22.0, WIDTH - 22.0)
      local fy = sp.y
      if k == 7 then
        fy = FLOOR_Y
      elseif k == 9 then
        fy = FLOOR_Y - between(6.0, 14.0)
      else
        fy = clamp(sp.y + between(-sp.range * 0.45, sp.range * 0.45), 32.0, FLOOR_Y - 18.0)
      end
      local heading = ((k == 15 and targetTank == 4) and 1.0) or (((placed % 2) == 0) and 1.0 or -1.0)
      local isCherry = (targetTank == 1 and k == 9)
      local zOv, gxOv = nil, nil
      if targetTank == 4 then
        zOv = -46.0 + ((placed * 29) % 92)
        local offG = (k == 15) and 226.0 or (isSharkKind(k) and 168.0 or 128.0)
        gxOv = (heading > 0.0) and (WIDTH + offG) or -offG
      end
      placed = placed + 1
      out[placed] = makeFish(k, fx, fy, heading, nil, isCherry, zOv, gxOv)
    end
  end
  tankSlots[targetTank].fish = out
  if targetTank == tankMode then syncActiveTank() end
  saveTankToKv(targetTank)
end

local function populateMarinePlants(counts)
  local total = 0
  for p = 0, PLANT_KIND_COUNT - 1 do total = total + (counts[p] or 0) end
  if total > MAX_MARINE_PLANTS then total = MAX_MARINE_PLANTS end
  local out = {}
  local placed = 0
  for p = 0, PLANT_KIND_COUNT - 1 do
    local c = counts[p] or 0
    for _ = 1, c do
      if placed >= total then break end
      local slotIdx = (total <= 1) and 4 or (floor((placed * 7) / (total - 1)) + 1)
      slotIdx = clamp(slotIdx, 1, 8)
      placed = placed + 1
      out[placed] = {
        kind = p,
        seed = floor(rand01() * 2147483000) + 17 + placed * 131,
        x = PLANT_SLOTS[slotIdx] + between(-3.0, 3.0),
        y = between(222.0, 228.0),
        progress = between(0.46, 0.58),
        bend = 0.0,
        velocity = 0.0,
      }
    end
  end
  tankSlots[0].plants = out
  if tankMode == 0 then syncActiveTank() end
  savePlantsToKv()
end

local function resetTankToDefault(targetTank)
  if targetTank < 0 or targetTank >= TANK_COUNT then
    for t = 0, TANK_COUNT - 1 do
      tankSlots[t].fish = makeDefaultTank(t)
    end
    tankSlots[0].plants = makeDefaultMarinePlants()
    tankMode = 0
    eaten = 0
    caughtCount = 0
    reefX, reefY = 253.0, 215.0
    syncActiveTank()
    saveAllToKv()
    return
  end
  tankSlots[targetTank].fish = makeDefaultTank(targetTank)
  if targetTank == 0 then
    tankSlots[0].plants = makeDefaultMarinePlants()
    savePlantsToKv()
  end
  if targetTank == tankMode then syncActiveTank() end
  saveTankToKv(targetTank)
end

local function getQueryParam(payload, key)
  if not payload or payload == "" then return nil end
  for seg in gmatch(payload, "[^&]+") do
    local k, v = match(seg, "^([^=]+)=(.*)$")
    if k == key then return v end
  end
  return nil
end

-- ===== Static 3D Tank Background Bakers (Cached once in PSRAM via gfx.bgSave) =====
local function drawTank0Bg()
  gfx.clear("#000000")
  -- 5 foreshortened 3D seabed depth reference ripples
  local zs = { -76.0, -54.0, -30.0, -8.0, 19.0 }
  gfx.beginPath()
  for zi = 1, #zs do
    local z = zs[zi]
    local sx, sy = projectSpace(-84.0, BED_Y, z)
    gfx.moveTo(sx, sy)
    for x = -60, WIDTH + 60, 10 do
      local off = sin(x * 0.038 + z * 0.12) * 3.4
      local px, py = projectSpace(x, BED_Y, z + off)
      gfx.lineTo(px, py)
    end
  end
  glowPathStroke("#234950", 0.34, 0.40)

  -- 22 depth-scaled seabed pebbles
  for i = 0, 21 do
    local z = -82.0 + ((i * 19) % 109)
    local gx, gy, _, sc = projectSpace(9.0 + ((i * 61) % (WIDTH - 18)), BED_Y, z)
    gfx.circle(gx, gy, max(0.35, (0.43 + (i % 3) * 0.19) * sc), true, "#386167", 0.0, 0.33)
  end
end

local function drawTank1Bg()
  gfx.clear("#000000")
  local backZ = -58.0
  local gid = gfx.linearGrad(0, 171, 0, HEIGHT, { { 0.0, "#040e0b" }, { 1.0, "#0b2119" } })
  gfx.beginPath()
  for x = 0, WIDTH, 4 do
    local px, py = projectSpace(x, aquasoilY(x, backZ), backZ)
    if x == 0 then gfx.moveTo(px, py) else gfx.lineTo(px, py) end
  end
  gfx.lineTo(WIDTH, HEIGHT)
  gfx.lineTo(0, HEIGHT)
  gfx.closePath()
  gfx.fillStyle(gid)
  gfx.fill()

  -- 3D foreshortened aquasoil topographic contour strata
  local zs = { -48.0, -28.0, -8.0, 12.0, 30.0 }
  gfx.beginPath()
  for zi = 1, #zs do
    local z = zs[zi]
    for x = -30, WIDTH + 30, 10 do
      local wave = sin(x * 0.04 + z * 0.1) * 0.9
      local px, py = projectSpace(x, aquasoilY(x, z) + wave, z)
      if x == -30 then gfx.moveTo(px, py) else gfx.lineTo(px, py) end
    end
  end
  glowPathStroke("#1b4f3e", 0.36, 0.44)

  -- 28 depth-scaled aquasoil granules
  for i = 0, 27 do
    local z = backZ + ((i * 23) % 92)
    local gx = 8.0 + ((i * 53) % (WIDTH - 16))
    local px, py, _, sc = projectSpace(gx, aquasoilY(gx, z) + 1.5, z)
    gfx.circle(px, py, max(0.35, (0.48 + (i % 3) * 0.22) * sc), true, (i % 4 == 0) and "#35886c" or "#215947", 0.0, 0.38)
  end
end

local function drawTank2Bg()
  gfx.clear("#000000")
  -- Warm blackwater river sandbed contours
  for z = -44, 38, 10 do
    gfx.beginPath()
    for x = 10, 310, 15 do
      local sy = 216.0 - clamp(-z, -24.0, 48.0) * 0.11 + sin(x * 0.03 + z * 0.1) * 1.6
      local px, py = projectSpace(x, sy, z)
      if x == 10 then gfx.moveTo(px, py) else gfx.lineTo(px, py) end
    end
    glowPathStroke("#c88a4b", 0.56, 0.22)
  end

  -- 8 golden-amber hanging driftwood roots (true Holo3D volumetric tubes with depth-split ribs)
  holo.camera(0, 0, 0, FOCAL_LEN, FOCAL_LEN, 160.0, VANISH_Y, 160.0, 0.0)
  for i = 1, #altumRoots do
    local br = altumRoots[i]
    local p0, p1, p2, p3 = br[1], br[2], br[3], br[4]
    local x0, y0, z0 = toHolo(p0[1], p0[2], p0[3])
    local x1, y1, z1 = toHolo(p1[1], p1[2], p1[3])
    local x2, y2, z2 = toHolo(p2[1], p2[2], p2[3])
    local x3, y3, z3 = toHolo(p3[1], p3[2], p3[3])
    local spine = holo.curve(x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3, 12)
    holo.tube(spine, br[5], br[6], "#1a1104", "#704d16", "#ffd866", "#d99f38", 0.88, 3, 0.0, 0.91)
  end
  holo.flush()

  -- 7 fallen golden-amber leaves on the river sand
  for i = 1, #altumLeaves do
    local lf = altumLeaves[i]
    local cy, sy = cos(lf.yaw), sin(lf.yaw)
    local function lp(lx, lz)
      return projectSpace(lf.x + lx * cy - lz * sy, lf.y, lf.z + lx * sy + lz * cy)
    end
    local p0x, p0y = lp(-lf.rx, 0.0)
    local p1x, p1y = lp(0.0, -lf.ry)
    local p2x, p2y = lp(lf.rx, 0.0)
    local p3x, p3y = lp(0.0, lf.ry)
    gfx.poly({ p0x, p0y, p1x, p1y, p2x, p2y, p3x, p3y }, true, true, "#1c1004", 0.0, 0.86)
    gfx.beginPath()
    gfx.moveTo(p0x, p0y)
    gfx.quadTo(p1x, p1y, p2x, p2y)
    gfx.quadTo(p3x, p3y, p0x, p0y)
    glowPathStroke("#dba04a", 0.56, 0.68)
  end
end

local function drawStreamStone(st)
  local LEVELS = {
    { 0.00, 1.04, 0.00 },
    { 0.22, 0.96, 0.12 },
    { 0.48, 0.80, 0.35 },
    { 0.72, 0.56, 0.65 },
    { 0.90, 0.28, 0.88 },
    { 1.00, 0.07, 1.00 },
  }
  local SIDES = 9
  local allPts3 = {}
  local rings2d = {}
  local n3 = 0

  for li = 1, 6 do
    local lv = LEVELS[li]
    local t, radF, leanF = lv[1], lv[2], lv[3]
    local wy = st.baseY - st.h * t
    local cx = st.x + st.lean * leanF
    local ring = {}
    for si = 0, SIDES - 1 do
      local ang = st.rotY + (si / SIDES) * TAU
      local jag = 0.78 + 0.30 * sin(ang * 3.0 + st.seed * 1.7 + t * 2.5) + 0.14 * cos(ang * 5.0 - st.seed)
      local px = cx + cos(ang) * st.w * radF * jag
      local pz = st.z + sin(ang) * st.d * radF * jag
      local hx, hy, hz = toHolo(px, wy, pz)
      allPts3[n3 + 1] = hx
      allPts3[n3 + 2] = hy
      allPts3[n3 + 3] = hz
      n3 = n3 + 3
      local sx, sy, sd = projectSpace(px, wy, pz)
      ring[si + 1] = { sx, sy, sd }
    end
    rings2d[li] = ring
  end

  -- True Holo3D convex-hull dark occluding shell + radial highlight + glowing outline
  holo.shell3d(allPts3, "#070c12", "#243948", "#80b8cc", 0.90, 0.0)
  holo.flush()

  -- Depth-split contour ribs (far arcs dimmed, near arcs brightened)
  for li = 2, 5 do
    local ring = rings2d[li]
    gfx.beginPath()
    local any = false
    for si = 1, SIDES do
      local a = ring[si]
      local b = ring[(si % SIDES) + 1]
      if (a[3] + b[3]) * 0.5 < st.z then
        gfx.moveTo(a[1], a[2]); gfx.lineTo(b[1], b[2]); any = true
      end
    end
    if any then glowPathStroke("#4b7488", 0.42, 0.06) end

    gfx.beginPath()
    any = false
    for si = 1, SIDES do
      local a = ring[si]
      local b = ring[(si % SIDES) + 1]
      if (a[3] + b[3]) * 0.5 >= st.z then
        gfx.moveTo(a[1], a[2]); gfx.lineTo(b[1], b[2]); any = true
      end
    end
    if any then glowPathStroke("#4b7488", 0.54, 0.19) end
  end

  -- Two crisp vertical Seiryu stone ridge highlights
  local r1 = ((1 + st.seed) % SIDES) + 1
  local r2 = ((4 + st.seed) % SIDES) + 1
  gfx.beginPath()
  for li = 1, 6 do
    local p = rings2d[li][r1]
    if li == 1 then gfx.moveTo(p[1], p[2]) else gfx.lineTo(p[1], p[2]) end
  end
  for li = 2, 5 do
    local p = rings2d[li][r2]
    if li == 2 then gfx.moveTo(p[1], p[2]) else gfx.lineTo(p[1], p[2]) end
  end
  glowPathStroke("#b8e6f5", 0.62, 0.48)
end

local function drawTank3Bg()
  gfx.clear("#000000")
  -- Cool blue-slate river gravel stream bed
  for z = -34, 38, 9 do
    gfx.beginPath()
    for x = 8, 312, 14 do
      local sy = 218.0 - clamp(-z, -20.0, 38.0) * 0.12 + sin(x * 0.05 + z * 0.14) * 1.4
      local px, py = projectSpace(x, sy, z)
      if x == 8 then gfx.moveTo(px, py) else gfx.lineTo(px, py) end
    end
    glowPathStroke((z > 8) and "#64b6d8" or "#3a7894", 0.58, (z > 8) and 0.36 or 0.22)
  end

  -- Sort Seiryu stones far-to-near (painter order) before rendering Holo3D shells + ridges
  local order = { 1, 2, 3, 4, 5, 6 }
  table.sort(order, function(a, b) return streamStones[a].z < streamStones[b].z end)
  holo.camera(0, 0, 0, FOCAL_LEN, FOCAL_LEN, 160.0, VANISH_Y, 160.0, 0.0)
  for i = 1, #order do
    drawStreamStone(streamStones[order[i]])
  end
end

local function drawTank4Bg()
  gfx.clear("#000000")
  -- 1. Subtle diagonal Tyndall light shafts on pure black deep sea
  local shafts = {
    {  58.0,  98.0, 26.0, 0.040 },
    { 152.0, 198.0, 34.0, 0.055 },
    { 246.0, 286.0, 22.0, 0.040 },
  }
  for i = 1, #shafts do
    local xT, xB, hw, al = shafts[i][1], shafts[i][2], shafts[i][3], shafts[i][4]
    gfx.poly({ xT - hw * 0.45, 6.0, xT + hw * 0.45, 6.0, xB + hw, 178.0, xB - hw, 178.0 }, true, true, "#1d84b5", 0.0, al)
  end

  -- 2. Deep ocean canyon contour strata (z = -72 .. -12)
  local zs = { -72.0, -52.0, -32.0, -12.0 }
  gfx.beginPath()
  for zi = 1, #zs do
    local z = zs[zi]
    for x = -60, WIDTH + 60, 14 do
      local d1 = (x - 36.0) / 56.0
      local d2 = (x - 284.0) / 62.0
      local canyon = 216.0 - 14.0 * exp(-(d1 * d1)) - 18.0 * exp(-(d2 * d2)) + sin(x * 0.04 + z * 0.1) * 2.2
      local px, py = projectSpace(x, canyon, z)
      if x == -60 then gfx.moveTo(px, py) else gfx.lineTo(px, py) end
    end
  end
  glowPathStroke("#1f5a78", 0.48, 0.36)

  -- 3. Panoramic tri-panel acrylic vertical seams + arch frame + gallery handrail
  gfx.alpha(0.14)
  gfx.lineWidth(0.55)
  gfx.strokeStyle("#389cc4")
  gfx.beginPath()
  gfx.moveTo(106.5, 8.0); gfx.lineTo(106.5, 224.0)
  gfx.moveTo(213.5, 8.0); gfx.lineTo(213.5, 224.0)
  gfx.stroke()

  gfx.beginPath()
  gfx.moveTo(0.0, 11.0); gfx.quadTo(160.0, 3.5, 320.0, 11.0)
  gfx.moveTo(0.0, 224.0); gfx.quadTo(160.0, 228.5, 320.0, 224.0)
  glowPathStroke("#2d82a8", 0.85, 0.52)

  gfx.alpha(0.42)
  gfx.lineWidth(0.72)
  gfx.strokeStyle("#1b4e68")
  gfx.beginPath()
  gfx.moveTo(12.0, 232.0); gfx.lineTo(308.0, 232.0)
  for rx = 28, 292, 44 do
    gfx.moveTo(rx, 232.0); gfx.lineTo(rx, 239.0)
  end
  gfx.stroke()
  gfx.alpha(1.0)
end

local function drawStaticTankBg(mode)
  if mode == 1 then drawTank1Bg()
  elseif mode == 2 then drawTank2Bg()
  elseif mode == 3 then drawTank3Bg()
  elseif mode == 4 then drawTank4Bg()
  else drawTank0Bg() end
end

-- ===== Lifecycle Hooks =====
function init()
  if initialized then return end
  buildMotes()
  buildPlantedAquascape()
  buildAltumBiotope()
  buildStreamBiotope()
  loadAllFromKv()
  syncActiveTank()
  initialized = true
end

function step(dt, inp)
  if not initialized then init() end
  local d = clamp(dt or 0.0167, 0.001, 0.1)

  if abs(tankSlide) > 0.2 then
    tankSlide = tankSlide * exp(-d * 18.0)
  else
    tankSlide = 0.0
  end

  local roll = (inp and inp.roll) or 0.0
  local pitch = (inp and inp.pitch) or 0.0
  local energy = (inp and inp.energy) or 0.0
  local cue = holo.aquaStep(d, roll, pitch, energy)

  if cue == "catch" then
    savePendingTimer = 1.15
  end

  -- Persist live state after fishing catches or periodically (low flash wear)
  if savePendingTimer > 0.0 then
    savePendingTimer = savePendingTimer - d
    if savePendingTimer <= 0.0 then
      if holo.aquaBusy() then
        savePendingTimer = 0.05
      else
        pullActiveTank()
        saveTankToKv(tankMode)
        if tankMode == 0 then savePlantsToKv() end
        saveMetaToKv()
        lastKnownFishCount = #tankSlots[tankMode].fish
      end
    end
  end

  periodicSaveTimer = periodicSaveTimer + d
  if periodicSaveTimer >= 45.0 and not holo.aquaBusy() then
    periodicSaveTimer = 0.0
    pullActiveTank()
    local curN = #tankSlots[tankMode].fish
    if curN ~= lastKnownFishCount then
      saveTankToKv(tankMode)
      lastKnownFishCount = curN
    end
    if eaten ~= lastSavedEaten or caughtCount ~= lastSavedCaught then
      saveMetaToKv()
    end
    if tankMode == 0 then savePlantsToKv() end
  end

  if cue and not (inp and inp.thumbnail) then
    sfx.play(cue)
    return cue
  end
  return nil
end

function render(inp)
  if not initialized then init() end
  if not autoClearOff then
    gfx.autoClear(false)
    autoClearOff = true
  end

  local mirror = (inp and inp.mirror) and true or false
  local dx = (abs(tankSlide) > 0.25) and floor(tankSlide + (tankSlide >= 0 and 0.5 or -0.5)) or 0
  local bgKey = tankMode * 2 + (mirror and 1 or 0) + 1

  if not gfx.bgCache(bgKey, dx) then
    gfx.save()
    if mirror then
      gfx.translate(0.0, HEIGHT)
      gfx.scale(1.0, -1.0)
    end
    drawStaticTankBg(tankMode)
    gfx.restore()
    gfx.bgSave(bgKey)
    if dx ~= 0 then
      gfx.bgCache(bgKey, dx)
    end
  end

  local camCx = 160.0 + ((abs(tankSlide) > 0.25) and tankSlide or 0.0)
  if mirror then
    gfx.save()
    gfx.translate(0.0, HEIGHT)
    gfx.scale(1.0, -1.0)
    holo.aquaRender(camCx, true)
    gfx.restore()
  else
    holo.aquaRender(camCx, false)
  end
end

function on_primary()
  if not initialized then init() end
  local cue = holo.aquaAct("primary")
  if cue then sfx.play(cue) end
end

function on_secondary()
  if not initialized then init() end
  local cue = holo.aquaAct("scare")
  if cue then sfx.play(cue) end
end

function on_knock()
  if not initialized then init() end
  local cue = holo.aquaAct("knock")
  if cue then sfx.play(cue) end
end

function on_tilt(dir)
  if not initialized then init() end
  if holo.aquaBusy() then return end
  local stepDir = (dir >= 0) and 1 or -1
  switchTank((tankMode + (stepDir > 0 and 1 or (TANK_COUNT - 1))) % TANK_COUNT, stepDir)
  sfx.play("aqua_tank")
end

function on_command(cmd, arg)
  if not initialized then init() end
  if not cmd then return end
  if cmd == "tilt_left" then
    if holo.aquaBusy() then return end
    switchTank((tankMode + TANK_COUNT - 1) % TANK_COUNT, -1)
    sfx.play("aqua_tank")
  elseif cmd == "tilt_right" then
    if holo.aquaBusy() then return end
    switchTank((tankMode + 1) % TANK_COUNT, 1)
    sfx.play("aqua_tank")
  elseif cmd == "switch_tank" or cmd == "tank" then
    local ti = arg and tonumber(arg) or nil
    if ti and ti >= 0 and ti < TANK_COUNT then
      ti = floor(ti)
      switchTank(ti, (ti >= tankMode) and 1 or -1)
    else
      switchTank((tankMode + 1) % TANK_COUNT, 1)
    end
  elseif cmd == "feed" then
    local fx = (arg and arg ~= "") and tonumber(arg) or -1.0
    local cue = holo.aquaAct("feed", fx or -1.0)
    if cue then sfx.play(cue) end
  elseif cmd == "scare" then
    local cue = holo.aquaAct("scare")
    if cue then sfx.play(cue) end
  elseif cmd == "tool" then
    holo.aquaAct("secondary")
  elseif cmd == "cast" then
    local cx = (arg and arg ~= "") and tonumber(arg) or -1.0
    local cue = holo.aquaAct("cast", cx or -1.0)
    if cue then sfx.play(cue) end
  elseif cmd == "reel" then
    local cue = holo.aquaAct("reel")
    if cue then sfx.play(cue) end
  elseif cmd == "grab" then
    local xs, ys
    if arg and arg ~= "" then
      xs, ys = match(arg, "^(-?%d+%.?%d*),(-?%d+%.?%d*)$")
    end
    local cue
    if xs and ys then
      cue = holo.aquaAct("grab", tonumber(xs) or 160.0, tonumber(ys) or 120.0)
    else
      cue = holo.aquaAct("grab")
    end
    if cue then sfx.play(cue) end
  elseif cmd == "move_hand" then
    local xs, ys
    if arg and arg ~= "" then
      xs, ys = match(arg, "^(-?%d+%.?%d*),(-?%d+%.?%d*)$")
    end
    if xs and ys then
      holo.aquaAct("move_hand", tonumber(xs) or 160.0, tonumber(ys) or 120.0)
    elseif arg and arg ~= "" then
      holo.aquaAct("move_hand", tonumber(arg) or 160.0)
    end
  elseif cmd == "release" then
    holo.aquaAct("release")
  elseif cmd == "cancel" then
    holo.aquaAct("cancel")
  elseif cmd == "reset" then
    local ti = (arg and arg ~= "") and tonumber(arg) or -1
    resetTankToDefault(ti and floor(ti) or -1)
    sfx.play("aqua_tank")
  end
end

-- ===== Web Config Schema (1:1 AquariumScene::getConfigJson / applyConfig) =====
function on_config_get()
  if not initialized then init() end
  pullActiveTank()

  local parts = {}
  local n = 0
  local function emit(s) n = n + 1; parts[n] = s end

  emit(format(
    '{"ok":true,"tankMode":%d,"tankCount":%d,"maxTotalFish":%d,"maxTotalPlants":%d,"tankNames":[',
    tankMode, TANK_COUNT, CAPACITY, MAX_MARINE_PLANTS
  ))
  for t = 1, TANK_COUNT do
    if t > 1 then emit(",") end
    emit('"' .. TANK_NAMES[t] .. '"')
  end

  emit('],"fishSpecies":[')
  for k = 0, FISH_KIND_COUNT - 1 do
    if k > 0 then emit(",") end
    local sp = SPECIES[k]
    emit(format('{"id":"%s","name":"%s","max":%d}', sp.id, sp.name, sp.max))
  end

  emit('],"plantSpecies":[')
  for p = 0, PLANT_KIND_COUNT - 1 do
    if p > 0 then emit(",") end
    local pl = PLANT_SPECIES[p]
    emit(format('{"id":"%s","name":"%s","max":%d}', pl.id, pl.name, pl.max))
  end

  emit('],"tanks":[')
  for t = 0, TANK_COUNT - 1 do
    if t > 0 then emit(",") end
    local fc = {}
    for k = 0, FISH_KIND_COUNT - 1 do fc[k] = 0 end
    local src = tankSlots[t].fish
    for i = 1, #src do
      local fk = src[i].kind
      if fk and fk >= 0 and fk < FISH_KIND_COUNT then
        fc[fk] = fc[fk] + 1
      end
    end
    emit(format('{"mode":%d,"fish":[', t))
    for k = 0, FISH_KIND_COUNT - 1 do
      if k > 0 then emit(",") end
      emit(tostring(fc[k]))
    end
    emit("]}")
  end

  local pc = {}
  for p = 0, PLANT_KIND_COUNT - 1 do pc[p] = 0 end
  local pSrc = tankSlots[0].plants or {}
  for i = 1, #pSrc do
    local pk = pSrc[i].kind
    if pk and pk >= 0 and pk < PLANT_KIND_COUNT then
      pc[pk] = pc[pk] + 1
    end
  end
  emit('],"marinePlants":[')
  for p = 0, PLANT_KIND_COUNT - 1 do
    if p > 0 then emit(",") end
    emit(tostring(pc[p]))
  end
  emit("]}")

  return concat(parts)
end

function on_config_set(action, payload)
  if not initialized then init() end
  local tankStr = getQueryParam(payload, "tank")
  local targetTank = tankMode
  local resetAll = false
  if tankStr then
    if tankStr == "all" then
      resetAll = true
    else
      targetTank = tonumber(tankStr) or -1
    end
  end
  if not resetAll and (targetTank < 0 or targetTank >= TANK_COUNT) then
    return false, "无效的鱼缸编号 (0~4)"
  end
  targetTank = floor(targetTank)

  if action == "reset" then
    resetTankToDefault(resetAll and -1 or targetTank)
    return true
  end

  local fishStr = getQueryParam(payload, "fish")
  local plantStr = getQueryParam(payload, "plants")
  if not fishStr and not plantStr then
    return false, "请提供 fish 或 plants 参数"
  end

  local newFish = {}
  if fishStr then
    for k = 0, FISH_KIND_COUNT - 1 do newFish[k] = 0 end
    local kvMode = (fishStr:find(":", 1, true) ~= nil)
    local idx = 0
    for tok in gmatch(fishStr, "[^,]+") do
      local spIdx, cnt = -1, 0
      if kvMode then
        local id, cs = match(tok, "^([^:]+):(-?%d+)$")
        if id and FISH_ID_TO_KIND[id] ~= nil then
          spIdx = FISH_ID_TO_KIND[id]
          cnt = tonumber(cs) or 0
        end
      else
        spIdx = idx
        idx = idx + 1
        cnt = tonumber(tok) or 0
      end
      if spIdx >= 0 and spIdx < FISH_KIND_COUNT then
        if cnt < 0 then cnt = 0 end
        local sp = SPECIES[spIdx]
        if cnt > sp.max then
          return false, format("%s 超过单种上限 (%d 条)", sp.name, sp.max)
        end
        newFish[spIdx] = floor(cnt)
      end
    end
    local totalFish = 0
    for k = 0, FISH_KIND_COUNT - 1 do totalFish = totalFish + newFish[k] end
    if totalFish > CAPACITY then
      return false, format("全缸总鱼数超过上限 (%d/%d)", totalFish, CAPACITY)
    end
  end

  local newPlants = {}
  if plantStr then
    for p = 0, PLANT_KIND_COUNT - 1 do newPlants[p] = 0 end
    local kvMode = (plantStr:find(":", 1, true) ~= nil)
    local idx = 0
    for tok in gmatch(plantStr, "[^,]+") do
      local plIdx, cnt = -1, 0
      if kvMode then
        local id, cs = match(tok, "^([^:]+):(-?%d+)$")
        if id and PLANT_ID_TO_KIND[id] ~= nil then
          plIdx = PLANT_ID_TO_KIND[id]
          cnt = tonumber(cs) or 0
        end
      else
        plIdx = idx
        idx = idx + 1
        cnt = tonumber(tok) or 0
      end
      if plIdx >= 0 and plIdx < PLANT_KIND_COUNT then
        if cnt < 0 then cnt = 0 end
        local pl = PLANT_SPECIES[plIdx]
        if cnt > pl.max then
          return false, format("%s 超过单种上限 (%d 株)", pl.name, pl.max)
        end
        newPlants[plIdx] = floor(cnt)
      end
    end
    local totalPlants = 0
    for p = 0, PLANT_KIND_COUNT - 1 do totalPlants = totalPlants + newPlants[p] end
    if totalPlants > MAX_MARINE_PLANTS then
      return false, format("深海缸总水草数超过上限 (%d/%d)", totalPlants, MAX_MARINE_PLANTS)
    end
  end

  if targetTank ~= tankMode then
    switchTank(targetTank, 1)
  end
  if fishStr then
    populateTankFish(targetTank, newFish)
  end
  if plantStr then
    populateMarinePlants(newPlants)
  end
  return true
end
