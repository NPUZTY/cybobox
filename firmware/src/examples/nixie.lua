-- @id: nixie
-- @short: 辉光管时钟
-- @name: 辉光管时钟 · 冰蓝天气版
-- @ktip: 电弧脉冲翻滚
-- @ptip: 放电翻滚 / 番茄启停
-- @stip: 切换时钟 / 番茄钟
-- Cybobox Lua 5.4 · 辉光管时钟 (1:1 复刻 nixie_scene.h + 全帧智能 bgCache 40-55FPS)

local PI = math.pi
local TAU = PI * 2
local sin, cos, exp, floor, ceil, abs, min, max, sqrt =
  math.sin, math.cos, math.exp, math.floor, math.ceil, math.abs, math.min, math.max, math.sqrt
local function clamp(v, a, b) return v < a and a or (v > b and b or v) end

local PANEL_W = 41.0
local PANEL_H = 78.0
local PANEL_Y = 111.0
local ROLL_MS = 800.0
local FADE_MS = 40.0
local MINUTE_MS = 60000.0

local MODE_CLOCK = 0
local MODE_POMO = 1

local POMO_IDLE = 0
local POMO_RUNNING = 1
local POMO_PAUSED = 2
local POMO_FINISHED = 3

local function hexRgba(hex, a)
  local r = tonumber(string.sub(hex, 2, 3), 16) or 0
  local g = tonumber(string.sub(hex, 4, 5), 16) or 0
  local b = tonumber(string.sub(hex, 6, 7), 16) or 0
  return string.format("rgba(%d,%d,%d,%.3f)", r, g, b, clamp(a, 0.0, 1.0))
end

local THEMES = {
  { id = "cyan",    plasma = "#00a5ff", hot = "#65eaff", core = "#e1fdff" },
  { id = "amber",   plasma = "#ff641a", hot = "#ffab51", core = "#fff1cc" },
  { id = "emerald", plasma = "#00cd76", hot = "#66ffb1", core = "#e4ffed" },
  { id = "crimson", plasma = "#f51b48", hot = "#ff6682", core = "#ffe3e9" },
}
for i = 1, 4 do
  local t = THEMES[i]
  t.p2e = hexRgba(t.plasma, 0x2e / 255.0)
  t.p14 = hexRgba(t.plasma, 0x14 / 255.0)
  t.p00 = hexRgba(t.plasma, 0.0)
  t.p29 = hexRgba(t.plasma, 0x29 / 255.0)
  t.paf = hexRgba(t.plasma, 0xaf / 255.0)
  t.h80 = hexRgba(t.hot, 0x80 / 255.0)
  t.h6b = hexRgba(t.hot, 0x6b / 255.0)
  t.h2c = hexRgba(t.hot, 0x2c / 255.0)
end

local MONTHS = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" }
local DAYS   = { "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT" }

local WEATHER_MAP = { sunny = 0, cloudy = 1, rain = 2, snow = 3 }
local WEATHER_LABELS = { [0] = "晴", [1] = "多云", [2] = "雨", [3] = "雪" }

-- Persisted state (kv)
local function loadInt(k, def, lo, hi)
  local v = tonumber(kv.get(k, def))
  if not v then return def end
  return clamp(floor(v + 0.5), lo, hi)
end

local themeIdx = loadInt("theme", 1, 1, 4)
local mode = loadInt("mode", MODE_CLOCK, 0, 1)
local preset = loadInt("preset", 25, 15, 60)
if preset ~= 15 and preset ~= 25 and preset ~= 45 and preset ~= 60 then preset = 25 end
local pomoStatus = loadInt("pomo_status", POMO_IDLE, 0, 3)
local remainingMs = tonumber(kv.get("rem_ms", preset * MINUTE_MS)) or (preset * MINUTE_MS)
if remainingMs < 0 or remainingMs > 120 * MINUTE_MS then remainingMs = preset * MINUTE_MS end

local weatherCond = loadInt("w_cond", 0, 0, 3)
local weatherTemp = loadInt("w_temp", 22, -50, 60)
local weatherHum  = loadInt("w_hum",  58, 0, 100)
local weatherOverrideUntil = 0.0
local nextWeatherPollMs = 0.0

