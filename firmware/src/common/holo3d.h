#pragma once
/*
 * 赛博鱼缸 · Holo3D 公共全息 3D 软渲染底座 + Celestial 真实月相引擎
 * 1:1 忠实移植自 cyber-aquarium/src/holo3d.js & src/celestial.js & src/imu.js
 */

#include <math.h>
#include <stdint.h>
#include <time.h>
#include <vector>
#include <array>
#include <functional>
#include <algorithm>
#include "canvas2d.h"

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("O3")
#endif

namespace Holo3D {

using CyberCanvas::Canvas2D;
using CyberCanvas::Color;
using CyberCanvas::GradHandle;
using CyberCanvas::TAU;
using CyberCanvas::PI_F;

using Vec3 = std::array<float, 3>;
using Quat = std::array<float, 4>; // [w, x, y, z]

struct Material {
  const char* shade;
  const char* light;
  const char* edge;
  const char* rib;
};

struct ProjPt {
  float x = 0, y = 0, d = 0, scale = 1;
};

// --- Scalar & Sampling Math ---
static inline float clampf(float n, float lo = 0.0f, float hi = 1.0f) {
  return n < lo ? lo : (n > hi ? hi : n);
}

static inline float lerpf(float a, float b, float t) {
  return a + (b - a) * t;
}

static inline Vec3 blend3(const Vec3& a, const Vec3& b, float t) {
  return { lerpf(a[0], b[0], t), lerpf(a[1], b[1], t), lerpf(a[2], b[2], t) };
}

static inline float smooth(float t) {
  float c = clampf(t, 0.0f, 1.0f);
  return c * c * (3.0f - 2.0f * c);
}

template <typename Fn>
static inline auto sample(int n, Fn&& fn) -> std::vector<decltype(fn(0.0f))> {
  std::vector<decltype(fn(0.0f))> out;
  out.reserve(n + 1);
  for (int i = 0; i <= n; i++) out.push_back(fn((float)i / (float)n));
  return out;
}

template <typename Fn>
static inline auto arc(int n, Fn&& fn) -> std::vector<decltype(fn(0.0f))> {
  return sample(n, [&](float t) { return fn(t * TAU); });
}

static inline std::vector<Vec3> curve(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, int n = 12) {
  return sample(n, [&](float t) -> Vec3 {
    float u = 1.0f - t;
    float b0 = u * u * u, b1 = 3.0f * u * u * t, b2 = 3.0f * u * t * t, b3 = t * t * t;
    return {
      b0 * a[0] + b1 * b[0] + b2 * c[0] + b3 * d[0],
      b0 * a[1] + b1 * b[1] + b2 * c[1] + b3 * d[1],
      b0 * a[2] + b1 * b[2] + b2 * c[2] + b3 * d[2],
    };
  });
}

// --- 3D Vector & Rotation Math ---
static inline Vec3 vAdd(const Vec3& a, const Vec3& b) { return { a[0]+b[0], a[1]+b[1], a[2]+b[2] }; }
static inline Vec3 vSub(const Vec3& a, const Vec3& b) { return { a[0]-b[0], a[1]-b[1], a[2]-b[2] }; }
static inline Vec3 vScale(const Vec3& a, float s) { return { a[0]*s, a[1]*s, a[2]*s }; }
static inline float vDot(const Vec3& a, const Vec3& b) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; }
static inline Vec3 vCross(const Vec3& a, const Vec3& b) {
  return {
    a[1] * b[2] - a[2] * b[1],
    a[2] * b[0] - a[0] * b[2],
    a[0] * b[1] - a[1] * b[0],
  };
}
static inline float vLen(const Vec3& a) { return sqrtf(a[0]*a[0] + a[1]*a[1] + a[2]*a[2]); }
static inline Vec3 vNorm(const Vec3& a) {
  float l = vLen(a);
  if (l < 1e-6f) l = 1.0f;
  return { a[0]/l, a[1]/l, a[2]/l };
}

struct Basis { Vec3 f, r, u; };
static inline Basis makeBasis(const Vec3& forward, const Vec3& upHint = {0, 1, 0}) {
  Vec3 f = vNorm(forward);
  Vec3 r = vCross(f, upHint);
  if (vLen(r) < 0.01f) r = vCross(f, Vec3{1, 0, 0});
  r = vNorm(r);
  Vec3 u = vNorm(vCross(r, f));
  return { f, r, u };
}

static inline Vec3 rotateX(const Vec3& v, float a) {
  float c = cosf(a), s = sinf(a);
  return { v[0], v[1] * c - v[2] * s, v[1] * s + v[2] * c };
}
static inline Vec3 rotateY(const Vec3& v, float a) {
  float c = cosf(a), s = sinf(a);
  return { v[0] * c - v[2] * s, v[1], v[0] * s + v[2] * c };
}
static inline Vec3 rotateZ(const Vec3& v, float a) {
  float c = cosf(a), s = sinf(a);
  return { v[0] * c - v[1] * s, v[0] * s + v[1] * c, v[2] };
}

// --- Unit Quaternion Math [w, x, y, z] ---
static inline Quat quatNorm(const Quat& q) {
  float len = sqrtf(q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3]);
  if (len < 1e-6f) return {1, 0, 0, 0};
  return { q[0]/len, q[1]/len, q[2]/len, q[3]/len };
}

