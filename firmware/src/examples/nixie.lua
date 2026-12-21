-- @id: nixie
-- @name: 辉光管时钟
-- @short: 时钟
-- @ver: 1.0.6
-- @ptip: 滚轮洗牌 / 番茄启停
-- @stip: 时钟 / 番茄钟
-- @ktip: 辉光管滚轮洗牌
--
-- 赛博鱼缸 · 辉光管时钟 (Nixie Clock · 冰蓝天气版 v1.0.6)
-- 1:1 无损 Lua 5.4 移植版（仅保留时钟与番茄钟双模式）

local PANEL_W = 41.0
local PANEL_H = 78.0
local ROLL_MS = 800.0
local FADE_MS = 40.0
local MINUTE_MS = 60000.0
local PI = 3.141592653589793
local TAU = 6.283185307179586

local MODE_CLOCK = 0
local MODE_POMO = 1

local POMO_IDLE = 0
local POMO_RUNNING = 1
local POMO_PAUSED = 2
local POMO_FINISHED = 3

local THEMES = {
  [0] = {
    id = "cyan", name = "冰蓝",
    plasma = "#00a5ff", hot = "#65eaff", core = "#e1fdff",
    bleed0 = "#00a5ff2e", bleed1 = "#00a5ff14", bleed2 = "#00a5ff00",
    mesh0  = "#65eaff80", mesh1  = "#65eaff6b", mesh2  = "#65eaff2c",
    halo1  = "#00a5ffaf", barBg  = "#00a5ff29"
  },
  [1] = {
    id = "amber", name = "琥珀橙",
    plasma = "#ff641a", hot = "#ffab51", core = "#fff1cc",
    bleed0 = "#ff641a2e", bleed1 = "#ff641a14", bleed2 = "#ff641a00",
    mesh0  = "#ffab5180", mesh1  = "#ffab516b", mesh2  = "#ffab512c",
    halo1  = "#ff641aaf", barBg  = "#ff641a29"
  },
  [2] = {
    id = "emerald", name = "翡翠绿",
    plasma = "#00cd76", hot = "#66ffb1", core = "#e4ffed",
    bleed0 = "#00cd762e", bleed1 = "#00cd7614", bleed2 = "#00cd7600",
    mesh0  = "#66ffb180", mesh1  = "#66ffb16b", mesh2  = "#66ffb12c",
    halo1  = "#00cd76af", barBg  = "#00cd7629"
  },
  [3] = {
    id = "crimson", name = "绯红",
    plasma = "#f51b48", hot = "#ff6682", core = "#ffe3e9",
    bleed0 = "#f51b482e", bleed1 = "#f51b4814", bleed2 = "#f51b4800",
    mesh0  = "#ff668280", mesh1  = "#ff66826b", mesh2  = "#ff66822c",
    halo1  = "#f51b48af", barBg  = "#f51b4829"
  }
}

local MONTHS = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" }
local DAYS   = { [0] = "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" }

local meshChains = {}
local granularSegs = {}

local timeMs = 0.0
local timeInitialized = false
local lastHourIndex = -1

local mode = MODE_CLOCK
local themeIdx = 0
local preset = 25
local pomoStatus = POMO_IDLE
local remainingMs = 25.0 * MINUTE_MS
local hasDeadline = false
local deadlineMs = 0.0

local digits = { 0, 0, 0, 0, 0, 0 }
local previous = { 0, 0, 0, 0, 0, 0 }
local changedAtMs = { -1e12, -1e12, -1e12, -1e12, -1e12, -1e12 }

local rollAtMs = -1e12
local highlightAtMs = -1e12
local finishedAtMs = -1e12
local pendingPomoCue = false

local weather = { cond = "sunny", tempC = 22, humidity = 58, manual = false }
local lastHour, lastMinute, lastSecond = 22, 30, 0

local function clamp(v, lo, hi)
  if v < lo then return lo end
  if v > hi then return hi end
  return v
end