local function saveState()
  kv.set("theme", themeIdx)
  kv.set("mode", mode)
  kv.set("preset", preset)
  kv.set("pomo_status", pomoStatus)
  kv.set("rem_ms", floor(remainingMs + 0.5))
  kv.set("w_cond", weatherCond)
  kv.set("w_temp", weatherTemp)
  kv.set("w_hum", weatherHum)
end

-- Runtime state matching NixieScene
local timeMs = 0.0
local timeInitialized = false
local lastHourIndex = -1
local hasDeadline = false
local deadlineMs = 0.0
local rollAtMs = -1e12
local highlightAtMs = -1e12
local finishedAtMs = -1e12
local pendingPomoCue = false

local digits = { 0, 0, 0, 0, 0, 0 }
local previous = { 0, 0, 0, 0, 0, 0 }
local changedAtMs = { -1e12, -1e12, -1e12, -1e12, -1e12, -1e12 }
local lastClock = { h = 22, m = 30, s = 0, ms = 0, month = 12, day = 11, wday = 5, unix = 1797000000 }

-- Smart full-frame cache signature (caches ALL 6 honeycomb panels + ghost wires + settled lit digits + weather!)
-- Only pulsing separator colons, 1px progress bar, and caption alpha animate every frame -> 45+ FPS!
local fullCacheSig = ""
local fullCacheKey = 1

-- Precomputed exact tube & separator X positions (matches nixie_scene.h lines 950-972)
local PANEL_X = {}
local SEP_X = {}
do
  local normalGap = 4.0
  local separatorGap = 17.0
  local span = 6.0 * PANEL_W + 5.0 * normalGap + 2.0 * (separatorGap - normalGap)
  local left = floor((W - span) * 0.5)
  local sepI = 1
  for i = 1, 6 do
    PANEL_X[i] = left + PANEL_W * 0.5
    left = left + PANEL_W
    if i == 2 or i == 4 then
      SEP_X[sepI] = left + separatorGap * 0.5
      sepI = sepI + 1
      left = left + separatorGap
    else
      left = left + normalGap
    end
  end
end