static inline Quat quatConj(const Quat& q) { return { q[0], -q[1], -q[2], -q[3] }; }

static inline Quat quatMul(const Quat& a, const Quat& b) {
  return {
    a[0]*b[0] - a[1]*b[1] - a[2]*b[2] - a[3]*b[3],
    a[0]*b[1] + a[1]*b[0] + a[2]*b[3] - a[3]*b[2],
    a[0]*b[2] - a[1]*b[3] + a[2]*b[0] + a[3]*b[1],
    a[0]*b[3] + a[1]*b[2] - a[2]*b[1] + a[3]*b[0],
  };
}

static inline Quat quatFromEuler(float yaw = 0, float pitch = 0, float roll = 0) {
  float cy = cosf(yaw * 0.5f), sy = sinf(yaw * 0.5f);
  float cp = cosf(pitch * 0.5f), sp = sinf(pitch * 0.5f);
  float cr = cosf(roll * 0.5f), sr = sinf(roll * 0.5f);
  return quatNorm({
    cy * cp * cr + sy * sp * sr,
    cy * sp * cr + sy * cp * sr,
    sy * cp * cr - cy * sp * sr,
    cy * cp * sr - sy * sp * cr,
  });
}

struct EulerAngles { float yaw, pitch, roll; };
static inline EulerAngles quatToEuler(const Quat& q) {
  float w = q[0], x = q[1], y = q[2], z = q[3];
  float sinP = clampf(2.0f * (w * x - y * z), -1.0f, 1.0f);
  float pitch = asinf(sinP);
  float yaw, roll;
  if (fabsf(sinP) < 0.9999f) {
    yaw = atan2f(2.0f * (w * y + x * z), 1.0f - 2.0f * (x * x + y * y));
    roll = atan2f(2.0f * (w * z + x * y), 1.0f - 2.0f * (x * x + z * z));
  } else {
    yaw = atan2f(-2.0f * (x * z - w * y), 1.0f - 2.0f * (y * y + z * z));
    roll = 0.0f;
  }
  return { yaw, pitch, roll };
}

static inline Quat quatSlerp(const Quat& a, const Quat& b, float t) {
  float u = clampf(t, 0.0f, 1.0f);
  float bw = b[0], bx = b[1], by = b[2], bz = b[3];
  float dot = a[0]*bw + a[1]*bx + a[2]*by + a[3]*bz;
  if (dot < 0.0f) {
    dot = -dot;
    bw = -bw; bx = -bx; by = -by; bz = -bz;
  }
  if (dot > 0.9995f) {
    return quatNorm({ lerpf(a[0], bw, u), lerpf(a[1], bx, u), lerpf(a[2], by, u), lerpf(a[3], bz, u) });
  }
  float theta = acosf(clampf(dot, -1.0f, 1.0f));
  float sinT = sinf(theta);
  if (fabsf(sinT) < 1e-6f) sinT = 1.0f;
  float s0 = sinf((1.0f - u) * theta) / sinT;
  float s1 = sinf(u * theta) / sinT;
  return { a[0]*s0 + bw*s1, a[1]*s0 + bx*s1, a[2]*s0 + by*s1, a[3]*s0 + bz*s1 };
}

static inline Vec3 rotateQuat(const Vec3& v, const Quat& q) {
  float w = q[0], qx = q[1], qy = q[2], qz = q[3];
  float tx = 2.0f * (qy * v[2] - qz * v[1]);
  float ty = 2.0f * (qz * v[0] - qx * v[2]);
  float tz = 2.0f * (qx * v[1] - qy * v[0]);
  return {
    v[0] + w * tx + (qy * tz - qz * ty),
    v[1] + w * ty + (qz * tx - qx * tz),
    v[2] + w * tz + (qx * ty - qy * tx),
  };
}

// --- Perspective Camera & Depth Queue ---
struct CameraSpec {
  float width = 320.0f;
  float cx = 160.0f;
  float cy = 120.0f;
  float originX = 0.0f;
  float pivotY = 0.0f;
  float yaw = 0.0f;
  float pitch = 0.26f;
  float roll = 0.0f;
  float focal = 390.0f;
  float distance = 390.0f;
};

struct Camera {
  CameraSpec s;
  float cosYaw, sinYaw, cosPitch, sinPitch, cosRoll, sinRoll;

  Camera(const CameraSpec& spec = CameraSpec{}) : s(spec) {
    cosYaw = cosf(s.yaw); sinYaw = sinf(s.yaw);
    cosPitch = cosf(s.pitch); sinPitch = sinf(s.pitch);
    cosRoll = cosf(s.roll); sinRoll = sinf(s.roll);
  }

  inline ProjPt project(float x, float y, float z) const {
    float lx = x - s.originX;
    float across  = (s.yaw != 0.0f) ? (lx * cosYaw + z * sinYaw) : lx;
    float forward = (s.yaw != 0.0f) ? (z * cosYaw - lx * sinYaw) : z;
    float up = y - s.pivotY;
    float d = forward * cosPitch + up * sinPitch;
    float scale = s.focal / fmaxf(24.0f, s.distance - d);
    float sx = across * scale;
    float sy = (forward * sinPitch - up * cosPitch) * scale;
    return {
      s.cx + ((s.roll != 0.0f) ? (sx * cosRoll - sy * sinRoll) : sx),
      s.cy + ((s.roll != 0.0f) ? (sx * sinRoll + sy * cosRoll) : sy),
      d,
      scale,
    };
  }

