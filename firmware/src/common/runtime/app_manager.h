#pragma once
/*
 * CyberAquarium Runtime · 应用库、动态启用列表 (最多 10 个)、缩略图缓存与 PSRAM LRU 管理
 */

namespace HostRuntime {

// ===== 应用 PSRAM 静态缩略图快照缓存（Switch/iOS 式零开销 48FPS 丝滑主轮盘！） =====
static constexpr int THUMB_W = (int)(LCD_W * HOME_PREVIEW_SCALE + 0.5f); // 173
static constexpr int THUMB_H = (int)(LCD_H * HOME_PREVIEW_SCALE + 0.5f); // 130
static constexpr int MAX_THUMB_SLOTS = 24;
uint16_t* app_thumbs[MAX_THUMB_SLOTS] = {nullptr};
bool app_thumb_valid[MAX_THUMB_SLOTS] = {false};

void captureAppThumb(int idx, const uint16_t* fullFb) {
  if (!fullFb || idx < 0 || idx >= MAX_THUMB_SLOTS) return;
  if (!app_thumbs[idx]) {
    app_thumbs[idx] = (uint16_t*)ps_malloc(THUMB_W * THUMB_H * sizeof(uint16_t));
    if (!app_thumbs[idx]) return;
  }
  uint16_t* dst = app_thumbs[idx];
  const float sxStep = (float)LCD_W / (float)THUMB_W;
  const float syStep = (float)LCD_H / (float)THUMB_H;
  for (int y = 0; y < THUMB_H; y++) {
    int sy0 = min(LCD_H - 1, (int)(y * syStep));
    int sy1 = min(LCD_H - 1, sy0 + 1);
    const uint16_t* r0 = fullFb + sy0 * LCD_W;
    const uint16_t* r1 = fullFb + sy1 * LCD_W;
    uint16_t* outRow = dst + y * THUMB_W;
    for (int x = 0; x < THUMB_W; x++) {
      int sx0 = min(LCD_W - 1, (int)(x * sxStep));
      int sx1 = min(LCD_W - 1, sx0 + 1);
      outRow[x] = blendNeonQuad565(r0[sx0], r0[sx1], r1[sx0], r1[sx1]);
    }
  }
  app_thumb_valid[idx] = true;
}

void releaseAppThumb(int idx) {
  if (idx < 0 || idx >= MAX_THUMB_SLOTS) return;
  if (app_thumbs[idx]) {
    free(app_thumbs[idx]);
    app_thumbs[idx] = nullptr;
  }
  app_thumb_valid[idx] = false;
}

void blitAppThumb(uint16_t* dstFb, const uint16_t* thumb, int dstX, int dstY) {
  if (!dstFb) return;
  memset(dstFb, 0, LCD_W * LCD_H * sizeof(uint16_t));
  if (!thumb) return;
  for (int y = 0; y < THUMB_H; y++) {
    int dy = dstY + y;
    if (dy < 0 || dy >= LCD_H) continue;
    int srcStart = 0, dstStart = dstX, copyW = THUMB_W;
    if (dstStart < 0) { srcStart = -dstStart; copyW += dstStart; dstStart = 0; }
    if (dstStart + copyW > LCD_W) { copyW = LCD_W - dstStart; }
    if (copyW > 0) {
      memcpy(dstFb + dy * LCD_W + dstStart, thumb + y * THUMB_W + srcStart, copyW * sizeof(uint16_t));
    }
  }
}

// ===== NVS 设置持久化与 PSRAM 多应用懒加载切换 =====
void saveDisplayPrefs() {
  uint8_t curApp = (uint8_t)constrain(active_app_idx, 0, max(0, g_app_count - 1));
  prefs.begin("disp", false);
  if (prefs.getUChar("app", 255) != curApp)               prefs.putUChar("app", curApp);
  if (prefs.getUChar("bri", 255) != lcd_brightness)       prefs.putUChar("bri", lcd_brightness);
  if (prefs.getUChar("rot", 255) != lcd_madctl_idx)       prefs.putUChar("rot", lcd_madctl_idx);
  if (prefs.getUChar("pwr", 255) != power_save_mode)      prefs.putUChar("pwr", power_save_mode);
  if (prefs.getBool("wifi_on", !wifi_enabled) != wifi_enabled) prefs.putBool("wifi_on", wifi_enabled);
  if (prefs.getBool("mut2", !audio_muted) != audio_muted) prefs.putBool("mut2", audio_muted);
  if (prefs.getUChar("vol", 255) != audio_volume)         prefs.putUChar("vol", audio_volume);
  if (prefs.getUChar("vol3", 255) != audio_volume)        prefs.putUChar("vol3", audio_volume);
  if (prefs.getBool("dnd", !dnd_enabled) != dnd_enabled)  prefs.putBool("dnd", dnd_enabled);
  if (prefs.getBool("aslp", !auto_sleep_enabled) != auto_sleep_enabled) prefs.putBool("aslp", auto_sleep_enabled);
  if (prefs.getBool("mir", !mirror_mode) != mirror_mode)  prefs.putBool("mir", mirror_mode);
  prefs.end();
  nvs_prefs_dirty = false;
}

inline void markDisplayPrefsDirty() {
  nvs_prefs_dirty = true;
  nvs_prefs_dirty_ms = millis();
}

inline void markAppStateDirty(int idx) {
  if (idx >= 0 && idx < 32) {
    nvs_app_dirty_mask |= (1u << idx);
    nvs_app_dirty_ms = millis();
  }
}

static constexpr int MAX_APP_LRU_SLOTS = 32;
uint32_t app_last_used_seq[MAX_APP_LRU_SLOTS] = {0};
uint32_t app_lru_seq_counter = 0;

static constexpr size_t MAX_APP_STATE_BYTES = 1024;
static uint8_t* g_nvs_state_scratch = nullptr;

void saveAppStateToNvs(int idx) {
#ifdef ARDUINO
  if (!g_apps || idx < 0 || idx >= g_app_count) return;
  const HostAppDesc& slot = g_apps[idx];
  if (!slot.instance || !slot.saveStateFn || !slot.id || !*slot.id) return;
  if (!g_nvs_state_scratch) {
    g_nvs_state_scratch = (uint8_t*)ps_malloc(MAX_APP_STATE_BYTES * 2);
    if (!g_nvs_state_scratch) g_nvs_state_scratch = (uint8_t*)malloc(MAX_APP_STATE_BYTES * 2);
    if (!g_nvs_state_scratch) return;
  }
  uint8_t* buf  = g_nvs_state_scratch;
  uint8_t* prev = g_nvs_state_scratch + MAX_APP_STATE_BYTES;
  size_t len = slot.saveStateFn(slot.instance, buf, MAX_APP_STATE_BYTES);
  if (idx < 32) nvs_app_dirty_mask &= ~(1u << idx);
  if (len == 0 || len > MAX_APP_STATE_BYTES) return;

  prefs.begin("scn", false);
  size_t prevLen = prefs.getBytesLength(slot.id);
  bool changed = (prevLen != len);
  if (!changed && prevLen > 0 && prevLen <= MAX_APP_STATE_BYTES) {
    prefs.getBytes(slot.id, prev, prevLen);
    changed = (memcmp(buf, prev, len) != 0);
  }
  if (changed) {
    prefs.putBytes(slot.id, buf, len);
  }
  prefs.end();
#else
  (void)idx;
#endif
}

// 后台防抖落盘：交互停顿 >=2.5s 且不在缩放动画期间才写 Flash，每次最多落盘 1 项，杜绝交互瞬时卡顿
inline void flushPendingNvsSaves(uint32_t now, bool forceNow = false) {
#ifdef ARDUINO
  if (!forceNow) {
    if (nav_state == NAV_ZOOMING_IN || nav_state == NAV_ZOOMING_OUT) return;
  }
  if (nvs_prefs_dirty && (forceNow || (uint32_t)(now - nvs_prefs_dirty_ms) >= 2200u)) {
    saveDisplayPrefs();
    if (!forceNow) return;
  }
  if (nvs_app_dirty_mask != 0u && (forceNow || (uint32_t)(now - nvs_app_dirty_ms) >= 2500u)) {
    int limit = min(g_app_count, 32);
    for (int i = 0; i < limit; i++) {
      if (nvs_app_dirty_mask & (1u << i)) {
        nvs_app_dirty_mask &= ~(1u << i);
        saveAppStateToNvs(i);
        if (!forceNow) return;
      }
    }
  }
#else
  (void)now; (void)forceNow;
#endif
}

void loadAppStateFromNvs(int idx) {
#ifdef ARDUINO
  if (!g_apps || idx < 0 || idx >= g_app_count) return;
  HostAppDesc& slot = g_apps[idx];
  if (!slot.instance || !slot.loadStateFn || !slot.id || !*slot.id) return;
  prefs.begin("scn", true);
  size_t len = prefs.getBytesLength(slot.id);
  if (len > 0 && len <= MAX_APP_STATE_BYTES) {
    uint8_t* buf = (uint8_t*)ps_malloc(len);
    if (!buf) buf = (uint8_t*)malloc(len);
    if (buf && prefs.getBytes(slot.id, buf, len) == len) {
      slot.loadStateFn(slot.instance, buf, len);
    }
    if (buf) free(buf);
  }
  prefs.end();
#else
  (void)idx;
#endif
}

void clearAppStateInNvs(int idx) {
#ifdef ARDUINO
  if (!g_apps || idx < 0 || idx >= g_app_count) return;
  const HostAppDesc& slot = g_apps[idx];
  if (!slot.id || !*slot.id) return;
  prefs.begin("scn", false);
  prefs.remove(slot.id);
  prefs.end();
#else
  (void)idx;
#endif
}

void releaseAppInstance(int idx) {
  if (!g_apps || idx < 0 || idx >= g_app_count) return;
  saveAppStateToNvs(idx);
  HostAppDesc& slot = g_apps[idx];
  if (slot.instance && slot.destroyFn) {
    slot.destroyFn(slot.instance);
    slot.instance = nullptr;
  }
  if (idx < MAX_APP_LRU_SLOTS) {
    app_last_used_seq[idx] = 0;
  }
}

int findLruCachedApp(int excludeIdx) {
  if (!g_apps) return -1;
  int bestIdx = -1;
  uint32_t bestSeq = 0xFFFFFFFFu;
  int limit = min(g_app_count, MAX_APP_LRU_SLOTS);
  for (int i = 0; i < limit; i++) {
    if (i == excludeIdx || !g_apps[i].instance || !g_apps[i].destroyFn) continue;
    uint32_t seq = app_last_used_seq[i];
    if (bestIdx < 0 || seq < bestSeq) {
      bestIdx = i;
      bestSeq = seq;
    }
  }
  return bestIdx;
}

void onAppInstantiatedHook(int idx);

HostAppDesc* ensureAppInstance(int idx) {
  if (!g_apps || g_app_count <= 0) return nullptr;
  int clamped = constrain(idx, 0, g_app_count - 1);
  HostAppDesc& slot = g_apps[clamped];
  if (!slot.instance && slot.createInPsram) {
#ifdef ARDUINO
    // 优先永久保留已打开的应用实时状态；内部 DRAM 低于 48KB 安全水位时先完整存 NVS 再按 LRU 释放，保证 Wi-Fi/Web/Lua/USB 充裕内存
    constexpr size_t MIN_FREE_DRAM_EMERGENCY = 48u * 1024u;
    constexpr size_t MIN_FREE_PSRAM          = 256u * 1024u;
    while (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < MIN_FREE_DRAM_EMERGENCY ||
           ESP.getFreePsram() < MIN_FREE_PSRAM) {
      int victim = findLruCachedApp(clamped);
      if (victim < 0) break;
      releaseAppInstance(victim);
    }
#endif
    slot.instance = slot.createInPsram();
#ifdef ARDUINO
    while (!slot.instance) {
      int victim = findLruCachedApp(clamped);
      if (victim < 0) break;
      releaseAppInstance(victim);
      slot.instance = slot.createInPsram();
    }
    while (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) < (38u * 1024u)) {
      int victim = findLruCachedApp(clamped);
      if (victim < 0) break;
      releaseAppInstance(victim);
    }
    if (slot.instance) {
      loadAppStateFromNvs(clamped);
      onAppInstantiatedHook(clamped);
    }
    Serial.printf("[MULTI-APP] Loaded #%d (%s) bytes=%u freePSRAM=%uKB freeDRAM=%uKB\n",
                  clamped, slot.id, (unsigned)slot.sceneBytes,
                  (unsigned)(ESP.getFreePsram() / 1024),
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024));
#endif
  }
  if (slot.instance && clamped < MAX_APP_LRU_SLOTS) {
    app_last_used_seq[clamped] = ++app_lru_seq_counter;
  }
  return slot.instance ? &slot : nullptr;
}

