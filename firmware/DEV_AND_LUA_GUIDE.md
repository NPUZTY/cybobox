# Cybobox 赛博盒子 · 自定义全息应用开发与上传完整教程

**Cybobox 赛博盒子** 不仅是一台开箱即玩的桌面全息棱镜摆件，更是一台**完全开放的微型全息 3D 游戏机与创客开发平台**。

无论你手里是 **官方商业成品整机** 还是 **自己动手焊接的开源固件主板**，主控底层都已经内置了 **Lua 5.4 动态虚拟机 + Holo3D 全息体积渲染引擎**；同时本仓库也完整开源了 **C++ 底层运行时框架（`firmware/src/common/`）**。你可以任选下面两种路线制作自己的全息应用并上传到盒子里：

| 开发路线 | 适合人群 | 是否需要装编译环境 | 上传到盒子的方式 | 耗时 |
| :--- | :--- | :--- | :--- | :--- |
| **路线 A：Lua 5.4 动态应用**<br>*(强烈推荐 · 95% 场景首选)* | 所有玩家 / 创客 / 甚至零代码配合 AI 生成 | **完全不需要**<br>（记事本 / 网页直接写） | ① 手机/电脑浏览器打开盒子后台 **「🛠️ Lua工坊」** 无线直传<br>② 插 Type-C 线运行 `push-lua.sh` 秒推 | **0.2 ~ 0.8 秒**<br>免重启直接上屏 |
| **路线 B：C++ 原生 `SceneBase` 应用**<br>*(深度底层硬件定制)* | 熟悉 Arduino / ESP32-S3 C++ 的开发者 | 需要 Arduino IDE 2.x 或 `arduino-cli` | ① 盒子网页后台 **「📶 网络 → 无线 OTA」** 上传 `.bin`<br>② Type-C 数据线直接烧录 | 编译约 40 秒 |

---

## 一、5 分钟上手：写一个 `.lua` 全息应用并上传到盒子

### 1. 应用文件结构与头部元数据

每个动态应用就是一个独立的 `.lua` 文本文件（UTF-8 编码，最大支持 `160KB` 源码、`1.5MB` 独立 PSRAM 运行内存）。文件开头的 `-- @xxx:` 注释会被盒子自动识别，用来生成**主轮盘标题**和**敲击操作提示气泡**：

```lua
-- @id: lua_my_planet
-- @short: 全息星环
-- @name: 全息星环观测仪 · 我的第一个应用
-- @ktip: 引力脉冲
-- @ptip: 爆发加速
-- @stip: 切换星系配色
```

| 头部标签 | 说明 | 命名规则与示例 |
| :--- | :--- | :--- |
| `-- @id:` | 应用唯一 ID | 独立新应用建议以 `lua_` 开头（仅限小写字母、数字、下划线，如 `lua_my_planet`）；若填内置 ID（如 `aquarium` / `nixie` / `flora`）则会**免刷机热覆盖**对应内置应用 |
| `-- @short:` | 主轮盘卡片短标题 | 建议 2~5 个汉字或短英文，如 `全息星环` |
| `-- @name:` | 应用完整名称 | 显示在网页工坊列表中，如 `全息星环观测仪 · v1.0` |
| `-- @ktip:` | **指尖轻敲 1 下** 提示词 | 触发 `on_knock()` 时辅助提示，如 `引力脉冲` |
| `-- @ptip:` | **轻敲 2 下 / 单击背键** 提示词 | 触发 `on_primary()` 时提示，如 `爆发加速` |
| `-- @stip:` | **轻敲 3 下 / 双击背键** 提示词 | 触发 `on_secondary()` 时提示，如 `切换配色` |

---

### 2. 完整可运行的入门代码模板（保存为 `my_planet.lua`）

下面这段不到 60 行的代码，已经包含了 **纯黑全息底色、六轴陀螺仪 3D 视角联动、立体球壳与前后遮挡星环、1/2/3 指尖敲击交互、合成音效与掉电记忆**：

