# Cybobox 赛博盒子 · 源码编译与 Lua 秒推开发指南

除了直接刷现成的 `.bin` 固件，本项目已完整开放 **底层 C++ 运行时框架**、**Lua 5.4 全息动态引擎** 以及 **3 款内置场景（赛博鱼缸 / 赛博时钟 / 赛博养花）源码**。

你可以任选下面两种方式开发自己的全息 3D 新玩法：
- **方式一（强烈推荐 · 免装编译环境）**：直接写 `.lua` 脚本，通过手机网页或电脑 USB **不到 1 秒** 直接把新画面推上盒子屏幕！
- **方式二（深度定制底层）**：用 Arduino IDE 或命令行直接编译修改 C++ 固件源码并烧录。

---

## 一、免编译玩转 Lua 全息脚本（0.8 秒实时上屏）

只要你的盒子已经刷入了本仓库的固件（`cybobox-open-3in1-v1.2.0.bin` 或自行编译烧录），主控内部就已经运行着 **Lua 5.4 虚拟机 + Holo3D / HoloBioAccel 32 位硬件浮点加速渲染库**。

> 📦 **内置完整三款旗舰 Lua 移植示例**：[`src/examples/`](./src/examples/) 目录下除入门示例 [`hello_cube.lua`](./src/examples/hello_cube.lua) 外，还完整附带了 **1:1 满帧硬件加速版赛博鱼缸 [`aquarium.lua`](./src/examples/aquarium.lua)**、**辉光管天气时钟 [`nixie.lua`](./src/examples/nixie.lua)** 与 **赛博养花奇异生态箱 [`flora.lua`](./src/examples/flora.lua)**，支持同名热覆盖内置应用（`--id aquarium` / `--id nixie` / `--id flora`）免重刷直接修改上屏，且无损继承原 C++ 鱼缸存档！

### 1. 怎么把自己写的 `.lua` 推上盒子？

- **手机 / 电脑浏览器无线推送（零工具）**：
  1. 手机或电脑连上盒子同一个 Wi-Fi，浏览器打开 `http://cyber-aquarium.local/`（或盒子 IP）。
  2. 点击顶部 **「🛠️ Lua工坊」** 标签。
  3. 直接在代码框里写代码（或点 `📂 导入 .lua` 选择电脑/手机上的文件，比如 [`src/examples/hello_cube.lua`](./src/examples/hello_cube.lua)）。
  4. 点击 **「⚡ 保存并秒级热刷新上机」** —— 盒子无需重启，0.2 秒立刻切换显示你的新 3D 画面，还会自动生成主菜单 3D 缩略图！

- **电脑 USB / Wi-Fi 命令行一键秒推（适合用 VSCode 写代码）**：
  插上 Type-C 数据线，在终端运行自带脚本：
  ```bash
  # 推送并立即在盒子屏幕上打开（自动走 USB 串口，0.8 秒完成）
  ./firmware/src/push-lua.sh firmware/src/examples/hello_cube.lua

  # 查看盒子里已安装的动态 Lua 应用与剩余内存
  ./firmware/src/push-lua.sh --list

  # 卸载某个动态应用（或恢复被同名热覆盖的内置应用）
  ./firmware/src/push-lua.sh --restore lua_hello_cube
  ```

### 2. Lua 全息 3D 接口速查表

> 💡 **视觉铁律**：分光棱镜靠黑色透明、亮色反射成像，每一帧开头请调用 `gfx.clear()` 保持纯黑 `#000000` 背景，悬浮立体感最佳！

- **生命周期与交互钩子**（按需定义即可）：
  - `init()`：应用加载时执行一次
  - `step(dt, inp)`：每帧逻辑更新（`dt` 为帧间隔秒数）
  - `render(inp)`：每帧画面绘制（`inp` 包含：`t` 运行秒数、`pitch/roll/yaw` 陀螺仪倾角、`hour/minute/second` 当前时间）
  - `on_knock()`：手指轻敲 1 下机身
  - `on_primary()`：轻敲 2 下 或 单击背部按键
  - `on_secondary()`：轻敲 3 下 或 双击背部按键
  - `on_tilt(dir)`：左右轻倾（`dir` 为 `-1` 或 `1`）
