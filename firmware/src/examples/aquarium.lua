-- @id: aquarium
-- @name: 赛博鱼缸
-- @short: 赛博鱼缸
-- @ver: 2.9.3
-- @ptip: 甩竿垂钓 / 提竿收线
-- @stip: 惊鱼散游 / 水草吐泡
-- @ktip: 投喂鱼粮 / 咬钩提竿
--
-- 赛博鱼缸 · 全息生态旗舰版 (1:1 无损 Lua 5.4 移植自 firmware/apps/aquarium/aquarium_scene.h)
-- 完整包含：
--   * 5 大 3D 全息生态缸（0:深海珊瑚缸 / 1:水下森林草缸 / 2:南美埃及神仙缸 / 3:青龙石溪流缸 / 4:海洋馆巨幕缸）
--   * 全部 17 种 3D 体积生物（魔鬼鱼 B 样条双翼、水母 16 节触须、海马 20 点 S 躯干、螃蟹步态、220px 蓝鲸、鲸鲨、锤头鲨、大白鲨、金枪鱼、埃及神仙、黑尾大勾、小丑鱼、蓝倒吊、河豚、斗鱼、红绿灯、樱花虾/医生虾）
--   * 6 种动态弹簧尾流海藻 + 草缸羽状绿菊森林/牛毛毡草坪/氧气泡 + 喂食、垂钓破水飞升、体感切缸与网页配鱼接口

WIDTH = 320.0
HEIGHT = 240.0
FLOOR_Y = 218.0
BED_Y = 226.0
NEAR_FLOOR = 208.0
CAPACITY = 18
FOCAL_LEN = 205.0
VANISHING_Y = 112.0
SWALLOW_TIME = 0.28
BITE_TIME = 0.78
TANK_COUNT = 5
MAX_MARINE_PLANTS = 6
local PI = 3.141592653589793
local TAU = 6.283185307179586

PLANT_SLOTS = { 31, 62, 99, 136, 177, 211, 280, 302 }

local sin, cos, sqrt, abs, floor, ceil, min, max, exp, atan2 =
  math.sin, math.cos, math.sqrt, math.abs, math.floor, math.ceil, math.min, math.max, math.exp, math.atan

local function clamp(v, lo, hi)
  if v < lo then return lo end
  if v > hi then return hi end
  return v
end
local function unit(v) return clamp(v, 0.0, 1.0) end
local function mix(a, b, t) return a + (b - a) * t end
local function ease(v, target, rate, dt) return mix(v, target, 1.0 - exp(-rate * dt)) end
local function pulsef(angle) return 0.5 + 0.5 * cos(angle) end
local function angleDelta(target, source)
  local d = target - source
  return atan2(sin(d), cos(d))
end
local function wrapTau(a)
  a = a % TAU
  if a < 0.0 then a = a + TAU end
  return a
end
local function hypot2(x, y) return sqrt(x * x + y * y) end
local function hypot3(x, y, z) return sqrt(x * x + y * y + z * z) end

-- ===== Fish & Plant Species Tables (0-based indices matching C++ enums 1:1) =====
FISH_TETRA      = 0
FISH_TANG       = 1
FISH_RAY        = 2
FISH_JELLY      = 3
FISH_PUFFER     = 4
FISH_CLOWN      = 5
FISH_SEAHORSE   = 6
FISH_CRAB       = 7
FISH_BETTA      = 8
FISH_SHRIMP     = 9
FISH_ALTUM      = 10
FISH_BLACKTAIL  = 11
FISH_SHARK      = 12
FISH_WHALESHARK = 13
FISH_HAMMERHEAD = 14
FISH_WHALE      = 15
FISH_TUNA       = 16
FISH_KIND_COUNT = 17

local function isSharkKind(k)
  return k == FISH_SHARK or k == FISH_WHALESHARK or k == FISH_HAMMERHEAD
end
local function isOceanGiantKind(k)
  return isSharkKind(k) or k == FISH_WHALE
end
local function isPelagicCruiserKind(k)
  return isOceanGiantKind(k) or k == FISH_TUNA
end

local SPECIES_TABLE = {
  [0]  = { id="tetra",      name="红绿灯鱼",   size=1.00, speed=32.0, y=92.0,  range=54.0, colors={"#69efff","#fb719e","#ffde83"}, snoutX=17.0, snoutY=0.0,  swim={active=true,  cadence=3.0,  thrust=0.60, depth=47.0, turn=5.7,  body=6.5, width=2.6}, max=10 },
  [1]  = { id="tang",       name="蓝倒吊",     size=1.20, speed=20.0, y=120.0, range=56.0, colors={"#59bbff","#ffe591","#a992ff"}, snoutX=20.0, snoutY=0.0,  swim={active=true,  cadence=1.9,  thrust=0.27, depth=53.0, turn=3.4,  body=2.7, width=4.4}, max=4  },
  [2]  = { id="ray",        name="魔鬼鱼",     size=1.20, speed=28.0, y=126.0, range=58.0, colors={"#6ef7ff","#8c86ff","#ffd080"}, snoutX=17.0, snoutY=1.0,  swim={active=false, cadence=0,    thrust=0,    depth=0,    turn=0,    body=0,   width=0  }, max=3  },
  [3]  = { id="jelly",      name="水母",       size=1.00, speed=8.0,  y=64.0,  range=40.0, colors={"#bc8dff","#ff83d7","#70f7df"}, snoutX=0.0,  snoutY=0.0,  swim={active=false, cadence=0,    thrust=0,    depth=0,    turn=0,    body=0,   width=0  }, max=2  },
  [4]  = { id="puffer",     name="河豚",       size=1.12, speed=16.0, y=128.0, range=50.0, colors={"#ffcb7d","#91ffbc","#ff96b7"}, snoutX=12.0, snoutY=2.0,  swim={active=true,  cadence=3.9,  thrust=0.19, depth=44.0, turn=3.3,  body=0.9, width=6.3}, max=3  },
  [5]  = { id="clown",      name="小丑鱼",     size=1.06, speed=20.0, y=165.0, range=30.0, colors={"#ff9e76","#f5ebcc","#ff6cae"}, snoutX=18.0, snoutY=0.0,  swim={active=true,  cadence=2.4,  thrust=0.32, depth=30.0, turn=5.1,  body=4.6, width=3.7}, max=4  },
  [6]  = { id="seahorse",   name="海马",       size=1.00, speed=10.0, y=150.0, range=46.0, colors={"#ffb371","#f67fa8","#fde193"}, snoutX=14.0, snoutY=-9.0, swim={active=true,  cadence=6.4,  thrust=0.07, depth=25.0, turn=2.8,  body=0.0, width=2.8}, max=4  },
  [7]  = { id="crab",       name="螃蟹",       size=1.05, speed=15.0, y=FLOOR_Y,range=0.0, colors={"#ff819f","#fdb974","#ef8bd7"}, snoutX=0.0,  snoutY=-4.0, swim={active=false, cadence=0,    thrust=0,    depth=0,    turn=0,    body=0,   width=0  }, max=2  },
  [8]  = { id="betta",      name="斗鱼",       size=1.15, speed=17.0, y=88.0,  range=54.0, colors={"#53eddb","#ed74df","#9691ff"}, snoutX=17.0, snoutY=-1.0, swim={active=true,  cadence=1.55, thrust=0.42, depth=49.0, turn=3.8,  body=4.3, width=3.0}, max=3  },
  [9]  = { id="shrimp",     name="医生虾",     size=1.00, speed=12.0, y=194.0, range=16.0, colors={"#ff9b94","#ffe2ad","#90f7e4"}, snoutX=8.0,  snoutY=1.0,  swim={active=true,  cadence=3.4,  thrust=0.16, depth=18.0, turn=4.6,  body=0.0, width=2.6}, max=8  },
  [10] = { id="altum",      name="埃及神仙鱼", size=0.92, speed=12.0, y=112.0, range=52.0, colors={"#eef7ff","#ffe099","#c88238"}, snoutX=16.0, snoutY=0.0,  swim={active=true,  cadence=1.45, thrust=0.22, depth=44.0, turn=3.0,  body=1.8, width=1.9}, max=12 },
  [11] = { id="blacktail",  name="黑尾大勾",   size=0.78, speed=54.0, y=96.0,  range=54.0, colors={"#dff7ff","#7ee2f8","#ffd98c"}, snoutX=16.5, snoutY=0.0,  swim={active=true,  cadence=4.6,  thrust=0.88, depth=48.0, turn=6.8,  body=6.4, width=3.2}, max=18 },
  [12] = { id="shark",      name="远洋大白鲨", size=1.78, speed=36.0, y=110.0, range=76.0, colors={"#70e8ff","#b8f6ff","#dffbff"}, snoutX=28.0, snoutY=0.5,  swim={active=true,  cadence=0.96, thrust=0.21, depth=56.0, turn=1.25, body=4.6, width=4.6}, max=5  },
  [13] = { id="whaleshark", name="星斑鲸鲨",   size=2.02, speed=18.0, y=112.0, range=72.0, colors={"#58d4ff","#9cf2ff","#fff5c8"}, snoutX=27.0, snoutY=0.5,  swim={active=true,  cadence=0.68, thrust=0.14, depth=58.0, turn=1.05, body=3.8, width=5.8}, max=2  },
  [14] = { id="hammerhead", name="双髻锤头鲨", size=1.74, speed=28.5, y=114.0, range=76.0, colors={"#5ef2e4","#9effea","#ffe699"}, snoutX=25.0, snoutY=0.5,  swim={active=true,  cadence=0.94, thrust=0.20, depth=54.0, turn=1.35, body=4.9, width=4.2}, max=4  },
  [15] = { id="whale",      name="深海蓝鲸",   size=2.92, speed=12.5, y=116.0, range=62.0, colors={"#52c8ff","#98ebff","#e8fbff"}, snoutX=34.0, snoutY=1.4,  swim={active=true,  cadence=0.48, thrust=0.12, depth=44.0, turn=0.65, body=7.8, width=7.8}, max=2  },
  [16] = { id="tuna",       name="蓝鳍金枪鱼", size=1.38, speed=78.0, y=108.0, range=82.0, colors={"#56e8ff","#c4f6ff","#ffe084"}, snoutX=22.0, snoutY=0.2,  swim={active=true,  cadence=2.55, thrust=0.34, depth=56.0, turn=1.85, body=4.2, width=3.4}, max=6  },
}

PLANT_KELP      = 0
PLANT_SEA_GRAPE = 1
PLANT_KAJIME    = 2
PLANT_GELIDIUM  = 3
PLANT_KOMBU     = 4
PLANT_BULL_KELP = 5
PLANT_KIND_COUNT = 6

local PLANT_SPECIES = {
  [0] = { id="kelp",     name="海带",         cycleHours=32.0, height=49.0,  minHeight=0.0,   spread=15.0, shoots=3, flex=1.20, color="#57c7a0", blade={hasBlade=true,  width=4.70, stalk=0.15, sway=0.0}, max=3 },
  [1] = { id="seaGrape", name="海葡萄",       cycleHours=54.0, height=23.0,  minHeight=0.0,   spread=13.0, shoots=5, flex=0.42, color="#a1ce82", blade={hasBlade=false, width=0.00, stalk=0.00, sway=0.0}, max=3 },
  [2] = { id="kajime",   name="甘苔",         cycleHours=24.0, height=40.0,  minHeight=0.0,   spread=10.0, shoots=3, flex=0.92, color="#60c5bb", blade={hasBlade=false, width=0.00, stalk=0.00, sway=0.0}, max=3 },
  [3] = { id="gelidium", name="石花菜",       cycleHours=36.0, height=34.0,  minHeight=0.0,   spread=12.0, shoots=2, flex=0.71, color="#e7969d", blade={hasBlade=false, width=0.00, stalk=0.00, sway=0.0}, max=3 },
  [4] = { id="kombu",    name="昆布",         cycleHours=48.0, height=105.0, minHeight=94.0,  spread=13.0, shoots=5, flex=1.10, color="#78d6b0", blade={hasBlade=true,  width=1.65, stalk=0.06, sway=6.0}, max=2 },
  [5] = { id="bullKelp", name="南部黄牛昆布", cycleHours=72.0, height=116.0, minHeight=102.0, spread=16.0, shoots=3, flex=0.90, color="#d9b473", blade={hasBlade=true,  width=3.10, stalk=0.29, sway=9.0}, max=2 },
}

FISHING_IDLE       = 0
FISHING_WAITING    = 1
FISHING_BITING     = 2
FISHING_LANDING    = 3
FISHING_RETRACTING = 4

TOOL_FEED = 0
TOOL_ROD  = 1
TOOL_HAND = 2

local BAKED_PROF9 = {}
local BAKED_PROF15 = {}
do
  local function sampleSmoothProfile(ctrl, nOut)
    local nCtrl = #ctrl
    local out = {}
    for k = 0, nOut - 1 do
      local fk = (k / (nOut - 1)) * (nCtrl - 1)
      local i1 = floor(fk)
      if i1 >= nCtrl - 1 then i1 = nCtrl - 2 end
      local t = fk - i1
      local i0 = (i1 > 0) and (i1 - 1) or 0
      local i2 = i1 + 1
      local i3 = (i2 + 1 < nCtrl) and (i2 + 1) or (nCtrl - 1)
      local t2 = t * t
      local t3 = t2 * t
      local p0, p1, p2, p3 = ctrl[i0 + 1], ctrl[i1 + 1], ctrl[i2 + 1], ctrl[i3 + 1]
      local row = {}
      for c = 1, 3 do
        local v = 0.5 * ((2.0 * p1[c]) + (-p0[c] + p2[c]) * t +
                         (2.0 * p0[c] - 5.0 * p1[c] + 4.0 * p2[c] - p3[c]) * t2 +
                         (-p0[c] + 3.0 * p1[c] - 3.0 * p2[c] + p3[c]) * t3)
        if c > 1 and v < 0.25 then v = 0.25 end
        row[c] = v
      end
      out[k + 1] = row
    end
    return out
  end

  local RAW_CTRL = {
    [FISH_TETRA]      = {{-12,1.0,0.9},{-7,3.5,1.8},{1,4.4,2.6},{9,3.4,2.1},{17,0.6,0.6}},
    [FISH_TANG]       = {{-12,1.4,1.6},{-7,7.2,3.1},{1,10.0,4.9},{10,7.5,3.8},{15,3.4,2.3},{20,0.7,0.7}},
    [FISH_CLOWN]      = {{-12,1.5,1.5},{-7,5.9,3.1},{2,7.7,4.2},{12,6.1,3.6},{17.5,2.5,1.3}},
    [FISH_BETTA]      = {{-11,1.2,0.8},{-6,4.1,2.5},{2,5.7,3.2},{10,4.3,2.2},{17,0.8,0.7}},
    [FISH_SHRIMP]     = {{-3,2.8,2.0},{1,3.7,3.1},{6,4.3,3.4},{10,2.8,2.2},{12,0.7,0.6}},
    [FISH_ALTUM]      = {{-9.5,1.4,0.6},{-4.5,9.2,1.3},{2.0,13.4,1.8},{8.0,8.2,1.6},{12.5,3.2,1.0},{16.0,0.5,0.4}},
    [FISH_BLACKTAIL]  = {{-11.5,1.3,1.2},{-6.0,4.2,2.6},{1.5,5.2,3.4},{9.5,3.9,2.6},{16.8,0.7,0.7}},
    [FISH_SHARK]      = {{-22.5,1.2,1.1},{-12.5,3.4,2.8},{-1.0,6.0,4.5},{10.0,5.7,4.3},{19.8,3.5,2.9},{28.5,0.6,0.8}},
    [FISH_WHALESHARK] = {{-22.0,1.4,1.3},{-12.0,4.0,3.6},{-1.0,6.4,5.6},{10.5,6.2,6.0},{20.5,4.6,5.8},{27.5,2.0,5.2}},
    [FISH_HAMMERHEAD] = {{-22.0,1.2,1.0},{-12.5,3.1,2.5},{-1.0,5.4,4.0},{10.0,5.1,3.8},{18.8,3.1,2.6},{24.8,1.1,1.8}},
    [FISH_WHALE]      = {{-30.5,1.8,1.5},{-19.0,4.5,3.6},{-7.0,7.7,6.2},{4.5,9.2,7.8},{16.0,8.8,7.8},{26.5,6.0,6.2},{34.5,1.9,3.4}},
    [FISH_TUNA]       = {{-17.5,1.0,0.9},{-10.2,3.4,2.4},{-1.5,6.4,4.2},{7.8,6.6,4.4},{15.8,4.0,2.8},{22.2,0.6,0.9}},
  }
  for k, ctrl in pairs(RAW_CTRL) do
    if isPelagicCruiserKind(k) then
      BAKED_PROF15[k] = sampleSmoothProfile(ctrl, 15)
    else
      BAKED_PROF9[k] = sampleSmoothProfile(ctrl, 9)
    end
  end
  local puf0 = {}
  for i = 0, 8 do
    local t = (i - 4.0) * 0.25
    local dep = sqrt(max(0.0, 1.0 - t * t))
    puf0[i + 1] = { t * 12.0, 0.5 + dep * 9.0, 0.5 + dep * 6.5 }
  end
  BAKED_PROF9[FISH_PUFFER] = puf0
end

local MANTA_STATIONS = {
  { span=0.00, lead= 17.0, trail=-16.0, bend=0.0 },
  { span=0.17, lead= 15.7, trail=-17.0, bend=0.17^1.56 },
  { span=0.36, lead= 12.0, trail=-17.4, bend=0.36^1.56 },
  { span=0.56, lead=  6.8, trail=-18.5, bend=0.56^1.56 },
  { span=0.75, lead= -0.5, trail=-19.8, bend=0.75^1.56 },
  { span=0.90, lead= -8.2, trail=-19.2, bend=0.90^1.56 },
  { span=0.98, lead=-14.2, trail=-17.8, bend=0.98^1.56 },
  { span=1.06, lead=-18.2, trail=-18.2, bend=1.08 },
}

-- ===== Scene State & Deterministic 32-bit xorshift RNG =====
local rngState = 0xC7BE2026
local nextFishId = 1
local nextFoodId = 1

local simTime = 0.0
local stepAccum = 0.0
local fish = {}
local plants = {}
local food = {}
local ripples = {}
local bubbles = {}
local pearls = {}
local motes = {}

local nextBubble = 3.2
local nextPearl = 0.22
local eaten = 0
local lastEater = nil
local reefX, reefY = 253.0, 215.0

local fishing = {}
local hand = {}
local toolMode = TOOL_FEED
local castForce = 0.75

local tankMode = 0
local tankSlide = 0.0
local tankBadgeTimer = 0.0
local tankSlots = {}

local scapeStems = {}
local scapeMossPads = {
  { x=0, y=0, z=0, rx=0, ry=0, rz=0 },
  { x=0, y=0, z=0, rx=0, ry=0, rz=0 },
  { x=0, y=0, z=0, rx=0, ry=0, rz=0 },
  { x=0, y=0, z=0, rx=0, ry=0, rz=0 },
}
local scapeCarpet = {}
local altumRoots = {}
local altumLeaves = {}
local streamStones = {}
local bakedStreamStones = nil
local tank1SoilRaw = nil
local tank1SoilMirrorRaw = nil
local bakedBgSimTime = {}

local cursorX, cursorY = 160.0, 160.0
local lastFeedX, lastCastX, lastCastY = 160.0, 160.0, 136.0
local pendingCue = nil

local function rand01()
  local x = rngState
  x = x ~ (x << 13)
  x = x ~ (x >> 17)
  x = x ~ (x << 5)
  rngState = x
  return (x & 0x00FFFFFF) / 16777216.0
end

local function randSeedFromRand01()
  -- Matches C++ float32 `(uint32_t)(rand01() * 4294967295.0f) + 17u` where 4294967295.0f == 2^32
  rand01()
  return ((rngState & 0x00FFFFFF) << 8) + 17
end

local function between(lo, hi)
  return lo + (hi - lo) * rand01()
end

local function stirHardwareEntropy()
  local tInt = floor(simTime * 100000.0)
  local mixV = tInt * 0x9E3779B1 + 0x9E3779B9
  rngState = rngState ~ mixV
  if rngState == 0 then rngState = 0xC7BE2026 end
end

local function pickRandomSpotX(lastX, margin)
  margin = margin or 28.0
  stirHardwareEntropy()
  local nx = between(margin, WIDTH - margin)
  local tries = 0
  while tries < 8 and abs(nx - lastX) < 58.0 do
    stirHardwareEntropy()
    nx = between(margin, WIDTH - margin)
    tries = tries + 1
  end
  return nx
end

-- ===== Camera & 3D Projection (camYaw=0, camPitch=0, camRoll=0, focal=205) =====
local camCx = 160.0

local function depthScale(z)
  local den = FOCAL_LEN - z
  if den < 35.0 then den = 35.0 end
  return FOCAL_LEN / den
end

local function projectSpace(x, y, z)
  local den = FOCAL_LEN - z
  if den < 24.0 then den = 24.0 end
  local sc = FOCAL_LEN / den
  return camCx + (x - 160.0) * sc, VANISHING_Y + (y + z * 0.24 - VANISHING_Y) * sc, z, sc
end

local function aquasoilY(x, z)
  z = z or 0.0
  local dxL = (x - 68.0) / 62.0
  local dxR = (x - 252.0) / 58.0
  local leftMound = 16.0 * exp(-(dxL * dxL))
  local rightMound = 14.0 * exp(-(dxR * dxR))
  local backSlope = clamp(-z, -24.0, 48.0) * 0.12
  return FLOOR_Y + 6.0 - leftMound - rightMound - backSlope
end

-- ===== Plants Subsystem (1:1 port of CyberAquariumApp::Plants) =====
local function plantUpdateGrowth(plant, progress)
  local p = progress % 1.0
  if p < 0.0 then p = p + 1.0 end
  plant.progress = p
  plant.stageIdx = (p < 0.12) and 0 or ((p < 0.50) and 1 or ((p < 0.76) and 2 or 3))
  local fraction = unit(min(p / 0.5, (1.0 - p) / 0.24))
  plant.growth = 0.24 + 0.76 * fraction * fraction * (3.0 - 2.0 * fraction)
end

local function plantGrow(plant, seconds)
  plantUpdateGrowth(plant, plant.progress + seconds / (PLANT_SPECIES[plant.kind].cycleHours * 3600.0))
end