-- 1:1 复刻 NixieScene::buildHoneycombMesh 贪心连通链（严格 < Canvas2D::MAX_SUBS=192）
local function buildHoneycombMesh()
  local segs = {}
  local meshRadius = 2.75
  local stepY = math.sqrt(3.0) * meshRadius
  local limX = PANEL_W * 0.5 + 1.1
  local limY = PANEL_H * 0.5 + 1.1

  local function addSeg(ax, ay, bx, by)
    if math.max(ax, bx) < -limX or math.min(ax, bx) > limX then return end
    if math.max(ay, by) < -limY or math.min(ay, by) > limY then return end
    if #segs < 640 then
      segs[#segs + 1] = { ax, ay, bx, by, false }
    end
  end

  for column = -5, 5 do
    -- C++ `column % 2` 对负数返回 -1（-5 % 2 == -1），而 Lua `%` 返回 +1，这里严格对齐 C++ 余数语义
    local colRem = (column < 0) and -((-column) % 2) or (column % 2)
    for row = -9, 9 do
      local x = column * meshRadius * 1.5
      local y = (row + colRem * 0.5) * stepY
      local x0, y0 = x - meshRadius * 0.5, y - stepY * 0.5
      local x1, y1 = x + meshRadius * 0.5, y - stepY * 0.5
      local x2, y2 = x + meshRadius,       y
      local x3, y3 = x + meshRadius * 0.5, y + stepY * 0.5
      addSeg(x0, y0, x1, y1)
      addSeg(x1, y1, x2, y2)
      addSeg(x2, y2, x3, y3)
    end
  end

  local function ptKey(px, py)
    return math.floor(px * 200.0 + 0.5) * 100000 + math.floor(py * 200.0 + 0.5)
  end

  local buckets = {}
  local segCount = #segs
  for j = 1, segCount do
    local sj = segs[j]
    local k0 = ptKey(sj[1], sj[2])
    local k1 = ptKey(sj[3], sj[4])
    sj[6], sj[7] = k0, k1
    local b0 = buckets[k0]
    if not b0 then b0 = {}; buckets[k0] = b0 end
    b0[#b0 + 1] = j
    local b1 = buckets[k1]
    if not b1 then b1 = {}; buckets[k1] = b1 end
    b1[#b1 + 1] = j
  end

  meshChains = {}
  for i = 1, segCount do
    local si = segs[i]
    if not si[5] then
      si[5] = true
      local chain = { { si[1], si[2], si[6] }, { si[3], si[4], si[7] } }

      local grew = true
      while grew and #chain < 95 do
        grew = false
        local tk = chain[#chain][3]
        local b = buckets[tk]
        if b then
          for bi = 1, #b do
            local j = b[bi]
            if j > i then
              local sj = segs[j]
              if not sj[5] then
                sj[5] = true
                if sj[6] == tk then
                  chain[#chain + 1] = { sj[3], sj[4], sj[7] }
                else
                  chain[#chain + 1] = { sj[1], sj[2], sj[6] }
                end
                grew = true
                break
              end
            end
          end
        end
      end

      grew = true
      while grew and #chain < 95 do
        grew = false
        local hk = chain[1][3]
        local b = buckets[hk]
        if b then
          for bi = 1, #b do
            local j = b[bi]
            if j > i then
              local sj = segs[j]
              if not sj[5] then
                sj[5] = true
                if sj[7] == hk then
                  table.insert(chain, 1, { sj[1], sj[2], sj[6] })
                else
                  table.insert(chain, 1, { sj[3], sj[4], sj[7] })
                end
                grew = true
                break
              end
            end
          end
        end
      end

      if #meshChains < 216 then
        local flat = {}
        for k = 1, #chain do
          flat[#flat + 1] = chain[k][1]
          flat[#flat + 1] = chain[k][2]
        end
        meshChains[#meshChains + 1] = flat
      end
    end
  end
end

-- 1:1 阴极丝矢量字形 (0..9)
local function emitWireOps(d, moveFn, lineFn, quadFn, bezierFn, closeFn)
  if d == 0 then
    moveFn(0.0, -25.0)
    bezierFn(16.0, -25.0, 17.0, 25.0, 0.0, 25.0)
    bezierFn(-17.0, 25.0, -16.0, -25.0, 0.0, -25.0)
    closeFn()
  elseif d == 1 then
    moveFn(-5.0, -18.0)
    quadFn(-1.0, -20.0, 2.0, -25.0)
    lineFn(2.0, 25.0)
  elseif d == 2 then
    moveFn(-11.0, -17.0)
    bezierFn(-7.0, -30.0, 13.0, -28.0, 12.0, -14.0)
    bezierFn(12.0, -2.0, -12.0, 3.0, -12.0, 21.0)
    quadFn(-12.0, 25.0, -6.0, 25.0)
    lineFn(12.0, 25.0)
  elseif d == 3 then
    moveFn(-10.0, -21.0)
    bezierFn(2.0, -31.0, 20.0, -20.0, 8.0, -7.0)
    quadFn(5.0, -3.0, -2.0, -2.0)
    bezierFn(17.0, -3.0, 17.0, 22.0, 2.0, 25.0)
    quadFn(-6.0, 27.0, -12.0, 20.0)
  elseif d == 4 then
    moveFn(7.0, 25.0)
    lineFn(7.0, -24.0)
    quadFn(7.0, -26.0, 5.0, -24.0)
    lineFn(-13.0, 9.0)
    quadFn(-14.0, 11.0, -11.0, 11.0)
    lineFn(13.0, 11.0)
  elseif d == 5 then
    moveFn(11.0, -25.0)
    lineFn(-8.0, -25.0)
    lineFn(-11.0, -4.0)
    bezierFn(-1.0, -13.0, 13.0, -8.0, 12.0, 8.0)
    bezierFn(11.0, 24.0, -3.0, 31.0, -12.0, 20.0)
  elseif d == 6 then
    moveFn(6.0, -25.0)
    bezierFn(0.0, -17.0, -12.0, -4.0, -12.0, 9.0)
    bezierFn(-12.0, 30.0, 12.0, 30.0, 12.0, 11.0)
    bezierFn(12.0, -7.0, -10.0, -6.0, -12.0, 9.0)
  elseif d == 7 then
    moveFn(-12.0, -24.0)
    lineFn(12.0, -24.0)
    quadFn(14.0, -24.0, 12.0, -21.0)
    quadFn(-2.0, 0.0, -5.0, 25.0)
  elseif d == 8 then
    moveFn(0.0, -2.0)
    bezierFn(-17.0, -9.0, -12.0, -25.0, 0.0, -25.0)
    bezierFn(12.0, -25.0, 17.0, -10.0, 0.0, -2.0)
    bezierFn(-20.0, 8.0, -14.0, 25.0, 0.0, 25.0)
    bezierFn(14.0, 25.0, 20.0, 8.0, 0.0, -2.0)
    closeFn()
  else
    moveFn(-6.0, 25.0)
    bezierFn(0.0, 17.0, 12.0, 4.0, 12.0, -9.0)
    bezierFn(12.0, -30.0, -12.0, -30.0, -12.0, -11.0)
    bezierFn(-12.0, 7.0, 10.0, 6.0, 12.0, -9.0)
  end
end

local function traceWire(d)
  emitWireOps(d, gfx.moveTo, gfx.lineTo, gfx.quadTo, gfx.bezierTo, gfx.closePath)
end

-- 1:1 预计算阴极丝颗粒放电切片 (0.65 on, 4.20 off)，与 Canvas2D 离散细分完全同构
local function buildGranularCathodeSlices()
  granularSegs = {}
  for d = 0, 9 do
    local pts = {}
    local closed = false
    local cx, cy = 0.0, 0.0

    local function addPt(px, py)
      local n = #pts
      if n >= 2 then
        if math.abs(pts[n - 1] - px) < 0.05 and math.abs(pts[n] - py) < 0.05 then
          return
        end
      end
      if n < 320 then
        pts[n + 1] = px
        pts[n + 2] = py
      end
    end

    local function mTo(x, y)
      cx, cy = x, y
      pts = { x, y }
    end
    local function lTo(x, y)
      cx, cy = x, y
      addPt(x, y)
    end
    local function qTo(qx, qy, x, y)
      local x0, y0 = cx, cy
      local approx = math.sqrt((qx - x0)^2 + (qy - y0)^2) + math.sqrt((x - qx)^2 + (y - qy)^2)
      local segs = clamp(math.floor(approx * 0.22) + 4, 5, 16)
      for i = 1, segs do
        local t = i / segs
        local u = 1.0 - t
        lTo(u * u * x0 + 2.0 * u * t * qx + t * t * x,
            u * u * y0 + 2.0 * u * t * qy + t * t * y)
      end
    end
    local function bTo(c1x, c1y, c2x, c2y, x, y)
      local x0, y0 = cx, cy
      local approx = math.sqrt((c1x - x0)^2 + (c1y - y0)^2)
                   + math.sqrt((c2x - c1x)^2 + (c2y - c1y)^2)
                   + math.sqrt((x - c2x)^2 + (y - c2y)^2)
      local segs = clamp(math.floor(approx * 0.20) + 6, 7, 22)
      for i = 1, segs do
        local t = i / segs
        local u = 1.0 - t
        local b0, b1, b2, b3 = u*u*u, 3.0*u*u*t, 3.0*u*t*t, t*t*t
        lTo(b0 * x0 + b1 * c1x + b2 * c2x + b3 * x,
            b0 * y0 + b1 * c1y + b2 * c2y + b3 * y)
      end
    end
    local function cPath()
      closed = true
    end

    emitWireOps(d, mTo, lTo, qTo, bTo, cPath)

    local nPts = math.floor(#pts / 2)
    local out = {}
    local dOn = 0.65
    local dOff = 4.20
    local dCycle = dOn + dOff
    local segCount = closed and nPts or (nPts - 1)
    local distAcc = 0.0

    for i = 0, segCount - 1 do
      local ax, ay = pts[i * 2 + 1], pts[i * 2 + 2]
      local j = (i + 1) % nPts
      local bx, by = pts[j * 2 + 1], pts[j * 2 + 2]
      local dx, dy = bx - ax, by - ay
      local segLen = math.sqrt(dx * dx + dy * dy)
      if segLen >= 0.05 then
        local pos = 0.0
        while pos < segLen - 1e-4 do
          local ph = (distAcc + pos) % dCycle
          if ph < dOn - 1e-4 then
            local rem = math.min(dOn - ph, segLen - pos)
            if rem < 1e-4 then
              pos = pos + 1e-3
            else
              local t0 = pos / segLen
              local t1 = (pos + rem) / segLen
              out[#out + 1] = ax + dx * t0
              out[#out + 1] = ay + dy * t0
              out[#out + 1] = ax + dx * t1
              out[#out + 1] = ay + dy * t1
              pos = pos + rem
            end
          else
            pos = pos + math.max(1e-3, dCycle - ph)
          end
        end
        distAcc = distAcc + segLen
      end
    end
    granularSegs[d] = out
  end
end

local function isRolling()
  return (timeMs - rollAtMs) < ROLL_MS
end

local function formatPomo(remMs)
  local seconds = math.ceil(math.max(0.0, remMs) / 1000.0)
  local mm = math.min(99, math.floor(seconds / 60))
  local ss = seconds % 60
  return string.format("%02d:%02d", mm, ss)
end

local function computeTargetDigits()
  local s
  if mode == MODE_POMO then
    local seconds = math.ceil(math.max(0.0, remainingMs) / 1000.0)
    local mm = clamp(math.floor(seconds / 60), 0, 99)
    local ss = clamp(seconds % 60, 0, 59)
    s = string.format("00%02d%02d", mm, ss)
  else
    local hh = clamp(lastHour, 0, 23)
    local mm = clamp(lastMinute, 0, 59)
    local ss = clamp(lastSecond, 0, 59)
    s = string.format("%02d%02d%02d", hh, mm, ss)
  end
  local t = {}
  for i = 1, 6 do
    t[i] = clamp((string.byte(s, i) or 48) - 48, 0, 9)
  end
  return t
end

local function updateDigits()
  local target = computeTargetDigits()
  local elapsed = timeMs - rollAtMs
  local rollingNow = isRolling()

  for i = 1, 6 do
    local phase = elapsed - (i - 1) * 18.0
    local d
    if rollingNow and phase >= 0.0 then
      d = math.min(9, math.floor(phase / 67.0))
    else
      d = target[i]
    end
    local changed = (d ~= digits[i])
    if changed then
      changedAtMs[i] = timeMs
      previous[i] = digits[i]
    end
    digits[i] = d
  end
end

local function roll(highlight)
  rollAtMs = timeMs
  if highlight then highlightAtMs = timeMs end
  updateDigits()
end

local function setMode(m)
  mode = m
  roll(false)
  return true
end

local function setThemeByName(name)
  if not name or name == "" then return false end
  for i = 0, 3 do
    if THEMES[i].id == name then
      themeIdx = i
      return true
    end
  end
  return false
end

local function controlPomo(operation, newPreset)
  if newPreset ~= 15 and newPreset ~= 25 and newPreset ~= 45 and newPreset ~= 60 then
    return false
  end
  local isToggle = (operation == "toggle")
  local isReset  = (operation == "reset")
  if not isToggle and not isReset then return false end

  local modeChanged = (mode ~= MODE_POMO)
  mode = MODE_POMO

  if isReset or newPreset ~= preset or pomoStatus == POMO_FINISHED then
    preset = newPreset
    pomoStatus = POMO_IDLE
    remainingMs = preset * MINUTE_MS
    hasDeadline = false
    finishedAtMs = -1e12
  end
  if isToggle then
    if pomoStatus == POMO_RUNNING then
      hasDeadline = false
      pomoStatus = POMO_PAUSED
    else
      deadlineMs = timeMs + remainingMs
      hasDeadline = true
      pomoStatus = POMO_RUNNING
    end
  end
  if modeChanged or isReset then
    roll(false)
  else
    updateDigits()
  end
  return true
end

function init()
  sys.budget(600000)
  buildHoneycombMesh()
  buildGranularCathodeSlices()
  sys.budget(360000)

  timeMs = 0.0
  timeInitialized = false
  lastHourIndex = -1
  mode = MODE_CLOCK
  themeIdx = 0
  preset = 25
  pomoStatus = POMO_IDLE
  remainingMs = preset * MINUTE_MS
  hasDeadline = false
  deadlineMs = 0.0
  rollAtMs = -1e12
  highlightAtMs = -1e12
  finishedAtMs = -1e12
  pendingPomoCue = false
  for i = 1, 6 do changedAtMs[i] = -1e12 end
  weather = { cond = "sunny", tempC = 22, humidity = 58, manual = false }

  local t = computeTargetDigits()
  for i = 1, 6 do
    digits[i] = t[i]
    previous[i] = t[i]
  end
end

function on_primary()
  if mode == MODE_POMO then
    controlPomo("toggle", preset)
    highlightAtMs = timeMs
  else
    roll(true)
  end
end

function on_secondary()
  if mode == MODE_CLOCK then setMode(MODE_POMO)
  else setMode(MODE_CLOCK) end
  highlightAtMs = timeMs
end

function on_knock()
  roll(true)
end

function on_tilt(dir)
  if dir == 1 then
    themeIdx = (themeIdx + 1) & 3
    highlightAtMs = timeMs
  elseif dir == -1 then
    themeIdx = (themeIdx + 3) & 3
    highlightAtMs = timeMs
  end
end

function on_command(cmd, val)
  if not cmd then return end
  local v = val or ""
  if cmd == "tilt_right" then
    themeIdx = (themeIdx + 1) & 3
    highlightAtMs = timeMs
    return
  elseif cmd == "tilt_left" then
    themeIdx = (themeIdx + 3) & 3
    highlightAtMs = timeMs
    return
  elseif cmd == "theme" then
    if v == "" or v == "next" then
      themeIdx = (themeIdx + 1) & 3
    else
      setThemeByName(v)
    end
    highlightAtMs = timeMs
  elseif cmd == "mode" or cmd == "nixie_mode" or cmd == "set_mode" then
    if v == "clock" then setMode(MODE_CLOCK)
    elseif v == "pomo" then setMode(MODE_POMO)
    else on_secondary() end
    highlightAtMs = timeMs
  elseif cmd == "roll" then
    roll(true)
  elseif cmd == "pomo" then
    local p = preset
    local colonPos = string.find(v, ":", 1, true)
    if colonPos then
      local parsed = tonumber(string.sub(v, colonPos + 1))
      if parsed == 15 or parsed == 25 or parsed == 45 or parsed == 60 then p = parsed end
    else
      local parsed = tonumber(v)
      if parsed == 15 or parsed == 25 or parsed == 45 or parsed == 60 then
        controlPomo("reset", parsed)
        return
      end
    end
    if string.sub(v, 1, 5) == "reset" then controlPomo("reset", p)
    else controlPomo("toggle", p) end
  elseif cmd == "weather" then
    weather.manual = true
    if v == "" or v == "next" then
      local order = { sunny = "cloudy", cloudy = "rain", rain = "snow", snow = "sunny" }
      weather.cond = order[weather.cond] or "sunny"
      return
    end
    if string.find(v, "sunny", 1, true) then weather.cond = "sunny"
    elseif string.find(v, "cloudy", 1, true) then weather.cond = "cloudy"
    elseif string.find(v, "rain", 1, true) then weather.cond = "rain"
    elseif string.find(v, "snow", 1, true) then weather.cond = "snow" end

    local tJson = net.json_get(v, "tempC")
    local hJson = net.json_get(v, "humidity")
    if tJson ~= nil or hJson ~= nil then
      if tonumber(tJson) then weather.tempC = clamp(math.floor(tonumber(tJson)), -50, 60) end
      if tonumber(hJson) then weather.humidity = clamp(math.floor(tonumber(hJson)), 0, 100) end
    else
      local _, tStr, hStr = string.match(v, "^([^,:]+)[,:](%-?%d+)[,:]?(%-?%d*)")
      if tStr and tonumber(tStr) then weather.tempC = clamp(tonumber(tStr), -50, 60) end
      if hStr and hStr ~= "" and tonumber(hStr) then weather.humidity = clamp(tonumber(hStr), 0, 100) end
    end
  end
end

function step(dt, inp)
  local rawDt = (inp and inp.dt) or dt
  local stepDt = (rawDt > 0.0 and rawDt < 0.5) and rawDt or 0.033
  timeMs = timeMs + stepDt * 1000.0

  if inp then
    lastHour = inp.hour or 22
    lastMinute = inp.minute or 30
    lastSecond = inp.second or 0

    local curHourIdx = math.floor((inp.unix or 1797000000.0) / 3600.0)
    if not timeInitialized then
      timeInitialized = true
      lastHourIndex = curHourIdx
      local t = computeTargetDigits()
      for i = 1, 6 do
        digits[i] = t[i]
        previous[i] = t[i]
      end
    else
      if curHourIdx > lastHourIndex and lastHourIndex >= 0 then
        rollAtMs = timeMs
      end
      lastHourIndex = curHourIdx
    end
  end

  if not weather.manual then
    local w = net.weather()
    if w and w.ok then
      weather.cond = w.cond or "sunny"
      weather.tempC = clamp(tonumber(w.temp) or 22, -50, 60)
      weather.humidity = clamp(tonumber(w.hum) or 58, 0, 100)
    end
  end

  if hasDeadline then
    remainingMs = math.max(0.0, deadlineMs - timeMs)
    if remainingMs <= 0.0 then
      remainingMs = 0.0
      hasDeadline = false
      pomoStatus = POMO_FINISHED
      finishedAtMs = timeMs
      pendingPomoCue = true
    end
  end

  updateDigits()

  if pendingPomoCue then
    pendingPomoCue = false
    return "pomo"
  end
  return nil
end

local function panelPath()
  local x = PANEL_W * 0.5
  local y = PANEL_H * 0.5
  gfx.beginPath()
  gfx.moveTo(-x + 4.0, -y)
  gfx.arcTo(x, -y, x, y, 4.0)
  gfx.arcTo(x, y, -x, y, 4.0)
  gfx.arcTo(-x, y, -x, -y, 4.0)
  gfx.arcTo(-x, -y, x, -y, 4.0)
  gfx.closePath()
end

local function strokeMesh(meshGid, light)
  local total = #meshChains
  for base = 1, total, 192 do
    local stop = math.min(total, base + 191)
    gfx.beginPath()
    for c = base, stop do
      local ch = meshChains[c]
      local n = #ch
      if n >= 4 then
        gfx.moveTo(ch[1], ch[2])
        for k = 3, n, 2 do
          gfx.lineTo(ch[k], ch[k + 1])
        end
      end
    end
    gfx.stroke(meshGid, 0.49, light)
  end
end

local function litWire(digit, theme, strength)
  if strength <= 0.002 then return end
  gfx.beginPath()
  traceWire(digit)

  gfx.shadow(theme.plasma, 11.0)
  gfx.stroke(theme.plasma, 5.2, strength * 0.38)

  gfx.shadow(theme.plasma, 5.5)
  gfx.stroke(theme.hot, 2.9, strength)

  gfx.shadow(nil)
  gfx.stroke(theme.core, 1.32, strength * 0.92)

  local segs = granularSegs[digit]
  if segs and #segs >= 4 then
    gfx.beginPath()
    for i = 1, #segs, 4 do
      gfx.moveTo(segs[i], segs[i + 1])
      gfx.lineTo(segs[i + 2], segs[i + 3])
    end
    gfx.stroke(theme.core, 1.75, strength * 0.76)
  end
end

local function drawNixiePanel(digit, x, y, theme, bleedGid, meshGid, prevDigit, fade, light)
  gfx.save()
  gfx.translate(x, y)

  gfx.save()
  panelPath()
  gfx.clip()
  gfx.rect(-PANEL_W * 0.5, -PANEL_H * 0.5, PANEL_W, PANEL_H, true, bleedGid, light)
  strokeMesh(meshGid, light)
  gfx.restore()

  for depth = 0, 9 do
    if not (depth == digit or (fade < 1.0 and depth == prevDigit)) then
      gfx.save()
      gfx.translate(-0.9 + depth * 0.21, (depth - 4) * 0.67)
      gfx.beginPath()
      traceWire(depth)
      gfx.stroke(theme.hot, 0.6, (0.075 + depth * 0.005) * light)
      gfx.restore()
    end
  end

  litWire(prevDigit, theme, (1.0 - fade) * light)
  litWire(digit, theme, fade * light)
  gfx.restore()
end

local function drawSeparator(x, y, theme, beat)
  gfx.save()
  local halo = gfx.radialGrad(x, y, 0.0, x, y, 11.0, {
    0.0,  theme.hot,
    0.28, theme.halo1,
    1.0,  theme.bleed2
  })
  gfx.rect(x - 11.0, y - 11.0, 22.0, 22.0, true, halo, beat)
  gfx.beginPath()
  gfx.arcPath(x, y, 2.75, 0.0, TAU)
  gfx.closePath()
  gfx.fill(theme.core, beat)
  gfx.restore()
end

local function weatherLabel(cond)
  if cond == "cloudy" then return "多云"
  elseif cond == "rain" then return "雨"
  elseif cond == "snow" then return "雪"
  else return "晴" end
end

local function drawWeatherIcon(cond, hotColor)
  gfx.beginPath()
  if cond == "sunny" then
    gfx.arcPath(0.0, 0.0, 3.1, 0.0, TAU)
    for i = 0, 7 do
      local a = i * TAU / 8.0
      local x = math.cos(a)
      local y = math.sin(a)
      gfx.moveTo(x * 4.7, y * 4.7)
      gfx.lineTo(x * 6.3, y * 6.3)
    end
  elseif cond == "snow" then
    for i = 0, 5 do
      local angle = i * TAU / 6.0
      local x = math.cos(angle)
      local y = math.sin(angle)
      gfx.moveTo(0.0, 0.0)
      gfx.lineTo(x * 6.0, y * 6.0)
      gfx.moveTo(x * 3.3, y * 3.3)
      gfx.lineTo(x * 4.6 - y * 1.6, y * 4.6 + x * 1.6)
      gfx.moveTo(x * 3.3, y * 3.3)
      gfx.lineTo(x * 4.6 + y * 1.6, y * 4.6 - x * 1.6)
    end
  else
    local y = (cond == "rain") and -2.0 or 0.0
    gfx.moveTo(-4.5, y + 3.0)
    gfx.bezierTo(-9.0, y + 3.0, -8.0, y - 3.0, -4.0, y - 2.0)
    gfx.bezierTo(-3.0, y - 7.0, 4.0, y - 7.0, 5.0, y - 2.0)
    gfx.bezierTo(9.0, y - 2.0, 9.0, y + 3.0, 5.0, y + 3.0)
    gfx.closePath()
    if cond == "rain" then
      local dropXs = { -3.0, 0.0, 3.0 }
      for i = 1, 3 do
        gfx.moveTo(dropXs[i], 3.1)
        gfx.lineTo(dropXs[i] - 1.0, 5.7)
      end
    end
  end
  gfx.stroke(hotColor, 1.1, 1.0)
end

local function drawWeather(w, theme)
  gfx.save()
  gfx.translate(W * 0.5, 168.0)

  local f0 = weatherLabel(w.cond)
  local f1 = string.format("%d°C", w.tempC)
  local f2 = string.format("%d%%", w.humidity)

  local w0 = gfx.measureText(f0, 11)
  local w1 = gfx.measureText(f1, 11)
  local w2 = gfx.measureText(f2, 11)
  local gap = 13.0
  local left = -(18.0 + w0 + w1 + w2 + gap * 2.0) * 0.5

  gfx.shadow(theme.plasma, 4.0)

  gfx.save()
  gfx.translate(left + 7.0, 0.0)
  drawWeatherIcon(w.cond, theme.hot)
  gfx.restore()

  left = left + 18.0
  gfx.text(f0, left, 0.0, 11, "left", theme.core, 1.0, -1.0, "middle")
  left = left + w0 + gap
  gfx.text(f1, left, 0.0, 11, "left", theme.core, 1.0, -1.0, "middle")
  left = left + w1 + gap
  gfx.text(f2, left, 0.0, 11, "left", theme.core, 1.0, -1.0, "middle")

  gfx.restore()
end

function render(inp)
  local theme = THEMES[themeIdx & 3]

  local msec = (inp and inp.msec) or 0
  local secVal = clamp((inp and inp.second) or 0, 0, 59)
  local secFrac = clamp(msec * 0.001, 0.0, 0.999)
  local second = secVal + secFrac
  local progress
  if mode == MODE_POMO then
    progress = remainingMs / (preset * MINUTE_MS)
  else
    progress = second / 60.0
  end
  progress = clamp(progress, 0.0, 1.0)

  local finishAge = timeMs - finishedAtMs
  local alert = 0.0
  if finishAge >= 0.0 and finishAge < 3200.0 then
    local s = math.sin(PI * finishAge / 640.0)
    alert = s * s
  end
  local hlFade = 1.0 - ((timeMs - highlightAtMs) / 2000.0)
  local highlight = math.max(alert, math.max(hlFade, 0.0))

  local caption
  if finishAge >= 0.0 and finishAge < 3200.0 then
    caption = "POMO DONE"
  elseif mode == MODE_POMO then
    caption = "POMO " .. formatPomo(remainingMs)
  else
    local mIdx = clamp(((inp and inp.month) or 12) - 1, 0, 11) + 1
    local dVal = clamp((inp and inp.day) or 20, 1, 31)
    local wIdx = clamp((inp and inp.wday) or 0, 0, 6)
    caption = string.format("%s %02d %s", MONTHS[mIdx], dVal, DAYS[wIdx])
  end

  local baseLight = 1.0
  local beat = 0.8 + 0.2 * math.exp(-5.0 * secFrac)

  gfx.save()
  gfx.rect(0.0, 0.0, W, H, true, "#000000", 1.0)

  if inp and inp.mirror then
    gfx.translate(0.0, H)
    gfx.scale(1.0, -1.0)
  end

  local bleedGid = gfx.radialGrad(0.0, 0.0, 1.0, 0.0, 0.0, 32.0, {
    0.0,  theme.bleed0,
    0.58, theme.bleed1,
    1.0,  theme.bleed2
  })
  local meshGid = gfx.radialGrad(0.0, 2.0, 2.0, 0.0, 2.0, 42.0, {
    0.0,  theme.mesh0,
    0.65, theme.mesh1,
    1.0,  theme.mesh2
  })

  local sepCount = 2
  local normalGap = 4.0
  local separatorGap = 17.0
  local span = 6.0 * PANEL_W + 5.0 * normalGap + sepCount * (separatorGap - normalGap)
  local left = math.floor((W - span) * 0.5)
  local y = 111.0

  for i = 1, 6 do
    local fade = clamp((timeMs - changedAtMs[i]) / FADE_MS, 0.0, 1.0)
    local light = baseLight * (1.0 - 0.35 * alert)
    drawNixiePanel(digits[i], left + PANEL_W * 0.5, y, theme, bleedGid, meshGid, previous[i], fade, light)
    left = left + PANEL_W

    local hasSep = (i == 2 or i == 4)
    if hasSep then
      drawSeparator(left + separatorGap * 0.5, y + 24.0, theme, beat)
      left = left + separatorGap
    else
      left = left + normalGap
    end
  end

  drawWeather(weather, theme)

  local barWidth = 114.0
  local barX = (W - barWidth) * 0.5
  gfx.rect(barX, 185.0, barWidth, 1.0, true, theme.barBg, 1.0)
  if progress > 0.001 then
    gfx.rect(barX, 185.0, barWidth * progress, 1.0, true, theme.hot, 0.36 + highlight * 0.28)
  end

  gfx.text(caption, W * 0.5, 200.0, 9, "center", theme.hot, 0.48 + highlight * 0.46, -1.0, "middle")
  gfx.restore()
end