- **Holo3D 立体体积渲染（`holo.*`）**：
  - `holo.camera(yaw, pitch, roll, focal, dist)`：设置 3D 透视相机视角
  - `holo.box3d(x, y, z, w, h, d, rx, ry, rz, fillHex, edgeFarHex, edgeNearHex, alpha)`：绘制带远近深度明暗遮挡的 3D 立方体
  - `holo.orb3d(x, y, z, rx, ry, rz, fillHex, coreHex, rimHex, ribHex, spinDeg, segs)`：绘制发光全息 3D 球体
  - `holo.ring3d(x, y, z, rx, rz, tiltX, spinY, tiltZ, colorHex, width, alpha)`：绘制 3D 空间轨道环
  - `holo.loft(...)` / `holo.tube(...)` / `holo.poly3d(...)` / `holo.line3d(...)` / `holo.dot3d(...)`：自由构建有机 3D 曲面（鱼身、花瓣、飞船等）
  - `holo.flush()`：对本帧所有 3D 图元按深度从远到近排序并绘制到画布
- **2D 画布、音效、存档与异步联网**：
  - `gfx.*`：`clear()`、`line()`、`rect()`、`roundRect()`、`circle()`、`glowDot()`、`text(str, x, y, size, align, hex, alpha)`（屏幕分辨率 `W=320, H=240`）
  - `sfx.*`：`sfx.play("knock" | "enter" | "switch" | "warp")` 或 `sfx.tone("sine", ms, freqStart, freqEnd, vol)`
  - `kv.*`：`kv.set("best", 100)` / `kv.get("best", 0)`（掉电自动保存在盒子里）
  - `net.*`：`body, status, loading = net.http_get(url, ttlSec)`（后台双核异步请求，绝不卡画面）

---

## 二、用 Arduino 编译与烧录完整 C++ 源码

源码位于 [`firmware/src/`](./src/) 目录，没有任何外部第三方库依赖，装好乐鑫官方 ESP32 开发板包即可直接编译！

### 方法 A：使用 Arduino IDE 图形界面编译烧录

1. 安装 **Arduino IDE 2.x**。
2. 在「首选项 → 其他开发板管理器地址」中添加乐鑫官方地址，并在「开发板管理器」搜索安装 **`esp32` by Espressif Systems（建议 3.0.x 及以上版本）**。
3. 用 Arduino IDE 打开主工程文件：
   - [`firmware/src/cybobox_open/cybobox_open.ino`](./src/cybobox_open/cybobox_open.ino)
4. 顶部菜单 **`工具 (Tools)`** 按如下参数勾选（**非常关键，选错会导致重启！**）：
   - **Board（开发板）**：`ESP32S3 Dev Module`
   - **USB CDC On Boot**：`Enabled`
   - **USB Mode**：`Hardware CDC and JTAG`
   - **Flash Size**：`16MB (128Mb)`
   - **PSRAM**：`OPI PSRAM`
   - **Partition Scheme**：`16M Flash (3MB APP/9.9MB FATFS)`（工程目录自带 `partitions.csv`，会自动优先生效 5MB APP 分区）
5. 用 Type-C 数据线连接盒子，选好串口，点击左上角 **`上传 (Upload)`** 即可编译并烧录上机！

### 方法 B：使用命令行 `arduino-cli` 一键编译打包（macOS / Linux）

```bash
# 安装 arduino-cli 与 esp32 核心包后，一行脚本直接编译并生成 0x0 合并固件：
./firmware/src/build.sh
```

---

## 三、C++ 源码目录结构说明

- [`src/cybobox_open/`](./src/cybobox_open/)：Arduino 主入口 `.ino`、16MB 分区表与内嵌的 **Lua 5.4 完整 C 语言源码 (`src/lua54/`)**
- [`src/common/`](./src/common/)：底层硬件与渲染核心框架
  - `holo3d.h` & `canvas2d.h`：纯软件抗锯齿 2D 画布与凸包+远近肋线拆分的 **Holo3D 全息体积渲染底座**
  - `runtime/lcd_driver.h`：80MHz SPI + GDMA 屏幕满帧驱动与 PWM 背光控制
  - `runtime/imu_input.h`：Core 0 200Hz 独立六轴陀螺仪采样、轻倾摇杆与 1/2/3 连敲识别算法
  - `runtime/audio_synth.h`：I2S / PDM 多声道合成器与硬件静音控制
  - `runtime/aqua_holo_accel.h`：32 位硬件浮点全息生物 3D 运动学、凸包遮挡与 60Hz 鱼群物理加速算子库
  - `runtime/lua_app_engine.h`：Lua 5.4 虚拟机绑定、PSRAM 应用热加载、静态底图缓存与同名热覆盖引擎
  - `runtime/web_ota.h` & `web_index.html`：手机端无线配网控制台、Lua 在线工坊与双兼容无线 OTA
- [`src/apps/`](./src/apps/)：内置的 3 款开源 C++ 全息应用源码（`aquarium` 赛博鱼缸、`nixie` 赛博时钟、`flora` 赛博养花），你可以参考 `app_interface.h` 轻松编写并挂载自己的新 C++ 场景！
