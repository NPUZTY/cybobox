#pragma once
/*
 * 赛博养花 · 生态温室版 (Cyber Flora Terrarium) — 1:1 C++ 全息 3D 移植
 * 忠实移植自 cyber-aquarium/src/flora.js & src/flora-render.js
 * 基于 firmware/common/{canvas2d.h, holo3d.h, host_runtime.h}
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <array>
#include <vector>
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

namespace CyberFlora {

using CyberCanvas::Canvas2D;
using CyberCanvas::Color;
using CyberCanvas::GradHandle;
using CyberCanvas::LCD_W;
using CyberCanvas::LCD_H;
using CyberCanvas::PI_F;
using CyberCanvas::TAU;

using Holo3D::Vec3;
using Holo3D::ProjPt;
using Holo3D::Camera;
using Holo3D::CameraSpec;
using Holo3D::DrawQueue;
using Holo3D::Material;
using Holo3D::Profile5;
using Holo3D::Basis;
using Holo3D::clampf;
using Holo3D::lerpf;
using Holo3D::vAdd;
using Holo3D::vSub;
using Holo3D::vScale;
using Holo3D::vCross;
using Holo3D::vLen;
using Holo3D::vNorm;
using Holo3D::makeBasis;

static constexpr float GOLDEN_ANGLE = 2.39996323f;
static constexpr float SWAP_DURATION = 1.05f;
static constexpr int RIB_COUNT = 14;
static constexpr int RING_SEGS = 24;

struct SpeciesSpec {
  const char* id;
  const char* name;
  const char* petal;
  const char* petalAlt;
  const char* lip;
  const char* core;
  const char* leaf;
  const char* leafDark;
  const char* stem;
  const char* glow;
  float surfaceY;
  float dropRadius;
  int planterIdx; // -1 = glass terrarium (orchid), 0 = lotus, 1 = sunflower, 2 = tulip
};

static constexpr SpeciesSpec SPECIES[4] = {
  {
    "orchid", "霓虹樱兰",
    "#ffad9a", "#ffe7cc", "#ff37ae", "#ffd966",
    "#4de8b8", "#125e50", "#3dd4a0", "#ff9684",
    -20.2f, 23.0f, -1
  },
  {
    "lotus", "量子莲玫",
    "#ff7ec4", "#ffd8f0", "#ff4da6", "#ffe478",
    "#3fe0c8", "#11525a", "#2dc8b4", "#ff8cd0",
    -30.0f, 36.0f, 0
  },
  {
    "sunflower", "赛博向日葵",
    "#ffd048", "#fff1a8", "#ff8a30", "#ff6e2b",
    "#66eb80", "#1a5d36", "#4bcf68", "#ffc842",
    -8.0f, 27.0f, 1
  },
  {
    "tulip", "水晶郁金香",
    "#9c86ff", "#c8f5ff", "#5ce8ff", "#ffe68c",
    "#46e6c4", "#125456", "#34ccad", "#84b8ff",
    13.0f, 13.0f, 2
  },
};

static constexpr const char* STAGES[4] = { "SEED", "SPROUT", "BUD", "BLOOM" };

struct PlanterRow { float y, r; };

struct PlanterSpec {
  PlanterRow profile[8];
  int profileCount;
  int sides;
  int subdivisions;
  float fluting;
  float inside;
  const char* edge;
  const char* accent;
  const char* face;
  float opacity;
  bool isWater;
};

static constexpr PlanterSpec PLANTERS[3] = {
  // 0: lotus (16-sided fluted cyan water bowl)
  {
    { {-28, 62}, {-31, 63}, {-35, 59}, {-44, 48}, {-51, 33}, {-54, 31}, {0, 0}, {0, 0} },
    6, 16, 2, 0.043f, 57.0f,
    "#5eeefa", "#b6fff9", "#156878", 0.68f, true
  },
  // 1: sunflower (6-sided amber planter)
  {
    { {-5, 39}, {-9, 42}, {-14, 41}, {-48, 29}, {-54, 26}, {0, 0}, {0, 0}, {0, 0} },
    5, 6, 1, 0.0f, 35.0f,
    "#e8a955", "#ffda95", "#5d3820", 0.89f, false
  },
  // 2: tulip (10-sided fluted crystal-violet tall vase)
  {
    { {17, 19}, {13, 21}, {8, 19}, {-8, 14}, {-21, 11}, {-34, 13}, {-49, 21}, {-54, 20} },
    8, 10, 2, 0.105f, 16.0f,
    "#8baaff", "#d4d8ff", "#4b4ab5", 0.32f, false
  },
};

static constexpr float POT_PROFILE[9][2] = {
  {  3.0f, 26.5f },
  {  0.0f, 24.0f },
  { -4.5f, 26.5f },
  {-11.5f, 36.2f },
  {-21.0f, 43.2f },
  {-31.5f, 44.0f },
  {-41.0f, 39.2f },
  {-49.0f, 29.8f },
  {-54.0f, 21.5f },
};

static constexpr float PEBBLES[9][5] = {
  {-16.0f, -20.5f,  11.0f, 7.2f, 4.4f},
  { 15.0f, -20.5f,  12.0f, 6.8f, 4.1f},
  { -2.0f, -19.5f,  15.0f, 7.6f, 4.6f},
  {-18.0f, -21.0f, -10.0f, 6.6f, 4.0f},
  { 17.0f, -21.0f,  -9.0f, 7.0f, 4.2f},
  {  2.0f, -20.0f, -16.0f, 6.4f, 3.9f},
  { -8.0f, -19.0f,   2.0f, 5.8f, 3.6f},
  {  9.0f, -19.2f,   3.0f, 6.2f, 3.8f},
  {  0.0f, -19.5f,  -5.0f, 5.4f, 3.4f},
};

struct RootCfg { float a, spread, depth, fork; };
static constexpr RootCfg ROOTS[7] = {
  { 0.25f, 24.0f, -46.0f, 0.55f },
  { 1.15f, 27.0f, -43.0f, 0.48f },
  { 2.08f, 22.0f, -47.0f, 0.62f },
  { 3.10f, 26.0f, -44.0f, 0.50f },
  { 4.15f, 25.0f, -46.0f, 0.58f },
  { 5.18f, 23.0f, -45.0f, 0.52f },
  { 5.85f, 18.0f, -48.0f, 0.44f },
};

// --- Fast Holographic 2D/3D Drawing Helpers built on Holo3D ---
// 单通道锐利霓虹描边：省去双通道厚光晕多边形挤出，旋转帧率提升 3-4x 且线条更通透
template <typename TraceFn>
static inline void glowStroke(Canvas2D& ctx, Color col, float weight, TraceFn&& traceFn, float alpha = 1.0f) {
  if (alpha <= 0.01f) return;
  float prevAlpha = ctx.globalAlpha;
  ctx.globalAlpha = prevAlpha * alpha;
  ctx.strokeStyle = col;
  ctx.lineWidth = weight * 1.12f;
  ctx.beginPath();
  traceFn(ctx);
  ctx.stroke();
  ctx.globalAlpha = prevAlpha;
}

template <typename TraceFn>
static inline void glowStroke(Canvas2D& ctx, const char* css, float weight, TraceFn&& traceFn, float alpha = 1.0f) {
  glowStroke(ctx, Color::fromCss(css), weight, std::forward<TraceFn>(traceFn), alpha);
}

// 极速光晕点：小半径直接像素核混合（零多边形光栅化开销）
static inline void glowDot(Canvas2D& ctx, float x, float y, float r, Color col, float alpha = 1.0f) {
  if (alpha <= 0.01f || r <= 0.05f) return;
  float sx, sy;
  ctx.ctm.apply(x, y, sx, sy);
  float rScaled = r * ctx.ctm.scaleFactor();
  if (rScaled <= 3.6f) {
    float outer = rScaled * 1.95f + 0.5f;
    int x0 = std::max(0, (int)floorf(sx - outer));
    int x1 = std::min(CyberCanvas::LCD_W - 1, (int)ceilf(sx + outer));
    int y0 = std::max(0, (int)floorf(sy - outer));
    int y1 = std::min(CyberCanvas::LCD_H - 1, (int)ceilf(sy + outer));
    float baseA = ctx.globalAlpha * alpha * (col.a * (1.0f / 255.0f));
    if (baseA <= 0.004f) return;
    float r2 = rScaled * rScaled;
    float o2 = outer * outer;
    float invO2 = 1.0f / fmaxf(0.25f, o2);
    for (int py = y0; py <= y1; py++) {
      float dy = (py + 0.5f) - sy;
      float dy2 = dy * dy;
      for (int px = x0; px <= x1; px++) {
        float dx = (px + 0.5f) - sx;
        float d2 = dx * dx + dy2;
        if (d2 >= o2) continue;
        float cov = (d2 <= r2) ? 1.0f : (0.34f * (1.0f - d2 * invO2));
        uint8_t a = (uint8_t)std::clamp((int)(baseA * cov * 255.0f + 0.5f), 0, 255);
        if (a > 1) ctx.blendPx(px, py, col.r, col.g, col.b, a);
      }
    }
    return;
  }
  Holo3D::disc(ctx, x, y, r * 1.75f, col, 0.22f * alpha);
  Holo3D::disc(ctx, x, y, r, col, alpha);
}

static inline void glowDot(Canvas2D& ctx, float x, float y, float r, const char* css, float alpha = 1.0f) {
  glowDot(ctx, x, y, r, Color::fromCss(css), alpha);
}

static inline void tracePolyline(Canvas2D& ctx, const std::vector<ProjPt>& pts, bool closed = false) {
  Holo3D::trace(ctx, pts, closed);
}

// Fast adaptive quadratic-midpoint spline (optimized for 320x240)
static inline void quadStepsTo(Canvas2D& ctx, float x0, float y0, float cx, float cy, float x1, float y1) {
  float d = fabsf(cx - x0) + fabsf(cy - y0) + fabsf(x1 - cx) + fabsf(y1 - cy);
  if (d < 14.0f) {
    ctx.lineTo(x1, y1);
    return;
  }
  float mx = 0.25f * x0 + 0.5f * cx + 0.25f * x1;
  float my = 0.25f * y0 + 0.5f * cy + 0.25f * y1;
  ctx.lineTo(mx, my);
  ctx.lineTo(x1, y1);
}

static inline void traceSmooth(Canvas2D& ctx, const std::vector<ProjPt>& pts, bool closed = false) {
  int n = (int)pts.size();
  if (n < 3) {
    Holo3D::trace(ctx, pts, closed);
    return;
  }
  if (closed) {
    float sx = (pts[n - 1].x + pts[0].x) * 0.5f;
    float sy = (pts[n - 1].y + pts[0].y) * 0.5f;
    ctx.moveTo(sx, sy);
    float px = sx, py = sy;
    for (int i = 0; i < n; i++) {
      const ProjPt& a = pts[i];
      const ProjPt& b = pts[(i + 1) % n];
      float mx = (a.x + b.x) * 0.5f;
      float my = (a.y + b.y) * 0.5f;
      quadStepsTo(ctx, px, py, a.x, a.y, mx, my);
      px = mx; py = my;
    }
    ctx.closePath();
  } else {
    ctx.moveTo(pts[0].x, pts[0].y);
    float px = pts[0].x, py = pts[0].y;
    for (int i = 1; i < n - 1; i++) {
      const ProjPt& a = pts[i];
      const ProjPt& b = pts[i + 1];
      float mx = (a.x + b.x) * 0.5f;
      float my = (a.y + b.y) * 0.5f;
      quadStepsTo(ctx, px, py, a.x, a.y, mx, my);
      px = mx; py = my;
    }
    ctx.lineTo(pts[n - 1].x, pts[n - 1].y);
  }
}

static inline void drawHoloPanel(Canvas2D& ctx, const std::vector<ProjPt>& pts,
                                 const CyberCanvas::PaintStyle& fillPaint, Color strokeCol,
                                 float weight, float alpha = 0.92f, bool smooth = true) {
  if (pts.size() < 3) return;
  auto tr = [&](Canvas2D& p) {
    if (smooth) traceSmooth(p, pts, true);
    else tracePolyline(p, pts, true);
  };
  ctx.beginPath();
  tr(ctx);
  ctx.fillStyle = fillPaint;
  ctx.fill();
  glowStroke(ctx, strokeCol, weight, tr, alpha);
}

// --- Holo3D Camera Rig matching flora-render.js 1:1 ---
struct FloraCam {
  Camera worldCam;
  Camera potCam;
  float rotY = 0.36f;
  float tiltX = 0.27f;
  float pop = 1.0f;
  float yOffset = 0.0f;
  float cosY = 1.0f, sinY = 0.0f, cosP = 1.0f, sinP = 0.0f;

  static FloraCam make(float rotY_, float tiltX_, float swapAnim, float yOff = 0.0f) {
    FloraCam c;
    c.rotY = rotY_;
    c.tiltX = tiltX_;
    c.yOffset = yOff;
    float sw2 = swapAnim * swapAnim;
    float u = 1.0f - swapAnim;
    c.pop = 1.0f - 0.23f * (sw2 * sw2) + 0.26f * sinf(PI_F * swapAnim) * (u * u);
    c.cosY = cosf(rotY_);
    c.sinY = sinf(rotY_);
    c.cosP = cosf(tiltX_);
    c.sinP = sinf(tiltX_);

    CameraSpec ws;
    ws.width = 320.0f; ws.cx = 160.0f; ws.cy = 148.0f;
    ws.yaw = 0.0f; ws.pitch = tiltX_; ws.roll = 0.0f;
    ws.focal = 285.0f; ws.distance = 285.0f;
    c.worldCam = Holo3D::createCamera(ws);

    CameraSpec ps = ws;
    ps.yaw = rotY_;
    c.potCam = Holo3D::createCamera(ps);
    return c;
  }

  inline FloraCam withYOffset(float dy) const {
    FloraCam copy = *this;
    copy.yOffset = dy;
    return copy;
  }

  inline ProjPt projectWorld(float x, float y, float z) const {
    return worldCam.project(x, y, z);
  }

  inline ProjPt projectVessel(float x, float y, float z) const {
    return worldCam.project(x * pop, -54.0f + (y + 54.0f) * pop, z * pop);
  }

  inline ProjPt projectPot(float x, float y, float z) const {
    float yy = y + yOffset;
    return potCam.project(x * pop, -54.0f + (yy + 54.0f) * pop, z * pop);
  }

  inline ProjPt projectPot(const Vec3& v) const {
    return projectPot(v[0], v[1], v[2]);
  }

  inline float potRX(float x, float z) const {
    return (x * cosY + z * sinY) * pop;
  }

  inline float potRZ(float x, float z) const {
    return (z * cosY - x * sinY) * pop;
  }

  inline Vec3 dirPotToCam(const Vec3& v) const {
    float rx = v[0] * cosY + v[2] * sinY;
    float rz = -v[0] * sinY + v[2] * cosY;
    float ry = v[1];
    return { rx, ry * cosP - rz * sinP, ry * sinP + rz * cosP };
  }
};

static inline float potRadiusAt(float y) {
  for (int i = 0; i < 8; i++) {
    float y0 = POT_PROFILE[i][0], r0 = POT_PROFILE[i][1];
    float y1 = POT_PROFILE[i + 1][0], r1 = POT_PROFILE[i + 1][1];
    if (y <= y0 && y >= y1) {
      float t = (y0 - y) / (y0 - y1);
      return lerpf(r0, r1, t);
    }
  }
  return (y > 3.0f) ? 26.5f : 21.5f;
}

static inline float flutedRadius(float y, float theta) {
  float r = potRadiusAt(y);
  float bellyWeight = clampf(sinf(clampf((3.0f - y) / 57.0f, 0.0f, 1.0f) * PI_F), 0.0f, 1.0f);
  return r * (1.0f + 0.026f * bellyWeight * cosf(RIB_COUNT * theta));
}

static inline Vec3 bezier3D(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3, float t) {
  float u = 1.0f - t;
  float a = u * u * u;
  float b = 3.0f * u * u * t;
  float c = 3.0f * u * t * t;
  float d = t * t * t;
  return {
    a * p0[0] + b * p1[0] + c * p2[0] + d * p3[0],
    a * p0[1] + b * p1[1] + c * p2[1] + d * p3[1],
    a * p0[2] + b * p1[2] + c * p2[2] + d * p3[2],
  };
}

static inline Vec3 bezierTangent3D(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& p3, float t) {
  float u = 1.0f - t;
  return vNorm({
    3.0f * u * u * (p1[0] - p0[0]) + 6.0f * u * t * (p2[0] - p1[0]) + 3.0f * t * t * (p3[0] - p2[0]),
    3.0f * u * u * (p1[1] - p0[1]) + 6.0f * u * t * (p2[1] - p1[1]) + 3.0f * t * t * (p3[1] - p2[1]),
    3.0f * u * u * (p1[2] - p0[2]) + 6.0f * u * t * (p2[2] - p1[2]) + 3.0f * t * t * (p3[2] - p2[2]),
  });
}

// --- Particle & Simulation Types ---
struct WaterDrop {
  float x, y, z;
  float vx, vy, vz;
  float r;
  float life;
  bool bounced;
};

struct SurfaceRipple {
  float x, z;
  float age, maxAge;
};

struct PollenMote {
  float x, y, z;
  float vy, phase, size;
};

struct BioSpore {
  float x, y, z;
  float vx, vy, vz;
  float phase, size, life, maxLife;
  Color color;
};

struct FallingPetal {
  float x, y, z;
  float vx, vy, vz;
  float rot, vrot;
  float tilt, vtilt;
  float life;
  const char* color;
};

struct Butterfly3D {
  float angle = 0.55f;
  float radius = 56.0f;
  float y = 74.0f;
  float x = 0.0f;
  float z = 0.0f;
  float vx = 0.0f, vy = 0.0f, vz = 0.0f;
  float yaw = 0.55f + PI_F * 0.5f;
  float pitch = 0.0f;
  float phase = 0.0f;
  float targetRadius = 54.0f;
  float targetY = 74.0f;
  float orbitSpeed = 0.62f;
};

enum class LeafStyle : uint8_t { PADDLE = 0, PAD = 1, SWORD = 2, SERRATED = 3 };
enum class PetalShape : uint8_t { ORCHID_WING = 0, ORCHID_SEPAL = 1, ORCHID_LIP = 2, LOTUS = 3, SUNFLOWER = 4, TULIP = 5 };
enum class VeinStyle : uint8_t { CENTER = 0, FAN = 1, CRYSTAL = 2 };

struct LeafOpts {
  Vec3 origin = {0, 0, 0};
  Vec3 dir = {0, 1, 0};
  Vec3 normal = {0, 1, 0};
  bool hasNormal = false;
  float length = 36.0f;
  float width = 16.0f;
  float arch = 0.42f;
  float droop = 0.25f;
  float twist = 0.22f;
  float phase = 0.0f;
  LeafStyle style = LeafStyle::PADDLE;
  SpeciesSpec sp;
};

struct PetalOpts {
  Vec3 origin = {0, 0, 0};
  Vec3 f = {0, 1, 0}, r = {1, 0, 0}, u = {0, 0, 1};
  float length = 20.0f;
  float maxWidth = 10.0f;
  float cupDepth = 0.25f;
  float arch = 0.22f;
  float recurve = 0.16f;
  PetalShape shape = PetalShape::LOTUS;
  const char* fillHex = "#ffad9a";
  const char* edgeColor = "#ffe7cc";
  const char* veinColor = "#ffffff";
  float fillAlpha = 0.34f;
  float weight = 0.95f;
  float zBias = 0.0f;
  VeinStyle veinStyle = VeinStyle::CENTER;
};

// --- 3D Botanical Geometry Builders ---
static inline void emitStem3D(DrawQueue& queue, const FloraCam& cam, const std::vector<Vec3>& pts3D,
                              float rStart, float rEnd, const char* colorCss, const char* hiCss = "#b4ffe6") {
  if (pts3D.size() < 2) return;
  Color col = Color::fromCss(colorCss);
  Color hiCol = Color::fromCss(hiCss);
  int n = (int)pts3D.size();
  for (int i = 0; i < n - 1; i++) {
    ProjPt a = cam.projectPot(pts3D[i]);
    ProjPt b = cam.projectPot(pts3D[i + 1]);
    float u = (float)i / (float)std::max(1, n - 1);
    float d = (a.d + b.d) * 0.5f;
    float w = lerpf(rStart, rEnd, u) * ((a.scale + b.scale) * 0.5f);
    float nearF = clampf((d + 55.0f) / 110.0f, 0.0f, 1.0f);
    queue.push(d, [a, b, w, nearF, col, hiCol](Canvas2D& ctx) {
      glowStroke(ctx, col, w, [&](Canvas2D& p) {
        p.moveTo(a.x, a.y);
        p.lineTo(b.x, b.y);
      }, lerpf(0.58f, 0.96f, nearF));
      if (w >= 1.35f) {
        glowStroke(ctx, hiCol, w * 0.34f, [&](Canvas2D& p) {
          p.moveTo(a.x - 0.5f, a.y - 0.4f);
          p.lineTo(b.x - 0.5f, b.y - 0.4f);
        }, lerpf(0.25f, 0.55f, nearF));
      }
    });
  }
}

static inline void emitLeaf3D(DrawQueue& queue, const FloraCam& cam, const LeafOpts& opts) {
  const SpeciesSpec& sp = opts.sp;
  if (opts.style == LeafStyle::PAD) {
    Vec3 normal = vNorm(opts.hasNormal ? opts.normal : Vec3{opts.dir[0] * 0.3f, 1.0f, opts.dir[2] * 0.3f});
    Basis b = makeBasis(normal, {0, 0, 1});
    float rad = opts.length * 0.52f;
    constexpr int segs = 20;
    std::vector<ProjPt> rimPts;
    rimPts.reserve(segs);
    ProjPt centerPt = cam.projectPot(opts.origin);
    float sumD = 0.0f;
    for (int i = 0; i < segs; i++) {
      float a = ((float)i / segs) * TAU;
      float ca = fmaxf(0.0f, cosf(a));
      float ca6 = ca * ca * ca; ca6 *= ca6;
      float notch = (ca6 * ca6 * ca6 * ca6 * ca6 * ca6) * 0.22f; // ca^36
      float ripple = 1.0f - notch + 0.045f * sinf(a * 6.0f + opts.phase);
      float cr = rad * ripple;
      float cup = rad * 0.09f + sinf(a * 5.0f) * 0.7f;
      Vec3 p3 = vAdd(opts.origin, vAdd(vAdd(vScale(b.r, cosf(a) * cr), vScale(b.u, sinf(a) * cr)), vScale(normal, cup)));
      ProjPt pp = cam.projectPot(p3);
      sumD += pp.d;
      rimPts.push_back(pp);
    }
    Vec3 camN = cam.dirPotToCam(normal);
    float facing = clampf(0.35f + fabsf(camN[2]) * 0.65f, 0.35f, 1.0f);
    float avgD = (centerPt.d + sumD / segs) * 0.5f;
    Color fillCol = Color::fromCss(sp.leafDark, 0.68f + 0.25f * facing);
    Color edgeCol = Color::fromCss(sp.leaf);
    queue.push(avgD, [rimPts = std::move(rimPts), centerPt, fillCol, edgeCol, facing](Canvas2D& ctx) {
      drawHoloPanel(ctx, rimPts, fillCol, edgeCol, 0.95f, 0.65f + 0.32f * facing, true);
      Color veinCol = Color::fromCss("#b8fff0");
      glowStroke(ctx, veinCol, 0.48f, [&](Canvas2D& p) {
        for (size_t i = 1; i < rimPts.size(); i += 2) {
          const ProjPt& rp = rimPts[i];
          p.moveTo(centerPt.x, centerPt.y);
          p.lineTo(lerpf(centerPt.x, rp.x, 0.86f), lerpf(centerPt.y, rp.y, 0.86f));
        }
      }, 0.42f + 0.25f * facing);
      glowDot(ctx, centerPt.x, centerPt.y, 1.4f * centerPt.scale, veinCol, 0.78f);
    });
    return;
  }

  Basis basis = makeBasis(opts.dir, {0, 1, 0});
  int steps = (opts.style == LeafStyle::SERRATED) ? 10 : 8;
  std::vector<ProjPt> spineP, leftP, rightP;
  spineP.reserve(steps + 1);
  leftP.reserve(steps + 1);
  rightP.reserve(steps + 1);
  struct VeinPair { ProjPt c, l, r; };
  std::vector<VeinPair> veins;

  for (int i = 0; i <= steps; i++) {
    float t = (float)i / (float)steps;
    float lift = sinf(t * PI_F) * opts.arch * opts.length - t * t * opts.droop * opts.length;
    float lobe = (opts.style == LeafStyle::SERRATED) ? (0.38f * sinf(PI_F * t) * expf(-8.0f * t * t)) : 0.0f;
    Vec3 c = vAdd(opts.origin, vAdd(vScale(basis.f, t * opts.length), vScale(basis.u, lift)));

    float tw = opts.twist * t;
    float ct = cosf(tw), st = sinf(tw);
    Vec3 lat = vAdd(vScale(basis.r, ct), vScale(basis.u, st));
    Vec3 upLocal = vSub(vScale(basis.u, ct), vScale(basis.r, st));

    float wFrac = 0.0f, foldUp = 0.0f;
    if (opts.style == LeafStyle::SWORD) {
      wFrac = sinf(powf(t, 0.72f) * PI_F) * (1.0f - 0.18f * t);
      foldUp = opts.width * wFrac * 0.46f;
    } else if (opts.style == LeafStyle::SERRATED) {
      float dt22 = (t - 0.22f) * 4.5f;
      float heart = sinf(powf(t, 0.58f) * PI_F) * (1.0f + 0.28f * expf(-(dt22 * dt22)));
      float tooth = (i > 0 && i < steps && (i % 2) == 1) ? 1.19f : 0.90f;
      wFrac = heart * tooth;
      foldUp = opts.width * heart * 0.20f;
    } else {
      wFrac = sinf(powf(t, 0.75f) * PI_F) * (1.0f + 0.14f * sinf(t * PI_F));
      foldUp = opts.width * wFrac * 0.26f;
    }

    float halfW = opts.width * 0.5f * wFrac;
    Vec3 edgeBase = vAdd(c, vScale(basis.f, -lobe * opts.length));
    Vec3 lp = vAdd(edgeBase, vAdd(vScale(lat, -halfW), vScale(upLocal, foldUp)));
    Vec3 rp = vAdd(edgeBase, vAdd(vScale(lat,  halfW), vScale(upLocal, foldUp)));

    ProjPt cp = cam.projectPot(c);
    ProjPt lpp = cam.projectPot(lp);
    ProjPt rpp = cam.projectPot(rp);
    spineP.push_back(cp);
    leftP.push_back(lpp);
    rightP.push_back(rpp);

    if (opts.style != LeafStyle::SWORD && i > 1 && i < steps - 1 && (i % 2) == 0) {
      Vec3 vl = vAdd(lp, vScale(vSub(c, lp), 0.18f));
      Vec3 vr = vAdd(rp, vScale(vSub(c, rp), 0.18f));
      veins.push_back({ cp, cam.projectPot(vl), cam.projectPot(vr) });
    }
  }

  Vec3 camN = cam.dirPotToCam(basis.u);
  float facing = clampf(0.32f + fabsf(camN[2]) * 0.68f, 0.32f, 1.0f);
  float depthD = spineP[(int)(spineP.size() * 0.48f)].d;
  bool smoothOutline = (opts.style != LeafStyle::SERRATED);
  bool isSword = (opts.style == LeafStyle::SWORD);
  Color fillCol = Color::fromCss(sp.leafDark, lerpf(0.38f, 0.64f, facing));
  Color edgeCol = Color::fromCss(sp.leaf);
  Color swordAltFill = Color::fromCss(sp.leaf, 0.20f);

  queue.push(depthD, [spineP = std::move(spineP), leftP = std::move(leftP), rightP = std::move(rightP),
                      veins = std::move(veins), depthD, fillCol, edgeCol, swordAltFill, smoothOutline, isSword](Canvas2D& ctx) {
    float nearF = clampf((depthD + 60.0f) / 120.0f, 0.0f, 1.0f);
    if (isSword) {
      std::vector<ProjPt> halfL = leftP;
      for (int i = (int)spineP.size() - 1; i >= 0; i--) halfL.push_back(spineP[i]);
      std::vector<ProjPt> halfR = rightP;
      for (int i = (int)spineP.size() - 1; i >= 0; i--) halfR.push_back(spineP[i]);
      drawHoloPanel(ctx, halfL, fillCol, edgeCol, 0.85f, 0.78f, true);
      drawHoloPanel(ctx, halfR, swordAltFill, Color::fromCss("#a0ffef"), 0.80f, 0.82f, true);
    } else {
      std::vector<ProjPt> poly = leftP;
      for (int i = (int)rightP.size() - 2; i >= 0; i--) poly.push_back(rightP[i]);
      drawHoloPanel(ctx, poly, fillCol, edgeCol, lerpf(0.75f, 1.08f, nearF), lerpf(0.58f, 0.95f, nearF), smoothOutline);
    }
    glowStroke(ctx, "#c6ffec", lerpf(0.52f, 0.78f, nearF), [&](Canvas2D& p) {
      traceSmooth(p, spineP, false);
    }, lerpf(0.42f, 0.80f, nearF));

    if (!veins.empty()) {
      glowStroke(ctx, "#a4ffe2", 0.44f, [&](Canvas2D& p) {
        for (const auto& v : veins) {
          p.moveTo(v.c.x, v.c.y); p.lineTo(v.l.x, v.l.y);
          p.moveTo(v.c.x, v.c.y); p.lineTo(v.r.x, v.r.y);
        }
      }, lerpf(0.24f, 0.50f, nearF));
    }
  });
}

static inline void emitPetal3D(DrawQueue& queue, const FloraCam& cam, const PetalOpts& opts) {
  int steps = (opts.shape == PetalShape::ORCHID_LIP) ? 12 : 6;
  std::vector<ProjPt> spineP, leftP, rightP, innerLP, innerRP;
  spineP.reserve(steps + 1);
  leftP.reserve(steps + 1);
  rightP.reserve(steps + 1);
  bool hasInner = (opts.veinStyle == VeinStyle::FAN || opts.veinStyle == VeinStyle::CRYSTAL);
  if (hasInner) {
    innerLP.reserve(steps + 1);
    innerRP.reserve(steps + 1);
  }

  for (int i = 0; i <= steps; i++) {
    float t = (float)i / (float)steps;
    float wFrac = 0.0f;
    switch (opts.shape) {
      case PetalShape::ORCHID_WING:
        wFrac = sinf(powf(t, 0.68f) * PI_F) * (0.82f + 0.36f * sinf(t * PI_F * 0.85f));
        break;
      case PetalShape::ORCHID_SEPAL:
        wFrac = sinf(powf(t, 0.72f) * PI_F) * (1.0f - 0.12f * t);
        break;
      case PetalShape::ORCHID_LIP:
        wFrac = powf(fmaxf(0.0f, sinf(PI_F * t)), 0.68f) * (0.55f + t) * (1.0f + 0.25f * sinf(t * TAU * 3.5f));
        break;
      case PetalShape::SUNFLOWER:
        wFrac = sinf(powf(t, 0.55f) * PI_F) * (1.0f - 0.35f * t * t);
        break;
      case PetalShape::TULIP:
        wFrac = sinf(powf(t, 0.62f) * PI_F) * (1.06f + 0.16f * sinf(t * PI_F));
        break;
      case PetalShape::LOTUS:
      default:
        wFrac = sinf(powf(t, 0.72f) * PI_F) * (1.02f - 0.08f * t);
        break;
    }

    float halfW = opts.maxWidth * 0.5f * wFrac;
    float forward = t * opts.length;
    float spineUp = (sinf(t * PI_F) * opts.arch - powf(t, 2.3f) * opts.recurve) * opts.length;
    float edgeCup = opts.cupDepth * opts.maxWidth * sinf(t * PI_F);

    Vec3 c = vAdd(opts.origin, vAdd(vScale(opts.f, forward), vScale(opts.u, spineUp)));
    Vec3 lp = vAdd(c, vAdd(vScale(opts.r, -halfW), vScale(opts.u, edgeCup)));
    Vec3 rp = vAdd(c, vAdd(vScale(opts.r,  halfW), vScale(opts.u, edgeCup)));
    spineP.push_back(cam.projectPot(c));
    leftP.push_back(cam.projectPot(lp));
    rightP.push_back(cam.projectPot(rp));

    if (hasInner && i >= 1 && i <= steps - 1) {
      float subW = halfW * 0.54f;
      float subCup = edgeCup * 0.42f;
      innerLP.push_back(cam.projectPot(vAdd(c, vAdd(vScale(opts.r, -subW), vScale(opts.u, subCup)))));
      innerRP.push_back(cam.projectPot(vAdd(c, vAdd(vScale(opts.r,  subW), vScale(opts.u, subCup)))));
    }
  }

  std::vector<ProjPt> poly = leftP;
  for (int i = (int)rightP.size() - 2; i >= 0; i--) poly.push_back(rightP[i]);

  int midIdx = std::clamp((int)lroundf(steps * 0.57f), 0, steps);
  float depthD = spineP[midIdx].d + opts.zBias;
  Vec3 camN = cam.dirPotToCam(opts.u);
  float facing = clampf(0.35f + fabsf(camN[2]) * 0.65f, 0.35f, 1.0f);

  bool polySharp = (opts.shape == PetalShape::SUNFLOWER || opts.shape == PetalShape::ORCHID_LIP);
  Color fillCol = Color::fromCss(opts.fillHex, opts.fillAlpha * lerpf(0.70f, 1.15f, facing));
  Color edgeCol = Color::fromCss(opts.edgeColor);
  Color veinCol = Color::fromCss(opts.veinColor);
  float weight = opts.weight;
  bool isCrystal = (opts.veinStyle == VeinStyle::CRYSTAL);
  if (!spineP.empty()) spineP.pop_back();

  queue.push(depthD, [poly = std::move(poly), spineP = std::move(spineP),
                      innerLP = std::move(innerLP), innerRP = std::move(innerRP),
                      depthD, polySharp, fillCol, edgeCol, veinCol, weight, isCrystal](Canvas2D& ctx) {
    float nearF = clampf((depthD + 62.0f) / 124.0f, 0.0f, 1.0f);
    auto traceOut = [&](Canvas2D& p) {
      if (polySharp) tracePolyline(p, poly, true);
      else traceSmooth(p, poly, true);
    };
    ctx.beginPath();
    traceOut(ctx);
    ctx.fillStyle = Color(4, 9, 14, 158); // rgba(4,9,14,0.62) dark occlusion shell
    ctx.fill();
    ctx.fillStyle = fillCol;
    ctx.fill();

    glowStroke(ctx, edgeCol, weight * lerpf(0.82f, 1.12f, nearF), traceOut, lerpf(0.62f, 0.98f, nearF));
    if (spineP.size() >= 2) {
      glowStroke(ctx, veinCol, 0.48f, [&](Canvas2D& p) { traceSmooth(p, spineP, false); }, lerpf(0.28f, 0.62f, nearF));
    }
    if (innerLP.size() >= 2 && innerRP.size() >= 2) {
      float vAlpha = isCrystal ? lerpf(0.34f, 0.68f, nearF) : lerpf(0.20f, 0.44f, nearF);
      glowStroke(ctx, veinCol, isCrystal ? 0.50f : 0.38f, [&](Canvas2D& p) {
        traceSmooth(p, innerLP, false);
        traceSmooth(p, innerRP, false);
      }, vAlpha);
    }
  });
}

static inline void drawTeardropBud3D(DrawQueue& queue, const FloraCam& cam, const Vec3& pos,
                                     const Vec3& dir, float size, const SpeciesSpec& sp,
                                     const char* overridePetal = nullptr, const char* overrideAlt = nullptr) {
  Basis b = makeBasis(dir, {0, 1, 0});
  for (int k = 0; k < 3; k++) {
    float a = ((float)k / 3.0f) * TAU;
    Vec3 pr = vAdd(vScale(b.r, cosf(a)), vScale(b.u, sinf(a)));
    Vec3 pu = vSub(vScale(b.u, cosf(a)), vScale(b.r, sinf(a)));
    PetalOpts po;
    po.origin = pos; po.f = b.f; po.r = pr; po.u = pu;
    po.length = size; po.maxWidth = size * 0.56f;
    po.cupDepth = 0.36f; po.arch = 0.28f; po.recurve = -0.05f;
    po.shape = PetalShape::TULIP;
    po.fillHex = overridePetal ? overridePetal : sp.petal;
    po.edgeColor = overrideAlt ? overrideAlt : sp.petalAlt;
    po.veinColor = "#ffffff";
    po.fillAlpha = 0.40f; po.weight = 0.80f;
    emitPetal3D(queue, cam, po);
  }
}

// --- SPECIES 1: ORCHID (霓虹樱兰) ---
static inline void drawOrchidFlower3D(DrawQueue& queue, const FloraCam& cam, const Vec3& pos,
                                      const Vec3& faceDir, float radius, const SpeciesSpec& sp, bool night) {
  float open = night ? 0.84f : 1.0f;
  Basis b = makeBasis(faceDir, {0, 1, 0});
  auto dir2D = [&](float ang, float forwardTilt) -> Vec3 {
    return vNorm(vAdd(vAdd(vScale(b.r, cosf(ang)), vScale(b.u, sinf(ang))), vScale(b.f, forwardTilt)));
  };

  // 1. 3 Triangular Sepals
  const float sepalAngles[3] = { PI_F * 0.5f, PI_F * 1.18f, PI_F * 1.82f };
  for (int i = 0; i < 3; i++) {
    Vec3 pf = dir2D(sepalAngles[i], -0.22f);
    Vec3 pr = vNorm(vCross(pf, b.f));
    Vec3 pu = vNorm(vCross(pr, pf));
    PetalOpts po;
    po.origin = pos; po.f = pf; po.r = pr; po.u = pu;
    po.length = radius * 0.96f * open;
    po.maxWidth = radius * 0.48f * open;
    po.cupDepth = 0.14f; po.arch = 0.14f; po.recurve = 0.18f;
    po.shape = PetalShape::ORCHID_SEPAL;
    po.fillHex = sp.petal; po.edgeColor = sp.petal; po.veinColor = sp.petalAlt;
    po.fillAlpha = 0.28f; po.weight = 0.82f; po.zBias = -2.0f;
    emitPetal3D(queue, cam, po);
  }

  // 2. 2 Wide Butterfly-Wing Lateral Petals
  for (int side = -1; side <= 1; side += 2) {
    float ang = (side > 0) ? 0.14f : (PI_F - 0.14f);
    Vec3 pf = dir2D(ang, 0.12f);
    Vec3 pr = vNorm(vCross(pf, b.f));
    Vec3 pu = vNorm(vCross(pr, pf));
    PetalOpts po;
    po.origin = pos; po.f = pf; po.r = pr; po.u = pu;
    po.length = radius * 1.18f * open;
    po.maxWidth = radius * 1.02f * open;
    po.cupDepth = 0.16f; po.arch = 0.18f; po.recurve = 0.12f;
    po.shape = PetalShape::ORCHID_WING;
    po.fillHex = sp.petalAlt; po.edgeColor = sp.petalAlt; po.veinColor = sp.petal;
    po.fillAlpha = 0.36f; po.weight = 1.02f; po.zBias = 0.8f;
    po.veinStyle = VeinStyle::FAN;
    emitPetal3D(queue, cam, po);
  }

  // 3. Projecting Ruffled 3D Labellum (Lip)
  Vec3 lipDir = vNorm(vAdd(vScale(b.f, 0.84f), vScale(b.u, -0.54f)));
  Vec3 lipR = vNorm(vCross(lipDir, b.u));
  Vec3 lipU = vNorm(vCross(lipR, lipDir));
  {
    PetalOpts po;
    po.origin = vAdd(pos, vScale(b.f, 1.5f));
    po.f = lipDir; po.r = lipR; po.u = lipU;
    po.length = radius * 0.91f * open;
    po.maxWidth = radius * 0.66f * open;
    po.cupDepth = 0.42f; po.arch = 0.26f; po.recurve = 0.34f;
    po.shape = PetalShape::ORCHID_LIP;
    po.fillHex = sp.lip; po.edgeColor = sp.lip; po.veinColor = sp.core;
    po.fillAlpha = 0.50f; po.weight = 1.05f; po.zBias = 3.5f;
    po.veinStyle = VeinStyle::FAN;
    emitPetal3D(queue, cam, po);
  }

  // 4. Luminous Golden Stamen Column
  ProjPt corePt = cam.projectPot(vAdd(pos, vScale(b.f, 3.6f)));
  Color coreCol = Color::fromCss(sp.core);
  queue.push(corePt.d + 4.5f, [corePt, coreCol](Canvas2D& ctx) {
    glowDot(ctx, corePt.x, corePt.y, 2.6f * corePt.scale, coreCol, 0.96f);
    glowDot(ctx, corePt.x, corePt.y, 1.15f * corePt.scale, Color(255, 255, 255, 255), 0.95f);
  });
}

static inline void buildOrchid(DrawQueue& queue, const FloraCam& cam, float time, int stage, bool night,
                               const SpeciesSpec& sp, float scale, float sway, float bounce) {
  int leafCount = (stage == 1) ? 3 : 5;
  for (int i = 0; i < leafCount; i++) {
    float a = ((float)i / leafCount) * TAU + 0.35f;
    float elev = 0.32f + (i % 2) * 0.18f + sinf(time * 1.4f + i) * 0.04f;
    LeafOpts lo;
    lo.origin = { cosf(a) * 3.5f, 2.0f, sinf(a) * 3.5f };
    lo.dir = vNorm({ cosf(a), elev, sinf(a) });
    lo.length = (36.0f + (i % 2) * 8.0f) * scale;
    lo.width = 17.5f * scale;
    lo.arch = 0.48f + bounce * 0.08f;
    lo.droop = 0.38f;
    lo.twist = ((i % 2) == 0 ? 1.0f : -1.0f) * 0.26f;
    lo.style = LeafStyle::PADDLE;
    lo.sp = sp;
    emitLeaf3D(queue, cam, lo);
  }
  if (stage == 1) return;

  struct BloomNode { float t, r; Vec3 face; };
  struct SprayCfg { Vec3 p0, p1, p2, p3; BloomNode blooms[3]; int bloomCount; float budT; };
  SprayCfg sprays[2] = {
    {
      {0.0f, -2.0f, 0.0f},
      {-6.0f + sway * 0.2f, 48.0f * scale, -4.0f},
      {19.0f + sway * 0.6f, 129.0f * scale + bounce * 3.0f, 12.0f},
      {68.0f + sway, 73.0f * scale + bounce * 4.0f, 24.0f},
      {
        {0.38f, 20.0f, {0.12f, 0.22f, 0.97f}},
        {0.66f, 18.8f, {0.26f, 0.22f, 0.94f}},
        {0.91f, 13.5f, {0.80f, 0.10f, 0.58f}},
      },
      3, 0.99f
    },
    {
      {0.0f, -2.0f, 0.0f},
      {4.0f + sway * 0.15f, 38.0f * scale, 5.0f},
      {-28.0f + sway * 0.5f, 85.0f * scale + bounce * 2.5f, -26.0f},
      {-43.0f + sway * 0.8f, 49.0f * scale + bounce * 3.0f, -43.0f},
      {
        {0.52f, 18.0f, {-0.72f, 0.24f,  0.66f}},
        {0.85f, 15.0f, {-0.56f, 0.28f, -0.78f}},
        {0.0f, 0.0f, {0, 0, 1}},
      },
      2, 0.98f
    },
  };

  for (int s = 0; s < 2; s++) {
    const auto& sc = sprays[s];
    std::vector<Vec3> curvePts = Holo3D::curve(sc.p0, sc.p1, sc.p2, sc.p3, 12);
    emitStem3D(queue, cam, curvePts, 2.0f, 0.9f, sp.stem);

    for (int bi = 0; bi < sc.bloomCount; bi++) {
      const auto& bl = sc.blooms[bi];
      Vec3 node = bezier3D(sc.p0, sc.p1, sc.p2, sc.p3, bl.t);
      Vec3 fDir = vNorm(bl.face);
      Vec3 pedicelTip = vAdd(node, vScale(fDir, 5.5f * scale));
      emitStem3D(queue, cam, { node, pedicelTip }, 0.9f, 0.7f, sp.stem);
      if (stage == 2) {
        drawTeardropBud3D(queue, cam, pedicelTip, fDir, 10.0f * scale, sp);
      } else {
        drawOrchidFlower3D(queue, cam, pedicelTip, fDir, bl.r * scale, sp, night);
      }
    }
    Vec3 tipPos = bezier3D(sc.p0, sc.p1, sc.p2, sc.p3, sc.budT);
    Vec3 tipTan = bezierTangent3D(sc.p0, sc.p1, sc.p2, sc.p3, sc.budT);
    drawTeardropBud3D(queue, cam, tipPos, tipTan, 9.5f * scale, sp);
  }
}

// --- SPECIES 2: LOTUS (量子莲玫) ---
static inline void drawLotusChalice3D(DrawQueue& queue, const FloraCam& cam, const Vec3& center,
                                      const Vec3& axisDir, float radius, const SpeciesSpec& sp, bool night) {
  float open = night ? 0.76f : 1.0f;
  Vec3 axis = vNorm(axisDir);
  Basis b = makeBasis(axis, {0, 0, 1});

  struct RingSpec { int count; float offset, tilt, len, w, rec; const char* fill; const char* edge; };
  static constexpr RingSpec ringSpecs[3] = {
    { 8, 0.0f,        1.28f, 1.12f, 0.56f,  0.23f, "#e93696", "#ff64b7" },
    { 8, PI_F / 8.0f, 0.89f, 0.96f, 0.49f,  0.09f, "#ff74c0", "#ffb2df" },
    { 6, 0.25f,       0.52f, 0.77f, 0.38f, -0.06f, "#ffb0da", "#ffeaf8" },
  };

  for (const auto& rs : ringSpecs) {
    for (int i = 0; i < rs.count; i++) {
      float a = ((float)i / rs.count) * TAU + rs.offset;
      Vec3 radial = vAdd(vScale(b.r, cosf(a)), vScale(b.u, sinf(a)));
      float tilt = rs.tilt * open;
      Vec3 pf = vNorm(vAdd(vScale(axis, cosf(tilt)), vScale(radial, sinf(tilt))));
      Vec3 pr = vNorm(vCross(axis, radial));
      Vec3 pu = vNorm(vCross(pr, pf));
      PetalOpts po;
      po.origin = vAdd(center, vScale(radial, 2.2f));
      po.f = pf; po.r = pr; po.u = pu;
      po.length = rs.len * radius; po.maxWidth = rs.w * radius;
      po.cupDepth = 0.35f; po.arch = 0.24f; po.recurve = rs.rec;
      po.shape = PetalShape::LOTUS;
      po.fillHex = rs.fill; po.edgeColor = rs.edge; po.veinColor = "#ffe2f5";
      po.fillAlpha = 0.44f; po.weight = 1.05f;
      po.veinStyle = VeinStyle::FAN;
      emitPetal3D(queue, cam, po);
    }
  }

  Vec3 podTop = vAdd(center, vScale(axis, radius * 0.53f));
  ProjPt podPt = cam.projectPot(podTop);
  constexpr int stamenCount = 12;
  std::vector<ProjPt> podRim;
  std::vector<std::pair<ProjPt, ProjPt>> stamens;
  podRim.reserve(stamenCount);
  stamens.reserve(stamenCount);
  for (int i = 0; i < stamenCount; i++) {
    float a = ((float)i / stamenCount) * TAU;
    Vec3 rad = vAdd(vScale(b.r, cosf(a)), vScale(b.u, sinf(a)));
    Vec3 sBase = vAdd(podTop, vScale(rad, radius * 0.15f));
    Vec3 sTip = vAdd(sBase, vAdd(vScale(axis, radius * (0.16f + (i % 2) * 0.05f)), vScale(rad, radius * 0.12f)));
    ProjPt pb = cam.projectPot(sBase);
    ProjPt pt = cam.projectPot(sTip);
    podRim.push_back(pb);
    stamens.push_back({ pb, pt });
  }
  Color coreCol = Color::fromCss(sp.core);
  queue.push(podPt.d + 3.0f, [podRim = std::move(podRim), stamens = std::move(stamens), podPt, coreCol](Canvas2D& ctx) {
    drawHoloPanel(ctx, podRim, Color::fromCss("#573218"), Color::fromCss("#ffcf55"), 0.85f, 0.94f, true);
    glowStroke(ctx, coreCol, 0.55f, [&](Canvas2D& p) {
      for (const auto& st : stamens) {
        p.moveTo(st.first.x, st.first.y);
        p.lineTo(st.second.x, st.second.y);
      }
    }, 0.72f);
    for (const auto& st : stamens) {
      glowDot(ctx, st.second.x, st.second.y, 1.35f * st.second.scale, "#fff4a8", 0.95f);
    }
    glowDot(ctx, podPt.x, podPt.y, 3.2f * podPt.scale, coreCol, 0.92f);
    glowDot(ctx, podPt.x, podPt.y, 1.4f * podPt.scale, "#ffffff", 0.90f);
  });
}

static inline void buildLotus(DrawQueue& queue, const FloraCam& cam, float time, int stage, bool night,
                              const SpeciesSpec& sp, float scale, float sway, float bounce) {
  struct PadCfg { float a, r, h, sz; };
  static constexpr PadCfg pads[4] = {
    { 0.16f, 53.0f, 6.0f, 64.0f },
    { 1.57f, 40.0f, 8.0f, 52.0f },
    { 3.00f, 54.0f, 6.0f, 62.0f },
    { 4.74f, 48.0f, 8.0f, 58.0f },
  };
  int padCount = (stage == 1) ? 3 : 4;
  for (int i = 0; i < padCount; i++) {
    const auto& pd = pads[i];
    LeafOpts lo;
    lo.origin = {
      cosf(pd.a) * pd.r * scale + sway * 0.12f,
      (pd.h + 3.0f) * scale + sinf(time * 1.4f + i) + bounce,
      sinf(pd.a) * pd.r * scale,
    };
    lo.dir = { cosf(pd.a), 0.0f, sinf(pd.a) };
    lo.normal = { cosf(pd.a) * 0.13f, 1.0f, sinf(pd.a) * 0.13f };
    lo.hasNormal = true;
    lo.length = pd.sz * scale;
    lo.style = LeafStyle::PAD;
    lo.phase = i * 1.3f;
    lo.sp = sp;
    emitLeaf3D(queue, cam, lo);
  }
  if (stage == 1) return;

  Vec3 heroTip = { sway * 0.45f, 93.0f * scale + bounce * 3.0f, 2.0f };
  std::vector<Vec3> heroStem = Holo3D::curve({0, -2, 0}, {-3, 32 * scale, 1}, {sway * 0.2f, 65 * scale, 2}, heroTip, 9);
  emitStem3D(queue, cam, heroStem, 2.35f, 1.5f, sp.stem);

  Vec3 heroAxis = vNorm({ sway * 0.015f, 0.92f, 0.38f });
  if (stage == 2) {
    drawTeardropBud3D(queue, cam, heroTip, heroAxis, 22.0f * scale, sp);
  } else {
    drawLotusChalice3D(queue, cam, heroTip, heroAxis, 39.0f * scale, sp, night);
  }

  Vec3 budTip = { 45.0f * scale + sway * 0.4f, 54.0f * scale + bounce * 2.5f, 17.0f * scale };
  std::vector<Vec3> budStem = Holo3D::curve({0, -2, 0}, {10, 20 * scale, 4}, {24 * scale, 40 * scale, 11 * scale}, budTip, 7);
  emitStem3D(queue, cam, budStem, 1.55f, 0.95f, sp.stem);
  drawTeardropBud3D(queue, cam, budTip, vNorm({ 0.26f, 0.94f, 0.18f }), 23.0f * scale, sp);
}

// --- SPECIES 3: SUNFLOWER (赛博向日葵) ---
static inline void drawSunflowerHead3D(DrawQueue& queue, const FloraCam& cam, const Vec3& center,
                                       const Vec3& faceDir, float discR, const SpeciesSpec& sp, bool night) {
  float open = night ? 0.86f : 1.0f;
  Vec3 nrm = vNorm(faceDir);
  Basis b = makeBasis(nrm, {0, 1, 0});

  // 1. Back Green 3D Calyx Bract Cup (10 bracts)
  for (int i = 0; i < 10; i++) {
    float a = ((float)i / 10.0f) * TAU;
    Vec3 rad = vAdd(vScale(b.r, cosf(a)), vScale(b.u, sinf(a)));
    Vec3 pf = vNorm(vAdd(vScale(rad, 0.82f), vScale(nrm, -0.56f)));
    Vec3 pr = vNorm(vCross(pf, nrm));
    Vec3 pu = vNorm(vCross(pr, pf));
    PetalOpts po;
    po.origin = vAdd(center, vScale(nrm, -2.5f));
    po.f = pf; po.r = pr; po.u = pu;
    po.length = discR * 0.92f; po.maxWidth = discR * 0.44f;
    po.cupDepth = 0.22f; po.arch = 0.20f; po.recurve = 0.14f;
    po.shape = PetalShape::SUNFLOWER;
    po.fillHex = sp.leafDark; po.edgeColor = sp.leaf; po.veinColor = "#a6ffbe";
    po.fillAlpha = 0.56f; po.weight = 0.78f; po.zBias = -3.2f;
    emitPetal3D(queue, cam, po);
  }

  // 2. Two Staggered Rings of Spiky Golden Ray Petals (20 total)
  struct RayRing { int count; float offset, tilt, len, w; const char* fill; const char* edge; float zBias; };
  RayRing rings[2] = {
    { 10, 0.0f,         -0.08f, discR * 1.48f * open, discR * 0.44f, sp.lip,   sp.petal,    -0.9f },
    { 10, PI_F / 10.0f,  0.14f, discR * 1.36f * open, discR * 0.40f, sp.petal, sp.petalAlt,  0.5f },
  };
  for (const auto& rc : rings) {
    for (int i = 0; i < rc.count; i++) {
      float a = ((float)i / rc.count) * TAU + rc.offset;
      Vec3 rad = vAdd(vScale(b.r, cosf(a)), vScale(b.u, sinf(a)));
      Vec3 pf = vNorm(vAdd(rad, vScale(nrm, rc.tilt)));
      Vec3 pr = vNorm(vCross(pf, nrm));
      Vec3 pu = vNorm(vCross(pr, pf));
      PetalOpts po;
      po.origin = vAdd(center, vScale(rad, discR * 0.78f));
      po.f = pf; po.r = pr; po.u = pu;
      po.length = rc.len; po.maxWidth = rc.w;
      po.cupDepth = 0.14f; po.arch = 0.12f; po.recurve = 0.18f;
      po.shape = PetalShape::SUNFLOWER;
      po.fillHex = rc.fill; po.edgeColor = rc.edge; po.veinColor = "#fff6c8";
      po.fillAlpha = 0.42f; po.weight = 0.92f; po.zBias = rc.zBias;
      emitPetal3D(queue, cam, po);
    }
  }

  // 3. Convex 3D Fibonacci-Spiral Seed Disc (89 Vogel golden-angle seeds!)
  std::vector<ProjPt> discOutline;
  discOutline.reserve(20);
  for (int i = 0; i < 20; i++) {
    float a = ((float)i / 20.0f) * TAU;
    Vec3 p3 = vAdd(center, vAdd(vScale(b.r, cosf(a) * discR), vScale(b.u, sinf(a) * discR)));
    discOutline.push_back(cam.projectPot(p3));
  }
  Vec3 camN = cam.dirPotToCam(nrm);
  bool frontFacing = (camN[2] >= -0.03f);
  ProjPt apexPt = cam.projectPot(vAdd(center, vScale(nrm, discR * 0.34f)));
  ProjPt centerPt = cam.projectPot(center);

  struct SeedDot { ProjPt pt; float frac; };
  std::vector<SeedDot> seeds;
  if (frontFacing) {
    constexpr int seedCount = 89;
    seeds.reserve(seedCount);
    for (int i = 1; i <= seedCount; i++) {
      float frac = (float)i / (float)seedCount;
      float r = sqrtf(frac) * (discR * 0.92f);
      float theta = i * GOLDEN_ANGLE;
      float domeLift = discR * 0.34f * cosf((r / discR) * (PI_F * 0.5f));
      Vec3 p3 = vAdd(center, vAdd(vAdd(vScale(b.r, cosf(theta) * r), vScale(b.u, sinf(theta) * r)), vScale(nrm, domeLift)));
      seeds.push_back({ cam.projectPot(p3), frac });
    }
    std::sort(seeds.begin(), seeds.end(), [](const SeedDot& a, const SeedDot& b) { return a.pt.d < b.pt.d; });
  }

  Color leafCol = Color::fromCss(sp.leaf);
  queue.push((centerPt.d + apexPt.d) * 0.5f + (frontFacing ? 1.8f : -1.8f),
             [discOutline = std::move(discOutline), seeds = std::move(seeds), centerPt, frontFacing, leafCol](Canvas2D& ctx) {
    drawHoloPanel(
      ctx, discOutline,
      frontFacing ? Color(38, 16, 6, 235) : Color(16, 58, 32, 224),
      frontFacing ? Color::fromCss("#ffaa46") : leafCol,
      1.08f, 0.94f, true
    );
    if (frontFacing) {
      for (const auto& sd : seeds) {
        Color col = (sd.frac < 0.28f) ? Color(255, 118, 46)
                  : ((sd.frac < 0.72f) ? Color(255, 184, 60) : Color(255, 232, 120));
        float rad = lerpf(0.85f, 1.24f, sd.frac) * sd.pt.scale;
        glowDot(ctx, sd.pt.x, sd.pt.y, rad, col, lerpf(0.76f, 1.0f, sd.frac));
      }
    } else {
      glowStroke(ctx, leafCol, 0.55f, [&](Canvas2D& p) {
        for (int i = 0; i < 5; i++) {
          const ProjPt& rim = discOutline[i * 4];
          p.moveTo(centerPt.x, centerPt.y);
          p.lineTo(rim.x, rim.y);
        }
      }, 0.55f);
    }
  });
}

static inline void buildSunflower(DrawQueue& queue, const FloraCam& cam, float time, int stage, bool night,
                                  float sunAngle, const SpeciesSpec& sp, float scale, float sway, float bounce) {
  Vec3 p0 = { 0.0f, -3.0f, 0.0f };
  Vec3 p1 = { -4.0f + sway * 0.15f, 28.0f * scale, -2.0f };
  Vec3 p2 = {  4.0f + sway * 0.45f, 58.0f * scale,  3.0f };
  Vec3 topPos = { sway * 0.5f, 83.0f * scale + bounce * 2.5f, 2.0f };
  std::vector<Vec3> stalkPts = Holo3D::curve(p0, p1, p2, topPos, 12);
  emitStem3D(queue, cam, stalkPts, 4.5f, 2.8f, sp.stem, "#c8ffba");

  int leafCount = (stage == 1) ? 3 : 5;
  for (int i = 0; i < leafCount; i++) {
    float u = 0.18f + i * 0.145f;
    Vec3 node = bezier3D(p0, p1, p2, topPos, u);
    float a = i * GOLDEN_ANGLE + 0.45f;
    Vec3 dir = vNorm({ cosf(a), 0.22f - i * 0.02f + sinf(time * 1.5f + i) * 0.04f, sinf(a) });
    Vec3 petioleTip = vAdd(node, vScale(dir, 11.5f * scale));
    emitStem3D(queue, cam, { node, petioleTip }, 1.4f, 0.95f, sp.stem);

    float lScale = (1.16f - i * 0.08f) * scale;
    LeafOpts lo;
    lo.origin = petioleTip;
    lo.dir = dir;
    lo.length = 39.0f * lScale;
    lo.width = 33.0f * lScale;
    lo.arch = 0.25f + bounce * 0.06f;
    lo.droop = 0.26f;
    lo.twist = ((i % 2) == 0 ? 1.0f : -1.0f) * 0.22f;
    lo.style = LeafStyle::SERRATED;
    lo.sp = sp;
    emitLeaf3D(queue, cam, lo);
  }
  if (stage == 1) return;

  float sunRad = (sunAngle * PI_F) / 180.0f;
  Vec3 faceDir = vNorm({ sinf(sunRad) * 0.38f + 0.14f, 0.53f, 0.84f });
  Vec3 headPos = vAdd(topPos, vScale(faceDir, 3.5f));
  if (stage == 2) {
    drawTeardropBud3D(queue, cam, headPos, faceDir, 18.0f * scale, sp, sp.leaf, sp.petal);
  } else {
    drawSunflowerHead3D(queue, cam, headPos, faceDir, 22.0f * scale, sp, night);
  }
}

// --- SPECIES 4: TULIP (水晶郁金香) ---
static inline void drawTulipGoblet3D(DrawQueue& queue, const FloraCam& cam, const Vec3& basePos,
                                     const Vec3& axisDir, float heightLen, const SpeciesSpec& sp,
                                     bool night, bool closedBud) {
  float open = closedBud ? 0.56f : (night ? 0.82f : 1.0f);
  Vec3 axis = vNorm(axisDir);
  Basis b = makeBasis(axis, {0, 0, 1});

  if (!closedBud) {
    Vec3 pistilTip = vAdd(basePos, vScale(axis, heightLen * 0.66f));
    ProjPt pBase = cam.projectPot(basePos);
    ProjPt pTip = cam.projectPot(pistilTip);
    std::vector<ProjPt> stamens;
    stamens.reserve(6);
    for (int i = 0; i < 6; i++) {
      float a = ((float)i / 6.0f) * TAU;
      Vec3 rad = vAdd(vScale(b.r, cosf(a)), vScale(b.u, sinf(a)));
      Vec3 tip = vAdd(basePos, vAdd(vScale(axis, heightLen * 0.62f), vScale(rad, heightLen * 0.16f)));
      stamens.push_back(cam.projectPot(tip));
    }
    queue.push(pTip.d, [pBase, pTip, stamens = std::move(stamens)](Canvas2D& ctx) {
      glowStroke(ctx, "#ffe89a", 0.85f, [&](Canvas2D& p) {
        p.moveTo(pBase.x, pBase.y);
        p.lineTo(pTip.x, pTip.y);
      }, 0.72f);
      glowStroke(ctx, "#ffd976", 0.48f, [&](Canvas2D& p) {
        for (const auto& st : stamens) {
          p.moveTo(pBase.x, pBase.y);
          p.lineTo(st.x, st.y);
        }
      }, 0.56f);
      for (const auto& st : stamens) {
        glowDot(ctx, st.x, st.y, 1.2f * st.scale, "#fff5b8", 0.94f);
      }
      glowDot(ctx, pTip.x, pTip.y, 1.8f * pTip.scale, "#ffffff", 0.92f);
    });
  }

  static constexpr float profile[6][3] = {
    { 0.00f, 0.07f, 0.30f },
    { 0.22f, 0.25f, 0.55f },
    { 0.53f, 0.40f, 0.57f },
    { 0.80f, 0.39f, 0.53f },
    { 0.94f, 0.33f, 0.38f },
    { 1.00f, 0.29f, 0.00f },
  };

  for (int i = 0; i < 6; i++) {
    float a = i * TAU / 6.0f;
    bool inner = ((i % 2) == 1);
    float height = heightLen * (inner ? 0.95f : 1.0f);
    float half = closedBud ? 0.82f : 1.0f;
    auto proj = [&](float t, float radius, float angle) -> ProjPt {
      float r = radius * heightLen * open * (inner ? 0.91f : 1.0f);
      Vec3 radial = vAdd(vScale(b.r, cosf(angle)), vScale(b.u, sinf(angle)));
      return cam.projectPot(vAdd(basePos, vAdd(vScale(axis, t * height), vScale(radial, r))));
    };

    std::vector<ProjPt> spine(6), left(6), right(6);
    for (int k = 0; k < 6; k++) {
      float t = profile[k][0], r = profile[k][1], w = profile[k][2];
      spine[k] = proj(t, r, a);
      left[k]  = proj(t, r * (w > 0.0f ? 0.94f : 1.0f), a - w * half);
      right[k] = proj(t, r * (w > 0.0f ? 0.94f : 1.0f), a + w * half);
    }
    std::vector<ProjPt> outline = left;
    for (int k = 4; k >= 0; k--) outline.push_back(right[k]);

    float d = (spine[2].d + spine[4].d) * 0.5f;
    Color outerCol = Color::fromCss(inner ? "#5549af" : "#8057dc", 0.49f);
    Color facetCol = Color::fromCss(inner ? "#8edbff" : "#718eff", 0.42f);
    Color rimCol   = Color::fromCss(inner ? "#a8efff" : "#c8a7ff");
    Color spineCol = Color::fromCss(inner ? sp.petalAlt : "#bbbfff");
    Color lipCol   = Color::fromCss(sp.lip);

    queue.push(d, [outline = std::move(outline), spine = std::move(spine), left = std::move(left), right = std::move(right),
                   outerCol, facetCol, rimCol, spineCol, lipCol](Canvas2D& ctx) {
      drawHoloPanel(ctx, outline, Color::fromCss("#130b29"), rimCol, 1.05f, 0.95f, false);

      std::vector<ProjPt> fL = left;
      for (int k = 5; k >= 0; k--) fL.push_back(spine[k]);
      Holo3D::fill(ctx, fL, outerCol, 1.0f);

      std::vector<ProjPt> fR = right;
      for (int k = 5; k >= 0; k--) fR.push_back(spine[k]);
      Holo3D::fill(ctx, fR, facetCol, 1.0f);

      glowStroke(ctx, spineCol, 0.65f, [&](Canvas2D& p) { tracePolyline(p, spine, false); }, 0.76f);
      glowStroke(ctx, lipCol, 0.54f, [&](Canvas2D& p) {
        p.moveTo(left[2].x, left[2].y); p.lineTo(spine[3].x, spine[3].y); p.lineTo(right[2].x, right[2].y);
        p.moveTo(left[4].x, left[4].y); p.lineTo(spine[3].x, spine[3].y); p.lineTo(right[4].x, right[4].y);
      }, 0.52f);
    });
  }
}

static inline void buildTulip(DrawQueue& queue, const FloraCam& cam, float time, int stage, bool night,
                              const SpeciesSpec& sp, float scale, float sway, float bounce) {
  int leafCount = (stage == 1) ? 4 : 6;
  for (int i = 0; i < leafCount; i++) {
    float a = ((float)i / leafCount) * TAU + 0.28f;
    float spread = 0.28f + (i % 2) * 0.14f;
    LeafOpts lo;
    lo.origin = { cosf(a) * 5.5f, -1.0f, sinf(a) * 5.5f };
    lo.dir = vNorm({ cosf(a) * spread, 0.94f, sinf(a) * spread });
    lo.length = (45.0f + (i % 3) * 8.0f) * scale;
    lo.width = 15.5f * scale;
    lo.arch = 0.16f + sinf(time * 1.2f + i) * 0.03f;
    lo.droop = 0.24f + bounce * 0.04f;
    lo.twist = ((i % 2) == 0 ? 1.0f : -1.0f) * 0.32f;
    lo.style = LeafStyle::SWORD;
    lo.sp = sp;
    emitLeaf3D(queue, cam, lo);
  }
  if (stage == 1) return;

  struct TulipCfg { Vec3 tip, c1, c2, axis; float h; };
  TulipCfg tulips[3] = {
    {
      { sway * 0.5f, 66.0f * scale + bounce * 3.0f, -11.0f * scale },
      { -2.0f, 26.0f * scale, -2.0f },
      { sway * 0.25f, 54.0f * scale, -4.0f * scale },
      { sway * 0.012f + 0.06f, 0.97f, 0.20f },
      31.0f * scale
    },
    {
      { -27.0f * scale + sway * 0.4f, 45.0f * scale + bounce * 2.4f, 14.0f * scale },
      { -8.0f, 22.0f * scale, 5.0f },
      { -19.0f * scale, 33.0f * scale, 12.0f * scale },
      { -0.30f, 0.93f, 0.20f },
      26.5f * scale
    },
    {
      { 25.0f * scale + sway * 0.45f, 55.0f * scale + bounce * 2.2f, 17.0f * scale },
      { 8.0f, 20.0f * scale, 4.0f },
      { 21.0f * scale, 39.0f * scale, 11.0f * scale },
      { 0.32f, 0.92f, 0.18f },
      25.5f * scale
    },
  };

  for (const auto& tp : tulips) {
    std::vector<Vec3> stemPts = Holo3D::curve({0, -2, 0}, tp.c1, tp.c2, tp.tip, 9);
    emitStem3D(queue, cam, stemPts, 2.0f, 1.35f, sp.stem, "#b8fff2");
    drawTulipGoblet3D(queue, cam, tp.tip, tp.axis, tp.h, sp, night, stage == 2);
  }
}

// --- Stage 0: Volumetric 3D Seed / Bulb using Holo3D::oval + Aura Rings ---
static inline void buildSeed3D(DrawQueue& queue, const FloraCam& cam, float time,
                               const SpeciesSpec& sp, float elevation) {
  float pulse = 0.85f + 0.15f * sinf(time * 3.5f);
  Material seedMat{ "#0c2b24", sp.leaf, sp.leaf, sp.core };
  Holo3D::oval(queue, [&](float x, float y, float z) { return cam.projectPot(x, y, z); },
               { 0.0f, elevation, 0.0f }, { 5.8f, 4.0f, 4.4f }, seedMat, { 4 }, 0.90f, 1.5f);

  ProjPt pt = cam.projectPot(0.0f, elevation, 0.0f);
  Color coreCol = Color::fromCss(sp.core);
  queue.push(pt.d + 2.8f, [pt, pulse, coreCol](Canvas2D& ctx) {
    float s = pt.scale;
    glowStroke(ctx, coreCol, 0.72f, [&](Canvas2D& p) {
      p.ellipse(pt.x, pt.y, (10.0f + pulse * 4.0f) * s, (4.5f + pulse * 1.5f) * s, 0.0f, 0.0f, TAU);
    }, 0.58f);
    glowDot(ctx, pt.x, pt.y - 1.0f, 2.2f * s * pulse, coreCol, 0.95f);
  });
}

// --- True 3D Holographic Watering Kettle (Holo3D::loft + Holo3D::tube) ---
static inline void emitWateringKettle3D(DrawQueue& queue, const FloraCam& cam, float time, float alpha) {
  if (alpha <= 0.02f) return;
  float bob = sinf(time * 5.2f) * 1.5f;
  float tilt = -0.56f + sinf(time * 3.8f) * 0.05f; // pouring tilt toward plant center
  Vec3 anchor = { -64.0f, 106.0f + bob, 6.0f };
  float ct = cosf(tilt), st = sinf(tilt);

  auto mapLocal = [&](float lx, float ly, float lz) -> ProjPt {
    // Rotate around Z by tilt so +X spout tips downward toward canopy
    float wx = anchor[0] + lx * ct - ly * st;
    float wy = anchor[1] + lx * st + ly * ct;
    float wz = anchor[2] + lz;
    return cam.projectWorld(wx, wy, wz);
  };

  Material kettleMat{ "#062530", "#5cf2ff", "#86f9ff", "#48d8f0" };
  // Kettle cylindrical belly along local X (-9.5..+9.5), with ry/rz radii
  std::vector<Profile5> body = {
    { -9.8f, 0.0f, 0.0f, 6.4f, 6.4f },
    { -7.6f, 0.0f, 0.0f, 8.8f, 8.8f },
    {  0.0f, 0.0f, 0.0f, 9.4f, 9.4f },
    {  7.4f, 0.0f, 0.0f, 7.5f, 7.5f },
    {  9.6f, 0.0f, 0.0f, 4.8f, 4.8f },
  };
  Holo3D::loft(queue, mapLocal, body, kettleMat, { 1, 2, 3 }, 0.84f * alpha, 6.0f);

  // Curved pouring spout using Holo3D::curve + Holo3D::tube
  std::vector<Vec3> spoutPts = Holo3D::curve(
    {  8.0f, -3.8f, 0.0f },
    { 16.5f, -1.8f, 0.0f },
    { 23.5f,  4.6f, 0.0f },
    { 30.5f,  8.0f, 0.0f },
    8
  );
  Holo3D::tube(queue, mapLocal, spoutPts, [](float u) { return lerpf(2.7f, 1.45f, u); },
               kettleMat, 3, 0.86f * alpha, 6.5f);

  // Arched top-back handle using Holo3D::curve + Holo3D::tube
  std::vector<Vec3> handlePts = Holo3D::curve(
    {  -3.2f,  8.2f, 0.0f },
    { -11.8f, 14.5f, 0.0f },
    { -17.8f,  5.0f, 0.0f },
    {  -9.5f, -3.0f, 0.0f },
    8
  );
  Holo3D::tube(queue, mapLocal, handlePts, [](float) { return 1.35f; },
               kettleMat, 0, 0.78f * alpha, 5.8f);

  // Glowing rose sprinkler nozzle at spout tip
  ProjPt nozzle = mapLocal(31.2f, 8.2f, 0.0f);
  queue.push(nozzle.d + 7.2f, [nozzle, alpha](Canvas2D& ctx) {
    glowDot(ctx, nozzle.x, nozzle.y, 2.5f * nozzle.scale, "#aefcff", 0.94f * alpha);
  });
}

} // namespace CyberFlora

// ===== FloraScene Application Class =====
struct FloraScene : public SceneBase {
  using Canvas2D = CyberCanvas::Canvas2D;
  using Color = CyberCanvas::Color;

  uint32_t rngState = 0x9E3779B9u;
  float time = 0.0f;
  int speciesIndex = 0;
  int stageIndex = 3; // Lush BLOOM on boot
  float moisture = 78.0f;
  float sunAngle = -24.0f;
  bool night = false;
  float leafBounce = 0.0f;
  float wateringUntil = 0.0f;
  float kettleAlpha = 0.0f;
  float sunBoost = 0.0f;

  float rotY = 0.36f;
  float tiltX = 0.27f;
  float spinBoost = 0.0f;
  float swapAnim = 0.0f;
  float prevYawDeg = 0.0f;
  bool hasPrevYaw = false;
  bool wasTiltWatering = false;

  std::vector<CyberFlora::WaterDrop> drops;
  std::vector<CyberFlora::SurfaceRipple> ripples;
  std::vector<CyberFlora::PollenMote> pollen;
  std::vector<CyberFlora::BioSpore> spores;
  std::vector<CyberFlora::FallingPetal> petals;
  CyberFlora::Butterfly3D butterfly;
  mutable Holo3D::DrawQueue queue;

  inline float randf() {
    uint32_t x = rngState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rngState = x;
    return (float)(x & 0x00FFFFFFu) * (1.0f / 16777216.0f);
  }

  inline const CyberFlora::SpeciesSpec& species() const {
    return CyberFlora::SPECIES[speciesIndex];
  }

  inline const char* stageName() const {
    return CyberFlora::STAGES[stageIndex];
  }

  void init() {
    reset();
  }

  void reset() {
    rngState = 0x51F15EEDu;
    time = 0.0f;
    speciesIndex = 0;
    stageIndex = 3;
    moisture = 78.0f;
    sunAngle = -24.0f;
    night = false;
    leafBounce = 0.0f;
    wateringUntil = 0.0f;
    kettleAlpha = 0.0f;
    sunBoost = 0.0f;

    rotY = 0.36f;
    tiltX = 0.27f;
    spinBoost = 0.0f;
    swapAnim = 0.0f;
    hasPrevYaw = false;
    wasTiltWatering = false;

    drops.clear();
    ripples.clear();
    pollen.clear();
    spores.clear();
    petals.clear();

    butterfly = CyberFlora::Butterfly3D{};
    butterfly.angle = 0.55f;
    butterfly.radius = 56.0f;
    butterfly.y = 74.0f;
    butterfly.x = cosf(0.55f) * 56.0f;
    butterfly.z = sinf(0.55f) * 56.0f;
    butterfly.yaw = 0.55f + CyberCanvas::PI_F * 0.5f;
    butterfly.targetRadius = 54.0f;
    butterfly.targetY = 74.0f;
    butterfly.orbitSpeed = 0.62f;

    pollen.reserve(24);
    for (int i = 0; i < 24; i++) {
      float a = randf() * CyberCanvas::TAU;
      float r = 24.0f + randf() * 68.0f;
      pollen.push_back({
        cosf(a) * r,
        -18.0f + randf() * 132.0f,
        sinf(a) * r,
        5.0f + randf() * 7.0f,
        randf() * CyberCanvas::TAU,
        0.8f + randf() * 1.15f,
      });
    }
  }

  void spawnDrop(bool fromKettleSpout = true) {
    if (drops.size() >= 32) return;
    const auto& sp = species();
    float a = randf() * CyberCanvas::TAU;
    float r = 3.0f + randf() * fmaxf(2.0f, sp.dropRadius - 3.0f);
    float targetX = cosf(a) * r;
    float targetZ = sinf(a) * r;
    if (fromKettleSpout) {
      // Pour in a graceful parabolic stream from holographic kettle nozzle (-33, 97, 6) onto the canopy!
      float flightT = 0.85f + randf() * 0.25f;
      float sx = -33.0f + (randf() - 0.5f) * 3.5f;
      float sy = 96.0f + (randf() - 0.5f) * 3.5f;
      float sz = 6.0f + (randf() - 0.5f) * 3.5f;
      drops.push_back({
        sx, sy, sz,
        (targetX - sx) / flightT,
        36.0f + randf() * 24.0f,
        (targetZ - sz) / flightT,
        1.85f + randf() * 1.15f,
        2.6f,
        false
      });
    } else {
      drops.push_back({
        targetX,
        122.0f + randf() * 20.0f,
        targetZ,
        0.0f,
        74.0f + randf() * 36.0f,
        0.0f,
        1.9f + randf() * 1.2f,
        2.6f,
        false
      });
    }
  }

  bool water(float amount = 12.0f) {
    moisture = fminf(100.0f, moisture + amount);
    wateringUntil = time + 1.25f;
    kettleAlpha = fmaxf(kettleAlpha, 0.65f);
    leafBounce = fminf(1.0f, leafBounce + 0.55f);
    for (int i = 0; i < 6; i++) spawnDrop(true);
    if (stageIndex < 3 && moisture >= 65.0f) {
      stageIndex = std::min(3, stageIndex + 1);
    }
    return true;
  }

  bool setSunAngle(float angle) {
    sunAngle = Holo3D::clampf(angle, -42.0f, 42.0f);
    return true;
  }

  bool toggleNight() {
    night = !night;
    return true;
  }

  bool setSpecies(const char* id) {
    if (!id) return false;
    for (int i = 0; i < 4; i++) {
      if (strcmp(CyberFlora::SPECIES[i].id, id) == 0) {
        speciesIndex = i;
        swapAnim = 1.0f;
        leafBounce = fmaxf(leafBounce, 0.45f);
        return true;
      }
    }
    return false;
  }

  bool nextSpecies() {
    int next = (speciesIndex + 1) % 4;
    return setSpecies(CyberFlora::SPECIES[next].id);
  }

  bool cycleStage() {
    stageIndex = (stageIndex + 1) % 4;
    return true;
  }

  void knock() {
    leafBounce = 1.0f;
    spinBoost = fminf(2.0f, spinBoost + 0.9f);
    const auto& sp = species();
    for (int i = 0; i < 12 && petals.size() < 36; i++) {
      float a = randf() * CyberCanvas::TAU;
      float r = 8.0f + randf() * 34.0f;
      petals.push_back({
        cosf(a) * r,
        42.0f + randf() * 54.0f,
        sinf(a) * r,
        (randf() - 0.5f) * 26.0f,
        -(12.0f + randf() * 16.0f),
        (randf() - 0.5f) * 26.0f,
        randf() * CyberCanvas::TAU,
        (randf() - 0.5f) * 4.2f,
        randf() * CyberCanvas::TAU,
        (randf() - 0.5f) * 3.4f,
        2.6f + randf() * 1.5f,
        (i % 2 == 0) ? sp.petal : sp.petalAlt,
      });
    }
    // Release floating bioluminescent spores!
    for (int i = 0; i < 12 && spores.size() < 36; i++) {
      float a = randf() * CyberCanvas::TAU;
      float r = 6.0f + randf() * 30.0f;
      Color sc = (i % 3 == 0) ? Color::fromCss("#7ef9ff")
               : ((i % 3 == 1) ? Color::fromCss(sp.glow) : Color::fromCss("#ffe98a"));
      float life = 2.4f + randf() * 1.6f;
      spores.push_back({
        cosf(a) * r,
        12.0f + randf() * 48.0f,
        sinf(a) * r,
        (randf() - 0.5f) * 18.0f,
        14.0f + randf() * 18.0f,
        (randf() - 0.5f) * 18.0f,
        randf() * CyberCanvas::TAU,
        1.2f + randf() * 1.2f,
        life, life, sc
      });
    }
    butterfly.targetRadius = 46.0f + randf() * 30.0f;
    butterfly.targetY = 58.0f + randf() * 44.0f;
    butterfly.orbitSpeed = (randf() < 0.5f ? 1.0f : -1.0f) * (0.95f + randf() * 0.45f);
  }

  // Required Host Controls:
  void onPrimary() {
    water(12.0f);
    sunBoost = 1.0f;
  }

  void onSecondary() {
    nextSpecies();
  }

  void onKnock() {
    toggleNight();
    knock();
  }
  struct SavedState { uint32_t magic; int speciesIndex, stageIndex; float moisture, sunAngle; bool night; };
  size_t saveState(uint8_t* buf, size_t maxLen) const {
    if (maxLen < sizeof(SavedState)) return 0;
    SavedState s{ 0x464C4F01u, speciesIndex, stageIndex, moisture, sunAngle, night };
    memcpy(buf, &s, sizeof(s));
    return sizeof(s);
  }
  void loadState(const uint8_t* buf, size_t len) {
    if (len < sizeof(SavedState)) return;
    SavedState s{};
    memcpy(&s, buf, sizeof(s));
    if (s.magic != 0x464C4F01u) return;
    speciesIndex = (s.speciesIndex >= 0 && s.speciesIndex < 4) ? s.speciesIndex : 0;
    stageIndex = (s.stageIndex >= 1 && s.stageIndex <= 3) ? s.stageIndex : 3;
    moisture = isfinite(s.moisture) ? Holo3D::clampf(s.moisture, 12.0f, 100.0f) : 78.0f;
    sunAngle = isfinite(s.sunAngle) ? Holo3D::clampf(s.sunAngle, -75.0f, 75.0f) : -24.0f;
    night = s.night;
  }

  void onCommand(const char* cmd, const char* val) {
    if (!cmd) return;
    if (strcmp(cmd, "water") == 0) onPrimary();
    else if (strcmp(cmd, "species") == 0) {
      if (val && *val) setSpecies(val);
      else nextSpecies();
    } else if (strcmp(cmd, "stage") == 0) cycleStage();
    else if (strcmp(cmd, "night") == 0) toggleNight();
    else if (strcmp(cmd, "sun") == 0 && val) setSunAngle(strtof(val, nullptr));
    else if (strcmp(cmd, "reset") == 0) reset();
  }

  const char* step(const HostInput& in) {
    float dt = Holo3D::clampf(in.dt, 0.001f, 0.1f);
    time += dt;
    moisture = fmaxf(12.0f, moisture - dt * 0.08f);
    leafBounce = fmaxf(0.0f, leafBounce - dt * 1.75f);
    spinBoost = fmaxf(0.0f, spinBoost - dt * 1.6f);
    sunBoost = fmaxf(0.0f, sunBoost - dt * 0.62f);

    float prevSwap = swapAnim;
    swapAnim = fmaxf(0.0f, swapAnim - dt / CyberFlora::SWAP_DURATION);
    float swapSpin = CyberCanvas::TAU * (prevSwap * prevSwap - swapAnim * swapAnim);

    constexpr float D2R = CyberCanvas::PI_F / 180.0f;
    float yawDelta = 0.0f;
    if (hasPrevYaw) {
      float dy = in.yawDeg - prevYawDeg;
      if (dy > 180.0f) dy -= 360.0f;
      if (dy < -180.0f) dy += 360.0f;
      if (fabsf(dy) > 0.45f) yawDelta = dy * D2R;
    }
    prevYawDeg = in.yawDeg;
    hasPrevYaw = true;

    bool activeTilt = (fabsf(in.rollDeg) > 6.0f || fabsf(in.pitchDeg) > 6.0f || fabsf(yawDelta) > 0.008f);
    if (activeTilt) {
      float rollRate = (fabsf(in.rollDeg) > 6.0f) ? ((in.rollDeg / 38.0f) * 1.45f) : 0.0f;
      rotY = fmodf(rotY + swapSpin + yawDelta + dt * (0.20f + rollRate + spinBoost * 0.75f), CyberCanvas::TAU);
      if (rotY < 0.0f) rotY += CyberCanvas::TAU;

      float targetTilt = Holo3D::clampf(0.26f + (in.pitchDeg * D2R) * 0.35f, 0.08f, 0.56f);
      tiltX += (targetTilt - tiltX) * (1.0f - expf(-dt * 3.2f));

      float targetSun = Holo3D::clampf(in.rollDeg * 0.85f, -38.0f, 38.0f);
      sunAngle += (targetSun - sunAngle) * (1.0f - expf(-dt * 2.6f));
    } else {
      float baseSpin = 0.38f;
      rotY = fmodf(rotY + swapSpin + dt * (baseSpin + spinBoost * 0.75f), CyberCanvas::TAU);
      if (rotY < 0.0f) rotY += CyberCanvas::TAU;
      tiltX += (0.26f - tiltX) * (1.0f - expf(-dt * 3.0f));
    }

    // Tilt host (rollDeg < -12.5 or pitchDeg > 12.5) pours continuous glowing water droplets from holographic kettle!
    bool tiltWater = (in.rollDeg < -12.5f || in.pitchDeg > 12.5f);
    const char* cue = nullptr;
    if (tiltWater && !wasTiltWatering) cue = "feed";
    wasTiltWatering = tiltWater;

    if (tiltWater) {
      wateringUntil = fmaxf(wateringUntil, time + 0.38f);
      if (drops.size() < 26 && randf() < dt * 14.0f) {
        moisture = fminf(100.0f, moisture + dt * 10.0f);
        leafBounce = fminf(0.85f, leafBounce + 0.14f);
        spawnDrop(true);
        if (stageIndex < 3 && moisture >= 65.0f) {
          stageIndex = std::min(3, stageIndex + 1);
        }
      }
    }

    bool pouring = (time < wateringUntil);
    float targetKettle = pouring ? 1.0f : 0.0f;
    kettleAlpha += (targetKettle - kettleAlpha) * fminf(1.0f, dt * (pouring ? 8.5f : 3.6f));

    // Step physically bouncing water droplets
    const auto& sp = species();
    for (auto& d : drops) {
      d.x += d.vx * dt;
      d.z += d.vz * dt;
      d.vy += 155.0f * dt; // gravity acceleration
      d.y -= d.vy * dt;
      d.life -= dt;

      // Physical bounce off foliage canopy once before splashing into pot surface!
      if (!d.bounced && stageIndex >= 1 && d.y <= 36.0f && d.y >= 12.0f && d.vy > 20.0f) {
        float radial = hypotf(d.x, d.z);
        if (radial <= sp.dropRadius * 1.05f) {
          d.bounced = true;
          d.vy = -d.vy * 0.32f;
          d.vx = d.vx * 0.35f + (randf() - 0.5f) * 32.0f;
          d.vz = d.vz * 0.35f + (randf() - 0.5f) * 32.0f;
          leafBounce = fminf(1.0f, leafBounce + 0.06f);
        }
      }

      if (d.y <= sp.surfaceY && d.life > 0.0f) {
        if (ripples.size() < 20) {
          ripples.push_back({ d.x * 0.7f, d.z * 0.7f, 0.0f, 0.65f });
        }
        d.life = 0.0f;
      }
    }
    drops.erase(std::remove_if(drops.begin(), drops.end(),
                               [](const CyberFlora::WaterDrop& d) { return d.life <= 0.0f; }),
                drops.end());

    for (auto& rp : ripples) rp.age += dt;
    ripples.erase(std::remove_if(ripples.begin(), ripples.end(),
                                 [](const CyberFlora::SurfaceRipple& r) { return r.age >= r.maxAge; }),
                  ripples.end());

    for (auto& p : pollen) {
      p.y += p.vy * dt;
      p.x += sinf(time * 1.4f + p.phase) * 5.5f * dt;
      p.z += cosf(time * 1.2f + p.phase) * 5.5f * dt;
      if (p.y > 118.0f) {
        float a = randf() * CyberCanvas::TAU;
        float r = 22.0f + randf() * 64.0f;
        p.x = cosf(a) * r;
        p.y = -24.0f;
        p.z = sinf(a) * r;
      }
    }

    for (auto& s : spores) {
      s.x += (s.vx + sinf(time * 2.6f + s.phase) * 10.0f) * dt;
      s.y += s.vy * dt;
      s.z += (s.vz + cosf(time * 2.3f + s.phase) * 10.0f) * dt;
      s.life -= dt;
    }
    spores.erase(std::remove_if(spores.begin(), spores.end(),
                                [](const CyberFlora::BioSpore& s) { return s.life <= 0.0f; }),
                 spores.end());

    for (auto& pt : petals) {
      pt.x += (pt.vx + sinf(time * 2.4f + pt.rot) * 11.0f) * dt;
      pt.y += pt.vy * dt;
      pt.z += (pt.vz + cosf(time * 2.1f + pt.tilt) * 11.0f) * dt;
      pt.rot += pt.vrot * dt;
      pt.tilt += pt.vtilt * dt;
      pt.life -= dt;
    }
    petals.erase(std::remove_if(petals.begin(), petals.end(),
                                [](const CyberFlora::FallingPetal& p) { return p.life <= 0.0f || p.y <= -64.0f; }),
                 petals.end());

    // 3D Holographic Butterfly orbital flight
    auto& bf = butterfly;
    bf.phase += dt * 13.5f;
    float dirSign = (bf.orbitSpeed >= 0.0f) ? 1.0f : -1.0f;
    bf.orbitSpeed += (dirSign * 0.58f - bf.orbitSpeed) * fminf(1.0f, dt * 1.1f);
    bf.angle = fmodf(bf.angle + bf.orbitSpeed * dt, CyberCanvas::TAU);
    bf.radius += (bf.targetRadius - bf.radius) * fminf(1.0f, dt * 1.4f);
    bf.y += (bf.targetY + sinf(time * 2.3f) * 11.0f - bf.y) * fminf(1.0f, dt * 1.8f);
    if (fabsf(bf.radius - bf.targetRadius) < 3.0f && randf() < dt * 0.4f) {
      bf.targetRadius = 44.0f + randf() * 28.0f;
      bf.targetY = 52.0f + randf() * 44.0f;
    }
    float nextX = cosf(bf.angle) * bf.radius;
    float nextZ = sinf(bf.angle) * bf.radius;
    bf.vx = (nextX - bf.x) / fmaxf(0.001f, dt);
    bf.vz = (nextZ - bf.z) / fmaxf(0.001f, dt);
    bf.x = nextX;
    bf.z = nextZ;
    bf.yaw = atan2f(bf.vz, bf.vx);
    bf.pitch = cosf(time * 2.3f) * 0.25f;

    return cue;
  }

  // --- Conservatory Backdrop & Sunbeam / Moonlight (batched paths for 50FPS) ---
  void drawBackdrop(Canvas2D& ctx) const {
    ctx.save();
    ctx.strokeStyle = night ? "rgba(64, 148, 178, 0.16)" : "rgba(64, 186, 168, 0.16)";
    ctx.lineWidth = 0.75f;
    ctx.beginPath();
    const float archRadii[2] = { 72.0f, 62.0f };
    for (float r : archRadii) {
      ctx.moveTo(160.0f - r, 212.0f);
      ctx.lineTo(160.0f - r, 96.0f);
      ctx.arc(160.0f, 96.0f, r, CyberCanvas::PI_F, 0.0f, false);
      ctx.lineTo(160.0f + r, 212.0f);
    }
    for (int i = 1; i < 6; i++) {
      float a = CyberCanvas::PI_F + (i * CyberCanvas::PI_F) / 6.0f;
      ctx.moveTo(160.0f + cosf(a) * 62.0f, 96.0f + sinf(a) * 62.0f);
      ctx.lineTo(160.0f + cosf(a) * 72.0f, 96.0f + sinf(a) * 72.0f);
    }
    const float mullions[4] = { 28.0f, 58.0f, 262.0f, 292.0f };
    for (float x : mullions) {
      ctx.moveTo(x, 18.0f);
      ctx.lineTo(x, 212.0f);
    }
    const float rails[4] = { 66.0f, 136.0f, 190.0f, 212.0f };
    for (float y : rails) {
      ctx.moveTo(16.0f, y);
      ctx.lineTo(304.0f, y);
    }
    ctx.stroke();

    // Subtle Holographic Sunbeam inside the conservatory arch (1 crisp beam instead of 3 overlapping gradients)
    if (!night) {
      float sunRad = (sunAngle * CyberCanvas::PI_F) / 180.0f;
      float srcX = 160.0f + sinf(sunRad) * 44.0f;
      float srcY = 30.0f;
      float beamAlpha = 0.07f + 0.14f * sunBoost;
      float x1 = 160.0f - sinf(sunRad) * 24.0f;
      auto g = ctx.createLinearGradient(srcX, srcY, x1, 182.0f);
      g.addColorStop(0.0f, Color(255, 226, 138, (uint8_t)(255.0f * beamAlpha)));
      g.addColorStop(0.65f, Color(110, 240, 198, (uint8_t)(255.0f * beamAlpha * 0.42f)));
      g.addColorStop(1.0f, Color(0, 0, 0, 0));
      ctx.fillStyle = g;
      ctx.beginPath();
      ctx.moveTo(srcX - 12.0f, srcY);
      ctx.lineTo(srcX + 12.0f, srcY);
      ctx.lineTo(x1 + 32.0f, 182.0f);
      ctx.lineTo(x1 - 32.0f, 182.0f);
      ctx.closePath();
      ctx.fill();
      CyberFlora::glowDot(ctx, srcX, srcY, 3.2f + sunBoost * 1.8f, "#ffe89c", 0.48f + 0.42f * sunBoost);
    }

    // Trailing ivy top-left (batched into 1 stroke)
    ctx.strokeStyle = "rgba(82, 228, 180, 0.34)";
    ctx.lineWidth = 0.72f;
    struct VineCfg { float x, len, ph; };
    const VineCfg vines[2] = { {24.0f, 86.0f, 0.3f}, {46.0f, 62.0f, 1.7f} };
    ctx.beginPath();
    for (const auto& vine : vines) {
      float sway = sinf(time * 1.05f + vine.ph) * 2.8f;
      ctx.moveTo(vine.x, 6.0f);
      ctx.lineTo(vine.x + sway * 0.65f, 6.0f + vine.len * 0.5f);
      ctx.lineTo(vine.x + sway * 1.25f, 6.0f + vine.len);
      for (int y = 18; y < (int)(6.0f + vine.len); y += 13) {
        float u = (y - 6.0f) / vine.len;
        float lx = vine.x + sway * u;
        float side = ((y / 13) % 2 == 0) ? 1.0f : -1.0f;
        ctx.moveTo(lx, (float)y);
        ctx.lineTo(lx + side * 4.2f, y - 3.0f);
        ctx.lineTo(lx + side * 8.0f, (float)y);
        ctx.lineTo(lx + side * 4.5f, y + 3.2f);
        ctx.lineTo(lx, (float)y);
      }
    }
    ctx.stroke();

    // Hanging fern frond top-right (batched into 1 stroke)
    ctx.strokeStyle = "rgba(78, 224, 182, 0.32)";
    float fSway = sinf(time * 0.9f + 2.1f) * 2.4f;
    ctx.beginPath();
    ctx.moveTo(300.0f, 8.0f);
    ctx.lineTo(276.0f + fSway * 0.5f, 38.0f);
    ctx.lineTo(256.0f + fSway, 74.0f);
    for (int i = 1; i <= 7; i++) {
      float u = (float)i / 8.0f;
      float fx = Holo3D::lerpf(300.0f, 256.0f + fSway, u);
      float fy = Holo3D::lerpf(8.0f, 74.0f, u);
      float sz = (1.0f - u * 0.52f) * 11.0f;
      ctx.moveTo(fx, fy);
      ctx.lineTo(fx - sz, fy - sz * 0.12f);
      ctx.moveTo(fx, fy);
      ctx.lineTo(fx + sz * 0.35f, fy + sz * 0.85f);
    }
    ctx.stroke();

    // Starry bioluminescent night sky
    if (night) {
      for (int i = 0; i < 16; i++) {
        float sx = (float)((i * 53 + 23) % 300 + 10);
        float sy = (float)((i * 29 + 11) % 72 + 10);
        float tw = 0.22f + 0.35f * (0.5f + 0.5f * sinf(time * 2.2f + i * 1.9f));
        CyberFlora::glowDot(ctx, sx, sy, 0.75f, "#cceeff", tw);
      }
    }
    ctx.restore();
  }

  // --- Fluted 3D Planters for Lotus / Sunflower / Tulip ---
  void drawPlanter(Canvas2D& ctx, Holo3D::DrawQueue& queue, const CyberFlora::FloraCam& cam,
                   const CyberFlora::PlanterSpec& planter) const {
    using namespace CyberFlora;
    float surfaceY = species().surfaceY;
    int segments = planter.sides * planter.subdivisions;

    auto makeRing = [&](float y, float radius, bool fluted) {
      std::vector<ProjPt> out;
      out.reserve(segments + 1);
      for (int i = 0; i <= segments; i++) {
        float a = ((float)i / segments) * TAU;
        float r = fluted ? radius * (1.0f - planter.fluting * cosf(a * planter.sides)) : radius;
        out.push_back(cam.projectPot(r * cosf(a), y, r * sinf(a)));
      }
      return out;
    };

    std::vector<std::vector<ProjPt>> rings;
    rings.reserve(planter.profileCount);
    for (int p = 0; p < planter.profileCount; p++) {
      rings.push_back(makeRing(planter.profile[p].y, planter.profile[p].r, true));
    }

    Holo3D::DrawQueue backQueue;
    Color edgeCol = Color::fromCss(planter.edge);
    Color accentCol = Color::fromCss(planter.accent);

    for (int side = 0; side < planter.sides; side++) {
      int start = side * planter.subdivisions;
      int end = start + planter.subdivisions;
      int middle = (start + end) / 2;
      float angle = ((float)middle / segments) * TAU;
      float facing = cam.dirPotToCam({ cosf(angle), 0.0f, sinf(angle) })[2];
      bool nearSide = (facing >= 0.0f);
      float light = cosf(angle - cam.rotY + 0.55f);

      std::vector<ProjPt> lip(rings[0].begin() + start, rings[0].begin() + end + 1);
      std::vector<ProjPt> r1(rings[1].begin() + start, rings[1].begin() + end + 1);
      const auto& lastRow = rings[planter.profileCount - 1];
      std::vector<ProjPt> foot(lastRow.begin() + start, lastRow.begin() + end + 1);

      std::vector<ProjPt> outline = lip;
      for (int r = 1; r < planter.profileCount - 1; r++) outline.push_back(rings[r][end]);
      for (int k = (int)foot.size() - 1; k >= 0; k--) outline.push_back(foot[k]);
      for (int r = planter.profileCount - 2; r >= 1; r--) outline.push_back(rings[r][start]);

      std::vector<ProjPt> ridge;
      if (planter.subdivisions > 1) {
        ridge.reserve(planter.profileCount);
        for (int r = 0; r < planter.profileCount; r++) ridge.push_back(rings[r][middle]);
      }

      std::vector<ProjPt> band2, band3;
      if (planter.subdivisions == 1 && nearSide && planter.profileCount >= 4) {
        band2.assign(rings[2].begin() + start, rings[2].begin() + end + 1);
        band3.assign(rings[3].begin() + start, rings[3].begin() + end + 1);
      }

      float d = (rings[1][start].d + rings[1][end].d + foot.front().d + foot.back().d) * 0.25f;
      float topA = nearSide ? (planter.opacity * (0.79f + 0.18f * light)) : (planter.opacity * 0.37f);
      Color topCol = Color::fromCss(planter.face, clampf(topA, 0.0f, 1.0f));
      int subs = planter.subdivisions;

      auto drawPanel = [outline = std::move(outline), lip = std::move(lip), r1 = std::move(r1),
                        foot = std::move(foot), ridge = std::move(ridge),
                        band2 = std::move(band2), band3 = std::move(band3),
                        topCol, edgeCol, accentCol, nearSide, light, subs](Canvas2D& c) {
        float yTop = fminf(lip.front().y, lip.back().y);
        float yBot = fmaxf(foot.front().y, foot.back().y);
        auto grad = c.createLinearGradient(0.0f, yTop, 0.0f, fmaxf(yTop + 1.0f, yBot));
        grad.addColorStop(0.0f, topCol);
        grad.addColorStop(1.0f, "#000000");
        Holo3D::fill(c, outline, grad, 1.0f);

        glowStroke(c, edgeCol, nearSide ? 0.85f : 0.55f,
                   [&](Canvas2D& p) { tracePolyline(p, outline, true); }, nearSide ? 0.61f : 0.27f);
        if (subs > 1 && ridge.size() >= 2) {
          glowStroke(c, accentCol, 0.66f,
                     [&](Canvas2D& p) { tracePolyline(p, ridge, false); },
                     nearSide ? (0.48f + 0.16f * light) : 0.20f);
        }
        glowStroke(c, accentCol, nearSide ? 1.25f : 0.80f, [&](Canvas2D& p) {
          tracePolyline(p, lip, false);
          tracePolyline(p, r1, false);
        }, nearSide ? 0.88f : 0.46f);
        if (!band2.empty() && !band3.empty()) {
          glowStroke(c, edgeCol, 0.65f, [&](Canvas2D& p) {
            tracePolyline(p, band2, false);
            tracePolyline(p, band3, false);
          }, 0.64f);
        }
      };

      if (nearSide) queue.push(d, std::move(drawPanel));
      else backQueue.push(d, std::move(drawPanel));
    }

    backQueue.paint(ctx);

    std::vector<ProjPt> surface = makeRing(surfaceY, planter.inside, false);
    if (!surface.empty()) surface.pop_back();
    drawHoloPanel(ctx, surface,
                  planter.isWater ? Color(8, 52, 73, 224) : Color(25, 18, 26, 217),
                  edgeCol, 0.60f, 0.55f, planter.subdivisions > 1);

    if (planter.isWater) {
      for (int i = 0; i < 3; i++) {
        float rad = 15.0f + i * 17.0f + sinf(time * 1.7f - i) * 1.8f;
        auto wr = makeRing(surfaceY + 0.2f, rad, false);
        glowStroke(ctx, "#60ebff", 0.62f, [&](Canvas2D& p) { tracePolyline(p, wr, true); }, 0.46f - i * 0.07f);
      }
      for (const auto& rp : ripples) {
        float prog = rp.age / rp.maxAge;
        float rad = 3.0f + 18.0f * prog;
        std::vector<ProjPt> rpts;
        rpts.reserve(18);
        for (int i = 0; i < 18; i++) {
          float a = ((float)i / 18.0f) * TAU;
          rpts.push_back(cam.projectPot(rp.x + rad * cosf(a), surfaceY + 0.3f, rp.z + rad * sinf(a)));
        }
        glowStroke(ctx, "#b2ffff", 0.85f, [&](Canvas2D& p) { tracePolyline(p, rpts, true); }, (1.0f - prog) * 0.80f);
      }
    }
  }

  // --- Lathe-Revolved Ribbed Glass Terrarium (Orchid) ---
  void drawTerrariumReflection(Canvas2D& ctx, const CyberFlora::FloraCam& cam) const {
    using namespace CyberFlora;
    ProjPt baseCenter = cam.projectPot(0.0f, -56.0f, 0.0f);
    ctx.save();
    auto g = ctx.createRadialGradient(baseCenter.x, baseCenter.y + 3.0f, 3.0f, baseCenter.x, baseCenter.y + 3.0f, 48.0f);
    g.addColorStop(0.0f, "rgba(110, 240, 214, 0.24)");
    g.addColorStop(0.55f, "rgba(255, 212, 128, 0.09)");
    g.addColorStop(1.0f, "rgba(0, 0, 0, 0)");
    ctx.fillStyle = g;
    ctx.beginPath();
    ctx.ellipse(baseCenter.x, baseCenter.y + 3.0f, 46.0f, 9.5f, 0.0f, 0.0f, TAU);
    ctx.fill();

    std::vector<ProjPt> reflRing;
    reflRing.reserve(21);
    for (int i = 0; i <= 20; i++) {
      float a = ((float)i / 20.0f) * TAU;
      reflRing.push_back(cam.projectPot(cosf(a) * 23.0f, -59.0f, sinf(a) * 23.0f));
    }
    glowStroke(ctx, "#68e8cf", 0.65f, [&](Canvas2D& p) { tracePolyline(p, reflRing, true); }, 0.22f);
    ctx.restore();
  }

  void drawTerrariumGlassBody(Canvas2D& ctx, const CyberFlora::FloraCam& cam) const {
    using namespace CyberFlora;
    std::vector<ProjPt> leftEdge, rightEdge;
    leftEdge.reserve(9);
    rightEdge.reserve(9);
    for (int row = 0; row < 9; row++) {
      float y = POT_PROFILE[row][0], r = POT_PROFILE[row][1];
      // 解析圆柱轮廓：直接投影视图空间左右切点，彻底消除旋转时的花盆边缘抖动
      leftEdge.push_back(cam.projectVessel(-r, y, 0.0f));
      rightEdge.push_back(cam.projectVessel( r, y, 0.0f));
    }
    std::vector<ProjPt> outline = leftEdge;
    for (int i = (int)rightEdge.size() - 1; i >= 0; i--) outline.push_back(rightEdge[i]);

    ProjPt center = cam.projectPot(0.0f, -26.0f, 0.0f);
    auto bodyGrad = ctx.createRadialGradient(center.x - 14.0f, center.y - 10.0f, 4.0f, center.x, center.y, 52.0f);
    bodyGrad.addColorStop(0.0f, "rgba(130, 248, 228, 0.14)");
    bodyGrad.addColorStop(0.55f, "rgba(32, 130, 118, 0.11)");
    bodyGrad.addColorStop(0.90f, "rgba(14, 52, 54, 0.22)");
    bodyGrad.addColorStop(1.0f, "rgba(110, 240, 220, 0.24)");
    ctx.beginPath();
    traceSmooth(ctx, outline, true);
    ctx.fillStyle = bodyGrad;
    ctx.fill();
  }

  void drawTerrariumRibsAndRings(Canvas2D& ctx, const CyberFlora::FloraCam& cam, bool isFront) const {
    using namespace CyberFlora;
    struct RingCfg { float y; const char* color; float w, a; };
    const RingCfg ringYs[5] = {
      {   3.0f, "#9efbe8", isFront ? 1.15f : 0.72f, isFront ? 0.90f : 0.36f },
      {   0.4f, "#74ebd4", isFront ? 0.72f : 0.50f, isFront ? 0.56f : 0.22f },
      { -12.0f, "#5be2c6", isFront ? 0.52f : 0.42f, isFront ? 0.32f : 0.14f },
      { -27.5f, "#5ee4ca", isFront ? 0.55f : 0.42f, isFront ? 0.34f : 0.15f },
      { -54.0f, "#86f2dc", isFront ? 0.95f : 0.60f, isFront ? 0.74f : 0.28f },
    };

    for (const auto& ring : ringYs) {
      std::vector<ProjPt> seg;
      auto flush = [&]() {
        if (seg.size() >= 2) {
          glowStroke(ctx, ring.color, ring.w, [&](Canvas2D& p) { tracePolyline(p, seg, false); }, ring.a);
        }
        seg.clear();
      };
      for (int i = 0; i <= RING_SEGS; i++) {
        float theta = ((float)i / RING_SEGS) * TAU;
        float r = flutedRadius(ring.y, theta);
        float px = cosf(theta) * r, pz = sinf(theta) * r;
        bool frontHere = (cam.potRZ(px, pz) >= -1.5f);
        if (frontHere == isFront) seg.push_back(cam.projectPot(px, ring.y, pz));
        else flush();
      }
      flush();
    }

    for (int k = 0; k < RIB_COUNT; k++) {
      float theta = ((float)k / RIB_COUNT) * TAU;
      float midR = flutedRadius(-27.0f, theta);
      float mx = cosf(theta) * midR, mz = sinf(theta) * midR;
      bool frontHere = (cam.potRZ(mx, mz) >= 0.0f);
      if (frontHere != isFront) continue;

      std::vector<ProjPt> pts;
      pts.reserve(7);
      for (int s = 0; s <= 6; s++) {
        float y = lerpf(2.5f, -53.8f, (float)s / 6.0f);
        float r = flutedRadius(y, theta);
        pts.push_back(cam.projectPot(cosf(theta) * r, y, sinf(theta) * r));
      }

      float nx = fabsf(cam.potRX(mx, mz)) / fmaxf(1.0f, midR);
      float fresnel = 0.42f + 0.58f * powf(clampf(nx, 0.0f, 1.0f), 1.4f);
      float alpha = isFront ? lerpf(0.30f, 0.76f, fresnel) : lerpf(0.14f, 0.30f, fresnel);
      float weight = isFront ? lerpf(0.55f, 0.95f, fresnel) : 0.45f;
      const char* col = (fresnel > 0.75f && isFront) ? "#b8fff0" : "#6cead0";
      glowStroke(ctx, col, weight, [&](Canvas2D& p) { tracePolyline(p, pts, false); }, alpha);
    }

    if (isFront) {
      std::vector<ProjPt> leftSheen = {
        cam.projectVessel(-22.0f,  -6.0f, 18.0f),
        cam.projectVessel(-34.0f, -18.0f, 22.0f),
        cam.projectVessel(-35.0f, -33.0f, 21.0f),
        cam.projectVessel(-24.0f, -46.0f, 16.0f),
      };
      glowStroke(ctx, "#e6fffb", 1.45f, [&](Canvas2D& p) { traceSmooth(p, leftSheen, false); }, 0.52f);

      std::vector<ProjPt> rightSheen = {
        cam.projectVessel(23.0f,  -8.0f, 17.0f),
        cam.projectVessel(34.0f, -21.0f, 20.0f),
        cam.projectVessel(32.0f, -36.0f, 19.0f),
        cam.projectVessel(22.0f, -47.0f, 15.0f),
      };
      glowStroke(ctx, "#baf8ef", 0.85f, [&](Canvas2D& p) { traceSmooth(p, rightSheen, false); }, 0.28f);
    }
  }

  void drawTerrariumInterior(Canvas2D& ctx, const CyberFlora::FloraCam& cam) const {
    using namespace CyberFlora;
    float dry = clampf(1.0f - moisture / 75.0f, 0.0f, 1.0f);

    static constexpr float soilProfile[5][2] = {
      {-21.5f, 39.2f}, {-31.5f, 40.5f}, {-41.0f, 36.2f}, {-49.0f, 27.6f}, {-52.8f, 20.0f}
    };
    std::vector<ProjPt> sLeft, sRight;
    for (int row = 0; row < 5; row++) {
      float y = soilProfile[row][0], r = soilProfile[row][1];
      sLeft.push_back(cam.projectVessel(-r, y, 0.0f));
      sRight.push_back(cam.projectVessel( r, y, 0.0f));
    }
    std::vector<ProjPt> soilPoly = sLeft;
    for (int i = (int)sRight.size() - 1; i >= 0; i--) soilPoly.push_back(sRight[i]);

    ProjPt soilTopPt = cam.projectPot(0.0f, -21.0f, 0.0f);
    ProjPt soilBotPt = cam.projectPot(0.0f, -53.0f, 0.0f);
    auto soilGrad = ctx.createLinearGradient(0.0f, soilTopPt.y, 0.0f, soilBotPt.y);
    soilGrad.addColorStop(0.0f, dry > 0.45f ? "rgba(204, 146, 72, 0.34)" : "rgba(48, 170, 114, 0.30)");
    soilGrad.addColorStop(0.45f, "rgba(138, 96, 48, 0.34)");
    soilGrad.addColorStop(1.0f, "rgba(62, 42, 22, 0.46)");
    ctx.beginPath();
    traceSmooth(ctx, soilPoly, true);
    ctx.fillStyle = soilGrad;
    ctx.fill();

    // Undulating 3D golden soil strata band split into far/near
    for (int pass = 0; pass < 2; pass++) {
      bool isFront = (pass == 1);
      std::vector<ProjPt> seg;
      auto flush = [&]() {
        if (seg.size() >= 2) {
          glowStroke(ctx, "#ffd172", isFront ? 1.05f : 0.65f,
                     [&](Canvas2D& p) { tracePolyline(p, seg, false); }, isFront ? 0.78f : 0.25f);
        }
        seg.clear();
      };
      for (int i = 0; i <= 28; i++) {
        float theta = ((float)i / 28.0f) * TAU;
        float yWave = -35.5f + sinf(theta * 3.0f + 0.6f) * 3.4f;
        float r = potRadiusAt(yWave) * 0.92f;
        float px = cosf(theta) * r, pz = sinf(theta) * r;
        if ((cam.potRZ(px, pz) >= 0.0f) == isFront) seg.push_back(cam.projectPot(px, yWave, pz));
        else flush();
      }
      flush();
    }

    // 3D Soil Top Surface Disc
    std::vector<ProjPt> topDisc;
    topDisc.reserve(24);
    for (int i = 0; i < 24; i++) {
      float a = ((float)i / 24.0f) * TAU;
      topDisc.push_back(cam.projectPot(cosf(a) * 38.5f, -21.5f, sinf(a) * 38.5f));
    }
    drawHoloPanel(ctx, topDisc,
                  dry > 0.45f ? Color(196, 144, 68, 87) : Color(54, 178, 122, 82),
                  Color::fromCss(dry > 0.45f ? "#e6b86a" : "#64e8b0"),
                  0.62f, 0.56f, true);

    // Depth-sorted 3D Branching Roots + Shaded 3D Mossy Pebbles + Watering Ripples
    Holo3D::DrawQueue interiorQueue;

    for (const auto& root : ROOTS) {
      std::vector<ProjPt> pts, forkPts;
      constexpr int steps = 6;
      pts.reserve(steps + 1);
      for (int i = 0; i <= steps; i++) {
        float u = (float)i / steps;
        float r = powf(u, 0.85f) * root.spread;
        float twist = root.a + sinf(u * 4.5f + root.a) * 0.24f;
        float y = lerpf(-2.0f, root.depth, u);
        pts.push_back(cam.projectPot(cosf(twist) * r, y, sinf(twist) * r));
        if (u >= root.fork) {
          float fu = (u - root.fork) / (1.0f - root.fork);
          float fa = twist + 0.42f * fu;
          float fr = r + fu * 7.5f;
          float fy = y - fu * 3.5f;
          forkPts.push_back(cam.projectPot(cosf(fa) * fr, fy, sinf(fa) * fr));
        }
      }
      float midD = pts[pts.size() / 2].d;
      interiorQueue.push(midD, [pts = std::move(pts), forkPts = std::move(forkPts), midD](Canvas2D& c) {
        float nearF = clampf((midD + 32.0f) / 64.0f, 0.0f, 1.0f);
        float alpha = lerpf(0.32f, 0.86f, nearF);
        glowStroke(c, "#ffe086", lerpf(0.65f, 1.05f, nearF), [&](Canvas2D& p) { tracePolyline(p, pts, false); }, alpha);
        if (forkPts.size() >= 2) {
          glowStroke(c, "#ffd170", lerpf(0.45f, 0.72f, nearF), [&](Canvas2D& p) { tracePolyline(p, forkPts, false); }, alpha * 0.78f);
        }
      });
    }

    Color pebFill = (dry > 0.5f) ? Color(36, 32, 18, 185) : Color(14, 46, 40, 185);
    Color pebRim  = (dry > 0.5f) ? Color::fromCss("#e0cf84") : Color::fromCss("#7ef2be");
    for (int i = 0; i < 9; i++) {
      float px = PEBBLES[i][0], py = PEBBLES[i][1], pz = PEBBLES[i][2];
      float rx = PEBBLES[i][3], ry = PEBBLES[i][4];
      ProjPt cp = cam.projectPot(px, py, pz);
      float erx = rx * cp.scale;
      float ery = ry * 0.72f * cp.scale;
      interiorQueue.push(cp.d, [cp, erx, ery, pebFill, pebRim](Canvas2D& c) {
        c.beginPath();
        c.ellipse(cp.x, cp.y, erx, ery, 0.0f, 0.0f, TAU);
        c.fillStyle = pebFill;
        c.fill();
        c.strokeStyle = pebRim;
        c.lineWidth = 0.7f;
        c.globalAlpha = 0.62f;
        c.stroke();
        c.globalAlpha = 1.0f;
      });
    }

    for (const auto& rp : ripples) {
      float prog = rp.age / rp.maxAge;
      float rad = 3.0f + prog * 18.0f;
      std::vector<ProjPt> ringPts;
      ringPts.reserve(16);
      for (int i = 0; i < 16; i++) {
        float a = ((float)i / 16.0f) * TAU;
        ringPts.push_back(cam.projectPot(rp.x + cosf(a) * rad, -20.2f, rp.z + sinf(a) * rad));
      }
      ProjPt cPt = cam.projectPot(rp.x, -20.2f, rp.z);
      interiorQueue.push(cPt.d + 4.0f, [ringPts = std::move(ringPts), prog](Canvas2D& c) {
        glowStroke(c, "#8cf6ff", 0.75f, [&](Canvas2D& p) { tracePolyline(p, ringPts, true); }, (1.0f - prog) * 0.75f);
      });
    }

    interiorQueue.paint(ctx);
  }

  // --- 3D Orbiting Holographic Butterfly ---
  void emitButterfly3D(Holo3D::DrawQueue& queue, const CyberFlora::FloraCam& cam) const {
    using namespace CyberFlora;
    const auto& bf = butterfly;
    Vec3 pos = { bf.x, bf.y, bf.z };
    Vec3 dir = vNorm({ cosf(bf.yaw), bf.pitch, sinf(bf.yaw) });
    Basis b = makeBasis(dir, {0, 1, 0});
    float flap = sinf(bf.phase) * 0.92f + 0.18f;

    Vec3 bodyHead = vAdd(pos, vScale(b.f, 4.2f));
    Vec3 bodyTail = vAdd(pos, vScale(b.f, -4.5f));
    ProjPt headP = cam.projectWorld(bodyHead[0], bodyHead[1], bodyHead[2]);
    ProjPt tailP = cam.projectWorld(bodyTail[0], bodyTail[1], bodyTail[2]);
    ProjPt centerP = cam.projectWorld(pos[0], pos[1], pos[2]);

    for (int side = -1; side <= 1; side += 2) {
      float cf = cosf(flap), sf = sinf(flap);
      Vec3 wLat = vAdd(vScale(b.r, side * cf), vScale(b.u, sf));
      auto mapWingPt = [&](float along, float span) -> ProjPt {
        Vec3 p3 = vAdd(pos, vAdd(vScale(b.f, along), vScale(wLat, span)));
        return cam.projectWorld(p3[0], p3[1], p3[2]);
      };

      std::vector<ProjPt> fore = {
        mapWingPt(1.2f, 0.3f), mapWingPt(6.5f, 4.8f), mapWingPt(5.8f, 9.6f),
        mapWingPt(1.4f, 9.0f), mapWingPt(-1.2f, 4.5f), mapWingPt(-0.4f, 0.4f)
      };
      std::vector<ProjPt> hind = {
        mapWingPt(-0.4f, 0.3f), mapWingPt(-1.2f, 5.2f), mapWingPt(-4.8f, 6.4f),
        mapWingPt(-6.6f, 3.6f), mapWingPt(-4.2f, 0.4f)
      };
      ProjPt v1a = mapWingPt(0.8f, 0.6f), v1b = mapWingPt(4.4f, 6.8f);
      ProjPt v2a = mapWingPt(-0.5f, 0.6f), v2b = mapWingPt(-3.8f, 4.6f);
      float wingD = (fore[2].d + hind[2].d) * 0.5f;

      queue.push(wingD, [fore = std::move(fore), hind = std::move(hind), v1a, v1b, v2a, v2b, wingD](Canvas2D& ctx) {
        float nearF = clampf((wingD + 70.0f) / 140.0f, 0.0f, 1.0f);
        drawHoloPanel(ctx, fore, Color(104, 240, 255, 77), Color::fromCss("#7ef6ff"), 0.85f, lerpf(0.58f, 0.96f, nearF), true);
        drawHoloPanel(ctx, hind, Color(130, 200, 255, 61), Color::fromCss("#9ceeff"), 0.72f, lerpf(0.50f, 0.88f, nearF), true);
        glowStroke(ctx, "#d8fbff", 0.45f, [&](Canvas2D& p) {
          p.moveTo(v1a.x, v1a.y); p.lineTo(v1b.x, v1b.y);
          p.moveTo(v2a.x, v2a.y); p.lineTo(v2b.x, v2b.y);
        }, lerpf(0.38f, 0.72f, nearF));
      });
    }

    Vec3 antL = vAdd(bodyHead, vAdd(vScale(b.f, 2.8f), vAdd(vScale(b.r, -1.6f), vScale(b.u, 1.4f))));
    Vec3 antR = vAdd(bodyHead, vAdd(vScale(b.f, 2.8f), vAdd(vScale(b.r,  1.6f), vScale(b.u, 1.4f))));
    ProjPt antLP = cam.projectWorld(antL[0], antL[1], antL[2]);
    ProjPt antRP = cam.projectWorld(antR[0], antR[1], antR[2]);
    queue.push(centerP.d, [headP, tailP, antLP, antRP](Canvas2D& ctx) {
      glowStroke(ctx, "#d4fdff", 1.1f, [&](Canvas2D& p) {
        p.moveTo(tailP.x, tailP.y); p.lineTo(headP.x, headP.y);
      }, 0.95f);
      glowStroke(ctx, "#8ef5ff", 0.5f, [&](Canvas2D& p) {
        p.moveTo(headP.x, headP.y); p.lineTo(antLP.x, antLP.y);
        p.moveTo(headP.x, headP.y); p.lineTo(antRP.x, antRP.y);
      }, 0.78f);
    });
  }

  // --- 3D Pollen, Bioluminescent Spores, Watering Droplets & Knock Petals ---
  void emitParticles3D(Holo3D::DrawQueue& queue, const CyberFlora::FloraCam& cam) const {
    using namespace CyberFlora;
    const auto& sp = species();

    if (swapAnim > 0.0f) {
      float t = 1.0f - swapAnim;
      float alpha = sinf(PI_F * t) * (1.0f - t);
      for (int i = 0; i < 16; i++) {
        float a = i * GOLDEN_ANGLE;
        float radius = 25.0f + t * (47.0f + (i % 4) * 8.0f);
        ProjPt pt = cam.projectWorld(cosf(a) * radius, 19.0f + (i % 9) * 8.0f + t * 23.0f, sinf(a) * radius);
        Color col = Color::fromCss((i % 3 != 0) ? sp.petalAlt : sp.glow);
        bool cross = ((i % 3) == 0);
        queue.push(pt.d, [pt, col, alpha, t, cross](Canvas2D& ctx) {
          glowDot(ctx, pt.x, pt.y, 1.25f * pt.scale, col, alpha);
          if (cross) {
            float r = (2.0f + 3.0f * t) * pt.scale;
            glowStroke(ctx, col, 0.6f, [&](Canvas2D& p) {
              p.moveTo(pt.x - r, pt.y); p.lineTo(pt.x + r, pt.y);
              p.moveTo(pt.x, pt.y - r); p.lineTo(pt.x, pt.y + r);
            }, alpha);
          }
        });
      }
    }

    for (const auto& p : pollen) {
      ProjPt pt = cam.projectWorld(p.x, p.y, p.z);
      float pulse = 0.35f + 0.65f * (0.5f + 0.5f * sinf(time * 2.8f + p.phase));
      Color col = night ? ((p.phase > 3.1f) ? Color(140, 238, 255) : Color(255, 232, 150))
                        : Color(255, 224, 130);
      float sz = p.size * pt.scale;
      queue.push(pt.d, [pt, sz, col, pulse](Canvas2D& ctx) {
        glowDot(ctx, pt.x, pt.y, sz, col, pulse * 0.85f);
      });
    }

    for (const auto& s : spores) {
      ProjPt pt = cam.projectWorld(s.x, s.y, s.z);
      float alpha = clampf(s.life / fmaxf(0.2f, s.maxLife * 0.45f), 0.0f, 1.0f);
      float r = s.size * pt.scale * (0.85f + 0.25f * sinf(time * 5.0f + s.phase));
      Color col = s.color;
      queue.push(pt.d + 1.0f, [pt, r, col, alpha](Canvas2D& ctx) {
        glowDot(ctx, pt.x, pt.y, r, col, alpha * 0.92f);
      });
    }

    for (const auto& d : drops) {
      ProjPt pt = cam.projectWorld(d.x, d.y, d.z);
      float r = d.r * pt.scale;
      queue.push(pt.d + 2.0f, [pt, r](Canvas2D& ctx) {
        auto traceDrop = [&](Canvas2D& p) {
          p.moveTo(pt.x, pt.y - r * 2.1f);
          p.quadraticCurveTo(pt.x + r * 1.05f, pt.y, pt.x, pt.y + r);
          p.quadraticCurveTo(pt.x - r * 1.05f, pt.y, pt.x, pt.y - r * 2.1f);
        };
        ctx.fillStyle = "rgba(114, 240, 255, 0.34)";
        ctx.beginPath();
        traceDrop(ctx);
        ctx.fill();
        glowStroke(ctx, "#7cf2ff", 0.85f, traceDrop, 0.92f);
        glowDot(ctx, pt.x - r * 0.25f, pt.y + r * 0.1f, r * 0.28f, "#e8ffff", 0.90f);
      });
    }

    for (const auto& pk : petals) {
      ProjPt pt = cam.projectWorld(pk.x, pk.y, pk.z);
      float alpha = clampf(pk.life / 1.0f, 0.0f, 1.0f) * 0.86f;
      float rx = 3.8f * pt.scale;
      float ry = fmaxf(0.8f, 2.2f * fabsf(cosf(pk.tilt))) * pt.scale;
      Color col = Color::fromCss(pk.color ? pk.color : sp.petal);
      float rot = pk.rot;
      queue.push(pt.d, [pt, rx, ry, rot, col, alpha](Canvas2D& ctx) {
        ctx.save();
        ctx.translate(pt.x, pt.y);
        ctx.rotate(rot);
        ctx.fillStyle = col.scaleAlpha(0.45f * alpha);
        ctx.beginPath();
        ctx.ellipse(0.0f, 0.0f, rx, ry, 0.0f, 0.0f, TAU);
        ctx.fill();
        glowStroke(ctx, col, 0.72f, [&](Canvas2D& p) {
          p.ellipse(0.0f, 0.0f, rx, ry, 0.0f, 0.0f, TAU);
        }, alpha);
        ctx.restore();
      });
    }
  }

  // --- Main Render Entrypoint ---
  void render(Canvas2D& ctx, const HostInput& in) {
    using namespace CyberFlora;
    ctx.save();
    // Rule 3: Pure #000000 black background FIRST for 45-degree optical prism projection!
    ctx.fillStyle = "#000000";
    ctx.fillRect(0, 0, LCD_W, LCD_H);

    if (in.mirror) {
      ctx.translate(0.0f, (float)LCD_H);
      ctx.scale(1.0f, -1.0f);
    }

    FloraCam cam = FloraCam::make(rotY, tiltX, swapAnim, 0.0f);

    // 1. Conservatory holographic backdrop + 3D Celestial Moon in night mode
    drawBackdrop(ctx);
    if (night) {
      float localHour = in.hour + in.minute / 60.0f + in.second / 3600.0f;
      auto pos = Celestial::getSkyPosition(localHour, (float)LCD_W, 26.0f, 56.0f);
      Celestial::draw3DMoon(ctx, pos.x, pos.y, 11.0f, in.unixSec, "#d8f0ff");
    }

    // 2. Pot / Glass Terrarium + Plant + 3D Kettle + Butterfly + Particles via Holo3D::DrawQueue
    queue.clear();
    const auto& sp = species();
    bool hasPlanter = (sp.planterIdx >= 0);
    FloraCam plantCam = hasPlanter ? cam.withYOffset(sp.surfaceY) : cam;

    if (hasPlanter) {
      drawPlanter(ctx, queue, cam, PLANTERS[sp.planterIdx]);
    } else {
      drawTerrariumReflection(ctx, cam);
      drawTerrariumGlassBody(ctx, cam);
      drawTerrariumRibsAndRings(ctx, cam, false);
      drawTerrariumInterior(ctx, cam);
    }

    float scale = (stageIndex == 1) ? 0.50f : ((stageIndex == 2) ? 0.82f : 1.0f);
    float sway = (sunAngle / 42.0f) * 4.2f + sinf(time * 1.15f) * 0.95f;
    float bounce = sinf(time * 8.0f) * leafBounce * 1.5f;

    if (stageIndex == 0) {
      buildSeed3D(queue, plantCam, time, sp, hasPlanter ? 4.0f : -14.0f);
    } else if (speciesIndex == 1) {
      buildLotus(queue, plantCam, time, stageIndex, night, sp, scale, sway, bounce);
    } else if (speciesIndex == 2) {
      buildSunflower(queue, plantCam, time, stageIndex, night, sunAngle, sp, scale, sway, bounce);
    } else if (speciesIndex == 3) {
      buildTulip(queue, plantCam, time, stageIndex, night, sp, scale, sway, bounce);
    } else {
      buildOrchid(queue, cam, time, stageIndex, night, sp, scale, sway, bounce);
    }

    emitWateringKettle3D(queue, cam, time, kettleAlpha);
    emitButterfly3D(queue, cam);
    emitParticles3D(queue, cam);

    // Front ribbed glass terrarium layer interleaves at depth d = 12.001f (1:1 with flora-render.js!)
    if (!hasPlanter) {
      queue.push(12.001f, [this, cam](Canvas2D& c) {
        drawTerrariumRibsAndRings(c, cam, true);
      });
    }

    queue.paint(ctx);

    // 3. Clean minimal numeric HUD (no Chinese text)
    ctx.setFont("10px monospace");
    ctx.setTextBaseline("middle");

    char leftHud[32];
    snprintf(leftHud, sizeof(leftHud), "%d%%", (int)lroundf(moisture));
    ctx.setTextAlign("left");
    ctx.fillStyle = "rgba(136, 238, 228, 0.85)";
    ctx.fillText(leftHud, 12.0f, 227.0f);

    ctx.setTextAlign("right");
    ctx.fillStyle = "rgba(218, 244, 236, 0.80)";
    ctx.fillText(stageName(), (float)LCD_W - 12.0f, 227.0f);

    ctx.restore();
  }
};