HostAppDesc* activeApp() {
  return ensureAppInstance(active_app_idx);
}

bool switchToApp(int nextIdx, bool persistNow = false, bool showSwitchToast = false) {
  if (!g_apps || g_app_count <= 0) return false;
  int wrapped = nextIdx % g_app_count;
  if (wrapped < 0) wrapped += g_app_count;
  if (active_app_idx >= 0 && active_app_idx < g_app_count && active_app_idx != wrapped) {
    stopAudioImmediate();
    if (nav_state == NAV_IN_SCENE && work_fb) {
      captureAppThumb(active_app_idx, work_fb);
    }
    HostAppDesc* prev = &g_apps[active_app_idx];
    if (prev->id && strcmp(prev->id, "fireworks") == 0 && prev->instance && prev->onCommandFn) {
      prev->onCommandFn(prev->instance, "exit", "");
    }
    if (prev->instance && prev->onCommandFn) {
      prev->onCommandFn(prev->instance, "flush_kv", "");
    }
    markAppStateDirty(active_app_idx);
  }
  HostAppDesc* target = ensureAppInstance(wrapped);
  if (!target) return false;
  active_app_idx = wrapped;
  if (persistNow) saveDisplayPrefs();
  else markDisplayPrefsDirty();
  if (showSwitchToast) {
    char buf[96];
    snprintf(buf, sizeof(buf), "已切换 %d/%d · %s",
             active_app_idx + 1, g_app_count,
             target->shortName ? target->shortName : target->name);
    showToast(buf, 1.25f);
  }
  return true;
}