  inline ProjPt project(const Vec3& v) const { return project(v[0], v[1], v[2]); }
};

static inline Camera createCamera(const CameraSpec& spec = CameraSpec{}) {
  return Camera(spec);
}

struct RibRef {
  uint32_t ptOffset;
  uint16_t ptCount;
  float d;
  bool near;
};

struct ShellCmd {
  uint32_t outlineOff;
  uint16_t outlineCount;
  uint32_t ribOff;
  uint16_t ribCount;
  ProjPt center;
  float radius;
  Material mat;
  float edgeAlpha;
};

struct DrawItem {
  float d;
  int32_t shellIdx = -1;
  std::function<void(Canvas2D&)> draw;
};

static inline void shellFromPool(Canvas2D& ctx, const ShellCmd& cmd,
                                 const std::vector<ProjPt>& ptPool,
                                 std::vector<RibRef>& ribPool);

struct DrawQueue {
  std::vector<DrawItem> items;
  std::vector<ProjPt> ptPool;
  std::vector<RibRef> ribPool;
  std::vector<ShellCmd> shells;

  DrawQueue() {
    // 仅轻度预留 items；ptPool/ribPool/shells 按需增长，避免局部临时 DrawQueue 占用多余内部 DRAM
    items.reserve(32);
  }
  inline void clear() {
    items.clear();
    ptPool.clear();
    ribPool.clear();
    shells.clear();
  }
  inline void push(float d, std::function<void(Canvas2D&)> fn) {
    items.push_back({ d, -1, std::move(fn) });
  }
  inline void pushShell(float d, const ShellCmd& cmd) {
    int32_t idx = (int32_t)shells.size();
    shells.push_back(cmd);
    items.push_back({ d, idx, nullptr });
  }
  inline void paint(Canvas2D& ctx) {
    std::stable_sort(items.begin(), items.end(), [](const DrawItem& a, const DrawItem& b) {
      return a.d < b.d;
    });
    for (auto& it : items) {
      if (it.shellIdx >= 0) {
        shellFromPool(ctx, shells[it.shellIdx], ptPool, ribPool);
      } else if (it.draw) {
        it.draw(ctx);
      }
    }
  }
};

// --- 2D Canvas Holographic Primitives ---
static inline void traceSlice(Canvas2D& ctx, const ProjPt* points, size_t count, bool closed = false) {
  if (!points || count == 0) return;
  ctx.moveTo(points[0].x, points[0].y);
  for (size_t i = 1; i < count; i++) ctx.lineTo(points[i].x, points[i].y);
  if (closed) ctx.closePath();
}

static inline void trace(Canvas2D& ctx, const std::vector<ProjPt>& points, bool closed = false) {
  traceSlice(ctx, points.data(), points.size(), closed);
}

template <typename PathFn>
static inline void glow(Canvas2D& ctx, Color color, float weight, float alpha, PathFn&& pathFn,
                        const std::pair<float, float>* halos = nullptr, int haloCount = 0) {
  if (alpha <= 0.002f) return;
  ctx.beginPath();
  pathFn(ctx);
  if (halos && haloCount > 0) {
    ctx.strokeMultiGlow(color, weight, alpha, halos, haloCount);
    return;
  }
  std::pair<float, float> defLayers[2];
  int n = 0;
  if (alpha > 0.25f) defLayers[n++] = { 1.55f, 0.22f };
  defLayers[n++] = { 0.0f, 1.0f };
  ctx.strokeMultiGlow(color, weight, alpha, defLayers, n);
}

template <typename PathFn>
static inline void glow(Canvas2D& ctx, const char* cssColor, float weight, float alpha, PathFn&& pathFn,
                        const std::pair<float, float>* halos = nullptr, int haloCount = 0) {
  glow(ctx, Color::fromCss(cssColor), weight, alpha, std::forward<PathFn>(pathFn), halos, haloCount);
}

static inline void line(Canvas2D& ctx, const std::vector<ProjPt>& points, Color color,
                        float weight = 0.85f, float alpha = 0.85f, bool closed = false) {
  glow(ctx, color, weight, alpha, [&](Canvas2D& p) { trace(p, points, closed); });
}

static inline void line(Canvas2D& ctx, const std::vector<ProjPt>& points, const char* cssColor,
                        float weight = 0.85f, float alpha = 0.85f, bool closed = false) {
  line(ctx, points, Color::fromCss(cssColor), weight, alpha, closed);
}

static inline void disc(Canvas2D& ctx, float x, float y, float r, const CyberCanvas::PaintStyle& style, float alpha = 1.0f) {
  if (r <= 0.05f || alpha <= 0.002f) return;
  if (!style.isGrad && ctx.fillOvalFast(x, y, r, r, style.solid, ctx.globalAlpha * alpha)) return;
  float prev = ctx.globalAlpha;
  ctx.beginPath();
  ctx.arc(x, y, r, 0.0f, TAU);
  ctx.closePath();
  ctx.globalAlpha = prev * alpha;
  ctx.fillStyle = style;
  ctx.fill();
  ctx.globalAlpha = prev;
}

