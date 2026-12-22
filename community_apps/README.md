# 🧩 Cybobox 社区全息应用工坊（Community Lua Apps）

这里收集由官方与社区玩家基于 **Cybobox Lua 5.4 + Holo3D 全息引擎** 创作的 `.lua` 动态应用。

> **零编译 · 成品机与 DIY 开源固件通用**：本目录下的所有 `.lua` 文件均**无需重刷系统固件**，下载后通过手机/电脑网页或 Type-C 数据线 **0.2 ~ 0.8 秒** 即可直接装进盒子并加入主菜单 3D 轮盘！

---

## ⚡ 怎么把这里的 `.lua` 应用装进你的盒子？

1. **手机 / 电脑浏览器无线一键导入（推荐）**：
   - 手机或电脑与盒子连同一 Wi-Fi，打开 **`http://cyber-aquarium.local/`**（未配网可直连盒子热点 `cybobox`，密码 `12345678`，打开 `http://192.168.4.1/`）。
   - 切换到顶部 **「🛠️ Lua工坊」** → 点击 **`📂 导入 .lua`** 选择下载好的 `.lua` 文件 → 点击 **「⚡ 保存并秒级热刷新上机」** 即可！
2. **电脑 Type-C 数据线秒推**：
   ```bash
   ./firmware/src/push-lua.sh community_apps/lua_solar_orrery.lua
   ```

---

## 🌟 已收录应用列表

| 应用文件 | 桌面简称 | 画面与交互说明 | 作者 |
| :--- | :--- | :--- | :--- |
| [`lua_gold_kline.lua`](./lua_gold_kline.lua) | **黄金K线** | 专业纯二维实时黄金 K 线终端（上海金 `AU9999` + 伦敦金 `XAUUSD` 实时联网行情 · 24 根空心阳线/实心阴线 · `MA5/MA12` 均线 · 成交量副图 · 4FPS 超低功耗静态帧缓存）。**1敲** 切红绿/私行黑金配色 · **单击** 切沪金/伦敦金 · **双击/左右倾** 切 15分/1小时/日K/5分 | `@NPUZTY` |
| [`lua_solar_orrery.lua`](./lua_solar_orrery.lua) | **星轨仪** | 3D 全息太阳系行星仪（恒星 + 3 颗带卫星/星环的公转行星 + 六轴体感倾角视差）。**1敲** 引力脉冲加速 · **2敲** 切换俯视/平视观测角 · **3敲** 切换星系配色 | `@NPUZTY` |
| [`../firmware/src/examples/hello_cube.lua`](../firmware/src/examples/hello_cube.lua) | **全息魔方** | 50 行极简入门示例：陀螺仪视角联动立体发光方体与轨道环 | `@NPUZTY` |
| [`../firmware/src/examples/flora.lua`](../firmware/src/examples/flora.lua) | **赛博养花** | 完整旗舰级奇异发光植物生态箱 Lua 实现（支持独立安装或热覆盖内置槽位） | `@NPUZTY` |
| [`../firmware/src/examples/nixie.lua`](../firmware/src/examples/nixie.lua) | **赛博时钟** | 复古辉光管天气时钟 + 番茄钟完整 Lua 实现 | `@NPUZTY` |
| [`../firmware/src/examples/aquarium.lua`](../firmware/src/examples/aquarium.lua) | **赛博鱼缸** | 五缸全息生态鱼群完整 Lua 实现（自动桥接继承 NVS 鱼缸存档） | `@NPUZTY` |

---

## 🤝 如何上传分享你自己的全息应用？（PR 投稿指南）

自己写了一个好玩的 `.lua` 应用（或用 [开发教程里的 AI 提示词](../firmware/DEV_AND_LUA_GUIDE.md#二零代码玩家福利用-ai-一键生成全息应用prompt-模板) 生成调优了一个酷炫创意）？只需 3 步即可分享给所有玩家：

1. **检查规范**：
   - 文件统一命名为 `lua_<你的应用英文名>.lua`（避免与内置 C++ 槽位重名）；
   - 文件开头带齐 6 行注释头（`-- @id:`、`-- @short:`、`-- @name:`、`-- @ktip:`、`-- @ptip:`、`-- @stip:`）；
   - `render(inp)` 保持 `#000000` 纯黑背景以保证分光棱镜最佳空气悬浮感，且不包含任何个人私密 Wi-Fi 密码或私有 API Key。
2. **放入本目录**：Fork 本仓库，将你的 `.lua` 文件放入 `community_apps/` 目录（欢迎在 `community_apps/previews/` 附上一张手机实拍图）。
3. **提交 Pull Request**：在上方「已收录应用列表」表格末尾加上你的作品与作者 ID，发起 PR，合并后全网玩家即可下载体验！

📖 完整的 Lua 全息 3D 接口与 C++ 原生开发文档请查阅：**[`firmware/DEV_AND_LUA_GUIDE.md`](../firmware/DEV_AND_LUA_GUIDE.md)**。