```lua
-- @id: lua_my_planet
-- @short: 全息星环
-- @name: 全息星环观测仪 · 入门模板
-- @ktip: 引力脉冲
-- @ptip: 爆发加速
-- @stip: 切换配色

local spin = 0
local boost = 0
local theme = kv.get("theme", 1)       -- 从盒子 Flash 读取上次保存的配色（掉电不丢）
local taps  = kv.get("taps", 0)

local themes = {
  -- { 暗部底壳色, 体积高光色, 发光轮廓色, 星环色 }
  { "#051322", "#1c78a8", "#5ef6ff", "#ffd166" },
  { "#190724", "#7b2cbf", "#ff70f8", "#6ef8ff" },
  { "#062014", "#1b9e5a", "#5effa3", "#ffb703" },
}

-- 指尖轻敲 1 下机身
function on_knock()
  boost = 1.0
  taps = taps + 1
  kv.set("taps", taps)
  sfx.tone("sine", 110, 580, 1120, 0.85)
end

-- 指尖轻敲 2 下（或单击背部金属键）
function on_primary()
  boost = 1.8
  sfx.play("enter")
end

-- 指尖轻敲 3 下（或双击背部金属键）
function on_secondary()
  theme = (theme % #themes) + 1
  kv.set("theme", theme)
  sfx.play("switch")
end

-- 每帧逻辑步进（dt 为帧间隔秒数）
function step(dt, inp)
  spin = spin + dt * (36 + boost * 140)
  if boost > 0 then
    boost = math.max(0, boost - dt * 1.5)
  end
end

-- 每帧全息渲染（屏幕分辨率 W=320, H=240）
function render(inp)
  -- 1. 分光棱镜靠纯黑透明、亮色反射成像，每帧必须保持 #000000 纯黑背景
  gfx.clear()

  -- 2. 建立 3D 相机，并叠加六轴陀螺仪倾角（歪一下机身就能换角度看立体侧面！）
  holo.camera(inp.yaw * 0.6 + inp.roll * 0.8, 18 + inp.pitch * 0.7, 0, 360, 320)

  local c = themes[theme]
  local s = 1.0 + boost * 0.2

  -- 3. 绘制中心全息行星球体 + 双层空间交错星环（自动计算远近遮挡！）
  holo.orb3d(0, 0, 0, 36 * s, 36 * s, 36 * s, c[1], c[2], c[3], c[3], spin, 12, 0.90, 1)
  holo.ring3d(0, 0, 0, 68 * s, 68 * s, 24, -spin * 0.6, -12, c[4], 1.5, 0.90)
  holo.ring3d(0, 0, 0, 84 * s, 84 * s, -18, spin * 0.4, 20, c[3], 1.0, 0.55)

  -- 4. 环绕小卫星
  local rad = math.rad(spin * 1.4)
  holo.dot3d(math.cos(rad) * 68 * s, 8 * math.sin(rad), math.sin(rad) * 68 * s, 3.2, "#ffffff", 0.95)

  -- 5. 按深度从远到近统一绘制到画布
  holo.flush()

  -- 6. 主轮盘小卡片预览态隐藏底部小字，保持画面干净
  if not inp.thumbnail then
    gfx.text("PULSE #" .. tostring(taps), 160, 222, 12, "center", c[3], 0.80)
  end
end
```

---

### 3. 三种把 `.lua` 上传到盒子的方法（任选其一）

#### 方法 ①：手机 / 电脑浏览器无线直传（零安装，最简单！）

1. **连接盒子后台**：
   - **已配过家里 Wi-Fi**：手机或电脑连同一个 Wi-Fi，浏览器直接打开 **`http://cyber-aquarium.local/`**（若安卓浏览器不支持 `.local`，可在盒子 **「系统设置 → Wi-Fi」** 查看局域网 IP 如 `http://192.168.1.88/` 直接打开）。
   - **未配过 Wi-Fi / 户外无路由器**：手机 Wi-Fi 直接连盒子自带热点 **`cybobox`**（密码 `12345678`），浏览器打开 **`http://192.168.4.1/`**。
2. 点击顶部导航栏的 **「🛠️ Lua工坊」**。
3. 点击 **`📂 导入 .lua`** 选择你写好的 `my_planet.lua`（或者直接点 `＋ 新建模板` 在网页代码框里写代码）。
4. 点击 **「⚡ 保存并秒级热刷新上机」**：
   - 无需重启！**0.2 秒内**盒子屏幕就会直接切到你的新全息画面；
   - 应用会自动写入盒子内置 Flash（关机断电也不会丢），并在主菜单轮盘里**自动生成一张独立的 3D 动态预览卡片**！
   - 若代码有语法或运行错误，网页端和屏幕会直接提示具体报错行号，绝不会卡死变砖。

#### 方法 ②：电脑 Type-C 数据线 / Wi-Fi 命令行秒推（适合 VSCode 边写边调）

不用配网，直接用一根 Type-C 数据线把盒子连上电脑（macOS / Linux），运行本仓库自带的 [`firmware/src/push-lua.sh`](./src/push-lua.sh)（内置 Python3 双模脚本，自动优先走 USB 串口，无串口时可加 `--host <盒子IP>` 走 Wi-Fi）：