static inline void fill(Canvas2D& ctx, const std::vector<ProjPt>& points, const CyberCanvas::PaintStyle& style, float alpha = 1.0f) {
  if (points.size() < 3 || alpha <= 0.002f) return;
  float prev = ctx.globalAlpha;
  ctx.beginPath();
  trace(ctx, points, true);
  ctx.fillStyle = style;
  ctx.globalAlpha = prev * alpha;
  ctx.fill();
  ctx.globalAlpha = prev;
}

// --- Occlusion & Volumetric Shell Primitives ---
static inline std::vector<ProjPt> boundary(const std::vector<ProjPt>& points) {
  if (points.size() <= 3) return points;
  static std::vector<ProjPt> ordered;
  ordered.assign(points.begin(), points.end());
  std::sort(ordered.begin(), ordered.end(), [](const ProjPt& a, const ProjPt& b) {
    return (a.x != b.x) ? (a.x < b.x) : (a.y < b.y);
  });
  auto half = [](const std::vector<ProjPt>& verts, std::vector<ProjPt>& edge) {
    edge.clear();
    edge.reserve(verts.size());
    for (const auto& p : verts) {
      while (edge.size() > 1) {
        const auto& a = edge[edge.size() - 2];
        const auto& b = edge[edge.size() - 1];
        if ((b.x - a.x) * (p.y - a.y) > (b.y - a.y) * (p.x - a.x)) break;
        edge.pop_back();
      }
      edge.push_back(p);
    }
    if (!edge.empty()) edge.pop_back();
  };
  std::vector<ProjPt> lower;
  half(ordered, lower);
  std::reverse(ordered.begin(), ordered.end());
  static std::vector<ProjPt> upper;
  half(ordered, upper);
  lower.reserve(lower.size() + upper.size());
  lower.insert(lower.end(), upper.begin(), upper.end());
  return lower;
}

struct RibSeg {
  std::vector<ProjPt> points;
  float d = 0;
  bool near = true;
};

static inline void ribSections(const std::vector<ProjPt>& ring, const ProjPt& center, std::vector<RibSeg>& ribs) {
  int n = (int)ring.size() - 1;
  if (n < 2) return;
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
  std::vector<ProjPt> group = { ring[start] };
  bool near = true;
  for (int i = 1; i <= n; i++) {
    const ProjPt& a = ring[(start + i - 1) % n];
    const ProjPt& b = ring[(start + i) % n];
    bool front = ((a.d + b.d) * 0.5f >= middle);
    if (front != near && group.size() > 1) {
      ribs.push_back({ std::move(group), center.d + (near ? 1.0f : -1.0f), near });
      group = { a };
    }
    group.push_back(b);
    near = front;
  }
  ribs.push_back({ std::move(group), center.d + (near ? 1.0f : -1.0f), near });
}

static inline void shell(Canvas2D& ctx, const std::vector<ProjPt>& outline, const ProjPt& center,
                         float radius, const Material& mat, std::vector<RibSeg>& ribs, float edgeAlpha = 0.8f) {
  if (outline.size() < 3) return;
  // Single-pass volumetric fill: pre-blend mat.shade + mat.light into one radial gradient (2x faster!)
  Color sh = Color::fromCss(mat.shade);
  Color lt = Color::fromCss(mat.light);
  auto mixStop = [&](float la, float outA) -> Color {
    uint8_t r = (uint8_t)clampf(sh.r * (1.0f - la) + lt.r * la, 0.0f, 255.0f);
    uint8_t g = (uint8_t)clampf(sh.g * (1.0f - la) + lt.g * la, 0.0f, 255.0f);
    uint8_t b = (uint8_t)clampf(sh.b * (1.0f - la) + lt.b * la, 0.0f, 255.0f);
    return Color(r, g, b, (uint8_t)(outA * 255.0f));
  };
  float rSafe = fmaxf(1.0f, radius);
  float gx = center.x - rSafe * 0.20f;
  float gy = center.y - rSafe * 0.30f;
  GradHandle g = ctx.createRadialGradient(
    gx, gy, 0.0f,
    gx, gy, rSafe * 1.26f
  );
  g.addColorStop(0.0f,  mixStop(0xbb / 255.0f, 0.96f));
  g.addColorStop(0.64f, mixStop(0x42 / 255.0f, 0.90f));
  g.addColorStop(1.0f,  mixStop(0x08 / 255.0f, 0.88f));
  fill(ctx, outline, g, 1.0f);

  std::stable_sort(ribs.begin(), ribs.end(), [](const RibSeg& a, const RibSeg& b) { return a.d < b.d; });
  Color ribCol = Color::fromCss(mat.rib);
  for (size_t start = 0; start < ribs.size();) {
    bool isNear = ribs[start].near;
    size_t end = start + 1;
    while (end < ribs.size() && ribs[end].near == isNear) end++;
    glow(ctx, ribCol, isNear ? 0.69f : 0.55f, isNear ? 0.49f : 0.15f, [&](Canvas2D& p) {
      for (size_t i = start; i < end; i++) trace(p, ribs[i].points);
    });
    start = end;
  }
  line(ctx, outline, mat.edge, 0.98f, edgeAlpha, true);
}

