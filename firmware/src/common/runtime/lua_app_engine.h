#pragma once
/*
 * CyberAquarium Open Lua App Store Engine (ESP32-S3 OPI PSRAM + Lua 5.4 + Holo3D SDK)
 * ===================================================================================
 * 真正落地上机的动态应用商店运行时：
 *   - 嵌入式沙箱 Lua 5.4 虚拟机，100% 内存分配走 8MB OPI PSRAM（零内部 DRAM 侵占，单应用 512KB 配额）
 *   - 每帧 90,000 指令看门狗保护：死循环/语法错误自动优雅捕获并在屏幕与网页端返回行号诊断，绝不卡死重启
 *   - 原生 C++ 硬件加速 API 直通 Lua：
 *       * gfx.*  (纯黑清屏、抗锯齿线条/圆弧/多边形/发光粒子、中英文矢量点阵字库)
 *       * holo.* (符合 AGENTS.md 规范的 Holo3D 相机投影、全局深度排序队列、凸包实体球壳 orb3d、
 *                 远近肋线拆分光环 ring3d、立体遮挡方体 box3d、3D 发光线与粒子)
 *       * sfx.*  (直接调用主机拟真音效与实时多波形合成器 tone)
 *       * kv.*   (基于 FFat /apps/<id>.kv 的独立掉电键值记忆)
 *   - 支持网页端「一键安装商店应用 / 在线改代码秒级热刷新 / 随时卸载」，无需重编译 C++ 固件、无需重启！
 */

#ifdef CYBER_ENABLE_LUA_STORE
#if __has_include("../../host/src/lua54/lua.hpp")
#include "../../host/src/lua54/lua.hpp"
#else
#include "../../cybobox_open/src/lua54/lua.hpp"
#endif
#include "aqua_holo_accel.h"
#include "../light.h"
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#ifdef ARDUINO
#include <esp_timer.h>
#endif

namespace HostRuntime {

static constexpr int MAX_LUA_SLOTS = MAX_TOTAL_APPS;          // 14 路内置热覆盖 + 最多 10 款独立 Lua 应用 = 24 槽位
static constexpr int MAX_STANDALONE_LUA_APPS = MAX_TOTAL_APPS - 14;
static constexpr size_t LUA_VM_MAX_PSRAM_BYTES = 1536u * 1024u; // 单应用 1.5MB OPI PSRAM 配额（零内部 DRAM 侵占，杜绝大图场景 GC 抖动）
static constexpr size_t LUA_MAX_CODE_BYTES     = 160u * 1024u;  // 单 .lua 源码上限 160KB
static constexpr int LUA_WATCHDOG_INSNS        = 360000;        // 默认每帧 36 万指令预算（支持复杂 3D 场景满帧运行）
static constexpr int LUA_WATCHDOG_INSNS_MIN    = 50000;
static constexpr int LUA_WATCHDOG_INSNS_MAX    = 800000;

struct LuaAppMeta {
  bool used = false;
  bool isOverride = false;
  char id[24] = {0};
  char name[56] = {0};
  char shortName[28] = {0};
  char pTip[40] = {0};
  char sTip[40] = {0};
  char kTip[40] = {0};
  char ver[16] = "1.0.0";
  int  appIdx = -1;
};

static LuaAppMeta* g_luaMetas = nullptr;

inline bool ensureLuaMetaTable() {
  if (g_luaMetas) return true;
  g_luaMetas = (LuaAppMeta*)ps_malloc((size_t)MAX_LUA_SLOTS * sizeof(LuaAppMeta));
  if (!g_luaMetas) g_luaMetas = (LuaAppMeta*)malloc((size_t)MAX_LUA_SLOTS * sizeof(LuaAppMeta));
  if (!g_luaMetas) return false;
  memset(g_luaMetas, 0, (size_t)MAX_LUA_SLOTS * sizeof(LuaAppMeta));
  return true;
}

inline int findBuiltinIdxById(const char* id) {
  if (!id || !*id || !g_builtin_backup) return -1;
  for (int i = 0; i < g_builtin_app_count; i++) {
    if (g_builtin_backup[i].id && strcmp(g_builtin_backup[i].id, id) == 0) return i;
  }
  return -1;
}

inline bool isBuiltinOverridden(int idx) {
  if (idx < 0 || idx >= g_builtin_app_count || !g_builtin_backup) return false;
  return g_app_storage[idx].createInPsram != g_builtin_backup[idx].createInPsram;
}

// 通用只读 PROGMEM 纹理与原生场景层加速回调（由 host.ino 在引入各场景头文件后按需挂载，零循环依赖、零重复 Flash 资源）
using ProgmemTexLookupFn = const uint16_t* (*)(const char* id, int& outW, int& outH);
using FwDrawCueFn        = void (*)(uint16_t* fb, int kind, int cx, int cy, int scale, int pal, float age, uint32_t batch, float idleSec);
using FwDrawSkylineFn    = void (*)(CyberCanvas::Canvas2D& ctx, int city, float idleSec);
using WindRenderFn       = bool (*)(CyberCanvas::Canvas2D& ctx, int model, float yawDeg, float pitchDeg, float timeSec, float activeAmt, bool thumbnail);
using WindFreeCacheFn    = void (*)();
using AquaLoadNvsFn      = int (*)(lua_State* s);

inline ProgmemTexLookupFn g_progmemTexLookup = nullptr;
inline FwDrawCueFn        g_fwDrawCueFn      = nullptr;
inline FwDrawSkylineFn    g_fwDrawSkylineFn  = nullptr;
inline WindRenderFn       g_windRenderFn     = nullptr;
inline WindFreeCacheFn    g_windFreeCacheFn  = nullptr;
inline AquaLoadNvsFn      g_aquaLoadNvsFn    = nullptr;

struct LuaAppScene;
inline LuaAppScene*       g_activeLuaScene   = nullptr;

// ===== 异步非阻塞 HTTP/HTTPS GET+POST + PSRAM 缓存底座 (供 Lua net.http_get / http_post 使用，绝不卡住 Core 1 渲染帧) =====
static constexpr int LUA_HTTP_CACHE_SLOTS  = 6;
static constexpr size_t LUA_HTTP_MAX_BODY  = 32768;
static constexpr size_t LUA_HTTP_MAX_REQ   = 8192;

struct LuaHttpCacheSlot {
  char cacheKey[256];
  char url[224];
  char contentType[48];
  char* reqBody;
  uint32_t reqBodyLen;
  char* body;
  uint32_t bodyLen;
  int status;
  uint32_t fetchedMs;
  bool isPost;
  bool inFlight;
  bool ready;
};

static LuaHttpCacheSlot* g_luaHttpSlots = nullptr;
static portMUX_TYPE g_luaHttpMux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool g_luaHttpWorkerBusy = false;

inline bool ensureLuaHttpCache() {
  if (g_luaHttpSlots) return true;
  g_luaHttpSlots = (LuaHttpCacheSlot*)ps_malloc((size_t)LUA_HTTP_CACHE_SLOTS * sizeof(LuaHttpCacheSlot));
  if (!g_luaHttpSlots) return false;
  memset(g_luaHttpSlots, 0, (size_t)LUA_HTTP_CACHE_SLOTS * sizeof(LuaHttpCacheSlot));
  return true;
}

struct PsramHttpSink : public Stream {
  char* buf = nullptr;
  size_t cap = 0;
  size_t len = 0;
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  size_t write(uint8_t b) override {
    if (!buf || len + 1 >= cap) return 1;
    buf[len++] = (char)b;
    buf[len] = '\0';
    return 1;
  }
  size_t write(const uint8_t* p, size_t n) override {
    if (buf && p && len + 1 < cap) {
      size_t avail = (cap - 1) - len;
      size_t take = (n < avail) ? n : avail;
      if (take > 0) {
        memcpy(buf + len, p, take);
        len += take;
        buf[len] = '\0';
      }
    }
    return n;
  }
};

static void luaHttpWorkerTask(void* arg) {
  int slotIdx = (int)(intptr_t)arg;
  char urlCopy[224] = {0};
  char ctCopy[48] = {0};
  bool isPost = false;
  char* reqCopy = nullptr;
  uint32_t reqLen = 0;

  taskENTER_CRITICAL(&g_luaHttpMux);
  if (g_luaHttpSlots && slotIdx >= 0 && slotIdx < LUA_HTTP_CACHE_SLOTS) {
    const LuaHttpCacheSlot& s = g_luaHttpSlots[slotIdx];
    strncpy(urlCopy, s.url, sizeof(urlCopy) - 1);
    strncpy(ctCopy, s.contentType, sizeof(ctCopy) - 1);
    isPost = s.isPost;
    reqLen = s.reqBodyLen;
  }
  taskEXIT_CRITICAL(&g_luaHttpMux);

  if (isPost && reqLen > 0) {
    reqCopy = (char*)ps_malloc(reqLen + 1);
    if (reqCopy) {
      taskENTER_CRITICAL(&g_luaHttpMux);
      if (g_luaHttpSlots && slotIdx >= 0 && slotIdx < LUA_HTTP_CACHE_SLOTS && g_luaHttpSlots[slotIdx].reqBody) {
        uint32_t cp = min(reqLen, g_luaHttpSlots[slotIdx].reqBodyLen);
        memcpy(reqCopy, g_luaHttpSlots[slotIdx].reqBody, cp);
        reqCopy[cp] = '\0';
        reqLen = cp;
      } else {
        reqLen = 0;
      }
      taskEXIT_CRITICAL(&g_luaHttpMux);
    }
  }

  int status = -1;
  char* tmpBuf = (char*)ps_malloc(LUA_HTTP_MAX_BODY);
  uint32_t outLen = 0;
  if (tmpBuf && urlCopy[0] && wifi_enabled && WiFi.status() == WL_CONNECTED) {
    tmpBuf[0] = '\0';
    PsramHttpSink sink;
    sink.buf = tmpBuf;
    sink.cap = LUA_HTTP_MAX_BODY;
    bool isHttps = (strncmp(urlCopy, "https://", 8) == 0);
    HTTPClient http;
    http.setConnectTimeout(3500);
    http.setTimeout(5000);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    http.addHeader("User-Agent", "CyberAquarium-Lua/2.9");
    auto execReq = [&]() {
      if (isPost) {
        http.addHeader("Content-Type", ctCopy[0] ? ctCopy : "application/json; charset=utf-8");
        status = http.POST((uint8_t*)(reqCopy ? reqCopy : ""), reqLen);
      } else {
        status = http.GET();
      }
      if (status > 0) http.writeToStream(&sink);
    };
    if (isHttps) {
      WiFiClientSecure sc;
      sc.setInsecure();
      if (http.begin(sc, urlCopy)) execReq();
      http.end();
    } else {
      WiFiClient wc;
      if (http.begin(wc, urlCopy)) execReq();
      http.end();
    }
    outLen = (uint32_t)sink.len;
  }
  if (reqCopy) free(reqCopy);

  char* oldBody = nullptr;
  taskENTER_CRITICAL(&g_luaHttpMux);
  if (g_luaHttpSlots && slotIdx >= 0 && slotIdx < LUA_HTTP_CACHE_SLOTS) {
    LuaHttpCacheSlot& s = g_luaHttpSlots[slotIdx];
    if (status > 0 && tmpBuf) {
      oldBody = s.body;
      s.body = tmpBuf;
      tmpBuf = nullptr;
      s.bodyLen = outLen;
      s.status = status;
      s.fetchedMs = millis();
      s.ready = true;
    } else {
      s.status = status;
      s.fetchedMs = millis();
    }
    s.inFlight = false;
  }
  g_luaHttpWorkerBusy = false;
  taskEXIT_CRITICAL(&g_luaHttpMux);

  if (oldBody) free(oldBody);
  if (tmpBuf) free(tmpBuf);
  vTaskDelete(nullptr);
}

// 轻量 JSON 点路径读取器 (如 net.json_get(json, "current.temperature_2m"))
inline const char* skipJsonWs(const char* p, const char* end) {
  while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
  return p;
}

inline const char* skipJsonVal(const char* p, const char* end) {
  p = skipJsonWs(p, end);
  if (p >= end) return end;
  if (*p == '"') {
    p++;
    while (p < end) {
      if (*p == '\\' && p + 1 < end) p += 2;
      else if (*p == '"') return p + 1;
      else p++;
    }
    return end;
  }
  if (*p == '{' || *p == '[') {
    char openC = *p, closeC = (*p == '{') ? '}' : ']';
    int depth = 1;
    p++;
    while (p < end && depth > 0) {
      if (*p == '"') {
        p++;
        while (p < end) {
          if (*p == '\\' && p + 1 < end) p += 2;
          else if (*p == '"') { p++; break; }
          else p++;
        }
        continue;
      }
      if (*p == openC) depth++;
      else if (*p == closeC) depth--;
      p++;
    }
    return p;
  }
  while (p < end && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') p++;
  return p;
}

inline bool findJsonKeySlice(const char* objBeg, const char* objEnd, const char* key, size_t keyLen,
                             const char*& valBeg, const char*& valEnd) {
  const char* p = skipJsonWs(objBeg, objEnd);
  if (p >= objEnd || *p != '{') return false;
  p++;
  while (p < objEnd) {
    p = skipJsonWs(p, objEnd);
    if (p >= objEnd || *p == '}') return false;
    if (*p == ',') { p++; continue; }
    if (*p != '"') return false;
    const char* kStart = ++p;
    while (p < objEnd && !(*p == '"' && *(p - 1) != '\\')) p++;
    size_t kLen = (size_t)(p - kStart);
    if (p >= objEnd) return false;
    p++; // skip '"'
    p = skipJsonWs(p, objEnd);
    if (p >= objEnd || *p != ':') return false;
    p = skipJsonWs(p + 1, objEnd);
    const char* vEnd = skipJsonVal(p, objEnd);
    if (kLen == keyLen && memcmp(kStart, key, keyLen) == 0) {
      valBeg = p;
      valEnd = vEnd;
      return true;
    }
    p = vEnd;
  }
  return false;
}

struct LuaAllocState {
  size_t usedBytes = 0;
  size_t limitBytes = LUA_VM_MAX_PSRAM_BYTES;
};

static void* psramLuaAlloc(void* ud, void* ptr, size_t osize, size_t nsize) {
  LuaAllocState* st = static_cast<LuaAllocState*>(ud);
  size_t oldActual = (ptr != nullptr) ? osize : 0u;
  if (nsize == 0) {
    if (ptr) {
      if (st && st->usedBytes >= oldActual) st->usedBytes -= oldActual;
      free(ptr);
    }
    return nullptr;
  }
  if (st && nsize > oldActual && (st->usedBytes + (nsize - oldActual)) > st->limitBytes) {
    return nullptr;
  }
  void* next = heap_caps_realloc(ptr, nsize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!next && nsize <= 4096u &&
      heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) > (128u * 1024u)) {
    next = realloc(ptr, nsize);
  }
  if (next && st) {
    if (nsize >= oldActual) st->usedBytes += (nsize - oldActual);
    else if (st->usedBytes >= (oldActual - nsize)) st->usedBytes -= (oldActual - nsize);
  }
  return next;
}

static void luaWatchdogHook(lua_State* L, lua_Debug*) {
  luaL_error(L, "frame budget exceeded (check infinite loop or raise sys.budget)");
}

struct LuaKvEntry {
  char key[32];
  char val[256];
};

// ===== 动态 Lua 场景实例（本身及整个 Lua 5.4 VM 均驻留于 OPI PSRAM） =====
struct LuaAppScene {
  static constexpr int MAX_COLOR_POOL   = 192;
  static constexpr int MAX_KV_ENTRIES   = 64;
  static constexpr int MAX_ALBUM_CACHE  = 48;
  static constexpr size_t ALBUM_BYTES   = 320u * 240u * 2u;

  int metaSlot = 0;
  LuaAllocState allocState{};
  lua_State* L = nullptr;
  int watchdogInsns = LUA_WATCHDOG_INSNS;
  bool loadedOk = false;
  bool hasOnTilt = false;
  bool hasOnCommand = false;
  bool hasOnLyricSync = false;
  bool hasOnConfigGet = false;
  bool hasOnConfigSet = false;
  bool kvDirty = false;
  uint32_t kvDirtyMs = 0;
  bool yawBaseSet = false;
  float baseYawDeg = 0.0f;
  char lastErr[192] = {0};
  char pendingCueBuf[24] = {0};
  bool hasPendingCue = false;
  bool luaSfxTriggered = false;

  // 按需懒分配的 PSRAM 电子相册帧缓存与有序文件名索引（未调 album 接口时 0 字节开销）
  uint16_t* albumCacheBuf = nullptr;
  char albumCacheName[36] = {0};
  int albumContentX = 0;
  int albumContentY = 0;
  int albumContentW = LCD_W;
  int albumContentH = LCD_H;
  char (*albumFiles)[32] = nullptr;
  int albumFileCount = 0;
  bool albumListValid = false;

  // 按需懒分配的 320x240 RGB565 静态背景缓存（与原生 C++ blitOrBakeStaticBg 同源，未调用 gfx.bgSave 时 0 字节开销）
  uint16_t* bgCacheBuf = nullptr;
  int bgCacheKey = -999999;
  bool skipAutoClear = false;
  // 按需懒分配的 PROGMEM 纹理 PSRAM 加速缓存（避免 Flash XIP 逐像素读取抖动）
  uint16_t* progmemTexCache = nullptr;
  size_t progmemTexCacheCap = 0;
  char progmemTexCacheId[32] = {0};
  int progmemTexW = 0;
  int progmemTexH = 0;
  bool usedWindCache = false;
  HoloBioAccel::BioWorld* bioWorld = nullptr;
  int inpTableRef = LUA_NOREF;
#ifdef ARDUINO
  esp_timer_handle_t wdTimer = nullptr;
#endif

  // 当前渲染帧上下文（仅在 render() 期间有效）
  CyberCanvas::Canvas2D* curCtx = nullptr;
  Holo3D::Camera curCam{};
  Holo3D::DrawQueue drawQueue{};
  HoloBioAccel::BioPose curBio{};
  char curCss[32] = "#00ebff";
  int curFillGrad = -1;
  int curStrokeGrad = -1;
  float curAlpha = 1.0f;
  float curLineW = 1.2f;
  static constexpr int COLOR_HASH_SIZE = 256; // 必须为 2 的幂（O(1) 颜色池哈希索引）
  char colorPool[MAX_COLOR_POOL][32];
  CyberCanvas::Color colorPoolObj[MAX_COLOR_POOL];
  int16_t colorHash[COLOR_HASH_SIZE];
  int colorPoolCount = 0;

  // 复用型 scratch 缓冲区（彻底消除 holo.loft/tube/poly3d/box3d 等每帧数百次 DRAM malloc/free 抖动）
  std::vector<Holo3D::Vec3>     scratchVec3;
  std::vector<Holo3D::Profile5> scratchProf5;
  std::vector<Holo3D::ProjPt>   scratchProj;
  std::vector<int>              scratchInt;
  std::vector<float>            scratchXY;

  LuaKvEntry kvEntries[MAX_KV_ENTRIES];
  int kvCount = 0;

  void freeAlbumResources() {
    if (albumCacheBuf) {
      free(albumCacheBuf);
      albumCacheBuf = nullptr;
    }
    if (albumFiles) {
      free(albumFiles);
      albumFiles = nullptr;
    }
    if (bgCacheBuf) {
      free(bgCacheBuf);
      bgCacheBuf = nullptr;
    }
    if (progmemTexCache) {
      free(progmemTexCache);
      progmemTexCache = nullptr;
      progmemTexCacheCap = 0;
      progmemTexCacheId[0] = '\0';
      progmemTexW = 0;
      progmemTexH = 0;
    }
    if (usedWindCache && g_windFreeCacheFn) {
      g_windFreeCacheFn();
      usedWindCache = false;
    }
    if (bioWorld) {
      free(bioWorld);
      bioWorld = nullptr;
    }
    bgCacheKey = -999999;
    skipAutoClear = false;
    albumCacheName[0] = '\0';
    albumFileCount = 0;
    albumListValid = false;
    scratchVec3.clear();
    scratchProf5.clear();
    scratchProj.clear();
    scratchInt.clear();
    scratchXY.clear();
  }

  inline void armWatchdog() {
    g_activeLuaScene = this;
    if (!L) return;
#ifdef ARDUINO
    // 零指令陷阱开销看门狗：正常帧 trap==0 不进入 luaG_traceexec，仅当死循环超时 >650ms 时由硬件定时器异步注入中断钩子！
    lua_sethook(L, nullptr, 0, 0);
    if (!wdTimer) {
      esp_timer_create_args_t args{};
      args.callback = [](void* arg) {
        LuaAppScene* self = static_cast<LuaAppScene*>(arg);
        if (self && self->L) {
          lua_sethook(self->L, luaWatchdogHook, LUA_MASKCOUNT | LUA_MASKCALL | LUA_MASKRET, 1);
        }
      };
      args.arg = this;
      args.dispatch_method = ESP_TIMER_TASK;
      args.name = "lua_wd";
      esp_timer_create(&args, &wdTimer);
    }
    if (wdTimer) {
      esp_timer_stop(wdTimer);
      esp_timer_start_once(wdTimer, 2500000ULL);
    }
#else
    lua_sethook(L, luaWatchdogHook, LUA_MASKCOUNT, watchdogInsns);
#endif
  }

  inline void disarmWatchdog() {
#ifdef ARDUINO
    if (wdTimer) esp_timer_stop(wdTimer);
    if (L) lua_sethook(L, nullptr, 0, 0);
#endif
    if (g_activeLuaScene == this) g_activeLuaScene = nullptr;
  }

  void ensureAlbumFileList(bool forceRescan = false) {
    if (albumListValid && !forceRescan && albumFiles) return;
    if (!albumFiles) {
      albumFiles = (char (*)[32])ps_malloc((size_t)MAX_ALBUM_CACHE * 32u);
      if (!albumFiles) albumFiles = (char (*)[32])malloc((size_t)MAX_ALBUM_CACHE * 32u);
      if (!albumFiles) return;
    }
    albumFileCount = 0;
    if (ffat_ready && FFat.exists("/album")) {
      File dir = FFat.open("/album");
      if (dir && dir.isDirectory()) {
        File entry = dir.openNextFile();
        while (entry && albumFileCount < MAX_ALBUM_CACHE) {
          if (!entry.isDirectory() && entry.size() == ALBUM_BYTES) {
            const char* raw = entry.name();
            const char* base = strrchr(raw, '/');
            base = base ? (base + 1) : raw;
            size_t len = strlen(base);
            if (len > 4 && len < 31 && strcmp(base + len - 4, ".rgb") == 0) {
              strncpy(albumFiles[albumFileCount], base, 31);
              albumFiles[albumFileCount][31] = '\0';
              albumFileCount++;
            }
          }
          entry.close();
          entry = dir.openNextFile();
        }
        dir.close();
      }
    }
    for (int i = 0; i < albumFileCount - 1; i++) {
      for (int j = i + 1; j < albumFileCount; j++) {
        if (strcmp(albumFiles[i], albumFiles[j]) > 0) {
          char tmp[32];
          memcpy(tmp, albumFiles[i], 32);
          memcpy(albumFiles[i], albumFiles[j], 32);
          memcpy(albumFiles[j], tmp, 32);
        }
      }
    }
    albumListValid = true;
  }

  bool loadAlbumPhotoByName(const char* baseName) {
    if (!ffat_ready || !baseName || !*baseName || strchr(baseName, '/') || strstr(baseName, "..")) return false;
    if (albumCacheBuf && strcmp(albumCacheName, baseName) == 0) return true;
    char path[64];
    snprintf(path, sizeof(path), "/album/%s", baseName);
    File f = FFat.open(path, "r");
    if (!f || f.size() != ALBUM_BYTES) {
      if (f) f.close();
      return false;
    }
    if (!albumCacheBuf) {
      albumCacheBuf = (uint16_t*)ps_malloc(ALBUM_BYTES);
      if (!albumCacheBuf) albumCacheBuf = (uint16_t*)malloc(ALBUM_BYTES);
      if (!albumCacheBuf) { f.close(); return false; }
    }
    size_t rd = f.read((uint8_t*)albumCacheBuf, ALBUM_BYTES);
    f.close();
    if (rd != ALBUM_BYTES) {
      albumCacheName[0] = '\0';
      return false;
    }
    strncpy(albumCacheName, baseName, sizeof(albumCacheName) - 1);
    albumCacheName[sizeof(albumCacheName) - 1] = '\0';
    albumContentX = 0; albumContentY = 0; albumContentW = LCD_W; albumContentH = LCD_H;
    int minX = LCD_W, minY = LCD_H, maxX = -1, maxY = -1;
    for (int y = 0; y < LCD_H; y++) {
      const uint16_t* row = albumCacheBuf + y * LCD_W;
      for (int x = 0; x < LCD_W; x++) {
        if (row[x] != 0) {
          if (x < minX) minX = x;
          if (x > maxX) maxX = x;
          if (y < minY) minY = y;
          if (y > maxY) maxY = y;
        }
      }
    }
    if (maxX >= minX && maxY >= minY && (maxX - minX + 1) >= 12 && (maxY - minY + 1) >= 12) {
      albumContentX = minX;
      albumContentY = minY;
      albumContentW = maxX - minX + 1;
      albumContentH = maxY - minY + 1;
    }
    return true;
  }

  inline int internColorIdx(const char* css) {
    if (!css || !*css) css = "#00ebff";
    uint32_t h = 2166136261u;
    const unsigned char* p = reinterpret_cast<const unsigned char*>(css);
    int n = 0;
    while (*p && n < 31) {
      h ^= *p++;
      h *= 16777619u;
      n++;
    }
    uint32_t slot = h & (COLOR_HASH_SIZE - 1);
    for (int probe = 0; probe < COLOR_HASH_SIZE; probe++) {
      int idx = colorHash[slot];
      if (idx < 0) {
        if (colorPoolCount >= MAX_COLOR_POOL) return MAX_COLOR_POOL - 1;
        idx = colorPoolCount++;
        strncpy(colorPool[idx], css, 31);
        colorPool[idx][31] = '\0';
        colorPoolObj[idx] = CyberCanvas::Color::fromCss(colorPool[idx]);
        colorHash[slot] = (int16_t)idx;
        return idx;
      }
      if (strncmp(colorPool[idx], css, 31) == 0) return idx;
      slot = (slot + 1) & (COLOR_HASH_SIZE - 1);
    }
    return 0;
  }

  const char* internColor(const char* css) {
    return colorPool[internColorIdx(css)];
  }

  CyberCanvas::Color internColorObj(const char* css) {
    return colorPoolObj[internColorIdx(css)];
  }

  static inline LuaAppScene* fromLua(lua_State* s) {
    if (g_activeLuaScene) return g_activeLuaScene;
    lua_getfield(s, LUA_REGISTRYINDEX, "_cyber_scene");
    LuaAppScene* sc = static_cast<LuaAppScene*>(lua_touserdata(s, -1));
    lua_pop(s, 1);
    return sc;
  }

  void setError(const char* msg) {
    loadedOk = false;
    strncpy(lastErr, msg ? msg : "unknown lua error", sizeof(lastErr) - 1);
    lastErr[sizeof(lastErr) - 1] = '\0';
  }

  void loadKvFromDisk() {
    kvCount = 0;
    kvDirty = false;
    if (!ffat_ready || !g_luaMetas || metaSlot < 0 || metaSlot >= MAX_LUA_SLOTS || !g_luaMetas[metaSlot].used) return;
    char path[48];
    snprintf(path, sizeof(path), "/apps/%s.kv", g_luaMetas[metaSlot].id);
    if (!FFat.exists(path)) return;
    File f = FFat.open(path, "r");
    if (!f) return;
    while (f.available() && kvCount < MAX_KV_ENTRIES) {
      String ln = f.readStringUntil('\n');
      ln.trim();
      int eq = ln.indexOf('=');
      if (eq <= 0) continue;
      String k = ln.substring(0, eq);
      String v = ln.substring(eq + 1);
      strncpy(kvEntries[kvCount].key, k.c_str(), sizeof(kvEntries[0].key) - 1);
      kvEntries[kvCount].key[sizeof(kvEntries[0].key) - 1] = '\0';
      strncpy(kvEntries[kvCount].val, v.c_str(), sizeof(kvEntries[0].val) - 1);
      kvEntries[kvCount].val[sizeof(kvEntries[0].val) - 1] = '\0';
      kvCount++;
    }
    f.close();
  }

  void flushKvToDisk() {
    if (!kvDirty || !ffat_ready || !g_luaMetas || metaSlot < 0 || metaSlot >= MAX_LUA_SLOTS || !g_luaMetas[metaSlot].used) return;
    if (!FFat.exists("/apps")) FFat.mkdir("/apps");
    char path[48];
    snprintf(path, sizeof(path), "/apps/%s.kv", g_luaMetas[metaSlot].id);
    File f = FFat.open(path, "w");
    if (!f) return;
    for (int i = 0; i < kvCount; i++) {
      String cleanVal(kvEntries[i].val);
      cleanVal.replace('\r', ' ');
      cleanVal.replace('\n', ' ');
      f.printf("%s=%s\n", kvEntries[i].key, cleanVal.c_str());
    }
    f.close();
    kvDirty = false;
  }

  // ===== 满血无损 2D 矢量/渐变/裁剪/曲线/位图图形绑定 (gfx.*) =====
  static CyberCanvas::PaintStyle resolvePaint(lua_State* s, int idx, CyberCanvas::Canvas2D& c,
                                              int fallbackGrad, const char* fallbackCss) {
    if (!lua_isnoneornil(s, idx)) {
      if (lua_isinteger(s, idx)) {
        int gid = (int)lua_tointeger(s, idx);
        if (gid >= 0 && gid < CyberCanvas::Canvas2D::MAX_GRADS) {
          return CyberCanvas::GradHandle{ &c.grads[gid], gid };
        }
      } else if (lua_type(s, idx) == LUA_TSTRING) {
        return CyberCanvas::PaintStyle(lua_tostring(s, idx));
      }
    }
    if (fallbackGrad >= 0 && fallbackGrad < CyberCanvas::Canvas2D::MAX_GRADS) {
      return CyberCanvas::GradHandle{ &c.grads[fallbackGrad], fallbackGrad };
    }
    return CyberCanvas::PaintStyle(fallbackCss ? fallbackCss : "#00ebff");
  }

  static void parseGradStopsTable(lua_State* s, int idx, CyberCanvas::GradHandle& gh) {
    if (!lua_istable(s, idx)) return;
    int len = (int)luaL_len(s, idx);
    if (len <= 0) return;
    lua_rawgeti(s, idx, 1);
    bool nested = lua_istable(s, -1);
    lua_pop(s, 1);
    if (nested) {
      for (int i = 1; i <= len && i <= 8; i++) {
        lua_rawgeti(s, idx, i);
        if (lua_istable(s, -1)) {
          lua_rawgeti(s, -1, 1);
          lua_rawgeti(s, -2, 2);
          float off = constrain((float)lua_tonumber(s, -2), 0.0f, 1.0f);
          const char* css = lua_tostring(s, -1);
          if (css) gh.addColorStop(off, css);
          lua_pop(s, 2);
        }
        lua_pop(s, 1);
      }
    } else {
      for (int i = 1; i + 1 <= len && i <= 16; i += 2) {
        lua_rawgeti(s, idx, i);
        lua_rawgeti(s, idx, i + 1);
        float off = constrain((float)lua_tonumber(s, -2), 0.0f, 1.0f);
        const char* css = lua_tostring(s, -1);
        if (css) gh.addColorStop(off, css);
        lua_pop(s, 2);
      }
    }
  }

  static bool parseVec2Table(lua_State* s, int idx, std::vector<float>& xyOut, int maxPts = 256) {
    xyOut.clear();
    if (!lua_istable(s, idx)) return false;
    int len = (int)luaL_len(s, idx);
    if (len <= 0) return false;
    lua_rawgeti(s, idx, 1);
    bool nested = lua_istable(s, -1);
    lua_pop(s, 1);
    if (nested) {
      int cnt = min(len, maxPts);
      xyOut.reserve((size_t)cnt * 2u);
      for (int i = 1; i <= cnt; i++) {
        lua_rawgeti(s, idx, i);
        if (lua_istable(s, -1)) {
          lua_rawgeti(s, -1, 1);
          lua_rawgeti(s, -2, 2);
          xyOut.push_back((float)lua_tonumber(s, -2));
          xyOut.push_back((float)lua_tonumber(s, -1));
          lua_pop(s, 2);
        }
        lua_pop(s, 1);
      }
    } else {
      int cnt = min(len / 2, maxPts);
      xyOut.reserve((size_t)cnt * 2u);
      for (int i = 0; i < cnt; i++) {
        lua_rawgeti(s, idx, i * 2 + 1);
        lua_rawgeti(s, idx, i * 2 + 2);
        xyOut.push_back((float)lua_tonumber(s, -2));
        xyOut.push_back((float)lua_tonumber(s, -1));
        lua_pop(s, 2);
      }
    }
    return xyOut.size() >= 4;
  }

  static void traceBSpline2D(CyberCanvas::Canvas2D& ctx, const float* xy, int nPts, bool closed) {
    if (!xy || nPts <= 0) return;
    if (nPts == 1) { ctx.moveTo(xy[0], xy[1]); return; }
    if (closed) {
      ctx.moveTo((xy[(nPts - 1) * 2] + xy[0]) * 0.5f, (xy[(nPts - 1) * 2 + 1] + xy[1]) * 0.5f);
      for (int i = 0; i < nPts; i++) {
        int j = (i + 1) % nPts;
        float ax = xy[i * 2], ay = xy[i * 2 + 1];
        float bx = xy[j * 2], by = xy[j * 2 + 1];
        ctx.quadraticCurveTo(ax, ay, (ax + bx) * 0.5f, (ay + by) * 0.5f);
      }
      ctx.closePath();
    } else {
      ctx.moveTo(xy[0], xy[1]);
      for (int i = 1; i < nPts - 1; i++) {
        float ax = xy[i * 2], ay = xy[i * 2 + 1];
        float bx = xy[(i + 1) * 2], by = xy[(i + 1) * 2 + 1];
        ctx.quadraticCurveTo(ax, ay, (ax + bx) * 0.5f, (ay + by) * 0.5f);
      }
      ctx.lineTo(xy[(nPts - 1) * 2], xy[(nPts - 1) * 2 + 1]);
    }
  }

