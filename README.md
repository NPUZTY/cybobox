<div align="center">

# 🧊 Cybobox 赛博盒子

**桌面全息分光棱镜摆件 · 复古苹果风设计 · ESP32-S3 底层框架与 Lua 5.4 动态引擎开源硬件**

<img src="docs/images/hero_cybobox.jpg" alt="Cybobox 赛博盒子桌面实拍" width="80%" />

*66 × 46 × 46 mm 大尺寸光学半透分光棱镜 · 纯黑悬浮全息 3D 画面 · 轻倾与轻敲零门槛把玩*

[⚡ 3步免环境刷机](./firmware/FLASH_GUIDE.md) · [💻 源码编译与 Lua 秒推开发](./firmware/DEV_AND_LUA_GUIDE.md) · [🛠️ 手焊避坑指南](./docs/SOLDERING_GUIDE.md) · [📦 组装说明](./docs/ASSEMBLY_GUIDE.md) · [📖 使用说明书](./docs/USER_MANUAL.md)

</div>

---

## ✨ 这是什么？

**Cybobox 赛博盒子** 是一款放在桌面的全息光影小摆件。利用底部的 3.2 寸高清液晶屏配合顶部的 `66×46×46 mm` 半透分光棱镜，让游动的水母鱼群、复古辉光管时钟与发光植物像真正悬浮在空气里一样。不用连手机 App，平时在桌上**轻轻歪一下机身**就能切主题，**用手指敲敲外壳**就能喂鱼、放电、浇花。

本仓库面向 DIY 玩家与开发者，完整开放 **主机 R2.2 硬件打板资料 + C++ 底层全息引擎源码 + Lua 5.4 秒推开发框架**：
- **电路原理图 & 单板打板文件**（4 页高清 PDF 原理图 + 可直接发嘉立创打样的单板 Gerber）
- **BOM 材料清单**（整理好了所有元器件规格、位号与立创商城编号）
- **C++ 底层运行时框架源码**（含 `Holo3D` 软 3D 体积渲染引擎、80MHz 刷屏驱动、200Hz 六轴体感敲击算法、音频合成与 Wi-Fi 控制台，可直接用 Arduino 编译烧录）
- **Lua 5.4 动态热更引擎**（无需重编 C++ 固件！在手机浏览器或用电脑脚本写一段 `.lua` 代码，**0.8 秒直接推送新 3D 画面上屏**）
- **开源 3 合 1 精选主题源码与烧录包**（开源 **赛博鱼缸 + 赛博时钟 + 赛博养花 + 系统设置** 的完整源码及一键直刷 `.bin`）

> **版本说明**：本仓库开源了完整的底层框架、Lua 动态工坊引擎以及鱼缸/时钟/养花 3 款精选场景源码；商业成品整机预装的其余扩展主题不在本开源仓库内。

---

## 🎨 内置 3 款开源主题 + Lua 自由扩展

<div align="center">
  <img src="docs/images/themes_3in1.png" alt="Cybobox 开源3合1主题预览" width="96%" />
</div>

| 内置功能 | 画面效果 | 怎么玩（敲击 / 倾斜机身） |
| :--- | :--- | :--- |
| **🐟 赛博鱼缸** | 5 套深海与水草生态，发光鱼群与水母立体游动 | **敲 1 下** 喂鱼/提竿 · **敲 2 下** 抛竿钓鱼 · **敲 3 下** 惊鱼吐泡 · **左右倾** 换鱼缸 |
| **⏱️ 赛博时钟** | 复古辉光管数字跳动，带电弧特效与实时温湿度 | **敲 1 下** 电弧闪烁 · **敲 2 下** 启停番茄钟 · **敲 3 下** 切时钟/番茄钟 · **左右倾** 换配色 |
| **🌿 赛博养花** | 奇异发光植物生态箱，带呼吸光效与昼夜变化 | **敲 1 下** 切昼夜模式 · **敲 2 下** 浇水开花 · **敲 3 下** 换植物品种 |
| **🛠️ Lua 动态工坊** | 自己写几十行 Lua 代码就能做出全新的 3D 全息游戏或摆件 | 手机网页打开 **「Lua工坊」** 或运行 `./push-lua.sh`，**0.8 秒免重启直接推上屏幕** |

---

## 🚀 两种玩法：懒人直刷 vs 自己写代码烧录

### 1. 不想装编程软件？30 秒网页直接刷入
1. 下载 [`firmware/cybobox-open-3in1-v1.1.0.bin`](./firmware/cybobox-open-3in1-v1.1.0.bin)。
2. 用电脑 Chrome 或 Edge 打开乐鑫官方刷机网页：**https://espressif.github.io/esptool-js/**
3. Type-C 连上主板 → 点 `Connect` → **Flash Address 填 `0x0`** → 选择该 `.bin` 文件 → 点 `Program` 刷完即亮！（详见 [`firmware/FLASH_GUIDE.md`](./firmware/FLASH_GUIDE.md)）