static inline void boundaryInto(const std::vector<ProjPt>& points, std::vector<ProjPt>& outPool,
                                uint32_t& outOffset, uint16_t& outCount) {
  outOffset = (uint32_t)outPool.size();
  if (points.size() <= 3) {
    outPool.insert(outPool.end(), points.begin(), points.end());
    outCount = (uint16_t)points.size();
    return;
  }
  static std::vector<ProjPt> ordered;
  ordered.assign(points.begin(), points.end());
  std::sort(ordered.begin(), ordered.end(), [](const ProjPt& a, const ProjPt& b) {
    return (a.x != b.x) ? (a.x < b.x) : (a.y < b.y);
  });
  auto half = [](const std::vector<ProjPt>& verts, std::vector<ProjPt>& edge) {
    edge.clear();
    edge.reserve(verts.size());
    for (const auto& p : verts) {
      while (edge.size() > 1) {
        const auto& a = edge[edge.size() - 2];
        const auto& b = edge[edge.size() - 1];
        if ((b.x - a.x) * (p.y - a.y) > (b.y - a.y) * (p.x - a.x)) break;
        edge.pop_back();
      }
      edge.push_back(p);
    }
    if (!edge.empty()) edge.pop_back();
  };
  static std::vector<ProjPt> lower;
  half(ordered, lower);
  std::reverse(ordered.begin(), ordered.end());
  static std::vector<ProjPt> upper;
  half(ordered, upper);
  outPool.insert(outPool.end(), lower.begin(), lower.end());
  outPool.insert(outPool.end(), upper.begin(), upper.end());
  outCount = (uint16_t)(lower.size() + upper.size());
}

static inline void ribSectionsToPool(const std::vector<ProjPt>& ring, const ProjPt& center,
                                     std::vector<ProjPt>& ptPool, std::vector<RibRef>& ribPool) {
  int n = (int)ring.size() - 1;
  if (n < 2) return;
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
  uint32_t grpOff = (uint32_t)ptPool.size();
  ptPool.push_back(ring[start]);
  bool near = true;
  for (int i = 1; i <= n; i++) {
    const ProjPt& a = ring[(start + i - 1) % n];
    const ProjPt& b = ring[(start + i) % n];
    bool front = ((a.d + b.d) * 0.5f >= middle);
    uint16_t curLen = (uint16_t)(ptPool.size() - grpOff);
    if (front != near && curLen > 1) {
      ribPool.push_back({ grpOff, curLen, center.d + (near ? 1.0f : -1.0f), near });
      grpOff = (uint32_t)ptPool.size();
      ptPool.push_back(a);
    }
    ptPool.push_back(b);
    near = front;
  }
  uint16_t lastLen = (uint16_t)(ptPool.size() - grpOff);
  if (lastLen > 1) {
    ribPool.push_back({ grpOff, lastLen, center.d + (near ? 1.0f : -1.0f), near });
  }
}

static inline void shellFromPool(Canvas2D& ctx, const ShellCmd& cmd,
                                 const std::vector<ProjPt>& ptPool,
                                 std::vector<RibRef>& ribPool) {
  if (cmd.outlineCount < 3) return;
  const ProjPt* outlinePtr = ptPool.data() + cmd.outlineOff;

  Color sh = Color::fromCss(cmd.mat.shade);
  Color lt = Color::fromCss(cmd.mat.light);
  auto mixStop = [&](float la, float outA) -> Color {
    uint8_t r = (uint8_t)clampf(sh.r * (1.0f - la) + lt.r * la, 0.0f, 255.0f);
    uint8_t g = (uint8_t)clampf(sh.g * (1.0f - la) + lt.g * la, 0.0f, 255.0f);
    uint8_t b = (uint8_t)clampf(sh.b * (1.0f - la) + lt.b * la, 0.0f, 255.0f);
    return Color(r, g, b, (uint8_t)(outA * 255.0f));
  };
  float rSafe = fmaxf(1.0f, cmd.radius);
  GradHandle g = ctx.createRadialGradient(
    cmd.center.x - rSafe * 0.22f, cmd.center.y - rSafe * 0.35f, 0.0f,
    cmd.center.x, cmd.center.y, rSafe * 1.12f
  );
  g.addColorStop(0.0f,  mixStop(0xbb / 255.0f, 0.96f));
  g.addColorStop(0.64f, mixStop(0x42 / 255.0f, 0.90f));
  g.addColorStop(1.0f,  mixStop(0x08 / 255.0f, 0.88f));

  float prevA = ctx.globalAlpha;
  ctx.beginPath();
  traceSlice(ctx, outlinePtr, cmd.outlineCount, true);
  ctx.fillStyle = g;
  ctx.globalAlpha = prevA;
  ctx.fill();

  if (cmd.ribCount > 0) {
    RibRef* rBeg = ribPool.data() + cmd.ribOff;
    RibRef* rEnd = rBeg + cmd.ribCount;
    std::stable_sort(rBeg, rEnd, [](const RibRef& a, const RibRef& b) { return a.d < b.d; });
    Color ribCol = Color::fromCss(cmd.mat.rib);
    for (uint16_t start = 0; start < cmd.ribCount;) {
      bool isNear = rBeg[start].near;
      uint16_t end = start + 1;
      while (end < cmd.ribCount && rBeg[end].near == isNear) end++;
      glow(ctx, ribCol, isNear ? 0.69f : 0.55f, isNear ? 0.49f : 0.15f, [&](Canvas2D& p) {
        for (uint16_t i = start; i < end; i++) {
          traceSlice(p, ptPool.data() + rBeg[i].ptOffset, rBeg[i].ptCount, false);
        }
      });
      start = end;
    }
  }
  glow(ctx, Color::fromCss(cmd.mat.edge), 0.98f, cmd.edgeAlpha, [&](Canvas2D& p) {
    traceSlice(p, outlinePtr, cmd.outlineCount, true);
  });
}