// 仅在网页端用户手动点击「刷新/重置」时调用：清除该应用 NVS 记忆并重新初始化
inline bool resetAppState(int appIdx) {
  if (!g_apps || appIdx < 0 || appIdx >= g_app_count) return false;
  clearAppStateInNvs(appIdx);
  HostAppDesc* slot = ensureAppInstance(appIdx);
  if (!slot || !slot->instance) return false;
  if (slot->initFn) {
    slot->initFn(slot->instance);
  }
  saveAppStateToNvs(appIdx);
  if (work_fb && slot->stepFn && slot->renderFn) {
    HostInput initIn;
    initIn.uptimeSec = 0.5f;
    initIn.dt = 0.04f;
    initIn.mirror = mirror_mode;
    initIn.muted = true;
    initIn.thumbnail = true;
    slot->stepFn(slot->instance, initIn);
    canvas.resetState();
    slot->renderFn(slot->instance, canvas, initIn);
    captureAppThumb(appIdx, work_fb);
  }
  return true;
}

// ===== 用户自定义桌面应用列表管理（最多 10 个 · 自由添加/取消/设上限 · NVS 持久化） =====
inline bool isAppEnabled(int appIdx) {
  for (int i = 0; i < enabled_app_count; i++) {
    if ((int)enabled_apps[i] == appIdx) return true;
  }
  return false;
}

