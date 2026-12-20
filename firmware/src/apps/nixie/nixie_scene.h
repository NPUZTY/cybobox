#pragma once
/*
 * 赛博鱼缸 · 辉光管时钟 (Nixie Clock · 冰蓝天气版 v1.0.5)
 * 1:1 C++ 移植自 cyber-aquarium/src/nixie.js & src/nixie-render.js
 * 纯黑 #000000 全息底色 · 6位无框蜂窝阳极网 · 连续阴极丝放电辉光 · 天气/番茄钟/世界线
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include <algorithm>
#include "../../common/canvas2d.h"
#include "../../common/holo3d.h"
#ifdef ARDUINO
#include "../../common/host_runtime.h"
#else
#ifndef CYBER_HOST_INPUT_DEFINED
#define CYBER_HOST_INPUT_DEFINED
struct HostInput {
  float dt = 0.033f;
  float uptimeSec = 0.0f;
  float pitchDeg = 0.0f;
  float rollDeg = 0.0f;
  float yawDeg = 0.0f;
  float motionEnergy = 0.0f;
  Holo3D::Quat quat = {1.0f, 0.0f, 0.0f, 0.0f};
  int year = 2026, month = 12, day = 11, wday = 5;
  int hour = 22, minute = 30, second = 0, msec = 0;
  double unixSec = 1797000000.0;
  bool mirror = false;
  bool muted = false;
};
struct SceneBase {
  void init() {}
  const char* step(const HostInput&) { return nullptr; }
  void render(CyberCanvas::Canvas2D&, const HostInput&) {}
  void onPrimary() {}
  void onSecondary() {}
  void onKnock() {}
  void onCommand(const char*, const char*) {}
  void onLyricSync(const char*, const char*, const char*, const char*, const char*, const char*, float, bool) {}
};
#endif
#endif

class NixieScene : public SceneBase {
public:
  static constexpr int W = 320;
  static constexpr int H = 240;
  static constexpr float PANEL_W = 41.0f;
  static constexpr float PANEL_H = 78.0f;
  static constexpr double ROLL_MS = 800.0;
  static constexpr double FADE_MS = 40.0;
  static constexpr double MINUTE_MS = 60000.0;

  enum Mode : uint8_t {
    MODE_CLOCK = 0,
    MODE_POMO = 1,
    MODE_WORLDLINE = 2,
  };

  enum PomoStatus : uint8_t {
    POMO_IDLE = 0,
    POMO_RUNNING = 1,
    POMO_PAUSED = 2,
    POMO_FINISHED = 3,
  };

  enum WeatherCond : uint8_t {
    WEATHER_SUNNY = 0,
    WEATHER_CLOUDY = 1,
    WEATHER_RAIN = 2,
    WEATHER_SNOW = 3,
  };

  struct Theme {
    const char* id;
    const char* name;
    CyberCanvas::Color plasma;
    CyberCanvas::Color hot;
    CyberCanvas::Color core;
  };

  struct WeatherState {
    WeatherCond condition = WEATHER_SUNNY;
    int tempC = 22;
    int humidity = 58;
  };

  // Precomputed connected honeycomb mesh chains clipped to panel AABB + AA margin
  struct MeshPt { float x, y; };
  struct MeshChain { uint16_t start; uint16_t count; };

  MeshPt meshPts[1024];
  int meshPtCount = 0;
  MeshChain meshChains[216];
  int meshChainCount = 0;

  // State matching Nixie class in src/nixie.js
  double timeMs = 0.0;
  bool timeInitialized = false;
  long long lastHourIndex = -1;

  Mode mode = MODE_CLOCK;
  int themeIdx = 0; // 0 = cyan (DEFAULT_THEME), 1 = amber, 2 = emerald, 3 = crimson
  int preset = 25;
  PomoStatus pomoStatus = POMO_IDLE;
  double remainingMs = 25.0 * MINUTE_MS;
  bool hasDeadline = false;
  double deadlineMs = 0.0;

  char worldline[7] = "104859";
  char digits[7] = "000000";
  char previous[7] = "000000";
  double changedAtMs[6] = { -1e12, -1e12, -1e12, -1e12, -1e12, -1e12 };

  double rollAtMs = -1e12;
  double highlightAtMs = -1e12;
  double finishedAtMs = -1e12;
  bool pendingPomoCue = false;

  WeatherState weather{};
  HostInput lastIn{};
  float tiltCooldownSec = 0.0f;
  uint32_t rngState = 0x104859ABu;

  static constexpr int CACHE_TW = 43;
  static constexpr int CACHE_TH = 80;
  mutable uint16_t tubeBgCache[CACHE_TW * CACHE_TH] = {};
  mutable int cachedTubeTheme = -1;
  mutable int cachedTubeLightQ = -1;

  static const Theme& getTheme(int idx) {
    static const Theme THEMES[4] = {
      { "cyan",    "冰蓝",   CyberCanvas::Color(0x00, 0xa5, 0xff), CyberCanvas::Color(0x65, 0xea, 0xff), CyberCanvas::Color(0xe1, 0xfd, 0xff) },
      { "amber",   "琥珀橙", CyberCanvas::Color(0xff, 0x64, 0x1a), CyberCanvas::Color(0xff, 0xab, 0x51), CyberCanvas::Color(0xff, 0xf1, 0xcc) },
      { "emerald", "翡翠绿", CyberCanvas::Color(0x00, 0xcd, 0x76), CyberCanvas::Color(0x66, 0xff, 0xb1), CyberCanvas::Color(0xe4, 0xff, 0xed) },
      { "crimson", "绯红",   CyberCanvas::Color(0xf5, 0x1b, 0x48), CyberCanvas::Color(0xff, 0x66, 0x82), CyberCanvas::Color(0xff, 0xe3, 0xe9) },
    };
    return THEMES[idx & 3];
  }

  static const char* weatherLabel(WeatherCond c) {
    switch (c) {
      case WEATHER_SUNNY:  return "晴";
      case WEATHER_CLOUDY: return "多云";
      case WEATHER_RAIN:   return "雨";
      case WEATHER_SNOW:   return "雪";
      default:             return "晴";
    }
  }

  uint32_t nextRand() {
    uint32_t x = rngState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState = x ? x : 0x9E3779B9u;
    return rngState;
  }

  void buildHoneycombMesh() {
    struct Seg { float x0, y0, x1, y1; bool used; };
    static constexpr int MAX_SEGS = 640;
    Seg* segs = (Seg*)calloc(MAX_SEGS, sizeof(Seg));
    if (!segs) return;
    int segCount = 0;

    const float meshRadius = 2.75f;
    const float stepY = sqrtf(3.0f) * meshRadius;
    const float limX = PANEL_W * 0.5f + 1.1f; // 21.6f (clip is 20.5f, AA radius is 0.845f)
    const float limY = PANEL_H * 0.5f + 1.1f; // 40.1f (clip is 39.0f, AA radius is 0.845f)

    auto addSeg = [&](float ax, float ay, float bx, float by) {
      if (fmaxf(ax, bx) < -limX || fminf(ax, bx) > limX) return;
      if (fmaxf(ay, by) < -limY || fminf(ay, by) > limY) return;
      if (segCount < MAX_SEGS) {
        segs[segCount++] = { ax, ay, bx, by, false };
      }
    };

    for (int column = -5; column <= 5; column++) {
      for (int row = -9; row <= 9; row++) {
        float x = column * meshRadius * 1.5f;
        float y = (row + (column % 2) * 0.5f) * stepY;
        float x0 = x - meshRadius * 0.5f, y0 = y - stepY * 0.5f;
        float x1 = x + meshRadius * 0.5f, y1 = y - stepY * 0.5f;
        float x2 = x + meshRadius,        y2 = y;
        float x3 = x + meshRadius * 0.5f, y3 = y + stepY * 0.5f;
        addSeg(x0, y0, x1, y1);
        addSeg(x1, y1, x2, y2);
        addSeg(x2, y2, x3, y3);
      }
    }

    // Greedily chain connected segments end-to-end so subCount stays well below Canvas2D::MAX_SUBS (192)
    meshPtCount = 0;
    meshChainCount = 0;
    MeshPt chainBuf[96];

    auto samePt = [](float ax, float ay, float bx, float by) {
      return fabsf(ax - bx) < 1e-3f && fabsf(ay - by) < 1e-3f;
    };

    for (int i = 0; i < segCount; i++) {
      if (segs[i].used) continue;
      segs[i].used = true;
      int len = 2;
      chainBuf[0] = { segs[i].x0, segs[i].y0 };
      chainBuf[1] = { segs[i].x1, segs[i].y1 };

      // Extend forward from tail
      bool grew = true;
      while (grew && len < 95) {
        grew = false;
        float tx = chainBuf[len - 1].x, ty = chainBuf[len - 1].y;
        for (int j = i + 1; j < segCount; j++) {
          if (segs[j].used) continue;
          if (samePt(tx, ty, segs[j].x0, segs[j].y0)) {
            segs[j].used = true;
            chainBuf[len++] = { segs[j].x1, segs[j].y1 };
            grew = true;
            break;
          } else if (samePt(tx, ty, segs[j].x1, segs[j].y1)) {
            segs[j].used = true;
            chainBuf[len++] = { segs[j].x0, segs[j].y0 };
            grew = true;
            break;
          }
        }
      }

      // Extend backward from head
      grew = true;
      while (grew && len < 95) {
        grew = false;
        float hx = chainBuf[0].x, hy = chainBuf[0].y;
        for (int j = i + 1; j < segCount; j++) {
          if (segs[j].used) continue;
          if (samePt(hx, hy, segs[j].x1, segs[j].y1)) {
            segs[j].used = true;
            for (int k = len; k > 0; k--) chainBuf[k] = chainBuf[k - 1];
            chainBuf[0] = { segs[j].x0, segs[j].y0 };
            len++;
            grew = true;
            break;
          } else if (samePt(hx, hy, segs[j].x0, segs[j].y0)) {
            segs[j].used = true;
            for (int k = len; k > 0; k--) chainBuf[k] = chainBuf[k - 1];
            chainBuf[0] = { segs[j].x1, segs[j].y1 };
            len++;
            grew = true;
            break;
          }
        }
      }

      if (meshChainCount < 216 && meshPtCount + len <= 1024) {
        meshChains[meshChainCount++] = { (uint16_t)meshPtCount, (uint16_t)len };
        for (int k = 0; k < len; k++) meshPts[meshPtCount++] = chainBuf[k];
      }
    }
    free(segs);
  }

  void init() {
    buildHoneycombMesh();
    timeMs = 0.0;
    timeInitialized = false;
    lastHourIndex = -1;
    mode = MODE_CLOCK;
    themeIdx = 0; // 'cyan' default
    preset = 25;
    pomoStatus = POMO_IDLE;
    remainingMs = preset * MINUTE_MS;
    hasDeadline = false;
    deadlineMs = 0.0;
    memcpy(worldline, "104859", 7);
    rollAtMs = -1e12;
    highlightAtMs = -1e12;
    finishedAtMs = -1e12;
    pendingPomoCue = false;
    for (int i = 0; i < 6; i++) changedAtMs[i] = -1e12;
    weather = { WEATHER_SUNNY, 22, 58 };
    tiltCooldownSec = 0.0f;
    computeTargetDigits(digits);
    memcpy(previous, digits, 7);
  }

  inline bool isRolling() const {
    return (timeMs - rollAtMs) < ROLL_MS;
  }

  static void formatPomo(double remMs, char out[8]) {
    int seconds = (int)ceil(fmax(0.0, remMs) / 1000.0);
    int mm = seconds / 60;
    int ss = seconds % 60;
    if (mm > 99) mm = 99;
    snprintf(out, 8, "%02d:%02d", mm, ss);
  }

  void computeTargetDigits(char out[7]) const {
    if (mode == MODE_POMO) {
      int seconds = (int)ceil(fmax(0.0, remainingMs) / 1000.0);
      int mm = std::clamp(seconds / 60, 0, 99);
      int ss = std::clamp(seconds % 60, 0, 59);
      snprintf(out, 7, "00%02d%02d", mm, ss);
      return;
    }
    if (mode == MODE_WORLDLINE) {
      memcpy(out, worldline, 7);
      return;
    }
    int hh = std::clamp(lastIn.hour, 0, 23);
    int mm = std::clamp(lastIn.minute, 0, 59);
    int ss = std::clamp(lastIn.second, 0, 59);
    snprintf(out, 7, "%02d%02d%02d", hh, mm, ss);
  }

  void updateDigits() {
    char target[7];
    computeTargetDigits(target);
    double elapsed = timeMs - rollAtMs;
    bool rollingNow = isRolling();

    char next[7];
    char prev[7];
    for (int i = 0; i < 6; i++) {
      double phase = elapsed - i * 18.0;
      char d = (rollingNow && phase >= 0.0)
                 ? (char)('0' + std::min(9, (int)floor(phase / 67.0)))
                 : target[i];
      bool changed = (d != digits[i]);
      if (changed) changedAtMs[i] = timeMs;
      next[i] = d;
      prev[i] = changed ? digits[i] : previous[i];
    }
    next[6] = '\0';
    prev[6] = '\0';
    memcpy(digits, next, 7);
    memcpy(previous, prev, 7);
  }

  void roll(bool randomize = false, bool highlight = false) {
    if (randomize && mode == MODE_WORLDLINE) {
      uint32_t frac = nextRand() % 100000u;
      char nextWl[7];
      snprintf(nextWl, sizeof(nextWl), "%c%05u", worldline[0], (unsigned)frac);
      if (strcmp(nextWl, worldline) == 0) {
        nextWl[5] = (char)('0' + (((nextWl[5] - '0') + 1) % 10));
      }
      memcpy(worldline, nextWl, 7);
    }
    rollAtMs = timeMs;
    if (highlight) highlightAtMs = timeMs;
    updateDigits();
  }

  bool setMode(Mode m) {
    mode = m;
    roll(false, false);
    return true;
  }

  bool setThemeByName(const char* name) {
    if (!name || !*name) return false;
    for (int i = 0; i < 4; i++) {
      if (strcmp(getTheme(i).id, name) == 0) {
        themeIdx = i;
        return true;
      }
    }
    return false;
  }

  bool controlPomo(const char* operation, int newPreset) {
    if (newPreset != 15 && newPreset != 25 && newPreset != 45 && newPreset != 60) return false;
    bool isToggle = (strcmp(operation, "toggle") == 0);
    bool isReset  = (strcmp(operation, "reset") == 0);
    if (!isToggle && !isReset) return false;

    bool modeChanged = (mode != MODE_POMO);
    mode = MODE_POMO;

    if (isReset || newPreset != preset || pomoStatus == POMO_FINISHED) {
      preset = newPreset;
      pomoStatus = POMO_IDLE;
      remainingMs = preset * MINUTE_MS;
      hasDeadline = false;
      finishedAtMs = -1e12;
    }
    if (isToggle) {
      if (pomoStatus == POMO_RUNNING) {
        hasDeadline = false;
        pomoStatus = POMO_PAUSED;
      } else {
        deadlineMs = timeMs + remainingMs;
        hasDeadline = true;
        pomoStatus = POMO_RUNNING;
      }
    }
    if (modeChanged || isReset) roll(false, false);
    else updateDigits();
    return true;
  }

  // ===== Hardware & HTTP Controls =====
  void onPrimary() {
    if (mode == MODE_POMO) {
      controlPomo("toggle", preset);
      highlightAtMs = timeMs;
    } else if (mode == MODE_WORLDLINE) {
      roll(true, true);
    } else {
      roll(false, true);
    }
  }

  void onSecondary() {
    if (mode == MODE_CLOCK) setMode(MODE_POMO);
    else if (mode == MODE_POMO) setMode(MODE_WORLDLINE);
    else setMode(MODE_CLOCK);
    highlightAtMs = timeMs;
  }

  void onKnock() {
    roll(true, true);
  }
  struct SavedStateV1 { uint32_t magic; Mode mode; int themeIdx, preset; PomoStatus pomoStatus; double remainingMs; };
  struct SavedState { uint32_t magic; Mode mode; int themeIdx, preset; PomoStatus pomoStatus; double remainingMs; WeatherState weather; };
  size_t saveState(uint8_t* buf, size_t maxLen) const {
    if (maxLen < sizeof(SavedState)) return 0;
    SavedState s{ 0x4E495802u, mode, themeIdx, preset, pomoStatus, remainingMs, weather };
    memcpy(buf, &s, sizeof(s));
    return sizeof(s);
  }
  void loadState(const uint8_t* buf, size_t len) {
    if (len < sizeof(SavedStateV1)) return;
    SavedStateV1 v1{};
    memcpy(&v1, buf, sizeof(v1));
    if (v1.magic != 0x4E495801u && v1.magic != 0x4E495802u) return;
    themeIdx = (v1.themeIdx >= 0 && v1.themeIdx < 4) ? v1.themeIdx : 0;
    preset = (v1.preset > 0 && v1.preset <= 120) ? v1.preset : 25;
    if (v1.mode <= MODE_WORLDLINE) mode = v1.mode;
    if (v1.pomoStatus <= POMO_FINISHED) pomoStatus = v1.pomoStatus;
    if (isfinite(v1.remainingMs) && v1.remainingMs >= 0.0 && v1.remainingMs <= 120.0 * MINUTE_MS) {
      remainingMs = v1.remainingMs;
    }
    if (v1.magic == 0x4E495802u && len >= sizeof(SavedState)) {
      SavedState v2{};
      memcpy(&v2, buf, sizeof(v2));
      if (v2.weather.condition <= WEATHER_SNOW) weather.condition = v2.weather.condition;
      weather.tempC = std::clamp(v2.weather.tempC, -50, 60);
      weather.humidity = std::clamp(v2.weather.humidity, 0, 100);
    }
  }

  void onCommand(const char* cmd, const char* val) {
    if (!cmd) return;
    const char* v = val ? val : "";

    if (strcmp(cmd, "tilt_right") == 0) {
      themeIdx = (themeIdx + 1) & 3;
      highlightAtMs = timeMs;
      return;
    }
    if (strcmp(cmd, "tilt_left") == 0) {
      themeIdx = (themeIdx + 3) & 3;
      highlightAtMs = timeMs;
      return;
    }
    if (strcmp(cmd, "theme") == 0) {
      if (!*v || strcmp(v, "next") == 0) {
        themeIdx = (themeIdx + 1) & 3;
      } else {
        setThemeByName(v);
      }
      highlightAtMs = timeMs;
    } else if (strcmp(cmd, "mode") == 0 || strcmp(cmd, "nixie_mode") == 0 || strcmp(cmd, "set_mode") == 0) {
      if (strcmp(v, "clock") == 0) setMode(MODE_CLOCK);
      else if (strcmp(v, "pomo") == 0) setMode(MODE_POMO);
      else if (strcmp(v, "worldline") == 0) setMode(MODE_WORLDLINE);
      else onSecondary();
      highlightAtMs = timeMs;
    } else if (strcmp(cmd, "roll") == 0) {
      roll(true, true);
    } else if (strcmp(cmd, "pomo") == 0) {
      int p = preset;
      const char* colon = strchr(v, ':');
      if (colon) {
        int parsed = atoi(colon + 1);
        if (parsed == 15 || parsed == 25 || parsed == 45 || parsed == 60) p = parsed;
      } else {
        int parsed = atoi(v);
        if (parsed == 15 || parsed == 25 || parsed == 45 || parsed == 60) {
          controlPomo("reset", parsed);
          return;
        }
      }
      if (strncmp(v, "reset", 5) == 0) controlPomo("reset", p);
      else controlPomo("toggle", p);
    } else if (strcmp(cmd, "weather") == 0) {
      if (!*v || strcmp(v, "next") == 0) {
        weather.condition = (WeatherCond)(((int)weather.condition + 1) & 3);
        return;
      }
      if (strstr(v, "sunny"))  weather.condition = WEATHER_SUNNY;
      else if (strstr(v, "cloudy")) weather.condition = WEATHER_CLOUDY;
      else if (strstr(v, "rain"))   weather.condition = WEATHER_RAIN;
      else if (strstr(v, "snow"))   weather.condition = WEATHER_SNOW;

      // Support either "rain,18,76" / "rain:18:76" or JSON {"condition":"rain","tempC":18,"humidity":76}
      const char* tKey = strstr(v, "tempC");
      if (tKey) {
        const char* p = strchr(tKey, ':');
        if (p) weather.tempC = std::clamp(atoi(p + 1), -50, 60);
      }
      const char* hKey = strstr(v, "humidity");
      if (hKey) {
        const char* p = strchr(hKey, ':');
        if (p) weather.humidity = std::clamp(atoi(p + 1), 0, 100);
      }
      if (!tKey && !hKey) {
        const char* sep1 = strpbrk(v, ",:");
        if (sep1) {
          weather.tempC = std::clamp(atoi(sep1 + 1), -50, 60);
          const char* sep2 = strpbrk(sep1 + 1, ",:");
          if (sep2) weather.humidity = std::clamp(atoi(sep2 + 1), 0, 100);
        }
      }
    }
  }

  const char* step(const HostInput& in) {
    float dt = (in.dt > 0.0f && in.dt < 0.5f) ? in.dt : 0.033f;
    timeMs += (double)dt * 1000.0;
    lastIn = in;
    rngState ^= (uint32_t)(in.msec + in.second * 1000 + 17);

    long long curHourIdx = (long long)floor(in.unixSec / 3600.0);
    if (!timeInitialized) {
      timeInitialized = true;
      lastHourIndex = curHourIdx;
      computeTargetDigits(digits);
      memcpy(previous, digits, 7);
    } else {
      if (curHourIdx > lastHourIndex && lastHourIndex >= 0) {
        rollAtMs = timeMs;
      }
      lastHourIndex = curHourIdx;
    }

    const char* cue = nullptr;

    if (hasDeadline) {
      remainingMs = fmax(0.0, deadlineMs - timeMs);
      if (remainingMs <= 0.0) {
        remainingMs = 0.0;
        hasDeadline = false;
        pomoStatus = POMO_FINISHED;
        finishedAtMs = timeMs;
        pendingPomoCue = true;
      }
    }

    updateDigits();

    if (pendingPomoCue) {
      pendingPomoCue = false;
      return "pomo";
    }
    return cue;
  }

  // ===== 1:1 Vector Cathode Glyphs & Renderer (src/nixie-render.js) =====
  static void traceWire(CyberCanvas::Canvas2D& p, int digit) {
    switch (digit) {
      case 0:
        p.moveTo(0.0f, -25.0f);
        p.bezierCurveTo(16.0f, -25.0f, 17.0f, 25.0f, 0.0f, 25.0f);
        p.bezierCurveTo(-17.0f, 25.0f, -16.0f, -25.0f, 0.0f, -25.0f);
        p.closePath();
        break;
      case 1:
        p.moveTo(-5.0f, -18.0f);
        p.quadraticCurveTo(-1.0f, -20.0f, 2.0f, -25.0f);
        p.lineTo(2.0f, 25.0f);
        break;
      case 2:
        p.moveTo(-11.0f, -17.0f);
        p.bezierCurveTo(-7.0f, -30.0f, 13.0f, -28.0f, 12.0f, -14.0f);
        p.bezierCurveTo(12.0f, -2.0f, -12.0f, 3.0f, -12.0f, 21.0f);
        p.quadraticCurveTo(-12.0f, 25.0f, -6.0f, 25.0f);
        p.lineTo(12.0f, 25.0f);
        break;
      case 3:
        p.moveTo(-10.0f, -21.0f);
        p.bezierCurveTo(2.0f, -31.0f, 20.0f, -20.0f, 8.0f, -7.0f);
        p.quadraticCurveTo(5.0f, -3.0f, -2.0f, -2.0f);
        p.bezierCurveTo(17.0f, -3.0f, 17.0f, 22.0f, 2.0f, 25.0f);
        p.quadraticCurveTo(-6.0f, 27.0f, -12.0f, 20.0f);
        break;
      case 4:
        p.moveTo(7.0f, 25.0f);
        p.lineTo(7.0f, -24.0f);
        p.quadraticCurveTo(7.0f, -26.0f, 5.0f, -24.0f);
        p.lineTo(-13.0f, 9.0f);
        p.quadraticCurveTo(-14.0f, 11.0f, -11.0f, 11.0f);
        p.lineTo(13.0f, 11.0f);
        break;
      case 5:
        p.moveTo(11.0f, -25.0f);
        p.lineTo(-8.0f, -25.0f);
        p.lineTo(-11.0f, -4.0f);
        p.bezierCurveTo(-1.0f, -13.0f, 13.0f, -8.0f, 12.0f, 8.0f);
        p.bezierCurveTo(11.0f, 24.0f, -3.0f, 31.0f, -12.0f, 20.0f);
        break;
      case 6:
        p.moveTo(6.0f, -25.0f);
        p.bezierCurveTo(0.0f, -17.0f, -12.0f, -4.0f, -12.0f, 9.0f);
        p.bezierCurveTo(-12.0f, 30.0f, 12.0f, 30.0f, 12.0f, 11.0f);
        p.bezierCurveTo(12.0f, -7.0f, -10.0f, -6.0f, -12.0f, 9.0f);
        break;
      case 7:
        p.moveTo(-12.0f, -24.0f);
        p.lineTo(12.0f, -24.0f);
        p.quadraticCurveTo(14.0f, -24.0f, 12.0f, -21.0f);
        p.quadraticCurveTo(-2.0f, 0.0f, -5.0f, 25.0f);
        break;
      case 8:
        p.moveTo(0.0f, -2.0f);
        p.bezierCurveTo(-17.0f, -9.0f, -12.0f, -25.0f, 0.0f, -25.0f);
        p.bezierCurveTo(12.0f, -25.0f, 17.0f, -10.0f, 0.0f, -2.0f);
        p.bezierCurveTo(-20.0f, 8.0f, -14.0f, 25.0f, 0.0f, 25.0f);
        p.bezierCurveTo(14.0f, 25.0f, 20.0f, 8.0f, 0.0f, -2.0f);
        p.closePath();
        break;
      case 9:
      default:
        p.moveTo(-6.0f, 25.0f);
        p.bezierCurveTo(0.0f, 17.0f, 12.0f, 4.0f, 12.0f, -9.0f);
        p.bezierCurveTo(12.0f, -30.0f, -12.0f, -30.0f, -12.0f, -11.0f);
        p.bezierCurveTo(-12.0f, 7.0f, 10.0f, 6.0f, 12.0f, -9.0f);
        break;
    }
  }

  static void panelPath(CyberCanvas::Canvas2D& ctx) {
    const float x = PANEL_W * 0.5f;
    const float y = PANEL_H * 0.5f;
    ctx.beginPath();
    ctx.moveTo(-x + 4.0f, -y);
    ctx.arcTo(x, -y, x, y, 4.0f);
    ctx.arcTo(x, y, -x, y, 4.0f);
    ctx.arcTo(-x, y, -x, -y, 4.0f);
    ctx.arcTo(-x, -y, x, -y, 4.0f);
    ctx.closePath();
  }

  void strokeMesh(CyberCanvas::Canvas2D& ctx) const {
    for (int base = 0; base < meshChainCount; base += CyberCanvas::Canvas2D::MAX_SUBS) {
      int end = std::min(meshChainCount, base + CyberCanvas::Canvas2D::MAX_SUBS);
      ctx.beginPath();
      for (int c = base; c < end; c++) {
        const MeshChain& ch = meshChains[c];
        if (ch.count < 2) continue;
        ctx.moveTo(meshPts[ch.start].x, meshPts[ch.start].y);
        for (int k = 1; k < ch.count; k++) {
          ctx.lineTo(meshPts[ch.start + k].x, meshPts[ch.start + k].y);
        }
      }
      ctx.stroke();
    }
  }

  static void litWire(CyberCanvas::Canvas2D& ctx, int digit, const Theme& theme, float strength) {
    if (strength <= 0.002f) return;
    ctx.beginPath();
    traceWire(ctx, digit);

    ctx.strokeStyle = theme.plasma;
    ctx.shadowColor = theme.plasma;
    ctx.shadowBlur = 11.0f;
    ctx.globalAlpha = strength * 0.38f;
    ctx.lineWidth = 5.2f;
    ctx.stroke();

    ctx.lineWidth = 2.9f;
    ctx.globalAlpha = strength;
    ctx.shadowBlur = 5.5f;
    ctx.strokeStyle = theme.hot;
    ctx.stroke();

    ctx.shadowBlur = 0.0f;
    ctx.strokeStyle = theme.core;
    ctx.globalAlpha = strength * 0.92f;
    ctx.lineWidth = 1.32f;
    ctx.stroke();

    // Granular cathode discharge along the hot wire (0.65 on, 4.2 off)
    // Pre-sliced in double precision to avoid 32-bit float ULP stall in Canvas2D::strokePass
    if (ctx.subCount > 0 && ctx.subs[0].count >= 2) {
      CyberCanvas::Canvas2D::Pt wirePts[160];
      int nPts = std::min((int)ctx.subs[0].count, 160);
      bool closed = ctx.subs[0].closed;
      for (int i = 0; i < nPts; i++) wirePts[i] = ctx.pts[ctx.subs[0].start + i];

      float sc = ctx.ctm.scaleFactor();
      double dOn = 0.65 * sc;
      double dOff = 4.20 * sc;
      double dCycle = dOn + dOff;

      ctx.beginPath();
      int segs = closed ? nPts : (nPts - 1);
      double distAcc = 0.0;
      for (int i = 0; i < segs; i++) {
        const auto& a = wirePts[i];
        const auto& b = wirePts[(i + 1) % nPts];
        double dx = (double)b.x - (double)a.x;
        double dy = (double)b.y - (double)a.y;
        double segLen = hypot(dx, dy);
        if (segLen < 0.05) continue;
        double pos = 0.0;
        while (pos < segLen - 1e-4) {
          double ph = fmod(distAcc + pos, dCycle);
          if (ph < dOn - 1e-4) {
            double rem = fmin(dOn - ph, segLen - pos);
            if (rem < 1e-4) { pos += 1e-3; continue; }
            double t0 = pos / segLen;
            double t1 = (pos + rem) / segLen;
            ctx.startSubpath((float)(a.x + dx * t0), (float)(a.y + dy * t0));
            ctx.addScreenPt((float)(a.x + dx * t1), (float)(a.y + dy * t1));
            pos += rem;
          } else {
            pos += fmax(1e-3, dCycle - ph);
          }
        }
        distAcc += segLen;
      }
      ctx.globalAlpha = strength * 0.76f;
      ctx.lineWidth = 1.75f;
      ctx.stroke();
    }
  }

  void drawNixiePanel(CyberCanvas::Canvas2D& ctx, int digit, float x, float y,
                      const Theme& theme, int prevDigit, float fade, float light, bool allowCache) const {
    int bx = (int)lroundf(x - PANEL_W * 0.5f) - 1;
    int by = (int)lroundf(y - PANEL_H * 0.5f) - 1;
    int lightQ = (int)lroundf(light * 40.0f);
    bool canBlit = allowCache && ctx.fb && bx >= 0 && by >= 0 &&
                   (bx + CACHE_TW) <= W && (by + CACHE_TH) <= H;

    if (canBlit && cachedTubeTheme == (themeIdx & 3) && cachedTubeLightQ == lightQ) {
      for (int ry = 0; ry < CACHE_TH; ry++) {
        memcpy(ctx.fb + (by + ry) * W + bx, tubeBgCache + ry * CACHE_TW, CACHE_TW * sizeof(uint16_t));
      }
      ctx.save();
      ctx.translate(x, y);
    } else {
      ctx.save();
      ctx.translate(x, y);

      // Frameless rounded-rect clipped plasma bleed + honeycomb anode mesh
      ctx.save();
      panelPath(ctx);
      ctx.clip();

      auto bleed = ctx.createRadialGradient(0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 32.0f);
      bleed.addColorStop(0.0f, theme.plasma.scaleAlpha(0x2e / 255.0f));
      bleed.addColorStop(0.58f, theme.plasma.scaleAlpha(0x14 / 255.0f));
      bleed.addColorStop(1.0f, theme.plasma.scaleAlpha(0.0f));
      ctx.globalAlpha = light;
      ctx.fillStyle = bleed;
      ctx.fillRect(-PANEL_W * 0.5f, -PANEL_H * 0.5f, PANEL_W, PANEL_H);

      auto lightOnMesh = ctx.createRadialGradient(0.0f, 2.0f, 2.0f, 0.0f, 2.0f, 42.0f);
      lightOnMesh.addColorStop(0.0f, theme.hot.scaleAlpha(0x80 / 255.0f));
      lightOnMesh.addColorStop(0.65f, theme.hot.scaleAlpha(0x6b / 255.0f));
      lightOnMesh.addColorStop(1.0f, theme.hot.scaleAlpha(0x2c / 255.0f));
      ctx.strokeStyle = lightOnMesh;
      ctx.lineWidth = 0.49f;
      strokeMesh(ctx);
      ctx.restore();

      if (canBlit) {
        for (int ry = 0; ry < CACHE_TH; ry++) {
          memcpy(tubeBgCache + ry * CACHE_TW, ctx.fb + (by + ry) * W + bx, CACHE_TW * sizeof(uint16_t));
        }
        cachedTubeTheme = (themeIdx & 3);
        cachedTubeLightQ = lightQ;
      }
    }

    // Depth-offset unlit ghost wire stack (0..9)
    ctx.strokeStyle = theme.hot;
    ctx.lineWidth = 0.6f;
    for (int depth = 0; depth < 10; depth++) {
      if (depth == digit || (fade < 1.0f && depth == prevDigit)) continue;
      ctx.save();
      ctx.translate(-0.9f + depth * 0.21f, (depth - 4) * 0.67f);
      ctx.globalAlpha = (0.075f + depth * 0.005f) * light;
      ctx.beginPath();
      traceWire(ctx, depth);
      ctx.stroke();
      ctx.restore();
    }

    // 40ms phosphor cross-fade between previous & active cathode wire
    litWire(ctx, prevDigit, theme, (1.0f - fade) * light);
    litWire(ctx, digit, theme, fade * light);
    ctx.restore();
  }

  static void drawSeparator(CyberCanvas::Canvas2D& ctx, float x, float y, const Theme& theme, float beat) {
    ctx.save();
    ctx.globalAlpha = beat;
    auto halo = ctx.createRadialGradient(x, y, 0.0f, x, y, 11.0f);
    halo.addColorStop(0.0f, theme.hot);
    halo.addColorStop(0.28f, theme.plasma.scaleAlpha(0xaf / 255.0f));
    halo.addColorStop(1.0f, theme.plasma.scaleAlpha(0.0f));
    ctx.fillStyle = halo;
    ctx.fillRect(x - 11.0f, y - 11.0f, 22.0f, 22.0f);
    ctx.fillStyle = theme.core;
    ctx.beginPath();
    ctx.arc(x, y, 2.75f, 0.0f, CyberCanvas::TAU);
    ctx.closePath();
    ctx.fill();
    ctx.restore();
  }

  static void drawWeatherIcon(CyberCanvas::Canvas2D& ctx, WeatherCond condition) {
    ctx.beginPath();
    if (condition == WEATHER_SUNNY) {
      ctx.arc(0.0f, 0.0f, 3.1f, 0.0f, CyberCanvas::TAU);
      for (int i = 0; i < 8; i++) {
        float a = i * CyberCanvas::TAU / 8.0f;
        float x = cosf(a);
        float y = sinf(a);
        ctx.moveTo(x * 4.7f, y * 4.7f);
        ctx.lineTo(x * 6.3f, y * 6.3f);
      }
    } else if (condition == WEATHER_SNOW) {
      for (int i = 0; i < 6; i++) {
        float angle = i * CyberCanvas::TAU / 6.0f;
        float x = cosf(angle);
        float y = sinf(angle);
        ctx.moveTo(0.0f, 0.0f);
        ctx.lineTo(x * 6.0f, y * 6.0f);
        ctx.moveTo(x * 3.3f, y * 3.3f);
        ctx.lineTo(x * 4.6f - y * 1.6f, y * 4.6f + x * 1.6f);
        ctx.moveTo(x * 3.3f, y * 3.3f);
        ctx.lineTo(x * 4.6f + y * 1.6f, y * 4.6f - x * 1.6f);
      }
    } else {
      float y = (condition == WEATHER_RAIN) ? -2.0f : 0.0f;
      ctx.moveTo(-4.5f, y + 3.0f);
      ctx.bezierCurveTo(-9.0f, y + 3.0f, -8.0f, y - 3.0f, -4.0f, y - 2.0f);
      ctx.bezierCurveTo(-3.0f, y - 7.0f, 4.0f, y - 7.0f, 5.0f, y - 2.0f);
      ctx.bezierCurveTo(9.0f, y - 2.0f, 9.0f, y + 3.0f, 5.0f, y + 3.0f);
      ctx.closePath();
      if (condition == WEATHER_RAIN) {
        static constexpr float dropXs[3] = { -3.0f, 0.0f, 3.0f };
        for (int i = 0; i < 3; i++) {
          ctx.moveTo(dropXs[i], 3.1f);
          ctx.lineTo(dropXs[i] - 1.0f, 5.7f);
        }
      }
    }
    ctx.stroke();
  }

  static void drawWeather(CyberCanvas::Canvas2D& ctx, const WeatherState& w, const Theme& theme) {
    ctx.save();
    ctx.translate(W * 0.5f, 168.0f);
    ctx.setTextAlign("left");
    ctx.setTextBaseline("middle");
    ctx.setFont("11px monospace");

    const char* f0 = weatherLabel(w.condition);
    char f1[16], f2[16];
    snprintf(f1, sizeof(f1), "%d°C", w.tempC);
    snprintf(f2, sizeof(f2), "%d%%", w.humidity);

    const char* fields[3] = { f0, f1, f2 };
    float widths[3] = {
      ctx.measureText(f0),
      ctx.measureText(f1),
      ctx.measureText(f2),
    };
    const float gap = 13.0f;
    float left = -(18.0f + widths[0] + widths[1] + widths[2] + gap * 2.0f) * 0.5f;

    ctx.strokeStyle = theme.hot;
    ctx.fillStyle = theme.core;
    ctx.lineWidth = 1.1f;
    ctx.shadowColor = theme.plasma;
    ctx.shadowBlur = 4.0f;

    ctx.save();
    ctx.translate(left + 7.0f, 0.0f);
    drawWeatherIcon(ctx, w.condition);
    ctx.restore();

    left += 18.0f;
    for (int i = 0; i < 3; i++) {
      ctx.fillText(fields[i], left, 0.0f);
      left += widths[i] + gap;
    }
    ctx.restore();
  }

  void render(CyberCanvas::Canvas2D& ctx, const HostInput& in) {
    static const char* MONTHS[12] = {
      "JAN", "FEB", "MAR", "APR", "MAY", "JUN",
      "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"
    };
    static const char* DAYS[7] = {
      "SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"
    };

    const Theme& theme = getTheme(themeIdx);

    float secFrac = Holo3D::clampf(in.msec * 0.001f, 0.0f, 0.999f);
    float second = (float)std::clamp(in.second, 0, 59) + secFrac;
    float progress = (mode == MODE_POMO)
                       ? (float)(remainingMs / (preset * MINUTE_MS))
                       : (second / 60.0f);
    progress = Holo3D::clampf(progress, 0.0f, 1.0f);

    double finishAge = timeMs - finishedAtMs;
    float alert = 0.0f;
    if (finishAge >= 0.0 && finishAge < 3200.0) {
      float s = sinf((float)(CyberCanvas::PI_F * finishAge / 640.0));
      alert = s * s;
    }
    float hlFade = 1.0f - (float)((timeMs - highlightAtMs) / 2000.0);
    float highlight = fmaxf(alert, fmaxf(hlFade, 0.0f));

    char caption[32];
    if (finishAge >= 0.0 && finishAge < 3200.0) {
      snprintf(caption, sizeof(caption), "POMO DONE");
    } else if (mode == MODE_POMO) {
      char pomoBuf[8];
      formatPomo(remainingMs, pomoBuf);
      snprintf(caption, sizeof(caption), "POMO %s", pomoBuf);
    } else if (mode == MODE_WORLDLINE) {
      snprintf(caption, sizeof(caption), "WORLDLINE");
    } else {
      int mIdx = std::clamp(in.month - 1, 0, 11);
      int dVal = std::clamp(in.day, 1, 31);
      int wIdx = std::clamp(in.wday, 0, 6);
      snprintf(caption, sizeof(caption), "%s %02d %s", MONTHS[mIdx], dVal, DAYS[wIdx]);
    }

    double flicker = (mode == MODE_WORLDLINE && !isRolling()) ? fmod(timeMs, 11300.0) : 0.0;
    float baseLight = (flicker > 11200.0) ? 0.83f : 1.0f;
    float beat = 0.8f + 0.2f * expf(-5.0f * secFrac);

    ctx.save();
    ctx.globalAlpha = 1.0f;
    ctx.fillStyle = CyberCanvas::Color(0, 0, 0, 255); // Pure #000000 black background (AGENTS.md Rule 3)
    ctx.fillRect(0.0f, 0.0f, (float)W, (float)H);

    if (in.mirror) {
      ctx.translate(0.0f, (float)H);
      ctx.scale(1.0f, -1.0f);
    }

    const int sepCount = (mode == MODE_WORLDLINE) ? 1 : 2;
    const float normalGap = 4.0f;
    const float separatorGap = 17.0f;
    const float span = 6.0f * PANEL_W + 5.0f * normalGap + sepCount * (separatorGap - normalGap);
    float left = floorf((W - span) * 0.5f);
    const float y = 111.0f;

    for (int i = 0; i < 6; i++) {
      float fade = (float)std::clamp((timeMs - changedAtMs[i]) / FADE_MS, 0.0, 1.0);
      float light = baseLight * (1.0f - 0.35f * alert);
      int dCur = std::clamp(digits[i] - '0', 0, 9);
      int dPrev = std::clamp(previous[i] - '0', 0, 9);
      drawNixiePanel(ctx, dCur, left + PANEL_W * 0.5f, y, theme, dPrev, fade, light, !in.mirror);
      left += PANEL_W;

      bool hasSep = (mode == MODE_WORLDLINE) ? (i == 0) : (i == 1 || i == 3);
      if (hasSep) {
        drawSeparator(ctx, left + separatorGap * 0.5f, y + 24.0f, theme, beat);
        left += separatorGap;
      } else {
        left += normalGap;
      }
    }

    drawWeather(ctx, weather, theme);

    const float barWidth = 114.0f;
    const float barX = (W - barWidth) * 0.5f;
    ctx.fillStyle = theme.plasma.scaleAlpha(0x29 / 255.0f);
    ctx.fillRect(barX, 185.0f, barWidth, 1.0f);
    if (progress > 0.001f) {
      ctx.fillStyle = theme.hot;
      ctx.globalAlpha = 0.36f + highlight * 0.28f;
      ctx.fillRect(barX, 185.0f, barWidth * progress, 1.0f);
    }

    ctx.fillStyle = theme.hot;
    ctx.setTextAlign("center");
    ctx.setTextBaseline("middle");
    ctx.setFont("9px monospace");
    ctx.globalAlpha = 0.48f + highlight * 0.46f;
    ctx.fillText(caption, W * 0.5f, 200.0f);
    ctx.restore();
  }
};