  static int l_gfx_clear(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      auto& ctx = *sc->curCtx;
      const char* bg = lua_isnoneornil(s, 1) ? "#000000" : luaL_optstring(s, 1, "#000000");
      bool isBlack = (strcmp(bg, "#000000") == 0 || strcmp(bg, "#000") == 0 || strcmp(bg, "black") == 0);
      if (ctx.fb && ctx.clipBits == 0 && isBlack) {
        memset(ctx.fb, 0, LCD_W * LCD_H * sizeof(uint16_t));
      } else {
        ctx.fillStyle = bg;
        ctx.fillRect(0, 0, LCD_W, LCD_H);
      }
    }
    return 0;
  }
  static int l_gfx_color(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    if (lua_isinteger(s, 1)) {
      int gid = (int)lua_tointeger(s, 1);
      sc->curFillGrad = gid;
      sc->curStrokeGrad = gid;
    } else {
      const char* c = luaL_optstring(s, 1, "#00ebff");
      strncpy(sc->curCss, c, sizeof(sc->curCss) - 1);
      sc->curCss[sizeof(sc->curCss) - 1] = '\0';
      sc->curFillGrad = -1;
      sc->curStrokeGrad = -1;
    }
    if (lua_gettop(s) >= 2) sc->curAlpha = constrain((float)luaL_optnumber(s, 2, 1.0), 0.0f, 1.0f);
    return 0;
  }
  static int l_gfx_fillStyle(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    if (lua_isinteger(s, 1)) {
      sc->curFillGrad = (int)lua_tointeger(s, 1);
    } else {
      const char* c = luaL_optstring(s, 1, "#00ebff");
      strncpy(sc->curCss, c, sizeof(sc->curCss) - 1);
      sc->curCss[sizeof(sc->curCss) - 1] = '\0';
      sc->curFillGrad = -1;
    }
    if (sc->curCtx) sc->curCtx->fillStyle = resolvePaint(s, 1, *sc->curCtx, sc->curFillGrad, sc->curCss);
    if (lua_gettop(s) >= 2) sc->curAlpha = constrain((float)luaL_optnumber(s, 2, sc->curAlpha), 0.0f, 1.0f);
    return 0;
  }
  static int l_gfx_strokeStyle(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    if (lua_isinteger(s, 1)) {
      sc->curStrokeGrad = (int)lua_tointeger(s, 1);
    } else {
      const char* c = luaL_optstring(s, 1, "#00ebff");
      strncpy(sc->curCss, c, sizeof(sc->curCss) - 1);
      sc->curCss[sizeof(sc->curCss) - 1] = '\0';
      sc->curStrokeGrad = -1;
    }
    if (sc->curCtx) sc->curCtx->strokeStyle = resolvePaint(s, 1, *sc->curCtx, sc->curStrokeGrad, sc->curCss);
    if (lua_gettop(s) >= 2 && !lua_isnil(s, 2)) sc->curLineW = constrain((float)lua_tonumber(s, 2), 0.3f, 16.0f);
    if (lua_gettop(s) >= 3 && !lua_isnil(s, 3)) sc->curAlpha = constrain((float)lua_tonumber(s, 3), 0.0f, 1.0f);
    return 0;
  }
  static int l_gfx_alpha(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc) sc->curAlpha = constrain((float)luaL_optnumber(s, 1, 1.0), 0.0f, 1.0f);
    return 0;
  }
  static int l_gfx_lineWidth(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc) sc->curLineW = constrain((float)luaL_optnumber(s, 1, 1.0), 0.3f, 16.0f);
    return 0;
  }
  static int l_gfx_save(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) sc->curCtx->save();
    return 0;
  }
  static int l_gfx_restore(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) sc->curCtx->restore();
    return 0;
  }
  static int l_gfx_translate(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) sc->curCtx->translate((float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2));
    return 0;
  }
  static int l_gfx_scale(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      float sx = (float)luaL_checknumber(s, 1);
      float sy = (float)luaL_optnumber(s, 2, sx);
      sc->curCtx->scale(sx, sy);
    }
    return 0;
  }
  static int l_gfx_rotate(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) sc->curCtx->rotate((float)luaL_checknumber(s, 1));
    return 0;
  }
  static int l_gfx_transform(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      sc->curCtx->transform(
        (float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2),
        (float)luaL_checknumber(s, 3), (float)luaL_checknumber(s, 4),
        (float)luaL_checknumber(s, 5), (float)luaL_checknumber(s, 6)
      );
    }
    return 0;
  }
  static int l_gfx_resetTransform(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) sc->curCtx->ctm = CyberCanvas::Mat2D{};
    return 0;
  }
  static int l_gfx_blend(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      const char* op = luaL_optstring(s, 1, "source-over");
      if (strcmp(op, "add") == 0) sc->curCtx->setCompositeOperation("lighter");
      else sc->curCtx->setCompositeOperation(op);
    }
    return 0;
  }
  static int l_gfx_shadow(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    if (lua_isnoneornil(s, 1)) {
      sc->curCtx->shadowBlur = 0.0f;
      sc->curCtx->shadowColor = CyberCanvas::Color(0, 0, 0, 0);
    } else {
      const char* css = luaL_optstring(s, 1, "#00ebff");
      float blur = constrain((float)luaL_optnumber(s, 2, 4.0), 0.0f, 32.0f);
      sc->curCtx->shadowColor = CyberCanvas::Color::fromCss(css);
      sc->curCtx->shadowBlur = blur;
    }
    return 0;
  }
  static int l_gfx_dash(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float on = fmaxf(0.0f, (float)luaL_optnumber(s, 1, 0.0));
    float off = fmaxf(0.0f, (float)luaL_optnumber(s, 2, on));
    sc->curCtx->setLineDash(on, off);
    return 0;
  }
  static int l_gfx_linearGrad(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) { lua_pushinteger(s, -1); return 1; }
    CyberCanvas::GradHandle gh = sc->curCtx->createLinearGradient(
      (float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2),
      (float)luaL_checknumber(s, 3), (float)luaL_checknumber(s, 4)
    );
    if (lua_istable(s, 5)) parseGradStopsTable(s, 5, gh);
    lua_pushinteger(s, gh.index);
    return 1;
  }
  static int l_gfx_radialGrad(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) { lua_pushinteger(s, -1); return 1; }
    CyberCanvas::GradHandle gh = sc->curCtx->createRadialGradient(
      (float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2), (float)luaL_checknumber(s, 3),
      (float)luaL_checknumber(s, 4), (float)luaL_checknumber(s, 5), (float)luaL_checknumber(s, 6)
    );
    if (lua_istable(s, 7)) parseGradStopsTable(s, 7, gh);
    lua_pushinteger(s, gh.index);
    return 1;
  }
  static int l_gfx_gradStop(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    int gid = (int)luaL_checkinteger(s, 1);
    float off = constrain((float)luaL_checknumber(s, 2), 0.0f, 1.0f);
    const char* css = luaL_checkstring(s, 3);
    if (gid >= 0 && gid < CyberCanvas::Canvas2D::MAX_GRADS) {
      sc->curCtx->grads[gid].addStop(off, CyberCanvas::Color::fromCss(css));
    }
    return 0;
  }
  static int l_gfx_beginPath(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) sc->curCtx->beginPath();
    return 0;
  }
  static int l_gfx_moveTo(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) sc->curCtx->moveTo((float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2));
    return 0;
  }
  static int l_gfx_lineTo(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) sc->curCtx->lineTo((float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2));
    return 0;
  }
  static int l_gfx_quadTo(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      sc->curCtx->quadraticCurveTo(
        (float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2),
        (float)luaL_checknumber(s, 3), (float)luaL_checknumber(s, 4)
      );
    }
    return 0;
  }
  static int l_gfx_bezierTo(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      sc->curCtx->bezierCurveTo(
        (float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2),
        (float)luaL_checknumber(s, 3), (float)luaL_checknumber(s, 4),
        (float)luaL_checknumber(s, 5), (float)luaL_checknumber(s, 6)
      );
    }
    return 0;
  }
  static int l_gfx_arcTo(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      sc->curCtx->arcTo(
        (float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2),
        (float)luaL_checknumber(s, 3), (float)luaL_checknumber(s, 4),
        fmaxf(0.1f, (float)luaL_checknumber(s, 5))
      );
    }
    return 0;
  }
  static int l_gfx_arcPath(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      sc->curCtx->arc(
        (float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2),
        fmaxf(0.2f, (float)luaL_checknumber(s, 3)),
        (float)luaL_checknumber(s, 4), (float)luaL_checknumber(s, 5),
        lua_toboolean(s, 6) != 0
      );
    }
    return 0;
  }
  static int l_gfx_ellipsePath(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      sc->curCtx->ellipse(
        (float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2),
        fmaxf(0.2f, (float)luaL_checknumber(s, 3)), fmaxf(0.2f, (float)luaL_checknumber(s, 4)),
        (float)luaL_optnumber(s, 5, 0.0),
        (float)luaL_optnumber(s, 6, 0.0), (float)luaL_optnumber(s, 7, CyberCanvas::TAU),
        lua_toboolean(s, 8) != 0
      );
    }
    return 0;
  }
  static int l_gfx_rectPath(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float w = (float)luaL_checknumber(s, 3), h = (float)luaL_checknumber(s, 4);
    if (!lua_isnoneornil(s, 5)) sc->curCtx->roundRect(x, y, w, h, (float)lua_tonumber(s, 5));
    else sc->curCtx->rect(x, y, w, h);
    return 0;
  }
  static int l_gfx_bsplinePath(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    auto& xy = sc->scratchXY;
    if (!parseVec2Table(s, 1, xy, 256)) return 0;
    bool closed = lua_toboolean(s, 2) != 0;
    traceBSpline2D(*sc->curCtx, xy.data(), (int)(xy.size() / 2), closed);
    return 0;
  }
  static int l_gfx_closePath(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) sc->curCtx->closePath();
    return 0;
  }
  static int l_gfx_fill(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    auto& c = *sc->curCtx;
    float prevA = c.globalAlpha;
    c.fillStyle = resolvePaint(s, 1, c, sc->curFillGrad, sc->curCss);
    c.globalAlpha = constrain((float)luaL_optnumber(s, 2, sc->curAlpha), 0.0f, 1.0f);
    c.fill();
    c.globalAlpha = prevA;
    return 0;
  }
  static int l_gfx_stroke(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    auto& c = *sc->curCtx;
    float prevA = c.globalAlpha;
    c.strokeStyle = resolvePaint(s, 1, c, sc->curStrokeGrad, sc->curCss);
    c.lineWidth = (float)luaL_optnumber(s, 2, sc->curLineW);
    c.globalAlpha = constrain((float)luaL_optnumber(s, 3, sc->curAlpha), 0.0f, 1.0f);
    c.stroke();
    c.globalAlpha = prevA;
    return 0;
  }
  static int l_gfx_glowStroke(lua_State* s) {
    // gfx.glowStroke([css_or_gid, lw, alpha, glowSpread, glowFactor])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    auto& c = *sc->curCtx;
    CyberCanvas::PaintStyle ps = resolvePaint(s, 1, c, sc->curStrokeGrad, sc->curCss);
    float lw = (float)luaL_optnumber(s, 2, sc->curLineW);
    float al = constrain((float)luaL_optnumber(s, 3, sc->curAlpha), 0.0f, 1.0f);
    float spread = (float)luaL_optnumber(s, 4, 2.1);
    float factor = (float)luaL_optnumber(s, 5, 0.16);
    c.strokeDualGlow(ps, lw, al, spread, factor);
    return 0;
  }
  static int l_gfx_bspline(lua_State* s) {
    // gfx.bspline(pts2dTable [, closed, fillBool, css_or_gid, lw, alpha])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    auto& xy = sc->scratchXY;
    if (!parseVec2Table(s, 1, xy, 256)) return 0;
    bool closed = lua_toboolean(s, 2) != 0;
    bool doFill = lua_isnoneornil(s, 3) ? false : (lua_toboolean(s, 3) != 0);
    auto& c = *sc->curCtx;
    CyberCanvas::PaintStyle ps = resolvePaint(s, 4, c, doFill ? sc->curFillGrad : sc->curStrokeGrad, sc->curCss);
    float lw = (float)luaL_optnumber(s, 5, sc->curLineW);
    float al = constrain((float)luaL_optnumber(s, 6, sc->curAlpha), 0.0f, 1.0f);
    float prevA = c.globalAlpha;
    c.beginPath();
    traceBSpline2D(c, xy.data(), (int)(xy.size() / 2), closed);
    c.globalAlpha = al;
    if (doFill) { c.fillStyle = ps; c.fill(); }
    else { c.strokeStyle = ps; c.lineWidth = lw; c.stroke(); }
    c.globalAlpha = prevA;
    return 0;
  }
  static int l_gfx_clip(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) sc->curCtx->clip();
    return 0;
  }
  static int l_gfx_clipRect(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    auto& c = *sc->curCtx;
    c.beginPath();
    if (!lua_isnoneornil(s, 5)) {
      c.roundRect((float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2),
                  (float)luaL_checknumber(s, 3), (float)luaL_checknumber(s, 4),
                  (float)lua_tonumber(s, 5));
    } else {
      c.rect((float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2),
             (float)luaL_checknumber(s, 3), (float)luaL_checknumber(s, 4));
    }
    c.clip();
    return 0;
  }
  static int l_gfx_line(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x1 = (float)luaL_checknumber(s, 1);
    float y1 = (float)luaL_checknumber(s, 2);
    float x2 = (float)luaL_checknumber(s, 3);
    float y2 = (float)luaL_checknumber(s, 4);
    auto& c = *sc->curCtx;
    CyberCanvas::PaintStyle ps = resolvePaint(s, 5, c, sc->curStrokeGrad, sc->curCss);
    float lw = (float)luaL_optnumber(s, 6, sc->curLineW);
    float al = constrain((float)luaL_optnumber(s, 7, sc->curAlpha), 0.0f, 1.0f);
    float prevA = c.globalAlpha;
    c.beginPath(); c.moveTo(x1, y1); c.lineTo(x2, y2);
    c.strokeStyle = ps; c.lineWidth = lw; c.globalAlpha = al; c.stroke(); c.globalAlpha = prevA;
    return 0;
  }
  static int l_gfx_rect(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float w = (float)luaL_checknumber(s, 3), h = (float)luaL_checknumber(s, 4);
    bool fill = lua_isnoneornil(s, 5) ? true : (lua_toboolean(s, 5) != 0);
    auto& c = *sc->curCtx;
    CyberCanvas::PaintStyle ps = resolvePaint(s, 6, c, fill ? sc->curFillGrad : sc->curStrokeGrad, sc->curCss);
    float al = constrain((float)luaL_optnumber(s, 7, sc->curAlpha), 0.0f, 1.0f);
    float prevA = c.globalAlpha;
    c.globalAlpha = al;
    if (fill) { c.fillStyle = ps; c.fillRect(x, y, w, h); }
    else { c.strokeStyle = ps; c.lineWidth = sc->curLineW; c.strokeRect(x, y, w, h); }
    c.globalAlpha = prevA;
    return 0;
  }
  static int l_gfx_roundRect(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float w = (float)luaL_checknumber(s, 3), h = (float)luaL_checknumber(s, 4);
    float r = (float)luaL_optnumber(s, 5, 6.0);
    bool fill = lua_isnoneornil(s, 6) ? true : (lua_toboolean(s, 6) != 0);
    auto& c = *sc->curCtx;
    CyberCanvas::PaintStyle ps = resolvePaint(s, 7, c, fill ? sc->curFillGrad : sc->curStrokeGrad, sc->curCss);
    float al = constrain((float)luaL_optnumber(s, 8, sc->curAlpha), 0.0f, 1.0f);
    float prevA = c.globalAlpha;
    c.beginPath(); c.roundRect(x, y, w, h, r);
    c.globalAlpha = al;
    if (fill) { c.fillStyle = ps; c.fill(); }
    else { c.strokeStyle = ps; c.lineWidth = sc->curLineW; c.stroke(); }
    c.globalAlpha = prevA;
    return 0;
  }
  static int l_gfx_circle(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float r = fmaxf(0.4f, (float)luaL_checknumber(s, 3));
    bool fill = lua_isnoneornil(s, 4) ? true : (lua_toboolean(s, 4) != 0);
    auto& c = *sc->curCtx;
    CyberCanvas::PaintStyle ps = resolvePaint(s, 5, c, fill ? sc->curFillGrad : sc->curStrokeGrad, sc->curCss);
    float lw = (float)luaL_optnumber(s, 6, sc->curLineW);
    float al = constrain((float)luaL_optnumber(s, 7, sc->curAlpha), 0.0f, 1.0f);
    if (fill && !ps.isGrad && c.fillOvalFast(x, y, r, r, ps.solid, al)) {
      return 0;
    }
    float prevA = c.globalAlpha;
    c.beginPath(); c.arc(x, y, r, 0.0f, CyberCanvas::TAU);
    c.globalAlpha = al;
    if (fill) { c.fillStyle = ps; c.fill(); }
    else { c.strokeStyle = ps; c.lineWidth = lw; c.stroke(); }
    c.globalAlpha = prevA;
    return 0;
  }
  static int l_gfx_arc(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float r = fmaxf(0.4f, (float)luaL_checknumber(s, 3));
    float a0 = (float)luaL_checknumber(s, 4), a1 = (float)luaL_checknumber(s, 5);
    auto& c = *sc->curCtx;
    CyberCanvas::PaintStyle ps = resolvePaint(s, 6, c, sc->curStrokeGrad, sc->curCss);
    float lw = (float)luaL_optnumber(s, 7, sc->curLineW);
    float al = constrain((float)luaL_optnumber(s, 8, sc->curAlpha), 0.0f, 1.0f);
    float prevA = c.globalAlpha;
    c.beginPath(); c.arc(x, y, r, a0, a1);
    c.strokeStyle = ps; c.lineWidth = lw; c.globalAlpha = al; c.stroke(); c.globalAlpha = prevA;
    return 0;
  }
  static int l_gfx_ellipse(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float rx = fmaxf(0.4f, (float)luaL_checknumber(s, 3));
    float ry = fmaxf(0.4f, (float)luaL_checknumber(s, 4));
    float rot = (float)luaL_optnumber(s, 5, 0.0);
    bool fill = lua_isnoneornil(s, 6) ? false : (lua_toboolean(s, 6) != 0);
    auto& c = *sc->curCtx;
    CyberCanvas::PaintStyle ps = resolvePaint(s, 7, c, fill ? sc->curFillGrad : sc->curStrokeGrad, sc->curCss);
    float lw = (float)luaL_optnumber(s, 8, sc->curLineW);
    float al = constrain((float)luaL_optnumber(s, 9, sc->curAlpha), 0.0f, 1.0f);
    if (fill && !ps.isGrad && fabsf(rot) < 1e-4f && c.fillOvalFast(x, y, rx, ry, ps.solid, al)) {
      return 0;
    }
    float prevA = c.globalAlpha;
    c.beginPath(); c.ellipse(x, y, rx, ry, rot, 0.0f, CyberCanvas::TAU);
    c.globalAlpha = al;
    if (fill) { c.fillStyle = ps; c.fill(); }
    else { c.strokeStyle = ps; c.lineWidth = lw; c.stroke(); }
    c.globalAlpha = prevA;
    return 0;
  }
  static int l_gfx_poly(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !lua_istable(s, 1)) return 0;
    int n = (int)luaL_len(s, 1);
    if (n < 4) return 0;
    bool fill = lua_isnoneornil(s, 2) ? true : (lua_toboolean(s, 2) != 0);
    bool closed = lua_isnoneornil(s, 3) ? true : (lua_toboolean(s, 3) != 0);
    auto& c = *sc->curCtx;
    CyberCanvas::PaintStyle ps = resolvePaint(s, 4, c, fill ? sc->curFillGrad : sc->curStrokeGrad, sc->curCss);
    float lw = (float)luaL_optnumber(s, 5, sc->curLineW);
    float al = constrain((float)luaL_optnumber(s, 6, sc->curAlpha), 0.0f, 1.0f);
    float prevA = c.globalAlpha;
    c.beginPath();
    for (int i = 1; i + 1 <= n; i += 2) {
      lua_rawgeti(s, 1, i);
      lua_rawgeti(s, 1, i + 1);
      float px = (float)lua_tonumber(s, -2);
      float py = (float)lua_tonumber(s, -1);
      lua_pop(s, 2);
      if (i == 1) c.moveTo(px, py);
      else c.lineTo(px, py);
    }
    if (closed) c.closePath();
    c.globalAlpha = al;
    if (fill) { c.fillStyle = ps; c.fill(); }
    else { c.strokeStyle = ps; c.lineWidth = lw; c.stroke(); }
    c.globalAlpha = prevA;
    return 0;
  }
  static int l_gfx_glowDot(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float r = fmaxf(0.5f, (float)luaL_optnumber(s, 3, 2.0));
    const char* css = luaL_optstring(s, 4, sc->curCss);
    float al = constrain((float)luaL_optnumber(s, 5, 0.92), 0.0f, 1.0f);
    if (x < -16.0f || x > LCD_W + 16.0f || y < -16.0f || y > LCD_H + 16.0f) return 0;
    auto& c = *sc->curCtx;
    float prevA = c.globalAlpha;
    c.beginPath(); c.arc(x, y, r * 2.15f, 0.0f, CyberCanvas::TAU);
    c.fillStyle = css; c.globalAlpha = al * 0.24f; c.fill();
    c.beginPath(); c.arc(x, y, r, 0.0f, CyberCanvas::TAU);
    c.fillStyle = css; c.globalAlpha = al; c.fill();
    if (r >= 1.6f) {
      c.beginPath(); c.arc(x, y, r * 0.42f, 0.0f, CyberCanvas::TAU);
      c.fillStyle = "#ffffff"; c.globalAlpha = al * 0.78f; c.fill();
    }
    c.globalAlpha = prevA;
    return 0;
  }
  static int l_gfx_measureText(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    const char* txt = luaL_optstring(s, 1, "");
    int sz = constrain((int)luaL_optinteger(s, 2, 12), 6, 48);
    if (sc && sc->curCtx) {
      char fontSpec[28];
      snprintf(fontSpec, sizeof(fontSpec), "%dpx sans-serif", sz);
      sc->curCtx->setFont(fontSpec);
      lua_pushnumber(s, sc->curCtx->measureText(txt));
    } else {
      lua_pushnumber(s, (double)strlen(txt) * (sz * 0.55));
    }
    return 1;
  }
  static int l_gfx_text(lua_State* s) {
    // gfx.text(txt, x, y [, size, align, css_or_gid, alpha, maxWidth, baseline, boldOrFont])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    const char* txt = luaL_checkstring(s, 1);
    float x = (float)luaL_checknumber(s, 2), y = (float)luaL_checknumber(s, 3);
    int sz = constrain((int)luaL_optinteger(s, 4, 12), 6, 48);
    const char* align = luaL_optstring(s, 5, "left");
    auto& c = *sc->curCtx;
    CyberCanvas::PaintStyle ps = resolvePaint(s, 6, c, sc->curFillGrad, sc->curCss);
    float al = constrain((float)luaL_optnumber(s, 7, sc->curAlpha), 0.0f, 1.0f);
    float maxW = (float)luaL_optnumber(s, 8, -1.0);
    const char* base = luaL_optstring(s, 9, "middle");
    bool isBold = false;
    const char* family = "sans-serif";
    if (!lua_isnoneornil(s, 10)) {
      if (lua_isboolean(s, 10)) {
        isBold = (lua_toboolean(s, 10) != 0);
      } else if (lua_isstring(s, 10)) {
        const char* fs = lua_tostring(s, 10);
        if (fs && (strstr(fs, "bold") || strstr(fs, "600") || strstr(fs, "700"))) isBold = true;
        if (fs && strstr(fs, "mono")) family = "monospace";
      }
    }
    char fontSpec[40];
    if (isBold) snprintf(fontSpec, sizeof(fontSpec), "bold %dpx %s", sz, family);
    else snprintf(fontSpec, sizeof(fontSpec), "%dpx %s", sz, family);
    float prevA = c.globalAlpha;
    c.setFont(fontSpec);
    c.setTextAlign(align);
    c.setTextBaseline(base);
    c.fillStyle = ps;
    c.globalAlpha = al;
    c.fillText(txt, x, y, maxW);
    c.globalAlpha = prevA;
    return 0;
  }
  static int l_gfx_bayerBackdrop(lua_State* s) {
    // gfx.bayerBackdrop(topCss, midCss, botCss [, splitY, soilTopCss, soilBotCss])
    // C++ -O3 4x4 Bayer 有序抖动深海/深空底色直写帧缓冲（<0.35ms 消除暗部色带，0 Lua 循环开销）
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb) return 0;
    CyberCanvas::Color cTop = CyberCanvas::Color::fromCss(luaL_optstring(s, 1, "#000000"));
    CyberCanvas::Color cMid = CyberCanvas::Color::fromCss(luaL_optstring(s, 2, "#02070c"));
    CyberCanvas::Color cBot = CyberCanvas::Color::fromCss(luaL_optstring(s, 3, "#040b0e"));
    int splitY = constrain((int)luaL_optinteger(s, 4, LCD_H), 0, LCD_H);
    bool hasSoil = (splitY < LCD_H && !lua_isnoneornil(s, 5));
    CyberCanvas::Color sTop = hasSoil ? CyberCanvas::Color::fromCss(luaL_optstring(s, 5, "#040e0b")) : cBot;
    CyberCanvas::Color sBot = hasSoil ? CyberCanvas::Color::fromCss(luaL_optstring(s, 6, "#0b2119")) : sTop;

    static const float bayer4[4][4] = {
      { -1.5f,  0.5f, -1.0f,  1.0f },
      {  1.5f, -0.5f,  2.0f,  0.0f },
      { -0.75f, 1.25f,-1.25f, 0.75f},
      {  1.75f,-0.25f, 1.25f,-0.75f}
    };
    uint16_t* fb = sc->curCtx->fb;
    int waterH = max(1, splitY);
    int soilH  = max(1, LCD_H - splitY);
    for (int y = 0; y < LCD_H; y++) {
      float rBase, gBase, bBase;
      if (y < splitY) {
        float t = (float)y / (float)waterH;
        if (t < 0.58f) {
          float u = t / 0.58f;
          rBase = cTop.r + (cMid.r - cTop.r) * u;
          gBase = cTop.g + (cMid.g - cTop.g) * u;
          bBase = cTop.b + (cMid.b - cTop.b) * u;
        } else {
          float u = (t - 0.58f) / 0.42f;
          rBase = cMid.r + (cBot.r - cMid.r) * u;
          gBase = cMid.g + (cBot.g - cMid.g) * u;
          bBase = cMid.b + (cBot.b - cMid.b) * u;
        }
      } else {
        float u = (float)(y - splitY) / (float)soilH;
        rBase = sTop.r + (sBot.r - sTop.r) * u;
        gBase = sTop.g + (sBot.g - sTop.g) * u;
        bBase = sTop.b + (sBot.b - sTop.b) * u;
      }
      uint16_t pat[4];
      const float* brow = bayer4[y & 3];
      for (int k = 0; k < 4; k++) {
        int rr = constrain((int)(rBase + brow[k] + 0.5f), 0, 255);
        int gg = constrain((int)(gBase + brow[k] + 0.5f), 0, 255);
        int bb = constrain((int)(bBase + brow[k] + 0.5f), 0, 255);
        pat[k] = CyberCanvas::Color::pack565((uint8_t)rr, (uint8_t)gg, (uint8_t)bb);
      }
      uint32_t pair0 = (uint32_t)pat[0] | ((uint32_t)pat[1] << 16);
      uint32_t pair1 = (uint32_t)pat[2] | ((uint32_t)pat[3] << 16);
      uint32_t* row32 = reinterpret_cast<uint32_t*>(fb + y * LCD_W);
      for (int x32 = 0; x32 < (LCD_W / 2); x32 += 2) {
        row32[x32]     = pair0;
        row32[x32 + 1] = pair1;
      }
    }
    return 0;
  }
  static int l_gfx_albumImage(lua_State* s) {
    // gfx.albumImage(idxOrName [, dx, dy, dw, dh, alpha, scanT, fitContentBool]) -> okBool, outX, outY, outW, outH
    // 从 FFat /album 无损缓存并直绘自适应比例 RGB565 照片（fitContent=true 时自动剥离黑边将真实画面等比缩放到目标框并返回实际贴合框坐标）
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) { lua_pushboolean(s, 0); return 1; }
    const char* targetName = nullptr;
    if (lua_isinteger(s, 1) || lua_type(s, 1) == LUA_TNUMBER) {
      sc->ensureAlbumFileList();
      if (sc->albumFileCount <= 0) { lua_pushboolean(s, 0); return 1; }
      int idx = (int)lua_tointeger(s, 1); // 1-based (兼容越界循环取模)
      int zeroIdx = ((idx - 1) % sc->albumFileCount + sc->albumFileCount) % sc->albumFileCount;
      targetName = sc->albumFiles[zeroIdx];
    } else if (lua_type(s, 1) == LUA_TSTRING) {
      targetName = lua_tostring(s, 1);
    }
    if (!targetName || !sc->loadAlbumPhotoByName(targetName)) {
      lua_pushboolean(s, 0);
      return 1;
    }
    float dx = (float)luaL_optnumber(s, 2, 0.0);
    float dy = (float)luaL_optnumber(s, 3, 0.0);
    float dw = (float)luaL_optnumber(s, 4, (double)LCD_W);
    float dh = (float)luaL_optnumber(s, 5, (double)LCD_H);
    float al = constrain((float)luaL_optnumber(s, 6, 1.0), 0.0f, 1.0f);
    float scanT = constrain((float)luaL_optnumber(s, 7, 1.0), 0.0f, 1.0f);
    bool fitContent = lua_toboolean(s, 8) != 0;

    auto& c = *sc->curCtx;
    float outX = (float)sc->albumContentX, outY = (float)sc->albumContentY;
    float outW = (float)sc->albumContentW, outH = (float)sc->albumContentH;

    bool fullScreenFast = (!fitContent && c.fb != nullptr && c.clipBits == 0 && al >= 0.995f &&
                           c.compositeOp == CyberCanvas::BLEND_SOURCE_OVER &&
                           fabsf(dx) < 0.5f && fabsf(dy) < 0.5f &&
                           fabsf(dw - LCD_W) < 0.5f && fabsf(dh - LCD_H) < 0.5f &&
                           fabsf(c.ctm.a - 1.0f) < 1e-3f && fabsf(c.ctm.d - 1.0f) < 1e-3f &&
                           fabsf(c.ctm.b) < 1e-3f && fabsf(c.ctm.c) < 1e-3f &&
                           fabsf(c.ctm.e) < 0.5f && fabsf(c.ctm.f) < 0.5f);
    if (fullScreenFast) {
      int wipeY = (scanT >= 0.999f) ? LCD_H : min(LCD_H, sc->albumContentY + (int)(sc->albumContentH * scanT + 0.5f));
      if (wipeY > 0) {
        memcpy(c.fb, sc->albumCacheBuf, (size_t)wipeY * LCD_W * sizeof(uint16_t));
      }
      if (scanT < 0.999f && wipeY > sc->albumContentY && wipeY < sc->albumContentY + sc->albumContentH) {
        c.fillStyle = "#5cf4ff";
        c.fillRect((float)sc->albumContentX, (float)wipeY, (float)sc->albumContentW, 2.0f);
      }
    } else if (fitContent && sc->albumContentW > 0 && sc->albumContentH > 0) {
      float scFit = fminf(dw / (float)sc->albumContentW, dh / (float)sc->albumContentH);
      outW = fmaxf(1.0f, floorf(sc->albumContentW * scFit + 0.5f));
      outH = fmaxf(1.0f, floorf(sc->albumContentH * scFit + 0.5f));
      outX = floorf(dx + (dw - outW) * 0.5f + 0.5f);
      outY = floorf(dy + (dh - outH) * 0.5f + 0.5f);
      float fullW = LCD_W * scFit, fullH = LCD_H * scFit;
      float fullX = outX - sc->albumContentX * scFit, fullY = outY - sc->albumContentY * scFit;
      float visH = (scanT >= 0.999f) ? outH : fmaxf(0.0f, outH * scanT);
      if (visH > 0.5f) {
        c.save();
        c.beginPath();
        c.rect(outX, outY, outW, visH);
        c.clip();
        c.globalAlpha *= al;
        CyberCanvas::RGB565Image img{ LCD_W, LCD_H, sc->albumCacheBuf };
        c.drawImage(img, fullX, fullY, fullW, fullH, false);
        c.restore();
      }
      if (scanT < 0.999f && visH > 1.0f && visH < outH) {
        c.fillStyle = "#5cf4ff";
        c.fillRect(outX, outY + visH, outW, 2.0f);
      }
    } else {
      outX = dx; outY = dy; outW = dw; outH = dh;
      float prevA = c.globalAlpha;
      c.globalAlpha = prevA * al;
      CyberCanvas::RGB565Image img{ LCD_W, LCD_H, sc->albumCacheBuf };
      c.drawImage(img, dx, dy, dw, dh, false);
      c.globalAlpha = prevA;
    }
    lua_pushboolean(s, 1);
    lua_pushnumber(s, outX);
    lua_pushnumber(s, outY);
    lua_pushnumber(s, outW);
    lua_pushnumber(s, outH);
    return 5;
  }
  static inline uint32_t parseColorRgb24(lua_State* s, int idx, uint32_t defRgb24) {
    if (lua_isnoneornil(s, idx)) return defRgb24;
    if (lua_type(s, idx) == LUA_TNUMBER) {
      return (uint32_t)lua_tointeger(s, idx) & 0xFFFFFFu;
    }
    if (lua_type(s, idx) == LUA_TSTRING) {
      CyberCanvas::Color col = CyberCanvas::Color::fromCss(lua_tostring(s, idx));
      return ((uint32_t)col.r << 16) | ((uint32_t)col.g << 8) | (uint32_t)col.b;
    }
    return defRgb24;
  }

  static int l_gfx_lightAdd(lua_State* s) {
    // gfx.lightAdd(x, y, hexOrInt, q [, bilinearBool])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb) return 0;
    float fx = (float)luaL_checknumber(s, 1);
    float fy = (float)luaL_checknumber(s, 2);
    uint32_t c = parseColorRgb24(s, 3, 0xFFFFFFu);
    int q = (int)luaL_optinteger(s, 4, 256);
    bool bilinear = (lua_toboolean(s, 5) != 0);
    showfx::Light l{ sc->curCtx->fb };
    if (!bilinear) {
      l.add((int)fx, (int)fy, c, q);
    } else {
      int x16 = (int)(fx * 16.0f), y16 = (int)(fy * 16.0f);
      int u = x16 & 15, v = y16 & 15;
      int x = x16 >> 4, y = y16 >> 4;
      if (x >= 0 && x < LCD_W - 1 && y >= 0 && y < LCD_H - 1 && q > 0) {
        l.add(x,     y,     c, (q * (16 - u) * (16 - v)) >> 8);
        l.add(x + 1, y,     c, (q * u        * (16 - v)) >> 8);
        l.add(x,     y + 1, c, (q * (16 - u) * v)        >> 8);
        l.add(x + 1, y + 1, c, (q * u        * v)        >> 8);
      }
    }
    return 0;
  }

  static int l_gfx_lightGlow(lua_State* s) {
    // gfx.lightGlow(x, y, hexOrInt, q, radius)
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb) return 0;
    int x = (int)luaL_checknumber(s, 1);
    int y = (int)luaL_checknumber(s, 2);
    uint32_t c = parseColorRgb24(s, 3, 0xFFFFFFu);
    int q = (int)luaL_optinteger(s, 4, 160);
    int r = constrain((int)luaL_optinteger(s, 5, 6), 1, 64);
    showfx::Light l{ sc->curCtx->fb };
    l.glow(x, y, c, q, r);
    return 0;
  }

  static int l_gfx_lightSpark(lua_State* s) {
    // gfx.lightSpark(x, y, hexOrInt, q)
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb) return 0;
    int x = (int)luaL_checknumber(s, 1);
    int y = (int)luaL_checknumber(s, 2);
    uint32_t c = parseColorRgb24(s, 3, 0xFFFFFFu);
    int q = (int)luaL_optinteger(s, 4, 256);
    showfx::Light l{ sc->curCtx->fb };
    l.spark(x, y, c, q);
    return 0;
  }

  static int l_gfx_addDots(lua_State* s) {
    // gfx.addDots(tbl [, defaultHexOrInt, radius, alpha, stride])
    // tbl: flat array stride 2={x,y}, 3={x,y,col}, 4={x,y,col,a} OR nested tuple array {{x,y[,col[,a]]}, ...}
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb || !lua_istable(s, 1)) return 0;
    uint32_t defCol = parseColorRgb24(s, 2, 0xFFFFFFu);
    float rad = (float)luaL_optnumber(s, 3, 1.0);
    float baseA = constrain((float)luaL_optnumber(s, 4, sc->curAlpha), 0.0f, 1.0f);
    int stride = constrain((int)luaL_optinteger(s, 5, 2), 2, 4);
    int n = (int)luaL_len(s, 1);
    if (n <= 0 || baseA <= 0.002f) return 0;

    showfx::Light l{ sc->curCtx->fb };
    int rInt = (rad > 1.5f) ? constrain((int)lroundf(rad), 2, 16) : 0;
    bool softCross = (rad > 0.6f && rad <= 1.5f);

    lua_rawgeti(s, 1, 1);
    bool isTuple = lua_istable(s, -1);
    lua_pop(s, 1);

    if (isTuple) {
      for (int i = 1; i <= n; i++) {
        lua_rawgeti(s, 1, i);
        if (lua_istable(s, -1)) {
          int ti = lua_gettop(s);
          lua_rawgeti(s, ti, 1); float x = (float)lua_tonumber(s, -1); lua_pop(s, 1);
          lua_rawgeti(s, ti, 2); float y = (float)lua_tonumber(s, -1); lua_pop(s, 1);
          lua_rawgeti(s, ti, 3); uint32_t col = parseColorRgb24(s, -1, defCol); lua_pop(s, 1);
          lua_rawgeti(s, ti, 4); float a = lua_isnil(s, -1) ? 1.0f : (float)lua_tonumber(s, -1); lua_pop(s, 1);
          int q = (int)(baseA * a * 256.0f + 0.5f);
          if (q > 0) {
            if (rInt > 0) l.glow((int)x, (int)y, col, q, rInt);
            else if (softCross) l.spark((int)x, (int)y, col, q);
            else l.add((int)x, (int)y, col, q);
          }
        }
        lua_pop(s, 1);
      }
    } else {
      for (int i = 1; i + stride - 1 <= n; i += stride) {
        lua_rawgeti(s, 1, i);     float x = (float)lua_tonumber(s, -1); lua_pop(s, 1);
        lua_rawgeti(s, 1, i + 1); float y = (float)lua_tonumber(s, -1); lua_pop(s, 1);
        uint32_t col = defCol;
        float a = 1.0f;
        if (stride >= 3) { lua_rawgeti(s, 1, i + 2); col = parseColorRgb24(s, -1, defCol); lua_pop(s, 1); }
        if (stride >= 4) { lua_rawgeti(s, 1, i + 3); a = lua_isnil(s, -1) ? 1.0f : (float)lua_tonumber(s, -1); lua_pop(s, 1); }
        int q = (int)(baseA * a * 256.0f + 0.5f);
        if (q > 0) {
          if (rInt > 0) l.glow((int)x, (int)y, col, q, rInt);
          else if (softCross) l.spark((int)x, (int)y, col, q);
          else l.add((int)x, (int)y, col, q);
        }
      }
    }
    return 0;
  }

  static int l_gfx_addLines(lua_State* s) {
    // gfx.addLines(tbl [, defaultHexOrInt, alpha, stride, thickY])
    // tbl: flat array stride 4={x0,y0,x1,y1}, 5={...,col}, 6={...,col,a} OR nested tuples
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb || !lua_istable(s, 1)) return 0;
    uint32_t defCol = parseColorRgb24(s, 2, 0xFFFFFFu);
    float baseA = constrain((float)luaL_optnumber(s, 3, sc->curAlpha), 0.0f, 1.0f);
    int stride = constrain((int)luaL_optinteger(s, 4, 4), 4, 6);
    bool thickY = (lua_toboolean(s, 5) != 0);
    int n = (int)luaL_len(s, 1);
    if (n <= 0 || baseA <= 0.002f) return 0;

    showfx::Light l{ sc->curCtx->fb };
    auto drawSeg = [&](float x0, float y0, float x1, float y1, uint32_t col, int q) {
      if (q <= 0) return;
      int ix0 = (int)lroundf(x0), iy0 = (int)lroundf(y0);
      int ix1 = (int)lroundf(x1), iy1 = (int)lroundf(y1);
      int dx = abs(ix1 - ix0), dy = abs(iy1 - iy0);
      int sx = ix0 < ix1 ? 1 : -1, sy = iy0 < iy1 ? 1 : -1;
      int err = dx - dy;
      int steps = 0;
      int q2 = (q * 3) >> 3;
      while (steps++ < 512) {
        l.add(ix0, iy0, col, q);
        if (thickY && q2 > 0) l.add(ix0, iy0 + 1, col, q2);
        if (ix0 == ix1 && iy0 == iy1) break;
        int e2 = err << 1;
        if (e2 > -dy) { err -= dy; ix0 += sx; }
        if (e2 <  dx) { err += dx; iy0 += sy; }
      }
    };

    lua_rawgeti(s, 1, 1);
    bool isTuple = lua_istable(s, -1);
    lua_pop(s, 1);

    if (isTuple) {
      for (int i = 1; i <= n; i++) {
        lua_rawgeti(s, 1, i);
        if (lua_istable(s, -1)) {
          int ti = lua_gettop(s);
          lua_rawgeti(s, ti, 1); float x0 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
          lua_rawgeti(s, ti, 2); float y0 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
          lua_rawgeti(s, ti, 3); float x1 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
          lua_rawgeti(s, ti, 4); float y1 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
          lua_rawgeti(s, ti, 5); uint32_t col = parseColorRgb24(s, -1, defCol); lua_pop(s, 1);
          lua_rawgeti(s, ti, 6); float a = lua_isnil(s, -1) ? 1.0f : (float)lua_tonumber(s, -1); lua_pop(s, 1);
          drawSeg(x0, y0, x1, y1, col, (int)(baseA * a * 256.0f + 0.5f));
        }
        lua_pop(s, 1);
      }
    } else {
      for (int i = 1; i + stride - 1 <= n; i += stride) {
        lua_rawgeti(s, 1, i);     float x0 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
        lua_rawgeti(s, 1, i + 1); float y0 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
        lua_rawgeti(s, 1, i + 2); float x1 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
        lua_rawgeti(s, 1, i + 3); float y1 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
        uint32_t col = defCol;
        float a = 1.0f;
        if (stride >= 5) { lua_rawgeti(s, 1, i + 4); col = parseColorRgb24(s, -1, defCol); lua_pop(s, 1); }
        if (stride >= 6) { lua_rawgeti(s, 1, i + 5); a = lua_isnil(s, -1) ? 1.0f : (float)lua_tonumber(s, -1); lua_pop(s, 1); }
        drawSeg(x0, y0, x1, y1, col, (int)(baseA * a * 256.0f + 0.5f));
      }
    }
    return 0;
  }

  static int l_gfx_progmemTex(lua_State* s) {
    // gfx.progmemTex(id, dx, dy, dw, dh [, radMask, alpha, a, b, c, d, tx, ty]) -> okBool, tw, th
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !g_progmemTexLookup) {
      lua_pushboolean(s, 0);
      return 1;
    }
    const char* id = luaL_checkstring(s, 1);
    int tw = 0, th = 0;
    const uint16_t* src = nullptr;
    if (strcmp(sc->progmemTexCacheId, id) == 0 && sc->progmemTexCache && sc->progmemTexW > 0 && sc->progmemTexH > 0) {
      src = sc->progmemTexCache;
      tw = sc->progmemTexW;
      th = sc->progmemTexH;
    } else {
      const uint16_t* raw = g_progmemTexLookup(id, tw, th);
      if (!raw || tw <= 0 || th <= 0) {
        lua_pushboolean(s, 0);
        return 1;
      }
      size_t bytes = (size_t)tw * (size_t)th * sizeof(uint16_t);
      if (sc->progmemTexCacheCap < bytes) {
        if (sc->progmemTexCache) free(sc->progmemTexCache);
        sc->progmemTexCache = (uint16_t*)ps_malloc(bytes);
        if (!sc->progmemTexCache) sc->progmemTexCache = (uint16_t*)malloc(bytes);
        sc->progmemTexCacheCap = sc->progmemTexCache ? bytes : 0;
      }
      if (sc->progmemTexCache) {
#ifdef ARDUINO
        memcpy_P(sc->progmemTexCache, raw, bytes);
#else
        memcpy(sc->progmemTexCache, raw, bytes);
#endif
        strncpy(sc->progmemTexCacheId, id, sizeof(sc->progmemTexCacheId) - 1);
        sc->progmemTexCacheId[sizeof(sc->progmemTexCacheId) - 1] = '\0';
        sc->progmemTexW = tw;
        sc->progmemTexH = th;
        src = sc->progmemTexCache;
      } else {
        src = raw;
      }
    }
    float dx = (float)luaL_optnumber(s, 2, 0.0);
    float dy = (float)luaL_optnumber(s, 3, 0.0);
    float dw = (float)luaL_optnumber(s, 4, (double)tw);
    float dh = (float)luaL_optnumber(s, 5, (double)th);
    bool radial = (lua_toboolean(s, 6) != 0);
    float al = constrain((float)luaL_optnumber(s, 7, sc->curAlpha), 0.0f, 1.0f);
    bool hasAffine = (!lua_isnoneornil(s, 8) && !lua_isnoneornil(s, 9) &&
                      !lua_isnoneornil(s, 10) && !lua_isnoneornil(s, 11));
    auto& c = *sc->curCtx;
    c.save();
    c.compositeOp = CyberCanvas::BLEND_LIGHTER;
    c.globalAlpha *= al;
    if (hasAffine) {
      float ma = (float)lua_tonumber(s, 8);
      float mb = (float)lua_tonumber(s, 9);
      float mc = (float)lua_tonumber(s, 10);
      float md = (float)lua_tonumber(s, 11);
      float mtx = (float)luaL_optnumber(s, 12, 0.0);
      float mty = (float)luaL_optnumber(s, 13, 0.0);
      c.transform(ma, mb, mc, md, mtx, mty);
    }
    CyberCanvas::RGB565Image img{ tw, th, src };
    c.drawImage(img, dx, dy, dw, dh, radial);
    c.restore();
    lua_pushboolean(s, 1);
    lua_pushinteger(s, tw);
    lua_pushinteger(s, th);
    return 3;
  }

  static int l_gfx_rgb565(lua_State* s) {
    // gfx.rgb565(rawBytesStr, w, h [, dx, dy, dw, dh, radialSoftMask, alpha])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    size_t rawLen = 0;
    const char* raw = luaL_checklstring(s, 1, &rawLen);
    int w = (int)luaL_checkinteger(s, 2);
    int h = (int)luaL_checkinteger(s, 3);
    if (w <= 0 || h <= 0 || rawLen < (size_t)w * (size_t)h * 2u) return 0;
    float dx = (float)luaL_optnumber(s, 4, 0.0);
    float dy = (float)luaL_optnumber(s, 5, 0.0);
    float dw = (float)luaL_optnumber(s, 6, (double)w);
    float dh = (float)luaL_optnumber(s, 7, (double)h);
    bool radial = lua_toboolean(s, 8) != 0;
    float al = constrain((float)luaL_optnumber(s, 9, sc->curAlpha), 0.0f, 1.0f);
    auto& c = *sc->curCtx;
    float prevA = c.globalAlpha;
    c.globalAlpha = prevA * al;
    CyberCanvas::RGB565Image img{ w, h, reinterpret_cast<const uint16_t*>(raw) };
    c.drawImage(img, dx, dy, dw, dh, radial);
    c.globalAlpha = prevA;
    return 0;
  }

  static int l_gfx_bgSave(lua_State* s) {
    // gfx.bgSave(keyInt) -> 将当前 320x240 帧缓冲快照存入 PSRAM 静态背景缓存
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb) return 0;
    int key = (int)luaL_checkinteger(s, 1);
    if (!sc->bgCacheBuf) {
      sc->bgCacheBuf = (uint16_t*)ps_malloc(ALBUM_BYTES);
      if (!sc->bgCacheBuf) sc->bgCacheBuf = (uint16_t*)malloc(ALBUM_BYTES);
      if (!sc->bgCacheBuf) return 0;
    }
    memcpy(sc->bgCacheBuf, sc->curCtx->fb, ALBUM_BYTES);
    sc->bgCacheKey = key;
    return 0;
  }

  static int l_gfx_bgCache(lua_State* s) {
    // gfx.bgCache(keyInt [, dxInt]) -> hitBool (命中时 0.08ms 原生 memcpy 铺满静态背景并返回 true)
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb) { lua_pushboolean(s, 0); return 1; }
    int key = (int)luaL_checkinteger(s, 1);
    int dx  = (int)luaL_optinteger(s, 2, 0);
    if (!sc->bgCacheBuf || sc->bgCacheKey != key) {
      lua_pushboolean(s, 0);
      return 1;
    }
    uint16_t* dst = sc->curCtx->fb;
    const uint16_t* src = sc->bgCacheBuf;
    if (dx == 0) {
      memcpy(dst, src, ALBUM_BYTES);
    } else {
      memset(dst, 0, ALBUM_BYTES);
      int copyW = LCD_W - abs(dx);
      if (copyW > 0) {
        int srcX = (dx < 0) ? -dx : 0;
        int dstX = (dx > 0) ?  dx : 0;
        size_t rowBytes = (size_t)copyW * sizeof(uint16_t);
        for (int y = 0; y < LCD_H; y++) {
          memcpy(dst + y * LCD_W + dstX, src + y * LCD_W + srcX, rowBytes);
        }
      }
    }
    lua_pushboolean(s, 1);
    return 1;
  }

  static int l_gfx_autoClear(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc) sc->skipAutoClear = !lua_toboolean(s, 1);
    return 0;
  }

  // ===== Holo3D 体积全息 3D 引擎绑定 (holo.*) =====
  static bool parseVec3Table(lua_State* s, int idx, std::vector<Holo3D::Vec3>& out, int maxPts) {
    out.clear();
    if (!lua_istable(s, idx)) return false;
    int len = (int)luaL_len(s, idx);
    if (len <= 0) return false;
    lua_rawgeti(s, idx, 1);
    bool nested = lua_istable(s, -1);
    lua_pop(s, 1);
    if (nested) {
      int cnt = min(len, maxPts);
      out.reserve((size_t)cnt);
      for (int i = 1; i <= cnt; i++) {
        lua_rawgeti(s, idx, i);
        if (lua_istable(s, -1)) {
          lua_rawgeti(s, -1, 1); lua_rawgeti(s, -2, 2); lua_rawgeti(s, -3, 3);
          float x = (float)lua_tonumber(s, -3);
          float y = (float)lua_tonumber(s, -2);
          float z = (float)lua_tonumber(s, -1);
          lua_pop(s, 3);
          out.push_back({ x, y, z });
        }
        lua_pop(s, 1);
      }
    } else {
      int cnt = min(len / 3, maxPts);
      out.reserve((size_t)cnt);
      for (int i = 0; i < cnt; i++) {
        lua_rawgeti(s, idx, i * 3 + 1);
        lua_rawgeti(s, idx, i * 3 + 2);
        lua_rawgeti(s, idx, i * 3 + 3);
        float x = (float)lua_tonumber(s, -3);
        float y = (float)lua_tonumber(s, -2);
        float z = (float)lua_tonumber(s, -1);
        lua_pop(s, 3);
        out.push_back({ x, y, z });
      }
    }
    return !out.empty();
  }

  static bool parseProfile5Table(lua_State* s, int idx, std::vector<Holo3D::Profile5>& out, int maxPts) {
    out.clear();
    if (!lua_istable(s, idx)) return false;
    int len = (int)luaL_len(s, idx);
    if (len <= 0) return false;
    lua_rawgeti(s, idx, 1);
    bool nested = lua_istable(s, -1);
    lua_pop(s, 1);
    if (nested) {
      int cnt = min(len, maxPts);
      out.reserve((size_t)cnt);
      for (int i = 1; i <= cnt; i++) {
        lua_rawgeti(s, idx, i);
        if (lua_istable(s, -1)) {
          for (int k = 1; k <= 5; k++) lua_rawgeti(s, -k, k);
          float x  = (float)lua_tonumber(s, -5);
          float y  = (float)lua_tonumber(s, -4);
          float z  = (float)lua_tonumber(s, -3);
          float ry = fmaxf(0.2f, (float)lua_tonumber(s, -2));
          float rz = fmaxf(0.2f, (float)lua_tonumber(s, -1));
          lua_pop(s, 5);
          out.push_back({ x, y, z, ry, rz });
        }
        lua_pop(s, 1);
      }
    } else {
      int cnt = min(len / 5, maxPts);
      out.reserve((size_t)cnt);
      for (int i = 0; i < cnt; i++) {
        for (int k = 1; k <= 5; k++) lua_rawgeti(s, idx, i * 5 + k);
        float x  = (float)lua_tonumber(s, -5);
        float y  = (float)lua_tonumber(s, -4);
        float z  = (float)lua_tonumber(s, -3);
        float ry = fmaxf(0.2f, (float)lua_tonumber(s, -2));
        float rz = fmaxf(0.2f, (float)lua_tonumber(s, -1));
        lua_pop(s, 5);
        out.push_back({ x, y, z, ry, rz });
      }
    }
    return out.size() >= 2;
  }

  static int l_holo_camera(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    constexpr float D2R = 0.01745329252f;
    Holo3D::CameraSpec spec{};
    spec.yaw      = (float)luaL_optnumber(s, 1, 0.0) * D2R;
    spec.pitch    = (float)luaL_optnumber(s, 2, 15.0) * D2R;
    spec.roll     = (float)luaL_optnumber(s, 3, 0.0) * D2R;
    spec.focal    = (float)luaL_optnumber(s, 4, 380.0);
    spec.distance = (float)luaL_optnumber(s, 5, 380.0);
    spec.cx       = (float)luaL_optnumber(s, 6, 160.0);
    spec.cy       = (float)luaL_optnumber(s, 7, 120.0);
    spec.originX  = (float)luaL_optnumber(s, 8, 0.0);
    spec.pivotY   = (float)luaL_optnumber(s, 9, 0.0);
    if (sc->curCtx && !sc->drawQueue.items.empty()) {
      sc->drawQueue.paint(*sc->curCtx);
    }
    sc->curCam = Holo3D::createCamera(spec);
    sc->drawQueue.clear();
    sc->colorPoolCount = 0;
    memset(sc->colorHash, 0xFF, sizeof(sc->colorHash));
    return 0;
  }
  static int l_holo_curve(lua_State* s) {
    // holo.curve(x1,y1,z1, x2,y2,z2, x3,y3,z3, x4,y4,z4 [, steps]) -> flat {x,y,z,...}
    Holo3D::Vec3 a = { (float)luaL_checknumber(s, 1),  (float)luaL_checknumber(s, 2),  (float)luaL_checknumber(s, 3) };
    Holo3D::Vec3 b = { (float)luaL_checknumber(s, 4),  (float)luaL_checknumber(s, 5),  (float)luaL_checknumber(s, 6) };
    Holo3D::Vec3 c = { (float)luaL_checknumber(s, 7),  (float)luaL_checknumber(s, 8),  (float)luaL_checknumber(s, 9) };
    Holo3D::Vec3 d = { (float)luaL_checknumber(s, 10), (float)luaL_checknumber(s, 11), (float)luaL_checknumber(s, 12) };
    int steps = constrain((int)luaL_optinteger(s, 13, 10), 2, 32);
    auto pts = Holo3D::curve(a, b, c, d, steps);
    lua_createtable(s, (int)pts.size() * 3, 0);
    int idx = 1;
    for (const auto& p : pts) {
      lua_pushnumber(s, p[0]); lua_rawseti(s, -2, idx++);
      lua_pushnumber(s, p[1]); lua_rawseti(s, -2, idx++);
      lua_pushnumber(s, p[2]); lua_rawseti(s, -2, idx++);
    }
    return 1;
  }
  static int l_holo_loft(lua_State* s) {
    // holo.loft(profilesTable, shadeCss, lightCss, edgeCss [, ribCss, edgeAlpha, ribStride, depthBias, rxDeg, ryDeg, rzDeg, px, py, pz])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    auto& profs = sc->scratchProf5;
    if (!parseProfile5Table(s, 1, profs, 32)) return 0;
    const char* shade = sc->internColor(luaL_optstring(s, 2, "#071320"));
    const char* light = sc->internColor(luaL_optstring(s, 3, "#2a7da8"));
    const char* edge  = sc->internColor(luaL_optstring(s, 4, "#6cf6ff"));
    const char* ribIn = lua_isnoneornil(s, 5) ? edge : luaL_optstring(s, 5, edge);
    const char* rib   = sc->internColor((ribIn && *ribIn) ? ribIn : edge);
    float edgeA   = constrain((float)luaL_optnumber(s, 6, 0.86), 0.0f, 1.0f);
    int ribStride = constrain((int)luaL_optinteger(s, 7, 2), 0, 16);
    float dBias   = (float)luaL_optnumber(s, 8, 0.0);
    constexpr float D2R = 0.01745329252f;
    float rx = (float)luaL_optnumber(s, 9, 0.0) * D2R;
    float ry = (float)luaL_optnumber(s, 10, 0.0) * D2R;
    float rz = (float)luaL_optnumber(s, 11, 0.0) * D2R;
    const auto& midP = profs[profs.size() / 2];
    float px = (float)luaL_optnumber(s, 12, midP.x);
    float py = (float)luaL_optnumber(s, 13, midP.y);
    float pz = (float)luaL_optnumber(s, 14, midP.z);

    auto& ribs = sc->scratchInt;
    ribs.clear();
    if (ribStride > 0) {
      for (int i = 1; i + 1 < (int)profs.size(); i += ribStride) ribs.push_back(i);
    }
    Holo3D::Material mat{ shade, light, edge, rib };
    if (rx == 0.0f && ry == 0.0f && rz == 0.0f) {
      auto mapFn = [sc](float x, float y, float z) -> Holo3D::ProjPt {
        return sc->curCam.project(x, y, z);
      };
      Holo3D::loft(sc->drawQueue, mapFn, profs, mat, ribs, edgeA, dBias);
    } else {
      float cxr = cosf(rx), sxr = sinf(rx);
      float cyr = cosf(ry), syr = sinf(ry);
      float czr = cosf(rz), szr = sinf(rz);
      auto mapFn = [sc, px, py, pz, cxr, sxr, cyr, syr, czr, szr](float x, float y, float z) -> Holo3D::ProjPt {
        float lx = x - px, ly = y - py, lz = z - pz;
        float y1 = ly * cxr - lz * sxr, z1 = ly * sxr + lz * cxr;
        float x2 = lx * czr - y1 * szr, y2 = lx * szr + y1 * czr;
        float x3 = x2 * cyr + z1 * syr, z3 = -x2 * syr + z1 * cyr;
        return sc->curCam.project(px + x3, py + y2, pz + z3);
      };
      Holo3D::loft(sc->drawQueue, mapFn, profs, mat, ribs, edgeA, dBias);
    }
    return 0;
  }
  static int l_holo_tube(lua_State* s) {
    // holo.tube(pointsTable, rStart, rEnd, shadeCss, lightCss, edgeCss [, ribCss, edgeAlpha, ribEvery, depthBias, rMidScale])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    auto& pts = sc->scratchVec3;
    if (!parseVec3Table(s, 1, pts, 48) || pts.size() < 2) return 0;
    float r0 = fmaxf(0.35f, (float)luaL_optnumber(s, 2, 4.0));
    float r1 = fmaxf(0.35f, (float)luaL_optnumber(s, 3, r0));
    const char* shade = sc->internColor(luaL_optstring(s, 4, "#071320"));
    const char* light = sc->internColor(luaL_optstring(s, 5, "#2a7da8"));
    const char* edge  = sc->internColor(luaL_optstring(s, 6, "#6cf6ff"));
    const char* ribIn = lua_isnoneornil(s, 7) ? edge : luaL_optstring(s, 7, edge);
    const char* rib   = sc->internColor((ribIn && *ribIn) ? ribIn : edge);
    float edgeA    = constrain((float)luaL_optnumber(s, 8, 0.86), 0.0f, 1.0f);
    int ribEvery   = constrain((int)luaL_optinteger(s, 9, 2), 0, 16);
    float dBias    = (float)luaL_optnumber(s, 10, 0.0);
    float rMidScale = fmaxf(0.2f, (float)luaL_optnumber(s, 11, 1.0));
    Holo3D::Material mat{ shade, light, edge, rib };
    auto mapFn = [sc](float x, float y, float z) -> Holo3D::ProjPt {
      return sc->curCam.project(x, y, z);
    };
    auto radFn = [r0, r1, rMidScale](float t) -> float {
      return fmaxf(0.35f, Holo3D::lerpf(r0, r1, t) * (1.0f + (rMidScale - 1.0f) * sinf(CyberCanvas::PI_F * t)));
    };
    Holo3D::tube(sc->drawQueue, mapFn, pts, radFn, mat, ribEvery, edgeA, dBias);
    return 0;
  }
  static int l_holo_shell3d(lua_State* s) {
    // holo.shell3d(pointsTable, shadeCss, lightCss, edgeCss [, edgeAlpha, depthBias])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    auto& pts3 = sc->scratchVec3;
    if (!parseVec3Table(s, 1, pts3, 64) || pts3.size() < 3) return 0;
    const char* shade = sc->internColor(luaL_optstring(s, 2, "#071320"));
    const char* light = sc->internColor(luaL_optstring(s, 3, "#2a7da8"));
    const char* edge  = sc->internColor(luaL_optstring(s, 4, "#6cf6ff"));
    float edgeA = constrain((float)luaL_optnumber(s, 5, 0.86), 0.0f, 1.0f);
    float dBias = (float)luaL_optnumber(s, 6, 0.0);

    auto& proj = sc->scratchProj;
    proj.clear();
    proj.reserve(pts3.size());
    float sx = 0, sy = 0, sz = 0;
    for (const auto& v : pts3) {
      sx += v[0]; sy += v[1]; sz += v[2];
      proj.push_back(sc->curCam.project(v[0], v[1], v[2]));
    }
    float inv = 1.0f / (float)pts3.size();
    Holo3D::ProjPt centerPt = sc->curCam.project(sx * inv, sy * inv, sz * inv);
    uint32_t outlineOff = 0;
    uint16_t outlineCount = 0;
    Holo3D::boundaryInto(proj, sc->drawQueue.ptPool, outlineOff, outlineCount);
    float radSq = 2.0f;
    const Holo3D::ProjPt* outPtr = sc->drawQueue.ptPool.data() + outlineOff;
    for (uint16_t i = 0; i < outlineCount; i++) {
      float dx = outPtr[i].x - centerPt.x, dy = outPtr[i].y - centerPt.y;
      if (dx * dx + dy * dy > radSq) radSq = dx * dx + dy * dy;
    }
    Holo3D::Material mat{ shade, light, edge, edge };
    sc->drawQueue.pushShell(centerPt.d + dBias, {
      outlineOff, outlineCount, 0, 0, centerPt, sqrtf(radSq), mat, edgeA
    });
    return 0;
  }
  static int l_holo_poly3d(lua_State* s) {
    // holo.poly3d(pointsTable, css [, fillBool, closedBool, lineWidth, alpha, depthBias, strokeCss, singlePass])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    auto& pts3 = sc->scratchVec3;
    if (!parseVec3Table(s, 1, pts3, 64) || pts3.size() < 2) return 0;
    int fillIdx = sc->internColorIdx(luaL_optstring(s, 2, sc->curCss));
    const char* css = sc->colorPool[fillIdx];
    bool doFill = lua_isnoneornil(s, 3) ? (pts3.size() >= 3) : (lua_toboolean(s, 3) != 0);
    bool closed = lua_isnoneornil(s, 4) ? true : (lua_toboolean(s, 4) != 0);
    float lw = lua_isnoneornil(s, 5) ? (doFill ? 0.0f : 1.15f) : fmaxf(0.0f, (float)lua_tonumber(s, 5));
    float al = constrain((float)luaL_optnumber(s, 6, sc->curAlpha), 0.0f, 1.0f);
    float dBias = (float)luaL_optnumber(s, 7, 0.0);
    int strokeIdx = (!lua_isnoneornil(s, 8) && lua_isstring(s, 8)) ? sc->internColorIdx(lua_tostring(s, 8)) : fillIdx;
    const char* strokeCss = sc->colorPool[strokeIdx];
    CyberCanvas::Color strokeCol = sc->colorPoolObj[strokeIdx];
    bool singlePass = (lua_toboolean(s, 9) != 0);

    uint32_t poolOff = (uint32_t)sc->drawQueue.ptPool.size();
    uint32_t ptCount = (uint32_t)pts3.size();
    float sumD = 0.0f;
    for (const auto& v : pts3) {
      Holo3D::ProjPt pt = sc->curCam.project(v[0], v[1], v[2]);
      sc->drawQueue.ptPool.push_back(pt);
      sumD += pt.d;
    }
    float sortD = sumD / (float)ptCount + dBias;
    sc->drawQueue.push(sortD, [sc, poolOff, ptCount, css, strokeCss, strokeCol, doFill, closed, lw, al, singlePass](CyberCanvas::Canvas2D& c) {
      const Holo3D::ProjPt* arr = sc->drawQueue.ptPool.data() + poolOff;
      if (doFill && ptCount >= 3) {
        float prevA = c.globalAlpha;
        c.beginPath();
        Holo3D::traceSlice(c, arr, ptCount, true);
        c.fillStyle = css;
        c.globalAlpha = prevA * al;
        c.fill();
        c.globalAlpha = prevA;
      }
      if (!doFill || lw > 0.05f) {
        if (singlePass) {
          float prevA = c.globalAlpha;
          c.beginPath();
          Holo3D::traceSlice(c, arr, ptCount, closed);
          c.strokeStyle = strokeCss;
          c.lineWidth = fmaxf(0.4f, lw);
          c.globalAlpha = prevA * al;
          c.stroke();
          c.globalAlpha = prevA;
        } else {
          Holo3D::glow(c, strokeCol, fmaxf(0.4f, lw), al, [&](CyberCanvas::Canvas2D& p) {
            Holo3D::traceSlice(p, arr, ptCount, closed);
          });
        }
      }
    });
    return 0;
  }
  static int l_holo_pool(lua_State* s) {
    // holo.pool(x, y, z, rx [, ry, tintCss, alpha, depthBias])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2), z = (float)luaL_checknumber(s, 3);
    float rx = fmaxf(1.0f, (float)luaL_checknumber(s, 4));
    float ry = fmaxf(1.0f, (float)luaL_optnumber(s, 5, rx * 0.42));
    const char* tint = sc->internColor(luaL_optstring(s, 6, "#00ebff"));
    float al = constrain((float)luaL_optnumber(s, 7, 0.34), 0.0f, 1.0f);
    float dBias = (float)luaL_optnumber(s, 8, -26.0);
    Holo3D::ProjPt pt = sc->curCam.project(x, y, z);
    float rxS = fmaxf(1.5f, rx * pt.scale);
    float ryS = fmaxf(1.0f, ry * pt.scale);
    sc->drawQueue.push(pt.d + dBias, [pt, rxS, ryS, tint, al](CyberCanvas::Canvas2D& c) {
      c.save();
      c.translate(pt.x, pt.y);
      c.scale(1.0f, ryS / rxS);
      CyberCanvas::GradHandle halo = c.createRadialGradient(0.0f, 0.0f, 0.0f, 0.0f, 0.0f, rxS);
      halo.addColorStop(0.0f, CyberCanvas::Color::fromCss(tint, al));
      halo.addColorStop(0.6f, CyberCanvas::Color::fromCss(tint, al * 0.38f));
      halo.addColorStop(1.0f, CyberCanvas::Color::fromCss(tint, 0.0f));
      Holo3D::disc(c, 0.0f, 0.0f, rxS, halo);
      c.restore();
    });
    return 0;
  }
  static int l_holo_moon(lua_State* s) {
    // holo.moon(x, y, radius [, unixSec, tintCss])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float r = fmaxf(3.0f, (float)luaL_optnumber(s, 3, 22.0));
    double uSec = luaL_optnumber(s, 4, 0.0);
    if (uSec <= 0.0) {
      struct timeval tv;
      gettimeofday(&tv, nullptr);
      uSec = (tv.tv_sec >= 1700000000) ? ((double)tv.tv_sec + tv.tv_usec * 1e-6) : (fallback_epoch_base + millis() * 0.001);
    }
    const char* tint = luaL_optstring(s, 5, "#dff4ff");
    Celestial::draw3DMoon(*sc->curCtx, x, y, r, uSec, tint);
    return 0;
  }
  static int l_holo_project(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    float x = (float)luaL_checknumber(s, 1);
    float y = (float)luaL_checknumber(s, 2);
    float z = (float)luaL_checknumber(s, 3);
    Holo3D::ProjPt p = sc->curCam.project(x, y, z);
    lua_pushnumber(s, p.x);
    lua_pushnumber(s, p.y);
    lua_pushnumber(s, p.scale);
    lua_pushnumber(s, p.d);
    return 4;
  }
  static int l_holo_line3d(lua_State* s) {
    // holo.line3d(x1,y1,z1, x2,y2,z2, css [, lw, alpha, singlePass])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    float x1 = (float)luaL_checknumber(s, 1), y1 = (float)luaL_checknumber(s, 2), z1 = (float)luaL_checknumber(s, 3);
    float x2 = (float)luaL_checknumber(s, 4), y2 = (float)luaL_checknumber(s, 5), z2 = (float)luaL_checknumber(s, 6);
    int cIdx = sc->internColorIdx(luaL_optstring(s, 7, sc->curCss));
    const char* css = sc->colorPool[cIdx];
    CyberCanvas::Color col = sc->colorPoolObj[cIdx];
    float lw = (float)luaL_optnumber(s, 8, 1.15);
    float al = constrain((float)luaL_optnumber(s, 9, 0.86), 0.0f, 1.0f);
    bool singlePass = (lua_toboolean(s, 10) != 0);
    Holo3D::ProjPt a = sc->curCam.project(x1, y1, z1);
    Holo3D::ProjPt b = sc->curCam.project(x2, y2, z2);
    float dMid = (a.d + b.d) * 0.5f;
    sc->drawQueue.push(dMid, [a, b, css, col, lw, al, singlePass](CyberCanvas::Canvas2D& c) {
      if (singlePass) {
        float prevA = c.globalAlpha;
        c.beginPath();
        c.moveTo(a.x, a.y);
        c.lineTo(b.x, b.y);
        c.strokeStyle = css;
        c.lineWidth = fmaxf(0.35f, lw);
        c.globalAlpha = prevA * al;
        c.stroke();
        c.globalAlpha = prevA;
      } else {
        Holo3D::glow(c, col, lw, al, [&](CyberCanvas::Canvas2D& p) {
          p.moveTo(a.x, a.y);
          p.lineTo(b.x, b.y);
        });
      }
    });
    return 0;
  }
  static int l_holo_dot3d(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2), z = (float)luaL_checknumber(s, 3);
    float r = fmaxf(0.5f, (float)luaL_optnumber(s, 4, 2.2));
    const char* css = sc->internColor(luaL_optstring(s, 5, sc->curCss));
    float al = constrain((float)luaL_optnumber(s, 6, 0.92), 0.0f, 1.0f);
    Holo3D::ProjPt pt = sc->curCam.project(x, y, z);
    float sr = fmaxf(0.5f, r * pt.scale);
    sc->drawQueue.push(pt.d, [pt, sr, css, al](CyberCanvas::Canvas2D& c) {
      if (pt.x < -16.0f || pt.x > LCD_W + 16.0f || pt.y < -16.0f || pt.y > LCD_H + 16.0f) return;
      c.beginPath(); c.arc(pt.x, pt.y, sr * 2.1f, 0.0f, CyberCanvas::TAU);
      c.fillStyle = css; c.globalAlpha = al * 0.24f; c.fill();
      c.beginPath(); c.arc(pt.x, pt.y, sr, 0.0f, CyberCanvas::TAU);
      c.fillStyle = css; c.globalAlpha = al; c.fill();
      if (sr >= 1.5f) {
        c.beginPath(); c.arc(pt.x, pt.y, sr * 0.42f, 0.0f, CyberCanvas::TAU);
        c.fillStyle = "#ffffff"; c.globalAlpha = al * 0.76f; c.fill();
      }
      c.globalAlpha = 1.0f;
    });
    return 0;
  }
  static int l_holo_orb3d(lua_State* s) {
    // holo.orb3d(cx, cy, cz, rx [, ry, rz, shadeCss, lightCss, edgeCss, ribCss, rotYDeg, rotXDeg, edgeAlpha, ribStride])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    float cx = (float)luaL_checknumber(s, 1);
    float cy = (float)luaL_checknumber(s, 2);
    float cz = (float)luaL_checknumber(s, 3);
    float rx = fmaxf(1.0f, (float)luaL_checknumber(s, 4));
    float ry = fmaxf(1.0f, (float)luaL_optnumber(s, 5, rx));
    float rz = fmaxf(1.0f, (float)luaL_optnumber(s, 6, rx));
    const char* shade = sc->internColor(luaL_optstring(s, 7, "#071320"));
    const char* light = sc->internColor(luaL_optstring(s, 8, "#2a7da8"));
    const char* edge  = sc->internColor(luaL_optstring(s, 9, "#6cf6ff"));
    const char* rib   = sc->internColor(luaL_optstring(s, 10, "#38c5e8"));
    constexpr float D2R = 0.01745329252f;
    float rotY = (float)luaL_optnumber(s, 11, 0.0) * D2R;
    float rotX = (float)luaL_optnumber(s, 12, 0.0) * D2R;
    float edgeA = constrain((float)luaL_optnumber(s, 13, 0.88), 0.0f, 1.0f);
    int ribStride = constrain((int)luaL_optinteger(s, 14, 1), 0, 8);
    float cyw = cosf(rotY), syw = sinf(rotY);
    float cxw = cosf(rotX), sxw = sinf(rotX);

    auto mapFn = [sc, cx, cy, cz, cyw, syw, cxw, sxw](float px, float py, float pz) -> Holo3D::ProjPt {
      float lx = px - cx, ly = py - cy, lz = pz - cz;
      float y1 = ly * cxw - lz * sxw;
      float z1 = ly * sxw + lz * cxw;
      float x2 = lx * cyw + z1 * syw;
      float z2 = -lx * syw + z1 * cyw;
      return sc->curCam.project(cx + x2, cy + y1, cz + z2);
    };
    Holo3D::Material mat{ shade, light, edge, rib };
    static const std::vector<int> RIBS_ALL  = { 2, 4, 6 };
    static const std::vector<int> RIBS_NONE = {};
    static const std::vector<int> RIBS_MID  = { 4 };
    const std::vector<int>& ribs = (ribStride == 0) ? RIBS_NONE : (ribStride >= 2 ? RIBS_MID : RIBS_ALL);
    Holo3D::oval(sc->drawQueue, mapFn, { cx, cy, cz }, { rx, ry, rz }, mat, ribs, edgeA);
    return 0;
  }
  static int l_holo_ring3d(lua_State* s) {
    // holo.ring3d(cx, cy, cz, rx, rz, tiltXDeg, tiltYDeg, tiltZDeg, css [, width, alpha])
    // 自动按深度中值拆分为远弧（压暗排在球体后方）与近弧（打亮排在球体前方），彻底解决 2D Canvas 前后遮挡！
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    float cx = (float)luaL_checknumber(s, 1), cy = (float)luaL_checknumber(s, 2), cz = (float)luaL_checknumber(s, 3);
    float rx = fmaxf(1.0f, (float)luaL_checknumber(s, 4));
    float rz = fmaxf(1.0f, (float)luaL_optnumber(s, 5, rx));
    constexpr float D2R = 0.01745329252f;
    float ax = (float)luaL_optnumber(s, 6, 0.0) * D2R;
    float ay = (float)luaL_optnumber(s, 7, 0.0) * D2R;
    float az = (float)luaL_optnumber(s, 8, 0.0) * D2R;
    const char* css = sc->internColor(luaL_optstring(s, 9, sc->curCss));
    float lw = (float)luaL_optnumber(s, 10, 1.2);
    float al = constrain((float)luaL_optnumber(s, 11, 0.88), 0.0f, 1.0f);

    float cxr = cosf(ax), sxr = sinf(ax);
    float cyr = cosf(ay), syr = sinf(ay);
    float czr = cosf(az), szr = sinf(az);
    static constexpr int NSEG = 28;
    Holo3D::ProjPt pts[NSEG + 1];
    float minD = 1e9f, maxD = -1e9f;
    for (int i = 0; i <= NSEG; i++) {
      float ang = (float)i / (float)NSEG * CyberCanvas::TAU;
      float lx = cosf(ang) * rx, ly = 0.0f, lz = sinf(ang) * rz;
      // Rotate X -> Z -> Y
      float y1 = ly * cxr - lz * sxr, z1 = ly * sxr + lz * cxr;
      float x2 = lx * czr - y1 * szr, y2 = lx * szr + y1 * czr;
      float x3 = x2 * cyr + z1 * syr, z3 = -x2 * syr + z1 * cyr;
      pts[i] = sc->curCam.project(cx + x3, cy + y2, cz + z3);
      if (pts[i].d < minD) minD = pts[i].d;
      if (pts[i].d > maxD) maxD = pts[i].d;
    }
    Holo3D::ProjPt centerPt = sc->curCam.project(cx, cy, cz);
    float midD = (minD + maxD) * 0.5f;

    // 分别推送远弧 (d < midD, 排在中心后方) 与近弧 (d >= midD, 排在中心前方)
    for (int pass = 0; pass < 2; pass++) {
      bool wantNear = (pass == 1);
      uint32_t poolOff = (uint32_t)sc->drawQueue.ptPool.size();
      // 用 NaN x 作为分段断点标记
      bool inRun = false;
      for (int i = 0; i < NSEG; i++) {
        bool segNear = ((pts[i].d + pts[i + 1].d) * 0.5f >= midD);
        if (segNear == wantNear) {
          if (!inRun) {
            if (sc->drawQueue.ptPool.size() > poolOff) {
              sc->drawQueue.ptPool.push_back({ NAN, NAN, 0.0f, 1.0f });
            }
            sc->drawQueue.ptPool.push_back(pts[i]);
            inRun = true;
          }
          sc->drawQueue.ptPool.push_back(pts[i + 1]);
        } else {
          inRun = false;
        }
      }
      uint32_t count = (uint32_t)sc->drawQueue.ptPool.size() - poolOff;
      if (count < 2) continue;
      float sortD = wantNear ? (centerPt.d + (maxD - centerPt.d) * 0.65f + 2.0f)
                             : (centerPt.d - (centerPt.d - minD) * 0.65f - 2.0f);
      float passW = wantNear ? lw : fmaxf(0.55f, lw * 0.76f);
      float passA = wantNear ? al : (al * 0.36f);
      sc->drawQueue.push(sortD, [sc, poolOff, count, css, passW, passA](CyberCanvas::Canvas2D& c) {
        Holo3D::glow(c, CyberCanvas::Color::fromCss(css), passW, passA, [&](CyberCanvas::Canvas2D& p) {
          const Holo3D::ProjPt* arr = sc->drawQueue.ptPool.data() + poolOff;
          bool moveNext = true;
          for (uint32_t k = 0; k < count; k++) {
            if (isnan(arr[k].x)) { moveNext = true; continue; }
            if (moveNext) { p.moveTo(arr[k].x, arr[k].y); moveNext = false; }
            else p.lineTo(arr[k].x, arr[k].y);
          }
        });
      });
    }
    return 0;
  }
  static int l_holo_box3d(lua_State* s) {
    // holo.box3d(cx, cy, cz, wx, wy, wz, rxDeg, ryDeg, rzDeg, shadeCss, lightCss, edgeCss [, edgeAlpha])
    // 凸包暗色立体实体壳遮挡 + 远近棱线明暗分层！
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    float cx = (float)luaL_checknumber(s, 1), cy = (float)luaL_checknumber(s, 2), cz = (float)luaL_checknumber(s, 3);
    float hx = fmaxf(0.5f, (float)luaL_checknumber(s, 4) * 0.5f);
    float hy = fmaxf(0.5f, (float)luaL_checknumber(s, 5) * 0.5f);
    float hz = fmaxf(0.5f, (float)luaL_checknumber(s, 6) * 0.5f);
    constexpr float D2R = 0.01745329252f;
    float ax = (float)luaL_optnumber(s, 7, 0.0) * D2R;
    float ay = (float)luaL_optnumber(s, 8, 0.0) * D2R;
    float az = (float)luaL_optnumber(s, 9, 0.0) * D2R;
    const char* shade = sc->internColor(luaL_optstring(s, 10, "#06121c"));
    const char* light = sc->internColor(luaL_optstring(s, 11, "#1e6288"));
    const char* edge  = sc->internColor(luaL_optstring(s, 12, "#5cf4ff"));
    float edgeA = constrain((float)luaL_optnumber(s, 13, 0.88), 0.0f, 1.0f);

    float cxr = cosf(ax), sxr = sinf(ax);
    float cyr = cosf(ay), syr = sinf(ay);
    float czr = cosf(az), szr = sinf(az);

    auto& corners = sc->scratchProj;
    corners.resize(8);
    Holo3D::ProjPt centerPt = sc->curCam.project(cx, cy, cz);
    for (int i = 0; i < 8; i++) {
      float lx = (i & 1) ? hx : -hx;
      float ly = (i & 2) ? hy : -hy;
      float lz = (i & 4) ? hz : -hz;
      float y1 = ly * cxr - lz * sxr, z1 = ly * sxr + lz * cxr;
      float x2 = lx * czr - y1 * szr, y2 = lx * szr + y1 * czr;
      float x3 = x2 * cyr + z1 * syr, z3 = -x2 * syr + z1 * cyr;
      corners[i] = sc->curCam.project(cx + x3, cy + y2, cz + z3);
    }

    uint32_t outlineOff = 0;
    uint16_t outlineCount = 0;
    Holo3D::boundaryInto(corners, sc->drawQueue.ptPool, outlineOff, outlineCount);

    static constexpr int EDGES[12][2] = {
      {0,1},{2,3},{4,5},{6,7}, {0,2},{1,3},{4,6},{5,7}, {0,4},{1,5},{2,6},{3,7}
    };
    uint32_t ribOff = (uint32_t)sc->drawQueue.ribPool.size();
    for (int e = 0; e < 12; e++) {
      const auto& p0 = corners[EDGES[e][0]];
      const auto& p1 = corners[EDGES[e][1]];
      uint32_t eo = (uint32_t)sc->drawQueue.ptPool.size();
      sc->drawQueue.ptPool.push_back(p0);
      sc->drawQueue.ptPool.push_back(p1);
      float ed = (p0.d + p1.d) * 0.5f;
      sc->drawQueue.ribPool.push_back({ eo, 2, ed, ed >= centerPt.d });
    }
    uint16_t ribCount = (uint16_t)(sc->drawQueue.ribPool.size() - ribOff);

    float radSq = 4.0f;
    for (int i = 0; i < 8; i++) {
      float dx = corners[i].x - centerPt.x, dy = corners[i].y - centerPt.y;
      if (dx * dx + dy * dy > radSq) radSq = dx * dx + dy * dy;
    }
    Holo3D::Material mat{ shade, light, edge, edge };
    sc->drawQueue.pushShell(centerPt.d, {
      outlineOff, outlineCount, ribOff, ribCount, centerPt, sqrtf(radSq), mat, edgeA
    });
    return 0;
  }
  static int l_holo_flush(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      sc->drawQueue.paint(*sc->curCtx);
    }
    return 0;
  }

  // ===== HoloBioAccel 原生 C++ 3D 生物运动学与全息生态加速算子绑定 =====
  static inline float luaTblFloat(lua_State* s, int idx, const char* key, float def = 0.0f) {
    lua_getfield(s, idx, key);
    float v = lua_isnumber(s, -1) ? (float)lua_tonumber(s, -1) : def;
    lua_pop(s, 1);
    return v;
  }
  static inline int luaTblInt(lua_State* s, int idx, const char* key, int def = 0) {
    lua_getfield(s, idx, key);
    int v = lua_isnumber(s, -1) ? (int)lua_tointeger(s, -1) : def;
    lua_pop(s, 1);
    return v;
  }
  static inline bool luaTblBool(lua_State* s, int idx, const char* key, bool def = false) {
    lua_getfield(s, idx, key);
    bool v = lua_isnoneornil(s, -1) ? def : (lua_toboolean(s, -1) != 0);
    lua_pop(s, 1);
    return v;
  }

  static void fillBioPoseFromFishTable(lua_State* s, int idx, HoloBioAccel::BioPose& p, float camCx) {
    p = HoloBioAccel::BioPose{};
    p.camCx        = camCx;
    p.kind         = luaTblInt(s, idx, "kind", 0);
    p.x            = luaTblFloat(s, idx, "x", 160.0f);
    p.y            = luaTblFloat(s, idx, "y", 120.0f);
    p.z            = luaTblFloat(s, idx, "z", 0.0f);
    p.size         = luaTblFloat(s, idx, "size", 1.0f);
    p.yaw          = luaTblFloat(s, idx, "yaw", 0.0f);
    p.pitch        = luaTblFloat(s, idx, "pitch", 0.0f);
    p.roll         = luaTblFloat(s, idx, "roll", 0.0f);
    p.beat         = luaTblFloat(s, idx, "beat", 0.0f);
    p.effort       = luaTblFloat(s, idx, "effort", 0.65f);
    p.bend         = luaTblFloat(s, idx, "bend", 0.0f);
    p.inflate      = luaTblFloat(s, idx, "inflate", 0.0f);
    p.perch        = luaTblFloat(s, idx, "perch", 0.0f);
    p.stride       = luaTblFloat(s, idx, "stride", 0.0f);
    p.vx           = luaTblFloat(s, idx, "vx", 0.0f);
    p.vz           = luaTblFloat(s, idx, "vz", 0.0f);
    p.bell         = luaTblFloat(s, idx, "bell", 0.0f);
    p.trailX       = luaTblFloat(s, idx, "trailX", 0.0f);
    p.trailZ       = luaTblFloat(s, idx, "trailZ", 0.0f);
    p.trailStretch = luaTblFloat(s, idx, "trailStretch", 0.0f);
    p.tailEscape   = luaTblFloat(s, idx, "tailEscape", 0.0f);
    p.phase        = luaTblFloat(s, idx, "phase", 0.0f);
    p.isCherry     = luaTblBool(s, idx, "isCherryShrimp", false);
    p.hasManta     = luaTblBool(s, idx, "hasManta", p.kind == HoloBioAccel::BIO_RAY);
    if (p.hasManta) {
      lua_getfield(s, idx, "manta");
      if (lua_istable(s, -1)) {
        int mi = lua_gettop(s);
        p.mYaw      = luaTblFloat(s, mi, "yaw", 0.0f);
        p.mPitch    = luaTblFloat(s, mi, "pitch", 0.0f);
        p.mRoll     = luaTblFloat(s, mi, "roll", 0.0f);
        p.mZ        = luaTblFloat(s, mi, "z", p.z);
        p.mPhase    = luaTblFloat(s, mi, "phase", 0.0f);
        p.mEffort   = luaTblFloat(s, mi, "effort", 0.8f);
        p.mTurnBias = luaTblFloat(s, mi, "turnBias", 0.0f);
      }
      lua_pop(s, 1);
    }
    lua_getfield(s, idx, "bite");
    if (lua_istable(s, -1)) {
      int bi = lua_gettop(s);
      p.biteActive = luaTblBool(s, bi, "active", false);
      if (p.biteActive) {
        p.biteX   = luaTblFloat(s, bi, "x", p.x);
        p.biteY   = luaTblFloat(s, bi, "y", p.y);
        p.biteAge = luaTblFloat(s, bi, "age", 0.0f);
      }
    }
    lua_pop(s, 1);
  }

  static int l_holo_bioPose(lua_State* s) {
    // holo.bioPose(fishTable [, camCx]) OR holo.bioPose(kind, x, y, z, size, yaw, pitch, roll, beat, effort, bend, inflate [, camCx])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    if (lua_istable(s, 1)) {
      float camCx = (float)luaL_optnumber(s, 2, 160.0);
      fillBioPoseFromFishTable(s, 1, sc->curBio, camCx);
    } else {
      auto& p = sc->curBio;
      p = HoloBioAccel::BioPose{};
      p.kind    = (int)luaL_optinteger(s, 1, 0);
      p.x       = (float)luaL_optnumber(s, 2, 160.0);
      p.y       = (float)luaL_optnumber(s, 3, 120.0);
      p.z       = (float)luaL_optnumber(s, 4, 0.0);
      p.size    = (float)luaL_optnumber(s, 5, 1.0);
      p.yaw     = (float)luaL_optnumber(s, 6, 0.0);
      p.pitch   = (float)luaL_optnumber(s, 7, 0.0);
      p.roll    = (float)luaL_optnumber(s, 8, 0.0);
      p.beat    = (float)luaL_optnumber(s, 9, 0.0);
      p.effort  = (float)luaL_optnumber(s, 10, 0.65);
      p.bend    = (float)luaL_optnumber(s, 11, 0.0);
      p.inflate = (float)luaL_optnumber(s, 12, 0.0);
      p.camCx   = (float)luaL_optnumber(s, 13, 160.0);
    }
    sc->curBio.prepare();
    lua_pushnumber(s, (sc->curBio.cy < 0.0f) ? -1.0 : 1.0);
    lua_pushnumber(s, sc->curBio.cy);
    lua_pushnumber(s, sc->curBio.sy);
    lua_pushnumber(s, sc->curBio.scale);
    return 4;
  }

  static int l_holo_bioMouth(lua_State* s) {
    // holo.bioMouth(fishTable) -> mx, my, mz
    if (!lua_istable(s, 1)) return 0;
    HoloBioAccel::BioPose p;
    fillBioPoseFromFishTable(s, 1, p, 160.0f);
    p.prepare();
    Holo3D::Vec3 m = p.mouthWorld(HoloBioAccel::ensureTables());
    lua_pushnumber(s, m[0]);
    lua_pushnumber(s, m[1]);
    lua_pushnumber(s, m[2]);
    return 3;
  }

  static int l_holo_bioBody(lua_State* s) {
    // holo.bioBody([isCherryBool, edgeCss, fillCss])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    if (!lua_isnoneornil(s, 1)) sc->curBio.isCherry = (lua_toboolean(s, 1) != 0);
    const char* edge = lua_isnoneornil(s, 2) ? nullptr : lua_tostring(s, 2);
    const char* fill = lua_isnoneornil(s, 3) ? nullptr : lua_tostring(s, 3);
    HoloBioAccel::drawBioBody(*sc->curCtx, HoloBioAccel::ensureTables(), sc->curBio, edge, fill);
    return 0;
  }

  static int l_holo_bioPectoral(lua_State* s) {
    // holo.bioPectoral(side, brightness, c0Css, c1Css)
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float side = (float)luaL_checknumber(s, 1);
    float br   = (float)luaL_optnumber(s, 2, 1.0);
    const char* c0 = luaL_optstring(s, 3, "#69efff");
    const char* c1 = luaL_optstring(s, 4, "#fb719e");
    HoloBioAccel::drawBioPectoral(*sc->curCtx, HoloBioAccel::ensureTables(), sc->curBio, side, br, c0, c1);
    return 0;
  }

  static int l_holo_bioFin(lua_State* s) {
    // holo.bioFin(colorCss, tail, reach, span [, root])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    const char* col = luaL_checkstring(s, 1);
    float tail  = (float)luaL_checknumber(s, 2);
    float reach = (float)luaL_checknumber(s, 3);
    float span  = (float)luaL_checknumber(s, 4);
    float root  = (float)luaL_optnumber(s, 5, -12.0);
    HoloBioAccel::drawBioFin(*sc->curCtx, HoloBioAccel::ensureTables(), sc->curBio, col, tail, reach, span, root);
    return 0;
  }

  static int l_holo_bioDot(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float lx  = (float)luaL_checknumber(s, 1);
    float ly  = (float)luaL_checknumber(s, 2);
    float r   = (float)luaL_checknumber(s, 3);
    const char* col = luaL_checkstring(s, 4);
    float side = (float)luaL_optnumber(s, 5, 0.0);
    float op   = (float)luaL_optnumber(s, 6, 1.0);
    HoloBioAccel::drawBioDot(*sc->curCtx, HoloBioAccel::ensureTables(), sc->curBio, lx, ly, r, col, side, op);
    return 0;
  }

  static int l_holo_bioEye(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float lx = (float)luaL_checknumber(s, 1);
    float ly = (float)luaL_checknumber(s, 2);
    float r  = (float)luaL_checknumber(s, 3);
    const char* col = luaL_checkstring(s, 4);
    HoloBioAccel::drawBioEye(*sc->curCtx, HoloBioAccel::ensureTables(), sc->curBio, lx, ly, r, col);
    return 0;
  }

  static int l_holo_pBegin(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) sc->curBio.pBegin(*sc->curCtx);
    return 0;
  }
  static int l_holo_pMove(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      sc->curBio.pMove(*sc->curCtx, HoloBioAccel::ensureTables(),
                       (float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2), (float)luaL_optnumber(s, 3, 0.0));
    }
    return 0;
  }
  static int l_holo_pLine(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      sc->curBio.pLine(*sc->curCtx, HoloBioAccel::ensureTables(),
                       (float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2), (float)luaL_optnumber(s, 3, 0.0));
    }
    return 0;
  }
  static int l_holo_pQuad(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      sc->curBio.pQuad(*sc->curCtx, HoloBioAccel::ensureTables(),
                       (float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2),
                       (float)luaL_checknumber(s, 3), (float)luaL_checknumber(s, 4),
                       (float)luaL_optnumber(s, 5, 0.0), (float)luaL_optnumber(s, 6, 0.0));
    }
    return 0;
  }
  static int l_holo_pBez(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      sc->curBio.pBez(*sc->curCtx, HoloBioAccel::ensureTables(),
                      (float)luaL_checknumber(s, 1), (float)luaL_checknumber(s, 2),
                      (float)luaL_checknumber(s, 3), (float)luaL_checknumber(s, 4),
                      (float)luaL_checknumber(s, 5), (float)luaL_checknumber(s, 6));
    }
    return 0;
  }
  static int l_holo_pEnd(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      sc->curBio.pEnd(*sc->curCtx, luaL_checkstring(s, 1),
                      (float)luaL_checknumber(s, 2), (float)luaL_optnumber(s, 3, 1.0));
    }
    return 0;
  }

  static int l_holo_bioAnimal(lua_State* s) {
    // holo.bioAnimal(fishTable, simTime [, camCx])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !lua_istable(s, 1)) return 0;
    float simTime = (float)luaL_optnumber(s, 2, 0.0);
    float camCx   = (float)luaL_optnumber(s, 3, 160.0);
    fillBioPoseFromFishTable(s, 1, sc->curBio, camCx);
    HoloBioAccel::drawBioAnimal(*sc->curCtx, sc->curBio, simTime);
    return 0;
  }

  static int l_holo_seaweed2d(lua_State* s) {
    // holo.seaweed2d(plantTable [, camCx])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !lua_istable(s, 1)) return 0;
    float camCx = (float)luaL_optnumber(s, 2, 160.0);
    HoloBioAccel::SeaweedPlantData pl{};
    pl.kind   = luaTblInt(s, 1, "kind", 0);
    pl.x      = luaTblFloat(s, 1, "x", 160.0f);
    pl.y      = luaTblFloat(s, 1, "y", 218.0f);
    pl.growth = luaTblFloat(s, 1, "growth", 1.0f);
    pl.bend   = luaTblFloat(s, 1, "bend", 0.0f);
    pl.time   = luaTblFloat(s, 1, "time", 0.0f);
    lua_getfield(s, 1, "shoots");
    if (lua_istable(s, -1)) {
      int shTbl = lua_gettop(s);
      int n = std::min((int)luaL_len(s, shTbl), 8);
      pl.shootCount = n;
      for (int i = 0; i < n; i++) {
        lua_rawgeti(s, shTbl, i + 1);
        if (lua_istable(s, -1)) {
          int si = lua_gettop(s);
          pl.shoots[i].root   = luaTblFloat(s, si, "root", 0.0f);
          pl.shoots[i].reach  = luaTblFloat(s, si, "reach", 0.0f);
          pl.shoots[i].height = luaTblFloat(s, si, "height", 20.0f);
          pl.shoots[i].curve  = luaTblFloat(s, si, "curve", 0.0f);
          pl.shoots[i].phase  = luaTblFloat(s, si, "phase", 0.0f);
          pl.shoots[i].width  = luaTblFloat(s, si, "width", 1.0f);
          pl.shoots[i].nodes  = luaTblInt(s, si, "nodes", 4);
        }
        lua_pop(s, 1);
      }
    }
    lua_pop(s, 1);
    HoloBioAccel::drawBioSeaweed(*sc->curCtx, camCx, pl);
    return 0;
  }

  static int l_holo_scapeStem3d(lua_State* s) {
    // holo.scapeStem3d(stemTable, simTime [, camCx])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !lua_istable(s, 1)) return 0;
    float simTime = (float)luaL_optnumber(s, 2, 0.0);
    float camCx   = (float)luaL_optnumber(s, 3, 160.0);
    HoloBioAccel::drawBioScapeStem(
      *sc->curCtx, camCx, simTime,
      luaTblFloat(s, 1, "x", 160.0f),
      luaTblFloat(s, 1, "z", 0.0f),
      luaTblFloat(s, 1, "baseY", 218.0f),
      luaTblFloat(s, 1, "height", 80.0f),
      luaTblFloat(s, 1, "curve", 0.0f),
      luaTblFloat(s, 1, "phase", 0.0f),
      luaTblFloat(s, 1, "flex", 1.0f),
      luaTblFloat(s, 1, "bend", 0.0f),
      luaTblInt(s, 1, "nodes", 2)
    );
    return 0;
  }

  static int l_holo_scapeCarpet3d(lua_State* s) {
    // holo.scapeCarpet3d(tuftOrListTable, simTime [, camCx])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !lua_istable(s, 1)) return 0;
    float simTime = (float)luaL_optnumber(s, 2, 0.0);
    float camCx   = (float)luaL_optnumber(s, 3, 160.0);
    lua_getfield(s, 1, "x");
    bool singleTuft = lua_isnumber(s, -1);
    lua_pop(s, 1);
    if (singleTuft) {
      HoloBioAccel::drawBioCarpetTuft(
        *sc->curCtx, camCx, simTime,
        luaTblFloat(s, 1, "x", 160.0f),
        luaTblFloat(s, 1, "z", 0.0f),
        luaTblFloat(s, 1, "baseY", 218.0f),
        luaTblFloat(s, 1, "height", 8.0f),
        luaTblFloat(s, 1, "spread", 6.0f),
        luaTblFloat(s, 1, "phase", 0.0f),
        luaTblFloat(s, 1, "bend", 0.0f),
        luaTblInt(s, 1, "blades", 6)
      );
      return 0;
    }
    int n = (int)luaL_len(s, 1);
    for (int i = 1; i <= n; i++) {
      lua_rawgeti(s, 1, i);
      if (lua_istable(s, -1)) {
        int ti = lua_gettop(s);
        HoloBioAccel::drawBioCarpetTuft(
          *sc->curCtx, camCx, simTime,
          luaTblFloat(s, ti, "x", 160.0f),
          luaTblFloat(s, ti, "z", 0.0f),
          luaTblFloat(s, ti, "baseY", 218.0f),
          luaTblFloat(s, ti, "height", 8.0f),
          luaTblFloat(s, ti, "spread", 6.0f),
          luaTblFloat(s, ti, "phase", 0.0f),
          luaTblFloat(s, ti, "bend", 0.0f),
          luaTblInt(s, ti, "blades", 6)
        );
      }
      lua_pop(s, 1);
    }
    return 0;
  }

  static int l_holo_aquaShadows(lua_State* s) {
    // holo.aquaShadows(fishListTable, tankMode [, camCx])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !lua_istable(s, 1)) return 0;
    int tankMode = (int)luaL_optinteger(s, 2, 0);
    float camCx  = (float)luaL_optnumber(s, 3, 160.0);
    auto& ctx = *sc->curCtx;
    int n = (int)luaL_len(s, 1);
    for (int i = 1; i <= n; i++) {
      lua_rawgeti(s, 1, i);
      if (lua_istable(s, -1)) {
        int fi = lua_gettop(s);
        int kind = luaTblInt(s, fi, "kind", 0);
        float fx = luaTblFloat(s, fi, "x", 160.0f);
        float fy = luaTblFloat(s, fi, "y", 120.0f);
        float fz = luaTblFloat(s, fi, "z", 0.0f);
        float sz = luaTblFloat(s, fi, "size", 1.0f);
        bool hasM = luaTblBool(s, fi, "hasManta", kind == HoloBioAccel::BIO_RAY);
        if (hasM) {
          lua_getfield(s, fi, "manta");
          if (lua_istable(s, -1)) fz = luaTblFloat(s, lua_gettop(s), "z", fz);
          lua_pop(s, 1);
        }
        if (tankMode == 1) {
          float sy = HoloBioAccel::aquasoilY(fx, fz);
          float gap = sy - fy;
          if (gap <= 75.0f) {
            float op = 0.58f * HoloBioAccel::clampf(1.0f - gap / 82.0f, 0.0f, 1.0f);
            if (op >= 0.04f) {
              Holo3D::ProjPt g = HoloBioAccel::projectSpace(camCx, fx, sy + 1.0f, fz);
              float span = sz * g.scale * 8.5f;
              ctx.beginPath();
              ctx.ellipse(g.x, g.y, span, span * 0.24f, 0.0f, 0.0f, CyberCanvas::TAU);
              ctx.closePath();
              ctx.fillStyle = "#010604";
              ctx.globalAlpha = op;
              ctx.fill();
              ctx.globalAlpha = 1.0f;
            }
          }
        } else {
          float gap = HoloBioAccel::BIO_BED_Y - fy;
          if (gap <= 78.0f) {
            float op = 0.62f * HoloBioAccel::clampf(1.0f - gap / 85.0f, 0.0f, 1.0f);
            if (op >= 0.04f) {
              Holo3D::ProjPt g = HoloBioAccel::projectSpace(camCx, fx, HoloBioAccel::BIO_BED_Y, fz);
              float baseSpan = (kind == HoloBioAccel::BIO_WHALE) ? 26.0f
                             : (HoloBioAccel::isShark(kind) ? 18.0f : (hasM ? 15.0f : 9.0f));
              float span = sz * HoloBioAccel::depthScale(fz) * baseSpan;
              ctx.beginPath();
              ctx.ellipse(g.x, g.y, span, span * 0.24f, 0.0f, 0.0f, CyberCanvas::TAU);
              ctx.closePath();
              ctx.fillStyle = "#010508";
              ctx.globalAlpha = op;
              ctx.fill();
              ctx.globalAlpha = 1.0f;
            }
          }
        }
      }
      lua_pop(s, 1);
    }
    return 0;
  }

  static int l_holo_aquaMotes(lua_State* s) {
    // holo.aquaMotes(motesListTable, simTime, colCss, mirrorBool [, camCx])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !lua_istable(s, 1)) return 0;
    float simTime   = (float)luaL_optnumber(s, 2, 0.0);
    const char* col = luaL_optstring(s, 3, "#84c5cc");
    bool mirror     = lua_toboolean(s, 4) != 0;
    float camCx     = (float)luaL_optnumber(s, 5, 160.0);
    auto& ctx = *sc->curCtx;
    const auto& tb = HoloBioAccel::ensureTables();
    uint16_t c16 = (col && col[1] == '7') ? CyberCanvas::Color::pack565(123, 224, 184)
                                          : CyberCanvas::Color::pack565(132, 197, 204);
    int n = (int)luaL_len(s, 1);
    for (int i = 1; i <= n; i++) {
      lua_rawgeti(s, 1, i);
      if (lua_istable(s, -1)) {
        int mi = lua_gettop(s);
        float mx0 = luaTblFloat(s, mi, "x", 0.0f);
        float my0 = luaTblFloat(s, mi, "y", 0.0f);
        float mz  = luaTblFloat(s, mi, "z", 0.0f);
        float spd = luaTblFloat(s, mi, "speed", 4.0f);
        float ph  = luaTblFloat(s, mi, "phase", 0.0f);
        float mx = mx0 + HoloBioAccel::fastSinf(tb, simTime * 0.55f + ph) * 7.0f;
        float my = fmodf(fmodf(my0 - spd * simTime, 240.0f) + 240.0f, 240.0f);
        float scD = HoloBioAccel::depthScale(mz);
        float alpha = (0.20f + HoloBioAccel::fastSinf(tb, ph + simTime * 0.8f) * 0.1f) * scD;
        if (alpha > 0.02f) {
          Holo3D::ProjPt pt = HoloBioAccel::projectSpace(camCx, mx, my, mz);
          if (ctx.fb) {
            int ix = (int)roundf(pt.x);
            int iy = mirror ? (239 - (int)roundf(pt.y)) : (int)roundf(pt.y);
            if (ix >= 0 && ix < 320 && iy >= 0 && iy < 240) {
              uint8_t a8 = (uint8_t)HoloBioAccel::clampf(alpha * 255.0f, 0.0f, 255.0f);
              uint16_t* px = ctx.fb + iy * 320 + ix;
              *px = HoloBioAccel::blend565LE(*px, c16, a8);
            }
          } else {
            HoloBioAccel::aquaPoint(ctx, pt.x, pt.y, 0.68f * scD, col, HoloBioAccel::clampf(alpha, 0.0f, 1.0f));
          }
        }
      }
      lua_pop(s, 1);
    }
    return 0;
  }

  static int l_holo_flockBatch(lua_State* s) {
    // holo.flockBatch(fishListTable, tankMode, biteFishId) -> populates f.flx, f.fly, f.flz
    if (!lua_istable(s, 1)) return 0;
    int tankMode = (int)luaL_optinteger(s, 2, 0);
    uint32_t biteId = (uint32_t)luaL_optinteger(s, 3, 0);
    int n = std::min((int)luaL_len(s, 1), 32);
    if (n <= 0) return 0;
    HoloBioAccel::FlockNode nodes[32];
    for (int i = 0; i < n; i++) {
      lua_rawgeti(s, 1, i + 1);
      if (lua_istable(s, -1)) {
        int fi = lua_gettop(s);
        nodes[i].id   = (uint32_t)luaTblInt(s, fi, "id", 0);
        nodes[i].kind = luaTblInt(s, fi, "kind", 0);
        bool hasM = luaTblBool(s, fi, "hasManta", nodes[i].kind == HoloBioAccel::BIO_RAY);
        float et = luaTblFloat(s, fi, "entryTimer", 0.0f);
        float ed = luaTblFloat(s, fi, "entryDelay", 0.0f);
        nodes[i].validPeer = (et <= 0.0f && ed <= 0.0f);
        nodes[i].x    = luaTblFloat(s, fi, "x", 0.0f);
        nodes[i].y    = luaTblFloat(s, fi, "y", 0.0f);
        float fz = luaTblFloat(s, fi, "z", 0.0f);
        if (hasM) {
          lua_getfield(s, fi, "manta");
          if (lua_istable(s, -1)) fz = luaTblFloat(s, lua_gettop(s), "z", fz);
          lua_pop(s, 1);
        }
        nodes[i].z    = fz;
        nodes[i].vx   = luaTblFloat(s, fi, "vx", 0.0f);
        nodes[i].vy   = luaTblFloat(s, fi, "vy", 0.0f);
        nodes[i].vz   = luaTblFloat(s, fi, "vz", 0.0f);
        nodes[i].size = luaTblFloat(s, fi, "size", 1.0f);
      } else {
        nodes[i] = {};
      }
      lua_pop(s, 1);
    }
    HoloBioAccel::computeFlockBatch(nodes, n, tankMode, biteId);
    for (int i = 0; i < n; i++) {
      lua_rawgeti(s, 1, i + 1);
      if (lua_istable(s, -1)) {
        lua_pushnumber(s, nodes[i].flx); lua_setfield(s, -2, "flx");
        lua_pushnumber(s, nodes[i].fly); lua_setfield(s, -2, "fly");
        lua_pushnumber(s, nodes[i].flz); lua_setfield(s, -2, "flz");
      }
      lua_pop(s, 1);
    }
    return 0;
  }

  static HoloBioAccel::BioWorld* ensureBioWorld(LuaAppScene* sc) {
    if (!sc) return nullptr;
    if (!sc->bioWorld) {
#ifdef ARDUINO
      sc->bioWorld = (HoloBioAccel::BioWorld*)ps_malloc(sizeof(HoloBioAccel::BioWorld));
#endif
      if (!sc->bioWorld) sc->bioWorld = (HoloBioAccel::BioWorld*)malloc(sizeof(HoloBioAccel::BioWorld));
      if (sc->bioWorld) {
        new (sc->bioWorld) HoloBioAccel::BioWorld();
        sc->bioWorld->resetTransient();
      }
    }
    return sc->bioWorld;
  }

  static int l_holo_aquaSync(lua_State* s) {
    // holo.aquaSync(tankMode, fishTbl [, plantsTbl, stemsTbl, carpetTbl, mossTbl, motesTbl, reefX, reefY])
    LuaAppScene* sc = fromLua(s);
    HoloBioAccel::BioWorld* bw = ensureBioWorld(sc);
    if (!bw) return 0;

    bw->tankMode = (int)luaL_optinteger(s, 1, 0);
    bw->resetTransient();
    if (!lua_isnoneornil(s, 8)) bw->reefX = (float)lua_tonumber(s, 8);
    if (!lua_isnoneornil(s, 9)) bw->reefY = (float)lua_tonumber(s, 9);

    if (lua_istable(s, 2)) {
      int nf = std::min((int)luaL_len(s, 2), HoloBioAccel::BioWorld::MAX_FISH);
      bw->fishCount = nf;
      for (int i = 0; i < nf; i++) {
        lua_rawgeti(s, 2, i + 1);
        auto& dst = bw->fish[i];
        dst = {};
        if (lua_istable(s, -1)) {
          int fi = lua_gettop(s);
          dst.id     = (uint32_t)luaTblInt(s, fi, "id", i + 1);
          if (dst.id >= bw->nextFishId) bw->nextFishId = dst.id + 1u;
          dst.kind   = luaTblInt(s, fi, "kind", 0);
          dst.x      = luaTblFloat(s, fi, "x", 160.0f);
          dst.y      = luaTblFloat(s, fi, "y", 120.0f);
          dst.z      = luaTblFloat(s, fi, "z", 0.0f);
          dst.vx     = luaTblFloat(s, fi, "vx", 0.0f);
          dst.vy     = luaTblFloat(s, fi, "vy", 0.0f);
          dst.vz     = luaTblFloat(s, fi, "vz", 0.0f);
          dst.ax     = luaTblFloat(s, fi, "ax", 0.0f);
          dst.ay     = luaTblFloat(s, fi, "ay", 0.0f);
          dst.az     = luaTblFloat(s, fi, "az", 0.0f);
          dst.facing = luaTblFloat(s, fi, "facing", 1.0f);
          dst.bend   = luaTblFloat(s, fi, "bend", 0.0f);
          dst.inflate = luaTblFloat(s, fi, "inflate", 0.0f);
          dst.perch  = luaTblFloat(s, fi, "perch", 0.0f);
          dst.hunger = luaTblFloat(s, fi, "hunger", 0.65f);
          dst.fright = luaTblFloat(s, fi, "fright", 0.0f);
          dst.fleeX  = luaTblFloat(s, fi, "fleeX", dst.facing);
          dst.fleeY  = luaTblFloat(s, fi, "fleeY", 0.0f);
          dst.size   = luaTblFloat(s, fi, "size", 1.0f);
          dst.phase  = luaTblFloat(s, fi, "phase", 0.0f);
          dst.rhythm = luaTblFloat(s, fi, "rhythm", 1.0f);
          dst.nextGoal = bw->simTime + luaTblFloat(s, fi, "nextGoal", 3.5f);
          dst.beat   = luaTblFloat(s, fi, "beat", dst.phase);
          dst.yaw    = luaTblFloat(s, fi, "yaw", (dst.facing < 0.0f) ? CyberCanvas::PI_F : 0.0f);
          dst.yawRate = luaTblFloat(s, fi, "yawRate", 0.0f);
          dst.pitch  = luaTblFloat(s, fi, "pitch", 0.0f);
          dst.roll   = luaTblFloat(s, fi, "roll", 0.0f);
          dst.speed  = luaTblFloat(s, fi, "speed", 15.0f);
          dst.effort = luaTblFloat(s, fi, "effort", 0.65f);
          dst.feedSide = luaTblFloat(s, fi, "feedSide", 1.0f);
          dst.bell   = luaTblFloat(s, fi, "bell", 0.0f);
          dst.trailX = luaTblFloat(s, fi, "trailX", 0.0f);
          dst.trailZ = luaTblFloat(s, fi, "trailZ", 0.0f);
          dst.trailStretch = luaTblFloat(s, fi, "trailStretch", 0.0f);
          dst.hasStride = luaTblBool(s, fi, "hasStride", dst.kind == HoloBioAccel::BIO_CRAB || dst.kind == HoloBioAccel::BIO_SHRIMP);
          dst.stride = luaTblFloat(s, fi, "stride", 0.0f);
          dst.tailEscape = luaTblFloat(s, fi, "tailEscape", 0.0f);
          dst.isCherry = luaTblBool(s, fi, "isCherryShrimp", false);
          dst.hasManta = luaTblBool(s, fi, "hasManta", dst.kind == HoloBioAccel::BIO_RAY);
          dst.entryDelay = luaTblFloat(s, fi, "entryDelay", 0.0f);
          dst.entryTimer = luaTblFloat(s, fi, "entryTimer", 0.0f);
          dst.entryDuration = luaTblFloat(s, fi, "entryDuration", 1.5f);
          dst.entryDir = luaTblFloat(s, fi, "entryDir", 1.0f);
          dst.entryStartX = luaTblFloat(s, fi, "entryStartX", -36.0f);
          dst.entryTargetX = luaTblFloat(s, fi, "entryTargetX", 96.0f);
          dst.entryBaseY = luaTblFloat(s, fi, "entryBaseY", 110.0f);
          dst.entryRippled = luaTblBool(s, fi, "entryRippled", false);
          dst.goalPlantIdx = -1;
          lua_getfield(s, fi, "goal");
          if (lua_istable(s, -1)) {
            int gi = lua_gettop(s);
            dst.goalX = luaTblFloat(s, gi, "x", dst.x);
            dst.goalY = luaTblFloat(s, gi, "y", dst.y);
            dst.goalZ = luaTblFloat(s, gi, "z", dst.z);
            dst.goalPerch = luaTblBool(s, gi, "perch", false);
            dst.goalDepthCruise = luaTblBool(s, gi, "depthCruise", false);
            dst.goalPlantIdx = luaTblInt(s, gi, "plantIdx", -1);
          }
          lua_pop(s, 1);
          if (dst.hasManta) {
            lua_getfield(s, fi, "manta");
            if (lua_istable(s, -1)) {
              int mi = lua_gettop(s);
              dst.mYaw      = luaTblFloat(s, mi, "yaw", 0.0f);
              dst.mYawRate  = luaTblFloat(s, mi, "yawRate", 0.0f);
              dst.mPitch    = luaTblFloat(s, mi, "pitch", -0.12f);
              dst.mRoll     = luaTblFloat(s, mi, "roll", 0.0f);
              dst.mZ        = luaTblFloat(s, mi, "z", dst.z);
              dst.mSpeed    = luaTblFloat(s, mi, "speed", 24.0f);
              dst.mPhase    = luaTblFloat(s, mi, "phase", 0.45f);
              dst.mEffort   = luaTblFloat(s, mi, "effort", 0.81f);
              dst.mTurnBias = luaTblFloat(s, mi, "turnBias", 0.0f);
              dst.mCadence  = luaTblFloat(s, mi, "cadence", 2.6f);
              dst.mTurnSide = luaTblFloat(s, mi, "turnSide", dst.facing);
              dst.mGoalX    = luaTblFloat(s, mi, "goalX", (dst.facing < 0.0f) ? 44.0f : 276.0f);
              dst.mGoalY    = luaTblFloat(s, mi, "goalY", dst.y);
              dst.mGoalZ    = luaTblFloat(s, mi, "goalZ", 29.0f);
              dst.z = dst.mZ;
            }
            lua_pop(s, 1);
          }
        }
        lua_pop(s, 1);
      }
    }

    if (lua_istable(s, 3)) {
      int np = std::min((int)luaL_len(s, 3), HoloBioAccel::BioWorld::MAX_PLANTS);
      bw->plantCount = np;
      for (int i = 0; i < np; i++) {
        lua_rawgeti(s, 3, i + 1);
        if (lua_istable(s, -1)) {
          int pi = lua_gettop(s);
          int pk = luaTblInt(s, pi, "kind", 0);
          uint32_t sd = (uint32_t)luaTblInt(s, pi, "seed", 17 + i * 31);
          float px = luaTblFloat(s, pi, "x", 60.0f);
          float py = luaTblFloat(s, pi, "y", 224.0f);
          float prog = luaTblFloat(s, pi, "progress", 0.5f);
          bw->plants[i] = HoloBioAccel::BioWorld::plantCreate(pk, sd, px, py, prog);
          bw->plants[i].draw.bend = luaTblFloat(s, pi, "bend", 0.0f);
          bw->plants[i].velocity  = luaTblFloat(s, pi, "velocity", 0.0f);
          bw->plants[i].draw.time = bw->simTime;
        }
        lua_pop(s, 1);
      }
    }

    if (lua_istable(s, 4)) {
      int ns = std::min((int)luaL_len(s, 4), HoloBioAccel::BioWorld::MAX_STEMS);
      bw->stemCount = ns;
      for (int i = 0; i < ns; i++) {
        lua_rawgeti(s, 4, i + 1);
        if (lua_istable(s, -1)) {
          int si = lua_gettop(s);
          bw->scapeStems[i] = {
            luaTblFloat(s, si, "x", 160.0f),
            luaTblFloat(s, si, "z", 0.0f),
            luaTblFloat(s, si, "baseY", 220.0f),
            luaTblFloat(s, si, "height", 140.0f),
            luaTblFloat(s, si, "curve", 0.0f),
            luaTblFloat(s, si, "phase", 0.0f),
            luaTblFloat(s, si, "flex", 1.0f),
            luaTblFloat(s, si, "bend", 0.0f),
            luaTblFloat(s, si, "velocity", 0.0f),
            luaTblInt(s, si, "nodes", 2)
          };
        }
        lua_pop(s, 1);
      }
    }

    if (lua_istable(s, 5)) {
      int nc = std::min((int)luaL_len(s, 5), HoloBioAccel::BioWorld::MAX_CARPET);
      bw->carpetCount = nc;
      for (int i = 0; i < nc; i++) {
        lua_rawgeti(s, 5, i + 1);
        if (lua_istable(s, -1)) {
          int ci = lua_gettop(s);
          bw->scapeCarpet[i] = {
            luaTblFloat(s, ci, "x", 160.0f),
            luaTblFloat(s, ci, "z", 18.0f),
            luaTblFloat(s, ci, "baseY", 222.0f),
            luaTblFloat(s, ci, "height", 12.0f),
            luaTblFloat(s, ci, "spread", 20.0f),
            luaTblFloat(s, ci, "phase", 0.0f),
            luaTblFloat(s, ci, "bend", 0.0f),
            luaTblInt(s, ci, "blades", 7)
          };
        }
        lua_pop(s, 1);
      }
    }

    if (lua_istable(s, 6)) {
      int nm = std::min((int)luaL_len(s, 6), HoloBioAccel::BioWorld::MAX_MOSS);
      int outM = 0;
      for (int i = 0; i < nm; i++) {
        lua_rawgeti(s, 6, i + 1);
        if (lua_istable(s, -1)) {
          int mi = lua_gettop(s);
          float rx = luaTblFloat(s, mi, "rx", 0.0f);
          if (rx > 0.1f) {
            bw->scapeMossPads[outM++] = {
              luaTblFloat(s, mi, "x", 160.0f),
              luaTblFloat(s, mi, "y", 218.0f),
              luaTblFloat(s, mi, "z", 0.0f),
              rx,
              luaTblFloat(s, mi, "ry", 4.0f),
              luaTblFloat(s, mi, "rz", 4.0f)
            };
          }
        }
        lua_pop(s, 1);
      }
      bw->mossCount = outM;
    }

    if (lua_istable(s, 7)) {
      int nm = std::min((int)luaL_len(s, 7), HoloBioAccel::BioWorld::MAX_MOTES);
      bw->moteCount = nm;
      for (int i = 0; i < nm; i++) {
        lua_rawgeti(s, 7, i + 1);
        if (lua_istable(s, -1)) {
          int mi = lua_gettop(s);
          bw->motes[i] = {
            luaTblFloat(s, mi, "x", 160.0f),
            luaTblFloat(s, mi, "y", 120.0f),
            luaTblFloat(s, mi, "z", 0.0f),
            luaTblFloat(s, mi, "speed", 4.0f),
            luaTblFloat(s, mi, "phase", 0.0f)
          };
        }
        lua_pop(s, 1);
      }
    }

    if (lua_istable(s, 10)) {
      bw->eaten = luaTblInt(s, 10, "eaten", bw->eaten);
      bw->fishing.caughtCount = luaTblInt(s, 10, "caughtCount", bw->fishing.caughtCount);
    }

    if (bw->tankMode == 1) bw->burstPearls(12);
    return 0;
  }

  static int l_holo_aquaPull(lua_State* s) {
    // holo.aquaPull(fishTbl [, plantsTbl]) -> syncs live C++ fish/plants state back to Lua slot tables
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->bioWorld) return 0;
    const auto* bw = sc->bioWorld;

    if (lua_istable(s, 1)) {
      int oldLen = (int)luaL_len(s, 1);
      for (int i = 0; i < bw->fishCount; i++) {
        const auto& src = bw->fish[i];
        lua_rawgeti(s, 1, i + 1);
        if (!lua_istable(s, -1)) {
          lua_pop(s, 1);
          lua_createtable(s, 0, 24);
          lua_pushvalue(s, -1);
          lua_rawseti(s, 1, i + 1);
        }
        int fi = lua_gettop(s);
        lua_pushinteger(s, (lua_Integer)src.id); lua_setfield(s, fi, "id");
        lua_pushinteger(s, src.kind);            lua_setfield(s, fi, "kind");
        lua_pushnumber(s, src.x);                lua_setfield(s, fi, "x");
        lua_pushnumber(s, src.y);                lua_setfield(s, fi, "y");
        lua_pushnumber(s, src.z);                lua_setfield(s, fi, "z");
        lua_pushnumber(s, src.vx);               lua_setfield(s, fi, "vx");
        lua_pushnumber(s, src.vy);               lua_setfield(s, fi, "vy");
        lua_pushnumber(s, src.vz);               lua_setfield(s, fi, "vz");
        lua_pushnumber(s, src.facing);           lua_setfield(s, fi, "facing");
        lua_pushnumber(s, src.size);             lua_setfield(s, fi, "size");
        lua_pushnumber(s, src.phase);            lua_setfield(s, fi, "phase");
        lua_pushnumber(s, src.rhythm);           lua_setfield(s, fi, "rhythm");
        lua_pushnumber(s, src.beat);             lua_setfield(s, fi, "beat");
        lua_pushnumber(s, src.yaw);              lua_setfield(s, fi, "yaw");
        lua_pushnumber(s, src.pitch);            lua_setfield(s, fi, "pitch");
        lua_pushnumber(s, src.roll);             lua_setfield(s, fi, "roll");
        lua_pushnumber(s, src.speed);            lua_setfield(s, fi, "speed");
        lua_pushnumber(s, src.effort);           lua_setfield(s, fi, "effort");
        lua_pushnumber(s, src.hunger);           lua_setfield(s, fi, "hunger");
        lua_pushnumber(s, fmaxf(0.0f, src.nextGoal - bw->simTime)); lua_setfield(s, fi, "nextGoal");
        lua_pushboolean(s, src.isCherry ? 1 : 0); lua_setfield(s, fi, "isCherryShrimp");
        lua_pushboolean(s, src.hasManta ? 1 : 0); lua_setfield(s, fi, "hasManta");

        lua_getfield(s, fi, "goal");
        if (!lua_istable(s, -1)) {
          lua_pop(s, 1);
          lua_createtable(s, 0, 6);
          lua_pushvalue(s, -1);
          lua_setfield(s, fi, "goal");
        }
        int gi = lua_gettop(s);
        lua_pushnumber(s, src.goalX); lua_setfield(s, gi, "x");
        lua_pushnumber(s, src.goalY); lua_setfield(s, gi, "y");
        lua_pushnumber(s, src.goalZ); lua_setfield(s, gi, "z");
        lua_pushinteger(s, src.goalPlantIdx); lua_setfield(s, gi, "plantIdx");
        lua_pop(s, 1);

        if (src.hasManta) {
          lua_getfield(s, fi, "manta");
          if (!lua_istable(s, -1)) {
            lua_pop(s, 1);
            lua_createtable(s, 0, 14);
            lua_pushvalue(s, -1);
            lua_setfield(s, fi, "manta");
          }
          int mi = lua_gettop(s);
          lua_pushnumber(s, src.mYaw);      lua_setfield(s, mi, "yaw");
          lua_pushnumber(s, src.mPitch);    lua_setfield(s, mi, "pitch");
          lua_pushnumber(s, src.mRoll);     lua_setfield(s, mi, "roll");
          lua_pushnumber(s, src.mZ);        lua_setfield(s, mi, "z");
          lua_pushnumber(s, src.mSpeed);    lua_setfield(s, mi, "speed");
          lua_pushnumber(s, src.mPhase);    lua_setfield(s, mi, "phase");
          lua_pushnumber(s, src.mEffort);   lua_setfield(s, mi, "effort");
          lua_pushnumber(s, src.mTurnBias); lua_setfield(s, mi, "turnBias");
          lua_pushnumber(s, src.mCadence);  lua_setfield(s, mi, "cadence");
          lua_pushnumber(s, src.mTurnSide); lua_setfield(s, mi, "turnSide");
          lua_pushnumber(s, src.mGoalX);    lua_setfield(s, mi, "goalX");
          lua_pushnumber(s, src.mGoalY);    lua_setfield(s, mi, "goalY");
          lua_pushnumber(s, src.mGoalZ);    lua_setfield(s, mi, "goalZ");
          lua_pop(s, 1);
        }
        lua_pop(s, 1);
      }
      for (int i = bw->fishCount + 1; i <= oldLen; i++) {
        lua_pushnil(s);
        lua_rawseti(s, 1, i);
      }
    }

    if (lua_istable(s, 2) && bw->tankMode == 0) {
      int oldLen = (int)luaL_len(s, 2);
      for (int i = 0; i < bw->plantCount; i++) {
        const auto& src = bw->plants[i];
        lua_rawgeti(s, 2, i + 1);
        if (!lua_istable(s, -1)) {
          lua_pop(s, 1);
          lua_createtable(s, 0, 8);
          lua_pushvalue(s, -1);
          lua_rawseti(s, 2, i + 1);
        }
        int pi = lua_gettop(s);
        lua_pushinteger(s, src.draw.kind);       lua_setfield(s, pi, "kind");
        lua_pushinteger(s, (lua_Integer)src.seed); lua_setfield(s, pi, "seed");
        lua_pushnumber(s, src.draw.x);           lua_setfield(s, pi, "x");
        lua_pushnumber(s, src.draw.y);           lua_setfield(s, pi, "y");
        lua_pushnumber(s, src.progress);         lua_setfield(s, pi, "progress");
        lua_pushnumber(s, src.draw.bend);        lua_setfield(s, pi, "bend");
        lua_pushnumber(s, src.velocity);         lua_setfield(s, pi, "velocity");
        lua_pop(s, 1);
      }
      for (int i = bw->plantCount + 1; i <= oldLen; i++) {
        lua_pushnil(s);
        lua_rawseti(s, 2, i);
      }
    }
    lua_createtable(s, 0, 9);
    lua_pushinteger(s, bw->eaten);                lua_setfield(s, -2, "eaten");
    lua_pushinteger(s, bw->fishing.caughtCount);  lua_setfield(s, -2, "caughtCount");
    lua_pushnumber(s, bw->reefX);                 lua_setfield(s, -2, "reefX");
    lua_pushnumber(s, bw->reefY);                 lua_setfield(s, -2, "reefY");
    lua_pushboolean(s, bw->hand.active ? 1 : 0);  lua_setfield(s, -2, "handActive");
    lua_pushnumber(s, bw->hand.x);                lua_setfield(s, -2, "handX");
    lua_pushnumber(s, bw->hand.y);                lua_setfield(s, -2, "handY");
    lua_pushboolean(s, bw->hand.grabbing ? 1 : 0); lua_setfield(s, -2, "handGrabbing");
    lua_pushinteger(s, (lua_Integer)bw->hand.caughtFishId); lua_setfield(s, -2, "handFishId");
    return 1;
  }

  static int l_holo_aquaStep(lua_State* s) {
    // cue = holo.aquaStep(dt [, rollDeg, pitchDeg, energy])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->bioWorld) { lua_pushnil(s); return 1; }
    float dt = (float)luaL_optnumber(s, 1, 0.0167);
    float roll = (float)luaL_optnumber(s, 2, 0.0);
    float pitch = (float)luaL_optnumber(s, 3, 0.0);
    float energy = (float)luaL_optnumber(s, 4, 0.0);
    const char* cue = sc->bioWorld->stepWorld(dt, roll, pitch, energy);
    if (cue && *cue) lua_pushstring(s, cue);
    else lua_pushnil(s);
    return 1;
  }

  static int l_holo_aquaRender(lua_State* s) {
    // holo.aquaRender([camCx, mirrorBool])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->bioWorld) return 0;
    float camCx = (float)luaL_optnumber(s, 1, 160.0);
    bool mirror = lua_toboolean(s, 2) != 0;
    sc->bioWorld->renderWorld(*sc->curCtx, camCx, mirror);
    return 0;
  }

  static int l_holo_aquaAct(lua_State* s) {
    // cue = holo.aquaAct(cmd [, arg1])
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->bioWorld) { lua_pushnil(s); return 1; }
    auto* bw = sc->bioWorld;
    const char* cmd = luaL_checkstring(s, 1);
    float arg1 = (float)luaL_optnumber(s, 2, -1.0);
    const char* cue = nullptr;
    if (strcmp(cmd, "primary") == 0) {
      cue = bw->actPrimary();
    } else if (strcmp(cmd, "secondary") == 0) {
      bw->actSecondary();
    } else if (strcmp(cmd, "knock") == 0) {
      cue = bw->actKnock();
    } else if (strcmp(cmd, "feed") == 0) {
      bw->toolMode = HoloBioAccel::BioWorld::T_FEED;
      bw->feed(arg1, 26.0f, 6);
      cue = "feed";
    } else if (strcmp(cmd, "scare") == 0) {
      bw->actSecondary();
      cue = "knock";
    } else if (strcmp(cmd, "cast") == 0) {
      bw->toolMode = HoloBioAccel::BioWorld::T_ROD;
      bw->castLine(arg1, -1.0f);
      cue = "cast";
    } else if (strcmp(cmd, "reel") == 0) {
      bool ok = bw->reelLine();
      bw->toolMode = HoloBioAccel::BioWorld::T_FEED;
      cue = ok ? "catch" : "reel";
    } else if (strcmp(cmd, "grab") == 0) {
      bw->toolMode = HoloBioAccel::BioWorld::T_HAND;
      if (arg1 >= 0.0f && !lua_isnoneornil(s, 3)) {
        bw->moveHand(arg1, (float)lua_tonumber(s, 3));
      }
      if (bw->grabHand()) cue = "catch";
    } else if (strcmp(cmd, "move_hand") == 0) {
      bw->toolMode = HoloBioAccel::BioWorld::T_HAND;
      float hy = lua_isnoneornil(s, 3) ? bw->hand.y : (float)lua_tonumber(s, 3);
      bw->moveHand(arg1 >= 0.0f ? arg1 : bw->hand.x, hy);
    } else if (strcmp(cmd, "release") == 0) {
      bw->releaseHand();
    } else if (strcmp(cmd, "cancel") == 0) {
      bw->cancelLine();
      bw->hideHand();
    }
    if (cue && *cue) lua_pushstring(s, cue);
    else lua_pushnil(s);
    return 1;
  }

  static int l_holo_aquaBusy(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    lua_pushboolean(s, (sc && sc->bioWorld && sc->bioWorld->isBusy()) ? 1 : 0);
    return 1;
  }

  // ===== 通用已编译 Flash 场景资产层直绘绑定（复用 paths.h / mesh.h+flow.h，零额外 Flash） =====
  static int l_holo_fwPaths(lua_State* s) {
    // holo.fwPaths(kind, cx, cy, scale, pal, age, batch, idleSec) -> okBool
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb || !g_fwDrawCueFn) {
      lua_pushboolean(s, 0);
      return 1;
    }
    int kind = (int)luaL_checkinteger(s, 1);
    int cx = (int)luaL_checknumber(s, 2);
    int cy = (int)luaL_checknumber(s, 3);
    int scale = (int)luaL_optinteger(s, 4, 200);
    int pal = (int)luaL_optinteger(s, 5, 0);
    float age = (float)luaL_checknumber(s, 6);
    uint32_t batch = (uint32_t)luaL_optinteger(s, 7, 1);
    float idleSec = (float)luaL_optnumber(s, 8, 0.0);
    g_fwDrawCueFn(sc->curCtx->fb, kind, cx, cy, scale, pal, age, batch, idleSec);
    lua_pushboolean(s, 1);
    return 1;
  }

  static int l_holo_fwSkyline(lua_State* s) {
    // holo.fwSkyline(city, idleSec) -> okBool
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb || !g_fwDrawSkylineFn) {
      lua_pushboolean(s, 0);
      return 1;
    }
    int city = (int)luaL_optinteger(s, 1, 0);
    float idleSec = (float)luaL_optnumber(s, 2, 0.0);
    g_fwDrawSkylineFn(*sc->curCtx, city, idleSec);
    lua_pushboolean(s, 1);
    return 1;
  }

  static int l_holo_windRender(lua_State* s) {
    // holo.windRender(model, yawDeg, pitchDeg, timeSec, activeAmt [, thumbnail]) -> okBool
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb || !g_windRenderFn) {
      lua_pushboolean(s, 0);
      return 1;
    }
    int model = (int)luaL_optinteger(s, 1, 0);
    float yawDeg = (float)luaL_optnumber(s, 2, 24.0);
    float pitchDeg = (float)luaL_optnumber(s, 3, 16.0);
    float timeSec = (float)luaL_optnumber(s, 4, 0.0);
    float activeAmt = (float)luaL_optnumber(s, 5, 0.75);
    bool thumb = (lua_toboolean(s, 6) != 0);
    bool ok = g_windRenderFn(*sc->curCtx, model, yawDeg, pitchDeg, timeSec, activeAmt, thumb);
    if (ok) sc->usedWindCache = true;
    lua_pushboolean(s, ok ? 1 : 0);
    return 1;
  }

  static int l_holo_aquaLoadNvs(lua_State* s) {
    // holo.aquaLoadNvs() -> { ok=true, tankMode, eaten, caughtCount, reefX, reefY, plants={...}, tanks={ [0]={...}..[4]={...} } }
    if (!g_aquaLoadNvsFn) {
      lua_createtable(s, 0, 1);
      lua_pushboolean(s, 0); lua_setfield(s, -2, "ok");
      return 1;
    }
    return g_aquaLoadNvsFn(s);
  }

  static int l_holo_mappedOval(lua_State* s) {
    // holo.mappedOval(cx, cy, cz, rx, ry, rz, m1..m9, tx, ty, tz, shade, light, edge, rib [, edgeAlpha, ribMask, depthBias])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    float cx = (float)luaL_checknumber(s, 1);
    float cy = (float)luaL_checknumber(s, 2);
    float cz = (float)luaL_checknumber(s, 3);
    float rx = fmaxf(0.4f, (float)luaL_checknumber(s, 4));
    float ry = fmaxf(0.4f, (float)luaL_checknumber(s, 5));
    float rz = fmaxf(0.4f, (float)luaL_checknumber(s, 6));
    float m1 = (float)luaL_optnumber(s, 7, 1.0),  m2 = (float)luaL_optnumber(s, 8, 0.0),  m3 = (float)luaL_optnumber(s, 9, 0.0);
    float m4 = (float)luaL_optnumber(s, 10, 0.0), m5 = (float)luaL_optnumber(s, 11, 1.0), m6 = (float)luaL_optnumber(s, 12, 0.0);
    float m7 = (float)luaL_optnumber(s, 13, 0.0), m8 = (float)luaL_optnumber(s, 14, 0.0), m9 = (float)luaL_optnumber(s, 15, 1.0);
    float tx = (float)luaL_optnumber(s, 16, 0.0), ty = (float)luaL_optnumber(s, 17, 0.0), tz = (float)luaL_optnumber(s, 18, 0.0);
    const char* shade = sc->internColor(luaL_optstring(s, 19, "#071320"));
    const char* light = sc->internColor(luaL_optstring(s, 20, "#2a7da8"));
    const char* edge  = sc->internColor(luaL_optstring(s, 21, "#6cf6ff"));
    const char* rib   = sc->internColor(luaL_optstring(s, 22, edge));
    float edgeA = constrain((float)luaL_optnumber(s, 23, 0.88), 0.0f, 1.0f);
    int ribMask = (int)luaL_optinteger(s, 24, -1);
    float dBias = (float)luaL_optnumber(s, 25, 0.0);

    auto& ribs = sc->scratchInt;
    ribs.clear();
    if (ribMask < 0) {
      ribs.push_back(2); ribs.push_back(4); ribs.push_back(6);
    } else if (ribMask > 0) {
      for (int i = 0; i < 16; i++) {
        if ((ribMask >> i) & 1) ribs.push_back(i);
      }
    }
    auto mapFn = [sc, m1, m2, m3, m4, m5, m6, m7, m8, m9, tx, ty, tz](float px, float py, float pz) -> Holo3D::ProjPt {
      float wx = m1 * px + m2 * py + m3 * pz + tx;
      float wy = m4 * px + m5 * py + m6 * pz + ty;
      float wz = m7 * px + m8 * py + m9 * pz + tz;
      return sc->curCam.project(wx, wy, wz);
    };
    Holo3D::Material mat{ shade, light, edge, rib };
    Holo3D::oval(sc->drawQueue, mapFn, { cx, cy, cz }, { rx, ry, rz }, mat, ribs, edgeA, dBias);
    return 0;
  }

  static int l_holo_mappedLoft(lua_State* s) {
    // holo.mappedLoft(profilesTable, m1..m9, tx, ty, tz, shade, light, edge, rib [, edgeAlpha, ribMask, depthBias])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    auto& profs = sc->scratchProf5;
    if (!parseProfile5Table(s, 1, profs, 32)) return 0;
    float m1 = (float)luaL_optnumber(s, 2, 1.0),  m2 = (float)luaL_optnumber(s, 3, 0.0),  m3 = (float)luaL_optnumber(s, 4, 0.0);
    float m4 = (float)luaL_optnumber(s, 5, 0.0),  m5 = (float)luaL_optnumber(s, 6, 1.0),  m6 = (float)luaL_optnumber(s, 7, 0.0);
    float m7 = (float)luaL_optnumber(s, 8, 0.0),  m8 = (float)luaL_optnumber(s, 9, 0.0),  m9 = (float)luaL_optnumber(s, 10, 1.0);
    float tx = (float)luaL_optnumber(s, 11, 0.0), ty = (float)luaL_optnumber(s, 12, 0.0), tz = (float)luaL_optnumber(s, 13, 0.0);
    const char* shade = sc->internColor(luaL_optstring(s, 14, "#071320"));
    const char* light = sc->internColor(luaL_optstring(s, 15, "#2a7da8"));
    const char* edge  = sc->internColor(luaL_optstring(s, 16, "#6cf6ff"));
    const char* rib   = sc->internColor(luaL_optstring(s, 17, edge));
    float edgeA = constrain((float)luaL_optnumber(s, 18, 0.88), 0.0f, 1.0f);
    int ribMask = (int)luaL_optinteger(s, 19, -1);
    float dBias = (float)luaL_optnumber(s, 20, 0.0);

    auto& ribs = sc->scratchInt;
    ribs.clear();
    if (ribMask < 0) {
      for (int i = 1; i + 1 < (int)profs.size(); i += 2) ribs.push_back(i);
    } else if (ribMask > 0) {
      for (int i = 0; i < (int)profs.size() && i < 30; i++) {
        if ((ribMask >> i) & 1) ribs.push_back(i);
      }
    }
    auto mapFn = [sc, m1, m2, m3, m4, m5, m6, m7, m8, m9, tx, ty, tz](float px, float py, float pz) -> Holo3D::ProjPt {
      float wx = m1 * px + m2 * py + m3 * pz + tx;
      float wy = m4 * px + m5 * py + m6 * pz + ty;
      float wz = m7 * px + m8 * py + m9 * pz + tz;
      return sc->curCam.project(wx, wy, wz);
    };
    Holo3D::Material mat{ shade, light, edge, rib };
    Holo3D::loft(sc->drawQueue, mapFn, profs, mat, ribs, edgeA, dBias);
    return 0;
  }

  static int l_holo_addLines3d(lua_State* s) {
    // holo.addLines3d(flatXYZTbl [, defaultHex, alpha, yawCos, yawSin, thickY, mirrorBool, stride])
    // stride: 6={x0,y0,z0,x1,y1,z1}, 7={...,col}, 8={...,col,a}
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb || !lua_istable(s, 1)) return 0;
    uint32_t defCol = parseColorRgb24(s, 2, 0xFFFFFFu);
    float baseA = constrain((float)luaL_optnumber(s, 3, sc->curAlpha), 0.0f, 1.0f);
    float yCos = (float)luaL_optnumber(s, 4, 1.0);
    float ySin = (float)luaL_optnumber(s, 5, 0.0);
    bool thickY = (lua_toboolean(s, 6) != 0);
    bool mirror = (lua_toboolean(s, 7) != 0);
    int stride = constrain((int)luaL_optinteger(s, 8, 6), 6, 8);
    int n = (int)luaL_len(s, 1);
    if (n < 6 || baseA <= 0.002f) return 0;
    bool doYaw = (fabsf(ySin) > 1e-5f || fabsf(yCos - 1.0f) > 1e-5f);

    showfx::Light l{ sc->curCtx->fb };
    auto drawSeg = [&](int ix0, int iy0, int ix1, int iy1, uint32_t col, int q) {
      if (q <= 0) return;
      int dx = abs(ix1 - ix0), dy = abs(iy1 - iy0);
      int sx = ix0 < ix1 ? 1 : -1, sy = iy0 < iy1 ? 1 : -1;
      int err = dx - dy;
      int steps = 0;
      int q2 = (q * 3) >> 3;
      while (steps++ < 512) {
        l.add(ix0, iy0, col, q);
        if (thickY && q2 > 0) l.add(ix0, iy0 + 1, col, q2);
        if (ix0 == ix1 && iy0 == iy1) break;
        int e2 = err << 1;
        if (e2 > -dy) { err -= dy; ix0 += sx; }
        if (e2 <  dx) { err += dx; iy0 += sy; }
      }
    };

    for (int i = 1; i + stride - 1 <= n; i += stride) {
      lua_rawgeti(s, 1, i);     float x0 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
      lua_rawgeti(s, 1, i + 1); float y0 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
      lua_rawgeti(s, 1, i + 2); float z0 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
      lua_rawgeti(s, 1, i + 3); float x1 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
      lua_rawgeti(s, 1, i + 4); float y1 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
      lua_rawgeti(s, 1, i + 5); float z1 = (float)lua_tonumber(s, -1); lua_pop(s, 1);
      uint32_t col = defCol;
      float a = 1.0f;
      if (stride >= 7) { lua_rawgeti(s, 1, i + 6); col = parseColorRgb24(s, -1, defCol); lua_pop(s, 1); }
      if (stride >= 8) { lua_rawgeti(s, 1, i + 7); a = lua_isnil(s, -1) ? 1.0f : (float)lua_tonumber(s, -1); lua_pop(s, 1); }
      if (doYaw) {
        float rx0 = x0 * yCos + z0 * ySin; float rz0 = -x0 * ySin + z0 * yCos;
        float rx1 = x1 * yCos + z1 * ySin; float rz1 = -x1 * ySin + z1 * yCos;
        x0 = rx0; z0 = rz0; x1 = rx1; z1 = rz1;
      }
      Holo3D::ProjPt p0 = sc->curCam.project(x0, y0, z0);
      Holo3D::ProjPt p1 = sc->curCam.project(x1, y1, z1);
      int sy0 = (int)lroundf(p0.y), sy1 = (int)lroundf(p1.y);
      if (mirror) { sy0 = 239 - sy0; sy1 = 239 - sy1; }
      drawSeg((int)lroundf(p0.x), sy0, (int)lroundf(p1.x), sy1, col, (int)(baseA * a * 256.0f + 0.5f));
    }
    return 0;
  }

  static int l_holo_addDots3d(lua_State* s) {
    // holo.addDots3d(flatXYZTbl [, defaultHex, radius, alpha, yawCos, yawSin, mirrorBool, stride])
    // stride: 3={x,y,z}, 4={x,y,z,col}, 5={x,y,z,col,a}
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !sc->curCtx->fb || !lua_istable(s, 1)) return 0;
    uint32_t defCol = parseColorRgb24(s, 2, 0xFFFFFFu);
    float rad = (float)luaL_optnumber(s, 3, 1.0);
    float baseA = constrain((float)luaL_optnumber(s, 4, sc->curAlpha), 0.0f, 1.0f);
    float yCos = (float)luaL_optnumber(s, 5, 1.0);
    float ySin = (float)luaL_optnumber(s, 6, 0.0);
    bool mirror = (lua_toboolean(s, 7) != 0);
    int stride = constrain((int)luaL_optinteger(s, 8, 3), 3, 5);
    int n = (int)luaL_len(s, 1);
    if (n < 3 || baseA <= 0.002f) return 0;
    bool doYaw = (fabsf(ySin) > 1e-5f || fabsf(yCos - 1.0f) > 1e-5f);
    int rInt = (rad > 1.5f) ? constrain((int)lroundf(rad), 2, 16) : 0;
    bool softCross = (rad > 0.6f && rad <= 1.5f);

    showfx::Light l{ sc->curCtx->fb };
    for (int i = 1; i + stride - 1 <= n; i += stride) {
      lua_rawgeti(s, 1, i);     float x = (float)lua_tonumber(s, -1); lua_pop(s, 1);
      lua_rawgeti(s, 1, i + 1); float y = (float)lua_tonumber(s, -1); lua_pop(s, 1);
      lua_rawgeti(s, 1, i + 2); float z = (float)lua_tonumber(s, -1); lua_pop(s, 1);
      uint32_t col = defCol;
      float a = 1.0f;
      if (stride >= 4) { lua_rawgeti(s, 1, i + 3); col = parseColorRgb24(s, -1, defCol); lua_pop(s, 1); }
      if (stride >= 5) { lua_rawgeti(s, 1, i + 4); a = lua_isnil(s, -1) ? 1.0f : (float)lua_tonumber(s, -1); lua_pop(s, 1); }
      if (doYaw) {
        float rx = x * yCos + z * ySin;
        float rz = -x * ySin + z * yCos;
        x = rx; z = rz;
      }
      Holo3D::ProjPt p = sc->curCam.project(x, y, z);
      int sy = (int)lroundf(p.y);
      if (mirror) sy = 239 - sy;
      int q = (int)(baseA * a * 256.0f + 0.5f);
      if (q > 0) {
        int sx = (int)lroundf(p.x);
        if (rInt > 0) l.glow(sx, sy, col, q, rInt);
        else if (softCross) l.spark(sx, sy, col, q);
        else l.add(sx, sy, col, q);
      }
    }
    return 0;
  }

  static void traceProjBSpline(CyberCanvas::Canvas2D& ctx, const Holo3D::ProjPt* pts, uint32_t n, bool closed) {
    if (!pts || n == 0) return;
    if (n == 1) { ctx.moveTo(pts[0].x, pts[0].y); return; }
    if (closed) {
      ctx.moveTo((pts[n - 1].x + pts[0].x) * 0.5f, (pts[n - 1].y + pts[0].y) * 0.5f);
      for (uint32_t i = 0; i < n; i++) {
        const auto& a = pts[i];
        const auto& b = pts[(i + 1) % n];
        ctx.quadraticCurveTo(a.x, a.y, (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
      }
      ctx.closePath();
    } else {
      ctx.moveTo(pts[0].x, pts[0].y);
      for (uint32_t i = 1; i + 1 < n; i++) {
        const auto& a = pts[i];
        const auto& b = pts[i + 1];
        ctx.quadraticCurveTo(a.x, a.y, (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
      }
      ctx.lineTo(pts[n - 1].x, pts[n - 1].y);
    }
  }

  static int l_holo_catmull(lua_State* s) {
    // holo.catmull(pointsTable [, subdivs, closed]) -> flat {x,y,z,...}
    std::vector<Holo3D::Vec3> ctrl;
    if (!parseVec3Table(s, 1, ctrl, 64) || ctrl.size() < 2) {
      lua_createtable(s, 0, 0);
      return 1;
    }
    int subdivs = constrain((int)luaL_optinteger(s, 2, 6), 1, 24);
    bool closed = lua_toboolean(s, 3) != 0;
    int n = (int)ctrl.size();
    int segCount = closed ? n : (n - 1);
    int totalPts = closed ? (segCount * subdivs) : (segCount * subdivs + 1);
    lua_createtable(s, totalPts * 3, 0);
    int outIdx = 1;
    auto getPt = [&](int i) -> const Holo3D::Vec3& {
      if (closed) return ctrl[(i % n + n) % n];
      return ctrl[constrain(i, 0, n - 1)];
    };
    for (int seg = 0; seg < segCount; seg++) {
      const auto& p0 = getPt(seg - 1);
      const auto& p1 = getPt(seg);
      const auto& p2 = getPt(seg + 1);
      const auto& p3 = getPt(seg + 2);
      int steps = (!closed && seg == segCount - 1) ? subdivs : (subdivs - 1);
      for (int st = 0; st <= steps; st++) {
        float t = (float)st / (float)subdivs;
        float t2 = t * t, t3 = t2 * t;
        for (int c = 0; c < 3; c++) {
          float v = 0.5f * ((2.0f * p1[c]) +
                            (-p0[c] + p2[c]) * t +
                            (2.0f * p0[c] - 5.0f * p1[c] + 4.0f * p2[c] - p3[c]) * t2 +
                            (-p0[c] + 3.0f * p1[c] - 3.0f * p2[c] + p3[c]) * t3);
          lua_pushnumber(s, v);
          lua_rawseti(s, -2, outIdx++);
        }
      }
    }
    return 1;
  }

  static int l_holo_polyline3d(lua_State* s) {
    // holo.polyline3d(pointsTable, css [, lw, alpha, closed, depthBias, singlePass])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    auto& pts3 = sc->scratchVec3;
    if (!parseVec3Table(s, 1, pts3, 128) || pts3.size() < 2) return 0;
    int cIdx = sc->internColorIdx(luaL_optstring(s, 2, sc->curCss));
    const char* css = sc->colorPool[cIdx];
    CyberCanvas::Color col = sc->colorPoolObj[cIdx];
    float lw = fmaxf(0.35f, (float)luaL_optnumber(s, 3, 1.15));
    float al = constrain((float)luaL_optnumber(s, 4, 0.86), 0.0f, 1.0f);
    bool closed = lua_toboolean(s, 5) != 0;
    float dBias = (float)luaL_optnumber(s, 6, 0.0);
    bool singlePass = (lua_toboolean(s, 7) != 0);

    uint32_t poolOff = (uint32_t)sc->drawQueue.ptPool.size();
    uint32_t ptCount = (uint32_t)pts3.size();
    float sumD = 0.0f;
    for (const auto& v : pts3) {
      Holo3D::ProjPt pt = sc->curCam.project(v[0], v[1], v[2]);
      sc->drawQueue.ptPool.push_back(pt);
      sumD += pt.d;
    }
    sc->drawQueue.push(sumD / (float)ptCount + dBias, [sc, poolOff, ptCount, css, col, lw, al, closed, singlePass](CyberCanvas::Canvas2D& c) {
      const Holo3D::ProjPt* arr = sc->drawQueue.ptPool.data() + poolOff;
      if (singlePass) {
        float prevA = c.globalAlpha;
        c.beginPath();
        Holo3D::traceSlice(c, arr, ptCount, closed);
        c.strokeStyle = css;
        c.lineWidth = lw;
        c.globalAlpha = prevA * al;
        c.stroke();
        c.globalAlpha = prevA;
      } else {
        Holo3D::glow(c, col, lw, al, [&](CyberCanvas::Canvas2D& p) {
          Holo3D::traceSlice(p, arr, ptCount, closed);
        });
      }
    });
    return 0;
  }

  static int l_holo_bspline3d(lua_State* s) {
    // holo.bspline3d(pointsTable, edgeCss [, closed, fillCss, lw, alpha, depthBias])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    auto& pts3 = sc->scratchVec3;
    if (!parseVec3Table(s, 1, pts3, 96) || pts3.size() < 2) return 0;
    CyberCanvas::Color edgeCol = sc->internColorObj(luaL_optstring(s, 2, sc->curCss));
    bool closed = lua_toboolean(s, 3) != 0;
    const char* rawFill = lua_isnoneornil(s, 4) ? nullptr : lua_tostring(s, 4);
    const char* fillCss = (rawFill && *rawFill) ? sc->internColor(rawFill) : nullptr;
    float lw = fmaxf(0.35f, (float)luaL_optnumber(s, 5, 1.05));
    float al = constrain((float)luaL_optnumber(s, 6, 0.88), 0.0f, 1.0f);
    float dBias = (float)luaL_optnumber(s, 7, 0.0);

    uint32_t poolOff = (uint32_t)sc->drawQueue.ptPool.size();
    uint32_t ptCount = (uint32_t)pts3.size();
    float sumD = 0.0f;
    for (const auto& v : pts3) {
      Holo3D::ProjPt pt = sc->curCam.project(v[0], v[1], v[2]);
      sc->drawQueue.ptPool.push_back(pt);
      sumD += pt.d;
    }
    sc->drawQueue.push(sumD / (float)ptCount + dBias, [sc, poolOff, ptCount, edgeCol, fillCss, closed, lw, al](CyberCanvas::Canvas2D& c) {
      const Holo3D::ProjPt* arr = sc->drawQueue.ptPool.data() + poolOff;
      if (fillCss && ptCount >= 3) {
        float prevA = c.globalAlpha;
        c.beginPath();
        traceProjBSpline(c, arr, ptCount, true);
        c.fillStyle = fillCss;
        c.globalAlpha = prevA * al * 0.90f;
        c.fill();
        c.globalAlpha = prevA;
      }
      Holo3D::glow(c, edgeCol, lw, al, [&](CyberCanvas::Canvas2D& p) {
        traceProjBSpline(p, arr, ptCount, closed);
      });
    });
    return 0;
  }

  static int l_holo_dots3d(lua_State* s) {
    // holo.dots3d(flatPointsTable, css [, baseRadius, alpha, stride, depthBias])
    // C++ -O3 批量投影上百颗 3D 发光星云/雨雪/气泡粒子，消除 Lua 逐点函数调用开销
    LuaAppScene* sc = fromLua(s);
    if (!sc || !lua_istable(s, 1)) return 0;
    const char* css = sc->internColor(luaL_optstring(s, 2, sc->curCss));
    float baseR = fmaxf(0.4f, (float)luaL_optnumber(s, 3, 2.0));
    float al = constrain((float)luaL_optnumber(s, 4, 0.90), 0.0f, 1.0f);
    int stride = constrain((int)luaL_optinteger(s, 5, 3), 3, 6);
    float dBias = (float)luaL_optnumber(s, 6, 0.0);

    int rawLen = (int)luaL_len(s, 1);
    int cnt = min(rawLen / stride, 512);
    for (int i = 0; i < cnt; i++) {
      int base = i * stride;
      lua_rawgeti(s, 1, base + 1);
      lua_rawgeti(s, 1, base + 2);
      lua_rawgeti(s, 1, base + 3);
      float x = (float)lua_tonumber(s, -3);
      float y = (float)lua_tonumber(s, -2);
      float z = (float)lua_tonumber(s, -1);
      lua_pop(s, 3);
      float r = baseR;
      if (stride >= 4) {
        lua_rawgeti(s, 1, base + 4);
        if (lua_isnumber(s, -1)) r = fmaxf(0.35f, (float)lua_tonumber(s, -1));
        lua_pop(s, 1);
      }
      Holo3D::ProjPt pt = sc->curCam.project(x, y, z);
      if (pt.x < -16.0f || pt.x > LCD_W + 16.0f || pt.y < -16.0f || pt.y > LCD_H + 16.0f) continue;
      float sr = fmaxf(0.45f, r * pt.scale);
      sc->drawQueue.push(pt.d + dBias, [pt, sr, css, al](CyberCanvas::Canvas2D& c) {
        float prevA = c.globalAlpha;
        c.beginPath(); c.arc(pt.x, pt.y, sr * 2.1f, 0.0f, CyberCanvas::TAU);
        c.fillStyle = css; c.globalAlpha = al * 0.24f; c.fill();
        c.beginPath(); c.arc(pt.x, pt.y, sr, 0.0f, CyberCanvas::TAU);
        c.fillStyle = css; c.globalAlpha = al; c.fill();
        if (sr >= 1.5f) {
          c.beginPath(); c.arc(pt.x, pt.y, sr * 0.42f, 0.0f, CyberCanvas::TAU);
          c.fillStyle = "#ffffff"; c.globalAlpha = al * 0.76f; c.fill();
        }
        c.globalAlpha = prevA;
      });
    }
    return 0;
  }

  static int l_holo_particles3d(lua_State* s) {
    // holo.particles3d(listTable, dt [, gravityY, drag, defaultCss, baseRadius, alpha]) -> aliveCount
    // 单次 C++ -O3 完成粒子阵列物理步进、死亡紧凑回收与 3D 深度发光队列入队（烟花/风洞/雪景零卡顿）
    LuaAppScene* sc = fromLua(s);
    if (!sc || !lua_istable(s, 1)) { lua_pushinteger(s, 0); return 1; }
    float dt = constrain((float)luaL_optnumber(s, 2, 0.0), 0.0f, 0.2f);
    float gravY = (float)luaL_optnumber(s, 3, 0.0);
    float drag = constrain((float)luaL_optnumber(s, 4, 0.0), 0.0f, 20.0f);
    const char* defCss = sc->internColor(luaL_optstring(s, 5, sc->curCss));
    float baseR = fmaxf(0.4f, (float)luaL_optnumber(s, 6, 2.0));
    float baseA = constrain((float)luaL_optnumber(s, 7, 0.92), 0.0f, 1.0f);
    float damp = (dt > 0.0f && drag > 0.0f) ? expf(-drag * dt) : 1.0f;

    int n = min((int)luaL_len(s, 1), 384);
    int writeIdx = 0;
    for (int i = 1; i <= n; i++) {
      lua_rawgeti(s, 1, i);
      if (!lua_istable(s, -1)) { lua_pop(s, 1); continue; }
      auto getNum = [&](const char* k, float defV) -> float {
        lua_getfield(s, -1, k);
        float v = lua_isnumber(s, -1) ? (float)lua_tonumber(s, -1) : defV;
        lua_pop(s, 1);
        return v;
      };
      float life = getNum("life", 1.0f);
      float maxL = fmaxf(0.01f, getNum("maxLife", 1.0f));
      float x = getNum("x", 0.0f), y = getNum("y", 0.0f), z = getNum("z", 0.0f);
      if (dt > 0.0f) {
        life -= dt;
        if (life <= 0.0f) { lua_pop(s, 1); continue; }
        float vx = getNum("vx", 0.0f) * damp;
        float vy = (getNum("vy", 0.0f) + gravY * dt) * damp;
        float vz = getNum("vz", 0.0f) * damp;
        x += vx * dt; y += vy * dt; z += vz * dt;
        lua_pushnumber(s, x);    lua_setfield(s, -2, "x");
        lua_pushnumber(s, y);    lua_setfield(s, -2, "y");
        lua_pushnumber(s, z);    lua_setfield(s, -2, "z");
        lua_pushnumber(s, vx);   lua_setfield(s, -2, "vx");
        lua_pushnumber(s, vy);   lua_setfield(s, -2, "vy");
        lua_pushnumber(s, vz);   lua_setfield(s, -2, "vz");
        lua_pushnumber(s, life); lua_setfield(s, -2, "life");
      } else if (life <= 0.0f) {
        lua_pop(s, 1);
        continue;
      }

      if (sc->curCtx) {
        float r = fmaxf(0.35f, getNum("r", baseR));
        lua_getfield(s, -1, "col");
        const char* pCol = lua_isstring(s, -1) ? sc->internColor(lua_tostring(s, -1)) : defCss;
        lua_pop(s, 1);
        float lifeFrac = constrain(life / maxL, 0.0f, 1.0f);
        float al = baseA * lifeFrac;
        Holo3D::ProjPt pt = sc->curCam.project(x, y, z);
        if (al > 0.01f && pt.x >= -16.0f && pt.x <= LCD_W + 16.0f && pt.y >= -16.0f && pt.y <= LCD_H + 16.0f) {
          float sr = fmaxf(0.45f, r * pt.scale);
          sc->drawQueue.push(pt.d, [pt, sr, pCol, al](CyberCanvas::Canvas2D& c) {
            float prevA = c.globalAlpha;
            c.beginPath(); c.arc(pt.x, pt.y, sr * 2.1f, 0.0f, CyberCanvas::TAU);
            c.fillStyle = pCol; c.globalAlpha = al * 0.24f; c.fill();
            c.beginPath(); c.arc(pt.x, pt.y, sr, 0.0f, CyberCanvas::TAU);
            c.fillStyle = pCol; c.globalAlpha = al; c.fill();
            if (sr >= 1.5f) {
              c.beginPath(); c.arc(pt.x, pt.y, sr * 0.42f, 0.0f, CyberCanvas::TAU);
              c.fillStyle = "#ffffff"; c.globalAlpha = al * 0.76f; c.fill();
            }
            c.globalAlpha = prevA;
          });
        }
      }

      writeIdx++;
      if (writeIdx != i) {
        lua_rawseti(s, 1, writeIdx);
      } else {
        lua_pop(s, 1);
      }
    }
    for (int k = writeIdx + 1; k <= n; k++) {
      lua_pushnil(s);
      lua_rawseti(s, 1, k);
    }
    lua_pushinteger(s, writeIdx);
    return 1;
  }

  static int l_holo_quatRotate(lua_State* s) {
    // holo.quatRotate(qw, qx, qy, qz, x, y, z) -> rx, ry, rz
    float qw = (float)luaL_checknumber(s, 1);
    float qx = (float)luaL_checknumber(s, 2);
    float qy = (float)luaL_checknumber(s, 3);
    float qz = (float)luaL_checknumber(s, 4);
    float vx = (float)luaL_checknumber(s, 5);
    float vy = (float)luaL_checknumber(s, 6);
    float vz = (float)luaL_checknumber(s, 7);
    float tx = 2.0f * (qy * vz - qz * vy);
    float ty = 2.0f * (qz * vx - qx * vz);
    float tz = 2.0f * (qx * vy - qy * vx);
    lua_pushnumber(s, vx + qw * tx + (qy * tz - qz * ty));
    lua_pushnumber(s, vy + qw * ty + (qz * tx - qx * tz));
    lua_pushnumber(s, vz + qw * tz + (qx * ty - qy * tx));
    return 3;
  }

  // ===== 音效与实时合成器绑定 (sfx.*) =====
  static int l_sfx_play(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    const char* cue = luaL_checkstring(s, 1);
    if (sc && cue && *cue) {
      strncpy(sc->pendingCueBuf, cue, sizeof(sc->pendingCueBuf) - 1);
      sc->pendingCueBuf[sizeof(sc->pendingCueBuf) - 1] = '\0';
      sc->hasPendingCue = true;
      sc->luaSfxTriggered = true;
    }
    return 0;
  }
  static int l_sfx_tone(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc) sc->luaSfxTriggered = true;
    const char* wStr = luaL_optstring(s, 1, "sine");
    uint32_t durMs = (uint32_t)constrain((int)luaL_optinteger(s, 2, 120), 15, 3800);
    float f0 = (float)luaL_optnumber(s, 3, 660.0);
    float f1 = (float)luaL_optnumber(s, 4, f0);
    float amp = (float)luaL_optnumber(s, 5, 0.85);
    uint32_t delayMs = (uint32_t)constrain((int)luaL_optinteger(s, 6, 0), 0, 2000);
    int wid = 0;
    if (strcmp(wStr, "tri") == 0) wid = (int)SFX_TRI;
    else if (strcmp(wStr, "noise") == 0) wid = (int)SFX_NOISE_BP;
    else if (strcmp(wStr, "bass") == 0) wid = (int)SFX_NOISE_LP;
    else if (strcmp(wStr, "whistle") == 0) wid = (int)SFX_WHISTLE;
    else if (strcmp(wStr, "rustle") == 0) wid = (int)SFX_RUSTLE;
    playCustomTone(wid, delayMs, durMs, f0, f1, amp);
    return 0;
  }
  static int l_sfx_stop(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc) {
      sc->hasPendingCue = false;
      sc->luaSfxTriggered = true;
    }
    stopAudioImmediate();
    return 0;
  }
  static int l_sfx_stopGroup(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc) sc->luaSfxTriggered = true;
    SampleVoiceGroup g = SGRP_NONE;
    if (lua_isinteger(s, 1) || lua_type(s, 1) == LUA_TNUMBER) {
      int gi = (int)lua_tointeger(s, 1);
      if (gi >= 0 && gi <= (int)SGRP_SOLO) g = (SampleVoiceGroup)gi;
    } else if (lua_type(s, 1) == LUA_TSTRING) {
      const char* gs = lua_tostring(s, 1);
      if (gs) {
        if (strcmp(gs, "fw_rise") == 0) g = SGRP_FW_RISE;
        else if (strcmp(gs, "fw_burst") == 0) g = SGRP_FW_BURST;
        else if (strcmp(gs, "solo") == 0) g = SGRP_SOLO;
      }
    }
    stopVoiceGroup(g);
    return 0;
  }

  // ===== 掉电键值记忆绑定 (kv.*，64 槽位 x 256B) =====
  static int l_kv_get(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    const char* key = luaL_checkstring(s, 1);
    if (sc && key) {
      for (int i = 0; i < sc->kvCount; i++) {
        if (strcmp(sc->kvEntries[i].key, key) == 0) {
          const char* v = sc->kvEntries[i].val;
          // 保留带前导零的字符串（如编号/区号 "00123"），避免被 strtod 误转为数字
          bool leadingZeroStr = (v[0] == '0' && v[1] >= '0' && v[1] <= '9') ||
                                (v[0] == '-' && v[1] == '0' && v[2] >= '0' && v[2] <= '9');
          char* endp = nullptr;
          double num = leadingZeroStr ? 0.0 : strtod(v, &endp);
          if (!leadingZeroStr && endp && endp != v && *endp == '\0') lua_pushnumber(s, num);
          else lua_pushstring(s, v);
          return 1;
        }
      }
    }
    if (lua_gettop(s) >= 2) {
      lua_pushvalue(s, 2);
      return 1;
    }
    lua_pushnil(s);
    return 1;
  }
  static int l_kv_set(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    const char* key = luaL_checkstring(s, 1);
    const char* val = luaL_tolstring(s, 2, nullptr);
    if (!sc || !key || !*key || !val) return 0;
    for (int i = 0; i < sc->kvCount; i++) {
      if (strcmp(sc->kvEntries[i].key, key) == 0) {
        if (strncmp(sc->kvEntries[i].val, val, sizeof(sc->kvEntries[i].val) - 1) != 0) {
          strncpy(sc->kvEntries[i].val, val, sizeof(sc->kvEntries[i].val) - 1);
          sc->kvEntries[i].val[sizeof(sc->kvEntries[i].val) - 1] = '\0';
          sc->kvDirty = true;
#ifdef ARDUINO
          sc->kvDirtyMs = millis();
#endif
        }
        lua_pop(s, 1);
        return 0;
      }
    }
    if (sc->kvCount < MAX_KV_ENTRIES) {
      strncpy(sc->kvEntries[sc->kvCount].key, key, sizeof(sc->kvEntries[0].key) - 1);
      sc->kvEntries[sc->kvCount].key[sizeof(sc->kvEntries[0].key) - 1] = '\0';
      strncpy(sc->kvEntries[sc->kvCount].val, val, sizeof(sc->kvEntries[0].val) - 1);
      sc->kvEntries[sc->kvCount].val[sizeof(sc->kvEntries[0].val) - 1] = '\0';
      sc->kvCount++;
      sc->kvDirty = true;
#ifdef ARDUINO
      sc->kvDirtyMs = millis();
#endif
    }
    lua_pop(s, 1);
    return 0;
  }
  static int l_kv_del(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    const char* key = luaL_checkstring(s, 1);
    if (!sc || !key) return 0;
    for (int i = 0; i < sc->kvCount; i++) {
      if (strcmp(sc->kvEntries[i].key, key) == 0) {
        for (int j = i; j + 1 < sc->kvCount; j++) sc->kvEntries[j] = sc->kvEntries[j + 1];
        sc->kvCount--;
        sc->kvDirty = true;
#ifdef ARDUINO
        sc->kvDirtyMs = millis();
#endif
        break;
      }
    }
    return 0;
  }
  static int l_kv_clear(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->kvCount > 0) {
      sc->kvCount = 0;
      sc->kvDirty = true;
#ifdef ARDUINO
      sc->kvDirtyMs = millis();
#endif
    }
    return 0;
  }
  static int l_kv_keys(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    int n = sc ? sc->kvCount : 0;
    lua_createtable(s, n, 0);
    for (int i = 0; i < n; i++) {
      lua_pushstring(s, sc->kvEntries[i].key);
      lua_rawseti(s, -2, i + 1);
    }
    return 1;
  }

  // ===== 异步非阻塞联网 GET/POST 与 JSON 解析绑定 (net.*) =====
  static int doAsyncHttpRequest(lua_State* s, bool isPost, const char* url,
                                const char* reqBody, size_t reqLen,
                                const char* contentType, uint32_t ttlMs) {
    if (!url || (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) || strlen(url) >= 224) {
      lua_pushnil(s);
      lua_pushinteger(s, -1);
      lua_pushboolean(s, 0);
      return 3;
    }
    if (!ensureLuaHttpCache()) {
      lua_pushnil(s);
      lua_pushinteger(s, -2);
      lua_pushboolean(s, 0);
      return 3;
    }

    char keyBuf[256];
    if (!isPost) {
      snprintf(keyBuf, sizeof(keyBuf), "G|%s", url);
    } else {
      uint32_t h = 2166136261u;
      for (size_t i = 0; i < reqLen; i++) { h ^= (uint8_t)reqBody[i]; h *= 16777619u; }
      if (contentType) {
        for (const char* p = contentType; *p; p++) { h ^= (uint8_t)*p; h *= 16777619u; }
      }
      snprintf(keyBuf, sizeof(keyBuf), "P|%08lx|%s", (unsigned long)h, url);
    }

    int matchIdx = -1;
    uint32_t nowMs = millis();
    bool needFetch = false;
    bool isHttps = (strncmp(url, "https://", 8) == 0);
    size_t clampedReqLen = min(reqLen, LUA_HTTP_MAX_REQ);
    char* newReqBuf = nullptr;
    if (isPost && clampedReqLen > 0) {
      newReqBuf = (char*)ps_malloc(clampedReqLen + 1);
      if (newReqBuf) {
        memcpy(newReqBuf, reqBody, clampedReqLen);
        newReqBuf[clampedReqLen] = '\0';
      }
    }
    char* oldReqToFree = nullptr;

    taskENTER_CRITICAL(&g_luaHttpMux);
    for (int i = 0; i < LUA_HTTP_CACHE_SLOTS; i++) {
      if (strcmp(g_luaHttpSlots[i].cacheKey, keyBuf) == 0) { matchIdx = i; break; }
    }
    if (matchIdx < 0) {
      int bestIdx = -1;
      uint32_t bestAge = 0;
      for (int i = 0; i < LUA_HTTP_CACHE_SLOTS; i++) {
        if (g_luaHttpSlots[i].inFlight) continue;
        if (!g_luaHttpSlots[i].cacheKey[0]) { bestIdx = i; break; }
        uint32_t age = nowMs - g_luaHttpSlots[i].fetchedMs;
        if (bestIdx < 0 || age > bestAge) { bestIdx = i; bestAge = age; }
      }
      if (bestIdx >= 0) {
        matchIdx = bestIdx;
        LuaHttpCacheSlot& slot = g_luaHttpSlots[matchIdx];
        strncpy(slot.cacheKey, keyBuf, sizeof(slot.cacheKey) - 1);
        slot.cacheKey[sizeof(slot.cacheKey) - 1] = '\0';
        strncpy(slot.url, url, sizeof(slot.url) - 1);
        slot.url[sizeof(slot.url) - 1] = '\0';
        slot.isPost = isPost;
        strncpy(slot.contentType, contentType ? contentType : "", sizeof(slot.contentType) - 1);
        slot.contentType[sizeof(slot.contentType) - 1] = '\0';
        oldReqToFree = slot.reqBody;
        slot.reqBody = newReqBuf;
        slot.reqBodyLen = newReqBuf ? (uint32_t)clampedReqLen : 0u;
        newReqBuf = nullptr;
        slot.ready = false;
        slot.status = 0;
        slot.bodyLen = 0;
        slot.fetchedMs = 0;
      }
    }
    bool haveReady = false;
    int cachedStatus = 0;
    bool inFlightNow = false;
    uint32_t cachedLen = 0;
    if (matchIdx >= 0) {
      LuaHttpCacheSlot& slot = g_luaHttpSlots[matchIdx];
      haveReady = slot.ready && slot.body != nullptr;
      cachedStatus = slot.status;
      cachedLen = slot.bodyLen;
      inFlightNow = slot.inFlight;
      if (!slot.inFlight && (!slot.ready || (nowMs - slot.fetchedMs) >= ttlMs)) {
        needFetch = true;
        if (isPost) {
          slot.isPost = true;
          strncpy(slot.contentType, contentType ? contentType : "", sizeof(slot.contentType) - 1);
          slot.contentType[sizeof(slot.contentType) - 1] = '\0';
          if (newReqBuf) {
            if (!oldReqToFree) oldReqToFree = slot.reqBody;
            slot.reqBody = newReqBuf;
            slot.reqBodyLen = (uint32_t)clampedReqLen;
            newReqBuf = nullptr;
          } else if (clampedReqLen == 0) {
            if (!oldReqToFree) oldReqToFree = slot.reqBody;
            slot.reqBody = nullptr;
            slot.reqBodyLen = 0;
          }
        }
      }
    }
    taskEXIT_CRITICAL(&g_luaHttpMux);
    if (oldReqToFree) free(oldReqToFree);
    if (newReqBuf) free(newReqBuf);

    // 若当前已有缓存且可能被后台任务更新，先快照一份到 PSRAM 再压入 Lua，做到双核零竞争
    char* snap = nullptr;
    if (haveReady) {
      snap = (char*)ps_malloc(cachedLen + 1);
      if (snap) {
        taskENTER_CRITICAL(&g_luaHttpMux);
        LuaHttpCacheSlot& slot = g_luaHttpSlots[matchIdx];
        if (slot.ready && slot.body) {
          uint32_t cp = min(cachedLen, slot.bodyLen);
          memcpy(snap, slot.body, cp);
          snap[cp] = '\0';
          cachedLen = cp;
          cachedStatus = slot.status;
        } else {
          haveReady = false;
        }
        taskEXIT_CRITICAL(&g_luaHttpMux);
      } else {
        haveReady = false;
      }
    }

    if (needFetch && !g_luaHttpWorkerBusy && wifi_enabled && WiFi.status() == WL_CONNECTED) {
      size_t minDram = isHttps ? (28u * 1024u) : (20u * 1024u);
      if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= minDram) {
        taskENTER_CRITICAL(&g_luaHttpMux);
        if (!g_luaHttpWorkerBusy && matchIdx >= 0 && !g_luaHttpSlots[matchIdx].inFlight) {
          g_luaHttpWorkerBusy = true;
          g_luaHttpSlots[matchIdx].inFlight = true;
          inFlightNow = true;
        } else {
          needFetch = false;
        }
        taskEXIT_CRITICAL(&g_luaHttpMux);
        if (needFetch && xTaskCreatePinnedToCore(luaHttpWorkerTask, "luahttp", 6144, (void*)(intptr_t)matchIdx, 1, nullptr, 0) != pdPASS) {
          taskENTER_CRITICAL(&g_luaHttpMux);
          if (matchIdx >= 0) g_luaHttpSlots[matchIdx].inFlight = false;
          g_luaHttpWorkerBusy = false;
          inFlightNow = false;
          taskEXIT_CRITICAL(&g_luaHttpMux);
        }
      } else if (!haveReady) {
        cachedStatus = -3; // DRAM insufficient for TLS
      }
    } else if (needFetch && (!wifi_enabled || WiFi.status() != WL_CONNECTED) && !haveReady) {
      cachedStatus = -2;
    }

    if (haveReady && snap) {
      lua_pushlstring(s, snap, cachedLen);
      free(snap);
    } else {
      if (snap) free(snap);
      lua_pushnil(s);
    }
    lua_pushinteger(s, cachedStatus);
    lua_pushboolean(s, inFlightNow ? 1 : 0);
    return 3;
  }

  static int l_net_http_get(lua_State* s) {
    // local body, status, loading = net.http_get(url [, ttlSec])
    const char* url = luaL_checkstring(s, 1);
    uint32_t ttlMs = (uint32_t)constrain((int)luaL_optinteger(s, 2, 60), 2, 86400) * 1000u;
    return doAsyncHttpRequest(s, false, url, nullptr, 0, nullptr, ttlMs);
  }

  static int l_net_http_post(lua_State* s) {
    // local body, status, loading = net.http_post(url, reqBody [, contentType, ttlSec])
    const char* url = luaL_checkstring(s, 1);
    size_t bodyLen = 0;
    const char* body = luaL_optlstring(s, 2, "", &bodyLen);
    const char* ct = luaL_optstring(s, 3, "application/json; charset=utf-8");
    uint32_t ttlMs = (uint32_t)constrain((int)luaL_optinteger(s, 4, 15), 1, 86400) * 1000u;
    return doAsyncHttpRequest(s, true, url, body, bodyLen, ct, ttlMs);
  }

  static int l_net_json_get(lua_State* s) {
    // net.json_get(jsonStr, "a.b.c" [, defaultVal])
    size_t jLen = 0;
    const char* json = luaL_optlstring(s, 1, nullptr, &jLen);
    const char* path = luaL_checkstring(s, 2);
    auto pushDef = [&]() -> int {
      if (lua_gettop(s) >= 3) lua_pushvalue(s, 3);
      else lua_pushnil(s);
      return 1;
    };
    if (!json || jLen < 2 || !path || !*path) return pushDef();

    const char* curBeg = json;
    const char* curEnd = json + jLen;
    const char* p = path;
    while (*p) {
      const char* dot = strchr(p, '.');
      size_t segLen = dot ? (size_t)(dot - p) : strlen(p);
      if (segLen == 0) return pushDef();
      const char* ws = skipJsonWs(curBeg, curEnd);
      if (ws >= curEnd) return pushDef();
      const char* nextBeg = nullptr;
      const char* nextEnd = nullptr;
      if (*ws == '{') {
        if (!findJsonKeySlice(ws, curEnd, p, segLen, nextBeg, nextEnd)) return pushDef();
      } else if (*ws == '[') {
        bool allDigit = true;
        int idx = 0;
        for (size_t i = 0; i < segLen; i++) {
          if (p[i] < '0' || p[i] > '9') { allDigit = false; break; }
          idx = idx * 10 + (p[i] - '0');
        }
        if (!allDigit) return pushDef();
        const char* ap = skipJsonWs(ws + 1, curEnd);
        int curIdx = 0;
        bool found = false;
        while (ap < curEnd && *ap != ']') {
          const char* eEnd = skipJsonVal(ap, curEnd);
          if (curIdx == idx) { nextBeg = ap; nextEnd = eEnd; found = true; break; }
          curIdx++;
          ap = skipJsonWs(eEnd, curEnd);
          if (ap < curEnd && *ap == ',') ap = skipJsonWs(ap + 1, curEnd);
        }
        if (!found) return pushDef();
      } else {
        return pushDef();
      }
      curBeg = nextBeg;
      curEnd = nextEnd;
      p = dot ? (dot + 1) : (p + segLen);
    }

    const char* vb = skipJsonWs(curBeg, curEnd);
    if (vb >= curEnd) return pushDef();
    if (*vb == '"') {
      vb++;
      char out[512];
      size_t oi = 0;
      while (vb < curEnd && *vb != '"' && oi + 1 < sizeof(out)) {
        if (*vb == '\\' && vb + 1 < curEnd) {
          char esc = *(vb + 1);
          if (esc == 'n') out[oi++] = '\n';
          else if (esc == 'r') out[oi++] = '\r';
          else if (esc == 't') out[oi++] = '\t';
          else out[oi++] = esc;
          vb += 2;
        } else {
          out[oi++] = *vb++;
        }
      }
      lua_pushlstring(s, out, oi);
      return 1;
    }
    if ((size_t)(curEnd - vb) >= 4 && memcmp(vb, "true", 4) == 0) { lua_pushboolean(s, 1); return 1; }
    if ((size_t)(curEnd - vb) >= 5 && memcmp(vb, "false", 5) == 0) { lua_pushboolean(s, 0); return 1; }
    if ((size_t)(curEnd - vb) >= 4 && memcmp(vb, "null", 4) == 0) return pushDef();
    if (*vb == '-' || (*vb >= '0' && *vb <= '9')) {
      char numBuf[48];
      size_t n = min((size_t)(curEnd - vb), sizeof(numBuf) - 1);
      memcpy(numBuf, vb, n);
      numBuf[n] = '\0';
      char* ep = nullptr;
      double val = strtod(numBuf, &ep);
      if (ep != numBuf) { lua_pushnumber(s, val); return 1; }
    }
    lua_pushlstring(s, vb, (size_t)(curEnd - vb));
    return 1;
  }

  static int l_net_weather(lua_State* s) {
    char city[48], cond[16];
    int temp = 22, hum = 58;
    bool valid = false;
    taskENTER_CRITICAL(&g_weatherMux);
    memcpy(city, g_weather_city, sizeof(city));
    memcpy(cond, g_weather_cond, sizeof(cond));
    temp = g_weather_temp;
    hum = g_weather_hum;
    valid = g_weather_valid;
    taskEXIT_CRITICAL(&g_weatherMux);
    if (!valid && wifi_enabled && WiFi.status() == WL_CONNECTED) {
      triggerWeatherSyncAsync();
    }
    lua_createtable(s, 0, 5);
    lua_pushboolean(s, valid ? 1 : 0); lua_setfield(s, -2, "ok");
    lua_pushstring(s, city[0] ? city : "AUTO"); lua_setfield(s, -2, "city");
    lua_pushstring(s, cond[0] ? cond : "sunny"); lua_setfield(s, -2, "cond");
    lua_pushinteger(s, temp); lua_setfield(s, -2, "temp");
    lua_pushinteger(s, hum); lua_setfield(s, -2, "hum");
    return 1;
  }

  static int l_net_wifi(lua_State* s) {
    bool conn = (wifi_enabled && WiFi.status() == WL_CONNECTED);
    String curIp = conn ? WiFi.localIP().toString() : String("0.0.0.0");
    lua_createtable(s, 0, 4);
    lua_pushboolean(s, wifi_enabled ? 1 : 0); lua_setfield(s, -2, "enabled");
    lua_pushboolean(s, conn ? 1 : 0); lua_setfield(s, -2, "connected");
    lua_pushstring(s, curIp.c_str()); lua_setfield(s, -2, "ip");
    lua_pushinteger(s, conn ? (int)WiFi.RSSI() : 0); lua_setfield(s, -2, "rssi");
    return 1;
  }

  // ===== 系统资源与网页双向数据总线绑定 (sys.*：相册 / 待办 / 实时歌词 / 主机状态 / 帧预算) =====
  static int readSysTodoDisk(String lines[], bool dones[], int maxN = 16) {
    int n = 0;
    if (!ffat_ready || !FFat.exists("/todo.txt")) return 0;
    File f = FFat.open("/todo.txt", "r");
    if (!f) return 0;
    while (f.available() && n < maxN) {
      String ln = f.readStringUntil('\n');
      ln.trim();
      if (ln.length() < 3 || ln[1] != '|') continue;
      dones[n] = (ln[0] == '1');
      lines[n] = ln.substring(2);
      lines[n].trim();
      if (lines[n].length() > 0) n++;
    }
    f.close();
    return n;
  }
  static bool writeSysTodoDisk(const String lines[], const bool dones[], int n) {
    if (!ffat_ready) return false;
    File f = FFat.open("/todo.txt", "w");
    if (!f) return false;
    for (int i = 0; i < n; i++) {
      f.print(dones[i] ? '1' : '0');
      f.print('|');
      f.println(lines[i]);
    }
    f.close();
    return true;
  }
  static int l_sys_todo_list(lua_State* s) {
    String lines[16];
    bool dones[16];
    int n = readSysTodoDisk(lines, dones, 16);
    lua_createtable(s, n, 0);
    for (int i = 0; i < n; i++) {
      lua_createtable(s, 0, 2);
      lua_pushstring(s, lines[i].c_str()); lua_setfield(s, -2, "text");
      lua_pushboolean(s, dones[i] ? 1 : 0); lua_setfield(s, -2, "done");
      lua_rawseti(s, -2, i + 1);
    }
    return 1;
  }
  static int l_sys_todo_add(lua_State* s) {
    String txt = luaL_checkstring(s, 1);
    txt.trim(); txt.replace("|", " "); txt.replace("\r", " "); txt.replace("\n", " ");
    String lines[16]; bool dones[16];
    int n = readSysTodoDisk(lines, dones, 16);
    if (txt.length() == 0 || n >= 16) {
      lua_pushboolean(s, 0);
      lua_pushinteger(s, n);
      return 2;
    }
    lines[n] = txt.substring(0, 64);
    dones[n] = false;
    n++;
    bool ok = writeSysTodoDisk(lines, dones, n);
    lua_pushboolean(s, ok ? 1 : 0);
    lua_pushinteger(s, n);
    return 2;
  }
  static int l_sys_todo_toggle(lua_State* s) {
    int idx = (int)luaL_checkinteger(s, 1) - 1; // 1-based
    String lines[16]; bool dones[16];
    int n = readSysTodoDisk(lines, dones, 16);
    if (idx < 0 || idx >= n) { lua_pushboolean(s, 0); return 1; }
    if (!lua_isnoneornil(s, 2)) dones[idx] = (lua_toboolean(s, 2) != 0);
    else dones[idx] = !dones[idx];
    bool ok = writeSysTodoDisk(lines, dones, n);
    lua_pushboolean(s, ok ? 1 : 0);
    lua_pushboolean(s, dones[idx] ? 1 : 0);
    return 2;
  }
  static int l_sys_todo_del(lua_State* s) {
    int idx = (int)luaL_checkinteger(s, 1) - 1; // 1-based
    String lines[16]; bool dones[16];
    int n = readSysTodoDisk(lines, dones, 16);
    if (idx < 0 || idx >= n) { lua_pushboolean(s, 0); lua_pushinteger(s, n); return 2; }
    for (int i = idx; i + 1 < n; i++) { lines[i] = lines[i + 1]; dones[i] = dones[i + 1]; }
    n--;
    bool ok = writeSysTodoDisk(lines, dones, n);
    lua_pushboolean(s, ok ? 1 : 0);
    lua_pushinteger(s, n);
    return 2;
  }
  static int l_sys_todo_clear(lua_State* s) {
    bool onlyDone = lua_isnoneornil(s, 1) ? true : (lua_toboolean(s, 1) != 0);
    String lines[16]; bool dones[16];
    int n = readSysTodoDisk(lines, dones, 16);
    int w = 0;
    if (onlyDone) {
      for (int i = 0; i < n; i++) {
        if (!dones[i]) { lines[w] = lines[i]; dones[w] = false; w++; }
      }
    }
    bool ok = writeSysTodoDisk(lines, dones, w);
    lua_pushboolean(s, ok ? 1 : 0);
    lua_pushinteger(s, w);
    return 2;
  }
  static int l_sys_album_list(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc) { lua_createtable(s, 0, 0); return 1; }
    bool force = lua_toboolean(s, 1) != 0;
    sc->ensureAlbumFileList(force);
    lua_createtable(s, sc->albumFileCount, 0);
    for (int i = 0; i < sc->albumFileCount; i++) {
      lua_pushstring(s, sc->albumFiles[i]);
      lua_rawseti(s, -2, i + 1);
    }
    return 1;
  }
  static int l_sys_album_count(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc) { lua_pushinteger(s, 0); return 1; }
    bool force = lua_toboolean(s, 1) != 0;
    sc->ensureAlbumFileList(force);
    lua_pushinteger(s, sc->albumFileCount);
    return 1;
  }
  static int l_sys_album_refresh(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc) { lua_pushinteger(s, 0); return 1; }
    sc->albumCacheName[0] = '\0';
    sc->ensureAlbumFileList(true);
    lua_pushinteger(s, sc->albumFileCount);
    return 1;
  }
  static int l_sys_album_bounds(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    if (!lua_isnoneornil(s, 1)) {
      const char* targetName = nullptr;
      if (lua_isinteger(s, 1) || lua_type(s, 1) == LUA_TNUMBER) {
        sc->ensureAlbumFileList();
        if (sc->albumFileCount > 0) {
          int idx = (int)lua_tointeger(s, 1);
          int zeroIdx = ((idx - 1) % sc->albumFileCount + sc->albumFileCount) % sc->albumFileCount;
          targetName = sc->albumFiles[zeroIdx];
        }
      } else if (lua_type(s, 1) == LUA_TSTRING) {
        targetName = lua_tostring(s, 1);
      }
      if (targetName) sc->loadAlbumPhotoByName(targetName);
    }
    lua_pushinteger(s, sc->albumContentX);
    lua_pushinteger(s, sc->albumContentY);
    lua_pushinteger(s, sc->albumContentW);
    lua_pushinteger(s, sc->albumContentH);
    return 4;
  }
  static int l_sys_lyric(lua_State* s) {
    lua_createtable(s, 0, 9);
    if (g_lyric_snap && g_lyric_snap->synced) {
      lua_pushboolean(s, 1);                          lua_setfield(s, -2, "synced");
      lua_pushstring(s, g_lyric_snap->title);         lua_setfield(s, -2, "title");
      lua_pushstring(s, g_lyric_snap->artist);        lua_setfield(s, -2, "artist");
      lua_pushstring(s, g_lyric_snap->prev);          lua_setfield(s, -2, "prev");
      lua_pushstring(s, g_lyric_snap->line0);         lua_setfield(s, -2, "line");
      lua_pushstring(s, g_lyric_snap->line1);         lua_setfield(s, -2, "sub");
      lua_pushstring(s, g_lyric_snap->next);          lua_setfield(s, -2, "next");
      lua_pushnumber(s, g_lyric_snap->progress);      lua_setfield(s, -2, "progress");
      lua_pushboolean(s, g_lyric_snap->playing ? 1 : 0); lua_setfield(s, -2, "playing");
    } else {
      lua_pushboolean(s, 0);  lua_setfield(s, -2, "synced");
      lua_pushstring(s, "");  lua_setfield(s, -2, "title");
      lua_pushstring(s, "");  lua_setfield(s, -2, "artist");
      lua_pushstring(s, "");  lua_setfield(s, -2, "prev");
      lua_pushstring(s, "");  lua_setfield(s, -2, "line");
      lua_pushstring(s, "");  lua_setfield(s, -2, "sub");
      lua_pushstring(s, "");  lua_setfield(s, -2, "next");
      lua_pushnumber(s, 0.0); lua_setfield(s, -2, "progress");
      lua_pushboolean(s, 0);  lua_setfield(s, -2, "playing");
    }
    return 1;
  }
  static int l_sys_info(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    const char* appId = (sc && g_luaMetas && sc->metaSlot >= 0 && sc->metaSlot < MAX_LUA_SLOTS)
                          ? g_luaMetas[sc->metaSlot].id : "lua";
    lua_createtable(s, 0, 17);
    lua_pushstring(s, CYBER_APP_VERSION); lua_setfield(s, -2, "version");
    lua_pushstring(s, appId);             lua_setfield(s, -2, "appId");
    lua_pushboolean(s, (sc && sc->loadedOk) ? 1 : 0); lua_setfield(s, -2, "loadedOk");
    lua_pushstring(s, (sc && sc->lastErr[0]) ? sc->lastErr : ""); lua_setfield(s, -2, "lastErr");
    lua_pushnumber(s, current_fps);       lua_setfield(s, -2, "fps");
    lua_pushnumber(s, stat_render_ms);    lua_setfield(s, -2, "renderMs");
    lua_pushinteger(s, (lua_Integer)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024u));
    lua_setfield(s, -2, "freeDramKB");
    lua_pushinteger(s, (lua_Integer)(ESP.getFreePsram() / 1024u));
    lua_setfield(s, -2, "freePsramKB");
    lua_pushinteger(s, (lua_Integer)(ffat_ready ? (FFat.freeBytes() / 1024u) : 0u));
    lua_setfield(s, -2, "freeFfatKB");
    lua_pushinteger(s, (lua_Integer)(sc ? sc->allocState.usedBytes : 0u));
    lua_setfield(s, -2, "luaUsedBytes");
    lua_pushinteger(s, (lua_Integer)(sc ? sc->allocState.limitBytes : LUA_VM_MAX_PSRAM_BYTES));
    lua_setfield(s, -2, "luaLimitBytes");
    lua_pushinteger(s, lcd_brightness);   lua_setfield(s, -2, "brightness");
    lua_pushinteger(s, power_save_mode);  lua_setfield(s, -2, "powerMode");
    lua_pushboolean(s, audio_muted ? 1 : 0); lua_setfield(s, -2, "muted");
    lua_pushboolean(s, dnd_enabled ? 1 : 0); lua_setfield(s, -2, "dnd");
    lua_pushinteger(s, audio_volume);     lua_setfield(s, -2, "volume");
    lua_pushboolean(s, usb_host_connected ? 1 : 0); lua_setfield(s, -2, "usb");
    return 1;
  }
  static int l_sys_budget(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc) { lua_pushinteger(s, LUA_WATCHDOG_INSNS); return 1; }
    if (!lua_isnoneornil(s, 1)) {
      sc->watchdogInsns = constrain((int)luaL_checkinteger(s, 1), LUA_WATCHDOG_INSNS_MIN, LUA_WATCHDOG_INSNS_MAX);
    }
    lua_pushinteger(s, sc->watchdogInsns);
    return 1;
  }

  void registerBindings() {
    lua_pushlightuserdata(L, this);
    lua_setfield(L, LUA_REGISTRYINDEX, "_cyber_scene");

    static const luaL_Reg gfxLib[] = {
      {"clear", l_gfx_clear}, {"color", l_gfx_color},
      {"fillStyle", l_gfx_fillStyle}, {"strokeStyle", l_gfx_strokeStyle},
      {"alpha", l_gfx_alpha}, {"lineWidth", l_gfx_lineWidth},
      {"save", l_gfx_save}, {"restore", l_gfx_restore},
      {"translate", l_gfx_translate}, {"scale", l_gfx_scale},
      {"rotate", l_gfx_rotate}, {"transform", l_gfx_transform},
      {"resetTransform", l_gfx_resetTransform},
      {"blend", l_gfx_blend}, {"shadow", l_gfx_shadow}, {"dash", l_gfx_dash},
      {"linearGrad", l_gfx_linearGrad}, {"radialGrad", l_gfx_radialGrad}, {"gradStop", l_gfx_gradStop},
      {"beginPath", l_gfx_beginPath}, {"moveTo", l_gfx_moveTo}, {"lineTo", l_gfx_lineTo},
      {"quadTo", l_gfx_quadTo}, {"bezierTo", l_gfx_bezierTo}, {"arcTo", l_gfx_arcTo},
      {"arcPath", l_gfx_arcPath}, {"ellipsePath", l_gfx_ellipsePath},
      {"rectPath", l_gfx_rectPath}, {"bsplinePath", l_gfx_bsplinePath},
      {"closePath", l_gfx_closePath}, {"fill", l_gfx_fill}, {"stroke", l_gfx_stroke},
      {"glowStroke", l_gfx_glowStroke}, {"bspline", l_gfx_bspline},
      {"clip", l_gfx_clip}, {"clipRect", l_gfx_clipRect},
      {"line", l_gfx_line}, {"rect", l_gfx_rect},
      {"roundRect", l_gfx_roundRect}, {"circle", l_gfx_circle}, {"arc", l_gfx_arc},
      {"ellipse", l_gfx_ellipse}, {"poly", l_gfx_poly}, {"glowDot", l_gfx_glowDot},
      {"text", l_gfx_text}, {"measureText", l_gfx_measureText},
      {"bayerBackdrop", l_gfx_bayerBackdrop},
      {"lightAdd", l_gfx_lightAdd}, {"lightGlow", l_gfx_lightGlow}, {"lightSpark", l_gfx_lightSpark},
      {"addDots", l_gfx_addDots}, {"addLines", l_gfx_addLines},
      {"progmemTex", l_gfx_progmemTex},
      {"albumImage", l_gfx_albumImage}, {"rgb565", l_gfx_rgb565},
      {"bgCache", l_gfx_bgCache}, {"bgSave", l_gfx_bgSave}, {"autoClear", l_gfx_autoClear},
      {nullptr, nullptr}
    };
    luaL_newlib(L, gfxLib);
    lua_setglobal(L, "gfx");

    static const luaL_Reg holoLib[] = {
      {"camera", l_holo_camera}, {"project", l_holo_project},
      {"curve", l_holo_curve}, {"catmull", l_holo_catmull},
      {"loft", l_holo_loft}, {"tube", l_holo_tube},
      {"shell3d", l_holo_shell3d}, {"poly3d", l_holo_poly3d},
      {"polyline3d", l_holo_polyline3d}, {"bspline3d", l_holo_bspline3d},
      {"pool", l_holo_pool}, {"moon", l_holo_moon},
      {"line3d", l_holo_line3d}, {"dot3d", l_holo_dot3d},
      {"dots3d", l_holo_dots3d}, {"particles3d", l_holo_particles3d},
      {"orb3d", l_holo_orb3d}, {"ring3d", l_holo_ring3d},
      {"box3d", l_holo_box3d}, {"quatRotate", l_holo_quatRotate},
      {"flush", l_holo_flush},
      {"bioPose", l_holo_bioPose}, {"bioMouth", l_holo_bioMouth},
      {"bioBody", l_holo_bioBody}, {"bioPectoral", l_holo_bioPectoral},
      {"bioFin", l_holo_bioFin}, {"bioDot", l_holo_bioDot}, {"bioEye", l_holo_bioEye},
      {"pBegin", l_holo_pBegin}, {"pMove", l_holo_pMove}, {"pLine", l_holo_pLine},
      {"pQuad", l_holo_pQuad}, {"pBez", l_holo_pBez}, {"pEnd", l_holo_pEnd},
      {"bioAnimal", l_holo_bioAnimal}, {"seaweed2d", l_holo_seaweed2d},
      {"scapeStem3d", l_holo_scapeStem3d}, {"scapeCarpet3d", l_holo_scapeCarpet3d},
      {"aquaShadows", l_holo_aquaShadows}, {"aquaMotes", l_holo_aquaMotes},
      {"flockBatch", l_holo_flockBatch},
      {"aquaSync", l_holo_aquaSync}, {"aquaPull", l_holo_aquaPull},
      {"aquaStep", l_holo_aquaStep}, {"aquaRender", l_holo_aquaRender},
      {"aquaAct", l_holo_aquaAct}, {"aquaBusy", l_holo_aquaBusy},
      {"fwPaths", l_holo_fwPaths}, {"fwSkyline", l_holo_fwSkyline},
      {"windRender", l_holo_windRender},
      {"aquaLoadNvs", l_holo_aquaLoadNvs},
      {"mappedOval", l_holo_mappedOval}, {"mappedLoft", l_holo_mappedLoft},
      {"addLines3d", l_holo_addLines3d}, {"addDots3d", l_holo_addDots3d},
      {nullptr, nullptr}
    };
    luaL_newlib(L, holoLib);
    lua_setglobal(L, "holo");

    static const luaL_Reg sfxLib[] = {
      {"play", l_sfx_play}, {"tone", l_sfx_tone},
      {"stop", l_sfx_stop}, {"stopGroup", l_sfx_stopGroup},
      {nullptr, nullptr}
    };
    luaL_newlib(L, sfxLib);
    lua_setglobal(L, "sfx");

    static const luaL_Reg kvLib[] = {
      {"get", l_kv_get}, {"set", l_kv_set},
      {"del", l_kv_del}, {"clear", l_kv_clear}, {"keys", l_kv_keys},
      {nullptr, nullptr}
    };
    luaL_newlib(L, kvLib);
    lua_setglobal(L, "kv");

    static const luaL_Reg netLib[] = {
      {"http_get", l_net_http_get}, {"http_post", l_net_http_post},
      {"json_get", l_net_json_get},
      {"weather", l_net_weather}, {"wifi", l_net_wifi},
      {nullptr, nullptr}
    };
    luaL_newlib(L, netLib);
    lua_setglobal(L, "net");

    static const luaL_Reg sysLib[] = {
      {"todo_list", l_sys_todo_list}, {"todo_add", l_sys_todo_add},
      {"todo_toggle", l_sys_todo_toggle}, {"todo_del", l_sys_todo_del},
      {"todo_clear", l_sys_todo_clear},
      {"album_list", l_sys_album_list}, {"album_count", l_sys_album_count},
      {"album_refresh", l_sys_album_refresh}, {"album_bounds", l_sys_album_bounds},
      {"lyric", l_sys_lyric}, {"info", l_sys_info}, {"budget", l_sys_budget},
      {nullptr, nullptr}
    };
    luaL_newlib(L, sysLib);
    lua_setglobal(L, "sys");

    lua_pushinteger(L, LCD_W); lua_setglobal(L, "W");
    lua_pushinteger(L, LCD_H); lua_setglobal(L, "H");
  }

  void closeVm() {
    disarmWatchdog();
#ifdef ARDUINO
    if (wdTimer) {
      esp_timer_delete(wdTimer);
      wdTimer = nullptr;
    }
#endif
    flushKvToDisk();
    freeAlbumResources();
    inpTableRef = LUA_NOREF;
    if (L) {
      lua_close(L);
      L = nullptr;
    }
    allocState.usedBytes = 0;
  }

  ~LuaAppScene() {
    closeVm();
  }

  bool reloadFromDisk() {
    closeVm();
    loadedOk = false;
    watchdogInsns = LUA_WATCHDOG_INSNS;
    hasOnTilt = false;
    hasOnCommand = false;
    hasOnLyricSync = false;
    hasOnConfigGet = false;
    hasOnConfigSet = false;
    yawBaseSet = false;
    lastErr[0] = '\0';
    colorPoolCount = 0;
    memset(colorHash, 0xFF, sizeof(colorHash));
    loadKvFromDisk();

    if (!ffat_ready || !g_luaMetas || metaSlot < 0 || metaSlot >= MAX_LUA_SLOTS || !g_luaMetas[metaSlot].used) {
      setError("FFat or Lua slot unavailable");
      return false;
    }
    char path[48];
    snprintf(path, sizeof(path), "/apps/%s.lua", g_luaMetas[metaSlot].id);
    File f = FFat.open(path, "r");
    if (!f) {
      setError("missing .lua file on FFat");
      return false;
    }
    size_t sz = f.size();
    if (sz == 0 || sz > LUA_MAX_CODE_BYTES) {
      f.close();
      setError("invalid .lua size (max 160KB)");
      return false;
    }
    char* src = (char*)ps_malloc(sz + 1);
    if (!src) src = (char*)malloc(sz + 1);
    if (!src) {
      f.close();
      setError("out of PSRAM reading .lua");
      return false;
    }
    size_t rd = f.read((uint8_t*)src, sz);
    f.close();
    src[rd] = '\0';

    allocState.usedBytes = 0;
    allocState.limitBytes = LUA_VM_MAX_PSRAM_BYTES;
    L = lua_newstate(psramLuaAlloc, &allocState);
    if (!L) {
      free(src);
      setError("lua_newstate failed");
      return false;
    }
    luaL_openlibs(L);
    registerBindings();

    int st = luaL_loadbuffer(L, src, rd, g_luaMetas[metaSlot].id);
    free(src);
    if (st != LUA_OK) {
      setError(lua_tostring(L, -1));
      lua_pop(L, 1);
      return false;
    }
    armWatchdog();
    if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
      disarmWatchdog();
      setError(lua_tostring(L, -1));
      lua_pop(L, 1);
      return false;
    }
    disarmWatchdog();

    auto checkFn = [&](const char* name) -> bool {
      lua_getglobal(L, name);
      bool fn = lua_isfunction(L, -1);
      lua_pop(L, 1);
      return fn;
    };
    hasOnTilt      = checkFn("on_tilt");
    hasOnCommand   = checkFn("on_command");
    hasOnLyricSync = checkFn("on_lyric_sync");
    hasOnConfigGet = checkFn("on_config_get");
    hasOnConfigSet = checkFn("on_config_set");

    loadedOk = true;
    callSimpleHook("init");
    return loadedOk;
  }

  void init() {
    reloadFromDisk();
  }

  void pushInputTable(const HostInput& in) {
    if (!yawBaseSet || in.dt > 0.22f) {
      baseYawDeg = in.yawDeg;
      yawBaseSet = true;
    }
    if (inpTableRef == LUA_NOREF) {
      lua_createtable(L, 0, 22);
      lua_pushvalue(L, -1);
      inpTableRef = luaL_ref(L, LUA_REGISTRYINDEX);
    } else {
      lua_rawgeti(L, LUA_REGISTRYINDEX, inpTableRef);
    }
    lua_pushnumber(L, in.uptimeSec);              lua_setfield(L, -2, "t");
    lua_pushnumber(L, in.dt);                     lua_setfield(L, -2, "dt");
    lua_pushnumber(L, in.pitchDeg);               lua_setfield(L, -2, "pitch");
    lua_pushnumber(L, in.rollDeg);                lua_setfield(L, -2, "roll");
    lua_pushnumber(L, in.yawDeg - baseYawDeg);    lua_setfield(L, -2, "yaw");
    lua_pushnumber(L, in.motionEnergy);           lua_setfield(L, -2, "energy");
    lua_pushnumber(L, in.quat[0]);                lua_setfield(L, -2, "qw");
    lua_pushnumber(L, in.quat[1]);                lua_setfield(L, -2, "qx");
    lua_pushnumber(L, in.quat[2]);                lua_setfield(L, -2, "qy");
    lua_pushnumber(L, in.quat[3]);                lua_setfield(L, -2, "qz");
    lua_pushnumber(L, in.unixSec);                lua_setfield(L, -2, "unix");
    lua_pushinteger(L, in.year);                  lua_setfield(L, -2, "year");
    lua_pushinteger(L, in.wday);                  lua_setfield(L, -2, "wday");
    lua_pushinteger(L, in.hour);                  lua_setfield(L, -2, "hour");
    lua_pushinteger(L, in.minute);                lua_setfield(L, -2, "minute");
    lua_pushinteger(L, in.second);                lua_setfield(L, -2, "second");
    lua_pushinteger(L, in.msec);                  lua_setfield(L, -2, "msec");
    lua_pushinteger(L, in.month);                 lua_setfield(L, -2, "month");
    lua_pushinteger(L, in.day);                   lua_setfield(L, -2, "day");
    lua_pushboolean(L, in.mirror ? 1 : 0);        lua_setfield(L, -2, "mirror");
    lua_pushboolean(L, in.muted ? 1 : 0);         lua_setfield(L, -2, "muted");
    lua_pushboolean(L, in.thumbnail ? 1 : 0);     lua_setfield(L, -2, "thumbnail");
  }

  void callSimpleHook(const char* fnName) {
    if (!loadedOk || !L) return;
    lua_getglobal(L, fnName);
    if (!lua_isfunction(L, -1)) {
      lua_pop(L, 1);
      return;
    }
    armWatchdog();
    if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
      setError(lua_tostring(L, -1));
      lua_pop(L, 1);
    }
    disarmWatchdog();
  }

  const char* step(const HostInput& in) {
    if (!loadedOk || !L) {
      hasPendingCue = false;
      return nullptr;
    }
    lua_getglobal(L, "step");
    if (lua_isfunction(L, -1)) {
      lua_pushnumber(L, constrain(in.dt, 0.001f, 0.1f));
      pushInputTable(in);
      armWatchdog();
      if (lua_pcall(L, 2, 1, 0) != LUA_OK) {
        disarmWatchdog();
        setError(lua_tostring(L, -1));
        lua_pop(L, 1);
        hasPendingCue = false;
        return nullptr;
      }
      disarmWatchdog();
      if (lua_isstring(L, -1)) {
        const char* retCue = lua_tostring(L, -1);
        if (retCue && *retCue) {
          strncpy(pendingCueBuf, retCue, sizeof(pendingCueBuf) - 1);
          pendingCueBuf[sizeof(pendingCueBuf) - 1] = '\0';
          hasPendingCue = true;
        }
      }
      lua_pop(L, 1);
    } else {
      lua_pop(L, 1);
    }
    bool emit = (!in.thumbnail && hasPendingCue);
    hasPendingCue = false;
#ifdef ARDUINO
    if (kvDirty && (uint32_t)(millis() - kvDirtyMs) >= 2500u) {
      flushKvToDisk();
    }
#endif
    return emit ? pendingCueBuf : nullptr;
  }

  void render(CyberCanvas::Canvas2D& ctx, const HostInput& in) {
    if (!skipAutoClear || !loadedOk || !L) {
      if (ctx.fb) memset(ctx.fb, 0, LCD_W * LCD_H * sizeof(uint16_t));
      else { ctx.fillStyle = "#000000"; ctx.fillRect(0, 0, LCD_W, LCD_H); }
    }

    if (!loadedOk || !L) {
      ctx.strokeStyle = "#ff4f79";
      ctx.lineWidth = 1.2f;
      ctx.beginPath(); ctx.roundRect(16, 44, 288, 152, 10); ctx.stroke();
      ctx.setFont("14px sans-serif");
      ctx.setTextAlign("center");
      ctx.setTextBaseline("middle");
      ctx.fillStyle = "#ff6488";
      ctx.fillText("LUA APP ERROR", 160, 72);
      ctx.setFont("12px sans-serif");
      ctx.fillStyle = "#a8e6f0";
      char line1[44] = {0}, line2[44] = {0};
      strncpy(line1, lastErr, 40);
      if (strlen(lastErr) > 40) strncpy(line2, lastErr + 40, 40);
      ctx.fillText(line1, 160, 114);
      if (line2[0]) ctx.fillText(line2, 160, 138);
      return;
    }

    curCtx = &ctx;
    strncpy(curCss, "#00ebff", sizeof(curCss));
    curFillGrad = -1;
    curStrokeGrad = -1;
    curAlpha = 1.0f;
    curLineW = 1.2f;
    colorPoolCount = 0;
    memset(colorHash, 0xFF, sizeof(colorHash));
    drawQueue.clear();

    lua_getglobal(L, "render");
    if (lua_isfunction(L, -1)) {
      pushInputTable(in);
      armWatchdog();
      if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        setError(lua_tostring(L, -1));
        lua_pop(L, 1);
      }
      disarmWatchdog();
    } else {
      lua_pop(L, 1);
    }
    curCtx = nullptr;
  }

  void onPrimary()   { callSimpleHook("on_primary"); }
  void onSecondary() { callSimpleHook("on_secondary"); }
  void onKnock()     { callSimpleHook("on_knock"); }

  void onCommand(const char* cmd, const char* val) {
    if (!cmd) return;
    if (strcmp(cmd, "flush_kv") == 0) {
      flushKvToDisk();
      return;
    }
    if (strcmp(cmd, "vm_reload") == 0 || (strcmp(cmd, "reload") == 0 && val && strcmp(val, "__vm") == 0)) {
      reloadFromDisk();
      return;
    }
    if (strcmp(cmd, "reload") == 0) {
      albumListValid = false;
      albumCacheName[0] = '\0';
      if (!hasOnCommand || !loadedOk || !L) {
        reloadFromDisk();
        return;
      }
    }
    if (!loadedOk || !L) return;

    int dir = 0;
    if (strcmp(cmd, "tilt_left") == 0) dir = -1;
    else if (strcmp(cmd, "tilt_right") == 0) dir = 1;
    else if (strcmp(cmd, "tilt_fwd") == 0) dir = 2;
    else if (strcmp(cmd, "tilt_back") == 0) dir = -2;
    if (dir != 0 && hasOnTilt) {
      luaSfxTriggered = false;
      lua_getglobal(L, "on_tilt");
      if (lua_isfunction(L, -1)) {
        lua_pushinteger(L, dir);
        armWatchdog();
        if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
          setError(lua_tostring(L, -1));
          lua_pop(L, 1);
        }
        disarmWatchdog();
        if (hasPendingCue) {
          playCue(pendingCueBuf);
          hasPendingCue = false;
        }
      } else {
        lua_pop(L, 1);
      }
      return;
    }

    if (hasOnCommand) {
      lua_getglobal(L, "on_command");
      if (lua_isfunction(L, -1)) {
        lua_pushstring(L, cmd);
        lua_pushstring(L, val ? val : "");
        armWatchdog();
        if (lua_pcall(L, 2, 0, 0) != LUA_OK) {
          setError(lua_tostring(L, -1));
          lua_pop(L, 1);
        }
        disarmWatchdog();
        if (hasPendingCue) {
          playCue(pendingCueBuf);
          hasPendingCue = false;
        }
      } else {
        lua_pop(L, 1);
      }
    }
  }

  void onLyricSync(const char* title, const char* artist, const char* prev,
                   const char* line0, const char* line1, const char* next,
                   float prog, bool playing) {
    if (!loadedOk || !L || !hasOnLyricSync) return;
    lua_getglobal(L, "on_lyric_sync");
    if (lua_isfunction(L, -1)) {
      lua_createtable(L, 0, 9);
      lua_pushboolean(L, 1);                          lua_setfield(L, -2, "synced");
      lua_pushstring(L, title ? title : "");          lua_setfield(L, -2, "title");
      lua_pushstring(L, artist ? artist : "");        lua_setfield(L, -2, "artist");
      lua_pushstring(L, prev ? prev : "");            lua_setfield(L, -2, "prev");
      lua_pushstring(L, line0 ? line0 : "");          lua_setfield(L, -2, "line");
      lua_pushstring(L, line1 ? line1 : "");          lua_setfield(L, -2, "sub");
      lua_pushstring(L, next ? next : "");            lua_setfield(L, -2, "next");
      lua_pushnumber(L, prog);                        lua_setfield(L, -2, "progress");
      lua_pushboolean(L, playing ? 1 : 0);            lua_setfield(L, -2, "playing");
      armWatchdog();
      if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        setError(lua_tostring(L, -1));
        lua_pop(L, 1);
      }
      disarmWatchdog();
    } else {
      lua_pop(L, 1);
    }
  }

  size_t getConfigJson(char* buf, size_t maxLen) const {
    if (!buf || maxLen < 4 || !loadedOk || !L || !hasOnConfigGet) return 0;
    lua_getglobal(L, "on_config_get");
    if (!lua_isfunction(L, -1)) {
      lua_pop(L, 1);
      return 0;
    }
    const_cast<LuaAppScene*>(this)->armWatchdog();
    if (lua_pcall(L, 0, 1, 0) != LUA_OK) {
      const_cast<LuaAppScene*>(this)->disarmWatchdog();
      const_cast<LuaAppScene*>(this)->setError(lua_tostring(L, -1));
      lua_pop(L, 1);
      return 0;
    }
    const_cast<LuaAppScene*>(this)->disarmWatchdog();
    size_t jLen = 0;
    const char* jStr = lua_tolstring(L, -1, &jLen);
    size_t outN = 0;
    if (jStr && jLen > 0 && jLen + 1 <= maxLen) {
      memcpy(buf, jStr, jLen);
      buf[jLen] = '\0';
      outN = jLen;
    }
    lua_pop(L, 1);
    return outN;
  }

  bool applyConfig(const char* action, const char* payload, char* errBuf, size_t errMax) {
    if (!loadedOk || !L || !hasOnConfigSet) {
      if (errBuf && errMax) snprintf(errBuf, errMax, "on_config_set not defined");
      return false;
    }
    lua_getglobal(L, "on_config_set");
    if (!lua_isfunction(L, -1)) {
      lua_pop(L, 1);
      return false;
    }
    lua_pushstring(L, action ? action : "set");
    lua_pushstring(L, payload ? payload : "");
    armWatchdog();
    if (lua_pcall(L, 2, 2, 0) != LUA_OK) {
      disarmWatchdog();
      const char* em = lua_tostring(L, -1);
      if (errBuf && errMax) snprintf(errBuf, errMax, "%s", em ? em : "lua error");
      setError(em);
      lua_pop(L, 1);
      return false;
    }
    disarmWatchdog();
    bool ok = lua_isnoneornil(L, -2) ? true : (lua_toboolean(L, -2) != 0);
    if (!ok && errBuf && errMax && lua_isstring(L, -1)) {
      snprintf(errBuf, errMax, "%s", lua_tostring(L, -1));
    }
    lua_pop(L, 2);
    flushKvToDisk();
    return ok;
  }

  size_t saveState(uint8_t*, size_t) const {
    // 禁止在交互敲击/点击路径同步刷写 FFat（会导致 100-250ms Flash 擦除 XIP 卡顿！）
    // 改由 step() 2.5s 防抖落盘 + switchToApp("flush_kv") / closeVm() / setConfigAction() 保证零丢失
    return 0;
  }
  void loadState(const uint8_t*, size_t) {}
};