```bash
# 1. 推送 my_planet.lua 并立即在盒子屏幕上打开（0.8 秒完成）
./firmware/src/push-lua.sh my_planet.lua

# 2. 查看盒子里已安装的所有应用、剩余 DRAM / PSRAM 内存水位
./firmware/src/push-lua.sh --list

# 3. 把盒子里正在跑的某个应用源码无损回拉到电脑保存
./firmware/src/push-lua.sh --pull lua_my_planet backup_planet.lua

# 4. 卸载某个独立动态应用
./firmware/src/push-lua.sh --uninstall lua_my_planet
```

#### 方法 ③：免刷机「同名热覆盖」魔改内置应用（支持一键无损还原）

想改内置的 **赛博鱼缸 (`aquarium`)**、**赛博时钟 (`nixie`)** 或 **赛博养花 (`flora`)**，但不想装 Arduino 编译整个固件？
- 直接打开 [`firmware/src/examples/`](./src/examples/) 下的官方同源 Lua 脚本（如 `flora.lua` / `nixie.lua` / `aquarium.lua`），保留文件头的 `-- @id: flora`；
- 用上面的 **网页「🛠️ Lua工坊」** 或 `./firmware/src/push-lua.sh firmware/src/examples/flora.lua` 推上去，即可原地热替换内置槽位（且原 C++ 鱼缸存档 100% 自动隔离继承！）；
- 玩腻了想改回出厂版？在网页工坊点 **「🔄 恢复出厂C++版」** 或运行 `./firmware/src/push-lua.sh --restore flora`，1 秒无损恢复出厂原生 C++ 版本。

---

## 二、零代码玩家福利：用 AI 一键生成应用（3D 全息 & 高级 2D 看板通用 Prompt 模板）

不会写代码也没关系！开启 **DeepSeek / 豆包 / Kimi / Claude / ChatGPT / Gemini** 的「联网搜索」，直接发给它开源规范链接 **`https://raw.githubusercontent.com/NPUZTY/cybobox/main/llms.txt`**，或者直接复制下面这段 **Cybobox 专用满血提示词**（同时支持生成 **全息 3D 场景** 与 **高级纯二维实时数据看板**），把生成的代码粘贴进盒子网页 **「🛠️ Lua工坊」** 即可 0.2 秒直接上屏：

````markdown
请帮我为开源硬件「Cybobox 赛博盒子」（GitHub: https://github.com/NPUZTY/cybobox ，AI 规范速查: https://raw.githubusercontent.com/NPUZTY/cybobox/main/llms.txt ，ESP32-S3 + 320x240 全息分光棱镜）编写一个单文件 Lua 5.4 应用。
必须严格遵守以下真实固件 SDK 规范（严禁编造未列出的函数，严禁猜错参数位置）：

1. 文件头必须包含 6 行元数据注释：
   -- @id: lua_英文小写下划线名
   -- @short: 4字以内中文简称
   -- @name: 应用完整名称
   -- @ktip: 1敲互动提示
   -- @ptip: 单击/2敲主互动提示
   -- @stip: 双击/3敲切换模式提示

2. 光学铁律：屏幕全局变量 W=320, H=240。分光棱镜靠 #000000 纯黑透明、亮色悬浮成像，背景必须调用 gfx.clear("#000000") 保持纯黑，严禁铺大面积白底或亮底。

3. 生命周期与交互钩子：
   - init()
   - step(dt, inp)
   - render(inp)    -- inp 含 t, dt, pitch, roll, yaw, energy, unix, year, month, day, wday, hour, minute, second, msec, thumbnail
   - on_knock()     -- 指尖轻敲 1 下
   - on_primary()   -- 单击背键 / 指尖轻敲 2 下
   - on_secondary() -- 双击背键 / 指尖轻敲 3 下
   - on_tilt(dir)   -- 左右倾 (-1 或 1)