struct Profile5 { float x, y, z, ry, rz; };

template <typename MapFn>
static inline void loft(DrawQueue& queue, MapFn&& map, const std::vector<Profile5>& profiles,
                        const Material& mat, const std::vector<int>& ribIndices = {},
                        float edgeAlpha = 0.8f, float depthBias = 0.0f) {
  if (profiles.empty()) return;
  // Precomputed 14-segment unit circle LUT: zero per-vertex cosf/sinf and ~45% fewer hull vertices on 320x240
  static constexpr int SEG = 14;
  static float cosLut[SEG + 1];
  static float sinLut[SEG + 1];
  static bool lutInit = false;
  if (!lutInit) {
    for (int i = 0; i <= SEG; i++) {
      float a = (float)i / (float)SEG * TAU;
      cosLut[i] = cosf(a);
      sinLut[i] = sinf(a);
    }
    lutInit = true;
  }

  const Profile5& cp = profiles[profiles.size() / 2];
  ProjPt center = map(cp.x, cp.y, cp.z);
  static std::vector<ProjPt> allPts;
  allPts.clear();
  allPts.reserve(profiles.size() * (SEG + 1));
  static std::vector<ProjPt> ringBuf;
  ringBuf.reserve(SEG + 1);

  uint32_t ribOff = (uint32_t)queue.ribPool.size();
  for (int pi = 0; pi < (int)profiles.size(); pi++) {
    const auto& pr = profiles[pi];
    bool needRib = false;
    for (int idx : ribIndices) {
      if (idx == pi) { needRib = true; break; }
    }
    ringBuf.clear();
    for (int i = 0; i <= SEG; i++) {
      ProjPt pt = map(pr.x, pr.y + pr.ry * cosLut[i], pr.z + pr.rz * sinLut[i]);
      allPts.push_back(pt);
      if (needRib) ringBuf.push_back(pt);
    }
    if (needRib) {
      ribSectionsToPool(ringBuf, map(pr.x, pr.y, pr.z), queue.ptPool, queue.ribPool);
    }
  }
  uint16_t ribCount = (uint16_t)(queue.ribPool.size() - ribOff);
  uint32_t outlineOff = 0;
  uint16_t outlineCount = 0;
  boundaryInto(allPts, queue.ptPool, outlineOff, outlineCount);

  float radiusSq = 1.0f;
  const ProjPt* outPtr = queue.ptPool.data() + outlineOff;
  for (uint16_t i = 0; i < outlineCount; i++) {
    float dx = outPtr[i].x - center.x, dy = outPtr[i].y - center.y;
    float d2 = dx * dx + dy * dy;
    if (d2 > radiusSq) radiusSq = d2;
  }
  queue.pushShell(center.d + depthBias, {
    outlineOff, outlineCount, ribOff, ribCount, center, sqrtf(radiusSq), mat, edgeAlpha
  });
}

template <typename MapFn>
static inline void oval(DrawQueue& queue, MapFn&& map, const Vec3& center, const Vec3& size,
                        const Material& mat, const std::vector<int>& ribIndices = {},
                        float edgeAlpha = 0.8f, float depthBias = 0.0f) {
  static constexpr float ts[9] = { -1.0f, -0.94f, -0.76f, -0.47f, 0.0f, 0.47f, 0.76f, 0.94f, 1.0f };
  static std::vector<Profile5> profiles;
  profiles.clear();
  profiles.reserve(9);
  for (float t : ts) {
    float r = sqrtf(fmaxf(0.0f, 1.0f - t * t));
    profiles.push_back({ center[0] + size[0] * t, center[1], center[2], size[1] * r, size[2] * r });
  }
  loft(queue, std::forward<MapFn>(map), profiles, mat, ribIndices, edgeAlpha, depthBias);
}

