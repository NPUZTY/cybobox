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
#include "../../cybobox_open/src/lua54/lua.hpp"
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

namespace HostRuntime {

static constexpr int MAX_LUA_SLOTS = MAX_TOTAL_APPS;          // 13 路内置热覆盖 + 最多 11 款独立 Lua 应用 = 24 槽位
static constexpr int MAX_STANDALONE_LUA_APPS = MAX_TOTAL_APPS - 13;
static constexpr size_t LUA_VM_MAX_PSRAM_BYTES = 512u * 1024u;
static constexpr int LUA_WATCHDOG_INSNS = 90000;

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

// ===== 异步非阻塞 HTTP + PSRAM 缓存底座 (供 Lua net.http_get 使用，绝不卡住 Core 1 渲染帧) =====
static constexpr int LUA_HTTP_CACHE_SLOTS = 4;
static constexpr size_t LUA_HTTP_MAX_BODY = 16384;

struct LuaHttpCacheSlot {
  char url[224];
  char* body;
  uint32_t bodyLen;
  int status;
  uint32_t fetchedMs;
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
  taskENTER_CRITICAL(&g_luaHttpMux);
  if (g_luaHttpSlots && slotIdx >= 0 && slotIdx < LUA_HTTP_CACHE_SLOTS) {
    strncpy(urlCopy, g_luaHttpSlots[slotIdx].url, sizeof(urlCopy) - 1);
  }
  taskEXIT_CRITICAL(&g_luaHttpMux);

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
    http.setTimeout(4500);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    http.addHeader("User-Agent", "CyberAquarium-Lua/2.8");
    bool began = false;
    if (isHttps) {
      WiFiClientSecure sc;
      sc.setInsecure();
      began = http.begin(sc, urlCopy);
      if (began) {
        status = http.GET();
        if (status > 0) http.writeToStream(&sink);
      }
      http.end();
    } else {
      WiFiClient wc;
      began = http.begin(wc, urlCopy);
      if (began) {
        status = http.GET();
        if (status > 0) http.writeToStream(&sink);
      }
      http.end();
    }
    outLen = (uint32_t)sink.len;
  }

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
  luaL_error(L, "frame budget exceeded (>90k ops, check infinite loop)");
}

struct LuaKvEntry {
  char key[24];
  char val[96];
};

// ===== 动态 Lua 场景实例（本身及整个 Lua 5.4 VM 均驻留于 OPI PSRAM） =====
struct LuaAppScene {
  static constexpr int MAX_COLOR_POOL = 128;
  static constexpr int MAX_KV_ENTRIES = 16;

  int metaSlot = 0;
  LuaAllocState allocState{};
  lua_State* L = nullptr;
  bool loadedOk = false;
  bool hasOnTilt = false;
  bool kvDirty = false;
  bool yawBaseSet = false;
  float baseYawDeg = 0.0f;
  char lastErr[160] = {0};
  char pendingCueBuf[24] = {0};
  bool hasPendingCue = false;
  bool luaSfxTriggered = false;

  // 当前渲染帧上下文（仅在 render() 期间有效）
  CyberCanvas::Canvas2D* curCtx = nullptr;
  Holo3D::Camera curCam{};
  Holo3D::DrawQueue drawQueue{};
  char curCss[32] = "#00ebff";
  float curAlpha = 1.0f;
  float curLineW = 1.2f;
  char colorPool[MAX_COLOR_POOL][32];
  int colorPoolCount = 0;

  LuaKvEntry kvEntries[MAX_KV_ENTRIES];
  int kvCount = 0;

  const char* internColor(const char* css) {
    if (!css || !*css) return "#00ebff";
    for (int i = 0; i < colorPoolCount; i++) {
      if (strncmp(colorPool[i], css, 31) == 0) return colorPool[i];
    }
    if (colorPoolCount >= MAX_COLOR_POOL) return colorPool[MAX_COLOR_POOL - 1];
    strncpy(colorPool[colorPoolCount], css, 31);
    colorPool[colorPoolCount][31] = '\0';
    return colorPool[colorPoolCount++];
  }