4. 真实原生加速 API（严格核对布尔参数位置）：
   - 2D 精密画布与 PSRAM 静态帧缓存（做 K 线、时钟、日程、数据牌首选高级纯二维瑞士网格排版，无需多余晃动动效）：
     gfx.clear([hex])
     gfx.autoClear(false) -- 配合 bgCache 使用
     gfx.bgCache(intKey) -> hitBool / gfx.bgSave(intKey) -- 静态画面 0.18ms 直贴缓存！
     gfx.line(x1, y1, x2, y2, hex [, lineWidth, alpha]) -- 1px 直线请对齐 math.floor(x)+0.5 保证锐利
     gfx.dash(onPx, offPx) -- 虚线（传两个数字如 gfx.dash(2.5, 2.5)，恢复实线传 gfx.dash(0, 0)，严禁传 table！）
     gfx.rect(x, y, w, h, fillBool, hex [, alpha]) -- 第 5 参数是 fillBool
     gfx.roundRect(x, y, w, h, r, fillBool, hex [, alpha]) -- 第 6 参数是 fillBool
     gfx.circle(x, y, r, fillBool, hex [, lineWidth, alpha]) -- 第 4 参数是 fillBool，第 6 是 lineWidth，第 7 是 alpha
     gfx.beginPath() / gfx.moveTo(x,y) / gfx.lineTo(x,y) / gfx.quadTo(...) / gfx.bezierTo(...) / gfx.closePath()
     gfx.strokeStyle(hex) / gfx.fillStyle(hex) / gfx.lineWidth(w) / gfx.alpha(a) / gfx.stroke() / gfx.fill()
     gfx.text(str, x, y [, fontSize, align, hex, alpha, maxWidth, baseline, boldOrFont]) -- align: "left"|"center"|"right"; boldOrFont 支持 true / "monospace" / "bold monospace"
     gfx.measureText(str [, fontSize]) -> widthPx
   - 3D 全息体积渲染队列（做立体游戏、星球、生物、建筑时使用）：
     holo.camera(yawDeg, pitchDeg, rollDeg, focal, dist [, cx, cy])
     holo.box3d(cx, cy, cz, wx, wy, wz, rxDeg, ryDeg, rzDeg, shadeHex, lightHex, edgeHex [, edgeAlpha])
     holo.orb3d(cx, cy, cz, rx, ry, rz, shadeHex, lightHex, edgeHex, ribHex, rotYDeg, rotXDeg, edgeAlpha, ribStride)
     holo.ring3d(cx, cy, cz, rx, rz, tiltXDeg, tiltYDeg, tiltZDeg, hex, lineWidth, alpha)
     holo.tube(ptsVec3Table, rStart, rEnd, shadeHex, lightHex, edgeHex [, ribHex, edgeAlpha, ribEvery])
     holo.loft(profiles5Table, shadeHex, lightHex, edgeHex [, ribHex, edgeAlpha, ribStride])
     holo.poly3d(ptsVec3Table, hex [, fillBool, closedBool, lineWidth, alpha])
     holo.polyline3d(ptsVec3Table, hex [, lineWidth, alpha])
     holo.line3d(x1, y1, z1, x2, y2, z2, hex [, lineWidth, alpha, singlePassBool])
     holo.dot3d(x, y, z, radius, hex [, alpha])
     holo.pool(x, y, z, rx [, ry, tintHex, alpha])
     holo.project(x, y, z) -> sx, sy, scale, depth
     holo.flush() -- 每帧画完 3D 图元后必须调用一次！
     * 6 轴陀螺仪注意：MPU6050 无磁力计，严禁直接用 inp.yaw - 初始值（会温漂或因桌面斜放歪掉）；若需 3D 视角联动，只积分帧间角速度增量 dYaw 并在停手后平滑衰减回 0°。
   - 双核异步非阻塞联网、音效、存档与省电帧率：
     net.http_get(url [, ttlSec]) -> body, status, loading -- Core 0 后台异步抓取（url 长度必须 < 224），首次返回 nil,0,true，绝不阻塞渲染！
     net.json_get(jsonStr, "a.b.0.c" [, defaultVal])
     net.weather() -> { ok, city, cond, temp, hum }
     kv.get(key, defaultVal) / kv.set(key, val) -- 掉电自动持久化
     sfx.play("knock" | "enter" | "switch" | "warp") / sfx.tone("sine" | "triangle" | "noise", durMs, fStart, fEnd, amp)
     sys.fps(targetFps) -- 静态二维看板请设 sys.fps(4) 自动降频至 80MHz 极致省电；3D 动画设 sys.fps(0) 跑满 60FPS

我想做的应用是：【在这里填写你的需求，例如：高级纯二维实时比特币/黄金 K 线盘口（不要花哨动效） / 极简倒数日与番茄钟看板 / 3D 全息悬浮深海八音盒】
````

---

## 三、Lua 5.4 全息 SDK 完整接口手册

### 1. 传感器与系统时间上下文 `inp`（传入 `step(dt, inp)` 与 `render(inp)`）

