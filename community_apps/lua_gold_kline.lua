-- @id: lua_gold
-- @short: 黄金K线
-- @name: 黄金行情 · 专业二维K线盘口
-- @ktip: 切换金融红绿/黑金私行配色
-- @ptip: 切换沪金AU9999/伦敦金XAU
-- @stip: 切换15分/1小时/日K/5分
-- 黄金行情 · 高级纯二维金融终端 (零花哨动效 · 纯黑 OLED 级瑞士网格排版 · 24 根空心阳线/实心阴线 · MA5/MA12 · 成交量副图 · 实时金价)

local abs, floor, min, max, sin = math.abs, math.floor, math.min, math.max, math.sin
local fmt, match, gmatch = string.format, string.match, string.gmatch

local NUM_BARS = 24

local SYMBOLS = {
  { id = "118.AU9999", code = "AU9999", title = "上海金9999", unit = "CNY/g",  dec = 2, base = 778.50, step = 1.35 },
  { id = "122.XAU",    code = "XAUUSD", title = "伦敦现货金", unit = "USD/oz", dec = 1, base = 3352.0, step = 6.50 },
}

local PERIODS = {
  { klt = "15",  tag = "15M", label = "15分" },
  { klt = "60",  tag = "1H",  label = "1小时" },
  { klt = "101", tag = "1D",  label = "日K" },
  { klt = "5",   tag = "5M",  label = "5分" },
}

local THEMES = {
  [0] = {
    name     = "PRO",
    upStroke = "#f23645", upFill = "#24080c", upBadge = "#360c12",
    dnStroke = "#089981", dnFill = "#089981", dnBadge = "#072b24",
    maFast   = "#e6b85c", maSlow = "#5c87e8",
    grid     = "#131720", divider = "#1b202c",
    textMain = "#f4f6fa", textSub = "#8a94a6", textDim = "#596273",
    goldTag  = "#d9b468", tagBg   = "#17140d"
  },
  [1] = {
    name     = "GOLD",
    upStroke = "#e3ae4c", upFill = "#241a08", upBadge = "#2e2109",
    dnStroke = "#4d7f9e", dnFill = "#4d7f9e", dnBadge = "#0d202e",
    maFast   = "#f5e6c4", maSlow = "#7a68c8",
    grid     = "#141418", divider = "#221f18",
    textMain = "#faf6ee", textSub = "#9c9588", textDim = "#666055",
    goldTag  = "#e6ba63", tagBg   = "#1c160b"
  }
}

local symIdx = 1
local perIdx = 1
local thmIdx = 0

local bars = {}
local histBars = {}
local preClose = 0.0
local dayHigh = 0.0
local dayLow = 0.0
local liveReady = false
local isLoading = false
local httpStatus = 0
local lastParsedUrl = ""
local lastParsedBody = ""
local viewRev = 1

local function clamp(v, lo, hi)
  if v < lo then return lo end
  if v > hi then return hi end
  return v
end

local function bumpView()
  viewRev = (viewRev % 30000) + 1
end

local function fmtPrice(sym, val)
  if sym.dec == 1 then return fmt("%.1f", val) end
  return fmt("%.2f", val)
end

