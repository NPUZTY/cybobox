/*
 * Cybobox 赛博盒子 (主机 R2.2) · 开源三合一 + Lua 5.4 动态引擎固件 (v1.2.0)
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
#define CYBER_APP_VERSION      "v1.2.0"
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

// 原生 C++ 鱼缸 NVS 二进制存档无损桥接：使 Lua 版 aquarium.lua 热覆盖时 100% 继承五缸鱼群与水草记忆
static int hostAquaLoadNvs(lua_State* s) {
  lua_createtable(s, 0, 10);
  HostRuntime::prefs.begin("scn", true);
  size_t len = HostRuntime::prefs.getBytesLength("aquarium");
  if (len < sizeof(uint32_t) || len > 1024u) {
    HostRuntime::prefs.end();
    lua_pushboolean(s, 0); lua_setfield(s, -2, "ok");
    return 1;
  }
  uint8_t* buf = (uint8_t*)ps_malloc(len);
  if (!buf) buf = (uint8_t*)malloc(len);
  if (!buf) {
    HostRuntime::prefs.end();
    lua_pushboolean(s, 0); lua_setfield(s, -2, "ok");
    return 1;
  }
  size_t got = HostRuntime::prefs.getBytes("aquarium", buf, len);
  HostRuntime::prefs.end();
  if (got < sizeof(uint32_t)) {
    free(buf);
    lua_pushboolean(s, 0); lua_setfield(s, -2, "ok");
    return 1;
  }

  uint32_t magic = 0;
  memcpy(&magic, buf, sizeof(magic));
  bool isV4 = (magic == 0x4151550bu || magic == 0x4151550au || magic == 0x41515509u || magic == 0x41515508u)
              && got >= sizeof(AquariumScene::SavedStateV4);
  bool isV3 = (magic == 0x41515507u) && got >= sizeof(AquariumScene::SavedStateV3Legacy4);
  if (!isV4 && !isV3) {
    free(buf);
    lua_pushboolean(s, 0); lua_setfield(s, -2, "ok");
    return 1;
  }

  lua_pushboolean(s, 1); lua_setfield(s, -2, "ok");
  lua_pushinteger(s, (lua_Integer)magic); lua_setfield(s, -2, "magic");
  lua_pushnumber(s, 253.0); lua_setfield(s, -2, "reefX");
  lua_pushnumber(s, 215.0); lua_setfield(s, -2, "reefY");

  if (isV4) {
    AquariumScene::SavedStateV4 st{};
    memcpy(&st, buf, sizeof(st));
    int targetTank = (st.tankMode >= 0 && st.tankMode < AquariumScene::TANK_COUNT) ? st.tankMode : 0;
    int limitTank = (magic == 0x4151550bu) ? AquariumScene::TANK_COUNT : 4;
    lua_pushinteger(s, targetTank); lua_setfield(s, -2, "tankMode");
    lua_pushinteger(s, st.toolMode); lua_setfield(s, -2, "toolMode");
    lua_pushinteger(s, st.eaten > 0 ? st.eaten : 0); lua_setfield(s, -2, "eaten");
    lua_pushinteger(s, st.caughtCount > 0 ? st.caughtCount : 0); lua_setfield(s, -2, "caughtCount");

    int pn = std::min((int)st.marinePlantCount, 8);
    lua_createtable(s, pn, 0);
    int pOut = 1;
    for (int i = 0; i < pn; i++) {
      uint8_t pk = st.marinePlantKinds[i];
      if (pk >= CyberAquariumApp::PLANT_KIND_COUNT) continue;
      int slotIdx = (pn <= 1) ? 3 : ((i * 7) / (pn - 1));
      slotIdx = constrain(slotIdx, 0, 7);
      float px = (float)CyberAquariumApp::PLANT_SLOTS[slotIdx];
      float prog = constrain((float)st.marinePlantProg[i] * 0.01f, 0.08f, 1.0f);
      lua_createtable(s, 0, 5);
      lua_pushinteger(s, pk); lua_setfield(s, -2, "kind");
      lua_pushinteger(s, (lua_Integer)(17u + (uint32_t)i * 131u)); lua_setfield(s, -2, "seed");
      lua_pushnumber(s, px); lua_setfield(s, -2, "x");
      lua_pushnumber(s, 225.0); lua_setfield(s, -2, "y");
      lua_pushnumber(s, prog); lua_setfield(s, -2, "progress");
      lua_rawseti(s, -2, pOut++);
    }
    lua_setfield(s, -2, "plants");

    lua_createtable(s, 0, limitTank);
    for (int t = 0; t < limitTank; t++) {
      int n = std::min((int)st.fishCount[t], (int)CyberAquariumApp::CAPACITY);
      lua_createtable(s, n, 0);
      int fOut = 1;
      for (int i = 0; i < n; i++) {
        const auto& r = st.tanks[t][i];
        if (r.kind >= CyberAquariumApp::FISH_KIND_COUNT) continue;
        float minX = (t == 4) ? -235.0f : 12.0f;
        float maxX = (t == 4) ? (320.0f + 235.0f) : (320.0f - 12.0f);
        float fx = constrain((float)r.x10 * 0.1f, minX, maxX);
        float fy = constrain((float)r.y10 * 0.1f, 24.0f, 218.0f);
        float heading = (r.kind == 15 && t == 4) ? 1.0f : ((r.flags & 1u) ? -1.0f : 1.0f);
        float fSize = CyberAquariumApp::SPECIES_TABLE[r.kind].size * (constrain((float)r.sizePct, 40.0f, 220.0f) * 0.01f);
        float fHunger = constrain((float)r.hungerPct * 0.01f, 0.0f, 1.0f);
        lua_createtable(s, 0, 7);
        lua_pushinteger(s, r.kind); lua_setfield(s, -2, "kind");
        lua_pushnumber(s, fx); lua_setfield(s, -2, "x");
        lua_pushnumber(s, fy); lua_setfield(s, -2, "y");
        lua_pushnumber(s, fSize); lua_setfield(s, -2, "size");
        lua_pushnumber(s, heading); lua_setfield(s, -2, "facing");
        lua_pushboolean(s, (r.flags & 2u) ? 1 : 0); lua_setfield(s, -2, "isCherryShrimp");
        lua_pushnumber(s, fHunger); lua_setfield(s, -2, "hunger");
        lua_rawseti(s, -2, fOut++);
      }
      lua_rawseti(s, -2, t);
    }
    lua_setfield(s, -2, "tanks");
  } else {
    AquariumScene::SavedStateV3Legacy4 st{};
    memcpy(&st, buf, sizeof(st));
    int targetTank = (st.tankMode >= 0 && st.tankMode < 4) ? st.tankMode : 0;
    lua_pushinteger(s, targetTank); lua_setfield(s, -2, "tankMode");
    lua_pushinteger(s, st.toolMode); lua_setfield(s, -2, "toolMode");
    lua_pushinteger(s, st.eaten > 0 ? st.eaten : 0); lua_setfield(s, -2, "eaten");
    lua_pushinteger(s, st.caughtCount > 0 ? st.caughtCount : 0); lua_setfield(s, -2, "caughtCount");

    int pn = std::min((int)st.marinePlantCount, 8);
    lua_createtable(s, pn, 0);
    int pOut = 1;
    for (int i = 0; i < pn; i++) {
      uint8_t pk = st.marinePlantKinds[i];
      if (pk >= CyberAquariumApp::PLANT_KIND_COUNT) continue;
      int slotIdx = (pn <= 1) ? 3 : ((i * 7) / (pn - 1));
      slotIdx = constrain(slotIdx, 0, 7);
      float px = (float)CyberAquariumApp::PLANT_SLOTS[slotIdx];
      float prog = constrain((float)st.marinePlantProg[i] * 0.01f, 0.08f, 1.0f);
      lua_createtable(s, 0, 5);
      lua_pushinteger(s, pk); lua_setfield(s, -2, "kind");
      lua_pushinteger(s, (lua_Integer)(17u + (uint32_t)i * 131u)); lua_setfield(s, -2, "seed");
      lua_pushnumber(s, px); lua_setfield(s, -2, "x");
      lua_pushnumber(s, 225.0); lua_setfield(s, -2, "y");
      lua_pushnumber(s, prog); lua_setfield(s, -2, "progress");
      lua_rawseti(s, -2, pOut++);
    }
    lua_setfield(s, -2, "plants");

    lua_createtable(s, 0, 4);
    for (int t = 0; t < 4; t++) {
      int n = std::min((int)st.fishCount[t], (int)CyberAquariumApp::CAPACITY);
      lua_createtable(s, n, 0);
      int fOut = 1;
      for (int i = 0; i < n; i++) {
        const auto& r = st.tanks[t][i];
        if (r.kind >= CyberAquariumApp::FISH_KIND_COUNT) continue;
        float fx = constrain((float)r.x10 * 0.1f, 12.0f, 320.0f - 12.0f);
        float fy = constrain((float)r.y10 * 0.1f, 24.0f, 218.0f);
        float heading = (r.flags & 1u) ? -1.0f : 1.0f;
        float fSize = CyberAquariumApp::SPECIES_TABLE[r.kind].size * (constrain((float)r.sizePct, 40.0f, 220.0f) * 0.01f);
        float fHunger = constrain((float)r.hungerPct * 0.01f, 0.0f, 1.0f);
        lua_createtable(s, 0, 7);
        lua_pushinteger(s, r.kind); lua_setfield(s, -2, "kind");
        lua_pushnumber(s, fx); lua_setfield(s, -2, "x");
        lua_pushnumber(s, fy); lua_setfield(s, -2, "y");
        lua_pushnumber(s, fSize); lua_setfield(s, -2, "size");
        lua_pushnumber(s, heading); lua_setfield(s, -2, "facing");
        lua_pushboolean(s, (r.flags & 2u) ? 1 : 0); lua_setfield(s, -2, "isCherryShrimp");
        lua_pushnumber(s, fHunger); lua_setfield(s, -2, "hunger");
        lua_rawseti(s, -2, fOut++);
      }
      lua_rawseti(s, -2, t);
    }
    lua_setfield(s, -2, "tanks");
  }
  free(buf);
  return 1;
}

void setup() {
  HostRuntime::g_aquaLoadNvsFn = hostAquaLoadNvs;
  HostRuntime::setupMultiApp(APPS, (int)(sizeof(APPS) / sizeof(APPS[0])), 0);
}

void loop() {
  HostRuntime::loopMultiApp();
}
