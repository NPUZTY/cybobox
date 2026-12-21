#pragma once
/*
 * Cybobox · 全息生物运动学与体积壳体 C++ 原生加速算子库 (1:1 Zero-Loss HoloBio Accelerator)
 * -----------------------------------------------------------------------------------------
 * 为 Lua 5.4 动态引擎 (`holo.*`) 提供与原生 C++ `AquariumScene` 100% 几何/像素级完全一致的
 * 3D 脊柱行波投影、72 点凸包体积鱼身、15 截面远洋巨物 B 样条、远近深度拆分肋线、
 * 17 种全息水生生物、柔性海藻/草缸羽状水草以及 O(N^2) 3D 鱼群流体集群原生算子。
 * 全程零堆内存分配 (Zero malloc/free)、姿态三角矩阵单次预计算 + 高精度 LUT 超越函数加速。
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#ifdef ARDUINO
#include <esp_heap_caps.h>
#endif
#include "../canvas2d.h"
#include "../holo3d.h"

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("O3")
#endif

namespace HoloBioAccel {

using CyberCanvas::Canvas2D;
using CyberCanvas::Color;
using CyberCanvas::TAU;
using CyberCanvas::PI_F;
using Holo3D::ProjPt;
using Holo3D::Vec3;

static constexpr float BIO_FOCAL = 205.0f;
static constexpr float BIO_VANISH_Y = 112.0f;
static constexpr float BIO_FLOOR_Y = 218.0f;
static constexpr float BIO_BED_Y = 226.0f;
static constexpr float BIO_SWALLOW_TIME = 0.28f;

enum BioKind : int {
  BIO_TETRA = 0,
  BIO_TANG = 1,
  BIO_RAY = 2,
  BIO_JELLY = 3,
  BIO_PUFFER = 4,
  BIO_CLOWN = 5,
  BIO_SEAHORSE = 6,
  BIO_CRAB = 7,
  BIO_BETTA = 8,
  BIO_SHRIMP = 9,
  BIO_ALTUM = 10,
  BIO_BLACKTAIL = 11,
  BIO_SHARK = 12,
  BIO_WHALESHARK = 13,
  BIO_HAMMERHEAD = 14,
  BIO_WHALE = 15,
  BIO_TUNA = 16,
  BIO_KIND_COUNT = 17
};

static inline bool isShark(int k) {
  return k == BIO_SHARK || k == BIO_WHALESHARK || k == BIO_HAMMERHEAD;
}
static inline bool isOceanGiant(int k) {
  return isShark(k) || k == BIO_WHALE;
}
static inline bool isPelagicCruiser(int k) {
  return isOceanGiant(k) || k == BIO_TUNA;
}

static inline float clampf(float v, float lo, float hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}
static inline float mixf(float a, float b, float t) {
  return a + (b - a) * t;
}
static inline float unitf(float v) {
  return clampf(v, 0.0f, 1.0f);
}

struct BioSwimSpec {
  bool active;
  float cadence, thrust, depth, turn, body, width;
};

struct BioSpeciesSpec {
  float size, speed, snoutX, snoutY;
  const char* colors[3];
  BioSwimSpec swim;
};

static const BioSpeciesSpec BIO_SPECIES[BIO_KIND_COUNT] = {
  { 1.00f, 32.0f, 17.0f,  0.0f, { "#69efff", "#fb719e", "#ffde83" }, { true,  3.0f,  0.60f, 47.0f, 5.7f,  6.5f, 2.6f } },
  { 1.20f, 20.0f, 20.0f,  0.0f, { "#59bbff", "#ffe591", "#a992ff" }, { true,  1.9f,  0.27f, 53.0f, 3.4f,  2.7f, 4.4f } },
  { 1.20f, 28.0f, 17.0f,  1.0f, { "#6ef7ff", "#8c86ff", "#ffd080" }, { false, 0.0f,  0.0f,  0.0f,  0.0f,  0.0f, 0.0f } },
  { 1.00f,  8.0f,  0.0f,  0.0f, { "#bc8dff", "#ff83d7", "#70f7df" }, { false, 0.0f,  0.0f,  0.0f,  0.0f,  0.0f, 0.0f } },
  { 1.12f, 16.0f, 12.0f,  2.0f, { "#ffcb7d", "#91ffbc", "#ff96b7" }, { true,  3.9f,  0.19f, 44.0f, 3.3f,  0.9f, 6.3f } },
  { 1.06f, 20.0f, 18.0f,  0.0f, { "#ff9e76", "#f5ebcc", "#ff6cae" }, { true,  2.4f,  0.32f, 30.0f, 5.1f,  4.6f, 3.7f } },
  { 1.00f, 10.0f, 14.0f, -9.0f, { "#ffb371", "#f67fa8", "#fde193" }, { true,  6.4f,  0.07f, 25.0f, 2.8f,  0.0f, 2.8f } },
  { 1.05f, 15.0f,  0.0f, -4.0f, { "#ff819f", "#fdb974", "#ef8bd7" }, { false, 0.0f,  0.0f,  0.0f,  0.0f,  0.0f, 0.0f } },
  { 1.15f, 17.0f, 17.0f, -1.0f, { "#53eddb", "#ed74df", "#9691ff" }, { true,  1.55f, 0.42f, 49.0f, 3.8f,  4.3f, 3.0f } },
  { 1.00f, 12.0f,  8.0f,  1.0f, { "#ff9b94", "#ffe2ad", "#90f7e4" }, { true,  3.4f,  0.16f, 18.0f, 4.6f,  0.0f, 2.6f } },
  { 0.92f, 12.0f, 16.0f,  0.0f, { "#eef7ff", "#ffe099", "#c88238" }, { true,  1.45f, 0.22f, 44.0f, 3.0f,  1.8f, 1.9f } },
  { 0.78f, 54.0f, 16.5f,  0.0f, { "#dff7ff", "#7ee2f8", "#ffd98c" }, { true,  4.6f,  0.88f, 48.0f, 6.8f,  6.4f, 3.2f } },
  { 1.78f, 36.0f, 28.0f,  0.5f, { "#70e8ff", "#b8f6ff", "#dffbff" }, { true,  0.96f, 0.21f, 56.0f, 1.25f, 4.6f, 4.6f } },
  { 2.02f, 18.0f, 27.0f,  0.5f, { "#58d4ff", "#9cf2ff", "#fff5c8" }, { true,  0.68f, 0.14f, 58.0f, 1.05f, 3.8f, 5.8f } },
  { 1.74f, 28.5f, 25.0f,  0.5f, { "#5ef2e4", "#9effea", "#ffe699" }, { true,  0.94f, 0.20f, 54.0f, 1.35f, 4.9f, 4.2f } },
  { 2.92f, 12.5f, 34.0f,  1.4f, { "#52c8ff", "#98ebff", "#e8fbff" }, { true,  0.48f, 0.12f, 44.0f, 0.65f, 7.8f, 7.8f } },
  { 1.38f, 78.0f, 22.0f,  0.2f, { "#56e8ff", "#c4f6ff", "#ffe084" }, { true,  2.55f, 0.34f, 56.0f, 1.85f, 4.2f, 3.4f } },
};

struct RibSegFixed {
  ProjPt pts[12];
  int count;
  float d;
  bool near;
  int ord;
};

// ===== PSRAM Pre-baked Math, Catmull-Rom Profiles & Scratch Buffers (Zero Stack / Zero DRAM .bss!) =====
struct AccelTables {
  float sinLut[513];
  float pow170[129]; // u in [0, 1.20]
  float pow148[129];
  float pow145[129];
  float pow205[129];
  float prof9[BIO_KIND_COUNT][9][3];
  float prof15[5][15][3]; // index = kind - BIO_SHARK (12..16)
  // Single-core render scratch buffers (eliminates >8KB stack usage on ESP32 FreeRTOS loopTask!)
  ProjPt hullOrd[112];
  ProjPt hullLower[112];
  ProjPt hullUpper[112];
  ProjPt scratchIn[112];
  ProjPt scratchHull[112];
  RibSegFixed scratchRibs[8];
};

static inline AccelTables*& tablesPtr() {
  static AccelTables* p = nullptr;
  return p;
}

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

static inline AccelTables& ensureTablesMut() {
  AccelTables*& tp = tablesPtr();
  if (tp) return *tp;
#ifdef ARDUINO
  // Prefer 1-cycle zero-wait-state internal SRAM for LUTs + convex-hull sort scratch (only 17KB, leaving >100KB free DRAM!)
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= sizeof(AccelTables) + 72u * 1024u &&
      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) >= sizeof(AccelTables)) {
    tp = (AccelTables*)heap_caps_malloc(sizeof(AccelTables), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  }
  if (!tp) tp = (AccelTables*)ps_malloc(sizeof(AccelTables));
#endif
  if (!tp) tp = (AccelTables*)malloc(sizeof(AccelTables));

  for (int i = 0; i <= 512; i++) {
    tp->sinLut[i] = sinf((float)i * (TAU / 512.0f));
  }
  for (int i = 0; i <= 128; i++) {
    float u = (float)i * (1.20f / 128.0f);
    tp->pow170[i] = powf(u, 1.70f);
    tp->pow148[i] = powf(u, 1.48f);
    tp->pow145[i] = powf(u, 1.45f);
    tp->pow205[i] = powf(u, 2.05f);
  }

  static const float P_TETRA[5][3]      = {{-12,1.0f,0.9f},{-7,3.5f,1.8f},{1,4.4f,2.6f},{9,3.4f,2.1f},{17,0.6f,0.6f}};
  static const float P_TANG[6][3]       = {{-12,1.4f,1.6f},{-7,7.2f,3.1f},{1,10.0f,4.9f},{10,7.5f,3.8f},{15,3.4f,2.3f},{20,0.7f,0.7f}};
  static const float P_CLOWN[5][3]      = {{-12,1.5f,1.5f},{-7,5.9f,3.1f},{2,7.7f,4.2f},{12,6.1f,3.6f},{17.5f,2.5f,1.3f}};
  static const float P_BETTA[5][3]      = {{-11,1.2f,0.8f},{-6,4.1f,2.5f},{2,5.7f,3.2f},{10,4.3f,2.2f},{17,0.8f,0.7f}};
  static const float P_SHRIMP[5][3]     = {{-3,2.8f,2.0f},{1,3.7f,3.1f},{6,4.3f,3.4f},{10,2.8f,2.2f},{12,0.7f,0.6f}};
  static const float P_ALTUM[6][3]      = {{-9.5f,1.4f,0.6f},{-4.5f,9.2f,1.3f},{2.0f,13.4f,1.8f},{8.0f,8.2f,1.6f},{12.5f,3.2f,1.0f},{16.0f,0.5f,0.4f}};
  static const float P_BLACKTAIL[5][3]  = {{-11.5f,1.3f,1.2f},{-6.0f,4.2f,2.6f},{1.5f,5.2f,3.4f},{9.5f,3.9f,2.6f},{16.8f,0.7f,0.7f}};
  static const float P_SHARK[6][3]      = {{-22.5f,1.2f,1.1f},{-12.5f,3.4f,2.8f},{-1.0f,6.0f,4.5f},{10.0f,5.7f,4.3f},{19.8f,3.5f,2.9f},{28.5f,0.6f,0.8f}};
  static const float P_WHALESHARK[6][3] = {{-22.0f,1.4f,1.3f},{-12.0f,4.0f,3.6f},{-1.0f,6.4f,5.6f},{10.5f,6.2f,6.0f},{20.5f,4.6f,5.8f},{27.5f,2.0f,5.2f}};
  static const float P_HAMMERHEAD[6][3] = {{-22.0f,1.2f,1.0f},{-12.5f,3.1f,2.5f},{-1.0f,5.4f,4.0f},{10.0f,5.1f,3.8f},{18.8f,3.1f,2.6f},{24.8f,1.1f,1.8f}};
  static const float P_WHALE[7][3]      = {{-30.5f,1.8f,1.5f},{-19.0f,4.5f,3.6f},{-7.0f,7.7f,6.2f},{4.5f,9.2f,7.8f},{16.0f,8.8f,7.8f},{26.5f,6.0f,6.2f},{34.5f,1.9f,3.4f}};
  static const float P_TUNA[6][3]       = {{-17.5f,1.0f,0.9f},{-10.2f,3.4f,2.4f},{-1.5f,6.4f,4.2f},{7.8f,6.6f,4.4f},{15.8f,4.0f,2.8f},{22.2f,0.6f,0.9f}};

  for (int k = 0; k < BIO_KIND_COUNT; k++) {
    const float (*ctrl)[3] = P_TETRA;
    int nCtrl = 5;
    if      (k == BIO_TANG)       { ctrl = P_TANG;       nCtrl = 6; }
    else if (k == BIO_CLOWN)      { ctrl = P_CLOWN;      nCtrl = 5; }
    else if (k == BIO_BETTA)      { ctrl = P_BETTA;      nCtrl = 5; }
    else if (k == BIO_SHRIMP)     { ctrl = P_SHRIMP;     nCtrl = 5; }
    else if (k == BIO_ALTUM)      { ctrl = P_ALTUM;      nCtrl = 6; }
    else if (k == BIO_BLACKTAIL)  { ctrl = P_BLACKTAIL;  nCtrl = 5; }
    else if (k == BIO_SHARK)      { ctrl = P_SHARK;      nCtrl = 6; }
    else if (k == BIO_WHALESHARK) { ctrl = P_WHALESHARK; nCtrl = 6; }
    else if (k == BIO_HAMMERHEAD) { ctrl = P_HAMMERHEAD; nCtrl = 6; }
    else if (k == BIO_WHALE)      { ctrl = P_WHALE;      nCtrl = 7; }
    else if (k == BIO_TUNA)       { ctrl = P_TUNA;       nCtrl = 6; }
    sampleSmoothProfile(ctrl, nCtrl, 9, tp->prof9[k]);
  }
  sampleSmoothProfile(P_SHARK,      6, 15, tp->prof15[0]);
  sampleSmoothProfile(P_WHALESHARK, 6, 15, tp->prof15[1]);
  sampleSmoothProfile(P_HAMMERHEAD, 6, 15, tp->prof15[2]);
  sampleSmoothProfile(P_WHALE,      7, 15, tp->prof15[3]);
  sampleSmoothProfile(P_TUNA,       6, 15, tp->prof15[4]);
  return *tp;
}

static inline const AccelTables& ensureTables() {
  return ensureTablesMut();
}

static inline float fastSinf(const AccelTables& tb, float rad) {
  float idx = rad * (512.0f / TAU);
  int i = (int)floorf(idx);
  float frac = idx - (float)i;
  int m = i & 511;
  return tb.sinLut[m] + (tb.sinLut[m + 1] - tb.sinLut[m]) * frac;
}
static inline float fastCosf(const AccelTables& tb, float rad) {
  return fastSinf(tb, rad + (PI_F * 0.5f));
}
static inline float lutPow(const float* lut129, float u) {
  if (u <= 0.0f) return 0.0f;
  float idx = u * (128.0f / 1.20f);
  if (idx >= 128.0f) return lut129[128];
  int i = (int)idx;
  float f = idx - (float)i;
  return lut129[i] + (lut129[i + 1] - lut129[i]) * f;
}

static inline float depthScale(float z) {
  return BIO_FOCAL / fmaxf(35.0f, BIO_FOCAL - z);
}

static inline ProjPt projectSpace(float camCx, float x, float yScreen, float z) {
  float sc = BIO_FOCAL / fmaxf(24.0f, BIO_FOCAL - z);
  return {
    camCx + (x - 160.0f) * sc,
    BIO_VANISH_Y + (yScreen + z * 0.24f - BIO_VANISH_Y) * sc,
    z,
    sc
  };
}

// ===== Drawing Helpers Matching aquarium_scene.h 1:1 =====
template <typename PathFn>
static inline void aquaStroke(Canvas2D& ctx, const char* cssColor, float weight, PathFn&& traceFn, float brightness = 1.0f) {
  if (brightness <= 0.004f || weight <= 0.01f) return;
  ctx.beginPath();
  traceFn(ctx);
  ctx.strokeDualGlow(Color::fromCss(cssColor), weight, brightness, 0.95f, 0.20f);
}

template <typename PathFn>
static inline void fastAquaStroke(Canvas2D& ctx, const char* cssColor, float weight, PathFn&& traceFn, float brightness = 1.0f) {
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

static inline void traceSlicePts(Canvas2D& ctx, const ProjPt* pts, int n, bool closed = false) {
  if (n <= 0) return;
  ctx.moveTo(pts[0].x, pts[0].y);
  for (int i = 1; i < n; i++) ctx.lineTo(pts[i].x, pts[i].y);
  if (closed) ctx.closePath();
}

static inline void traceBSplineSlice(Canvas2D& ctx, const ProjPt* pts, int n, bool closed = false) {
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

// ===== Zero-Heap Zero-Stack 2D Monotone-Chain Convex Hull & Depth-Split Ribs =====
static inline int boundaryFixed(const ProjPt* points, int n, ProjPt* out) {
  if (n <= 3) {
    for (int i = 0; i < n; i++) out[i] = points[i];
    return n;
  }
  AccelTables& tb = ensureTablesMut();
  ProjPt* ord = tb.hullOrd;
  ProjPt* lower = tb.hullLower;
  ProjPt* upper = tb.hullUpper;
  int cnt = std::min(n, 112);
  memcpy(ord, points, (size_t)cnt * sizeof(ProjPt));
  std::sort(ord, ord + cnt, [](const ProjPt& a, const ProjPt& b) {
    return (a.x != b.x) ? (a.x < b.x) : (a.y < b.y);
  });
  int ln = 0;
  for (int i = 0; i < cnt; i++) {
    const ProjPt& p = ord[i];
    while (ln > 1) {
      const ProjPt& a = lower[ln - 2];
      const ProjPt& b = lower[ln - 1];
      if ((b.x - a.x) * (p.y - a.y) > (b.y - a.y) * (p.x - a.x)) break;
      ln--;
    }
    lower[ln++] = p;
  }
  if (ln > 0) ln--;

  int un = 0;
  for (int i = cnt - 1; i >= 0; i--) {
    const ProjPt& p = ord[i];
    while (un > 1) {
      const ProjPt& a = upper[un - 2];
      const ProjPt& b = upper[un - 1];
      if ((b.x - a.x) * (p.y - a.y) > (b.y - a.y) * (p.x - a.x)) break;
      un--;
    }
    upper[un++] = p;
  }
  if (un > 0) un--;

  memcpy(out, lower, (size_t)ln * sizeof(ProjPt));
  memcpy(out + ln, upper, (size_t)un * sizeof(ProjPt));
  return ln + un;
}

static inline void ribSectionsFixed(const ProjPt* ring, int ringLen, float centerD,
                                    RibSegFixed* ribs, int& ribCount, int maxRibs) {
  int n = ringLen - 1;
  if (n < 2 || ribCount >= maxRibs) return;
  float minD = ring[0].d, maxD = ring[0].d;
  for (int i = 1; i < n; i++) {
    if (ring[i].d < minD) minD = ring[i].d;
    if (ring[i].d > maxD) maxD = ring[i].d;
  }
  float middle = (maxD + minD) * 0.5f;
  int start = -1;
  for (int i = 0; i < n; i++) {
    if (ring[i].d < middle && ring[(i + 1) % n].d >= middle) { start = i; break; }
  }
  if (start < 0) start = 0;
  ProjPt grp[12];
  int gn = 0;
  grp[gn++] = ring[start];
  bool near = true;
  for (int i = 1; i <= n; i++) {
    const ProjPt& a = ring[(start + i - 1) % n];
    const ProjPt& b = ring[(start + i) % n];
    bool front = ((a.d + b.d) * 0.5f >= middle);
    if (front != near && gn > 1) {
      if (ribCount < maxRibs) {
        RibSegFixed& dst = ribs[ribCount];
        memcpy(dst.pts, grp, (size_t)gn * sizeof(ProjPt));
        dst.count = gn;
        dst.d = centerD + (near ? 1.0f : -1.0f);
        dst.near = near;
        dst.ord = ribCount;
        ribCount++;
      }
      gn = 0;
      grp[gn++] = a;
    }
    if (gn < 12) grp[gn++] = b;
    near = front;
  }
  if (gn > 1 && ribCount < maxRibs) {
    RibSegFixed& dst = ribs[ribCount];
    memcpy(dst.pts, grp, (size_t)gn * sizeof(ProjPt));
    dst.count = gn;
    dst.d = centerD + (near ? 1.0f : -1.0f);
    dst.near = near;
    dst.ord = ribCount;
    ribCount++;
  }
}

static inline void drawVolumetricCoatFixed(Canvas2D& ctx, const ProjPt* outline, int nOut,
                                           const char* edgeCss, const char* fillCss,
                                           float fillAlpha = 1.0f,
                                           RibSegFixed* ribs = nullptr, int nRibs = 0,
                                           const char* ribCss = nullptr,
                                           bool useBSpline = false) {
  if (nOut < 3) return;
  auto traceOut = [&](Canvas2D& p) {
    if (useBSpline) traceBSplineSlice(p, outline, nOut, true);
    else traceSlicePts(p, outline, nOut, true);
  };

  float prevA = ctx.globalAlpha;
  ctx.beginPath();
  traceOut(ctx);
  ctx.fillStyle = fillCss;
  ctx.globalAlpha = prevA * fillAlpha;
  ctx.fill();
  ctx.globalAlpha = prevA;

  if (ribs && nRibs > 0) {
    for (int i = 1; i < nRibs; i++) {
      RibSegFixed cur = ribs[i];
      int j = i - 1;
      while (j >= 0 && (ribs[j].d > cur.d || (ribs[j].d == cur.d && ribs[j].ord > cur.ord))) {
        ribs[j + 1] = ribs[j];
        j--;
      }
      ribs[j + 1] = cur;
    }
    const char* rCol = ribCss ? ribCss : edgeCss;
    for (int s = 0; s < nRibs;) {
      bool isNear = ribs[s].near;
      int e = s + 1;
      while (e < nRibs && ribs[e].near == isNear) e++;
      aquaStroke(ctx, rCol, isNear ? 0.54f : 0.42f, [&](Canvas2D& p) {
        for (int i = s; i < e; i++) traceSlicePts(p, ribs[i].pts, ribs[i].count, false);
      }, isNear ? 0.19f : 0.06f);
      s = e;
    }
  }
  aquaStroke(ctx, edgeCss, 0.95f, traceOut, 1.0f);
}

// ===== Precomputed Creature 3D Pose & Exact Spine-Wave Kinematics =====
struct BioPose {
  int kind = 0;
  float x = 160.0f, y = 120.0f, z = 0.0f, size = 1.0f;
  float yaw = 0.0f, pitch = 0.0f, roll = 0.0f;
  float beat = 0.0f, effort = 0.65f, bend = 0.0f, inflate = 0.0f;
  float perch = 0.0f, stride = 0.0f, vx = 0.0f, vz = 0.0f;
  float bell = 0.0f, trailX = 0.0f, trailZ = 0.0f, trailStretch = 0.0f;
  float tailEscape = 0.0f, phase = 0.0f;
  bool isCherry = false;
  bool hasManta = false;
  float mYaw = 0.0f, mPitch = 0.0f, mRoll = 0.0f, mZ = 0.0f, mPhase = 0.0f, mEffort = 0.8f, mTurnBias = 0.0f;
  bool biteActive = false;
  float biteX = 0.0f, biteY = 0.0f, biteAge = 0.0f;
  float camCx = 160.0f;

  // Cached per-creature trig & 3x3 world transform
  float cy = 1.0f, sy = 0.0f, cp = 1.0f, sp = 0.0f, cr = 1.0f, sr = 0.0f;
  float m00 = 1, m01 = 0, m02 = 0;
  float m10 = 0, m11 = 1, m12 = 0;
  float m20 = 0, m21 = 0, m22 = 1;
  float scale = 1.0f;
  bool swActive = true;
  float swBody = 6.5f, swWidth = 2.6f;

  // Stateful ProjectedPath cursor
  float psx = 0.0f, psy = 0.0f, pss = 0.0f;

  void prepare() {
    int k = (kind >= 0 && kind < BIO_KIND_COUNT) ? kind : 0;
    kind = k;
    swActive = BIO_SPECIES[k].swim.active;
    swBody   = BIO_SPECIES[k].swim.body;
    swWidth  = BIO_SPECIES[k].swim.width;

    cy = cosf(yaw); sy = sinf(yaw);
    cp = cosf(pitch); sp = sinf(pitch);
    cr = cosf(roll); sr = sinf(roll);

    // Exact match to swimmerWorld:
    // down = y*cr - side*sr; lateral = y*sr + side*cr;
    // forward = x*cp - down*sp; vertical = x*sp + down*cp;
    // across = forward*cy - lateral*sy; depth = forward*sy + lateral*cy;
    m00 = (cp * cy) * size;
    m01 = (-cr * sp * cy - sr * sy) * size;
    m02 = ( sr * sp * cy - cr * sy) * size;

    m10 = (sp) * size;
    m11 = (cr * cp) * size;
    m12 = (-sr * cp) * size;

    m20 = (cp * sy) * size;
    m21 = (-cr * sp * sy + sr * cy) * size;
    m22 = ( sr * sp * sy + cr * cy) * size;

    scale = size * depthScale(z);
  }

  inline Vec3 worldPt(const AccelTables& tb, float lx, float ly, float side = 0.0f) const {
    if (kind == BIO_WHALE) {
      float eff = clampf(0.62f + 0.48f * effort, 0.55f, 1.15f);
      float u = clampf((28.0f - lx) * (1.0f / 68.0f), 0.0f, 1.14f);
      float wavePh = beat - u * 3.15f;
      float env = lutPow(tb.pow148, u);
      float headNod = (1.0f - u) * fastSinf(tb, beat + 0.45f) * 0.95f;
      ly += headNod + env * (fastSinf(tb, wavePh) + 0.16f * fastSinf(tb, wavePh * 2.0f - 0.5f)) * 7.8f * eff;
      side += env * fastSinf(tb, wavePh * 0.5f) * 0.55f - env * bend * 0.35f;
    } else if (isShark(kind)) {
      float eff = clampf(0.62f + 0.52f * effort, 0.55f, 1.22f);
      float u = clampf((20.0f - lx) * (1.0f / 54.0f), 0.0f, 1.18f);
      float wavePh = beat - u * 3.25f;
      float env = lutPow(tb.pow145, u);
      side += env * ((fastSinf(tb, wavePh) + 0.18f * fastSinf(tb, wavePh * 2.0f - 0.4f)) * swBody * 1.42f * eff - bend * 0.72f);
      ly += env * fastSinf(tb, wavePh - 0.85f) * 1.55f * eff;
    } else if (kind == BIO_TUNA) {
      float u = clampf((4.0f - lx) * (1.0f / 34.0f), 0.0f, 1.18f);
      float wavePh = beat - u * 2.95f;
      side += lutPow(tb.pow205, u) * swBody * fastSinf(tb, wavePh) * clampf(0.75f + 0.35f * effort, 0.65f, 1.25f);
    } else if (swActive && swBody > 0.0f) {
      float rear = clampf((9.0f - lx) * (1.0f / 36.0f), 0.0f, 1.18f);
      if (rear > 0.0f) {
        float ph = beat - rear * 3.55f;
        float amp = lutPow(tb.pow170, rear) * swBody;
        side += amp * ((fastSinf(tb, ph) + 0.16f * fastSinf(tb, ph * 2.0f)) * effort - bend * 0.80f);
        ly += amp * fastCosf(tb, ph - 0.4f) * effort * 0.24f;
      }
    }
    return {
      x + m00 * lx + m01 * ly + m02 * side,
      y + m10 * lx + m11 * ly + m12 * side,
      z + m20 * lx + m21 * ly + m22 * side
    };
  }

  inline ProjPt projectPt(const AccelTables& tb, float lx, float ly, float side = 0.0f) const {
    Vec3 w = worldPt(tb, lx, ly, side);
    float sc = BIO_FOCAL / fmaxf(24.0f, BIO_FOCAL - w[2]);
    return {
      camCx + (w[0] - 160.0f) * sc,
      BIO_VANISH_Y + (w[1] + w[2] * 0.24f - BIO_VANISH_Y) * sc,
      w[2],
      sc
    };
  }

  inline Vec3 mouthWorld(const AccelTables& tb) const {
    if (hasManta || kind == BIO_RAY) {
      float cyM = cosf(mYaw), syM = sinf(mYaw);
      float cpM = cosf(mPitch), spM = sinf(mPitch);
      float crM = cosf(mRoll), srM = sinf(mRoll);
      float down = 1.0f * crM;
      float right = 1.0f * srM;
      float forward = 17.0f * cpM - down * spM;
      float vertical = 17.0f * spM + down * cpM;
      float across = forward * cyM - right * syM;
      float depth = forward * syM + right * cyM;
      return { x + across * size, y + vertical * size, mZ + depth * size };
    }
    if (kind == BIO_JELLY) return { x, y + 4.0f * size, z };
    const BioSpeciesSpec& spSpec = BIO_SPECIES[kind];
    float forward = (kind == BIO_CRAB) ? 0.0f : spSpec.snoutX;
    float down = (kind == BIO_CRAB) ? -4.0f : spSpec.snoutY;
    float side = (kind == BIO_CRAB) ? 6.0f : 0.0f;
    float nose = (kind == BIO_PUFFER) ? (forward + 7.0f * inflate) : forward;
    return worldPt(tb, nose, down, side);
  }

  // ProjectedPath methods (12-step quadratic & 14-step cubic 3D spine-waved subdivision!)
  inline void pBegin(Canvas2D& ctx) {
    psx = 0.0f; psy = 0.0f; pss = 0.0f;
    ctx.beginPath();
  }
  inline void pMove(Canvas2D& ctx, const AccelTables& tb, float lx, float ly, float side = 0.0f) {
    ProjPt p = projectPt(tb, lx, ly, side);
    ctx.moveTo(p.x, p.y);
    psx = lx; psy = ly; pss = side;
  }
  inline void pLine(Canvas2D& ctx, const AccelTables& tb, float lx, float ly, float side = 0.0f) {
    ProjPt p = projectPt(tb, lx, ly, side);
    ctx.lineTo(p.x, p.y);
    psx = lx; psy = ly; pss = side;
  }
  inline void pQuad(Canvas2D& ctx, const AccelTables& tb, float x1, float y1, float lx, float ly,
                    float controlSide = 0.0f, float side = 0.0f) {
    constexpr int STEPS = 12;
    for (int i = 1; i <= STEPS; i++) {
      float t = (float)i * (1.0f / (float)STEPS);
      float u = 1.0f - t;
      float a = u * u, b = 2.0f * t * u, c = t * t;
      ProjPt p = projectPt(
        tb,
        a * psx + b * x1 + c * lx,
        a * psy + b * y1 + c * ly,
        a * pss + b * controlSide + c * side
      );
      ctx.lineTo(p.x, p.y);
    }
    psx = lx; psy = ly; pss = side;
  }
  inline void pBez(Canvas2D& ctx, const AccelTables& tb, float x1, float y1, float x2, float y2, float lx, float ly) {
    constexpr int STEPS = 14;
    for (int i = 1; i <= STEPS; i++) {
      float t = (float)i * (1.0f / (float)STEPS);
      float u = 1.0f - t;
      float a = u * u * u, b = 3.0f * u * u * t, c = 3.0f * u * t * t, d = t * t * t;
      ProjPt p = projectPt(
        tb,
        a * psx + b * x1 + c * x2 + d * lx,
        a * psy + b * y1 + c * y2 + d * ly,
        a * pss
      );
      ctx.lineTo(p.x, p.y);
    }
    psx = lx; psy = ly; pss = 0.0f;
  }
  inline void pEnd(Canvas2D& ctx, const char* col, float weight, float brightness = 1.0f) {
    if (brightness <= 0.004f || weight <= 0.01f) return;
    ctx.strokeStyle = col;
    ctx.lineWidth = weight * 1.05f;
    ctx.globalAlpha = clampf(brightness, 0.0f, 1.0f);
    ctx.stroke();
    ctx.globalAlpha = 1.0f;
  }
};

struct StepResult { float travel, lift; };
static inline StepResult footstep(float distance, float offset, float stepLength, float lift) {
  float cycle = distance / stepLength + offset;
  float phase = cycle - floorf(cycle);
  if (phase < 0.64f) return { stepLength * (0.32f - phase), 0.0f };
  float swing = (phase - 0.64f) / 0.36f;
  return { stepLength * (0.64f * swing - 0.32f), sinf(PI_F * swing) * lift };
}

static inline bool getPectoralSpec(int kind, float out[4]) {
  switch (kind) {
    case BIO_TETRA:      out[0]= 4.0f; out[1]= 1.4f; out[2]= 4.8f; out[3]= 2.8f; return true;
    case BIO_TANG:       out[0]= 6.0f; out[1]= 0.0f; out[2]= 9.0f; out[3]= 6.0f; return true;
    case BIO_PUFFER:     out[0]= 4.5f; out[1]= 0.3f; out[2]= 6.8f; out[3]= 5.6f; return true;
    case BIO_CLOWN:      out[0]= 5.4f; out[1]= 1.0f; out[2]= 6.2f; out[3]= 4.9f; return true;
    case BIO_SEAHORSE:   out[0]= 0.0f; out[1]=-9.2f; out[2]= 4.6f; out[3]= 4.7f; return true;
    case BIO_BETTA:      out[0]= 5.0f; out[1]= 2.0f; out[2]= 5.6f; out[3]= 4.2f; return true;
    case BIO_ALTUM:      out[0]= 4.5f; out[1]= 1.5f; out[2]= 5.2f; out[3]= 3.8f; return true;
    case BIO_BLACKTAIL:  out[0]= 4.8f; out[1]= 1.6f; out[2]= 4.8f; out[3]= 3.6f; return true;
    case BIO_SHARK:      out[0]= 9.8f; out[1]= 2.8f; out[2]=16.0f; out[3]= 9.8f; return true;
    case BIO_WHALESHARK: out[0]=10.2f; out[1]= 3.2f; out[2]=17.2f; out[3]=10.6f; return true;
    case BIO_HAMMERHEAD: out[0]= 9.2f; out[1]= 2.6f; out[2]=15.2f; out[3]= 9.4f; return true;
    case BIO_WHALE:      out[0]=12.2f; out[1]= 4.8f; out[2]=22.0f; out[3]=11.4f; return true;
    case BIO_TUNA:       out[0]= 7.2f; out[1]= 2.0f; out[2]=10.8f; out[3]= 5.2f; return true;
    default: return false;
  }
}

static inline void drawBioFin(Canvas2D& ctx, const AccelTables& tb, BioPose& pose,
                              const char* color, float tail, float reach, float span, float root = -12.0f) {
  pose.pBegin(ctx);
  pose.pMove(ctx, tb, root, tail * 0.22f);
  pose.pBez(ctx, tb, root - 4.0f, tail * 0.42f - 3.0f, -reach + 4.0f, tail - span, -reach, tail - span);
  pose.pQuad(ctx, tb, -reach + 5.0f, tail, -reach, tail + span);
  pose.pBez(ctx, tb, -reach + 3.0f, tail + span, root - 3.0f, tail * 0.45f + 4.0f, root, tail * 0.22f);
  pose.pEnd(ctx, color, 0.97f, 1.0f);
}

static inline void drawBioPectoral(Canvas2D& ctx, const AccelTables& tb, BioPose& pose,
                                   float side, float brightness, const char* c0, const char* c1) {
  if (brightness <= 0.004f) return;
  float spec[4];
  if (!getPectoralSpec(pose.kind, spec)) return;
  float px = spec[0], py = spec[1], length = spec[2], span = spec[3];
  float root = side * pose.swWidth * (1.0f + pose.inflate * 0.32f);
  float angle = pose.beat + side * ((pose.kind == BIO_CLOWN) ? 0.8f : 0.31f) + pose.bend * side;
  if (isPelagicCruiser(pose.kind)) {
    float sweep = (pose.kind == BIO_WHALE) ? 0.24f : 0.26f;
    float flexWave = fastSinf(tb, pose.beat - 0.95f + side * 0.25f) * pose.effort;
    float out = span * (0.58f + 0.28f * fastSinf(tb, angle));
    float tip = px - length * (0.80f + 0.16f * fastCosf(tb, angle));
    float dip = py + span * (0.38f + 0.30f * flexWave);
    float backRoot = px - ((pose.kind == BIO_WHALE) ? 7.8f : 5.8f);
    ProjPt finPts[6] = {
      pose.projectPt(tb, px + 2.8f, py - 0.8f, root * 0.98f),
      pose.projectPt(tb, px - length * 0.26f, py + span * (sweep * 0.6f) + flexWave * 0.8f, root + side * out * 0.34f),
      pose.projectPt(tb, px - length * 0.58f, mixf(py, dip, 0.58f) + flexWave * 1.6f, root + side * out * 0.72f),
      pose.projectPt(tb, tip, dip + flexWave * 2.2f, root + side * out),
      pose.projectPt(tb, tip + length * 0.32f, mixf(dip, py, 0.45f) + flexWave * 0.9f, root + side * out * 0.56f),
      pose.projectPt(tb, backRoot, py + 0.8f, root * 0.94f)
    };
    ctx.beginPath();
    traceBSplineSlice(ctx, finPts, 6, true);
    ctx.fillStyle = "#04111b";
    ctx.globalAlpha = clampf(0.88f * brightness, 0.0f, 1.0f);
    ctx.fill();
    ctx.globalAlpha = 1.0f;
    fastAquaStroke(ctx, c0, 0.88f, [&](Canvas2D& p) { traceBSplineSlice(p, finPts, 6, true); }, brightness);
    return;
  }
  float out = span * (0.54f + 0.39f * fastSinf(tb, angle));
  float tip = px - length * (0.72f + 0.26f * fastCosf(tb, angle));
  float dip = py + span * (0.56f + 0.48f * fastCosf(tb, angle));
  pose.pBegin(ctx);
  pose.pMove(ctx, tb, px, py, root);
  pose.pQuad(ctx, tb, tip + 1.8f, dip - 2.6f, tip, dip, root + side * out * 0.54f, root + side * out);
  pose.pQuad(ctx, tb, tip + 2.3f, dip + 2.2f, px, py, root + side * out * 0.81f, root);
  pose.pEnd(ctx, c1, 0.75f, brightness);
}

static inline void drawBioDot(Canvas2D& ctx, const AccelTables& tb, const BioPose& pose,
                              float lx, float ly, float radius, const char* col, float side = 0.0f, float opacity = 1.0f) {
  ProjPt pt = pose.projectPt(tb, lx, ly, side);
  aquaPoint(ctx, pt.x, pt.y, radius * pose.scale, col, opacity);
}

static inline void drawBioEye(Canvas2D& ctx, const AccelTables& tb, const BioPose& pose,
                              float lx, float ly, float radius, const char* col) {
  float frontalLight = (pose.kind == BIO_SEAHORSE) ? 0.49f : 0.31f;
  float frontFactor = 1.0f + fminf(0.0f, pose.sy) * 0.94f;
  for (int sIdx = 0; sIdx < 2; sIdx++) {
    float side = (sIdx == 0) ? -1.0f : 1.0f;
    float vis = clampf((frontalLight + side * pose.cy * 0.77f) * frontFactor, 0.0f, 1.0f);
    if (vis > 0.025f) drawBioDot(ctx, tb, pose, lx, ly, radius, col, pose.swWidth * 0.76f * side, vis);
  }
}

// ===== 1:1 Volumetric Fish Body (15-Station Pelagic B-Spline OR 9×8=72-Pt Convex Hull + Depth-Split Ribs) =====
static inline void drawBioBody(Canvas2D& ctx, const AccelTables& tb, const BioPose& pose,
                               const char* edgeOverride = nullptr, const char* fillOverride = nullptr) {
  static constexpr float COS8[8] = { 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f };
  static constexpr float SIN8[8] = { 0.0f, 0.70710678f, 1.0f,  0.70710678f,  0.0f, -0.70710678f, -1.0f, -0.70710678f };
  int fk = pose.kind;

  AccelTables& mutTb = ensureTablesMut();
  if (isPelagicCruiser(fk)) {
    const auto& gprof = tb.prof15[fk - BIO_SHARK];
    ProjPt* outline = mutTb.scratchHull;
    for (int s = 0; s < 15; s++) {
      outline[s] = pose.projectPt(tb, gprof[s][0], -gprof[s][1], 0.0f);
      outline[29 - s] = pose.projectPt(tb, gprof[s][0], gprof[s][1], 0.0f);
    }
    RibSegFixed* ribs = mutTb.scratchRibs;
    int nRibs = 0;
    static constexpr int RIB_ST[3] = { 4, 7, 10 };
    for (int ri = 0; ri < 3; ri++) {
      int s = RIB_ST[ri];
      ProjPt ring[9];
      for (int ai = 0; ai < 8; ai++) {
        ring[ai] = pose.projectPt(tb, gprof[s][0], gprof[s][1] * COS8[ai], gprof[s][2] * SIN8[ai]);
      }
      ring[8] = ring[0];
      ProjPt ctr = pose.projectPt(tb, gprof[s][0], 0.0f, 0.0f);
      ribSectionsFixed(ring, 9, ctr.d, ribs, nRibs, 8);
    }
    const char* eCol = edgeOverride ? edgeOverride : BIO_SPECIES[fk].colors[0];
    const char* fCol = fillOverride ? fillOverride : ((fk == BIO_WHALE) ? "#030f1a" : "#05121b");
    drawVolumetricCoatFixed(ctx, outline, 30, eCol, fCol, 1.0f, ribs, nRibs, eCol, true);
    return;
  }

  float pufProf[9][3];
  const float (*prof)[3] = tb.prof9[fk];
  if (fk == BIO_PUFFER) {
    for (int i = 0; i < 9; i++) {
      float t = ((float)i - 4.0f) * 0.25f;
      float dep = sqrtf(fmaxf(0.0f, 1.0f - t * t));
      pufProf[i][0] = t * (12.0f + 7.0f * pose.inflate);
      pufProf[i][1] = 0.5f + dep * (9.0f + 8.0f * pose.inflate);
      pufProf[i][2] = 0.5f + dep * (6.5f + 9.8f * pose.inflate);
    }
    prof = pufProf;
  }

  float yOff = (fk == BIO_SHRIMP) ? -4.0f : 0.0f;
  ProjPt* allPts = mutTb.scratchIn;
  int nAll = 0;
  RibSegFixed* ribs = mutTb.scratchRibs;
  int nRibs = 0;
  for (int s = 0; s < 9; s++) {
    if (s == 4) {
      ProjPt ring[9];
      for (int ai = 0; ai < 8; ai++) {
        ProjPt pt = pose.projectPt(tb, prof[s][0], prof[s][1] * COS8[ai] + yOff, prof[s][2] * SIN8[ai]);
        allPts[nAll++] = pt;
        ring[ai] = pt;
      }
      ring[8] = ring[0];
      ProjPt ctr = pose.projectPt(tb, prof[s][0], yOff, 0.0f);
      ribSectionsFixed(ring, 9, ctr.d, ribs, nRibs, 6);
    } else {
      for (int ai = 0; ai < 8; ai++) {
        allPts[nAll++] = pose.projectPt(tb, prof[s][0], prof[s][1] * COS8[ai] + yOff, prof[s][2] * SIN8[ai]);
      }
    }
  }
  ProjPt* hull = mutTb.scratchHull;
  int nHull = boundaryFixed(allPts, nAll, hull);
  const char* bodyEdge = edgeOverride ? edgeOverride : (pose.isCherry ? "#ff5e7e" : BIO_SPECIES[fk].colors[0]);
  const char* bodyFill = fillOverride ? fillOverride : ((fk == BIO_PUFFER) ? "#19110a" : (pose.isCherry ? "#210710" : "#07131a"));
  drawVolumetricCoatFixed(ctx, hull, nHull, bodyEdge, bodyFill, 1.0f, ribs, nRibs, bodyEdge, false);
}

// ===== 1:1 Manta Ray Renderer =====
static inline void drawBioManta(Canvas2D& ctx, const AccelTables& tb, const BioPose& pose, const char* const colors[3]) {
  struct MantaStation { float span, lead, trail, bend; };
  static const MantaStation ST[8] = {
    { 0.00f,  17.0f, -16.0f, 0.0f },
    { 0.17f,  15.7f, -17.0f, 0.0631954f },
    { 0.36f,  12.0f, -17.4f, 0.2032998f },
    { 0.56f,   6.8f, -18.5f, 0.4046616f },
    { 0.75f,  -0.5f, -19.8f, 0.6384434f },
    { 0.90f,  -8.2f, -19.2f, 0.8484647f },
    { 0.98f, -14.2f, -17.8f, 0.9689782f },
    { 1.06f, -18.2f, -18.2f, 1.08f },
  };
  float cy = cosf(pose.mYaw), sy = sinf(pose.mYaw);
  float cp = cosf(pose.mPitch), sp = sinf(pose.mPitch);
  float cr = cosf(pose.mRoll), sr = sinf(pose.mRoll);
  float sz = pose.size;

  auto projLocal = [&](float lx, float ly, float side) -> ProjPt {
    float down = ly * cr - side * sr;
    float right = ly * sr + side * cr;
    float forward = lx * cp - down * sp;
    float vertical = lx * sp + down * cp;
    float across = forward * cy - right * sy;
    float depth = forward * sy + right * cy;
    return projectSpace(pose.camCx, pose.x + across * sz, pose.y + vertical * sz, pose.mZ + depth * sz);
  };
  auto wingPt = [&](const MantaStation& st, float side, float chord) -> ProjPt {
    float timing = pose.mPhase - st.span * 1.87f - chord * 1.15f + side * (0.11f + pose.mTurnBias * 0.19f);
    float curvedStroke = fastSinf(tb, timing) + 0.15f * fastSinf(tb, 2.0f * timing - 0.65f);
    float amplitude = st.bend * (17.6f * pose.mEffort + side * pose.mTurnBias * 4.8f);
    float height = amplitude * curvedStroke - fastSinf(tb, chord * PI_F) * 2.9f * (1.0f - st.span);
    float reach = side * (28.0f * st.span - st.bend * fabsf(height) * 0.23f);
    return projLocal(mixf(st.lead, st.trail, chord), height, reach);
  };

  float depthGap = wingPt(ST[4], 1.0f, 0.4f).d - wingPt(ST[4], -1.0f, 0.4f).d;
  float farSide = (depthGap >= 0.0f) ? -1.0f : 1.0f;
  float nearness = 0.5f + 0.5f * clampf(fabsf(depthGap) / 33.0f, 0.0f, 1.0f);

  ProjPt tail[9];
  for (int i = 0; i < 9; i++) {
    float s = (float)i * 0.125f;
    float sway = (fastSinf(tb, pose.mPhase - s * 4.1f) * 4.8f - pose.mTurnBias * 12.0f) * s * s;
    tail[i] = projLocal(-15.0f - s * 31.0f, 1.5f + s * 3.1f + fastSinf(tb, pose.mPhase - s * 3.0f - 0.6f) * s * 2.6f, sway);
  }
  aquaStroke(ctx, colors[1], 0.75f, [&](Canvas2D& p) { traceBSplineSlice(p, tail, 9, false); }, 0.88f);

  static constexpr int PICK[6] = { 0, 1, 2, 4, 6, 7 };
  auto drawWing = [&](float side, float nearAmt) {
    ProjPt lead[6], trail[6], mid55[5];
    for (int i = 0; i < 6; i++) {
      lead[i]  = wingPt(ST[PICK[i]], side, 0.0f);
      trail[i] = wingPt(ST[PICK[i]], side, 1.0f);
      if (i < 5) mid55[i] = wingPt(ST[PICK[i]], side, 0.55f);
    }
    auto tracePointed = [&](Canvas2D& p) {
      p.moveTo(lead[0].x, lead[0].y);
      for (int i = 1; i < 5; i++) {
        p.quadraticCurveTo(lead[i].x, lead[i].y, (lead[i].x + lead[i + 1].x) * 0.5f, (lead[i].y + lead[i + 1].y) * 0.5f);
      }
      p.lineTo(lead[5].x, lead[5].y);
      for (int i = 4; i >= 1; i--) {
        p.quadraticCurveTo(trail[i].x, trail[i].y, (trail[i].x + trail[i - 1].x) * 0.5f, (trail[i].y + trail[i - 1].y) * 0.5f);
      }
      p.lineTo(trail[0].x, trail[0].y);
      p.closePath();
    };
    ctx.beginPath();
    tracePointed(ctx);
    ctx.fillStyle = "#030c13";
    ctx.fill();
    aquaStroke(ctx, colors[0], mixf(0.81f, 1.10f, nearAmt), tracePointed, mixf(0.56f, 0.97f, nearAmt));
    fastAquaStroke(ctx, colors[1], 0.68f, [&](Canvas2D& p) { traceBSplineSlice(p, mid55, 5, false); }, mixf(0.43f, 0.90f, nearAmt));
  };

  drawWing(farSide, 1.0f - nearness);
  drawWing(-farSide, nearness);

  static constexpr float BODY_V[10][3] = {
    {-19.0f,  0.2f,  0.0f}, {-12.0f, -1.0f, -6.1f}, { -3.0f, -2.1f, -8.2f},
    {  8.0f, -2.1f, -7.2f}, { 15.0f, -1.8f, -5.5f}, { 18.0f, -0.6f,  0.0f},
    { 15.0f, -1.8f,  5.5f}, {  8.0f, -2.1f,  7.2f}, { -3.0f, -2.1f,  8.2f},
    {-12.0f, -1.0f,  6.1f},
  };
  ProjPt bodyPts[10];
  for (int i = 0; i < 10; i++) bodyPts[i] = projLocal(BODY_V[i][0], BODY_V[i][1], BODY_V[i][2]);
  ctx.beginPath();
  traceBSplineSlice(ctx, bodyPts, 10, true);
  ctx.fillStyle = "#020b11";
  ctx.fill();
  aquaStroke(ctx, colors[0], 0.95f, [&](Canvas2D& p) { traceBSplineSlice(p, bodyPts, 10, true); }, 0.91f);

  static constexpr float SPINE_V[4][3] = {
    {-13.0f, -2.0f, 0.0f}, {-5.0f, -4.5f, 0.0f}, {5.0f, -5.3f, 0.0f}, {14.0f, -3.1f, 0.0f}
  };
  ProjPt spinePts[4];
  for (int i = 0; i < 4; i++) spinePts[i] = projLocal(SPINE_V[i][0], SPINE_V[i][1], SPINE_V[i][2]);
  aquaStroke(ctx, "#adfffe", 0.58f, [&](Canvas2D& p) { traceBSplineSlice(p, spinePts, 4, false); }, 0.76f);

  static constexpr float LOBE_V[4][3] = {
    {13.0f, 0.3f, 4.2f}, {19.2f, 0.4f, 5.7f}, {21.8f, 0.8f, 4.2f}, {19.3f, 2.0f, 2.5f}
  };
  for (int sIdx = 0; sIdx < 2; sIdx++) {
    float side = (sIdx == 0) ? farSide : -farSide;
    float nearAmt = (sIdx == 0) ? (1.0f - nearness) : nearness;
    ProjPt lobePts[4];
    for (int i = 0; i < 4; i++) lobePts[i] = projLocal(LOBE_V[i][0], LOBE_V[i][1], LOBE_V[i][2] * side);
    aquaStroke(ctx, colors[0], 0.73f, [&](Canvas2D& p) { traceBSplineSlice(p, lobePts, 4, false); }, mixf(0.61f, 0.85f, nearAmt));
    ProjPt ep = projLocal(13.0f, -2.8f, 5.0f * side);
    aquaPoint(ctx, ep.x, ep.y, mixf(0.60f, 0.91f, nearAmt), colors[2], mixf(0.50f, 0.97f, nearAmt));
  }
}

// ===== 1:1 Jellyfish Renderer =====
static inline void drawBioJelly(Canvas2D& ctx, const AccelTables& tb, const BioPose& pose, const char* const colors[3]) {
  const char* edge = colors[0];
  const char* tentacles = colors[1];
  const char* ribsCol = colors[2];
  float rim = 15.8f - pose.bell * 5.4f;
  float rise = 11.0f + pose.bell * 6.0f;
  auto toward = [&](float angle) { return fastSinf(tb, angle + pose.yaw); };
  auto domePt = [&](float angle, float t) -> ProjPt {
    float radius = fastSinf(tb, t * PI_F * 0.5f) * rim;
    return pose.projectPt(
      tb,
      fastCosf(tb, angle) * radius + pose.trailX * 0.24f * (1.0f - t),
      3.5f - rise * fastCosf(tb, t * PI_F * 0.5f) + pose.bell * fastCosf(tb, angle * 6.0f) * t * 0.7f,
      fastSinf(tb, angle) * radius * 0.83f + pose.trailZ * 0.24f * (1.0f - t)
    );
  };
  auto drawArms = [&](bool nearPass) {
    for (int aIdx = 0; aIdx < 5; aIdx++) {
      float angle = (float)aIdx * (TAU / 5.0f);
      if ((toward(angle) >= 0.0f) != nearPass) continue;
      float length = 25.0f + 4.0f * fastCosf(tb, (float)aIdx * 2.3f);
      float dist = rim * 0.76f;
      float ca = fastCosf(tb, angle), sa = fastSinf(tb, angle);
      ProjPt verts[9];
      for (int i = 0; i < 9; i++) {
        float t = (float)i * 0.125f;
        float ph = pose.beat - angle - t * 5.5f;
        float spread = dist + t * (1.8f + 4.8f * fastSinf(tb, ph));
        verts[i] = pose.projectPt(
          tb,
          ca * spread + t * t * pose.trailX,
          3.5f + t * (length + pose.trailStretch + 2.5f * t * fastCosf(tb, ph)),
          sa * spread + t * t * pose.trailZ
        );
      }
      fastAquaStroke(ctx, nearPass ? tentacles : ribsCol, nearPass ? 0.76f : 0.60f,
                     [&](Canvas2D& p) { traceBSplineSlice(p, verts, 9, false); },
                     nearPass ? 0.91f : 0.49f);
    }
  };

  drawArms(false);

  static constexpr float DOME_TS[4] = { 0.0f, 0.35f, 0.72f, 1.0f };
  AccelTables& mutTb = ensureTablesMut();
  ProjPt* domePts = mutTb.scratchIn;
  ProjPt* domeHull = mutTb.scratchHull;
  int dn = 0;
  for (int ti = 0; ti < 4; ti++) {
    for (int i = 0; i < 10; i++) {
      domePts[dn++] = domePt((float)i * (TAU / 10.0f), DOME_TS[ti]);
    }
  }
  int hn = boundaryFixed(domePts, dn, domeHull);
  drawVolumetricCoatFixed(ctx, domeHull, hn, edge, "#28133c", 0.69f);

  for (int i = 0; i < 6; i++) {
    float angle = (float)i * (TAU / 6.0f);
    float tw = toward(angle);
    if (tw < -0.1f) continue;
    ProjPt arcPts[6];
    for (int k = 0; k < 6; k++) arcPts[k] = domePt(angle, (float)k * 0.2f);
    fastAquaStroke(ctx, ribsCol, 0.60f, [&](Canvas2D& p) { traceSlicePts(p, arcPts, 6, false); }, 0.24f + 0.29f * tw);
  }

  for (int pass = 0; pass < 2; pass++) {
    bool isNear = (pass == 1);
    float start = -pose.yaw + (isNear ? 0.0f : PI_F);
    ProjPt rimArc[17];
    for (int i = 0; i <= 16; i++) {
      rimArc[i] = domePt(start + PI_F * (float)i * (1.0f / 16.0f), 1.0f);
    }
    aquaStroke(ctx, edge, isNear ? 0.87f : 0.68f,
               [&](Canvas2D& p) { traceSlicePts(p, rimArc, 17, false); },
               isNear ? 0.95f : 0.39f);
  }

  drawArms(true);
}

// ===== 1:1 Seahorse Renderer =====
static inline void drawBioSeahorse(Canvas2D& ctx, const AccelTables& tb, BioPose& pose,
                                   const char* const colors[3], float nearSide) {
  const char* edge = colors[0];
  const char* fins = colors[1];
  const char* detail = colors[2];
  float wrap = pose.perch;

  pose.pBegin(ctx);
  pose.pMove(ctx, tb, -4.0f, -7.0f);
  for (int i = 0; i <= 12; i++) {
    float t = (float)i * (1.0f / 12.0f);
    float spread = fastSinf(tb, PI_F * t);
    float wave = fastSinf(tb, pose.beat - t * 6.6f) * spread * (1.0f - wrap * 0.83f);
    pose.pLine(ctx, tb, -4.0f - spread * (5.6f + wave), -7.0f + t * 15.0f, wave * 4.0f);
  }
  pose.pEnd(ctx, fins, 0.81f, 0.93f);

  float sway = (1.0f - wrap) * fastSinf(tb, pose.beat * 0.22f + pose.phase) * 2.3f;
  ProjPt tailPts[11];
  for (int i = 0; i < 11; i++) {
    float t = (float)i * 0.1f;
    float angle = t * (5.15f + wrap * 2.55f) - 0.46f;
    float radius = 7.5f - t * (4.2f + wrap * 2.3f);
    tailPts[i] = pose.projectPt(
      tb,
      -2.0f + fastCosf(tb, angle) * radius * (1.0f - wrap * 0.17f),
      17.0f + fastSinf(tb, angle) * radius,
      t * (sway - wrap * 5.0f)
    );
  }
  fastAquaStroke(ctx, edge, 1.35f * pose.size, [&](Canvas2D& p) {
    traceSlicePts(p, tailPts, 11, false);
  }, 0.88f);

  static constexpr float SNOUT[3][4] = {
    { 4.9f, -11.5f, 2.60f, 2.4f },
    {10.6f,  -9.7f, 1.65f, 1.3f },
    {14.2f,  -9.5f, 1.25f, 0.9f },
  };
  AccelTables& mutTb = ensureTablesMut();
  ProjPt* headPts = mutTb.scratchIn;
  ProjPt* headHull = mutTb.scratchHull;
  int hnIn = 0;
  for (int s = 0; s < 3; s++) {
    for (int i = 0; i < 12; i++) {
      float a = (float)i * (TAU / 12.0f);
      headPts[hnIn++] = pose.projectPt(tb, SNOUT[s][0], SNOUT[s][1] + SNOUT[s][2] * fastCosf(tb, a), SNOUT[s][3] * fastSinf(tb, a));
    }
  }
  int hn = boundaryFixed(headPts, hnIn, headHull);
  if (pose.sy < 0.0f) drawVolumetricCoatFixed(ctx, headHull, hn, edge, "#26140e");

  static constexpr float HORSE_PROF[10][4] = {
    {  0.0f, -21.0f, 1.20f, 1.0f }, {  0.8f, -18.0f, 4.80f, 2.7f },
    {  0.9f, -14.0f, 5.60f, 3.5f }, { -1.6f,  -9.5f, 3.10f, 2.5f },
    { -0.6f,  -5.4f, 3.40f, 2.7f }, {  0.9f,  -1.0f, 5.60f, 4.0f },
    {  1.6f,   4.0f, 5.50f, 3.8f }, {  2.0f,   8.0f, 4.50f, 2.8f },
    {  3.1f,  12.0f, 2.50f, 1.5f }, {  3.6f,  14.0f, 1.15f, 0.9f },
  };
  ProjPt bodyOutline[20];
  for (int s = 0; s < 10; s++) {
    ProjPt minP = pose.projectPt(tb, HORSE_PROF[s][0] + HORSE_PROF[s][2], HORSE_PROF[s][1], 0.0f);
    ProjPt maxP = minP;
    for (int i = 1; i < 16; i++) {
      float a = (float)i * (TAU / 16.0f);
      ProjPt pt = pose.projectPt(tb, HORSE_PROF[s][0] + HORSE_PROF[s][2] * fastCosf(tb, a),
                                 HORSE_PROF[s][1], HORSE_PROF[s][3] * fastSinf(tb, a));
      if (pt.x < minP.x) minP = pt;
      if (pt.x > maxP.x) maxP = pt;
    }
    bodyOutline[s] = minP;
    bodyOutline[19 - s] = maxP;
  }
  drawVolumetricCoatFixed(ctx, bodyOutline, 20, edge, "#25150f", 1.0f, nullptr, 0, nullptr, true);

  float ridgeBaseAngle = PI_F * 0.5f - pose.yaw * nearSide;
  for (int s = 4; s < 9; s++) {
    ProjPt ridge[7];
    for (int i = 0; i < 7; i++) {
      float a = ridgeBaseAngle + ((float)i * (1.0f / 6.0f) - 0.5f) * 1.75f;
      ridge[i] = pose.projectPt(tb, HORSE_PROF[s][0] + HORSE_PROF[s][2] * fastCosf(tb, a),
                                HORSE_PROF[s][1], nearSide * HORSE_PROF[s][3] * fastSinf(tb, a));
    }
    aquaStroke(ctx, detail, 0.56f, [&](Canvas2D& p) { traceSlicePts(p, ridge, 7, false); }, 0.71f);
  }

  if (pose.sy >= 0.0f) drawVolumetricCoatFixed(ctx, headHull, hn, edge, "#26140e");
  drawBioEye(ctx, tb, pose, 2.1f, -15.4f, 1.05f, detail);
}

// ===== 1:1 Crab Renderer =====
static inline void drawBioCrab(Canvas2D& ctx, const AccelTables& tb, const BioPose& pose,
                               const char* const colors[3], float simTime) {
  const char* edge = colors[0];
  const char* clawColor = colors[1];
  const char* tips = colors[2];
  auto isNear = [&](float lx, float lz) { return (pose.sy * lx + pose.cy * lz) >= 0.0f; };
  float lift = 4.5f * clampf(hypotf(pose.vx, pose.vz) * 0.2f, 0.0f, 1.0f);

  auto drawLegs = [&](bool visible) {
    for (int sIdx = 0; sIdx < 2; sIdx++) {
      float side = (sIdx == 0) ? -1.0f : 1.0f;
      for (int i = 0; i < 4; i++) {
        float lz = 5.1f - (float)i * 4.1f;
        if (isNear(side * 9.0f, lz) != visible) continue;
        float ph = (float)i * 0.49f + (side > 0.0f ? 0.5f : 0.0f);
        StepResult st = footstep(pose.stride, ph, 13.5f, lift);
        ProjPt pts[3] = {
          pose.projectPt(tb, side * 8.9f, -3.8f, lz),
          pose.projectPt(tb, side * (13.6f + (float)i * 1.05f) + st.travel * 0.32f, -2.4f - st.lift * 0.56f, lz * 1.5f),
          pose.projectPt(tb, side * (15.3f + (float)i * 1.38f) + st.travel, 5.2f - st.lift, lz * 2.0f - 1.0f),
        };
        aquaStroke(ctx, edge, visible ? 0.87f : 0.68f,
                   [&](Canvas2D& p) { traceSlicePts(p, pts, 3, false); },
                   visible ? 0.92f : 0.44f);
      }
    }
  };
  auto drawClaws = [&](bool visible) {
    for (int sIdx = 0; sIdx < 2; sIdx++) {
      float side = (sIdx == 0) ? -1.0f : 1.0f;
      if (isNear(side * 14.0f, 10.0f) != visible) continue;
      float pinch = fastSinf(tb, simTime * 2.5f + side + pose.phase) * 1.1f;
      ProjPt arm[3] = {
        pose.projectPt(tb, side * 8.0f,  -4.0f,  5.0f),
        pose.projectPt(tb, side * 12.0f, -8.0f,  8.0f),
        pose.projectPt(tb, side * 15.3f, -8.5f, 12.0f),
      };
      aquaStroke(ctx, clawColor, 0.96f, [&](Canvas2D& p) { traceSlicePts(p, arm, 3, false); }, visible ? 1.0f : 0.62f);

      ProjPt pincer[7] = {
        pose.projectPt(tb, side * 15.0f, -8.5f,           11.0f),
        pose.projectPt(tb, side * 14.4f, -12.0f,          14.0f),
        pose.projectPt(tb, side * 15.2f, -16.0f - pinch,  18.0f),
        pose.projectPt(tb, side * 17.9f, -12.8f,          16.5f),
        pose.projectPt(tb, side * 21.0f, -15.0f + pinch,  17.0f),
        pose.projectPt(tb, side * 21.6f, -10.7f,          14.0f),
        pose.projectPt(tb, side * 18.9f, -8.0f,           12.0f),
      };
      aquaStroke(ctx, clawColor, 0.86f, [&](Canvas2D& p) { traceSlicePts(p, pincer, 7, true); }, visible ? 1.0f : 0.58f);
    }
  };

  drawLegs(false);
  drawClaws(false);

  static constexpr float LEVELS[6] = { -1.0f, -0.65f, -0.32f, 0.23f, 0.69f, 1.0f };
  AccelTables& mutTb = ensureTablesMut();
  ProjPt* shellPts = mutTb.scratchIn;
  ProjPt* shellHull = mutTb.scratchHull;
  int sn = 0;
  for (int li = 0; li < 6; li++) {
    float lv = LEVELS[li];
    float rad = sqrtf(fmaxf(0.0f, 1.0f - lv * lv));
    for (int i = 0; i < 16; i++) {
      float a = (float)i * (TAU / 16.0f);
      shellPts[sn++] = pose.projectPt(tb, fastCosf(tb, a) * 11.5f * rad, lv * 5.6f - 4.4f, fastSinf(tb, a) * 8.5f * rad);
    }
  }
  int shN = boundaryFixed(shellPts, sn, shellHull);
  drawVolumetricCoatFixed(ctx, shellHull, shN, edge, "#24101b");

  ProjPt backRing[16];
  for (int i = 0; i < 16; i++) {
    float a = (float)i * (TAU / 16.0f);
    backRing[i] = pose.projectPt(tb, fastCosf(tb, a) * 8.1f, -7.0f, fastSinf(tb, a) * 5.8f);
  }
  aquaStroke(ctx, tips, 0.58f, [&](Canvas2D& p) { traceSlicePts(p, backRing, 16, true); }, 0.53f);

  drawLegs(true);
  drawClaws(true);

  for (int sIdx = 0; sIdx < 2; sIdx++) {
    float side = (sIdx == 0) ? -1.0f : 1.0f;
    float br = isNear(side * 4.5f, 9.0f) ? 1.0f : 0.55f;
    ProjPt s0 = pose.projectPt(tb, side * 3.3f, -6.1f, 5.5f);
    ProjPt s1 = pose.projectPt(tb, side * 4.8f, -10.8f, 8.4f);
    aquaStroke(ctx, edge, 0.75f, [&](Canvas2D& p) { p.moveTo(s0.x, s0.y); p.lineTo(s1.x, s1.y); }, br);
    aquaPoint(ctx, s1.x, s1.y, 0.95f * pose.size, tips, br);
  }
}

// ===== 1:1 Complete 17-Species Creature + Feeding Bite Renderer =====
static inline void drawBioAnimal(Canvas2D& ctx, BioPose& pose, float simTime) {
  const AccelTables& tb = ensureTables();
  pose.prepare();
  static const char* CHERRY_COLORS[3] = { "#ff5e7e", "#ffc2d1", "#ffe8ef" };
  const char* const* colors = pose.isCherry ? CHERRY_COLORS : BIO_SPECIES[pose.kind].colors;

  if (pose.hasManta || pose.kind == BIO_RAY) {
    drawBioManta(ctx, tb, pose, colors);
  } else if (pose.kind == BIO_JELLY) {
    drawBioJelly(ctx, tb, pose, colors);
  } else if (pose.kind == BIO_CRAB) {
    drawBioCrab(ctx, tb, pose, colors, simTime);
  } else {
    int fk = pose.kind;
    float profile = pose.cy;
    float nearSide = (profile < 0.0f) ? -1.0f : 1.0f;
    float depthAbs = fabsf(profile);
    float pecDummy[4];
    bool hasPec = getPectoralSpec(fk, pecDummy);

    if (hasPec) drawBioPectoral(ctx, tb, pose, -nearSide, 0.36f - depthAbs * 0.18f, colors[0], colors[1]);

    if (fk == BIO_SEAHORSE) {
      drawBioSeahorse(ctx, tb, pose, colors, nearSide);
    } else {
      float tail = fastCosf(tb, pose.beat - 3.1f) * pose.effort * pose.swBody * ((fk == BIO_BETTA) ? 0.60f : 0.33f);
      if (fk == BIO_TETRA) {
        drawBioFin(ctx, tb, pose, colors[1], tail, 23.0f, 4.2f);
        drawBioBody(ctx, tb, pose);
        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 8.0f, 0.0f); pose.pQuad(ctx, tb, -1.0f, 1.8f, -11.0f, tail * 0.22f + 0.6f);
        pose.pMove(ctx, tb, -3.0f, 2.0f); pose.pQuad(ctx, tb, -5.0f, 7.0f, -8.0f, 5.0f);
        pose.pEnd(ctx, colors[2], 0.72f, 1.0f);
        drawBioEye(ctx, tb, pose, 11.0f, -1.1f, 1.0f, "#efffff");
      } else if (fk == BIO_BLACKTAIL) {
        pose.pBegin(ctx);
        pose.pMove(ctx, tb, -10.5f, -1.6f);
        pose.pQuad(ctx, tb, -15.8f, -4.0f + tail * 0.6f, -20.2f, -6.4f + tail);
        pose.pLine(ctx, tb, -14.2f, tail * 0.45f);
        pose.pMove(ctx, tb, 4.0f, -4.8f);
        pose.pQuad(ctx, tb, -1.2f, -9.6f, -6.2f, -6.8f + tail * 0.35f);
        pose.pLine(ctx, tb, -3.8f, -3.6f);
        pose.pMove(ctx, tb, -1.5f, 4.4f);
        pose.pQuad(ctx, tb, -5.0f, 8.2f, -8.5f, 5.4f + tail * 0.25f);
        pose.pEnd(ctx, "#a6ecff", 0.78f, 0.92f);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, -5.2f, 0.5f);
        pose.pQuad(ctx, tb, -11.5f, 1.0f + tail * 0.45f, -19.8f, 6.2f + tail);
        pose.pEnd(ctx, "#04080d", 2.6f, 0.98f);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, -10.5f, 1.6f);
        pose.pQuad(ctx, tb, -15.2f, 4.0f + tail * 0.6f, -20.2f, 6.4f + tail);
        pose.pLine(ctx, tb, -14.2f, tail * 0.45f);
        pose.pEnd(ctx, "#7ad8f2", 0.68f, 0.82f);

        drawBioBody(ctx, tb, pose);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 9.5f, -2.8f, nearSide * 2.2f);
        pose.pQuad(ctx, tb, 1.5f, -3.6f, -6.5f, -1.6f, nearSide * 2.6f, nearSide * 1.5f);
        pose.pEnd(ctx, "#ffffff", 0.70f, 0.72f);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 9.0f, -0.6f, nearSide * 2.8f);
        pose.pQuad(ctx, tb, 1.0f, -0.8f, -6.8f, 0.4f, nearSide * 3.1f, nearSide * 1.8f);
        pose.pMove(ctx, tb, 8.2f, -2.6f, nearSide * 2.4f);
        pose.pQuad(ctx, tb, 6.8f, 0.2f, 7.8f, 2.8f, nearSide * 2.7f, nearSide * 2.1f);
        pose.pEnd(ctx, colors[2], 0.72f, 0.80f);
        drawBioEye(ctx, tb, pose, 11.8f, -1.2f, 1.05f, "#ffffff");
      } else if (fk == BIO_TANG) {
        drawBioFin(ctx, tb, pose, colors[1], tail, 23.0f, 6.0f);
        drawBioBody(ctx, tb, pose);
        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 10.0f, -5.0f); pose.pBez(ctx, tb, 2.0f, -11.0f, -8.0f, -3.0f, -7.0f, 1.0f);
        pose.pBez(ctx, tb, -2.0f, 5.0f, 5.0f, -2.0f, 4.0f, 2.0f);
        pose.pQuad(ctx, tb, 3.0f, 7.0f, -1.0f, 6.0f);
        pose.pMove(ctx, tb, 2.0f, 0.0f); pose.pQuad(ctx, tb, 0.0f, 3.0f, -4.0f, 4.0f);
        pose.pEnd(ctx, colors[2], 0.78f, 1.0f);
        pose.pBegin(ctx);
        pose.pMove(ctx, tb, -8.0f, -6.0f); pose.pQuad(ctx, tb, -4.0f, -10.0f, 1.0f, -10.0f);
        pose.pMove(ctx, tb, -8.0f,  5.0f); pose.pQuad(ctx, tb, -5.0f,   8.0f, 1.0f,   8.0f);
        pose.pEnd(ctx, colors[1], 0.63f, 0.78f);
        drawBioEye(ctx, tb, pose, 13.0f, -2.5f, 1.13f, "#eeffff");
      } else if (fk == BIO_PUFFER) {
        float rx = 12.0f + 7.0f * pose.inflate;
        float ry = 9.0f + 8.0f * pose.inflate;
        drawBioFin(ctx, tb, pose, colors[1], tail, rx + 9.0f, 4.5f, -rx);
        pose.pBegin(ctx);
        for (int sIdx = 0; sIdx < 2; sIdx++) {
          float side = (sIdx == 0) ? -1.0f : 1.0f;
          pose.pMove(ctx, tb, -rx * 0.26f, side * ry * 0.90f);
          for (int i = 1; i <= 5; i++) {
            float angle = pose.beat - (float)i * 0.63f + side * 0.78f;
            float sweep = fastSinf(tb, (float)i * (PI_F / 6.0f));
            pose.pLine(ctx, tb, -rx * 0.26f - (float)i * 1.32f, side * (ry * 0.88f + 2.8f * sweep), fastSinf(tb, angle) * 4.7f * sweep);
          }
          pose.pLine(ctx, tb, -rx * 0.77f, side * ry * 0.66f);
        }
        pose.pEnd(ctx, colors[1], 0.72f, 0.86f);
        drawBioBody(ctx, tb, pose);
        pose.pBegin(ctx);
        for (int i = 0; i < 10; i++) {
          float angle = (float)i * (TAU / 10.0f);
          float dx = fastCosf(tb, angle), dy = fastSinf(tb, angle);
          pose.pMove(ctx, tb, dx * (rx - 2.0f), dy * (ry - 1.5f));
          pose.pLine(ctx, tb, dx * (rx + pose.inflate * 4.0f), dy * (ry + pose.inflate * 4.0f));
        }
        pose.pMove(ctx, tb, rx - 3.0f, 2.0f); pose.pQuad(ctx, tb, rx - 1.0f, 4.0f, rx - 0.5f, 2.0f);
        pose.pMove(ctx, tb, -1.0f, -0.5f);    pose.pQuad(ctx, tb, -6.0f, 2.0f, -1.0f, 4.0f);
        pose.pEnd(ctx, colors[2], 0.79f, 1.0f);
        drawBioEye(ctx, tb, pose, rx * 0.52f, -ry * 0.30f, 1.23f, "#fff7ce");
        drawBioDot(ctx, tb, pose, -5.0f, -3.5f, 0.68f, colors[1]);
        drawBioDot(ctx, tb, pose, -3.0f,  5.0f, 0.64f, colors[1]);
        drawBioDot(ctx, tb, pose,  2.0f, -5.0f, 0.68f, colors[1]);
      } else if (fk == BIO_CLOWN) {
        drawBioFin(ctx, tb, pose, colors[2], tail, 21.0f, 6.0f);
        drawBioBody(ctx, tb, pose);
        pose.pBegin(ctx);
        pose.pMove(ctx, tb,  8.0f, -7.0f); pose.pQuad(ctx, tb,  4.0f, 0.0f,  8.0f, 7.0f);
        pose.pMove(ctx, tb,  5.6f, -8.0f); pose.pQuad(ctx, tb,  1.3f, 1.0f,  5.3f, 8.1f);
        pose.pMove(ctx, tb, -4.0f, -6.0f); pose.pQuad(ctx, tb, -8.0f, 0.0f, -5.0f, 5.8f);
        pose.pMove(ctx, tb, -6.4f, -5.0f); pose.pQuad(ctx, tb, -10.0f, 0.0f, -7.0f, 4.5f);
        pose.pEnd(ctx, colors[1], 1.0f, 1.0f);
        drawBioEye(ctx, tb, pose, 12.8f, -2.0f, 1.05f, "#fff4dc");
      } else if (fk == BIO_BETTA) {
        for (int sIdx = 0; sIdx < 2; sIdx++) {
          float side = (sIdx == 0) ? -1.0f : 1.0f;
          float reach = (side == -1.0f) ? 8.0f : 10.5f;
          pose.pBegin(ctx);
          pose.pMove(ctx, tb, 5.0f, side * 4.3f);
          for (int i = 0; i <= 10; i++) {
            float along = (float)i * 0.1f;
            float rip = fastSinf(tb, pose.beat - along * 4.3f + side * 0.48f);
            pose.pLine(ctx, tb, 5.0f - along * 15.6f,
                       side * (4.7f + fastSinf(tb, along * PI_F * 0.85f) * reach + rip * 1.6f),
                       rip * along * 4.5f);
          }
          pose.pLine(ctx, tb, -10.0f, side * 1.8f);
          pose.pEnd(ctx, colors[2], 0.85f, 0.85f);
        }
        pose.pBegin(ctx);
        pose.pMove(ctx, tb, -9.0f, 0.0f);
        pose.pQuad(ctx, tb, -19.0f, -12.0f + tail, -29.0f, -11.0f + tail);
        pose.pBez(ctx, tb, -26.0f, -4.0f + tail, -30.0f, -1.0f + tail, -26.0f, 3.0f + tail);
        pose.pQuad(ctx, tb, -29.0f, 7.0f + tail, -27.0f, 12.0f + tail);
        pose.pQuad(ctx, tb, -18.0f, 11.0f + tail, -9.0f, 0.0f);
        pose.pEnd(ctx, colors[1], 1.07f, 1.0f);
        pose.pBegin(ctx);
        for (int i = -2; i <= 2; i++) {
          pose.pMove(ctx, tb, -9.0f, 0.0f);
          pose.pQuad(ctx, tb, -19.0f, tail * 0.46f + (float)i * 2.0f, -27.0f, tail + (float)i * 4.6f);
        }
        pose.pEnd(ctx, colors[2], 0.67f, 0.83f);
        drawBioBody(ctx, tb, pose);
        drawBioEye(ctx, tb, pose, 11.2f, -2.0f, 1.1f, "#e9fffc");
      } else if (fk == BIO_ALTUM) {
        float finSway = tail * 0.45f;
        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 4.0f, -9.8f);
        pose.pBez(ctx, tb, 0.8f, -18.5f, -5.0f, -24.5f, -12.0f, -24.0f + finSway);
        pose.pQuad(ctx, tb, -8.2f, -14.5f, -7.5f, -2.8f);
        pose.pMove(ctx, tb, 1.2f, 9.6f);
        pose.pBez(ctx, tb, -1.5f, 17.5f, -6.2f, 22.8f, -12.2f, 22.0f + finSway);
        pose.pQuad(ctx, tb, -8.2f, 13.5f, -7.5f, 2.8f);
        pose.pEnd(ctx, colors[1], 0.80f, 0.88f);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 1.5f, -10.5f);
        pose.pQuad(ctx, tb, -2.5f, -17.5f, -8.5f, -21.0f + finSway * 0.7f);
        pose.pMove(ctx, tb, -1.0f, 10.0f);
        pose.pQuad(ctx, tb, -4.2f, 16.5f, -9.0f, 19.5f + finSway * 0.7f);
        pose.pEnd(ctx, colors[0], 0.42f, 0.42f);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, -8.5f, -1.6f);
        pose.pQuad(ctx, tb, -13.5f, -4.5f + tail * 0.55f, -17.8f, -6.8f + tail);
        pose.pQuad(ctx, tb, -13.2f, tail * 0.35f, -17.8f, 6.8f + tail);
        pose.pQuad(ctx, tb, -13.5f, 4.5f + tail * 0.55f, -8.5f, 1.6f);
        pose.pEnd(ctx, colors[0], 0.68f, 0.78f);

        drawBioBody(ctx, tb, pose);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 10.6f, -5.0f, nearSide * 1.1f);
        pose.pQuad(ctx, tb, 9.6f, 0.0f, 10.0f, 5.2f, nearSide * 1.2f, nearSide * 1.1f);
        pose.pMove(ctx, tb, 3.6f, -12.0f, nearSide * 1.6f);
        pose.pQuad(ctx, tb, 2.4f, 0.0f, 2.8f, 11.6f, nearSide * 1.7f, nearSide * 1.6f);
        pose.pMove(ctx, tb, -2.8f, -9.6f, nearSide * 1.4f);
        pose.pQuad(ctx, tb, -3.8f, 0.0f, -3.2f, 9.2f, nearSide * 1.4f, nearSide * 1.3f);
        pose.pEnd(ctx, colors[2], 0.90f, 0.92f);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 7.4f, 7.2f, nearSide * 0.8f);
        pose.pBez(ctx, tb, 6.8f, 14.5f, 6.0f, 20.5f, 4.4f, 26.8f + finSway * 0.5f);
        pose.pMove(ctx, tb, 6.2f, 7.6f, -nearSide * 0.8f);
        pose.pBez(ctx, tb, 5.2f, 14.2f, 3.8f, 19.8f, 1.8f, 25.2f + finSway * 0.5f);
        pose.pEnd(ctx, "#c8f0ff", 0.54f, 0.95f);
        drawBioEye(ctx, tb, pose, 11.4f, -1.8f, 1.05f, "#ff7852");
      } else if (fk == BIO_SHRIMP) {
        float curl = fastSinf(tb, PI_F * fminf(1.0f, pose.tailEscape / 0.52f)) * 1.22f;
        float floating = clampf((BIO_FLOOR_Y - 8.0f - pose.y) / 9.0f, 0.0f, 1.0f);
        float segX[6], segY[6];
        segX[0] = -1.0f; segY[0] = -0.7f;
        for (int i = 1; i <= 5; i++) {
          float angle = 0.08f + (float)i * 0.14f + curl * (float)i * 0.39f +
                        floating * 0.09f * fastSinf(tb, pose.beat - (float)i * 0.6f);
          segX[i] = segX[i - 1] - 3.25f * fastCosf(tb, angle);
          segY[i] = segY[i - 1] + 3.25f * fastSinf(tb, angle);
        }
        float tipX = segX[5], tipY = segY[5], lastX = segX[4], lastY = segY[4];
        float stepLift = 2.8f * clampf(fabsf(pose.vx) * 0.25f, 0.0f, 1.0f);
        float walkAlpha = 0.94f - floating * 0.70f;
        if (walkAlpha > 0.03f) {
          pose.pBegin(ctx);
          for (int i = 0; i < 5; i++) {
            StepResult st = footstep(pose.stride, (float)i * 0.29f + (nearSide > 0.0f ? 0.5f : 0.0f), 6.8f, stepLift);
            float lx = 7.0f - (float)i * 1.8f;
            pose.pMove(ctx, tb, lx, 2.0f, -nearSide);
            pose.pLine(ctx, tb, lx + 1.4f + st.travel * 0.4f, 6.5f - st.lift * 0.62f, -nearSide * 2.2f);
            pose.pLine(ctx, tb, lx - 1.0f + st.travel, 9.0f - st.lift, -nearSide * 3.0f);
          }
          pose.pEnd(ctx, colors[2], 0.76f, walkAlpha);
        }
        pose.pBegin(ctx);
        pose.pMove(ctx, tb, segX[0], segY[0] + 3.0f);
        for (int i = 1; i <= 5; i++) pose.pLine(ctx, tb, segX[i], segY[i] + 3.0f - (float)i * 0.34f);
        pose.pLine(ctx, tb, tipX + (tipX - lastX) * 1.2f, tipY + (tipY - lastY) * 1.2f + 3.2f,  2.0f + curl);
        pose.pLine(ctx, tb, tipX + (tipX - lastX) * 1.5f, tipY + (tipY - lastY) * 1.2f - 2.0f, -2.0f - curl);
        for (int i = 5; i >= 0; i--) pose.pLine(ctx, tb, segX[i], segY[i] - 3.8f + (float)i * 0.48f);
        pose.pEnd(ctx, colors[0], 1.03f, 1.0f);

        drawBioBody(ctx, tb, pose);

        float antSides[2] = { -nearSide, nearSide };
        for (int sIdx = 0; sIdx < 2; sIdx++) {
          float side = antSides[sIdx];
          pose.pBegin(ctx);
          pose.pMove(ctx, tb, 9.0f, -5.8f, side * 1.6f);
          pose.pQuad(ctx, tb, 20.0f, -13.0f + side * 3.0f,
                     28.0f, -6.0f + side * 3.0f + fastSinf(tb, pose.beat + side) * 3.0f + curl * 4.0f,
                     side * 4.0f, side * 7.0f);
          pose.pEnd(ctx, colors[1], 0.67f, (side == nearSide) ? 0.94f : 0.51f);
        }
        pose.pBegin(ctx);
        for (int i = 1; i <= 4; i++) {
          pose.pMove(ctx, tb, segX[i], segY[i] - 3.8f + (float)i * 0.48f);
          pose.pLine(ctx, tb, segX[i], segY[i] + 2.8f - (float)i * 0.30f);
        }
        pose.pEnd(ctx, colors[2], 0.69f, 1.0f);

        if (floating > 0.04f) {
          pose.pBegin(ctx);
          for (int i = 1; i <= 5; i++) {
            float paddle = fastSinf(tb, pose.beat + (float)i * 0.96f);
            pose.pMove(ctx, tb, segX[i], segY[i] + 1.9f);
            pose.pLine(ctx, tb, segX[i] + paddle * 2.6f, segY[i] + 4.5f, 1.6f);
            pose.pLine(ctx, tb, segX[i] - 1.3f + paddle * 3.6f, segY[i] + 6.4f, 2.8f);
          }
          pose.pEnd(ctx, colors[2], 0.75f, floating * 0.90f);
        }
        drawBioEye(ctx, tb, pose, 8.0f, -6.6f, 1.0f, "#fff0cd");
      } else if (isShark(fk)) {
        float finTilt = tail * 0.25f;
        float dorsalH = (fk == BIO_HAMMERHEAD) ? 19.2f : ((fk == BIO_SHARK) ? 17.6f : 14.5f);
        float tailRootX = (fk == BIO_SHARK) ? -21.2f : -20.8f;
        float upperTipX = (fk == BIO_SHARK) ? -36.5f : ((fk == BIO_WHALESHARK) ? -35.5f : -35.0f);
        float upperTipY = (fk == BIO_HAMMERHEAD) ? -17.4f : ((fk == BIO_SHARK) ? -15.8f : -14.8f);
        float lowerTipX = (fk == BIO_SHARK) ? -32.2f : -30.5f;
        float lowerTipY = (fk == BIO_SHARK) ? 10.6f : 9.4f;

        ProjPt dorsalPoly[5] = {
          pose.projectPt(tb,  7.6f, -4.8f, 0.0f),
          pose.projectPt(tb,  3.2f, -dorsalH * 0.56f, finTilt * 0.24f),
          pose.projectPt(tb, -3.4f, -dorsalH, finTilt * 0.62f),
          pose.projectPt(tb, -1.8f, -dorsalH * 0.52f, finTilt * 0.28f),
          pose.projectPt(tb, -5.0f, -4.2f, 0.0f)
        };
        drawVolumetricCoatFixed(ctx, dorsalPoly, 5, colors[0], "#05111b", 0.96f, nullptr, 0, nullptr, true);

        float tipLag = fastSinf(tb, pose.beat - 3.65f) * pose.effort * 3.8f;
        ProjPt caudalPoly[7] = {
          pose.projectPt(tb, tailRootX + 0.6f, -1.6f, tail * 0.16f),
          pose.projectPt(tb, tailRootX - 7.8f, upperTipY * 0.56f, tail * 0.62f),
          pose.projectPt(tb, upperTipX, upperTipY, tail * 1.18f + tipLag),
          pose.projectPt(tb, tailRootX - 8.4f, -2.2f, tail * 0.72f + tipLag * 0.35f),
          pose.projectPt(tb, tailRootX - 6.0f,  0.4f, tail * 0.55f),
          pose.projectPt(tb, lowerTipX, lowerTipY, tail * 0.98f + tipLag * 0.85f),
          pose.projectPt(tb, tailRootX + 0.6f,  1.6f, tail * 0.16f)
        };
        drawVolumetricCoatFixed(ctx, caudalPoly, 7, colors[0], "#05111b", 0.96f, nullptr, 0, nullptr, true);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, -4.0f,   4.0f); pose.pLine(ctx, tb, -7.8f,   7.6f, nearSide * 1.2f); pose.pLine(ctx, tb, -9.0f,   3.2f);
        pose.pMove(ctx, tb, -13.8f, -3.0f); pose.pLine(ctx, tb, -17.0f, -6.6f, finTilt * 0.42f); pose.pLine(ctx, tb, -18.2f, -2.2f);
        pose.pMove(ctx, tb, -12.6f,  3.0f); pose.pLine(ctx, tb, -16.0f,  6.2f, finTilt * 0.42f); pose.pLine(ctx, tb, -17.4f,  2.0f);
        pose.pEnd(ctx, colors[1], 0.72f, 0.85f);

        drawBioBody(ctx, tb, pose);

        if (fk == BIO_HAMMERHEAD) {
          ProjPt hammerPts[7] = {
            pose.projectPt(tb, 19.6f, -0.4f, -3.0f),
            pose.projectPt(tb, 21.8f, -0.5f, -9.8f),
            pose.projectPt(tb, 25.4f, -0.2f, -9.5f),
            pose.projectPt(tb, 26.6f,  0.1f,  0.0f),
            pose.projectPt(tb, 25.4f, -0.2f,  9.5f),
            pose.projectPt(tb, 21.8f, -0.5f,  9.8f),
            pose.projectPt(tb, 19.6f, -0.4f,  3.0f)
          };
          ProjPt hammerHull[7];
          int nh = boundaryFixed(hammerPts, 7, hammerHull);
          drawVolumetricCoatFixed(ctx, hammerHull, nh, colors[0], "#061520", 0.98f);
          drawBioDot(ctx, tb, pose, 23.6f, -0.3f, 0.96f, colors[2], -9.6f, 0.95f);
          drawBioDot(ctx, tb, pose, 23.6f, -0.3f, 0.96f, colors[2],  9.6f, 0.95f);
        }

        float noseLineX = (fk == BIO_SHARK) ? 23.6f : 21.2f;
        pose.pBegin(ctx);
        pose.pMove(ctx, tb, noseLineX, 2.2f, nearSide * 1.9f);
        pose.pQuad(ctx, tb, 5.0f, 5.2f, -15.8f, 1.9f, nearSide * 3.5f, nearSide * 1.4f);
        pose.pEnd(ctx, colors[2], 0.78f, 0.78f);

        pose.pBegin(ctx);
        for (int g = 0; g < 5; g++) {
          float gx = 15.6f - (float)g * 1.35f;
          float gs = nearSide * (3.9f + (float)g * 0.14f);
          pose.pMove(ctx, tb, gx, -1.8f, gs);
          pose.pQuad(ctx, tb, gx - 0.35f, 0.3f, gx + 0.1f, 2.3f, gs * 1.04f, gs * 0.96f);
        }
        pose.pEnd(ctx, colors[1], 0.62f, 0.76f);

        if (fk == BIO_WHALESHARK) {
          static constexpr float SPOTS[16][3] = {
            { 21.2f, -3.0f, 4.5f }, { 16.0f, -4.3f, 4.8f }, { 11.8f, -3.9f, 4.9f }, {  6.4f, -4.9f, 4.6f },
            {  1.2f, -4.1f, 4.4f }, { -4.4f, -4.0f, 3.8f }, { -9.4f, -2.7f, 3.2f }, {-14.4f, -2.3f, 2.4f },
            { 19.0f, -0.5f, 5.7f }, { 14.2f, -1.9f, 5.6f }, {  8.8f, -1.3f, 5.6f }, {  3.2f, -1.8f, 5.2f },
            { -2.4f, -0.9f, 4.5f }, { -7.6f, -1.2f, 3.7f }, {-12.6f, -0.4f, 2.9f }, { 23.4f, -1.9f, 4.8f }
          };
          for (int si = 0; si < 16; si++) {
            float sr = (si % 3 == 0) ? 0.54f : 0.44f;
            drawBioDot(ctx, tb, pose, SPOTS[si][0], SPOTS[si][1], sr, colors[2], nearSide * SPOTS[si][2], (si % 2 == 0) ? 0.86f : 0.68f);
          }
          pose.pBegin(ctx);
          pose.pMove(ctx, tb,  20.5f, -3.6f, nearSide * 3.1f);
          pose.pLine(ctx, tb, -14.5f, -2.0f, nearSide * 1.8f);
          pose.pEnd(ctx, colors[1], 0.56f, 0.62f);
          drawBioEye(ctx, tb, pose, 22.6f, -1.0f, 0.96f, "#fff7d6");
        } else if (fk == BIO_SHARK) {
          pose.pBegin(ctx);
          pose.pMove(ctx, tb, 24.0f, 1.7f, nearSide * 1.5f);
          pose.pQuad(ctx, tb, 20.2f, 2.9f, 16.8f, 2.2f, nearSide * 2.2f, nearSide * 2.5f);
          pose.pEnd(ctx, colors[1], 0.64f, 0.82f);
          drawBioEye(ctx, tb, pose, 21.4f, -1.4f, 1.00f, "#e8fcff");
        }
      } else if (fk == BIO_WHALE) {
        float flukeLag = fastSinf(tb, pose.beat - 3.85f) * pose.effort * 4.6f;
        ProjPt dorsalPoly[5] = {
          pose.projectPt(tb, -10.5f, -6.2f, 0.0f),
          pose.projectPt(tb, -13.8f, -10.6f, 0.0f),
          pose.projectPt(tb, -17.4f, -11.4f, 0.0f),
          pose.projectPt(tb, -16.2f, -7.2f, 0.0f),
          pose.projectPt(tb, -19.2f, -5.0f, 0.0f)
        };
        drawVolumetricCoatFixed(ctx, dorsalPoly, 5, colors[0], "#04101c", 0.96f, nullptr, 0, nullptr, true);

        ProjPt flukePts[10] = {
          pose.projectPt(tb, -28.0f, -0.8f,  0.0f),
          pose.projectPt(tb, -33.0f,  flukeLag * 0.42f, -9.8f),
          pose.projectPt(tb, -39.2f,  flukeLag * 0.96f + 0.8f, -17.2f),
          pose.projectPt(tb, -42.2f,  flukeLag * 1.15f + 1.4f, -13.6f),
          pose.projectPt(tb, -36.6f,  flukeLag * 0.72f + 0.5f, -4.4f),
          pose.projectPt(tb, -35.0f,  flukeLag * 0.56f + 0.2f,  0.0f),
          pose.projectPt(tb, -36.6f,  flukeLag * 0.72f + 0.5f,  4.4f),
          pose.projectPt(tb, -42.2f,  flukeLag * 1.15f + 1.4f,  13.6f),
          pose.projectPt(tb, -39.2f,  flukeLag * 0.96f + 0.8f,  17.2f),
          pose.projectPt(tb, -33.0f,  flukeLag * 0.42f,  9.8f)
        };
        drawVolumetricCoatFixed(ctx, flukePts, 10, colors[0], "#04111d", 0.97f, nullptr, 0, nullptr, true);

        drawBioBody(ctx, tb, pose);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 33.2f, 2.2f, nearSide * 1.8f);
        pose.pQuad(ctx, tb, 25.2f, 3.6f, 16.5f, 2.4f, nearSide * 4.6f, nearSide * 6.4f);
        pose.pEnd(ctx, colors[2], 0.76f, 0.86f);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 31.8f, -3.2f, nearSide * 0.8f);
        pose.pQuad(ctx, tb, 24.8f, -6.2f, 17.8f, -7.2f, nearSide * 1.4f, nearSide * 1.0f);
        pose.pEnd(ctx, colors[1], 0.62f, 0.72f);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 16.0f, -2.6f, nearSide * 6.8f);
        pose.pQuad(ctx, tb, 0.0f, -4.2f, -21.8f, -1.6f, nearSide * 6.4f, nearSide * 2.5f);
        pose.pEnd(ctx, colors[1], 0.46f, 0.28f);

        pose.pBegin(ctx);
        for (int g = 0; g < 5; g++) {
          float gy = 3.6f + (float)g * 1.15f;
          float gz = nearSide * (6.2f - (float)g * 0.62f);
          pose.pMove(ctx, tb, 27.8f - (float)g * 1.2f, gy * 0.90f, gz * 0.78f);
          pose.pQuad(ctx, tb, 13.6f, gy + 1.2f, -1.0f - (float)g * 1.1f, gy * 0.76f, gz * 1.08f, gz * 0.68f);
        }
        pose.pEnd(ctx, colors[1], 0.54f, 0.58f);

        static constexpr float WHALE_SPOTS[8][3] = {
          { 17.5f, -5.6f, 5.4f }, {  9.2f, -6.6f, 5.8f }, {  1.6f, -6.2f, 5.6f }, { -7.0f, -5.0f, 4.6f },
          { 12.8f, -3.0f, 6.8f }, {  4.8f, -3.4f, 6.9f }, { -3.5f, -2.6f, 6.0f }, {-14.0f, -3.0f, 3.6f }
        };
        for (int wi = 0; wi < 8; wi++) {
          drawBioDot(ctx, tb, pose, WHALE_SPOTS[wi][0], WHALE_SPOTS[wi][1], 0.36f, colors[2], nearSide * WHALE_SPOTS[wi][2], 0.25f);
        }
        drawBioEye(ctx, tb, pose, 21.4f, 0.5f, 0.48f, "#eefcff");
      } else if (fk == BIO_TUNA) {
        float finLag = fastSinf(tb, pose.beat - 2.6f) * pose.effort * 3.0f;
        ProjPt caudalPts[9] = {
          pose.projectPt(tb, -16.8f, -1.0f, tail * 0.25f),
          pose.projectPt(tb, -21.8f, -6.4f, tail * 0.65f + finLag * 0.5f),
          pose.projectPt(tb, -27.2f, -11.4f, tail * 1.15f + finLag),
          pose.projectPt(tb, -22.2f, -1.8f, tail * 0.68f),
          pose.projectPt(tb, -21.4f,  0.2f, tail * 0.55f),
          pose.projectPt(tb, -22.2f,  2.0f, tail * 0.68f),
          pose.projectPt(tb, -27.2f,  11.4f, tail * 1.15f + finLag),
          pose.projectPt(tb, -21.8f,  6.4f, tail * 0.65f + finLag * 0.5f),
          pose.projectPt(tb, -16.8f,  1.0f, tail * 0.25f)
        };
        drawVolumetricCoatFixed(ctx, caudalPts, 9, colors[2], "#061522", 0.96f, nullptr, 0, nullptr, true);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb,  6.2f, -5.8f); pose.pQuad(ctx, tb, 2.0f, -9.8f, -1.8f, -5.8f);
        pose.pMove(ctx, tb, -4.0f, -5.4f); pose.pLine(ctx, tb, -6.8f, -11.2f, finLag * 0.28f); pose.pLine(ctx, tb, -7.6f, -4.6f);
        pose.pMove(ctx, tb, -4.2f,  5.2f); pose.pLine(ctx, tb, -7.2f,  10.8f, finLag * 0.28f); pose.pLine(ctx, tb, -7.8f,  4.4f);
        for (int fi = 0; fi < 5; fi++) {
          float fx = -9.6f - (float)fi * 1.6f;
          float fy = 3.2f - (float)fi * 0.35f;
          pose.pMove(ctx, tb, fx, -fy); pose.pLine(ctx, tb, fx - 0.8f, -fy - 1.5f);
          pose.pMove(ctx, tb, fx,  fy); pose.pLine(ctx, tb, fx - 0.8f,  fy + 1.5f);
        }
        pose.pEnd(ctx, colors[2], 0.78f, 0.90f);

        drawBioBody(ctx, tb, pose);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 18.0f, 1.4f, nearSide * 2.2f);
        pose.pQuad(ctx, tb, 2.0f, 2.8f, -14.2f, 0.8f, nearSide * 4.0f, nearSide * 1.2f);
        pose.pEnd(ctx, colors[1], 0.72f, 0.84f);

        pose.pBegin(ctx);
        pose.pMove(ctx, tb, 13.2f, -2.6f, nearSide * 3.1f);
        pose.pQuad(ctx, tb, 11.4f, 0.4f, 13.4f, 3.0f, nearSide * 3.6f, nearSide * 2.8f);
        pose.pEnd(ctx, colors[0], 0.68f, 0.82f);
        drawBioEye(ctx, tb, pose, 17.2f, -0.9f, 0.92f, "#fff8d6");
      }
    }

    if (hasPec) drawBioPectoral(ctx, tb, pose, nearSide, 0.36f + depthAbs * 0.48f, colors[0], colors[1]);
  }

  // Feeding bite animation (1:1 AquariumScene::drawBite)
  if (pose.biteActive) {
    Vec3 m = pose.mouthWorld(tb);
    ProjPt mp = projectSpace(pose.camCx, m[0], m[1], m[2]);
    float pull = fminf(1.0f, pose.biteAge / BIO_SWALLOW_TIME);
    float open = fastSinf(tb, PI_F * pull);
    if (pull < 1.0f) {
      float gx = pose.biteX + (mp.x - pose.biteX) * pull;
      float gy = pose.biteY + (mp.y - pose.biteY) * pull;
      aquaPoint(ctx, gx, gy, 2.6f - pull, "#ffac51", 0.45f);
      aquaPoint(ctx, gx, gy, 1.5f - pull * 0.8f, "#ffdf92", 1.0f);
      aquaStroke(ctx, "#ffe8b0", 0.85f, [&](Canvas2D& p) {
        p.ellipse(mp.x, mp.y, 1.1f + open, 0.5f + open * 2.2f, 0.0f, 0.0f, TAU);
      });
    } else {
      float fade = clampf((pose.biteAge - BIO_SWALLOW_TIME) / (0.78f - BIO_SWALLOW_TIME), 0.0f, 1.0f);
      for (int i = 0; i < 3; i++) {
        float angle = pose.phase + (float)i * (TAU / 3.0f);
        float rad = 1.5f + 6.0f * fade;
        aquaPoint(ctx, mp.x + fastCosf(tb, angle) * rad, mp.y + fastSinf(tb, angle) * rad, 0.85f, "#ffd48a", 1.0f - fade);
      }
    }
  }
}

// ===== 1:1 Marine Seaweed Renderer (12-seg kelpBlade, 6-gon seaGrape, kajime leaves) =====
struct SeaweedShootData {
  float root, reach, height, curve, phase, width;
  int nodes;
};
struct SeaweedPlantData {
  int kind;
  float x, y, growth, bend, time;
  int shootCount;
  SeaweedShootData shoots[8];
};

static inline void drawBioSeaweed(Canvas2D& ctx, float camCx, const SeaweedPlantData& pl) {
  struct PlantType { float flex; const char* color; bool hasBlade; float bWidth, bStalk, bSway; };
  static const PlantType PTYPES[6] = {
    { 1.20f, "#57c7a0", true,  4.70f, 0.15f, 0.0f },
    { 0.42f, "#a1ce82", false, 0.00f, 0.00f, 0.0f },
    { 0.92f, "#60c5bb", false, 0.00f, 0.00f, 0.0f },
    { 0.71f, "#e7969d", false, 0.00f, 0.00f, 0.0f },
    { 1.10f, "#78d6b0", true,  1.65f, 0.06f, 6.0f },
    { 0.90f, "#d9b473", true,  3.10f, 0.29f, 9.0f },
  };
  const AccelTables& tb = ensureTables();
  int pk = (pl.kind >= 0 && pl.kind < 6) ? pl.kind : 0;
  const PlantType& tp = PTYPES[pk];

  // Exact match to cam.project(plant.x, VANISHING_Y - plant.y, 0.0f) where camera focal=distance=205, cy=112
  float rootX = camCx + (pl.x - 160.0f);
  float rootY = pl.y;

  auto spineX = [&](const SeaweedShootData& sh, float t) -> float {
    float flutter = fastSinf(tb, pl.time * 1.65f + sh.phase - t * 2.0f) * tp.flex;
    float wave = (tp.bSway != 0.0f) ? (fastSinf(tb, pl.time * 1.25f + sh.phase - t * 6.0f) * tp.bSway) : 0.0f;
    return pl.growth * (sh.root + sh.reach * t + sh.curve * fastSinf(tb, t * PI_F) +
                        t * t * (pl.bend + (flutter * 2.0f + wave) * t));
  };

  ctx.save();
  ctx.translate(rootX, rootY);
  fastAquaStroke(ctx, tp.color, 0.72f, [&](Canvas2D& path) {
    for (int si = 0; si < pl.shootCount; si++) {
      const SeaweedShootData& sh = pl.shoots[si];
      float h = sh.height * pl.growth;
      float w = sh.width * pl.growth;
      int nodes = sh.nodes;
      if (tp.hasBlade) {
        float invStalk = 1.0f / fmaxf(0.01f, 1.0f - tp.bStalk);
        auto edge = [&](float t, float side) -> float {
          float along = unitf((t - tp.bStalk) * invStalk);
          float span = 0.25f * fastSinf(tb, PI_F * t) + tp.bWidth * powf(fmaxf(0.0f, fastSinf(tb, PI_F * along)), 0.46f);
          float wv = fastSinf(tb, along * 20.0f - pl.time * 2.0f + sh.phase + side);
          return spineX(sh, t) + side * w * span * (1.0f + wv * 0.28f * along);
        };
        path.moveTo(spineX(sh, 0.0f), 0.0f);
        for (int i = 1; i <= 12; i++) {
          float t = (float)i * (1.0f / 12.0f);
          path.lineTo(edge(t, -1.0f), -h * t);
        }
        for (int i = 11; i > 0; i--) {
          float t = (float)i * (1.0f / 12.0f);
          path.lineTo(edge(t, 1.0f), -h * t);
        }
        path.closePath();
        continue;
      }
      path.moveTo(spineX(sh, 0.0f), 0.0f);
      for (int i = 1; i <= 7; i++) {
        float t = (float)i * (1.0f / 7.0f);
        path.lineTo(spineX(sh, t), -h * t);
      }
      if (pk == 1) { // PLANT_SEA_GRAPE
        int count = std::min(nodes * 2, 8);
        for (int i = 0; i < count; i++) {
          float t = 0.42f + 0.56f * (float)i / (float)std::max(1, count - 1);
          float radius = w * (1.65f - 0.60f * t) * unitf((pl.growth - 0.4f * t) * 3.0f);
          if (radius < 0.25f) continue;
          float cx = spineX(sh, t) + ((i % 2 == 0) ? radius : -radius);
          float cy = -h * t;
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
        float unfurl = unitf((pl.growth - 0.62f * t) * 3.0f);
        if (unfurl < 0.02f) continue;
        float span = w * (1.0f - 0.44f * t) * 6.0f * unfurl;
        float base = spineX(sh, t);
        float py = -h * t;
        for (int sIdx = 0; sIdx < 2; sIdx++) {
          float side = (sIdx == 0) ? -1.0f : 1.0f;
          if (pk == 2) { // PLANT_KAJIME
            float dx = side * span, dy = -span * 0.72f;
            float len = hypotf(dx, dy);
            if (len > 1e-4f) {
              float lw = w * 1.5f * unfurl;
              float nx = -dy / len * lw, ny = dx / len * lw;
              path.moveTo(base, py);
              path.quadraticCurveTo(base + dx * 0.55f + nx, py + dy * 0.55f + ny, base + dx, py + dy);
              path.quadraticCurveTo(base + dx * 0.45f - nx, py + dy * 0.45f - ny, base, py);
            }
          } else {
            path.moveTo(base, py);
            path.quadraticCurveTo(base + side * span * 0.76f, py - 0.5f, base + side * span, py - span * 0.85f);
            path.moveTo(base + side * span * 0.48f, py - span * 0.17f);
            path.lineTo(base + side * span * 0.55f, py - span * 0.75f);
          }
        }
      }
    }
  }, 0.60f + 0.18f * pl.growth);
  ctx.restore();
}

// ===== 1:1 Planted Forest Cabomba/Rotala Stem & Hairgrass Carpet Renderers =====
static inline void drawBioScapeStem(Canvas2D& ctx, float camCx, float simTime,
                                    float x, float z, float baseY, float height, float curve,
                                    float phase, float flex, float bend, int nodes) {
  const AccelTables& tb = ensureTables();
  float sway = fastSinf(tb, simTime * 1.15f + phase) * 2.0f + bend;
  ProjPt basePt  = projectSpace(camCx, x, baseY, z);
  ProjPt midStem = projectSpace(camCx, x + curve * 0.4f + sway * 0.45f, baseY - height * 0.52f, z);
  ProjPt topPt   = projectSpace(camCx, x + curve + sway, baseY - height, z);

  fastAquaStroke(ctx, (z < -16.0f) ? "#248f52" : "#3ed878", 0.64f, [&](Canvas2D& p) {
    p.moveTo(basePt.x, basePt.y);
    p.quadraticCurveTo(midStem.x, midStem.y, topPt.x, topPt.y);
  }, (z < -16.0f) ? 0.58f : 0.78f);

  for (int w = 0; w < nodes; w++) {
    float t = 0.98f - (float)w * 0.16f;
    float wx = x + (curve + sway) * t;
    float wy = baseY - height * t;
    float rW = (13.5f - (float)w * 2.2f) * flex;
    float rH = (6.8f - (float)w * 0.8f) * flex;
    ProjPt ctr = projectSpace(camCx, wx, wy, z);
    float rx = rW * ctr.scale, ry = rH * ctr.scale;

    const Color canopyCol = (z < -16.0f) ? Color{6, 33, 17, 255} : Color{11, 54, 26, 255};
    if (!ctx.fillOvalFast(ctr.x, ctr.y, rx * 0.92f, ry * 0.88f, canopyCol, ctx.globalAlpha * 0.72f)) {
      ctx.beginPath();
      ctx.ellipse(ctr.x, ctr.y, rx * 0.92f, ry * 0.88f, 0.0f, 0.0f, TAU);
      ctx.fillStyle = canopyCol;
      ctx.globalAlpha = 0.72f;
      ctx.fill();
      ctx.globalAlpha = 1.0f;
    }

    const char* crownCol = (w == 0) ? "#8cf56c" : ((z < -16.0f) ? "#3ec96b" : "#5ee87a");
    fastAquaStroke(ctx, crownCol, 0.62f, [&](Canvas2D& p) {
      for (int f = 0; f < 7; f++) {
        float a = -2.85f + ((float)f * (1.0f / 6.0f)) * 2.55f;
        float fx = ctr.x + fastCosf(tb, a) * rx;
        float fy = ctr.y + fastSinf(tb, a) * ry * 1.15f;
        p.moveTo(ctr.x, ctr.y + ry * 0.25f);
        p.quadraticCurveTo((ctr.x + fx) * 0.5f, fy - 1.2f, fx, fy);
      }
    }, (z < -16.0f) ? 0.55f : 0.86f);
  }
}

static inline void drawBioCarpetTuft(Canvas2D& ctx, float camCx, float simTime,
                                     float x, float z, float baseY, float height,
                                     float spread, float phase, float bend, int blades) {
  const AccelTables& tb = ensureTables();
  float sway = fastSinf(tb, simTime * 1.4f + phase) * 1.6f + bend;
  fastAquaStroke(ctx, "#6ef278", 0.65f, [&](Canvas2D& p) {
    for (int b = 0; b < blades; b++) {
      float u = (float)b / (float)std::max(1, blades - 1) - 0.5f;
      float bx = x + u * spread;
      float tipX = bx + u * spread * 0.35f + sway;
      float tipY = baseY - height * (0.78f + 0.24f * fastCosf(tb, u * 2.8f));
      ProjPt r0 = projectSpace(camCx, bx, baseY, z);
      ProjPt r1 = projectSpace(camCx, tipX, tipY, z + u * 2.0f);
      p.moveTo(r0.x, r0.y);
      p.lineTo(r1.x, r1.y);
    }
  }, 0.88f);
}

// ===== 1:1 Direct RGB565 Mote & Seabed/Aquasoil Shadow Batch Accelerators =====
static inline uint16_t blend565LE(uint16_t bg16, uint16_t fg16, uint8_t a) {
  if (a >= 251) return fg16;
  uint32_t a5 = (uint32_t)(a + 4) >> 3;
  if (a5 == 0) return bg16;
  uint32_t bg = (bg16 | ((uint32_t)bg16 << 16)) & 0x07E0F81Fu;
  uint32_t fg = (fg16 | ((uint32_t)fg16 << 16)) & 0x07E0F81Fu;
  uint32_t out = ((((fg - bg) * a5) >> 5) + bg) & 0x07E0F81Fu;
  return (uint16_t)(out | (out >> 16));
}

static inline float aquasoilY(float x, float z) {
  float dxL = (x - 68.0f) * (1.0f / 62.0f);
  float dxR = (x - 252.0f) * (1.0f / 58.0f);
  float leftMound  = 16.0f * expf(-(dxL * dxL));
  float rightMound = 14.0f * expf(-(dxR * dxR));
  float backSlope  = clampf(-z, -24.0f, 48.0f) * 0.12f;
  return BIO_FLOOR_Y + 6.0f - leftMound - rightMound - backSlope;
}

// ===== 1:1 O(N^2) 3D Fish Schooling / Separation Batch Operator (Exact AquariumScene::flock) =====
struct FlockNode {
  uint32_t id;
  int kind;
  bool validPeer;
  float x, y, z, vx, vy, vz, size;
  float flx, fly, flz;
};

static inline void computeFlockBatch(FlockNode* nodes, int n, int tankMode, uint32_t biteFishId) {
  for (int i = 0; i < n; i++) {
    FlockNode& f = nodes[i];
    f.flx = 0.0f;
    f.fly = 0.0f;
    f.flz = 0.0f;
    if (f.kind == BIO_RAY) continue;

    float sx = 0.0f, sy = 0.0f, sz = 0.0f;
    float sepX = 0.0f, sepY = 0.0f, sepZ = 0.0f;
    int schoolCount = 0;
    const bool isSchooler = (f.kind == BIO_TETRA || f.kind == BIO_ALTUM || f.kind == BIO_BLACKTAIL);

    for (int j = 0; j < n; j++) {
      if (i == j) continue;
      const FlockNode& peer = nodes[j];
      if (!peer.validPeer || peer.id == f.id || peer.id == biteFishId) continue;
      float dx = peer.x - f.x, dy = peer.y - f.y, dz = peer.z - f.z;
      float d2 = dx * dx + dy * dy + dz * dz;
      if (d2 <= 1e-4f) continue;

      bool sameKind = (peer.kind == f.kind);
      float minSep = 0.0f;
      if (sameKind) {
        if (f.kind == BIO_ALTUM)          minSep = 54.0f;
        else if (f.kind == BIO_BLACKTAIL) minSep = 42.0f;
        else if (f.kind == BIO_TETRA)     minSep = 36.0f;
        else minSep = 26.0f + 17.0f * (f.size + peer.size);
      } else {
        minSep = 12.0f * (f.size + peer.size);
      }

      float maxCheck = minSep;
      if (isSchooler && sameKind) {
        float sr = (f.kind == BIO_ALTUM) ? 88.0f : ((f.kind == BIO_BLACKTAIL) ? 110.0f : 118.0f);
        if (sr > maxCheck) maxCheck = sr;
      }
      if (d2 > maxCheck * maxCheck) continue;

      float gap = sqrtf(d2);
      if (gap < minSep) {
        if (tankMode == 4 && isPelagicCruiser(f.kind)) {
          if (f.kind != BIO_WHALE) {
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
        if (sameKind) {
          float laneSign = (f.id > peer.id) ? 1.0f : -1.0f;
          float ratio = (minSep - gap) / minSep;
          if (f.kind != BIO_CRAB && f.kind != BIO_SHRIMP) sepY += laneSign * 7.5f * ratio;
          sepZ -= laneSign * 6.5f * ratio;
        }
      }

      if (isSchooler && sameKind) {
        bool isAltum = (f.kind == BIO_ALTUM);
        bool isBlacktail = (f.kind == BIO_BLACKTAIL);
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
    f.flx = sepX + sx * inv;
    f.fly = sepY + sy * inv;
    f.flz = sepZ + sz * inv;
  }
}

// =========================================================================================
// 1:1 Hardware-FPU 32-bit Float Ecosystem Simulation & Depth-Sorted Batch Render Engine
// Eliminates Lua 5.4 software-emulated 64-bit double overhead & 2,200+ PSRAM hash lookups!
// =========================================================================================
struct BioWorld {
  static constexpr float W_F = 320.0f;
  static constexpr float H_F = 240.0f;
  static constexpr float NEAR_FLOOR_Y = 203.0f;
  static constexpr float BITE_DUR = 0.78f;
  static constexpr int CAPACITY = 18;
  static constexpr int MAX_FISH = 24;
  static constexpr int MAX_PLANTS = 8;
  static constexpr int MAX_STEMS = 40;
  static constexpr int MAX_CARPET = 36;
  static constexpr int MAX_MOSS = 12;
  static constexpr int MAX_MOTES = 24;
  static constexpr int MAX_FOOD = 40;
  static constexpr int MAX_BUBBLES = 56;
  static constexpr int MAX_PEARLS = 56;
  static constexpr int MAX_RIPPLES = 14;

  enum { F_IDLE = 0, F_WAITING = 1, F_BITING = 2, F_LANDING = 3, F_RETRACTING = 4 };
  enum { T_FEED = 0, T_ROD = 1, T_HAND = 2 };

  struct SimFish {
    uint32_t id;
    int kind;
    float x, y, z, vx, vy, vz, ax, ay, az;
    float facing, bend, inflate, perch, hunger;
    float fright, fleeX, fleeY, size, phase, rhythm;
    float goalX, goalY, goalZ;
    bool goalPerch, goalDepthCruise;
    int goalPlantIdx;
    float nextGoal, beat, yaw, yawRate, pitch, roll, speed, effort;
    uint32_t bottomMealId;
    float feedSide;
    bool bottomFeeding, hasFeedingYaw, attaching;
    float feedingYaw;
    float bell, trailX, trailZ, trailStretch;
    bool hasStride, isCherry, hasManta;
    float stride, tailEscape;
    float mYaw, mYawRate, mPitch, mRoll, mZ, mSpeed, mPhase, mEffort, mTurnBias, mCadence, mTurnSide, mGoalX, mGoalY, mGoalZ;
    bool biteActive;
    float biteX, biteY, biteAge;
    float entryDelay, entryTimer, entryDuration, entryDir, entryStartX, entryTargetX, entryBaseY;
    bool entryRippled;
    float flx, fly, flz;
  };

  struct SimPlant {
    SeaweedPlantData draw;
    uint32_t seed;
    float height, phase, velocity, progress;
    int stageIdx;
  };

  struct SimStem {
    float x, z, baseY, height, curve, phase, flex, bend, velocity;
    int nodes;
  };

  struct SimCarpet {
    float x, z, baseY, height, spread, phase, bend;
    int blades;
  };

  struct SimMossPad {
    float x, y, z, rx, ry, rz;
  };

  struct SimMote {
    float x, y, z, speed, phase;
  };

  struct SimFood {
    uint32_t id;
    float x, y, sink, phase, age, landedAge;
  };

  struct SimBubble {
    float x, y, z, age, life, radius, rise, drift;
  };

  struct SimPearl {
    float x, y, z, age, hold, life, radius, rise, drift, phase;
  };

  struct SimRipple {
    float x, y, age, radius;
  };

  struct SimFishing {
    int state;
    float x, rodX, baseRodX, y, lureX, lureY, lureTargetX, castOffset, targetY;
    float driftPhase, driftAmp;
    int baitColIdx;
    uint32_t biteFishId;
    float biteTimer, waitTime, minBiteWait, animTime, animDuration, startLureX, startLureY;
    bool breachedSurface;
    float splashTimer;
    int caughtCount;
  };

  struct SimHand {
    bool active;
    float x, y;
    bool grabbing;
    uint32_t caughtFishId;
    float rippleCooldown;
  };

  int tankMode = 0;
  int toolMode = T_FEED;
  uint32_t rngState = 0xC7BE2026u;
  uint32_t nextFishId = 100u;
  uint32_t nextFoodId = 1u;
  float simTime = 0.0f;
  float stepAccum = 0.0f;
  float nextBubble = 3.2f;
  float nextPearl = 0.22f;
  float reefX = 253.0f, reefY = 215.0f;
  float cursorX = 160.0f, cursorY = 120.0f;
  float castForce = 0.0f;
  float lastFeedX = 160.0f, lastCastX = 160.0f, lastCastY = 136.0f;
  int eaten = 0;
  const char* pendingCue = nullptr;

  int fishCount = 0;
  int plantCount = 0;
  int stemCount = 0;
  int carpetCount = 0;
  int mossCount = 0;
  int moteCount = 0;
  int foodCount = 0;
  int bubbleCount = 0;
  int pearlCount = 0;
  int rippleCount = 0;

  SimFish fish[MAX_FISH];
  SimPlant plants[MAX_PLANTS];
  SimStem scapeStems[MAX_STEMS];
  SimCarpet scapeCarpet[MAX_CARPET];
  SimMossPad scapeMossPads[MAX_MOSS];
  SimMote motes[MAX_MOTES];
  SimFood food[MAX_FOOD];
  SimBubble bubbles[MAX_BUBBLES];
  SimPearl pearls[MAX_PEARLS];
  SimRipple ripples[MAX_RIPPLES];
  SimFishing fishing{};
  SimHand hand{};

  static inline float wrapTau(float a) {
    a = fmodf(a, TAU);
    return (a < 0.0f) ? (a + TAU) : a;
  }
  static inline float angleDelta(float target, float current) {
    float d = fmodf(target - current + PI_F, TAU);
    if (d < 0.0f) d += TAU;
    return d - PI_F;
  }
  static inline float easef(float cur, float tgt, float rate, float dt) {
    return cur + (tgt - cur) * (1.0f - expf(-rate * dt));
  }
  static inline float pulsef(float a) { return 0.5f + 0.5f * sinf(a); }
  static inline float hypot2f(float x, float y) { return sqrtf(x * x + y * y); }
  static inline float hypot3f(float x, float y, float z) { return sqrtf(x * x + y * y + z * z); }

  static inline float speciesHomeY(int k) {
    static constexpr float YS[BIO_KIND_COUNT] = {
      92.0f, 120.0f, 126.0f, 64.0f, 128.0f, 165.0f, 150.0f, BIO_FLOOR_Y,
      88.0f, 194.0f, 112.0f, 96.0f, 110.0f, 112.0f, 114.0f, 116.0f, 108.0f
    };
    return (k >= 0 && k < BIO_KIND_COUNT) ? YS[k] : 110.0f;
  }
  static inline float speciesRangeY(int k) {
    static constexpr float RS[BIO_KIND_COUNT] = {
      54.0f, 56.0f, 58.0f, 40.0f, 50.0f, 30.0f, 46.0f, 0.0f,
      54.0f, 16.0f, 52.0f, 54.0f, 76.0f, 72.0f, 76.0f, 62.0f, 82.0f
    };
    return (k >= 0 && k < BIO_KIND_COUNT) ? RS[k] : 50.0f;
  }

  struct PlantMeta {
    float cycleHours, height, minHeight, spread;
    int shoots;
    float flex;
    bool hasBlade;
    float bWidth, bStalk, bSway;
  };
  static inline const PlantMeta& plantMeta(int k) {
    static const PlantMeta PM[6] = {
      { 32.0f,  49.0f,   0.0f, 15.0f, 3, 1.20f, true,  4.70f, 0.15f, 0.0f },
      { 54.0f,  23.0f,   0.0f, 13.0f, 5, 0.42f, false, 0.00f, 0.00f, 0.0f },
      { 24.0f,  40.0f,   0.0f, 10.0f, 3, 0.92f, false, 0.00f, 0.00f, 0.0f },
      { 36.0f,  34.0f,   0.0f, 12.0f, 2, 0.71f, false, 0.00f, 0.00f, 0.0f },
      { 48.0f, 105.0f,  94.0f, 13.0f, 5, 1.10f, true,  1.65f, 0.06f, 6.0f },
      { 72.0f, 116.0f, 102.0f, 16.0f, 3, 0.90f, true,  3.10f, 0.29f, 9.0f },
    };
    return PM[(k >= 0 && k < 6) ? k : 0];
  }

  float rand01() {
    uint32_t x = rngState ? rngState : 0xC7BE2026u;
    x ^= (x << 13);
    x ^= (x >> 17);
    x ^= (x << 5);
    rngState = x;
    return (float)(x & 0x00FFFFFFu) * (1.0f / 16777216.0f);
  }
  float between(float lo, float hi) { return lo + (hi - lo) * rand01(); }
  void stirEntropy() {
    uint32_t tInt = (uint32_t)(simTime * 100000.0f);
    rngState ^= (tInt * 0x9E3779B1u + 0x9E3779B9u);
    if (rngState == 0) rngState = 0xC7BE2026u;
  }
  float pickSpotX(float lastX, float margin = 28.0f) {
    stirEntropy();
    float nx = between(margin, W_F - margin);
    for (int tr = 0; tr < 8 && fabsf(nx - lastX) < 58.0f; tr++) {
      stirEntropy();
      nx = between(margin, W_F - margin);
    }
    return nx;
  }

  void resetTransient() {
    foodCount = 0;
    bubbleCount = 0;
    pearlCount = 0;
    rippleCount = 0;
    nextBubble = simTime + 3.0f;
    nextPearl = simTime + 0.22f;
    toolMode = T_FEED;
    fishing = {};
    fishing.state = F_IDLE;
    fishing.x = fishing.rodX = fishing.baseRodX = fishing.lureX = fishing.lureTargetX = 160.0f;
    fishing.y = 24.0f; fishing.lureY = 28.0f; fishing.targetY = 160.0f;
    fishing.driftAmp = 6.0f; fishing.minBiteWait = 1.4f; fishing.animDuration = 0.78f;
    hand = {};
    hand.x = 160.0f; hand.y = 120.0f;
  }

  static void fillPoseFromSim(const SimFish& f, BioPose& p, float camCx) {
    p = BioPose{};
    p.camCx = camCx;
    p.kind = f.kind;
    p.x = f.x; p.y = f.y; p.z = f.z; p.size = f.size;
    p.yaw = f.yaw; p.pitch = f.pitch; p.roll = f.roll;
    p.beat = f.beat; p.effort = f.effort; p.bend = f.bend; p.inflate = f.inflate;
    p.perch = f.perch; p.stride = f.stride; p.vx = f.vx; p.vz = f.vz;
    p.bell = f.bell; p.trailX = f.trailX; p.trailZ = f.trailZ; p.trailStretch = f.trailStretch;
    p.tailEscape = f.tailEscape; p.phase = f.phase;
    p.isCherry = f.isCherry;
    p.hasManta = f.hasManta;
    p.mYaw = f.mYaw; p.mPitch = f.mPitch; p.mRoll = f.mRoll; p.mZ = f.mZ;
    p.mPhase = f.mPhase; p.mEffort = f.mEffort; p.mTurnBias = f.mTurnBias;
    p.biteActive = f.biteActive; p.biteX = f.biteX; p.biteY = f.biteY; p.biteAge = f.biteAge;
  }

  Vec3 mouthPos(const SimFish& f) const {
    BioPose p;
    fillPoseFromSim(f, p, 160.0f);
    p.prepare();
    return p.mouthWorld(ensureTables());
  }

  SimFish* findFishById(uint32_t id) {
    if (!id) return nullptr;
    for (int i = 0; i < fishCount; i++) {
      if (fish[i].id == id) return &fish[i];
    }
    return nullptr;
  }

  void pulse(float x, float y, float radius) {
    if (rippleCount >= MAX_RIPPLES) {
      memmove(&ripples[0], &ripples[1], (MAX_RIPPLES - 1) * sizeof(SimRipple));
      rippleCount = MAX_RIPPLES - 1;
    }
    ripples[rippleCount++] = { x, y, 0.0f, radius };
  }

  void spawnPearl(float x, float y, float z, bool detached) {
    if (pearlCount >= MAX_PEARLS) {
      memmove(&pearls[0], &pearls[1], (MAX_PEARLS - 1) * sizeof(SimPearl));
      pearlCount = MAX_PEARLS - 1;
    }
    pearls[pearlCount++] = {
      x, y, z,
      detached ? 0.46f : 0.0f,
      detached ? 0.0f : between(0.32f, 0.72f),
      between(2.1f, 3.2f),
      between(0.65f, 1.35f),
      between(17.0f, 25.0f),
      between(-2.4f, 2.4f),
      between(0.0f, TAU)
    };
  }

  void burstPearls(int count = 20) {
    for (int i = 0; i < count; i++) {
      if (i % 3 == 0 && mossCount > 0) {
        const auto& pad = scapeMossPads[i % mossCount];
        spawnPearl(pad.x + between(-pad.rx * 0.7f, pad.rx * 0.7f),
                   pad.y - between(1.0f, pad.ry),
                   pad.z + between(-4.0f, 4.0f), true);
      } else if ((i % 3 == 1 || mossCount == 0) && stemCount > 0) {
        const auto& st = scapeStems[(i * 5) % stemCount];
        float t = between(0.45f, 0.92f);
        spawnPearl(st.x + st.bend * t * t, st.baseY - st.height * t, st.z, true);
      } else if (carpetCount > 0) {
        const auto& cp = scapeCarpet[(i * 3) % carpetCount];
        spawnPearl(cp.x + between(-4.0f, 4.0f), cp.baseY - cp.height * 0.85f, cp.z, true);
      }
    }
  }

  static void plantUpdateGrowth(SimPlant& pl, float progress) {
    float p = fmodf(progress, 1.0f);
    if (p < 0.0f) p += 1.0f;
    pl.progress = p;
    pl.stageIdx = (p < 0.12f) ? 0 : ((p < 0.50f) ? 1 : ((p < 0.76f) ? 2 : 3));
    float frac = unitf(fminf(p / 0.5f, (1.0f - p) / 0.24f));
    pl.draw.growth = 0.24f + 0.76f * frac * frac * (3.0f - 2.0f * frac);
  }

  static SimPlant plantCreate(int kind, uint32_t seed, float x, float y, float progress = 0.5f) {
    int pk = (kind >= 0 && kind < 6) ? kind : 0;
    const PlantMeta& pm = plantMeta(pk);
    uint32_t st = seed;
    auto rnd = [&]() -> float {
      st = st * 1664525u + 1013904223u;
      return (float)st * (1.0f / 4294967296.0f);
    };
    float sz = 0.82f + 0.30f * rnd();
    int cnt = std::min(pm.shoots + (int)floorf(rnd() * 2.0f), 8);
    SimPlant pl{};
    pl.draw.kind = pk;
    pl.draw.x = x;
    pl.draw.y = y;
    pl.draw.shootCount = cnt;
    pl.seed = seed;
    float maxH = 1.0f;
    for (int i = 0; i < cnt; i++) {
      float side = (cnt > 1) ? (2.0f * (float)i / (float)(cnt - 1) - 1.0f) : 0.0f;
      auto& sh = pl.draw.shoots[i];
      sh.root = side * ((pk == 3) ? 6.0f : 3.0f);
      sh.reach = pm.spread * sz * (side + (rnd() - 0.5f) * 0.25f);
      sh.height = pm.height * sz * (1.0f - (pm.hasBlade ? 0.22f : 0.33f) * fabsf(side)) * (0.86f + 0.25f * rnd());
      sh.curve = (rnd() - 0.5f) * 5.0f;
      sh.phase = rnd() * TAU;
      sh.width = (0.8f + 0.45f * rnd()) * sz;
      sh.nodes = ((pk == 3) ? 3 : 4) + (int)floorf(rnd() * 3.0f);
      if (sh.height > maxH) maxH = sh.height;
    }
    pl.height = maxH;
    if (pm.minHeight > 0.0f && maxH > 0.01f) {
      float targetH = pm.minHeight + (pm.height - pm.minHeight) * (sz - 0.82f) / 0.30f;
      float sc = targetH / maxH;
      for (int i = 0; i < cnt; i++) pl.draw.shoots[i].height *= sc;
      pl.height = targetH;
    }
    pl.phase = rnd() * TAU;
    pl.draw.bend = 0.0f;
    pl.velocity = 0.0f;
    pl.draw.time = 0.0f;
    plantUpdateGrowth(pl, progress);
    return pl;
  }

  static float plantSpineX(const SimPlant& pl, const SeaweedShootData& sh, float t) {
    const PlantMeta& pm = plantMeta(pl.draw.kind);
    const AccelTables& tb = ensureTables();
    float flutter = fastSinf(tb, pl.draw.time * 1.65f + sh.phase - t * 2.0f) * pm.flex;
    float wave = (pm.bSway != 0.0f) ? (fastSinf(tb, pl.draw.time * 1.25f + sh.phase - t * 6.0f) * pm.bSway) : 0.0f;
    return pl.draw.growth * (sh.root + sh.reach * t + sh.curve * fastSinf(tb, t * PI_F) +
                             t * t * (pl.draw.bend + (flutter * 2.0f + wave) * t));
  }

  static void plantPerch(const SimPlant& pl, float& ox, float& oy) {
    if (pl.draw.shootCount <= 0) { ox = pl.draw.x; oy = pl.draw.y - 20.0f; return; }
    const auto& sh = pl.draw.shoots[pl.draw.shootCount / 2];
    ox = pl.draw.x + plantSpineX(pl, sh, 0.64f);
    oy = pl.draw.y - sh.height * pl.draw.growth * 0.64f;
  }

  void plantStep(SimPlant& pl, float dt) {
    const PlantMeta& pm = plantMeta(pl.draw.kind);
    const AccelTables& tb = ensureTables();
    float flow = 4.6f * fastSinf(tb, simTime * 1.15f + pl.draw.x * 0.021f) + 2.0f * fastSinf(tb, simTime * 1.8f + pl.phase);
    float curH = pl.height * pl.draw.growth;
    for (int i = 0; i < fishCount; i++) {
      const auto& a = fish[i];
      float distRoot = pl.draw.y - a.y;
      float sampleH = (pm.minHeight > 0.0f) ? clampf(distRoot, 0.0f, curH) : (pm.height * pl.draw.growth * 0.55f);
      float az = a.hasManta ? a.mZ : a.z;
      float dx = a.x - pl.draw.x, dy = sampleH - distRoot;
      float d2 = dx * dx + dy * dy + az * az;
      if (d2 < 1444.0f) {
        flow += (1.0f - sqrtf(d2) * (1.0f / 38.0f)) * a.vx * 0.45f;
      }
    }
    float target = clampf(flow, -16.0f, 16.0f) * pm.flex;
    pl.velocity += ((target - pl.draw.bend) * 24.0f - pl.velocity * 5.5f) * dt;
    pl.draw.bend += pl.velocity * dt;
    pl.draw.time = simTime;
  }

  void growPlants(float seconds) {
    for (int i = 0; i < plantCount; i++) {
      auto& pl = plants[i];
      float nextProg = pl.progress + seconds / (plantMeta(pl.draw.kind).cycleHours * 3600.0f);
      if (nextProg >= 1.0f) {
        bool used[6] = {false};
        for (int j = 0; j < plantCount; j++) if (j != i && plants[j].draw.kind >= 0 && plants[j].draw.kind < 6) used[plants[j].draw.kind] = true;
        int pool[6], pn = 0;
        for (int k = 0; k < 6; k++) if (!used[k]) pool[pn++] = k;
        int nextKind = (pn == 0) ? ((int)(rand01() * 6.0f) % 6) : pool[(int)(rand01() * pn) % pn];
        rand01();
        uint32_t nextSeed = ((rngState & 0x00FFFFFFu) << 8) + 1u;
        pl = plantCreate(nextKind, nextSeed, pl.draw.x, pl.draw.y, fmodf(nextProg, 1.0f));
      } else {
        plantUpdateGrowth(pl, nextProg);
      }
    }
  }

  bool addFish(int kind, float x, float y, float heading) {
    if (fishCount >= CAPACITY || fishCount >= MAX_FISH) return false;
    int fk = (kind >= 0 && kind < BIO_KIND_COUNT) ? kind : 0;
    const auto& sp = BIO_SPECIES[fk];
    SimFish f{};
    f.id = nextFishId++;
    f.kind = fk;
    f.x = x; f.y = y; f.z = 0.0f;
    f.vx = heading * sp.speed * 0.65f;
    f.facing = heading;
    f.hunger = 0.65f;
    f.fleeX = heading;
    f.size = sp.size * between(0.89f, 1.13f);
    f.phase = between(0.0f, TAU);
    f.rhythm = between(0.86f, 1.17f);
    f.goalX = clampf(x + 85.0f * heading, 30.0f, W_F - 30.0f);
    f.goalY = y;
    f.goalZ = 0.0f;
    f.goalPlantIdx = -1;
    f.nextGoal = simTime + between(3.0f, 6.0f);
    f.beat = f.phase;
    f.speed = 15.0f;
    f.effort = 0.65f;
    f.feedSide = 1.0f;
    f.entryDuration = 1.5f;
    f.entryDir = 1.0f;
    f.entryStartX = -36.0f;
    f.entryTargetX = 96.0f;
    f.entryBaseY = 110.0f;

    if (sp.swim.active) {
      f.yaw = (heading < 0.0f) ? PI_F : 0.0f;
      f.speed = fabsf(f.vx);
      f.goalZ = sinf(f.phase) * sp.swim.depth * 0.8f;
    }
    if (fk == BIO_JELLY || fk == BIO_CRAB) {
      float dep = (fk == BIO_JELLY) ? 43.0f : 14.0f;
      f.z = sinf(f.phase) * dep * 0.6f;
      f.goalZ = -cosf(f.phase) * dep;
    }
    if (fk == BIO_CRAB || fk == BIO_SHRIMP) f.hasStride = true;
    if (fk == BIO_SHRIMP) f.goalY = BIO_FLOOR_Y - 8.0f;
    if (fk == BIO_RAY) {
      f.hasManta = true;
      f.mYaw = (heading < 0.0f) ? (PI_F - 0.64f) : 0.64f;
      f.mPitch = -0.12f;
      f.mRoll = heading * 0.16f;
      f.mZ = -25.0f;
      f.mSpeed = 24.0f;
      f.mPhase = 0.45f + f.phase * 0.12f;
      f.mEffort = 0.81f;
      f.mCadence = 2.6f + f.phase * 0.12f;
      f.mTurnSide = heading;
      f.mGoalX = (heading < 0.0f) ? 44.0f : (W_F - 44.0f);
      f.mGoalY = f.y - 22.0f;
      f.mGoalZ = 29.0f;
      f.z = f.mZ;
    }
    fish[fishCount++] = f;
    return true;
  }

  SimFish* spawnIncomingFish(float avoidRodX = -1.0f, bool instantInside = false) {
    if (fishCount >= CAPACITY || fishCount >= MAX_FISH) return nullptr;
    int pool[17], pn = 0;
    if (tankMode == 1) {
      pool[pn++] = BIO_TETRA; pool[pn++] = BIO_SHRIMP;
    } else if (tankMode == 2) {
      pool[pn++] = BIO_ALTUM;
    } else if (tankMode == 3) {
      pool[pn++] = BIO_BLACKTAIL;
    } else if (tankMode == 4) {
      bool hasWhale = false, hasWS = false;
      for (int i = 0; i < fishCount; i++) {
        if (fish[i].kind == BIO_WHALE) hasWhale = true;
        if (fish[i].kind == BIO_WHALESHARK) hasWS = true;
      }
      pool[pn++] = BIO_SHARK; pool[pn++] = BIO_SHARK; pool[pn++] = BIO_HAMMERHEAD;
      pool[pn++] = BIO_RAY;   pool[pn++] = BIO_TUNA;  pool[pn++] = BIO_TUNA;
      if (!hasWS) pool[pn++] = BIO_WHALESHARK;
      if (!hasWhale) pool[pn++] = BIO_WHALE;
    } else {
      bool hasRay = false, hasCrab = false;
      for (int i = 0; i < fishCount; i++) {
        if (fish[i].kind == BIO_RAY) hasRay = true;
        if (fish[i].kind == BIO_CRAB) hasCrab = true;
      }
      for (int k = 0; k < BIO_KIND_COUNT; k++) {
        if (k != BIO_ALTUM && k != BIO_BLACKTAIL && !isPelagicCruiser(k)) {
          if (!(hasRay && k == BIO_RAY) && !(hasCrab && k == BIO_CRAB)) pool[pn++] = k;
        }
      }
    }
    if (pn <= 0) return nullptr;
    int kind = pool[(int)(rand01() * pn) % pn];
    float edge = (kind == BIO_WHALE) ? -1.0f
      : ((avoidRodX >= 0.0f && rand01() < 0.76f) ? ((avoidRodX > W_F * 0.5f) ? -1.0f : 1.0f)
      : ((rand01() < 0.5f) ? -1.0f : 1.0f));
    float heading = -edge;
    float offM = (kind == BIO_WHALE) ? 168.0f
      : (isShark(kind) ? 116.0f
      : ((kind == BIO_TUNA) ? 68.0f
      : ((kind == BIO_RAY) ? 62.0f
      : ((kind == BIO_ALTUM || kind == BIO_TANG || kind == BIO_BETTA) ? 40.0f : 32.0f))));
    float startX = instantInside ? ((edge < 0.0f) ? 28.0f : (W_F - 28.0f))
                                 : ((edge < 0.0f) ? -offM : (W_F + offM));
    float y = (kind == BIO_CRAB) ? BIO_FLOOR_Y
      : ((kind == BIO_SHRIMP) ? between(166.0f, BIO_FLOOR_Y - 10.0f)
      : clampf(speciesHomeY(kind) + between(-18.0f, 18.0f), 40.0f, 166.0f));
    if (!addFish(kind, startX, y, heading)) return nullptr;
    SimFish& nf = fish[fishCount - 1];
    if (tankMode == 1 && kind == BIO_SHRIMP) nf.isCherry = true;
    float targetX = (heading > 0.0f) ? between(78.0f, 136.0f) : between(W_F - 136.0f, W_F - 78.0f);
    if (!instantInside) {
      nf.entryDelay = 0.14f;
      nf.entryDuration = (kind == BIO_RAY) ? 1.95f : ((kind == BIO_CRAB) ? 1.72f : 1.48f);
      nf.entryTimer = nf.entryDuration;
      nf.entryDir = heading;
      nf.entryStartX = startX;
      nf.entryTargetX = targetX;
      nf.entryBaseY = y;
      nf.entryRippled = false;
      nf.z = 5.0f;
      nf.yaw = (heading > 0.0f) ? 0.0f : PI_F;
      nf.facing = heading;
      if (nf.hasManta) {
        nf.mYaw = (heading > 0.0f) ? 0.08f : (PI_F - 0.08f);
        nf.mZ = 5.0f;
        nf.mPitch = -0.04f;
        nf.mRoll = 0.09f * heading;
        nf.mGoalX = (heading > 0.0f) ? (W_F - 46.0f) : 46.0f;
        nf.mGoalY = y;
      }
    }
    nf.goalX = clampf(targetX + heading * between(56.0f, 110.0f), 28.0f, W_F - 28.0f);
    nf.goalY = (kind == BIO_SHRIMP) ? (BIO_FLOOR_Y - 8.0f) : y;
    nf.goalZ = 0.0f;
    nf.goalPerch = false;
    nf.goalDepthCruise = false;
    nf.goalPlantIdx = -1;
    return &nf;
  }

  void cancelLine() {
    if (fishing.state == F_LANDING && fishing.biteFishId != 0) {
      SimFish* caught = findFishById(fishing.biteFishId);
      if (caught) {
        uint32_t cid = caught->id;
        float rx = fishing.rodX;
        for (int i = 0; i < fishCount; i++) {
          if (fish[i].id == cid) {
            for (int k = i; k + 1 < fishCount; k++) fish[k] = fish[k + 1];
            fishCount--;
            break;
          }
        }
        fishing.caughtCount++;
        spawnIncomingFish(rx, true);
      }
    }
    fishing.state = F_IDLE;
    fishing.biteFishId = 0;
    fishing.biteTimer = 0.0f;
    fishing.animTime = 0.0f;
  }

  void moveHand(float x, float y) {
    float nx = clampf(x, 16.0f, W_F - 16.0f);
    float ny = clampf(y, 26.0f, BIO_FLOOR_Y - 6.0f);
    float dist = hypot2f(nx - hand.x, ny - hand.y);
    hand.active = true;
    hand.x = nx;
    hand.y = ny;
    if (dist > 7.0f && hand.rippleCooldown <= 0.0f) {
      pulse(nx, ny, 24.0f);
      hand.rippleCooldown = 0.22f;
    }
    if (hand.caughtFishId == 0 && dist > 3.0f) {
      for (int i = 0; i < fishCount; i++) {
        auto& f = fish[i];
        ProjPt sp = projectSpace(160.0f, f.x, f.y, f.hasManta ? f.mZ : f.z);
        float gap = hypot2f(sp.x - nx, sp.y - ny);
        if (gap < 48.0f) {
          f.fright = fmaxf(f.fright, 0.35f + (1.0f - gap / 48.0f) * 0.45f);
          f.fleeX = (gap > 0.1f) ? ((sp.x - nx) / gap) : ((f.facing >= 0.0f) ? 1.0f : -1.0f);
          f.fleeY = (gap > 0.1f) ? ((sp.y - ny) / gap) : 0.0f;
        }
      }
    }
  }

  bool grabHand() {
    hand.active = true;
    hand.grabbing = true;
    if (findFishById(hand.caughtFishId)) return true;
    hand.caughtFishId = 0;
    SimFish* nearest = nullptr;
    float bestGap = 32.0f;
    for (int i = 0; i < fishCount; i++) {
      auto& f = fish[i];
      if (f.id == fishing.biteFishId) continue;
      ProjPt sp = projectSpace(160.0f, f.x, f.y, f.hasManta ? f.mZ : f.z);
      float gap = hypot2f(sp.x - hand.x, sp.y - hand.y);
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
    SimFish* f = findFishById(hand.caughtFishId);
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

  void feed(float x = -1.0f, float y = 26.0f, int count = 6) {
    float dropX = (x < 0.0f) ? (lastFeedX = pickSpotX(lastFeedX, 42.0f)) : clampf(x, 24.0f, W_F - 24.0f);
    pulse(dropX, y, 24.0f);
    for (int i = 0; i < count; i++) {
      if (foodCount >= 36) {
        memmove(&food[0], &food[1], 35 * sizeof(SimFood));
        foodCount = 35;
      }
      food[foodCount++] = {
        nextFoodId++,
        clampf(dropX + between(-18.0f, 18.0f), 12.0f, W_F - 12.0f),
        clampf(y + between(-5.0f, 6.0f), 6.0f, BIO_FLOOR_Y),
        between(6.5f, 12.5f),
        between(0.0f, TAU),
        0.0f, 0.0f
      };
    }
  }

  void scare(float x = 160.0f, float y = 120.0f) {
    pulse(x, y, 106.0f);
    if (tankMode == 1) burstPearls(22);
    for (int i = 0; i < fishCount; i++) {
      auto& f = fish[i];
      ProjPt sp = projectSpace(160.0f, f.x, f.y, f.hasManta ? f.mZ : f.z);
      float dx = sp.x - x, dy = sp.y - y;
      float len = hypot2f(dx, dy);
      float strength = clampf(1.0f - len / 130.0f, 0.0f, 1.0f);
      if (strength > 0.0f) {
        f.fright = fmaxf(f.fright, 0.45f + strength * 1.35f);
        f.fleeX = (len > 0.01f) ? (dx / len) : ((f.facing >= 0.0f) ? 1.0f : -1.0f);
        f.fleeY = (len > 0.01f) ? (dy / len) : 0.0f;
        if (f.kind == BIO_SHRIMP && strength > 0.25f) f.tailEscape = 0.42f;
      }
    }
  }

  void castLine(float x = -1.0f, float targetY = -1.0f) {
    if (fishing.state == F_LANDING) cancelLine();
    stirEntropy();
    bool hasTapForce = false;
    float tapForce01 = 0.5f;
#ifdef ARDUINO
    uint32_t nowMs = millis();
    if (HostRuntime::imu_last_tap_force_ms != 0 && (nowMs - HostRuntime::imu_last_tap_force_ms) < 650u) {
      hasTapForce = true;
      tapForce01 = clampf(HostRuntime::imu_last_tap_force, 0.05f, 1.0f);
    }
#endif
    float rodX = 160.0f, landedX = 160.0f, landedY = 135.0f;
    if (x >= 0.0f) {
      rodX = clampf(x, 24.0f, W_F - 24.0f);
      float span = 18.0f + tapForce01 * 36.0f;
      landedX = clampf(rodX + between(-span, span), 24.0f, W_F - 24.0f);
      if (targetY >= 0.0f) landedY = clampf(targetY + between(-6.0f, 6.0f), 68.0f, 178.0f);
    } else {
      for (int tr = 0; tr < 10; tr++) {
        stirEntropy();
        rodX = between(26.0f, W_F - 26.0f);
        float dir = (rodX < 74.0f) ? 1.0f : ((rodX > W_F - 74.0f) ? -1.0f : ((rand01() < 0.5f) ? -1.0f : 1.0f));
        float span = hasTapForce ? (16.0f + tapForce01 * 56.0f) : between(14.0f, 62.0f);
        landedX = clampf(rodX + dir * between(span * 0.45f, span), 24.0f, W_F - 24.0f);
        landedY = (targetY >= 0.0f)
          ? clampf(targetY + between(-8.0f, 8.0f), 68.0f, 178.0f)
          : (hasTapForce
              ? clampf(mixf(74.0f, 174.0f, tapForce01) + between(-18.0f, 18.0f), 68.0f, 178.0f)
              : between(70.0f, 176.0f));
        if (hypot2f(landedX - lastCastX, landedY - lastCastY) >= 66.0f && fabsf(landedX - lastCastX) >= 44.0f) break;
      }
    }
    lastCastX = landedX; lastCastY = landedY;
    fishing.state = F_WAITING;
    fishing.baseRodX = fishing.rodX = rodX;
    fishing.castOffset = landedX - rodX;
    fishing.lureTargetX = landedX;
    fishing.x = fishing.lureX = mixf(rodX, landedX, 0.35f);
    fishing.y = 22.0f;
    fishing.lureY = 8.0f;
    fishing.targetY = landedY;
    cursorX = rodX; cursorY = landedY;
    fishing.driftPhase = between(0.0f, TAU);
    fishing.driftAmp = between(4.0f, 8.5f);
    fishing.baitColIdx = (int)(rand01() * 3.0f) % 3;
    fishing.biteFishId = 0;
    fishing.biteTimer = 0.0f;
    fishing.waitTime = 0.0f;
    fishing.minBiteWait = between(1.05f, 1.85f);
    fishing.animTime = 0.0f;
    fishing.breachedSurface = false;
    fishing.splashTimer = 0.0f;
  }

  void steerLine(float x) {
    if (fishing.state != F_WAITING && fishing.state != F_BITING) return;
    float rodX = clampf(x, 24.0f, W_F - 24.0f);
    fishing.rodX = rodX;
    fishing.lureTargetX = clampf(rodX + fishing.castOffset, 24.0f, W_F - 24.0f);
  }

  void pushBubble(float x, float y, float z, float life, float r, float rise, float drift) {
    if (bubbleCount >= MAX_BUBBLES) {
      memmove(&bubbles[0], &bubbles[1], (MAX_BUBBLES - 1) * sizeof(SimBubble));
      bubbleCount = MAX_BUBBLES - 1;
    }
    bubbles[bubbleCount++] = { x, y, z, 0.0f, life, r, rise, drift };
  }

  bool reelLine() {
    if (fishing.state == F_LANDING) return true;
    if (fishing.state == F_RETRACTING || fishing.state == F_IDLE) return false;

    if (fishing.state == F_WAITING && fishing.waitTime >= 0.45f &&
        (fishing.lureY > 60.0f || fabsf(fishing.lureY - fishing.targetY) < 22.0f)) {
      SimFish* nearF = nullptr;
      float bestD = 38.0f;
      for (int i = 0; i < fishCount; i++) {
        auto& f = fish[i];
        if (f.entryTimer <= 0.0f && !f.biteActive && f.fright < 0.45f && f.id != hand.caughtFishId) {
          Vec3 m = mouthPos(f);
          float d = hypot2f(m[0] - fishing.lureX, m[1] - fishing.lureY);
          if (d < bestD) { bestD = d; nearF = &f; }
        }
      }
      if (nearF) {
        fishing.state = F_BITING;
        fishing.biteFishId = nearF->id;
      }
    }

    if (fishing.state == F_BITING && fishing.biteFishId != 0) {
      SimFish* caught = findFishById(fishing.biteFishId);
      if (caught) {
        fishing.state = F_LANDING;
        fishing.animTime = 0.0f;
        fishing.animDuration = 0.78f;
        fishing.startLureX = fishing.lureX;
        fishing.startLureY = fishing.lureY;
        fishing.breachedSurface = false;
        fishing.splashTimer = 0.0f;
        caught->biteActive = false;
        caught->attaching = false;
        caught->perch = 0.0f;
        pulse(fishing.lureX, fishing.lureY, 28.0f);
        for (int i = 0; i < fishCount; i++) {
          auto& peer = fish[i];
          if (peer.id != caught->id && peer.entryTimer <= 0.0f) {
            float dx = peer.x - fishing.lureX, dy = peer.y - fishing.lureY;
            float d = hypot2f(dx, dy);
            if (d < 64.0f) {
              peer.fright = fmaxf(peer.fright, 0.52f * (1.0f - d / 64.0f) + 0.22f);
              peer.fleeX = (d > 0.5f) ? (dx / d) : ((peer.facing >= 0.0f) ? 1.0f : -1.0f);
              peer.fleeY = (d > 0.5f) ? (dy / d) : 0.15f;
            }
          }
        }
        for (int bi = 0; bi < 3; bi++) {
          pushBubble(fishing.lureX + between(-4.0f, 4.0f), fishing.lureY + between(-3.0f, 3.0f),
                     4.0f, between(1.0f, 1.5f), between(1.3f, 1.9f), between(24.0f, 34.0f), between(-5.0f, 5.0f));
        }
        return true;
      }
    }

    fishing.state = F_RETRACTING;
    fishing.biteFishId = 0;
    fishing.animTime = 0.0f;
    fishing.animDuration = 0.34f;
    fishing.startLureX = fishing.lureX;
    fishing.startLureY = fishing.lureY;
    fishing.breachedSurface = (fishing.lureY <= 22.0f);
    return false;
  }

  const char* actPrimary() {
    hideHand();
    if (fishing.state == F_LANDING) return nullptr;
    if (toolMode != T_ROD || fishing.state == F_IDLE || fishing.state == F_RETRACTING) {
      toolMode = T_ROD;
      castLine(-1.0f, -1.0f);
      return "cast";
    }
    bool ok = reelLine();
    toolMode = T_FEED;
    return ok ? "catch" : "reel";
  }

  void actSecondary() {
    scare(160.0f, 120.0f);
    for (int i = 0; i < fishCount; i++) {
      if (fish[i].kind == BIO_PUFFER) fish[i].fright = fmaxf(fish[i].fright, 1.35f);
      if (fish[i].kind == BIO_SHRIMP) fish[i].tailEscape = fmaxf(fish[i].tailEscape, 0.42f);
    }
  }

  const char* actKnock() {
    if (fishing.state == F_WAITING || fishing.state == F_BITING) {
      bool ok = reelLine();
      toolMode = T_FEED;
      return ok ? "catch" : "reel";
    }
    toolMode = T_FEED;
    feed(-1.0f, 26.0f, 6);
    return "feed";
  }

  bool isBusy() const {
    return toolMode == T_ROD || fishing.state != F_IDLE;
  }

  float minSameSpeciesGoalDist(const SimFish& f, float gx, float gy, float gz) const {
    float best = 1e9f;
    for (int i = 0; i < fishCount; i++) {
      const auto& pr = fish[i];
      if (pr.id != f.id && pr.kind == f.kind) {
        float dG = hypot3f(gx - pr.goalX, gy - pr.goalY, (gz - pr.goalZ) * 0.75f);
        float dP = hypot3f(gx - pr.x,     gy - pr.y,     (gz - pr.z) * 0.75f) * 0.85f;
        float d = fminf(dG, dP);
        if (d < best) best = d;
      }
    }
    return best;
  }

  void chooseGoal(SimFish& f) {
    const auto& ftype = BIO_SPECIES[f.kind];
    float depth = ftype.swim.active ? ftype.swim.depth : ((f.kind == BIO_JELLY) ? 43.0f : ((f.kind == BIO_CRAB) ? 14.0f : 0.0f));
    float z = (depth > 0.0f) ? between(-depth, depth) : 0.0f;
    float indivPhase = f.phase + (float)((f.id * 19u) % 11u) * 0.57f;
    f.goalPerch = false;
    f.goalDepthCruise = false;
    f.goalPlantIdx = -1;

    if (tankMode == 4) {
      float offG = (f.kind == BIO_WHALE) ? 240.0f : (isShark(f.kind) ? 180.0f : ((f.kind == BIO_TUNA) ? 130.0f : 160.0f));
      float goR = (f.kind == BIO_WHALE) ? 1.0f : ((f.facing >= 0.0f) ? 1.0f : -1.0f);
      float tX = (goR > 0.0f) ? (W_F + offG) : -offG;
      float minY = (f.kind == BIO_WHALE) ? 58.0f : 36.0f;
      float maxY = (f.kind == BIO_WHALE) ? 176.0f : 194.0f;
      f.goalX = tX; f.goalY = between(minY, maxY); f.goalZ = between(-46.0f, 38.0f);
      float bestSep = -1.0f;
      for (int tr = 0; tr < 4; tr++) {
        float cy = between(minY, maxY);
        float cz = (f.kind == BIO_WHALE) ? between(-28.0f, 16.0f) : between(-48.0f, 38.0f);
        float sep = minSameSpeciesGoalDist(f, tX, cy, cz);
        if (sep > bestSep) { bestSep = sep; f.goalX = tX; f.goalY = cy; f.goalZ = cz; }
      }
      return;
    }

    if (tankMode == 3) {
      float sx = 160.0f + 124.0f * sinf(simTime * 0.28f + indivPhase * 0.22f);
      float sy = 88.0f  + 30.0f  * sinf(simTime * 0.34f + 0.6f + indivPhase * 0.31f);
      f.goalX = clampf(sx + between(-78.0f, 78.0f), 18.0f, W_F - 18.0f);
      f.goalY = clampf(sy + between(-46.0f, 46.0f), 26.0f, 150.0f);
      f.goalZ = between(-44.0f, 44.0f);
      return;
    }

    if (tankMode == 2) {
      f.goalX = between(28.0f, W_F - 28.0f); f.goalY = between(46.0f, 168.0f); f.goalZ = between(-40.0f, 40.0f);
      float bestSep = -1.0f;
      for (int tr = 0; tr < 4; tr++) {
        float gx = between(28.0f, W_F - 28.0f), gy = between(46.0f, 168.0f), gz = between(-40.0f, 40.0f);
        float sep = minSameSpeciesGoalDist(f, gx, gy, gz);
        if (sep > bestSep) { bestSep = sep; f.goalX = gx; f.goalY = gy; f.goalZ = gz; }
      }
      return;
    }

    if (tankMode == 1) {
      if (f.kind == BIO_SHRIMP) {
        f.goalX = between(16.0f, W_F - 16.0f); f.goalY = between(196.0f, BIO_FLOOR_Y - 5.0f); f.goalZ = between(8.0f, 30.0f);
        float bestSep = -1.0f;
        for (int tr = 0; tr < 4; tr++) {
          float gx = between(16.0f, W_F - 16.0f), gy = between(196.0f, BIO_FLOOR_Y - 5.0f), gz = between(8.0f, 30.0f);
          float sep = minSameSpeciesGoalDist(f, gx, gy, gz);
          if (sep > bestSep) { bestSep = sep; f.goalX = gx; f.goalY = gy; f.goalZ = gz; }
        }
        return;
      }
      if (rand01() < 0.40f) {
        f.goalX = between(20.0f, W_F - 20.0f); f.goalY = between(78.0f, 176.0f); f.goalZ = between(-32.0f, 36.0f);
        return;
      }
      float lx = 160.0f + 124.0f * sinf(simTime * 0.17f + indivPhase * 0.65f);
      float ly = 126.0f + 32.0f  * sinf(simTime * 0.26f + indivPhase * 0.92f);
      f.goalX = clampf(lx + between(-58.0f, 58.0f), 18.0f, W_F - 18.0f);
      f.goalY = clampf(ly + between(-34.0f, 34.0f), 78.0f, 176.0f);
      f.goalZ = between(-32.0f, 36.0f);
      return;
    }

    if (f.kind == BIO_SEAHORSE && plantCount > 0 && rand01() < 0.58f) {
      int bestIdx = -1;
      float bestDist = 1e9f;
      for (int i = 0; i < plantCount; i++) {
        bool occ = false;
        for (int p = 0; p < fishCount; p++) {
          if (fish[p].id != f.id && fish[p].kind == BIO_SEAHORSE && fish[p].goalPlantIdx == i) { occ = true; break; }
        }
        if (!occ) {
          float d = fabsf(plants[i].draw.x - f.x) + between(0.0f, 32.0f);
          if (d < bestDist) { bestDist = d; bestIdx = i; }
        }
      }
      if (bestIdx >= 0) {
        float sx, sy;
        plantPerch(plants[bestIdx], sx, sy);
        f.goalX = sx; f.goalY = sy - f.size * 16.0f; f.goalZ = 0.0f;
        f.goalPerch = true; f.goalPlantIdx = bestIdx;
        return;
      }
    }

    if (f.kind != BIO_TETRA && depth >= 40.0f && ftype.swim.active && fabsf(z) > depth * 0.68f && rand01() < 0.45f) {
      f.goalX = clampf(f.x + between(-48.0f, 48.0f), 20.0f, W_F - 20.0f);
      f.goalY = clampf(f.y + between(-28.0f, 28.0f), 26.0f, 178.0f);
      f.goalZ = (f.z > 0.0f) ? -fabsf(z) : fabsf(z);
      f.goalDepthCruise = true;
      return;
    }

    auto sampleSp = [&](float& gx, float& gy, float& gz) {
      gz = (depth > 0.0f) ? between(-depth, depth) : 0.0f;
      bool inH = (rand01() < 0.55f);
      int fk = f.kind;
      if (fk == BIO_CLOWN) {
        gx = inH ? between(165.0f, 304.0f) : between(36.0f, 304.0f);
        gy = inH ? between(112.0f, 202.0f) : between(78.0f, 202.0f);
      } else if (fk == BIO_SEAHORSE) {
        gx = inH ? between(16.0f, 160.0f) : between(16.0f, 298.0f);
        gy = inH ? between(82.0f, 198.0f) : between(68.0f, 198.0f);
      } else if (fk == BIO_JELLY) {
        gx = inH ? ((rand01() < 0.5f) ? between(18.0f, 132.0f) : between(188.0f, 302.0f)) : between(18.0f, 302.0f);
        gy = between(24.0f, 146.0f);
      } else if (fk == BIO_TETRA) {
        if (rand01() < 0.42f) {
          gx = between(18.0f, W_F - 18.0f); gy = between(26.0f, 146.0f);
        } else {
          float lx = 160.0f + 132.0f * sinf(simTime * 0.16f + indivPhase * 0.78f);
          float ly = 74.0f  + 34.0f  * sinf(simTime * 0.29f + indivPhase * 1.05f);
          gx = clampf(lx + between(-62.0f, 62.0f), 16.0f, W_F - 16.0f);
          gy = clampf(ly + between(-32.0f, 32.0f), 24.0f, 148.0f);
        }
      } else if (fk == BIO_TANG) {
        gx = inH ? between(16.0f, 224.0f) : between(16.0f, 304.0f);
        gy = inH ? between(44.0f, 182.0f) : between(34.0f, 188.0f);
      } else if (fk == BIO_PUFFER) {
        gx = inH ? between(108.0f, 304.0f) : between(16.0f, 304.0f);
        gy = inH ? between(52.0f, 184.0f) : between(38.0f, 188.0f);
      } else if (fk == BIO_BETTA) {
        gx = inH ? between(18.0f, 212.0f) : between(18.0f, 302.0f);
        gy = inH ? between(24.0f, 132.0f) : between(24.0f, 156.0f);
      } else if (fk == BIO_SHRIMP) {
        bool lv = (rand01() < 0.34f);
        gx = between(14.0f, W_F - 14.0f);
        gy = lv ? between(172.0f, 198.0f) : (BIO_FLOOR_Y - 8.0f);
        if (!lv) gz = 0.0f;
      } else if (fk == BIO_CRAB) {
        gx = between(12.0f, W_F - 12.0f); gy = BIO_FLOOR_Y;
      } else {
        gx = between(15.0f, W_F - 15.0f);
        gy = clampf(speciesHomeY(fk) + between(-speciesRangeY(fk), speciesRangeY(fk)), 22.0f, BIO_FLOOR_Y - 14.0f);
      }
    };

    sampleSp(f.goalX, f.goalY, f.goalZ);
    float bestSep = minSameSpeciesGoalDist(f, f.goalX, f.goalY, f.goalZ);
    for (int tr = 0; tr < 4; tr++) {
      float cx, cy, cz;
      sampleSp(cx, cy, cz);
      float sep = minSameSpeciesGoalDist(f, cx, cy, cz);
      if (sep > bestSep) { bestSep = sep; f.goalX = cx; f.goalY = cy; f.goalZ = cz; }
    }
  }

  SimFood* findFood(const SimFish& f, float ox, float oy, float oz, float customRadius = -1.0f) {
    if (foodCount <= 0 || f.biteActive || f.kind == BIO_JELLY || f.hunger < 0.27f) return nullptr;
    SimFood* closest = nullptr;
    float searchRange = (f.kind == BIO_CRAB) ? W_F : ((f.kind == BIO_CLOWN) ? 65.0f : 135.0f);
    float nearest = (customRadius > 0.0f) ? customRadius : 1e9f;
    for (int i = 0; i < foodCount; i++) {
      auto& g = food[i];
      if ((f.kind == BIO_CRAB && g.y < BIO_FLOOR_Y - 7.0f) ||
          (f.kind == BIO_SHRIMP && g.y < 174.0f) ||
          (f.hasManta && g.y > 200.0f)) continue;
      float gap = hypot3f(ox - g.x, oy - g.y, oz);
      float reach = (customRadius > 0.0f) ? customRadius : (searchRange + ((g.y >= NEAR_FLOOR_Y) ? 45.0f : 0.0f));
      if (gap < nearest && gap < reach) { closest = &g; nearest = gap; }
    }
    return closest;
  }

  void runFlockBatch() {
    FlockNode nodes[MAX_FISH];
    for (int i = 0; i < fishCount; i++) {
      const auto& f = fish[i];
      nodes[i].id = f.id;
      nodes[i].kind = f.kind;
      nodes[i].validPeer = (f.entryTimer <= 0.0f && f.entryDelay <= 0.0f);
      nodes[i].x = f.x; nodes[i].y = f.y; nodes[i].z = f.hasManta ? f.mZ : f.z;
      nodes[i].vx = f.vx; nodes[i].vy = f.vy; nodes[i].vz = f.vz;
      nodes[i].size = f.size;
    }
    computeFlockBatch(nodes, fishCount, tankMode, fishing.biteFishId);
    for (int i = 0; i < fishCount; i++) {
      fish[i].flx = nodes[i].flx;
      fish[i].fly = nodes[i].fly;
      fish[i].flz = nodes[i].flz;
    }
  }

  void steerFish(SimFish& f, float dt) {
    const auto& ftype = BIO_SPECIES[f.kind];
    f.hunger = fminf(1.0f, f.hunger + dt * 0.045f);
    f.fright = fmaxf(0.0f, f.fright - dt);
    if (f.entryDelay > 0.0f || f.entryTimer > 0.0f) return;
    if ((fishing.state == F_BITING || fishing.state == F_LANDING) && f.id == fishing.biteFishId) return;
    if (f.kind == BIO_RAY) return;

    if ((tankMode == 0 || tankMode == 4) && !isPelagicCruiser(f.kind) && f.kind != BIO_JELLY && f.kind != BIO_CRAB) {
      float avoidR = (tankMode == 4) ? 54.0f : 40.0f;
      for (int i = 0; i < fishCount; i++) {
        const auto& pred = fish[i];
        if (pred.id != f.id && pred.entryTimer <= 0.0f && pred.id != fishing.biteFishId &&
            (pred.kind == BIO_RAY || isOceanGiant(pred.kind))) {
          float dx = f.x - pred.x;
          if (dx > -avoidR && dx < avoidR) {
            float pz = pred.hasManta ? pred.mZ : pred.z;
            float dy = f.y - pred.y, dz = f.z - pz;
            if (dx * dx + dy * dy + dz * dz < avoidR * avoidR) {
              float gap = fmaxf(1.0f, hypot2f(dx, dy));
              f.fright = fmaxf(f.fright, (tankMode == 4) ? 0.45f : 0.72f);
              f.fleeX = (fabsf(dx) < 0.01f) ? ((f.facing >= 0.0f) ? 1.0f : -1.0f) : (dx / gap);
              f.fleeY = dy / gap;
              break;
            }
          }
        }
      }
    }

    if (f.goalPlantIdx >= 0 && f.goalPlantIdx < plantCount) {
      float sx, sy;
      plantPerch(plants[f.goalPlantIdx], sx, sy);
      f.goalX = sx;
      f.goalY = sy - f.size * 16.0f;
    }

    float atGoalDist = hypot3f(f.x - f.goalX, f.y - f.goalY, f.goalZ - f.z);
    if (simTime > f.nextGoal || (atGoalDist < 10.0f && !f.goalPerch)) {
      chooseGoal(f);
      float dur = (f.kind == BIO_TETRA) ? between(1.8f, 3.6f) : between(3.5f, 7.8f);
      f.nextGoal = simTime + dur + (f.goalDepthCruise ? 2.5f : 0.0f);
    }

    SimFood* meal = (f.fright < 0.35f) ? findFood(f, f.x, f.y, f.z) : nullptr;
    bool hasLure = (!meal && fishing.state == F_WAITING &&
                    fishing.waitTime >= 0.35f && fishing.lureY > 85.0f &&
                    f.fright < 0.4f && f.id != hand.caughtFishId &&
                    hypot2f(f.x - fishing.lureX, f.y - fishing.lureY) < 146.0f);

    SimFood* bottomMeal = (ftype.swim.active && meal && meal->y >= NEAR_FLOOR_Y) ? meal : nullptr;
    if (bottomMeal && bottomMeal->id != f.bottomMealId) {
      if (bottomMeal->x < 27.0f) f.feedSide = -1.0f;
      else if (bottomMeal->x > W_F - 27.0f) f.feedSide = 1.0f;
      else {
        float diff = bottomMeal->x - f.x;
        f.feedSide = (fabsf(diff) > 0.01f) ? ((diff > 0.0f) ? 1.0f : -1.0f) : ((f.facing >= 0.0f) ? 1.0f : -1.0f);
      }
    }
    f.bottomMealId = bottomMeal ? bottomMeal->id : 0u;
    f.bottomFeeding = (bottomMeal != nullptr) || (f.biteActive && f.biteY >= NEAR_FLOOR_Y);

    float tx = meal ? meal->x : (hasLure ? fishing.lureX : f.goalX);
    float ty = meal ? meal->y : (hasLure ? fishing.lureY : f.goalY);
    float tz = (meal || hasLure) ? 0.0f : f.goalZ;

    float snout = bottomMeal ? (ftype.snoutX * f.size * 0.9f) : 0.0f;
    float lureSide = (fabsf(fishing.lureX - f.x) > 3.0f) ? ((fishing.lureX >= f.x) ? 1.0f : -1.0f)
                                                        : ((f.facing >= 0.0f) ? 1.0f : -1.0f);
    float aimX = bottomMeal ? clampf(tx - snout * f.feedSide, 9.0f, W_F - 9.0f)
                            : (hasLure ? clampf(tx - ftype.snoutX * f.size * 0.76f * lureSide, 12.0f, W_F - 12.0f) : tx);
    float dx = aimX - f.x;
    float lead = meal ? (fminf(0.65f, hypot2f(f.x - meal->x, f.y - meal->y) / 38.0f) * meal->sink) : 0.0f;
    float targetY = meal ? (fminf(BIO_FLOOR_Y, meal->y + lead) - ftype.snoutY * f.size)
                         : (hasLure ? (ty - ftype.snoutY * f.size) : ty);
    float dy = (((f.kind == BIO_SHRIMP && !hasLure) ? fminf(BIO_FLOOR_Y - 8.0f, targetY) : targetY) - f.y);
    float dz = ((f.kind == BIO_CRAB && meal) ? -6.0f : tz) - f.z;

    if (bottomMeal && hypot2f(dx, dz) < 9.0f) {
      f.hasFeedingYaw = true;
      f.feedingYaw = (f.feedSide > 0.0f) ? 0.0f : PI_F;
    } else {
      f.hasFeedingYaw = false;
    }

    float gap = hypot3f(dx, dy, dz);
    float pace = ftype.speed * (meal ? 1.5f : (hasLure ? 1.34f : 1.0f)) / fmaxf((meal || hasLure) ? 12.0f : 22.0f, gap);
    float idFreq = 0.39f + (float)((f.id * 37u) % 29u) * 0.018f;
    const AccelTables& tb = ensureTables();
    float flow = fastSinf(tb, simTime * idFreq + f.y * 0.026f + f.phase);
    float bobWave = (f.kind == BIO_CRAB || f.kind == BIO_SHRIMP || hasLure || meal)
      ? 0.0f : (fastCosf(tb, simTime * (idFreq * 1.27f) + f.phase * 1.7f) * 2.4f);
    float vx = dx * pace + flow * (hasLure ? 0.6f : 2.1f);
    float vy = dy * pace * (hasLure ? 0.96f : 0.78f) + bobWave;
    float vz = dz * pace * (hasLure ? 1.05f : 0.86f);

    if (tankMode == 4 && isPelagicCruiser(f.kind)) {
      float dir = (f.kind == BIO_WHALE) ? 1.0f : ((f.goalX >= 0.0f) ? 1.0f : -1.0f);
      float mul = (f.kind == BIO_WHALE) ? 1.0f : (0.82f + (float)((f.id * 37u) % 39u) * 0.01f);
      float cSpd = ftype.speed * mul;
      float tZ = clampf(f.goalZ, -48.0f, 38.0f);
      f.ax = dir * cSpd;
      f.ay = clampf((f.goalY - f.y) * 0.48f + fastCosf(tb, simTime * 0.46f + f.phase) * 2.2f, -cSpd * 0.42f, cSpd * 0.42f);
      f.az = clampf((tZ - f.z) * 0.30f, -cSpd * 0.16f, cSpd * 0.16f);
      f.attaching = false;
      f.perch = 0.0f;
      return;
    }

    if (!meal && !hasLure) {
      vx += f.flx; vy += f.fly; vz += f.flz;
    }
    if (f.fright > 0.0f) {
      float r = fminf(1.0f, f.fright * 1.5f);
      vx = mixf(vx, f.fleeX * ftype.speed * 1.6f, r);
      vy = mixf(vy, f.fleeY * ftype.speed * 1.15f, r);
      vz = mixf(vz, -ftype.speed * 0.45f, r);
    }

    bool parked = (!meal && !hasLure && f.fright == 0.0f && f.goalPerch && gap < 10.0f);
    f.attaching = parked;
    f.perch = easef(f.perch, parked ? 1.0f : 0.0f, 3.4f, dt);
    float freeAmt = 1.0f - f.perch;
    f.ax = clampf(vx, -ftype.speed * 1.7f, ftype.speed * 1.7f) * freeAmt;
    f.ay = clampf(vy, -ftype.speed, ftype.speed) * freeAmt;
    f.az = clampf(vz, -ftype.speed, ftype.speed) * freeAmt;
  }

  bool stepEntryFish(SimFish& f, float dt) {
    if (f.entryDelay > 0.0f) {
      f.entryDelay = fmaxf(0.0f, f.entryDelay - dt);
      if (f.hasManta) f.mPhase = wrapTau(f.mPhase + dt * 4.0f);
      else f.beat = wrapTau(f.beat + dt * 5.0f);
      return true;
    }
    if (f.entryTimer <= 0.0f) return false;

    f.entryTimer = fmaxf(0.0f, f.entryTimer - dt);
    float p = 1.0f - (f.entryTimer / fmaxf(0.1f, f.entryDuration));
    float inv = 1.0f - p;
    float easeOut = 1.0f - inv * inv * inv;

    float prevX = f.x, prevY = f.y;
    f.x = mixf(f.entryStartX, f.entryTargetX, easeOut);
    f.vx = (f.x - prevX) / fmaxf(1e-4f, dt);
    f.facing = f.entryDir;

    if (!f.entryRippled && f.x > 6.0f && f.x < W_F - 6.0f) {
      f.entryRippled = true;
      float edgeX = (f.entryDir > 0.0f) ? 8.0f : (W_F - 8.0f);
      pulse(edgeX, f.y, 18.0f);
      for (int bi = 0; bi < 2; bi++) {
        pushBubble(edgeX - f.entryDir * (3.0f + (float)bi * 4.0f), f.y + between(-3.0f, 3.0f),
                   5.0f, between(1.1f, 1.7f), between(1.1f, 1.6f), between(18.0f, 25.0f), f.entryDir * 4.0f);
      }
    }

    const auto& ftype = BIO_SPECIES[f.kind];
    float baseYaw = (f.entryDir > 0.0f) ? 0.0f : PI_F;
    if (f.hasManta) {
      f.y = clampf(f.entryBaseY - sinf(p * PI_F) * 9.5f, 44.0f, 185.0f);
      f.vy = (f.y - prevY) / fmaxf(1e-4f, dt);
      f.mYaw = (f.entryDir > 0.0f) ? 0.08f : (PI_F - 0.08f);
      f.mPitch = clampf(atan2f(f.vy, fmaxf(18.0f, fabsf(f.vx))), -0.24f, 0.24f);
      f.mRoll = 0.09f * f.entryDir * (1.0f - 0.5f * p);
      f.mEffort = 1.02f - 0.20f * easeOut;
      f.mPhase = wrapTau(f.mPhase + dt * 4.3f);
      f.mSpeed = fmaxf(20.0f, fabsf(f.vx));
      f.mZ = 5.0f * (1.0f - p);
      f.z = f.mZ;
    } else if (ftype.swim.active) {
      float boost = 1.48f - 0.48f * easeOut;
      f.effort = 0.96f - 0.28f * easeOut;
      f.beat = wrapTau(f.beat + dt * TAU * ftype.swim.cadence * f.rhythm * boost);
      float waveY = -sinf(p * PI_F * 1.35f) * ((f.kind == BIO_SHRIMP) ? 5.5f : 7.5f) * (1.0f - 0.35f * p);
      float maxLim = (f.kind == BIO_SHRIMP) ? (BIO_FLOOR_Y - 8.0f) : (BIO_FLOOR_Y - 14.0f);
      f.y = clampf(f.entryBaseY + waveY, 24.0f, maxLim);
      f.vy = (f.y - prevY) / fmaxf(1e-4f, dt);
      f.z = mixf(5.0f, 0.0f, clampf((p - 0.65f) / 0.35f, 0.0f, 1.0f));
      f.vz = 0.0f;
      f.yaw = angleDelta(baseYaw + sinf(f.beat) * 0.07f * (1.0f - 0.5f * p), 0.0f);
      f.bend = sinf(f.beat) * 0.30f * boost;
      f.roll = f.bend * -0.18f;
      f.speed = fmaxf(ftype.speed * 0.72f, fabsf(f.vx));
      float tilt = (f.kind == BIO_SEAHORSE) ? 0.22f : ((f.kind == BIO_SHRIMP) ? 0.56f : 0.85f);
      f.pitch = clampf(atan2f(f.vy, fmaxf(14.0f, f.speed)) * tilt, -0.32f, 0.32f);
      if (f.hasStride) f.stride += fabsf(f.x - prevX) / fmaxf(0.1f, f.size);
    } else if (f.kind == BIO_JELLY) {
      f.beat = wrapTau(f.beat + dt * TAU * 0.92f * f.rhythm);
      float pb = pulsef(f.beat - 1.9f);
      f.bell = easef(f.bell, pb * pb * pb, 9.5f, dt);
      f.y = clampf(f.entryBaseY - sinf(p * PI_F * 1.4f) * 8.0f, 26.0f, 148.0f);
      f.vy = (f.y - prevY) / fmaxf(1e-4f, dt);
      f.pitch = easef(f.pitch, f.entryDir * 0.28f * (1.0f - 0.55f * p), 4.0f, dt);
      f.trailX = easef(f.trailX, -f.entryDir * 8.5f * (1.0f - 0.55f * easeOut), 4.0f, dt);
      f.trailStretch = easef(f.trailStretch, 2.2f * (1.0f - 0.5f * easeOut), 4.0f, dt);
      f.z = mixf(5.0f, 0.0f, p);
      f.yaw = angleDelta(f.yaw + dt * 0.65f, 0.0f);
    } else {
      f.y = BIO_FLOOR_Y; f.vy = 0.0f; f.z = mixf(4.0f, 0.0f, p);
      f.stride += (f.x - prevX) / fmaxf(0.1f, f.size) * 1.2f;
      f.yaw = -f.entryDir * 0.22f * (1.0f - 0.5f * p);
      f.roll = sinf(f.stride * 0.52f) * 0.11f;
    }

    if (f.entryTimer <= 0.0f) {
      chooseGoal(f);
      f.goalX = clampf(f.x + f.entryDir * between(54.0f, 112.0f), 28.0f, W_F - 28.0f);
      f.nextGoal = simTime + between(2.6f, 5.0f);
    }
    return true;
  }

  void mantaSwim(SimFish& f, const SimFood* meal, float dt) {
    bool openOcean = (tankMode == 4);
    const auto& type = BIO_SPECIES[f.kind];
    bool startled = (f.fright >= 0.35f);
    float minBX = openOcean ? -112.0f : 38.0f;
    float maxBX = openOcean ? (W_F + 112.0f) : (W_F - 38.0f);

    if (openOcean) {
      if (f.x > W_F + 104.0f || f.x < -104.0f) {
        bool goR = (cosf(f.mYaw) >= 0.0f) ? (rand01() < 0.72f) : (rand01() < 0.28f);
        f.x = goR ? -98.0f : (W_F + 98.0f);
        f.mGoalX = goR ? (W_F + 160.0f) : -160.0f;
        f.mYaw = goR ? 0.0f : PI_F;
        f.y = 36.0f + rand01() * 158.0f;
        f.mGoalY = 36.0f + rand01() * 158.0f;
        f.mZ = -46.0f + rand01() * 82.0f;
        f.mGoalZ = clampf(f.mZ + (rand01() - 0.5f) * 34.0f, -48.0f, 42.0f);
      } else {
        f.mGoalX = (cosf(f.mYaw) >= 0.0f) ? (W_F + 160.0f) : -160.0f;
      }
      meal = nullptr;
      startled = false;
    } else if (!meal && !startled && hypot2f(f.mGoalX - f.x, f.mGoalZ - f.mZ) < 26.0f) {
      float idShift = (float)((f.id * 17u) % 5u) * 11.0f - 22.0f;
      f.mGoalX = (f.mGoalX < W_F * 0.5f) ? (W_F - 36.0f - rand01() * 42.0f) : (36.0f + rand01() * 42.0f);
      f.mGoalY = clampf(48.0f + rand01() * 118.0f + idShift * 0.6f, 44.0f, 184.0f);
      f.mGoalZ = clampf(((f.mGoalZ >= 0.0f) ? (-50.0f + rand01() * 24.0f) : (20.0f + rand01() * 32.0f)) + idShift * 0.4f, -56.0f, 55.0f);
      f.mTurnSide *= -1.0f;
    }

    float aimX = f.mGoalX, aimY = f.mGoalY, aimZ = f.mGoalZ;
    if (!meal && !startled) {
      for (int i = 0; i < fishCount; i++) {
        const auto& pr = fish[i];
        if (pr.id != f.id && pr.kind == BIO_RAY) {
          float d = hypot3f(f.x - pr.x, f.y - pr.y, f.mZ - pr.mZ);
          if (d < 68.0f && d > 0.1f) {
            float push = (68.0f - d) * 0.85f;
            aimY = clampf(aimY + ((f.id > pr.id) ? push : -push), 44.0f, 186.0f);
            aimZ = clampf(aimZ + ((f.id > pr.id) ? -push : push) * 0.7f, -56.0f, 55.0f);
          }
        }
      }
    }
    if (meal) {
      aimX = clampf(meal->x, 37.0f, W_F - 37.0f);
      aimY = clampf(meal->y, 45.0f, 190.0f);
      aimZ = 0.0f;
    }
    if (startled) {
      aimX = clampf(f.x + f.fleeX * 72.0f, minBX, maxBX);
      aimY = clampf(f.y + f.fleeY * 65.0f, 54.0f, 180.0f);
      aimZ = -44.0f;
    }

    float dx = aimX - f.x, dz = aimZ - f.mZ;
    float gap = hypot2f(dx, dz);
    float yawErr = angleDelta(atan2f(dz, dx), f.mYaw);
    if (fabsf(yawErr) > 3.0f && !meal && !startled) yawErr = fabsf(yawErr) * f.mTurnSide;
    f.mYawRate = easef(f.mYawRate, clampf(yawErr * 1.9f, -1.58f, 1.58f), 5.1f, dt);
    f.mYaw = angleDelta(f.mYaw + f.mYawRate * dt, 0.0f);
    f.mRoll = easef(f.mRoll, f.mYawRate * -0.34f, 3.1f, dt);
    f.mTurnBias = easef(f.mTurnBias, f.mYawRate * 0.53f, 3.2f, dt);

    float turn = fabsf(f.mYawRate);
    f.mCadence = wrapTau(f.mCadence + dt * f.rhythm);
    float cCad = fmaxf(0.0f, cosf(f.mCadence));
    float glide = cCad * cCad * fmaxf(0.0f, 1.0f - turn);
    float eff = startled ? 1.2f : (meal ? 0.93f : (mixf(0.91f, 0.25f, glide) + turn * 0.16f));
    f.mEffort = easef(f.mEffort, eff, 2.4f, dt);
    f.mPhase = wrapTau(f.mPhase + dt * (2.1f + f.mEffort * 2.15f + turn * 0.22f));
    float thrust = fmaxf(0.0f, sinf(f.mPhase - 0.38f));
    float cruise = type.speed - glide * 8.0f + thrust * f.mEffort * 11.0f;
    float app = meal ? clampf((gap - 14.0f * f.size) * 2.1f, 0.0f, 31.0f) : cruise;
    f.mSpeed = easef(f.mSpeed, startled ? 43.0f : fmaxf(meal ? 0.0f : 3.0f, app - turn * 6.8f), 2.1f, dt);

    float vGoal = atan2f(aimY - f.y, fmaxf(meal ? 20.0f : 38.0f, gap));
    f.mPitch = easef(f.mPitch, clampf(vGoal * 0.92f, -0.40f, 0.40f) + cosf(f.mPhase) * 0.045f, 2.6f, dt);
    float horiz = f.mSpeed * cosf(f.mPitch);
    f.vx = cosf(f.mYaw) * horiz;
    f.vy = sinf(f.mPitch) * fmaxf(meal ? 34.0f : 15.0f, f.mSpeed) + cosf(f.mPhase) * 0.72f;
    f.x = openOcean ? (f.x + f.vx * dt) : clampf(f.x + f.vx * dt, minBX, maxBX);
    f.y = clampf(f.y + f.vy * dt, openOcean ? 34.0f : 44.0f, openOcean ? 196.0f : 191.0f);
    if (fabsf(f.vx) > 1.0f) f.facing = (f.vx >= 0.0f) ? 1.0f : -1.0f;
    f.mZ = clampf(f.mZ + sinf(f.mYaw) * horiz * dt, -58.0f, 57.0f);
    f.z = f.mZ;
  }

  void moveSwimmer(SimFish& f, float dt) {
    const auto& ftype = BIO_SPECIES[f.kind];
    const auto& sw = ftype.swim;
    float kick = f.tailEscape;
    float desired = hypot2f(f.ax, f.az);
    float energy = clampf(desired / ftype.speed, 0.10f, 1.25f);
    float dp = pulsef(simTime * 2.5f / f.rhythm + f.phase);
    float dart = dp * dp * dp;
    float active = (f.kind == BIO_TETRA || f.kind == BIO_BETTA) ? (0.66f + 0.34f * dart) : 1.0f;
    bool inf = (f.kind == BIO_PUFFER && f.fright > 0.86f);
    f.inflate = easef(f.inflate, inf ? 1.0f : 0.0f, inf ? 6.0f : 1.8f, dt);
    f.effort = easef(f.effort, energy * active, 4.0f, dt);
    f.beat = wrapTau(f.beat + dt * TAU * sw.cadence * f.rhythm * (0.72f + f.effort * 0.45f));

    float heading = f.hasFeedingYaw ? f.feedingYaw : atan2f(f.az, f.ax);
    if (tankMode == 4 && isPelagicCruiser(f.kind)) {
      float bYaw = (f.kind == BIO_WHALE || f.ax >= 0.0f) ? 0.0f : PI_F;
      float mDrift = (f.kind == BIO_WHALE) ? 0.08f : 0.18f;
      heading = angleDelta(bYaw + clampf(angleDelta(heading, bYaw), -mDrift, mDrift), 0.0f);
    }
    float err = ((desired > 1.0f || f.hasFeedingYaw) && kick == 0.0f) ? angleDelta(heading, f.yaw) : 0.0f;
    float yawScale = (tankMode == 4 && isPelagicCruiser(f.kind)) ? 2.2f : 4.0f;
    f.yawRate = easef(f.yawRate, clampf(err * yawScale, -sw.turn, sw.turn), 8.0f, dt);
    f.yaw = angleDelta(f.yaw + f.yawRate * dt, 0.0f);
    if (tankMode == 4 && isPelagicCruiser(f.kind)) {
      float bYaw = (f.kind == BIO_WHALE || f.ax >= 0.0f) ? 0.0f : PI_F;
      float mDrift = (f.kind == BIO_WHALE) ? 0.08f : 0.18f;
      f.yaw = angleDelta(bYaw + clampf(angleDelta(f.yaw, bYaw), -mDrift, mDrift), 0.0f);
    }
    f.bend = easef(f.bend, f.yawRate / sw.turn, 5.0f, dt);
    f.roll = easef(f.roll, f.bend * -0.23f, 4.0f, dt);

    float pB = pulsef(f.beat - 0.5f);
    float thrust = 1.0f - sw.thrust * 0.65f + sw.thrust * pB * pB;
    float align = 0.11f + 0.89f * fmaxf(0.0f, cosf(err));
    f.speed = easef(f.speed, desired * align * active * thrust * (1.0f - f.inflate * 0.76f), 4.5f, dt);
    float fwd = f.speed;
    if (kick > 0.0f) {
      float ku = kick * (1.0f / 0.42f);
      fwd = -64.0f * ku * sqrtf(ku);
    }
    f.vx = cosf(f.yaw) * fwd;
    f.vz = sinf(f.yaw) * fwd;
    f.facing = cosf(f.yaw);
    f.vy = easef(f.vy, (kick > 0.0f) ? (-30.0f * kick / 0.42f) : (f.ay * (1.0f - f.inflate * 0.72f)), 4.5f, dt);
    f.z = clampf(f.z + f.vz * dt, -sw.depth - 6.0f, sw.depth + 6.0f);

    float swimLim = (f.kind == BIO_SHRIMP) ? (BIO_FLOOR_Y - 8.0f) : (BIO_FLOOR_Y - 16.0f);
    float diveLim = (f.kind == BIO_SEAHORSE) ? (BIO_FLOOR_Y - 1.0f) : ((f.kind == BIO_SHRIMP) ? swimLim : (BIO_FLOOR_Y - 3.0f));
    float lowLim = f.bottomFeeding ? diveLim : swimLim;
    float upLim = (f.kind == BIO_SHRIMP) ? ((fishing.state != F_IDLE) ? 136.0f : ((tankMode == 1) ? 156.0f : 173.0f)) : 22.0f;
    f.y = clampf(f.y + f.vy * dt, upLim, fmaxf(fminf(f.y, diveLim), lowLim));
    float pt = atan2f(f.vy, fmaxf(12.0f, f.speed));
    float maxP = (f.kind == BIO_WHALE) ? 0.18f : 0.44f;
    float tilt = (f.kind == BIO_SEAHORSE) ? 0.22f : ((f.kind == BIO_SHRIMP) ? 0.56f : 1.0f);
    f.pitch = easef(f.pitch, clampf(pt, -maxP, maxP) * tilt, 3.6f, dt);
    if (f.kind == BIO_SHRIMP) f.tailEscape = fmaxf(0.0f, kick - dt);
  }

  void moveFish(SimFish& f, float dt) {
    bool lureReady = (fishing.state == F_WAITING && fishing.waitTime >= 0.35f &&
                      fishing.lureY > 85.0f && f.fright < 0.4f && f.id != hand.caughtFishId);
    if (f.hasManta) {
      if (fishing.state == F_BITING && f.id == fishing.biteFishId) {
        f.mPhase = wrapTau(f.mPhase + dt * 4.5f);
        return;
      }
      SimFood* meal = (f.fright < 0.35f) ? findFood(f, f.x, f.y, f.mZ) : nullptr;
      SimFood lureFake{};
      if (!meal && lureReady && hypot2f(f.x - fishing.lureX, f.y - fishing.lureY) < 150.0f) {
        lureFake = { 0u, fishing.lureX, fishing.lureY, 0.0f, 0.0f, 0.0f, 0.0f };
        meal = &lureFake;
      }
      mantaSwim(f, meal, dt);
      return;
    }

    if (BIO_SPECIES[f.kind].swim.active) {
      moveSwimmer(f, dt);
    } else if (f.kind == BIO_JELLY) {
      f.beat = wrapTau(f.beat + dt * TAU * 0.67f * f.rhythm);
      float pb = pulsef(f.beat - 1.9f);
      f.bell = easef(f.bell, pb * pb * pb, 9.0f, dt);
      float pp = pulsef(f.beat - 1.08f);
      float push = pp * pp * pp * pp;
      float bob = sinf(simTime * 0.68f + f.phase) * 5.2f;
      if (lureReady && hypot2f(f.x - fishing.lureX, f.y - fishing.lureY) < 132.0f) {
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
      f.y = clampf(f.y + f.vy * dt, 22.0f, (fishing.state != F_IDLE) ? 178.0f : 148.0f);
    } else {
      f.vx = easef(f.vx, f.ax, 5.0f, dt);
      if (!(fishing.state == F_BITING && f.id == fishing.biteFishId)) {
        f.y = (lureReady && fabsf(f.x - fishing.lureX) < 120.0f) ? easef(f.y, fishing.lureY + 3.0f, 3.0f, dt)
                                                                  : easef(f.y, BIO_FLOOR_Y, 6.0f, dt);
      }
      f.vz = easef(f.vz, f.az * 0.72f, 3.0f, dt);
      f.z = clampf(f.z + f.vz * dt, -17.0f, 17.0f);
      f.yaw = easef(f.yaw, clampf(-f.vx * 0.061f + sinf(simTime * 0.85f + f.phase) * 0.31f, -1.32f, 1.32f), 3.1f, dt);
      f.roll = sinf(f.stride * 0.46f) * fminf(0.12f, fabsf(f.vx) * 0.009f);
    }

    float oldX = f.x;
    bool wrapped = false;
    if (tankMode == 4) {
      float exitT = (f.kind == BIO_WHALE) ? 182.0f : (isShark(f.kind) ? 136.0f : ((f.kind == BIO_TUNA) ? 84.0f : 104.0f));
      float wrapX = exitT - 4.0f;
      f.x += f.vx * dt;
      bool exR = (f.x > W_F + exitT), exL = (f.x < -exitT);
      if (exR || exL) {
        wrapped = true;
        float offG = (f.kind == BIO_WHALE) ? 240.0f : (isShark(f.kind) ? 180.0f : ((f.kind == BIO_TUNA) ? 130.0f : 160.0f));
        if (f.kind == BIO_WHALE) {
          f.x = -wrapX; oldX = f.x; f.y = between(58.0f, 176.0f); f.z = between(-28.0f, 16.0f);
          f.yaw = 0.0f; f.facing = 1.0f; f.vx = BIO_SPECIES[f.kind].speed;
          f.goalX = W_F + offG; f.goalY = between(58.0f, 176.0f); f.goalZ = f.z;
        } else {
          bool goR = exR ? (rand01() < 0.72f) : (rand01() < 0.28f);
          f.x = goR ? -wrapX : (W_F + wrapX); oldX = f.x;
          f.y = between(36.0f, 194.0f); f.z = between(-46.0f, 38.0f);
          f.yaw = goR ? 0.0f : PI_F; f.facing = goR ? 1.0f : -1.0f;
          f.vx = f.facing * BIO_SPECIES[f.kind].speed;
          f.goalX = goR ? (W_F + offG) : -offG; f.goalY = between(36.0f, 194.0f); f.goalZ = f.z;
        }
        f.goalPerch = false; f.goalDepthCruise = false; f.goalPlantIdx = -1;
        f.nextGoal = simTime + 30.0f;
      }
    } else {
      float margin = (f.kind == BIO_CRAB || f.kind == BIO_SHRIMP || f.bottomFeeding) ? 9.0f : 14.0f;
      float holdX = clampf(f.x, 9.0f, W_F - 9.0f);
      f.x = clampf(f.x + f.vx * dt, fminf(holdX, margin), fmaxf(holdX, W_F - margin));
    }
    if (f.attaching) {
      f.x = easef(f.x, f.goalX, 5.0f * f.perch, dt);
      f.y = easef(f.y, f.goalY, 5.0f * f.perch, dt);
      f.z = easef(f.z, 0.0f, 5.0f * f.perch, dt);
    }
    if (!wrapped) f.vx = (f.x - oldX) / fmaxf(1e-4f, dt);
    if (f.hasStride) {
      float st = (f.x - oldX) / fmaxf(0.1f, f.size);
      f.stride += (f.kind == BIO_SHRIMP) ? (st * ((f.facing >= 0.0f) ? 1.0f : -1.0f)) : st;
    }
  }

  void updateBubbles(float dt) {
    int w = 0;
    for (int i = 0; i < bubbleCount; i++) {
      bubbles[i].age += dt;
      if (bubbles[i].age < bubbles[i].life) bubbles[w++] = bubbles[i];
    }
    bubbleCount = w;
    if (simTime < nextBubble) return;

    Vec3 mouths[MAX_FISH];
    int mn = 0;
    for (int i = 0; i < fishCount; i++) {
      const auto& f = fish[i];
      if ((f.hasManta || (BIO_SPECIES[f.kind].swim.active && f.kind != BIO_SHRIMP)) &&
          !f.biteActive && f.fright < 0.35f && f.inflate < 0.2f) {
        Vec3 m = mouthPos(f);
        ProjPt sp = projectSpace(160.0f, m[0], m[1], m[2]);
        if (sp.x > 8.0f && sp.x < W_F - 8.0f && sp.y > 24.0f && sp.y < H_F - 8.0f) {
          mouths[mn++] = m;
        }
      }
    }
    if (mn == 0) { nextBubble = simTime + 1.5f; return; }
    nextBubble = simTime + between(7.0f, 12.0f);
    const Vec3& m = mouths[(int)(rand01() * mn) % mn];
    int cnt = (rand01() < 0.6f) ? 1 : 2;
    for (int i = 0; i < cnt; i++) {
      pushBubble(m[0], m[1], m[2], between(1.7f, 2.4f),
                 between(1.55f, 2.1f) - (float)i * 0.45f,
                 between(22.0f, 26.0f) - (float)i * 8.0f,
                 between(-3.0f, 3.0f) + (float)i * 3.0f);
    }
  }

  void updatePlantedFloraAndPearls(float dt) {
    const AccelTables& tb = ensureTables();
    for (int i = 0; i < stemCount; i++) {
      auto& st = scapeStems[i];
      float midY = st.baseY - st.height * 0.55f;
      float flow = 3.8f * fastSinf(tb, simTime * 1.1f + st.x * 0.025f) + 1.8f * fastSinf(tb, simTime * 1.75f + st.phase);
      for (int k = 0; k < fishCount; k++) {
        const auto& f = fish[k];
        float dx = f.x - st.x;
        if (dx > -36.0f && dx < 36.0f) {
          float dy = midY - f.y;
          if (dy > -36.0f && dy < 36.0f) {
            float dz = f.z - st.z;
            float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < 1296.0f) flow += (1.0f - sqrtf(d2) * (1.0f / 36.0f)) * f.vx * 0.42f;
          }
        }
      }
      float target = clampf(flow, -14.0f, 14.0f) * st.flex;
      st.velocity += ((target - st.bend) * 22.0f - st.velocity * 5.4f) * dt;
      st.bend += st.velocity * dt;
    }
    for (int i = 0; i < carpetCount; i++) {
      auto& cp = scapeCarpet[i];
      cp.bend = 1.9f * fastSinf(tb, simTime * 1.6f + cp.phase + cp.x * 0.03f);
    }
    int pw = 0;
    for (int i = 0; i < pearlCount; i++) {
      pearls[i].age += dt;
      float flAge = fmaxf(0.0f, pearls[i].age - pearls[i].hold);
      if (pearls[i].age < pearls[i].hold + pearls[i].life && (pearls[i].y - flAge * pearls[i].rise > 14.0f)) {
        pearls[pw++] = pearls[i];
      }
    }
    pearlCount = pw;

    if (simTime >= nextPearl) {
      nextPearl = simTime + between(0.26f, 0.58f);
      float pick = rand01();
      if (pick < 0.42f && mossCount > 0) {
        const auto& pad = scapeMossPads[(int)(rand01() * mossCount) % mossCount];
        spawnPearl(pad.x + between(-pad.rx * 0.65f, pad.rx * 0.65f),
                   pad.y - between(1.0f, pad.ry * 0.9f), pad.z + between(-3.0f, 3.0f), false);
      } else if (pick < 0.82f && stemCount > 0) {
        const auto& st = scapeStems[(int)(rand01() * stemCount) % stemCount];
        float t = between(0.5f, 0.94f);
        spawnPearl(st.x + st.bend * t * t, st.baseY - st.height * t, st.z, false);
      } else if (carpetCount > 0) {
        const auto& cp = scapeCarpet[(int)(rand01() * carpetCount) % carpetCount];
        spawnPearl(cp.x + between(-3.0f, 3.0f), cp.baseY - cp.height * 0.85f, cp.z, false);
      }
    }
  }

  void stepSub(float dt, const char*& cue) {
    simTime += dt;
    if (tankMode == 0) {
      growPlants(dt);
      for (int i = 0; i < plantCount; i++) plantStep(plants[i], dt);
    } else if (tankMode == 1) {
      updatePlantedFloraAndPearls(dt);
    }

    hand.rippleCooldown = fmaxf(0.0f, hand.rippleCooldown - dt);
    int fw = 0;
    for (int i = 0; i < foodCount; i++) {
      auto& g = food[i];
      g.age += dt;
      if (g.y >= BIO_FLOOR_Y) {
        g.y = BIO_FLOOR_Y;
        g.landedAge += dt;
      } else {
        g.y = fminf(BIO_FLOOR_Y, g.y + g.sink * dt);
        g.x = clampf(g.x + sinf(simTime * 2.0f + g.phase) * 2.4f * dt, 2.0f, W_F - 2.0f);
      }
      if (g.landedAge < 10.0f && g.age < 90.0f) food[fw++] = g;
    }
    foodCount = fw;

    runFlockBatch();
    for (int i = 0; i < fishCount; i++) steerFish(fish[i], dt);

    for (int i = 0; i < fishCount; i++) {
      auto& f = fish[i];
      if (stepEntryFish(f, dt)) continue;
      if ((fishing.state == F_BITING || fishing.state == F_LANDING) && f.id == fishing.biteFishId) continue;
      if (hand.active && f.id == hand.caughtFishId) {
        f.x = hand.x; f.y = hand.y;
        f.z = easef(f.z, 0.0f, 8.0f, dt);
        if (f.hasManta) f.mZ = f.z;
        f.vx = f.vy = 0.0f;
        if (BIO_SPECIES[f.kind].swim.active) {
          f.beat = wrapTau(f.beat + dt * TAU * BIO_SPECIES[f.kind].swim.cadence * 1.8f);
          f.bend = sinf(simTime * 16.0f) * 0.4f;
        }
        continue;
      }

      moveFish(f, dt);
      if (f.biteActive) {
        float prevAge = f.biteAge;
        f.biteAge += dt;
        if (prevAge < BIO_SWALLOW_TIME && f.biteAge >= BIO_SWALLOW_TIME) {
          f.hunger = fmaxf(0.0f, f.hunger - 0.31f);
          eaten++;
          if (!cue) cue = "feed";
        }
        if (f.biteAge >= BITE_DUR) f.biteActive = false;
      } else if (foodCount > 0 && f.kind != BIO_JELLY && f.fright < 0.35f) {
        Vec3 m = mouthPos(f);
        SimFood* meal = findFood(f, m[0], m[1], m[2], 7.0f + 4.0f * f.size);
        if (meal) {
          f.biteActive = true; f.biteX = meal->x; f.biteY = meal->y; f.biteAge = 0.0f;
          uint32_t mid = meal->id;
          for (int k = 0; k < foodCount; k++) {
            if (food[k].id == mid) {
              for (int j = k; j + 1 < foodCount; j++) food[j] = food[j + 1];
              foodCount--;
              break;
            }
          }
        }
      }
    }

    if (fishing.state == F_WAITING) {
      fishing.waitTime += dt;
      float driftX = sinf(simTime * 1.4f + fishing.driftPhase) * fishing.driftAmp;
      fishing.lureX = easef(fishing.lureX, clampf(fishing.lureTargetX + driftX, 24.0f, W_F - 24.0f), 4.0f, dt);
      fishing.x = fishing.lureX;
      float prevY = fishing.lureY;
      fishing.lureY = easef(fishing.lureY, fishing.targetY, 4.8f, dt);
      if (!fishing.breachedSurface && prevY < 22.0f && fishing.lureY >= 22.0f) {
        fishing.breachedSurface = true;
        pulse(fishing.lureX, 22.0f, 24.0f);
        pushBubble(fishing.lureX, 24.0f, 2.0f, 0.9f, 1.3f, 18.0f, between(-3.0f, 3.0f));
      }
      bool readyN = (fishing.waitTime >= fishing.minBiteWait && fabsf(fishing.lureY - fishing.targetY) < 24.0f);
      bool readyE = (fishing.waitTime >= 0.65f && (fabsf(fishing.lureY - fishing.targetY) < 28.0f || fishing.lureY > 64.0f));
      if (readyN || readyE) {
        float hitR = readyN ? 22.0f : 15.0f;
        for (int i = 0; i < fishCount; i++) {
          auto& f = fish[i];
          if (f.entryTimer <= 0.0f && f.entryDelay <= 0.0f && !f.biteActive && f.fright < 0.4f && f.id != hand.caughtFishId) {
            Vec3 m = mouthPos(f);
            if (hypot2f(m[0] - fishing.lureX, m[1] - fishing.lureY) < hitR) {
              fishing.state = F_BITING;
              fishing.biteFishId = f.id;
              fishing.biteTimer = 3.8f;
              fishing.splashTimer = 0.0f;
              pulse(fishing.lureX, fishing.lureY, 32.0f);
              pulse(mixf(fishing.rodX, fishing.lureX, 0.25f), 22.0f, 20.0f);
              cue = "catch";
              break;
            }
          }
        }
      }
    } else if (fishing.state == F_BITING) {
      SimFish* bf = findFishById(fishing.biteFishId);
      if (!bf) {
        fishing.state = F_IDLE; fishing.biteFishId = 0; toolMode = T_FEED;
      } else {
        float tugX = sinf(simTime * 15.0f) * 3.8f;
        float bob = sinf(simTime * 20.0f) * 4.2f;
        fishing.lureX = easef(fishing.lureX, fishing.lureTargetX + tugX, 5.5f, dt);
        fishing.x = fishing.lureX;
        const auto& sp = BIO_SPECIES[bf->kind];
        if (bf->hasManta) {
          bf->mPhase = wrapTau(bf->mPhase + dt * 7.2f);
          bf->mEffort = 1.05f;
          bf->mPitch = easef(bf->mPitch, -0.22f + sinf(simTime * 12.0f) * 0.12f, 6.0f, dt);
          bf->mZ = easef(bf->mZ, 2.0f, 8.0f, dt);
          bf->z = bf->mZ;
        } else if (sp.swim.active) {
          bf->beat = wrapTau(bf->beat + dt * TAU * sp.swim.cadence * 2.1f);
          bf->bend = sinf(simTime * 22.0f) * 0.52f;
          bf->pitch = easef(bf->pitch, -0.32f + sinf(simTime * 14.0f) * 0.14f, 7.0f, dt);
          bf->roll = cosf(simTime * 17.0f) * 0.18f;
          bf->z = easef(bf->z, 2.0f, 8.0f, dt);
        } else if (bf->kind == BIO_JELLY) {
          bf->beat = wrapTau(bf->beat + dt * 9.0f);
          bf->bell = 0.45f + 0.4f * sinf(bf->beat);
          bf->z = easef(bf->z, 2.0f, 8.0f, dt);
        } else {
          bf->stride += dt * 15.0f;
          bf->roll = sinf(simTime * 18.0f) * 0.18f;
          bf->z = easef(bf->z, 2.0f, 8.0f, dt);
        }
        Vec3 m = mouthPos(*bf);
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
          bf->fright = 1.0f;
          bf->fleeX = (rand01() < 0.5f) ? -1.0f : 1.0f;
          bf->fleeY = -0.35f;
          fishing.state = F_RETRACTING;
          fishing.biteFishId = 0; fishing.biteTimer = 0.0f;
          fishing.animTime = 0.0f; fishing.animDuration = 0.34f;
          fishing.startLureX = fishing.lureX; fishing.startLureY = fishing.lureY;
          fishing.breachedSurface = false;
          toolMode = T_FEED;
          pulse(fishing.lureX, fishing.lureY, 24.0f);
          cue = "reel";
        }
      }
    } else if (fishing.state == F_LANDING) {
      SimFish* bf = findFishById(fishing.biteFishId);
      if (!bf) {
        fishing.state = F_IDLE; fishing.biteFishId = 0;
      } else {
        fishing.animTime += dt;
        float u = clampf(fishing.animTime / fmaxf(0.15f, fishing.animDuration), 0.0f, 1.0f);
        float sY = u * u * (2.15f - 1.15f * u);
        float sX = u * u * (3.0f - 2.0f * u);
        float wrig = sinf(u * 22.0f) * (1.0f - u * 0.65f) * 4.2f;
        fishing.lureX = clampf(mixf(fishing.startLureX, fishing.rodX, sX) + wrig, 18.0f, W_F - 18.0f);
        fishing.lureY = mixf(fishing.startLureY, -32.0f, sY);
        fishing.x = fishing.lureX;

        const auto& sp = BIO_SPECIES[bf->kind];
        float sideYaw = (bf->facing >= 0.0f) ? 0.0f : PI_F;
        if (bf->hasManta) {
          bf->mYaw = ((bf->facing >= 0.0f) ? 0.08f : (PI_F - 0.08f)) + sinf(simTime * 16.0f) * 0.14f;
          bf->mPitch = easef(bf->mPitch, -0.78f, 10.0f, dt);
          bf->mRoll = sinf(simTime * 17.0f) * 0.22f;
          bf->mPhase = wrapTau(bf->mPhase + dt * 10.8f);
          bf->mEffort = 1.15f;
          bf->mZ = easef(bf->mZ, 4.0f, 12.0f, dt);
          bf->z = bf->mZ;
        } else if (sp.swim.active) {
          bf->yaw = angleDelta(sideYaw + sinf(simTime * 24.0f) * 0.20f, 0.0f);
          bf->pitch = easef(bf->pitch, -1.04f, 11.5f, dt);
          bf->roll = cosf(simTime * 21.0f) * 0.22f;
          bf->bend = sinf(simTime * 28.0f) * 0.72f;
          bf->beat = wrapTau(bf->beat + dt * TAU * 5.4f);
          if (bf->kind == BIO_PUFFER) bf->inflate = easef(bf->inflate, 0.85f, 7.5f, dt);
          if (bf->hasStride) bf->stride += dt * 18.0f;
          bf->z = easef(bf->z, 4.0f, 12.0f, dt);
        } else if (bf->kind == BIO_JELLY) {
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
        Vec3 m = mouthPos(*bf);
        bf->x += (fishing.lureX - m[0]);
        bf->y += (fishing.lureY - m[1]);

        if (fishing.lureY > 24.0f) {
          fishing.splashTimer += dt;
          if (fishing.splashTimer >= 0.09f) {
            fishing.splashTimer = 0.0f;
            pushBubble(fishing.lureX + between(-3.5f, 3.5f), fishing.lureY + 4.0f,
                       4.0f, between(0.9f, 1.4f), between(1.2f, 1.8f), between(24.0f, 34.0f), between(-4.0f, 4.0f));
          }
        }
        if (!fishing.breachedSurface && fishing.lureY <= 22.0f) {
          fishing.breachedSurface = true;
          pulse(fishing.lureX, 22.0f, 46.0f);
          pulse(fishing.lureX + 2.5f, 22.0f, 24.0f);
          for (int bi = 0; bi < 4; bi++) {
            pushBubble(fishing.lureX + between(-8.0f, 8.0f), 23.0f + between(0.0f, 5.0f),
                       4.0f, between(0.7f, 1.2f), between(1.1f, 1.7f), between(16.0f, 26.0f), between(-9.0f, 9.0f));
          }
        }
        if (u >= 1.0f) {
          uint32_t cid = bf->id;
          float cRodX = fishing.rodX;
          for (int i = 0; i < fishCount; i++) {
            if (fish[i].id == cid) {
              for (int k = i; k + 1 < fishCount; k++) fish[k] = fish[k + 1];
              fishCount--;
              break;
            }
          }
          fishing.caughtCount++;
          fishing.state = F_IDLE;
          fishing.biteFishId = 0;
          spawnIncomingFish(cRodX, false);
        }
      }
    } else if (fishing.state == F_RETRACTING) {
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
        fishing.state = F_IDLE;
        fishing.biteFishId = 0;
      }
    }

    int rw = 0;
    for (int i = 0; i < rippleCount; i++) {
      ripples[i].age += dt;
      if (ripples[i].age < 0.88f) ripples[rw++] = ripples[i];
    }
    rippleCount = rw;
    updateBubbles(dt);
  }

  const char* stepWorld(float dtIn, float rollDeg, float pitchDeg, float energy) {
    float dt = clampf(dtIn, 0.001f, 0.10f);
    const char* cue = pendingCue;
    pendingCue = nullptr;

    if (toolMode == T_FEED) {
      cursorX = W_F * 0.5f; cursorY = 26.0f;
    } else if (toolMode == T_ROD && fishing.state != F_IDLE) {
      float subRoll = clampf(rollDeg, -14.0f, 14.0f);
      cursorX = easef(cursorX, clampf(fishing.baseRodX + subRoll * 4.5f, 28.0f, W_F - 28.0f), 9.0f, dt);
      steerLine(cursorX);
    } else {
      float subRoll = clampf(rollDeg, -14.0f, 14.0f);
      cursorX = easef(cursorX, clampf(160.0f + subRoll * 6.5f, 24.0f, 296.0f), 9.0f, dt);
      cursorY = easef(cursorY, clampf(120.0f + pitchDeg * 2.6f, 30.0f, 208.0f), 9.0f, dt);
    }
    castForce = fmaxf(castForce * expf(-dt * 2.5f), energy);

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
    } else if (stepAccum > FIXED_DT * 2.0f) {
      stepAccum = 0.0f;
    }
    return cue;
  }

  void renderWorld(Canvas2D& ctx, float camCx, bool mirror) {
    const AccelTables& tb = ensureTables();

    // 1. Fast zero-trig seabed / aquasoil shadows
    const Color shCol1{1, 6, 4, 255};
    const Color shCol0{1, 5, 8, 255};
    for (int i = 0; i < fishCount; i++) {
      const auto& f = fish[i];
      float fz = f.hasManta ? f.mZ : f.z;
      if (tankMode == 1) {
        float sy = aquasoilY(f.x, fz);
        float gap = sy - f.y;
        if (gap <= 75.0f) {
          float op = 0.58f * clampf(1.0f - gap / 82.0f, 0.0f, 1.0f);
          if (op >= 0.04f) {
            ProjPt g = projectSpace(camCx, f.x, sy + 1.0f, fz);
            float span = f.size * g.scale * 8.5f;
            ctx.fillOvalFast(g.x, g.y, span, span * 0.24f, shCol1, ctx.globalAlpha * op);
          }
        }
      } else {
        float gap = BIO_BED_Y - f.y;
        if (gap <= 78.0f) {
          float op = 0.62f * clampf(1.0f - gap / 85.0f, 0.0f, 1.0f);
          if (op >= 0.04f) {
            ProjPt g = projectSpace(camCx, f.x, BIO_BED_Y, fz);
            float bSpan = (f.kind == BIO_WHALE) ? 26.0f : (isShark(f.kind) ? 18.0f : (f.hasManta ? 15.0f : 9.0f));
            float span = f.size * depthScale(fz) * bSpan;
            ctx.fillOvalFast(g.x, g.y, span, span * 0.24f, shCol0, ctx.globalAlpha * op);
          }
        }
      }
    }

    // 2. Direct RGB565 drifting motes
    const char* moteCss = (tankMode == 4) ? "#7ce4ff"
                        : (tankMode == 3) ? "#9ee6ff"
                        : (tankMode == 2) ? "#e8b862"
                        : (tankMode == 1) ? "#7ef58c" : "#84c5cc";
    uint16_t mc16 = (moteCss[1] == '7') ? Color::pack565(123, 224, 184) : Color::pack565(132, 197, 204);
    for (int i = 0; i < moteCount; i++) {
      const auto& mt = motes[i];
      float mx = mt.x + fastSinf(tb, simTime * 0.55f + mt.phase) * 7.0f;
      float my = fmodf(fmodf(mt.y - mt.speed * simTime, H_F) + H_F, H_F);
      float scD = depthScale(mt.z);
      float alpha = (0.20f + fastSinf(tb, mt.phase + simTime * 0.8f) * 0.1f) * scD;
      if (alpha > 0.02f) {
        ProjPt pt = projectSpace(camCx, mx, my, mt.z);
        if (ctx.fb) {
          int ix = (int)roundf(pt.x);
          int iy = mirror ? (239 - (int)roundf(pt.y)) : (int)roundf(pt.y);
          if ((unsigned)ix < 320u && (unsigned)iy < 240u) {
            uint8_t a8 = (uint8_t)clampf(alpha * 255.0f, 0.0f, 255.0f);
            uint16_t* px = ctx.fb + iy * 320 + ix;
            *px = blend565LE(*px, mc16, a8);
          }
        } else {
          aquaPoint(ctx, pt.x, pt.y, 0.68f * scD, moteCss, clampf(alpha, 0.0f, 1.0f));
        }
      }
    }

    // 3. Zero-alloc stable depth-sorted painter queue
    struct QItem { float d; uint8_t kind; uint8_t idx; };
    QItem q[192];
    int qn = 0;
    auto qPush = [&](float d, uint8_t kind, uint8_t idx) {
      if (qn < 192) q[qn++] = { d, kind, idx };
    };

    if (tankMode == 4) {
      for (int i = 0; i < fishCount; i++) {
        const auto& f = fish[i];
        float cm = (f.kind == BIO_WHALE) ? 186.0f : (isShark(f.kind) ? 136.0f : ((f.kind == BIO_TUNA) ? 88.0f : 104.0f));
        if (f.x >= -cm && f.x <= W_F + cm) qPush(f.hasManta ? f.mZ : f.z, 1, (uint8_t)i);
      }
      for (int i = 0; i < bubbleCount; i++) qPush(bubbles[i].z, 2, (uint8_t)i);
    } else if (tankMode == 1) {
      for (int i = 0; i < stemCount; i++) qPush(scapeStems[i].z, 4, (uint8_t)i);
      for (int i = 0; i < carpetCount; i++) qPush(scapeCarpet[i].z, 5, (uint8_t)i);
      for (int i = 0; i < fishCount; i++) qPush(fish[i].z, 1, (uint8_t)i);
      for (int i = 0; i < bubbleCount; i++) qPush(bubbles[i].z, 2, (uint8_t)i);
      for (int i = 0; i < pearlCount; i++) qPush(pearls[i].z, 6, (uint8_t)i);
    } else if (tankMode == 2 || tankMode == 3) {
      for (int i = 0; i < fishCount; i++) qPush(fish[i].z, 1, (uint8_t)i);
      for (int i = 0; i < bubbleCount; i++) qPush(bubbles[i].z, 2, (uint8_t)i);
    } else {
      for (int i = 0; i < fishCount; i++) qPush(fish[i].hasManta ? fish[i].mZ : fish[i].z, 1, (uint8_t)i);
      for (int i = 0; i < bubbleCount; i++) qPush(bubbles[i].z, 2, (uint8_t)i);
      qPush(0.0f, 3, 0);
    }

    for (int i = 1; i < qn; i++) {
      QItem cur = q[i];
      int j = i - 1;
      while (j >= 0 && q[j].d > cur.d) { q[j + 1] = q[j]; j--; }
      q[j + 1] = cur;
    }

    BioPose pose;
    for (int i = 0; i < qn; i++) {
      uint8_t k = q[i].kind, idx = q[i].idx;
      if (k == 1) {
        fillPoseFromSim(fish[idx], pose, camCx);
        drawBioAnimal(ctx, pose, simTime);
      } else if (k == 2) {
        const auto& b = bubbles[idx];
        ProjPt pt = projectSpace(camCx, b.x + b.drift * b.age + 1.2f * fastSinf(tb, b.age * 4.0f), b.y - b.rise * b.age, b.z);
        float rad = (b.radius + b.age * 0.26f) * depthScale(b.z);
        float op = 0.86f * fminf(1.0f, (b.life - b.age) / 0.55f);
        fastAquaStroke(ctx, "#4dbcff", 0.72f, [&](Canvas2D& p) { p.arc(pt.x, pt.y, fmaxf(0.2f, rad), 0.0f, TAU); }, op);
        aquaPoint(ctx, pt.x - rad * 0.43f, pt.y - rad * 0.49f, 0.4f, "#b5ecff", op);
      } else if (k == 3) {
        for (int pi = 0; pi < plantCount; pi++) drawBioSeaweed(ctx, camCx, plants[pi].draw);
        ProjPt rf = projectSpace(camCx, reefX, reefY, 0.0f);
        aquaStroke(ctx, "#fc80aa", 0.7f, [&](Canvas2D& p) {
          for (int ai = -3; ai <= 3; ai++) {
            float fi = (float)ai;
            float drift = fastSinf(tb, simTime * 1.6f + fi) * 3.0f;
            float reach = 17.0f - fabsf(fi) * 2.0f;
            p.moveTo(rf.x + fi * 1.4f, rf.y + 7.0f);
            p.bezierCurveTo(rf.x + fi * 2.0f, rf.y + 1.0f, rf.x + fi * 4.0f + drift, rf.y - reach * 0.65f, rf.x + fi * 4.0f + drift, rf.y - reach);
          }
        }, 0.56f);
        aquaStroke(ctx, "#36616c", 0.65f, [&](Canvas2D& p) {
          auto gp = [&](float gx, float gy) { return projectSpace(camCx, gx, gy, 0.0f); };
          ProjPt a0=gp(17,226), a1=gp(29,222), a2=gp(43,226); p.moveTo(a0.x,a0.y); p.quadraticCurveTo(a1.x,a1.y,a2.x,a2.y);
          ProjPt b0=gp(52,225), b1=gp(59,220), b2=gp(70,224); p.moveTo(b0.x,b0.y); p.quadraticCurveTo(b1.x,b1.y,b2.x,b2.y);
          ProjPt c0=gp(239,222),c1=gp(250,217),c2=gp(266,222);p.moveTo(c0.x,c0.y); p.quadraticCurveTo(c1.x,c1.y,c2.x,c2.y);
          ProjPt d0=gp(270,227),d1=gp(290,222),d2=gp(307,229);p.moveTo(d0.x,d0.y); p.quadraticCurveTo(d1.x,d1.y,d2.x,d2.y);
        }, 0.57f);
      } else if (k == 4) {
        const auto& st = scapeStems[idx];
        drawBioScapeStem(ctx, camCx, simTime, st.x, st.z, st.baseY, st.height, st.curve, st.phase, st.flex, st.bend, st.nodes);
      } else if (k == 5) {
        const auto& cp = scapeCarpet[idx];
        drawBioCarpetTuft(ctx, camCx, simTime, cp.x, cp.z, cp.baseY, cp.height, cp.spread, cp.phase, cp.bend, cp.blades);
      } else if (k == 6) {
        const auto& pr = pearls[idx];
        float flAge = fmaxf(0.0f, pr.age - pr.hold);
        float px = pr.x + pr.drift * flAge + fastSinf(tb, flAge * 5.0f + pr.phase) * 1.1f;
        float py = pr.y - pr.rise * flAge;
        ProjPt pt = projectSpace(camCx, px, py, pr.z);
        float grow = (pr.hold > 0.0f) ? fminf(1.0f, pr.age / pr.hold) : 1.0f;
        float fade = fminf(1.0f, (pr.hold + pr.life - pr.age) / 0.45f);
        float r = (pr.radius * (0.45f + 0.55f * grow) + flAge * 0.14f) * pt.scale;
        float al = 0.92f * fmaxf(0.0f, fade);
        if (al > 0.01f) {
          aquaPoint(ctx, pt.x, pt.y, r * 1.85f, "#4efac0", al * 0.20f);
          fastAquaStroke(ctx, "#7effd4", 0.65f, [&](Canvas2D& p) { p.arc(pt.x, pt.y, fmaxf(0.2f, r), 0.0f, TAU); }, al);
          aquaPoint(ctx, pt.x - r * 0.35f, pt.y - r * 0.35f, fmaxf(0.32f, r * 0.34f), "#e2fff5", al);
        }
      }
    }

    // 4. Sinking food pellets
    for (int i = 0; i < foodCount; i++) {
      const auto& g = food[i];
      float fade = (g.landedAge > 8.0f) ? clampf((10.0f - g.landedAge) * 0.5f, 0.0f, 1.0f) : 1.0f;
      float al = (0.67f + 0.22f * fastSinf(tb, simTime * 7.0f + g.phase)) * fade;
      if (al > 0.01f) {
        aquaPoint(ctx, g.x, g.y, 2.2f, "#ff9264", 0.20f * al);
        aquaPoint(ctx, g.x, g.y, 1.1f, "#ffca77", al);
      }
    }

    // 5. Water disturbance ripples
    const char* ripCol = (tankMode == 1) ? "#7affc6" : "#94e6df";
    for (int i = 0; i < rippleCount; i++) {
      float prog = ripples[i].age / 0.88f;
      aquaStroke(ctx, ripCol, 0.58f, [&](Canvas2D& p) {
        p.ellipse(ripples[i].x, ripples[i].y, fmaxf(0.2f, 2.0f + prog * ripples[i].radius),
                  fmaxf(0.2f, 2.0f + prog * ripples[i].radius * 0.73f), 0.0f, 0.0f, TAU);
      }, (1.0f - prog) * 0.58f);
    }

    // 6. Holographic Fishing Rod, Bobber & Hook
    if (fishing.state != F_IDLE) {
      static const char* BAIT_COLS[3] = { "#ffca77", "#ff9e76", "#70f7df" };
      bool biting = (fishing.state == F_BITING);
      bool landing = (fishing.state == F_LANDING);
      bool retract = (fishing.state == F_RETRACTING);
      float bob = biting ? (fastSinf(tb, simTime * 20.0f) * 4.2f) : ((landing || retract) ? 0.0f : (fastSinf(tb, simTime * 3.0f) * 1.2f));
      float rodX = fishing.rodX;
      float rodTipY = landing ? 0.0f : 2.0f;
      float lureX = fishing.lureX;
      float lureY = fishing.lureY + bob;
      float bobX = (landing || retract) ? mixf(rodX, lureX, 0.35f) : (rodX + (lureX - rodX) * 0.25f);
      float bobY = (landing || retract) ? fminf(22.0f, lureY - 10.0f) : (22.0f + (biting ? (5.5f + bob * 0.7f) : (bob * 0.4f)));
      const char* lineCol = landing ? "#8ffcff" : "#b9ece8";
      const char* lureCol = (biting || landing) ? "#ff819f" : BAIT_COLS[fishing.baitColIdx % 3];

      if (lureY > -18.0f) {
        aquaStroke(ctx, lineCol, landing ? 1.05f : 0.85f, [&](Canvas2D& p) {
          p.moveTo(rodX, rodTipY);
          if (landing || retract || bobY < 4.0f) {
            p.lineTo(lureX, fmaxf(-16.0f, lureY));
          } else {
            p.lineTo(bobX, bobY);
            p.quadraticCurveTo((bobX + lureX) * 0.5f + (biting ? 0.0f : (fastSinf(tb, simTime * 2.1f) * 4.0f)),
                               (bobY + lureY) * 0.5f, lureX, lureY);
          }
        }, landing ? 0.92f : 0.78f);
      }
      aquaPoint(ctx, rodX, 3.0f, 1.5f, "#85e0c9", 0.85f);
      if (bobY > -4.0f) aquaPoint(ctx, bobX, bobY, 2.5f, "#ff819f", 0.92f);
      if (lureY > -12.0f) {
        aquaStroke(ctx, lureCol, 1.15f, [&](Canvas2D& p) { p.arc(lureX + 2.0f, lureY + 2.0f, 3.0f, PI_F * 0.2f, PI_F * 1.25f); }, 0.95f);
        aquaPoint(ctx, lureX, lureY, (biting || landing) ? 2.8f : 2.0f, lureCol, 0.95f);
      }
      if (biting) {
        float ring = 5.0f + fmodf(simTime * 18.0f, 11.0f);
        aquaStroke(ctx, "#ff819f", 0.85f, [&](Canvas2D& p) { p.arc(lureX, lureY, ring, 0.0f, TAU); }, 0.78f);
      } else if (landing && fishing.breachedSurface && lureY > -22.0f) {
        float sp = clampf((22.0f - lureY) / 40.0f, 0.0f, 1.0f);
        float spX = 6.0f + sp * 15.0f;
        float lfY = 4.0f + fastSinf(tb, sp * PI_F) * 11.0f;
        aquaStroke(ctx, "#9ef9ff", 0.9f, [&](Canvas2D& p) {
          p.moveTo(lureX - 3.0f, 22.0f); p.quadraticCurveTo(lureX - spX * 0.6f, 22.0f - lfY, lureX - spX, 23.0f);
          p.moveTo(lureX + 3.0f, 22.0f); p.quadraticCurveTo(lureX + spX * 0.6f, 22.0f - lfY, lureX + spX, 23.0f);
        }, (1.0f - sp) * 0.82f);
      }
    }

    // Interactive Tool 3: Holographic Hand
    if (hand.active) {
      const char* handColor = (hand.caughtFishId != 0) ? "#ffca77" : (hand.grabbing ? "#ff9e76" : "#6ef7ff");
      float spread = hand.grabbing ? 0.55f : 1.0f;
      aquaStroke(ctx, handColor, 1.2f, [&](Canvas2D& p) {
        p.ellipse(hand.x, hand.y + 3.0f, 6.5f * spread + 2.0f, 5.5f, 0.0f, 0.0f, TAU);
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
  }
};

} // namespace HoloBioAccel

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
