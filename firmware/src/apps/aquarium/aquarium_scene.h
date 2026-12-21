#pragma once
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize ("O3")
#endif
/*
 * 赛博鱼缸 · 全息生态版 (1:1 C++ Port of cyber-aquarium/src/{aquarium,manta,plants,render}.js)
 * 融合 firmware/host/aquarium_app.h 视觉与高帧率精炼优化:
 * - GCC -O3 矢量化与浮点内联优化
 * - 预烘焙 2D 4×4 Bayer 有序抖动深海水体 (#07131c -> #02070c@0.58 -> #040b0e) 与透视沙底 (#071219 -> #0b1b20)
 *   保留真实屏幕行相位 (y & 3) + 沙水交界行亚像素柔化混合，32位双像素突发写入消除暗部色带与竖条纹
 * - Catmull-Rom 13×16 加密平滑鱼体截面 + 二次均匀 B 样条 (traceBSpline) 魔鬼鱼双翼/水母16节触须/海马20点S躯干
 * - 完整收录全部 10 种海洋生物、6 种动态生长海藻弹簧尾流物理、以及 3 种交互工具 + IMU 视差操控
 */

#ifdef ARDUINO
#include "../../common/host_runtime.h"
#include "../../common/runtime/aqua_holo_accel.h"
#else
#include "../../common/canvas2d.h"
#include "../../common/holo3d.h"
#include "../../common/runtime/aqua_holo_accel.h"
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

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <vector>
#include <array>
#include <algorithm>
#include <type_traits>

namespace CyberAquariumApp {

using CyberCanvas::Canvas2D;
using CyberCanvas::Color;
using CyberCanvas::GradHandle;
using CyberCanvas::TAU;
using CyberCanvas::PI_F;
using Holo3D::ProjPt;
using Holo3D::Vec3;

static constexpr int LCD_W_I = 320;
static constexpr int LCD_H_I = 240;
static constexpr float WIDTH = 320.0f;
static constexpr float HEIGHT = 240.0f;
static constexpr float FLOOR_Y = 218.0f;
static constexpr float BED_Y = FLOOR_Y + 8.0f;
static constexpr float NEAR_FLOOR = FLOOR_Y - 10.0f;
static constexpr int CAPACITY = 18;
static constexpr float FOCAL_LEN = 205.0f;
static constexpr float VANISHING_Y = 112.0f;
static constexpr float SWALLOW_TIME = 0.28f;
static constexpr float BITE_TIME = 0.78f;

static constexpr int PLANT_SLOTS[8] = { 31, 62, 99, 136, 177, 211, 280, 302 };

static inline float clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}
static inline float mixf(float a, float b, float t) {
  return a + (b - a) * t;
}
static inline float easef(float v, float target, float rate, float dt) {
  return mixf(v, target, 1.0f - expf(-rate * dt));
}
static inline float pulsef(float angle) {
  return 0.5f + 0.5f * cosf(angle);
}
static inline float angleDelta(float target, float source) {
  return atan2f(sinf(target - source), cosf(target - source));
}
static inline float wrapTau(float a) {
  a = fmodf(a, TAU);
  return (a < 0.0f) ? (a + TAU) : a;
}
static inline float hypot3f(float x, float y, float z) {
  return sqrtf(x * x + y * y + z * z);
}

// Fast single-register native little-endian RGB565 alpha blend (a: 0..255)
static inline uint16_t blend565LE(uint16_t bg16, uint16_t fg16, uint8_t a) {
  if (a >= 251) return fg16;
  uint32_t a5 = (uint32_t)(a + 4) >> 3;
  if (a5 == 0) return bg16;
  uint32_t bg = (bg16 | ((uint32_t)bg16 << 16)) & 0x07E0F81Fu;
  uint32_t fg = (fg16 | ((uint32_t)fg16 << 16)) & 0x07E0F81Fu;
  uint32_t out = ((((fg - bg) * a5) >> 5) + bg) & 0x07E0F81Fu;
  return (uint16_t)(out | (out >> 16));
}

// Compile-time detection of single-pass Canvas2D::strokeDualGlow if available in common/canvas2d.h
template <typename T, typename = void>
struct HasStrokeDualGlow : std::false_type {};

template <typename T>
struct HasStrokeDualGlow<T, std::void_t<decltype(std::declval<T&>().strokeDualGlow(
    std::declval<const CyberCanvas::PaintStyle&>(), 1.0f, 1.0f, 2.1f, 0.16f))>> : std::true_type {};

template <typename CanvasT, typename PathFn>
static inline void dispatchAquaStroke(CanvasT& ctx, const char* cssColor, float weight, PathFn&& traceFn, float brightness) {
  if (brightness <= 0.004f || weight <= 0.01f) return;
  if constexpr (HasStrokeDualGlow<CanvasT>::value) {
    ctx.beginPath();
    traceFn(ctx);
    ctx.strokeDualGlow(Color::fromCss(cssColor), weight, brightness, 0.95f, 0.20f);
  } else {
    static const std::pair<float, float> HALOS[2] = { {2.1f, 0.16f}, {0.0f, 1.0f} };
    Holo3D::glow(ctx, cssColor, weight, brightness, std::forward<PathFn>(traceFn), HALOS, 2);
  }
}

template <typename CanvasT, typename PathFn>
static inline void aquaStroke(CanvasT& ctx, const char* cssColor, float weight, PathFn&& traceFn, float brightness = 1.0f) {
  dispatchAquaStroke(ctx, cssColor, weight, std::forward<PathFn>(traceFn), brightness);
}

// 轻量单通道高亮描边：用于水草、气泡、细波纹等高频元素，省去双层粗光晕光栅化，提速 ~2x 且小屏更锐利
template <typename CanvasT, typename PathFn>
static inline void fastAquaStroke(CanvasT& ctx, const char* cssColor, float weight, PathFn&& traceFn, float brightness = 1.0f) {
  if (brightness <= 0.004f || weight <= 0.01f) return;
  ctx.beginPath();
  traceFn(ctx);
  ctx.strokeStyle = cssColor;
  ctx.lineWidth = weight;
  ctx.globalAlpha = clampf(brightness, 0.0f, 1.0f);
  ctx.stroke();
  ctx.globalAlpha = 1.0f;
}

static inline void aquaPoint(Canvas2D& ctx, float x, float y, float radius, const char* cssColor, float opacity = 1.0f) {
  Holo3D::disc(ctx, x, y, radius, cssColor, opacity);
}

// ===== Quadratic Uniform B-Spline Curve Tracer (1:1 manta.js & aquarium_app.h traceBSpline) =====
static inline void traceBSpline(Canvas2D& ctx, const std::vector<ProjPt>& pts, bool closed = false) {
  int n = (int)pts.size();
  if (n <= 0) return;
  if (n == 1) { ctx.moveTo(pts[0].x, pts[0].y); return; }
  if (closed) {
    ctx.moveTo((pts[n - 1].x + pts[0].x) * 0.5f, (pts[n - 1].y + pts[0].y) * 0.5f);
    for (int i = 0; i < n; i++) {
      const ProjPt& a = pts[i];
      const ProjPt& b = pts[(i + 1) % n];
      ctx.quadraticCurveTo(a.x, a.y, (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    }
    ctx.closePath();
  } else {
    ctx.moveTo(pts[0].x, pts[0].y);
    for (int i = 1; i < n - 1; i++) {
      const ProjPt& a = pts[i];
      const ProjPt& b = pts[i + 1];
      ctx.quadraticCurveTo(a.x, a.y, (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
    }
    ctx.lineTo(pts[n - 1].x, pts[n - 1].y);
  }
}

// ===== Catmull-Rom Smooth Fish Profile Interpolation (aquarium_app.h sampleSmoothProfile) =====
static inline void sampleSmoothProfile(const float (*ctrl)[3], int nCtrl, int nOut, float out[][3]) {
  for (int k = 0; k < nOut; k++) {
    float fk = (float)k / (float)(nOut - 1) * (float)(nCtrl - 1);
    int i1 = (int)floorf(fk);
    if (i1 >= nCtrl - 1) i1 = nCtrl - 2;
    float t = fk - (float)i1;
    int i0 = (i1 > 0) ? (i1 - 1) : 0;
    int i2 = i1 + 1;
    int i3 = (i2 + 1 < nCtrl) ? (i2 + 1) : (nCtrl - 1);
    float t2 = t * t, t3 = t2 * t;
    for (int c = 0; c < 3; c++) {
      float p0 = ctrl[i0][c], p1 = ctrl[i1][c], p2 = ctrl[i2][c], p3 = ctrl[i3][c];
      float v = 0.5f * ((2.0f * p1) + (-p0 + p2) * t +
                        (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                        (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3);
      if (c > 0 && v < 0.25f) v = 0.25f;
      out[k][c] = v;
    }
  }
}

// ===== Volumetric 3D Convex-Hull / B-Spline Shell + Depth-Split Ribs (AGENTS.md Rule 2) =====
static inline void drawVolumetricCoat(Canvas2D& ctx, const std::vector<ProjPt>& outline,
                                      const char* edgeCss, const char* fillCss,
                                      float fillAlpha = 1.0f,
                                      std::vector<Holo3D::RibSeg>* ribs = nullptr,
                                      const char* ribCss = nullptr,
                                      bool useBSpline = false) {
  if (outline.size() < 3) return;

  auto traceOutline = [&](Canvas2D& p) {
    if (useBSpline) traceBSpline(p, outline, true);
    else Holo3D::trace(p, outline, true);
  };

  float prevAlpha = ctx.globalAlpha;
  ctx.beginPath();
  traceOutline(ctx);
  ctx.fillStyle = fillCss;
  ctx.globalAlpha = prevAlpha * fillAlpha;
  ctx.fill();
  ctx.globalAlpha = prevAlpha;

  if (ribs && !ribs->empty()) {
    std::stable_sort(ribs->begin(), ribs->end(),
                     [](const Holo3D::RibSeg& a, const Holo3D::RibSeg& b) { return a.d < b.d; });
    const char* rCol = ribCss ? ribCss : edgeCss;
    for (size_t s = 0; s < ribs->size();) {
      bool isNear = (*ribs)[s].near;
      size_t e = s + 1;
      while (e < ribs->size() && (*ribs)[e].near == isNear) e++;
      aquaStroke(ctx, rCol, isNear ? 0.54f : 0.42f, [&](Canvas2D& p) {
        for (size_t i = s; i < e; i++) Holo3D::trace(p, (*ribs)[i].points, false);
      }, isNear ? 0.19f : 0.06f);
      s = e;
    }
  }

  aquaStroke(ctx, edgeCss, 0.95f, traceOutline, 1.0f);
}

// ===== Species & Plant Definitions =====
enum FishKind : uint8_t {
  FISH_TETRA = 0,
  FISH_TANG = 1,
  FISH_RAY = 2,
  FISH_JELLY = 3,
  FISH_PUFFER = 4,
  FISH_CLOWN = 5,
  FISH_SEAHORSE = 6,
  FISH_CRAB = 7,
  FISH_BETTA = 8,
  FISH_SHRIMP = 9,
  FISH_ALTUM = 10,
  FISH_BLACKTAIL = 11,
  FISH_SHARK = 12,
  FISH_WHALESHARK = 13,
  FISH_HAMMERHEAD = 14,
  FISH_WHALE = 15,
  FISH_TUNA = 16,
  FISH_KIND_COUNT = 17
};

static inline bool isSharkKind(FishKind k) {
  return k == FISH_SHARK || k == FISH_WHALESHARK || k == FISH_HAMMERHEAD;
}
static inline bool isOceanGiantKind(FishKind k) {
  return isSharkKind(k) || k == FISH_WHALE;
}
static inline bool isPelagicCruiserKind(FishKind k) {
  return isOceanGiantKind(k) || k == FISH_TUNA;
}

struct SwimSpec {
  bool active;
  float cadence, thrust, depth, turn, body, width;
};

struct SpeciesSpec {
  const char* id;
  const char* name;
  float size, speed, y, range;
  const char* colors[3];
  float snoutX, snoutY;
  SwimSpec swim;
};

static const SpeciesSpec SPECIES_TABLE[FISH_KIND_COUNT] = {
  { "tetra", "红绿灯鱼", 1.00f, 32.0f,  92.0f, 54.0f,
    { "#69efff", "#fb719e", "#ffde83" }, 17.0f, 0.0f,
    { true, 3.0f, 0.60f, 47.0f, 5.7f, 6.5f, 2.6f } },
  { "tang", "蓝倒吊", 1.20f, 20.0f, 120.0f, 56.0f,
    { "#59bbff", "#ffe591", "#a992ff" }, 20.0f, 0.0f,
    { true, 1.9f, 0.27f, 53.0f, 3.4f, 2.7f, 4.4f } },
  { "ray", "魔鬼鱼", 1.20f, 28.0f, 126.0f, 58.0f,
    { "#6ef7ff", "#8c86ff", "#ffd080" }, 17.0f, 1.0f,
    { false, 0, 0, 0, 0, 0, 0 } },
  { "jelly", "水母", 1.00f, 8.0f, 64.0f, 40.0f,
    { "#bc8dff", "#ff83d7", "#70f7df" }, 0.0f, 0.0f,
    { false, 0, 0, 0, 0, 0, 0 } },
  { "puffer", "河豚", 1.12f, 16.0f, 128.0f, 50.0f,
    { "#ffcb7d", "#91ffbc", "#ff96b7" }, 12.0f, 2.0f,
    { true, 3.9f, 0.19f, 44.0f, 3.3f, 0.9f, 6.3f } },
  { "clown", "小丑鱼", 1.06f, 20.0f, 165.0f, 30.0f,
    { "#ff9e76", "#f5ebcc", "#ff6cae" }, 18.0f, 0.0f,
    { true, 2.4f, 0.32f, 30.0f, 5.1f, 4.6f, 3.7f } },
  { "seahorse", "海马", 1.00f, 10.0f, 150.0f, 46.0f,
    { "#ffb371", "#f67fa8", "#fde193" }, 14.0f, -9.0f,
    { true, 6.4f, 0.07f, 25.0f, 2.8f, 0.0f, 2.8f } },
  { "crab", "螃蟹", 1.05f, 15.0f, FLOOR_Y, 0.0f,
    { "#ff819f", "#fdb974", "#ef8bd7" }, 0.0f, -4.0f,
    { false, 0, 0, 0, 0, 0, 0 } },
  { "betta", "斗鱼", 1.15f, 17.0f, 88.0f, 54.0f,
    { "#53eddb", "#ed74df", "#9691ff" }, 17.0f, -1.0f,
    { true, 1.55f, 0.42f, 49.0f, 3.8f, 4.3f, 3.0f } },
  { "shrimp", "医生虾", 1.00f, 12.0f, 194.0f, 16.0f,
    { "#ff9b94", "#ffe2ad", "#90f7e4" }, 8.0f, 1.0f,
    { true, 3.4f, 0.16f, 18.0f, 4.6f, 0.0f, 2.6f } },
  { "altum", "埃及神仙鱼", 0.92f, 12.0f, 112.0f, 52.0f,
    { "#eef7ff", "#ffe099", "#c88238" }, 16.0f, 0.0f,
    { true, 1.45f, 0.22f, 44.0f, 3.0f, 1.8f, 1.9f } },
  { "blacktail", "黑尾大勾", 0.78f, 54.0f, 96.0f, 54.0f,
    { "#dff7ff", "#7ee2f8", "#ffd98c" }, 16.5f, 0.0f,
    { true, 4.6f, 0.88f, 48.0f, 6.8f, 6.4f, 3.2f } },
  { "shark", "远洋大白鲨", 1.78f, 36.0f, 110.0f, 76.0f,
    { "#70e8ff", "#b8f6ff", "#dffbff" }, 28.0f, 0.5f,
    { true, 0.96f, 0.21f, 56.0f, 1.25f, 4.6f, 4.6f } },
  { "whaleshark", "星斑鲸鲨", 2.02f, 18.0f, 112.0f, 72.0f,
    { "#58d4ff", "#9cf2ff", "#fff5c8" }, 27.0f, 0.5f,
    { true, 0.68f, 0.14f, 58.0f, 1.05f, 3.8f, 5.8f } },
  { "hammerhead", "双髻锤头鲨", 1.74f, 28.5f, 114.0f, 76.0f,
    { "#5ef2e4", "#9effea", "#ffe699" }, 25.0f, 0.5f,
    { true, 0.94f, 0.20f, 54.0f, 1.35f, 4.9f, 4.2f } },
  { "whale", "深海蓝鲸", 2.92f, 12.5f, 116.0f, 62.0f,
    { "#52c8ff", "#98ebff", "#e8fbff" }, 34.0f, 1.4f,
    { true, 0.48f, 0.12f, 44.0f, 0.65f, 7.8f, 7.8f } },
  { "tuna", "蓝鳍金枪鱼", 1.38f, 78.0f, 108.0f, 82.0f,
    { "#56e8ff", "#c4f6ff", "#ffe084" }, 22.0f, 0.2f,
    { true, 2.55f, 0.34f, 56.0f, 1.85f, 4.2f, 3.4f } },
};

// 每种鱼的单缸独立上限（按体型与 320x240 渲染算力开销差异化设置）
static constexpr uint8_t SPECIES_MAX_COUNT[FISH_KIND_COUNT] = {
  10, // tetra 红绿灯鱼
  4,  // tang 蓝倒吊
  3,  // ray 魔鬼鱼
  2,  // jelly 水母
  3,  // puffer 河豚
  4,  // clown 小丑鱼
  4,  // seahorse 海马
  2,  // crab 螃蟹
  3,  // betta 斗鱼
  8,  // shrimp 医生虾/樱花虾
  12, // altum 埃及神仙鱼
  18, // blacktail 黑尾大勾
  5,  // shark 远洋大白鲨
  2,  // whaleshark 星斑鲸鲨
  4,  // hammerhead 双髻锤头鲨
  2,  // whale 深海蓝鲸
  6,  // tuna 蓝鳍金枪鱼
};

static constexpr int MAX_MARINE_PLANTS = 6;

enum PlantKind : uint8_t {
  PLANT_KELP = 0,
  PLANT_SEA_GRAPE = 1,
  PLANT_KAJIME = 2,
  PLANT_GELIDIUM = 3,
  PLANT_KOMBU = 4,
  PLANT_BULL_KELP = 5,
  PLANT_KIND_COUNT = 6
};

struct BladeSpec {
  bool hasBlade;
  float width, stalk, sway;
};

struct PlantSpeciesSpec {
  const char* id;
  const char* name;
  float cycleHours;
  float height;
  float minHeight;
  float spread;
  int shoots;
  float flex;
  const char* color;
  BladeSpec blade;
};

static const PlantSpeciesSpec PLANT_SPECIES[PLANT_KIND_COUNT] = {
  { "kelp",     "海带",         32.0f,  49.0f,   0.0f, 15.0f, 3, 1.20f, "#57c7a0", { true,  4.70f, 0.15f, 0.0f } },
  { "seaGrape", "海葡萄",       54.0f,  23.0f,   0.0f, 13.0f, 5, 0.42f, "#a1ce82", { false, 0.00f, 0.00f, 0.0f } },
  { "kajime",   "甘苔",         24.0f,  40.0f,   0.0f, 10.0f, 3, 0.92f, "#60c5bb", { false, 0.00f, 0.00f, 0.0f } },
  { "gelidium", "石花菜",       36.0f,  34.0f,   0.0f, 12.0f, 2, 0.71f, "#e7969d", { false, 0.00f, 0.00f, 0.0f } },
  { "kombu",    "昆布",         48.0f, 105.0f,  94.0f, 13.0f, 5, 1.10f, "#78d6b0", { true,  1.65f, 0.06f, 6.0f } },
  { "bullKelp", "南部黄牛昆布", 72.0f, 116.0f, 102.0f, 16.0f, 3, 0.90f, "#d9b473", { true,  3.10f, 0.29f, 9.0f } },
};

// 每种海缸水草的独立上限
static constexpr uint8_t PLANT_MAX_COUNT[PLANT_KIND_COUNT] = {
  3, // kelp 海带
  3, // seaGrape 海葡萄
  3, // kajime 甘苔
  3, // gelidium 石花菜
  2, // kombu 昆布
  2, // bullKelp 南部黄牛昆布
};

struct PlantShoot {
  float root = 0, reach = 0, height = 0, curve = 0, phase = 0, width = 1;
  int nodes = 4;
};

struct Plant {
  PlantKind kind = PLANT_KELP;
  uint32_t seed = 1;
  float x = 100, y = 225;
  std::vector<PlantShoot> shoots;
  float height = 40;
  float phase = 0;
  float bend = 0;
  float velocity = 0;
  float time = 0;
  float progress = 0.5f;
  float growth = 0.8f;
  int stageIdx = 1;
};

struct MantaPose {
  float yaw = 0, yawRate = 0, pitch = -0.12f, roll = 0.16f;
  float z = -25.0f, speed = 24.0f, phase = 0.45f, effort = 0.81f, turnBias = 0.0f;
  float cadence = 2.6f, turnSide = 1.0f;
  float goalX = 258.0f, goalY = 112.0f, goalZ = 29.0f;
};

struct FishGoal {
  float x = 160, y = 120, z = 0;
  bool perch = false;
  bool depthCruise = false;
  int plantIdx = -1;
};

struct FishBite {
  bool active = false;
  float x = 0, y = 0, age = 0;
};

struct Fish {
  uint32_t id = 0;
  FishKind kind = FISH_TETRA;
  float x = 160, y = 120, z = 0;
  float vx = 0, vy = 0, vz = 0;
  float ax = 0, ay = 0, az = 0;
  float facing = 1.0f;
  float bend = 0, inflate = 0, perch = 0, hunger = 0.65f;
  FishBite bite{};
  float fright = 0, fleeX = 1.0f, fleeY = 0.0f;
  float size = 1.0f, phase = 0.0f, rhythm = 1.0f;
  FishGoal goal{};
  float nextGoal = 4.0f;
  float beat = 0.0f;
  float yaw = 0, yawRate = 0, pitch = 0, roll = 0;
  float speed = 15.0f, effort = 0.65f;

  uint32_t bottomMealId = 0;
  float feedSide = 1.0f;
  bool bottomFeeding = false;
  bool hasFeedingYaw = false;
  float feedingYaw = 0.0f;
  bool attaching = false;

  float bell = 0, trailX = 0, trailZ = 0, trailStretch = 0; // jelly
  bool hasStride = false;
  float stride = 0;                                         // crab & shrimp
  float tailEscape = 0;                                     // shrimp
  bool isCherryShrimp = false;                              // freshwater cherry shrimp palette
  bool hasManta = false;
  MantaPose manta{};                                        // ray

  // 新鱼侧面丝滑游入动画状态
  float entryDelay = 0.0f;
  float entryTimer = 0.0f;
  float entryDuration = 1.5f;
  float entryDir = 1.0f;
  float entryStartX = -36.0f;
  float entryTargetX = 96.0f;
  float entryBaseY = 110.0f;
  bool entryRippled = false;
};

static inline float aquasoilY(float x, float z = 0.0f) {
  float dxL = (x - 68.0f) / 62.0f;
  float dxR = (x - 252.0f) / 58.0f;
  float leftMound = 16.0f * expf(-(dxL * dxL));
  float rightMound = 14.0f * expf(-(dxR * dxR));
  float backSlope = clampf(-z, -24.0f, 48.0f) * 0.12f;
  return FLOOR_Y + 6.0f - leftMound - rightMound - backSlope;
}

struct OxygenPearl {
  float x = 160, y = 160, z = 0;
  float age = 0, hold = 0.4f, life = 2.5f;
  float radius = 1.0f, rise = 20.0f, drift = 0.0f, phase = 0.0f;
};

enum ScapeStemKind : uint8_t {
  STEM_VALLISNERIA = 0,
  STEM_GREEN_ROTALA = 1,
  STEM_RED_ROTALA = 2
};

struct ScapeStone {
  float x, baseY, z, w, h, d, lean, rotY;
  int seed;
};

struct ScapeBranch {
  Vec3 p0, p1, p2, p3;
  float r0, r1;
};

struct ScapeMossPad {
  float x, y, z, rx, ry, rz;
};

struct ScapeStem {
  ScapeStemKind kind;
  float x, z, baseY, height, curve, phase, flex;
  float bend = 0.0f, velocity = 0.0f;
  int nodes = 7;
};

struct ScapeRosette {
  float x, z, baseY, scale, phase;
  float bend = 0.0f, velocity = 0.0f;
  int leaves = 6;
};

struct ScapeCarpet {
  float x, z, baseY, height, spread, phase;
  float bend = 0.0f;
  int blades = 6;
};

struct FoodGrain {
  uint32_t id = 0;
  float x = 160, y = 30, sink = 9, phase = 0, age = 0, landedAge = 0;
};

struct Ripple {
  float x = 160, y = 30, age = 0, radius = 24;
};

struct Bubble {
  float x = 160, y = 120, z = 0;
  float age = 0, life = 2.0f, radius = 1.8f, rise = 24.0f, drift = 0.0f;
};

struct Mote {
  float x = 0, y = 0, z = 0, speed = 4, phase = 0;
};

enum FishingState : uint8_t {
  FISHING_IDLE = 0,
  FISHING_WAITING = 1,
  FISHING_BITING = 2,
  FISHING_LANDING = 3,    // 提竿上鱼：绷紧鱼线、摆尾挣扎、破水溅花飞出顶部的连续动画
  FISHING_RETRACTING = 4  // 空钩收竿：平滑快速收线出水
};

struct FishingRig {
  FishingState state = FISHING_IDLE;
  float x = 160, rodX = 160, baseRodX = 160, y = 24;
  float lureX = 160, lureY = 28, lureTargetX = 160;
  float castOffset = 0, targetY = 160;
  float driftPhase = 0, driftAmp = 6;
  const char* baitColor = "#ffca77";
  uint32_t biteFishId = 0;
  float biteTimer = 0;
  float waitTime = 0;
  float minBiteWait = 1.4f;
  float animTime = 0.0f;
  float animDuration = 0.78f;
  float startLureX = 160.0f, startLureY = 160.0f;
  bool breachedSurface = false;
  float splashTimer = 0.0f;
  int caughtCount = 0;
  const char* lastCaught = nullptr;
};

struct HandRig {
  bool active = false;
  float x = 160, y = 120;
  bool grabbing = false;
  uint32_t caughtFishId = 0;
  float rippleCooldown = 0;
};

enum ToolMode : uint8_t {
  TOOL_FEED = 0,
  TOOL_ROD = 1,
  TOOL_HAND = 2
};

// ===== Plants Subsystem (1:1 port of src/plants.js + smooth 12-seg stems) =====
namespace Plants {

static inline float unit(float v) { return clampf(v, 0.0f, 1.0f); }

static inline void updateGrowth(Plant& plant, float progress) {
  float p = fmodf(progress, 1.0f);
  if (p < 0.0f) p += 1.0f;
  plant.progress = p;
  plant.stageIdx = (p < 0.12f) ? 0 : ((p < 0.50f) ? 1 : ((p < 0.76f) ? 2 : 3));
  float fraction = unit(fminf(p / 0.5f, (1.0f - p) / 0.24f));
  plant.growth = 0.24f + 0.76f * fraction * fraction * (3.0f - 2.0f * fraction);
}

static inline void grow(Plant& plant, float seconds) {
  updateGrowth(plant, plant.progress + seconds / (PLANT_SPECIES[plant.kind].cycleHours * 3600.0f));
}

static inline Plant create(PlantKind kind, uint32_t seed, float x, float y, float progress = 0.5f) {
  const PlantSpeciesSpec& type = PLANT_SPECIES[kind];
  uint32_t state = seed;
  auto rnd = [&]() -> float {
    state = state * 1664525u + 1013904223u;
    return (float)state / 4294967296.0f;
  };
  float size = 0.82f + 0.30f * rnd();
  int count = type.shoots + (int)floorf(rnd() * 2.0f);
  Plant plant;
  plant.kind = kind;
  plant.seed = seed;
  plant.x = x;
  plant.y = y;
  plant.shoots.reserve(count);
  float maxH = 1.0f;
  for (int i = 0; i < count; i++) {
    float side = (count > 1) ? (2.0f * (float)i / (float)(count - 1) - 1.0f) : 0.0f;
    PlantShoot sh;
    sh.root = side * (kind == PLANT_GELIDIUM ? 6.0f : 3.0f);
    sh.reach = type.spread * size * (side + (rnd() - 0.5f) * 0.25f);
    sh.height = type.height * size * (1.0f - (type.blade.hasBlade ? 0.22f : 0.33f) * fabsf(side)) * (0.86f + 0.25f * rnd());
    sh.curve = (rnd() - 0.5f) * 5.0f;
    sh.phase = rnd() * TAU;
    sh.width = (0.8f + 0.45f * rnd()) * size;
    sh.nodes = (kind == PLANT_GELIDIUM ? 3 : 4) + (int)floorf(rnd() * 3.0f);
    if (sh.height > maxH) maxH = sh.height;
    plant.shoots.push_back(sh);
  }
  plant.height = maxH;
  if (type.minHeight > 0.0f && maxH > 0.01f) {
    float targetH = type.minHeight + (type.height - type.minHeight) * (size - 0.82f) / 0.30f;
    float sc = targetH / maxH;
    for (auto& sh : plant.shoots) sh.height *= sc;
    plant.height = targetH;
  }
  plant.phase = rnd() * TAU;
  plant.bend = 0.0f;
  plant.velocity = 0.0f;
  plant.time = 0.0f;
  updateGrowth(plant, progress);
  return plant;
}

static inline void step(Plant& plant, const std::vector<Fish>& fishList, float time, float dt, float tiltFlow = 0.0f) {
  const PlantSpeciesSpec& type = PLANT_SPECIES[plant.kind];
  float flow = 4.6f * sinf(time * 1.15f + plant.x * 0.021f) + 2.0f * sinf(time * 1.8f + plant.phase) + tiltFlow;
  float currentHeight = plant.height * plant.growth;
  for (const auto& animal : fishList) {
    float distFromRoot = plant.y - animal.y;
    float sampleHeight = (type.minHeight > 0.0f)
      ? clampf(distFromRoot, 0.0f, currentHeight)
      : (type.height * plant.growth * 0.55f);
    float az = animal.hasManta ? animal.manta.z : animal.z;
    float gap = hypot3f(animal.x - plant.x, sampleHeight - distFromRoot, az);
    if (gap < 38.0f) flow += (1.0f - gap / 38.0f) * animal.vx * 0.45f;
  }
  float target = clampf(flow, -16.0f, 16.0f) * type.flex;
  plant.velocity += ((target - plant.bend) * 24.0f - plant.velocity * 5.5f) * dt;
  plant.bend += plant.velocity * dt;
  plant.time = time;
}

static inline float spineX(const Plant& plant, const PlantShoot& shoot, float t) {
  const PlantSpeciesSpec& type = PLANT_SPECIES[plant.kind];
  float flutter = sinf(plant.time * 1.65f + shoot.phase - t * 2.0f) * type.flex;
  float wave = (type.blade.sway != 0.0f) ? (sinf(plant.time * 1.25f + shoot.phase - t * 6.0f) * type.blade.sway) : 0.0f;
  return plant.growth * (shoot.root + shoot.reach * t + shoot.curve * sinf(t * PI_F) +
                         t * t * (plant.bend + (flutter * 2.0f + wave) * t));
}

static inline void perch(const Plant& plant, float& ox, float& oy) {
  const PlantShoot& sh = plant.shoots[plant.shoots.size() / 2];
  ox = plant.x + spineX(plant, sh, 0.64f);
  oy = plant.y - sh.height * plant.growth * 0.64f;
}

static inline void leaf(Canvas2D& path, float x, float y, float dx, float dy, float width) {
  float len = hypotf(dx, dy);
  if (len < 1e-4f) return;
  float nx = -dy / len * width;
  float ny = dx / len * width;
  path.moveTo(x, y);
  path.quadraticCurveTo(x + dx * 0.55f + nx, y + dy * 0.55f + ny, x + dx, y + dy);
  path.quadraticCurveTo(x + dx * 0.45f - nx, y + dy * 0.45f - ny, x, y);
}

static inline void kelpBlade(Canvas2D& path, const Plant& plant, const PlantShoot& shoot,
                             float height, float width, const BladeSpec& blade) {
  auto edge = [&](float t, float side) -> float {
    float along = unit((t - blade.stalk) / fmaxf(0.01f, 1.0f - blade.stalk));
    float span = 0.25f * sinf(PI_F * t) + blade.width * powf(fmaxf(0.0f, sinf(PI_F * along)), 0.46f);
    float wave = sinf(along * 20.0f - plant.time * 2.0f + shoot.phase + side);
    return spineX(plant, shoot, t) + side * width * span * (1.0f + wave * 0.28f * along);
  };
  path.moveTo(spineX(plant, shoot, 0.0f), 0.0f);
  constexpr int SEGMENTS = 12;
  for (int i = 1; i <= SEGMENTS; i++) {
    float t = (float)i / (float)SEGMENTS;
    path.lineTo(edge(t, -1.0f), -height * t);
  }
  for (int i = SEGMENTS - 1; i > 0; i--) {
    float t = (float)i / (float)SEGMENTS;
    path.lineTo(edge(t, 1.0f), -height * t);
  }
  path.closePath();
}

static inline void draw(Canvas2D& ctx, const Holo3D::Camera& cam, const Plant& plant) {
  ProjPt root = cam.project(plant.x, VANISHING_Y - plant.y, 0.0f);
  ctx.save();
  ctx.translate(root.x, root.y);
  ctx.scale(root.scale, root.scale);
  const PlantSpeciesSpec& type = PLANT_SPECIES[plant.kind];
  fastAquaStroke(ctx, type.color, 0.72f, [&](Canvas2D& path) {
    for (const auto& shoot : plant.shoots) {
      float h = shoot.height * plant.growth;
      float w = shoot.width * plant.growth;
      int nodes = shoot.nodes;
      if (type.blade.hasBlade) {
        kelpBlade(path, plant, shoot, h, w, type.blade);
        continue;
      }
      path.moveTo(spineX(plant, shoot, 0.0f), 0.0f);
      for (int i = 1; i <= 7; i++) {
        float t = (float)i / 7.0f;
        path.lineTo(spineX(plant, shoot, t), -h * t);
      }
      if (plant.kind == PLANT_SEA_GRAPE) {
        int count = std::min(nodes * 2, 8);
        for (int i = 0; i < count; i++) {
          float t = 0.42f + 0.56f * (float)i / (float)std::max(1, count - 1);
          float radius = w * (1.65f - 0.60f * t) * unit((plant.growth - 0.4f * t) * 3.0f);
          if (radius < 0.25f) continue;
          float cx = spineX(plant, shoot, t) + ((i % 2 == 0) ? radius : -radius);
          float cy = -h * t;
          // 轻量 6 边形近似小圆珠（320x240 屏幕上半径 1~3px 与整圆视觉一致，光栅化提速 4x）
          float rx = radius * 0.866f, ry = radius * 0.5f;
          path.moveTo(cx + radius, cy);
          path.lineTo(cx + ry, cy + rx);
          path.lineTo(cx - ry, cy + rx);
          path.lineTo(cx - radius, cy);
          path.lineTo(cx - ry, cy - rx);
          path.lineTo(cx + ry, cy - rx);
          path.closePath();
        }
        continue;
      }
      for (int i = 1; i <= nodes; i++) {
        float t = (float)i / (float)(nodes + 1);
        float unfurl = unit((plant.growth - 0.62f * t) * 3.0f);
        if (unfurl < 0.02f) continue;
        float span = w * (1.0f - 0.44f * t) * 6.0f * unfurl;
        for (int sIdx = 0; sIdx < 2; sIdx++) {
          float side = (sIdx == 0) ? -1.0f : 1.0f;
          float base = spineX(plant, shoot, t);
          float py = -h * t;
          if (plant.kind == PLANT_KAJIME) {
            leaf(path, base, py, side * span, -span * 0.72f, w * 1.5f * unfurl);
          } else {
            path.moveTo(base, py);
            path.quadraticCurveTo(base + side * span * 0.76f, py - 0.5f, base + side * span, py - span * 0.85f);
            path.moveTo(base + side * span * 0.48f, py - span * 0.17f);
            path.lineTo(base + side * span * 0.55f, py - span * 0.75f);
          }
        }
      }
    }
  }, 0.60f + 0.18f * plant.growth);
  ctx.restore();
}

} // namespace Plants

// ===== Manta Ray Subsystem (1:1 port of src/manta.js with quadratic B-splines) =====
namespace Manta {

struct Station { float span, lead, trail, bend; };

static inline const Station* getStations() {
  static const Station ST[8] = {
    { 0.00f,  17.0f, -16.0f, 0.0f },
    { 0.17f,  15.7f, -17.0f, powf(0.17f, 1.56f) },
    { 0.36f,  12.0f, -17.4f, powf(0.36f, 1.56f) },
    { 0.56f,   6.8f, -18.5f, powf(0.56f, 1.56f) },
    { 0.75f,  -0.5f, -19.8f, powf(0.75f, 1.56f) },
    { 0.90f,  -8.2f, -19.2f, powf(0.90f, 1.56f) },
    { 0.98f, -14.2f, -17.8f, powf(0.98f, 1.56f) },
    { 1.06f, -18.2f, -18.2f, 1.08f },
  };
  return ST;
}

static inline MantaPose create(const Fish& fish, float heading) {
  MantaPose p;
  p.yaw = (heading < 0.0f) ? (PI_F - 0.64f) : 0.64f;
  p.yawRate = 0.0f;
  p.pitch = -0.12f;
  p.roll = heading * 0.16f;
  p.z = -25.0f;
  p.speed = 24.0f;
  p.phase = 0.45f + fish.phase * 0.12f;
  p.effort = 0.81f;
  p.turnBias = 0.0f;
  p.cadence = 2.6f + fish.phase * 0.12f;
  p.turnSide = heading;
  p.goalX = (heading < 0.0f) ? 44.0f : (WIDTH - 44.0f);
  p.goalY = fish.y - 22.0f;
  p.goalZ = 29.0f;
  return p;
}

template <typename RngFn>
static inline void swim(Fish& fish, const FoodGrain* meal, float dt, RngFn&& rnd,
                        bool openOcean = false, const std::vector<Fish>* peers = nullptr) {
  MantaPose& pose = fish.manta;
  const SpeciesSpec& type = SPECIES_TABLE[fish.kind];
  bool startled = (fish.fright >= 0.35f);
  const float minBoundX = openOcean ? -112.0f : 38.0f;
  const float maxBoundX = openOcean ? (WIDTH + 112.0f) : (WIDTH - 38.0f);

  if (openOcean) {
    // 海洋馆巨幕模式：魔鬼鱼无视边缘/食物阻挡，自由全高程 (y=36..194) 单向穿屏巡游，绝不卡在边缘！
    if (fish.x > WIDTH + 104.0f || fish.x < -104.0f) {
      bool goRight = (cosf(pose.yaw) >= 0.0f) ? (rnd() < 0.72f) : (rnd() < 0.28f);
      fish.x = goRight ? -98.0f : (WIDTH + 98.0f);
      pose.goalX = goRight ? (WIDTH + 160.0f) : -160.0f;
      pose.yaw = goRight ? 0.0f : PI_F;
      fish.y = 36.0f + rnd() * 158.0f;
      pose.goalY = 36.0f + rnd() * 158.0f;
      pose.z = -46.0f + rnd() * 82.0f;
      pose.goalZ = clampf(pose.z + (rnd() - 0.5f) * 34.0f, -48.0f, 42.0f);
    } else {
      float dir = (cosf(pose.yaw) >= 0.0f) ? 1.0f : -1.0f;
      pose.goalX = (dir > 0.0f) ? (WIDTH + 160.0f) : -160.0f;
    }
    meal = nullptr;
    startled = false;
  } else if (!meal && !startled && hypotf(pose.goalX - fish.x, pose.goalZ - pose.z) < 26.0f) {
    // 利用个体 ID 错开目标点高度与景深层，彻底杜绝多只魔鬼鱼重合在同一直线往返
    float idShift = (float)((fish.id * 17u) % 5u) * 11.0f - 22.0f;
    pose.goalX = (pose.goalX < WIDTH * 0.5f) ? (WIDTH - 36.0f - rnd() * 42.0f) : (36.0f + rnd() * 42.0f);
    pose.goalY = clampf(48.0f + rnd() * 118.0f + idShift * 0.6f, 44.0f, 184.0f);
    pose.goalZ = clampf(((pose.goalZ >= 0.0f) ? (-50.0f + rnd() * 24.0f) : (20.0f + rnd() * 32.0f)) + idShift * 0.4f, -56.0f, 55.0f);
    pose.turnSide *= -1.0f;
  }

  float aimX = pose.goalX, aimY = pose.goalY, aimZ = pose.goalZ;
  if (peers && !meal && !startled) {
    for (const auto& pr : *peers) {
      if (pr.id == fish.id || pr.kind != FISH_RAY) continue;
      float dxp = fish.x - pr.x, dyp = fish.y - pr.y, dzp = pose.z - pr.manta.z;
      float d = hypot3f(dxp, dyp, dzp);
      if (d < 68.0f && d > 0.1f) {
        float push = (68.0f - d) * 0.85f;
        aimY = clampf(aimY + ((fish.id > pr.id) ? push : -push), 44.0f, 186.0f);
        aimZ = clampf(aimZ + ((fish.id > pr.id) ? -push : push) * 0.7f, -56.0f, 55.0f);
      }
    }
  }
  if (meal) {
    aimX = clampf(meal->x, 37.0f, WIDTH - 37.0f);
    aimY = clampf(meal->y, 45.0f, 190.0f);
    aimZ = 0.0f;
  }
  if (startled) {
    aimX = clampf(fish.x + fish.fleeX * 72.0f, minBoundX, maxBoundX);
    aimY = clampf(fish.y + fish.fleeY * 65.0f, 54.0f, 180.0f);
    aimZ = -44.0f;
  }

  float dx = aimX - fish.x;
  float dz = aimZ - pose.z;
  float gap = hypotf(dx, dz);
  float yawError = angleDelta(atan2f(dz, dx), pose.yaw);
  if (fabsf(yawError) > 3.0f && !meal && !startled) yawError = fabsf(yawError) * pose.turnSide;
  float targetRate = clampf(yawError * 1.9f, -1.58f, 1.58f);
  pose.yawRate = easef(pose.yawRate, targetRate, 5.1f, dt);
  pose.yaw = angleDelta(pose.yaw + pose.yawRate * dt, 0.0f);
  pose.roll = easef(pose.roll, pose.yawRate * -0.34f, 3.1f, dt);
  pose.turnBias = easef(pose.turnBias, pose.yawRate * 0.53f, 3.2f, dt);

  float turn = fabsf(pose.yawRate);
  pose.cadence = wrapTau(pose.cadence + dt * fish.rhythm);
  float cCad = fmaxf(0.0f, cosf(pose.cadence));
  float glide = cCad * cCad * fmaxf(0.0f, 1.0f - turn);
  float effort = startled ? 1.2f : (meal ? 0.93f : (mixf(0.91f, 0.25f, glide) + turn * 0.16f));
  pose.effort = easef(pose.effort, effort, 2.4f, dt);
  pose.phase = wrapTau(pose.phase + dt * (2.1f + pose.effort * 2.15f + turn * 0.22f));
  float thrust = fmaxf(0.0f, sinf(pose.phase - 0.38f));
  float cruiseSpeed = type.speed - glide * 8.0f + thrust * pose.effort * 11.0f;
  float approachSpeed = meal ? clampf((gap - 14.0f * fish.size) * 2.1f, 0.0f, 31.0f) : cruiseSpeed;
  pose.speed = easef(pose.speed, startled ? 43.0f : fmaxf(meal ? 0.0f : 3.0f, approachSpeed - turn * 6.8f), 2.1f, dt);

  float verticalGoal = atan2f(aimY - fish.y, fmaxf(meal ? 20.0f : 38.0f, gap));
  float pitch = clampf(verticalGoal * 0.92f, -0.40f, 0.40f) + cosf(pose.phase) * 0.045f;
  pose.pitch = easef(pose.pitch, pitch, 2.6f, dt);
  float horizontal = pose.speed * cosf(pose.pitch);
  fish.vx = cosf(pose.yaw) * horizontal;
  float lift = fmaxf(meal ? 34.0f : 15.0f, pose.speed);
  fish.vy = sinf(pose.pitch) * lift + cosf(pose.phase) * 0.72f;
  fish.x = openOcean ? (fish.x + fish.vx * dt) : clampf(fish.x + fish.vx * dt, minBoundX, maxBoundX);
  fish.y = clampf(fish.y + fish.vy * dt, openOcean ? 34.0f : 44.0f, openOcean ? 196.0f : 191.0f);
  if (fabsf(fish.vx) > 1.0f) fish.facing = (fish.vx >= 0.0f) ? 1.0f : -1.0f;
  pose.z = clampf(pose.z + sinf(pose.yaw) * horizontal * dt, -58.0f, 57.0f);
  fish.z = pose.z;
}

static inline Vec3 worldTransform(const Fish& fish, float x, float y, float side) {
  const MantaPose& p = fish.manta;
  float cy = cosf(p.yaw), sy = sinf(p.yaw);
  float cp = cosf(p.pitch), sp = sinf(p.pitch);
  float cr = cosf(p.roll), sr = sinf(p.roll);
  float down = y * cr - side * sr;
  float right = y * sr + side * cr;
  float forward = x * cp - down * sp;
  float vertical = x * sp + down * cp;
  float across = forward * cy - right * sy;
  float depth = forward * sy + right * cy;
  return {
    fish.x + across * fish.size,
    fish.y + vertical * fish.size,
    p.z + depth * fish.size
  };
}

static inline Vec3 mouthPosition(const Fish& fish) {
  return worldTransform(fish, 17.0f, 1.0f, 0.0f);
}

static inline ProjPt projectLocal(const Holo3D::Camera& cam, const Fish& fish, float x, float y, float side) {
  Vec3 w = worldTransform(fish, x, y, side);
  ProjPt pt = cam.project(w[0], VANISHING_Y - w[1] - w[2] * 0.24f, w[2]);
  pt.d = w[2];
  return pt;
}

static inline ProjPt wingPoint(const Holo3D::Camera& cam, const Fish& fish, const Station& st, float side, float chord) {
  const MantaPose& pose = fish.manta;
  float timing = pose.phase - st.span * 1.87f - chord * 1.15f + side * (0.11f + pose.turnBias * 0.19f);
  float curvedStroke = sinf(timing) + 0.15f * sinf(2.0f * timing - 0.65f);
  float amplitude = st.bend * (17.6f * pose.effort + side * pose.turnBias * 4.8f);
  float height = amplitude * curvedStroke - sinf(chord * PI_F) * 2.9f * (1.0f - st.span);
  float reach = side * (28.0f * st.span - st.bend * fabsf(height) * 0.23f);
  return projectLocal(cam, fish, mixf(st.lead, st.trail, chord), height, reach);
}

static inline void drawPanel(Canvas2D& ctx, const std::vector<ProjPt>& pts, const char* edgeCss,
                             const char* fillCss, float weight, float brightness) {
  ctx.beginPath();
  traceBSpline(ctx, pts, true);
  ctx.fillStyle = fillCss;
  ctx.fill();
  aquaStroke(ctx, edgeCss, weight, [&](Canvas2D& p) { traceBSpline(p, pts, true); }, brightness);
}

static inline void drawWing(Canvas2D& ctx, const Holo3D::Camera& cam, const Fish& fish,
                            float side, const char* const colors[3], float nearAmt) {
  const Station* st = getStations();
  static constexpr int PICK[6] = { 0, 1, 2, 4, 6, 7 };
  auto surface = [&](float chord) {
    std::vector<ProjPt> out;
    out.reserve(6);
    for (int i = 0; i < 6; i++) out.push_back(wingPoint(cam, fish, st[PICK[i]], side, chord));
    return out;
  };
  std::vector<ProjPt> lead = surface(0.0f);
  std::vector<ProjPt> trail = surface(1.0f);
  // 翼尖保留锐利尖角（前后缘在尖端直接收束成尖点，不再被闭合 B-spline 磨圆）
  auto tracePointedWing = [&](Canvas2D& p) {
    p.moveTo(lead[0].x, lead[0].y);
    for (int i = 1; i < 5; i++) {
      p.quadraticCurveTo(lead[i].x, lead[i].y, (lead[i].x + lead[i + 1].x) * 0.5f, (lead[i].y + lead[i + 1].y) * 0.5f);
    }
    p.lineTo(lead[5].x, lead[5].y); // crisp pointed wingtip!
    for (int i = 4; i >= 1; i--) {
      p.quadraticCurveTo(trail[i].x, trail[i].y, (trail[i].x + trail[i - 1].x) * 0.5f, (trail[i].y + trail[i - 1].y) * 0.5f);
    }
    p.lineTo(trail[0].x, trail[0].y);
    p.closePath();
  };

  ctx.beginPath();
  tracePointedWing(ctx);
  ctx.fillStyle = "#030c13";
  ctx.fill();
  aquaStroke(ctx, colors[0], mixf(0.81f, 1.10f, nearAmt), tracePointedWing, mixf(0.56f, 0.97f, nearAmt));

  std::vector<ProjPt> mid55 = surface(0.55f);
  mid55.resize(5);
  fastAquaStroke(ctx, colors[1], 0.68f, [&](Canvas2D& p) { traceBSpline(p, mid55, false); }, mixf(0.43f, 0.90f, nearAmt));
}

static inline void draw(Canvas2D& ctx, const Holo3D::Camera& cam, const Fish& fish) {
  const MantaPose& pose = fish.manta;
  const char* const* colors = SPECIES_TABLE[fish.kind].colors;
  const Station* st = getStations();
  float depthGap = wingPoint(cam, fish, st[4], 1.0f, 0.4f).d - wingPoint(cam, fish, st[4], -1.0f, 0.4f).d;
  float farSide = (depthGap >= 0.0f) ? -1.0f : 1.0f;
  float nearness = 0.5f + 0.5f * clampf(fabsf(depthGap) / 33.0f, 0.0f, 1.0f);

  std::vector<ProjPt> tail;
  tail.reserve(9);
  for (int i = 0; i < 9; i++) {
    float s = (float)i / 8.0f;
    float sway = (sinf(pose.phase - s * 4.1f) * 4.8f - pose.turnBias * 12.0f) * s * s;
    tail.push_back(projectLocal(cam, fish, -15.0f - s * 31.0f,
                                1.5f + s * 3.1f + sinf(pose.phase - s * 3.0f - 0.6f) * s * 2.6f, sway));
  }
  aquaStroke(ctx, colors[1], 0.75f, [&](Canvas2D& p) { traceBSpline(p, tail, false); }, 0.88f);

  drawWing(ctx, cam, fish, farSide, colors, 1.0f - nearness);
  drawWing(ctx, cam, fish, -farSide, colors, nearness);

  static constexpr float BODY_VERTS[10][3] = {
    {-19.0f,  0.2f,  0.0f}, {-12.0f, -1.0f, -6.1f}, { -3.0f, -2.1f, -8.2f},
    {  8.0f, -2.1f, -7.2f}, { 15.0f, -1.8f, -5.5f}, { 18.0f, -0.6f,  0.0f},
    { 15.0f, -1.8f,  5.5f}, {  8.0f, -2.1f,  7.2f}, { -3.0f, -2.1f,  8.2f},
    {-12.0f, -1.0f,  6.1f},
  };
  std::vector<ProjPt> bodyPts;
  bodyPts.reserve(10);
  for (int i = 0; i < 10; i++) {
    bodyPts.push_back(projectLocal(cam, fish, BODY_VERTS[i][0], BODY_VERTS[i][1], BODY_VERTS[i][2]));
  }
  drawPanel(ctx, bodyPts, colors[0], "#020b11", 0.95f, 0.91f);

  static constexpr float SPINE_VERTS[4][3] = {
    {-13.0f, -2.0f, 0.0f}, {-5.0f, -4.5f, 0.0f}, {5.0f, -5.3f, 0.0f}, {14.0f, -3.1f, 0.0f}
  };
  std::vector<ProjPt> spinePts;
  spinePts.reserve(4);
  for (int i = 0; i < 4; i++) {
    spinePts.push_back(projectLocal(cam, fish, SPINE_VERTS[i][0], SPINE_VERTS[i][1], SPINE_VERTS[i][2]));
  }
  aquaStroke(ctx, "#adfffe", 0.58f, [&](Canvas2D& p) { traceBSpline(p, spinePts, false); }, 0.76f);

  float sides[2] = { farSide, -farSide };
  for (int sIdx = 0; sIdx < 2; sIdx++) {
    float side = sides[sIdx];
    float nearAmt = (side == farSide) ? (1.0f - nearness) : nearness;
    static constexpr float LOBE[4][3] = {
      {13.0f, 0.3f, 4.2f}, {19.2f, 0.4f, 5.7f}, {21.8f, 0.8f, 4.2f}, {19.3f, 2.0f, 2.5f}
    };
    std::vector<ProjPt> lobePts;
    lobePts.reserve(4);
    for (int i = 0; i < 4; i++) {
      lobePts.push_back(projectLocal(cam, fish, LOBE[i][0], LOBE[i][1], LOBE[i][2] * side));
    }
    aquaStroke(ctx, colors[0], 0.73f, [&](Canvas2D& p) { traceBSpline(p, lobePts, false); }, mixf(0.61f, 0.85f, nearAmt));
    ProjPt pupil = projectLocal(cam, fish, 13.0f, -2.8f, 5.0f * side);
    aquaPoint(ctx, pupil.x, pupil.y, mixf(0.60f, 0.91f, nearAmt), colors[2], mixf(0.50f, 0.97f, nearAmt));
  }
}

} // namespace Manta

} // namespace CyberAquariumApp

// ===== Main Aquarium Scene =====
class AquariumScene : public SceneBase {
public:
  using Canvas2D = CyberCanvas::Canvas2D;
  using ProjPt = Holo3D::ProjPt;
  using Vec3 = Holo3D::Vec3;

  uint32_t rngState = 0xC7BE2026u;
  uint32_t nextFishId = 1;
  uint32_t nextFoodId = 1;

  float simTime = 0.0f;
  float stepAccum = 0.0f;
  std::vector<CyberAquariumApp::Fish> fish;
  std::vector<CyberAquariumApp::Plant> plants;
  std::vector<CyberAquariumApp::FoodGrain> food;
  std::vector<CyberAquariumApp::Ripple> ripples;
  std::vector<CyberAquariumApp::Bubble> bubbles;
  std::vector<CyberAquariumApp::OxygenPearl> pearls;
  std::array<CyberAquariumApp::Mote, 14> motes;

  // PSRAM 静态 3D 场景底图预烘焙缓存 (海缸/草缸/埃及神仙缸/溪流青石缸/海洋馆巨幕玻璃缸)
  static constexpr int TANK_COUNT = 5;
  mutable uint16_t* bgCache[TANK_COUNT] = { nullptr, nullptr, nullptr, nullptr, nullptr };
  mutable bool bgCacheValid[TANK_COUNT] = { false, false, false, false, false };
  mutable bool bgCacheMirror[TANK_COUNT] = { false, false, false, false, false };

  float nextBubble = 3.2f;
  float nextPearl = 0.22f;
  int eaten = 0;
  const char* lastEater = nullptr;
  float reefX = 253.0f, reefY = 215.0f;

  CyberAquariumApp::FishingRig fishing{};
  CyberAquariumApp::HandRig hand{};
  CyberAquariumApp::ToolMode toolMode = CyberAquariumApp::TOOL_FEED;
  float castForce = 0.75f;

  // Penta-Tank State (0: 深海生态, 1: 水下森林草缸, 2: 埃及神仙枯木缸, 3: 溪流青石缸, 4: 海洋馆巨幕玻璃缸)
  int tankMode = 0;
  float tankSlide = 0.0f;
  float tankBadgeTimer = 0.0f;

  struct TankSlot {
    std::vector<CyberAquariumApp::Fish> fish;
    std::vector<CyberAquariumApp::Plant> plants;
    std::vector<CyberAquariumApp::FoodGrain> food;
    std::vector<CyberAquariumApp::Ripple> ripples;
    std::vector<CyberAquariumApp::Bubble> bubbles;
    std::vector<CyberAquariumApp::OxygenPearl> pearls;
    float nextBubble = 3.0f;
    float nextPearl = 0.2f;
    int eaten = 0;
    const char* lastEater = nullptr;
    CyberAquariumApp::FishingRig fishing{};
    CyberAquariumApp::HandRig hand{};
  };
  TankSlot tankSlots[TANK_COUNT]{};

  // 3D Planted Aquascape (水下森林草缸)
  std::array<CyberAquariumApp::ScapeStone, 4> scapeStones{};
  std::array<CyberAquariumApp::ScapeBranch, 3> scapeBranches{};
  std::array<CyberAquariumApp::ScapeMossPad, 4> scapeMossPads{};
  std::vector<CyberAquariumApp::ScapeStem> scapeStems;
  std::array<CyberAquariumApp::ScapeRosette, 6> scapeRosettes{};
  std::array<CyberAquariumApp::ScapeCarpet, 28> scapeCarpet{};

  // 3D South American Altum Biotope (埃及神仙缸 · 纯黄枝黑水造景)
  struct CatappaLeaf { float x, y, z, rx, ry, yaw; };
  struct RiverCobble { float x, y, z, rx, ry, rz; };
  std::array<RiverCobble, 5> altumCobbles{};
  std::array<CyberAquariumApp::ScapeBranch, 8> altumRoots{};
  std::array<CyberAquariumApp::ScapeRosette, 4> altumSwords{};
  std::vector<CyberAquariumApp::ScapeStem> altumVals;
  std::array<CatappaLeaf, 7> altumLeaves{};

  // 3D Stream Biotope (溪流青石缸 · 中央青石山群 + 黑尾大勾)
  std::array<CyberAquariumApp::ScapeStone, 6> streamStones{};

  // Zero camera tilt / drift inside aquarium (left/right tilt is dedicated to switching tanks)
  float camYaw = 0.0f, camPitch = 0.0f, camRoll = 0.0f;
  float tiltX = 0.0f, tiltY = 0.0f;
  float cursorX = 160.0f, cursorY = 160.0f;
  float lastFeedX = 160.0f, lastCastX = 160.0f, lastCastY = 136.0f;
  float modeToastTimer = 0.0f;
  const char* fishToastText = nullptr;
  const char* pendingCue = nullptr;

  // Prebaked 2D 4×4 Bayer ordered dithering LUTs preserving true screen row phase (y & 3)
  bool lutsBaked = false;
  uint16_t waterLut[CyberAquariumApp::LCD_H_I][4];
  uint16_t sandLut[64][4][4];

  Holo3D::DrawQueue drawQueue;

  inline float rand01() {
    rngState ^= rngState << 13;
    rngState ^= rngState >> 17;
    rngState ^= rngState << 5;
    return (float)(rngState & 0x00FFFFFFu) / 16777216.0f;
  }

  inline float between(float lo, float hi) {
    return CyberAquariumApp::mixf(lo, hi, rand01());
  }

  inline void stirHardwareEntropy() {
#ifdef ARDUINO
    rngState ^= (uint32_t)esp_random();
#else
    rngState ^= (uint32_t)(simTime * 100000.0f) * 2654435761u + 0x9E3779B9u;
#endif
    if (rngState == 0) rngState = 0xC7BE2026u;
  }

  inline float pickRandomSpotX(float& lastX, float margin = 28.0f) {
    stirHardwareEntropy();
    float nx = between(margin, CyberAquariumApp::WIDTH - margin);
    for (int tries = 0; tries < 8 && fabsf(nx - lastX) < 58.0f; tries++) {
      stirHardwareEntropy();
      nx = between(margin, CyberAquariumApp::WIDTH - margin);
    }
    lastX = nx;
    return nx;
  }

  void bakeDitherLuts() {
    using namespace CyberAquariumApp;
    static const float bayer4[4][4] = {
      { -0.375f,  0.125f, -0.250f,  0.250f },
      {  0.375f, -0.125f,  0.500f,  0.000f },
      { -0.1875f, 0.3125f,-0.3125f, 0.1875f},
      {  0.4375f,-0.0625f, 0.3125f,-0.1875f}
    };
    // Deep-sea water gradient (#07131c -> #02070c@0.58 -> #040b0e)
    for (int y = 0; y < LCD_H_I; y++) {
      float t = (float)y / (float)(LCD_H_I - 1);
      float wr, wg, wb;
      if (t <= 0.58f) {
        float u = t / 0.58f;
        wr = mixf(7.0f, 2.0f, u);
        wg = mixf(19.0f, 7.0f, u);
        wb = mixf(28.0f, 12.0f, u);
      } else {
        float u = (t - 0.58f) / 0.42f;
        wr = mixf(2.0f, 4.0f, u);
        wg = mixf(7.0f, 11.0f, u);
        wb = mixf(12.0f, 14.0f, u);
      }
      const float* brow = bayer4[y & 3];
      for (int x = 0; x < 4; x++) {
        float d = brow[x];
        uint8_t r8 = (uint8_t)clampf(wr + d * 5.0f, 0.0f, 255.0f);
        uint8_t g8 = (uint8_t)clampf(wg + d * 3.0f, 0.0f, 255.0f);
        uint8_t b8 = (uint8_t)clampf(wb + d * 5.0f, 0.0f, 255.0f);
        waterLut[y][x] = CyberCanvas::Color::pack565(r8, g8, b8);
      }
    }
    // Foreshortened sandbed gradient (#071219 -> #0b1b20) preserving screen row phase (y & 3)
    for (int s = 0; s < 64; s++) {
      float t = (float)s / 63.0f;
      float sr = mixf(7.0f, 11.0f, t);
      float sg = mixf(18.0f, 27.0f, t);
      float sb = mixf(25.0f, 32.0f, t);
      for (int ry = 0; ry < 4; ry++) {
        for (int rx = 0; rx < 4; rx++) {
          float d = bayer4[ry][rx];
          uint8_t sr8 = (uint8_t)clampf(sr + d * 5.0f, 0.0f, 255.0f);
          uint8_t sg8 = (uint8_t)clampf(sg + d * 3.0f, 0.0f, 255.0f);
          uint8_t sb8 = (uint8_t)clampf(sb + d * 5.0f, 0.0f, 255.0f);
          sandLut[s][ry][rx] = CyberCanvas::Color::pack565(sr8, sg8, sb8);
        }
      }
    }
    lutsBaked = true;
  }

  Holo3D::Camera buildCamera() const {
    Holo3D::CameraSpec spec;
    spec.width = CyberAquariumApp::WIDTH;
    spec.cx = CyberAquariumApp::WIDTH * 0.5f;
    spec.cy = CyberAquariumApp::VANISHING_Y;
    spec.originX = CyberAquariumApp::WIDTH * 0.5f;
    spec.pivotY = 0.0f;
    spec.yaw = camYaw;
    spec.pitch = camPitch;
    spec.roll = camRoll;
    spec.focal = CyberAquariumApp::FOCAL_LEN;
    spec.distance = CyberAquariumApp::FOCAL_LEN;
    return Holo3D::createCamera(spec);
  }

  static inline float depthScale(float z) {
    return CyberAquariumApp::FOCAL_LEN / fmaxf(35.0f, CyberAquariumApp::FOCAL_LEN - z);
  }

  inline ProjPt projectSpace(const Holo3D::Camera& cam, float x, float y, float z) const {
    return cam.project(x, CyberAquariumApp::VANISHING_Y - y - z * 0.24f, z);
  }

  static inline Vec3 swimmerWorld(const CyberAquariumApp::Fish& f, float x, float y, float side = 0.0f) {
    using namespace CyberAquariumApp;
    const SwimSpec& sw = SPECIES_TABLE[f.kind].swim;
    float cy = cosf(f.yaw), sy = sinf(f.yaw);
    float cp = cosf(f.pitch), sp = sinf(f.pitch);
    float cr = cosf(f.roll), sr = sinf(f.roll);

    if (f.kind == FISH_WHALE) {
      // 深海蓝鲸：从头顶到尾叶贯通全身的丝绸状上下柔波（慢频大振幅行波，尾鳍大幅度优雅滞后）
      float eff = clampf(0.62f + 0.48f * f.effort, 0.55f, 1.15f);
      float u = clampf((28.0f - x) / 68.0f, 0.0f, 1.14f);
      float wavePh = f.beat - u * 3.15f;
      float env = powf(u, 1.48f);
      float headNod = (1.0f - u) * sinf(f.beat + 0.45f) * 0.95f;
      y += headNod + env * (sinf(wavePh) + 0.16f * sinf(wavePh * 2.0f - 0.5f)) * 7.8f * eff;
      // 极轻微的柔和横向随动，避免死板
      side += env * sinf(wavePh * 0.5f) * 0.55f - env * f.bend * 0.35f;
    } else if (isSharkKind(f.kind)) {
      // 鲨鱼家族：从胸鳍前就开始传递的修长连续横向 S 柔波 + 轻盈上下浮沉韵律
      float eff = clampf(0.62f + 0.52f * f.effort, 0.55f, 1.22f);
      float u = clampf((20.0f - x) / 54.0f, 0.0f, 1.18f);
      float wavePh = f.beat - u * 3.25f;
      float env = powf(u, 1.45f);
      side += env * ((sinf(wavePh) + 0.18f * sinf(wavePh * 2.0f - 0.4f)) * sw.body * 1.42f * eff - f.bend * 0.72f);
      y += env * sinf(wavePh - 0.85f) * 1.55f * eff;
    } else if (f.kind == FISH_TUNA) {
      // 金枪鱼：高频率、紧致有力的尾柄推进摆动（头躯稳如炮弹，尾部极速扇动）
      float u = clampf((4.0f - x) / 34.0f, 0.0f, 1.18f);
      float wavePh = f.beat - u * 2.95f;
      side += powf(u, 2.05f) * sw.body * sinf(wavePh) * clampf(0.75f + 0.35f * f.effort, 0.65f, 1.25f);
    } else {
      float rear = clampf((9.0f - x) / 36.0f, 0.0f, 1.18f);
      float phase = f.beat - rear * 3.55f;
      float amplitude = (sw.active && sw.body > 0.0f) ? (powf(rear, 1.7f) * sw.body) : 0.0f;
      side += amplitude * ((sinf(phase) + 0.16f * sinf(phase * 2.0f)) * f.effort - f.bend * 0.80f);
      y += amplitude * cosf(phase - 0.4f) * f.effort * 0.24f;
    }

    float down = y * cr - side * sr;
    float lateral = y * sr + side * cr;
    float forward = x * cp - down * sp;
    float vertical = x * sp + down * cp;
    float depth = forward * sy + lateral * cy;
    float across = forward * cy - lateral * sy;
    return {
      f.x + across * f.size,
      f.y + vertical * f.size,
      f.z + depth * f.size
    };
  }

  inline ProjPt projectSwimmerPt(const Holo3D::Camera& cam, const CyberAquariumApp::Fish& f,
                                 float x, float y, float side = 0.0f) const {
    Vec3 w = swimmerWorld(f, x, y, side);
    ProjPt pt = projectSpace(cam, w[0], w[1], w[2]);
    pt.d = w[2];
    return pt;
  }

  static inline Vec3 mouthPosition(const CyberAquariumApp::Fish& f) {
    using namespace CyberAquariumApp;
    if (f.hasManta) return Manta::mouthPosition(f);
    if (f.kind == FISH_JELLY) return { f.x, f.y + 4.0f * f.size, f.z };
    const SpeciesSpec& sp = SPECIES_TABLE[f.kind];
    float forward = (f.kind == FISH_CRAB) ? 0.0f : sp.snoutX;
    float down = (f.kind == FISH_CRAB) ? -4.0f : sp.snoutY;
    float side = (f.kind == FISH_CRAB) ? 6.0f : 0.0f;
    float nose = (f.kind == FISH_PUFFER) ? (forward + 7.0f * f.inflate) : forward;
    return swimmerWorld(f, nose, down, side);
  }

  CyberAquariumApp::Fish* findFishById(uint32_t id) {
    if (id == 0) return nullptr;
    for (auto& f : fish) {
      if (f.id == id) return &f;
    }
    return nullptr;
  }

  void init() {
    bakeDitherLuts();
    reset();
  }

  void saveToSlot(int idx) {
    TankSlot& sl = tankSlots[idx];
    sl.fish = std::move(fish);
    sl.plants = std::move(plants);
    sl.food = std::move(food);
    sl.ripples = std::move(ripples);
    sl.bubbles = std::move(bubbles);
    sl.pearls = std::move(pearls);
    sl.nextBubble = nextBubble;
    sl.nextPearl = nextPearl;
    sl.eaten = eaten;
    sl.lastEater = lastEater;
    sl.fishing = fishing;
    sl.hand = hand;
  }

  void loadFromSlot(int idx) {
    TankSlot& sl = tankSlots[idx];
    fish = std::move(sl.fish);
    plants = std::move(sl.plants);
    food = std::move(sl.food);
    ripples = std::move(sl.ripples);
    bubbles = std::move(sl.bubbles);
    pearls = std::move(sl.pearls);
    nextBubble = sl.nextBubble;
    nextPearl = sl.nextPearl;
    eaten = sl.eaten;
    lastEater = sl.lastEater;
    fishing = sl.fishing;
    hand = sl.hand;
  }

  void switchTank(int targetMode, int dir = 1) {
    cancelLine();
    hideHand();
    if (toolMode == CyberAquariumApp::TOOL_ROD) toolMode = CyberAquariumApp::TOOL_FEED;
    int next = (targetMode >= 0 && targetMode < TANK_COUNT) ? targetMode : ((tankMode + 1) % TANK_COUNT);
    if (next != tankMode) {
      saveToSlot(tankMode);
      loadFromSlot(next);
      cancelLine();
      hideHand();
      tankMode = next;
    }
    tankSlide = (dir >= 0 ? 1.0f : -1.0f) * 42.0f;
    tankBadgeTimer = 1.45f;
  }

  void buildPlantedAquascape() {
    using namespace CyberAquariumApp;
    uint32_t s = 0x51A7E202u;
    auto rnd = [&]() -> float {
      s ^= s << 13;
      s ^= s >> 17;
      s ^= s << 5;
      return (float)(s & 0x00FFFFFFu) / 16777216.0f;
    };
    auto btw = [&](float lo, float hi) { return lo + (hi - lo) * rnd(); };

    // 迷你水下森林 (图二风格)：全幅通透翠绿水下森林——修长直立细茎 + 顶部蓬松羽状翠绿树冠 + 前景茂密牛毛草坪
    scapeStems.clear();
    scapeStems.reserve(34);
    for (int i = 0; i < 34; i++) {
      float frac = (float)i / 33.0f;
      float x = 10.0f + frac * 300.0f + btw(-3.2f, 3.2f);
      bool backRow = (i % 2 == 0);
      float z = backRow ? btw(-40.0f, -18.0f) : btw(-14.0f, 10.0f);
      // Tall straight slender stems reaching into lush top canopy (leaving open mid-water swimming corridor!)
      float h = backRow ? btw(148.0f, 190.0f) : btw(118.0f, 162.0f);
      scapeStems.push_back({
        STEM_GREEN_ROTALA, x, z, 220.0f,
        h, btw(-3.0f, 3.0f), btw(0.0f, CyberCanvas::TAU), btw(0.88f, 1.18f),
        0.0f, 0.0f, backRow ? 3 : 2
      });
    }

    // Lush foreground bright-green hairgrass carpet across the entire bottom floor
    for (int i = 0; i < 28; i++) {
      float x = clampf(8.0f + ((float)i / 27.0f) * 304.0f + btw(-2.5f, 2.5f), 8.0f, 312.0f);
      float z = btw(8.0f, 36.0f);
      scapeCarpet[i] = {
        x, z, 222.0f, btw(10.0f, 16.0f), btw(16.0f, 26.0f),
        btw(0.0f, CyberCanvas::TAU), 0.0f, 7
      };
    }
  }

  void buildAltumBiotope() {
    using namespace CyberAquariumApp;
    // 极简南美黑水枯木缸：无任何绿色水草，纯黑水底 + 舒展优雅的金黄色悬垂枯枝
    altumRoots[0] = { {  6.0f,  16.0f, -18.0f}, { 48.0f,  68.0f, -10.0f}, { 86.0f, 134.0f,  -2.0f}, {108.0f, 214.0f,   4.0f}, 5.4f, 1.5f };
    altumRoots[1] = { { 42.0f,  58.0f, -12.0f}, { 86.0f,  84.0f, -16.0f}, {132.0f, 114.0f, -18.0f}, {162.0f, 148.0f, -14.0f}, 3.4f, 0.8f };
    altumRoots[2] = { { 66.0f, 102.0f,  -6.0f}, { 46.0f, 140.0f,   2.0f}, { 30.0f, 178.0f,   8.0f}, { 18.0f, 214.0f,  12.0f}, 3.0f, 0.9f };
    altumRoots[3] = { { 88.0f,  80.0f, -15.0f}, {114.0f,  58.0f, -18.0f}, {140.0f,  46.0f, -20.0f}, {164.0f,  42.0f, -18.0f}, 2.1f, 0.7f };
    altumRoots[4] = { {312.0f,  18.0f, -16.0f}, {272.0f,  74.0f,  -8.0f}, {244.0f, 140.0f,   0.0f}, {232.0f, 214.0f,   6.0f}, 5.2f, 1.4f };
    altumRoots[5] = { {278.0f,  66.0f, -10.0f}, {236.0f,  96.0f, -15.0f}, {198.0f, 126.0f, -18.0f}, {172.0f, 158.0f, -14.0f}, 3.2f, 0.8f };
    altumRoots[6] = { {256.0f, 122.0f,  -2.0f}, {278.0f, 156.0f,   6.0f}, {294.0f, 186.0f,  12.0f}, {304.0f, 216.0f,  16.0f}, 2.8f, 0.9f };
    altumRoots[7] = { {236.0f,  92.0f, -14.0f}, {212.0f,  66.0f, -18.0f}, {190.0f,  52.0f, -20.0f}, {170.0f,  48.0f, -18.0f}, 1.9f, 0.7f };

    altumVals.clear();
    // Subtle fallen golden-amber leaves resting on river sand
    altumLeaves[0] = { 126.0f, 220.0f,  12.0f, 9.5f, 4.0f,  0.34f };
    altumLeaves[1] = { 188.0f, 221.0f,  16.0f, 9.0f, 3.8f, -0.42f };
    altumLeaves[2] = {  64.0f, 222.0f,  20.0f, 8.8f, 3.8f,  0.62f };
    altumLeaves[3] = { 258.0f, 222.0f,  18.0f, 8.5f, 3.6f, -0.35f };
    altumLeaves[4] = { 156.0f, 219.0f,  -6.0f, 8.2f, 3.5f,  0.14f };
    altumLeaves[5] = {  98.0f, 221.0f,  24.0f, 7.6f, 3.3f, -0.25f };
    altumLeaves[6] = { 218.0f, 220.0f,   8.0f, 8.0f, 3.4f,  0.48f };
  }

  void buildStreamBiotope() {
    using namespace CyberAquariumApp;
    // 溪流青石缸 (图一构图)：中央高耸青石主峰（峰顶暖金光晕）+ 左侧低缓青石肩 + 右侧冷峻青石双峰
    streamStones[0] = { 164.0f, 218.0f,  -4.0f, 44.0f, 114.0f, 32.0f,  14.0f,  0.22f, 1 }; // Central hero peak
    streamStones[1] = { 112.0f, 218.0f,   6.0f, 32.0f,  72.0f, 24.0f,  18.0f,  0.45f, 2 }; // Mid-left slope
    streamStones[2] = {  54.0f, 220.0f,  14.0f, 34.0f,  58.0f, 24.0f,   8.0f, -0.28f, 3 }; // Left rocky outcrop
    streamStones[3] = { 226.0f, 218.0f,   2.0f, 36.0f,  76.0f, 26.0f,  -8.0f, -0.36f, 4 }; // Right-mid dark ridge
    streamStones[4] = { 266.0f, 219.0f,  -6.0f, 38.0f,  86.0f, 28.0f, -12.0f,  0.52f, 5 }; // Right craggy peak
    streamStones[5] = { 302.0f, 222.0f,  12.0f, 22.0f,  42.0f, 18.0f,  -6.0f, -0.18f, 6 }; // Far-right shoulder
  }

  void reset() {
    using namespace CyberAquariumApp;
    if (!lutsBaked) bakeDitherLuts();
    rngState = 0xC7BE2026u;
    nextFishId = 1;
    nextFoodId = 1;
    simTime = 0.0f;
    stepAccum = 0.0f;
    tankMode = 0;
    tankSlide = 0.0f;
    tankBadgeTimer = 0.0f;

    fish.clear();
    plants.clear();
    food.clear();
    ripples.clear();
    bubbles.clear();
    pearls.clear();
    fish.reserve(CAPACITY);
    plants.reserve(8);
    food.reserve(40);
    pearls.reserve(56);

    nextBubble = 3.2f;
    nextPearl = 0.22f;
    eaten = 0;
    lastEater = nullptr;
    reefX = 253.0f;
    reefY = 215.0f;
    toolMode = TOOL_FEED;
    camYaw = 0.0f;
    camPitch = 0.0f;
    camRoll = 0.0f;
    tiltX = 0.0f;
    tiltY = 0.0f;
    cursorX = WIDTH * 0.5f;
    cursorY = HEIGHT * 0.5f;
    modeToastTimer = 0.0f;
    pendingCue = nullptr;

    for (int k = 0; k < TANK_COUNT; k++) bgCacheValid[k] = false;
    for (int i = 0; i < 14; i++) {
      motes[i] = {
        between(0.0f, WIDTH),
        between(0.0f, HEIGHT),
        -69.0f + 122.0f * (float)((i * 5) % 14) / 13.0f,
        between(2.0f, 7.0f),
        between(0.0f, CyberCanvas::TAU)
      };
    }

    fishing = FishingRig{};
    hand = HandRig{};

    // Airy 10-creature default Marine Tank spread wide across natural home zones (only 1 crab!)
    struct Starter { FishKind kind; float x, y, heading, scale; };
    static const Starter STARTERS[10] = {
      { FISH_TETRA,     44.0f,  62.0f,  1.0f, 1.00f },
      { FISH_TETRA,     28.0f,  76.0f,  1.0f, 1.00f },
      { FISH_TETRA,     64.0f,  86.0f,  1.0f, 1.00f },
      { FISH_RAY,      246.0f, 112.0f, -1.0f, 1.00f },
      { FISH_JELLY,    274.0f,  54.0f, -1.0f, 1.00f },
      { FISH_TANG,      86.0f, 138.0f,  1.0f, 1.00f },
      { FISH_CLOWN,    256.0f, 169.0f, -1.0f, 1.00f },
      { FISH_SEAHORSE,  52.0f, 158.0f,  1.0f, 1.00f },
      { FISH_CRAB,     168.0f, FLOOR_Y, 1.0f, 1.00f },
      { FISH_PUFFER,   214.0f, 121.0f, -1.0f, 1.00f },
    };
    for (const auto& s : STARTERS) {
      if (addFish(s.kind, s.x, s.y, s.heading)) {
        fish.back().size *= s.scale;
      }
    }

    // Airy 4-plant default Marine seaweed layout (1 plant trimmed for high FPS & clean negative space)
    struct PlantStarter { PlantKind kind; float x; float prog; };
    static const PlantStarter PLANT_LAYOUT[4] = {
      { PLANT_KELP,       36.0f, 0.48f },
      { PLANT_SEA_GRAPE,  92.0f, 0.54f },
      { PLANT_KOMBU,     222.0f, 0.50f },
      { PLANT_KAJIME,    292.0f, 0.52f },
    };
    for (const auto& pl : PLANT_LAYOUT) {
      uint32_t seed = (uint32_t)(rand01() * 4294967295.0f) + 17u;
      plants.push_back(Plants::create(pl.kind, seed, pl.x, between(222.0f, 228.0f), pl.prog));
    }

    // Build Underwater Forest (Tank 1), Golden-Branch Altum Biotope (Tank 2) & Seiryu Stream Biotope (Tank 3)
    buildPlantedAquascape();
    buildAltumBiotope();
    buildStreamBiotope();
    for (int k = 0; k < TANK_COUNT; k++) {
      tankSlots[k] = TankSlot{};
      tankSlots[k].fish.reserve(CAPACITY);
      tankSlots[k].pearls.reserve(56);
    }

    // Populate Tank 1 (Planted Aquascape: small fish + shrimp only, 0 big fish, 0 crabs)
    saveToSlot(0);
    loadFromSlot(1);
    tankMode = 1;
    static const Starter PLANTED_STARTERS[13] = {
      { FISH_TETRA,   74.0f, 116.0f,  1.0f, 1.0f },
      { FISH_TETRA,   96.0f, 128.0f,  1.0f, 1.0f },
      { FISH_TETRA,  118.0f, 108.0f,  1.0f, 1.0f },
      { FISH_TETRA,  144.0f, 134.0f,  1.0f, 1.0f },
      { FISH_TETRA,  168.0f, 120.0f, -1.0f, 1.0f },
      { FISH_TETRA,  196.0f, 138.0f, -1.0f, 1.0f },
      { FISH_TETRA,  224.0f, 114.0f, -1.0f, 1.0f },
      { FISH_TETRA,  248.0f, 130.0f, -1.0f, 1.0f },
      { FISH_TETRA,  136.0f, 152.0f,  1.0f, 1.0f },
      { FISH_TETRA,  206.0f, 156.0f, -1.0f, 1.0f },
      { FISH_SHRIMP,  92.0f, FLOOR_Y - 6.0f,  1.0f, 0.92f },
      { FISH_SHRIMP, 166.0f, FLOOR_Y - 8.0f,  1.0f, 0.92f },
      { FISH_SHRIMP, 232.0f, FLOOR_Y - 6.0f, -1.0f, 0.92f },
    };
    for (const auto& ps : PLANTED_STARTERS) {
      if (addFish(ps.kind, ps.x, ps.y, ps.heading)) {
        if (ps.kind == FISH_SHRIMP) fish.back().isCherryShrimp = true;
      }
    }
    burstPearls(12);
    saveToSlot(1);

    // Populate Tank 2 (South American Altum Angelfish Biotope: 10 Altum Angelfish!)
    loadFromSlot(2);
    tankMode = 2;
    static const Starter ALTUM_STARTERS[10] = {
      { FISH_ALTUM,  48.0f,  74.0f,  1.0f, 1.06f },
      { FISH_ALTUM,  96.0f, 118.0f,  1.0f, 0.98f },
      { FISH_ALTUM, 146.0f,  78.0f,  1.0f, 1.04f },
      { FISH_ALTUM, 198.0f, 128.0f, -1.0f, 0.96f },
      { FISH_ALTUM, 248.0f,  84.0f, -1.0f, 1.02f },
      { FISH_ALTUM, 276.0f, 146.0f, -1.0f, 0.92f },
      { FISH_ALTUM,  72.0f, 152.0f,  1.0f, 0.90f },
      { FISH_ALTUM, 134.0f, 148.0f,  1.0f, 0.94f },
      { FISH_ALTUM, 178.0f,  96.0f, -1.0f, 1.00f },
      { FISH_ALTUM, 224.0f, 158.0f, -1.0f, 0.92f },
    };
    for (const auto& as : ALTUM_STARTERS) {
      if (addFish(as.kind, as.x, as.y, as.heading)) {
        fish.back().size *= as.scale;
      }
    }
    saveToSlot(2);

    // Populate Tank 3 (Seiryu Stream Biotope: Lively 3D School of 18 Black-tail Stream Tetras!)
    loadFromSlot(3);
    tankMode = 3;
    static const Starter STREAM_STARTERS[18] = {
      { FISH_BLACKTAIL,  32.0f,  52.0f,  1.0f, 1.04f },
      { FISH_BLACKTAIL,  54.0f,  72.0f,  1.0f, 0.96f },
      { FISH_BLACKTAIL,  76.0f,  46.0f,  1.0f, 1.02f },
      { FISH_BLACKTAIL,  62.0f,  98.0f,  1.0f, 0.94f },
      { FISH_BLACKTAIL,  92.0f,  66.0f,  1.0f, 1.00f },
      { FISH_BLACKTAIL, 114.0f,  88.0f,  1.0f, 0.98f },
      { FISH_BLACKTAIL,  84.0f, 122.0f,  1.0f, 0.92f },
      { FISH_BLACKTAIL, 128.0f,  54.0f,  1.0f, 1.02f },
      { FISH_BLACKTAIL, 146.0f, 108.0f,  1.0f, 0.95f },
      { FISH_BLACKTAIL, 168.0f,  74.0f,  1.0f, 1.00f },
      { FISH_BLACKTAIL, 192.0f,  92.0f,  1.0f, 0.96f },
      { FISH_BLACKTAIL, 214.0f,  58.0f,  1.0f, 1.02f },
      { FISH_BLACKTAIL, 236.0f, 102.0f, -1.0f, 0.94f },
      { FISH_BLACKTAIL, 260.0f,  76.0f, -1.0f, 0.98f },
      { FISH_BLACKTAIL, 282.0f,  60.0f, -1.0f, 1.00f },
      { FISH_BLACKTAIL, 104.0f, 142.0f,  1.0f, 0.95f },
      { FISH_BLACKTAIL, 182.0f, 126.0f, -1.0f, 0.97f },
      { FISH_BLACKTAIL, 248.0f, 130.0f, -1.0f, 0.93f },
    };
    for (const auto& ss : STREAM_STARTERS) {
      if (addFish(ss.kind, ss.x, ss.y, ss.heading)) {
        fish.back().size *= ss.scale;
      }
    }
    saveToSlot(3);

    // Populate Tank 4 (Oceanarium Giant Acrylic Viewing Window: Colossal 2/3-width Blue Whale strictly L->R, sinuous sharks, manta rays & blazing-fast Bluefin Tuna, NO edge sticking, FULL vertical roaming!)
    loadFromSlot(4);
    tankMode = 4;
    static const Starter OCEANARIUM_STARTERS[9] = {
      { FISH_WHALE,      138.0f, 114.0f,  1.0f, 1.00f }, // 巨型深海蓝鲸 (约 2/3 屏宽，仅从左向右巡航!)
      { FISH_SHARK,      274.0f,  52.0f, -1.0f, 0.96f }, // 远洋大白鲨 (快)
      { FISH_SHARK,      -96.0f, 178.0f,  1.0f, 0.90f }, // 远洋大白鲨 (快)
      { FISH_HAMMERHEAD,  66.0f, 184.0f,  1.0f, 0.94f }, // 双髻锤头鲨 (中快)
      { FISH_WHALESHARK, 408.0f,  68.0f, -1.0f, 0.94f }, // 星斑鲸鲨 (慢稳)
      { FISH_RAY,        242.0f, 162.0f, -1.0f, 1.12f }, // 魔鬼鱼 (滑翔)
      { FISH_RAY,        -56.0f,  58.0f,  1.0f, 0.98f }, // 魔鬼鱼 (滑翔)
      { FISH_TUNA,       -34.0f,  86.0f,  1.0f, 1.04f }, // 蓝鳍金枪鱼 (极速冲刺!)
      { FISH_TUNA,       362.0f, 146.0f, -1.0f, 0.96f }, // 蓝鳍金枪鱼 (极速逆向冲刺!)
    };
    static constexpr float OCEAN_Z[9] = { -8.0f, -34.0f, 24.0f, 10.0f, -22.0f, 30.0f, -18.0f, 16.0f, -28.0f };
    for (size_t oi = 0; oi < 9; oi++) {
      const auto& os = OCEANARIUM_STARTERS[oi];
      if (addFish(os.kind, os.x, os.y, os.heading)) {
        Fish& nf = fish.back();
        nf.size = SPECIES_TABLE[os.kind].size * os.scale;
        float zLayer = OCEAN_Z[oi];
        float offGoal = (os.kind == FISH_WHALE) ? 240.0f
                      : (isSharkKind(os.kind) ? 180.0f
                      : ((os.kind == FISH_TUNA) ? 130.0f : 160.0f));
        nf.z = zLayer;
        if (nf.hasManta) {
          nf.manta.z = zLayer;
          nf.manta.yaw = (os.heading > 0.0f) ? 0.0f : CyberCanvas::PI_F;
          nf.manta.goalX = (os.heading > 0.0f) ? (WIDTH + offGoal) : -offGoal;
        } else {
          nf.goal.x = (os.heading > 0.0f) ? (WIDTH + offGoal) : -offGoal;
          nf.goal.y = between(38.0f, 192.0f);
          nf.goal.z = zLayer;
        }
      }
    }
    saveToSlot(4);

    // Restore Tank 0 (Marine Tank) as active on boot
    loadFromSlot(0);
    tankMode = 0;
  }

  bool addFish(CyberAquariumApp::FishKind kind, float x, float y, float heading) {
    using namespace CyberAquariumApp;
    if ((int)fish.size() >= CAPACITY) return false;
    const SpeciesSpec& type = SPECIES_TABLE[kind];
    Fish f;
    f.id = nextFishId++;
    f.kind = kind;
    f.x = x;
    f.y = y;
    f.vx = heading * type.speed * 0.65f;
    f.vy = 0.0f;
    f.facing = heading;
    f.hunger = 0.65f;
    f.fleeX = heading;
    f.size = type.size * between(0.89f, 1.13f);
    f.phase = between(0.0f, CyberCanvas::TAU);
    f.rhythm = between(0.86f, 1.17f);
    f.goal = { clampf(x + 85.0f * heading, 30.0f, WIDTH - 30.0f), y, 0.0f, false, false, -1 };
    f.nextGoal = between(3.0f, 6.0f);
    f.beat = f.phase;

    if (type.swim.active) {
      f.z = 0.0f;
      f.vz = 0.0f;
      f.az = 0.0f;
      f.yaw = (heading < 0.0f) ? CyberCanvas::PI_F : 0.0f;
      f.speed = fabsf(f.vx);
      f.effort = 0.65f;
      f.goal.z = sinf(f.phase) * type.swim.depth * 0.8f;
    }
    if (kind == FISH_JELLY || kind == FISH_CRAB) {
      float depth = (kind == FISH_JELLY) ? 43.0f : 14.0f;
      f.z = sinf(f.phase) * depth * 0.6f;
      f.goal.z = -cosf(f.phase) * depth;
      f.vz = 0.0f;
      f.trailZ = 0.0f;
      f.yaw = 0.0f;
      f.pitch = 0.0f;
      f.roll = 0.0f;
    }
    if (kind == FISH_CRAB || kind == FISH_SHRIMP) {
      f.hasStride = true;
      f.stride = 0.0f;
    }
    if (kind == FISH_SHRIMP) {
      f.goal.y = FLOOR_Y - 8.0f;
      f.tailEscape = 0.0f;
    }
    if (kind == FISH_RAY) {
      f.hasManta = true;
      f.manta = Manta::create(f, heading);
      f.z = f.manta.z;
    }
    fish.push_back(f);
    return true;
  }

  void growPlants(float seconds) {
    using namespace CyberAquariumApp;
    for (size_t i = 0; i < plants.size(); i++) {
      Plant& pl = plants[i];
      float nextProg = pl.progress + seconds / (PLANT_SPECIES[pl.kind].cycleHours * 3600.0f);
      if (nextProg >= 1.0f) {
        bool used[PLANT_KIND_COUNT] = {};
        for (size_t j = 0; j < plants.size(); j++) {
          if (j != i) used[plants[j].kind] = true;
        }
        std::vector<PlantKind> pool;
        for (int k = 0; k < PLANT_KIND_COUNT; k++) {
          if (!used[k]) pool.push_back((PlantKind)k);
        }
        PlantKind nextKind = pool.empty()
          ? (PlantKind)((int)(rand01() * PLANT_KIND_COUNT) % PLANT_KIND_COUNT)
          : pool[(size_t)(rand01() * pool.size()) % pool.size()];
        uint32_t nextSeed = (uint32_t)(rand01() * 4294967295.0f) + 1u;
        plants[i] = Plants::create(nextKind, nextSeed, pl.x, pl.y, fmodf(nextProg, 1.0f));
      } else {
        Plants::grow(pl, seconds);
      }
    }
  }

  void pulse(float x, float y, float radius) {
    ripples.push_back({ x, y, 0.0f, radius });
    if (ripples.size() > 10) ripples.erase(ripples.begin());
  }

  void feed(float x = -1.0f, float y = 26.0f, int count = 6) {
    using namespace CyberAquariumApp;
    float dropX = (x < 0.0f) ? pickRandomSpotX(lastFeedX, 42.0f) : clampf(x, 24.0f, WIDTH - 24.0f);
    pulse(dropX, y, 24.0f);
    for (int i = 0; i < count; i++) {
      food.push_back({
        nextFoodId++,
        clampf(dropX + between(-18.0f, 18.0f), 12.0f, WIDTH - 12.0f),
        clampf(y + between(-5.0f, 6.0f), 6.0f, FLOOR_Y),
        between(6.5f, 12.5f),
        between(0.0f, CyberCanvas::TAU),
        0.0f
      });
    }
    if (food.size() > 36) {
      food.erase(food.begin(), food.begin() + (food.size() - 36));
    }
  }

  void spawnPearl(float x, float y, float z, bool detached = false) {
    pearls.push_back({
      x, y, z,
      detached ? 0.46f : 0.0f,
      detached ? 0.0f : between(0.32f, 0.72f),
      between(2.1f, 3.2f),
      between(0.65f, 1.35f),
      between(17.0f, 25.0f),
      between(-2.4f, 2.4f),
      between(0.0f, CyberCanvas::TAU)
    });
    if (pearls.size() > 52) {
      pearls.erase(pearls.begin(), pearls.begin() + (pearls.size() - 52));
    }
  }

  void burstPearls(int count = 20) {
    for (int i = 0; i < count; i++) {
      if (i % 3 == 0) {
        const auto& pad = scapeMossPads[i % scapeMossPads.size()];
        spawnPearl(
          pad.x + between(-pad.rx * 0.7f, pad.rx * 0.7f),
          pad.y - between(1.0f, pad.ry),
          pad.z + between(-4.0f, 4.0f),
          true
        );
      } else if (i % 3 == 1 && !scapeStems.empty()) {
        const auto& st = scapeStems[(i * 5) % scapeStems.size()];
        float t = between(0.45f, 0.92f);
        spawnPearl(st.x + st.bend * t * t, st.baseY - st.height * t, st.z, true);
      } else {
        const auto& cp = scapeCarpet[(i * 3) % scapeCarpet.size()];
        spawnPearl(cp.x + between(-4.0f, 4.0f), cp.baseY - cp.height * 0.85f, cp.z, true);
      }
    }
  }

  void scare(float x = 160.0f, float y = 120.0f) {
    using namespace CyberAquariumApp;
    pulse(x, y, 106.0f);
    if (tankMode == 1) {
      burstPearls(22);
    }
    Holo3D::Camera cam = buildCamera();
    for (auto& f : fish) {
      ProjPt sp = projectSpace(cam, f.x, f.y, f.hasManta ? f.manta.z : f.z);
      float dx = sp.x - x;
      float dy = sp.y - y;
      float len = hypotf(dx, dy);
      float strength = clampf(1.0f - len / 130.0f, 0.0f, 1.0f);
      if (strength <= 0.0f) continue;
      f.fright = fmaxf(f.fright, 0.45f + strength * 1.35f);
      f.fleeX = (len > 0.01f) ? (dx / len) : ((f.facing >= 0.0f) ? 1.0f : -1.0f);
      f.fleeY = (len > 0.01f) ? (dy / len) : 0.0f;
      if (f.kind == FISH_SHRIMP && strength > 0.25f) f.tailEscape = 0.42f;
    }
  }

  CyberAquariumApp::Fish* spawnIncomingFish(float avoidRodX = -1.0f, bool instantInside = false) {
    using namespace CyberAquariumApp;
    if ((int)fish.size() >= CAPACITY) return nullptr;
    std::vector<FishKind> pool;
    if (tankMode == 1) {
      pool = { FISH_TETRA, FISH_SHRIMP };
    } else if (tankMode == 2) {
      pool = { FISH_ALTUM };
    } else if (tankMode == 3) {
      pool = { FISH_BLACKTAIL };
    } else if (tankMode == 4) {
      // 海洋馆巨幕缸：纯远洋巨物与极速金枪鱼阵容，彻底移除其他缸出现过的小鱼
      bool hasWhale = false, hasWhaleShark = false;
      for (const auto& f : fish) {
        if (f.kind == FISH_WHALE) hasWhale = true;
        if (f.kind == FISH_WHALESHARK) hasWhaleShark = true;
      }
      pool = { FISH_SHARK, FISH_SHARK, FISH_HAMMERHEAD, FISH_RAY, FISH_TUNA, FISH_TUNA };
      if (!hasWhaleShark) pool.push_back(FISH_WHALESHARK);
      if (!hasWhale) pool.push_back(FISH_WHALE);
    } else {
      // Marine Tank (Tank 0): cap ray <= 1 AND cap crab <= 1, exclude freshwater Altum/Blacktail & Oceanarium pelagics
      bool hasRay = false, hasCrab = false;
      for (const auto& f : fish) {
        if (f.kind == FISH_RAY)  hasRay = true;
        if (f.kind == FISH_CRAB) hasCrab = true;
      }
      for (int k = 0; k < FISH_KIND_COUNT; k++) {
        if (k == FISH_ALTUM || k == FISH_BLACKTAIL || isPelagicCruiserKind((FishKind)k)) continue;
        if (hasRay  && k == FISH_RAY)  continue;
        if (hasCrab && k == FISH_CRAB) continue;
        pool.push_back((FishKind)k);
      }
    }
    FishKind kind = pool[(size_t)(rand01() * pool.size()) % pool.size()];
    // 优先从远离刚才提竿位置的一侧玻璃外缘游入（舞台视觉更平衡，75% 对侧 / 25% 随机侧）
    // 蓝鲸永远严格从左侧向右入镜！
    float edge = (kind == FISH_WHALE) ? -1.0f
               : ((avoidRodX >= 0.0f && rand01() < 0.76f)
                   ? ((avoidRodX > WIDTH * 0.5f) ? -1.0f : 1.0f)
                   : ((rand01() < 0.5f) ? -1.0f : 1.0f));
    float heading = -edge; // +1 从左侧向右游入，-1 从右侧向左游入
    float offMargin = (kind == FISH_WHALE) ? 168.0f
                    : (isSharkKind(kind) ? 116.0f
                    : ((kind == FISH_TUNA) ? 68.0f
                    : ((kind == FISH_RAY) ? 62.0f
                    : ((kind == FISH_ALTUM || kind == FISH_TANG || kind == FISH_BETTA) ? 40.0f : 32.0f))));
    float startX = instantInside
      ? ((edge < 0.0f) ? 28.0f : (WIDTH - 28.0f))
      : ((edge < 0.0f) ? -offMargin : (WIDTH + offMargin));
    float y = (kind == FISH_CRAB)
      ? FLOOR_Y
      : ((kind == FISH_SHRIMP)
          ? between(166.0f, FLOOR_Y - 10.0f)
          : clampf(SPECIES_TABLE[kind].y + between(-18.0f, 18.0f), 40.0f, 166.0f));
    if (!addFish(kind, startX, y, heading)) return nullptr;
    Fish& nf = fish.back();
    if (tankMode == 1 && kind == FISH_SHRIMP) nf.isCherryShrimp = true;

    float targetX = (heading > 0.0f) ? between(78.0f, 136.0f) : between(WIDTH - 136.0f, WIDTH - 78.0f);
    if (!instantInside) {
      nf.entryDelay = 0.14f;
      nf.entryDuration = (kind == FISH_RAY) ? 1.95f : ((kind == FISH_CRAB) ? 1.72f : 1.48f);
      nf.entryTimer = nf.entryDuration;
      nf.entryDir = heading;
      nf.entryStartX = startX;
      nf.entryTargetX = targetX;
      nf.entryBaseY = y;
      nf.entryRippled = false;
      nf.z = 5.0f; // 前景清晰侧面剪影层，不被后景石头水草遮挡
      nf.yaw = (heading > 0.0f) ? 0.0f : CyberCanvas::PI_F;
      nf.facing = heading;
      if (nf.hasManta) {
        nf.manta.yaw = (heading > 0.0f) ? 0.08f : (CyberCanvas::PI_F - 0.08f);
        nf.manta.z = 5.0f;
        nf.manta.pitch = -0.04f;
        nf.manta.roll = 0.09f * heading;
        nf.manta.goalX = (heading > 0.0f) ? (WIDTH - 46.0f) : 46.0f;
        nf.manta.goalY = y;
      }
    }
    nf.goal = {
      clampf(targetX + heading * between(56.0f, 110.0f), 28.0f, WIDTH - 28.0f),
      (kind == FISH_SHRIMP) ? (FLOOR_Y - 8.0f) : y,
      0.0f, false, false, -1
    };
    return &nf;
  }

  void castLine(float x = -1.0f, float targetY = -1.0f) {
    using namespace CyberAquariumApp;
    // 若上一次还在空钩收竿或上鱼尾声，先干净结算再抛新竿
    if (fishing.state == FISHING_LANDING) {
      cancelLine();
    }
    stirHardwareEntropy();
    static const char* BAIT_PALETTE[3] = { "#ffca77", "#ff9e76", "#70f7df" };

    // 检测是否刚由机身敲击触发（利用真实 IMU 敲击力度决定抛投跨度与下潜深度；按键/网页触发则全缸大范围真随机）
    bool hasTapForce = false;
    float tapForce01 = 0.5f;
#ifdef ARDUINO
    uint32_t nowMs = millis();
    if (HostRuntime::imu_last_tap_force_ms != 0 && (nowMs - HostRuntime::imu_last_tap_force_ms) < 650u) {
      hasTapForce = true;
      tapForce01 = clampf(HostRuntime::imu_last_tap_force, 0.05f, 1.0f);
    }
#endif

    float rodX = 160.0f;
    float landedX = 160.0f;
    float landedY = 135.0f;

    if (x >= 0.0f) {
      rodX = clampf(x, 24.0f, WIDTH - 24.0f);
      float span = 18.0f + tapForce01 * 36.0f;
      landedX = clampf(rodX + between(-span, span), 24.0f, WIDTH - 24.0f);
    } else {
      // 全鱼缸横向 [26..294] 与纵向水层 [70..176] 大跨度随机 + 力度响应，确保每次下竿位置明显变化！
      for (int tries = 0; tries < 10; tries++) {
        stirHardwareEntropy();
        rodX = between(26.0f, WIDTH - 26.0f);
        float dir = (rodX < 74.0f) ? 1.0f : ((rodX > WIDTH - 74.0f) ? -1.0f : ((rand01() < 0.5f) ? -1.0f : 1.0f));
        float span = hasTapForce ? (16.0f + tapForce01 * 56.0f) : between(14.0f, 62.0f);
        float off = dir * between(span * 0.45f, span);
        landedX = clampf(rodX + off, 24.0f, WIDTH - 24.0f);
        landedY = (targetY >= 0.0f)
          ? clampf(targetY + between(-8.0f, 8.0f), 68.0f, 178.0f)
          : (hasTapForce
              ? clampf(mixf(74.0f, 174.0f, tapForce01) + between(-18.0f, 18.0f), 68.0f, 178.0f)
              : between(70.0f, 176.0f));
        if (hypotf(landedX - lastCastX, landedY - lastCastY) >= 66.0f && fabsf(landedX - lastCastX) >= 44.0f) {
          break;
        }
      }
    }
    if (targetY >= 0.0f && x >= 0.0f) {
      landedY = clampf(targetY + between(-6.0f, 6.0f), 68.0f, 178.0f);
    }

    lastCastX = landedX;
    lastCastY = landedY;
    float castOff = landedX - rodX;

    fishing.state = FISHING_WAITING;
    fishing.baseRodX = rodX;
    fishing.rodX = rodX;
    fishing.castOffset = castOff;
    fishing.lureTargetX = landedX;
    fishing.x = mixf(rodX, landedX, 0.35f);
    fishing.lureX = fishing.x;
    fishing.y = 22.0f;
    fishing.lureY = 8.0f; // 从水面上方抛落入水，带丝滑入水涟漪与下沉曲线
    fishing.targetY = landedY;
    cursorX = rodX;
    cursorY = landedY;
    fishing.driftPhase = between(0.0f, CyberCanvas::TAU);
    fishing.driftAmp = between(4.0f, 8.5f);
    fishing.baitColor = BAIT_PALETTE[(int)(rand01() * 3.0f) % 3];
    fishing.biteFishId = 0;
    fishing.biteTimer = 0.0f;
    fishing.waitTime = 0.0f;
    fishing.minBiteWait = between(1.05f, 1.85f);
    fishing.animTime = 0.0f;
    fishing.breachedSurface = false; // 借用标记首次入水溅起涟漪
    fishing.splashTimer = 0.0f;
  }

  void steerLine(float x, float targetY = -1.0f) {
    using namespace CyberAquariumApp;
    if (fishing.state != FISHING_WAITING && fishing.state != FISHING_BITING) return;
    float rodX = clampf(x, 24.0f, WIDTH - 24.0f);
    fishing.rodX = rodX;
    fishing.lureTargetX = clampf(rodX + fishing.castOffset, 24.0f, WIDTH - 24.0f);
    if (targetY > 0.0f) {
      fishing.targetY = clampf(targetY, 68.0f, FLOOR_Y - 22.0f);
    }
  }

  bool reelLine() {
    using namespace CyberAquariumApp;
    if (fishing.state == FISHING_LANDING) return true;
    if (fishing.state == FISHING_RETRACTING || fishing.state == FISHING_IDLE) return false;

    // 若鱼钩已下沉到位且鱼嘴已凑近鱼饵（38px 内），点提竿顺势咬钩直接进入上鱼动画，手感零落空！
    if (fishing.state == FISHING_WAITING && fishing.waitTime >= 0.45f &&
        (fishing.lureY > 60.0f || fabsf(fishing.lureY - fishing.targetY) < 22.0f)) {
      Fish* nearFish = nullptr;
      float bestD = 38.0f;
      for (auto& f : fish) {
        if (f.entryTimer > 0.0f || f.bite.active || f.fright >= 0.45f || f.id == hand.caughtFishId) continue;
        Vec3 m = mouthPosition(f);
        float d = hypotf(m[0] - fishing.lureX, m[1] - fishing.lureY);
        if (d < bestD) { bestD = d; nearFish = &f; }
      }
      if (nearFish) {
        fishing.state = FISHING_BITING;
        fishing.biteFishId = nearFish->id;
      }
    }

    if (fishing.state == FISHING_BITING && fishing.biteFishId != 0) {
      Fish* caught = findFishById(fishing.biteFishId);
      if (caught) {
        // 启动丝滑提竿上鱼出水动画（绝不瞬间消失！）
        fishing.state = FISHING_LANDING;
        fishing.animTime = 0.0f;
        fishing.animDuration = 0.78f;
        fishing.startLureX = fishing.lureX;
        fishing.startLureY = fishing.lureY;
        fishing.breachedSurface = false;
        fishing.splashTimer = 0.0f;
        caught->bite.active = false;
        caught->attaching = false;
        caught->perch = 0.0f;
        pulse(fishing.lureX, fishing.lureY, 28.0f);
        // 刺鱼瞬间周围同伴受惊轻散，画面更具真实生命感
        for (auto& peer : fish) {
          if (peer.id == caught->id || peer.entryTimer > 0.0f) continue;
          float dx = peer.x - fishing.lureX, dy = peer.y - fishing.lureY;
          float d = hypotf(dx, dy);
          if (d < 64.0f) {
            peer.fright = fmaxf(peer.fright, 0.52f * (1.0f - d / 64.0f) + 0.22f);
            peer.fleeX = (d > 0.5f) ? (dx / d) : ((peer.facing >= 0.0f) ? 1.0f : -1.0f);
            peer.fleeY = (d > 0.5f) ? (dy / d) : 0.15f;
          }
        }
        for (int bi = 0; bi < 3; bi++) {
          bubbles.push_back({
            fishing.lureX + between(-4.0f, 4.0f),
            fishing.lureY + between(-3.0f, 3.0f),
            4.0f, 0.0f, between(1.0f, 1.5f), between(1.3f, 1.9f), between(24.0f, 34.0f), between(-5.0f, 5.0f)
          });
        }
        return true;
      }
    }

    // 空钩平滑收线回顶（0.34s 轻快收回，不瞬移闪烁）
    fishing.state = FISHING_RETRACTING;
    fishing.biteFishId = 0;
    fishing.animTime = 0.0f;
    fishing.animDuration = 0.34f;
    fishing.startLureX = fishing.lureX;
    fishing.startLureY = fishing.lureY;
    fishing.breachedSurface = (fishing.lureY <= 22.0f);
    return false;
  }

  void cancelLine() {
    using namespace CyberAquariumApp;
    // 若切缸时恰逢某条鱼正在提竿飞出途中，立即干净结算并补齐新鱼，防止半空残留
    if (fishing.state == FISHING_LANDING && fishing.biteFishId != 0) {
      Fish* caught = findFishById(fishing.biteFishId);
      if (caught) {
        const char* spName = SPECIES_TABLE[caught->kind].name;
        uint32_t cid = caught->id;
        float rx = fishing.rodX;
        fish.erase(std::remove_if(fish.begin(), fish.end(),
                                  [cid](const Fish& f) { return f.id == cid; }),
                   fish.end());
        fishing.caughtCount++;
        fishing.lastCaught = spName;
        spawnIncomingFish(rx, true);
      }
    }
    fishing.state = FISHING_IDLE;
    fishing.biteFishId = 0;
    fishing.biteTimer = 0.0f;
    fishing.animTime = 0.0f;
  }

  void moveHand(float x, float y) {
    using namespace CyberAquariumApp;
    float nx = clampf(x, 16.0f, WIDTH - 16.0f);
    float ny = clampf(y, 26.0f, FLOOR_Y - 6.0f);
    float dist = hypotf(nx - hand.x, ny - hand.y);
    hand.active = true;
    hand.x = nx;
    hand.y = ny;
    if (dist > 7.0f && hand.rippleCooldown <= 0.0f) {
      pulse(nx, ny, 24.0f);
      hand.rippleCooldown = 0.22f;
    }
    if (hand.caughtFishId == 0 && dist > 3.0f) {
      Holo3D::Camera cam = buildCamera();
      for (auto& f : fish) {
        ProjPt sp = projectSpace(cam, f.x, f.y, f.hasManta ? f.manta.z : f.z);
        float gap = hypotf(sp.x - nx, sp.y - ny);
        if (gap < 48.0f) {
          f.fright = fmaxf(f.fright, 0.35f + (1.0f - gap / 48.0f) * 0.45f);
          f.fleeX = (gap > 0.1f) ? ((sp.x - nx) / gap) : ((f.facing >= 0.0f) ? 1.0f : -1.0f);
          f.fleeY = (gap > 0.1f) ? ((sp.y - ny) / gap) : 0.0f;
        }
      }
    }
  }

  bool grabHand() {
    using namespace CyberAquariumApp;
    hand.active = true;
    hand.grabbing = true;
    if (findFishById(hand.caughtFishId)) return true;
    hand.caughtFishId = 0;
    Fish* nearest = nullptr;
    float bestGap = 32.0f;
    Holo3D::Camera cam = buildCamera();
    for (auto& f : fish) {
      if (f.id == fishing.biteFishId) continue;
      ProjPt sp = projectSpace(cam, f.x, f.y, f.hasManta ? f.manta.z : f.z);
      float gap = hypotf(sp.x - hand.x, sp.y - hand.y);
      if (gap < bestGap) {
        bestGap = gap;
        nearest = &f;
      }
    }
    if (nearest) {
      hand.caughtFishId = nearest->id;
      pulse(hand.x, hand.y, 28.0f);
      return true;
    }
    pulse(hand.x, hand.y, 20.0f);
    return false;
  }

  bool releaseHand() {
    CyberAquariumApp::Fish* f = findFishById(hand.caughtFishId);
    bool had = (f != nullptr);
    if (f) {
      f->fright = 0.85f;
      f->fleeX = (rand01() < 0.5f) ? -1.0f : 1.0f;
      f->fleeY = -0.25f;
    }
    hand.caughtFishId = 0;
    hand.grabbing = false;
    return had;
  }

  void hideHand() {
    releaseHand();
    hand.active = false;
  }

  // ===== Controls Wiring =====
  // 双击 (2 敲)：直接甩竿进入钓鱼模式；等待/咬钩中再双击直接提竿上鱼或平滑收竿
  void onPrimary() {
    using namespace CyberAquariumApp;
    hideHand();
    if (fishing.state == FISHING_LANDING) {
      return; // 正在丝滑提竿飞出水面途中，保持动画完整不打断
    }
    if (toolMode != TOOL_ROD || fishing.state == FISHING_IDLE || fishing.state == FISHING_RETRACTING) {
      toolMode = TOOL_ROD;
      castLine(-1.0f, -1.0f);
      pendingCue = "cast";
      fishToastText = nullptr;
      modeToastTimer = 0.0f;
    } else {
      if (reelLine()) {
        pendingCue = "catch";
      } else {
        pendingCue = "reel";
      }
      toolMode = TOOL_FEED;
      fishToastText = nullptr;
      modeToastTimer = 0.0f;
    }
  }

  // 三击 (3 敲)：轻敲惊鱼/水草吐泡彩蛋
  void onSecondary() {
    using namespace CyberAquariumApp;
    scare(160.0f, 120.0f);
    for (auto& f : fish) {
      if (f.kind == FISH_PUFFER) f.fright = fmaxf(f.fright, 1.35f);
      if (f.kind == FISH_SHRIMP) f.tailEscape = fmaxf(f.tailEscape, 0.42f);
    }
  }

  // 单击 (1 敲)：正常状态下直接投喂鱼粮；等待/咬钩状态下直接丝滑提竿上鱼或收竿
  void onKnock() {
    using namespace CyberAquariumApp;
    if (fishing.state == FISHING_WAITING || fishing.state == FISHING_BITING) {
      if (reelLine()) {
        pendingCue = "catch";
      } else {
        pendingCue = "reel";
      }
      toolMode = TOOL_FEED;
      fishToastText = nullptr;
      modeToastTimer = 0.0f;
      return;
    }
    toolMode = TOOL_FEED;
    feed(-1.0f, 26.0f, 6);
    pendingCue = "feed";
  }

  struct SavedStateV1 { uint32_t magic; int tankMode; CyberAquariumApp::ToolMode toolMode; int eaten, caughtCount; };
  struct SavedFishRecLegacy {
    uint8_t kind;
    uint8_t flags;
    uint16_t x10;
    uint16_t y10;
    uint8_t sizePct;
    uint8_t hungerPct;
  };
  struct SavedFishRec {
    uint8_t kind;
    uint8_t flags;      // bit0: facing<0, bit1: isCherryShrimp
    int16_t x10;        // x * 10 (signed for off-screen Oceanarium coordinates)
    uint16_t y10;       // y * 10
    uint8_t sizePct;    // size / baseSize * 100
    uint8_t hungerPct;  // hunger * 100
  };
  struct SavedStateV3Legacy4 {
    uint32_t magic;
    int32_t tankMode;
    int32_t toolMode;
    int32_t eaten;
    int32_t caughtCount;
    uint8_t fishCount[4];
    uint8_t marinePlantCount;
    SavedFishRecLegacy tanks[4][CyberAquariumApp::CAPACITY];
    uint8_t marinePlantKinds[8];
    uint8_t marinePlantProg[8];
  };
  struct SavedStateV4 {
    uint32_t magic;
    int32_t tankMode;
    int32_t toolMode;
    int32_t eaten;
    int32_t caughtCount;
    uint8_t fishCount[TANK_COUNT];
    uint8_t marinePlantCount;
    SavedFishRec tanks[TANK_COUNT][CyberAquariumApp::CAPACITY];
    uint8_t marinePlantKinds[8];
    uint8_t marinePlantProg[8];
  };

  void populateMarinePlants(const uint8_t counts[CyberAquariumApp::PLANT_KIND_COUNT]) {
    using namespace CyberAquariumApp;
    int total = 0;
    for (int k = 0; k < PLANT_KIND_COUNT; k++) total += counts[k];
    if (total > MAX_MARINE_PLANTS) total = MAX_MARINE_PLANTS;
    int prevMode = tankMode;
    if (tankMode != 0) {
      saveToSlot(tankMode);
      loadFromSlot(0);
      tankMode = 0;
    }
    plants.clear();
    int placed = 0;
    for (int k = 0; k < PLANT_KIND_COUNT && placed < total; k++) {
      for (int c = 0; c < counts[k] && placed < total; c++) {
        int slotIdx = (total <= 1) ? 3 : ((placed * 7) / (total - 1));
        if (slotIdx < 0) slotIdx = 0;
        if (slotIdx > 7) slotIdx = 7;
        float px = (float)PLANT_SLOTS[slotIdx] + between(-3.0f, 3.0f);
        uint32_t seed = (uint32_t)(rand01() * 4294967295.0f) + 17u + (uint32_t)placed * 131u;
        plants.push_back(Plants::create((PlantKind)k, seed, px, between(222.0f, 228.0f), between(0.46f, 0.58f)));
        placed++;
      }
    }
    if (prevMode != 0) {
      saveToSlot(0);
      loadFromSlot(prevMode);
      tankMode = prevMode;
    }
  }

  void populateTankFish(int targetTank, const uint8_t counts[CyberAquariumApp::FISH_KIND_COUNT]) {
    using namespace CyberAquariumApp;
    if (targetTank < 0 || targetTank >= TANK_COUNT) return;
    int prevMode = tankMode;
    if (tankMode != targetTank) {
      saveToSlot(tankMode);
      loadFromSlot(targetTank);
      tankMode = targetTank;
    }
    fish.clear();
    int total = 0;
    for (int k = 0; k < FISH_KIND_COUNT; k++) total += counts[k];
    if (total > CAPACITY) total = CAPACITY;
    int placed = 0;
    for (int k = 0; k < FISH_KIND_COUNT && placed < total; k++) {
      for (int c = 0; c < counts[k] && placed < total; c++) {
        const SpeciesSpec& sp = SPECIES_TABLE[k];
        float frac = (total <= 1) ? 0.5f : ((float)placed / (float)(total - 1));
        float fx = clampf(34.0f + frac * 252.0f + between(-14.0f, 14.0f), 22.0f, WIDTH - 22.0f);
        float fy = sp.y;
        if (k == FISH_CRAB) fy = FLOOR_Y;
        else if (k == FISH_SHRIMP) fy = FLOOR_Y - between(6.0f, 14.0f);
        else fy = clampf(sp.y + between(-sp.range * 0.45f, sp.range * 0.45f), 32.0f, FLOOR_Y - 18.0f);
        float heading = (placed % 2 == 0) ? 1.0f : -1.0f;
        if (addFish((FishKind)k, fx, fy, heading)) {
          if (targetTank == 1 && k == FISH_SHRIMP) fish.back().isCherryShrimp = true;
        }
        placed++;
      }
    }
    if (prevMode != targetTank) {
      saveToSlot(targetTank);
      loadFromSlot(prevMode);
      tankMode = prevMode;
    }
  }

  void resetTankToDefault(int targetTank) {
    using namespace CyberAquariumApp;
    if (targetTank < 0 || targetTank >= TANK_COUNT) {
      int savedMode = tankMode;
      reset();
      if (savedMode >= 0 && savedMode < TANK_COUNT && savedMode != tankMode) {
        switchTank(savedMode, 1);
      }
      return;
    }
    if (targetTank == 0) {
      static constexpr uint8_t DEF_FISH_0[FISH_KIND_COUNT] = { 3, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
      static constexpr uint8_t DEF_PLANTS_0[PLANT_KIND_COUNT] = { 1, 1, 1, 0, 1, 0 };
      populateTankFish(0, DEF_FISH_0);
      populateMarinePlants(DEF_PLANTS_0);
    } else if (targetTank == 1) {
      static constexpr uint8_t DEF_FISH_1[FISH_KIND_COUNT] = { 10, 0, 0, 0, 0, 0, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0 };
      populateTankFish(1, DEF_FISH_1);
    } else if (targetTank == 2) {
      static constexpr uint8_t DEF_FISH_2[FISH_KIND_COUNT] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 10, 0, 0, 0, 0, 0, 0 };
      populateTankFish(2, DEF_FISH_2);
    } else if (targetTank == 3) {
      static constexpr uint8_t DEF_FISH_3[FISH_KIND_COUNT] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 18, 0, 0, 0, 0, 0 };
      populateTankFish(3, DEF_FISH_3);
    } else if (targetTank == 4) {
      static constexpr uint8_t DEF_FISH_4[FISH_KIND_COUNT] = { 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 1, 1, 1, 2 };
      populateTankFish(4, DEF_FISH_4);
    }
  }

  size_t getConfigJson(char* buf, size_t maxLen) const {
    using namespace CyberAquariumApp;
    if (!buf || maxLen < 64) return 0;
    size_t pos = 0;
    auto app = [&](const char* fmt, ...) {
      if (pos >= maxLen) return;
      va_list ap;
      va_start(ap, fmt);
      int w = vsnprintf(buf + pos, maxLen - pos, fmt, ap);
      va_end(ap);
      if (w > 0) pos += ((size_t)w < maxLen - pos) ? (size_t)w : (maxLen - pos - 1);
    };
    app("{\"ok\":true,\"tankMode\":%d,\"tankCount\":%d,\"maxTotalFish\":%d,\"maxTotalPlants\":%d,",
        tankMode, TANK_COUNT, CAPACITY, MAX_MARINE_PLANTS);
    app("\"tankNames\":[\"深海珊瑚缸\",\"水下森林草缸\",\"南美埃及神仙缸\",\"青龙石溪流缸\",\"海洋馆巨幕缸\"],\"fishSpecies\":[");
    for (int k = 0; k < FISH_KIND_COUNT; k++) {
      if (k > 0) app(",");
      app("{\"id\":\"%s\",\"name\":\"%s\",\"max\":%u}",
          SPECIES_TABLE[k].id, SPECIES_TABLE[k].name, (unsigned)SPECIES_MAX_COUNT[k]);
    }
    app("],\"plantSpecies\":[");
    for (int p = 0; p < PLANT_KIND_COUNT; p++) {
      if (p > 0) app(",");
      app("{\"id\":\"%s\",\"name\":\"%s\",\"max\":%u}",
          PLANT_SPECIES[p].id, PLANT_SPECIES[p].name, (unsigned)PLANT_MAX_COUNT[p]);
    }
    app("],\"tanks\":[");
    for (int t = 0; t < TANK_COUNT; t++) {
      if (t > 0) app(",");
      uint8_t fc[FISH_KIND_COUNT] = {0};
      const std::vector<Fish>& src = (t == tankMode) ? fish : tankSlots[t].fish;
      for (const auto& f : src) {
        if ((int)f.kind >= 0 && (int)f.kind < FISH_KIND_COUNT) fc[f.kind]++;
      }
      app("{\"mode\":%d,\"fish\":[", t);
      for (int k = 0; k < FISH_KIND_COUNT; k++) {
        if (k > 0) app(",");
        app("%u", (unsigned)fc[k]);
      }
      app("]}");
    }
    uint8_t pc[PLANT_KIND_COUNT] = {0};
    const std::vector<Plant>& pSrc = (tankMode == 0) ? plants : tankSlots[0].plants;
    for (const auto& pl : pSrc) {
      if ((int)pl.kind >= 0 && (int)pl.kind < PLANT_KIND_COUNT) pc[pl.kind]++;
    }
    app("],\"marinePlants\":[");
    for (int p = 0; p < PLANT_KIND_COUNT; p++) {
      if (p > 0) app(",");
      app("%u", (unsigned)pc[p]);
    }
    app("]}");
    return pos;
  }

  bool applyConfig(const char* action, const char* payload, char* errBuf, size_t errMax) {
    using namespace CyberAquariumApp;
    auto setErr = [&](const char* msg) {
      if (errBuf && errMax > 0) snprintf(errBuf, errMax, "%s", msg);
    };
    auto getParam = [&](const char* key, char* out, size_t outMax) -> bool {
      if (!payload || !key || !out || outMax == 0) return false;
      size_t klen = strlen(key);
      const char* p = payload;
      while (*p) {
        const char* amp = strchr(p, '&');
        size_t segLen = amp ? (size_t)(amp - p) : strlen(p);
        if (segLen > klen && strncmp(p, key, klen) == 0 && p[klen] == '=') {
          size_t vlen = segLen - klen - 1;
          if (vlen >= outMax) vlen = outMax - 1;
          memcpy(out, p + klen + 1, vlen);
          out[vlen] = '\0';
          return true;
        }
        if (!amp) break;
        p = amp + 1;
      }
      return false;
    };

    char tankStr[16] = {0};
    int targetTank = tankMode;
    bool resetAll = false;
    if (getParam("tank", tankStr, sizeof(tankStr))) {
      if (strcmp(tankStr, "all") == 0) resetAll = true;
      else targetTank = atoi(tankStr);
    }
    if (!resetAll && (targetTank < 0 || targetTank >= TANK_COUNT)) {
      setErr("无效的鱼缸编号 (0~4)");
      return false;
    }

    if (action && strcmp(action, "reset") == 0) {
      resetTankToDefault(resetAll ? -1 : targetTank);
      return true;
    }

    char fishStr[192] = {0};
    char plantStr[128] = {0};
    bool hasFish = getParam("fish", fishStr, sizeof(fishStr));
    bool hasPlants = getParam("plants", plantStr, sizeof(plantStr));
    if (!hasFish && !hasPlants) {
      setErr("请提供 fish 或 plants 参数");
      return false;
    }

    uint8_t newFish[FISH_KIND_COUNT] = {0};
    if (hasFish) {
      int totalFish = 0;
      bool kvMode = (strchr(fishStr, ':') != nullptr);
      int idx = 0;
      char* cur = fishStr;
      while (cur && *cur) {
        char* comma = strchr(cur, ',');
        if (comma) *comma = '\0';
        int spIdx = -1;
        int cnt = 0;
        if (kvMode) {
          char* colon = strchr(cur, ':');
          if (colon) {
            *colon = '\0';
            cnt = atoi(colon + 1);
            for (int k = 0; k < FISH_KIND_COUNT; k++) {
              if (strcmp(cur, SPECIES_TABLE[k].id) == 0) { spIdx = k; break; }
            }
          }
        } else {
          spIdx = idx++;
          cnt = atoi(cur);
        }
        if (spIdx >= 0 && spIdx < FISH_KIND_COUNT) {
          if (cnt < 0) cnt = 0;
          if (cnt > (int)SPECIES_MAX_COUNT[spIdx]) {
            char msg[128];
            snprintf(msg, sizeof(msg), "%s 超过单种上限 (%u 条)", SPECIES_TABLE[spIdx].name, (unsigned)SPECIES_MAX_COUNT[spIdx]);
            setErr(msg);
            return false;
          }
          newFish[spIdx] = (uint8_t)cnt;
        }
        cur = comma ? (comma + 1) : nullptr;
      }
      for (int k = 0; k < FISH_KIND_COUNT; k++) totalFish += newFish[k];
      if (totalFish > CAPACITY) {
        char msg[96];
        snprintf(msg, sizeof(msg), "全缸总鱼数超过上限 (%d/%d)", totalFish, CAPACITY);
        setErr(msg);
        return false;
      }
    }

    uint8_t newPlants[PLANT_KIND_COUNT] = {0};
    if (hasPlants) {
      int totalPlants = 0;
      bool kvMode = (strchr(plantStr, ':') != nullptr);
      int idx = 0;
      char* cur = plantStr;
      while (cur && *cur) {
        char* comma = strchr(cur, ',');
        if (comma) *comma = '\0';
        int plIdx = -1;
        int cnt = 0;
        if (kvMode) {
          char* colon = strchr(cur, ':');
          if (colon) {
            *colon = '\0';
            cnt = atoi(colon + 1);
            for (int p = 0; p < PLANT_KIND_COUNT; p++) {
              if (strcmp(cur, PLANT_SPECIES[p].id) == 0) { plIdx = p; break; }
            }
          }
        } else {
          plIdx = idx++;
          cnt = atoi(cur);
        }
        if (plIdx >= 0 && plIdx < PLANT_KIND_COUNT) {
          if (cnt < 0) cnt = 0;
          if (cnt > (int)PLANT_MAX_COUNT[plIdx]) {
            char msg[128];
            snprintf(msg, sizeof(msg), "%s 超过单种上限 (%u 株)", PLANT_SPECIES[plIdx].name, (unsigned)PLANT_MAX_COUNT[plIdx]);
            setErr(msg);
            return false;
          }
          newPlants[plIdx] = (uint8_t)cnt;
        }
        cur = comma ? (comma + 1) : nullptr;
      }
      for (int p = 0; p < PLANT_KIND_COUNT; p++) totalPlants += newPlants[p];
      if (totalPlants > MAX_MARINE_PLANTS) {
        char msg[96];
        snprintf(msg, sizeof(msg), "深海缸总水草数超过上限 (%d/%d)", totalPlants, MAX_MARINE_PLANTS);
        setErr(msg);
        return false;
      }
    }

    if (targetTank != tankMode) {
      switchTank(targetTank, 1);
    }
    if (hasFish) {
      populateTankFish(targetTank, newFish);
    }
    if (hasPlants) {
      populateMarinePlants(newPlants);
    }
    return true;
  }

  size_t saveState(uint8_t* buf, size_t maxLen) const {
    using namespace CyberAquariumApp;
    if (maxLen >= sizeof(SavedStateV4)) {
      SavedStateV4 s{};
      s.magic = 0x4151550bu;
      s.tankMode = tankMode;
      s.toolMode = (int32_t)toolMode;
      s.eaten = eaten;
      s.caughtCount = fishing.caughtCount;
      for (int t = 0; t < TANK_COUNT; t++) {
        const std::vector<Fish>& src = (t == tankMode) ? fish : tankSlots[t].fish;
        int n = std::min((int)src.size(), (int)CAPACITY);
        s.fishCount[t] = (uint8_t)n;
        for (int i = 0; i < n; i++) {
          const Fish& f = src[i];
          SavedFishRec& r = s.tanks[t][i];
          r.kind = (uint8_t)f.kind;
          r.flags = (f.facing < 0.0f ? 1u : 0u) | (f.isCherryShrimp ? 2u : 0u);
          r.x10 = (int16_t)clampf(f.x * 10.0f, -2600.0f, 5800.0f);
          r.y10 = (uint16_t)clampf(f.y * 10.0f, 0.0f, 2400.0f);
          float baseSz = fmaxf(0.1f, SPECIES_TABLE[f.kind].size);
          r.sizePct = (uint8_t)clampf((f.size / baseSz) * 100.0f, 40.0f, 220.0f);
          r.hungerPct = (uint8_t)clampf(f.hunger * 100.0f, 0.0f, 100.0f);
        }
      }
      const std::vector<Plant>& pSrc = (tankMode == 0) ? plants : tankSlots[0].plants;
      int pn = std::min((int)pSrc.size(), 8);
      s.marinePlantCount = (uint8_t)pn;
      for (int i = 0; i < pn; i++) {
        s.marinePlantKinds[i] = (uint8_t)pSrc[i].kind;
        s.marinePlantProg[i] = (uint8_t)clampf(pSrc[i].progress * 100.0f, 5.0f, 100.0f);
      }
      memcpy(buf, &s, sizeof(s));
      return sizeof(s);
    }
    if (maxLen < sizeof(SavedStateV1)) return 0;
    SavedStateV1 s{ 0x41515501u, tankMode, toolMode, eaten, fishing.caughtCount };
    memcpy(buf, &s, sizeof(s));
    return sizeof(s);
  }
  void loadState(const uint8_t* buf, size_t len) {
    using namespace CyberAquariumApp;
    if (len < sizeof(uint32_t)) return;
    uint32_t magic = 0;
    memcpy(&magic, buf, sizeof(magic));
    if ((magic == 0x4151550bu || magic == 0x4151550au || magic == 0x41515509u || magic == 0x41515508u) && len >= sizeof(SavedStateV4)) {
      SavedStateV4 s{};
      memcpy(&s, buf, sizeof(s));
      const bool migrateTank4 = (magic != 0x4151550bu);
      int targetTank = (s.tankMode >= 0 && s.tankMode < TANK_COUNT) ? s.tankMode : 0;
      int limitTank = migrateTank4 ? 4 : TANK_COUNT;
      for (int t = 0; t < limitTank; t++) {
        if (t != tankMode) {
          saveToSlot(tankMode);
          loadFromSlot(t);
          tankMode = t;
        }
        int n = std::min((int)s.fishCount[t], (int)CAPACITY);
        fish.clear();
        for (int i = 0; i < n; i++) {
          const SavedFishRec& r = s.tanks[t][i];
          if (r.kind >= FISH_KIND_COUNT) continue;
          float minX = (t == 4) ? -235.0f : 12.0f;
          float maxX = (t == 4) ? (WIDTH + 235.0f) : (WIDTH - 12.0f);
          float fx = clampf((float)r.x10 * 0.1f, minX, maxX);
          float fy = clampf((float)r.y10 * 0.1f, 24.0f, FLOOR_Y);
          float heading = (r.kind == FISH_WHALE && t == 4) ? 1.0f : ((r.flags & 1u) ? -1.0f : 1.0f);
          if (addFish((FishKind)r.kind, fx, fy, heading)) {
            Fish& nf = fish.back();
            nf.size = SPECIES_TABLE[nf.kind].size * (clampf((float)r.sizePct, 40.0f, 220.0f) * 0.01f);
            nf.hunger = clampf((float)r.hungerPct * 0.01f, 0.0f, 1.0f);
            nf.isCherryShrimp = ((r.flags & 2u) != 0);
            if (t == 4) {
              float zLayer = -46.0f + (float)((i * 29u) % 92u);
              float offGoal = (nf.kind == FISH_WHALE) ? 226.0f : (isSharkKind(nf.kind) ? 168.0f : 128.0f);
              nf.z = zLayer;
              if (nf.hasManta) {
                nf.manta.z = zLayer;
                nf.manta.goalX = (heading > 0.0f) ? (WIDTH + offGoal) : -offGoal;
              } else {
                nf.goal.x = (heading > 0.0f) ? (WIDTH + offGoal) : -offGoal;
              }
            }
          }
        }
        if (t == 0) {
          int pn = std::min((int)s.marinePlantCount, 8);
          plants.clear();
          for (int i = 0; i < pn; i++) {
            uint8_t pk = s.marinePlantKinds[i];
            if (pk >= PLANT_KIND_COUNT) continue;
            int slotIdx = (pn <= 1) ? 3 : ((i * 7) / (pn - 1));
            float px = (float)PLANT_SLOTS[slotIdx] + between(-2.0f, 2.0f);
            float prog = clampf((float)s.marinePlantProg[i] * 0.01f, 0.08f, 1.0f);
            uint32_t seed = (uint32_t)(rand01() * 4294967295.0f) + 17u + (uint32_t)i * 131u;
            plants.push_back(Plants::create((PlantKind)pk, seed, px, between(222.0f, 228.0f), prog));
          }
        }
      }
      if (targetTank != tankMode) {
        saveToSlot(tankMode);
        loadFromSlot(targetTank);
        tankMode = targetTank;
      }
      if (s.toolMode >= TOOL_FEED && s.toolMode <= TOOL_HAND) {
        toolMode = (ToolMode)s.toolMode;
      }
      eaten = max(0, (int)s.eaten);
      fishing.caughtCount = max(0, (int)s.caughtCount);
      return;
    }
    // 无损迁移旧版 4 缸存档 (0x41515507u)，保留前 4 缸自定义鱼群并自动保留第 5 缸海洋馆默认大鱼阵容！
    if (magic == 0x41515507u && len >= sizeof(SavedStateV3Legacy4)) {
      SavedStateV3Legacy4 s{};
      memcpy(&s, buf, sizeof(s));
      int targetTank = (s.tankMode >= 0 && s.tankMode < 4) ? s.tankMode : 0;
      for (int t = 0; t < 4; t++) {
        if (t != tankMode) {
          saveToSlot(tankMode);
          loadFromSlot(t);
          tankMode = t;
        }
        int n = std::min((int)s.fishCount[t], (int)CAPACITY);
        fish.clear();
        for (int i = 0; i < n; i++) {
          const SavedFishRecLegacy& r = s.tanks[t][i];
          if (r.kind >= FISH_KIND_COUNT) continue;
          float fx = clampf((float)r.x10 * 0.1f, 12.0f, WIDTH - 12.0f);
          float fy = clampf((float)r.y10 * 0.1f, 24.0f, FLOOR_Y);
          float heading = (r.flags & 1u) ? -1.0f : 1.0f;
          if (addFish((FishKind)r.kind, fx, fy, heading)) {
            Fish& nf = fish.back();
            nf.size = SPECIES_TABLE[nf.kind].size * (clampf((float)r.sizePct, 40.0f, 220.0f) * 0.01f);
            nf.hunger = clampf((float)r.hungerPct * 0.01f, 0.0f, 1.0f);
            nf.isCherryShrimp = ((r.flags & 2u) != 0);
          }
        }
        if (t == 0) {
          int pn = std::min((int)s.marinePlantCount, 8);
          plants.clear();
          for (int i = 0; i < pn; i++) {
            uint8_t pk = s.marinePlantKinds[i];
            if (pk >= PLANT_KIND_COUNT) continue;
            int slotIdx = (pn <= 1) ? 3 : ((i * 7) / (pn - 1));
            float px = (float)PLANT_SLOTS[slotIdx] + between(-2.0f, 2.0f);
            float prog = clampf((float)s.marinePlantProg[i] * 0.01f, 0.08f, 1.0f);
            uint32_t seed = (uint32_t)(rand01() * 4294967295.0f) + 17u + (uint32_t)i * 131u;
            plants.push_back(Plants::create((PlantKind)pk, seed, px, between(222.0f, 228.0f), prog));
          }
        }
      }
      if (targetTank != tankMode) {
        saveToSlot(tankMode);
        loadFromSlot(targetTank);
        tankMode = targetTank;
      }
      if (s.toolMode >= TOOL_FEED && s.toolMode <= TOOL_HAND) {
        toolMode = (ToolMode)s.toolMode;
      }
      eaten = max(0, (int)s.eaten);
      fishing.caughtCount = max(0, (int)s.caughtCount);
      return;
    }
    if (magic == 0x41515501u && len >= sizeof(SavedStateV1)) {
      SavedStateV1 s{};
      memcpy(&s, buf, sizeof(s));
      if (s.tankMode >= 0 && s.tankMode < TANK_COUNT && s.tankMode != tankMode) {
        switchTank(s.tankMode, 1);
      }
      if (s.toolMode >= TOOL_FEED && s.toolMode <= TOOL_HAND) {
        toolMode = s.toolMode;
      }
      eaten = max(0, s.eaten);
      fishing.caughtCount = max(0, s.caughtCount);
    }
  }

  void onCommand(const char* cmd, const char* arg) {
    if (!cmd) return;
    if (strcmp(cmd, "tilt_left") == 0) {
      if (toolMode == CyberAquariumApp::TOOL_ROD || fishing.state != CyberAquariumApp::FISHING_IDLE) return;
      switchTank((tankMode + TANK_COUNT - 1) % TANK_COUNT, -1);
      pendingCue = "aqua_tank";
    } else if (strcmp(cmd, "tilt_right") == 0) {
      if (toolMode == CyberAquariumApp::TOOL_ROD || fishing.state != CyberAquariumApp::FISHING_IDLE) return;
      switchTank((tankMode + 1) % TANK_COUNT, 1);
      pendingCue = "aqua_tank";
    } else if (strcmp(cmd, "switch_tank") == 0 || strcmp(cmd, "tank") == 0) {
      if (arg && *arg >= '0' && *arg <= '9') {
        int ti = atoi(arg);
        if (ti >= 0 && ti < TANK_COUNT) switchTank(ti, (ti >= tankMode) ? 1 : -1);
      } else {
        switchTank((tankMode + 1) % TANK_COUNT, 1);
      }
    } else if (strcmp(cmd, "feed") == 0) {
      float fx = (arg && *arg) ? atof(arg) : -1.0f;
      feed(fx, 26.0f, 6);
      pendingCue = "feed";
    }
    else if (strcmp(cmd, "scare") == 0) { onSecondary(); pendingCue = "knock"; }
    else if (strcmp(cmd, "cast") == 0) {
      toolMode = CyberAquariumApp::TOOL_ROD;
      float cx = (arg && *arg) ? atof(arg) : -1.0f;
      castLine(cx, -1.0f);
      pendingCue = "cast";
    }
    else if (strcmp(cmd, "reel") == 0) { if (reelLine()) pendingCue = "catch"; else pendingCue = "reel"; toolMode = CyberAquariumApp::TOOL_FEED; }
    else if (strcmp(cmd, "grab") == 0) { toolMode = CyberAquariumApp::TOOL_HAND; if (grabHand()) pendingCue = "catch"; }
    else if (strcmp(cmd, "release") == 0) { releaseHand(); }
    else if (strcmp(cmd, "tool") == 0) { onSecondary(); }
  }

  // ===== Biological AI & Fixed-60Hz 3D Swimming Simulation =====
  // 评估候选目标点与同品种其他鱼当前位置/目标点的最小间距（用于彻底消除同种鱼目标点扎堆与轨迹重合）
  float minSameSpeciesGoalDist(const CyberAquariumApp::Fish& f, float gx, float gy, float gz) const {
    float best = 1e9f;
    for (const auto& peer : fish) {
      if (peer.id == f.id || peer.kind != f.kind) continue;
      float dGoal = CyberAquariumApp::hypot3f(gx - peer.goal.x, gy - peer.goal.y, (gz - peer.goal.z) * 0.75f);
      float dPos  = CyberAquariumApp::hypot3f(gx - peer.x,      gy - peer.y,      (gz - peer.z) * 0.75f) * 0.85f;
      float d = fminf(dGoal, dPos);
      if (d < best) best = d;
    }
    return best;
  }

  CyberAquariumApp::FishGoal chooseGoal(const CyberAquariumApp::Fish& f) {
    using namespace CyberAquariumApp;
    const SpeciesSpec& type = SPECIES_TABLE[f.kind];
    float depth = type.swim.active ? type.swim.depth : ((f.kind == FISH_JELLY) ? 43.0f : ((f.kind == FISH_CRAB) ? 14.0f : 0.0f));
    float z = (depth > 0.0f) ? between(-depth, depth) : 0.0f;
    float indivPhase = f.phase + (float)((f.id * 19u) % 11u) * 0.57f;

    // Oceanarium Giant Viewing Window (tankMode == 4):
    // 蓝鲸永远严格左→右 (+1)；所有远洋鱼种不分上下层自由漫游全高程 (y=36..194)，单向游穿整块玻璃绝不掉头卡边！
    if (tankMode == 4) {
      float offGoal = (f.kind == FISH_WHALE) ? 240.0f
                    : (isSharkKind(f.kind) ? 180.0f
                    : ((f.kind == FISH_TUNA) ? 130.0f : 160.0f));
      float goRight = (f.kind == FISH_WHALE) ? 1.0f : ((f.facing >= 0.0f) ? 1.0f : -1.0f);
      float targetX = (goRight > 0.0f) ? (WIDTH + offGoal) : -offGoal;
      float minY = (f.kind == FISH_WHALE) ? 58.0f : 36.0f;
      float maxY = (f.kind == FISH_WHALE) ? 176.0f : 194.0f;
      FishGoal bestG{ targetX, between(minY, maxY), between(-46.0f, 38.0f), false, false, -1 };
      float bestSep = -1.0f;
      for (int tr = 0; tr < 4; tr++) {
        float candY = between(minY, maxY);
        float candZ = (f.kind == FISH_WHALE) ? between(-28.0f, 16.0f) : between(-48.0f, 38.0f);
        float sep = minSameSpeciesGoalDist(f, targetX, candY, candZ);
        if (sep > bestSep) {
          bestSep = sep;
          bestG = { targetX, candY, candZ, false, false, -1 };
        }
      }
      return bestG;
    }

    // Stream Biotope (tankMode == 3): airy, swift, wide-spaced 3D black-tail stream school
    if (tankMode == 3) {
      float schoolX = 160.0f + 124.0f * sinf(simTime * 0.28f + indivPhase * 0.22f);
      float schoolY = 88.0f + 30.0f * sinf(simTime * 0.34f + 0.6f + indivPhase * 0.31f);
      return {
        clampf(schoolX + between(-78.0f, 78.0f), 18.0f, WIDTH - 18.0f),
        clampf(schoolY + between(-46.0f, 46.0f), 26.0f, 150.0f),
        between(-44.0f, 44.0f),
        false, false, -1
      };
    }

    // South American Altum Biotope (tankMode == 2): relaxed wide roaming across the entire tank (spread out, never crowded)
    if (tankMode == 2) {
      FishGoal bestG{ between(28.0f, WIDTH - 28.0f), between(46.0f, 168.0f), between(-40.0f, 40.0f), false, false, -1 };
      float bestSep = -1.0f;
      for (int tr = 0; tr < 4; tr++) {
        FishGoal g{ between(28.0f, WIDTH - 28.0f), between(46.0f, 168.0f), between(-40.0f, 40.0f), false, false, -1 };
        float sep = minSameSpeciesGoalDist(f, g.x, g.y, g.z);
        if (sep > bestSep) { bestSep = sep; bestG = g; }
      }
      return bestG;
    }

    // Underwater Forest Tank (tankMode == 1): 草缸红绿灯鱼分层错相巡游，彻底消除单线重合！
    if (tankMode == 1) {
      if (f.kind == FISH_SHRIMP) {
        FishGoal bestG{ between(16.0f, WIDTH - 16.0f), between(196.0f, FLOOR_Y - 5.0f), between(8.0f, 30.0f), false, false, -1 };
        float bestSep = -1.0f;
        for (int tr = 0; tr < 4; tr++) {
          FishGoal g{ between(16.0f, WIDTH - 16.0f), between(196.0f, FLOOR_Y - 5.0f), between(8.0f, 30.0f), false, false, -1 };
          float sep = minSameSpeciesGoalDist(f, g.x, g.y, g.z);
          if (sep > bestSep) { bestSep = sep; bestG = g; }
        }
        return bestG;
      }
      // 40% 自由探索全林间长廊 + 60% 按个体独立相位错峰分流，彻底打破全群同点共振
      if (rand01() < 0.40f) {
        return {
          between(20.0f, WIDTH - 20.0f),
          between(78.0f, 176.0f),
          between(-32.0f, 36.0f),
          false, false, -1
        };
      }
      float laneX = 160.0f + 124.0f * sinf(simTime * 0.17f + indivPhase * 0.65f);
      float laneY = 126.0f + 32.0f * sinf(simTime * 0.26f + indivPhase * 0.92f);
      return {
        clampf(laneX + between(-58.0f, 58.0f), 18.0f, WIDTH - 18.0f),
        clampf(laneY + between(-34.0f, 34.0f), 78.0f, 176.0f),
        between(-32.0f, 36.0f),
        false, false, -1
      };
    }

    // Marine Tank (tankMode == 0): 海马严禁扎堆同一株海藻，所有同种鱼优选远离同伴目标点的 3D 航线！
    if (f.kind == FISH_SEAHORSE && !plants.empty() && rand01() < 0.58f) {
      int bestIdx = -1;
      float bestDist = 1e9f;
      for (int i = 0; i < (int)plants.size(); i++) {
        bool occupied = false;
        for (const auto& peer : fish) {
          if (peer.id != f.id && peer.kind == FISH_SEAHORSE && peer.goal.plantIdx == i) {
            occupied = true;
            break;
          }
        }
        if (occupied) continue;
        float d = fabsf(plants[i].x - f.x) + between(0.0f, 32.0f);
        if (d < bestDist) { bestDist = d; bestIdx = i; }
      }
      if (bestIdx >= 0) {
        float sx, sy;
        Plants::perch(plants[bestIdx], sx, sy);
        return { sx, sy - f.size * 16.0f, 0.0f, true, false, bestIdx };
      }
    }
    if (f.kind != FISH_TETRA && depth >= 40.0f && type.swim.active && fabsf(z) > depth * 0.68f && rand01() < 0.45f) {
      return {
        clampf(f.x + between(-48.0f, 48.0f), 20.0f, WIDTH - 20.0f),
        clampf(f.y + between(-28.0f, 28.0f), 26.0f, 178.0f),
        (f.z > 0.0f) ? -fabsf(z) : fabsf(z),
        false, true, -1
      };
    }

    auto sampleSpeciesGoal = [&]() -> FishGoal {
      float gz = (depth > 0.0f) ? between(-depth, depth) : 0.0f;
      bool inHome = (rand01() < 0.55f); // 放宽领地限制（45% 全缸自由巡游），同品种多条鱼航线更丰富开阔
      if (f.kind == FISH_CLOWN) {
        return inHome
          ? FishGoal{ between(165.0f, 304.0f), between(112.0f, 202.0f), gz, false, false, -1 }
          : FishGoal{ between(36.0f, 304.0f),  between(78.0f, 202.0f),  gz, false, false, -1 };
      }
      if (f.kind == FISH_SEAHORSE) {
        return inHome
          ? FishGoal{ between(16.0f, 160.0f), between(82.0f, 198.0f), gz, false, false, -1 }
          : FishGoal{ between(16.0f, 298.0f), between(68.0f, 198.0f), gz, false, false, -1 };
      }
      if (f.kind == FISH_JELLY) {
        float jx = inHome
          ? ((rand01() < 0.5f) ? between(18.0f, 132.0f) : between(188.0f, 302.0f))
          : between(18.0f, 302.0f);
        return { jx, between(24.0f, 146.0f), gz, false, false, -1 };
      }
      if (f.kind == FISH_TETRA) {
        if (rand01() < 0.42f) {
          return { between(18.0f, WIDTH - 18.0f), between(26.0f, 146.0f), gz, false, false, -1 };
        }
        float laneX = 160.0f + 132.0f * sinf(simTime * 0.16f + indivPhase * 0.78f);
        float laneY = 74.0f  + 34.0f  * sinf(simTime * 0.29f + indivPhase * 1.05f);
        return {
          clampf(laneX + between(-62.0f, 62.0f), 16.0f, WIDTH - 16.0f),
          clampf(laneY + between(-32.0f, 32.0f), 24.0f, 148.0f),
          gz, false, false, -1
        };
      }
      if (f.kind == FISH_TANG) {
        return inHome
          ? FishGoal{ between(16.0f, 224.0f), between(44.0f, 182.0f), gz, false, false, -1 }
          : FishGoal{ between(16.0f, 304.0f), between(34.0f, 188.0f), gz, false, false, -1 };
      }
      if (f.kind == FISH_PUFFER) {
        return inHome
          ? FishGoal{ between(108.0f, 304.0f), between(52.0f, 184.0f), gz, false, false, -1 }
          : FishGoal{ between(16.0f, 304.0f),  between(38.0f, 188.0f), gz, false, false, -1 };
      }
      if (f.kind == FISH_BETTA) {
        return inHome
          ? FishGoal{ between(18.0f, 212.0f), between(24.0f, 132.0f), gz, false, false, -1 }
          : FishGoal{ between(18.0f, 302.0f), between(24.0f, 156.0f), gz, false, false, -1 };
      }
      if (f.kind == FISH_SHRIMP) {
        bool leaveBottom = (rand01() < 0.34f);
        return {
          between(14.0f, WIDTH - 14.0f),
          leaveBottom ? between(172.0f, 198.0f) : (FLOOR_Y - 8.0f),
          leaveBottom ? gz : 0.0f,
          false, false, -1
        };
      }
      if (f.kind == FISH_CRAB) {
        return { between(12.0f, WIDTH - 12.0f), FLOOR_Y, gz, false, false, -1 };
      }
      return {
        between(15.0f, WIDTH - 15.0f),
        clampf(type.y + between(-type.range, type.range), 22.0f, FLOOR_Y - 14.0f),
        gz, false, false, -1
      };
    };

    // 从 5 个候选目标中挑选距离同品种同伴目标点最远的一个，从根源上防止同种鱼走同一条轨迹！
    FishGoal bestGoal = sampleSpeciesGoal();
    float bestSep = minSameSpeciesGoalDist(f, bestGoal.x, bestGoal.y, bestGoal.z);
    for (int tr = 0; tr < 4; tr++) {
      FishGoal cand = sampleSpeciesGoal();
      float sep = minSameSpeciesGoalDist(f, cand.x, cand.y, cand.z);
      if (sep > bestSep) {
        bestSep = sep;
        bestGoal = cand;
      }
    }
    return bestGoal;
  }

  CyberAquariumApp::FoodGrain* findFood(const CyberAquariumApp::Fish& f, Vec3 origin, float customRadius = -1.0f) {
    using namespace CyberAquariumApp;
    if (f.bite.active || f.kind == FISH_JELLY || f.hunger < 0.27f) return nullptr;
    FoodGrain* closest = nullptr;
    float searchRange = (f.kind == FISH_CRAB) ? WIDTH : ((f.kind == FISH_CLOWN) ? 65.0f : 135.0f);
    float nearest = (customRadius > 0.0f) ? customRadius : 1e9f;
    for (auto& grain : food) {
      if ((f.kind == FISH_CRAB && grain.y < FLOOR_Y - 7.0f) ||
          (f.kind == FISH_SHRIMP && grain.y < 174.0f)) continue;
      if (f.hasManta && grain.y > 200.0f) continue;
      float gap = hypot3f(origin[0] - grain.x, origin[1] - grain.y, origin[2]);
      float reach = (customRadius > 0.0f) ? customRadius : (searchRange + (grain.y >= NEAR_FLOOR ? 45.0f : 0.0f));
      if (gap < nearest && gap < reach) {
        closest = &grain;
        nearest = gap;
      }
    }
    return closest;
  }

  // 全物种 3D 个人空间防重叠斥力 + 错层分流 + 群游物种轻柔松散编队（彻底根除同种鱼行进轨迹重合！）
  Vec3 flock(const CyberAquariumApp::Fish& f) const {
    using namespace CyberAquariumApp;
    float sx = 0.0f, sy = 0.0f, sz = 0.0f;
    float sepX = 0.0f, sepY = 0.0f, sepZ = 0.0f;
    int schoolCount = 0;
    const bool isSchooler = (f.kind == FISH_TETRA || f.kind == FISH_ALTUM || f.kind == FISH_BLACKTAIL);

    for (const auto& peer : fish) {
      if (peer.id == f.id) continue;
      if (peer.id == fishing.biteFishId || peer.entryTimer > 0.0f || peer.entryDelay > 0.0f) continue;
      float pz = peer.hasManta ? peer.manta.z : peer.z;
      float dx = peer.x - f.x, dy = peer.y - f.y, dz = pz - f.z;
      float gap = hypot3f(dx, dy, dz);
      if (gap <= 0.01f) continue;

      bool sameKind = (peer.kind == f.kind);
      // 1) 全物种 3D 立体防重叠斥力与上下/前后错层剥离（非群游同种鱼保持更大独立巡游航道）
      float minSep = 0.0f;
      if (sameKind) {
        if (f.kind == FISH_ALTUM)          minSep = 54.0f;
        else if (f.kind == FISH_BLACKTAIL) minSep = 42.0f;
        else if (f.kind == FISH_TETRA)     minSep = 36.0f; // 从 14px 提升至 36px，红绿灯鱼再也不会叠成一条线！
        else minSep = 26.0f + 17.0f * (f.size + peer.size);
      } else {
        minSep = 12.0f * (f.size + peer.size);
      }

      if (gap < minSep) {
        if (tankMode == 4 && isPelagicCruiserKind(f.kind)) {
          // 海洋馆巨物仅在垂直/景深层柔和错开，绝不水平推挤导致缸内掉头或卡顿！
          if (f.kind != FISH_WHALE) {
            float push = (minSep - gap) * 0.45f / gap;
            sepY -= dy * push;
            sepZ -= dz * push * 0.35f;
          }
          continue;
        }
        float push = (minSep - gap) * (sameKind ? 1.65f : 0.85f) / gap;
        sepX -= dx * push;
        sepY -= dy * push;
        sepZ -= dz * push;
        // 当两条同种鱼接近平行并排时，按个体 ID 施加确定性上下与景深错层分流力，防止锁死共线！
        if (sameKind) {
          float laneSign = (f.id > peer.id) ? 1.0f : -1.0f;
          float ratio = (minSep - gap) / minSep;
          if (f.kind != FISH_CRAB && f.kind != FISH_SHRIMP) sepY += laneSign * 7.5f * ratio;
          sepZ -= laneSign * 6.5f * ratio;
        }
      }

      // 2) 仅对群游鱼种施加轻柔松散的远距呼应（大幅降低向心力与速度锁死系数）
      if (isSchooler && sameKind) {
        bool isAltum = (f.kind == FISH_ALTUM);
        bool isBlacktail = (f.kind == FISH_BLACKTAIL);
        float maxR = isAltum ? 88.0f : (isBlacktail ? 110.0f : 118.0f);
        if (gap <= maxR) {
          float cohX   = isAltum ? 0.03f : (isBlacktail ? 0.09f : 0.06f);
          float cohY   = isAltum ? 0.04f : (isBlacktail ? 0.10f : 0.07f);
          float alignK = isAltum ? 0.20f : (isBlacktail ? 0.42f : 0.25f);
          sx += dx * cohX + (peer.vx - f.vx) * alignK;
          sy += dy * cohY + (peer.vy - f.vy) * alignK;
          sz += dz * cohY + (peer.vz - f.vz) * (isAltum ? 0.16f : 0.24f);
          schoolCount++;
        }
      }
    }
    float inv = 1.0f / (float)std::max(1, schoolCount);
    return { sepX + sx * inv, sepY + sy * inv, sepZ + sz * inv };
  }

  void steerFish(CyberAquariumApp::Fish& f, const CyberAquariumApp::Fish* ray, float dt) {
    using namespace CyberAquariumApp;
    const SpeciesSpec& type = SPECIES_TABLE[f.kind];
    f.hunger = fminf(1.0f, f.hunger + dt * 0.045f);
    f.fright = fmaxf(0.0f, f.fright - dt);
    if (f.entryDelay > 0.0f || f.entryTimer > 0.0f) return;
    if ((fishing.state == FISHING_BITING || fishing.state == FISHING_LANDING) && f.id == fishing.biteFishId) return;
    if (f.kind == FISH_RAY) return;

    const bool isGiantPred = isPelagicCruiserKind(f.kind);
    if (!isGiantPred) {
      // 小鱼遇到巨型魔鬼鱼、大鲨鱼或蓝鲸掠过身边时自然轻柔避让，呈现海洋馆真实生态感！
      for (const auto& pred : fish) {
        if (pred.id == f.id || pred.entryTimer > 0.0f || pred.id == fishing.biteFishId) continue;
        bool predGiant = (pred.kind == FISH_RAY || isOceanGiantKind(pred.kind));
        if (!predGiant || f.kind == FISH_JELLY || f.kind == FISH_CRAB) continue;
        float pz = pred.hasManta ? pred.manta.z : pred.z;
        float avoidR = (tankMode == 4) ? 54.0f : 40.0f;
        if (hypot3f(pred.x - f.x, pred.y - f.y, pz - f.z) < avoidR) {
          float dx = f.x - pred.x, dy = f.y - pred.y;
          float gap = fmaxf(1.0f, hypotf(dx, dy));
          f.fright = fmaxf(f.fright, (tankMode == 4) ? 0.45f : 0.72f);
          f.fleeX = (fabsf(dx) < 0.01f) ? ((f.facing >= 0.0f) ? 1.0f : -1.0f) : (dx / gap);
          f.fleeY = dy / gap;
          break;
        }
      }
    }
    (void)ray;

    if (f.goal.plantIdx >= 0 && f.goal.plantIdx < (int)plants.size()) {
      float sx, sy;
      Plants::perch(plants[f.goal.plantIdx], sx, sy);
      f.goal.x = sx;
      f.goal.y = sy - f.size * 16.0f;
    }

    float atGoalDist = hypot3f(f.x - f.goal.x, f.y - f.goal.y, f.goal.z - f.z);
    if (simTime > f.nextGoal || (atGoalDist < 10.0f && !f.goal.perch)) {
      f.goal = chooseGoal(f);
      f.nextGoal = simTime + ((f.kind == FISH_TETRA) ? between(1.8f, 3.6f) : between(3.5f, 7.8f)) + (f.goal.depthCruise ? 2.5f : 0.0f);
    }

    FoodGrain* meal = (f.fright < 0.35f) ? findFood(f, { f.x, f.y, f.z }) : nullptr;
    bool hasLure = (!meal && fishing.state == FISHING_WAITING &&
                    fishing.waitTime >= 0.35f && fishing.lureY > 85.0f &&
                    f.fright < 0.4f && f.id != hand.caughtFishId &&
                    hypotf(f.x - fishing.lureX, f.y - fishing.lureY) < 146.0f);

    FoodGrain* bottomMeal = (type.swim.active && meal && meal->y >= NEAR_FLOOR) ? meal : nullptr;
    if (bottomMeal && bottomMeal->id != f.bottomMealId) {
      if (bottomMeal->x < 27.0f) f.feedSide = -1.0f;
      else if (bottomMeal->x > WIDTH - 27.0f) f.feedSide = 1.0f;
      else {
        float diff = bottomMeal->x - f.x;
        f.feedSide = (fabsf(diff) > 0.01f) ? ((diff > 0.0f) ? 1.0f : -1.0f) : ((f.facing >= 0.0f) ? 1.0f : -1.0f);
      }
    }
    f.bottomMealId = bottomMeal ? bottomMeal->id : 0;
    f.bottomFeeding = (bottomMeal != nullptr) || (f.bite.active && f.bite.y >= NEAR_FLOOR);

    float tx = meal ? meal->x : (hasLure ? fishing.lureX : f.goal.x);
    float ty = meal ? meal->y : (hasLure ? fishing.lureY : (f.goal.y + tiltY * 10.0f));
    float tz = meal ? 0.0f    : (hasLure ? 0.0f          : f.goal.z);

    float snout = bottomMeal ? (type.snoutX * f.size * 0.9f) : 0.0f;
    float lureApproachSide = (fabsf(fishing.lureX - f.x) > 3.0f)
      ? ((fishing.lureX >= f.x) ? 1.0f : -1.0f)
      : ((f.facing >= 0.0f) ? 1.0f : -1.0f);
    float aimX = bottomMeal
      ? clampf(tx - snout * f.feedSide, 9.0f, WIDTH - 9.0f)
      : (hasLure ? clampf(tx - type.snoutX * f.size * 0.76f * lureApproachSide, 12.0f, WIDTH - 12.0f) : tx);
    float dx = aimX - f.x;
    float lead = meal ? (fminf(0.65f, hypotf(f.x - meal->x, f.y - meal->y) / 38.0f) * meal->sink) : 0.0f;
    float targetY = meal
      ? (fminf(FLOOR_Y, meal->y + lead) - type.snoutY * f.size)
      : (hasLure ? (ty - type.snoutY * f.size) : ty);
    float dy = ((f.kind == FISH_SHRIMP && !hasLure) ? fminf(FLOOR_Y - 8.0f, targetY) : targetY) - f.y;
    float targetZ = (f.kind == FISH_CRAB && meal) ? -6.0f : tz;
    float dz = targetZ - f.z;

    if (bottomMeal && hypotf(dx, dz) < 9.0f) {
      f.hasFeedingYaw = true;
      f.feedingYaw = (f.feedSide > 0.0f) ? 0.0f : CyberCanvas::PI_F;
    } else {
      f.hasFeedingYaw = false;
    }

    float gap = hypot3f(dx, dy, dz);
    float pace = type.speed * (meal ? 1.5f : (hasLure ? 1.34f : 1.0f)) / fmaxf((meal || hasLure) ? 12.0f : 22.0f, gap);
    // 每条鱼拥有由个体 ID 决定的无理数独立微游动频率，彻底打破同品种鱼同步起伏或平行锁死
    float idFreq = 0.39f + (float)((f.id * 37u) % 29u) * 0.018f;
    float flow = sinf(simTime * idFreq + f.y * 0.026f + f.phase);
    float bobWave = (f.kind == FISH_CRAB || f.kind == FISH_SHRIMP || hasLure || meal)
      ? 0.0f : (cosf(simTime * (idFreq * 1.27f) + f.phase * 1.7f) * 2.4f);
    float vx = dx * pace + flow * (hasLure ? 0.6f : 2.1f);
    float vy = dy * pace * (hasLure ? 0.96f : 0.78f) + bobWave;
    float vz = dz * pace * (hasLure ? 1.05f : 0.86f);

    // 追饵咬钩期间暂时脱离群体空间斥力，保证鱼嘴果断丝滑游向发光鱼钩；巡游时全物种启用 3D 防重叠与错层力！
    if (!meal && !hasLure) {
      Vec3 social = flock(f);
      vx += social[0]; vy += social[1]; vz += social[2];
    }
    if (tankMode == 4 && isPelagicCruiserKind(f.kind)) {
      // 巨幕单向稳定巡游：蓝鲸严格左→右 (+1)，鲨鱼与极速金枪鱼全高程自由穿梭、各自差异化速度，绝不卡边或掉头！
      float dir = (f.kind == FISH_WHALE) ? 1.0f : ((f.goal.x >= 0.0f) ? 1.0f : -1.0f);
      float indivSpeedMul = (f.kind == FISH_WHALE) ? 1.0f : (0.82f + (float)((f.id * 37u) % 39u) * 0.01f);
      float cruiseSpd = type.speed * indivSpeedMul;
      float targetY = f.goal.y + tiltY * ((f.kind == FISH_WHALE) ? 6.0f : 12.0f);
      float targetZ = clampf(f.goal.z, -48.0f, 38.0f);
      f.ax = dir * cruiseSpd;
      f.ay = clampf((targetY - f.y) * 0.48f + cosf(simTime * 0.46f + f.phase) * 2.2f, -cruiseSpd * 0.42f, cruiseSpd * 0.42f);
      f.az = clampf((targetZ - f.z) * 0.30f, -cruiseSpd * 0.16f, cruiseSpd * 0.16f);
      f.attaching = false;
      f.perch = 0.0f;
      return;
    }

    if (f.fright > 0.0f) {
      float reaction = fminf(1.0f, f.fright * 1.5f);
      vx = mixf(vx, f.fleeX * type.speed * 1.6f, reaction);
      vy = mixf(vy, f.fleeY * type.speed * 1.15f, reaction);
      vz = mixf(vz, -type.speed * 0.45f, reaction);
    }

    bool parked = (!meal && !hasLure && f.fright == 0.0f && f.goal.perch && gap < 10.0f);
    f.attaching = parked;
    f.perch = easef(f.perch, parked ? 1.0f : 0.0f, 3.4f, dt);
    float freeAmt = 1.0f - f.perch;
    f.ax = clampf(vx, -type.speed * 1.7f, type.speed * 1.7f) * freeAmt;
    f.ay = clampf(vy, -type.speed, type.speed) * freeAmt;
    f.az = clampf(vz, -type.speed, type.speed) * freeAmt;
  }

  // 新鱼侧面丝滑游入动画（纯正侧面姿态 + 三次缓出滑行 + 摆尾/振翅入场涟漪，结束后无缝衔接到缸内自由巡游）
  bool stepEntryFish(CyberAquariumApp::Fish& f, float dt) {
    using namespace CyberAquariumApp;
    if (f.entryDelay > 0.0f) {
      f.entryDelay = fmaxf(0.0f, f.entryDelay - dt);
      if (f.hasManta) f.manta.phase = wrapTau(f.manta.phase + dt * 4.0f);
      else f.beat = wrapTau(f.beat + dt * 5.0f);
      return true;
    }
    if (f.entryTimer <= 0.0f) return false;

    f.entryTimer = fmaxf(0.0f, f.entryTimer - dt);
    float p = 1.0f - (f.entryTimer / fmaxf(0.1f, f.entryDuration));
    float inv = 1.0f - p;
    float easeOut = 1.0f - inv * inv * inv; // 刚进玻璃边缘轻快有力，入缸后柔和减速融入巡游

    float prevX = f.x;
    float prevY = f.y;
    f.x = mixf(f.entryStartX, f.entryTargetX, easeOut);
    f.vx = (f.x - prevX) / fmaxf(1e-4f, dt);
    f.facing = f.entryDir;

    // 鱼头刚越过侧面玻璃边界时，激起一圈细腻的侧面入场水波与尾流小气泡
    if (!f.entryRippled && f.x > 6.0f && f.x < WIDTH - 6.0f) {
      f.entryRippled = true;
      float edgeX = (f.entryDir > 0.0f) ? 8.0f : (WIDTH - 8.0f);
      pulse(edgeX, f.y, 18.0f);
      for (int bi = 0; bi < 2; bi++) {
        bubbles.push_back({
          edgeX - f.entryDir * (3.0f + bi * 4.0f),
          f.y + between(-3.0f, 3.0f),
          5.0f, 0.0f, between(1.1f, 1.7f), between(1.1f, 1.6f), between(18.0f, 25.0f), f.entryDir * 4.0f
        });
      }
    }

    const SpeciesSpec& type = SPECIES_TABLE[f.kind];
    float baseYaw = (f.entryDir > 0.0f) ? 0.0f : CyberCanvas::PI_F;

    if (f.hasManta) {
      f.y = clampf(f.entryBaseY - sinf(p * CyberCanvas::PI_F) * 9.5f, 44.0f, 185.0f);
      f.vy = (f.y - prevY) / fmaxf(1e-4f, dt);
      f.manta.yaw = (f.entryDir > 0.0f) ? 0.08f : (CyberCanvas::PI_F - 0.08f);
      f.manta.pitch = clampf(atan2f(f.vy, fmaxf(18.0f, fabsf(f.vx))), -0.24f, 0.24f);
      f.manta.roll = 0.09f * f.entryDir * (1.0f - 0.5f * p);
      f.manta.effort = 1.02f - 0.20f * easeOut;
      f.manta.phase = wrapTau(f.manta.phase + dt * 4.3f);
      f.manta.speed = fmaxf(20.0f, fabsf(f.vx));
      f.manta.z = 5.0f * (1.0f - p);
      f.z = f.manta.z;
    } else if (type.swim.active) {
      float boost = 1.48f - 0.48f * easeOut;
      f.effort = 0.96f - 0.28f * easeOut;
      f.beat = wrapTau(f.beat + dt * CyberCanvas::TAU * type.swim.cadence * f.rhythm * boost);
      float waveY = -sinf(p * CyberCanvas::PI_F * 1.35f) * ((f.kind == FISH_SHRIMP) ? 5.5f : 7.5f) * (1.0f - 0.35f * p);
      float maxLim = (f.kind == FISH_SHRIMP) ? (FLOOR_Y - 8.0f) : (FLOOR_Y - 14.0f);
      f.y = clampf(f.entryBaseY + waveY, 24.0f, maxLim);
      f.vy = (f.y - prevY) / fmaxf(1e-4f, dt);
      f.z = mixf(5.0f, 0.0f, clampf((p - 0.65f) / 0.35f, 0.0f, 1.0f));
      f.vz = 0.0f;
      f.yaw = angleDelta(baseYaw + sinf(f.beat) * 0.07f * (1.0f - 0.5f * p), 0.0f);
      f.bend = sinf(f.beat) * 0.30f * boost;
      f.roll = f.bend * -0.18f;
      f.speed = fmaxf(type.speed * 0.72f, fabsf(f.vx));
      float tilt = (f.kind == FISH_SEAHORSE) ? 0.22f : ((f.kind == FISH_SHRIMP) ? 0.56f : 0.85f);
      f.pitch = clampf(atan2f(f.vy, fmaxf(14.0f, f.speed)) * tilt, -0.32f, 0.32f);
      if (f.hasStride) {
        f.stride += fabsf(f.x - prevX) / fmaxf(0.1f, f.size);
      }
    } else if (f.kind == FISH_JELLY) {
      f.beat = wrapTau(f.beat + dt * CyberCanvas::TAU * 0.92f * f.rhythm);
      float pb = pulsef(f.beat - 1.9f);
      f.bell = easef(f.bell, pb * pb * pb, 9.5f, dt);
      f.y = clampf(f.entryBaseY - sinf(p * CyberCanvas::PI_F * 1.4f) * 8.0f, 26.0f, 148.0f);
      f.vy = (f.y - prevY) / fmaxf(1e-4f, dt);
      f.pitch = easef(f.pitch, f.entryDir * 0.28f * (1.0f - 0.55f * p), 4.0f, dt);
      f.trailX = easef(f.trailX, -f.entryDir * 8.5f * (1.0f - 0.55f * easeOut), 4.0f, dt);
      f.trailStretch = easef(f.trailStretch, 2.2f * (1.0f - 0.5f * easeOut), 4.0f, dt);
      f.z = mixf(5.0f, 0.0f, p);
      f.yaw = angleDelta(f.yaw + dt * 0.65f, 0.0f);
    } else {
      // 螃蟹从侧面沙底轻快横行步入鱼缸
      f.y = FLOOR_Y;
      f.vy = 0.0f;
      f.z = mixf(4.0f, 0.0f, p);
      f.stride += (f.x - prevX) / fmaxf(0.1f, f.size) * 1.2f;
      f.yaw = -f.entryDir * 0.22f * (1.0f - 0.5f * p);
      f.roll = sinf(f.stride * 0.52f) * 0.11f;
    }

    if (f.entryTimer <= 0.0f) {
      f.goal = chooseGoal(f);
      f.goal.x = clampf(f.x + f.entryDir * between(54.0f, 112.0f), 28.0f, WIDTH - 28.0f);
      f.nextGoal = simTime + between(2.6f, 5.0f);
    }
    return true;
  }

  void moveSwimmer(CyberAquariumApp::Fish& f, float dt) {
    using namespace CyberAquariumApp;
    const SpeciesSpec& type = SPECIES_TABLE[f.kind];
    const SwimSpec& sw = type.swim;
    float kick = f.tailEscape;
    float desired = hypotf(f.ax, f.az);
    float energy = clampf(desired / type.speed, 0.10f, 1.25f);
    float dPulse = pulsef(simTime * 2.5f / f.rhythm + f.phase);
    float dart = dPulse * dPulse * dPulse;
    float active = (f.kind == FISH_TETRA || f.kind == FISH_BETTA) ? (0.66f + 0.34f * dart) : 1.0f;
    bool inf = (f.kind == FISH_PUFFER && f.fright > 0.86f);
    f.inflate = easef(f.inflate, inf ? 1.0f : 0.0f, inf ? 6.0f : 1.8f, dt);
    f.effort = easef(f.effort, energy * active, 4.0f, dt);
    f.beat = wrapTau(f.beat + dt * CyberCanvas::TAU * sw.cadence * f.rhythm * (0.72f + f.effort * 0.45f));

    float heading = f.hasFeedingYaw ? f.feedingYaw : atan2f(f.az, f.ax);
    if (tankMode == 4 && isPelagicCruiserKind(f.kind)) {
      float baseYaw = (f.kind == FISH_WHALE || f.ax >= 0.0f) ? 0.0f : CyberCanvas::PI_F;
      float maxYawDrift = (f.kind == FISH_WHALE) ? 0.08f : 0.18f;
      heading = angleDelta(baseYaw + clampf(angleDelta(heading, baseYaw), -maxYawDrift, maxYawDrift), 0.0f);
    }
    float error = ((desired > 1.0f || f.hasFeedingYaw) && kick == 0.0f) ? angleDelta(heading, f.yaw) : 0.0f;
    float yawScale = (tankMode == 4 && isPelagicCruiserKind(f.kind)) ? 2.2f : 4.0f;
    f.yawRate = easef(f.yawRate, clampf(error * yawScale, -sw.turn, sw.turn), 8.0f, dt);
    f.yaw = angleDelta(f.yaw + f.yawRate * dt, 0.0f);
    if (tankMode == 4 && isPelagicCruiserKind(f.kind)) {
      float baseYaw = (f.kind == FISH_WHALE || f.ax >= 0.0f) ? 0.0f : CyberCanvas::PI_F;
      float maxYawDrift = (f.kind == FISH_WHALE) ? 0.08f : 0.18f;
      f.yaw = angleDelta(baseYaw + clampf(angleDelta(f.yaw, baseYaw), -maxYawDrift, maxYawDrift), 0.0f);
    }
    f.bend = easef(f.bend, f.yawRate / sw.turn, 5.0f, dt);
    f.roll = easef(f.roll, f.bend * -0.23f, 4.0f, dt);

    float pBeat = pulsef(f.beat - 0.5f);
    float thrust = 1.0f - sw.thrust * 0.65f + sw.thrust * pBeat * pBeat;
    float alignment = 0.11f + 0.89f * fmaxf(0.0f, cosf(error));
    f.speed = easef(f.speed, desired * alignment * active * thrust * (1.0f - f.inflate * 0.76f), 4.5f, dt);
    float forward = (kick > 0.0f) ? (-64.0f * powf(kick / 0.42f, 1.45f)) : f.speed;
    f.vx = cosf(f.yaw) * forward;
    f.vz = sinf(f.yaw) * forward;
    f.facing = cosf(f.yaw);
    f.vy = easef(f.vy, (kick > 0.0f) ? (-30.0f * kick / 0.42f) : (f.ay * (1.0f - f.inflate * 0.72f)), 4.5f, dt);
    f.z = clampf(f.z + f.vz * dt, -sw.depth - 6.0f, sw.depth + 6.0f);

    float swimLimit = (f.kind == FISH_SHRIMP) ? (FLOOR_Y - 8.0f) : (FLOOR_Y - 16.0f);
    float diveLimit = (f.kind == FISH_SEAHORSE) ? (FLOOR_Y - 1.0f) : ((f.kind == FISH_SHRIMP) ? swimLimit : (FLOOR_Y - 3.0f));
    float lowerLimit = f.bottomFeeding ? diveLimit : swimLimit;
    float upperLimit = (f.kind == FISH_SHRIMP)
      ? ((fishing.state != FISHING_IDLE) ? 136.0f : ((tankMode == 1) ? 156.0f : 173.0f))
      : 22.0f;
    f.y = clampf(f.y + f.vy * dt, upperLimit, fmaxf(fminf(f.y, diveLimit), lowerLimit));
    float pitch = atan2f(f.vy, fmaxf(12.0f, f.speed));
    float maxPitch = (f.kind == FISH_WHALE) ? 0.18f : 0.44f;
    float tilt = (f.kind == FISH_SEAHORSE) ? 0.22f : ((f.kind == FISH_SHRIMP) ? 0.56f : 1.0f);
    f.pitch = easef(f.pitch, clampf(pitch, -maxPitch, maxPitch) * tilt, 3.6f, dt);
    if (f.kind == FISH_SHRIMP) f.tailEscape = fmaxf(0.0f, kick - dt);
  }

  void moveFish(CyberAquariumApp::Fish& f, float dt) {
    using namespace CyberAquariumApp;
    bool lureReady = (fishing.state == FISHING_WAITING &&
                      fishing.waitTime >= 0.35f && fishing.lureY > 85.0f &&
                      f.fright < 0.4f && f.id != hand.caughtFishId);
    if (f.hasManta) {
      if (fishing.state == FISHING_BITING && f.id == fishing.biteFishId) {
        f.manta.phase = wrapTau(f.manta.phase + dt * 4.5f);
        return;
      }
      FoodGrain* meal = (f.fright < 0.35f) ? findFood(f, { f.x, f.y, f.manta.z }) : nullptr;
      FoodGrain lureMeal{ 0, fishing.lureX, fishing.lureY, 0.0f, 0.0f, 0.0f };
      if (!meal && lureReady && hypotf(f.x - fishing.lureX, f.y - fishing.lureY) < 150.0f) {
        meal = &lureMeal;
      }
      Manta::swim(f, meal, dt, [&]() { return rand01(); }, tankMode == 4, &fish);
      return;
    }
    if (SPECIES_TABLE[f.kind].swim.active) {
      moveSwimmer(f, dt);
    } else if (f.kind == FISH_JELLY) {
      f.beat = wrapTau(f.beat + dt * CyberCanvas::TAU * 0.67f * f.rhythm);
      float pb = pulsef(f.beat - 1.9f);
      f.bell = easef(f.bell, pb * pb * pb, 9.0f, dt);
      float pp = pulsef(f.beat - 1.08f);
      float push = pp * pp * pp * pp;
      float bob = sinf(simTime * 0.68f + f.phase) * 5.2f;
      bool chaseHook = lureReady && hypotf(f.x - fishing.lureX, f.y - fishing.lureY) < 132.0f;
      if (chaseHook) {
        f.vx = easef(f.vx, clampf((fishing.lureX - f.x) * 1.4f, -26.0f, 26.0f), 3.6f, dt);
        f.vy = easef(f.vy, clampf((fishing.lureY - f.y) * 1.4f, -26.0f, 28.0f), 4.2f, dt);
      } else {
        float drift = clampf(9.2f + f.ay * 1.45f + bob + fmaxf(0.0f, 36.0f - f.y) * 0.72f, -3.0f, 24.0f);
        f.vx = easef(f.vx, f.ax * (0.32f + 1.05f * push), 3.0f, dt);
        f.vy = easef(f.vy, drift - 37.0f * push, 5.0f, dt);
      }
      f.pitch = easef(f.pitch, clampf(f.vx * 0.048f + sinf(f.beat) * 0.06f, -0.45f, 0.45f), 2.8f, dt);
      f.trailX = easef(f.trailX, -f.vx * 0.62f, 2.8f, dt);
      f.trailStretch = easef(f.trailStretch, clampf(-f.vy * 0.26f, -2.6f, 5.0f), 3.4f, dt);
      f.vz = easef(f.vz, f.az * (0.68f + push * 0.8f), 1.8f, dt);
      f.z = clampf(f.z + f.vz * dt, -45.0f, 45.0f);
      f.trailZ = easef(f.trailZ, -f.vz * 0.84f, 2.8f, dt);
      f.yaw = angleDelta(f.yaw + dt * (0.54f + f.vz * 0.045f), 0.0f);
      f.roll = easef(f.roll, clampf(f.vz * 0.075f + 0.13f * cosf(f.beat), -0.51f, 0.51f), 2.6f, dt);
      float maxJellyY = (fishing.state != FISHING_IDLE) ? 178.0f : 148.0f;
      f.y = clampf(f.y + f.vy * dt, 22.0f, maxJellyY);
    } else {
      // 螃蟹：平时贴底横行，有鱼钩时划动游足上浮钳住鱼钩！
      f.vx = easef(f.vx, f.ax, 5.0f, dt);
      if (fishing.state == FISHING_BITING && f.id == fishing.biteFishId) {
        // 保持在鱼钩高度
      } else if (lureReady && fabsf(f.x - fishing.lureX) < 120.0f) {
        f.y = easef(f.y, fishing.lureY + 3.0f, 3.0f, dt);
      } else {
        f.y = easef(f.y, FLOOR_Y, 6.0f, dt);
      }
      f.vz = easef(f.vz, f.az * 0.72f, 3.0f, dt);
      f.z = clampf(f.z + f.vz * dt, -17.0f, 17.0f);
      f.yaw = easef(f.yaw, clampf(-f.vx * 0.061f + sinf(simTime * 0.85f + f.phase) * 0.31f, -1.32f, 1.32f), 3.1f, dt);
      f.roll = sinf(f.stride * 0.46f) * fminf(0.12f, fabsf(f.vx) * 0.009f);
    }

    float oldX = f.x;
    bool wrappedOcean = false;
    if (tankMode == 4) {
      // 海洋馆巨幕模式：无条件允许全物种自由游出左右边缘（彻底修复投食/垂钓/边缘 clamp 卡死！），
      // 蓝鲸严格左→右 (+1)；其余鱼种游出后从任意高度 (y=36..194) 重新单向穿屏！
      float exitTrig = (f.kind == FISH_WHALE) ? 182.0f
                     : (isSharkKind(f.kind) ? 136.0f
                     : ((f.kind == FISH_TUNA) ? 84.0f : 104.0f));
      float wrapX = exitTrig - 4.0f;
      f.x += f.vx * dt;
      bool exitedRight = (f.x > WIDTH + exitTrig);
      bool exitedLeft  = (f.x < -exitTrig);
      if (exitedRight || exitedLeft) {
        wrappedOcean = true;
        float offGoal = (f.kind == FISH_WHALE) ? 240.0f
                      : (isSharkKind(f.kind) ? 180.0f
                      : ((f.kind == FISH_TUNA) ? 130.0f : 160.0f));
        if (f.kind == FISH_WHALE) {
          f.x = -wrapX;
          oldX = f.x;
          f.y = between(58.0f, 176.0f);
          f.z = between(-28.0f, 16.0f);
          f.yaw = 0.0f;
          f.facing = 1.0f;
          f.vx = SPECIES_TABLE[f.kind].speed;
          f.goal = { WIDTH + offGoal, between(58.0f, 176.0f), f.z, false, false, -1 };
        } else {
          bool goRight = exitedRight ? (rand01() < 0.72f) : (rand01() < 0.28f);
          f.x = goRight ? -wrapX : (WIDTH + wrapX);
          oldX = f.x;
          f.y = between(36.0f, 194.0f);
          f.z = between(-46.0f, 38.0f);
          f.yaw = goRight ? 0.0f : CyberCanvas::PI_F;
          f.facing = goRight ? 1.0f : -1.0f;
          f.vx = (goRight ? 1.0f : -1.0f) * SPECIES_TABLE[f.kind].speed;
          f.goal = { goRight ? (WIDTH + offGoal) : -offGoal, between(36.0f, 194.0f), f.z, false, false, -1 };
        }
        f.nextGoal = simTime + 30.0f;
      }
    } else {
      float margin = (f.kind == FISH_CRAB || f.kind == FISH_SHRIMP || f.bottomFeeding) ? 9.0f : 14.0f;
      float holdX = clampf(f.x, 9.0f, WIDTH - 9.0f);
      f.x = clampf(f.x + f.vx * dt, fminf(holdX, margin), fmaxf(holdX, WIDTH - margin));
    }
    if (f.attaching) {
      f.x = easef(f.x, f.goal.x, 5.0f * f.perch, dt);
      f.y = easef(f.y, f.goal.y, 5.0f * f.perch, dt);
      f.z = easef(f.z, 0.0f, 5.0f * f.perch, dt);
    }
    if (!wrappedOcean) {
      f.vx = (f.x - oldX) / fmaxf(1e-4f, dt);
    }
    if (f.hasStride) {
      float st = (f.x - oldX) / fmaxf(0.1f, f.size);
      f.stride += (f.kind == FISH_SHRIMP) ? (st * ((f.facing >= 0.0f) ? 1.0f : -1.0f)) : st;
    }
  }

  void updateBubbles(float dt) {
    using namespace CyberAquariumApp;
    for (auto& b : bubbles) b.age += dt;
    bubbles.erase(std::remove_if(bubbles.begin(), bubbles.end(),
                                 [](const Bubble& b) { return b.age >= b.life; }),
                  bubbles.end());
    if (simTime < nextBubble) return;

    Holo3D::Camera cam = buildCamera();
    std::vector<Vec3> mouths;
    for (const auto& f : fish) {
      if ((f.hasManta || (SPECIES_TABLE[f.kind].swim.active && f.kind != FISH_SHRIMP)) &&
          !f.bite.active && f.fright < 0.35f && f.inflate < 0.2f) {
        Vec3 m = mouthPosition(f);
        ProjPt sp = projectSpace(cam, m[0], m[1], m[2]);
        if (sp.x > 8.0f && sp.x < WIDTH - 8.0f && sp.y > 24.0f && sp.y < HEIGHT - 8.0f) {
          mouths.push_back(m);
        }
      }
    }
    if (mouths.empty()) {
      nextBubble = simTime + 1.5f;
      return;
    }
    nextBubble = simTime + between(7.0f, 12.0f);
    const Vec3& m = mouths[(size_t)(rand01() * mouths.size()) % mouths.size()];
    int count = (rand01() < 0.6f) ? 1 : 2;
    for (int i = 0; i < count; i++) {
      bubbles.push_back({
        m[0], m[1], m[2],
        0.0f,
        between(1.7f, 2.4f),
        between(1.55f, 2.1f) - i * 0.45f,
        between(22.0f, 26.0f) - i * 8.0f,
        between(-3.0f, 3.0f) + i * 3.0f
      });
    }
  }

  void updatePlantedFloraAndPearls(float dt) {
    using namespace CyberAquariumApp;
    for (auto& st : scapeStems) {
      float flow = 3.8f * sinf(simTime * 1.1f + st.x * 0.025f) + 1.8f * sinf(simTime * 1.75f + st.phase);
      for (const auto& f : fish) {
        float gap = hypot3f(f.x - st.x, (st.baseY - st.height * 0.55f) - f.y, f.z - st.z);
        if (gap < 36.0f) flow += (1.0f - gap / 36.0f) * f.vx * 0.42f;
      }
      float target = clampf(flow, -14.0f, 14.0f) * st.flex;
      st.velocity += ((target - st.bend) * 22.0f - st.velocity * 5.4f) * dt;
      st.bend += st.velocity * dt;
    }

    for (auto& rs : scapeRosettes) {
      float flow = 2.1f * sinf(simTime * 1.25f + rs.phase);
      for (const auto& f : fish) {
        float gap = hypot3f(f.x - rs.x, (rs.baseY - 18.0f) - f.y, f.z - rs.z);
        if (gap < 32.0f) flow += (1.0f - gap / 32.0f) * f.vx * 0.34f;
      }
      rs.velocity += ((clampf(flow, -9.0f, 9.0f) - rs.bend) * 20.0f - rs.velocity * 5.6f) * dt;
      rs.bend += rs.velocity * dt;
    }

    for (auto& cp : scapeCarpet) {
      cp.bend = 1.9f * sinf(simTime * 1.6f + cp.phase + cp.x * 0.03f);
    }

    for (auto& p : pearls) p.age += dt;
    pearls.erase(std::remove_if(pearls.begin(), pearls.end(), [](const OxygenPearl& p) {
      float floatingAge = fmaxf(0.0f, p.age - p.hold);
      return (p.age >= p.hold + p.life) || (p.y - floatingAge * p.rise <= 14.0f);
    }), pearls.end());

    if (simTime >= nextPearl) {
      nextPearl = simTime + between(0.26f, 0.58f);
      float pick = rand01();
      if (pick < 0.42f) {
        const auto& pad = scapeMossPads[(size_t)(rand01() * scapeMossPads.size()) % scapeMossPads.size()];
        spawnPearl(
          pad.x + between(-pad.rx * 0.65f, pad.rx * 0.65f),
          pad.y - between(1.0f, pad.ry * 0.9f),
          pad.z + between(-3.0f, 3.0f),
          false
        );
      } else if (pick < 0.82f && !scapeStems.empty()) {
        const auto& st = scapeStems[(size_t)(rand01() * scapeStems.size()) % scapeStems.size()];
        float t = between(0.5f, 0.94f);
        spawnPearl(st.x + st.bend * t * t, st.baseY - st.height * t, st.z, false);
      } else {
        const auto& cp = scapeCarpet[(size_t)(rand01() * scapeCarpet.size()) % scapeCarpet.size()];
        spawnPearl(cp.x + between(-3.0f, 3.0f), cp.baseY - cp.height * 0.85f, cp.z, false);
      }
    }
  }

  void stepSub(float dt, const char*& cue) {
    using namespace CyberAquariumApp;
    simTime += dt;
    if (tankMode == 0) {
      growPlants(dt);
      for (auto& pl : plants) Plants::step(pl, fish, simTime, dt, 0.0f);
    } else {
      updatePlantedFloraAndPearls(dt);
    }

    const Fish* ray = nullptr;
    for (const auto& f : fish) {
      if (f.kind == FISH_RAY) { ray = &f; break; }
    }

    hand.rippleCooldown = fmaxf(0.0f, hand.rippleCooldown - dt);
    for (auto& g : food) {
      g.age += dt;
      if (g.y >= FLOOR_Y) {
        g.y = FLOOR_Y;
        g.landedAge += dt;
      } else {
        g.y = fminf(FLOOR_Y, g.y + g.sink * dt);
        g.x = clampf(g.x + sinf(simTime * 2.0f + g.phase) * 2.4f * dt, 2.0f, WIDTH - 2.0f);
      }
    }
    food.erase(std::remove_if(food.begin(), food.end(),
                              [](const FoodGrain& g) { return g.landedAge >= 10.0f || g.age >= 90.0f; }),
               food.end());

    for (auto& f : fish) steerFish(f, ray, dt);

    for (auto& f : fish) {
      if (stepEntryFish(f, dt)) {
        continue;
      }
      if ((fishing.state == FISHING_BITING || fishing.state == FISHING_LANDING) && f.id == fishing.biteFishId) {
        continue;
      }
      if (hand.active && f.id == hand.caughtFishId) {
        f.x = hand.x;
        f.y = hand.y;
        f.z = easef(f.z, 0.0f, 8.0f, dt);
        if (f.hasManta) f.manta.z = f.z;
        f.vx = 0.0f;
        f.vy = 0.0f;
        if (SPECIES_TABLE[f.kind].swim.active) {
          f.beat = wrapTau(f.beat + dt * CyberCanvas::TAU * SPECIES_TABLE[f.kind].swim.cadence * 1.8f);
          f.bend = sinf(simTime * 16.0f) * 0.4f;
        }
        continue;
      }

      moveFish(f, dt);

      if (f.bite.active) {
        float prevAge = f.bite.age;
        f.bite.age += dt;
        if (prevAge < SWALLOW_TIME && f.bite.age >= SWALLOW_TIME) {
          f.hunger = fmaxf(0.0f, f.hunger - 0.31f);
          eaten++;
          lastEater = SPECIES_TABLE[f.kind].name;
          if (!cue) cue = "feed";
        }
        if (f.bite.age >= BITE_TIME) f.bite.active = false;
      } else if (!food.empty() && f.kind != FISH_JELLY && f.fright < 0.35f) {
        FoodGrain* meal = findFood(f, mouthPosition(f), 7.0f + 4.0f * f.size);
        if (meal) {
          f.bite = { true, meal->x, meal->y, 0.0f };
          uint32_t mid = meal->id;
          food.erase(std::remove_if(food.begin(), food.end(),
                                    [mid](const FoodGrain& g) { return g.id == mid; }),
                     food.end());
        }
      }
    }

    if (fishing.state == FISHING_WAITING) {
      fishing.waitTime += dt;
      float driftX = sinf(simTime * 1.4f + fishing.driftPhase) * fishing.driftAmp;
      float aimLureX = clampf(fishing.lureTargetX + driftX, 24.0f, WIDTH - 24.0f);
      fishing.lureX = easef(fishing.lureX, aimLureX, 4.0f, dt);
      fishing.x = fishing.lureX;
      float prevLureY = fishing.lureY;
      fishing.lureY = easef(fishing.lureY, fishing.targetY, 4.8f, dt);
      // 抛竿鱼饵首次穿过水面 (y=22) 时激起灵动入水涟漪与小气泡
      if (!fishing.breachedSurface && prevLureY < 22.0f && fishing.lureY >= 22.0f) {
        fishing.breachedSurface = true;
        pulse(fishing.lureX, 22.0f, 24.0f);
        bubbles.push_back({ fishing.lureX, 24.0f, 2.0f, 0.0f, 0.9f, 1.3f, 18.0f, between(-3.0f, 3.0f) });
      }
      bool readyNormal = (fishing.waitTime >= fishing.minBiteWait && fabsf(fishing.lureY - fishing.targetY) < 24.0f);
      bool readyEarly  = (fishing.waitTime >= 0.65f && (fabsf(fishing.lureY - fishing.targetY) < 28.0f || fishing.lureY > 64.0f));
      if (readyNormal || readyEarly) {
        float hitRadius = readyNormal ? 22.0f : 15.0f;
        for (auto& f : fish) {
          if (f.entryTimer > 0.0f || f.entryDelay > 0.0f || f.bite.active || f.fright >= 0.4f || f.id == hand.caughtFishId) continue;
          Vec3 m = mouthPosition(f);
          if (hypotf(m[0] - fishing.lureX, m[1] - fishing.lureY) < hitRadius) {
            fishing.state = FISHING_BITING;
            fishing.biteFishId = f.id;
            fishing.biteTimer = 3.8f;
            fishing.splashTimer = 0.0f;
            pulse(fishing.lureX, fishing.lureY, 32.0f);
            pulse(mixf(fishing.rodX, fishing.lureX, 0.25f), 22.0f, 20.0f);
            fishToastText = nullptr;
            modeToastTimer = 0.0f;
            cue = "catch";
            break;
          }
        }
      }
    } else if (fishing.state == FISHING_BITING) {
      Fish* bf = findFishById(fishing.biteFishId);
      if (!bf) {
        fishing.state = FISHING_IDLE;
        fishing.biteFishId = 0;
        toolMode = TOOL_FEED;
      } else {
        float tugX = sinf(simTime * 15.0f) * 3.8f;
        float bob = sinf(simTime * 20.0f) * 4.2f;
        fishing.lureX = easef(fishing.lureX, fishing.lureTargetX + tugX, 5.5f, dt);
        fishing.x = fishing.lureX;
        // 咬钩期间鱼身活力挣扎摆尾，浮漂周期激起拉扯水波
        const SpeciesSpec& sp = SPECIES_TABLE[bf->kind];
        if (bf->hasManta) {
          bf->manta.phase = wrapTau(bf->manta.phase + dt * 7.2f);
          bf->manta.effort = 1.05f;
          bf->manta.pitch = easef(bf->manta.pitch, -0.22f + sinf(simTime * 12.0f) * 0.12f, 6.0f, dt);
          bf->manta.z = easef(bf->manta.z, 2.0f, 8.0f, dt);
          bf->z = bf->manta.z;
        } else if (sp.swim.active) {
          bf->beat = wrapTau(bf->beat + dt * CyberCanvas::TAU * sp.swim.cadence * 2.1f);
          bf->bend = sinf(simTime * 22.0f) * 0.52f;
          bf->pitch = easef(bf->pitch, -0.32f + sinf(simTime * 14.0f) * 0.14f, 7.0f, dt);
          bf->roll = cosf(simTime * 17.0f) * 0.18f;
          bf->z = easef(bf->z, 2.0f, 8.0f, dt);
        } else if (bf->kind == FISH_JELLY) {
          bf->beat = wrapTau(bf->beat + dt * 9.0f);
          bf->bell = 0.45f + 0.4f * sinf(bf->beat);
          bf->z = easef(bf->z, 2.0f, 8.0f, dt);
        } else {
          bf->stride += dt * 15.0f;
          bf->roll = sinf(simTime * 18.0f) * 0.18f;
          bf->z = easef(bf->z, 2.0f, 8.0f, dt);
        }
        Vec3 m = mouthPosition(*bf);
        float k = fminf(1.0f, dt * 14.0f);
        bf->x += (fishing.lureX - m[0]) * k;
        bf->y += (fishing.lureY + bob - m[1]) * k;

        fishing.splashTimer += dt;
        if (fishing.splashTimer >= 0.52f) {
          fishing.splashTimer = 0.0f;
          pulse(mixf(fishing.rodX, fishing.lureX, 0.25f), 23.0f, 18.0f);
        }
        fishing.biteTimer -= dt;
        if (fishing.biteTimer <= 0.0f) {
          // 超时未敲击提竿：动物脱钩逃跑，鱼钩平滑收回水面
          bf->fright = 1.0f;
          bf->fleeX = (rand01() < 0.5f) ? -1.0f : 1.0f;
          bf->fleeY = -0.35f;
          fishing.state = FISHING_RETRACTING;
          fishing.biteFishId = 0;
          fishing.biteTimer = 0.0f;
          fishing.animTime = 0.0f;
          fishing.animDuration = 0.34f;
          fishing.startLureX = fishing.lureX;
          fishing.startLureY = fishing.lureY;
          fishing.breachedSurface = false;
          toolMode = TOOL_FEED;
          pulse(fishing.lureX, fishing.lureY, 24.0f);
          fishToastText = nullptr;
          modeToastTimer = 0.0f;
          cue = "reel";
        }
      }
    } else if (fishing.state == FISHING_LANDING) {
      Fish* bf = findFishById(fishing.biteFishId);
      if (!bf) {
        fishing.state = FISHING_IDLE;
        fishing.biteFishId = 0;
      } else {
        fishing.animTime += dt;
        float u = clampf(fishing.animTime / fmaxf(0.15f, fishing.animDuration), 0.0f, 1.0f);
        // 前段水阻蓄力绷线，中后段丝滑加速破水飞出顶部
        float sY = u * u * (2.15f - 1.15f * u);
        float sX = u * u * (3.0f - 2.0f * u);
        float wriggleX = sinf(u * 22.0f) * (1.0f - u * 0.65f) * 4.2f;
        fishing.lureX = clampf(mixf(fishing.startLureX, fishing.rodX, sX) + wriggleX, 18.0f, WIDTH - 18.0f);
        fishing.lureY = mixf(fishing.startLureY, -32.0f, sY);
        fishing.x = fishing.lureX;

        const SpeciesSpec& sp = SPECIES_TABLE[bf->kind];
        float sideYaw = (bf->facing >= 0.0f) ? 0.0f : CyberCanvas::PI_F;
        if (bf->hasManta) {
          bf->manta.yaw = ((bf->facing >= 0.0f) ? 0.08f : (CyberCanvas::PI_F - 0.08f)) + sinf(simTime * 16.0f) * 0.14f;
          bf->manta.pitch = easef(bf->manta.pitch, -0.78f, 10.0f, dt);
          bf->manta.roll = sinf(simTime * 17.0f) * 0.22f;
          bf->manta.phase = wrapTau(bf->manta.phase + dt * 10.8f);
          bf->manta.effort = 1.15f;
          bf->manta.z = easef(bf->manta.z, 4.0f, 12.0f, dt);
          bf->z = bf->manta.z;
        } else if (sp.swim.active) {
          bf->yaw = angleDelta(sideYaw + sinf(simTime * 24.0f) * 0.20f, 0.0f);
          bf->pitch = easef(bf->pitch, -1.04f, 11.5f, dt); // 鱼头顺着绷紧的鱼线昂起
          bf->roll = cosf(simTime * 21.0f) * 0.22f;
          bf->bend = sinf(simTime * 28.0f) * 0.72f;        // 鲜活S形摆尾挣扎
          bf->beat = wrapTau(bf->beat + dt * CyberCanvas::TAU * 5.4f);
          if (bf->kind == FISH_PUFFER) bf->inflate = easef(bf->inflate, 0.85f, 7.5f, dt);
          if (bf->hasStride) bf->stride += dt * 18.0f;
          bf->z = easef(bf->z, 4.0f, 12.0f, dt);
        } else if (bf->kind == FISH_JELLY) {
          bf->beat = wrapTau(bf->beat + dt * 12.0f);
          bf->bell = 0.5f + 0.45f * sinf(bf->beat);
          bf->trailStretch = easef(bf->trailStretch, 4.8f, 10.0f, dt);
          bf->trailX = easef(bf->trailX, sinf(simTime * 16.0f) * 4.2f, 9.0f, dt);
          bf->z = easef(bf->z, 4.0f, 12.0f, dt);
        } else {
          bf->stride += dt * 22.0f;
          bf->roll = sinf(simTime * 22.0f) * 0.24f;
          bf->yaw = sinf(simTime * 17.0f) * 0.32f;
          bf->z = easef(bf->z, 4.0f, 12.0f, dt);
        }
        // 鱼嘴在3D空间精准咬合鱼钩尖端同步飞升
        Vec3 m = mouthPosition(*bf);
        bf->x += (fishing.lureX - m[0]);
        bf->y += (fishing.lureY - m[1]);

        // 水下上升气泡尾迹
        if (fishing.lureY > 24.0f) {
          fishing.splashTimer += dt;
          if (fishing.splashTimer >= 0.09f) {
            fishing.splashTimer = 0.0f;
            bubbles.push_back({
              fishing.lureX + between(-3.5f, 3.5f),
              fishing.lureY + 4.0f,
              4.0f, 0.0f, between(0.9f, 1.4f), between(1.2f, 1.8f), between(24.0f, 34.0f), between(-4.0f, 4.0f)
            });
          }
        }
        // 破水瞬间：激起双层水面大浪花与飞溅微泡！
        if (!fishing.breachedSurface && fishing.lureY <= 22.0f) {
          fishing.breachedSurface = true;
          pulse(fishing.lureX, 22.0f, 46.0f);
          pulse(fishing.lureX + 2.5f, 22.0f, 24.0f);
          for (int bi = 0; bi < 4; bi++) {
            bubbles.push_back({
              fishing.lureX + between(-8.0f, 8.0f),
              23.0f + between(0.0f, 5.0f),
              4.0f, 0.0f, between(0.7f, 1.2f), between(1.1f, 1.7f), between(16.0f, 26.0f), between(-9.0f, 9.0f)
            });
          }
        }
        // 鱼身完全飞出顶部边框后干净移除，并触发新鱼从侧面丝滑游入！
        if (u >= 1.0f) {
          const char* spName = sp.name;
          uint32_t cid = bf->id;
          float caughtRodX = fishing.rodX;
          fish.erase(std::remove_if(fish.begin(), fish.end(),
                                    [cid](const Fish& f) { return f.id == cid; }),
                     fish.end());
          fishing.caughtCount++;
          fishing.lastCaught = spName;
          fishing.state = FISHING_IDLE;
          fishing.biteFishId = 0;
          spawnIncomingFish(caughtRodX, false);
        }
      }
    } else if (fishing.state == FISHING_RETRACTING) {
      fishing.animTime += dt;
      float u = clampf(fishing.animTime / fmaxf(0.12f, fishing.animDuration), 0.0f, 1.0f);
      float s = u * (2.0f - u);
      fishing.lureX = mixf(fishing.startLureX, fishing.rodX, s);
      fishing.lureY = mixf(fishing.startLureY, -10.0f, u * u * (2.2f - 1.2f * u));
      fishing.x = fishing.lureX;
      if (!fishing.breachedSurface && fishing.lureY <= 22.0f) {
        fishing.breachedSurface = true;
        pulse(fishing.lureX, 22.0f, 18.0f);
      }
      if (u >= 1.0f) {
        fishing.state = FISHING_IDLE;
        fishing.biteFishId = 0;
      }
    }

    for (auto& r : ripples) r.age += dt;
    ripples.erase(std::remove_if(ripples.begin(), ripples.end(),
                                 [](const Ripple& r) { return r.age >= 0.88f; }),
                  ripples.end());
    updateBubbles(dt);
  }

  const char* step(const HostInput& in) {
    using namespace CyberAquariumApp;
    float dt = clampf(in.dt, 0.001f, 0.1f);
    const char* cue = pendingCue;
    pendingCue = nullptr;

    if (modeToastTimer > 0.0f) modeToastTimer = fmaxf(0.0f, modeToastTimer - dt);
    if (tankBadgeTimer > 0.0f) tankBadgeTimer = fmaxf(0.0f, tankBadgeTimer - dt);
    if (fabsf(tankSlide) > 0.2f) {
      tankSlide *= expf(-dt * 18.0f);
    } else {
      tankSlide = 0.0f;
    }

    // Zero out all IMU camera tilt & particle drift inside aquarium (left/right tilt switches tanks via HostRuntime)
    tiltX = 0.0f;
    tiltY = 0.0f;
    camYaw = 0.0f;
    camPitch = 0.0f;
    camRoll = 0.0f;

    if (toolMode == TOOL_FEED) {
      cursorX = WIDTH * 0.5f;
      cursorY = 26.0f;
    } else if (toolMode == TOOL_ROD && fishing.state != FISHING_IDLE) {
      float subRoll = clampf(in.rollDeg, -14.0f, 14.0f);
      float targetCursorX = clampf(fishing.baseRodX + subRoll * 4.5f, 28.0f, WIDTH - 28.0f);
      cursorX = easef(cursorX, targetCursorX, 9.0f, dt);
      steerLine(cursorX);
    } else {
      float subRoll = clampf(in.rollDeg, -14.0f, 14.0f);
      float targetCursorX = clampf(160.0f + subRoll * 6.5f, 24.0f, 296.0f);
      float targetCursorY = clampf(120.0f + in.pitchDeg * 2.6f, 30.0f, 208.0f);
      cursorX = easef(cursorX, targetCursorX, 9.0f, dt);
      cursorY = easef(cursorY, targetCursorY, 9.0f, dt);
      if (toolMode == TOOL_HAND) moveHand(cursorX, cursorY);
    }

    castForce = fmaxf(castForce * expf(-dt * 2.5f), in.motionEnergy);

    // Fixed 1/60s simulation accumulator (1:1 browser physics parity)
    constexpr float FIXED_DT = 1.0f / 60.0f;
    stepAccum += dt;
    int subSteps = 0;
    while (stepAccum >= FIXED_DT && subSteps < 6) {
      stepSub(FIXED_DT, cue);
      stepAccum -= FIXED_DT;
      subSteps++;
    }
    if (subSteps == 0 && stepAccum > 0.002f) {
      stepSub(stepAccum, cue);
      stepAccum = 0.0f;
    }

    return cue;
  }

  // ===== 3D Fish & Tank Rendering =====
  struct ProjectedPath {
    Canvas2D& ctx;
    const AquariumScene& scene;
    const Holo3D::Camera& cam;
    const CyberAquariumApp::Fish& fish;
    float sx = 0, sy = 0, ss = 0;

    void remember(float x, float y, float side) { sx = x; sy = y; ss = side; }

    void moveTo(float x, float y, float side = 0.0f) {
      ProjPt p = scene.projectSwimmerPt(cam, fish, x, y, side);
      ctx.moveTo(p.x, p.y);
      remember(x, y, side);
    }

    void lineTo(float x, float y, float side = 0.0f) {
      ProjPt p = scene.projectSwimmerPt(cam, fish, x, y, side);
      ctx.lineTo(p.x, p.y);
      remember(x, y, side);
    }

    void quadraticCurveTo(float x1, float y1, float x, float y, float controlSide = 0.0f, float side = 0.0f) {
      constexpr int STEPS = 12;
      for (int i = 1; i <= STEPS; i++) {
        float t = (float)i / (float)STEPS;
        float u = 1.0f - t;
        float a = u * u, b = 2.0f * t * u, c = t * t;
        ProjPt p = scene.projectSwimmerPt(
          cam, fish,
          a * sx + b * x1 + c * x,
          a * sy + b * y1 + c * y,
          a * ss + b * controlSide + c * side
        );
        ctx.lineTo(p.x, p.y);
      }
      remember(x, y, side);
    }

    void bezierCurveTo(float x1, float y1, float x2, float y2, float x, float y) {
      constexpr int STEPS = 14;
      for (int i = 1; i <= STEPS; i++) {
        float t = (float)i / (float)STEPS;
        float u = 1.0f - t;
        float a = u * u * u, b = 3.0f * u * u * t, c = 3.0f * u * t * t, d = t * t * t;
        ProjPt p = scene.projectSwimmerPt(
          cam, fish,
          a * sx + b * x1 + c * x2 + d * x,
          a * sy + b * y1 + c * y2 + d * y,
          a * ss
        );
        ctx.lineTo(p.x, p.y);
      }
      remember(x, y, 0.0f);
    }
  };

  struct StepResult { float travel, lift; };
  static inline StepResult footstep(float distance, float offset, float stepLength, float lift) {
    float cycle = distance / stepLength + offset;
    float phase = cycle - floorf(cycle);
    if (phase < 0.64f) return { stepLength * (0.32f - phase), 0.0f };
    float swing = (phase - 0.64f) / 0.36f;
    return { stepLength * (0.64f * swing - 0.32f), sinf(CyberCanvas::PI_F * swing) * lift };
  }

  template <typename LineFn>
  static inline void drawFin(LineFn&& line, const char* color, float tail, float reach, float span, float root = -12.0f) {
    line(color, 0.97f, [&](ProjectedPath& p) {
      p.moveTo(root, tail * 0.22f);
      p.bezierCurveTo(root - 4.0f, tail * 0.42f - 3.0f, -reach + 4.0f, tail - span, -reach, tail - span);
      p.quadraticCurveTo(-reach + 5.0f, tail, -reach, tail + span);
      p.bezierCurveTo(-reach + 3.0f, tail + span, root - 3.0f, tail * 0.45f + 4.0f, root, tail * 0.22f);
    }, 1.0f);
  }

  static inline bool getPectoralSpec(CyberAquariumApp::FishKind kind, float out[4]) {
    using namespace CyberAquariumApp;
    switch (kind) {
      case FISH_TETRA:    out[0]=4.0f; out[1]= 1.4f; out[2]=4.8f; out[3]=2.8f; return true;
      case FISH_TANG:     out[0]=6.0f; out[1]= 0.0f; out[2]=9.0f; out[3]=6.0f; return true;
      case FISH_PUFFER:   out[0]=4.5f; out[1]= 0.3f; out[2]=6.8f; out[3]=5.6f; return true;
      case FISH_CLOWN:    out[0]=5.4f; out[1]= 1.0f; out[2]=6.2f; out[3]=4.9f; return true;
      case FISH_SEAHORSE: out[0]=0.0f; out[1]=-9.2f; out[2]=4.6f; out[3]=4.7f; return true;
      case FISH_BETTA:    out[0]=5.0f; out[1]= 2.0f; out[2]=5.6f; out[3]=4.2f; return true;
      case FISH_ALTUM:      out[0]=4.5f; out[1]= 1.5f; out[2]= 5.2f; out[3]=3.8f; return true;
      case FISH_BLACKTAIL:  out[0]=4.8f; out[1]= 1.6f; out[2]= 4.8f; out[3]=3.6f; return true;
      case FISH_SHARK:      out[0]= 9.8f; out[1]= 2.8f; out[2]=16.0f; out[3]= 9.8f; return true;
      case FISH_WHALESHARK: out[0]=10.2f; out[1]= 3.2f; out[2]=17.2f; out[3]=10.6f; return true;
      case FISH_HAMMERHEAD: out[0]= 9.2f; out[1]= 2.6f; out[2]=15.2f; out[3]= 9.4f; return true;
      case FISH_WHALE:      out[0]=12.2f; out[1]= 4.8f; out[2]=22.0f; out[3]=11.4f; return true;
      case FISH_TUNA:       out[0]= 7.2f; out[1]= 2.0f; out[2]=10.8f; out[3]= 5.2f; return true;
      default: return false;
    }
  }

  template <typename LineFn>
  static inline void drawPectoral(const AquariumScene& scene, Canvas2D& ctx, const Holo3D::Camera& cam,
                                  LineFn&& line, const CyberAquariumApp::Fish& f, float side, float brightness) {
    using namespace CyberAquariumApp;
    float spec[4];
    if (!getPectoralSpec(f.kind, spec)) return;
    float px = spec[0], py = spec[1], length = spec[2], span = spec[3];
    const SpeciesSpec& sp = SPECIES_TABLE[f.kind];
    float root = side * sp.swim.width * (1.0f + f.inflate * 0.32f);
    float angle = f.beat + side * ((f.kind == FISH_CLOWN) ? 0.8f : 0.31f) + f.bend * side;
    if (isPelagicCruiserKind(f.kind)) {
      // 巨型蓝鲸/鲨鱼专属：丝绸般柔韧的后掠弧形翼状胸鳍，带相位滞后波浪轻摆！
      float sweep = (f.kind == FISH_WHALE) ? 0.24f : 0.26f;
      float flexWave = sinf(f.beat - 0.95f + side * 0.25f) * f.effort;
      float out = span * (0.58f + 0.28f * sinf(angle));
      float tip = px - length * (0.80f + 0.16f * cosf(angle));
      float dip = py + span * (0.38f + 0.30f * flexWave);
      float backRoot = px - ((f.kind == FISH_WHALE) ? 7.8f : 5.8f);
      std::vector<ProjPt> finPts = {
        scene.projectSwimmerPt(cam, f, px + 2.8f, py - 0.8f, root * 0.98f),
        scene.projectSwimmerPt(cam, f, px - length * 0.26f, py + span * (sweep * 0.6f) + flexWave * 0.8f, root + side * out * 0.34f),
        scene.projectSwimmerPt(cam, f, px - length * 0.58f, mixf(py, dip, 0.58f) + flexWave * 1.6f, root + side * out * 0.72f),
        scene.projectSwimmerPt(cam, f, tip, dip + flexWave * 2.2f, root + side * out),
        scene.projectSwimmerPt(cam, f, tip + length * 0.32f, mixf(dip, py, 0.45f) + flexWave * 0.9f, root + side * out * 0.56f),
        scene.projectSwimmerPt(cam, f, backRoot, py + 0.8f, root * 0.94f)
      };
      ctx.beginPath();
      traceBSpline(ctx, finPts, true);
      ctx.fillStyle = "#04111b";
      ctx.globalAlpha = clampf(0.88f * brightness, 0.0f, 1.0f);
      ctx.fill();
      ctx.globalAlpha = 1.0f;
      fastAquaStroke(ctx, sp.colors[0], 0.88f, [&](Canvas2D& p) { traceBSpline(p, finPts, true); }, brightness);
      return;
    }
    float out = span * (0.54f + 0.39f * sinf(angle));
    float tip = px - length * (0.72f + 0.26f * cosf(angle));
    float dip = py + span * (0.56f + 0.48f * cosf(angle));
    line(sp.colors[1], 0.75f, [&](ProjectedPath& p) {
      p.moveTo(px, py, root);
      p.quadraticCurveTo(tip + 1.8f, dip - 2.6f, tip, dip, root + side * out * 0.54f, root + side * out);
      p.quadraticCurveTo(tip + 2.3f, dip + 2.2f, px, py, root + side * out * 0.81f, root);
    }, brightness);
  }

  // Catmull-Rom 13 stations × 16 ring angles smooth 3D fish body (eliminating polygonal back creases)
  void drawFishBody(Canvas2D& ctx, const Holo3D::Camera& cam, const CyberAquariumApp::Fish& f) const {
    using namespace CyberAquariumApp;
    static const float P_TETRA[5][3]  = {{-12,1.0f,0.9f},{-7,3.5f,1.8f},{1,4.4f,2.6f},{9,3.4f,2.1f},{17,0.6f,0.6f}};
    static const float P_TANG[6][3]   = {{-12,1.4f,1.6f},{-7,7.2f,3.1f},{1,10.0f,4.9f},{10,7.5f,3.8f},{15,3.4f,2.3f},{20,0.7f,0.7f}};
    static const float P_CLOWN[5][3]  = {{-12,1.5f,1.5f},{-7,5.9f,3.1f},{2,7.7f,4.2f},{12,6.1f,3.6f},{17.5f,2.5f,1.3f}};
    static const float P_BETTA[5][3]  = {{-11,1.2f,0.8f},{-6,4.1f,2.5f},{2,5.7f,3.2f},{10,4.3f,2.2f},{17,0.8f,0.7f}};
    static const float P_SHRIMP[5][3] = {{-3,2.8f,2.0f},{1,3.7f,3.1f},{6,4.3f,3.4f},{10,2.8f,2.2f},{12,0.7f,0.6f}};
    static const float P_ALTUM[6][3]  = {{-9.5f,1.4f,0.6f},{-4.5f,9.2f,1.3f},{2.0f,13.4f,1.8f},{8.0f,8.2f,1.6f},{12.5f,3.2f,1.0f},{16.0f,0.5f,0.4f}};
    static const float P_BLACKTAIL[5][3] = {{-11.5f,1.3f,1.2f},{-6.0f,4.2f,2.6f},{1.5f,5.2f,3.4f},{9.5f,3.9f,2.6f},{16.8f,0.7f,0.7f}};
    static const float P_SHARK[6][3]      = {{-22.5f,1.2f,1.1f},{-12.5f,3.4f,2.8f},{-1.0f,6.0f,4.5f},{10.0f,5.7f,4.3f},{19.8f,3.5f,2.9f},{28.5f,0.6f,0.8f}};
    static const float P_WHALESHARK[6][3] = {{-22.0f,1.4f,1.3f},{-12.0f,4.0f,3.6f},{-1.0f,6.4f,5.6f},{10.5f,6.2f,6.0f},{20.5f,4.6f,5.8f},{27.5f,2.0f,5.2f}};
    static const float P_HAMMERHEAD[6][3] = {{-22.0f,1.2f,1.0f},{-12.5f,3.1f,2.5f},{-1.0f,5.4f,4.0f},{10.0f,5.1f,3.8f},{18.8f,3.1f,2.6f},{24.8f,1.1f,1.8f}};
    static const float P_WHALE[7][3]      = {{-30.5f,1.8f,1.5f},{-19.0f,4.5f,3.6f},{-7.0f,7.7f,6.2f},{4.5f,9.2f,7.8f},{16.0f,8.8f,7.8f},{26.5f,6.0f,6.2f},{34.5f,1.9f,3.4f}};
    static const float P_TUNA[6][3]       = {{-17.5f,1.0f,0.9f},{-10.2f,3.4f,2.4f},{-1.5f,6.4f,4.2f},{7.8f,6.6f,4.4f},{15.8f,4.0f,2.8f},{22.2f,0.6f,0.9f}};

    // 对蓝鲸、鲨鱼与金枪鱼使用 15 截面 Catmull-Rom 脊柱贴合 + B 样条平滑包络，彻底告别生硬折线多边形！
    if (isPelagicCruiserKind(f.kind)) {
      const float (*ctrl)[3] = P_SHARK;
      int nCtrl = 6;
      if      (f.kind == FISH_WHALESHARK) { ctrl = P_WHALESHARK; nCtrl = 6; }
      else if (f.kind == FISH_HAMMERHEAD) { ctrl = P_HAMMERHEAD; nCtrl = 6; }
      else if (f.kind == FISH_WHALE)      { ctrl = P_WHALE;      nCtrl = 7; }
      else if (f.kind == FISH_TUNA)       { ctrl = P_TUNA;       nCtrl = 6; }
      constexpr int GN = 15;
      float gprof[GN][3];
      sampleSmoothProfile(ctrl, nCtrl, GN, gprof);

      std::vector<ProjPt> outline;
      outline.reserve(GN * 2);
      std::vector<Holo3D::RibSeg> ribs;
      // 背脊曲线 (尾 -> 头)
      for (int s = 0; s < GN; s++) {
        outline.push_back(projectSwimmerPt(cam, f, gprof[s][0], -gprof[s][1], 0.0f));
      }
      // 腹线曲线 (头 -> 尾)
      for (int s = GN - 1; s >= 0; s--) {
        outline.push_back(projectSwimmerPt(cam, f, gprof[s][0], gprof[s][1], 0.0f));
      }
      // 3 道远近深度拆分柔和肋线（沿曲面优雅弯曲，强化 220px 巨物 3D 体积感）
      for (int s : { 4, 7, 10 }) {
        std::vector<ProjPt> ring;
        ring.reserve(9);
        for (int ai = 0; ai <= 8; ai++) {
          int k = ai & 7;
          static constexpr float COS8[8] = { 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f };
          static constexpr float SIN8[8] = { 0.0f, 0.70710678f, 1.0f,  0.70710678f,  0.0f, -0.70710678f, -1.0f, -0.70710678f };
          ring.push_back(projectSwimmerPt(cam, f, gprof[s][0], gprof[s][1] * COS8[k], gprof[s][2] * SIN8[k]));
        }
        Holo3D::ribSections(ring, projectSwimmerPt(cam, f, gprof[s][0], 0.0f, 0.0f), ribs);
      }
      const SpeciesSpec& sp = SPECIES_TABLE[f.kind];
      drawVolumetricCoat(ctx, outline, sp.colors[0], (f.kind == FISH_WHALE) ? "#030f1a" : "#05121b", 1.0f, &ribs, sp.colors[0], true);
      return;
    }

    constexpr int N_ST = 9;
    constexpr int N_RING = 8;
    static constexpr float COS8[8] = { 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f };
    static constexpr float SIN8[8] = { 0.0f, 0.70710678f, 1.0f,  0.70710678f,  0.0f, -0.70710678f, -1.0f, -0.70710678f };
    float prof[N_ST][3];

    if (f.kind == FISH_PUFFER) {
      for (int i = 0; i < N_ST; i++) {
        float t = ((float)i - 4.0f) / 4.0f;
        float dep = sqrtf(fmaxf(0.0f, 1.0f - t * t));
        prof[i][0] = t * (12.0f + 7.0f * f.inflate);
        prof[i][1] = 0.5f + dep * (9.0f + 8.0f * f.inflate);
        prof[i][2] = 0.5f + dep * (6.5f + 9.8f * f.inflate);
      }
    } else {
      const float (*ctrl)[3] = P_TETRA;
      int nCtrl = 5;
      if      (f.kind == FISH_TANG)       { ctrl = P_TANG;       nCtrl = 6; }
      else if (f.kind == FISH_CLOWN)      { ctrl = P_CLOWN;      nCtrl = 5; }
      else if (f.kind == FISH_BETTA)      { ctrl = P_BETTA;      nCtrl = 5; }
      else if (f.kind == FISH_SHRIMP)     { ctrl = P_SHRIMP;     nCtrl = 5; }
      else if (f.kind == FISH_ALTUM)      { ctrl = P_ALTUM;      nCtrl = 6; }
      else if (f.kind == FISH_BLACKTAIL)  { ctrl = P_BLACKTAIL;  nCtrl = 5; }
      else if (f.kind == FISH_SHARK)      { ctrl = P_SHARK;      nCtrl = 6; }
      else if (f.kind == FISH_WHALESHARK) { ctrl = P_WHALESHARK; nCtrl = 6; }
      else if (f.kind == FISH_HAMMERHEAD) { ctrl = P_HAMMERHEAD; nCtrl = 6; }
      else if (f.kind == FISH_WHALE)      { ctrl = P_WHALE;      nCtrl = 7; }
      sampleSmoothProfile(ctrl, nCtrl, N_ST, prof);
    }

    float yOff = (f.kind == FISH_SHRIMP) ? -4.0f : 0.0f;
    std::vector<ProjPt> allPts;
    allPts.reserve(N_ST * N_RING);
    std::vector<Holo3D::RibSeg> ribs;

    const bool dualRibs = isOceanGiantKind(f.kind);
    for (int s = 0; s < N_ST; s++) {
      bool wantRib = dualRibs ? (s == 3 || s == 5) : (s == N_ST / 2);
      if (wantRib) {
        std::vector<ProjPt> ring;
        ring.reserve(N_RING + 1);
        for (int ai = 0; ai <= N_RING; ai++) {
          int k = ai & 7;
          ProjPt pt = projectSwimmerPt(cam, f, prof[s][0], prof[s][1] * COS8[k] + yOff, prof[s][2] * SIN8[k]);
          if (ai < N_RING) allPts.push_back(pt);
          ring.push_back(pt);
        }
        Holo3D::ribSections(ring, projectSwimmerPt(cam, f, prof[s][0], yOff, 0.0f), ribs);
      } else {
        for (int ai = 0; ai < N_RING; ai++) {
          allPts.push_back(projectSwimmerPt(cam, f, prof[s][0], prof[s][1] * COS8[ai] + yOff, prof[s][2] * SIN8[ai]));
        }
      }
    }

    std::vector<ProjPt> hull = Holo3D::boundary(allPts);
    const SpeciesSpec& sp = SPECIES_TABLE[f.kind];
    const char* bodyEdge = f.isCherryShrimp ? "#ff5e7e" : sp.colors[0];
    const char* bodyFill = (f.kind == FISH_PUFFER) ? "#19110a" : (f.isCherryShrimp ? "#210710" : "#07131a");
    drawVolumetricCoat(ctx, hull, bodyEdge, bodyFill, 1.0f, &ribs, bodyEdge);
  }

  // Jellyfish with 6×16 dome, 17-point near/far bell rim arcs, and 16-node quadratic B-spline tentacles
  void drawJelly(Canvas2D& ctx, const Holo3D::Camera& cam, const CyberAquariumApp::Fish& f) const {
    using namespace CyberAquariumApp;
    const char* const* colors = SPECIES_TABLE[f.kind].colors;
    const char* edge = colors[0];
    const char* tentacles = colors[1];
    const char* ribsCol = colors[2];

    float rim = 15.8f - f.bell * 5.4f;
    float rise = 11.0f + f.bell * 6.0f;
    auto toward = [&](float angle) { return sinf(angle + f.yaw); };
    auto domePoint = [&](float angle, float t) -> ProjPt {
      float radius = sinf(t * CyberCanvas::PI_F * 0.5f) * rim;
      return projectSwimmerPt(
        cam, f,
        cosf(angle) * radius + f.trailX * 0.24f * (1.0f - t),
        3.5f - rise * cosf(t * CyberCanvas::PI_F * 0.5f) + f.bell * cosf(angle * 6.0f) * t * 0.7f,
        sinf(angle) * radius * 0.83f + f.trailZ * 0.24f * (1.0f - t)
      );
    };

    auto drawArms = [&](bool nearPass) {
      for (int aIdx = 0; aIdx < 5; aIdx++) {
        float angle = (float)aIdx * CyberCanvas::TAU / 5.0f;
        if ((toward(angle) >= 0.0f) != nearPass) continue;
        float length = 25.0f + 4.0f * cosf((float)aIdx * 2.3f);
        float dist = rim * 0.76f;
        std::vector<ProjPt> verts;
        verts.reserve(9);
        for (int i = 0; i < 9; i++) {
          float t = (float)i / 8.0f;
          float ph = f.beat - angle - t * 5.5f;
          float spread = dist + t * (1.8f + 4.8f * sinf(ph));
          verts.push_back(projectSwimmerPt(
            cam, f,
            cosf(angle) * spread + t * t * f.trailX,
            3.5f + t * (length + f.trailStretch + 2.5f * t * cosf(ph)),
            sinf(angle) * spread + t * t * f.trailZ
          ));
        }
        fastAquaStroke(ctx, nearPass ? tentacles : ribsCol, nearPass ? 0.76f : 0.60f,
                       [&](Canvas2D& p) { traceBSpline(p, verts, false); },
                       nearPass ? 0.91f : 0.49f);
      }
    };

    drawArms(false);

    static constexpr float DOME_TS[4] = { 0.0f, 0.35f, 0.72f, 1.0f };
    std::vector<ProjPt> domePts;
    domePts.reserve(40);
    for (float t : DOME_TS) {
      for (int i = 0; i < 10; i++) {
        domePts.push_back(domePoint((float)i * CyberCanvas::TAU / 10.0f, t));
      }
    }
    drawVolumetricCoat(ctx, Holo3D::boundary(domePts), edge, "#28133c", 0.69f);

    for (int i = 0; i < 6; i++) {
      float angle = (float)i * CyberCanvas::TAU / 6.0f;
      float tw = toward(angle);
      if (tw < -0.1f) continue;
      std::vector<ProjPt> arcPts;
      arcPts.reserve(6);
      for (int k = 0; k < 6; k++) arcPts.push_back(domePoint(angle, (float)k / 5.0f));
      fastAquaStroke(ctx, ribsCol, 0.60f, [&](Canvas2D& p) { Holo3D::trace(p, arcPts, false); }, 0.24f + 0.29f * tw);
    }

    for (int pass = 0; pass < 2; pass++) {
      bool isNear = (pass == 1);
      float start = -f.yaw + (isNear ? 0.0f : CyberCanvas::PI_F);
      std::vector<ProjPt> rimArc;
      rimArc.reserve(17);
      for (int i = 0; i <= 16; i++) {
        rimArc.push_back(domePoint(start + CyberCanvas::PI_F * (float)i / 16.0f, 1.0f));
      }
      aquaStroke(ctx, edge, isNear ? 0.87f : 0.68f,
                 [&](Canvas2D& p) { Holo3D::trace(p, rimArc, false); },
                 isNear ? 0.95f : 0.39f);
    }

    drawArms(true);
  }

  // Seahorse with 20-point quadratic B-spline S-body, 12-seg dorsal fin, 19-seg curling tail & 7-pt ridges
  template <typename LineFn, typename EyeFn>
  void drawSeahorse(Canvas2D& ctx, const Holo3D::Camera& cam, const CyberAquariumApp::Fish& f,
                    LineFn&& line, EyeFn&& eye, float nearSide) const {
    using namespace CyberAquariumApp;
    const char* const* colors = SPECIES_TABLE[f.kind].colors;
    const char* edge = colors[0];
    const char* fins = colors[1];
    const char* detail = colors[2];
    float wrap = f.perch;

    line(fins, 0.81f, [&](ProjectedPath& path) {
      path.moveTo(-4.0f, -7.0f);
      for (int i = 0; i <= 12; i++) {
        float t = (float)i / 12.0f;
        float spread = sinf(CyberCanvas::PI_F * t);
        float wave = sinf(f.beat - t * 6.6f) * spread * (1.0f - wrap * 0.83f);
        path.lineTo(-4.0f - spread * (5.6f + wave), -7.0f + t * 15.0f, wave * 4.0f);
      }
    }, 0.93f);

    float sway = (1.0f - wrap) * sinf(f.beat * 0.22f + f.phase) * 2.3f;
    std::vector<ProjPt> tailPts;
    tailPts.reserve(11);
    for (int i = 0; i < 11; i++) {
      float t = (float)i / 10.0f;
      float angle = t * (5.15f + wrap * 2.55f) - 0.46f;
      float radius = 7.5f - t * (4.2f + wrap * 2.3f);
      tailPts.push_back(projectSwimmerPt(
        cam, f,
        -2.0f + cosf(angle) * radius * (1.0f - wrap * 0.17f),
        17.0f + sinf(angle) * radius,
        t * (sway - wrap * 5.0f)
      ));
    }
    fastAquaStroke(ctx, edge, 1.35f * f.size, [&](Canvas2D& p) {
      Holo3D::trace(p, tailPts, false);
    }, 0.88f);

    static constexpr float SNOUT[3][4] = {
      { 4.9f, -11.5f, 2.60f, 2.4f },
      {10.6f,  -9.7f, 1.65f, 1.3f },
      {14.2f,  -9.5f, 1.25f, 0.9f },
    };
    std::vector<ProjPt> headPts;
    headPts.reserve(36);
    for (int s = 0; s < 3; s++) {
      for (int i = 0; i < 12; i++) {
        float a = (float)i * CyberCanvas::TAU / 12.0f;
        headPts.push_back(projectSwimmerPt(cam, f, SNOUT[s][0], SNOUT[s][1] + SNOUT[s][2] * cosf(a), SNOUT[s][3] * sinf(a)));
      }
    }
    std::vector<ProjPt> headHull = Holo3D::boundary(headPts);
    if (sinf(f.yaw) < 0.0f) drawVolumetricCoat(ctx, headHull, edge, "#26140e");

    static constexpr float HORSE_PROF[10][4] = {
      {  0.0f, -21.0f, 1.20f, 1.0f }, {  0.8f, -18.0f, 4.80f, 2.7f },
      {  0.9f, -14.0f, 5.60f, 3.5f }, { -1.6f,  -9.5f, 3.10f, 2.5f },
      { -0.6f,  -5.4f, 3.40f, 2.7f }, {  0.9f,  -1.0f, 5.60f, 4.0f },
      {  1.6f,   4.0f, 5.50f, 3.8f }, {  2.0f,   8.0f, 4.50f, 2.8f },
      {  3.1f,  12.0f, 2.50f, 1.5f }, {  3.6f,  14.0f, 1.15f, 0.9f },
    };
    std::vector<ProjPt> leftSide(10), rightSide(10);
    for (int s = 0; s < 10; s++) {
      ProjPt minP = projectSwimmerPt(cam, f, HORSE_PROF[s][0] + HORSE_PROF[s][2], HORSE_PROF[s][1], 0.0f);
      ProjPt maxP = minP;
      for (int i = 1; i < 16; i++) {
        float a = (float)i * CyberCanvas::TAU / 16.0f;
        ProjPt pt = projectSwimmerPt(cam, f, HORSE_PROF[s][0] + HORSE_PROF[s][2] * cosf(a),
                                     HORSE_PROF[s][1], HORSE_PROF[s][3] * sinf(a));
        if (pt.x < minP.x) minP = pt;
        if (pt.x > maxP.x) maxP = pt;
      }
      leftSide[s] = minP;
      rightSide[9 - s] = maxP;
    }
    std::vector<ProjPt> bodyOutline;
    bodyOutline.reserve(20);
    bodyOutline.insert(bodyOutline.end(), leftSide.begin(), leftSide.end());
    bodyOutline.insert(bodyOutline.end(), rightSide.begin(), rightSide.end());
    drawVolumetricCoat(ctx, bodyOutline, edge, "#25150f", 1.0f, nullptr, nullptr, true);

    float ridgeBaseAngle = CyberCanvas::PI_F * 0.5f - f.yaw * nearSide;
    for (int s = 4; s < 9; s++) {
      std::vector<ProjPt> ridge;
      ridge.reserve(7);
      for (int i = 0; i < 7; i++) {
        float a = ridgeBaseAngle + ((float)i / 6.0f - 0.5f) * 1.75f;
        ridge.push_back(projectSwimmerPt(cam, f, HORSE_PROF[s][0] + HORSE_PROF[s][2] * cosf(a),
                                         HORSE_PROF[s][1], nearSide * HORSE_PROF[s][3] * sinf(a)));
      }
      aquaStroke(ctx, detail, 0.56f, [&](Canvas2D& p) { Holo3D::trace(p, ridge, false); }, 0.71f);
    }

    if (sinf(f.yaw) >= 0.0f) drawVolumetricCoat(ctx, headHull, edge, "#26140e");
    eye(2.1f, -15.4f, 1.05f, detail);
  }

  // Crab with 6×16 smooth oval carapace, 16-angle dorsal ring, 8 depth-split legs & claws
  void drawCrab(Canvas2D& ctx, const Holo3D::Camera& cam, const CyberAquariumApp::Fish& f) const {
    using namespace CyberAquariumApp;
    const char* const* colors = SPECIES_TABLE[f.kind].colors;
    const char* edge = colors[0];
    const char* clawColor = colors[1];
    const char* tips = colors[2];

    auto isNear = [&](float lx, float lz) {
      return (sinf(f.yaw) * lx + cosf(f.yaw) * lz) >= 0.0f;
    };
    float lift = 4.5f * clampf(hypotf(f.vx, f.vz) / 5.0f, 0.0f, 1.0f);

    auto drawLegs = [&](bool visible) {
      for (int sIdx = 0; sIdx < 2; sIdx++) {
        float side = (sIdx == 0) ? -1.0f : 1.0f;
        for (int i = 0; i < 4; i++) {
          float lz = 5.1f - (float)i * 4.1f;
          if (isNear(side * 9.0f, lz) != visible) continue;
          float ph = (float)i * 0.49f + (side > 0.0f ? 0.5f : 0.0f);
          StepResult step = footstep(f.stride, ph, 13.5f, lift);
          std::vector<ProjPt> pts = {
            projectSwimmerPt(cam, f, side * 8.9f, -3.8f, lz),
            projectSwimmerPt(cam, f, side * (13.6f + (float)i * 1.05f) + step.travel * 0.32f, -2.4f - step.lift * 0.56f, lz * 1.5f),
            projectSwimmerPt(cam, f, side * (15.3f + (float)i * 1.38f) + step.travel, 5.2f - step.lift, lz * 2.0f - 1.0f),
          };
          aquaStroke(ctx, edge, visible ? 0.87f : 0.68f,
                     [&](Canvas2D& p) { Holo3D::trace(p, pts, false); },
                     visible ? 0.92f : 0.44f);
        }
      }
    };

    auto drawClaws = [&](bool visible) {
      for (int sIdx = 0; sIdx < 2; sIdx++) {
        float side = (sIdx == 0) ? -1.0f : 1.0f;
        if (isNear(side * 14.0f, 10.0f) != visible) continue;
        float pinch = sinf(simTime * 2.5f + side + f.phase) * 1.1f;
        std::vector<ProjPt> arm = {
          projectSwimmerPt(cam, f, side * 8.0f,  -4.0f,  5.0f),
          projectSwimmerPt(cam, f, side * 12.0f, -8.0f,  8.0f),
          projectSwimmerPt(cam, f, side * 15.3f, -8.5f, 12.0f),
        };
        aquaStroke(ctx, clawColor, 0.96f, [&](Canvas2D& p) { Holo3D::trace(p, arm, false); }, visible ? 1.0f : 0.62f);

        std::vector<ProjPt> pincer = {
          projectSwimmerPt(cam, f, side * 15.0f, -8.5f,           11.0f),
          projectSwimmerPt(cam, f, side * 14.4f, -12.0f,          14.0f),
          projectSwimmerPt(cam, f, side * 15.2f, -16.0f - pinch,  18.0f),
          projectSwimmerPt(cam, f, side * 17.9f, -12.8f,          16.5f),
          projectSwimmerPt(cam, f, side * 21.0f, -15.0f + pinch,  17.0f),
          projectSwimmerPt(cam, f, side * 21.6f, -10.7f,          14.0f),
          projectSwimmerPt(cam, f, side * 18.9f, -8.0f,           12.0f),
        };
        aquaStroke(ctx, clawColor, 0.86f, [&](Canvas2D& p) { Holo3D::trace(p, pincer, true); }, visible ? 1.0f : 0.58f);
      }
    };

    drawLegs(false);
    drawClaws(false);

    static constexpr float LEVELS[6] = { -1.0f, -0.65f, -0.32f, 0.23f, 0.69f, 1.0f };
    std::vector<ProjPt> shellPts;
    shellPts.reserve(96);
    for (float lv : LEVELS) {
      float rad = sqrtf(fmaxf(0.0f, 1.0f - lv * lv));
      for (int i = 0; i < 16; i++) {
        float a = (float)i * CyberCanvas::TAU / 16.0f;
        shellPts.push_back(projectSwimmerPt(cam, f, cosf(a) * 11.5f * rad, lv * 5.6f - 4.4f, sinf(a) * 8.5f * rad));
      }
    }
    drawVolumetricCoat(ctx, Holo3D::boundary(shellPts), edge, "#24101b");

    std::vector<ProjPt> backRing;
    backRing.reserve(16);
    for (int i = 0; i < 16; i++) {
      float a = (float)i * CyberCanvas::TAU / 16.0f;
      backRing.push_back(projectSwimmerPt(cam, f, cosf(a) * 8.1f, -7.0f, sinf(a) * 5.8f));
    }
    aquaStroke(ctx, tips, 0.58f, [&](Canvas2D& p) { Holo3D::trace(p, backRing, true); }, 0.53f);

    drawLegs(true);
    drawClaws(true);

    for (int sIdx = 0; sIdx < 2; sIdx++) {
      float side = (sIdx == 0) ? -1.0f : 1.0f;
      float br = isNear(side * 4.5f, 9.0f) ? 1.0f : 0.55f;
      ProjPt s0 = projectSwimmerPt(cam, f, side * 3.3f, -6.1f, 5.5f);
      ProjPt s1 = projectSwimmerPt(cam, f, side * 4.8f, -10.8f, 8.4f);
      aquaStroke(ctx, edge, 0.75f, [&](Canvas2D& p) { p.moveTo(s0.x, s0.y); p.lineTo(s1.x, s1.y); }, br);
      aquaPoint(ctx, s1.x, s1.y, 0.95f * f.size, tips, br);
    }
  }

  void drawAnimal(Canvas2D& ctx, const Holo3D::Camera& cam, const CyberAquariumApp::Fish& f) const {
    HoloBioAccel::BioPose bp;
    bp.camCx        = cam.s.cx;
    bp.kind         = (int)f.kind;
    bp.x            = f.x;
    bp.y            = f.y;
    bp.z            = f.z;
    bp.size         = f.size;
    bp.yaw          = f.yaw;
    bp.pitch        = f.pitch;
    bp.roll         = f.roll;
    bp.beat         = f.beat;
    bp.effort       = f.effort;
    bp.bend         = f.bend;
    bp.inflate      = f.inflate;
    bp.perch        = f.perch;
    bp.stride       = f.stride;
    bp.vx           = f.vx;
    bp.vz           = f.vz;
    bp.bell         = f.bell;
    bp.trailX       = f.trailX;
    bp.trailZ       = f.trailZ;
    bp.trailStretch = f.trailStretch;
    bp.tailEscape   = f.tailEscape;
    bp.phase        = f.phase;
    bp.isCherry     = f.isCherryShrimp;
    bp.hasManta     = f.hasManta;
    if (f.hasManta) {
      bp.mYaw      = f.manta.yaw;
      bp.mPitch    = f.manta.pitch;
      bp.mRoll     = f.manta.roll;
      bp.mZ        = f.manta.z;
      bp.mPhase    = f.manta.phase;
      bp.mEffort   = f.manta.effort;
      bp.mTurnBias = f.manta.turnBias;
    }
    bp.biteActive = false; // render() calls drawBite() separately in C++
    HoloBioAccel::drawBioAnimal(ctx, bp, simTime);
  }

  void drawAnimalLegacyUnused(Canvas2D& ctx, const Holo3D::Camera& cam, const CyberAquariumApp::Fish& f) const {
    using namespace CyberAquariumApp;
    if (f.hasManta) {
      Manta::draw(ctx, cam, f);
      return;
    }
    if (f.kind == FISH_JELLY) {
      drawJelly(ctx, cam, f);
      return;
    }
    if (f.kind == FISH_CRAB) {
      drawCrab(ctx, cam, f);
      return;
    }

    const SpeciesSpec& sp = SPECIES_TABLE[f.kind];
    static const char* CHERRY_COLORS[3] = { "#ff5e7e", "#ffc2d1", "#ffe8ef" };
    const char* const* colors = f.isCherryShrimp ? CHERRY_COLORS : sp.colors;
    float profile = cosf(f.yaw);
    float front = sinf(f.yaw);
    float scale = f.size * depthScale(f.z);

    auto line = [&](const char* col, float weight, auto&& traceFn, float brightness = 1.0f) {
      fastAquaStroke(ctx, col, weight * 1.05f, [&](Canvas2D& c) {
        ProjectedPath pp{ c, *this, cam, f };
        traceFn(pp);
      }, brightness);
    };
    auto dot = [&](float lx, float ly, float radius, const char* col, float side = 0.0f, float opacity = 1.0f) {
      ProjPt pt = projectSwimmerPt(cam, f, lx, ly, side);
      aquaPoint(ctx, pt.x, pt.y, radius * scale, col, opacity);
    };
    auto eye = [&](float lx, float ly, float radius, const char* col) {
      float frontalLight = (f.kind == FISH_SEAHORSE) ? 0.49f : 0.31f;
      for (int sIdx = 0; sIdx < 2; sIdx++) {
        float side = (sIdx == 0) ? -1.0f : 1.0f;
        float vis = clampf((frontalLight + side * profile * 0.77f) * (1.0f + fminf(0.0f, front) * 0.94f), 0.0f, 1.0f);
        if (vis > 0.025f) dot(lx, ly, radius, col, sp.swim.width * 0.76f * side, vis);
      }
    };

    float nearSide = (profile < 0.0f) ? -1.0f : 1.0f;
    float depthAbs = fabsf(profile);
    float pecDummy[4];
    bool hasPec = getPectoralSpec(f.kind, pecDummy);

    if (hasPec) drawPectoral(*this, ctx, cam, line, f, -nearSide, 0.36f - depthAbs * 0.18f);

    if (f.kind == FISH_SEAHORSE) {
      drawSeahorse(ctx, cam, f, line, eye, nearSide);
    } else {
      float tail = cosf(f.beat - 3.1f) * f.effort * sp.swim.body * ((f.kind == FISH_BETTA) ? 0.60f : 0.33f);
      auto shell = [&]() { drawFishBody(ctx, cam, f); };

      if (f.kind == FISH_TETRA) {
        drawFin(line, colors[1], tail, 23.0f, 4.2f);
        shell();
        line(colors[2], 0.72f, [&](ProjectedPath& p) {
          p.moveTo(8.0f, 0.0f); p.quadraticCurveTo(-1.0f, 1.8f, -11.0f, tail * 0.22f + 0.6f);
          p.moveTo(-3.0f, 2.0f); p.quadraticCurveTo(-5.0f, 7.0f, -8.0f, 5.0f);
        });
        eye(11.0f, -1.1f, 1.0f, "#efffff");
      } else if (f.kind == FISH_BLACKTAIL) {
        // 立体溪流黑尾大勾：饱满 3D 纺锤鱼身 + 立体背/腹鳍 + 标志性黑色尾钩 + 银青高光脊线
        line("#a6ecff", 0.78f, [&](ProjectedPath& p) {
          p.moveTo(-10.5f, -1.6f);
          p.quadraticCurveTo(-15.8f, -4.0f + tail * 0.6f, -20.2f, -6.4f + tail);
          p.lineTo(-14.2f, tail * 0.45f);
          p.moveTo(4.0f, -4.8f);
          p.quadraticCurveTo(-1.2f, -9.6f, -6.2f, -6.8f + tail * 0.35f);
          p.lineTo(-3.8f, -3.6f);
          p.moveTo(-1.5f, 4.4f);
          p.quadraticCurveTo(-5.0f, 8.2f, -8.5f, 5.4f + tail * 0.25f);
        }, 0.92f);
        // Signature curved black tail-hook band
        line("#04080d", 2.6f, [&](ProjectedPath& p) {
          p.moveTo(-5.2f, 0.5f);
          p.quadraticCurveTo(-11.5f, 1.0f + tail * 0.45f, -19.8f, 6.2f + tail);
        }, 0.98f);
        line("#7ad8f2", 0.68f, [&](ProjectedPath& p) {
          p.moveTo(-10.5f, 1.6f);
          p.quadraticCurveTo(-15.2f, 4.0f + tail * 0.6f, -20.2f, 6.4f + tail);
          p.lineTo(-14.2f, tail * 0.45f);
        }, 0.82f);
        shell();
        // 3D volumetric dorsal sheen + crisp lateral silver-gold ridge + gill arc
        line("#ffffff", 0.70f, [&](ProjectedPath& p) {
          p.moveTo(9.5f, -2.8f, nearSide * 2.2f);
          p.quadraticCurveTo(1.5f, -3.6f, -6.5f, -1.6f, nearSide * 2.6f, nearSide * 1.5f);
        }, 0.72f);
        line(colors[2], 0.72f, [&](ProjectedPath& p) {
          p.moveTo(9.0f, -0.6f, nearSide * 2.8f);
          p.quadraticCurveTo(1.0f, -0.8f, -6.8f, 0.4f, nearSide * 3.1f, nearSide * 1.8f);
          // Subtle 3D gill curve
          p.moveTo(8.2f, -2.6f, nearSide * 2.4f);
          p.quadraticCurveTo(6.8f, 0.2f, 7.8f, 2.8f, nearSide * 2.7f, nearSide * 2.1f);
        }, 0.80f);
        eye(11.8f, -1.2f, 1.05f, "#ffffff");
      } else if (f.kind == FISH_TANG) {
        drawFin(line, colors[1], tail, 23.0f, 6.0f);
        shell();
        line(colors[2], 0.78f, [&](ProjectedPath& p) {
          p.moveTo(10.0f, -5.0f); p.bezierCurveTo(2.0f, -11.0f, -8.0f, -3.0f, -7.0f, 1.0f);
          p.bezierCurveTo(-2.0f, 5.0f, 5.0f, -2.0f, 4.0f, 2.0f);
          p.quadraticCurveTo(3.0f, 7.0f, -1.0f, 6.0f);
          p.moveTo(2.0f, 0.0f); p.quadraticCurveTo(0.0f, 3.0f, -4.0f, 4.0f);
        });
        line(colors[1], 0.63f, [&](ProjectedPath& p) {
          p.moveTo(-8.0f, -6.0f); p.quadraticCurveTo(-4.0f, -10.0f, 1.0f, -10.0f);
          p.moveTo(-8.0f, 5.0f);  p.quadraticCurveTo(-5.0f, 8.0f, 1.0f, 8.0f);
        }, 0.78f);
        eye(13.0f, -2.5f, 1.13f, "#eeffff");
      } else if (f.kind == FISH_PUFFER) {
        float rx = 12.0f + 7.0f * f.inflate;
        float ry = 9.0f + 8.0f * f.inflate;
        drawFin(line, colors[1], tail, rx + 9.0f, 4.5f, -rx);
        line(colors[1], 0.72f, [&](ProjectedPath& p) {
          for (int sIdx = 0; sIdx < 2; sIdx++) {
            float side = (sIdx == 0) ? -1.0f : 1.0f;
            p.moveTo(-rx * 0.26f, side * ry * 0.90f);
            for (int i = 1; i <= 5; i++) {
              float angle = f.beat - (float)i * 0.63f + side * 0.78f;
              float sweep = sinf((float)i * CyberCanvas::PI_F / 6.0f);
              p.lineTo(-rx * 0.26f - (float)i * 1.32f, side * (ry * 0.88f + 2.8f * sweep), sinf(angle) * 4.7f * sweep);
            }
            p.lineTo(-rx * 0.77f, side * ry * 0.66f);
          }
        }, 0.86f);
        shell();
        line(colors[2], 0.79f, [&](ProjectedPath& p) {
          for (int i = 0; i < 10; i++) {
            float angle = (float)i * CyberCanvas::TAU / 10.0f;
            float dx = cosf(angle), dy = sinf(angle);
            p.moveTo(dx * (rx - 2.0f), dy * (ry - 1.5f));
            p.lineTo(dx * (rx + f.inflate * 4.0f), dy * (ry + f.inflate * 4.0f));
          }
          p.moveTo(rx - 3.0f, 2.0f); p.quadraticCurveTo(rx - 1.0f, 4.0f, rx - 0.5f, 2.0f);
          p.moveTo(-1.0f, -0.5f);    p.quadraticCurveTo(-6.0f, 2.0f, -1.0f, 4.0f);
        });
        eye(rx * 0.52f, -ry * 0.30f, 1.23f, "#fff7ce");
        dot(-5.0f, -3.5f, 0.68f, colors[1]);
        dot(-3.0f,  5.0f, 0.64f, colors[1]);
        dot( 2.0f, -5.0f, 0.68f, colors[1]);
      } else if (f.kind == FISH_CLOWN) {
        drawFin(line, colors[2], tail, 21.0f, 6.0f);
        shell();
        line(colors[1], 1.0f, [&](ProjectedPath& p) {
          p.moveTo(8.0f, -7.0f);   p.quadraticCurveTo(4.0f, 0.0f, 8.0f, 7.0f);
          p.moveTo(5.6f, -8.0f);   p.quadraticCurveTo(1.3f, 1.0f, 5.3f, 8.1f);
          p.moveTo(-4.0f, -6.0f);  p.quadraticCurveTo(-8.0f, 0.0f, -5.0f, 5.8f);
          p.moveTo(-6.4f, -5.0f);  p.quadraticCurveTo(-10.0f, 0.0f, -7.0f, 4.5f);
        });
        eye(12.8f, -2.0f, 1.05f, "#fff4dc");
      } else if (f.kind == FISH_BETTA) {
        for (int sIdx = 0; sIdx < 2; sIdx++) {
          float side = (sIdx == 0) ? -1.0f : 1.0f;
          float reach = (side == -1.0f) ? 8.0f : 10.5f;
          line(colors[2], 0.85f, [&](ProjectedPath& p) {
            p.moveTo(5.0f, side * 4.3f);
            for (int i = 0; i <= 10; i++) {
              float along = (float)i / 10.0f;
              float rip = sinf(f.beat - along * 4.3f + side * 0.48f);
              p.lineTo(5.0f - along * 15.6f,
                       side * (4.7f + sinf(along * CyberCanvas::PI_F * 0.85f) * reach + rip * 1.6f),
                       rip * along * 4.5f);
            }
            p.lineTo(-10.0f, side * 1.8f);
          }, 0.85f);
        }
        line(colors[1], 1.07f, [&](ProjectedPath& p) {
          p.moveTo(-9.0f, 0.0f);
          p.quadraticCurveTo(-19.0f, -12.0f + tail, -29.0f, -11.0f + tail);
          p.bezierCurveTo(-26.0f, -4.0f + tail, -30.0f, -1.0f + tail, -26.0f, 3.0f + tail);
          p.quadraticCurveTo(-29.0f, 7.0f + tail, -27.0f, 12.0f + tail);
          p.quadraticCurveTo(-18.0f, 11.0f + tail, -9.0f, 0.0f);
        });
        line(colors[2], 0.67f, [&](ProjectedPath& p) {
          for (int i = -2; i <= 2; i++) {
            p.moveTo(-9.0f, 0.0f);
            p.quadraticCurveTo(-19.0f, tail * 0.46f + (float)i * 2.0f, -27.0f, tail + (float)i * 4.6f);
          }
        }, 0.83f);
        shell();
        eye(11.2f, -2.0f, 1.1f, "#e9fffc");
      } else if (f.kind == FISH_ALTUM) {
        // 精致埃及神仙鱼（贴合实拍比例）：修长收窄的背臀帆鳍 + 朝前自然垂落的细长腹鳍("细细的腿") + 标志性三道纵纹
        float finSway = tail * 0.45f;
        // Sleek, refined dorsal & anal sail-fins (compact and elegant, not oversized)
        line(colors[1], 0.80f, [&](ProjectedPath& p) {
          // Swept-back dorsal blade
          p.moveTo(4.0f, -9.8f);
          p.bezierCurveTo(0.8f, -18.5f, -5.0f, -24.5f, -12.0f, -24.0f + finSway);
          p.quadraticCurveTo(-8.2f, -14.5f, -7.5f, -2.8f);
          // Refined swept-back anal blade
          p.moveTo(1.2f, 9.6f);
          p.bezierCurveTo(-1.5f, 17.5f, -6.2f, 22.8f, -12.2f, 22.0f + finSway);
          p.quadraticCurveTo(-8.2f, 13.5f, -7.5f, 2.8f);
        }, 0.88f);
        // Subtle translucent fin rays
        line(colors[0], 0.42f, [&](ProjectedPath& p) {
          p.moveTo(1.5f, -10.5f);
          p.quadraticCurveTo(-2.5f, -17.5f, -8.5f, -21.0f + finSway * 0.7f);
          p.moveTo(-1.0f, 10.0f);
          p.quadraticCurveTo(-4.2f, 16.5f, -9.0f, 19.5f + finSway * 0.7f);
        }, 0.42f);
        // Crisp compact fan/lyre caudal fin
        line(colors[0], 0.68f, [&](ProjectedPath& p) {
          p.moveTo(-8.5f, -1.6f);
          p.quadraticCurveTo(-13.5f, -4.5f + tail * 0.55f, -17.8f, -6.8f + tail);
          p.quadraticCurveTo(-13.2f, tail * 0.35f, -17.8f, 6.8f + tail);
          p.quadraticCurveTo(-13.5f, 4.5f + tail * 0.55f, -8.5f, 1.6f);
        }, 0.78f);
        shell();
        // Signature 3 Altum vertical bands (warm copper-bronze)
        line(colors[2], 0.90f, [&](ProjectedPath& p) {
          p.moveTo(10.6f, -5.0f, nearSide * 1.1f);
          p.quadraticCurveTo(9.6f, 0.0f, 10.0f, 5.2f, nearSide * 1.2f, nearSide * 1.1f);
          p.moveTo(3.6f, -12.0f, nearSide * 1.6f);
          p.quadraticCurveTo(2.4f, 0.0f, 2.8f, 11.6f, nearSide * 1.7f, nearSide * 1.6f);
          p.moveTo(-2.8f, -9.6f, nearSide * 1.4f);
          p.quadraticCurveTo(-3.8f, 0.0f, -3.2f, 9.2f, nearSide * 1.4f, nearSide * 1.3f);
        }, 0.92f);
        // Two slender luminous pelvic feelers ("细细的腿") hanging downward & slightly FORWARD like real Altum!
        line("#c8f0ff", 0.54f, [&](ProjectedPath& p) {
          p.moveTo(7.4f, 7.2f, nearSide * 0.8f);
          p.bezierCurveTo(6.8f, 14.5f, 6.0f, 20.5f, 4.4f, 26.8f + finSway * 0.5f);
          p.moveTo(6.2f, 7.6f, -nearSide * 0.8f);
          p.bezierCurveTo(5.2f, 14.2f, 3.8f, 19.8f, 1.8f, 25.2f + finSway * 0.5f);
        }, 0.95f);
        eye(11.4f, -1.8f, 1.05f, "#ff7852");
      } else if (f.kind == FISH_SHRIMP) {
        float curl = sinf(CyberCanvas::PI_F * fminf(1.0f, f.tailEscape / 0.52f)) * 1.22f;
        float floating = clampf((FLOOR_Y - 8.0f - f.y) / 9.0f, 0.0f, 1.0f);
        float segX[6], segY[6];
        segX[0] = -1.0f; segY[0] = -0.7f;
        for (int i = 1; i <= 5; i++) {
          float angle = 0.08f + (float)i * 0.14f + curl * (float)i * 0.39f +
                        floating * 0.09f * sinf(f.beat - (float)i * 0.6f);
          segX[i] = segX[i - 1] - 3.25f * cosf(angle);
          segY[i] = segY[i - 1] + 3.25f * sinf(angle);
        }
        float tipX = segX[5], tipY = segY[5], lastX = segX[4], lastY = segY[4];
        float stepLift = 2.8f * clampf(fabsf(f.vx) / 4.0f, 0.0f, 1.0f);

        float walkAlpha = 0.94f - floating * 0.70f;
        if (walkAlpha > 0.03f) {
          line(colors[2], 0.76f, [&](ProjectedPath& p) {
            for (int i = 0; i < 5; i++) {
              StepResult step = footstep(f.stride, (float)i * 0.29f + (nearSide > 0.0f ? 0.5f : 0.0f), 6.8f, stepLift);
              float lx = 7.0f - (float)i * 1.8f;
              p.moveTo(lx, 2.0f, -nearSide);
              p.lineTo(lx + 1.4f + step.travel * 0.4f, 6.5f - step.lift * 0.62f, -nearSide * 2.2f);
              p.lineTo(lx - 1.0f + step.travel, 9.0f - step.lift, -nearSide * 3.0f);
            }
          }, walkAlpha);
        }

        line(colors[0], 1.03f, [&](ProjectedPath& p) {
          p.moveTo(segX[0], segY[0] + 3.0f);
          for (int i = 1; i <= 5; i++) p.lineTo(segX[i], segY[i] + 3.0f - (float)i * 0.34f);
          p.lineTo(tipX + (tipX - lastX) * 1.2f, tipY + (tipY - lastY) * 1.2f + 3.2f,  2.0f + curl);
          p.lineTo(tipX + (tipX - lastX) * 1.5f, tipY + (tipY - lastY) * 1.2f - 2.0f, -2.0f - curl);
          for (int i = 5; i >= 0; i--) p.lineTo(segX[i], segY[i] - 3.8f + (float)i * 0.48f);
        });

        shell();

        float antSides[2] = { -nearSide, nearSide };
        for (int sIdx = 0; sIdx < 2; sIdx++) {
          float side = antSides[sIdx];
          line(colors[1], 0.67f, [&](ProjectedPath& p) {
            p.moveTo(9.0f, -5.8f, side * 1.6f);
            p.quadraticCurveTo(20.0f, -13.0f + side * 3.0f,
                               28.0f, -6.0f + side * 3.0f + sinf(f.beat + side) * 3.0f + curl * 4.0f,
                               side * 4.0f, side * 7.0f);
          }, (side == nearSide) ? 0.94f : 0.51f);
        }

        line(colors[2], 0.69f, [&](ProjectedPath& p) {
          for (int i = 1; i <= 4; i++) {
            p.moveTo(segX[i], segY[i] - 3.8f + (float)i * 0.48f);
            p.lineTo(segX[i], segY[i] + 2.8f - (float)i * 0.30f);
          }
        });

        if (floating > 0.04f) {
          line(colors[2], 0.75f, [&](ProjectedPath& p) {
            for (int i = 1; i <= 5; i++) {
              float paddle = sinf(f.beat + (float)i * 0.96f);
              p.moveTo(segX[i], segY[i] + 1.9f);
              p.lineTo(segX[i] + paddle * 2.6f, segY[i] + 4.5f, 1.6f);
              p.lineTo(segX[i] - 1.3f + paddle * 3.6f, segY[i] + 6.4f, 2.8f);
            }
          }, floating * 0.90f);
        }

        eye(8.0f, -6.6f, 1.0f, "#fff0cd");
      } else if (f.kind == FISH_SHARK || f.kind == FISH_WHALESHARK || f.kind == FISH_HAMMERHEAD) {
        // 3D 远洋长体鲨鱼家族：大白鲨 (~118px) / 星斑鲸鲨 (~131px) / 双髻锤头鲨 (~108px)
        float finTilt = tail * 0.25f;
        float dorsalH = (f.kind == FISH_HAMMERHEAD) ? 19.2f : ((f.kind == FISH_SHARK) ? 17.6f : 14.5f);
        float tailRootX = (f.kind == FISH_SHARK) ? -21.2f : -20.8f;
        float upperTipX = (f.kind == FISH_SHARK) ? -36.5f : ((f.kind == FISH_WHALESHARK) ? -35.5f : -35.0f);
        float upperTipY = (f.kind == FISH_HAMMERHEAD) ? -17.4f : ((f.kind == FISH_SHARK) ? -15.8f : -14.8f);
        float lowerTipX = (f.kind == FISH_SHARK) ? -32.2f : -30.5f;
        float lowerTipY = (f.kind == FISH_SHARK) ? 10.6f : 9.4f;

        // 1. 柔韧弧形镰刀第一背鳍 + 第二小背鳍 + 腹臀鳍 + B 样条柔性新月尾鳍（随行波柔和摆动）
        std::vector<ProjPt> dorsalPoly = {
          projectSwimmerPt(cam, f,  7.6f, -4.8f, 0.0f),
          projectSwimmerPt(cam, f,  3.2f, -dorsalH * 0.56f, finTilt * 0.24f),
          projectSwimmerPt(cam, f, -3.4f, -dorsalH, finTilt * 0.62f),
          projectSwimmerPt(cam, f, -1.8f, -dorsalH * 0.52f, finTilt * 0.28f),
          projectSwimmerPt(cam, f, -5.0f, -4.2f, 0.0f)
        };
        drawVolumetricCoat(ctx, dorsalPoly, colors[0], "#05111b", 0.96f, nullptr, nullptr, true);

        float tipLag = sinf(f.beat - 3.65f) * f.effort * 3.8f;
        std::vector<ProjPt> caudalPoly = {
          projectSwimmerPt(cam, f, tailRootX + 0.6f, -1.6f, tail * 0.16f),
          projectSwimmerPt(cam, f, tailRootX - 7.8f, upperTipY * 0.56f, tail * 0.62f),
          projectSwimmerPt(cam, f, upperTipX, upperTipY, tail * 1.18f + tipLag),
          projectSwimmerPt(cam, f, tailRootX - 8.4f, -2.2f, tail * 0.72f + tipLag * 0.35f),
          projectSwimmerPt(cam, f, tailRootX - 6.0f,  0.4f, tail * 0.55f),
          projectSwimmerPt(cam, f, lowerTipX, lowerTipY, tail * 0.98f + tipLag * 0.85f),
          projectSwimmerPt(cam, f, tailRootX + 0.6f,  1.6f, tail * 0.16f)
        };
        drawVolumetricCoat(ctx, caudalPoly, colors[0], "#05111b", 0.96f, nullptr, nullptr, true);

        line(colors[1], 0.72f, [&](ProjectedPath& p) {
          // 腹鳍、第二背鳍与臀鳍
          p.moveTo(-4.0f,  4.0f); p.lineTo(-7.8f,  7.6f, nearSide * 1.2f); p.lineTo(-9.0f,  3.2f);
          p.moveTo(-13.8f, -3.0f); p.lineTo(-17.0f, -6.6f, finTilt * 0.42f); p.lineTo(-18.2f, -2.2f);
          p.moveTo(-12.6f,  3.0f); p.lineTo(-16.0f,  6.2f, finTilt * 0.42f); p.lineTo(-17.4f,  2.0f);
        }, 0.85f);

        // 2. 3D 凸包流线型鱼雷躯干壳体 + 远近肋线
        shell();

        // 3. 双髻锤头鲨专属 3D 加宽翼状头锤 (T-Cephalofoil)
        if (f.kind == FISH_HAMMERHEAD) {
          std::vector<ProjPt> hammerPts = {
            projectSwimmerPt(cam, f, 19.6f, -0.4f, -3.0f),
            projectSwimmerPt(cam, f, 21.8f, -0.5f, -9.8f),
            projectSwimmerPt(cam, f, 25.4f, -0.2f, -9.5f),
            projectSwimmerPt(cam, f, 26.6f,  0.1f,  0.0f),
            projectSwimmerPt(cam, f, 25.4f, -0.2f,  9.5f),
            projectSwimmerPt(cam, f, 21.8f, -0.5f,  9.8f),
            projectSwimmerPt(cam, f, 19.6f, -0.4f,  3.0f)
          };
          drawVolumetricCoat(ctx, Holo3D::boundary(hammerPts), colors[0], "#061520", 0.98f);
          dot(23.6f, -0.3f, 0.96f, colors[2], -9.6f, 0.95f);
          dot(23.6f, -0.3f, 0.96f, colors[2],  9.6f, 0.95f);
        }

        // 4. 鲨鱼标志性银白反荫蔽腹线 + 5 道立体鳃裂
        float noseLineX = (f.kind == FISH_SHARK) ? 23.6f : 21.2f;
        line(colors[2], 0.78f, [&](ProjectedPath& p) {
          p.moveTo(noseLineX, 2.2f, nearSide * 1.9f);
          p.quadraticCurveTo(5.0f, 5.2f, -15.8f, 1.9f, nearSide * 3.5f, nearSide * 1.4f);
        }, 0.78f);

        line(colors[1], 0.62f, [&](ProjectedPath& p) {
          for (int g = 0; g < 5; g++) {
            float gx = 15.6f - (float)g * 1.35f;
            float gs = nearSide * (3.9f + (float)g * 0.14f);
            p.moveTo(gx, -1.8f, gs);
            p.quadraticCurveTo(gx - 0.35f, 0.3f, gx + 0.1f, 2.3f, gs * 1.04f, gs * 0.96f);
          }
        }, 0.76f);

        // 5. 星斑鲸鲨专属修长 3D 星空背脊斑点矩阵；大白鲨锐利掠食眼与冷峻吻部折线
        if (f.kind == FISH_WHALESHARK) {
          static constexpr float SPOTS[16][3] = {
            { 21.2f, -3.0f, 4.5f }, { 16.0f, -4.3f, 4.8f }, { 11.8f, -3.9f, 4.9f }, {  6.4f, -4.9f, 4.6f },
            {  1.2f, -4.1f, 4.4f }, { -4.4f, -4.0f, 3.8f }, { -9.4f, -2.7f, 3.2f }, {-14.4f, -2.3f, 2.4f },
            { 19.0f, -0.5f, 5.7f }, { 14.2f, -1.9f, 5.6f }, {  8.8f, -1.3f, 5.6f }, {  3.2f, -1.8f, 5.2f },
            { -2.4f, -0.9f, 4.5f }, { -7.6f, -1.2f, 3.7f }, {-12.6f, -0.4f, 2.9f }, { 23.4f, -1.9f, 4.8f }
          };
          for (int si = 0; si < 16; si++) {
            float sr = (si % 3 == 0) ? 0.54f : 0.44f;
            dot(SPOTS[si][0], SPOTS[si][1], sr, colors[2], nearSide * SPOTS[si][2], (si % 2 == 0) ? 0.86f : 0.68f);
          }
          line(colors[1], 0.56f, [&](ProjectedPath& p) {
            p.moveTo(20.5f, -3.6f, nearSide * 3.1f);
            p.lineTo(-14.5f, -2.0f, nearSide * 1.8f);
          }, 0.62f);
          eye(22.6f, -1.0f, 0.96f, "#fff7d6");
        } else if (f.kind == FISH_SHARK) {
          line(colors[1], 0.64f, [&](ProjectedPath& p) {
            p.moveTo(24.0f, 1.7f, nearSide * 1.5f);
            p.quadraticCurveTo(20.2f, 2.9f, 16.8f, 2.2f, nearSide * 2.2f, nearSide * 2.5f);
          }, 0.82f);
          eye(21.4f, -1.4f, 1.00f, "#e8fcff");
        }
      } else if (f.kind == FISH_WHALE) {
        // 3D 深海蓝鲸 (~220px，占满约 2/3 屏宽！仅从左向右巡航)：贯通全身的丝绸上下波浪 + 柔性相位滞后水平大尾叶 + 弧形小背鳍 + 喉腹褶 + 温柔微笑颌线
        float flukeLag = sinf(f.beat - 3.85f) * f.effort * 4.6f;

        // 1. 靠后的经典蓝鲸柔弧小镰刀背鳍 (B 样条顺滑曲面)
        std::vector<ProjPt> dorsalPoly = {
          projectSwimmerPt(cam, f, -10.5f, -6.2f, 0.0f),
          projectSwimmerPt(cam, f, -13.8f, -10.6f, 0.0f),
          projectSwimmerPt(cam, f, -17.4f, -11.4f, 0.0f),
          projectSwimmerPt(cam, f, -16.2f, -7.2f, 0.0f),
          projectSwimmerPt(cam, f, -19.2f, -5.0f, 0.0f)
        };
        drawVolumetricCoat(ctx, dorsalPoly, colors[0], "#04101c", 0.96f, nullptr, nullptr, true);

        // 2. 宽大柔韧的水平分叉鲸尾 (B 样条 + 额外相位滞后垂直波浪，拍水如丝绸般柔软!)
        std::vector<ProjPt> flukePts = {
          projectSwimmerPt(cam, f, -28.0f, -0.8f,  0.0f),
          projectSwimmerPt(cam, f, -33.0f,  flukeLag * 0.42f, -9.8f),
          projectSwimmerPt(cam, f, -39.2f,  flukeLag * 0.96f + 0.8f, -17.2f),
          projectSwimmerPt(cam, f, -42.2f,  flukeLag * 1.15f + 1.4f, -13.6f),
          projectSwimmerPt(cam, f, -36.6f,  flukeLag * 0.72f + 0.5f, -4.4f),
          projectSwimmerPt(cam, f, -35.0f,  flukeLag * 0.56f + 0.2f,  0.0f),
          projectSwimmerPt(cam, f, -36.6f,  flukeLag * 0.72f + 0.5f,  4.4f),
          projectSwimmerPt(cam, f, -42.2f,  flukeLag * 1.15f + 1.4f,  13.6f),
          projectSwimmerPt(cam, f, -39.2f,  flukeLag * 0.96f + 0.8f,  17.2f),
          projectSwimmerPt(cam, f, -33.0f,  flukeLag * 0.42f,  9.8f)
        };
        drawVolumetricCoat(ctx, flukePts, colors[0], "#04111d", 0.97f, nullptr, nullptr, true);

        // 3. 15 截面脊柱贴合 B 样条巨鲸躯干壳体 + 3 道弯曲远近肋线
        shell();

        // 4. 标志性长弧颌线（温柔巨鲸微笑嘴角）、侧身流线高光带与头顶喷水呼吸孔脊
        line(colors[2], 0.76f, [&](ProjectedPath& p) {
          p.moveTo(33.2f, 2.2f, nearSide * 1.8f);
          p.quadraticCurveTo(25.2f, 3.6f, 16.5f, 2.4f, nearSide * 4.6f, nearSide * 6.4f);
        }, 0.86f);
        line(colors[1], 0.62f, [&](ProjectedPath& p) {
          p.moveTo(31.8f, -3.2f, nearSide * 0.8f);
          p.quadraticCurveTo(24.8f, -6.2f, 17.8f, -7.2f, nearSide * 1.4f, nearSide * 1.0f);
        }, 0.72f);
        line(colors[1], 0.46f, [&](ProjectedPath& p) {
          p.moveTo(16.0f, -2.6f, nearSide * 6.8f);
          p.quadraticCurveTo(0.0f, -4.2f, -21.8f, -1.6f, nearSide * 6.4f, nearSide * 2.5f);
        }, 0.28f);

        // 5. 须鲸标志性纵长喉腹褶（5 道冰蓝银白立体弧纹）
        line(colors[1], 0.54f, [&](ProjectedPath& p) {
          for (int g = 0; g < 5; g++) {
            float gy = 3.6f + (float)g * 1.15f;
            float gz = nearSide * (6.2f - (float)g * 0.62f);
            p.moveTo(27.8f - (float)g * 1.2f, gy * 0.90f, gz * 0.78f);
            p.quadraticCurveTo(13.6f, gy + 1.2f, -1.0f - (float)g * 1.1f, gy * 0.76f, gz * 1.08f, gz * 0.68f);
          }
        }, 0.58f);

        // 6. 柔和蓝鲸云斑（克制不抢戏）与比例真实的沉静小眸（凸显巨物尺度！）
        static constexpr float WHALE_SPOTS[8][3] = {
          { 17.5f, -5.6f, 5.4f }, {  9.2f, -6.6f, 5.8f }, {  1.6f, -6.2f, 5.6f }, { -7.0f, -5.0f, 4.6f },
          { 12.8f, -3.0f, 6.8f }, {  4.8f, -3.4f, 6.9f }, { -3.5f, -2.6f, 6.0f }, {-14.0f, -3.0f, 3.6f }
        };
        for (int wi = 0; wi < 8; wi++) {
          dot(WHALE_SPOTS[wi][0], WHALE_SPOTS[wi][1], 0.36f, colors[2], nearSide * WHALE_SPOTS[wi][2], 0.25f);
        }
        eye(21.4f, 0.5f, 0.48f, "#eefcff");
      } else if (f.kind == FISH_TUNA) {
        // 3D 极速蓝鳍金枪鱼：流线型炮弹躯干 + 锐利分叉新月尾鳍 + 标志性 7 枚金色尾柄小鳍 + 金属银青反光侧线
        float finLag = sinf(f.beat - 2.6f) * f.effort * 3.0f;
        // 1. 标志性窄柄新月高速尾鳍
        std::vector<ProjPt> caudalPts = {
          projectSwimmerPt(cam, f, -16.8f, -1.0f, tail * 0.25f),
          projectSwimmerPt(cam, f, -21.8f, -6.4f, tail * 0.65f + finLag * 0.5f),
          projectSwimmerPt(cam, f, -27.2f, -11.4f, tail * 1.15f + finLag),
          projectSwimmerPt(cam, f, -22.2f, -1.8f, tail * 0.68f),
          projectSwimmerPt(cam, f, -21.4f,  0.2f, tail * 0.55f),
          projectSwimmerPt(cam, f, -22.2f,  2.0f, tail * 0.68f),
          projectSwimmerPt(cam, f, -27.2f,  11.4f, tail * 1.15f + finLag),
          projectSwimmerPt(cam, f, -21.8f,  6.4f, tail * 0.65f + finLag * 0.5f),
          projectSwimmerPt(cam, f, -16.8f,  1.0f, tail * 0.25f)
        };
        drawVolumetricCoat(ctx, caudalPts, colors[2], "#061522", 0.96f, nullptr, nullptr, true);

        // 2. 第一背鳍 + 镰刀第二背鳍/臀鳍 + 金色尾柄小鳍阵列
        line(colors[2], 0.78f, [&](ProjectedPath& p) {
          p.moveTo(6.2f, -5.8f); p.quadraticCurveTo(2.0f, -9.8f, -1.8f, -5.8f);
          p.moveTo(-4.0f, -5.4f); p.lineTo(-6.8f, -11.2f, finLag * 0.28f); p.lineTo(-7.6f, -4.6f);
          p.moveTo(-4.2f,  5.2f); p.lineTo(-7.2f,  10.8f, finLag * 0.28f); p.lineTo(-7.8f,  4.4f);
          for (int fi = 0; fi < 5; fi++) {
            float fx = -9.6f - (float)fi * 1.6f;
            float fy = 3.2f - (float)fi * 0.35f;
            p.moveTo(fx, -fy); p.lineTo(fx - 0.8f, -fy - 1.5f);
            p.moveTo(fx,  fy); p.lineTo(fx - 0.8f,  fy + 1.5f);
          }
        }, 0.90f);

        // 3. 15 截面 B 样条炮弹躯干
        shell();

        // 4. 金属高速银线 + 鳃弧 + 锐利亮眼
        line(colors[1], 0.72f, [&](ProjectedPath& p) {
          p.moveTo(18.0f, 1.4f, nearSide * 2.2f);
          p.quadraticCurveTo(2.0f, 2.8f, -14.2f, 0.8f, nearSide * 4.0f, nearSide * 1.2f);
        }, 0.84f);
        line(colors[0], 0.68f, [&](ProjectedPath& p) {
          p.moveTo(13.2f, -2.6f, nearSide * 3.1f);
          p.quadraticCurveTo(11.4f, 0.4f, 13.4f, 3.0f, nearSide * 3.6f, nearSide * 2.8f);
        }, 0.82f);
        eye(17.2f, -0.9f, 0.92f, "#fff8d6");
      }
    }

    if (hasPec) drawPectoral(*this, ctx, cam, line, f, nearSide, 0.36f + depthAbs * 0.48f);
  }

  void drawBite(Canvas2D& ctx, const Holo3D::Camera& cam, const CyberAquariumApp::Fish& f) const {
    using namespace CyberAquariumApp;
    Vec3 m = mouthPosition(f);
    ProjPt mp = projectSpace(cam, m[0], m[1], m[2]);
    float pull = fminf(1.0f, f.bite.age / SWALLOW_TIME);
    float open = sinf(CyberCanvas::PI_F * pull);
    if (pull < 1.0f) {
      float gx = f.bite.x + (mp.x - f.bite.x) * pull;
      float gy = f.bite.y + (mp.y - f.bite.y) * pull;
      aquaPoint(ctx, gx, gy, 2.6f - pull, "#ffac51", 0.45f);
      aquaPoint(ctx, gx, gy, 1.5f - pull * 0.8f, "#ffdf92", 1.0f);
      aquaStroke(ctx, "#ffe8b0", 0.85f, [&](Canvas2D& p) {
        p.ellipse(mp.x, mp.y, 1.1f + open, 0.5f + open * 2.2f, 0.0f, 0.0f, CyberCanvas::TAU);
      });
    } else {
      float fade = (f.bite.age - SWALLOW_TIME) / (BITE_TIME - SWALLOW_TIME);
      for (int i = 0; i < 3; i++) {
        float angle = f.phase + (float)i * CyberCanvas::TAU / 3.0f;
        float rad = 1.5f + 6.0f * fade;
        aquaPoint(ctx, mp.x + cosf(angle) * rad, mp.y + sinf(angle) * rad, 0.85f, "#ffd48a", 1.0f - fade);
      }
    }
  }

  void drawPlantsAndReef(Canvas2D& ctx, const Holo3D::Camera& cam) const {
    using namespace CyberAquariumApp;
    for (const auto& pl : plants) Plants::draw(ctx, cam, pl);

    ProjPt rf = projectSpace(cam, reefX, reefY, 0.0f);
    float rx = rf.x, ry = rf.y;
    aquaStroke(ctx, "#fc80aa", 0.7f, [&](Canvas2D& p) {
      for (int i = -3; i <= 3; i++) {
        float fi = (float)i;
        float drift = sinf(simTime * 1.6f + fi) * 3.0f;
        float reach = 17.0f - fabsf(fi) * 2.0f;
        p.moveTo(rx + fi * 1.4f, ry + 7.0f);
        p.bezierCurveTo(rx + fi * 2.0f, ry + 1.0f,
                        rx + fi * 4.0f + drift, ry - reach * 0.65f,
                        rx + fi * 4.0f + drift, ry - reach);
      }
    }, 0.56f);

    aquaStroke(ctx, "#36616c", 0.65f, [&](Canvas2D& p) {
      auto gp = [&](float x, float y) { return projectSpace(cam, x, y, 0.0f); };
      ProjPt a0 = gp(17, 226), a1 = gp(29, 222), a2 = gp(43, 226);
      p.moveTo(a0.x, a0.y); p.quadraticCurveTo(a1.x, a1.y, a2.x, a2.y);
      ProjPt b0 = gp(52, 225), b1 = gp(59, 220), b2 = gp(70, 224);
      p.moveTo(b0.x, b0.y); p.quadraticCurveTo(b1.x, b1.y, b2.x, b2.y);
      ProjPt c0 = gp(239, 222), c1 = gp(250, 217), c2 = gp(266, 222);
      p.moveTo(c0.x, c0.y); p.quadraticCurveTo(c1.x, c1.y, c2.x, c2.y);
      ProjPt d0 = gp(270, 227), d1 = gp(290, 222), d2 = gp(307, 229);
      p.moveTo(d0.x, d0.y); p.quadraticCurveTo(d1.x, d1.y, d2.x, d2.y);
    }, 0.57f);
  }

  static inline void traceRoundRectPath(Canvas2D& ctx, float x, float y, float w, float h, float r) {
    float rad = fmaxf(0.0f, fminf(r, fminf(w * 0.5f, h * 0.5f)));
    ctx.beginPath();
    ctx.moveTo(x + rad, y);
    ctx.lineTo(x + w - rad, y);
    ctx.quadraticCurveTo(x + w, y, x + w, y + rad);
    ctx.lineTo(x + w, y + h - rad);
    ctx.quadraticCurveTo(x + w, y + h, x + w - rad, y + h);
    ctx.lineTo(x + rad, y + h);
    ctx.quadraticCurveTo(x, y + h, x, y + h - rad);
    ctx.lineTo(x, y + rad);
    ctx.quadraticCurveTo(x, y, x + rad, y);
    ctx.closePath();
  }

  // Marine Tank Space: strictly pure #000000 black water column (AGENTS.md Rule 3) + subtle dark seabed & depth ripples
  void drawTankSpace(Canvas2D& ctx, const Holo3D::Camera& cam, bool mirror) const {
    using namespace CyberAquariumApp;
    if (ctx.fb) {
      memset(ctx.fb, 0, LCD_W_I * LCD_H_I * sizeof(uint16_t));
    } else {
      ctx.fillStyle = "#000000";
      ctx.fillRect(0.0f, 0.0f, WIDTH, HEIGHT);
    }

    const float back = -82.0f;
    const float left = -84.0f;
    auto ground = [&](float x, float z) { return projectSpace(cam, x, BED_Y, z); };

    // 纯黑全息海底：移除底部灰蓝实心沙底色块，仅保留下方 5 条 3D 发光水底等深波纹线，棱镜悬浮感更纯粹且省像素填充！

    // Foreshortened 3D seabed depth reference ripples
    aquaStroke(ctx, "#234950", 0.34f, [&](Canvas2D& path) {
      static constexpr float ZS[5] = { -76.0f, -54.0f, -30.0f, -8.0f, 19.0f };
      for (float z : ZS) {
        ProjPt p0 = ground(left, z);
        path.moveTo(p0.x, p0.y);
        for (int x = -60; x <= (int)WIDTH + 60; x += 10) {
          float off = sinf((float)x * 0.038f + z * 0.12f + simTime * 0.42f) * 3.4f;
          ProjPt pt = ground((float)x, z + off);
          path.lineTo(pt.x, pt.y);
        }
      }
    }, 0.40f);

    // 22 depth-scaled seabed pebbles
    for (int i = 0; i < 22; i++) {
      float z = back + (float)((i * 19) % 109);
      ProjPt g = ground(9.0f + (float)((i * 61) % ((int)WIDTH - 18)), z);
      aquaPoint(ctx, g.x, g.y, (0.43f + (float)(i % 3) * 0.19f) * depthScale(z), "#386167", 0.33f);
    }
  }

  void drawMarineShadows(Canvas2D& ctx, const Holo3D::Camera& cam) const {
    using namespace CyberAquariumApp;
    for (const auto& animal : fish) {
      float gap = BED_Y - animal.y;
      if (gap > 78.0f) continue;
      float opacity = 0.62f * clampf(1.0f - gap / 85.0f, 0.0f, 1.0f);
      if (opacity < 0.04f) continue;
      float az = animal.hasManta ? animal.manta.z : animal.z;
      ProjPt g = projectSpace(cam, animal.x, BED_Y, az);
      float baseSpan = (animal.kind == FISH_WHALE) ? 26.0f
                     : (isSharkKind(animal.kind) ? 18.0f
                     : (animal.hasManta ? 15.0f : 9.0f));
      float span = animal.size * depthScale(az) * baseSpan;
      ctx.beginPath();
      ctx.ellipse(g.x, g.y, span, span * 0.24f, 0.0f, 0.0f, CyberCanvas::TAU);
      ctx.closePath();
      ctx.fillStyle = "#010508";
      ctx.globalAlpha = opacity;
      ctx.fill();
      ctx.globalAlpha = 1.0f;
    }
  }

  void drawMote(Canvas2D& ctx, const Holo3D::Camera& cam, const CyberAquariumApp::Mote& mote,
                const char* col = "#84c5cc", bool mirror = false) const {
    using namespace CyberAquariumApp;
    float mx = mote.x + sinf(simTime * 0.55f + mote.phase) * 7.0f;
    float my = fmodf(fmodf(mote.y - mote.speed * simTime, HEIGHT) + HEIGHT, HEIGHT);
    float sc = depthScale(mote.z);
    float alpha = (0.20f + sinf(mote.phase + simTime * 0.8f) * 0.1f) * sc;
    if (alpha <= 0.02f) return;
    ProjPt pt = projectSpace(cam, mx, my, mote.z);
    if (ctx.fb) {
      int ix = (int)roundf(pt.x);
      int iy = mirror ? (LCD_H_I - 1 - (int)roundf(pt.y)) : (int)roundf(pt.y);
      if (ix >= 0 && ix < LCD_W_I && iy >= 0 && iy < LCD_H_I) {
        uint16_t c16 = (col[1] == '7') ? CyberCanvas::Color::pack565(123, 224, 184)
                                       : CyberCanvas::Color::pack565(132, 197, 204);
        uint8_t a8 = (uint8_t)clampf(alpha * 255.0f, 0.0f, 255.0f);
        uint16_t* px = ctx.fb + iy * LCD_W_I + ix;
        *px = blend565LE(*px, c16, a8);
      }
      return;
    }
    aquaPoint(ctx, pt.x, pt.y, 0.68f * sc, col, clampf(alpha, 0.0f, 1.0f));
  }

  void drawBubble(Canvas2D& ctx, const Holo3D::Camera& cam, const CyberAquariumApp::Bubble& b) const {
    using namespace CyberAquariumApp;
    ProjPt pt = projectSpace(
      cam,
      b.x + b.drift * b.age + 1.2f * sinf(b.age * 4.0f),
      b.y - b.rise * b.age,
      b.z
    );
    float radius = (b.radius + b.age * 0.26f) * depthScale(b.z);
    float opacity = 0.86f * fminf(1.0f, (b.life - b.age) / 0.55f);
    fastAquaStroke(ctx, "#4dbcff", 0.72f, [&](Canvas2D& path) {
      path.arc(pt.x, pt.y, radius, 0.0f, CyberCanvas::TAU);
    }, opacity);
    aquaPoint(ctx, pt.x - radius * 0.43f, pt.y - radius * 0.49f, 0.4f, "#b5ecff", opacity);
  }

  // ===========================================================================
  // True Holo3D 3D Holographic Planted Aquascape Tank (🌿 森系造景草缸)
  // AGENTS.md Rules 1, 2, 3: pure #000000 black background, Holo3D::Camera +
  // DrawQueue depth sort, 2D convex-hull dark occluding shells (boundary) +
  // radial volume highlights + near/far depth-split ribSections!
  // ===========================================================================
  inline ProjPt mapPlanted3D(const Holo3D::Camera& cam, float x, float yScreen, float z) const {
    ProjPt pt = projectSpace(cam, x, yScreen, z);
    pt.d = z;
    return pt;
  }

  void drawPlantedSoilSpace(Canvas2D& ctx, const Holo3D::Camera& cam, bool mirror) const {
    using namespace CyberAquariumApp;
    if (ctx.fb) {
      memset(ctx.fb, 0, LCD_W_I * LCD_H_I * sizeof(uint16_t));
    } else {
      ctx.fillStyle = "#000000";
      ctx.fillRect(0.0f, 0.0f, WIDTH, HEIGHT);
    }

    static const float bayer4[4][4] = {
      { -0.375f,  0.125f, -0.250f,  0.250f },
      {  0.375f, -0.125f,  0.500f,  0.000f },
      { -0.1875f, 0.3125f,-0.3125f, 0.1875f},
      {  0.4375f,-0.0625f, 0.3125f,-0.1875f}
    };

    const float backZ = -58.0f;
    // Direct 4x4 Bayer contoured dark emerald-peat aquasoil slope fill on pure #000000 black (fast integer LUT)
    if (ctx.fb) {
      static uint16_t soilLut[32][4];
      static bool soilLutInit = false;
      if (!soilLutInit) {
        static const float dRow[4] = { -1.5f, 0.5f, -0.75f, 1.25f };
        for (int ti = 0; ti < 32; ti++) {
          float t = (float)ti / 31.0f;
          for (int di = 0; di < 4; di++) {
            float d = dRow[di];
            uint8_t r8 = (uint8_t)clampf(mixf(4.0f, 11.0f, t) + d, 0.0f, 255.0f);
            uint8_t g8 = (uint8_t)clampf(mixf(14.0f, 33.0f, t) + d, 0.0f, 255.0f);
            uint8_t b8 = (uint8_t)clampf(mixf(11.0f, 25.0f, t) + d, 0.0f, 255.0f);
            soilLut[ti][di] = CyberCanvas::Color::pack565(r8, g8, b8);
          }
        }
        soilLutInit = true;
      }
      int horizonX[LCD_W_I];
      for (int x = 0; x < LCD_W_I; x++) {
        horizonX[x] = (int)mapPlanted3D(cam, (float)x, aquasoilY((float)x, backZ), backZ).y;
      }
      for (int y = 176; y < LCD_H_I; y++) {
        int screenY = mirror ? (LCD_H_I - 1 - y) : y;
        uint16_t* dst = ctx.fb + screenY * LCD_W_I;
        int rowShift = screenY & 3;
        for (int x = 0; x < LCD_W_I; x++) {
          int topY = horizonX[x];
          if (y < topY) continue;
          int span = (LCD_H_I - 1) - topY;
          int ti = (span > 0) ? ((y - topY) * 31) / span : 31;
          if (ti > 31) ti = 31;
          dst[x] = soilLut[ti][(x + rowShift) & 3];
        }
      }
    }

    // 3D foreshortened aquasoil topographic contour strata
    aquaStroke(ctx, "#1b4f3e", 0.36f, [&](Canvas2D& path) {
      static constexpr float ZS[5] = { -48.0f, -28.0f, -8.0f, 12.0f, 30.0f };
      for (float z : ZS) {
        for (int x = -30; x <= (int)WIDTH + 30; x += 10) {
          float wave = sinf((float)x * 0.04f + z * 0.1f + simTime * 0.35f) * 0.9f;
          ProjPt pt = mapPlanted3D(cam, (float)x, aquasoilY((float)x, z) + wave, z);
          if (x == -30) path.moveTo(pt.x, pt.y);
          else path.lineTo(pt.x, pt.y);
        }
      }
    }, 0.44f);

    // 28 depth-scaled aquasoil granules
    for (int i = 0; i < 28; i++) {
      float z = backZ + (float)((i * 23) % 92);
      float gx = 8.0f + (float)((i * 53) % ((int)WIDTH - 16));
      ProjPt pt = mapPlanted3D(cam, gx, aquasoilY(gx, z) + 1.5f, z);
      aquaPoint(ctx, pt.x, pt.y, (0.48f + (float)(i % 3) * 0.22f) * pt.scale,
                (i % 4 == 0) ? "#35886c" : "#215947", 0.38f);
    }
  }

  void drawPlantedShadows(Canvas2D& ctx, const Holo3D::Camera& cam) const {
    using namespace CyberAquariumApp;
    for (const auto& animal : fish) {
      float z = animal.z;
      float sy = aquasoilY(animal.x, z);
      float gap = sy - animal.y;
      if (gap > 75.0f) continue;
      float opacity = 0.58f * clampf(1.0f - gap / 82.0f, 0.0f, 1.0f);
      if (opacity < 0.04f) continue;
      ProjPt g = mapPlanted3D(cam, animal.x, sy + 1.0f, z);
      float span = animal.size * g.scale * 8.5f;
      ctx.beginPath();
      ctx.ellipse(g.x, g.y, span, span * 0.24f, 0.0f, 0.0f, CyberCanvas::TAU);
      ctx.closePath();
      ctx.fillStyle = "#010604";
      ctx.globalAlpha = opacity;
      ctx.fill();
      ctx.globalAlpha = 1.0f;
    }
  }

  void pushSeiryuStone3D(const Holo3D::Camera& cam, const CyberAquariumApp::ScapeStone& stone) {
    using namespace CyberAquariumApp;
    static constexpr float LEVELS[6][3] = {
      {0.00f, 1.04f, 1.02f}, {0.18f, 1.00f, 0.96f}, {0.42f, 0.86f, 0.84f},
      {0.66f, 0.66f, 0.64f}, {0.86f, 0.41f, 0.40f}, {1.00f, 0.13f, 0.13f}
    };
    static constexpr float FACET_MULT[7] = { 1.06f, 0.82f, 1.12f, 0.78f, 1.04f, 0.86f, 0.96f };
    constexpr int SIDES = 7;

    std::vector<ProjPt> rings[6];
    ProjPt centers[6];
    std::vector<ProjPt> allPts;
    allPts.reserve(42);

    for (int li = 0; li < 6; li++) {
      float t = LEVELS[li][0], sx = LEVELS[li][1], sz = LEVELS[li][2];
      float cx = stone.x + stone.lean * powf(t, 1.15f);
      float cy = stone.baseY - stone.h * t;
      float cz = stone.z - t * 2.5f;
      centers[li] = mapPlanted3D(cam, cx, cy, cz);
      rings[li].reserve(SIDES + 1);
      for (int si = 0; si <= SIDES; si++) {
        int idx = si % SIDES;
        float ang = stone.rotY + ((float)idx / (float)SIDES) * CyberCanvas::TAU + (float)stone.seed * 0.37f + t * 0.26f;
        float fm = FACET_MULT[(idx + stone.seed) % SIDES];
        float rx = stone.w * sx * fm;
        float rz = stone.d * sz * fm;
        float jagY = sinf((float)idx * 2.3f + (float)(stone.seed + li)) * 1.8f * (1.0f - t * 0.4f);
        ProjPt pt = mapPlanted3D(cam, cx + cosf(ang) * rx, cy + jagY, cz + sinf(ang) * rz);
        rings[li].push_back(pt);
        if (si < SIDES) allPts.push_back(pt);
      }
    }

    std::vector<ProjPt> outline = Holo3D::boundary(allPts);
    ProjPt midCenter = centers[2];
    std::vector<Holo3D::RibSeg> ribs;
    for (int ri = 1; ri <= 4; ri++) {
      Holo3D::ribSections(rings[ri], centers[ri], ribs);
    }
    float radius = 4.0f;
    for (const auto& p : outline) {
      float dist = hypotf(p.x - midCenter.x, p.y - midCenter.y);
      if (dist > radius) radius = dist;
    }

    std::vector<ProjPt> vein1 = {
      rings[0][(1 + stone.seed) % SIDES], rings[1][(1 + stone.seed) % SIDES],
      rings[2][(1 + stone.seed) % SIDES], rings[3][(1 + stone.seed) % SIDES],
      rings[4][(1 + stone.seed) % SIDES]
    };
    std::vector<ProjPt> vein2 = {
      rings[1][(5 + stone.seed) % SIDES], rings[2][(5 + stone.seed) % SIDES],
      rings[3][(5 + stone.seed) % SIDES], rings[5][(5 + stone.seed) % SIDES]
    };

    static const Holo3D::Material STONE_MAT = { "#061116", "#22586b", "#5ed8ea", "#43a4b8" };
    drawQueue.push(midCenter.d, [outline = std::move(outline), midCenter, radius,
                                 ribs = std::move(ribs), vein1 = std::move(vein1),
                                 vein2 = std::move(vein2)](Canvas2D& c) mutable {
      Holo3D::shell(c, outline, midCenter, radius, STONE_MAT, ribs, 0.88f);
      Holo3D::glow(c, "#c4fbff", 0.58f, 0.42f, [&](Canvas2D& p) {
        Holo3D::trace(p, vein1, false);
        Holo3D::trace(p, vein2, false);
      });
    });
  }

  void pushDriftwoodAndMoss3D(const Holo3D::Camera& cam) {
    using namespace CyberAquariumApp;
    auto mapFn = [this, &cam](float x, float y, float z) { return mapPlanted3D(cam, x, y, z); };
    static const Holo3D::Material WOOD_MAT = { "#130b06", "#523019", "#cf9158", "#8f5d34" };
    for (const auto& br : scapeBranches) {
      std::vector<Vec3> spine = Holo3D::curve(br.p0, br.p1, br.p2, br.p3, 12);
      float r0 = br.r0, r1 = br.r1;
      Holo3D::tube(drawQueue, mapFn, spine,
                   [r0, r1](float t) { return r0 + (r1 - r0) * powf(t, 0.82f); },
                   WOOD_MAT, 3, 0.84f);
    }

    static const Holo3D::Material MOSS_MAT = { "#041a11", "#1d7e53", "#52f7ad", "#32c987" };
    static const std::vector<int> MOSS_RIBS = { 2, 4, 6 };
    for (int mi = 0; mi < (int)scapeMossPads.size(); mi++) {
      const auto& pad = scapeMossPads[mi];
      Holo3D::oval(drawQueue, mapFn, { pad.x, pad.y, pad.z }, { pad.rx, pad.ry, pad.rz },
                   MOSS_MAT, MOSS_RIBS, 0.84f, 1.2f);

      ProjPt crown = mapPlanted3D(cam, pad.x, pad.y - pad.ry * 0.8f, pad.z + 1.5f);
      float tNow = simTime;
      drawQueue.push(crown.d + 1.8f, [crown, mi, tNow](Canvas2D& c) {
        CyberAquariumApp::aquaStroke(c, "#7affc6", 0.56f, [&](Canvas2D& p) {
          for (int k = -3; k <= 3; k++) {
            float sway = sinf(tNow * 2.1f + (float)(mi + k)) * 1.4f * crown.scale;
            float bx = crown.x + (float)k * 2.5f * crown.scale;
            float by = crown.y + fabsf((float)k) * 0.45f * crown.scale;
            p.moveTo(bx, by + 1.5f);
            p.quadraticCurveTo(bx + sway * 0.5f, by - 2.2f * crown.scale, bx + sway, by - 4.2f * crown.scale);
          }
        }, 0.72f);
      });
    }
  }

  void pushPlantedFlora3D(const Holo3D::Camera& cam) {
    using namespace CyberAquariumApp;
    // 迷你水下森林 (图二风格)：修长直立翠绿细茎 + 顶部蓬松羽状绿菊/金鱼藻树冠
    for (size_t si = 0; si < scapeStems.size(); si++) {
      const auto& st = scapeStems[si];
      ProjPt midPt = mapPlanted3D(cam, st.x, st.baseY - st.height * 0.5f, st.z);
      drawQueue.push(midPt.d, [this, &cam, si](Canvas2D& c) {
        const auto& s = scapeStems[si];
        float sway = sinf(simTime * 1.15f + s.phase) * 2.0f + s.bend;
        ProjPt basePt = mapPlanted3D(cam, s.x, s.baseY, s.z);
        ProjPt midStem = mapPlanted3D(cam, s.x + s.curve * 0.4f + sway * 0.45f, s.baseY - s.height * 0.52f, s.z);
        ProjPt topPt = mapPlanted3D(cam, s.x + s.curve + sway, s.baseY - s.height, s.z);

        // Slender vertical trunk stem (clean open mid-water forest gallery)
        fastAquaStroke(c, (s.z < -16.0f) ? "#248f52" : "#3ed878", 0.64f, [&](Canvas2D& p) {
          p.moveTo(basePt.x, basePt.y);
          p.quadraticCurveTo(midStem.x, midStem.y, topPt.x, topPt.y);
        }, (s.z < -16.0f) ? 0.58f : 0.78f);

        // Fluffy feathery umbrella/cabomba canopy whorls near the top of each stem!
        int whorls = s.nodes; // 2 or 3 lush tiers at top
        for (int w = 0; w < whorls; w++) {
          float t = 0.98f - (float)w * 0.16f;
          float wx = s.x + (s.curve + sway) * t;
          float wy = s.baseY - s.height * t;
          float rW = (13.5f - (float)w * 2.2f) * s.flex;
          float rH = (6.8f - (float)w * 0.8f) * s.flex;
          ProjPt ctr = mapPlanted3D(cam, wx, wy, s.z);
          float rx = rW * ctr.scale, ry = rH * ctr.scale;

          // Soft dark-emerald canopy core fill
          c.beginPath();
          c.ellipse(ctr.x, ctr.y, rx * 0.92f, ry * 0.88f, 0.0f, 0.0f, CyberCanvas::TAU);
          c.fillStyle = (s.z < -16.0f) ? "#062111" : "#0b361a";
          c.globalAlpha = 0.72f;
          c.fill();
          c.globalAlpha = 1.0f;

          // Feathery radiating emerald-lime cabomba fronds
          const char* crownCol = (w == 0) ? "#8cf56c" : ((s.z < -16.0f) ? "#3ec96b" : "#5ee87a");
          fastAquaStroke(c, crownCol, 0.62f, [&](Canvas2D& p) {
            for (int f = 0; f < 7; f++) {
              float a = -2.85f + ((float)f / 6.0f) * 2.55f; // upward-fanning umbrella arc
              float fx = ctr.x + cosf(a) * rx;
              float fy = ctr.y + sinf(a) * ry * 1.15f;
              p.moveTo(ctr.x, ctr.y + ry * 0.25f);
              p.quadraticCurveTo((ctr.x + fx) * 0.5f, fy - 1.2f, fx, fy);
            }
          }, (s.z < -16.0f) ? 0.55f : 0.86f);
        }
      });
    }

    // Lush foreground bright-green vertical hairgrass carpet (牛毛毡草坪)
    for (size_t ci = 0; ci < scapeCarpet.size(); ci++) {
      const auto& cp = scapeCarpet[ci];
      ProjPt pt = mapPlanted3D(cam, cp.x, cp.baseY, cp.z);
      drawQueue.push(pt.d, [this, &cam, ci](Canvas2D& c) {
        const auto& k = scapeCarpet[ci];
        float sway = sinf(simTime * 1.4f + k.phase) * 1.6f + k.bend;
        fastAquaStroke(c, "#6ef278", 0.65f, [&](Canvas2D& p) {
          for (int b = 0; b < k.blades; b++) {
            float u = (float)b / (float)std::max(1, k.blades - 1) - 0.5f;
            float bx = k.x + u * k.spread;
            float tipX = bx + u * k.spread * 0.35f + sway;
            float tipY = k.baseY - k.height * (0.78f + 0.24f * cosf(u * 2.8f));
            ProjPt r0 = mapPlanted3D(cam, bx, k.baseY, k.z);
            ProjPt r1 = mapPlanted3D(cam, tipX, tipY, k.z + u * 2.0f);
            p.moveTo(r0.x, r0.y);
            p.lineTo(r1.x, r1.y);
          }
        }, 0.88f);
      });
    }
  }

  void drawOxygenPearl(Canvas2D& ctx, const Holo3D::Camera& cam, const CyberAquariumApp::OxygenPearl& pearl) const {
    using namespace CyberAquariumApp;
    float floatingAge = fmaxf(0.0f, pearl.age - pearl.hold);
    float px = pearl.x + pearl.drift * floatingAge + sinf(floatingAge * 5.0f + pearl.phase) * 1.1f;
    float py = pearl.y - pearl.rise * floatingAge;
    ProjPt pt = mapPlanted3D(cam, px, py, pearl.z);
    float grow = (pearl.hold > 0.0f) ? fminf(1.0f, pearl.age / pearl.hold) : 1.0f;
    float fade = fminf(1.0f, (pearl.hold + pearl.life - pearl.age) / 0.45f);
    float r = (pearl.radius * (0.45f + 0.55f * grow) + floatingAge * 0.14f) * pt.scale;
    float alpha = 0.92f * fmaxf(0.0f, fade);
    if (alpha <= 0.01f) return;
    aquaPoint(ctx, pt.x, pt.y, r * 1.85f, "#4efac0", alpha * 0.20f);
    fastAquaStroke(ctx, "#7effd4", 0.65f, [&](Canvas2D& p) {
      p.arc(pt.x, pt.y, r, 0.0f, CyberCanvas::TAU);
    }, alpha);
    aquaPoint(ctx, pt.x - r * 0.35f, pt.y - r * 0.35f, fmaxf(0.32f, r * 0.34f), "#e2fff5", alpha);
  }

  // ===== South American Altum Biotope (南美埃及神仙缸 · 亚美造景) =====
  void drawAltumSoilSpace(Canvas2D& ctx, const Holo3D::Camera& cam, bool mirror) const {
    using namespace CyberAquariumApp;
    (void)mirror;
    if (ctx.fb) {
      memset(ctx.fb, 0, LCD_W_I * LCD_H_I * sizeof(uint16_t));
    } else {
      ctx.fillStyle = "#000000";
      ctx.fillRect(0.0f, 0.0f, WIDTH, HEIGHT);
    }
    // Warm blackwater river sandbed floor
    for (int z = -44; z <= 38; z += 10) {
      aquaStroke(ctx, "#c88a4b", 0.56f, [&](Canvas2D& p) {
        bool first = true;
        for (int x = 10; x <= 310; x += 15) {
          float sy = 216.0f - clampf((float)(-z), -24.0f, 48.0f) * 0.11f + sinf((float)x * 0.03f + (float)z * 0.1f) * 1.6f;
          ProjPt pt = mapPlanted3D(cam, (float)x, sy, (float)z);
          if (first) { p.moveTo(pt.x, pt.y); first = false; }
          else p.lineTo(pt.x, pt.y);
        }
      }, 0.22f);
    }
  }

  void pushAltumBiotopeStatic3D(const Holo3D::Camera& cam) {
    using namespace CyberAquariumApp;
    auto mapFn = [this, &cam](float x, float y, float z) { return mapPlanted3D(cam, x, y, z); };

    // 极简纯金黄悬垂树枝（无石头无杂草，清爽通透）
    static const Holo3D::Material ROOT_MAT = { "#1a1104", "#704d16", "#ffd866", "#d99f38" };
    for (const auto& br : altumRoots) {
      std::vector<Vec3> spine = Holo3D::curve(br.p0, br.p1, br.p2, br.p3, 12);
      float r0 = br.r0, r1 = br.r1;
      Holo3D::tube(drawQueue, mapFn, spine,
                   [r0, r1](float t) { return r0 + (r1 - r0) * powf(t, 0.78f); },
                   ROOT_MAT, 3, 0.88f);
    }

    // Subtle fallen golden-amber leaves on the river sand
    for (const auto& lf : altumLeaves) {
      ProjPt center = mapPlanted3D(cam, lf.x, lf.y, lf.z);
      drawQueue.push(center.d, [this, &cam, lf](Canvas2D& c) {
        float cy = cosf(lf.yaw), sy = sinf(lf.yaw);
        auto lp = [&](float lx, float lz) {
          return mapPlanted3D(cam, lf.x + lx * cy - lz * sy, lf.y, lf.z + lx * sy + lz * cy);
        };
        ProjPt p0 = lp(-lf.rx, 0.0f);
        ProjPt p1 = lp(0.0f, -lf.ry);
        ProjPt p2 = lp(lf.rx, 0.0f);
        ProjPt p3 = lp(0.0f, lf.ry);
        std::vector<ProjPt> poly = { p0, p1, p2, p3 };
        Holo3D::fill(c, poly, "#1c1004", 0.86f);
        aquaStroke(c, "#dba04a", 0.56f, [&](Canvas2D& p) {
          p.moveTo(p0.x, p0.y);
          p.quadraticCurveTo(p1.x, p1.y, p2.x, p2.y);
          p.quadraticCurveTo(p3.x, p3.y, p0.x, p0.y);
        }, 0.68f);
      });
    }
  }

  // ===== Seiryu Stream Biotope (溪流青石缸 · 图一风格：中央青石山群 + 暖金砾石溪床) =====
  void drawStreamSoilSpace(Canvas2D& ctx, const Holo3D::Camera& cam, bool mirror) const {
    using namespace CyberAquariumApp;
    (void)mirror;
    if (ctx.fb) {
      memset(ctx.fb, 0, LCD_W_I * LCD_H_I * sizeof(uint16_t));
    } else {
      ctx.fillStyle = "#000000";
      ctx.fillRect(0.0f, 0.0f, WIDTH, HEIGHT);
    }
    // Cool blue-slate river gravel stream bed matching unified blue Seiryu stones
    for (int z = -34; z <= 38; z += 9) {
      aquaStroke(ctx, (z > 8) ? "#64b6d8" : "#3a7894", 0.58f, [&](Canvas2D& p) {
        bool first = true;
        for (int x = 8; x <= 312; x += 14) {
          float sy = 218.0f - clampf((float)(-z), -20.0f, 38.0f) * 0.12f + sinf((float)x * 0.05f + (float)z * 0.14f) * 1.4f;
          ProjPt pt = mapPlanted3D(cam, (float)x, sy, (float)z);
          if (first) { p.moveTo(pt.x, pt.y); first = false; }
          else p.lineTo(pt.x, pt.y);
        }
      }, (z > 8) ? 0.36f : 0.22f);
    }
  }

  void pushStreamStone3D(const Holo3D::Camera& cam, const CyberAquariumApp::ScapeStone& stone, bool sunlitGoldTop) {
    using namespace CyberAquariumApp;
    static constexpr float LEVELS[6][3] = {
      { 0.00f, 1.04f, 0.00f },
      { 0.22f, 0.96f, 0.12f },
      { 0.48f, 0.80f, 0.35f },
      { 0.72f, 0.56f, 0.65f },
      { 0.90f, 0.28f, 0.88f },
      { 1.00f, 0.07f, 1.00f }
    };
    constexpr int SIDES = 9;
    std::vector<ProjPt> allPts;
    allPts.reserve(6 * SIDES);
    std::vector<ProjPt> rings[6];
    ProjPt centers[6];
    for (int li = 0; li < 6; li++) {
      float t = LEVELS[li][0], radF = LEVELS[li][1], leanF = LEVELS[li][2];
      float wy = stone.baseY - stone.h * t;
      float cx = stone.x + stone.lean * leanF;
      centers[li] = mapPlanted3D(cam, cx, wy, stone.z);
      rings[li].reserve(SIDES + 1);
      for (int si = 0; si < SIDES; si++) {
        float ang = stone.rotY + ((float)si / (float)SIDES) * CyberCanvas::TAU;
        float jag = 0.78f + 0.30f * sinf(ang * 3.0f + (float)stone.seed * 1.7f + t * 2.5f)
                          + 0.14f * cosf(ang * 5.0f - (float)stone.seed);
        float px = cx + cosf(ang) * stone.w * radF * jag;
        float pz = stone.z + sinf(ang) * stone.d * radF * jag;
        ProjPt pt = mapPlanted3D(cam, px, wy, pz);
        allPts.push_back(pt);
        rings[li].push_back(pt);
      }
      rings[li].push_back(rings[li][0]);
    }
    std::vector<ProjPt> outline = Holo3D::boundary(allPts);
    ProjPt midCenter = centers[2];
    std::vector<Holo3D::RibSeg> ribs;
    for (int ri = 1; ri <= 4; ri++) Holo3D::ribSections(rings[ri], centers[ri], ribs);
    float radius = 6.0f;
    for (const auto& p : outline) {
      float dist = hypotf(p.x - midCenter.x, p.y - midCenter.y);
      if (dist > radius) radius = dist;
    }
    std::vector<ProjPt> ridge1 = {
      rings[0][(1 + stone.seed) % SIDES], rings[1][(1 + stone.seed) % SIDES],
      rings[2][(1 + stone.seed) % SIDES], rings[3][(1 + stone.seed) % SIDES],
      rings[4][(1 + stone.seed) % SIDES], rings[5][(1 + stone.seed) % SIDES]
    };
    std::vector<ProjPt> ridge2 = {
      rings[1][(4 + stone.seed) % SIDES], rings[2][(4 + stone.seed) % SIDES],
      rings[3][(4 + stone.seed) % SIDES], rings[4][(4 + stone.seed) % SIDES]
    };
    std::vector<ProjPt> goldCrown = {
      rings[3][(6 + stone.seed) % SIDES], rings[4][(6 + stone.seed) % SIDES],
      rings[5][(6 + stone.seed) % SIDES], rings[4][(7 + stone.seed) % SIDES],
      rings[3][(7 + stone.seed) % SIDES]
    };
    // Cool craggy blue-grey Seiryu stone (or sunlit warm-gold mineral crest on central peak)
    Holo3D::Material mat = sunlitGoldTop
      ? Holo3D::Material{ "#090e12", "#3b4338", "#d8be74", "#728fa0" }
      : Holo3D::Material{ "#070c12", "#243948", "#80b8cc", "#4b7488" };
    drawQueue.push(midCenter.d, [outline = std::move(outline), midCenter, radius,
                                 ribs = std::move(ribs), ridge1 = std::move(ridge1),
                                 ridge2 = std::move(ridge2), goldCrown = std::move(goldCrown),
                                 mat, sunlitGoldTop](Canvas2D& c) mutable {
      Holo3D::shell(c, outline, midCenter, radius, mat, ribs, 0.90f);
      Holo3D::glow(c, sunlitGoldTop ? "#ffe088" : "#b8e6f5", 0.62f, 0.48f, [&](Canvas2D& p) {
        Holo3D::trace(p, ridge1, false);
        Holo3D::trace(p, ridge2, false);
      });
      if (sunlitGoldTop) {
        Holo3D::glow(c, "#ffcf5c", 0.95f, 0.68f, [&](Canvas2D& p) {
          Holo3D::trace(p, goldCrown, false);
        });
      }
    });
  }

  void pushStreamBiotopeStatic3D(const Holo3D::Camera& cam) {
    // 统一冷峻青石蓝风格，整体视觉干净协调
    for (size_t i = 0; i < streamStones.size(); i++) {
      pushStreamStone3D(cam, streamStones[i], false);
    }
  }

  void pushAltumFlora3D(const Holo3D::Camera& cam) {
    using namespace CyberAquariumApp;
    // Sparse tall background Jungle Val ribbon stems
    for (size_t vi = 0; vi < altumVals.size(); vi++) {
      const auto& st = altumVals[vi];
      ProjPt midPt = mapPlanted3D(cam, st.x, st.baseY - st.height * 0.5f, st.z);
      drawQueue.push(midPt.d, [this, &cam, vi](Canvas2D& c) {
        const auto& s = altumVals[vi];
        constexpr int SEGS = 7;
        std::vector<ProjPt> ribbon;
        ribbon.reserve((SEGS + 1) * 2);
        ProjPt rightPts[SEGS + 1];
        for (int i = 0; i <= SEGS; i++) {
          float t = (float)i / (float)SEGS;
          float flutter = sinf(simTime * 1.3f + s.phase - t * 3.0f) * 2.2f * t * t;
          float rawY = s.baseY - s.height * t;
          float topCurl = (rawY < 24.0f) ? ((24.0f - rawY) * 0.55f * ((s.curve >= 0.0f) ? 1.0f : -1.0f)) : 0.0f;
          float sx = s.x + s.curve * sinf(t * CyberCanvas::PI_F) * t + flutter + topCurl;
          float sy = fmaxf(18.0f, rawY);
          float sz = s.z + sinf(t * 2.2f + s.phase) * 2.0f;
          float halfW = (1.3f + 1.0f * sinf(t * CyberCanvas::PI_F * 0.88f)) * (1.0f - t * 0.35f);
          ribbon.push_back(mapPlanted3D(cam, sx - halfW, sy, sz));
          rightPts[i] = mapPlanted3D(cam, sx + halfW, sy, sz);
        }
        for (int i = SEGS; i >= 0; i--) ribbon.push_back(rightPts[i]);
        Holo3D::fill(c, ribbon, "#061810", 0.86f);
        aquaStroke(c, "#3fd694", 0.58f, [&](Canvas2D& p) { Holo3D::trace(p, ribbon, true); }, 0.68f);
      });
    }
    // Broad-leaf Amazon Sword rosettes (皇冠草)
    for (size_t ri = 0; ri < altumSwords.size(); ri++) {
      const auto& rs = altumSwords[ri];
      ProjPt center = mapPlanted3D(cam, rs.x, rs.baseY - 14.0f, rs.z);
      drawQueue.push(center.d, [this, &cam, ri](Canvas2D& c) {
        const auto& r = altumSwords[ri];
        float sway = sinf(simTime * 1.2f + r.phase) * 1.6f;
        for (int i = 0; i < r.leaves; i++) {
          float frac = (float)i / (float)std::max(1, r.leaves - 1) - 0.5f;
          float ang = frac * 2.05f;
          float reachX = sinf(ang) * 21.0f * r.scale + sway;
          float reachY = (20.0f + (1.0f - fabsf(frac)) * 16.0f) * r.scale;
          float reachZ = cosf(ang * 1.3f + r.phase) * 6.5f;
          ProjPt root = mapPlanted3D(cam, r.x, r.baseY, r.z);
          ProjPt stemTop = mapPlanted3D(cam, r.x + reachX * 0.32f, r.baseY - reachY * 0.38f, r.z + reachZ * 0.4f);
          ProjPt tip = mapPlanted3D(cam, r.x + reachX, r.baseY - reachY, r.z + reachZ);
          ProjPt sideL = mapPlanted3D(cam, r.x + reachX * 0.62f - 4.6f * r.scale, r.baseY - reachY * 0.76f, r.z + reachZ * 0.7f);
          ProjPt sideR = mapPlanted3D(cam, r.x + reachX * 0.62f + 4.6f * r.scale, r.baseY - reachY * 0.62f, r.z + reachZ * 0.7f);
          std::vector<ProjPt> blade = { stemTop, sideL, tip, sideR };
          Holo3D::fill(c, blade, "#051b12", 0.92f);
          aquaStroke(c, "#48e89e", 0.64f, [&](Canvas2D& p) {
            p.moveTo(root.x, root.y);
            p.lineTo(stemTop.x, stemTop.y);
            p.quadraticCurveTo(sideL.x, sideL.y, tip.x, tip.y);
            p.quadraticCurveTo(sideR.x, sideR.y, stemTop.x, stemTop.y);
          }, 0.84f);
        }
      });
    }
  }

  // ===== Oceanarium Giant Acrylic Viewing Window (海洋馆巨幕玻璃展示：纯黑深海 + 巨幕亚克力拼接缝与观景护栏剪影) =====
  void drawOceanariumSpace(Canvas2D& ctx, const Holo3D::Camera& cam, bool mirror) const {
    using namespace CyberAquariumApp;
    (void)mirror;
    if (ctx.fb) {
      memset(ctx.fb, 0, LCD_W_I * LCD_H_I * sizeof(uint16_t));
    } else {
      ctx.fillStyle = "#000000";
      ctx.fillRect(0.0f, 0.0f, WIDTH, HEIGHT);
    }

    // 1. 远景深海穹顶柔和斜射丁达尔光束（极低透明度保持 #000000 纯黑全息底色，衬托大鱼巨物尺度感）
    static constexpr float SHAFTS[3][3] = {
      {  58.0f,  98.0f, 26.0f },
      { 152.0f, 198.0f, 34.0f },
      { 246.0f, 286.0f, 22.0f }
    };
    for (int i = 0; i < 3; i++) {
      float xTop = SHAFTS[i][0], xBot = SHAFTS[i][1], hw = SHAFTS[i][2];
      std::vector<ProjPt> beam = {
        { xTop - hw * 0.45f, 6.0f,   0.0f, 1.0f },
        { xTop + hw * 0.45f, 6.0f,   0.0f, 1.0f },
        { xBot + hw,         178.0f, 0.0f, 1.0f },
        { xBot - hw,         178.0f, 0.0f, 1.0f }
      };
      Holo3D::fill(ctx, beam, "#1d84b5", (i == 1) ? 0.055f : 0.040f);
    }

    // 2. 深海远景岩礁海沟层叠等深线 (z = -72 .. -24)
    aquaStroke(ctx, "#1f5a78", 0.48f, [&](Canvas2D& p) {
      static constexpr float ZS[4] = { -72.0f, -52.0f, -32.0f, -12.0f };
      for (int zi = 0; zi < 4; zi++) {
        float z = ZS[zi];
        for (int x = -60; x <= (int)WIDTH + 60; x += 14) {
          float canyon = 216.0f - 14.0f * expf(-powf(((float)x - 36.0f) / 56.0f, 2.0f))
                                - 18.0f * expf(-powf(((float)x - 284.0f) / 62.0f, 2.0f))
                                + sinf((float)x * 0.04f + z * 0.1f) * 2.2f;
          ProjPt pt = projectSpace(cam, (float)x, canyon, z);
          if (x == -60) p.moveTo(pt.x, pt.y);
          else p.lineTo(pt.x, pt.y);
        }
      }
    }, 0.36f);

    // 3. 海洋馆三联巨幕亚克力厚玻璃竖向晶透接缝 + 上下弧形观景窗框与观景台栏杆剪影
    fastAquaStroke(ctx, "#389cc4", 0.55f, [&](Canvas2D& p) {
      p.moveTo(106.5f, 8.0f);  p.lineTo(106.5f, 224.0f);
      p.moveTo(213.5f, 8.0f);  p.lineTo(213.5f, 224.0f);
    }, 0.14f);

    aquaStroke(ctx, "#2d82a8", 0.85f, [&](Canvas2D& p) {
      // Top panoramic curved acrylic arch frame
      p.moveTo(0.0f, 11.0f);
      p.quadraticCurveTo(160.0f, 3.5f, 320.0f, 11.0f);
      // Bottom viewing window sill & gallery handrail
      p.moveTo(0.0f, 224.0f);
      p.quadraticCurveTo(160.0f, 228.5f, 320.0f, 224.0f);
    }, 0.52f);

    fastAquaStroke(ctx, "#1b4e68", 0.72f, [&](Canvas2D& p) {
      p.moveTo(12.0f, 232.0f); p.lineTo(308.0f, 232.0f);
      for (int rx = 28; rx <= 292; rx += 44) {
        p.moveTo((float)rx, 232.0f);
        p.lineTo((float)rx, 239.0f);
      }
    }, 0.42f);
  }

  // PSRAM 静态 3D 底图缓存：支持 5 大生态鱼缸仅烘焙一次，后续每帧 memcpy (<0.4ms)
  bool blitOrBakeStaticBg(Canvas2D& ctx, int mode, bool mirror, float slidePx) {
    using namespace CyberAquariumApp;
    if (!ctx.fb || mode < 0 || mode >= TANK_COUNT) return false;

    if (!bgCache[mode]) {
      bgCache[mode] = (uint16_t*)ps_malloc(LCD_W_I * LCD_H_I * sizeof(uint16_t));
      if (!bgCache[mode]) return false;
      bgCacheValid[mode] = false;
    }

    if (!bgCacheValid[mode] || bgCacheMirror[mode] != mirror) {
      uint16_t* savedFb = ctx.fb;
      ctx.fb = bgCache[mode];
      ctx.save();
      if (mirror) {
        ctx.translate(0.0f, HEIGHT);
        ctx.scale(1.0f, -1.0f);
      }
      Holo3D::Camera baseCam = buildCamera();
      if (mode == 1) {
        // 迷你水下森林草缸：纯黑水体 + 深色水草泥基底（无大石头沉木）
        drawPlantedSoilSpace(ctx, baseCam, mirror);
      } else if (mode == 2) {
        // 埃及神仙缸：纯黑水体 + 金黄悬垂树枝（无任何绿色水草）
        drawAltumSoilSpace(ctx, baseCam, mirror);
        drawQueue.clear();
        pushAltumBiotopeStatic3D(baseCam);
        drawQueue.paint(ctx);
      } else if (mode == 3) {
        // 溪流青石缸：暖金砾石溪床 + 中央青石山群
        drawStreamSoilSpace(ctx, baseCam, mirror);
        drawQueue.clear();
        pushStreamBiotopeStatic3D(baseCam);
        drawQueue.paint(ctx);
      } else if (mode == 4) {
        // 海洋馆巨幕玻璃缸：纯黑深海丁达尔光束 + 远景海沟 + 三联巨幕亚克力窗与观景台栏杆
        drawOceanariumSpace(ctx, baseCam, mirror);
      } else {
        drawTankSpace(ctx, baseCam, mirror);
      }
      ctx.restore();
      ctx.fb = savedFb;
      bgCacheValid[mode] = true;
      bgCacheMirror[mode] = mirror;
    }

    int dx = (fabsf(slidePx) > 0.25f) ? (int)roundf(slidePx) : 0;
    if (dx == 0) {
      memcpy(ctx.fb, bgCache[mode], LCD_W_I * LCD_H_I * sizeof(uint16_t));
    } else {
      memset(ctx.fb, 0, LCD_W_I * LCD_H_I * sizeof(uint16_t));
      int copyW = LCD_W_I - abs(dx);
      if (copyW > 0) {
        int srcX = (dx < 0) ? -dx : 0;
        int dstX = (dx > 0) ?  dx : 0;
        size_t bytes = (size_t)copyW * sizeof(uint16_t);
        for (int y = 0; y < LCD_H_I; y++) {
          memcpy(ctx.fb + y * LCD_W_I + dstX, bgCache[mode] + y * LCD_W_I + srcX, bytes);
        }
      }
    }
    return true;
  }

  void render(Canvas2D& ctx, const HostInput& in) {
    using namespace CyberAquariumApp;
    if (!lutsBaked) const_cast<AquariumScene*>(this)->bakeDitherLuts();

    bool usedStaticCache = blitOrBakeStaticBg(ctx, tankMode, in.mirror, tankSlide);

    ctx.save();
    if (in.mirror) {
      ctx.translate(0.0f, HEIGHT);
      ctx.scale(1.0f, -1.0f);
    }

    Holo3D::Camera cam = buildCamera();
    if (fabsf(tankSlide) > 0.25f) {
      cam.s.cx += tankSlide;
    }

    drawQueue.clear();
    if (tankMode == 4) {
      if (!usedStaticCache) {
        drawOceanariumSpace(ctx, cam, in.mirror);
      }
      drawMarineShadows(ctx, cam);
      for (size_t i = 0; i < fish.size(); i++) {
        // 已经完全游出巨幕玻璃窗外的远洋鱼种跳过光栅化（按体型放宽边距避免尾鳍/吻部提前闪隐），锁满高帧率！
        float cullMargin = (fish[i].kind == FISH_WHALE) ? 186.0f
                         : (isSharkKind(fish[i].kind) ? 136.0f
                         : ((fish[i].kind == FISH_TUNA) ? 88.0f : 104.0f));
        if (fish[i].x < -cullMargin || fish[i].x > WIDTH + cullMargin) continue;
        float fz = fish[i].hasManta ? fish[i].manta.z : fish[i].z;
        drawQueue.push(fz, [this, &cam, i](Canvas2D& c) {
          drawAnimal(c, cam, fish[i]);
          if (fish[i].bite.active) drawBite(c, cam, fish[i]);
        });
      }
      for (size_t i = 0; i < motes.size(); i++) {
        drawMote(ctx, cam, motes[i], "#7ce4ff", in.mirror);
      }
      for (size_t i = 0; i < bubbles.size(); i++) {
        drawQueue.push(bubbles[i].z, [this, &cam, i](Canvas2D& c) {
          drawBubble(c, cam, bubbles[i]);
        });
      }
    } else if (tankMode == 3) {
      if (!usedStaticCache) {
        drawStreamSoilSpace(ctx, cam, in.mirror);
        pushStreamBiotopeStatic3D(cam);
      }
      drawMarineShadows(ctx, cam);
      for (size_t i = 0; i < fish.size(); i++) {
        drawQueue.push(fish[i].z, [this, &cam, i](Canvas2D& c) {
          drawAnimal(c, cam, fish[i]);
          if (fish[i].bite.active) drawBite(c, cam, fish[i]);
        });
      }
      for (size_t i = 0; i < motes.size(); i++) {
        drawMote(ctx, cam, motes[i], "#9ee6ff", in.mirror);
      }
      for (size_t i = 0; i < bubbles.size(); i++) {
        drawQueue.push(bubbles[i].z, [this, &cam, i](Canvas2D& c) {
          drawBubble(c, cam, bubbles[i]);
        });
      }
    } else if (tankMode == 2) {
      if (!usedStaticCache) {
        drawAltumSoilSpace(ctx, cam, in.mirror);
        pushAltumBiotopeStatic3D(cam);
      }
      drawMarineShadows(ctx, cam);
      for (size_t i = 0; i < fish.size(); i++) {
        drawQueue.push(fish[i].z, [this, &cam, i](Canvas2D& c) {
          drawAnimal(c, cam, fish[i]);
          if (fish[i].bite.active) drawBite(c, cam, fish[i]);
        });
      }
      for (size_t i = 0; i < motes.size(); i++) {
        drawMote(ctx, cam, motes[i], "#e8b862", in.mirror);
      }
      for (size_t i = 0; i < bubbles.size(); i++) {
        drawQueue.push(bubbles[i].z, [this, &cam, i](Canvas2D& c) {
          drawBubble(c, cam, bubbles[i]);
        });
      }
    } else if (tankMode == 1) {
      if (!usedStaticCache) {
        drawPlantedSoilSpace(ctx, cam, in.mirror);
      }
      drawPlantedShadows(ctx, cam);
      pushPlantedFlora3D(cam);
      for (size_t i = 0; i < fish.size(); i++) {
        drawQueue.push(fish[i].z, [this, &cam, i](Canvas2D& c) {
          drawAnimal(c, cam, fish[i]);
          if (fish[i].bite.active) drawBite(c, cam, fish[i]);
        });
      }
      for (size_t i = 0; i < motes.size(); i++) {
        drawMote(ctx, cam, motes[i], "#7ef58c", in.mirror);
      }
      for (size_t i = 0; i < bubbles.size(); i++) {
        drawQueue.push(bubbles[i].z, [this, &cam, i](Canvas2D& c) {
          drawBubble(c, cam, bubbles[i]);
        });
      }
      for (size_t i = 0; i < pearls.size(); i++) {
        drawQueue.push(pearls[i].z, [this, &cam, i](Canvas2D& c) {
          drawOxygenPearl(c, cam, pearls[i]);
        });
      }
    } else {
      if (!usedStaticCache) {
        drawTankSpace(ctx, cam, in.mirror);
      }
      drawMarineShadows(ctx, cam);
      for (size_t i = 0; i < fish.size(); i++) {
        float fz = fish[i].hasManta ? fish[i].manta.z : fish[i].z;
        drawQueue.push(fz, [this, &cam, i](Canvas2D& c) {
          drawAnimal(c, cam, fish[i]);
          if (fish[i].bite.active) drawBite(c, cam, fish[i]);
        });
      }
      for (size_t i = 0; i < motes.size(); i++) {
        drawMote(ctx, cam, motes[i], "#84c5cc", in.mirror);
      }
      for (size_t i = 0; i < bubbles.size(); i++) {
        drawQueue.push(bubbles[i].z, [this, &cam, i](Canvas2D& c) {
          drawBubble(c, cam, bubbles[i]);
        });
      }
      drawQueue.push(0.0f, [this, &cam](Canvas2D& c) {
        drawPlantsAndReef(c, cam);
      });
    }
    drawQueue.paint(ctx);

    // Sinking food pellets (fade out smoothly in the final 2s after landing on bottom for 10s)
    for (const auto& grain : food) {
      float fade = (grain.landedAge > 8.0f) ? clampf((10.0f - grain.landedAge) * 0.5f, 0.0f, 1.0f) : 1.0f;
      float alpha = (0.67f + 0.22f * sinf(simTime * 7.0f + grain.phase)) * fade;
      if (alpha <= 0.01f) continue;
      aquaPoint(ctx, grain.x, grain.y, 2.2f, "#ff9264", 0.20f * alpha);
      aquaPoint(ctx, grain.x, grain.y, 1.1f, "#ffca77", alpha);
    }

    // Water disturbance ripples
    const char* ripCol = (tankMode == 1) ? "#7affc6" : "#94e6df";
    for (const auto& rip : ripples) {
      float prog = rip.age / 0.88f;
      aquaStroke(ctx, ripCol, 0.58f, [&](Canvas2D& p) {
        p.ellipse(rip.x, rip.y, 2.0f + prog * rip.radius, 2.0f + prog * rip.radius * 0.73f, 0.0f, 0.0f, CyberCanvas::TAU);
      }, (1.0f - prog) * 0.58f);
    }

    // Interactive Tool 2: Holographic Fishing Rod, Bobber & Glowing Hook
    if (fishing.state != FISHING_IDLE) {
      bool biting   = (fishing.state == FISHING_BITING);
      bool landing  = (fishing.state == FISHING_LANDING);
      bool retract  = (fishing.state == FISHING_RETRACTING);
      float bob = biting ? (sinf(simTime * 20.0f) * 4.2f) : ((landing || retract) ? 0.0f : (sinf(simTime * 3.0f) * 1.2f));
      float rodX = fishing.rodX;
      float rodTipY = landing ? 0.0f : 2.0f;
      float lureX = fishing.lureX;
      float lureY = fishing.lureY + bob;
      float bobberX = (landing || retract)
        ? mixf(rodX, lureX, 0.35f)
        : (rodX + (lureX - rodX) * 0.25f);
      float bobberY = (landing || retract)
        ? fminf(22.0f, lureY - 10.0f)
        : (22.0f + (biting ? (5.5f + bob * 0.7f) : (bob * 0.4f)));
      const char* lineColor = landing ? "#8ffcff" : "#b9ece8";
      const char* lureColor = (biting || landing) ? "#ff819f" : (fishing.baitColor ? fishing.baitColor : "#ffca77");

      if (lureY > -18.0f) {
        aquaStroke(ctx, lineColor, landing ? 1.05f : 0.85f, [&](Canvas2D& p) {
          p.moveTo(rodX, rodTipY);
          if (landing || retract || bobberY < 4.0f) {
            // 提竿上鱼与收线时鱼线紧绷拉直，展现真实拉力感
            p.lineTo(lureX, fmaxf(-16.0f, lureY));
          } else {
            p.lineTo(bobberX, bobberY);
            p.quadraticCurveTo(
              (bobberX + lureX) * 0.5f + (biting ? 0.0f : (sinf(simTime * 2.1f) * 4.0f)),
              (bobberY + lureY) * 0.5f,
              lureX, lureY
            );
          }
        }, landing ? 0.92f : 0.78f);
      }
      aquaPoint(ctx, rodX, 3.0f, 1.5f, "#85e0c9", 0.85f);
      if (bobberY > -4.0f) {
        aquaPoint(ctx, bobberX, bobberY, 2.5f, "#ff819f", 0.92f);
      }
      if (lureY > -12.0f) {
        aquaStroke(ctx, lureColor, 1.15f, [&](Canvas2D& p) {
          p.arc(lureX + 2.0f, lureY + 2.0f, 3.0f, CyberCanvas::PI_F * 0.2f, CyberCanvas::PI_F * 1.25f);
        }, 0.95f);
        aquaPoint(ctx, lureX, lureY, (biting || landing) ? 2.8f : 2.0f, lureColor, 0.95f);
      }
      if (biting) {
        float ring = 5.0f + fmodf(simTime * 18.0f, 11.0f);
        aquaStroke(ctx, "#ff819f", 0.85f, [&](Canvas2D& p) {
          p.arc(lureX, lureY, ring, 0.0f, CyberCanvas::TAU);
        }, 0.78f);
      } else if (landing && fishing.breachedSurface && lureY > -22.0f) {
        // 鱼跃出水面瞬间的全息V形飞溅水花弧
        float sp = clampf((22.0f - lureY) / 40.0f, 0.0f, 1.0f);
        float spreadX = 6.0f + sp * 15.0f;
        float liftY = 4.0f + sinf(sp * CyberCanvas::PI_F) * 11.0f;
        aquaStroke(ctx, "#9ef9ff", 0.9f, [&](Canvas2D& p) {
          p.moveTo(lureX - 3.0f, 22.0f);
          p.quadraticCurveTo(lureX - spreadX * 0.6f, 22.0f - liftY, lureX - spreadX, 23.0f);
          p.moveTo(lureX + 3.0f, 22.0f);
          p.quadraticCurveTo(lureX + spreadX * 0.6f, 22.0f - liftY, lureX + spreadX, 23.0f);
        }, (1.0f - sp) * 0.82f);
      }
    }

    // Interactive Tool 3: Holographic Hand
    if (hand.active) {
      const char* handColor = (hand.caughtFishId != 0) ? "#ffca77" : (hand.grabbing ? "#ff9e76" : "#6ef7ff");
      float spread = hand.grabbing ? 0.55f : 1.0f;
      aquaStroke(ctx, handColor, 1.2f, [&](Canvas2D& p) {
        p.ellipse(hand.x, hand.y + 3.0f, 6.5f * spread + 2.0f, 5.5f, 0.0f, 0.0f, CyberCanvas::TAU);
        p.moveTo(hand.x - 4.0f, hand.y + 8.0f); p.lineTo(hand.x - 4.0f, hand.y + 15.0f);
        p.moveTo(hand.x + 4.0f, hand.y + 8.0f); p.lineTo(hand.x + 4.0f, hand.y + 15.0f);
        static constexpr float FINGERS[5][2] = {
          {-7.0f, -5.0f}, {-2.5f, -8.0f}, {2.5f, -8.0f}, {7.0f, -5.0f}, {-10.0f, 1.0f}
        };
        for (int i = 0; i < 5; i++) {
          float fx = FINGERS[i][0], fy = FINGERS[i][1];
          p.moveTo(hand.x + fx * 0.45f * spread, hand.y);
          p.lineTo(hand.x + fx * spread, hand.y + fy * (hand.grabbing ? 0.75f : 1.0f));
        }
      }, 0.92f);
    }

    ctx.restore();
  }
};