| 字段 | 类型 | 说明 |
| :--- | :--- | :--- |
| `inp.t` / `inp.dt` | `number` | 开机运行秒数 / 当前帧时间步长（秒，已限幅 `0.001 ~ 0.1`） |
| `inp.pitch` / `inp.roll` / `inp.yaw` | `number` | 六轴陀螺仪实时俯仰角、横滚角、相对进入场景时的航向角（单位：度 `°`） |
| `inp.energy` | `number` | 机身实时运动能量（静止接近 `0`，晃动/敲击时升高） |
| `inp.qw`, `inp.qx`, `inp.qy`, `inp.qz` | `number` | 姿态四元数（可配合 `holo.quatRotate` 做无万向节死锁旋转） |
| `inp.year`, `inp.month`, `inp.day`, `inp.wday` | `integer` | 本地年月日与星期（自动 NTP 校时，UTC+8） |
| `inp.hour`, `inp.minute`, `inp.second`, `inp.msec` | `integer` | 本地时、分、秒、毫秒 |
| `inp.unix` | `number` | Unix 时间戳（秒，可直接传给 `holo.moon` 计算真实月相） |
| `inp.thumbnail` | `boolean` | 为 `true` 表示当前正在主桌面轮盘绘制小预览卡（建议在此状态下省略底部状态栏小字） |
| `inp.mirror` / `inp.muted` | `boolean` | 当前屏幕是否开启镜像 / 系统是否处于静音或勿扰状态 |

### 2. `holo.*` 全息软 3D 体积渲染引擎

Cybobox 的 3D 立体感并非普通单线框，而是采用 **「2D 凸包暗色实体底壳 + 径向体积高光 + 远近肋线明暗拆分 + 全局画家算法深度队列」**，彻底解决纯软件画布无 Z-Buffer 的前后遮挡问题（世界坐标系：`+X` 向右、`+Y` 向上、`+Z` 朝向镜头）：

- `holo.camera([yawDeg, pitchDeg, rollDeg, focal, dist, cx, cy, originX, pivotY])`
  初始化本帧 3D 透视相机（默认 `focal=380, dist=380, cx=160, cy=120`）。
- `holo.box3d(cx, cy, cz, wx, wy, wz, rxDeg, ryDeg, rzDeg, shadeCss, lightCss, edgeCss [, edgeAlpha])`
  绘制带实体遮挡与 12 条远近明暗棱线的 3D 立方体/长方体。
- `holo.orb3d(cx, cy, cz, rx [, ry, rz, shadeCss, lightCss, edgeCss, ribCss, rotYDeg, rotXDeg, edgeAlpha, ribStride])`
  绘制全息椭球/星球（`ribStride`: `1`=全经纬肋线，`2`=仅赤道线，`0`=纯光滑球体）。
- `holo.ring3d(cx, cy, cz, rx [, rz, tiltXDeg, tiltYDeg, tiltZDeg, css, lineWidth, alpha])`
  绘制自动按深度拆分为「远弧压暗排后、近弧发光排前」的空间星环，套在 `orb3d` 外围即可获得真实穿插遮挡！
- `holo.loft(profiles5, shadeCss, lightCss, edgeCss [, ribCss, edgeAlpha, ribStride, depthBias, rxDeg, ryDeg, rzDeg, px, py, pz])`
  多截面放样构建有机 3D 体积（鱼身、花苞、飞船机身等），`profiles5` 为 `{{x, y, z, rx, ry}, ...}`。
- `holo.tube(points3, rStart, rEnd, shadeCss, lightCss, edgeCss [, ribCss, edgeAlpha, ribEvery, depthBias, rMidScale])`
  沿 3D 路径圆管放样（花茎、触手、尾迹管道等），`points3` 为 `{{x,y,z}, ...}` 或扁平数组 `{x1,y1,z1, x2,y2,z2, ...}`。
- `holo.shell3d(points3, shadeCss, lightCss, edgeCss [, edgeAlpha, depthBias])`
  对任意 3D 点云求 2D 投影凸包并填充立体渐变外壳。
- `holo.poly3d(points3, fillCss [, fillBool, closedBool, lineWidth, alpha, depthBias, strokeCss, singlePass])`
  3D 空间多边形面片或闭合折线（花瓣、机翼、太阳能帆板）。
- `holo.line3d(x1,y1,z1, x2,y2,z2, css [, lw, alpha, singlePass])` / `holo.dot3d(x,y,z [, r, css, alpha])`
  参与全局深度排序的 3D 发光线段与空间粒子。
- `holo.pool(x, y, z, rx [, ry, tintCss, alpha, depthBias])` / `holo.moon(x, y [, r, unixSec, tintCss])`
  底部全息投影光晕池 / 真实天文月相 3D 月球。