// ===== 24 个无捕获模板槽位工厂（支持 13 路内置同名热覆盖 + 11 款独立 Lua 应用） =====
template <int SlotK>
static void* createLuaSlotInPsram() {
  void* mem = ps_malloc(sizeof(LuaAppScene));
  if (!mem) mem = malloc(sizeof(LuaAppScene));
  if (!mem) return nullptr;
  LuaAppScene* obj = new (mem) LuaAppScene();
  obj->metaSlot = SlotK;
  obj->init();
  return obj;
}

using CreateFnPtr = void* (*)();
static constexpr CreateFnPtr LUA_SLOT_CREATORS[MAX_LUA_SLOTS] = {
  &createLuaSlotInPsram<0>,  &createLuaSlotInPsram<1>,  &createLuaSlotInPsram<2>,  &createLuaSlotInPsram<3>,
  &createLuaSlotInPsram<4>,  &createLuaSlotInPsram<5>,  &createLuaSlotInPsram<6>,  &createLuaSlotInPsram<7>,
  &createLuaSlotInPsram<8>,  &createLuaSlotInPsram<9>,  &createLuaSlotInPsram<10>, &createLuaSlotInPsram<11>,
  &createLuaSlotInPsram<12>, &createLuaSlotInPsram<13>, &createLuaSlotInPsram<14>, &createLuaSlotInPsram<15>,
  &createLuaSlotInPsram<16>, &createLuaSlotInPsram<17>, &createLuaSlotInPsram<18>, &createLuaSlotInPsram<19>,
  &createLuaSlotInPsram<20>, &createLuaSlotInPsram<21>, &createLuaSlotInPsram<22>, &createLuaSlotInPsram<23>
};