local function buildFallbackBars(sym, pIdx)
  bars = {}
  histBars = {}
  local price = sym.base + (pIdx - 2) * sym.step * 1.2
  preClose = price - sym.step * 0.6
  local seed = symIdx * 131 + pIdx * 67
  local totalGen = NUM_BARS + 12
  for i = 1, totalGen do
    seed = (seed * 1103515245 + 12345) & 0x7fffffff
    local r1 = ((seed % 1000) / 1000.0) - 0.48
    seed = (seed * 1103515245 + 12345) & 0x7fffffff
    local r2 = ((seed % 1000) / 1000.0)
    seed = (seed * 1103515245 + 12345) & 0x7fffffff
    local r3 = ((seed % 1000) / 1000.0)
    local drift = sin(i * 0.42 + pIdx) * 0.35
    local o = price
    local delta = (r1 + drift * 0.38) * sym.step * 1.5
    local c = o + delta
    local hi = max(o, c) + (0.15 + r2 * 0.72) * sym.step
    local lo = min(o, c) - (0.15 + r3 * 0.72) * sym.step
    local vol = 3500 + floor((abs(delta) / sym.step + r2 * 0.75) * 6200)
    local totalMin = 9 * 60 + i * 15
    histBars[i] = {
      t = fmt("%02d:%02d", floor(totalMin / 60) % 24, totalMin % 60),
      o = o, c = c, h = hi, l = lo, v = vol
    }
    price = c
  end
  for i = 13, totalGen do
    bars[#bars + 1] = histBars[i]
  end
  dayHigh, dayLow = bars[1].h, bars[1].l
  for i = 2, #bars do
    if bars[i].h > dayHigh then dayHigh = bars[i].h end
    if bars[i].l < dayLow  then dayLow  = bars[i].l end
  end
  liveReady = false
  bumpView()
end

local function parseEastmoneyJson(body, sym)
  if not body or #body < 32 then return false end
  local parsed = {}
  local count = 0
  for item in gmatch(body, '"(%d%d%d%d%-%d%d%-%d%d[^"]*)"') do
    local dtStr, o, c, h, l, v = match(item, "^([^,]+),([%-%d%.]+),([%-%d%.]+),([%-%d%.]+),([%-%d%.]+),([%-%d%.]+)")
    if dtStr and o and c and h and l then
      count = count + 1
      local shortT = match(dtStr, "(%d%d:%d%d)$") or match(dtStr, "%d%d%d%d%-(%d%d%-%d%d)$") or dtStr
      local dayTag = match(dtStr, "^(%d%d%d%d%-%d%d%-%d%d)") or dtStr
      parsed[count] = {
        t = shortT,
        d = dayTag,
        o = tonumber(o) or sym.base,
        c = tonumber(c) or sym.base,
        h = tonumber(h) or sym.base,
        l = tonumber(l) or sym.base,
        v = tonumber(v) or 1000
      }
    end
  end
  if count < 4 then return false end

  histBars = parsed
  local out = {}
  local startIdx = max(1, count - NUM_BARS + 1)
  for i = startIdx, count do
    out[#out + 1] = parsed[i]
  end
  bars = out

  local lastDay = parsed[count].d
  preClose = (count >= 2) and parsed[count - 1].c or parsed[count].o
  dayHigh, dayLow = parsed[count].h, parsed[count].l
  if PERIODS[perIdx].klt ~= "101" then
    local foundPrevDay = false
    for i = count, 1, -1 do
      if parsed[i].d == lastDay then
        if parsed[i].h > dayHigh then dayHigh = parsed[i].h end
        if parsed[i].l < dayLow  then dayLow  = parsed[i].l end
      else
        preClose = parsed[i].c
        foundPrevDay = true
        break
      end
    end
    if not foundPrevDay then
      preClose = bars[1].o
      for i = 1, #bars do
        if bars[i].h > dayHigh then dayHigh = bars[i].h end
        if bars[i].l < dayLow  then dayLow  = bars[i].l end
      end
    end
  end
  liveReady = true
  bumpView()
  return true
end

local function savePrefs()
  kv.set("sym", symIdx)
  kv.set("per", perIdx)
  kv.set("thm", thmIdx)
end

function init()
  symIdx = clamp(floor(tonumber(kv.get("sym", 1)) or 1), 1, #SYMBOLS)
  perIdx = clamp(floor(tonumber(kv.get("per", 1)) or 1), 1, #PERIODS)
  thmIdx = clamp(floor(tonumber(kv.get("thm", 0)) or 0), 0, 1)
  buildFallbackBars(SYMBOLS[symIdx], perIdx)
  if gfx and gfx.autoClear then gfx.autoClear(false) end
  if sys and sys.budget then sys.budget(360000) end
end

function on_primary()
  symIdx = (symIdx % #SYMBOLS) + 1
  lastParsedBody = ""
  buildFallbackBars(SYMBOLS[symIdx], perIdx)
  savePrefs()
  sfx.tone("sine", 55, 880, 1175, 0.28)
end

function on_secondary()
  perIdx = (perIdx % #PERIODS) + 1
  lastParsedBody = ""
  buildFallbackBars(SYMBOLS[symIdx], perIdx)
  savePrefs()
  sfx.tone("sine", 50, 740, 988, 0.25)
end

function on_knock()
  thmIdx = 1 - thmIdx
  bumpView()
  savePrefs()
  sfx.tone("sine", 55, 1046, 1318, 0.26)
end

function on_tilt(dir)
  if dir == 1 or dir == -1 then
    perIdx = ((perIdx - 1 + (dir > 0 and 1 or (#PERIODS - 1))) % #PERIODS) + 1
    lastParsedBody = ""
    buildFallbackBars(SYMBOLS[symIdx], perIdx)
    savePrefs()
    sfx.tone("sine", 45, 680, 880, 0.22)
  end
end

function on_config_get()
  local sym = SYMBOLS[symIdx]
  local per = PERIODS[perIdx]
  local lastBar = bars[#bars]
  local curP = lastBar and lastBar.c or sym.base
  return fmt('{"ok":true,"symbol":"%s","period":"%s","theme":%d,"live":%s,"httpStatus":%d,"bars":%d,"price":%.2f,"preClose":%.2f}',
    sym.code, per.tag, thmIdx, liveReady and "true" or "false", httpStatus, #bars, curP, preClose)
end

function step(dt, inp)
  local sym = SYMBOLS[symIdx]
  local per = PERIODS[perIdx]
  local reqCount = NUM_BARS + 8
  local ttl = liveReady and 30 or 3
  local url = "http://push2his.eastmoney.com/api/qt/stock/kline/get?secid=" .. sym.id ..
              "&fields1=f1,f2,f3&fields2=f51,f52,f53,f54,f55,f56&klt=" .. per.klt ..
              "&fqt=0&end=20500101&lmt=" .. reqCount
  local body, st, loading = net.http_get(url, ttl)
  if st and st ~= 0 then httpStatus = st end
  local prevLoad = isLoading
  isLoading = loading and true or false
  if prevLoad ~= isLoading then bumpView() end

  if body and (body ~= lastParsedBody or url ~= lastParsedUrl) then
    lastParsedBody = body
    lastParsedUrl = url
    parseEastmoneyJson(body, sym)
  end
end

local function drawTerminal2D()
  gfx.clear("#000000")
  local sym = SYMBOLS[symIdx]
  local per = PERIODS[perIdx]
  local th  = THEMES[thmIdx] or THEMES[0]
  local n   = #bars
  if n == 0 then return end

  local lastBar  = bars[n]
  local curPrice = lastBar.c
  local baseRef  = (preClose > 0) and preClose or bars[1].o
  local chg      = curPrice - baseRef
  local chgPct   = (baseRef > 0) and (chg / baseRef * 100.0) or 0.0
  local isUp     = (chg >= 0.0)
  local dirCol   = isUp and th.upStroke or th.dnStroke
  local badgeBg  = isUp and th.upBadge  or th.dnBadge
  local signStr  = isUp and "+" or ""

  gfx.text(sym.title, 10, 13, 11, "left", th.goldTag, 0.98, -1, "middle", true)

  gfx.roundRect(78, 6, 68, 14, 3, true, th.tagBg, 0.95)
  gfx.lineWidth(1.0)
  gfx.roundRect(78, 6, 68, 14, 3, false, th.goldTag, 0.35)
  gfx.text(sym.code .. " · " .. per.tag, 112, 13, 9, "center", th.goldTag, 0.92, -1, "middle", "monospace")

  local stCol = liveReady and "#089981" or (isLoading and "#d9b468" or th.textDim)
  local stStr = liveReady and "LIVE" or (isLoading and "SYNC" or "OFFLINE")
  gfx.circle(155, 13, 2.2, true, stCol, 1, 0.95)
  gfx.text(stStr, 161, 13, 8, "left", stCol, 0.85, -1, "middle", "monospace")

  local heroStr = fmtPrice(sym, curPrice)
  gfx.text(heroStr, 10, 36, 23, "left", th.textMain, 1.0, -1, "middle", "bold monospace")
  local heroW = gfx.measureText and gfx.measureText(heroStr, 23) or 86

  local pctStr = fmt("%s%.2f%%", signStr, chgPct)
  local chgValStr = fmt("%s%s", signStr, fmtPrice(sym, chg))
  local bx = 16 + heroW
  gfx.roundRect(bx, 23, 54, 15, 3, true, badgeBg, 0.96)
  gfx.roundRect(bx, 23, 54, 15, 3, false, dirCol, 0.55)
  gfx.text(pctStr, bx + 27, 30.5, 9, "center", dirCol, 1.0, -1, "middle", "bold monospace")
  gfx.text(chgValStr .. "  " .. sym.unit, bx + 1, 44, 8, "left", th.textSub, 0.82, -1, "middle", "monospace")

  gfx.text("HIGH", 232, 13, 8, "left",  th.textDim, 0.85, -1, "middle", "monospace")
  gfx.text(fmtPrice(sym, dayHigh), 311, 13, 9, "right", th.textMain, 0.92, -1, "middle", "monospace")
  gfx.text("LOW",  232, 27, 8, "left",  th.textDim, 0.85, -1, "middle", "monospace")
  gfx.text(fmtPrice(sym, dayLow),  311, 27, 9, "right", th.textMain, 0.92, -1, "middle", "monospace")
  gfx.text("PREV", 232, 41, 8, "left",  th.textDim, 0.85, -1, "middle", "monospace")
  gfx.text(fmtPrice(sym, baseRef), 311, 41, 9, "right", th.textSub,  0.88, -1, "middle", "monospace")

  gfx.line(10, 52.5, 311, 52.5, th.divider, 1.0, 0.95)

  local CHART_L, CHART_R = 10.0, 263.0
  local CHART_T, CHART_B = 68.0, 182.0
  local CHART_H = CHART_B - CHART_T

  local minP, maxP, maxV = 1e18, -1e18, 1
  local hiIdx, loIdx = 1, 1
  for i = 1, n do
    local b = bars[i]
    if b.l < minP then minP = b.l; loIdx = i end
    if b.h > maxP then maxP = b.h; hiIdx = i end
    if b.v > maxV then maxV = b.v end
  end
  local spanP = max(maxP - minP, sym.step * 0.4)
  local padMin = minP - spanP * 0.11
  local padMax = maxP + spanP * 0.11
  local padSpan = max(padMax - padMin, 0.01)

  local function py(p)
    return CHART_B - ((p - padMin) / padSpan) * CHART_H
  end

  for g = 0, 3 do
    local gp = minP + spanP * (1.0 - g / 3.0)
    local gy = floor(py(gp)) + 0.5
    gfx.line(CHART_L, gy, CHART_R, gy, th.grid, 1.0, 0.95)
    gfx.text(fmtPrice(sym, gp), 311, gy, 8, "right", th.textDim, 0.85, -1, "middle", "monospace")
  end
  gfx.line(265.5, 54, 265.5, 221, th.grid, 1.0, 0.95)

  local pitchX = (CHART_R - CHART_L - 8.0) / max(1, n - 1)
  local halfW  = 3.0

  local yLatest = floor(py(curPrice)) + 0.5
  if gfx.dash then gfx.dash(2.5, 2.5) end
  gfx.line(CHART_L, yLatest, 265.0, yLatest, dirCol, 1.0, 0.55)
  if gfx.dash then gfx.dash(0, 0) end

  local ma5Val, ma12Val = curPrice, curPrice
  local ma5X, ma5Y = {}, {}
  local ma12X, ma12Y = {}, {}

  for i = 1, n do
    local b = bars[i]
    local cx = floor(CHART_L + 4.0 + (i - 1) * pitchX) + 0.5
    local up = (b.c >= b.o)
    local colS = up and th.upStroke or th.dnStroke
    local yH = floor(py(b.h)) + 0.5
    local yL = floor(py(b.l)) + 0.5
    local yO = py(b.o)
    local yC = py(b.c)
    local yTop = floor(min(yO, yC)) + 0.5
    local yBot = floor(max(yO, yC)) + 0.5
    if yBot - yTop < 1.0 then yBot = yTop + 1.0 end

    if up then
      if yH < yTop then gfx.line(cx, yH, cx, yTop, colS, 1.0, 0.96) end
      if yL > yBot then gfx.line(cx, yBot, cx, yL, colS, 1.0, 0.96) end
      gfx.rect(cx - halfW, yTop, halfW * 2.0, yBot - yTop, true, th.upFill, 0.95)
      gfx.lineWidth(1.0)
      gfx.rect(cx - halfW, yTop, halfW * 2.0, yBot - yTop, false, colS, 0.98)
    else
      if yL > yH then gfx.line(cx, yH, cx, yL, colS, 1.0, 0.94) end
      gfx.rect(cx - halfW, yTop, halfW * 2.0, yBot - yTop, true, th.dnFill, 0.95)
    end

    local hOff = #histBars - n
    local hIdx = hOff + i
    local w5 = min(5, hIdx)
    local s5 = 0.0
    for j = hIdx - w5 + 1, hIdx do s5 = s5 + histBars[j].c end
    ma5Val = s5 / w5
    ma5X[i], ma5Y[i] = cx, py(ma5Val)

    local w12 = min(12, hIdx)
    local s12 = 0.0
    for j = hIdx - w12 + 1, hIdx do s12 = s12 + histBars[j].c end
    ma12Val = s12 / w12
    ma12X[i], ma12Y[i] = cx, py(ma12Val)
  end

  if n >= 2 then
    gfx.beginPath()
    gfx.moveTo(ma12X[1], ma12Y[1])
    for i = 2, n do gfx.lineTo(ma12X[i], ma12Y[i]) end
    gfx.strokeStyle(th.maSlow)
    gfx.lineWidth(1.05)
    gfx.alpha(0.78)
    gfx.stroke()

    gfx.beginPath()
    gfx.moveTo(ma5X[1], ma5Y[1])
    for i = 2, n do gfx.lineTo(ma5X[i], ma5Y[i]) end
    gfx.strokeStyle(th.maFast)
    gfx.lineWidth(1.25)
    gfx.alpha(0.95)
    gfx.stroke()
    gfx.alpha(1.0)
  end

  gfx.text("MA5 " .. fmtPrice(sym, ma5Val),   11, 59, 8, "left", th.maFast, 0.92, -1, "middle", "monospace")
  gfx.text("MA12 " .. fmtPrice(sym, ma12Val), 88, 59, 8, "left", th.maSlow, 0.85, -1, "middle", "monospace")

  local hx = floor(CHART_L + 4.0 + (hiIdx - 1) * pitchX) + 0.5
  local hy = clamp(py(maxP), CHART_T - 2, CHART_B)
  local hRight = (hiIdx <= n * 0.62)
  gfx.line(hx, hy, hx + (hRight and 7 or -7), hy, th.textSub, 1.0, 0.75)
  gfx.text(fmtPrice(sym, maxP), hx + (hRight and 9 or -9), hy, 8, hRight and "left" or "right", th.textMain, 0.88, -1, "middle", "monospace")

  local lx = floor(CHART_L + 4.0 + (loIdx - 1) * pitchX) + 0.5
  local ly = clamp(py(minP), CHART_T, CHART_B + 2)
  local lRight = (loIdx <= n * 0.62)
  gfx.line(lx, ly, lx + (lRight and 7 or -7), ly, th.textSub, 1.0, 0.75)
  gfx.text(fmtPrice(sym, minP), lx + (lRight and 9 or -9), ly, 8, lRight and "left" or "right", th.textSub, 0.85, -1, "middle", "monospace")

  local tagY = clamp(yLatest, CHART_T, CHART_B)
  gfx.roundRect(266, tagY - 6.5, 48, 13, 2, true, dirCol, 0.98)
  gfx.text(fmtPrice(sym, curPrice), 290, tagY, 8, "center", "#ffffff", 1.0, -1, "middle", "bold monospace")

  gfx.line(10, 187.5, 265, 187.5, th.grid, 1.0, 0.95)
  gfx.text("VOL", 11, 194, 7, "left", th.textDim, 0.70, -1, "middle", "monospace")

  local VOL_B = 220.0
  local VOL_H = 26.0
  for i = 1, n do
    local b = bars[i]
    local cx = floor(CHART_L + 4.0 + (i - 1) * pitchX) + 0.5
    local up = (b.c >= b.o)
    local vh = max(1.5, floor(((b.v or 0) / maxV) * VOL_H + 0.5))
    if up then
      gfx.rect(cx - halfW + 0.5, VOL_B - vh, (halfW - 0.5) * 2.0, vh, true, th.upStroke, 0.42)
    else
      gfx.rect(cx - halfW + 0.5, VOL_B - vh, (halfW - 0.5) * 2.0, vh, true, th.dnStroke, 0.42)
    end
  end
  gfx.line(10, 221.5, 311, 221.5, th.grid, 1.0, 0.95)

  local tickIndices = { 1, 9, 17, n }
  for k = 1, #tickIndices do
    local idx = clamp(tickIndices[k], 1, n)
    local tx = floor(CHART_L + 4.0 + (idx - 1) * pitchX) + 0.5
    local al = (k == 1) and "left" or "center"
    if k == 1 then tx = 10 end
    gfx.text(bars[idx].t or "", tx, 231, 8, al, th.textDim, 0.85, -1, "middle", "monospace")
  end
  gfx.text(th.name, 311, 231, 8, "right", th.goldTag, 0.65, -1, "middle", "monospace")
end

function render(inp)
  inp = inp or {}
  local thumb = inp.thumbnail and true or false
  local cacheKey = ((symIdx * 16 + perIdx) * 4 + thmIdx) * 32768 + viewRev + (thumb and 1 or 0)
  if not (gfx.bgCache and gfx.bgCache(cacheKey)) then
    drawTerminal2D()
    if gfx.bgSave then gfx.bgSave(cacheKey) end
  end
  if sys and sys.fps and not thumb then
    sys.fps(isLoading and 15 or 4)
  end
end