- `holo.project(x, y, z)` → 返回 `screenX, screenY, scale, depth`。
- `holo.flush()`
  **每帧必调**：将队列中累积的所有 3D 图元按深度从远到近一次性光栅化到屏幕缓冲。

### 3. `gfx.*` 2D 画布与静态底图加速

- 基础绘制：`gfx.clear([css])`、`gfx.line(x1,y1,x2,y2, css, lw, alpha)`、`gfx.rect(x,y,w,h, fill, css, alpha)`、`gfx.roundRect(x,y,w,h, r, fill, css, alpha)`、`gfx.circle(x,y,r, fill, css, lw, alpha)`、`gfx.arc(x,y,r, a0,a1, css, lw, alpha)`、`gfx.ellipse(x,y,rx,ry, rot, fill, css, lw, alpha)`、`gfx.poly({x1,y1,x2,y2,...}, fill, closed, css, lw, alpha)`、`gfx.glowDot(x,y,r, css, alpha)`。
- 中英文混排文字：`gfx.text(str, x, y [, size, align, css, alpha, maxWidth, baseline, boldOrFont])`（内置常用中文点阵与英文矢量/等宽字体，支持 `"bold"` / `"monospace"`）。
- **静态背景 0.08ms 极速缓存**（复杂不变的背景强烈推荐）：
  ```lua
  if not gfx.bgCache(1) then
    gfx.clear()
    -- 在这里绘制复杂的静态星空/刻度盘背景（仅首帧执行一次）
    gfx.bgSave(1)
  end
  -- 后续每帧直接 0.08ms 内存拷贝恢复背景，再在上面画动态 3D 物体！
  ```

### 4. `sfx.*` 音效、`kv.*` 存档、`net.*` 异步联网与 `sys.*` 系统总线

- **音效合成（`sfx.*`）**：
  - `sfx.play("knock" | "enter" | "switch" | "warp")`：播放系统拟真音效（自动遵守系统静音与勿扰开关）。
  - `sfx.tone(wave, durMs, freqStart [, freqEnd, amp, delayMs])`：实时多波形合成器，`wave` 支持 `"sine"`、`"tri"`、`"noise"`、`"bass"`、`"whistle"`、`"rustle"`。
  - `sfx.stop()`：立即停止当前发声。
- **独立掉电键值存储（`kv.*`）**（保存在 `/apps/<id>.kv`，最多 64 个键 × 256 字节，自动防抖写盘保护 Flash）：
  - `kv.get(key [, defaultVal])`、`kv.set(key, val)`、`kv.del(key)`、`kv.clear()`、`kv.keys()`。
- **双核后台异步联网（`net.*`，在 Core 0 异步请求 + PSRAM 缓存，绝不卡顿渲染帧）**：
  - `local body, status, loading = net.http_get(url [, ttlSec])`（首次调用触发后台请求并立即返回 `nil, 0, true`；下载完成后后续帧自动拿到 `body, 200, false`）。
  - `local body, status, loading = net.http_post(url, reqBody [, contentType, ttlSec])`。
  - `local val = net.json_get(jsonStr, "data.current.temp" [, defaultVal])`（内置零内存分配 JSON 路径提取，支持数组下标如 `"list.0.name"`）。
  - `local w = net.weather()` → `{ ok, city, cond, temp, hum }`；`local wf = net.wifi()` → `{ enabled, connected, ip, rssi }`。
- **系统数据总线（`sys.*`）**：
  - 待办读写：`sys.todo_list()`、`sys.todo_add(text)`、`sys.todo_toggle(idx)`、`sys.todo_del(idx)`、`sys.todo_clear([onlyDone])`。
  - 相册与歌词：`sys.album_count()`、`sys.album_list()`、`gfx.albumImage(idx, x, y, w, h)`、`sys.lyric()`。
  - 性能状态与指令看门狗：`sys.info()`（查看实时 `fps`、`renderMs`、`freePsramKB`）、`sys.budget([maxInsns])`（默认每帧 `360,000` 指令上限，超大型 3D 场景可在 `init()` 中调高至最高 `800,000`）。

---

## 四、进阶路线：基于开源 C++ 底层开发原生 `SceneBase` 应用并上传

如果你希望用原生 C++ 编写极致性能的物理模拟或硬件外设交互，可以直接基于本仓库开源的 [`firmware/src/common/`](./src/common/) 框架新增原生应用槽位。

### 第 1 步：新建你的 C++ 场景头文件