inline int findEnabledPos(int appIdx) {
  for (int i = 0; i < enabled_app_count; i++) {
    if ((int)enabled_apps[i] == appIdx) return i;
  }
  return -1;
}

inline int getEnabledAppIdx(int pos) {
  if (enabled_app_count <= 0) return 0;
  int p = constrain(pos, 0, enabled_app_count - 1);
  return constrain((int)enabled_apps[p], 0, max(0, g_app_count - 1));
}

inline int findAppIdxByIdOrNum(const String& val) {
  if (!g_apps || g_app_count <= 0) return -1;
  if (val.length() > 0 && isDigit(val[0])) {
    int n = val.toInt();
    return (n >= 0 && n < g_app_count) ? n : -1;
  }
  for (int i = 0; i < g_app_count; i++) {
    if (g_apps[i].id && val == g_apps[i].id) return i;
  }
  return -1;
}

inline void saveEnabledAppsToNvs() {
  prefs.begin("disp", false);
  prefs.putUChar("max_app", max_enabled_apps);
  String csv = "";
  for (int i = 0; i < enabled_app_count; i++) {
    int idx = (int)enabled_apps[i];
    if (idx >= 0 && idx < g_app_count && g_apps[idx].id) {
      if (csv.length() > 0) csv += ",";
      csv += g_apps[idx].id;
    }
  }
  prefs.putString("en_apps", csv);
  prefs.end();
}