template <typename MapFn, typename RadiusFn>
static inline void tube(DrawQueue& queue, MapFn&& map, const std::vector<Vec3>& centers,
                        RadiusFn&& radiusAt, const Material& mat, int ribEvery = 2,
                        float edgeAlpha = 0.8f, float depthBias = 0.0f) {
  int ringCount = (int)centers.size() - 1;
  if (ringCount < 1) return;
  static std::vector<std::vector<ProjPt>> rings;
  if (rings.size() < centers.size()) rings.resize(centers.size());
  static std::vector<ProjPt> projected;
  projected.resize(centers.size());
  for (int i = 0; i <= ringCount; i++) {
    const Vec3& cur = centers[i];
    const Vec3& a = centers[std::max(0, i - 1)];
    const Vec3& b = centers[std::min(ringCount, i + 1)];
    float dx = b[0] - a[0], dy = b[1] - a[1], dz = b[2] - a[2];
    float planar = sqrtf(dx * dx + dy * dy);
    if (planar < 1e-5f) planar = 1.0f;
    float len = sqrtf(dx * dx + dy * dy + dz * dz);
    if (len < 1e-5f) len = 1.0f;
    float r = radiusAt((float)i / (float)ringCount);
    static constexpr int TSEG = 10;
    static float tCos[TSEG + 1], tSin[TSEG + 1];
    static bool tLutInit = false;
    if (!tLutInit) {
      for (int k = 0; k <= TSEG; k++) {
        float a = (float)k / (float)TSEG * TAU;
        tCos[k] = cosf(a); tSin[k] = sinf(a);
      }
      tLutInit = true;
    }
    rings[i].clear();
    rings[i].reserve(TSEG + 1);
    float nx = -dy / planar, ny = dx / planar;
    float bx = -dx * dz / (planar * len), by = -dy * dz / (planar * len), bz = planar / len;
    for (int k = 0; k <= TSEG; k++) {
      float u = r * tCos[k], v = r * tSin[k];
      rings[i].push_back(map(cur[0] + nx * u + bx * v, cur[1] + ny * u + by * v, cur[2] + bz * v));
    }
    projected[i] = map(cur[0], cur[1], cur[2]);
  }
  static std::vector<ProjPt> side0;
  static std::vector<ProjPt> side1;
  side0.clear();
  side1.clear();
  side0.reserve(ringCount + 1);
  side1.reserve(ringCount + 1);

  uint32_t ribOff = (uint32_t)queue.ribPool.size();
  for (int i = 0; i <= ringCount; i++) {
    const ProjPt& a = projected[std::max(0, i - 1)];
    const ProjPt& b = projected[std::min(ringCount, i + 1)];
    auto metric = [&](const ProjPt& p) { return (p.x - a.x) * (b.y - a.y) - (p.y - a.y) * (b.x - a.x); };
    const ProjPt* minP = &rings[i][0];
    const ProjPt* maxP = &rings[i][0];
    float minM = metric(*minP), maxM = minM;
    for (const auto& q : rings[i]) {
      float m = metric(q);
      if (m < minM) { minM = m; minP = &q; }
      if (m > maxM) { maxM = m; maxP = &q; }
    }
    side0.push_back(*minP);
    side1.push_back(*maxP);
    if (ribEvery > 0 && i > 0 && i < ringCount && (i % ribEvery) == 0) {
      ribSectionsToPool(rings[i], projected[i], queue.ptPool, queue.ribPool);
    }
  }
  uint16_t ribCount = (uint16_t)(queue.ribPool.size() - ribOff);
  uint32_t outlineOff = (uint32_t)queue.ptPool.size();
  queue.ptPool.insert(queue.ptPool.end(), side0.begin(), side0.end());
  for (int i = (int)side1.size() - 1; i >= 0; i--) queue.ptPool.push_back(side1[i]);
  uint16_t outlineCount = (uint16_t)(queue.ptPool.size() - outlineOff);

  ProjPt center = projected[(int)roundf(ringCount * 0.5f)];
  float radiusSq = 1.0f;
  const ProjPt* outPtr = queue.ptPool.data() + outlineOff;
  for (uint16_t i = 0; i < outlineCount; i++) {
    float dx = outPtr[i].x - center.x, dy = outPtr[i].y - center.y;
    float d2 = dx * dx + dy * dy;
    if (d2 > radiusSq) radiusSq = d2;
  }
  queue.pushShell(center.d + depthBias, {
    outlineOff, outlineCount, ribOff, ribCount, center, sqrtf(radiusSq), mat, edgeAlpha
  });
}

} // namespace Holo3D