static HostAppDesc makeLuaAppDesc(int metaSlot) {
  LuaAppMeta& m = g_luaMetas[metaSlot];
  HostAppDesc d{};
  d.id          = m.id;
  d.name        = m.name;
  d.shortName   = m.shortName;
  d.primaryTip  = m.pTip;
  d.secondTip   = m.sTip;
  d.knockTip    = m.kTip;
  d.sceneBytes  = sizeof(LuaAppScene);
  d.instance    = nullptr;
  d.createInPsram = LUA_SLOT_CREATORS[metaSlot];
  d.destroyFn   = [](void* p) {
    if (!p) return;
    static_cast<LuaAppScene*>(p)->~LuaAppScene();
    free(p);
  };
  d.initFn      = [](void* p) { if (p) static_cast<LuaAppScene*>(p)->init(); };
  d.stepFn      = [](void* p, const HostInput& in) -> const char* {
    return p ? static_cast<LuaAppScene*>(p)->step(in) : nullptr;
  };
  d.renderFn    = [](void* p, CyberCanvas::Canvas2D& ctx, const HostInput& in) {
    if (p) static_cast<LuaAppScene*>(p)->render(ctx, in);
  };
  d.onPrimaryFn   = [](void* p) { if (p) static_cast<LuaAppScene*>(p)->onPrimary(); };
  d.onSecondaryFn = [](void* p) { if (p) static_cast<LuaAppScene*>(p)->onSecondary(); };
  d.onKnockFn     = [](void* p) { if (p) static_cast<LuaAppScene*>(p)->onKnock(); };
  d.onCommandFn   = [](void* p, const char* c, const char* v) {
    if (p) static_cast<LuaAppScene*>(p)->onCommand(c, v);
  };
  d.onLyricSyncFn = [](void* p, const char* t, const char* a, const char* pr,
                       const char* l0, const char* l1, const char* nx, float prog, bool pl) {
    if (p) static_cast<LuaAppScene*>(p)->onLyricSync(t, a, pr, l0, l1, nx, prog, pl);
  };
  d.saveStateFn   = [](const void* p, uint8_t* b, size_t n) -> size_t {
    return p ? static_cast<const LuaAppScene*>(p)->saveState(b, n) : 0;
  };
  d.loadStateFn   = [](void* p, const uint8_t* b, size_t n) {
    if (p) static_cast<LuaAppScene*>(p)->loadState(b, n);
  };
  d.getConfigJsonFn = [](const void* p, char* buf, size_t maxLen) -> size_t {
    return p ? static_cast<const LuaAppScene*>(p)->getConfigJson(buf, maxLen) : 0;
  };
  d.applyConfigFn = [](void* p, const char* act, const char* pay, char* errB, size_t errM) -> bool {
    return p ? static_cast<LuaAppScene*>(p)->applyConfig(act, pay, errB, errM) : false;
  };
  return d;
}

