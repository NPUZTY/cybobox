/*
 * Cybobox 赛博盒子 (主机 R2.2) · 开源三合一 + Lua 5.4 动态引擎固件 (v1.1.0)
 * 主控: ESP32-S3-WROOM-1-N16R8 (16MB Flash + 8MB OPI PSRAM)
 * 屏幕: 3.2" IPS TFT ST7789 (320x240, 4-Wire SPI, 纯黑全息底色 #000000)
 *
 * 开源架构包含:
 *   - common/ 完整底层硬件与 Holo3D 软 3D 渲染框架 (80MHz GDMA 刷屏 / 200Hz 六轴体感 / 音频合成 / Wi-Fi 控制台 / R2.2 电池监测)
 *   - Lua 5.4 动态应用工坊引擎 + HoloBioAccel 32位硬件浮点生物运动学与体积壳加速算子 (支持 0.8 秒免重刷热推 .lua 3D 应用)
 *   - 3 款内置开源 C++ 场景: 赛博鱼缸 (aquarium) + 赛博时钟 (nixie) + 赛博养花 (flora) + 系统设置
 */

#define CYBER_APP_ID           "cybobox-open-3in1"
#define CYBER_APP_NAME         "Cybobox 赛博盒子 · 开源3合1+Lua版"
#define CYBER_APP_VERSION      "v1.1.0"
#define CYBER_ENABLE_LUA_STORE 1

#include "../common/host_runtime.h"

#include "../apps/aquarium/aquarium_scene.h"
#include "../apps/nixie/nixie_scene.h"
#include "../apps/flora/flora_scene.h"

static HostRuntime::HostAppDesc APPS[] = {
  HostRuntime::makeAppSlot<AquariumScene>(
    "aquarium",  "赛博鱼缸 · 五缸生态版",     "赛博鱼缸",
    "随机抛竿 / 提竿",     "轻敲惊鱼吐泡",         "随机投喂 / 1敲上鱼"),
  HostRuntime::makeAppSlot<NixieScene>(
    "nixie",     "赛博时钟 · 辉光管天气版",   "赛博时钟",
    "放电翻滚 / 番茄启停", "切换时钟 / 番茄钟",   "电弧脉冲翻滚"),
  HostRuntime::makeAppSlot<FloraScene>(
    "flora",     "赛博养花 · 奇异生态箱",     "赛博养花",
    "浇水滋养 / 催花绽放", "切换奇异植物",         "切换昼夜荧光"),
};

void setup() {
  HostRuntime::setupMultiApp(APPS, (int)(sizeof(APPS) / sizeof(APPS[0])), 0);
}

void loop() {
  HostRuntime::loopMultiApp();
}