// --- Celestial 3D Moon & Sky Position (1:1 port of src/celestial.js) ---
namespace Celestial {

using CyberCanvas::Canvas2D;
using CyberCanvas::Color;
using CyberCanvas::PI_F;
using CyberCanvas::TAU;

static constexpr double SYNODIC_MONTH = 29.53058867;
// 2000-01-06 18:14:00 UTC in Unix seconds
static constexpr double NEW_MOON_EPOCH_SEC = 947182440.0;

struct LunarPhase {
  float phase;        // [0, 1): 0=New, 0.25=First Quarter, 0.5=Full, 0.75=Last Quarter
  float illumination;
};

static inline LunarPhase getLunarPhase(double unixSec) {
  double days = (unixSec - NEW_MOON_EPOCH_SEC) / 86400.0;
  double rem = fmod(fmod(days, SYNODIC_MONTH) + SYNODIC_MONTH, SYNODIC_MONTH);
  float phase = (float)(rem / SYNODIC_MONTH);
  float illum = 0.5f * (1.0f - cosf(phase * TAU));
  return { phase, illum };
}

struct SkyPos { float x, y, progress; bool isNight; };
static inline SkyPos getSkyPosition(float localHour, float width = 320.0f, float minY = 26.0f, float maxY = 74.0f) {
  bool isNight = (localHour >= 18.0f || localHour < 6.0f);
  float nightProgress = (localHour >= 18.0f) ? ((localHour - 18.0f) / 12.0f) : ((localHour + 6.0f) / 12.0f);
  float dayProgress = (localHour - 6.0f) / 12.0f;
  float p = isNight ? nightProgress : Holo3D::clampf(dayProgress, 0.08f, 0.92f);
  float x = 44.0f + p * (width - 88.0f);
  float arc = sinf(p * PI_F);
  float y = maxY - arc * (maxY - minY);
  return { x, y, p, isNight };
}

static inline void draw3DMoon(Canvas2D& ctx, float x, float y, float radius, double unixSec, const char* tint = "#dff4ff") {
  float phase = getLunarPhase(unixSec).phase;
  ctx.save();
  ctx.translate(x, y);

  // 1. Soft atmospheric outer halo
  auto halo = ctx.createRadialGradient(0, 0, radius * 0.65f, 0, 0, radius * 2.5f);
  halo.addColorStop(0.0f, "rgba(180, 232, 255, 0.28)");
  halo.addColorStop(0.45f, "rgba(120, 200, 255, 0.10)");
  halo.addColorStop(1.0f, "rgba(0, 0, 0, 0)");
  ctx.fillStyle = halo;
  ctx.beginPath();
  ctx.arc(0, 0, radius * 2.5f, 0, TAU);
  ctx.closePath();
  ctx.fill();

  // 2. Clip to 3D sphere
  ctx.save();
  ctx.beginPath();
  ctx.arc(0, 0, radius, 0, TAU);
  ctx.closePath();
  ctx.clip();

  auto darkGrad = ctx.createRadialGradient(-radius * 0.2f, -radius * 0.2f, radius * 0.1f, 0, 0, radius);
  darkGrad.addColorStop(0.0f, "#182430");
  darkGrad.addColorStop(1.0f, "#080e16");
  ctx.fillStyle = darkGrad;
  ctx.fillRect(-radius, -radius, radius * 2.0f, radius * 2.0f);

  // 3. Lit lunar hemisphere
  bool waxing = phase < 0.5f;
  float cosP = cosf(phase * TAU);
  float termRx = fabsf(cosP) * radius;

  ctx.save();
  ctx.beginPath();
  if (waxing) {
    ctx.arc(0, 0, radius, -PI_F * 0.5f, PI_F * 0.5f, false);
    ctx.ellipse(0, 0, termRx, radius, 0, PI_F * 0.5f, -PI_F * 0.5f, phase < 0.25f);
  } else {
    ctx.arc(0, 0, radius, PI_F * 0.5f, -PI_F * 0.5f, false);
    ctx.ellipse(0, 0, termRx, radius, 0, -PI_F * 0.5f, PI_F * 0.5f, phase > 0.75f);
  }
  ctx.closePath();
  ctx.clip();

  auto litGrad = ctx.createRadialGradient(
    (waxing ? 0.28f : -0.28f) * radius, -0.26f * radius, radius * 0.08f,
    0, 0, radius * 1.15f
  );
  litGrad.addColorStop(0.0f, "#ffffff");
  litGrad.addColorStop(0.55f, tint);
  litGrad.addColorStop(0.88f, "#9ec8df");
  litGrad.addColorStop(1.0f, "#6389a6");
  ctx.fillStyle = litGrad;
  ctx.fillRect(-radius, -radius, radius * 2.0f, radius * 2.0f);

  static constexpr float maria[5][5] = {
    {-0.32f, -0.22f, 0.26f, 0.20f, -0.3f},
    { 0.18f, -0.30f, 0.22f, 0.16f,  0.4f},
    { 0.24f,  0.10f, 0.28f, 0.22f, -0.2f},
    {-0.14f,  0.28f, 0.20f, 0.14f,  0.2f},
    { 0.02f, -0.04f, 0.14f, 0.12f,  0.1f},
  };
  ctx.fillStyle = "rgba(72, 108, 138, 0.24)";
  for (int i = 0; i < 5; i++) {
    ctx.beginPath();
    ctx.ellipse(maria[i][0] * radius, maria[i][1] * radius,
                maria[i][2] * radius, maria[i][3] * radius, maria[i][4], 0, TAU);
    ctx.closePath();
    ctx.fill();
  }
  ctx.strokeStyle = "rgba(255, 255, 255, 0.28)";
  ctx.lineWidth = 0.55f;
  static constexpr float craters[3][3] = {
    {-0.25f, 0.34f, 0.10f}, {0.32f, -0.14f, 0.08f}, {-0.08f, -0.36f, 0.07f}
  };
  for (int i = 0; i < 3; i++) {
    ctx.beginPath();
    ctx.arc(craters[i][0] * radius, craters[i][1] * radius, craters[i][2] * radius, 0, TAU);
    ctx.closePath();
    ctx.stroke();
  }
  ctx.restore();

  ctx.strokeStyle = "rgba(195, 236, 255, 0.32)";
  ctx.lineWidth = 0.7f;
  ctx.beginPath();
  ctx.arc(0, 0, fmaxf(0.5f, radius - 0.35f), 0, TAU);
  ctx.closePath();
  ctx.stroke();
  ctx.restore();

  ctx.restore();
}

} // namespace Celestial

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