### 2. 想自己改代码、写新全息画面？
- **0.8 秒秒推 Lua 脚本（最爽快）**：刷好固件后无需任何编译环境，直接修改示例 [`firmware/src/examples/hello_cube.lua`](./firmware/src/examples/hello_cube.lua)，在手机网页控制台粘贴保存、或终端运行 `./firmware/src/push-lua.sh hello_cube.lua` 即可实时上屏！
- **Arduino 编译烧录完整 C++ 源码**：用 Arduino IDE 直接打开 [`firmware/src/cybobox_open/cybobox_open.ino`](./firmware/src/cybobox_open/cybobox_open.ino)（开发板选 `ESP32S3 Dev Module`，开启 `16MB Flash` + `OPI PSRAM`）即可一键编译上传！
- 📖 完整 API 与编译配置教程请看：**[`firmware/DEV_AND_LUA_GUIDE.md`](./firmware/DEV_AND_LUA_GUIDE.md)**

---

## 🛠️ 硬件配置一览

<div align="center">
  <img src="hardware/reference/PCB_3D_Render.png" alt="Cybobox 主机 R2.2 正反面与 MPU6050 安装 3D 渲染图" width="96%" />
  <br/><br/>
  <img src="docs/images/schematic_overview.png" alt="Cybobox 主机 R2.2 四页原理图总览" width="96%" />
</div>

- **主控芯片**：`ESP32-S3-WROOM-1-N16R8`（16MB Flash + 8MB PSRAM，Type-C 一根线直接烧录与调试）
- **屏幕与光学**：3.2 寸 IPS 全视角屏幕（`ST7789`，`320×240`）+ `66×46×46 mm` 1:1 光学半透分光棱镜
- **体感与按键**：`MPU6050` 六轴陀螺仪（支持倾斜选菜单、指尖敲击互动）+ 背部 `M12` 金属圆按键
- **充电与开关机**：支持 Type-C 边充边用，内置锂电池充电管理与**长按 2 秒软开关机**（关机状态插电也能正常充电）
- **独立音效**：`PAM8302A` 功放芯片 + `1810` 小喇叭（出厂默认静音不扰人，可在设置里随时开启）
- **新手手焊友好**：板子上的电阻电容全部选用好焊的常见 `0603` 规格，没有任何冷门难买的元件，正反面位号文字也都朝同一方向排好，方便对照焊接。

---

## 📂 仓库目录导航

| 目录 / 文件 | 内容说明 |
| :--- | :--- |
| [`hardware/schematic/Cybobox_Host_R2.2_Schematic.pdf`](./hardware/schematic/Cybobox_Host_R2.2_Schematic.pdf) | **电路原理图（4 页高清 PDF）** |
| [`hardware/gerber/Cybobox_Host_R2.2_Gerber.zip`](./hardware/gerber/Cybobox_Host_R2.2_Gerber.zip) | **单板 PCB 打板文件（Gerber）**，上传嘉立创选 `1.6mm` 双层板即可打样 |
| [`hardware/bom/Cybobox_Host_R2.2_BOM_Full.csv`](./hardware/bom/Cybobox_Host_R2.2_BOM_Full.csv) | **BOM 物料清单**（含元器件参数、位号、立创编号及屏幕/电池/棱镜规格） |
| [`hardware/reference/`](./hardware/reference/) | 主板正反面丝印位号图与 3D 实物渲染参考图 |
| [`firmware/cybobox-open-3in1-v1.1.0.bin`](./firmware/cybobox-open-3in1-v1.1.0.bin) | **预编译好的开源 3合1 + Lua 引擎一体化固件**（起始地址 `0x0`） |
| [`firmware/src/`](./firmware/src/) | **完整 C++ 底层框架、Lua 5.4 引擎与 3 款开源主题源码**（支持 Arduino 直接编译） |
| [`firmware/DEV_AND_LUA_GUIDE.md`](./firmware/DEV_AND_LUA_GUIDE.md) | **Arduino 编译烧录教程 & Lua 全息 3D 接口开发手册** |

---

## 🧩 3D 打印外壳（拓竹 MakerWorld 下载）

<div align="center">
  <img src="docs/images/internal_assembly.png" alt="复古苹果风外壳内部结构" width="80%" />
</div>

- 外壳采用 **隐藏式卡扣上下合盖 + 屏幕免胶卡扣托盘** 设计，无需胶水、外观没有任何螺丝孔（内部预留 `M2×4mm` 小螺丝柱锁紧主板，防止插拔充电线松动），拓竹 A1 mini 一盘免支撑直接打印。
- **📥 外壳模型下载**：3D 打印文件统一发布在 **拓竹 MakerWorld**，搜索 **`Cybobox`** 或 **`赛博盒子`** 即可免费下载切片打印。
- 组装步骤请看：[`docs/ASSEMBLY_GUIDE.md`](./docs/ASSEMBLY_GUIDE.md)。

---

## 📜 开源协议

本项目采用 **[CC BY-NC-SA 4.0（署名-非商业性使用-相同方式共享）](./LICENSE)** 协议开源：
- 欢迎个人玩家免费下载打板、编译代码、编写分享 `.lua` 新应用或自己动手 DIY 制作（分享请注明 `Cybobox 赛博盒子`）。
- **禁止任何商业用途**：未经作者书面授权，禁止任何个人、网店或工厂使用本项目的打板文件、源码、固件或外壳进行批量生产与商业售卖。