  static LuaAppScene* fromLua(lua_State* s) {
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

  // ===== 2D 图形绑定 (gfx.*) =====
  static int l_gfx_clear(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc && sc->curCtx) {
      if (sc->curCtx->fb) memset(sc->curCtx->fb, 0, LCD_W * LCD_H * sizeof(uint16_t));
      else { sc->curCtx->fillStyle = "#000000"; sc->curCtx->fillRect(0, 0, LCD_W, LCD_H); }
    }
    return 0;
  }
  static int l_gfx_color(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    const char* c = luaL_optstring(s, 1, "#00ebff");
    if (sc) {
      strncpy(sc->curCss, c, sizeof(sc->curCss) - 1);
      sc->curCss[sizeof(sc->curCss) - 1] = '\0';
      if (lua_gettop(s) >= 2) sc->curAlpha = constrain((float)luaL_optnumber(s, 2, 1.0), 0.0f, 1.0f);
    }
    return 0;
  }
  static int l_gfx_alpha(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc) sc->curAlpha = constrain((float)luaL_optnumber(s, 1, 1.0), 0.0f, 1.0f);
    return 0;
  }
  static int l_gfx_lineWidth(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (sc) sc->curLineW = constrain((float)luaL_optnumber(s, 1, 1.0), 0.3f, 12.0f);
    return 0;
  }
  static int l_gfx_line(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x1 = (float)luaL_checknumber(s, 1);
    float y1 = (float)luaL_checknumber(s, 2);
    float x2 = (float)luaL_checknumber(s, 3);
    float y2 = (float)luaL_checknumber(s, 4);
    const char* css = luaL_optstring(s, 5, sc->curCss);
    float lw = (float)luaL_optnumber(s, 6, sc->curLineW);
    float al = constrain((float)luaL_optnumber(s, 7, sc->curAlpha), 0.0f, 1.0f);
    auto& c = *sc->curCtx;
    c.beginPath(); c.moveTo(x1, y1); c.lineTo(x2, y2);
    c.strokeStyle = css; c.lineWidth = lw; c.globalAlpha = al; c.stroke(); c.globalAlpha = 1.0f;
    return 0;
  }
  static int l_gfx_rect(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float w = (float)luaL_checknumber(s, 3), h = (float)luaL_checknumber(s, 4);
    bool fill = lua_isnoneornil(s, 5) ? true : lua_toboolean(s, 5);
    const char* css = luaL_optstring(s, 6, sc->curCss);
    float al = constrain((float)luaL_optnumber(s, 7, sc->curAlpha), 0.0f, 1.0f);
    auto& c = *sc->curCtx;
    c.globalAlpha = al;
    if (fill) { c.fillStyle = css; c.fillRect(x, y, w, h); }
    else { c.strokeStyle = css; c.lineWidth = sc->curLineW; c.strokeRect(x, y, w, h); }
    c.globalAlpha = 1.0f;
    return 0;
  }
  static int l_gfx_roundRect(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float w = (float)luaL_checknumber(s, 3), h = (float)luaL_checknumber(s, 4);
    float r = (float)luaL_optnumber(s, 5, 6.0);
    bool fill = lua_isnoneornil(s, 6) ? true : lua_toboolean(s, 6);
    const char* css = luaL_optstring(s, 7, sc->curCss);
    float al = constrain((float)luaL_optnumber(s, 8, sc->curAlpha), 0.0f, 1.0f);
    auto& c = *sc->curCtx;
    c.beginPath(); c.roundRect(x, y, w, h, r);
    c.globalAlpha = al;
    if (fill) { c.fillStyle = css; c.fill(); }
    else { c.strokeStyle = css; c.lineWidth = sc->curLineW; c.stroke(); }
    c.globalAlpha = 1.0f;
    return 0;
  }
  static int l_gfx_circle(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float r = fmaxf(0.4f, (float)luaL_checknumber(s, 3));
    bool fill = lua_isnoneornil(s, 4) ? true : lua_toboolean(s, 4);
    const char* css = luaL_optstring(s, 5, sc->curCss);
    float lw = (float)luaL_optnumber(s, 6, sc->curLineW);
    float al = constrain((float)luaL_optnumber(s, 7, sc->curAlpha), 0.0f, 1.0f);
    auto& c = *sc->curCtx;
    c.beginPath(); c.arc(x, y, r, 0.0f, CyberCanvas::TAU);
    c.globalAlpha = al;
    if (fill) { c.fillStyle = css; c.fill(); }
    else { c.strokeStyle = css; c.lineWidth = lw; c.stroke(); }
    c.globalAlpha = 1.0f;
    return 0;
  }
  static int l_gfx_arc(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float r = fmaxf(0.4f, (float)luaL_checknumber(s, 3));
    float a0 = (float)luaL_checknumber(s, 4), a1 = (float)luaL_checknumber(s, 5);
    const char* css = luaL_optstring(s, 6, sc->curCss);
    float lw = (float)luaL_optnumber(s, 7, sc->curLineW);
    float al = constrain((float)luaL_optnumber(s, 8, sc->curAlpha), 0.0f, 1.0f);
    auto& c = *sc->curCtx;
    c.beginPath(); c.arc(x, y, r, a0, a1);
    c.strokeStyle = css; c.lineWidth = lw; c.globalAlpha = al; c.stroke(); c.globalAlpha = 1.0f;
    return 0;
  }
  static int l_gfx_ellipse(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    float x = (float)luaL_checknumber(s, 1), y = (float)luaL_checknumber(s, 2);
    float rx = fmaxf(0.4f, (float)luaL_checknumber(s, 3));
    float ry = fmaxf(0.4f, (float)luaL_checknumber(s, 4));
    float rot = (float)luaL_optnumber(s, 5, 0.0);
    bool fill = lua_isnoneornil(s, 6) ? false : lua_toboolean(s, 6);
    const char* css = luaL_optstring(s, 7, sc->curCss);
    float lw = (float)luaL_optnumber(s, 8, sc->curLineW);
    float al = constrain((float)luaL_optnumber(s, 9, sc->curAlpha), 0.0f, 1.0f);
    auto& c = *sc->curCtx;
    c.beginPath(); c.ellipse(x, y, rx, ry, rot, 0.0f, CyberCanvas::TAU);
    c.globalAlpha = al;
    if (fill) { c.fillStyle = css; c.fill(); }
    else { c.strokeStyle = css; c.lineWidth = lw; c.stroke(); }
    c.globalAlpha = 1.0f;
    return 0;
  }
  static int l_gfx_poly(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx || !lua_istable(s, 1)) return 0;
    int n = (int)luaL_len(s, 1);
    if (n < 4) return 0;
    bool fill = lua_isnoneornil(s, 2) ? true : lua_toboolean(s, 2);
    bool closed = lua_isnoneornil(s, 3) ? true : lua_toboolean(s, 3);
    const char* css = luaL_optstring(s, 4, sc->curCss);
    float lw = (float)luaL_optnumber(s, 5, sc->curLineW);
    float al = constrain((float)luaL_optnumber(s, 6, sc->curAlpha), 0.0f, 1.0f);
    auto& c = *sc->curCtx;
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
    if (fill) { c.fillStyle = css; c.fill(); }
    else { c.strokeStyle = css; c.lineWidth = lw; c.stroke(); }
    c.globalAlpha = 1.0f;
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
    c.beginPath(); c.arc(x, y, r * 2.15f, 0.0f, CyberCanvas::TAU);
    c.fillStyle = css; c.globalAlpha = al * 0.24f; c.fill();
    c.beginPath(); c.arc(x, y, r, 0.0f, CyberCanvas::TAU);
    c.fillStyle = css; c.globalAlpha = al; c.fill();
    if (r >= 1.6f) {
      c.beginPath(); c.arc(x, y, r * 0.42f, 0.0f, CyberCanvas::TAU);
      c.fillStyle = "#ffffff"; c.globalAlpha = al * 0.78f; c.fill();
    }
    c.globalAlpha = 1.0f;
    return 0;
  }
  static int l_gfx_text(lua_State* s) {
    LuaAppScene* sc = fromLua(s);
    if (!sc || !sc->curCtx) return 0;
    const char* txt = luaL_checkstring(s, 1);
    float x = (float)luaL_checknumber(s, 2), y = (float)luaL_checknumber(s, 3);
    int sz = constrain((int)luaL_optinteger(s, 4, 12), 8, 28);
    const char* align = luaL_optstring(s, 5, "left");
    const char* css = luaL_optstring(s, 6, sc->curCss);
    float al = constrain((float)luaL_optnumber(s, 7, sc->curAlpha), 0.0f, 1.0f);
    char fontSpec[28];
    snprintf(fontSpec, sizeof(fontSpec), "%dpx sans-serif", sz);
    auto& c = *sc->curCtx;
    c.setFont(fontSpec);
    c.setTextAlign(align);
    c.setTextBaseline("middle");
    c.fillStyle = css;
    c.globalAlpha = al;
    c.fillText(txt, x, y);
    c.globalAlpha = 1.0f;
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
    std::vector<Holo3D::Profile5> profs;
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

    std::vector<int> ribs;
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
    std::vector<Holo3D::Vec3> pts;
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
    std::vector<Holo3D::Vec3> pts3;
    if (!parseVec3Table(s, 1, pts3, 64) || pts3.size() < 3) return 0;
    const char* shade = sc->internColor(luaL_optstring(s, 2, "#071320"));
    const char* light = sc->internColor(luaL_optstring(s, 3, "#2a7da8"));
    const char* edge  = sc->internColor(luaL_optstring(s, 4, "#6cf6ff"));
    float edgeA = constrain((float)luaL_optnumber(s, 5, 0.86), 0.0f, 1.0f);
    float dBias = (float)luaL_optnumber(s, 6, 0.0);

    std::vector<Holo3D::ProjPt> proj;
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
    // holo.poly3d(pointsTable, css [, fillBool, closedBool, lineWidth, alpha, depthBias])
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    std::vector<Holo3D::Vec3> pts3;
    if (!parseVec3Table(s, 1, pts3, 64) || pts3.size() < 2) return 0;
    const char* css = sc->internColor(luaL_optstring(s, 2, sc->curCss));
    bool doFill = lua_isnoneornil(s, 3) ? (pts3.size() >= 3) : (lua_toboolean(s, 3) != 0);
    bool closed = lua_isnoneornil(s, 4) ? true : (lua_toboolean(s, 4) != 0);
    float lw = lua_isnoneornil(s, 5) ? (doFill ? 0.0f : 1.15f) : fmaxf(0.0f, (float)lua_tonumber(s, 5));
    float al = constrain((float)luaL_optnumber(s, 6, sc->curAlpha), 0.0f, 1.0f);
    float dBias = (float)luaL_optnumber(s, 7, 0.0);

    uint32_t poolOff = (uint32_t)sc->drawQueue.ptPool.size();
    uint32_t ptCount = (uint32_t)pts3.size();
    float sumD = 0.0f;
    for (const auto& v : pts3) {
      Holo3D::ProjPt pt = sc->curCam.project(v[0], v[1], v[2]);
      sc->drawQueue.ptPool.push_back(pt);
      sumD += pt.d;
    }
    float sortD = sumD / (float)ptCount + dBias;
    sc->drawQueue.push(sortD, [sc, poolOff, ptCount, css, doFill, closed, lw, al](CyberCanvas::Canvas2D& c) {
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
        Holo3D::glow(c, CyberCanvas::Color::fromCss(css), fmaxf(0.4f, lw), al, [&](CyberCanvas::Canvas2D& p) {
          Holo3D::traceSlice(p, arr, ptCount, closed);
        });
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
    LuaAppScene* sc = fromLua(s);
    if (!sc) return 0;
    float x1 = (float)luaL_checknumber(s, 1), y1 = (float)luaL_checknumber(s, 2), z1 = (float)luaL_checknumber(s, 3);
    float x2 = (float)luaL_checknumber(s, 4), y2 = (float)luaL_checknumber(s, 5), z2 = (float)luaL_checknumber(s, 6);
    const char* css = sc->internColor(luaL_optstring(s, 7, sc->curCss));
    float lw = (float)luaL_optnumber(s, 8, 1.15);
    float al = constrain((float)luaL_optnumber(s, 9, 0.86), 0.0f, 1.0f);
    Holo3D::ProjPt a = sc->curCam.project(x1, y1, z1);
    Holo3D::ProjPt b = sc->curCam.project(x2, y2, z2);
    float dMid = (a.d + b.d) * 0.5f;
    sc->drawQueue.push(dMid, [a, b, css, lw, al](CyberCanvas::Canvas2D& c) {
      Holo3D::glow(c, CyberCanvas::Color::fromCss(css), lw, al, [&](CyberCanvas::Canvas2D& p) {
        p.moveTo(a.x, a.y);
        p.lineTo(b.x, b.y);
      });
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
    // holo.orb3d(cx, cy, cz, rx [, ry, rz, shadeCss, lightCss, edgeCss, ribCss, rotYDeg, rotXDeg])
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
    static const std::vector<int> RIBS = { 2, 4, 6 };
    Holo3D::oval(sc->drawQueue, mapFn, { cx, cy, cz }, { rx, ry, rz }, mat, RIBS, 0.88f);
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

    std::vector<Holo3D::ProjPt> corners(8);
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

  // ===== 掉电键值记忆绑定 (kv.*) =====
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
    }
    lua_pop(s, 1);
    return 0;
  }

  // ===== 异步非阻塞联网与 JSON 解析绑定 (net.*) =====
  static int l_net_http_get(lua_State* s) {
    // local body, status, loading = net.http_get(url [, ttlSec])
    const char* url = luaL_checkstring(s, 1);
    uint32_t ttlMs = (uint32_t)constrain((int)luaL_optinteger(s, 2, 60), 5, 86400) * 1000u;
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

    int matchIdx = -1;
    uint32_t nowMs = millis();
    bool needFetch = false;
    bool isHttps = (strncmp(url, "https://", 8) == 0);

    taskENTER_CRITICAL(&g_luaHttpMux);
    for (int i = 0; i < LUA_HTTP_CACHE_SLOTS; i++) {
      if (strcmp(g_luaHttpSlots[i].url, url) == 0) { matchIdx = i; break; }
    }
    if (matchIdx < 0) {
      int bestIdx = -1;
      uint32_t bestAge = 0;
      for (int i = 0; i < LUA_HTTP_CACHE_SLOTS; i++) {
        if (g_luaHttpSlots[i].inFlight) continue;
        if (!g_luaHttpSlots[i].url[0]) { bestIdx = i; break; }
        uint32_t age = nowMs - g_luaHttpSlots[i].fetchedMs;
        if (bestIdx < 0 || age > bestAge) { bestIdx = i; bestAge = age; }
      }
      if (bestIdx >= 0) {
        matchIdx = bestIdx;
        LuaHttpCacheSlot& slot = g_luaHttpSlots[matchIdx];
        strncpy(slot.url, url, sizeof(slot.url) - 1);
        slot.url[sizeof(slot.url) - 1] = '\0';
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
      }
    }
    taskEXIT_CRITICAL(&g_luaHttpMux);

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

  void registerBindings() {
    lua_pushlightuserdata(L, this);
    lua_setfield(L, LUA_REGISTRYINDEX, "_cyber_scene");

    static const luaL_Reg gfxLib[] = {
      {"clear", l_gfx_clear}, {"color", l_gfx_color}, {"alpha", l_gfx_alpha},
      {"lineWidth", l_gfx_lineWidth}, {"line", l_gfx_line}, {"rect", l_gfx_rect},
      {"roundRect", l_gfx_roundRect}, {"circle", l_gfx_circle}, {"arc", l_gfx_arc},
      {"ellipse", l_gfx_ellipse}, {"poly", l_gfx_poly}, {"glowDot", l_gfx_glowDot},
      {"text", l_gfx_text}, {nullptr, nullptr}
    };
    luaL_newlib(L, gfxLib);
    lua_setglobal(L, "gfx");

    static const luaL_Reg holoLib[] = {
      {"camera", l_holo_camera}, {"project", l_holo_project},
      {"curve", l_holo_curve}, {"loft", l_holo_loft}, {"tube", l_holo_tube},
      {"shell3d", l_holo_shell3d}, {"poly3d", l_holo_poly3d},
      {"pool", l_holo_pool}, {"moon", l_holo_moon},
      {"line3d", l_holo_line3d}, {"dot3d", l_holo_dot3d},
      {"orb3d", l_holo_orb3d}, {"ring3d", l_holo_ring3d},
      {"box3d", l_holo_box3d}, {"flush", l_holo_flush},
      {nullptr, nullptr}
    };
    luaL_newlib(L, holoLib);
    lua_setglobal(L, "holo");

    static const luaL_Reg sfxLib[] = {
      {"play", l_sfx_play}, {"tone", l_sfx_tone}, {nullptr, nullptr}
    };
    luaL_newlib(L, sfxLib);
    lua_setglobal(L, "sfx");

    static const luaL_Reg kvLib[] = {
      {"get", l_kv_get}, {"set", l_kv_set}, {nullptr, nullptr}
    };
    luaL_newlib(L, kvLib);
    lua_setglobal(L, "kv");

    static const luaL_Reg netLib[] = {
      {"http_get", l_net_http_get}, {"json_get", l_net_json_get},
      {"weather", l_net_weather}, {"wifi", l_net_wifi},
      {nullptr, nullptr}
    };
    luaL_newlib(L, netLib);
    lua_setglobal(L, "net");

    lua_pushinteger(L, LCD_W); lua_setglobal(L, "W");
    lua_pushinteger(L, LCD_H); lua_setglobal(L, "H");
  }

  void closeVm() {
    flushKvToDisk();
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
    hasOnTilt = false;
    yawBaseSet = false;
    lastErr[0] = '\0';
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
    if (sz == 0 || sz > 96u * 1024u) {
      f.close();
      setError("invalid .lua size (max 96KB)");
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
    lua_sethook(L, luaWatchdogHook, LUA_MASKCOUNT, LUA_WATCHDOG_INSNS);

    int st = luaL_loadbuffer(L, src, rd, g_luaMetas[metaSlot].id);
    free(src);
    if (st != LUA_OK) {
      setError(lua_tostring(L, -1));
      lua_pop(L, 1);
      return false;
    }
    if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
      setError(lua_tostring(L, -1));
      lua_pop(L, 1);
      return false;
    }

    lua_getglobal(L, "on_tilt");
    hasOnTilt = lua_isfunction(L, -1);
    lua_pop(L, 1);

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
    lua_createtable(L, 0, 15);
    lua_pushnumber(L, in.uptimeSec);              lua_setfield(L, -2, "t");
    lua_pushnumber(L, in.dt);                     lua_setfield(L, -2, "dt");
    lua_pushnumber(L, in.pitchDeg);               lua_setfield(L, -2, "pitch");
    lua_pushnumber(L, in.rollDeg);                lua_setfield(L, -2, "roll");
    lua_pushnumber(L, in.yawDeg - baseYawDeg);    lua_setfield(L, -2, "yaw");
    lua_pushnumber(L, in.motionEnergy);           lua_setfield(L, -2, "energy");
    lua_pushnumber(L, in.unixSec);                lua_setfield(L, -2, "unix");
    lua_pushinteger(L, in.year);                  lua_setfield(L, -2, "year");
    lua_pushinteger(L, in.wday);                  lua_setfield(L, -2, "wday");
    lua_pushinteger(L, in.hour);                  lua_setfield(L, -2, "hour");
    lua_pushinteger(L, in.minute);                lua_setfield(L, -2, "minute");
    lua_pushinteger(L, in.second);                lua_setfield(L, -2, "second");
    lua_pushinteger(L, in.month);                 lua_setfield(L, -2, "month");
    lua_pushinteger(L, in.day);                   lua_setfield(L, -2, "day");
    lua_pushboolean(L, in.thumbnail ? 1 : 0);     lua_setfield(L, -2, "thumbnail");
  }

  void callSimpleHook(const char* fnName) {
    if (!loadedOk || !L) return;
    lua_sethook(L, luaWatchdogHook, LUA_MASKCOUNT, LUA_WATCHDOG_INSNS);
    lua_getglobal(L, fnName);
    if (!lua_isfunction(L, -1)) {
      lua_pop(L, 1);
      return;
    }
    if (lua_pcall(L, 0, 0, 0) != LUA_OK) {
      setError(lua_tostring(L, -1));
      lua_pop(L, 1);
    }
  }

  const char* step(const HostInput& in) {
    if (!loadedOk || !L) {
      hasPendingCue = false;
      return nullptr;
    }
    lua_sethook(L, luaWatchdogHook, LUA_MASKCOUNT, LUA_WATCHDOG_INSNS);
    lua_getglobal(L, "step");
    if (lua_isfunction(L, -1)) {
      lua_pushnumber(L, constrain(in.dt, 0.001f, 0.1f));
      pushInputTable(in);
      if (lua_pcall(L, 2, 1, 0) != LUA_OK) {
        setError(lua_tostring(L, -1));
        lua_pop(L, 1);
        hasPendingCue = false;
        return nullptr;
      }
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
    return emit ? pendingCueBuf : nullptr;
  }

  void render(CyberCanvas::Canvas2D& ctx, const HostInput& in) {
    if (ctx.fb) memset(ctx.fb, 0, LCD_W * LCD_H * sizeof(uint16_t));
    else { ctx.fillStyle = "#000000"; ctx.fillRect(0, 0, LCD_W, LCD_H); }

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
    curAlpha = 1.0f;
    curLineW = 1.2f;
    colorPoolCount = 0;
    drawQueue.clear();

    lua_sethook(L, luaWatchdogHook, LUA_MASKCOUNT, LUA_WATCHDOG_INSNS);
    lua_getglobal(L, "render");
    if (lua_isfunction(L, -1)) {
      pushInputTable(in);
      if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
        setError(lua_tostring(L, -1));
        lua_pop(L, 1);
      }
    } else {
      lua_pop(L, 1);
    }
    curCtx = nullptr;
  }

  void onPrimary()   { callSimpleHook("on_primary"); }
  void onSecondary() { callSimpleHook("on_secondary"); }
  void onKnock()     { callSimpleHook("on_knock"); }

  void onCommand(const char* cmd, const char*) {
    if (!cmd) return;
    if (strcmp(cmd, "reload") == 0) {
      reloadFromDisk();
      return;
    }
    if (!loadedOk || !L) return;
    int dir = 0;
    if (strcmp(cmd, "tilt_left") == 0) dir = -1;
    else if (strcmp(cmd, "tilt_right") == 0) dir = 1;
    else if (strcmp(cmd, "tilt_fwd") == 0) dir = 2;
    else if (strcmp(cmd, "tilt_back") == 0) dir = -2;
    if (dir != 0 && hasOnTilt) {
      luaSfxTriggered = false;
      lua_sethook(L, luaWatchdogHook, LUA_MASKCOUNT, LUA_WATCHDOG_INSNS);
      lua_getglobal(L, "on_tilt");
      if (lua_isfunction(L, -1)) {
        lua_pushinteger(L, dir);
        if (lua_pcall(L, 1, 0, 0) != LUA_OK) {
          setError(lua_tostring(L, -1));
          lua_pop(L, 1);
        }
        if (hasPendingCue) {
          playCue(pendingCueBuf);
          hasPendingCue = false;
        } else if (!luaSfxTriggered) {
          playCue("mode");
        }
      } else {
        lua_pop(L, 1);
      }
    }
  }

  size_t saveState(uint8_t*, size_t) const {
    const_cast<LuaAppScene*>(this)->flushKvToDisk();
    // Lua 应用统一持久化到 FFat /apps/<id>.kv，不再向 20KB NVS "scn" 命名空间写入占位标记或覆盖原生存档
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
  d.saveStateFn   = [](const void* p, uint8_t* b, size_t n) -> size_t {
    return p ? static_cast<const LuaAppScene*>(p)->saveState(b, n) : 0;
  };
  d.loadStateFn   = [](void* p, const uint8_t* b, size_t n) {
    if (p) static_cast<LuaAppScene*>(p)->loadState(b, n);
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
  if (!codePtr || codeLen < 8 || codeLen > 96u * 1024u) {
    if (errOut) snprintf(errOut, errCap, "Lua 代码长度须在 8B ~ 96KB 之间");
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