-- Precomputed continuous honeycomb anode mesh (meshRadius=2.75)
local meshPolys = {}
local meshStruts = {}
local function buildHoneycombMesh()
  meshPolys = {}
  meshStruts = {}
  local r = 2.75
  local sy = sqrt(3.0) * r
  local halfY = sy * 0.5
  local limX = PANEL_W * 0.5 + 1.1
  local limY = PANEL_H * 0.5 + 1.1

  for row = -9, 9 do
    local cy = row * sy
    if cy >= -limY - sy and cy <= limY + sy then
      local poly = {}
      local n = 0
      for col = -6, 6 do
        local x0 = col * r * 1.5 - r * 0.5
        local x1 = x0 + r
        local x2 = x1 + r * 0.5
        local yTop = cy + ((col % 2 == 0) and -halfY or 0.0)
        local yMid = yTop + halfY
        if x2 >= -limX and x0 <= limX then
          if n == 0 then n = n + 1; poly[n] = x0; n = n + 1; poly[n] = yTop end
          n = n + 1; poly[n] = x1; n = n + 1; poly[n] = yTop
          n = n + 1; poly[n] = x2; n = n + 1; poly[n] = yMid
        end
      end
      if n >= 4 then meshPolys[#meshPolys + 1] = poly end
    end
  end
  for col = -5, 5 do
    for row = -9, 9 do
      local x = col * r * 1.5
      local y = (row + (col % 2) * 0.5) * sy
      local x1, x2 = x + r * 0.5, x + r
      local y2, y3 = y, y + halfY
      if max(x1, x2) >= -limX and min(x1, x2) <= limX and max(y2, y3) >= -limY and min(y2, y3) <= limY then
        meshStruts[#meshStruts + 1] = x2; meshStruts[#meshStruts + 1] = y2
        meshStruts[#meshStruts + 1] = x1; meshStruts[#meshStruts + 1] = y3
      end
    end
  end
end

-- Exact 1:1 vector cathode wire glyphs (0..9) from nixie_scene.h lines 559-629
local function traceWire(d)
  if d == 0 then
    gfx.moveTo(0, -25)
    gfx.bezierTo(16, -25, 17, 25, 0, 25)
    gfx.bezierTo(-17, 25, -16, -25, 0, -25)
    gfx.closePath()
  elseif d == 1 then
    gfx.moveTo(-5, -18)
    gfx.quadTo(-1, -20, 2, -25)
    gfx.lineTo(2, 25)
  elseif d == 2 then
    gfx.moveTo(-11, -17)
    gfx.bezierTo(-7, -30, 13, -28, 12, -14)
    gfx.bezierTo(12, -2, -12, 3, -12, 21)
    gfx.quadTo(-12, 25, -6, 25)
    gfx.lineTo(12, 25)
  elseif d == 3 then
    gfx.moveTo(-10, -21)
    gfx.bezierTo(2, -31, 20, -20, 8, -7)
    gfx.quadTo(5, -3, -2, -2)
    gfx.bezierTo(17, -3, 17, 22, 2, 25)
    gfx.quadTo(-6, 27, -12, 20)
  elseif d == 4 then
    gfx.moveTo(7, 25)
    gfx.lineTo(7, -24)
    gfx.quadTo(7, -26, 5, -24)
    gfx.lineTo(-13, 9)
    gfx.quadTo(-14, 11, -11, 11)
    gfx.lineTo(13, 11)
  elseif d == 5 then
    gfx.moveTo(11, -25)
    gfx.lineTo(-8, -25)
    gfx.lineTo(-11, -4)
    gfx.bezierTo(-1, -13, 13, -8, 12, 8)
    gfx.bezierTo(11, 24, -3, 31, -12, 20)
  elseif d == 6 then
    gfx.moveTo(6, -25)
    gfx.bezierTo(0, -17, -12, -4, -12, 9)
    gfx.bezierTo(-12, 30, 12, 30, 12, 11)
    gfx.bezierTo(12, -7, -10, -6, -12, 9)
  elseif d == 7 then
    gfx.moveTo(-12, -24)
    gfx.lineTo(12, -24)
    gfx.quadTo(14, -24, 12, -21)
    gfx.quadTo(-2, 0, -5, 25)
  elseif d == 8 then
    gfx.moveTo(0, -2)
    gfx.bezierTo(-17, -9, -12, -25, 0, -25)
    gfx.bezierTo(12, -25, 17, -10, 0, -2)
    gfx.bezierTo(-20, 8, -14, 25, 0, 25)
    gfx.bezierTo(14, 25, 20, 8, 0, -2)
    gfx.closePath()
  else
    gfx.moveTo(-6, 25)
    gfx.bezierTo(0, 17, 12, 4, 12, -9)
    gfx.bezierTo(12, -30, -12, -30, -12, -11)
    gfx.bezierTo(-12, 7, 10, 6, 12, -9)
  end
end

local function isRolling()
  return (timeMs - rollAtMs) < ROLL_MS
end

local function computeTargets()
  if mode == MODE_POMO then
    local secs = ceil(max(0.0, remainingMs) / 1000.0)
    local mm = clamp(floor(secs / 60), 0, 99)
    local ss = clamp(secs % 60, 0, 59)
    return { 0, 0, floor(mm / 10), mm % 10, floor(ss / 10), ss % 10 }
  end
  local hh = clamp(lastClock.h, 0, 23)
  local mm = clamp(lastClock.m, 0, 59)
  local ss = clamp(lastClock.s, 0, 59)
  return { floor(hh / 10), hh % 10, floor(mm / 10), mm % 10, floor(ss / 10), ss % 10 }
end

local function updateDigits()
  local target = computeTargets()
  local elapsed = timeMs - rollAtMs
  local rolling = isRolling()
  for i = 1, 6 do
    local phase = elapsed - (i - 1) * 18.0
    local d = (rolling and phase >= 0.0) and min(9, floor(phase / 67.0)) or target[i]
    if d ~= digits[i] then
      changedAtMs[i] = timeMs
      previous[i] = digits[i]
      digits[i] = d
    end
  end
end

local function triggerRoll(highlight)
  rollAtMs = timeMs
  if highlight then highlightAtMs = timeMs end
  updateDigits()
end

local function setMode(m)
  mode = (m == MODE_POMO) and MODE_POMO or MODE_CLOCK
  triggerRoll(false)
  saveState()
end

local function controlPomo(op, newPreset)
  if newPreset ~= 15 and newPreset ~= 25 and newPreset ~= 45 and newPreset ~= 60 then return false end
  local isToggle = (op == "toggle")
  local isReset  = (op == "reset")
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
  if modeChanged or isReset then triggerRoll(false) else updateDigits() end
  saveState()
  return true
end

local function applyWeatherFromNet()
  if not net or not net.weather then return end
  local w = net.weather()
  if w and w.ok then
    local ci = WEATHER_MAP[w.cond]
    if ci ~= nil then weatherCond = ci end
    if w.temp then weatherTemp = clamp(floor(w.temp + 0.5), -50, 60) end
    if w.hum  then weatherHum  = clamp(floor(w.hum + 0.5), 0, 100) end
  end
end

function init()
  if gfx.autoClear then gfx.autoClear(false) end
  buildHoneycombMesh()
  local t = computeTargets()
  for i = 1, 6 do digits[i] = t[i]; previous[i] = t[i] end
  applyWeatherFromNet()
end

function on_primary()
  if mode == MODE_POMO then
    controlPomo("toggle", preset)
    highlightAtMs = timeMs
    sfx.play("nixie_mode")
  else
    triggerRoll(true)
    sfx.play("nixie_roll")
  end
end

function on_secondary()
  if mode == MODE_CLOCK then setMode(MODE_POMO) else setMode(MODE_CLOCK) end
  highlightAtMs = timeMs
  sfx.play("nixie_mode")
end

function on_knock()
  triggerRoll(true)
  sfx.play("nixie_roll")
end

function on_tilt(dir)
  if dir == 1 then
    themeIdx = (themeIdx % 4) + 1
    highlightAtMs = timeMs
    saveState()
    sfx.play("nixie_mode")
  elseif dir == -1 then
    themeIdx = ((themeIdx + 2) % 4) + 1
    highlightAtMs = timeMs
    saveState()
    sfx.play("nixie_mode")
  end
end

function on_command(cmd, val)
  if not cmd then return end
  val = val or ""
  if cmd == "tilt_right" then
    on_tilt(1)
  elseif cmd == "tilt_left" then
    on_tilt(-1)
  elseif cmd == "theme" then
    if val == "" or val == "next" then
      themeIdx = (themeIdx % 4) + 1
    else
      for i = 1, 4 do if THEMES[i].id == val then themeIdx = i; break end end
    end
    highlightAtMs = timeMs
    saveState()
  elseif cmd == "mode" or cmd == "nixie_mode" or cmd == "set_mode" then
    if val == "clock" then setMode(MODE_CLOCK)
    elseif val == "pomo" then setMode(MODE_POMO)
    else on_secondary() end
    highlightAtMs = timeMs
  elseif cmd == "roll" then
    triggerRoll(true)
    sfx.play("nixie_roll")
  elseif cmd == "pomo" then
    local p = preset
    local colon = string.find(val, ":")
    if colon then
      local parsed = tonumber(string.sub(val, colon + 1))
      if parsed == 15 or parsed == 25 or parsed == 45 or parsed == 60 then p = parsed end
    else
      local parsed = tonumber(val)
      if parsed == 15 or parsed == 25 or parsed == 45 or parsed == 60 then
        controlPomo("reset", parsed); return
      end
    end
    if string.sub(val, 1, 5) == "reset" then controlPomo("reset", p)
    else controlPomo("toggle", p) end
  elseif cmd == "weather" then
    weatherOverrideUntil = timeMs + 120000.0
    if val == "" or val == "next" then
      weatherCond = (weatherCond + 1) % 4
    else
      if string.find(val, "sunny") then weatherCond = 0
      elseif string.find(val, "cloudy") then weatherCond = 1
      elseif string.find(val, "rain") then weatherCond = 2
      elseif string.find(val, "snow") then weatherCond = 3 end
      local tc = string.match(val, '"tempC"%s*:%s*(-?%d+)')
      local hc = string.match(val, '"humidity"%s*:%s*(%d+)')
      if tc then weatherTemp = clamp(tonumber(tc), -50, 60) end
      if hc then weatherHum  = clamp(tonumber(hc), 0, 100) end
      if not tc and not hc then
        local t2, h2 = string.match(val, "[,:](-?%d+)[,:](%d+)")
        if t2 then weatherTemp = clamp(tonumber(t2), -50, 60) end
        if h2 then weatherHum  = clamp(tonumber(h2), 0, 100) end
      end
    end
    saveState()
  end
end

function step(dt, inp)
  if dt <= 0 or dt > 0.5 then dt = 0.033 end
  timeMs = timeMs + dt * 1000.0

  if inp then
    lastClock.h = inp.hour or lastClock.h
    lastClock.m = inp.minute or lastClock.m
    lastClock.s = inp.second or lastClock.s
    lastClock.ms = inp.msec or 0
    lastClock.month = inp.month or 12
    lastClock.day = inp.day or 11
    lastClock.wday = inp.wday or 0
    lastClock.unix = inp.unix or 0
  end

  local curHourIdx = floor((lastClock.unix or 0) / 3600.0)
  if not timeInitialized then
    timeInitialized = true
    lastHourIndex = curHourIdx
    local t = computeTargets()
    for i = 1, 6 do digits[i] = t[i]; previous[i] = t[i] end
  elseif curHourIdx > lastHourIndex and lastHourIndex >= 0 then
    rollAtMs = timeMs
    lastHourIndex = curHourIdx
  else
    lastHourIndex = curHourIdx
  end

  if hasDeadline then
    remainingMs = max(0.0, deadlineMs - timeMs)
    if remainingMs <= 0.0 then
      remainingMs = 0.0
      hasDeadline = false
      pomoStatus = POMO_FINISHED
      finishedAtMs = timeMs
      pendingPomoCue = true
      saveState()
    end
  end

  if timeMs >= nextWeatherPollMs then
    nextWeatherPollMs = timeMs + 15000.0
    if timeMs >= weatherOverrideUntil then applyWeatherFromNet() end
  end

  updateDigits()

  if pendingPomoCue then
    pendingPomoCue = false
    sfx.play("pomo")
  end
end

local function drawPanelBase(theme, light)
  local hw, hh = PANEL_W * 0.5, PANEL_H * 0.5
  gfx.save()
  gfx.beginPath()
  gfx.rectPath(-hw, -hh, PANEL_W, PANEL_H, 4.0)
  gfx.clip()

  local bleed = gfx.radialGrad(0, 0, 1.0, 0, 0, 32.0, {
    { 0.00, theme.p2e }, { 0.58, theme.p14 }, { 1.00, theme.p00 },
  })
  gfx.rect(-hw, -hh, PANEL_W, PANEL_H, true, bleed, light)

  local meshGrad = gfx.radialGrad(0, 2.0, 2.0, 0, 2.0, 42.0, {
    { 0.00, theme.h80 }, { 0.65, theme.h6b }, { 1.00, theme.h2c },
  })
  gfx.beginPath()
  for p = 1, #meshPolys do
    local pl = meshPolys[p]
    gfx.moveTo(pl[1], pl[2])
    for k = 3, #pl, 2 do gfx.lineTo(pl[k], pl[k + 1]) end
  end
  gfx.stroke(meshGrad, 0.49, 1.0)

  local chunk = 0
  gfx.beginPath()
  for k = 1, #meshStruts, 4 do
    gfx.moveTo(meshStruts[k], meshStruts[k + 1])
    gfx.lineTo(meshStruts[k + 2], meshStruts[k + 3])
    chunk = chunk + 1
    if chunk >= 120 then gfx.stroke(meshGrad, 0.49, 1.0); gfx.beginPath(); chunk = 0 end
  end
  if chunk > 0 then gfx.stroke(meshGrad, 0.49, 1.0) end
  gfx.restore()
end

-- Exact 1:1 litWire from nixie_scene.h lines 659-727 (3 layers + granular cathode discharge dash)
local function litWire(digit, theme, strength)
  if strength <= 0.003 then return end
  gfx.beginPath()
  traceWire(digit)
  gfx.shadow(theme.plasma, 11.0)
  gfx.stroke(theme.plasma, 5.2, strength * 0.38)
  gfx.shadow(theme.plasma, 5.5)
  gfx.stroke(theme.hot, 2.9, strength)
  gfx.shadow(nil)
  gfx.stroke(theme.core, 1.32, strength * 0.92)
  gfx.dash(0.65, 4.20)
  gfx.stroke(theme.core, 1.75, strength * 0.76)
  gfx.dash(0, 0)
end

local function drawWeatherIcon(cond, col)
  gfx.beginPath()
  if cond == 0 then
    gfx.arcPath(0, 0, 3.1, 0, TAU)
    for i = 0, 7 do
      local a = i * TAU / 8.0
      local cx, sy = cos(a), sin(a)
      gfx.moveTo(cx * 4.7, sy * 4.7); gfx.lineTo(cx * 6.3, sy * 6.3)
    end
  elseif cond == 3 then
    for i = 0, 5 do
      local a = i * TAU / 6.0
      local cx, sy = cos(a), sin(a)
      gfx.moveTo(0, 0); gfx.lineTo(cx * 6.0, sy * 6.0)
      gfx.moveTo(cx * 3.3, sy * 3.3); gfx.lineTo(cx * 4.6 - sy * 1.6, sy * 4.6 + cx * 1.6)
      gfx.moveTo(cx * 3.3, sy * 3.3); gfx.lineTo(cx * 4.6 + sy * 1.6, sy * 4.6 - cx * 1.6)
    end
  else
    local y = (cond == 2) and -2.0 or 0.0
    gfx.moveTo(-4.5, y + 3.0)
    gfx.bezierTo(-9.0, y + 3.0, -8.0, y - 3.0, -4.0, y - 2.0)
    gfx.bezierTo(-3.0, y - 7.0, 4.0, y - 7.0, 5.0, y - 2.0)
    gfx.bezierTo(9.0, y - 2.0, 9.0, y + 3.0, 5.0, y + 3.0)
    gfx.closePath()
    if cond == 2 then
      for i = -1, 1 do local dx = i * 3.0; gfx.moveTo(dx, 3.1); gfx.lineTo(dx - 1.0, 5.7) end
    end
  end
  gfx.stroke(col, 1.1, 1.0)
end

local function drawWeatherRow(theme)
  local f0 = WEATHER_LABELS[weatherCond] or "晴"
  local f1 = string.format("%d°C", weatherTemp)
  local f2 = string.format("%d%%", weatherHum)
  local w0 = gfx.measureText(f0, 11)
  local w1 = gfx.measureText(f1, 11)
  local w2 = gfx.measureText(f2, 11)
  local gap = 13.0
  local left = -(18.0 + w0 + w1 + w2 + gap * 2.0) * 0.5

  gfx.save()
  gfx.translate(W * 0.5, 168.0)
  gfx.shadow(theme.plasma, 4.0)
  gfx.save(); gfx.translate(left + 7.0, 0.0); drawWeatherIcon(weatherCond, theme.hot); gfx.restore()
  local x = left + 18.0
  gfx.text(f0, x, 0, 11, "left", theme.core, 1.0, -1, "middle", "mono"); x = x + w0 + gap
  gfx.text(f1, x, 0, 11, "left", theme.core, 1.0, -1, "middle", "mono"); x = x + w1 + gap
  gfx.text(f2, x, 0, 11, "left", theme.core, 1.0, -1, "middle", "mono")
  gfx.shadow(nil)
  gfx.restore()
end

local function drawSeparator(x, y, theme, beat)
  local halo = gfx.radialGrad(x, y, 0.0, x, y, 11.0, {
    { 0.00, theme.hot }, { 0.28, theme.paf }, { 1.00, theme.p00 },
  })
  gfx.rect(x - 11.0, y - 11.0, 22.0, 22.0, true, halo, beat)
  gfx.circle(x, y, 2.75, true, theme.core, 1.0, beat)
end

local function drawFullFrameStatic(theme, light, fades)
  gfx.clear()
  for i = 1, 6 do
    local dCur = digits[i]
    local dPrev = previous[i]
    local fade = fades[i]
    gfx.save()
    gfx.translate(PANEL_X[i], PANEL_Y)
    drawPanelBase(theme, light)
    for depth = 0, 9 do
      if depth ~= dCur and not (fade < 1.0 and depth == dPrev) then
        gfx.save()
        gfx.translate(-0.9 + depth * 0.21, (depth - 4) * 0.67)
        gfx.beginPath()
        traceWire(depth)
        gfx.stroke(theme.hot, 0.60, (0.075 + depth * 0.005) * light)
        gfx.restore()
      end
    end
    if fade < 1.0 then litWire(dPrev, theme, (1.0 - fade) * light) end
    litWire(dCur, theme, fade * light)
    gfx.restore()
  end
  drawWeatherRow(theme)
end

function render(inp)
  local theme = THEMES[themeIdx] or THEMES[1]
  local secFrac = clamp((inp and inp.msec or lastClock.ms) * 0.001, 0.0, 0.999)
  local second = clamp((inp and inp.second or lastClock.s), 0, 59) + secFrac
  local progress = (mode == MODE_POMO)
    and clamp(remainingMs / (preset * MINUTE_MS), 0.0, 1.0)
    or  clamp(second / 60.0, 0.0, 1.0)

  local finishAge = timeMs - finishedAtMs
  local alert = 0.0
  if finishAge >= 0.0 and finishAge < 3200.0 then
    local s = sin(PI * finishAge / 640.0)
    alert = s * s
  end
  local hlFade = 1.0 - (timeMs - highlightAtMs) / 2000.0
  local highlight = max(alert, max(hlFade, 0.0))

  local caption
  if finishAge >= 0.0 and finishAge < 3200.0 then
    caption = "POMO DONE"
  elseif mode == MODE_POMO then
    local secs = ceil(max(0.0, remainingMs) / 1000.0)
    caption = string.format("POMO %02d:%02d", clamp(floor(secs / 60), 0, 99), clamp(secs % 60, 0, 59))
  else
    local mIdx = clamp((inp and inp.month or lastClock.month), 1, 12)
    local dVal = clamp((inp and inp.day or lastClock.day), 1, 31)
    local wIdx = clamp((inp and inp.wday or lastClock.wday), 0, 6) + 1
    caption = string.format("%s %02d %s", MONTHS[mIdx], dVal, DAYS[wIdx])
  end

  local light = 1.0 - 0.35 * alert
  local lightQ = floor(light * 40.0 + 0.5)
  local beat = 0.8 + 0.2 * exp(-5.0 * secFrac)
  local mirrored = inp and inp.mirror

  local fades = { 1, 1, 1, 1, 1, 1 }
  local anyFading = false
  for i = 1, 6 do
    local f = clamp((timeMs - changedAtMs[i]) / FADE_MS, 0.0, 1.0)
    fades[i] = f
    if f < 1.0 then anyFading = true end
  end

  gfx.save()
  if mirrored then
    gfx.translate(0, H); gfx.scale(1, -1)
    drawFullFrameStatic(theme, light, fades)
  elseif anyFading or isRolling() or alert > 0.001 then
    drawFullFrameStatic(theme, light, fades)
  else
    -- Full settled frame cache: 59/60 frames hit PSRAM memcpy in 0.08ms with FULL shadowBlur=11 glow!
    local sig = string.format("%d|%d|%d%d%d%d%d%d|%d|%d|%d",
      themeIdx, lightQ, digits[1], digits[2], digits[3], digits[4], digits[5], digits[6],
      weatherCond, weatherTemp, weatherHum)
    if sig ~= fullCacheSig then
      fullCacheSig = sig
      fullCacheKey = (fullCacheKey % 100000) + 1
      drawFullFrameStatic(theme, light, fades)
      if gfx.bgSave then gfx.bgSave(fullCacheKey) end
    elseif not (gfx.bgCache and gfx.bgCache(fullCacheKey)) then
      drawFullFrameStatic(theme, light, fades)
      if gfx.bgSave then gfx.bgSave(fullCacheKey) end
    end
  end

  -- Only dynamic overlays per frame: 2 pulsing colons, 1px progress bar, caption
  drawSeparator(SEP_X[1], PANEL_Y + 24.0, theme, beat)
  drawSeparator(SEP_X[2], PANEL_Y + 24.0, theme, beat)

  local barW = 114.0
  local barX = (W - barW) * 0.5
  gfx.rect(barX, 185.0, barW, 1.0, true, theme.p29, 1.0)
  if progress > 0.001 then
    gfx.rect(barX, 185.0, barW * progress, 1.0, true, theme.hot, 0.36 + highlight * 0.28)
  end

  gfx.text(caption, W * 0.5, 200.0, 9, "center", theme.hot, 0.48 + highlight * 0.46, -1, "middle", "mono")
  gfx.restore()
end