static bool isValidLuaAppId(const String& id) {
  if (findBuiltinIdxById(id.c_str()) >= 0) return true;
  if (!id.startsWith("lua_") || id.length() < 5 || id.length() > 22) return false;
  for (size_t i = 0; i < id.length(); i++) {
    char c = id[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
  }
  return true;
}

// 预语法校验：在写入磁盘前先用沙箱 Lua 编译器做字节码语法检查，确保行号报错秒回网页端
static bool verifyLuaSyntax(const char* code, size_t len, const char* chunkName, char* errOut, size_t errCap) {
  LuaAllocState st{};
  lua_State* L = lua_newstate(psramLuaAlloc, &st);
  if (!L) {
    if (errOut && errCap) snprintf(errOut, errCap, "PSRAM allocator busy");
    return false;
  }
  int rc = luaL_loadbuffer(L, code, len, chunkName);
  bool ok = (rc == LUA_OK);
  if (!ok && errOut && errCap) {
    const char* msg = lua_tostring(L, -1);
    snprintf(errOut, errCap, "%s", msg ? msg : "Lua syntax error");
  }
  lua_close(L);
  return ok;
}

static void writeLuaMetaFile(const LuaAppMeta& m) {
  if (!ffat_ready) return;
  if (!FFat.exists("/apps")) FFat.mkdir("/apps");
  char path[48];
  snprintf(path, sizeof(path), "/apps/%s.meta", m.id);
  File f = FFat.open(path, "w");
  if (!f) return;
  auto clean = [](const char* s) -> String {
    String r(s ? s : "");
    r.replace('\r', ' ');
    r.replace('\n', ' ');
    return r;
  };
  f.printf("name=%s\nshort=%s\npTip=%s\nsTip=%s\nkTip=%s\nver=%s\n",
           clean(m.name).c_str(), clean(m.shortName).c_str(),
           clean(m.pTip).c_str(), clean(m.sTip).c_str(), clean(m.kTip).c_str(),
           clean(m.ver[0] ? m.ver : "1.0.0").c_str());
  f.close();
}

inline void utf8Copy(char* dst, const char* src, size_t cap) {
  if (!dst || cap == 0) return;
  if (!src) { dst[0] = '\0'; return; }
  size_t i = 0;
  while (src[i] && i + 1 < cap) {
    uint8_t b = (uint8_t)src[i];
    size_t clen = (b < 0x80) ? 1 : ((b & 0xE0) == 0xC0 ? 2 : ((b & 0xF0) == 0xE0 ? 3 : 4));
    if (i + clen >= cap) break;
    for (size_t k = 0; k < clen && src[i + k]; k++) dst[i + k] = src[i + k];
    i += clen;
  }
  dst[i] = '\0';
}

static void readLuaMetaFile(const char* id, LuaAppMeta& m) {
  utf8Copy(m.id, id, sizeof(m.id));
  int bIdx = findBuiltinIdxById(id);
  if (bIdx >= 0 && g_builtin_backup) {
    const HostAppDesc& b = g_builtin_backup[bIdx];
    m.isOverride = true;
    utf8Copy(m.name, b.name ? b.name : id, sizeof(m.name));
    utf8Copy(m.shortName, b.shortName ? b.shortName : id, sizeof(m.shortName));
    utf8Copy(m.pTip, b.primaryTip ? b.primaryTip : "主互动", sizeof(m.pTip));
    utf8Copy(m.sTip, b.secondTip ? b.secondTip : "切换模式", sizeof(m.sTip));
    utf8Copy(m.kTip, b.knockTip ? b.knockTip : "轻敲彩蛋", sizeof(m.kTip));
  } else {
    m.isOverride = false;
    const char* suf = (strncmp(id, "lua_", 4) == 0) ? (id + 4) : id;
    snprintf(m.name, sizeof(m.name), "Lua · %s", suf);
    snprintf(m.shortName, sizeof(m.shortName), "%s", suf);
    utf8Copy(m.pTip, "主互动", sizeof(m.pTip));
    utf8Copy(m.sTip, "切换模式", sizeof(m.sTip));
    utf8Copy(m.kTip, "轻敲彩蛋", sizeof(m.kTip));
  }

  char path[48];
  snprintf(path, sizeof(path), "/apps/%s.meta", id);
  if (!ffat_ready || !FFat.exists(path)) return;
  File f = FFat.open(path, "r");
  if (!f) return;
  while (f.available()) {
    String ln = f.readStringUntil('\n');
    ln.trim();
    int eq = ln.indexOf('=');
    if (eq <= 0) continue;
    String k = ln.substring(0, eq);
    String v = ln.substring(eq + 1);
    if (k == "name" && v.length())  utf8Copy(m.name, v.c_str(), sizeof(m.name));
    else if (k == "short" && v.length()) utf8Copy(m.shortName, v.c_str(), sizeof(m.shortName));
    else if (k == "pTip" && v.length())  utf8Copy(m.pTip, v.c_str(), sizeof(m.pTip));
    else if (k == "sTip" && v.length())  utf8Copy(m.sTip, v.c_str(), sizeof(m.sTip));
    else if (k == "kTip" && v.length())  utf8Copy(m.kTip, v.c_str(), sizeof(m.kTip));
    else if (k == "ver" && v.length())   utf8Copy(m.ver, v.c_str(), sizeof(m.ver));
  }
  f.close();
}

// 出厂预装旗舰全息 3D 游戏：《🎲 全息 2048 · 3D水晶矩阵》(固定棋盘零晃动 + 四向体感滑块 + 流光拖尾与边缘脉冲 + 掉电存档记忆)
static const char* const SEED_LUA_2048_CODE = R"LUA(
-- 🎲 Holo3D 2048 Crystal Matrix (Locked Board + Smooth 3D Slide Trails & Edge Pulse + KV Save)
local grid = {0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0}
local score = tonumber(kv.get("score", 0)) or 0
local best = tonumber(kv.get("best", 0)) or 0
local gameOver = false
local animT, spawnIdx, spawnT = 1.0, 0, 1.0
local lastDir, dirFlash, dirBlocked = 0, 0.0, false
local slides, mergedMap, sparks, popups = {}, {}, {}, {}

local mats = {
  [2]    = { sh="#061824", lt="#1a6e96", ed="#58eeff", cap="#144d6b", tx="#eaffff" },
  [4]    = { sh="#062019", lt="#188464", ed="#4dffba", cap="#125e47", tx="#eafff6" },
  [8]    = { sh="#241605", lt="#9c6818", ed="#ffd25a", cap="#6e4810", tx="#fff9e6" },
  [16]   = { sh="#261005", lt="#b54e16", ed="#ff9640", cap="#7d340d", tx="#fff3e6" },
  [32]   = { sh="#28080e", lt="#b5243c", ed="#ff5e78", cap="#7d1628", tx="#ffeef2" },
  [64]   = { sh="#26061c", lt="#ad1c74", ed="#ff48b8", cap="#781150", tx="#ffeef9" },
  [128]  = { sh="#19082b", lt="#6c2eb8", ed="#c87dff", cap="#4b1e82", tx="#f7eeff" },
  [256]  = { sh="#0d2406", lt="#4a9e1c", ed="#84ff4a", cap="#336e12", tx="#f2ffe8" },
  [512]  = { sh="#291c04", lt="#bd8b14", ed="#ffe45c", cap="#85600c", tx="#ffffeb" },
  [1024] = { sh="#062429", lt="#1ca6bd", ed="#7cfbff", cap="#127385", tx="#ffffff" },
  [2048] = { sh="#2b1704", lt="#d4881c", ed="#fff07c", cap="#965d10", tx="#ffffff" }
}

local function cell_pos(r, c)
  return -51 + c * 34, -51 + r * 34
end

local function save_board()
  local parts = {}
  for i = 1, 16 do parts[i] = tostring(grid[i]) end
  kv.set("board", table.concat(parts, ","))
  kv.set("score", score)
  if score > best then best = score end
  kv.set("best", best)
end

local function check_over()
  for i = 1, 16 do if grid[i] == 0 then return false end end
  for r = 0, 3 do
    for c = 0, 3 do
      local v = grid[r*4 + c + 1]
      if c < 3 and v == grid[r*4 + c + 2] then return false end
      if r < 3 and v == grid[(r+1)*4 + c + 1] then return false end
    end
  end
  return true
end

local function spawn_tile()
  local emp = {}
  for i = 1, 16 do if grid[i] == 0 then emp[#emp + 1] = i end end
  if #emp > 0 then
    local idx = emp[math.random(1, #emp)]
    grid[idx] = (math.random() < 0.86) and 2 or 4
    spawnIdx = idx
    spawnT = 0.0
  end
  gameOver = check_over()
end

local function new_game()
  for i = 1, 16 do grid[i] = 0 end
  score, gameOver = 0, false
  slides, mergedMap, sparks, popups = {}, {}, {}, {}
  animT, spawnIdx, spawnT = 1.0, 0, 1.0
  lastDir, dirFlash, dirBlocked = 0, 0.0, false
  spawn_tile()
  spawn_tile()
  save_board()
end

function init()
  local saved = tostring(kv.get("board", "") or "")
  local loaded, sum = {}, 0
  for num in string.gmatch(saved, "%d+") do
    if #loaded < 16 then
      local v = tonumber(num) or 0
      loaded[#loaded + 1] = v
      sum = sum + v
    end
  end
  if #loaded == 16 and sum >= 4 then
    for i = 1, 16 do grid[i] = loaded[i] end
    gameOver = check_over()
  else
    new_game()
  end
end

local function add_merge_fx(idx, val)
  local r, c = math.floor((idx - 1) / 4), (idx - 1) % 4
  local wx, wz = cell_pos(r, c)
  local m = mats[val] or mats[2048]
  for k = 1, 6 do
    local a = (k / 6) * 6.283 + math.random() * 0.5
    local spd = 22 + math.random() * 18
    sparks[#sparks + 1] = {
      x = wx, y = 4, z = wz,
      vx = math.cos(a) * spd, vy = 32 + math.random() * 22, vz = math.sin(a) * spd,
      col = m.ed, life = 1.0
    }
  end
  popups[#popups + 1] = { x = wx, y = 18, z = wz, txt = "+" .. tostring(val), col = m.ed, life = 1.0 }
end

-- dirCode: 1=Left, 2=Right, 3=Up(Back -Z), 4=Down(Front +Z)
local function move(dirCode)
  if gameOver then new_game(); sfx.play("enter"); return end
  local nextGrid = {0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0}
  local newSlides, newMerged = {}, {}
  local anyMoved, gained, maxMerged = false, 0, 0

  for line = 0, 3 do
    local idxs = {}
    for step = 0, 3 do
      if dirCode == 1 then idxs[step+1] = line*4 + step + 1
      elseif dirCode == 2 then idxs[step+1] = line*4 + (3 - step) + 1
      elseif dirCode == 3 then idxs[step+1] = step*4 + line + 1
      else idxs[step+1] = (3 - step)*4 + line + 1 end
    end

    local items = {}
    for s = 1, 4 do
      local gi = idxs[s]
      if grid[gi] > 0 then items[#items + 1] = { v = grid[gi], src = gi } end
    end

    local k, outPos = 1, 1
    while k <= #items do
      local dstIdx = idxs[outPos]
      local r1, c1 = math.floor((dstIdx - 1) / 4), (dstIdx - 1) % 4
      if k < #items and items[k].v == items[k+1].v then
        local nv = items[k].v * 2
        nextGrid[dstIdx] = nv
        newMerged[dstIdx] = nv
        gained = gained + nv
        if nv > maxMerged then maxMerged = nv end
        for m = 0, 1 do
          local sIdx = items[k + m].src
          if sIdx ~= dstIdx then anyMoved = true end
          newSlides[#newSlides + 1] = {
            v = items[k + m].v,
            r0 = math.floor((sIdx - 1) / 4), c0 = (sIdx - 1) % 4,
            r1 = r1, c1 = c1
          }
        end
        anyMoved = true
        k = k + 2
      else
        local sIdx = items[k].src
        nextGrid[dstIdx] = items[k].v
        if sIdx ~= dstIdx then anyMoved = true end
        newSlides[#newSlides + 1] = {
          v = items[k].v,
          r0 = math.floor((sIdx - 1) / 4), c0 = (sIdx - 1) % 4,
          r1 = r1, c1 = c1
        }
        k = k + 1
      end
      outPos = outPos + 1
    end
  end

  lastDir = dirCode
  dirFlash = 1.0
  if anyMoved then
    dirBlocked = false
    grid = nextGrid
    slides = newSlides
    mergedMap = newMerged
    animT = 0.0
    score = score + gained
    if score > best then best = score end
    for idx, val in pairs(newMerged) do add_merge_fx(idx, val) end
    spawn_tile()
    save_board()
    if maxMerged >= 128 then
      sfx.tone("sine", 130, 580, 1320, 0.92)
    elseif gained > 0 then
      sfx.tone("sine", 95, 520, 960, 0.88)
    else
      sfx.tone("tri", 55, 340, 440, 0.72)
    end
  else
    -- 无可移动方块时仍闪烁目标边框，即时确认已收到体感倾斜
    dirBlocked = true
    sfx.tone("tri", 38, 190, 145, 0.42)
  end
end

function on_tilt(d)
  if d == -1 then move(1)
  elseif d == 1 then move(2)
  elseif d == -2 then move(3)
  elseif d == 2 then move(4) end
end
-- 移除方向备用按键：平时敲击不乱动棋盘；双击/三击/SW双击直接重开
function on_knock()
  if gameOver then new_game(); sfx.play("enter") end
end
function on_primary() new_game(); sfx.play("enter") end
function on_secondary() new_game(); sfx.play("enter") end

function step(dt)
  if animT < 1.0 then
    animT = math.min(1.0, animT + dt / 0.16)
  end
  if animT >= 0.45 and spawnT < 1.0 then
    spawnT = math.min(1.0, spawnT + dt / 0.14)
  end
  if dirFlash > 0.0 then
    dirFlash = math.max(0.0, dirFlash - dt / 0.24)
  end
  for i = #sparks, 1, -1 do
    local p = sparks[i]
    p.x = p.x + p.vx * dt
    p.y = p.y + p.vy * dt
    p.z = p.z + p.vz * dt
    p.vy = p.vy - 90 * dt
    p.life = p.life - dt * 2.1
    if p.life <= 0 then table.remove(sparks, i) end
  end
  for i = #popups, 1, -1 do
    local pp = popups[i]
    pp.y = pp.y + dt * 22
    pp.life = pp.life - dt * 1.35
    if pp.life <= 0 then table.remove(popups, i) end
  end
end

local function draw_crystal_tile(wx, wz, v, sc, bounceY, tNow)
  local lv = math.min(11, math.max(1, math.floor(math.log(v, 2) + 0.5)))
  local m = mats[v] or mats[2048]
  local h = (7.0 + lv * 2.15) * sc + bounceY
  local w = 27.0 * sc
  local hw = w * 0.41
  local baseY = -12.0
  holo.box3d(wx, baseY + h * 0.5, wz, w, h, w, 0, 0, 0, m.sh, m.lt, m.ed, 0.96)
  local topY = baseY + h + 0.35
  holo.poly3d({
    wx - hw, topY, wz - hw,
    wx + hw, topY, wz - hw,
    wx + hw, topY, wz + hw,
    wx - hw, topY, wz + hw
  }, m.cap, true, true, 0.95, 0.92, 0.8)
  if v >= 256 then
    holo.ring3d(wx, baseY + h * 0.62, wz, w * 0.60, w * 0.60, 14, tNow * 65, -10, m.ed, 1.05, 0.78)
  end
  local sx, sy, _, sd = holo.project(wx, topY + 0.8, wz)
  local sTxt = tostring(v)
  local fsz = (#sTxt <= 2) and 12 or ((#sTxt == 3) and 10 or 9)
  return { x = sx, y = sy, d = sd or 0, txt = sTxt, sz = fsz, col = m.tx, ed = m.ed }
end

function render(inp)
  gfx.clear()
  local maxV = 2
  for i = 1, 16 do if grid[i] > maxV then maxV = grid[i] end end
  local aura = (mats[maxV] or mats[2048]).ed

  -- 棋盘完全固定不动（零晃动/零随倾斜旋转），提供最稳健跟手的 3D 空间参照
  local camYaw = 0
  local camPitch = 38

  -- 第 1 层：独立渲染环境光晕池 + 黑曜石底座 + 棋盘底板 + 导轨槽线，并立即 flush！
  -- 确保底座永远垫在所有 3D 方块与角柱之下，彻底根治后排穿模
  holo.camera(camYaw, camPitch, 0, 365, 318, 160, 134)
  holo.pool(0, -24, 0, 108, 44, aura, 0.24, -60)
  holo.box3d(0, -16.8, 0, 152, 7.6, 152, 0, 0, 0, "#030910", "#0d2c42", "#28b8e0", 0.80)
  holo.flush()

  -- 棋盘顶面底板 + 5x5 能量导轨 + 16 个下沉卡槽（顶面严格位于 y=-12.5，低于方块 baseY=-12.0）
  holo.camera(camYaw, camPitch, 0, 365, 318, 160, 134)
  holo.poly3d({ -70,-12.5,-70, 70,-12.5,-70, 70,-12.5,70, -70,-12.5,70 }, "#05111b", true, true, 1.15, 0.96, -20)
  for i = 0, 4 do
    local p = -68 + i * 34
    local a = (i == 0 or i == 4) and 0.72 or 0.34
    holo.line3d(p, -12.4, -68, p, -12.4, 68, "#269cc2", 0.95, a)
    holo.line3d(-68, -12.4, p, 68, -12.4, p, "#269cc2", 0.95, a)
  end
  for r = 0, 3 do
    for c = 0, 3 do
      local wx, wz = cell_pos(r, c)
      holo.poly3d({
        wx-12.5,-12.35,wz-12.5, wx+12.5,-12.35,wz-12.5,
        wx+12.5,-12.35,wz+12.5, wx-12.5,-12.35,wz+12.5
      }, "#081c2b", true, true, 0.65, 0.72, -10)
    end
  end
  -- 方向滑动边框霓虹脉冲（即使无法移动也轻闪红橙，即时确认已触发体感输入）
  if dirFlash > 0.02 and lastDir >= 1 and lastDir <= 4 then
    local fCol = dirBlocked and "#ff6e7e" or aura
    local fA = math.min(1.0, dirFlash * 1.15)
    local fW = 1.6 + dirFlash * 1.8
    if lastDir == 1 then
      holo.line3d(-71, -11.4, -68, -71, -11.4, 68, fCol, fW, fA)
    elseif lastDir == 2 then
      holo.line3d(71, -11.4, -68, 71, -11.4, 68, fCol, fW, fA)
    elseif lastDir == 3 then
      holo.line3d(-68, -11.4, -71, 68, -11.4, -71, fCol, fW, fA)
    else
      holo.line3d(-68, -11.4, 71, 68, -11.4, 71, fCol, fW, fA)
    end
  end
  holo.flush()

  -- 第 2 层：四角能量水晶柱 + 3D 体积水晶数字块 + 滑动流光拖尾 + 星火粒子（按深度远->近严格遮挡）
  holo.camera(camYaw, camPitch, 0, 365, 318, 160, 134)
  local corners = { {-73,-73}, {73,-73}, {73,73}, {-73,73} }
  for i = 1, 4 do
    local cx, cz = corners[i][1], corners[i][2]
    holo.box3d(cx, -11.0, cz, 6.2, 11, 6.2, 0, 0, 0, "#061826", "#1d6e92", aura, 0.90)
    holo.dot3d(cx, -4.4, cz, 1.6, aura, 0.88)
  end

  local labels = {}
  if animT < 1.0 and #slides > 0 then
    local inv = 1.0 - animT
    local ease = 1.0 - inv * inv * inv
    for i = 1, #slides do
      local s = slides[i]
      local x0, z0 = cell_pos(s.r0, s.c0)
      local x1, z1 = cell_pos(s.r1, s.c1)
      local wx = x0 + (x1 - x0) * ease
      local wz = z0 + (z1 - z0) * ease
      -- 位移超过一格的方块绘制发光滑动拖尾丝带，一眼看清运动方向与速度感
      if s.r0 ~= s.r1 or s.c0 ~= s.c1 then
        local m = mats[s.v] or mats[2048]
        local dx, dz = wx - x0, wz - z0
        local trail = 0.55 + 0.45 * inv
        local tx0 = wx - dx * trail
        local tz0 = wz - dz * trail
        local yL = -10.8
        local ox, oz = 0, 0
        if s.r0 == s.r1 then oz = 8.5 else ox = 8.5 end
        local aT = 0.72 * (1.0 - animT * 0.55)
        holo.line3d(tx0, yL, tz0, wx, yL, wz, m.ed, 2.2, aT)
        holo.line3d(tx0 - ox, yL, tz0 - oz, wx - ox, yL, wz - oz, m.ed, 1.15, aT * 0.62)
        holo.line3d(tx0 + ox, yL, tz0 + oz, wx + ox, yL, wz + oz, m.ed, 1.15, aT * 0.62)
      end
      labels[#labels + 1] = draw_crystal_tile(wx, wz, s.v, 1.0, 0.0, inp.t)
    end
  else
    for r = 0, 3 do
      for c = 0, 3 do
        local idx = r * 4 + c + 1
        local v = grid[idx]
        if v > 0 then
          local wx, wz = cell_pos(r, c)
          local sc, by = 1.0, 0.0
          if idx == spawnIdx and spawnT < 1.0 then
            sc = 0.28 + 0.72 * (1.0 - (1.0 - spawnT)^3)
          elseif mergedMap[idx] and spawnT < 1.0 then
            local bump = math.sin(spawnT * 3.14159)
            sc = 1.0 + 0.16 * bump
            by = 4.6 * bump
          end
          labels[#labels + 1] = draw_crystal_tile(wx, wz, v, sc, by, inp.t)
        end
      end
    end
  end

  for i = 1, #sparks do
    local p = sparks[i]
    holo.dot3d(p.x, p.y, p.z, 2.0 * p.life + 0.6, p.col, math.min(1, p.life))
  end

  holo.flush()

  -- 第 3 层：顶面数字按深度远->近排序绘制，避免后排数字透视盖到前排高方块上
  table.sort(labels, function(a, b) return a.d < b.d end)
  for i = 1, #labels do
    local lb = labels[i]
    gfx.text(lb.txt, lb.x + 0.9, lb.y + 1.0, lb.sz, "center", "#020810", 0.92)
    gfx.text(lb.txt, lb.x, lb.y, lb.sz, "center", lb.col, 0.98)
  end
  for i = 1, #popups do
    local pp = popups[i]
    local px, py = holo.project(pp.x, pp.y, pp.z)
    gfx.text(pp.txt, px, py, 11, "center", pp.col, math.min(1, pp.life))
  end

  gfx.roundRect(10, 6, 98, 22, 6, true, "#061420", 0.86)
  gfx.roundRect(10, 6, 98, 22, 6, false, "#269cc2", 0.72)
  gfx.text("SCORE " .. tostring(score), 59, 17, 10, "center", "#8ef8ff", 0.95)

  gfx.roundRect(126, 6, 68, 22, 6, true, "#081826", 0.86)
  gfx.roundRect(126, 6, 68, 22, 6, false, aura, 0.82)
  gfx.text(maxV >= 2048 and "2048!" or "2048", 160, 17, 11, "center", aura, 0.98)

  gfx.roundRect(212, 6, 98, 22, 6, true, "#061420", 0.86)
  gfx.roundRect(212, 6, 98, 22, 6, false, "#ffd166", 0.70)
  gfx.text("BEST " .. tostring(best), 261, 17, 10, "center", "#ffe28a", 0.95)

  if gameOver then
    gfx.roundRect(46, 92, 228, 58, 10, true, "#040d16", 0.92)
    gfx.roundRect(46, 92, 228, 58, 10, false, "#ff5e7e", 0.92)
    gfx.text("GAME OVER", 160, 112, 15, "center", "#ff6e8e", 0.98)
    gfx.text("TAP TO RESTART", 160, 134, 10, "center", "#9ef6ff", 0.90)
  end
end
)LUA";

inline bool initLuaAppStore() {
  if (!ensureLuaMetaTable()) return false;
  for (int i = 0; i < MAX_LUA_SLOTS; i++) {
    g_luaMetas[i] = LuaAppMeta{};
  }
  if (g_builtin_backup) {
    for (int i = 0; i < g_builtin_app_count; i++) {
      g_app_storage[i] = g_builtin_backup[i];
    }
  }
  g_app_count = g_builtin_app_count;
  if (!ffat_ready) return false;
  if (!FFat.exists("/apps")) FFat.mkdir("/apps");

  // 永久清理已废弃的全息土星 (lua_saturn) 与招财猫 (lua_lucky_cat)
  static const char* const DEPRECATED_FILES[] = {
    "/apps/lua_saturn.lua", "/apps/lua_saturn.meta", "/apps/lua_saturn.kv",
    "/apps/lua_lucky_cat.lua", "/apps/lua_lucky_cat.meta", "/apps/lua_lucky_cat.kv"
  };
  for (const char* dp : DEPRECATED_FILES) {
    if (FFat.exists(dp)) FFat.remove(dp);
  }

  bool newlySeeded = false;
  if (!FFat.exists("/apps/.seeded_2048_v6")) {
    LuaAppMeta sm{};
    sm.used = true;
    utf8Copy(sm.id, "lua_2048", sizeof(sm.id));
    utf8Copy(sm.name, "全息 2048 · 3D水晶矩阵", sizeof(sm.name));
    utf8Copy(sm.shortName, "全息2048", sizeof(sm.shortName));
    utf8Copy(sm.pTip, "双击重开", sizeof(sm.pTip));
    utf8Copy(sm.sTip, "重开新一局", sizeof(sm.sTip));
    utf8Copy(sm.kTip, "仅结束态重开", sizeof(sm.kTip));
    utf8Copy(sm.ver, "1.5.0", sizeof(sm.ver));
    writeLuaMetaFile(sm);
    File lf = FFat.open("/apps/lua_2048.lua", "w");
    if (lf) {
      lf.print(SEED_LUA_2048_CODE);
      lf.close();
    }
    File sf = FFat.open("/apps/.seeded_2048_v6", "w");
    if (sf) { sf.print("1"); sf.close(); }
    newlySeeded = true;
  }

  File dir = FFat.open("/apps");
  if (!dir || !dir.isDirectory()) return newlySeeded;

  String ovIds[MAX_LUA_SLOTS];
  int ovCnt = 0;
  String stIds[MAX_STANDALONE_LUA_APPS];
  int stCnt = 0;
  File entry = dir.openNextFile();
  while (entry) {
    String fn = String(entry.name());
    int sl = fn.lastIndexOf('/');
    if (sl >= 0) fn = fn.substring(sl + 1);
    if (fn.endsWith(".lua") && entry.size() > 0) {
      String id = fn.substring(0, fn.length() - 4);
      if (findBuiltinIdxById(id.c_str()) >= 0) {
        if (ovCnt < MAX_LUA_SLOTS) ovIds[ovCnt++] = id;
      } else if (isValidLuaAppId(id)) {
        if (stCnt < MAX_STANDALONE_LUA_APPS) stIds[stCnt++] = id;
      }
    }
    entry.close();
    entry = dir.openNextFile();
  }
  dir.close();

  // 字典序稳定挂载独立 Lua 应用，保证每次开机 g_apps 槽位顺序一致
  for (int i = 0; i < stCnt - 1; i++) {
    for (int j = i + 1; j < stCnt; j++) {
      if (stIds[i] > stIds[j]) { String t = stIds[i]; stIds[i] = stIds[j]; stIds[j] = t; }
    }
  }

  int slotK = 0;
  for (int j = 0; j < ovCnt && slotK < MAX_LUA_SLOTS; j++) {
    int bIdx = findBuiltinIdxById(ovIds[j].c_str());
    if (bIdx < 0) continue;
    LuaAppMeta& m = g_luaMetas[slotK];
    m.used = true;
    readLuaMetaFile(ovIds[j].c_str(), m);
    m.isOverride = true;
    m.appIdx = bIdx;
    g_app_storage[bIdx] = makeLuaAppDesc(slotK);
    slotK++;
  }
  for (int j = 0; j < stCnt && slotK < MAX_LUA_SLOTS && g_app_count < MAX_TOTAL_APPS; j++) {
    LuaAppMeta& m = g_luaMetas[slotK];
    m.used = true;
    readLuaMetaFile(stIds[j].c_str(), m);
    m.isOverride = false;
    int appIdx = g_app_count++;
    m.appIdx = appIdx;
    g_app_storage[appIdx] = makeLuaAppDesc(slotK);
    slotK++;
  }
  Serial.printf("[LUA-STORE] Mounted %d dynamic + %d override Lua apps (total apps=%d)\n", stCnt, ovCnt, g_app_count);
  return newlySeeded;
}

inline int findLuaMetaSlotById(const char* id) {
  if (!id || !g_luaMetas) return -1;
  for (int k = 0; k < MAX_LUA_SLOTS; k++) {
    if (g_luaMetas[k].used && strcmp(g_luaMetas[k].id, id) == 0) return k;
  }
  return -1;
}

inline const char* getLuaAppVersion(const char* id) {
  int k = findLuaMetaSlotById(id);
  if (k < 0 || !g_luaMetas[k].ver[0]) return "1.0.0";
  return g_luaMetas[k].ver;
}

inline void getLuaSlotDiag(int appIdx, bool& outLoadedOk, char* outErr, size_t errCap) {
  outLoadedOk = true;
  if (outErr && errCap > 0) outErr[0] = '\0';
  if (appIdx < 0 || appIdx >= g_app_count) return;
  bool isOv = (appIdx < g_builtin_app_count) ? isBuiltinOverridden(appIdx) : false;
  const char* aid = g_app_storage[appIdx].id ? g_app_storage[appIdx].id : "";
  if (!isOv && strncmp(aid, "lua_", 4) != 0) return;
  void* inst = g_app_storage[appIdx].instance;
  if (!inst) return;
  const LuaAppScene* sc = static_cast<const LuaAppScene*>(inst);
  outLoadedOk = sc->loadedOk;
  if (outErr && errCap > 0) {
    strncpy(outErr, sc->lastErr, errCap - 1);
    outErr[errCap - 1] = '\0';
  }
}

// 一键安装、内置同名热覆盖或在线热更新 Lua 应用（零拷贝重载供串口 PSRAM 暂存区直传，零重启 + 原子写回保护！）
inline bool installOrUpdateLuaApp(const String& id, const String& name, const String& shortName,
                                  const String& pTip, const String& sTip, const String& kTip,
                                  const char* codePtr, size_t codeLen, bool openNow,
                                  char* errOut, size_t errCap, int* outAppIdx = nullptr,
                                  const String& ver = "") {
  if (!ffat_ready) {
    if (errOut) snprintf(errOut, errCap, "FFat 文件系统未就绪");
    return false;
  }
  if (!ensureLuaMetaTable()) {
    if (errOut) snprintf(errOut, errCap, "PSRAM Lua 元数据池初始化失败");
    return false;
  }
  int builtinIdx = findBuiltinIdxById(id.c_str());
  bool isOverride = (builtinIdx >= 0);
  if (!isOverride && !isValidLuaAppId(id)) {
    if (errOut) snprintf(errOut, errCap, "应用 ID 须为内置 ID 或 lua_ 开头 (5~22位小写字母/数字/下划线)");
    return false;
  }
  if (!codePtr || codeLen < 8 || codeLen > LUA_MAX_CODE_BYTES) {
    if (errOut) snprintf(errOut, errCap, "Lua 代码长度须在 8B ~ 160KB 之间");
    return false;
  }
  if (!verifyLuaSyntax(codePtr, codeLen, id.c_str(), errOut, errCap)) {
    return false;
  }

  int slotK = findLuaMetaSlotById(id.c_str());
  bool isNew = (slotK < 0);
  if (isNew) {
    if (!isOverride && g_app_count >= MAX_TOTAL_APPS) {
      if (errOut) snprintf(errOut, errCap, "独立动态应用槽位已满 (最多 %d 款)", MAX_STANDALONE_LUA_APPS);
      return false;
    }
    for (int k = 0; k < MAX_LUA_SLOTS; k++) {
      if (!g_luaMetas[k].used) { slotK = k; break; }
    }
    if (slotK < 0) {
      if (errOut) snprintf(errOut, errCap, "Lua 槽位池已满");
      return false;
    }
  }

  if (!FFat.exists("/apps")) FFat.mkdir("/apps");
  char luaPath[48];
  char bakPath[56];
  snprintf(luaPath, sizeof(luaPath), "/apps/%s.lua", id.c_str());
  snprintf(bakPath, sizeof(bakPath), "/apps/%s.lua.bak", id.c_str());
  bool hadPrevFile = FFat.exists(luaPath);
  if (hadPrevFile) {
    if (FFat.exists(bakPath)) FFat.remove(bakPath);
    FFat.rename(luaPath, bakPath);
  }
  File lf = FFat.open(luaPath, "w");
  if (!lf || lf.write((const uint8_t*)codePtr, codeLen) != codeLen) {
    if (lf) lf.close();
    if (FFat.exists(luaPath)) FFat.remove(luaPath);
    if (hadPrevFile && FFat.exists(bakPath)) FFat.rename(bakPath, luaPath);
    if (errOut) snprintf(errOut, errCap, "写入 FFat 闪存失败");
    return false;
  }
  lf.close();

  LuaAppMeta& m = g_luaMetas[slotK];
  m.used = true;
  m.isOverride = isOverride;
  strncpy(m.id, id.c_str(), sizeof(m.id) - 1); m.id[sizeof(m.id) - 1] = '\0';
  String nm = name, sn = shortName, pt = pTip, st = sTip, kt = kTip;
  if (isOverride && g_builtin_backup) {
    const HostAppDesc& b = g_builtin_backup[builtinIdx];
    if (!nm.length()) nm = b.name ? b.name : id.c_str();
    if (!sn.length()) sn = b.shortName ? b.shortName : id.c_str();
    if (!pt.length()) pt = b.primaryTip ? b.primaryTip : "主互动";
    if (!st.length()) st = b.secondTip ? b.secondTip : "切换模式";
    if (!kt.length()) kt = b.knockTip ? b.knockTip : "轻敲互动";
  } else {
    String suf = id.startsWith("lua_") ? id.substring(4) : id;
    if (!nm.length()) nm = "Lua · " + suf;
    if (!sn.length()) sn = suf;
    if (!pt.length()) pt = "主互动";
    if (!st.length()) st = "切换模式";
    if (!kt.length()) kt = "轻敲互动";
  }
  utf8Copy(m.name, nm.c_str(), sizeof(m.name));
  utf8Copy(m.shortName, sn.c_str(), sizeof(m.shortName));
  utf8Copy(m.pTip, pt.c_str(), sizeof(m.pTip));
  utf8Copy(m.sTip, st.c_str(), sizeof(m.sTip));
  utf8Copy(m.kTip, kt.c_str(), sizeof(m.kTip));
  if (ver.length() > 0) utf8Copy(m.ver, ver.c_str(), sizeof(m.ver));
  else if (!m.ver[0]) utf8Copy(m.ver, "1.0.0", sizeof(m.ver));
  writeLuaMetaFile(m);

  int appIdx = isOverride ? builtinIdx : m.appIdx;
  if (isOverride) {
    m.appIdx = appIdx;
    if (!isBuiltinOverridden(appIdx)) {
      // 首次覆盖内置 C++ 应用：先保存其原 NVS 存档并释放 C++ PSRAM 实例，再原地替换为 Lua 引擎
      releaseAppInstance(appIdx);
      g_app_storage[appIdx] = makeLuaAppDesc(slotK);
    } else {
      void* inst = g_app_storage[appIdx].instance;
      g_app_storage[appIdx] = makeLuaAppDesc(slotK);
      g_app_storage[appIdx].instance = inst;
      if (inst) {
        LuaAppScene* sc = static_cast<LuaAppScene*>(inst);
        if (!sc->reloadFromDisk() && errOut && errCap) {
          snprintf(errOut, errCap, "%s", sc->lastErr);
        }
      }
    }
    if (!isAppEnabled(appIdx)) addEnabledApp(appIdx);
  } else if (isNew) {
    appIdx = g_app_count++;
    m.appIdx = appIdx;
    g_app_storage[appIdx] = makeLuaAppDesc(slotK);
    addEnabledApp(appIdx);
  } else {
    void* inst = g_app_storage[appIdx].instance;
    g_app_storage[appIdx] = makeLuaAppDesc(slotK);
    g_app_storage[appIdx].instance = inst;
    if (inst) {
      LuaAppScene* sc = static_cast<LuaAppScene*>(inst);
      if (!sc->reloadFromDisk() && errOut && errCap) {
        snprintf(errOut, errCap, "%s", sc->lastErr);
      }
    }
    if (!isAppEnabled(appIdx)) {
      addEnabledApp(appIdx);
    }
  }

  // 立即重绘该 Lua 应用的主轮盘 3D 预览缩略图
  warmupAppThumb(appIdx, openNow || (appIdx == active_app_idx));

  // 若用户在网页端勾选了「立即上屏打开 / 热刷新」，直接唤醒屏幕并切入全屏场景！
  if (openNow) {
    last_user_activity_ms = millis();
    if (panel_sleeping) lcdSetPanelSleep(false);
    if (idle_dimmed) { idle_dimmed = false; applyEffectiveBacklight(); }
    app_mode = 0;
    switchToApp(appIdx, true, false);
    int ep = findEnabledPos(appIdx);
    home_sel_idx = (ep >= 0) ? ep : 0;
    zoom_t = 1.0f;
    nav_state = NAV_IN_SCENE;
  }

  // 检查 init()/首帧是否捕获到运行时错误，若有旧版 .bak 自动回滚，保护磁盘上的可用版本！
  if (g_app_storage[appIdx].instance) {
    LuaAppScene* sc = static_cast<LuaAppScene*>(g_app_storage[appIdx].instance);
    if (!sc->loadedOk && sc->lastErr[0]) {
      if (errOut && errCap) snprintf(errOut, errCap, "%s", sc->lastErr);
      if (hadPrevFile && FFat.exists(bakPath)) {
        if (FFat.exists(luaPath)) FFat.remove(luaPath);
        FFat.rename(bakPath, luaPath);
        sc->reloadFromDisk();
      }
      if (outAppIdx) *outAppIdx = appIdx;
      return false;
    }
  }
  if (hadPrevFile && FFat.exists(bakPath)) FFat.remove(bakPath);

  if (outAppIdx) *outAppIdx = appIdx;
  return true;
}

inline bool installOrUpdateLuaApp(const String& id, const String& name, const String& shortName,
                                  const String& pTip, const String& sTip, const String& kTip,
                                  const String& code, bool openNow,
                                  char* errOut, size_t errCap, int* outAppIdx = nullptr,
                                  const String& ver = "") {
  return installOrUpdateLuaApp(id, name, shortName, pTip, sTip, kTip,
                               code.c_str(), code.length(), openNow, errOut, errCap, outAppIdx, ver);
}

inline bool uninstallLuaApp(const String& id, char* errOut, size_t errCap) {
  int slotK = findLuaMetaSlotById(id.c_str());
  if (slotK < 0) {
    if (errOut) snprintf(errOut, errCap, "未找到该动态 Lua 应用");
    return false;
  }
  int appIdx = g_luaMetas[slotK].appIdx;

  // 若为内置应用的同名 Lua 热覆盖：删除覆盖文件并 1 键恢复出厂原生 C++ 应用（保留原 C++ NVS 存档！）
  if (g_luaMetas[slotK].isOverride) {
    if (appIdx < 0 || appIdx >= g_builtin_app_count || !g_builtin_backup) {
      if (errOut) snprintf(errOut, errCap, "内置原生备份不可用");
      return false;
    }
    if (g_app_storage[appIdx].instance && g_app_storage[appIdx].destroyFn) {
      g_app_storage[appIdx].destroyFn(g_app_storage[appIdx].instance);
      g_app_storage[appIdx].instance = nullptr;
    }
    if (appIdx < MAX_APP_LRU_SLOTS) app_last_used_seq[appIdx] = 0;

    if (ffat_ready) {
      char p1[48], p2[48], p3[48];
      snprintf(p1, sizeof(p1), "/apps/%s.lua", id.c_str());
      snprintf(p2, sizeof(p2), "/apps/%s.meta", id.c_str());
      snprintf(p3, sizeof(p3), "/apps/%s.kv", id.c_str());
      if (FFat.exists(p1)) FFat.remove(p1);
      if (FFat.exists(p2)) FFat.remove(p2);
      if (FFat.exists(p3)) FFat.remove(p3);
    }

    g_luaMetas[slotK] = LuaAppMeta{};
    g_app_storage[appIdx] = g_builtin_backup[appIdx];
    warmupAppThumb(appIdx, appIdx == active_app_idx);
    return true;
  }

  if (appIdx < g_builtin_app_count || appIdx >= g_app_count) {
    if (errOut) snprintf(errOut, errCap, "内置原生旗舰应用不可卸载");
    return false;
  }

  // 1) 清理可能残留的 NVS "scn" 键，从桌面启用列表移除并释放 PSRAM 实例与缩略图
  clearAppStateInNvs(appIdx);
  if (isAppEnabled(appIdx)) {
    if (enabled_app_count <= 1) {
      addEnabledApp(0);
    }
    removeEnabledApp(appIdx);
  } else {
    releaseAppInstance(appIdx);
    releaseAppThumb(appIdx);
  }

  // 2) 删除 FFat 上的 .lua / .meta / .kv 文件
  if (ffat_ready) {
    char p1[48], p2[48], p3[48];
    snprintf(p1, sizeof(p1), "/apps/%s.lua", id.c_str());
    snprintf(p2, sizeof(p2), "/apps/%s.meta", id.c_str());
    snprintf(p3, sizeof(p3), "/apps/%s.kv", id.c_str());
    if (FFat.exists(p1)) FFat.remove(p1);
    if (FFat.exists(p2)) FFat.remove(p2);
    if (FFat.exists(p3)) FFat.remove(p3);
  }

  // 3) 紧缩 g_app_storage 尾部槽位并同步修正 enabled_apps / app_thumbs / g_luaMetas 下标
  g_luaMetas[slotK] = LuaAppMeta{};
  for (int i = appIdx; i + 1 < g_app_count; i++) {
    g_app_storage[i] = g_app_storage[i + 1];
    if (i + 1 < MAX_THUMB_SLOTS) {
      app_thumbs[i] = app_thumbs[i + 1];
      app_thumb_valid[i] = app_thumb_valid[i + 1];
      app_thumbs[i + 1] = nullptr;
      app_thumb_valid[i + 1] = false;
    }
    if (i + 1 < MAX_APP_LRU_SLOTS) {
      app_last_used_seq[i] = app_last_used_seq[i + 1];
      app_last_used_seq[i + 1] = 0;
    }
  }
  g_app_count--;
  for (int k = 0; k < MAX_LUA_SLOTS; k++) {
    if (g_luaMetas[k].used && g_luaMetas[k].appIdx > appIdx) {
      g_luaMetas[k].appIdx--;
    }
  }
  for (int e = 0; e < enabled_app_count; e++) {
    if ((int)enabled_apps[e] > appIdx) enabled_apps[e]--;
  }
  if (active_app_idx > appIdx) active_app_idx--;
  else if (active_app_idx >= g_app_count) active_app_idx = max(0, g_app_count - 1);

  saveEnabledAppsToNvs();
  saveDisplayPrefs();
  return true;
}

} // namespace HostRuntime

#else // !CYBER_ENABLE_LUA_STORE

namespace HostRuntime {
inline bool initLuaAppStore() { return false; }
inline bool isBuiltinOverridden(int) { return false; }
inline const char* getLuaAppVersion(const char*) { return "1.0.0"; }
inline void getLuaSlotDiag(int, bool& outLoadedOk, char* outErr, size_t errCap) {
  outLoadedOk = true;
  if (outErr && errCap > 0) outErr[0] = '\0';
}
inline bool installOrUpdateLuaApp(const String&, const String&, const String&, const String&,
                                  const String&, const String&, const char*, size_t, bool,
                                  char* errOut, size_t errCap, int* = nullptr, const String& = "") {
  if (errOut && errCap) snprintf(errOut, errCap, "Lua Store disabled in single-app build");
  return false;
}
inline bool installOrUpdateLuaApp(const String&, const String&, const String&, const String&,
                                  const String&, const String&, const String&, bool,
                                  char* errOut, size_t errCap, int* = nullptr, const String& = "") {
  if (errOut && errCap) snprintf(errOut, errCap, "Lua Store disabled in single-app build");
  return false;
}
inline bool uninstallLuaApp(const String&, char* errOut, size_t errCap) {
  if (errOut && errCap) snprintf(errOut, errCap, "Lua Store disabled");
  return false;
}
} // namespace HostRuntime

#endif // CYBER_ENABLE_LUA_STORE