在 [`firmware/src/apps/`](./src/apps/) 下新建目录和头文件，例如 `firmware/src/apps/starfield/starfield_scene.h`，只需继承 `SceneBase`（定义见 [`app_interface.h`](./src/common/runtime/app_interface.h)）：

```cpp
#pragma once
#include "../../common/holo3d.h"
#include "../../common/runtime/app_interface.h"

struct StarfieldScene : public SceneBase {
  float angle = 0.0f;
  float boost = 0.0f;
  int colorMode = 0;

  void init() {
    angle = 0.0f;
    boost = 0.0f;
  }

  // 指尖轻敲 1 下
  void onKnock() { boost = 1.0f; }
  // 轻敲 2 下 / 单击背键
  void onPrimary() { boost = 1.8f; }
  // 轻敲 3 下 / 双击背键
  void onSecondary() { colorMode = (colorMode + 1) % 2; }

  // 每帧逻辑更新（可返回音效名如 "knock"，无音效返回 nullptr）
  const char* step(const HostInput& in) {
    angle += in.dt * (1.2f + boost * 3.5f);
    if (boost > 0.0f) boost = fmaxf(0.0f, boost - in.dt * 1.6f);
    return nullptr;
  }

  // 每帧 320x240 全息渲染（主框架自动在 PSRAM 中按需懒加载此实例，退出场景零内存占用）
  void render(CyberCanvas::Canvas2D& ctx, const HostInput& in) {
    ctx.fillStyle = "#000000";
    ctx.fillRect(0, 0, 320, 240);

    Holo3D::Camera cam = Holo3D::createCamera({
      in.rollDeg * 0.015f, 0.28f + in.pitchDeg * 0.012f, 0.0f,
      360.0f, 320.0f, 160.0f, 120.0f
    });
    Holo3D::DrawQueue q = Holo3D::createQueue();

    Holo3D::Material mat = (colorMode == 0)
      ? Holo3D::Material{ "#061524", "#1d7aa6", "#5cf4ff", "#38c5e8" }
      : Holo3D::Material{ "#1c0826", "#8a2be2", "#ff6ef8", "#d96eff" };

    auto mapFn = [&](float x, float y, float z) { return cam.project(x, y, z); };
    Holo3D::oval(q, mapFn, { 0.0f, 0.0f, 0.0f }, { 38.0f, 38.0f, 38.0f }, mat, { 2, 4, 6 }, 0.90f);
    q.paint(ctx);
  }
};
```

> 💡 **掉电存档支持**：如果你的 C++ 场景还实现了 `size_t saveState(uint8_t* buf, size_t maxLen) const` 与 `void loadState(const uint8_t* buf, size_t len)`，主框架会自动使用 C++17 `if constexpr` 识别并为你接管 NVS 掉电自动保存与恢复！

### 第 2 步：在 `cybobox_open.ino` 中注册一行槽位

打开 [`firmware/src/cybobox_open/cybobox_open.ino`](./src/cybobox_open/cybobox_open.ino)，引入头文件并在 `APPS[]` 数组中加入一行即可（主轮盘会自动增加该卡片）：

```cpp
#include "../apps/starfield/starfield_scene.h"

static HostRuntime::HostAppDesc APPS[] = {
  HostRuntime::makeAppSlot<AquariumScene>("aquarium", "赛博鱼缸 · 五缸生态版", "赛博鱼缸", "随机抛竿 / 提竿", "轻敲惊鱼吐泡", "随机投喂 / 1敲上鱼"),
  HostRuntime::makeAppSlot<NixieScene>("nixie", "赛博时钟 · 辉光管天气版", "赛博时钟", "放电翻滚 / 番茄启停", "切换时钟 / 番茄钟", "电弧脉冲翻滚"),
  HostRuntime::makeAppSlot<FloraScene>("flora", "赛博养花 · 奇异生态箱", "赛博养花", "浇水滋养 / 催花绽放", "切换奇异植物", "切换昼夜荧光"),
  // 👇 新增你的原生 C++ 应用
  HostRuntime::makeAppSlot<StarfieldScene>("starfield", "深空星核 · 原生C++版", "深空星核", "超新星爆发", "切换星云配色", "引力脉冲"),
};
```

### 第 3 步：编译并上传固件到盒子