local function plantCreate(kind, seed, x, y, progress)
  progress = progress or 0.5
  local ptype = PLANT_SPECIES[kind]
  local state = seed
  local function rnd()
    state = state * 1664525 + 1013904223
    return ((state >> 16) * 65536.0 + (state & 0xFFFF)) / 4294967296.0
  end
  local size = 0.82 + 0.30 * rnd()
  local count = ptype.shoots + floor(rnd() * 2.0)
  local shoots = {}
  local maxH = 1.0
  for i = 0, count - 1 do
    local side = (count > 1) and (2.0 * i / (count - 1) - 1.0) or 0.0
    local sh = {}
    sh.root = side * ((kind == PLANT_GELIDIUM) and 6.0 or 3.0)
    sh.reach = ptype.spread * size * (side + (rnd() - 0.5) * 0.25)
    sh.height = ptype.height * size * (1.0 - (ptype.blade.hasBlade and 0.22 or 0.33) * abs(side)) * (0.86 + 0.25 * rnd())
    sh.curve = (rnd() - 0.5) * 5.0
    sh.phase = rnd() * TAU
    sh.width = (0.8 + 0.45 * rnd()) * size
    sh.nodes = ((kind == PLANT_GELIDIUM) and 3 or 4) + floor(rnd() * 3.0)
    if sh.height > maxH then maxH = sh.height end
    shoots[#shoots + 1] = sh
  end
  local height = maxH
  if ptype.minHeight > 0.0 and maxH > 0.01 then
    local targetH = ptype.minHeight + (ptype.height - ptype.minHeight) * (size - 0.82) / 0.30
    local sc = targetH / maxH
    for i = 1, #shoots do shoots[i].height = shoots[i].height * sc end
    height = targetH
  end
  local plant = {
    kind = kind, seed = seed, x = x, y = y,
    shoots = shoots, height = height,
    phase = rnd() * TAU, bend = 0.0, velocity = 0.0, time = 0.0,
    progress = progress, growth = 0.8, stageIdx = 1
  }
  plantUpdateGrowth(plant, progress)
  return plant
end

local function plantStep(plant, fishList, time, dt)
  local ptype = PLANT_SPECIES[plant.kind]
  local flow = 4.6 * sin(time * 1.15 + plant.x * 0.021) + 2.0 * sin(time * 1.8 + plant.phase)
  local currentHeight = plant.height * plant.growth
  for i = 1, #fishList do
    local animal = fishList[i]
    local distFromRoot = plant.y - animal.y
    local sampleHeight = (ptype.minHeight > 0.0)
      and clamp(distFromRoot, 0.0, currentHeight)
      or (ptype.height * plant.growth * 0.55)
    local az = animal.hasManta and animal.manta.z or animal.z
    local dx = animal.x - plant.x
    if dx > -38.0 and dx < 38.0 then
      local gap = hypot3(dx, sampleHeight - distFromRoot, az)
      if gap < 38.0 then flow = flow + (1.0 - gap * (1.0 / 38.0)) * animal.vx * 0.45 end
    end
  end
  local target = clamp(flow, -16.0, 16.0) * ptype.flex
  plant.velocity = plant.velocity + ((target - plant.bend) * 24.0 - plant.velocity * 5.5) * dt
  plant.bend = plant.bend + plant.velocity * dt
  plant.time = time
end

local function plantSpineX(plant, shoot, t)
  local ptype = PLANT_SPECIES[plant.kind]
  local flutter = sin(plant.time * 1.65 + shoot.phase - t * 2.0) * ptype.flex
  local wave = (ptype.blade.sway ~= 0.0) and (sin(plant.time * 1.25 + shoot.phase - t * 6.0) * ptype.blade.sway) or 0.0
  return plant.growth * (shoot.root + shoot.reach * t + shoot.curve * sin(t * PI) +
                         t * t * (plant.bend + (flutter * 2.0 + wave) * t))
end

local function plantPerch(plant)
  local idx = floor(#plant.shoots / 2) + 1
  local sh = plant.shoots[idx]
  return plant.x + plantSpineX(plant, sh, 0.64), plant.y - sh.height * plant.growth * 0.64
end

-- ===== Manta Ray Subsystem =====
local function mantaCreate(f, heading)
  return {
    yaw = (heading < 0.0) and (PI - 0.64) or 0.64,
    yawRate = 0.0,
    pitch = -0.12,
    roll = heading * 0.16,
    z = -25.0,
    speed = 24.0,
    phase = 0.45 + f.phase * 0.12,
    effort = 0.81,
    turnBias = 0.0,
    cadence = 2.6 + f.phase * 0.12,
    turnSide = heading,
    goalX = (heading < 0.0) and 44.0 or (WIDTH - 44.0),
    goalY = f.y - 22.0,
    goalZ = 29.0
  }
end

local function mantaWorldTransform(f, x, y, side)
  local p = f.manta
  local cy, sy = cos(p.yaw), sin(p.yaw)
  local cp, sp = cos(p.pitch), sin(p.pitch)
  local cr, sr = cos(p.roll), sin(p.roll)
  local down = y * cr - side * sr
  local right = y * sr + side * cr
  local forward = x * cp - down * sp
  local vertical = x * sp + down * cp
  local across = forward * cy - right * sy
  local depth = forward * sy + right * cy
  local sz = f.size
  return f.x + across * sz, f.y + vertical * sz, p.z + depth * sz
end

local function mantaSwim(f, meal, dt, openOcean, peers)
  local pose = f.manta
  local ftype = SPECIES_TABLE[f.kind]
  local startled = (f.fright >= 0.35)
  local minBoundX = openOcean and -112.0 or 38.0
  local maxBoundX = openOcean and (WIDTH + 112.0) or (WIDTH - 38.0)

  if openOcean then
    if f.x > WIDTH + 104.0 or f.x < -104.0 then
      local goRight = (cos(pose.yaw) >= 0.0) and (rand01() < 0.72) or (rand01() < 0.28)
      f.x = goRight and -98.0 or (WIDTH + 98.0)
      pose.goalX = goRight and (WIDTH + 160.0) or -160.0
      pose.yaw = goRight and 0.0 or PI
      f.y = 36.0 + rand01() * 158.0
      pose.goalY = 36.0 + rand01() * 158.0
      pose.z = -46.0 + rand01() * 82.0
      pose.goalZ = clamp(pose.z + (rand01() - 0.5) * 34.0, -48.0, 42.0)
    else
      local dir = (cos(pose.yaw) >= 0.0) and 1.0 or -1.0
      pose.goalX = (dir > 0.0) and (WIDTH + 160.0) or -160.0
    end
    meal = nil
    startled = false
  elseif not meal and not startled and hypot2(pose.goalX - f.x, pose.goalZ - pose.z) < 26.0 then
    local idShift = ((f.id * 17) % 5) * 11.0 - 22.0
    pose.goalX = (pose.goalX < WIDTH * 0.5) and (WIDTH - 36.0 - rand01() * 42.0) or (36.0 + rand01() * 42.0)
    pose.goalY = clamp(48.0 + rand01() * 118.0 + idShift * 0.6, 44.0, 184.0)
    pose.goalZ = clamp(((pose.goalZ >= 0.0) and (-50.0 + rand01() * 24.0) or (20.0 + rand01() * 32.0)) + idShift * 0.4, -56.0, 55.0)
    pose.turnSide = pose.turnSide * -1.0
  end

  local aimX, aimY, aimZ = pose.goalX, pose.goalY, pose.goalZ
  if peers and not meal and not startled then
    for i = 1, #peers do
      local pr = peers[i]
      if pr.id ~= f.id and pr.kind == FISH_RAY then
        local d = hypot3(f.x - pr.x, f.y - pr.y, pose.z - pr.manta.z)
        if d < 68.0 and d > 0.1 then
          local push = (68.0 - d) * 0.85
          aimY = clamp(aimY + ((f.id > pr.id) and push or -push), 44.0, 186.0)
          aimZ = clamp(aimZ + ((f.id > pr.id) and -push or push) * 0.7, -56.0, 55.0)
        end
      end
    end
  end
  if meal then
    aimX = clamp(meal.x, 37.0, WIDTH - 37.0)
    aimY = clamp(meal.y, 45.0, 190.0)
    aimZ = 0.0
  end
  if startled then
    aimX = clamp(f.x + f.fleeX * 72.0, minBoundX, maxBoundX)
    aimY = clamp(f.y + f.fleeY * 65.0, 54.0, 180.0)
    aimZ = -44.0
  end

  local dx, dz = aimX - f.x, aimZ - pose.z
  local gap = hypot2(dx, dz)
  local yawError = angleDelta(atan2(dz, dx), pose.yaw)
  if abs(yawError) > 3.0 and not meal and not startled then
    yawError = abs(yawError) * pose.turnSide
  end
  local targetRate = clamp(yawError * 1.9, -1.58, 1.58)
  pose.yawRate = ease(pose.yawRate, targetRate, 5.1, dt)
  pose.yaw = angleDelta(pose.yaw + pose.yawRate * dt, 0.0)
  pose.roll = ease(pose.roll, pose.yawRate * -0.34, 3.1, dt)
  pose.turnBias = ease(pose.turnBias, pose.yawRate * 0.53, 3.2, dt)

  local turn = abs(pose.yawRate)
  pose.cadence = wrapTau(pose.cadence + dt * f.rhythm)
  local cCad = max(0.0, cos(pose.cadence))
  local glide = cCad * cCad * max(0.0, 1.0 - turn)
  local eff = startled and 1.2 or (meal and 0.93 or (mix(0.91, 0.25, glide) + turn * 0.16))
  pose.effort = ease(pose.effort, eff, 2.4, dt)
  pose.phase = wrapTau(pose.phase + dt * (2.1 + pose.effort * 2.15 + turn * 0.22))
  local thrust = max(0.0, sin(pose.phase - 0.38))
  local cruiseSpeed = ftype.speed - glide * 8.0 + thrust * pose.effort * 11.0
  local approachSpeed = meal and clamp((gap - 14.0 * f.size) * 2.1, 0.0, 31.0) or cruiseSpeed
  pose.speed = ease(pose.speed, startled and 43.0 or max(meal and 0.0 or 3.0, approachSpeed - turn * 6.8), 2.1, dt)

  local verticalGoal = atan2(aimY - f.y, max(meal and 20.0 or 38.0, gap))
  local pitch = clamp(verticalGoal * 0.92, -0.40, 0.40) + cos(pose.phase) * 0.045
  pose.pitch = ease(pose.pitch, pitch, 2.6, dt)
  local horizontal = pose.speed * cos(pose.pitch)
  f.vx = cos(pose.yaw) * horizontal
  local lift = max(meal and 34.0 or 15.0, pose.speed)
  f.vy = sin(pose.pitch) * lift + cos(pose.phase) * 0.72
  f.x = openOcean and (f.x + f.vx * dt) or clamp(f.x + f.vx * dt, minBoundX, maxBoundX)
  f.y = clamp(f.y + f.vy * dt, openOcean and 34.0 or 44.0, openOcean and 196.0 or 191.0)
  if abs(f.vx) > 1.0 then f.facing = (f.vx >= 0.0) and 1.0 or -1.0 end
  pose.z = clamp(pose.z + sin(pose.yaw) * horizontal * dt, -58.0, 57.0)
  f.z = pose.z
end

local function mouthPosition(f)
  return holo.bioMouth(f)
end

local function findFishById(id)
  if not id or id == 0 then return nil end
  for i = 1, #fish do
    if fish[i].id == id then return fish[i] end
  end
  return nil
end

-- ===== 5-Tank Builders & Slot Management =====
local function newFishingRig()
  return {
    state = FISHING_IDLE,
    x = 160.0, rodX = 160.0, baseRodX = 160.0, y = 24.0,
    lureX = 160.0, lureY = 28.0, lureTargetX = 160.0,
    castOffset = 0.0, targetY = 160.0,
    driftPhase = 0.0, driftAmp = 6.0,
    baitColor = "#ffca77",
    biteFishId = 0, biteTimer = 0.0, waitTime = 0.0, minBiteWait = 1.4,
    animTime = 0.0, animDuration = 0.78,
    startLureX = 160.0, startLureY = 160.0,
    breachedSurface = false, splashTimer = 0.0,
    caughtCount = 0, lastCaught = nil
  }
end

local function newHandRig()
  return { active = false, x = 160.0, y = 120.0, grabbing = false, caughtFishId = 0, rippleCooldown = 0.0 }
end

local function saveToSlot(idx)
  tankSlots[idx] = {
    fish = fish, plants = plants, food = food, ripples = ripples,
    bubbles = bubbles, pearls = pearls,
    nextBubble = nextBubble, nextPearl = nextPearl,
    eaten = eaten, lastEater = lastEater,
    fishing = fishing, hand = hand
  }
  fish, plants, food, ripples, bubbles, pearls = {}, {}, {}, {}, {}, {}
end

local function loadFromSlot(idx)
  local sl = tankSlots[idx]
  if not sl then
    fish, plants, food, ripples, bubbles, pearls = {}, {}, {}, {}, {}, {}
    nextBubble, nextPearl, eaten, lastEater = 3.0, 0.2, 0, nil
    fishing = newFishingRig()
    hand = newHandRig()
    return
  end
  fish, plants, food, ripples, bubbles, pearls =
    sl.fish, sl.plants, sl.food, sl.ripples, sl.bubbles, sl.pearls
  nextBubble, nextPearl, eaten, lastEater = sl.nextBubble, sl.nextPearl, sl.eaten, sl.lastEater
  fishing, hand = sl.fishing, sl.hand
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
    local crv = btw(-3.0, 3.0)
    local ph = btw(0.0, TAU)
    local flx = btw(0.88, 1.18)
    scapeStems[#scapeStems + 1] = {
      kind = 1, x = x, z = z, baseY = 220.0,
      height = h, curve = crv, phase = ph, flex = flx,
      bend = 0.0, velocity = 0.0, nodes = backRow and 3 or 2
    }
  end

  scapeCarpet = {}
  for i = 0, 27 do
    local x = clamp(8.0 + (i / 27.0) * 304.0 + btw(-2.5, 2.5), 8.0, 312.0)
    local z = btw(8.0, 36.0)
    local h = btw(10.0, 16.0)
    local sp = btw(16.0, 26.0)
    local ph = btw(0.0, TAU)
    scapeCarpet[#scapeCarpet + 1] = {
      x = x, z = z, baseY = 222.0, height = h, spread = sp,
      phase = ph, bend = 0.0, blades = 7
    }
  end
end

local function buildAltumBiotope()
  altumRoots = {
    { p0={  6.0,  16.0, -18.0}, p1={ 48.0,  68.0, -10.0}, p2={ 86.0, 134.0,  -2.0}, p3={108.0, 214.0,   4.0}, r0=5.4, r1=1.5 },
    { p0={ 42.0,  58.0, -12.0}, p1={ 86.0,  84.0, -16.0}, p2={132.0, 114.0, -18.0}, p3={162.0, 148.0, -14.0}, r0=3.4, r1=0.8 },
    { p0={ 66.0, 102.0,  -6.0}, p1={ 46.0, 140.0,   2.0}, p2={ 30.0, 178.0,   8.0}, p3={ 18.0, 214.0,  12.0}, r0=3.0, r1=0.9 },
    { p0={ 88.0,  80.0, -15.0}, p1={114.0,  58.0, -18.0}, p2={140.0,  46.0, -20.0}, p3={164.0,  42.0, -18.0}, r0=2.1, r1=0.7 },
    { p0={312.0,  18.0, -16.0}, p1={272.0,  74.0,  -8.0}, p2={244.0, 140.0,   0.0}, p3={232.0, 214.0,   6.0}, r0=5.2, r1=1.4 },
    { p0={278.0,  66.0, -10.0}, p1={236.0,  96.0, -15.0}, p2={198.0, 126.0, -18.0}, p3={172.0, 158.0, -14.0}, r0=3.2, r1=0.8 },
    { p0={256.0, 122.0,  -2.0}, p1={278.0, 156.0,   6.0}, p2={294.0, 186.0,  12.0}, p3={304.0, 216.0,  16.0}, r0=2.8, r1=0.9 },
    { p0={236.0,  92.0, -14.0}, p1={212.0,  66.0, -18.0}, p2={190.0,  52.0, -20.0}, p3={170.0,  48.0, -18.0}, r0=1.9, r1=0.7 },
  }
  altumLeaves = {
    { x=126.0, y=220.0, z=12.0, rx=9.5, ry=4.0, yaw= 0.34 },
    { x=188.0, y=221.0, z=16.0, rx=9.0, ry=3.8, yaw=-0.42 },
    { x= 64.0, y=222.0, z=20.0, rx=8.8, ry=3.8, yaw= 0.62 },
    { x=258.0, y=222.0, z=18.0, rx=8.5, ry=3.6, yaw=-0.35 },
    { x=156.0, y=219.0, z=-6.0, rx=8.2, ry=3.5, yaw= 0.14 },
    { x= 98.0, y=221.0, z=24.0, rx=7.6, ry=3.3, yaw=-0.25 },
    { x=218.0, y=220.0, z= 8.0, rx=8.0, ry=3.4, yaw= 0.48 },
  }
end

local function buildStreamBiotope()
  streamStones = {
    { x=164.0, baseY=218.0, z=-4.0, w=44.0, h=114.0, d=32.0, lean= 14.0, rotY= 0.22, seed=1 },
    { x=112.0, baseY=218.0, z= 6.0, w=32.0, h= 72.0, d=24.0, lean= 18.0, rotY= 0.45, seed=2 },
    { x= 54.0, baseY=220.0, z=14.0, w=34.0, h= 58.0, d=24.0, lean=  8.0, rotY=-0.28, seed=3 },
    { x=226.0, baseY=218.0, z= 2.0, w=36.0, h= 76.0, d=26.0, lean= -8.0, rotY=-0.36, seed=4 },
    { x=266.0, baseY=219.0, z=-6.0, w=38.0, h= 86.0, d=28.0, lean=-12.0, rotY= 0.52, seed=5 },
    { x=302.0, baseY=222.0, z=12.0, w=22.0, h= 42.0, d=18.0, lean= -6.0, rotY=-0.18, seed=6 },
  }
  bakedStreamStones = nil
end

local function addFish(kind, x, y, heading)
  if #fish >= CAPACITY then return false end
  local ftype = SPECIES_TABLE[kind]
  local sz = ftype.size * between(0.89, 1.13)
  local ph = between(0.0, TAU)
  local rh = between(0.86, 1.17)
  local ng = between(3.0, 6.0)

  local f = {
    id = nextFishId, kind = kind,
    x = x, y = y, z = 0.0,
    vx = heading * ftype.speed * 0.65, vy = 0.0, vz = 0.0,
    ax = 0.0, ay = 0.0, az = 0.0,
    facing = heading, bend = 0.0, inflate = 0.0, perch = 0.0, hunger = 0.65,
    bite = { active = false, x = 0.0, y = 0.0, age = 0.0 },
    fright = 0.0, fleeX = heading, fleeY = 0.0,
    size = sz, phase = ph, rhythm = rh,
    goal = { x = clamp(x + 85.0 * heading, 30.0, WIDTH - 30.0), y = y, z = 0.0, perch = false, depthCruise = false, plantIdx = -1 },
    nextGoal = ng, beat = ph,
    yaw = 0.0, yawRate = 0.0, pitch = 0.0, roll = 0.0,
    speed = 15.0, effort = 0.65,
    bottomMealId = 0, feedSide = 1.0, bottomFeeding = false,
    hasFeedingYaw = false, feedingYaw = 0.0, attaching = false,
    bell = 0.0, trailX = 0.0, trailZ = 0.0, trailStretch = 0.0,
    hasStride = false, stride = 0.0, tailEscape = 0.0, isCherryShrimp = false,
    hasManta = false, manta = nil,
    entryDelay = 0.0, entryTimer = 0.0, entryDuration = 1.5,
    entryDir = 1.0, entryStartX = -36.0, entryTargetX = 96.0, entryBaseY = 110.0, entryRippled = false
  }
  nextFishId = nextFishId + 1

  if ftype.swim.active then
    f.z = 0.0
    f.yaw = (heading < 0.0) and PI or 0.0
    f.speed = abs(f.vx)
    f.effort = 0.65
    f.goal.z = sin(f.phase) * ftype.swim.depth * 0.8
  end
  if kind == FISH_JELLY or kind == FISH_CRAB then
    local dep = (kind == FISH_JELLY) and 43.0 or 14.0
    f.z = sin(f.phase) * dep * 0.6
    f.goal.z = -cos(f.phase) * dep
  end
  if kind == FISH_CRAB or kind == FISH_SHRIMP then
    f.hasStride = true
    f.stride = 0.0
  end
  if kind == FISH_SHRIMP then
    f.goal.y = FLOOR_Y - 8.0
    f.tailEscape = 0.0
  end
  if kind == FISH_RAY then
    f.hasManta = true
    f.manta = mantaCreate(f, heading)
    f.z = f.manta.z
  end
  fish[#fish + 1] = f
  return true
end

local function pulse(x, y, radius)
  ripples[#ripples + 1] = { x = x, y = y, age = 0.0, radius = radius }
  if #ripples > 10 then table.remove(ripples, 1) end
end

local function spawnPearl(x, y, z, detached)
  local hold = detached and 0.0 or between(0.32, 0.72)
  local life = between(2.1, 3.2)
  local rad  = between(0.65, 1.35)
  local rise = between(17.0, 25.0)
  local drf  = between(-2.4, 2.4)
  local ph   = between(0.0, TAU)
  pearls[#pearls + 1] = {
    x = x, y = y, z = z,
    age = detached and 0.46 or 0.0,
    hold = hold, life = life, radius = rad, rise = rise, drift = drf, phase = ph
  }
  while #pearls > 52 do table.remove(pearls, 1) end
end

local function burstPearls(count)
  count = count or 20
  for i = 0, count - 1 do
    if i % 3 == 0 then
      local pad = scapeMossPads[(i % #scapeMossPads) + 1]
      local px = pad.x + between(-pad.rx * 0.7, pad.rx * 0.7)
      local py = pad.y - between(1.0, pad.ry)
      local pz = pad.z + between(-4.0, 4.0)
      spawnPearl(px, py, pz, true)
    elseif i % 3 == 1 and #scapeStems > 0 then
      local st = scapeStems[((i * 5) % #scapeStems) + 1]
      local t = between(0.45, 0.92)
      spawnPearl(st.x + st.bend * t * t, st.baseY - st.height * t, st.z, true)
    else
      local cp = scapeCarpet[((i * 3) % #scapeCarpet) + 1]
      spawnPearl(cp.x + between(-4.0, 4.0), cp.baseY - cp.height * 0.85, cp.z, true)
    end
  end
end

local function resetScene()
  rngState = 0xC7BE2026
  nextFishId = 1
  nextFoodId = 1
  simTime = 0.0
  stepAccum = 0.0
  tankMode = 0
  tankSlide = 0.0
  tankBadgeTimer = 0.0
  bakedBgSimTime = {}

  fish, plants, food, ripples, bubbles, pearls = {}, {}, {}, {}, {}, {}
  nextBubble = 3.2
  nextPearl = 0.22
  eaten = 0
  lastEater = nil
  reefX, reefY = 253.0, 215.0
  toolMode = TOOL_FEED
  cursorX, cursorY = WIDTH * 0.5, HEIGHT * 0.5
  pendingCue = nil

  motes = {}
  for i = 0, 13 do
    local mx = between(0.0, WIDTH)
    local my = between(0.0, HEIGHT)
    local mz = -69.0 + 122.0 * ((i * 5) % 14) / 13.0
    local ms = between(2.0, 7.0)
    local mp = between(0.0, TAU)
    motes[i + 1] = { x = mx, y = my, z = mz, speed = ms, phase = mp }
  end

  fishing = newFishingRig()
  hand = newHandRig()

  local STARTERS = {
    { FISH_TETRA,     44.0,  62.0,  1.0, 1.00 },
    { FISH_TETRA,     28.0,  76.0,  1.0, 1.00 },
    { FISH_TETRA,     64.0,  86.0,  1.0, 1.00 },
    { FISH_RAY,      246.0, 112.0, -1.0, 1.00 },
    { FISH_JELLY,    274.0,  54.0, -1.0, 1.00 },
    { FISH_TANG,      86.0, 138.0,  1.0, 1.00 },
    { FISH_CLOWN,    256.0, 169.0, -1.0, 1.00 },
    { FISH_SEAHORSE,  52.0, 158.0,  1.0, 1.00 },
    { FISH_CRAB,     168.0, FLOOR_Y, 1.0, 1.00 },
    { FISH_PUFFER,   214.0, 121.0, -1.0, 1.00 },
  }
  for i = 1, #STARTERS do
    local s = STARTERS[i]
    if addFish(s[1], s[2], s[3], s[4]) then
      fish[#fish].size = fish[#fish].size * s[5]
    end
  end

  local PLANT_LAYOUT = {
    { PLANT_KELP,      36.0, 0.48 },
    { PLANT_SEA_GRAPE, 92.0, 0.54 },
    { PLANT_KOMBU,    222.0, 0.50 },
    { PLANT_KAJIME,   292.0, 0.52 },
  }
  for i = 1, #PLANT_LAYOUT do
    local pl = PLANT_LAYOUT[i]
    local seed = randSeedFromRand01()
    local py = between(222.0, 228.0)
    plants[#plants + 1] = plantCreate(pl[1], seed, pl[2], py, pl[3])
  end

  buildPlantedAquascape()
  buildAltumBiotope()
  buildStreamBiotope()
  tankSlots = {}
  for k = 0, TANK_COUNT - 1 do
    tankSlots[k] = {
      fish={}, plants={}, food={}, ripples={}, bubbles={}, pearls={},
      nextBubble=3.0, nextPearl=0.2, eaten=0, lastEater=nil,
      fishing=newFishingRig(), hand=newHandRig()
    }
  end

  -- Tank 1: Underwater Forest
  saveToSlot(0)
  loadFromSlot(1)
  tankMode = 1
  local PLANTED_STARTERS = {
    { FISH_TETRA,   74.0, 116.0,  1.0, 1.0 },
    { FISH_TETRA,   96.0, 128.0,  1.0, 1.0 },
    { FISH_TETRA,  118.0, 108.0,  1.0, 1.0 },
    { FISH_TETRA,  144.0, 134.0,  1.0, 1.0 },
    { FISH_TETRA,  168.0, 120.0, -1.0, 1.0 },
    { FISH_TETRA,  196.0, 138.0, -1.0, 1.0 },
    { FISH_TETRA,  224.0, 114.0, -1.0, 1.0 },
    { FISH_TETRA,  248.0, 130.0, -1.0, 1.0 },
    { FISH_TETRA,  136.0, 152.0,  1.0, 1.0 },
    { FISH_TETRA,  206.0, 156.0, -1.0, 1.0 },
    { FISH_SHRIMP,  92.0, FLOOR_Y - 6.0,  1.0, 0.92 },
    { FISH_SHRIMP, 166.0, FLOOR_Y - 8.0,  1.0, 0.92 },
    { FISH_SHRIMP, 232.0, FLOOR_Y - 6.0, -1.0, 0.92 },
  }
  for i = 1, #PLANTED_STARTERS do
    local ps = PLANTED_STARTERS[i]
    if addFish(ps[1], ps[2], ps[3], ps[4]) then
      if ps[1] == FISH_SHRIMP then fish[#fish].isCherryShrimp = true end
    end
  end
  burstPearls(12)
  saveToSlot(1)

  -- Tank 2: South American Altum Biotope
  loadFromSlot(2)
  tankMode = 2
  local ALTUM_STARTERS = {
    { FISH_ALTUM,  48.0,  74.0,  1.0, 1.06 },
    { FISH_ALTUM,  96.0, 118.0,  1.0, 0.98 },
    { FISH_ALTUM, 146.0,  78.0,  1.0, 1.04 },
    { FISH_ALTUM, 198.0, 128.0, -1.0, 0.96 },
    { FISH_ALTUM, 248.0,  84.0, -1.0, 1.02 },
    { FISH_ALTUM, 276.0, 146.0, -1.0, 0.92 },
    { FISH_ALTUM,  72.0, 152.0,  1.0, 0.90 },
    { FISH_ALTUM, 134.0, 148.0,  1.0, 0.94 },
    { FISH_ALTUM, 178.0,  96.0, -1.0, 1.00 },
    { FISH_ALTUM, 224.0, 158.0, -1.0, 0.92 },
  }
  for i = 1, #ALTUM_STARTERS do
    local as = ALTUM_STARTERS[i]
    if addFish(as[1], as[2], as[3], as[4]) then
      fish[#fish].size = fish[#fish].size * as[5]
    end
  end
  saveToSlot(2)

  -- Tank 3: Seiryu Stream Biotope
  loadFromSlot(3)
  tankMode = 3
  local STREAM_STARTERS = {
    { FISH_BLACKTAIL,  32.0,  52.0,  1.0, 1.04 },
    { FISH_BLACKTAIL,  54.0,  72.0,  1.0, 0.96 },
    { FISH_BLACKTAIL,  76.0,  46.0,  1.0, 1.02 },
    { FISH_BLACKTAIL,  62.0,  98.0,  1.0, 0.94 },
    { FISH_BLACKTAIL,  92.0,  66.0,  1.0, 1.00 },
    { FISH_BLACKTAIL, 114.0,  88.0,  1.0, 0.98 },
    { FISH_BLACKTAIL,  84.0, 122.0,  1.0, 0.92 },
    { FISH_BLACKTAIL, 128.0,  54.0,  1.0, 1.02 },
    { FISH_BLACKTAIL, 146.0, 108.0,  1.0, 0.95 },
    { FISH_BLACKTAIL, 168.0,  74.0,  1.0, 1.00 },
    { FISH_BLACKTAIL, 192.0,  92.0,  1.0, 0.96 },
    { FISH_BLACKTAIL, 214.0,  58.0,  1.0, 1.02 },
    { FISH_BLACKTAIL, 236.0, 102.0, -1.0, 0.94 },
    { FISH_BLACKTAIL, 260.0,  76.0, -1.0, 0.98 },
    { FISH_BLACKTAIL, 282.0,  60.0, -1.0, 1.00 },
    { FISH_BLACKTAIL, 104.0, 142.0,  1.0, 0.95 },
    { FISH_BLACKTAIL, 182.0, 126.0, -1.0, 0.97 },
    { FISH_BLACKTAIL, 248.0, 130.0, -1.0, 0.93 },
  }
  for i = 1, #STREAM_STARTERS do
    local ss = STREAM_STARTERS[i]
    if addFish(ss[1], ss[2], ss[3], ss[4]) then
      fish[#fish].size = fish[#fish].size * ss[5]
    end
  end
  saveToSlot(3)

  -- Tank 4: Oceanarium Giant Viewing Window
  loadFromSlot(4)
  tankMode = 4
  local OCEANARIUM_STARTERS = {
    { FISH_WHALE,      138.0, 114.0,  1.0, 1.00,  -8.0 },
    { FISH_SHARK,      274.0,  52.0, -1.0, 0.96, -34.0 },
    { FISH_SHARK,      -96.0, 178.0,  1.0, 0.90,  24.0 },
    { FISH_HAMMERHEAD,  66.0, 184.0,  1.0, 0.94,  10.0 },
    { FISH_WHALESHARK, 408.0,  68.0, -1.0, 0.94, -22.0 },
    { FISH_RAY,        242.0, 162.0, -1.0, 1.12,  30.0 },
    { FISH_RAY,        -56.0,  58.0,  1.0, 0.98, -18.0 },
    { FISH_TUNA,       -34.0,  86.0,  1.0, 1.04,  16.0 },
    { FISH_TUNA,       362.0, 146.0, -1.0, 0.96, -28.0 },
  }
  for oi = 1, #OCEANARIUM_STARTERS do
    local os = OCEANARIUM_STARTERS[oi]
    if addFish(os[1], os[2], os[3], os[4]) then
      local nf = fish[#fish]
      nf.size = SPECIES_TABLE[os[1]].size * os[5]
      local zLayer = os[6]
      local offGoal = (os[1] == FISH_WHALE) and 240.0
        or (isSharkKind(os[1]) and 180.0 or ((os[1] == FISH_TUNA) and 130.0 or 160.0))
      nf.z = zLayer
      if nf.hasManta then
        nf.manta.z = zLayer
        nf.manta.yaw = (os[4] > 0.0) and 0.0 or PI
        nf.manta.goalX = (os[4] > 0.0) and (WIDTH + offGoal) or -offGoal
      else
        nf.goal.x = (os[4] > 0.0) and (WIDTH + offGoal) or -offGoal
        nf.goal.y = between(38.0, 192.0)
        nf.goal.z = zLayer
      end
    end
  end
  saveToSlot(4)

  loadFromSlot(0)
  tankMode = 0
end

-- ===== Interactive Actions, Biological AI & Fixed-60Hz Swimming Physics =====
local spawnIncomingFish

local function cancelLine()
  if fishing.state == FISHING_LANDING and fishing.biteFishId ~= 0 then
    local caught = findFishById(fishing.biteFishId)
    if caught then
      local spName = SPECIES_TABLE[caught.kind].name
      local cid = caught.id
      local rx = fishing.rodX
      for i = #fish, 1, -1 do
        if fish[i].id == cid then table.remove(fish, i) end
      end
      fishing.caughtCount = fishing.caughtCount + 1
      fishing.lastCaught = spName
      spawnIncomingFish(rx, true)
    end
  end
  fishing.state = FISHING_IDLE
  fishing.biteFishId = 0
  fishing.biteTimer = 0.0
  fishing.animTime = 0.0
end

local function releaseHand()
  local f = findFishById(hand.caughtFishId)
  local had = (f ~= nil)
  if f then
    f.fright = 0.85
    f.fleeX = (rand01() < 0.5) and -1.0 or 1.0
    f.fleeY = -0.25
  end
  hand.caughtFishId = 0
  hand.grabbing = false
  return had
end

local function hideHand()
  releaseHand()
  hand.active = false
end

local function syncNativeWorld()
  if holo.aquaSync then
    holo.aquaSync(tankMode, fish, plants, scapeStems, scapeCarpet, scapeMossPads, motes, reefX, reefY)
  end
end

local function switchTank(targetMode, dir)
  dir = dir or 1
  if holo.aquaAct then holo.aquaAct("cancel") end
  cancelLine()
  hideHand()
  if toolMode == TOOL_ROD then toolMode = TOOL_FEED end
  local nxt = (targetMode >= 0 and targetMode < TANK_COUNT) and targetMode or ((tankMode + 1) % TANK_COUNT)
  if nxt ~= tankMode then
    if holo.aquaPull then holo.aquaPull(fish, plants) end
    saveToSlot(tankMode)
    loadFromSlot(nxt)
    cancelLine()
    hideHand()
    tankMode = nxt
    syncNativeWorld()
  end
  tankSlide = ((dir >= 0) and 1.0 or -1.0) * 42.0
  tankBadgeTimer = 1.45
end

local function feed(x, y, count)
  x = x or -1.0
  y = y or 26.0
  count = count or 6
  local dropX
  if x < 0.0 then
    dropX = pickRandomSpotX(lastFeedX, 42.0)
    lastFeedX = dropX
  else
    dropX = clamp(x, 24.0, WIDTH - 24.0)
  end
  pulse(dropX, y, 24.0)
  for i = 1, count do
    local gx = clamp(dropX + between(-18.0, 18.0), 12.0, WIDTH - 12.0)
    local gy = clamp(y + between(-5.0, 6.0), 6.0, FLOOR_Y)
    local gs = between(6.5, 12.5)
    local gp = between(0.0, TAU)
    food[#food + 1] = { id = nextFoodId, x = gx, y = gy, sink = gs, phase = gp, age = 0.0, landedAge = 0.0 }
    nextFoodId = nextFoodId + 1
  end
  while #food > 36 do table.remove(food, 1) end
end

local function scare(x, y)
  x = x or 160.0
  y = y or 120.0
  pulse(x, y, 106.0)
  if tankMode == 1 then burstPearls(22) end
  for i = 1, #fish do
    local f = fish[i]
    local sx, sy = projectSpace(f.x, f.y, f.hasManta and f.manta.z or f.z)
    local dx, dy = sx - x, sy - y
    local len = hypot2(dx, dy)
    local strength = clamp(1.0 - len / 130.0, 0.0, 1.0)
    if strength > 0.0 then
      f.fright = max(f.fright, 0.45 + strength * 1.35)
      f.fleeX = (len > 0.01) and (dx / len) or ((f.facing >= 0.0) and 1.0 or -1.0)
      f.fleeY = (len > 0.01) and (dy / len) or 0.0
      if f.kind == FISH_SHRIMP and strength > 0.25 then f.tailEscape = 0.42 end
    end
  end
end

spawnIncomingFish = function(avoidRodX, instantInside)
  avoidRodX = avoidRodX or -1.0
  if #fish >= CAPACITY then return nil end
  local pool = {}
  if tankMode == 1 then
    pool = { FISH_TETRA, FISH_SHRIMP }
  elseif tankMode == 2 then
    pool = { FISH_ALTUM }
  elseif tankMode == 3 then
    pool = { FISH_BLACKTAIL }
  elseif tankMode == 4 then
    local hasWhale, hasWhaleShark = false, false
    for i = 1, #fish do
      if fish[i].kind == FISH_WHALE then hasWhale = true end
      if fish[i].kind == FISH_WHALESHARK then hasWhaleShark = true end
    end
    pool = { FISH_SHARK, FISH_SHARK, FISH_HAMMERHEAD, FISH_RAY, FISH_TUNA, FISH_TUNA }
    if not hasWhaleShark then pool[#pool + 1] = FISH_WHALESHARK end
    if not hasWhale then pool[#pool + 1] = FISH_WHALE end
  else
    local hasRay, hasCrab = false, false
    for i = 1, #fish do
      if fish[i].kind == FISH_RAY then hasRay = true end
      if fish[i].kind == FISH_CRAB then hasCrab = true end
    end
    for k = 0, FISH_KIND_COUNT - 1 do
      if k ~= FISH_ALTUM and k ~= FISH_BLACKTAIL and not isPelagicCruiserKind(k) then
        if not (hasRay and k == FISH_RAY) and not (hasCrab and k == FISH_CRAB) then
          pool[#pool + 1] = k
        end
      end
    end
  end
  local kind = pool[(floor(rand01() * #pool) % #pool) + 1]
  local edge
  if kind == FISH_WHALE then
    edge = -1.0
  elseif avoidRodX >= 0.0 and rand01() < 0.76 then
    edge = (avoidRodX > WIDTH * 0.5) and -1.0 or 1.0
  else
    edge = (rand01() < 0.5) and -1.0 or 1.0
  end
  local heading = -edge
  local offMargin = (kind == FISH_WHALE) and 168.0
    or (isSharkKind(kind) and 116.0
    or ((kind == FISH_TUNA) and 68.0
    or ((kind == FISH_RAY) and 62.0
    or ((kind == FISH_ALTUM or kind == FISH_TANG or kind == FISH_BETTA) and 40.0 or 32.0))))
  local startX = instantInside and ((edge < 0.0) and 28.0 or (WIDTH - 28.0))
                               or  ((edge < 0.0) and -offMargin or (WIDTH + offMargin))
  local y = (kind == FISH_CRAB) and FLOOR_Y
    or ((kind == FISH_SHRIMP) and between(166.0, FLOOR_Y - 10.0)
    or clamp(SPECIES_TABLE[kind].y + between(-18.0, 18.0), 40.0, 166.0))
  if not addFish(kind, startX, y, heading) then return nil end
  local nf = fish[#fish]
  if tankMode == 1 and kind == FISH_SHRIMP then nf.isCherryShrimp = true end
  local targetX = (heading > 0.0) and between(78.0, 136.0) or between(WIDTH - 136.0, WIDTH - 78.0)
  if not instantInside then
    nf.entryDelay = 0.14
    nf.entryDuration = (kind == FISH_RAY) and 1.95 or ((kind == FISH_CRAB) and 1.72 or 1.48)
    nf.entryTimer = nf.entryDuration
    nf.entryDir = heading
    nf.entryStartX = startX
    nf.entryTargetX = targetX
    nf.entryBaseY = y
    nf.entryRippled = false
    nf.z = 5.0
    nf.yaw = (heading > 0.0) and 0.0 or PI
    nf.facing = heading
    if nf.hasManta then
      nf.manta.yaw = (heading > 0.0) and 0.08 or (PI - 0.08)
      nf.manta.z = 5.0
      nf.manta.pitch = -0.04
      nf.manta.roll = 0.09 * heading
      nf.manta.goalX = (heading > 0.0) and (WIDTH - 46.0) or 46.0
      nf.manta.goalY = y
    end
  end
  nf.goal = {
    x = clamp(targetX + heading * between(56.0, 110.0), 28.0, WIDTH - 28.0),
    y = (kind == FISH_SHRIMP) and (FLOOR_Y - 8.0) or y,
    z = 0.0, perch = false, depthCruise = false, plantIdx = -1
  }
  return nf
end

local function castLine(x, targetY)
  x = x or -1.0
  targetY = targetY or -1.0
  if fishing.state == FISHING_LANDING then cancelLine() end
  stirHardwareEntropy()
  local BAIT_PALETTE = { "#ffca77", "#ff9e76", "#70f7df" }
  local rodX, landedX, landedY = 160.0, 160.0, 135.0
  if x >= 0.0 then
    rodX = clamp(x, 24.0, WIDTH - 24.0)
    local span = 18.0 + 0.5 * 36.0
    landedX = clamp(rodX + between(-span, span), 24.0, WIDTH - 24.0)
    if targetY >= 0.0 then landedY = clamp(targetY + between(-6.0, 6.0), 68.0, 178.0) end
  else
    for tries = 1, 10 do
      stirHardwareEntropy()
      rodX = between(26.0, WIDTH - 26.0)
      local dir = (rodX < 74.0) and 1.0 or ((rodX > WIDTH - 74.0) and -1.0 or ((rand01() < 0.5) and -1.0 or 1.0))
      local span = between(14.0, 62.0)
      local off = dir * between(span * 0.45, span)
      landedX = clamp(rodX + off, 24.0, WIDTH - 24.0)
      landedY = (targetY >= 0.0) and clamp(targetY + between(-8.0, 8.0), 68.0, 178.0) or between(70.0, 176.0)
      if hypot2(landedX - lastCastX, landedY - lastCastY) >= 66.0 and abs(landedX - lastCastX) >= 44.0 then
        break
      end
    end
  end
  lastCastX, lastCastY = landedX, landedY
  fishing.state = FISHING_WAITING
  fishing.baseRodX = rodX
  fishing.rodX = rodX
  fishing.castOffset = landedX - rodX
  fishing.lureTargetX = landedX
  fishing.x = mix(rodX, landedX, 0.35)
  fishing.lureX = fishing.x
  fishing.y = 22.0
  fishing.lureY = 8.0
  fishing.targetY = landedY
  cursorX, cursorY = rodX, landedY
  fishing.driftPhase = between(0.0, TAU)
  fishing.driftAmp = between(4.0, 8.5)
  fishing.baitColor = BAIT_PALETTE[(floor(rand01() * 3.0) % 3) + 1]
  fishing.biteFishId = 0
  fishing.biteTimer = 0.0
  fishing.waitTime = 0.0
  fishing.minBiteWait = between(1.05, 1.85)
  fishing.animTime = 0.0
  fishing.breachedSurface = false
  fishing.splashTimer = 0.0
end

local function steerLine(x, targetY)
  if fishing.state ~= FISHING_WAITING and fishing.state ~= FISHING_BITING then return end
  local rodX = clamp(x, 24.0, WIDTH - 24.0)
  fishing.rodX = rodX
  fishing.lureTargetX = clamp(rodX + fishing.castOffset, 24.0, WIDTH - 24.0)
  if targetY and targetY > 0.0 then
    fishing.targetY = clamp(targetY, 68.0, FLOOR_Y - 22.0)
  end
end

local function reelLine()
  if fishing.state == FISHING_LANDING then return true end
  if fishing.state == FISHING_RETRACTING or fishing.state == FISHING_IDLE then return false end

  if fishing.state == FISHING_WAITING and fishing.waitTime >= 0.45 and
     (fishing.lureY > 60.0 or abs(fishing.lureY - fishing.targetY) < 22.0) then
    local nearFish, bestD = nil, 38.0
    for i = 1, #fish do
      local f = fish[i]
      if f.entryTimer <= 0.0 and not f.bite.active and f.fright < 0.45 and f.id ~= hand.caughtFishId then
        local mx, my = mouthPosition(f)
        local d = hypot2(mx - fishing.lureX, my - fishing.lureY)
        if d < bestD then bestD = d; nearFish = f end
      end
    end
    if nearFish then
      fishing.state = FISHING_BITING
      fishing.biteFishId = nearFish.id
    end
  end

  if fishing.state == FISHING_BITING and fishing.biteFishId ~= 0 then
    local caught = findFishById(fishing.biteFishId)
    if caught then
      fishing.state = FISHING_LANDING
      fishing.animTime = 0.0
      fishing.animDuration = 0.78
      fishing.startLureX = fishing.lureX
      fishing.startLureY = fishing.lureY
      fishing.breachedSurface = false
      fishing.splashTimer = 0.0
      caught.bite.active = false
      caught.attaching = false
      caught.perch = 0.0
      pulse(fishing.lureX, fishing.lureY, 28.0)
      for i = 1, #fish do
        local peer = fish[i]
        if peer.id ~= caught.id and peer.entryTimer <= 0.0 then
          local dx, dy = peer.x - fishing.lureX, peer.y - fishing.lureY
          local d = hypot2(dx, dy)
          if d < 64.0 then
            peer.fright = max(peer.fright, 0.52 * (1.0 - d / 64.0) + 0.22)
            peer.fleeX = (d > 0.5) and (dx / d) or ((peer.facing >= 0.0) and 1.0 or -1.0)
            peer.fleeY = (d > 0.5) and (dy / d) or 0.15
          end
        end
      end
      for bi = 1, 3 do
        local bx = fishing.lureX + between(-4.0, 4.0)
        local by = fishing.lureY + between(-3.0, 3.0)
        local lf = between(1.0, 1.5)
        local rd = between(1.3, 1.9)
        local rs = between(24.0, 34.0)
        local dr = between(-5.0, 5.0)
        bubbles[#bubbles + 1] = { x=bx, y=by, z=4.0, age=0.0, life=lf, radius=rd, rise=rs, drift=dr }
      end
      return true
    end
  end

  fishing.state = FISHING_RETRACTING
  fishing.biteFishId = 0
  fishing.animTime = 0.0
  fishing.animDuration = 0.34
  fishing.startLureX = fishing.lureX
  fishing.startLureY = fishing.lureY
  fishing.breachedSurface = (fishing.lureY <= 22.0)
  return false
end

local function moveHand(x, y)
  local nx = clamp(x, 16.0, WIDTH - 16.0)
  local ny = clamp(y, 26.0, FLOOR_Y - 6.0)
  local dist = hypot2(nx - hand.x, ny - hand.y)
  hand.active = true
  hand.x, hand.y = nx, ny
  if dist > 7.0 and hand.rippleCooldown <= 0.0 then
    pulse(nx, ny, 24.0)
    hand.rippleCooldown = 0.22
  end
  if hand.caughtFishId == 0 and dist > 3.0 then
    for i = 1, #fish do
      local f = fish[i]
      local sx, sy = projectSpace(f.x, f.y, f.hasManta and f.manta.z or f.z)
      local gap = hypot2(sx - nx, sy - ny)
      if gap < 48.0 then
        f.fright = max(f.fright, 0.35 + (1.0 - gap / 48.0) * 0.45)
        f.fleeX = (gap > 0.1) and ((sx - nx) / gap) or ((f.facing >= 0.0) and 1.0 or -1.0)
        f.fleeY = (gap > 0.1) and ((sy - ny) / gap) or 0.0
      end
    end
  end
end

local function minSameSpeciesGoalDist(f, gx, gy, gz)
  local best = 1e9
  for i = 1, #fish do
    local peer = fish[i]
    if peer.id ~= f.id and peer.kind == f.kind then
      local dGoal = hypot3(gx - peer.goal.x, gy - peer.goal.y, (gz - peer.goal.z) * 0.75)
      local dPos  = hypot3(gx - peer.x,      gy - peer.y,      (gz - peer.z) * 0.75) * 0.85
      local d = min(dGoal, dPos)
      if d < best then best = d end
    end
  end
  return best
end

local function chooseGoal(f)
  local ftype = SPECIES_TABLE[f.kind]
  local depth = ftype.swim.active and ftype.swim.depth or ((f.kind == FISH_JELLY) and 43.0 or ((f.kind == FISH_CRAB) and 14.0 or 0.0))
  local z = (depth > 0.0) and between(-depth, depth) or 0.0
  local indivPhase = f.phase + ((f.id * 19) % 11) * 0.57

  if tankMode == 4 then
    local offGoal = (f.kind == FISH_WHALE) and 240.0 or (isSharkKind(f.kind) and 180.0 or ((f.kind == FISH_TUNA) and 130.0 or 160.0))
    local goRight = (f.kind == FISH_WHALE) and 1.0 or ((f.facing >= 0.0) and 1.0 or -1.0)
    local targetX = (goRight > 0.0) and (WIDTH + offGoal) or -offGoal
    local minY = (f.kind == FISH_WHALE) and 58.0 or 36.0
    local maxY = (f.kind == FISH_WHALE) and 176.0 or 194.0
    local gy0 = between(minY, maxY)
    local gz0 = between(-46.0, 38.0)
    local bestG = { x=targetX, y=gy0, z=gz0, perch=false, depthCruise=false, plantIdx=-1 }
    local bestSep = -1.0
    for tr = 1, 4 do
      local candY = between(minY, maxY)
      local candZ = (f.kind == FISH_WHALE) and between(-28.0, 16.0) or between(-48.0, 38.0)
      local sep = minSameSpeciesGoalDist(f, targetX, candY, candZ)
      if sep > bestSep then
        bestSep = sep
        bestG = { x=targetX, y=candY, z=candZ, perch=false, depthCruise=false, plantIdx=-1 }
      end
    end
    return bestG
  end

  if tankMode == 3 then
    local schoolX = 160.0 + 124.0 * sin(simTime * 0.28 + indivPhase * 0.22)
    local schoolY = 88.0 + 30.0 * sin(simTime * 0.34 + 0.6 + indivPhase * 0.31)
    local gx = clamp(schoolX + between(-78.0, 78.0), 18.0, WIDTH - 18.0)
    local gy = clamp(schoolY + between(-46.0, 46.0), 26.0, 150.0)
    local gz = between(-44.0, 44.0)
    return { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
  end

  if tankMode == 2 then
    local bx, by, bz = between(28.0, WIDTH - 28.0), between(46.0, 168.0), between(-40.0, 40.0)
    local bestG = { x=bx, y=by, z=bz, perch=false, depthCruise=false, plantIdx=-1 }
    local bestSep = -1.0
    for tr = 1, 4 do
      local gx, gy, gz = between(28.0, WIDTH - 28.0), between(46.0, 168.0), between(-40.0, 40.0)
      local sep = minSameSpeciesGoalDist(f, gx, gy, gz)
      if sep > bestSep then bestSep = sep; bestG = { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 } end
    end
    return bestG
  end

  if tankMode == 1 then
    if f.kind == FISH_SHRIMP then
      local bx, by, bz = between(16.0, WIDTH - 16.0), between(196.0, FLOOR_Y - 5.0), between(8.0, 30.0)
      local bestG = { x=bx, y=by, z=bz, perch=false, depthCruise=false, plantIdx=-1 }
      local bestSep = -1.0
      for tr = 1, 4 do
        local gx, gy, gz = between(16.0, WIDTH - 16.0), between(196.0, FLOOR_Y - 5.0), between(8.0, 30.0)
        local sep = minSameSpeciesGoalDist(f, gx, gy, gz)
        if sep > bestSep then bestSep = sep; bestG = { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 } end
      end
      return bestG
    end
    if rand01() < 0.40 then
      local gx, gy, gz = between(20.0, WIDTH - 20.0), between(78.0, 176.0), between(-32.0, 36.0)
      return { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
    end
    local laneX = 160.0 + 124.0 * sin(simTime * 0.17 + indivPhase * 0.65)
    local laneY = 126.0 + 32.0 * sin(simTime * 0.26 + indivPhase * 0.92)
    local gx = clamp(laneX + between(-58.0, 58.0), 18.0, WIDTH - 18.0)
    local gy = clamp(laneY + between(-34.0, 34.0), 78.0, 176.0)
    local gz = between(-32.0, 36.0)
    return { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
  end

  if f.kind == FISH_SEAHORSE and #plants > 0 and rand01() < 0.58 then
    local bestIdx, bestDist = -1, 1e9
    for i = 1, #plants do
      local occupied = false
      for p = 1, #fish do
        local peer = fish[p]
        if peer.id ~= f.id and peer.kind == FISH_SEAHORSE and peer.goal.plantIdx == (i - 1) then
          occupied = true; break
        end
      end
      if not occupied then
        local d = abs(plants[i].x - f.x) + between(0.0, 32.0)
        if d < bestDist then bestDist = d; bestIdx = i - 1 end
      end
    end
    if bestIdx >= 0 then
      local sx, sy = plantPerch(plants[bestIdx + 1])
      return { x=sx, y=sy - f.size * 16.0, z=0.0, perch=true, depthCruise=false, plantIdx=bestIdx }
    end
  end

  if f.kind ~= FISH_TETRA and depth >= 40.0 and ftype.swim.active and abs(z) > depth * 0.68 and rand01() < 0.45 then
    local gx = clamp(f.x + between(-48.0, 48.0), 20.0, WIDTH - 20.0)
    local gy = clamp(f.y + between(-28.0, 28.0), 26.0, 178.0)
    return { x=gx, y=gy, z=(f.z > 0.0) and -abs(z) or abs(z), perch=false, depthCruise=true, plantIdx=-1 }
  end

  local function sampleSpeciesGoal()
    local gz = (depth > 0.0) and between(-depth, depth) or 0.0
    local inHome = (rand01() < 0.55)
    local fk = f.kind
    if fk == FISH_CLOWN then
      local gx = inHome and between(165.0, 304.0) or between(36.0, 304.0)
      local gy = inHome and between(112.0, 202.0) or between(78.0, 202.0)
      return { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
    elseif fk == FISH_SEAHORSE then
      local gx = inHome and between(16.0, 160.0) or between(16.0, 298.0)
      local gy = inHome and between(82.0, 198.0) or between(68.0, 198.0)
      return { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
    elseif fk == FISH_JELLY then
      local jx = inHome and ((rand01() < 0.5) and between(18.0, 132.0) or between(188.0, 302.0)) or between(18.0, 302.0)
      local jy = between(24.0, 146.0)
      return { x=jx, y=jy, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
    elseif fk == FISH_TETRA then
      if rand01() < 0.42 then
        local gx, gy = between(18.0, WIDTH - 18.0), between(26.0, 146.0)
        return { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
      end
      local laneX = 160.0 + 132.0 * sin(simTime * 0.16 + indivPhase * 0.78)
      local laneY = 74.0  + 34.0  * sin(simTime * 0.29 + indivPhase * 1.05)
      local gx = clamp(laneX + between(-62.0, 62.0), 16.0, WIDTH - 16.0)
      local gy = clamp(laneY + between(-32.0, 32.0), 24.0, 148.0)
      return { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
    elseif fk == FISH_TANG then
      local gx = inHome and between(16.0, 224.0) or between(16.0, 304.0)
      local gy = inHome and between(44.0, 182.0) or between(34.0, 188.0)
      return { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
    elseif fk == FISH_PUFFER then
      local gx = inHome and between(108.0, 304.0) or between(16.0, 304.0)
      local gy = inHome and between(52.0, 184.0) or between(38.0, 188.0)
      return { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
    elseif fk == FISH_BETTA then
      local gx = inHome and between(18.0, 212.0) or between(18.0, 302.0)
      local gy = inHome and between(24.0, 132.0) or between(24.0, 156.0)
      return { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
    elseif fk == FISH_SHRIMP then
      local leaveBottom = (rand01() < 0.34)
      local gx = between(14.0, WIDTH - 14.0)
      local gy = leaveBottom and between(172.0, 198.0) or (FLOOR_Y - 8.0)
      return { x=gx, y=gy, z=leaveBottom and gz or 0.0, perch=false, depthCruise=false, plantIdx=-1 }
    elseif fk == FISH_CRAB then
      return { x=between(12.0, WIDTH - 12.0), y=FLOOR_Y, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
    end
    local gx = between(15.0, WIDTH - 15.0)
    local gy = clamp(ftype.y + between(-ftype.range, ftype.range), 22.0, FLOOR_Y - 14.0)
    return { x=gx, y=gy, z=gz, perch=false, depthCruise=false, plantIdx=-1 }
  end

  local bestGoal = sampleSpeciesGoal()
  local bestSep = minSameSpeciesGoalDist(f, bestGoal.x, bestGoal.y, bestGoal.z)
  for tr = 1, 4 do
    local cand = sampleSpeciesGoal()
    local sep = minSameSpeciesGoalDist(f, cand.x, cand.y, cand.z)
    if sep > bestSep then bestSep = sep; bestGoal = cand end
  end
  return bestGoal
end

local function findFood(f, ox, oy, oz, customRadius)
  customRadius = customRadius or -1.0
  if f.bite.active or f.kind == FISH_JELLY or f.hunger < 0.27 then return nil end
  local closest = nil
  local searchRange = (f.kind == FISH_CRAB) and WIDTH or ((f.kind == FISH_CLOWN) and 65.0 or 135.0)
  local nearest = (customRadius > 0.0) and customRadius or 1e9
  for i = 1, #food do
    local grain = food[i]
    if not ((f.kind == FISH_CRAB and grain.y < FLOOR_Y - 7.0) or
            (f.kind == FISH_SHRIMP and grain.y < 174.0) or
            (f.hasManta and grain.y > 200.0)) then
      local gap = hypot3(ox - grain.x, oy - grain.y, oz)
      local reach = (customRadius > 0.0) and customRadius or (searchRange + ((grain.y >= NEAR_FLOOR) and 45.0 or 0.0))
      if gap < nearest and gap < reach then
        closest = grain
        nearest = gap
      end
    end
  end
  return closest
end

local function flock(f)
  local sx, sy, sz = 0.0, 0.0, 0.0
  local sepX, sepY, sepZ = 0.0, 0.0, 0.0
  local schoolCount = 0
  local fk = f.kind
  local fx, fy, fz, fid, fsz = f.x, f.y, f.z, f.id, f.size
  local biteId = fishing.biteFishId
  local isSchooler = (fk == FISH_TETRA or fk == FISH_ALTUM or fk == FISH_BLACKTAIL)
  for i = 1, #fish do
    local peer = fish[i]
    local pid = peer.id
    if pid ~= fid and pid ~= biteId and peer.entryTimer <= 0.0 and peer.entryDelay <= 0.0 then
      local dx = peer.x - fx
      if dx > -88.0 and dx < 88.0 then
        local dy = peer.y - fy
        if dy > -78.0 and dy < 78.0 then
          local pz = peer.hasManta and peer.manta.z or peer.z
          local dz = pz - fz
          local gap2 = dx * dx + dy * dy + dz * dz
          if gap2 > 0.0001 and gap2 < 7396.0 then
            local gap = sqrt(gap2)
            local sameKind = (peer.kind == fk)
            local minSep
            if sameKind then
              if fk == FISH_ALTUM then minSep = 54.0
              elseif fk == FISH_BLACKTAIL then minSep = 42.0
              elseif fk == FISH_TETRA then minSep = 36.0
              else minSep = 26.0 + 17.0 * (fsz + peer.size) end
            else
              minSep = 12.0 * (fsz + peer.size)
            end

            local skip = false
            if gap < minSep then
              if tankMode == 4 and isPelagicCruiserKind(fk) then
                if fk ~= FISH_WHALE then
                  local push = (minSep - gap) * 0.45 / gap
                  sepY = sepY - dy * push
                  sepZ = sepZ - dz * push * 0.35
                end
                skip = true
              else
                local push = (minSep - gap) * (sameKind and 1.65 or 0.85) / gap
                sepX = sepX - dx * push
                sepY = sepY - dy * push
                sepZ = sepZ - dz * push
                if sameKind then
                  local laneSign = (fid > pid) and 1.0 or -1.0
                  local ratio = (minSep - gap) / minSep
                  if fk ~= FISH_CRAB and fk ~= FISH_SHRIMP then sepY = sepY + laneSign * 7.5 * ratio end
                  sepZ = sepZ - laneSign * 6.5 * ratio
                end
              end
            end

            if not skip and isSchooler and sameKind then
              local isAltum = (fk == FISH_ALTUM)
              local isBlacktail = (fk == FISH_BLACKTAIL)
              local maxR = isAltum and 88.0 or (isBlacktail and 110.0 or 118.0)
              if gap <= maxR then
                local cohX   = isAltum and 0.03 or (isBlacktail and 0.09 or 0.06)
                local cohY   = isAltum and 0.04 or (isBlacktail and 0.10 or 0.07)
                local alignK = isAltum and 0.20 or (isBlacktail and 0.42 or 0.25)
                sx = sx + dx * cohX + (peer.vx - f.vx) * alignK
                sy = sy + dy * cohY + (peer.vy - f.vy) * alignK
                sz = sz + dz * cohY + (peer.vz - f.vz) * (isAltum and 0.16 or 0.24)
                schoolCount = schoolCount + 1
              end
            end
          end
        end
      end
    end
  end
  local inv = 1.0 / max(1, schoolCount)
  return sepX + sx * inv, sepY + sy * inv, sepZ + sz * inv
end

local function steerFish(f, dt)
  local ftype = SPECIES_TABLE[f.kind]
  f.hunger = min(1.0, f.hunger + dt * 0.045)
  f.fright = max(0.0, f.fright - dt)
  if f.entryDelay > 0.0 or f.entryTimer > 0.0 then return end
  if (fishing.state == FISHING_BITING or fishing.state == FISHING_LANDING) and f.id == fishing.biteFishId then return end
  if f.kind == FISH_RAY then return end

  if (tankMode == 0 or tankMode == 4) and not isPelagicCruiserKind(f.kind) and f.kind ~= FISH_JELLY and f.kind ~= FISH_CRAB then
    local avoidR = (tankMode == 4) and 54.0 or 40.0
    for i = 1, #fish do
      local pred = fish[i]
      if pred.id ~= f.id and pred.entryTimer <= 0.0 and pred.id ~= fishing.biteFishId then
        if pred.kind == FISH_RAY or isOceanGiantKind(pred.kind) then
          local dx = f.x - pred.x
          if dx > -avoidR and dx < avoidR then
            local pz = pred.hasManta and pred.manta.z or pred.z
            local dy, dz = f.y - pred.y, f.z - pz
            if dx*dx + dy*dy + dz*dz < avoidR * avoidR then
              local gap = max(1.0, hypot2(dx, dy))
              f.fright = max(f.fright, (tankMode == 4) and 0.45 or 0.72)
              f.fleeX = (abs(dx) < 0.01) and ((f.facing >= 0.0) and 1.0 or -1.0) or (dx / gap)
              f.fleeY = dy / gap
              break
            end
          end
        end
      end
    end
  end

  if f.goal.plantIdx >= 0 and f.goal.plantIdx < #plants then
    local sx, sy = plantPerch(plants[f.goal.plantIdx + 1])
    f.goal.x = sx
    f.goal.y = sy - f.size * 16.0
  end

  local atGoalDist = hypot3(f.x - f.goal.x, f.y - f.goal.y, f.goal.z - f.z)
  if simTime > f.nextGoal or (atGoalDist < 10.0 and not f.goal.perch) then
    f.goal = chooseGoal(f)
    local dur = (f.kind == FISH_TETRA) and between(1.8, 3.6) or between(3.5, 7.8)
    f.nextGoal = simTime + dur + (f.goal.depthCruise and 2.5 or 0.0)
  end

  local meal = (f.fright < 0.35) and findFood(f, f.x, f.y, f.z) or nil
  local hasLure = (not meal and fishing.state == FISHING_WAITING and
                   fishing.waitTime >= 0.35 and fishing.lureY > 85.0 and
                   f.fright < 0.4 and f.id ~= hand.caughtFishId and
                   hypot2(f.x - fishing.lureX, f.y - fishing.lureY) < 146.0)

  local bottomMeal = (ftype.swim.active and meal and meal.y >= NEAR_FLOOR) and meal or nil
  if bottomMeal and bottomMeal.id ~= f.bottomMealId then
    if bottomMeal.x < 27.0 then f.feedSide = -1.0
    elseif bottomMeal.x > WIDTH - 27.0 then f.feedSide = 1.0
    else
      local diff = bottomMeal.x - f.x
      f.feedSide = (abs(diff) > 0.01) and ((diff > 0.0) and 1.0 or -1.0) or ((f.facing >= 0.0) and 1.0 or -1.0)
    end
  end
  f.bottomMealId = bottomMeal and bottomMeal.id or 0
  f.bottomFeeding = (bottomMeal ~= nil) or (f.bite.active and f.bite.y >= NEAR_FLOOR)

  local tx = meal and meal.x or (hasLure and fishing.lureX or f.goal.x)
  local ty = meal and meal.y or (hasLure and fishing.lureY or f.goal.y)
  local tz = meal and 0.0    or (hasLure and 0.0          or f.goal.z)

  local snout = bottomMeal and (ftype.snoutX * f.size * 0.9) or 0.0
  local lureApproachSide = (abs(fishing.lureX - f.x) > 3.0)
    and ((fishing.lureX >= f.x) and 1.0 or -1.0)
    or  ((f.facing >= 0.0) and 1.0 or -1.0)
  local aimX = bottomMeal
    and clamp(tx - snout * f.feedSide, 9.0, WIDTH - 9.0)
    or  (hasLure and clamp(tx - ftype.snoutX * f.size * 0.76 * lureApproachSide, 12.0, WIDTH - 12.0) or tx)
  local dx = aimX - f.x
  local lead = meal and (min(0.65, hypot2(f.x - meal.x, f.y - meal.y) / 38.0) * meal.sink) or 0.0
  local targetY = meal and (min(FLOOR_Y, meal.y + lead) - ftype.snoutY * f.size)
                       or  (hasLure and (ty - ftype.snoutY * f.size) or ty)
  local dy = (((f.kind == FISH_SHRIMP and not hasLure) and min(FLOOR_Y - 8.0, targetY) or targetY) - f.y)
  local targetZ = (f.kind == FISH_CRAB and meal) and -6.0 or tz
  local dz = targetZ - f.z

  if bottomMeal and hypot2(dx, dz) < 9.0 then
    f.hasFeedingYaw = true
    f.feedingYaw = (f.feedSide > 0.0) and 0.0 or PI
  else
    f.hasFeedingYaw = false
  end

  local gap = hypot3(dx, dy, dz)
  local pace = ftype.speed * (meal and 1.5 or (hasLure and 1.34 or 1.0)) / max((meal or hasLure) and 12.0 or 22.0, gap)
  local idFreq = 0.39 + ((f.id * 37) % 29) * 0.018
  local flow = sin(simTime * idFreq + f.y * 0.026 + f.phase)
  local bobWave = (f.kind == FISH_CRAB or f.kind == FISH_SHRIMP or hasLure or meal)
    and 0.0 or (cos(simTime * (idFreq * 1.27) + f.phase * 1.7) * 2.4)
  local vx = dx * pace + flow * (hasLure and 0.6 or 2.1)
  local vy = dy * pace * (hasLure and 0.96 or 0.78) + bobWave
  local vz = dz * pace * (hasLure and 1.05 or 0.86)

  if tankMode == 4 and isPelagicCruiserKind(f.kind) then
    local dir = (f.kind == FISH_WHALE) and 1.0 or ((f.goal.x >= 0.0) and 1.0 or -1.0)
    local indivSpeedMul = (f.kind == FISH_WHALE) and 1.0 or (0.82 + ((f.id * 37) % 39) * 0.01)
    local cruiseSpd = ftype.speed * indivSpeedMul
    local tZ = clamp(f.goal.z, -48.0, 38.0)
    f.ax = dir * cruiseSpd
    f.ay = clamp((f.goal.y - f.y) * 0.48 + cos(simTime * 0.46 + f.phase) * 2.2, -cruiseSpd * 0.42, cruiseSpd * 0.42)
    f.az = clamp((tZ - f.z) * 0.30, -cruiseSpd * 0.16, cruiseSpd * 0.16)
    f.attaching = false
    f.perch = 0.0
    return
  end

  if not meal and not hasLure then
    vx = vx + (f.flx or 0.0)
    vy = vy + (f.fly or 0.0)
    vz = vz + (f.flz or 0.0)
  end

  if f.fright > 0.0 then
    local reaction = min(1.0, f.fright * 1.5)
    vx = mix(vx, f.fleeX * ftype.speed * 1.6, reaction)
    vy = mix(vy, f.fleeY * ftype.speed * 1.15, reaction)
    vz = mix(vz, -ftype.speed * 0.45, reaction)
  end

  local parked = (not meal and not hasLure and f.fright == 0.0 and f.goal.perch and gap < 10.0)
  f.attaching = parked
  f.perch = ease(f.perch, parked and 1.0 or 0.0, 3.4, dt)
  local freeAmt = 1.0 - f.perch
  f.ax = clamp(vx, -ftype.speed * 1.7, ftype.speed * 1.7) * freeAmt
  f.ay = clamp(vy, -ftype.speed, ftype.speed) * freeAmt
  f.az = clamp(vz, -ftype.speed, ftype.speed) * freeAmt
end

local function stepEntryFish(f, dt)
  if f.entryDelay > 0.0 then
    f.entryDelay = max(0.0, f.entryDelay - dt)
    if f.hasManta then f.manta.phase = wrapTau(f.manta.phase + dt * 4.0)
    else f.beat = wrapTau(f.beat + dt * 5.0) end
    return true
  end
  if f.entryTimer <= 0.0 then return false end

  f.entryTimer = max(0.0, f.entryTimer - dt)
  local p = 1.0 - (f.entryTimer / max(0.1, f.entryDuration))
  local inv = 1.0 - p
  local easeOut = 1.0 - inv * inv * inv

  local prevX, prevY = f.x, f.y
  f.x = mix(f.entryStartX, f.entryTargetX, easeOut)
  f.vx = (f.x - prevX) / max(1e-4, dt)
  f.facing = f.entryDir

  if not f.entryRippled and f.x > 6.0 and f.x < WIDTH - 6.0 then
    f.entryRippled = true
    local edgeX = (f.entryDir > 0.0) and 8.0 or (WIDTH - 8.0)
    pulse(edgeX, f.y, 18.0)
    for bi = 0, 1 do
      local by = f.y + between(-3.0, 3.0)
      local lf = between(1.1, 1.7)
      local rd = between(1.1, 1.6)
      local rs = between(18.0, 25.0)
      bubbles[#bubbles + 1] = {
        x = edgeX - f.entryDir * (3.0 + bi * 4.0), y = by, z = 5.0,
        age = 0.0, life = lf, radius = rd, rise = rs, drift = f.entryDir * 4.0
      }
    end
  end

  local ftype = SPECIES_TABLE[f.kind]
  local baseYaw = (f.entryDir > 0.0) and 0.0 or PI

  if f.hasManta then
    f.y = clamp(f.entryBaseY - sin(p * PI) * 9.5, 44.0, 185.0)
    f.vy = (f.y - prevY) / max(1e-4, dt)
    f.manta.yaw = (f.entryDir > 0.0) and 0.08 or (PI - 0.08)
    f.manta.pitch = clamp(atan2(f.vy, max(18.0, abs(f.vx))), -0.24, 0.24)
    f.manta.roll = 0.09 * f.entryDir * (1.0 - 0.5 * p)
    f.manta.effort = 1.02 - 0.20 * easeOut
    f.manta.phase = wrapTau(f.manta.phase + dt * 4.3)
    f.manta.speed = max(20.0, abs(f.vx))
    f.manta.z = 5.0 * (1.0 - p)
    f.z = f.manta.z
  elseif ftype.swim.active then
    local boost = 1.48 - 0.48 * easeOut
    f.effort = 0.96 - 0.28 * easeOut
    f.beat = wrapTau(f.beat + dt * TAU * ftype.swim.cadence * f.rhythm * boost)
    local waveY = -sin(p * PI * 1.35) * ((f.kind == FISH_SHRIMP) and 5.5 or 7.5) * (1.0 - 0.35 * p)
    local maxLim = (f.kind == FISH_SHRIMP) and (FLOOR_Y - 8.0) or (FLOOR_Y - 14.0)
    f.y = clamp(f.entryBaseY + waveY, 24.0, maxLim)
    f.vy = (f.y - prevY) / max(1e-4, dt)
    f.z = mix(5.0, 0.0, clamp((p - 0.65) / 0.35, 0.0, 1.0))
    f.vz = 0.0
    f.yaw = angleDelta(baseYaw + sin(f.beat) * 0.07 * (1.0 - 0.5 * p), 0.0)
    f.bend = sin(f.beat) * 0.30 * boost
    f.roll = f.bend * -0.18
    f.speed = max(ftype.speed * 0.72, abs(f.vx))
    local tilt = (f.kind == FISH_SEAHORSE) and 0.22 or ((f.kind == FISH_SHRIMP) and 0.56 or 0.85)
    f.pitch = clamp(atan2(f.vy, max(14.0, f.speed)) * tilt, -0.32, 0.32)
    if f.hasStride then f.stride = f.stride + abs(f.x - prevX) / max(0.1, f.size) end
  elseif f.kind == FISH_JELLY then
    f.beat = wrapTau(f.beat + dt * TAU * 0.92 * f.rhythm)
    local pb = pulsef(f.beat - 1.9)
    f.bell = ease(f.bell, pb * pb * pb, 9.5, dt)
    f.y = clamp(f.entryBaseY - sin(p * PI * 1.4) * 8.0, 26.0, 148.0)
    f.vy = (f.y - prevY) / max(1e-4, dt)
    f.pitch = ease(f.pitch, f.entryDir * 0.28 * (1.0 - 0.55 * p), 4.0, dt)
    f.trailX = ease(f.trailX, -f.entryDir * 8.5 * (1.0 - 0.55 * easeOut), 4.0, dt)
    f.trailStretch = ease(f.trailStretch, 2.2 * (1.0 - 0.5 * easeOut), 4.0, dt)
    f.z = mix(5.0, 0.0, p)
    f.yaw = angleDelta(f.yaw + dt * 0.65, 0.0)
  else
    f.y = FLOOR_Y
    f.vy = 0.0
    f.z = mix(4.0, 0.0, p)
    f.stride = f.stride + (f.x - prevX) / max(0.1, f.size) * 1.2
    f.yaw = -f.entryDir * 0.22 * (1.0 - 0.5 * p)
    f.roll = sin(f.stride * 0.52) * 0.11
  end

  if f.entryTimer <= 0.0 then
    f.goal = chooseGoal(f)
    f.goal.x = clamp(f.x + f.entryDir * between(54.0, 112.0), 28.0, WIDTH - 28.0)
    f.nextGoal = simTime + between(2.6, 5.0)
  end
  return true
end

local function moveSwimmer(f, dt)
  local ftype = SPECIES_TABLE[f.kind]
  local sw = ftype.swim
  local kick = f.tailEscape
  local desired = hypot2(f.ax, f.az)
  local energy = clamp(desired / ftype.speed, 0.10, 1.25)
  local dPulse = pulsef(simTime * 2.5 / f.rhythm + f.phase)
  local dart = dPulse * dPulse * dPulse
  local active = (f.kind == FISH_TETRA or f.kind == FISH_BETTA) and (0.66 + 0.34 * dart) or 1.0
  local inf = (f.kind == FISH_PUFFER and f.fright > 0.86)
  f.inflate = ease(f.inflate, inf and 1.0 or 0.0, inf and 6.0 or 1.8, dt)
  f.effort = ease(f.effort, energy * active, 4.0, dt)
  f.beat = wrapTau(f.beat + dt * TAU * sw.cadence * f.rhythm * (0.72 + f.effort * 0.45))

  local heading = f.hasFeedingYaw and f.feedingYaw or atan2(f.az, f.ax)
  if tankMode == 4 and isPelagicCruiserKind(f.kind) then
    local baseYaw = (f.kind == FISH_WHALE or f.ax >= 0.0) and 0.0 or PI
    local maxYawDrift = (f.kind == FISH_WHALE) and 0.08 or 0.18
    heading = angleDelta(baseYaw + clamp(angleDelta(heading, baseYaw), -maxYawDrift, maxYawDrift), 0.0)
  end
  local err = ((desired > 1.0 or f.hasFeedingYaw) and kick == 0.0) and angleDelta(heading, f.yaw) or 0.0
  local yawScale = (tankMode == 4 and isPelagicCruiserKind(f.kind)) and 2.2 or 4.0
  f.yawRate = ease(f.yawRate, clamp(err * yawScale, -sw.turn, sw.turn), 8.0, dt)
  f.yaw = angleDelta(f.yaw + f.yawRate * dt, 0.0)
  if tankMode == 4 and isPelagicCruiserKind(f.kind) then
    local baseYaw = (f.kind == FISH_WHALE or f.ax >= 0.0) and 0.0 or PI
    local maxYawDrift = (f.kind == FISH_WHALE) and 0.08 or 0.18
    f.yaw = angleDelta(baseYaw + clamp(angleDelta(f.yaw, baseYaw), -maxYawDrift, maxYawDrift), 0.0)
  end
  f.bend = ease(f.bend, f.yawRate / sw.turn, 5.0, dt)
  f.roll = ease(f.roll, f.bend * -0.23, 4.0, dt)

  local pBeat = pulsef(f.beat - 0.5)
  local thrust = 1.0 - sw.thrust * 0.65 + sw.thrust * pBeat * pBeat
  local alignment = 0.11 + 0.89 * max(0.0, cos(err))
  f.speed = ease(f.speed, desired * alignment * active * thrust * (1.0 - f.inflate * 0.76), 4.5, dt)
  local forward = f.speed
  if kick > 0.0 then
    local ku = kick * (1.0 / 0.42)
    forward = -64.0 * ku * sqrt(ku)
  end
  f.vx = cos(f.yaw) * forward
  f.vz = sin(f.yaw) * forward
  f.facing = cos(f.yaw)
  f.vy = ease(f.vy, (kick > 0.0) and (-30.0 * kick / 0.42) or (f.ay * (1.0 - f.inflate * 0.72)), 4.5, dt)
  f.z = clamp(f.z + f.vz * dt, -sw.depth - 6.0, sw.depth + 6.0)

  local swimLimit = (f.kind == FISH_SHRIMP) and (FLOOR_Y - 8.0) or (FLOOR_Y - 16.0)
  local diveLimit = (f.kind == FISH_SEAHORSE) and (FLOOR_Y - 1.0) or ((f.kind == FISH_SHRIMP) and swimLimit or (FLOOR_Y - 3.0))
  local lowerLimit = f.bottomFeeding and diveLimit or swimLimit
  local upperLimit = (f.kind == FISH_SHRIMP)
    and ((fishing.state ~= FISHING_IDLE) and 136.0 or ((tankMode == 1) and 156.0 or 173.0))
    or 22.0
  f.y = clamp(f.y + f.vy * dt, upperLimit, max(min(f.y, diveLimit), lowerLimit))
  local pitch = atan2(f.vy, max(12.0, f.speed))
  local maxPitch = (f.kind == FISH_WHALE) and 0.18 or 0.44
  local tilt = (f.kind == FISH_SEAHORSE) and 0.22 or ((f.kind == FISH_SHRIMP) and 0.56 or 1.0)
  f.pitch = ease(f.pitch, clamp(pitch, -maxPitch, maxPitch) * tilt, 3.6, dt)
  if f.kind == FISH_SHRIMP then f.tailEscape = max(0.0, kick - dt) end
end

local function moveFish(f, dt)
  local lureReady = (fishing.state == FISHING_WAITING and
                     fishing.waitTime >= 0.35 and fishing.lureY > 85.0 and
                     f.fright < 0.4 and f.id ~= hand.caughtFishId)
  if f.hasManta then
    if fishing.state == FISHING_BITING and f.id == fishing.biteFishId then
      f.manta.phase = wrapTau(f.manta.phase + dt * 4.5)
      return
    end
    local meal = (f.fright < 0.35) and findFood(f, f.x, f.y, f.manta.z) or nil
    if not meal and lureReady and hypot2(f.x - fishing.lureX, f.y - fishing.lureY) < 150.0 then
      meal = { id=0, x=fishing.lureX, y=fishing.lureY, sink=0.0, phase=0.0, age=0.0 }
    end
    mantaSwim(f, meal, dt, tankMode == 4, fish)
    return
  end

  if SPECIES_TABLE[f.kind].swim.active then
    moveSwimmer(f, dt)
  elseif f.kind == FISH_JELLY then
    f.beat = wrapTau(f.beat + dt * TAU * 0.67 * f.rhythm)
    local pb = pulsef(f.beat - 1.9)
    f.bell = ease(f.bell, pb * pb * pb, 9.0, dt)
    local pp = pulsef(f.beat - 1.08)
    local push = pp * pp * pp * pp
    local bob = sin(simTime * 0.68 + f.phase) * 5.2
    local chaseHook = lureReady and (hypot2(f.x - fishing.lureX, f.y - fishing.lureY) < 132.0)
    if chaseHook then
      f.vx = ease(f.vx, clamp((fishing.lureX - f.x) * 1.4, -26.0, 26.0), 3.6, dt)
      f.vy = ease(f.vy, clamp((fishing.lureY - f.y) * 1.4, -26.0, 28.0), 4.2, dt)
    else
      local drift = clamp(9.2 + f.ay * 1.45 + bob + max(0.0, 36.0 - f.y) * 0.72, -3.0, 24.0)
      f.vx = ease(f.vx, f.ax * (0.32 + 1.05 * push), 3.0, dt)
      f.vy = ease(f.vy, drift - 37.0 * push, 5.0, dt)
    end
    f.pitch = ease(f.pitch, clamp(f.vx * 0.048 + sin(f.beat) * 0.06, -0.45, 0.45), 2.8, dt)
    f.trailX = ease(f.trailX, -f.vx * 0.62, 2.8, dt)
    f.trailStretch = ease(f.trailStretch, clamp(-f.vy * 0.26, -2.6, 5.0), 3.4, dt)
    f.vz = ease(f.vz, f.az * (0.68 + push * 0.8), 1.8, dt)
    f.z = clamp(f.z + f.vz * dt, -45.0, 45.0)
    f.trailZ = ease(f.trailZ, -f.vz * 0.84, 2.8, dt)
    f.yaw = angleDelta(f.yaw + dt * (0.54 + f.vz * 0.045), 0.0)
    f.roll = ease(f.roll, clamp(f.vz * 0.075 + 0.13 * cos(f.beat), -0.51, 0.51), 2.6, dt)
    local maxJellyY = (fishing.state ~= FISHING_IDLE) and 178.0 or 148.0
    f.y = clamp(f.y + f.vy * dt, 22.0, maxJellyY)
  else
    f.vx = ease(f.vx, f.ax, 5.0, dt)
    if fishing.state == FISHING_BITING and f.id == fishing.biteFishId then
      -- hold hook height
    elseif lureReady and abs(f.x - fishing.lureX) < 120.0 then
      f.y = ease(f.y, fishing.lureY + 3.0, 3.0, dt)
    else
      f.y = ease(f.y, FLOOR_Y, 6.0, dt)
    end
    f.vz = ease(f.vz, f.az * 0.72, 3.0, dt)
    f.z = clamp(f.z + f.vz * dt, -17.0, 17.0)
    f.yaw = ease(f.yaw, clamp(-f.vx * 0.061 + sin(simTime * 0.85 + f.phase) * 0.31, -1.32, 1.32), 3.1, dt)
    f.roll = sin(f.stride * 0.46) * min(0.12, abs(f.vx) * 0.009)
  end

  local oldX = f.x
  local wrappedOcean = false
  if tankMode == 4 then
    local exitTrig = (f.kind == FISH_WHALE) and 182.0 or (isSharkKind(f.kind) and 136.0 or ((f.kind == FISH_TUNA) and 84.0 or 104.0))
    local wrapX = exitTrig - 4.0
    f.x = f.x + f.vx * dt
    local exitedRight = (f.x > WIDTH + exitTrig)
    local exitedLeft  = (f.x < -exitTrig)
    if exitedRight or exitedLeft then
      wrappedOcean = true
      local offGoal = (f.kind == FISH_WHALE) and 240.0 or (isSharkKind(f.kind) and 180.0 or ((f.kind == FISH_TUNA) and 130.0 or 160.0))
      if f.kind == FISH_WHALE then
        f.x = -wrapX; oldX = f.x
        f.y = between(58.0, 176.0)
        f.z = between(-28.0, 16.0)
        f.yaw = 0.0; f.facing = 1.0
        f.vx = SPECIES_TABLE[f.kind].speed
        local gy = between(58.0, 176.0)
        f.goal = { x=WIDTH + offGoal, y=gy, z=f.z, perch=false, depthCruise=false, plantIdx=-1 }
      else
        local goRight = exitedRight and (rand01() < 0.72) or (rand01() < 0.28)
        f.x = goRight and -wrapX or (WIDTH + wrapX); oldX = f.x
        f.y = between(36.0, 194.0)
        f.z = between(-46.0, 38.0)
        f.yaw = goRight and 0.0 or PI
        f.facing = goRight and 1.0 or -1.0
        f.vx = (goRight and 1.0 or -1.0) * SPECIES_TABLE[f.kind].speed
        local gy = between(36.0, 194.0)
        f.goal = { x=goRight and (WIDTH + offGoal) or -offGoal, y=gy, z=f.z, perch=false, depthCruise=false, plantIdx=-1 }
      end
      f.nextGoal = simTime + 30.0
    end
  else
    local margin = (f.kind == FISH_CRAB or f.kind == FISH_SHRIMP or f.bottomFeeding) and 9.0 or 14.0
    local holdX = clamp(f.x, 9.0, WIDTH - 9.0)
    f.x = clamp(f.x + f.vx * dt, min(holdX, margin), max(holdX, WIDTH - margin))
  end

  if f.attaching then
    f.x = ease(f.x, f.goal.x, 5.0 * f.perch, dt)
    f.y = ease(f.y, f.goal.y, 5.0 * f.perch, dt)
    f.z = ease(f.z, 0.0, 5.0 * f.perch, dt)
  end
  if not wrappedOcean then
    f.vx = (f.x - oldX) / max(1e-4, dt)
  end
  if f.hasStride then
    local st = (f.x - oldX) / max(0.1, f.size)
    f.stride = f.stride + ((f.kind == FISH_SHRIMP) and (st * ((f.facing >= 0.0) and 1.0 or -1.0)) or st)
  end
end

local function growPlants(seconds)
  for i = 1, #plants do
    local pl = plants[i]
    local nextProg = pl.progress + seconds / (PLANT_SPECIES[pl.kind].cycleHours * 3600.0)
    if nextProg >= 1.0 then
      local used = {}
      for j = 1, #plants do if j ~= i then used[plants[j].kind] = true end end
      local pool = {}
      for k = 0, PLANT_KIND_COUNT - 1 do if not used[k] then pool[#pool + 1] = k end end
      local nextKind = (#pool == 0)
        and (floor(rand01() * PLANT_KIND_COUNT) % PLANT_KIND_COUNT)
        or pool[(floor(rand01() * #pool) % #pool) + 1]
      rand01()
      local nextSeed = ((rngState & 0x00FFFFFF) << 8) + 1
      plants[i] = plantCreate(nextKind, nextSeed, pl.x, pl.y, nextProg % 1.0)
    else
      plantGrow(pl, seconds)
    end
  end
end

local function updateBubbles(dt)
  local w = 1
  for i = 1, #bubbles do
    local b = bubbles[i]
    b.age = b.age + dt
    if b.age < b.life then
      bubbles[w] = b; w = w + 1
    end
  end
  for i = w, #bubbles do bubbles[i] = nil end
  if simTime < nextBubble then return end

  local mouths = {}
  for i = 1, #fish do
    local f = fish[i]
    if (f.hasManta or (SPECIES_TABLE[f.kind].swim.active and f.kind ~= FISH_SHRIMP)) and
       not f.bite.active and f.fright < 0.35 and f.inflate < 0.2 then
      local mx, my, mz = mouthPosition(f)
      local sx, sy = projectSpace(mx, my, mz)
      if sx > 8.0 and sx < WIDTH - 8.0 and sy > 24.0 and sy < HEIGHT - 8.0 then
        mouths[#mouths + 1] = { mx, my, mz }
      end
    end
  end
  if #mouths == 0 then
    nextBubble = simTime + 1.5
    return
  end
  nextBubble = simTime + between(7.0, 12.0)
  local m = mouths[(floor(rand01() * #mouths) % #mouths) + 1]
  local count = (rand01() < 0.6) and 1 or 2
  for i = 0, count - 1 do
    local lf = between(1.7, 2.4)
    local rd = between(1.55, 2.1) - i * 0.45
    local rs = between(22.0, 26.0) - i * 8.0
    local dr = between(-3.0, 3.0) + i * 3.0
    bubbles[#bubbles + 1] = { x=m[1], y=m[2], z=m[3], age=0.0, life=lf, radius=rd, rise=rs, drift=dr }
  end
end

local function updatePlantedFloraAndPearls(dt)
  local nFish = #fish
  for i = 1, #scapeStems do
    local st = scapeStems[i]
    local stx, stz, midY = st.x, st.z, st.baseY - st.height * 0.55
    local flow = 3.8 * sin(simTime * 1.1 + stx * 0.025) + 1.8 * sin(simTime * 1.75 + st.phase)
    for k = 1, nFish do
      local f = fish[k]
      local dx = f.x - stx
      if dx > -36.0 and dx < 36.0 then
        local dy = midY - f.y
        if dy > -36.0 and dy < 36.0 then
          local dz = f.z - stz
          local g2 = dx * dx + dy * dy + dz * dz
          if g2 < 1296.0 then
            flow = flow + (1.0 - sqrt(g2) * (1.0 / 36.0)) * f.vx * 0.42
          end
        end
      end
    end
    local target = clamp(flow, -14.0, 14.0) * st.flex
    st.velocity = st.velocity + ((target - st.bend) * 22.0 - st.velocity * 5.4) * dt
    st.bend = st.bend + st.velocity * dt
  end

  for i = 1, #scapeCarpet do
    local cp = scapeCarpet[i]
    cp.bend = 1.9 * sin(simTime * 1.6 + cp.phase + cp.x * 0.03)
  end

  local w = 1
  for i = 1, #pearls do
    local p = pearls[i]
    p.age = p.age + dt
    local floatingAge = max(0.0, p.age - p.hold)
    if not ((p.age >= p.hold + p.life) or (p.y - floatingAge * p.rise <= 14.0)) then
      pearls[w] = p; w = w + 1
    end
  end
  for i = w, #pearls do pearls[i] = nil end

  if simTime >= nextPearl then
    nextPearl = simTime + between(0.26, 0.58)
    local pick = rand01()
    if pick < 0.42 then
      local pad = scapeMossPads[(floor(rand01() * #scapeMossPads) % #scapeMossPads) + 1]
      local px = pad.x + between(-pad.rx * 0.65, pad.rx * 0.65)
      local py = pad.y - between(1.0, pad.ry * 0.9)
      local pz = pad.z + between(-3.0, 3.0)
      spawnPearl(px, py, pz, false)
    elseif pick < 0.82 and #scapeStems > 0 then
      local st = scapeStems[(floor(rand01() * #scapeStems) % #scapeStems) + 1]
      local t = between(0.5, 0.94)
      spawnPearl(st.x + st.bend * t * t, st.baseY - st.height * t, st.z, false)
    else
      local cp = scapeCarpet[(floor(rand01() * #scapeCarpet) % #scapeCarpet) + 1]
      spawnPearl(cp.x + between(-3.0, 3.0), cp.baseY - cp.height * 0.85, cp.z, false)
    end
  end
end

local function stepSub(dt, cueRef)
  simTime = simTime + dt
  if tankMode == 0 then
    growPlants(dt)
    for i = 1, #plants do plantStep(plants[i], fish, simTime, dt) end
  elseif tankMode == 1 then
    updatePlantedFloraAndPearls(dt)
  end

  hand.rippleCooldown = max(0.0, hand.rippleCooldown - dt)
  local fw = 1
  for i = 1, #food do
    local g = food[i]
    g.age = g.age + dt
    if g.y >= FLOOR_Y then
      g.y = FLOOR_Y
      g.landedAge = g.landedAge + dt
    else
      g.y = min(FLOOR_Y, g.y + g.sink * dt)
      g.x = clamp(g.x + sin(simTime * 2.0 + g.phase) * 2.4 * dt, 2.0, WIDTH - 2.0)
    end
    if g.landedAge < 10.0 and g.age < 90.0 then
      food[fw] = g; fw = fw + 1
    end
  end
  for i = fw, #food do food[i] = nil end

  holo.flockBatch(fish, tankMode, fishing.biteFishId)
  for i = 1, #fish do steerFish(fish[i], dt) end

  for i = 1, #fish do
    local f = fish[i]
    if not stepEntryFish(f, dt) then
      if not ((fishing.state == FISHING_BITING or fishing.state == FISHING_LANDING) and f.id == fishing.biteFishId) then
        if hand.active and f.id == hand.caughtFishId then
          f.x, f.y = hand.x, hand.y
          f.z = ease(f.z, 0.0, 8.0, dt)
          if f.hasManta then f.manta.z = f.z end
          f.vx, f.vy = 0.0, 0.0
          if SPECIES_TABLE[f.kind].swim.active then
            f.beat = wrapTau(f.beat + dt * TAU * SPECIES_TABLE[f.kind].swim.cadence * 1.8)
            f.bend = sin(simTime * 16.0) * 0.4
          end
        else
          moveFish(f, dt)
          if f.bite.active then
            local prevAge = f.bite.age
            f.bite.age = f.bite.age + dt
            if prevAge < SWALLOW_TIME and f.bite.age >= SWALLOW_TIME then
              f.hunger = max(0.0, f.hunger - 0.31)
              eaten = eaten + 1
              lastEater = SPECIES_TABLE[f.kind].name
              if not cueRef[1] then cueRef[1] = "feed" end
            end
            if f.bite.age >= BITE_TIME then f.bite.active = false end
          elseif #food > 0 and f.kind ~= FISH_JELLY and f.fright < 0.35 then
            local mx, my, mz = mouthPosition(f)
            local meal = findFood(f, mx, my, mz, 7.0 + 4.0 * f.size)
            if meal then
              f.bite = { active = true, x = meal.x, y = meal.y, age = 0.0 }
              local mid = meal.id
              for k = #food, 1, -1 do
                if food[k].id == mid then table.remove(food, k) end
              end
            end
          end
        end
      end
    end
  end

  if fishing.state == FISHING_WAITING then
    fishing.waitTime = fishing.waitTime + dt
    local driftX = sin(simTime * 1.4 + fishing.driftPhase) * fishing.driftAmp
    local aimLureX = clamp(fishing.lureTargetX + driftX, 24.0, WIDTH - 24.0)
    fishing.lureX = ease(fishing.lureX, aimLureX, 4.0, dt)
    fishing.x = fishing.lureX
    local prevLureY = fishing.lureY
    fishing.lureY = ease(fishing.lureY, fishing.targetY, 4.8, dt)
    if not fishing.breachedSurface and prevLureY < 22.0 and fishing.lureY >= 22.0 then
      fishing.breachedSurface = true
      pulse(fishing.lureX, 22.0, 24.0)
      bubbles[#bubbles + 1] = { x=fishing.lureX, y=24.0, z=2.0, age=0.0, life=0.9, radius=1.3, rise=18.0, drift=between(-3.0, 3.0) }
    end
    local readyNormal = (fishing.waitTime >= fishing.minBiteWait and abs(fishing.lureY - fishing.targetY) < 24.0)
    local readyEarly  = (fishing.waitTime >= 0.65 and (abs(fishing.lureY - fishing.targetY) < 28.0 or fishing.lureY > 64.0))
    if readyNormal or readyEarly then
      local hitRadius = readyNormal and 22.0 or 15.0
      for i = 1, #fish do
        local f = fish[i]
        if f.entryTimer <= 0.0 and f.entryDelay <= 0.0 and not f.bite.active and f.fright < 0.4 and f.id ~= hand.caughtFishId then
          local mx, my = mouthPosition(f)
          if hypot2(mx - fishing.lureX, my - fishing.lureY) < hitRadius then
            fishing.state = FISHING_BITING
            fishing.biteFishId = f.id
            fishing.biteTimer = 3.8
            fishing.splashTimer = 0.0
            pulse(fishing.lureX, fishing.lureY, 32.0)
            pulse(mix(fishing.rodX, fishing.lureX, 0.25), 22.0, 20.0)
            cueRef[1] = "catch"
            break
          end
        end
      end
    end
  elseif fishing.state == FISHING_BITING then
    local bf = findFishById(fishing.biteFishId)
    if not bf then
      fishing.state = FISHING_IDLE; fishing.biteFishId = 0; toolMode = TOOL_FEED
    else
      local tugX = sin(simTime * 15.0) * 3.8
      local bob = sin(simTime * 20.0) * 4.2
      fishing.lureX = ease(fishing.lureX, fishing.lureTargetX + tugX, 5.5, dt)
      fishing.x = fishing.lureX
      local sp = SPECIES_TABLE[bf.kind]
      if bf.hasManta then
        bf.manta.phase = wrapTau(bf.manta.phase + dt * 7.2)
        bf.manta.effort = 1.05
        bf.manta.pitch = ease(bf.manta.pitch, -0.22 + sin(simTime * 12.0) * 0.12, 6.0, dt)
        bf.manta.z = ease(bf.manta.z, 2.0, 8.0, dt)
        bf.z = bf.manta.z
      elseif sp.swim.active then
        bf.beat = wrapTau(bf.beat + dt * TAU * sp.swim.cadence * 2.1)
        bf.bend = sin(simTime * 22.0) * 0.52
        bf.pitch = ease(bf.pitch, -0.32 + sin(simTime * 14.0) * 0.14, 7.0, dt)
        bf.roll = cos(simTime * 17.0) * 0.18
        bf.z = ease(bf.z, 2.0, 8.0, dt)
      elseif bf.kind == FISH_JELLY then
        bf.beat = wrapTau(bf.beat + dt * 9.0)
        bf.bell = 0.45 + 0.4 * sin(bf.beat)
        bf.z = ease(bf.z, 2.0, 8.0, dt)
      else
        bf.stride = bf.stride + dt * 15.0
        bf.roll = sin(simTime * 18.0) * 0.18
        bf.z = ease(bf.z, 2.0, 8.0, dt)
      end
      local mx, my = mouthPosition(bf)
      local k = min(1.0, dt * 14.0)
      bf.x = bf.x + (fishing.lureX - mx) * k
      bf.y = bf.y + (fishing.lureY + bob - my) * k
      fishing.splashTimer = fishing.splashTimer + dt
      if fishing.splashTimer >= 0.52 then
        fishing.splashTimer = 0.0
        pulse(mix(fishing.rodX, fishing.lureX, 0.25), 23.0, 18.0)
      end
      fishing.biteTimer = fishing.biteTimer - dt
      if fishing.biteTimer <= 0.0 then
        bf.fright = 1.0
        bf.fleeX = (rand01() < 0.5) and -1.0 or 1.0
        bf.fleeY = -0.35
        fishing.state = FISHING_RETRACTING
        fishing.biteFishId = 0; fishing.biteTimer = 0.0
        fishing.animTime = 0.0; fishing.animDuration = 0.34
        fishing.startLureX = fishing.lureX; fishing.startLureY = fishing.lureY
        fishing.breachedSurface = false
        toolMode = TOOL_FEED
        pulse(fishing.lureX, fishing.lureY, 24.0)
        cueRef[1] = "reel"
      end
    end
  elseif fishing.state == FISHING_LANDING then
    local bf = findFishById(fishing.biteFishId)
    if not bf then
      fishing.state = FISHING_IDLE; fishing.biteFishId = 0
    else
      fishing.animTime = fishing.animTime + dt
      local u = clamp(fishing.animTime / max(0.15, fishing.animDuration), 0.0, 1.0)
      local sY = u * u * (2.15 - 1.15 * u)
      local sX = u * u * (3.0 - 2.0 * u)
      local wriggleX = sin(u * 22.0) * (1.0 - u * 0.65) * 4.2
      fishing.lureX = clamp(mix(fishing.startLureX, fishing.rodX, sX) + wriggleX, 18.0, WIDTH - 18.0)
      fishing.lureY = mix(fishing.startLureY, -32.0, sY)
      fishing.x = fishing.lureX
      local sp = SPECIES_TABLE[bf.kind]
      local sideYaw = (bf.facing >= 0.0) and 0.0 or PI
      if bf.hasManta then
        bf.manta.yaw = ((bf.facing >= 0.0) and 0.08 or (PI - 0.08)) + sin(simTime * 16.0) * 0.14
        bf.manta.pitch = ease(bf.manta.pitch, -0.78, 10.0, dt)
        bf.manta.roll = sin(simTime * 17.0) * 0.22
        bf.manta.phase = wrapTau(bf.manta.phase + dt * 10.8)
        bf.manta.effort = 1.15
        bf.manta.z = ease(bf.manta.z, 4.0, 12.0, dt)
        bf.z = bf.manta.z
      elseif sp.swim.active then
        bf.yaw = angleDelta(sideYaw + sin(simTime * 24.0) * 0.20, 0.0)
        bf.pitch = ease(bf.pitch, -1.04, 11.5, dt)
        bf.roll = cos(simTime * 21.0) * 0.22
        bf.bend = sin(simTime * 28.0) * 0.72
        bf.beat = wrapTau(bf.beat + dt * TAU * 5.4)
        if bf.kind == FISH_PUFFER then bf.inflate = ease(bf.inflate, 0.85, 7.5, dt) end
        if bf.hasStride then bf.stride = bf.stride + dt * 18.0 end
        bf.z = ease(bf.z, 4.0, 12.0, dt)
      elseif bf.kind == FISH_JELLY then
        bf.beat = wrapTau(bf.beat + dt * 12.0)
        bf.bell = 0.5 + 0.45 * sin(bf.beat)
        bf.trailStretch = ease(bf.trailStretch, 4.8, 10.0, dt)
        bf.trailX = ease(bf.trailX, sin(simTime * 16.0) * 4.2, 9.0, dt)
        bf.z = ease(bf.z, 4.0, 12.0, dt)
      else
        bf.stride = bf.stride + dt * 22.0
        bf.roll = sin(simTime * 22.0) * 0.24
        bf.yaw = sin(simTime * 17.0) * 0.32
        bf.z = ease(bf.z, 4.0, 12.0, dt)
      end
      local mx, my = mouthPosition(bf)
      bf.x = bf.x + (fishing.lureX - mx)
      bf.y = bf.y + (fishing.lureY - my)

      if fishing.lureY > 24.0 then
        fishing.splashTimer = fishing.splashTimer + dt
        if fishing.splashTimer >= 0.09 then
          fishing.splashTimer = 0.0
          local bx = fishing.lureX + between(-3.5, 3.5)
          local lf = between(0.9, 1.4)
          local rd = between(1.2, 1.8)
          local rs = between(24.0, 34.0)
          local dr = between(-4.0, 4.0)
          bubbles[#bubbles + 1] = { x=bx, y=fishing.lureY + 4.0, z=4.0, age=0.0, life=lf, radius=rd, rise=rs, drift=dr }
        end
      end
      if not fishing.breachedSurface and fishing.lureY <= 22.0 then
        fishing.breachedSurface = true
        pulse(fishing.lureX, 22.0, 46.0)
        pulse(fishing.lureX + 2.5, 22.0, 24.0)
        for bi = 1, 4 do
          local bx = fishing.lureX + between(-8.0, 8.0)
          local by = 23.0 + between(0.0, 5.0)
          local lf = between(0.7, 1.2)
          local rd = between(1.1, 1.7)
          local rs = between(16.0, 26.0)
          local dr = between(-9.0, 9.0)
          bubbles[#bubbles + 1] = { x=bx, y=by, z=4.0, age=0.0, life=lf, radius=rd, rise=rs, drift=dr }
        end
      end
      if u >= 1.0 then
        local spName = sp.name
        local cid = bf.id
        local caughtRodX = fishing.rodX
        for k = #fish, 1, -1 do
          if fish[k].id == cid then table.remove(fish, k) end
        end
        fishing.caughtCount = fishing.caughtCount + 1
        fishing.lastCaught = spName
        fishing.state = FISHING_IDLE
        fishing.biteFishId = 0
        spawnIncomingFish(caughtRodX, false)
      end
    end
  elseif fishing.state == FISHING_RETRACTING then
    fishing.animTime = fishing.animTime + dt
    local u = clamp(fishing.animTime / max(0.12, fishing.animDuration), 0.0, 1.0)
    local s = u * (2.0 - u)
    fishing.lureX = mix(fishing.startLureX, fishing.rodX, s)
    fishing.lureY = mix(fishing.startLureY, -10.0, u * u * (2.2 - 1.2 * u))
    fishing.x = fishing.lureX
    if not fishing.breachedSurface and fishing.lureY <= 22.0 then
      fishing.breachedSurface = true
      pulse(fishing.lureX, 22.0, 18.0)
    end
    if u >= 1.0 then
      fishing.state = FISHING_IDLE
      fishing.biteFishId = 0
    end
  end

  local rw = 1
  for i = 1, #ripples do
    local r = ripples[i]
    r.age = r.age + dt
    if r.age < 0.88 then ripples[rw] = r; rw = rw + 1 end
  end
  for i = rw, #ripples do ripples[i] = nil end
  updateBubbles(dt)
end

-- ===== Canvas2D & Holo3D Volumetric Drawing Helpers =====
local function aquaPoint(x, y, radius, cssColor, opacity)
  opacity = opacity or 1.0
  if radius <= 0.05 or opacity <= 0.002 then return end
  gfx.beginPath()
  gfx.arcPath(x, y, max(0.2, radius), 0.0, TAU)
  gfx.closePath()
  gfx.fill(cssColor, opacity)
end

local function tracePts(pts, closed)
  local n = #pts
  if n == 0 then return end
  gfx.moveTo(pts[1].x, pts[1].y)
  for i = 2, n do
    gfx.lineTo(pts[i].x, pts[i].y)
  end
  if closed then gfx.closePath() end
end

BSPL_TMP = {}
local function traceBSplinePts(pts, closed)
  local n = #pts
  if n <= 0 then return end
  if n == 1 then gfx.moveTo(pts[1].x, pts[1].y); return end
  local buf = BSPL_TMP
  local m = n * 2
  for i = 1, n do
    local p = pts[i]
    buf[i * 2 - 1] = p.x
    buf[i * 2]     = p.y
  end
  for i = m + 1, #buf do buf[i] = nil end
  gfx.bsplinePath(buf, closed)
end

-- Monotone Chain 2D Convex Hull (1:1 Holo3D::boundary, zero-closure Shell sort)
HULL_GAPS = { 31, 13, 4, 1 }
HULL_XS, HULL_YS, HULL_LX, HULL_LY, HULL_UX, HULL_UY = {}, {}, {}, {}, {}, {}

local function boundary2D(points)
  local n = #points
  if n <= 3 then return points end
  local ord = {}
  for i = 1, n do ord[i] = points[i] end
  for gi = 1, 4 do
    local gap = HULL_GAPS[gi]
    for i = gap + 1, n do
      local tmp = ord[i]
      local tx, ty = tmp.x, tmp.y
      local j = i
      while j > gap do
        local prev = ord[j - gap]
        local px = prev.x
        if px < tx or (px == tx and prev.y <= ty) then break end
        ord[j] = prev
        j = j - gap
      end
      ord[j] = tmp
    end
  end
  local lower = {}
  local ln = 0
  for i = 1, n do
    local p = ord[i]
    local px, py = p.x, p.y
    while ln > 1 do
      local a, b = lower[ln - 1], lower[ln]
      if (b.x - a.x) * (py - a.y) > (b.y - a.y) * (px - a.x) then break end
      lower[ln] = nil; ln = ln - 1
    end
    ln = ln + 1; lower[ln] = p
  end
  if ln > 0 then lower[ln] = nil; ln = ln - 1 end

  local upper = {}
  local un = 0
  for i = n, 1, -1 do
    local p = ord[i]
    local px, py = p.x, p.y
    while un > 1 do
      local a, b = upper[un - 1], upper[un]
      if (b.x - a.x) * (py - a.y) > (b.y - a.y) * (px - a.x) then break end
      upper[un] = nil; un = un - 1
    end
    un = un + 1; upper[un] = p
  end
  if un > 0 then upper[un] = nil; un = un - 1 end

  for i = 1, un do
    ln = ln + 1; lower[ln] = upper[i]
  end
  return lower
end

-- Depth-Split Near/Far Rib Arcs (1:1 Holo3D::ribSections)
local function ribSections(ring, centerD, ribs)
  local n = #ring - 1
  if n < 2 then return end
  local minD, maxD = ring[1].d, ring[1].d
  for i = 2, n do
    local d = ring[i].d
    if d < minD then minD = d end
    if d > maxD then maxD = d end
  end
  local middle = (maxD + minD) * 0.5
  local start = -1
  for i = 0, n - 1 do
    if ring[i + 1].d < middle and ring[((i + 1) % n) + 1].d >= middle then
      start = i; break
    end
  end
  if start < 0 then start = 0 end
  local group = { ring[start + 1] }
  local near = true
  for i = 1, n do
    local a = ring[((start + i - 1) % n) + 1]
    local b = ring[((start + i) % n) + 1]
    local front = ((a.d + b.d) * 0.5 >= middle)
    if front ~= near and #group > 1 then
      ribs[#ribs + 1] = { points = group, d = centerD + (near and 1.0 or -1.0), near = near, ord = #ribs }
      group = { a }
    end
    group[#group + 1] = b
    near = front
  end
  ribs[#ribs + 1] = { points = group, d = centerD + (near and 1.0 or -1.0), near = near, ord = #ribs }
end

local function sortRibsStable(ribs)
  local n = #ribs
  for i = 2, n do
    local cur = ribs[i]
    local cd, co = cur.d, cur.ord
    local j = i - 1
    while j >= 1 do
      local prv = ribs[j]
      if prv.d < cd or (prv.d == cd and prv.ord <= co) then break end
      ribs[j + 1] = prv
      j = j - 1
    end
    ribs[j + 1] = cur
  end
end

local function drawVolumetricCoat(outline, edgeCss, fillCss, fillAlpha, ribs, ribCss, useBSpline)
  if #outline < 3 then return end
  fillAlpha = fillAlpha or 1.0
  gfx.beginPath()
  if useBSpline then traceBSplinePts(outline, true) else tracePts(outline, true) end
  gfx.fill(fillCss, fillAlpha)

  if ribs and #ribs > 0 then
    sortRibsStable(ribs)
    local rCol = ribCss or edgeCss
    local s = 1
    local rn = #ribs
    while s <= rn do
      local isNear = ribs[s].near
      local e = s + 1
      while e <= rn and ribs[e].near == isNear do e = e + 1 end
      gfx.beginPath()
      for i = s, e - 1 do
        tracePts(ribs[i].points, false)
      end
      gfx.glowStroke(rCol, isNear and 0.54 or 0.42, isNear and 0.19 or 0.06, 0.95, 0.20)
      s = e
    end
  end

  gfx.beginPath()
  if useBSpline then traceBSplinePts(outline, true) else tracePts(outline, true) end
  gfx.glowStroke(edgeCss, 0.95, 1.0, 0.95, 0.20)
end

local function hexToRgb(css)
  local r = tonumber(string.sub(css, 2, 3), 16) or 0
  local g = tonumber(string.sub(css, 4, 5), 16) or 0
  local b = tonumber(string.sub(css, 6, 7), 16) or 0
  return r, g, b
end

local function mixCssStop(shadeCss, lightCss, la, outA)
  local sr, sg, sb = hexToRgb(shadeCss)
  local lr, lg, lb = hexToRgb(lightCss)
  local r = floor(clamp(sr * (1.0 - la) + lr * la, 0.0, 255.0))
  local g = floor(clamp(sg * (1.0 - la) + lg * la, 0.0, 255.0))
  local b = floor(clamp(sb * (1.0 - la) + lb * la, 0.0, 255.0))
  local a = floor(outA * 255.0)
  return string.format("#%02x%02x%02x%02x", r, g, b, a)
end

local function flushHoloClear(dxOff)
  -- l_holo_camera paints non-empty drawQueue ONCE and immediately clears drawQueue!
  holo.camera(0, 0, 0, FOCAL_LEN, FOCAL_LEN, 160.0 + (dxOff or 0.0), VANISHING_Y, 160.0, 0.0)
end

local function packHoloRibsFlat(ribs)
  local farSegs, nearSegs = {}, {}
  if ribs then
    for i = 1, #ribs do
      local rb = ribs[i]
      local pts = rb.points
      local pn = #pts
      if pn >= 2 then
        local seg = {}
        for k = 1, pn do
          seg[k * 2 - 1] = pts[k].x
          seg[k * 2]     = pts[k].y
        end
        if rb.near then nearSegs[#nearSegs + 1] = seg
        else farSegs[#farSegs + 1] = seg end
      end
    end
  end
  return farSegs, nearSegs
end

local function packOutlineFlat(outline)
  local out = {}
  for i = 1, #outline do
    out[i * 2 - 1] = outline[i].x
    out[i * 2]     = outline[i].y
  end
  return out
end

local function drawHoloShellFlat(outXY, cx, cy, radius, mat, farSegs, nearSegs, edgeAlpha, dxOff)
  local n2 = #outXY
  if n2 < 6 then return end
  dxOff = dxOff or 0.0
  local rSafe = max(1.0, radius)
  local gid = gfx.radialGrad(
    (cx + dxOff) - rSafe * 0.22, cy - rSafe * 0.35, 0.0,
    (cx + dxOff), cy, rSafe * 1.12,
    { 0.0, mat.s0, 0.64, mat.s1, 1.0, mat.s2 }
  )
  local gMove, gLine = gfx.moveTo, gfx.lineTo
  gfx.beginPath()
  gMove(outXY[1] + dxOff, outXY[2])
  for k = 3, n2, 2 do gLine(outXY[k] + dxOff, outXY[k + 1]) end
  gfx.closePath()
  gfx.fill(gid, 1.0)

  if farSegs and #farSegs > 0 then
    gfx.beginPath()
    for i = 1, #farSegs do
      local seg = farSegs[i]
      gMove(seg[1] + dxOff, seg[2])
      for k = 3, #seg, 2 do gLine(seg[k] + dxOff, seg[k + 1]) end
    end
    gfx.stroke(mat.rib, 0.55, 0.15)
  end
  if nearSegs and #nearSegs > 0 then
    gfx.beginPath()
    for i = 1, #nearSegs do
      local seg = nearSegs[i]
      gMove(seg[1] + dxOff, seg[2])
      for k = 3, #seg, 2 do gLine(seg[k] + dxOff, seg[k + 1]) end
    end
    gfx.stroke(mat.rib, 0.69, 0.49)
  end

  gfx.beginPath()
  gMove(outXY[1] + dxOff, outXY[2])
  for k = 3, n2, 2 do gLine(outXY[k] + dxOff, outXY[k + 1]) end
  gfx.closePath()
  gfx.glowStroke(mat.edge, 0.98, edgeAlpha or 0.90, 0.95, 0.20)
end

-- ===== Native C++ Accelerated 3D Creature & Marine Plant Renderers =====
local function plantDraw(plant)
  holo.seaweed2d(plant, camCx)
end

local function drawAnimal(f)
  holo.bioAnimal(f, simTime, camCx)
end

-- ===== 5 Ecological Tank Environments =====
local function drawPlantsAndReef()
  for i = 1, #plants do plantDraw(plants[i]) end

  local rx, ry = projectSpace(reefX, reefY, 0.0)
  gfx.beginPath()
  for i = -3, 3 do
    local drift = sin(simTime * 1.6 + i) * 3.0
    local reach = 17.0 - abs(i) * 2.0
    gfx.moveTo(rx + i * 1.4, ry + 7.0)
    gfx.bezierTo(rx + i * 2.0, ry + 1.0, rx + i * 4.0 + drift, ry - reach * 0.65, rx + i * 4.0 + drift, ry - reach)
  end
  gfx.glowStroke("#fc80aa", 0.7, 0.56, 0.95, 0.20)

  gfx.beginPath()
  local a0x, a0y = projectSpace(17, 226, 0); local a1x, a1y = projectSpace(29, 222, 0); local a2x, a2y = projectSpace(43, 226, 0)
  gfx.moveTo(a0x, a0y); gfx.quadTo(a1x, a1y, a2x, a2y)
  local b0x, b0y = projectSpace(52, 225, 0); local b1x, b1y = projectSpace(59, 220, 0); local b2x, b2y = projectSpace(70, 224, 0)
  gfx.moveTo(b0x, b0y); gfx.quadTo(b1x, b1y, b2x, b2y)
  local c0x, c0y = projectSpace(239, 222, 0); local c1x, c1y = projectSpace(250, 217, 0); local c2x, c2y = projectSpace(266, 222, 0)
  gfx.moveTo(c0x, c0y); gfx.quadTo(c1x, c1y, c2x, c2y)
  local d0x, d0y = projectSpace(270, 227, 0); local d1x, d1y = projectSpace(290, 222, 0); local d2x, d2y = projectSpace(307, 229, 0)
  gfx.moveTo(d0x, d0y); gfx.quadTo(d1x, d1y, d2x, d2y)
  gfx.glowStroke("#36616c", 0.65, 0.57, 0.95, 0.20)
end

BAKED_TANK0_LINES, BAKED_TANK0_PEBS = nil, nil
local function drawTankSpace(dxOff)
  if not BAKED_TANK0_LINES then
    if bakedBgSimTime[0] == nil then bakedBgSimTime[0] = simTime end
    local bakeT = bakedBgSimTime[0]
    local savedCx = camCx; camCx = 160.0
    local ZS = { -76.0, -54.0, -30.0, -8.0, 19.0 }
    BAKED_TANK0_LINES = {}
    for zi = 1, 5 do
      local z = ZS[zi]
      local ln = {}
      local p0x, p0y = projectSpace(-84.0, BED_Y, z)
      ln[1], ln[2] = p0x, p0y
      local n = 2
      for x = -60, 380, 10 do
        local off = sin(x * 0.038 + z * 0.12 + bakeT * 0.42) * 3.4
        local px, py = projectSpace(x, BED_Y, z + off)
        ln[n + 1], ln[n + 2] = px, py; n = n + 2
      end
      BAKED_TANK0_LINES[zi] = ln
    end
    BAKED_TANK0_PEBS = {}
    for i = 0, 21 do
      local z = -82.0 + ((i * 19) % 109)
      local gx, gy = projectSpace(9.0 + ((i * 61) % 302), BED_Y, z)
      BAKED_TANK0_PEBS[i + 1] = { gx, gy, (0.43 + (i % 3) * 0.19) * depthScale(z) }
    end
    camCx = savedCx
  end

  gfx.beginPath()
  for zi = 1, 5 do
    local ln = BAKED_TANK0_LINES[zi]
    gfx.moveTo(ln[1] + dxOff, ln[2])
    for k = 3, #ln, 2 do gfx.lineTo(ln[k] + dxOff, ln[k + 1]) end
  end
  gfx.glowStroke("#234950", 0.34, 0.40, 0.95, 0.20)

  for i = 1, 22 do
    local p = BAKED_TANK0_PEBS[i]
    aquaPoint(p[1] + dxOff, p[2], p[3], "#386167", 0.33)
  end
end

local function ensureTank1SoilBytes()
  if tank1SoilRaw then return end
  local savedCx = camCx
  camCx = 160.0
  local dRow = { -1.5, 0.5, -0.75, 1.25 }
  local soilLut = {}
  for ti = 0, 31 do
    local t = ti / 31.0
    local row = {}
    for di = 0, 3 do
      local d = dRow[di + 1]
      local r8 = floor(clamp(mix(4.0, 11.0, t) + d, 0.0, 255.0))
      local g8 = floor(clamp(mix(14.0, 33.0, t) + d, 0.0, 255.0))
      local b8 = floor(clamp(mix(11.0, 25.0, t) + d, 0.0, 255.0))
      row[di] = (((r8 & 0xF8) << 8) | ((g8 & 0xFC) << 3) | (b8 >> 3)) & 0xFFFF
    end
    soilLut[ti] = row
  end

  local horizonX = {}
  local backZ = -58.0
  for x = 0, 319 do
    local _, hy = projectSpace(x, aquasoilY(x, backZ), backZ)
    horizonX[x] = floor(hy)
  end

  local spack = string.pack
  local fmt16 = "<I2I2I2I2I2I2I2I2I2I2I2I2I2I2I2I2"
  local chunks = {}
  local ci = 1
  local p = {}
  for y = 176, 239 do
    local rowShift = y & 3
    for bx = 0, 304, 16 do
      for k = 0, 15 do
        local x = bx + k
        local topY = horizonX[x]
        local c16 = 0
        if y >= topY then
          local span = 239 - topY
          local ti = (span > 0) and floor(((y - topY) * 31) / span) or 31
          if ti > 31 then ti = 31 end
          c16 = soilLut[ti][(x + rowShift) & 3]
        end
        p[k + 1] = c16
      end
      chunks[ci] = spack(fmt16,
        p[1], p[2], p[3], p[4], p[5], p[6], p[7], p[8],
        p[9], p[10], p[11], p[12], p[13], p[14], p[15], p[16])
      ci = ci + 1
    end
  end
  tank1SoilRaw = table.concat(chunks)
  camCx = savedCx
end

BAKED_TANK1_LINES, BAKED_TANK1_PEBS = nil, nil
local function drawPlantedSoilSpace(dxOff)
  ensureTank1SoilBytes()
  if not BAKED_TANK1_LINES then
    if bakedBgSimTime[1] == nil then bakedBgSimTime[1] = simTime end
    local bakeT = bakedBgSimTime[1]
    local savedCx = camCx; camCx = 160.0
    local ZS = { -48.0, -28.0, -8.0, 12.0, 30.0 }
    BAKED_TANK1_LINES = {}
    for zi = 1, 5 do
      local z = ZS[zi]
      local ln, n = {}, 0
      for x = -30, 350, 10 do
        local wave = sin(x * 0.04 + z * 0.1 + bakeT * 0.35) * 0.9
        local px, py = projectSpace(x, aquasoilY(x, z) + wave, z)
        ln[n + 1], ln[n + 2] = px, py; n = n + 2
      end
      BAKED_TANK1_LINES[zi] = ln
    end
    BAKED_TANK1_PEBS = {}
    local backZ = -58.0
    for i = 0, 27 do
      local z = backZ + ((i * 23) % 92)
      local gx = 8.0 + ((i * 53) % 304)
      local px, py, _, psc = projectSpace(gx, aquasoilY(gx, z) + 1.5, z)
      BAKED_TANK1_PEBS[i + 1] = { px, py, max(0.2, (0.48 + (i % 3) * 0.22) * psc), (i % 4 == 0) }
    end
    camCx = savedCx
  end

  gfx.rgb565(tank1SoilRaw, 320, 64, dxOff, 176, 320, 64, false, 1.0)

  gfx.beginPath()
  for zi = 1, 5 do
    local ln = BAKED_TANK1_LINES[zi]
    gfx.moveTo(ln[1] + dxOff, ln[2])
    for k = 3, #ln, 2 do gfx.lineTo(ln[k] + dxOff, ln[k + 1]) end
  end
  gfx.glowStroke("#1b4f3e", 0.36, 0.44, 0.95, 0.20)

  for i = 1, 28 do
    local p = BAKED_TANK1_PEBS[i]
    aquaPoint(p[1] + dxOff, p[2], p[3], p[4] and "#35886c" or "#215947", 0.38)
  end
end

ALTUM_ROOT_MAT = {
  shade = "#1a1104", light = "#704d16", edge = "#ffd866", rib = "#d99f38",
  s0 = mixCssStop("#1a1104", "#704d16", 0xbb / 255.0, 0.96),
  s1 = mixCssStop("#1a1104", "#704d16", 0x42 / 255.0, 0.90),
  s2 = mixCssStop("#1a1104", "#704d16", 0x08 / 255.0, 0.88),
}
BAKED_ALTUM_ITEMS, BAKED_ALTUM_SAND = nil, nil

local function ensureBakedAltumStatic()
  if BAKED_ALTUM_ITEMS then return end
  local savedCx = camCx
  camCx = 160.0
  BAKED_ALTUM_SAND = {}
  for z = -44, 38, 10 do
    local ln, n = {}, 0
    for x = 10, 310, 15 do
      local sy = 216.0 - clamp(-z, -24.0, 48.0) * 0.11 + sin(x * 0.03 + z * 0.1) * 1.6
      local px, py = projectSpace(x, sy, z)
      ln[n + 1], ln[n + 2] = px, py; n = n + 2
    end
    BAKED_ALTUM_SAND[#BAKED_ALTUM_SAND + 1] = ln
  end
  local TCOS, TSIN = {}, {}
  for k = 0, 10 do
    local a = (k / 10.0) * TAU
    TCOS[k + 1], TSIN[k + 1] = cos(a), sin(a)
  end
  local items = {}
  local ord = 0
  for bi = 1, #altumRoots do
    local br = altumRoots[bi]
    local p0, p1, p2, p3 = br.p0, br.p1, br.p2, br.p3
    local centers = {}
    for i = 0, 12 do
      local t = i / 12.0
      local u = 1.0 - t
      local b0, b1, b2, b3 = u*u*u, 3.0*u*u*t, 3.0*u*t*t, t*t*t
      centers[i + 1] = {
        b0*p0[1] + b1*p1[1] + b2*p2[1] + b3*p3[1],
        b0*p0[2] + b1*p1[2] + b2*p2[2] + b3*p3[2],
        b0*p0[3] + b1*p1[3] + b2*p2[3] + b3*p3[3]
      }
    end
    local rings, projected = {}, {}
    for i = 0, 12 do
      local cur = centers[i + 1]
      local a = centers[max(0, i - 1) + 1]
      local b = centers[min(12, i + 1) + 1]
      local dx, dy, dz = b[1] - a[1], b[2] - a[2], b[3] - a[3]
      local planar = sqrt(dx*dx + dy*dy); if planar < 1e-5 then planar = 1.0 end
      local len = sqrt(dx*dx + dy*dy + dz*dz); if len < 1e-5 then len = 1.0 end
      local r = br.r0 + (br.r1 - br.r0) * ((i / 12.0) ^ 0.78)
      local nx, ny = -dy / planar, dx / planar
      local bx, by, bz = -dx * dz / (planar * len), -dy * dz / (planar * len), planar / len
      local ring = {}
      for k = 1, 11 do
        local u, v = r * TCOS[k], r * TSIN[k]
        local wx = cur[1] + nx * u + bx * v
        local wy = cur[2] + ny * u + by * v
        local wz = cur[3] + bz * v
        local spx, spy = projectSpace(wx, wy, wz)
        ring[k] = { x = spx, y = spy, d = wz }
      end
      rings[i + 1] = ring
      local cpx, cpy = projectSpace(cur[1], cur[2], cur[3])
      projected[i + 1] = { x = cpx, y = cpy, d = cur[3] }
    end
    local side0, side1, ribs = {}, {}, {}
    for i = 0, 12 do
      local a = projected[max(0, i - 1) + 1]
      local b = projected[min(12, i + 1) + 1]
      local ring = rings[i + 1]
      local minP, maxP = ring[1], ring[1]
      local minM = (minP.x - a.x) * (b.y - a.y) - (minP.y - a.y) * (b.x - a.x)
      local maxM = minM
      for k = 2, 11 do
        local q = ring[k]
        local m = (q.x - a.x) * (b.y - a.y) - (q.y - a.y) * (b.x - a.x)
        if m < minM then minM = m; minP = q end
        if m > maxM then maxM = m; maxP = q end
      end
      side0[i + 1] = minP
      side1[i + 1] = maxP
      if i > 0 and i < 12 and (i % 3 == 0) then
        ribSections(ring, projected[i + 1].d, ribs)
      end
    end
    sortRibsStable(ribs)
    local outline = {}
    for i = 1, 13 do outline[#outline + 1] = side0[i] end
    for i = 13, 1, -1 do outline[#outline + 1] = side1[i] end
    local ctr = projected[7]
    local radius = 1.0
    for i = 1, #outline do
      local dist = hypot2(outline[i].x - ctr.x, outline[i].y - ctr.y)
      if dist > radius then radius = dist end
    end
    local outXY = packOutlineFlat(outline)
    local farSegs, nearSegs = packHoloRibsFlat(ribs)
    ord = ord + 1
    items[ord] = { d = ctr.d, ord = ord, isRoot = true, outXY = outXY, cx = ctr.x, cy = ctr.y, radius = radius, farSegs = farSegs, nearSegs = nearSegs }
  end
  for i = 1, #altumLeaves do
    local lf = altumLeaves[i]
    local cy, sy = cos(lf.yaw), sin(lf.yaw)
    local function lp(lx, lz)
      local px, py = projectSpace(lf.x + lx * cy - lz * sy, lf.y, lf.z + lx * sy + lz * cy)
      return px, py
    end
    local x0, y0 = lp(-lf.rx, 0.0)
    local x1, y1 = lp(0.0, -lf.ry)
    local x2, y2 = lp(lf.rx, 0.0)
    local x3, y3 = lp(0.0, lf.ry)
    ord = ord + 1
    items[ord] = { d = lf.z, ord = ord, isRoot = false, x0=x0, y0=y0, x1=x1, y1=y1, x2=x2, y2=y2, x3=x3, y3=y3 }
  end
  table.sort(items, function(a, b)
    if a.d ~= b.d then return a.d < b.d end
    return a.ord < b.ord
  end)
  BAKED_ALTUM_ITEMS = items
  altumRoots, altumLeaves = {}, {}
  camCx = savedCx
end

local function drawAltumSoilSpace(dxOff)
  ensureBakedAltumStatic()
  gfx.beginPath()
  for li = 1, #BAKED_ALTUM_SAND do
    local ln = BAKED_ALTUM_SAND[li]
    gfx.moveTo(ln[1] + dxOff, ln[2])
    for k = 3, #ln, 2 do gfx.lineTo(ln[k] + dxOff, ln[k + 1]) end
  end
  gfx.glowStroke("#c88a4b", 0.56, 0.22, 0.95, 0.20)

  for i = 1, #BAKED_ALTUM_ITEMS do
    local it = BAKED_ALTUM_ITEMS[i]
    if it.isRoot then
      drawHoloShellFlat(it.outXY, it.cx, it.cy, it.radius, ALTUM_ROOT_MAT, it.farSegs, it.nearSegs, 0.88, dxOff)
    else
      local x0, y0, x1, y1, x2, y2, x3, y3 =
        it.x0 + dxOff, it.y0, it.x1 + dxOff, it.y1, it.x2 + dxOff, it.y2, it.x3 + dxOff, it.y3
      gfx.beginPath()
      gfx.moveTo(x0, y0); gfx.lineTo(x1, y1); gfx.lineTo(x2, y2); gfx.lineTo(x3, y3)
      gfx.closePath()
      gfx.fill("#1c1004", 0.86)
      gfx.beginPath()
      gfx.moveTo(x0, y0); gfx.quadTo(x1, y1, x2, y2); gfx.quadTo(x3, y3, x0, y0)
      gfx.glowStroke("#dba04a", 0.56, 0.68, 0.95, 0.20)
    end
  end
end

local STREAM_MAT = {
  shade = "#070c12", light = "#243948", edge = "#80b8cc", rib = "#4b7488",
  s0 = mixCssStop("#070c12", "#243948", 0xbb / 255.0, 0.96),
  s1 = mixCssStop("#070c12", "#243948", 0x42 / 255.0, 0.90),
  s2 = mixCssStop("#070c12", "#243948", 0x08 / 255.0, 0.88),
}
BAKED_STREAM_BACK, BAKED_STREAM_FRONT = nil, nil

local function ensureBakedStreamStones()
  if bakedStreamStones then return end
  local savedCx = camCx
  camCx = 160.0
  BAKED_STREAM_BACK, BAKED_STREAM_FRONT = {}, {}
  for z = -34, 38, 9 do
    local ln, n = {}, 0
    for x = 8, 312, 14 do
      local sy = 218.0 - clamp(-z, -20.0, 38.0) * 0.12 + sin(x * 0.05 + z * 0.14) * 1.4
      local px, py = projectSpace(x, sy, z)
      ln[n + 1], ln[n + 2] = px, py; n = n + 2
    end
    if z > 8 then BAKED_STREAM_FRONT[#BAKED_STREAM_FRONT + 1] = ln
    else BAKED_STREAM_BACK[#BAKED_STREAM_BACK + 1] = ln end
  end
  local LEVELS = {
    { 0.00, 1.04, 0.00 }, { 0.22, 0.96, 0.12 }, { 0.48, 0.80, 0.35 },
    { 0.72, 0.56, 0.65 }, { 0.90, 0.28, 0.88 }, { 1.00, 0.07, 1.00 }
  }
  local SIDES = 9
  bakedStreamStones = {}
  for idx = 1, #streamStones do
    local stone = streamStones[idx]
    local allPts = {}
    local rings = {}
    local centers = {}
    for li = 1, 6 do
      local t, radF, leanF = LEVELS[li][1], LEVELS[li][2], LEVELS[li][3]
      local wy = stone.baseY - stone.h * t
      local cx = stone.x + stone.lean * leanF
      local cpx, cpy = projectSpace(cx, wy, stone.z)
      centers[li] = { x = cpx, y = cpy, d = stone.z }
      local ring = {}
      for si = 0, SIDES - 1 do
        local ang = stone.rotY + (si / SIDES) * TAU
        local jag = 0.78 + 0.30 * sin(ang * 3.0 + stone.seed * 1.7 + t * 2.5) + 0.14 * cos(ang * 5.0 - stone.seed)
        local px = cx + cos(ang) * stone.w * radF * jag
        local pz = stone.z + sin(ang) * stone.d * radF * jag
        local spx, spy = projectSpace(px, wy, pz)
        local pt = { x = spx, y = spy, d = pz }
        allPts[#allPts + 1] = pt
        ring[si + 1] = pt
      end
      ring[SIDES + 1] = ring[1]
      rings[li] = ring
    end
    local outline = boundary2D(allPts)
    local midCenter = centers[3]
    local ribs = {}
    for ri = 2, 5 do ribSections(rings[ri], centers[ri].d, ribs) end
    sortRibsStable(ribs)
    local radius = 6.0
    for i = 1, #outline do
      local dist = hypot2(outline[i].x - midCenter.x, outline[i].y - midCenter.y)
      if dist > radius then radius = dist end
    end
    local k1 = ((1 + stone.seed) % SIDES) + 1
    local k2 = ((4 + stone.seed) % SIDES) + 1
    local r1 = {
      rings[1][k1].x, rings[1][k1].y, rings[2][k1].x, rings[2][k1].y,
      rings[3][k1].x, rings[3][k1].y, rings[4][k1].x, rings[4][k1].y,
      rings[5][k1].x, rings[5][k1].y, rings[6][k1].x, rings[6][k1].y
    }
    local r2 = {
      rings[2][k2].x, rings[2][k2].y, rings[3][k2].x, rings[3][k2].y,
      rings[4][k2].x, rings[4][k2].y, rings[5][k2].x, rings[5][k2].y
    }
    local outXY = packOutlineFlat(outline)
    local farSegs, nearSegs = packHoloRibsFlat(ribs)
    bakedStreamStones[#bakedStreamStones + 1] = {
      d = midCenter.d, ord = idx,
      outXY = outXY, cx = midCenter.x, cy = midCenter.y, radius = radius,
      farSegs = farSegs, nearSegs = nearSegs, r1 = r1, r2 = r2
    }
  end
  table.sort(bakedStreamStones, function(a, b)
    if a.d ~= b.d then return a.d < b.d end
    return a.ord < b.ord
  end)
  streamStones = {}
  camCx = savedCx
end

local function drawStreamSoilSpace(dxOff)
  ensureBakedStreamStones()
  gfx.beginPath()
  for li = 1, #BAKED_STREAM_BACK do
    local ln = BAKED_STREAM_BACK[li]
    gfx.moveTo(ln[1] + dxOff, ln[2])
    for k = 3, #ln, 2 do gfx.lineTo(ln[k] + dxOff, ln[k + 1]) end
  end
  gfx.glowStroke("#3a7894", 0.58, 0.22, 0.95, 0.20)

  gfx.beginPath()
  for li = 1, #BAKED_STREAM_FRONT do
    local ln = BAKED_STREAM_FRONT[li]
    gfx.moveTo(ln[1] + dxOff, ln[2])
    for k = 3, #ln, 2 do gfx.lineTo(ln[k] + dxOff, ln[k + 1]) end
  end
  gfx.glowStroke("#64b6d8", 0.58, 0.36, 0.95, 0.20)

  for i = 1, #bakedStreamStones do
    local st = bakedStreamStones[i]
    drawHoloShellFlat(st.outXY, st.cx, st.cy, st.radius, STREAM_MAT, st.farSegs, st.nearSegs, 0.90, dxOff)
    local r1, r2 = st.r1, st.r2
    gfx.beginPath()
    gfx.moveTo(r1[1] + dxOff, r1[2])
    for k = 3, 11, 2 do gfx.lineTo(r1[k] + dxOff, r1[k + 1]) end
    gfx.moveTo(r2[1] + dxOff, r2[2])
    for k = 3, 7, 2 do gfx.lineTo(r2[k] + dxOff, r2[k + 1]) end
    gfx.stroke("#b8e6f5", 0.62, 0.48)
  end
end

BAKED_OCEAN_CANYON = nil
local function drawOceanariumSpace(dxOff)
  if not BAKED_OCEAN_CANYON then
    local savedCx = camCx; camCx = 160.0
    local ZS = { -72.0, -52.0, -32.0, -12.0 }
    BAKED_OCEAN_CANYON = {}
    for zi = 1, 4 do
      local z = ZS[zi]
      local ln, n = {}, 0
      for x = -60, 380, 12 do
        local d1 = (x - 36.0) / 56.0
        local d2 = (x - 284.0) / 62.0
        local canyon = 216.0 - 14.0 * exp(-(d1 * d1)) - 18.0 * exp(-(d2 * d2)) + sin(x * 0.04 + z * 0.1) * 2.2
        local px, py = projectSpace(x, canyon, z)
        ln[n + 1], ln[n + 2] = px, py; n = n + 2
      end
      BAKED_OCEAN_CANYON[zi] = ln
    end
    camCx = savedCx
  end

  local SHAFTS = { { 58.0, 98.0, 26.0 }, { 152.0, 198.0, 34.0 }, { 246.0, 286.0, 22.0 } }
  for i = 1, 3 do
    local xTop, xBot, hw = SHAFTS[i][1] + dxOff, SHAFTS[i][2] + dxOff, SHAFTS[i][3]
    gfx.beginPath()
    gfx.moveTo(xTop - hw * 0.45, 6.0)
    gfx.lineTo(xTop + hw * 0.45, 6.0)
    gfx.lineTo(xBot + hw,       178.0)
    gfx.lineTo(xBot - hw,       178.0)
    gfx.closePath()
    gfx.fill("#1d84b5", (i == 2) and 0.055 or 0.040)
  end

  gfx.beginPath()
  for zi = 1, 4 do
    local ln = BAKED_OCEAN_CANYON[zi]
    gfx.moveTo(ln[1] + dxOff, ln[2])
    for k = 3, #ln, 2 do gfx.lineTo(ln[k] + dxOff, ln[k + 1]) end
  end
  gfx.glowStroke("#1f5a78", 0.48, 0.36, 0.95, 0.20)

  gfx.beginPath()
  gfx.moveTo(106.5 + dxOff, 8.0);  gfx.lineTo(106.5 + dxOff, 224.0)
  gfx.moveTo(213.5 + dxOff, 8.0);  gfx.lineTo(213.5 + dxOff, 224.0)
  gfx.stroke("#389cc4", 0.55, 0.14)

  gfx.beginPath()
  gfx.moveTo(0.0 + dxOff, 11.0);  gfx.quadTo(160.0 + dxOff, 3.5, 320.0 + dxOff, 11.0)
  gfx.moveTo(0.0 + dxOff, 224.0); gfx.quadTo(160.0 + dxOff, 228.5, 320.0 + dxOff, 224.0)
  gfx.glowStroke("#2d82a8", 0.85, 0.52, 0.95, 0.20)

  gfx.beginPath()
  gfx.moveTo(12.0 + dxOff, 232.0); gfx.lineTo(308.0 + dxOff, 232.0)
  for rx = 28, 292, 44 do
    gfx.moveTo(rx + dxOff, 232.0); gfx.lineTo(rx + dxOff, 239.0)
  end
  gfx.stroke("#1b4e68", 0.72, 0.42)
end

local function drawBubble(b)
  local px, py = projectSpace(b.x + b.drift * b.age + 1.2 * sin(b.age * 4.0), b.y - b.rise * b.age, b.z)
  local radius = (b.radius + b.age * 0.26) * depthScale(b.z)
  local opacity = 0.86 * min(1.0, (b.life - b.age) / 0.55)
  gfx.beginPath()
  gfx.arcPath(px, py, max(0.2, radius), 0.0, TAU)
  gfx.stroke("#4dbcff", 0.72, opacity)
  aquaPoint(px - radius * 0.43, py - radius * 0.49, 0.4, "#b5ecff", opacity)
end

local function drawOxygenPearl(pearl)
  local floatingAge = max(0.0, pearl.age - pearl.hold)
  local px = pearl.x + pearl.drift * floatingAge + sin(floatingAge * 5.0 + pearl.phase) * 1.1
  local py = pearl.y - pearl.rise * floatingAge
  local sx, sy, _, psc = projectSpace(px, py, pearl.z)
  local grow = (pearl.hold > 0.0) and min(1.0, pearl.age / pearl.hold) or 1.0
  local fade = min(1.0, (pearl.hold + pearl.life - pearl.age) / 0.45)
  local r = (pearl.radius * (0.45 + 0.55 * grow) + floatingAge * 0.14) * psc
  local alpha = 0.92 * max(0.0, fade)
  if alpha <= 0.01 then return end
  aquaPoint(sx, sy, r * 1.85, "#4efac0", alpha * 0.20)
  gfx.beginPath()
  gfx.arcPath(sx, sy, max(0.2, r), 0.0, TAU)
  gfx.stroke("#7effd4", 0.65, alpha)
  aquaPoint(sx - r * 0.35, sy - r * 0.35, max(0.32, r * 0.34), "#e2fff5", alpha)
end

-- ===== Lifecycle Hooks (init / step / render / controls / web config) =====
function init()
  resetScene()
  if gfx.autoClear then gfx.autoClear(false) end
  syncNativeWorld()
  sys.budget(800000)
  collectgarbage("collect")
  collectgarbage("incremental", 112, 250, 12)
end

function on_primary()
  if holo.aquaAct then
    local c = holo.aquaAct("primary")
    if c then pendingCue = c end
    return
  end
  hideHand()
  if fishing.state == FISHING_LANDING then return end
  if toolMode ~= TOOL_ROD or fishing.state == FISHING_IDLE or fishing.state == FISHING_RETRACTING then
    toolMode = TOOL_ROD
    castLine(-1.0, -1.0)
    pendingCue = "cast"
  else
    if reelLine() then pendingCue = "catch" else pendingCue = "reel" end
    toolMode = TOOL_FEED
  end
end

function on_secondary()
  if holo.aquaAct then
    holo.aquaAct("secondary")
    return
  end
  scare(160.0, 120.0)
  for i = 1, #fish do
    local f = fish[i]
    if f.kind == FISH_PUFFER then f.fright = max(f.fright, 1.35) end
    if f.kind == FISH_SHRIMP then f.tailEscape = max(f.tailEscape, 0.42) end
  end
end

function on_knock()
  if holo.aquaAct then
    local c = holo.aquaAct("knock")
    if c then pendingCue = c end
    return
  end
  if fishing.state == FISHING_WAITING or fishing.state == FISHING_BITING then
    if reelLine() then pendingCue = "catch" else pendingCue = "reel" end
    toolMode = TOOL_FEED
    return
  end
  toolMode = TOOL_FEED
  feed(-1.0, 26.0, 6)
  pendingCue = "feed"
end

function on_tilt(dir)
  if holo.aquaBusy then
    if holo.aquaBusy() then return end
  elseif toolMode == TOOL_ROD or fishing.state ~= FISHING_IDLE then
    return
  end
  if dir == -1 then
    switchTank((tankMode + TANK_COUNT - 1) % TANK_COUNT, -1)
    pendingCue = "aqua_tank"
  elseif dir == 1 then
    switchTank((tankMode + 1) % TANK_COUNT, 1)
    pendingCue = "aqua_tank"
  end
end

function on_command(cmd, arg)
  if not cmd then return end
  local a = arg or ""
  if cmd == "tilt_left" then
    on_tilt(-1)
  elseif cmd == "tilt_right" then
    on_tilt(1)
  elseif cmd == "switch_tank" or cmd == "tank" then
    local ti = tonumber(a)
    if ti and ti >= 0 and ti < TANK_COUNT then
      switchTank(floor(ti), (ti >= tankMode) and 1 or -1)
    else
      switchTank((tankMode + 1) % TANK_COUNT, 1)
    end
  elseif cmd == "feed" then
    local fx = (a ~= "") and tonumber(a) or -1.0
    if holo.aquaAct then pendingCue = holo.aquaAct("feed", fx or -1.0) or "feed"; return end
    feed(fx or -1.0, 26.0, 6)
    pendingCue = "feed"
  elseif cmd == "scare" or cmd == "tool" then
    on_secondary()
    if cmd == "scare" then pendingCue = "knock" end
  elseif cmd == "cast" then
    local cx = (a ~= "") and tonumber(a) or -1.0
    if holo.aquaAct then pendingCue = holo.aquaAct("cast", cx or -1.0) or "cast"; return end
    toolMode = TOOL_ROD
    castLine(cx or -1.0, -1.0)
    pendingCue = "cast"
  elseif cmd == "reel" then
    if holo.aquaAct then pendingCue = holo.aquaAct("reel") or "reel"; return end
    if reelLine() then pendingCue = "catch" else pendingCue = "reel" end
    toolMode = TOOL_FEED
  elseif cmd == "release" then
    if holo.aquaAct then holo.aquaAct("release"); return end
    releaseHand()
  end
end

function on_config_get()
  if holo.aquaPull then holo.aquaPull(fish, plants) end
  local parts = {
    string.format('{"ok":true,"tankMode":%d,"tankCount":%d,"maxTotalFish":%d,"maxTotalPlants":%d,',
      tankMode, TANK_COUNT, CAPACITY, MAX_MARINE_PLANTS),
    '"tankNames":["深海珊瑚缸","水下森林草缸","南美埃及神仙缸","青龙石溪流缸","海洋馆巨幕缸"],"fishSpecies":['
  }
  for k = 0, FISH_KIND_COUNT - 1 do
    if k > 0 then parts[#parts + 1] = "," end
    local sp = SPECIES_TABLE[k]
    parts[#parts + 1] = string.format('{"id":"%s","name":"%s","max":%d}', sp.id, sp.name, sp.max)
  end
  parts[#parts + 1] = '],"plantSpecies":['
  for p = 0, PLANT_KIND_COUNT - 1 do
    if p > 0 then parts[#parts + 1] = "," end
    local ps = PLANT_SPECIES[p]
    parts[#parts + 1] = string.format('{"id":"%s","name":"%s","max":%d}', ps.id, ps.name, ps.max)
  end
  parts[#parts + 1] = '],"tanks":['
  for t = 0, TANK_COUNT - 1 do
    if t > 0 then parts[#parts + 1] = "," end
    local fc = {}
    for k = 0, FISH_KIND_COUNT - 1 do fc[k] = 0 end
    local src = (t == tankMode) and fish or (tankSlots[t] and tankSlots[t].fish or {})
    for i = 1, #src do
      local fk = src[i].kind
      if fk >= 0 and fk < FISH_KIND_COUNT then fc[fk] = fc[fk] + 1 end
    end
    local fArr = {}
    for k = 0, FISH_KIND_COUNT - 1 do fArr[k + 1] = tostring(fc[k]) end
    parts[#parts + 1] = string.format('{"mode":%d,"fish":[%s]}', t, table.concat(fArr, ","))
  end
  local pc = {}
  for p = 0, PLANT_KIND_COUNT - 1 do pc[p] = 0 end
  local pSrc = (tankMode == 0) and plants or (tankSlots[0] and tankSlots[0].plants or {})
  for i = 1, #pSrc do
    local pk = pSrc[i].kind
    if pk >= 0 and pk < PLANT_KIND_COUNT then pc[pk] = pc[pk] + 1 end
  end
  local pArr = {}
  for p = 0, PLANT_KIND_COUNT - 1 do pArr[p + 1] = tostring(pc[p]) end
  parts[#parts + 1] = string.format('],"marinePlants":[%s]}', table.concat(pArr, ","))
  return table.concat(parts)
end

function on_config_set(action, payload)
  local act = action or "set"
  local pay = payload or ""
  if act == "reset" then
    resetScene()
    syncNativeWorld()
    return true
  end
  if holo.aquaPull then holo.aquaPull(fish, plants) end
  local tStr = string.match(pay, "tank=(%d+)")
  local targetT = tStr and tonumber(tStr) or tankMode
  if targetT and targetT >= 0 and targetT < TANK_COUNT and targetT ~= tankMode then
    switchTank(floor(targetT), (targetT >= tankMode) and 1 or -1)
  end
  local fStr = string.match(pay, "fish=([%d,]+)")
  if fStr then
    local counts, k = {}, 0
    for num in string.gmatch(fStr, "(%d+)") do
      if k < FISH_KIND_COUNT then
        counts[k] = min(tonumber(num) or 0, SPECIES_TABLE[k].max)
        k = k + 1
      end
    end
    fish = {}
    for fk = 0, FISH_KIND_COUNT - 1 do
      local cnt = counts[fk] or 0
      for ci = 1, cnt do
        if #fish >= CAPACITY then break end
        local hd = (ci % 2 == 1) and 1.0 or -1.0
        local fx = between(28.0, WIDTH - 28.0)
        local fy = (fk == FISH_CRAB) and FLOOR_Y
          or ((fk == FISH_SHRIMP) and (FLOOR_Y - 7.0)
          or clamp(SPECIES_TABLE[fk].y + between(-22.0, 22.0), 36.0, 182.0))
        if addFish(fk, fx, fy, hd) then
          if tankMode == 1 and fk == FISH_SHRIMP then fish[#fish].isCherryShrimp = true end
        end
      end
    end
  end
  local pStr = string.match(pay, "plants=([%d,]+)")
  if pStr then
    local pCounts, pk = {}, 0
    for num in string.gmatch(pStr, "(%d+)") do
      if pk < PLANT_KIND_COUNT then
        pCounts[pk] = min(tonumber(num) or 0, PLANT_SPECIES[pk].max)
        pk = pk + 1
      end
    end
    local newPlants = {}
    for pKind = 0, PLANT_KIND_COUNT - 1 do
      local cnt = pCounts[pKind] or 0
      for ci = 1, cnt do
        if #newPlants >= MAX_MARINE_PLANTS then break end
        local idx = #newPlants + 1
        local px = clamp(32.0 + (idx - 0.5) * (256.0 / max(1, MAX_MARINE_PLANTS)) + between(-14.0, 14.0), 22.0, WIDTH - 22.0)
        local py = between(222.0, 228.0)
        newPlants[idx] = plantCreate(pKind, randSeedFromRand01(), px, py, between(0.38, 0.62))
      end
    end
    if tankMode == 0 then plants = newPlants
    elseif tankSlots[0] then tankSlots[0].plants = newPlants end
  end
  syncNativeWorld()
  return true
end

function step(dt, inp)
  local d = clamp((inp and inp.dt) or dt, 0.001, 0.1)
  local cue = pendingCue
  pendingCue = nil

  if tankBadgeTimer > 0.0 then tankBadgeTimer = max(0.0, tankBadgeTimer - d) end
  if abs(tankSlide) > 0.2 then
    tankSlide = tankSlide * exp(-d * 18.0)
  else
    tankSlide = 0.0
  end

  local rollDeg  = (inp and inp.roll)  or 0.0
  local pitchDeg = (inp and inp.pitch) or 0.0
  local energy   = (inp and inp.energy) or 0.0

  if holo.aquaStep then
    local nativeCue = holo.aquaStep(d, rollDeg, pitchDeg, energy)
    return nativeCue or cue
  end
  local cueRef = { cue }

  if toolMode == TOOL_FEED then
    cursorX, cursorY = WIDTH * 0.5, 26.0
  elseif toolMode == TOOL_ROD and fishing.state ~= FISHING_IDLE then
    local subRoll = clamp(rollDeg, -14.0, 14.0)
    local targetCursorX = clamp(fishing.baseRodX + subRoll * 4.5, 28.0, WIDTH - 28.0)
    cursorX = ease(cursorX, targetCursorX, 9.0, d)
    steerLine(cursorX)
  else
    local subRoll = clamp(rollDeg, -14.0, 14.0)
    local targetCursorX = clamp(160.0 + subRoll * 6.5, 24.0, 296.0)
    local targetCursorY = clamp(120.0 + pitchDeg * 2.6, 30.0, 208.0)
    cursorX = ease(cursorX, targetCursorX, 9.0, d)
    cursorY = ease(cursorY, targetCursorY, 9.0, d)
    if toolMode == TOOL_HAND then moveHand(cursorX, cursorY) end
  end

  castForce = max(castForce * exp(-d * 2.5), energy)

  -- Fixed 1/60s simulation accumulator (1:1 C++ AquariumScene physics parity)
  local FIXED_DT = 1.0 / 60.0
  stepAccum = (stepAccum or 0.0) + d
  local subSteps = 0
  while stepAccum >= FIXED_DT and subSteps < 3 do
    stepSub(FIXED_DT, cueRef)
    stepAccum = stepAccum - FIXED_DT
    subSteps = subSteps + 1
  end
  if subSteps == 0 and stepAccum > 0.002 then
    stepSub(stepAccum, cueRef)
    stepAccum = 0.0
  elseif stepAccum > FIXED_DT * 2.0 then
    stepAccum = 0.0
  end
  GC_TICK = (GC_TICK or 0) + 1
  if GC_TICK >= 4 then
    GC_TICK = 0
    collectgarbage("step", 8)
  end
  return cueRef[1]
end

Q_D, Q_KIND, Q_IDX = {}, {}, {}

local function blitOrBakeTankBg(inp, slideDx)
  local isMir = (inp and inp.mirror) and 1 or 0
  local bgKey = tankMode * 2 + isMir
  local hasCacheApi = (gfx.bgCache ~= nil)
  if hasCacheApi and gfx.bgCache(bgKey, slideDx) then
    return
  end
  if hasCacheApi then
    -- Bake unshifted full-screen static background in mirror orientation, then save & shift if sliding!
    gfx.clear()
    gfx.save()
    if isMir == 1 then
      gfx.translate(0.0, HEIGHT)
      gfx.scale(1.0, -1.0)
    end
    local savedCx = camCx; camCx = 160.0
    if tankMode == 4 then drawOceanariumSpace(0.0)
    elseif tankMode == 3 then drawStreamSoilSpace(0.0)
    elseif tankMode == 2 then drawAltumSoilSpace(0.0)
    elseif tankMode == 1 then drawPlantedSoilSpace(0.0)
    else drawTankSpace(0.0) end
    camCx = savedCx
    gfx.restore()
    gfx.bgSave(bgKey)
    if slideDx ~= 0 then gfx.bgCache(bgKey, slideDx) end
    return
  end
  gfx.save()
  if isMir == 1 then
    gfx.translate(0.0, HEIGHT)
    gfx.scale(1.0, -1.0)
  end
  if tankMode == 4 then drawOceanariumSpace(slideDx)
  elseif tankMode == 3 then drawStreamSoilSpace(slideDx)
  elseif tankMode == 2 then drawAltumSoilSpace(slideDx)
  elseif tankMode == 1 then drawPlantedSoilSpace(slideDx)
  else drawTankSpace(slideDx) end
  gfx.restore()
end

-- Depth queue item Kinds: 1=fish, 2=bubble, 3=plantsAndReef, 4=scapeStem, 5=allScapeCarpet, 6=pearl
function render(inp)
  local slideDx = (abs(tankSlide) > 0.25) and floor(tankSlide + (tankSlide >= 0 and 0.5 or -0.5)) or 0.0
  blitOrBakeTankBg(inp, slideDx)

  gfx.save()
  if inp and inp.mirror then
    gfx.translate(0.0, HEIGHT)
    gfx.scale(1.0, -1.0)
  end

  camCx = 160.0 + ((abs(tankSlide) > 0.25) and tankSlide or 0.0)
  if holo.aquaRender then
    holo.aquaRender(camCx, (inp and inp.mirror) and true or false)
    gfx.restore()
    return
  end

  local qd, qk, qi = Q_D, Q_KIND, Q_IDX
  local qn = 0
  local function qPush(dVal, kind, idx)
    qn = qn + 1
    qd[qn], qk[qn], qi[qn] = dVal, kind, idx
  end

  local isMir = (inp and inp.mirror) and true or false
  holo.aquaShadows(fish, tankMode, camCx)
  if tankMode == 4 then
    for i = 1, #fish do
      local f = fish[i]
      local cullMargin = (f.kind == FISH_WHALE) and 186.0
        or (isSharkKind(f.kind) and 136.0 or ((f.kind == FISH_TUNA) and 88.0 or 104.0))
      if f.x >= -cullMargin and f.x <= WIDTH + cullMargin then
        qPush(f.hasManta and f.manta.z or f.z, 1, i)
      end
    end
    holo.aquaMotes(motes, simTime, "#7ce4ff", isMir, camCx)
    for i = 1, #bubbles do qPush(bubbles[i].z, 2, i) end
  elseif tankMode == 3 then
    for i = 1, #fish do qPush(fish[i].z, 1, i) end
    holo.aquaMotes(motes, simTime, "#9ee6ff", isMir, camCx)
    for i = 1, #bubbles do qPush(bubbles[i].z, 2, i) end
  elseif tankMode == 2 then
    for i = 1, #fish do qPush(fish[i].z, 1, i) end
    holo.aquaMotes(motes, simTime, "#e8b862", isMir, camCx)
    for i = 1, #bubbles do qPush(bubbles[i].z, 2, i) end
  elseif tankMode == 1 then
    for i = 1, #scapeStems do qPush(scapeStems[i].z, 4, i) end
    for i = 1, #scapeCarpet do qPush(scapeCarpet[i].z, 5, i) end
    for i = 1, #fish do qPush(fish[i].z, 1, i) end
    holo.aquaMotes(motes, simTime, "#7ef58c", isMir, camCx)
    for i = 1, #bubbles do qPush(bubbles[i].z, 2, i) end
    for i = 1, #pearls do qPush(pearls[i].z, 6, i) end
  else
    for i = 1, #fish do
      local f = fish[i]
      qPush(f.hasManta and f.manta.z or f.z, 1, i)
    end
    holo.aquaMotes(motes, simTime, "#84c5cc", isMir, camCx)
    for i = 1, #bubbles do qPush(bubbles[i].z, 2, i) end
    qPush(0.0, 3, 0)
  end

  -- Zero-alloc stable in-place insertion sort on flat depth arrays
  for i = 2, qn do
    local cd, ck, ci = qd[i], qk[i], qi[i]
    local j = i - 1
    while j >= 1 and qd[j] > cd do
      qd[j + 1], qk[j + 1], qi[j + 1] = qd[j], qk[j], qi[j]
      j = j - 1
    end
    qd[j + 1], qk[j + 1], qi[j + 1] = cd, ck, ci
  end

  for i = 1, qn do
    local k = qk[i]
    if k == 1 then
      drawAnimal(fish[qi[i]])
    elseif k == 2 then
      drawBubble(bubbles[qi[i]])
    elseif k == 3 then
      drawPlantsAndReef()
    elseif k == 4 then
      holo.scapeStem3d(scapeStems[qi[i]], simTime, camCx)
    elseif k == 5 then
      holo.scapeCarpet3d(scapeCarpet[qi[i]], simTime, camCx)
    elseif k == 6 then
      drawOxygenPearl(pearls[qi[i]])
    end
  end

  for i = 1, #food do
    local grain = food[i]
    local fade = (grain.landedAge > 8.0) and clamp((10.0 - grain.landedAge) * 0.5, 0.0, 1.0) or 1.0
    local alpha = (0.67 + 0.22 * sin(simTime * 7.0 + grain.phase)) * fade
    if alpha > 0.01 then
      aquaPoint(grain.x, grain.y, 2.2, "#ff9264", 0.20 * alpha)
      aquaPoint(grain.x, grain.y, 1.1, "#ffca77", alpha)
    end
  end

  local ripCol = (tankMode == 1) and "#7affc6" or "#94e6df"
  for i = 1, #ripples do
    local rip = ripples[i]
    local prog = rip.age / 0.88
    gfx.beginPath()
    gfx.ellipsePath(rip.x, rip.y, max(0.2, 2.0 + prog * rip.radius), max(0.2, 2.0 + prog * rip.radius * 0.73), 0.0, 0.0, TAU)
    gfx.glowStroke(ripCol, 0.58, (1.0 - prog) * 0.58, 0.95, 0.20)
  end

  if fishing.state ~= FISHING_IDLE then
    local biting  = (fishing.state == FISHING_BITING)
    local landing = (fishing.state == FISHING_LANDING)
    local retract = (fishing.state == FISHING_RETRACTING)
    local bob = biting and (sin(simTime * 20.0) * 4.2) or ((landing or retract) and 0.0 or (sin(simTime * 3.0) * 1.2))
    local rodX = fishing.rodX
    local rodTipY = landing and 0.0 or 2.0
    local lureX = fishing.lureX
    local lureY = fishing.lureY + bob
    local bobberX = (landing or retract) and mix(rodX, lureX, 0.35) or (rodX + (lureX - rodX) * 0.25)
    local bobberY = (landing or retract) and min(22.0, lureY - 10.0) or (22.0 + (biting and (5.5 + bob * 0.7) or (bob * 0.4)))
    local lineColor = landing and "#8ffcff" or "#b9ece8"
    local lureColor = (biting or landing) and "#ff819f" or (fishing.baitColor or "#ffca77")

    if lureY > -18.0 then
      gfx.beginPath()
      gfx.moveTo(rodX, rodTipY)
      if landing or retract or bobberY < 4.0 then
        gfx.lineTo(lureX, max(-16.0, lureY))
      else
        gfx.lineTo(bobberX, bobberY)
        gfx.quadTo((bobberX + lureX) * 0.5 + (biting and 0.0 or (sin(simTime * 2.1) * 4.0)),
                   (bobberY + lureY) * 0.5, lureX, lureY)
      end
      gfx.glowStroke(lineColor, landing and 1.05 or 0.85, landing and 0.92 or 0.78, 0.95, 0.20)
    end
    aquaPoint(rodX, 3.0, 1.5, "#85e0c9", 0.85)
    if bobberY > -4.0 then aquaPoint(bobberX, bobberY, 2.5, "#ff819f", 0.92) end
    if lureY > -12.0 then
      gfx.beginPath()
      gfx.arcPath(lureX + 2.0, lureY + 2.0, 3.0, PI * 0.2, PI * 1.25)
      gfx.glowStroke(lureColor, 1.15, 0.95, 0.95, 0.20)
      aquaPoint(lureX, lureY, (biting or landing) and 2.8 or 2.0, lureColor, 0.95)
    end
    if biting then
      local ring = 5.0 + ((simTime * 18.0) % 11.0)
      gfx.beginPath()
      gfx.arcPath(lureX, lureY, ring, 0.0, TAU)
      gfx.glowStroke("#ff819f", 0.85, 0.78, 0.95, 0.20)
    elseif landing and fishing.breachedSurface and lureY > -22.0 then
      local sp = clamp((22.0 - lureY) / 40.0, 0.0, 1.0)
      local spreadX = 6.0 + sp * 15.0
      local liftY = 4.0 + sin(sp * PI) * 11.0
      gfx.beginPath()
      gfx.moveTo(lureX - 3.0, 22.0)
      gfx.quadTo(lureX - spreadX * 0.6, 22.0 - liftY, lureX - spreadX, 23.0)
      gfx.moveTo(lureX + 3.0, 22.0)
      gfx.quadTo(lureX + spreadX * 0.6, 22.0 - liftY, lureX + spreadX, 23.0)
      gfx.glowStroke("#9ef9ff", 0.9, (1.0 - sp) * 0.82, 0.95, 0.20)
    end
  end

  if hand.active then
    local handColor = (hand.caughtFishId ~= 0) and "#ffca77" or (hand.grabbing and "#ff9e76" or "#6ef7ff")
    local spread = hand.grabbing and 0.55 or 1.0
    local FINGERS = { {-7.0,-5.0}, {-2.5,-8.0}, {2.5,-8.0}, {7.0,-5.0}, {-10.0,1.0} }
    gfx.beginPath()
    gfx.ellipsePath(hand.x, hand.y + 3.0, 6.5 * spread + 2.0, 5.5, 0.0, 0.0, TAU)
    gfx.moveTo(hand.x - 4.0, hand.y + 8.0); gfx.lineTo(hand.x - 4.0, hand.y + 15.0)
    gfx.moveTo(hand.x + 4.0, hand.y + 8.0); gfx.lineTo(hand.x + 4.0, hand.y + 15.0)
    for i = 1, 5 do
      local fx, fy = FINGERS[i][1], FINGERS[i][2]
      gfx.moveTo(hand.x + fx * 0.45 * spread, hand.y)
      gfx.lineTo(hand.x + fx * spread, hand.y + fy * (hand.grabbing and 0.75 or 1.0))
    end
    gfx.glowStroke(handColor, 1.2, 0.92, 0.95, 0.20)
  end

  gfx.restore()
end