inline void loadEnabledAppsFromNvs() {
  prefs.begin("disp", true);
  String csv = prefs.getString("en_apps", "");
  prefs.end();

  max_enabled_apps = MAX_ENABLED_APPS_HARD;
  enabled_app_count = 0;

  if (csv.length() > 0 && g_apps && g_app_count > 0) {
    int start = 0;
    while (start < (int)csv.length() && enabled_app_count < (int)max_enabled_apps) {
      int comma = csv.indexOf(',', start);
      String token = (comma >= 0) ? csv.substring(start, comma) : csv.substring(start);
      token.trim();
      for (int i = 0; i < g_app_count; i++) {
        if (g_apps[i].id && token == g_apps[i].id && !isAppEnabled(i)) {
          enabled_apps[enabled_app_count++] = (uint8_t)i;
          break;
        }
      }
      if (comma < 0) break;
      start = comma + 1;
    }
  }

  // 首次开机或配置无效时：默认按顺序启用内置应用（最多不超过 max_enabled_apps）
  if (enabled_app_count == 0 && g_app_count > 0) {
    int n = min(g_app_count, (int)max_enabled_apps);
    for (int i = 0; i < n; i++) enabled_apps[enabled_app_count++] = (uint8_t)i;
  } else if (g_apps && g_app_count > 0) {
    // 一次性升级迁移：旧版 NVS en_apps 未包含新增内置「圣诞树(xmas)」时自动挂载到主桌面
    prefs.begin("disp", true);
    bool migXmas = prefs.getBool("mig_xmas1", false);
    prefs.end();
    if (!migXmas) {
      int xmasIdx = -1;
      for (int i = 0; i < g_app_count; i++) {
        if (g_apps[i].id && strcmp(g_apps[i].id, "xmas") == 0) { xmasIdx = i; break; }
      }
      if (xmasIdx >= 0 && !isAppEnabled(xmasIdx) && enabled_app_count < (int)max_enabled_apps) {
        enabled_apps[enabled_app_count++] = (uint8_t)xmasIdx;
        saveEnabledAppsToNvs();
      }
      prefs.begin("disp", false);
      prefs.putBool("mig_xmas1", true);
      prefs.end();
    }
  }

  // 确保 active_app_idx 落在已启用列表内
  if (!isAppEnabled(active_app_idx) && enabled_app_count > 0) {
    active_app_idx = (int)enabled_apps[0];
  }
  int pos = findEnabledPos(active_app_idx);
  home_sel_idx = (pos >= 0) ? pos : 0;
}