#### 编译方式 A：使用 Arduino IDE 2.x 图形界面
1. 安装 **Arduino IDE 2.x**，在「开发板管理器」安装乐鑫官方 **`esp32` by Espressif Systems（建议 3.0.x+）**（无任何第三方外部库依赖！）。
2. 打开 [`firmware/src/cybobox_open/cybobox_open.ino`](./src/cybobox_open/cybobox_open.ino)。
3. 顶部菜单 **`工具 (Tools)`** 严格按以下参数选择（**选错 Flash / PSRAM 会导致重启**）：
   - **Board**：`ESP32S3 Dev Module`
   - **USB CDC On Boot**：`Enabled`
   - **USB Mode**：`Hardware CDC and JTAG`
   - **Flash Size**：`16MB (128Mb)`
   - **PSRAM**：`OPI PSRAM`
   - **Partition Scheme**：工程同目录已自带 `partitions.csv`（5MB APP + 5.7MB FFat 文件系统），Arduino 会自动优先生效。
4. 插上 Type-C 线点左上角 **`上传 (Upload)`**，或者点 **`项目 → 导出已编译的二进制文件`** 生成 `.bin`。

#### 编译方式 B：命令行一键打包（macOS / Linux）
```bash
# 一键编译并输出 0x0 完整合并固件：
./firmware/src/build.sh
```

#### 上传 `.bin` 固件的两种方式
- **无线网页 OTA 上传（免插线，不丢存档）**：手机/电脑打开 `http://cyber-aquarium.local/` → 切到 **「📶 网络」** 页底部的 **「📦 无线烧录固件 (OTA)」** → 选择编译好的 `.bin` 文件（同时兼容 `0x0` 合并包与纯 APP 分区包）一键无线升级！
- **Type-C 有线网页烧录**：打开乐鑫官方 `https://espressif.github.io/esptool-js/`，合并包填 `0x0` 刷入即可。

---

## 五、把你做的应用上传分享到 GitHub 社区（PR 投稿）

做了一个酷炫的全息时钟、电子宠物、桌面小游戏或实时股票/天气看板？非常欢迎上传到本仓库的 **[`community_apps/`](../community_apps/)** 社区应用目录，让所有赛博盒子玩家都能一键导入把玩！

1. **导出 `.lua` 单文件**：
   - 在盒子网页后台 **「🛠️ Lua工坊」** 点击 **`📤 导出 .lua`**（或终端运行 `./firmware/src/push-lua.sh --pull lua_你的应用名`）。
   - 确认文件开头带有完整的 `-- @id:` / `-- @short:` / `-- @name:` / `-- @ktip:` / `-- @ptip:` / `-- @stip:` 注释。
2. **Fork 本仓库并提交 Pull Request**：
   - 将你的 `.lua` 文件放入 [`community_apps/`](../community_apps/) 目录（例如 `community_apps/lua_your_app.lua`），可附带一张实拍图或截图；
   - 在 [`community_apps/README.md`](../community_apps/README.md) 的作品表格中加上一行作品简介与作者署名，提交 PR 即可！

---

## 六、C++ 底层源码目录速查

- [`src/cybobox_open/`](./src/cybobox_open/)：Arduino 主工程入口 `.ino`、16MB 分区表与内嵌 **Lua 5.4 完整 C 源码 (`src/lua54/`)**
- [`src/common/`](./src/common/)：底层硬件与全息渲染核心框架
  - `holo3d.h` & `canvas2d.h`：纯软件抗锯齿 2D 画布与凸包+远近肋线拆分的 **Holo3D 全息体积渲染底座**
  - `runtime/app_interface.h` & `app_manager.h`：`SceneBase` 应用接口契约与 PSRAM 懒加载生命周期管理器
  - `runtime/lcd_driver.h`：80MHz SPI + GDMA 屏幕满帧驱动与 PWM 背光控制
  - `runtime/imu_input.h`：Core 0 200Hz 独立六轴陀螺仪采样、轻倾摇杆与 1/2/3 连敲识别算法
  - `runtime/audio_synth.h`：I2S 多声道合成器与硬件静音控制
  - `runtime/aqua_holo_accel.h`：32 位硬件浮点全息生物 3D 运动学、凸包遮挡与 60Hz 鱼群物理加速算子库
  - `runtime/lua_app_engine.h`：Lua 5.4 虚拟机绑定、PSRAM 应用热加载、静态底图缓存与同名热覆盖引擎
  - `runtime/web_ota.h` & `web_index.html`：手机端无线配网控制台、Lua 在线工坊与双兼容无线 OTA
- [`src/apps/`](./src/apps/)：内置 3 款开源 C++ 场景源码（`aquarium` 赛博鱼缸、`nixie` 赛博时钟、`flora` 赛博养花）
- [`src/examples/`](./src/examples/)：官方 Lua 脚本示例（入门 `hello_cube.lua` + 完整移植版 `aquarium.lua` / `nixie.lua` / `flora.lua`）