// 预热单个应用实例并生成 1 帧主轮盘静态缩略图（供开机及动态添加应用时调用）
inline void warmupAppThumb(int appIdx, bool keepLoaded = true) {
  if (!g_apps || appIdx < 0 || appIdx >= g_app_count || !work_fb) return;
  bool wasLoaded = (g_apps[appIdx].instance != nullptr);
  HostAppDesc* slot = ensureAppInstance(appIdx);
  if (slot && slot->instance && slot->stepFn && slot->renderFn) {
    HostInput initIn;
    fillTime(initIn);
    initIn.uptimeSec = 0.5f + (float)(esp_random() % 300) * 0.05f;
    initIn.dt = 0.04f;
    initIn.mirror = mirror_mode;
    initIn.muted = true;
    initIn.thumbnail = true;
    int warmupSteps = 2 + (int)(esp_random() % 7);
    for (int k = 0; k < warmupSteps; k++) {
      initIn.uptimeSec += 0.04f;
      slot->stepFn(slot->instance, initIn);
    }
    canvas.resetState();
    slot->renderFn(slot->instance, canvas, initIn);
    captureAppThumb(appIdx, work_fb);
  }
  if (!keepLoaded && !wasLoaded && g_apps[appIdx].instance && g_apps[appIdx].destroyFn) {
    // 仅释放开机临时缩略图实例，不覆盖已有 NVS 记忆
    g_apps[appIdx].destroyFn(g_apps[appIdx].instance);
    g_apps[appIdx].instance = nullptr;
    if (appIdx < MAX_APP_LRU_SLOTS) app_last_used_seq[appIdx] = 0;
  }
}

inline bool addEnabledApp(int appIdx, const char** errOut = nullptr) {
  if (!g_apps || appIdx < 0 || appIdx >= g_app_count) {
    if (errOut) *errOut = "无效应用编号";
    return false;
  }
  if (isAppEnabled(appIdx)) {
    if (errOut) *errOut = "应用已在桌面列表中";
    return true;
  }
  if (enabled_app_count >= (int)max_enabled_apps || enabled_app_count >= MAX_ENABLED_APPS_HARD) {
    if (errOut) *errOut = "已达到桌面应用数量上限";
    return false;
  }
  enabled_apps[enabled_app_count++] = (uint8_t)appIdx;
  warmupAppThumb(appIdx);
  saveEnabledAppsToNvs();
  return true;
}

inline bool removeEnabledApp(int appIdx, const char** errOut = nullptr) {
  int pos = findEnabledPos(appIdx);
  if (pos < 0) {
    if (errOut) *errOut = "应用未在桌面列表中";
    return false;
  }
  if (enabled_app_count <= 1) {
    if (errOut) *errOut = "桌面至少需要保留 1 个应用";
    return false;
  }
  for (int i = pos; i + 1 < enabled_app_count; i++) {
    enabled_apps[i] = enabled_apps[i + 1];
  }
  enabled_app_count--;

  // 立即释放已移除应用的 PSRAM 实例与缩略图（零内存占用、更省电）
  releaseAppInstance(appIdx);
  releaseAppThumb(appIdx);

  if (active_app_idx == appIdx) {
    int nextPos = min(pos, enabled_app_count - 1);
    active_app_idx = (int)enabled_apps[nextPos];
    ensureAppInstance(active_app_idx);
    home_sel_idx = nextPos;
    saveDisplayPrefs();
  } else if (home_sel_idx > pos && home_sel_idx <= enabled_app_count) {
    home_sel_idx--;
  }
  saveEnabledAppsToNvs();
  return true;
}

inline bool setMaxEnabledApps(int newLimit) {
  uint8_t clamped = (uint8_t)constrain(newLimit, 1, MAX_ENABLED_APPS_HARD);
  max_enabled_apps = clamped;
  while (enabled_app_count > (int)max_enabled_apps && enabled_app_count > 1) {
    int droppedIdx = (int)enabled_apps[enabled_app_count - 1];
    enabled_app_count--;
    releaseAppInstance(droppedIdx);
    releaseAppThumb(droppedIdx);
  }
  if (!isAppEnabled(active_app_idx) && enabled_app_count > 0) {
    active_app_idx = (int)enabled_apps[0];
    ensureAppInstance(active_app_idx);
  }
  int pos = findEnabledPos(active_app_idx);
  if (home_sel_idx > enabled_app_count) {
    home_sel_idx = (pos >= 0) ? pos : 0;
  }
  saveEnabledAppsToNvs();
  saveDisplayPrefs();
  return true;
}

} // namespace HostRuntime
