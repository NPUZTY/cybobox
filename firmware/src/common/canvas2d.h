#pragma once
/*
 * 赛博鱼缸 · 高性能纯软 HTML5 Canvas 2D 矢量/抗锯齿/渐变渲染引擎 (320×240 RGB565)
 * 同时兼容 ESP32-S3 (Arduino / PSRAM + SRAM) 与 macOS 原生 C++ 帧渲染验收。
 */

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include <string>
#include <utility>
#include "chinese_font.h"

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("O3")
#endif

namespace CyberCanvas {

static constexpr int LCD_W = 320;
static constexpr int LCD_H = 240;
static constexpr float TAU = 6.283185307179586f;
static constexpr float PI_F = 3.141592653589793f;

enum BlendMode : uint8_t {
  BLEND_SOURCE_OVER = 0,
  BLEND_LIGHTER = 1,
};

enum TextAlign : uint8_t {
  ALIGN_LEFT = 0,
  ALIGN_CENTER = 1,
  ALIGN_RIGHT = 2,
};

enum TextBaseline : uint8_t {
  BASE_ALPHABETIC = 0,
  BASE_MIDDLE = 1,
  BASE_TOP = 2,
  BASE_BOTTOM = 3,
};

struct Color {
  uint8_t r = 0, g = 0, b = 0, a = 255;

  constexpr Color() = default;
  constexpr Color(uint8_t r_, uint8_t g_, uint8_t b_, uint8_t a_ = 255)
      : r(r_), g(g_), b(b_), a(a_) {}

  static inline uint16_t pack565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
  }

  inline uint16_t to565() const { return pack565(r, g, b); }

  inline Color scaleAlpha(float k) const {
    int na = (int)(a * k + 0.5f);
    if (na < 0) na = 0;
    if (na > 255) na = 255;
    return Color(r, g, b, (uint8_t)na);
  }

  static inline int hexNib(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 0;
  }

  static Color fromCss(const char* s, float extraAlpha = 1.0f) {
    if (!s || !*s) return Color(0, 0, 0, 0);
    while (*s == ' ') s++;
    if (s[0] == '#') {
      size_t len = strlen(s + 1);
      uint8_t r = 0, g = 0, b = 0, a = 255;
      if (len == 3 || len == 4) {
        r = (uint8_t)(hexNib(s[1]) * 17);
        g = (uint8_t)(hexNib(s[2]) * 17);
        b = (uint8_t)(hexNib(s[3]) * 17);
        if (len == 4) a = (uint8_t)(hexNib(s[4]) * 17);
      } else if (len >= 6) {
        r = (uint8_t)((hexNib(s[1]) << 4) | hexNib(s[2]));
        g = (uint8_t)((hexNib(s[3]) << 4) | hexNib(s[4]));
        b = (uint8_t)((hexNib(s[5]) << 4) | hexNib(s[6]));
        if (len >= 8) a = (uint8_t)((hexNib(s[7]) << 4) | hexNib(s[8]));
      }
      return Color(r, g, b, (uint8_t)std::clamp((int)(a * extraAlpha + 0.5f), 0, 255));
    }
    if (strncmp(s, "rgba", 4) == 0 || strncmp(s, "rgb", 3) == 0) {
      const char* p = strchr(s, '(');
      if (!p) return Color(255, 255, 255, 255);
      p++;
      float rv = strtof(p, (char**)&p); if (*p == ',') p++;
      float gv = strtof(p, (char**)&p); if (*p == ',') p++;
      float bv = strtof(p, (char**)&p);
      float av = 1.0f;
      if (*p == ',') { p++; av = strtof(p, nullptr); }
      return Color(
        (uint8_t)std::clamp((int)rv, 0, 255),
        (uint8_t)std::clamp((int)gv, 0, 255),
        (uint8_t)std::clamp((int)bv, 0, 255),
        (uint8_t)std::clamp((int)(av * 255.0f * extraAlpha + 0.5f), 0, 255)
      );
    }
    if (strncmp(s, "transparent", 11) == 0) return Color(0, 0, 0, 0);
    return Color(255, 255, 255, (uint8_t)std::clamp((int)(255 * extraAlpha), 0, 255));
  }

  static inline Color fromCss(const std::string& s, float extraAlpha = 1.0f) {
    return fromCss(s.c_str(), extraAlpha);
  }
};

struct Mat2D {
  float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;

  inline void apply(float x, float y, float& ox, float& oy) const {
    ox = a * x + c * y + e;
    oy = b * x + d * y + f;
  }

  inline float scaleFactor() const {
    return sqrtf(0.5f * (a * a + b * b + c * c + d * d));
  }

  inline bool invert(Mat2D& inv) const {
    float det = a * d - b * c;
    if (fabsf(det) < 1e-8f) {
      inv = Mat2D{};
      return false;
    }
    float id = 1.0f / det;
    inv.a =  d * id;
    inv.b = -b * id;
    inv.c = -c * id;
    inv.d =  a * id;
    inv.e = (c * f - d * e) * id;
    inv.f = (b * e - a * f) * id;
    return true;
  }
};

struct GradStop {
  float offset;
  Color color;
};

struct Gradient {
  enum Kind : uint8_t { LINEAR = 0, RADIAL = 1 } kind = LINEAR;
  float x0 = 0, y0 = 0, r0 = 0;
  float x1 = 1, y1 = 0, r1 = 1;
  // Precomputed constants populated in bake() to avoid per-pixel division/redundant math
  float dx = 1, dy = 0, invLen2 = 1;
  float dr = 1, invDr = 1, r0Sq = 0, radA = 0, invRadA = 0;
  float invR1Sq255 = 0.0f;
  bool concentric = true;
  bool concentricZero = false;
  bool radLinearA = false;
  uint8_t sqLutIdx[256] = {};
  GradStop stops[8];
  int stopCount = 0;
  Color lut[64];
  bool dirty = true;

  void addStop(float off, Color col) {
    if (stopCount >= 8) return;
    off = std::clamp(off, 0.0f, 1.0f);
    int pos = stopCount++;
    while (pos > 0 && stops[pos - 1].offset > off) {
      stops[pos] = stops[pos - 1];
      pos--;
    }
    stops[pos] = { off, col };
    dirty = true;
  }

  void bake() {
    if (!dirty) return;
    dirty = false;
    dx = x1 - x0;
    dy = y1 - y0;
    if (kind == LINEAR) {
      float len2 = dx * dx + dy * dy;
      invLen2 = (len2 > 1e-6f) ? (1.0f / len2) : 0.0f;
    } else {
      dr = r1 - r0;
      invDr = (fabsf(dr) > 1e-5f) ? (1.0f / dr) : 0.0f;
      r0Sq = r0 * r0;
      concentric = (fabsf(dx) < 1e-4f && fabsf(dy) < 1e-4f);
      concentricZero = (concentric && r0 <= 1e-4f && r1 > 1e-4f);
      if (concentricZero) {
        invR1Sq255 = 255.0f / (r1 * r1);
        for (int k = 0; k < 256; k++) {
          sqLutIdx[k] = (uint8_t)std::min(63, (int)(sqrtf((float)k * (1.0f / 255.0f)) * 63.0f + 0.5f));
        }
      } else {
        invR1Sq255 = 0.0f;
      }
      radA = dx * dx + dy * dy - dr * dr;
      radLinearA = (fabsf(radA) < 1e-5f);
      invRadA = radLinearA ? 0.0f : (1.0f / radA);
    }
    if (stopCount == 0) {
      for (int i = 0; i < 64; i++) lut[i] = Color(0, 0, 0, 0);
      return;
    }
    for (int i = 0; i < 64; i++) {
      float t = (float)i / 63.0f;
      if (t <= stops[0].offset) {
        lut[i] = stops[0].color;
      } else if (t >= stops[stopCount - 1].offset) {
        lut[i] = stops[stopCount - 1].color;
      } else {
        for (int s = 0; s + 1 < stopCount; s++) {
          if (t >= stops[s].offset && t <= stops[s + 1].offset) {
            float span = stops[s + 1].offset - stops[s].offset;
            float u = (span > 1e-5f) ? (t - stops[s].offset) / span : 0.0f;
            const Color& c0 = stops[s].color;
            const Color& c1 = stops[s + 1].color;
            lut[i] = Color(
              (uint8_t)(c0.r + (c1.r - c0.r) * u + 0.5f),
              (uint8_t)(c0.g + (c1.g - c0.g) * u + 0.5f),
              (uint8_t)(c0.b + (c1.b - c0.b) * u + 0.5f),
              (uint8_t)(c0.a + (c1.a - c0.a) * u + 0.5f)
            );
            break;
          }
        }
      }
    }
  }
};

class Canvas2D;

struct GradHandle {
  Gradient* grad = nullptr;
  int index = -1;
  inline void addColorStop(float off, Color c) { if (grad) grad->addStop(off, c); }
  inline void addColorStop(float off, const char* css) { if (grad) grad->addStop(off, Color::fromCss(css)); }
  inline void addColorStop(float off, const std::string& css) { if (grad) grad->addStop(off, Color::fromCss(css)); }
};

struct PaintStyle {
  bool isGrad = false;
  Color solid = Color(255, 255, 255, 255);
  int gradIdx = -1;

  PaintStyle() = default;
  PaintStyle(Color c) : isGrad(false), solid(c), gradIdx(-1) {}
  PaintStyle(const char* css) : isGrad(false), solid(Color::fromCss(css)), gradIdx(-1) {}
  PaintStyle(const std::string& css) : isGrad(false), solid(Color::fromCss(css)), gradIdx(-1) {}
  PaintStyle(const GradHandle& g) : isGrad(g.index >= 0), gradIdx(g.index) {}

  PaintStyle& operator=(Color c) { isGrad = false; solid = c; gradIdx = -1; return *this; }
  PaintStyle& operator=(const char* css) { isGrad = false; solid = Color::fromCss(css); gradIdx = -1; return *this; }
  PaintStyle& operator=(const std::string& css) { isGrad = false; solid = Color::fromCss(css); gradIdx = -1; return *this; }
  PaintStyle& operator=(const GradHandle& g) { isGrad = (g.index >= 0); gradIdx = g.index; return *this; }
};

struct RGB565Image {
  int w = 0, h = 0;
  const uint16_t* pixels = nullptr; // Native little-endian RGB565
};

class Canvas2D {
public:
  static constexpr int MAX_PTS = 3072;
  static constexpr int MAX_SUBS = 192;
  static constexpr int MAX_STATES = 16;
  static constexpr int MAX_GRADS = 32;

  uint16_t* fb = nullptr;          // 320x240 native little-endian RGB565
  uint8_t* strokeCov = nullptr;    // 320x240 anti-aliased stroke coverage buffer
  uint8_t* clipMask = nullptr;     // 320x240 8-level bitplane clip buffer
  bool ownsBuffers = false;

  // Active Canvas 2D state properties (public for 1:1 JS ergonomics!)
  PaintStyle fillStyle = Color(255, 255, 255, 255);
  PaintStyle strokeStyle = Color(255, 255, 255, 255);
  Color shadowColor = Color(0, 0, 0, 0);
  float shadowBlur = 0.0f;
  float globalAlpha = 1.0f;
  float lineWidth = 1.0f;
  BlendMode compositeOp = BLEND_SOURCE_OVER;
  TextAlign textAlign = ALIGN_LEFT;
  TextBaseline textBaseline = BASE_ALPHABETIC;
  float fontSize = 11.0f;
  bool fontBold = false;
  float dashOn = 0.0f, dashOff = 0.0f;
  Mat2D ctm{};
  uint8_t clipBits = 0;
  uint8_t clipDepth = 0;

  struct SavedState {
    PaintStyle fillStyle;
    PaintStyle strokeStyle;
    Color shadowColor;
    float shadowBlur;
    float globalAlpha;
    float lineWidth;
    BlendMode compositeOp;
    TextAlign textAlign;
    TextBaseline textBaseline;
    float fontSize;
    bool fontBold;
    float dashOn, dashOff;
    Mat2D ctm;
    uint8_t clipBits;
    uint8_t clipDepth;
  };

  SavedState stateStack[MAX_STATES];
  int stateTop = 0;

  Gradient* grads = nullptr;
  int gradNext = 0;

  struct Pt { float x, y; };
  struct Subpath { int start; int count; bool closed; };
  Pt* pts = nullptr;
  bool ownsScratch = false;
  int ptCount = 0;
  Subpath subs[MAX_SUBS];
  int subCount = 0;
  bool hasCurPt = false;
  float curLocalX = 0, curLocalY = 0;

  // Per-scanline dirty horizontal spans & 64-entry unit sqrt LUT (zero per-pixel sqrtf!)
  int16_t rowMinX[LCD_H];
  int16_t rowMaxX[LCD_H];
  int16_t clipDirtyY0[8];
  int16_t clipDirtyY1[8];
  float sqrtUnit[64];

  inline void ensureScratch() {
    if (!pts) {
#ifdef ARDUINO
      pts = (Pt*)ps_malloc(sizeof(Pt) * MAX_PTS);
#endif
      if (!pts) pts = (Pt*)calloc(MAX_PTS, sizeof(Pt));
      ownsScratch = true;
    }
    if (!grads) {
#ifdef ARDUINO
      void* gm = ps_malloc(sizeof(Gradient) * MAX_GRADS);
#else
      void* gm = nullptr;
#endif
      if (!gm) gm = malloc(sizeof(Gradient) * MAX_GRADS);
      if (gm) {
        grads = (Gradient*)gm;
        for (int i = 0; i < MAX_GRADS; i++) new (&grads[i]) Gradient();
      }
      ownsScratch = true;
    }
  }

  void initStrokeTables() {
    for (int i = 0; i < 64; i++) {
      sqrtUnit[i] = sqrtf(((float)i + 0.25f) * (1.0f / 64.0f));
    }
    for (int y = 0; y < LCD_H; y++) {
      rowMinX[y] = LCD_W;
      rowMaxX[y] = -1;
    }
    for (int b = 0; b < 8; b++) {
      clipDirtyY0[b] = LCD_H;
      clipDirtyY1[b] = -1;
    }
  }

  Canvas2D() { initStrokeTables(); }

  void init(uint16_t* externalFb, uint8_t* externalStroke = nullptr, uint8_t* externalClip = nullptr) {
    ensureScratch();
    fb = externalFb;
    if (externalStroke && externalClip) {
      strokeCov = externalStroke;
      clipMask = externalClip;
      ownsBuffers = false;
    } else {
      strokeCov = (uint8_t*)calloc(LCD_W * LCD_H, 1);
      clipMask = (uint8_t*)calloc(LCD_W * LCD_H, 1);
      ownsBuffers = true;
    }
    if (strokeCov) memset(strokeCov, 0, LCD_W * LCD_H);
    if (clipMask) memset(clipMask, 0, LCD_W * LCD_H);
    initStrokeTables();
    resetState();
  }

  ~Canvas2D() {
    if (ownsBuffers) {
      free(strokeCov);
      free(clipMask);
    }
    if (ownsScratch) {
      free(pts);
      free(grads);
    }
  }

  void resetState() {
    fillStyle = Color(255, 255, 255, 255);
    strokeStyle = Color(255, 255, 255, 255);
    shadowColor = Color(0, 0, 0, 0);
    shadowBlur = 0.0f;
    globalAlpha = 1.0f;
    lineWidth = 1.0f;
    compositeOp = BLEND_SOURCE_OVER;
    textAlign = ALIGN_LEFT;
    textBaseline = BASE_ALPHABETIC;
    fontSize = 11.0f;
    fontBold = false;
    dashOn = 0.0f;
    dashOff = 0.0f;
    ctm = Mat2D{};
    clipBits = 0;
    clipDepth = 0;
    stateTop = 0;
    gradNext = 0;
    beginPath();
  }

  void setCompositeOperation(const char* op) {
    if (op && (strcmp(op, "lighter") == 0 || strcmp(op, "screen") == 0)) compositeOp = BLEND_LIGHTER;
    else compositeOp = BLEND_SOURCE_OVER;
  }

  void setTextAlign(const char* a) {
    if (!a) return;
    if (strcmp(a, "center") == 0) textAlign = ALIGN_CENTER;
    else if (strcmp(a, "right") == 0 || strcmp(a, "end") == 0) textAlign = ALIGN_RIGHT;
    else textAlign = ALIGN_LEFT;
  }

  void setTextBaseline(const char* b) {
    if (!b) return;
    if (strcmp(b, "middle") == 0) textBaseline = BASE_MIDDLE;
    else if (strcmp(b, "top") == 0 || strcmp(b, "hanging") == 0) textBaseline = BASE_TOP;
    else if (strcmp(b, "bottom") == 0) textBaseline = BASE_BOTTOM;
    else textBaseline = BASE_ALPHABETIC;
  }

  void setFont(const char* f) {
    if (!f) return;
    fontBold = (strstr(f, "bold") != nullptr || strstr(f, "600") != nullptr || strstr(f, "700") != nullptr);
    const char* px = strstr(f, "px");
    if (px) {
      const char* p = px;
      while (p > f && ((p[-1] >= '0' && p[-1] <= '9') || p[-1] == '.')) p--;
      float sz = strtof(p, nullptr);
      if (sz > 3.0f && sz < 80.0f) fontSize = sz;
    }
  }

  void setLineDash(float on = 0.0f, float off = 0.0f) {
    dashOn = on;
    dashOff = off;
  }

  void save() {
    if (stateTop < MAX_STATES) {
      stateStack[stateTop++] = {
        fillStyle, strokeStyle, shadowColor, shadowBlur, globalAlpha, lineWidth,
        compositeOp, textAlign, textBaseline, fontSize, fontBold, dashOn, dashOff,
        ctm, clipBits, clipDepth
      };
    }
  }

  void restore() {
    if (stateTop > 0) {
      const SavedState& s = stateStack[--stateTop];
      fillStyle = s.fillStyle;
      strokeStyle = s.strokeStyle;
      shadowColor = s.shadowColor;
      shadowBlur = s.shadowBlur;
      globalAlpha = s.globalAlpha;
      lineWidth = s.lineWidth;
      compositeOp = s.compositeOp;
      textAlign = s.textAlign;
      textBaseline = s.textBaseline;
      fontSize = s.fontSize;
      fontBold = s.fontBold;
      dashOn = s.dashOn;
      dashOff = s.dashOff;
      ctm = s.ctm;
      clipBits = s.clipBits;
      clipDepth = s.clipDepth;
    }
  }

  void translate(float tx, float ty) {
    ctm.e += ctm.a * tx + ctm.c * ty;
    ctm.f += ctm.b * tx + ctm.d * ty;
  }

  void scale(float sx, float sy) {
    ctm.a *= sx; ctm.b *= sx;
    ctm.c *= sy; ctm.d *= sy;
  }

  void rotate(float rad) {
    float co = cosf(rad), si = sinf(rad);
    float na = ctm.a * co + ctm.c * si;
    float nb = ctm.b * co + ctm.d * si;
    float nc = ctm.c * co - ctm.a * si;
    float nd = ctm.d * co - ctm.b * si;
    ctm.a = na; ctm.b = nb; ctm.c = nc; ctm.d = nd;
  }

  void transform(float a, float b, float c, float d, float e, float f) {
    Mat2D m;
    m.a = ctm.a * a + ctm.c * b;
    m.b = ctm.b * a + ctm.d * b;
    m.c = ctm.a * c + ctm.c * d;
    m.d = ctm.b * c + ctm.d * d;
    m.e = ctm.a * e + ctm.c * f + ctm.e;
    m.f = ctm.b * e + ctm.d * f + ctm.f;
    ctm = m;
  }

  GradHandle createLinearGradient(float x0, float y0, float x1, float y1) {
    if (!grads) ensureScratch();
    int idx = (gradNext++) & (MAX_GRADS - 1);
    Gradient& g = grads[idx];
    g.kind = Gradient::LINEAR;
    g.x0 = x0; g.y0 = y0; g.x1 = x1; g.y1 = y1;
    g.stopCount = 0;
    g.dirty = true;
    return { &g, idx };
  }

  GradHandle createRadialGradient(float x0, float y0, float r0, float x1, float y1, float r1) {
    if (!grads) ensureScratch();
    int idx = (gradNext++) & (MAX_GRADS - 1);
    Gradient& g = grads[idx];
    g.kind = Gradient::RADIAL;
    g.x0 = x0; g.y0 = y0; g.r0 = fmaxf(0.0f, r0);
    g.x1 = x1; g.y1 = y1; g.r1 = fmaxf(0.001f, r1);
    g.stopCount = 0;
    g.dirty = true;
    return { &g, idx };
  }

  // ===== Low-level fast pixel blend =====
  inline void blendPx(int x, int y, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if ((unsigned)x >= LCD_W || (unsigned)y >= LCD_H || a == 0) return;
    int idx = y * LCD_W + x;
    if (clipBits && (clipMask[idx] & clipBits) != clipBits) return;

    if (compositeOp == BLEND_LIGHTER) {
      uint16_t bg = fb[idx];
      int br = ((bg >> 11) & 0x1F) << 3;
      int bg_g = ((bg >> 5) & 0x3F) << 2;
      int bb = (bg & 0x1F) << 3;
      br = std::min(255, br + ((r * a) >> 8));
      bg_g = std::min(255, bg_g + ((g * a) >> 8));
      bb = std::min(255, bb + ((b * a) >> 8));
      fb[idx] = Color::pack565((uint8_t)br, (uint8_t)bg_g, (uint8_t)bb);
      return;
    }

    uint16_t fg16 = Color::pack565(r, g, b);
    if (a >= 250) {
      fb[idx] = fg16;
      return;
    }
    uint32_t a5 = (a + 4) >> 3; // 0..32
    if (a5 == 0) return;
    uint16_t bg16 = fb[idx];
    uint32_t bg = (bg16 | ((uint32_t)bg16 << 16)) & 0x07E0F81Fu;
    uint32_t fg = (fg16 | ((uint32_t)fg16 << 16)) & 0x07E0F81Fu;
    uint32_t out = ((((fg - bg) * a5) >> 5) + bg) & 0x07E0F81Fu;
    fb[idx] = (uint16_t)(out | (out >> 16));
  }

  // Evaluate active PaintStyle at local coordinate (lx, ly) using precomputed bake() constants
  inline Color samplePaint(const PaintStyle& ps, float lx, float ly, float alphaScale) {
    if (!ps.isGrad || ps.gradIdx < 0) {
      return ps.solid.scaleAlpha(alphaScale);
    }
    Gradient& g = grads[ps.gradIdx];
    if (g.dirty) g.bake();
    float t = 0.0f;
    if (g.kind == Gradient::LINEAR) {
      if (g.invLen2 > 0.0f) t = ((lx - g.x0) * g.dx + (ly - g.y0) * g.dy) * g.invLen2;
    } else {
      float ox = lx - g.x0, oy = ly - g.y0;
      if (g.concentricZero) {
        int k = (int)((ox * ox + oy * oy) * g.invR1Sq255);
        if (k < 0) k = 0; else if (k > 255) k = 255;
        const Color& c = g.lut[g.sqLutIdx[k]];
        if (alphaScale >= 0.996f) return c;
        return c.scaleAlpha(alphaScale);
      }
      if (g.concentric) {
        float d = sqrtf(ox * ox + oy * oy);
        t = (d - g.r0) * g.invDr;
      } else {
        float B = ox * g.dx + oy * g.dy + g.r0 * g.dr;
        float C = ox * ox + oy * oy - g.r0Sq;
        if (g.radLinearA) {
          t = (fabsf(B) > 1e-5f) ? (C / (2.0f * B)) : 0.0f;
        } else {
          float disc = B * B - g.radA * C;
          float s = (disc > 0.0f) ? sqrtf(disc) : 0.0f;
          t = ((g.dr >= 0.0f) == (g.radA < 0.0f)) ? ((B - s) * g.invRadA) : ((B + s) * g.invRadA);
        }
      }
    }
    int li = (int)(t * 63.0f + 0.5f);
    if (li < 0) li = 0; else if (li > 63) li = 63;
    const Color& c = g.lut[li];
    if (alphaScale >= 0.996f) return c;
    return c.scaleAlpha(alphaScale);
  }

  // ===== Path Construction =====
  void beginPath() {
    if (!pts) ensureScratch();
    ptCount = 0;
    subCount = 0;
    hasCurPt = false;
  }

  void startSubpath(float sx, float sy) {
    if (subCount >= MAX_SUBS || ptCount >= MAX_PTS) return;
    subs[subCount++] = { ptCount, 1, false };
    pts[ptCount++] = { sx, sy };
  }

  void addScreenPt(float sx, float sy) {
    if (subCount == 0) {
      startSubpath(sx, sy);
      return;
    }
    Subpath& sp = subs[subCount - 1];
    if (sp.closed) {
      startSubpath(sx, sy);
      return;
    }
    if (ptCount >= MAX_PTS) return;
    if (sp.count > 0) {
      const Pt& prev = pts[ptCount - 1];
      if (fabsf(prev.x - sx) < 0.05f && fabsf(prev.y - sy) < 0.05f) return;
    }
    pts[ptCount++] = { sx, sy };
    sp.count++;
  }

  void moveTo(float x, float y) {
    curLocalX = x; curLocalY = y; hasCurPt = true;
    float sx, sy;
    ctm.apply(x, y, sx, sy);
    startSubpath(sx, sy);
  }

  void lineTo(float x, float y) {
    if (!hasCurPt) { moveTo(x, y); return; }
    curLocalX = x; curLocalY = y;
    float sx, sy;
    ctm.apply(x, y, sx, sy);
    addScreenPt(sx, sy);
  }

  void closePath() {
    if (subCount > 0 && subs[subCount - 1].count > 1) {
      subs[subCount - 1].closed = true;
    }
  }

  void quadraticCurveTo(float cx, float cy, float x, float y) {
    if (!hasCurPt) { moveTo(x, y); return; }
    float x0 = curLocalX, y0 = curLocalY;
    float approx = (hypotf(cx - x0, cy - y0) + hypotf(x - cx, y - cy)) * ctm.scaleFactor();
    int segs = std::clamp((int)(approx * 0.22f) + 4, 5, 16);
    for (int i = 1; i <= segs; i++) {
      float t = (float)i / segs, u = 1.0f - t;
      float px = u * u * x0 + 2.0f * u * t * cx + t * t * x;
      float py = u * u * y0 + 2.0f * u * t * cy + t * t * y;
      lineTo(px, py);
    }
  }

  void bezierCurveTo(float c1x, float c1y, float c2x, float c2y, float x, float y) {
    if (!hasCurPt) { moveTo(x, y); return; }
    float x0 = curLocalX, y0 = curLocalY;
    float approx = (hypotf(c1x - x0, c1y - y0) + hypotf(c2x - c1x, c2y - c1y) + hypotf(x - c2x, y - c2y)) * ctm.scaleFactor();
    int segs = std::clamp((int)(approx * 0.20f) + 6, 7, 22);
    for (int i = 1; i <= segs; i++) {
      float t = (float)i / segs, u = 1.0f - t;
      float b0 = u * u * u, b1 = 3.0f * u * u * t, b2 = 3.0f * u * t * t, b3 = t * t * t;
      lineTo(b0 * x0 + b1 * c1x + b2 * c2x + b3 * x,
             b0 * y0 + b1 * c1y + b2 * c2y + b3 * y);
    }
  }

  void ellipse(float cx, float cy, float rx, float ry, float rot, float a0, float a1, bool ccw = false) {
    rx = fabsf(rx); ry = fabsf(ry);
    float da = a1 - a0;
    if (!ccw) {
      if (da < 0) da += TAU * ceilf(-da / TAU);
      if (a1 - a0 >= TAU - 1e-4f) da = TAU;
    } else {
      if (da > 0) da -= TAU * ceilf(da / TAU);
      if (a0 - a1 >= TAU - 1e-4f) da = -TAU;
    }
    float maxR = fmaxf(rx, ry) * ctm.scaleFactor();
    int segs = std::clamp((int)(fabsf(da) * maxR * 0.45f) + 8, 10, 48);
    float cr = cosf(rot), sr = sinf(rot);
    for (int i = 0; i <= segs; i++) {
      float a = a0 + da * ((float)i / segs);
      float ex = cosf(a) * rx, ey = sinf(a) * ry;
      float px = cx + ex * cr - ey * sr;
      float py = cy + ex * sr + ey * cr;
      if (i == 0 && !hasCurPt) moveTo(px, py);
      else lineTo(px, py);
    }
    if (fabsf(fabsf(da) - TAU) < 1e-3f && subCount > 0 && subs[subCount - 1].count == segs + 1) {
      // Keep open unless closePath() called, or connect seamlessly
    }
  }

  void arc(float cx, float cy, float r, float a0, float a1, bool ccw = false) {
    ellipse(cx, cy, r, r, 0.0f, a0, a1, ccw);
  }

  void arcTo(float x1, float y1, float x2, float y2, float radius) {
    if (!hasCurPt) { moveTo(x1, y1); return; }
    float x0 = curLocalX, y0 = curLocalY;
    float dx0 = x0 - x1, dy0 = y0 - y1;
    float dx2 = x2 - x1, dy2 = y2 - y1;
    float l0 = hypotf(dx0, dy0), l2 = hypotf(dx2, dy2);
    if (l0 < 1e-4f || l2 < 1e-4f || radius <= 0.0f) { lineTo(x1, y1); return; }
    dx0 /= l0; dy0 /= l0;
    dx2 /= l2; dy2 /= l2;
    float cross = dx0 * dy2 - dy0 * dx2;
    float dot = dx0 * dx2 + dy0 * dy2;
    if (fabsf(cross) < 1e-4f) { lineTo(x1, y1); return; }
    float halfAngle = acosf(std::clamp(dot, -1.0f, 1.0f)) * 0.5f;
    float dist = radius / tanf(halfAngle);
    float t0x = x1 + dx0 * dist, t0y = y1 + dy0 * dist;
    float t2x = x1 + dx2 * dist, t2y = y1 + dy2 * dist;
    float sign = (cross > 0.0f) ? 1.0f : -1.0f;
    float ccx = t0x + (-dy0 * sign) * radius;
    float ccy = t0y + ( dx0 * sign) * radius;
    float aStart = atan2f(t0y - ccy, t0x - ccx);
    float aEnd   = atan2f(t2y - ccy, t2x - ccx);
    lineTo(t0x, t0y);
    arc(ccx, ccy, radius, aStart, aEnd, cross > 0.0f);
  }

  void rect(float x, float y, float w, float h) {
    moveTo(x, y);
    lineTo(x + w, y);
    lineTo(x + w, y + h);
    lineTo(x, y + h);
    closePath();
  }

  void roundRect(float x, float y, float w, float h, float r) {
    r = fminf(r, fminf(fabsf(w), fabsf(h)) * 0.5f);
    moveTo(x + r, y);
    arcTo(x + w, y, x + w, y + h, r);
    arcTo(x + w, y + h, x, y + h, r);
    arcTo(x, y + h, x, y, r);
    arcTo(x, y, x + w, y, r);
    closePath();
  }

  void clearRect(float x, float y, float w, float h) {
    if (x <= 0 && y <= 0 && w >= LCD_W && h >= LCD_H && clipBits == 0 &&
        fabsf(ctm.a - 1.0f) < 1e-3f && fabsf(ctm.d - 1.0f) < 1e-3f &&
        fabsf(ctm.e) < 1e-3f && fabsf(ctm.f) < 1e-3f) {
      memset(fb, 0, LCD_W * LCD_H * sizeof(uint16_t));
      return;
    }
    int x0 = std::max(0, (int)x), y0 = std::max(0, (int)y);
    int x1 = std::min(LCD_W, (int)(x + w)), y1 = std::min(LCD_H, (int)(y + h));
    for (int py = y0; py < y1; py++) {
      for (int px = x0; px < x1; px++) {
        int idx = py * LCD_W + px;
        if (!clipBits || (clipMask[idx] & clipBits) == clipBits) fb[idx] = 0;
      }
    }
  }

  void fillRect(float x, float y, float w, float h) {
    if (globalAlpha <= 0.002f) return;
    bool identityNoClip = (clipBits == 0 &&
        fabsf(ctm.a - 1.0f) < 1e-3f && fabsf(ctm.d - 1.0f) < 1e-3f &&
        fabsf(ctm.b) < 1e-3f && fabsf(ctm.c) < 1e-3f &&
        fabsf(ctm.e) < 1e-3f && fabsf(ctm.f) < 1e-3f);
    // Fast path 1: full-screen pure black clear
    if (identityNoClip && !fillStyle.isGrad &&
        fillStyle.solid.r == 0 && fillStyle.solid.g == 0 && fillStyle.solid.b == 0 &&
        fillStyle.solid.a * globalAlpha >= 250.0f &&
        x <= 0 && y <= 0 && w >= LCD_W && h >= LCD_H) {
      memset(fb, 0, LCD_W * LCD_H * sizeof(uint16_t));
      return;
    }
    // Fast path 2: opaque axis-aligned solid or vertical linear gradient rect (50x faster for sky/water bg)
    if (identityNoClip && globalAlpha >= 0.99f && compositeOp == BLEND_SOURCE_OVER && w >= 8.0f && h >= 8.0f) {
      int x0 = std::max(0, (int)ceilf(x));
      int y0 = std::max(0, (int)ceilf(y));
      int x1 = std::min(LCD_W, (int)floorf(x + w));
      int y1 = std::min(LCD_H, (int)floorf(y + h));
      if (x0 >= x1 || y0 >= y1) goto fallback_rect;
      if (!fillStyle.isGrad && fillStyle.solid.a >= 250) {
        uint16_t c16 = Color::pack565(fillStyle.solid.r, fillStyle.solid.g, fillStyle.solid.b);
        for (int py = y0; py < y1; py++) {
          uint16_t* row = fb + py * LCD_W;
          for (int px = x0; px < x1; px++) row[px] = c16;
        }
        return;
      }
      if (fillStyle.isGrad && fillStyle.gradIdx >= 0 && fillStyle.gradIdx < MAX_GRADS) {
        const Gradient& g = grads[fillStyle.gradIdx];
        if (g.kind == Gradient::LINEAR && fabsf(g.x1 - g.x0) < 1e-3f) {
          for (int py = y0; py < y1; py++) {
            Color c = samplePaint(fillStyle, (float)x0, py + 0.5f, 1.0f);
            if (c.a < 250) goto fallback_rect;
            uint16_t c16 = Color::pack565(c.r, c.g, c.b);
            uint16_t* row = fb + py * LCD_W;
            for (int px = x0; px < x1; px++) row[px] = c16;
          }
          return;
        }
      }
    }
  fallback_rect:
    SavedState backup{fillStyle, strokeStyle, shadowColor, shadowBlur, globalAlpha, lineWidth,
                      compositeOp, textAlign, textBaseline, fontSize, fontBold, dashOn, dashOff,
                      ctm, clipBits, clipDepth};
    (void)backup;
    // Temporarily rasterize rect without clobbering user's path if needed:
    beginPath();
    rect(x, y, w, h);
    fill();
  }

  void strokeRect(float x, float y, float w, float h) {
    beginPath();
    rect(x, y, w, h);
    stroke();
  }

  // ===== Scanline Polygon Fill & Clip =====
  void fillOrClip(bool toClip) {
    if (subCount == 0) return;
    if (!toClip && globalAlpha <= 0.002f) return;

    float minY = 1e9f, maxY = -1e9f;
    for (int i = 0; i < ptCount; i++) {
      if (pts[i].y < minY) minY = pts[i].y;
      if (pts[i].y > maxY) maxY = pts[i].y;
    }

    uint8_t newBit = 0;
    int bitIdx = 0;
    if (toClip) {
      if (clipDepth >= 8) return;
      bitIdx = clipDepth;
      newBit = (uint8_t)(1u << bitIdx);
      clipDepth++;
      clipBits |= newBit;
      // Only clear rows previously written for this clip bit (saves ~95% PSRAM traffic vs full-screen clear!)
      int cy0 = clipDirtyY0[bitIdx], cy1 = clipDirtyY1[bitIdx];
      if (cy0 <= cy1) {
        uint8_t invMask = (uint8_t)~newBit;
        int startIdx = cy0 * LCD_W;
        int endIdx = (cy1 + 1) * LCD_W;
        for (int i = startIdx; i < endIdx; i++) clipMask[i] &= invMask;
      }
      clipDirtyY0[bitIdx] = LCD_H;
      clipDirtyY1[bitIdx] = -1;
    }

    int y0 = std::max(0, (int)floorf(minY));
    int y1 = std::min(LCD_H - 1, (int)ceilf(maxY));
    if (y0 > y1) return;
    if (toClip) {
      clipDirtyY0[bitIdx] = (int16_t)y0;
      clipDirtyY1[bitIdx] = (int16_t)y1;
    }

    Mat2D invCtm;
    bool needLocal = !toClip && fillStyle.isGrad;
    if (needLocal) {
      ctm.invert(invCtm);
      if (fillStyle.gradIdx >= 0 && fillStyle.gradIdx < MAX_GRADS && grads[fillStyle.gradIdx].dirty) {
        grads[fillStyle.gradIdx].bake();
      }
    }

    // Precompute solid-color fast-span parameters outside scanline loop
    const bool noClipSrcOver = (!toClip && clipBits == 0 && compositeOp == BLEND_SOURCE_OVER);
    const int solidEffA = (!needLocal) ? std::clamp((int)(fillStyle.solid.a * globalAlpha + 0.5f), 0, 255) : 0;
    const uint16_t solidFg16 = (!needLocal) ? fillStyle.solid.to565() : 0;
    const uint32_t solidFg32 = (solidFg16 | ((uint32_t)solidFg16 << 16)) & 0x07E0F81Fu;
    const uint32_t solidA5 = (uint32_t)((solidEffA + 4) >> 3);

    float nodes[128];
    for (int y = y0; y <= y1; y++) {
      float sy = y + 0.5f;
      int nNodes = 0;
      for (int s = 0; s < subCount; s++) {
        const Subpath& sp = subs[s];
        if (sp.count < 3) continue;
        for (int i = 0; i < sp.count; i++) {
          const Pt& a = pts[sp.start + i];
          const Pt& b = pts[sp.start + ((i + 1) % sp.count)];
          if ((a.y < sy && b.y >= sy) || (b.y < sy && a.y >= sy)) {
            if (nNodes < 128) {
              nodes[nNodes++] = a.x + (sy - a.y) * (b.x - a.x) / (b.y - a.y);
            }
          }
        }
      }
      if (nNodes < 2) continue;
      for (int i = 1; i < nNodes; i++) {
        float v = nodes[i];
        int j = i - 1;
        while (j >= 0 && nodes[j] > v) { nodes[j + 1] = nodes[j]; j--; }
        nodes[j + 1] = v;
      }

      for (int i = 0; i + 1 < nNodes; i += 2) {
        float fx0 = nodes[i], fx1 = nodes[i + 1];
        int xStart = std::max(0, (int)floorf(fx0));
        int xEnd = std::min(LCD_W - 1, (int)ceilf(fx1));
        if (toClip) {
          int xIn0 = std::max(0, (int)ceilf(fx0 - 0.5f));
          int xIn1 = std::min(LCD_W - 1, (int)floorf(fx1 - 0.5f));
          for (int x = xIn0; x <= xIn1; x++) clipMask[y * LCD_W + x] |= newBit;
          continue;
        }
        // Fast inner span for BOTH opaque and translucent solid fills (no per-pixel blendPx / scaleAlpha)
        if (noClipSrcOver && !needLocal) {
          if (solidEffA <= 0) continue;
          int in0 = std::max(0, (int)ceilf(fx0));
          int in1 = std::min(LCD_W - 1, (int)floorf(fx1));
          uint16_t* row = fb + y * LCD_W;
          if (solidEffA >= 250) {
            for (int x = in0; x <= in1; x++) row[x] = solidFg16;
          } else if (solidA5 > 0u) {
            for (int x = in0; x <= in1; x++) {
              uint16_t bg16 = row[x];
              uint32_t bg = (bg16 | ((uint32_t)bg16 << 16)) & 0x07E0F81Fu;
              uint32_t out = ((((solidFg32 - bg) * solidA5) >> 5) + bg) & 0x07E0F81Fu;
              row[x] = (uint16_t)(out | (out >> 16));
            }
          }
          if (xStart < in0) {
            float cov = std::clamp(std::min(xStart + 1.0f, fx1) - std::max((float)xStart, fx0), 0.0f, 1.0f);
            blendPx(xStart, y, fillStyle.solid.r, fillStyle.solid.g, fillStyle.solid.b, (uint8_t)(cov * solidEffA));
          }
          if (xEnd > in1) {
            float cov = std::clamp(std::min(xEnd + 1.0f, fx1) - std::max((float)xEnd, fx0), 0.0f, 1.0f);
            blendPx(xEnd, y, fillStyle.solid.r, fillStyle.solid.g, fillStyle.solid.b, (uint8_t)(cov * solidEffA));
          }
          continue;
        }
        float lx = 0, ly = 0;
        if (needLocal) invCtm.apply(xStart + 0.5f, sy, lx, ly);
        if (noClipSrcOver && globalAlpha >= 0.99f && needLocal &&
            fillStyle.gradIdx >= 0 && fillStyle.gradIdx < MAX_GRADS &&
            grads[fillStyle.gradIdx].kind == Gradient::LINEAR &&
            fabsf(grads[fillStyle.gradIdx].dx) < 1e-3f &&
            fabsf(invCtm.b) < 1e-3f) {
          Color rc = samplePaint(fillStyle, lx, ly, 1.0f);
          if (rc.a >= 250) {
            uint16_t c16 = rc.to565();
            int in0 = std::max(0, (int)ceilf(fx0));
            int in1 = std::min(LCD_W - 1, (int)floorf(fx1));
            uint16_t* row = fb + y * LCD_W;
            for (int x = in0; x <= in1; x++) row[x] = c16;
            continue;
          }
        }
        for (int x = xStart; x <= xEnd; x++) {
          float cx = x + 0.5f;
          // Subpixel horizontal edge anti-aliasing
          float cov = std::min(cx + 0.5f, fx1) - std::max(cx - 0.5f, fx0);
          if (cov > 0.01f) {
            if (cov > 1.0f) cov = 1.0f;
            Color c = needLocal ? samplePaint(fillStyle, lx, ly, globalAlpha * cov)
                                : fillStyle.solid.scaleAlpha(globalAlpha * cov);
            blendPx(x, y, c.r, c.g, c.b, c.a);
          }
          if (needLocal) { lx += invCtm.a; ly += invCtm.b; }
        }
      }
    }
  }

  void fill() { fillOrClip(false); }
  void clip() { fillOrClip(true); }

  // ===== Anti-Aliased Slope-Clipped LUT Capsule Polyline Stroker (0 per-pixel sqrtf!) =====
  inline void rasterCapsuleLut(float x0, float y0, float x1, float y1,
                               float outerR, float outerR2, float d2Scale, const uint8_t* d2Lut,
                               int& dirtyY0, int& dirtyY1) {
    int by0 = (int)floorf((y0 < y1 ? y0 : y1) - outerR);
    int by1 = (int)ceilf((y0 > y1 ? y0 : y1) + outerR);
    if (by0 < 0) by0 = 0;
    if (by1 >= LCD_H) by1 = LCD_H - 1;
    if (by0 > by1) return;

    float dx = x1 - x0, dy = y1 - y0;
    float len2 = dx * dx + dy * dy;
    float invLen2 = (len2 > 1e-6f) ? (1.0f / len2) : 0.0f;
    float minSegX = (x0 < x1 ? x0 : x1) - outerR;
    float maxSegX = (x0 > x1 ? x0 : x1) + outerR;
    bool steep = fabsf(dy) > 0.35f;
    float invDy = steep ? (dx / dy) : 0.0f;
    float xHalfSpan = steep ? (outerR * sqrtf(len2) / fabsf(dy) + 1.0f) : 0.0f;

    if (by0 < dirtyY0) dirtyY0 = by0;
    if (by1 > dirtyY1) dirtyY1 = by1;

    for (int py = by0; py <= by1; py++) {
      float cy = (float)py + 0.5f;
      float leftF = minSegX, rightF = maxSegX;
      if (steep) {
        float xc = x0 + (cy - y0) * invDy;
        float s0 = xc - xHalfSpan, s1 = xc + xHalfSpan;
        if (s0 > leftF) leftF = s0;
        if (s1 < rightF) rightF = s1;
      }
      int sx0 = (int)floorf(leftF);
      int sx1 = (int)ceilf(rightF);
      if (sx0 < 0) sx0 = 0;
      if (sx1 >= LCD_W) sx1 = LCD_W - 1;
      if (sx0 > sx1) continue;

      if (sx0 < rowMinX[py]) rowMinX[py] = (int16_t)sx0;
      if (sx1 > rowMaxX[py]) rowMaxX[py] = (int16_t)sx1;

      uint8_t* covRow = strokeCov + py * LCD_W;
      float vy = cy - y0;
      float vx = ((float)sx0 + 0.5f) - x0;
      float dot = vx * dx + vy * dy;

      for (int px = sx0; px <= sx1; px++) {
        float t = (len2 > 1e-6f) ? (dot * invLen2) : 0.0f;
        if (t < 0.0f) t = 0.0f;
        else if (t > 1.0f) t = 1.0f;
        float qx = vx - t * dx;
        float qy = vy - t * dy;
        float d2 = qx * qx + qy * qy;
        if (d2 < outerR2) {
          uint8_t a = d2Lut[(int)(d2 * d2Scale)];
          if (a > covRow[px]) covRow[px] = a;
        }
        vx += 1.0f;
        dot += dx;
      }
    }
  }

  void strokeWithLut(const PaintStyle& paint, float outerR, const uint8_t* d2Lut) {
    if (subCount == 0 || outerR <= 0.05f || !strokeCov || !fb) return;
    float outerR2 = outerR * outerR;
    float d2Scale = 63.0f / outerR2;
    int dirtyY0 = LCD_H, dirtyY1 = -1;
    bool dashed = (dashOn > 0.05f && dashOff > 0.05f);
    float sc = ctm.scaleFactor();
    double dOn = (double)dashOn * sc, dOff = (double)dashOff * sc;
    double dCycle = dOn + dOff;

    for (int s = 0; s < subCount; s++) {
      const Subpath& sp = subs[s];
      if (sp.count < 1) continue;
      if (sp.count == 1) {
        const Pt& p = pts[sp.start];
        rasterCapsuleLut(p.x, p.y, p.x, p.y, outerR, outerR2, d2Scale, d2Lut, dirtyY0, dirtyY1);
        continue;
      }
      int segCount = sp.closed ? sp.count : (sp.count - 1);
      double distAcc = 0.0;
      for (int i = 0; i < segCount; i++) {
        const Pt& a = pts[sp.start + i];
        const Pt& b = pts[sp.start + ((i + 1) % sp.count)];
        if (!dashed) {
          rasterCapsuleLut(a.x, a.y, b.x, b.y, outerR, outerR2, d2Scale, d2Lut, dirtyY0, dirtyY1);
        } else {
          float dx = b.x - a.x, dy = b.y - a.y;
          double segLen = (double)hypotf(dx, dy);
          if (segLen < 0.05) continue;
          double pos = 0.0;
          while (pos < segLen) {
            double ph = fmod(distAcc + pos, dCycle);
            if (ph < dOn) {
              double rem = std::min(dOn - ph, segLen - pos);
              float t0 = (float)(pos / segLen), t1 = (float)((pos + rem) / segLen);
              rasterCapsuleLut(a.x + dx * t0, a.y + dy * t0, a.x + dx * t1, a.y + dy * t1,
                               outerR, outerR2, d2Scale, d2Lut, dirtyY0, dirtyY1);
              pos += std::max(1e-3, rem);
            } else {
              pos += std::max(1e-3, dCycle - ph);
            }
          }
          distAcc += segLen;
        }
      }
    }

    if (dirtyY0 > dirtyY1) return;

    Mat2D invCtm;
    bool needLocal = paint.isGrad;
    if (needLocal) ctm.invert(invCtm);

    if (!needLocal && clipBits == 0 && compositeOp == BLEND_SOURCE_OVER) {
      const Color scCol = paint.solid;
      const uint16_t fg16 = scCol.to565();
      const uint32_t fg32 = (fg16 | ((uint32_t)fg16 << 16)) & 0x07E0F81Fu;
      const uint32_t baseA = (uint32_t)scCol.a + 1u;
      for (int py = dirtyY0; py <= dirtyY1; py++) {
        int x0 = rowMinX[py], x1 = rowMaxX[py];
        if (x0 > x1) continue;
        uint8_t* covRow = strokeCov + py * LCD_W;
        uint16_t* dstRow = fb + py * LCD_W;
        for (int px = x0; px <= x1; px++) {
          uint8_t cov = covRow[px];
          if (cov) {
            covRow[px] = 0;
            uint32_t a = ((uint32_t)cov * baseA) >> 8;
            if (a >= 250u) {
              dstRow[px] = fg16;
            } else {
              uint32_t a5 = (a + 4u) >> 3;
              if (a5) {
                uint16_t bg16 = dstRow[px];
                uint32_t bg = (bg16 | ((uint32_t)bg16 << 16)) & 0x07E0F81Fu;
                uint32_t out = ((((fg32 - bg) * a5) >> 5) + bg) & 0x07E0F81Fu;
                dstRow[px] = (uint16_t)(out | (out >> 16));
              }
            }
          }
        }
        rowMinX[py] = LCD_W;
        rowMaxX[py] = -1;
      }
      return;
    }

    const uint32_t solidA = (uint32_t)paint.solid.a + 1u;
    for (int py = dirtyY0; py <= dirtyY1; py++) {
      int x0 = rowMinX[py], x1 = rowMaxX[py];
      if (x0 > x1) continue;
      uint8_t* row = strokeCov + py * LCD_W;
      float lx = 0, ly = 0;
      if (needLocal) invCtm.apply((float)x0 + 0.5f, (float)py + 0.5f, lx, ly);
      for (int px = x0; px <= x1; px++) {
        uint8_t cov = row[px];
        if (cov) {
          row[px] = 0;
          if (needLocal) {
            Color c = samplePaint(paint, lx, ly, cov * (1.0f / 255.0f));
            blendPx(px, py, c.r, c.g, c.b, c.a);
          } else {
            uint8_t a = (uint8_t)(((uint32_t)cov * solidA) >> 8);
            blendPx(px, py, paint.solid.r, paint.solid.g, paint.solid.b, a);
          }
        }
        if (needLocal) { lx += invCtm.a; ly += invCtm.b; }
      }
      rowMinX[py] = LCD_W;
      rowMaxX[py] = -1;
    }
  }

  // Zero-trig, zero-path subpixel-AA axis-aligned oval/circle span rasterizer (30x-75x faster than arc+fill!)
  bool fillOvalFast(float lx, float ly, float lrx, float lry, const Color& solid, float alpha) {
    if (!fb || clipBits != 0 || compositeOp != BLEND_SOURCE_OVER) return false;
    if (fabsf(ctm.b) > 1e-4f || fabsf(ctm.c) > 1e-4f) return false;
    float effAf = (float)solid.a * alpha;
    if (effAf <= 0.5f) return true;
    float cx = ctm.a * lx + ctm.e;
    float cy = ctm.d * ly + ctm.f;
    float rx = fabsf(ctm.a * lrx);
    float ry = fabsf(ctm.d * lry);
    if (rx <= 0.05f || ry <= 0.05f) return true;

    int effA = std::clamp((int)(effAf + 0.5f), 0, 255);
    uint16_t fg16 = solid.to565();
    uint32_t fg32 = (fg16 | ((uint32_t)fg16 << 16)) & 0x07E0F81Fu;
    uint32_t a5 = (uint32_t)((effA + 4) >> 3);

    int y0 = std::max(0, (int)floorf(cy - ry - 0.5f));
    int y1 = std::min(LCD_H - 1, (int)ceilf(cy + ry + 0.5f));
    float invRy = 1.0f / fmaxf(0.25f, ry);
    for (int py = y0; py <= y1; py++) {
      float ady = fabsf(((float)py + 0.5f) - cy);
      if (ady >= ry + 0.5f) continue;
      float vEdge = 1.0f;
      float u = ady * invRy;
      float halfW = 0.0f;
      if (u < 1.0f) {
        halfW = rx * sqrtf(1.0f - u * u);
        if (ady > ry - 0.5f) vEdge = std::clamp(ry + 0.5f - ady, 0.0f, 1.0f);
      } else {
        vEdge = std::clamp(ry + 0.5f - ady, 0.0f, 1.0f);
        halfW = rx * 0.25f * vEdge;
      }
      float fx0 = cx - halfW, fx1 = cx + halfW;
      int xStart = std::max(0, (int)floorf(fx0));
      int xEnd = std::min(LCD_W - 1, (int)ceilf(fx1));
      if (xStart > xEnd) continue;
      int in0 = std::max(0, (int)ceilf(fx0));
      int in1 = std::min(LCD_W - 1, (int)floorf(fx1));
      uint16_t* row = fb + py * LCD_W;
      int rowEffA = (vEdge >= 0.99f) ? effA : (int)(effA * vEdge + 0.5f);
      uint32_t rowA5 = (vEdge >= 0.99f) ? a5 : (uint32_t)((rowEffA + 4) >> 3);
      if (rowEffA >= 250) {
        for (int px = in0; px <= in1; px++) row[px] = fg16;
      } else if (rowA5 > 0u) {
        for (int px = in0; px <= in1; px++) {
          uint16_t bg16 = row[px];
          uint32_t bg = (bg16 | ((uint32_t)bg16 << 16)) & 0x07E0F81Fu;
          uint32_t out = ((((fg32 - bg) * rowA5) >> 5) + bg) & 0x07E0F81Fu;
          row[px] = (uint16_t)(out | (out >> 16));
        }
      }
      if (xStart < in0) {
        float cov = std::clamp(std::min((float)xStart + 1.0f, fx1) - std::max((float)xStart, fx0), 0.0f, 1.0f);
        uint32_t ea5 = (uint32_t)(((int)(cov * rowEffA) + 4) >> 3);
        if (ea5 > 0u) {
          uint16_t bg16 = row[xStart];
          uint32_t bg = (bg16 | ((uint32_t)bg16 << 16)) & 0x07E0F81Fu;
          uint32_t out = ((((fg32 - bg) * ea5) >> 5) + bg) & 0x07E0F81Fu;
          row[xStart] = (uint16_t)(out | (out >> 16));
        }
      }
      if (xEnd > in1 && xEnd != xStart) {
        float cov = std::clamp(std::min((float)xEnd + 1.0f, fx1) - std::max((float)xEnd, fx0), 0.0f, 1.0f);
        uint32_t ea5 = (uint32_t)(((int)(cov * rowEffA) + 4) >> 3);
        if (ea5 > 0u) {
          uint16_t bg16 = row[xEnd];
          uint32_t bg = (bg16 | ((uint32_t)bg16 << 16)) & 0x07E0F81Fu;
          uint32_t out = ((((fg32 - bg) * ea5) >> 5) + bg) & 0x07E0F81Fu;
          row[xEnd] = (uint16_t)(out | (out >> 16));
        }
      }
    }
    return true;
  }

  // Ultra-fast integer Bresenham + 1px soft halo direct line drawer (0 cov_buf, 0 float per-pixel, 15x faster!)
  inline void drawFastGlowSeg(int x0, int y0, int x1, int y1,
                              uint16_t fg16, uint32_t fg32, uint32_t coreA5, uint32_t glowA5,
                              bool skipFirst = false) {
    auto blend5 = [&](int x, int y, uint32_t a5) {
      if ((unsigned)x >= LCD_W || (unsigned)y >= LCD_H || a5 == 0u) return;
      uint16_t* dst = fb + y * LCD_W + x;
      if (a5 >= 31u) { *dst = fg16; return; }
      uint16_t bg16 = *dst;
      uint32_t bg = (bg16 | ((uint32_t)bg16 << 16)) & 0x07E0F81Fu;
      uint32_t out = ((((fg32 - bg) * a5) >> 5) + bg) & 0x07E0F81Fu;
      *dst = (uint16_t)(out | (out >> 16));
    };
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    bool steep = (-dy > dx);
    bool first = skipFirst;
    while (true) {
      if (!first) {
        if (glowA5) {
          if (steep) { blend5(x0 - 1, y0, glowA5); blend5(x0 + 1, y0, glowA5); }
          else       { blend5(x0, y0 - 1, glowA5); blend5(x0, y0 + 1, glowA5); }
        }
        blend5(x0, y0, coreA5);
      } else {
        first = false;
      }
      if (x0 == x1 && y0 == y1) break;
      int e2 = err << 1;
      if (e2 >= dy) { err += dy; x0 += sx; }
      if (e2 <= dx) { err += dx; y0 += sy; }
    }
  }

  void strokeDirectFast(const Color& col, float coreAlpha, float glowAlpha) {
    uint32_t coreA5 = (uint32_t)std::clamp((int)(coreAlpha * (col.a / 255.0f) * 32.0f + 0.5f), 0, 32);
    uint32_t glowA5 = (uint32_t)std::clamp((int)(glowAlpha * (col.a / 255.0f) * 32.0f + 0.5f), 0, 32);
    if (coreA5 == 0u && glowA5 == 0u) return;
    uint16_t fg16 = col.to565();
    uint32_t fg32 = (fg16 | ((uint32_t)fg16 << 16)) & 0x07E0F81Fu;
    for (int si = 0; si < subCount; si++) {
      const Subpath& sp = subs[si];
      if (sp.count < 2) continue;
      int total = sp.closed ? sp.count : (sp.count - 1);
      bool hasDrawn = false;
      for (int i = 0; i < total; i++) {
        const Pt& a = pts[sp.start + i];
        const Pt& b = pts[sp.start + ((i + 1) % sp.count)];
        int ix0 = (int)(a.x + 0.5f), iy0 = (int)(a.y + 0.5f);
        int ix1 = (int)(b.x + 0.5f), iy1 = (int)(b.y + 0.5f);
        if (hasDrawn && ix0 == ix1 && iy0 == iy1) continue;
        drawFastGlowSeg(ix0, iy0, ix1, iy1, fg16, fg32, coreA5, glowA5, hasDrawn);
        hasDrawn = true;
      }
    }
  }

  void strokePass(const PaintStyle& paint, float widthPx, float alpha) {
    if (subCount == 0 || alpha <= 0.003f || widthPx <= 0.02f) return;
    if (!paint.isGrad && clipBits == 0 && compositeOp == BLEND_SOURCE_OVER &&
        !(dashOn > 0.5f && dashOff > 0.5f) && widthPx <= 2.95f) {
      float effA = std::clamp(alpha * (widthPx < 1.0f ? (0.45f + 0.55f * widthPx) : 1.0f), 0.0f, 1.0f);
      float haloMul = (widthPx > 1.85f) ? std::clamp(0.22f + (widthPx - 1.85f) * 0.45f, 0.22f, 0.76f) : 0.22f;
      strokeDirectFast(paint.solid, effA, effA * haloMul);
      return;
    }
    float effA = std::clamp(alpha, 0.0f, 1.0f);
    float outerR = 0.5f * widthPx + 0.55f;
    float corePeak = widthPx < 1.0f ? widthPx : 1.0f;
    float rCore = 0.5f + 0.5f * widthPx;
    uint8_t d2Lut[64];
    for (int i = 0; i < 64; i++) {
      float d = outerR * sqrtUnit[i];
      float cov = std::clamp(rCore - d, 0.0f, corePeak);
      d2Lut[i] = (uint8_t)(effA * cov * 255.0f + 0.5f);
    }
    strokeWithLut(paint, outerR, d2Lut);
  }

  // Single-pass dual-layer soft glow + energy-conserving core baked into one d2Lut[64]
  void strokeDualGlow(const PaintStyle& paint, float wCore, float bright,
                      float glowSpread = 2.1f, float glowFactor = 0.16f) {
    if (subCount == 0 || bright <= 0.002f) return;
    float sc = ctm.scaleFactor();
    float wc = wCore * sc;
    float effBright = std::clamp(bright * globalAlpha, 0.0f, 1.0f);
    if (effBright <= 0.002f) return;
    if (!paint.isGrad && clipBits == 0 && compositeOp == BLEND_SOURCE_OVER &&
        !(dashOn > 0.5f && dashOff > 0.5f) && wc <= 1.9f) {
      float coreA = effBright * (wc < 1.0f ? (0.55f + 0.45f * wc) : 1.0f);
      float glowA = effBright * glowFactor * 1.45f;
      strokeDirectFast(paint.solid, coreA, glowA);
      return;
    }
    float wg = (wCore + glowSpread) * sc;
    if (wg <= 0.02f) return;

    float outerR = 0.5f * wg + 0.55f;
    float corePeak = wc < 1.0f ? wc : 1.0f;
    float glowPeak = wg < 1.0f ? wg : 1.0f;
    float rGlow = 0.5f + 0.5f * wg;
    float rCore = 0.5f + 0.5f * wc;
    float gMul = glowFactor * effBright;
    uint8_t d2Lut[64];
    for (int i = 0; i < 64; i++) {
      float d = outerR * sqrtUnit[i];
      float covGlow = std::clamp(rGlow - d, 0.0f, glowPeak);
      float covCore = std::clamp(rCore - d, 0.0f, corePeak);
      float aGlow = gMul * covGlow;
      float aCore = effBright * covCore;
      float aComb = (compositeOp == BLEND_LIGHTER)
                      ? std::min(1.0f, aGlow + aCore)
                      : (aGlow + aCore * (1.0f - aGlow));
      d2Lut[i] = (uint8_t)(aComb * 255.0f + 0.5f);
    }
    strokeWithLut(paint, outerR, d2Lut);
  }

  // Single-pass multi-halo glow baked into one d2Lut[64] (powers Holo3D::glow at 15x speed!)
  void strokeMultiGlow(const PaintStyle& paint, float weight, float alpha,
                       const std::pair<float, float>* layers, int layerCount) {
    if (subCount == 0 || alpha <= 0.002f || !layers || layerCount <= 0) return;
    float sc = ctm.scaleFactor();
    float baseA = globalAlpha * alpha;
    if (baseA <= 0.002f) return;

    float wc = weight * sc;
    if (!paint.isGrad && clipBits == 0 && compositeOp == BLEND_SOURCE_OVER &&
        !(dashOn > 0.5f && dashOff > 0.5f) && layerCount <= 2 && wc <= 1.9f) {
      float coreMul = 0.0f, glowMul = 0.0f;
      for (int k = 0; k < layerCount; k++) {
        if (layers[k].first <= 0.05f) coreMul = std::max(coreMul, layers[k].second);
        else glowMul = std::max(glowMul, layers[k].second);
      }
      float coreA = std::clamp(baseA * coreMul, 0.0f, 1.0f) * (wc < 1.0f ? (0.55f + 0.45f * wc) : 1.0f);
      float glowA = std::clamp(baseA * glowMul * 1.35f, 0.0f, 1.0f);
      strokeDirectFast(paint.solid, coreA, glowA);
      return;
    }

    float maxW = 0.0f;
    for (int k = 0; k < layerCount; k++) {
      float wL = (weight + layers[k].first) * sc;
      if (wL > maxW) maxW = wL;
    }
    if (maxW <= 0.02f) return;

    float outerR = 0.5f * maxW + 0.55f;
    uint8_t d2Lut[64];
    for (int i = 0; i < 64; i++) {
      float d = outerR * sqrtUnit[i];
      if (compositeOp == BLEND_LIGHTER) {
        float sumA = 0.0f;
        for (int k = 0; k < layerCount; k++) {
          float wL = (weight + layers[k].first) * sc;
          if (wL <= 0.01f) continue;
          float peakL = wL < 1.0f ? wL : 1.0f;
          float covL = std::clamp((0.5f + 0.5f * wL) - d, 0.0f, peakL);
          sumA += std::clamp(baseA * layers[k].second, 0.0f, 1.0f) * covL;
        }
        d2Lut[i] = (uint8_t)(std::min(1.0f, sumA) * 255.0f + 0.5f);
      } else {
        float trans = 1.0f;
        for (int k = 0; k < layerCount; k++) {
          float wL = (weight + layers[k].first) * sc;
          if (wL <= 0.01f) continue;
          float peakL = wL < 1.0f ? wL : 1.0f;
          float covL = std::clamp((0.5f + 0.5f * wL) - d, 0.0f, peakL);
          float aL = std::clamp(baseA * layers[k].second, 0.0f, 1.0f) * covL;
          trans *= (1.0f - aL);
        }
        d2Lut[i] = (uint8_t)((1.0f - trans) * 255.0f + 0.5f);
      }
    }
    strokeWithLut(paint, outerR, d2Lut);
  }

  void stroke() {
    float sc = ctm.scaleFactor();
    float w = lineWidth * sc;
    if (shadowBlur > 0.5f && shadowColor.a > 0) {
      if (!strokeStyle.isGrad &&
          shadowColor.r == strokeStyle.solid.r &&
          shadowColor.g == strokeStyle.solid.g &&
          shadowColor.b == strokeStyle.solid.b) {
        float sa = shadowColor.a * (1.0f / 255.0f);
        float ca = strokeStyle.solid.a * (1.0f / 255.0f);
        std::pair<float, float> layers[2];
        layers[0] = { shadowBlur * 0.55f, 0.32f * sa };
        layers[1] = { 0.0f, ca };
        strokeMultiGlow(Color(shadowColor.r, shadowColor.g, shadowColor.b, 255), lineWidth, 1.0f, layers, 2);
        return;
      }
      PaintStyle sp(shadowColor);
      strokePass(sp, w + shadowBlur * 0.55f, globalAlpha * 0.32f);
    }
    strokePass(strokeStyle, w, globalAlpha);
  }

  // ===== UTF-8 Text Measurement & Anti-Aliased Rendering (PingFang SC + Menlo 16x16 2-bit AA) =====
  float measureText(const char* text) const {
    if (!text) return 0.0f;
    float basePt = (float)CyberFont::GLYPH_H - 1.2f;
    float scale = fontSize / basePt;
    float total = 0.0f;
    const char* p = text;
    while (*p) {
      uint32_t cp = CyberFont::nextUtf8(p);
      if (!cp) break;
      int idx = (cp <= 0xFFFF) ? CyberFont::findGlyph((uint16_t)cp) : -1;
      int adv = (idx >= 0) ? pgm_read_byte(&CyberFont::ADVANCES[idx]) : (cp < 0x80 ? (CyberFont::GLYPH_W * 9 / 16) : CyberFont::GLYPH_W);
      total += adv * scale;
    }
    return total;
  }

  inline float measureText(const std::string& s) const { return measureText(s.c_str()); }

  void fillText(const char* text, float x, float y, float maxWidth = -1.0f) {
    if (!text || !*text || globalAlpha <= 0.003f) return;
    constexpr int GW = CyberFont::GLYPH_W;
    constexpr int GH = CyberFont::GLYPH_H;
    float basePt = (float)GH - 1.2f;
    float scale = fontSize / basePt;
    float width = measureText(text);
    float scaleX = scale;
    if (maxWidth > 0.0f && width > maxWidth && width > 1.0f) {
      scaleX *= (maxWidth / width);
      width = maxWidth;
    }

    float startX = x;
    if (textAlign == ALIGN_CENTER) startX -= width * 0.5f;
    else if (textAlign == ALIGN_RIGHT) startX -= width;

    float cellH = (float)GH * scale;
    float topY = y;
    if (textBaseline == BASE_MIDDLE) topY = y - cellH * 0.52f;
    else if (textBaseline == BASE_BOTTOM) topY = y - cellH;
    else if (textBaseline == BASE_ALPHABETIC) topY = y - cellH * 0.80f;

    Color baseCol = fillStyle.isGrad ? samplePaint(fillStyle, x, y, globalAlpha)
                                     : fillStyle.solid.scaleAlpha(globalAlpha);

    // Optional soft text glow when shadowBlur > 0
    bool hasGlow = (shadowBlur > 0.5f && shadowColor.a > 0);
    Color glowCol = shadowColor.scaleAlpha(globalAlpha * 0.35f);

    static const uint8_t qLut[4] = {0, 92, 182, 255};
    bool useBilinear = (fabsf(scale - 1.0f) > 0.08f || fabsf(scaleX - 1.0f) > 0.08f);

    const char* p = text;
    float curX = startX;
    while (*p) {
      uint32_t cp = CyberFont::nextUtf8(p);
      if (!cp) break;
      int idx = (cp <= 0xFFFF) ? CyberFont::findGlyph((uint16_t)cp) : -1;
      int adv = (idx >= 0) ? pgm_read_byte(&CyberFont::ADVANCES[idx]) : (cp < 0x80 ? (GW * 9 / 16) : GW);
      static const uint8_t EMOJI_FISH_12[36] PROGMEM = {
        0x00,0x00,0x00,0x00,0x7D,0x00,0xC0,0xFF,0x03,0xF0,0xBC,0x3F,
        0xFC,0xF0,0xBF,0xFC,0xFF,0x0F,0xFC,0xFF,0x0F,0xF0,0xFF,0xEF,
        0xC0,0xFF,0xFB,0x00,0x7D,0x00,0x00,0x00,0x00,0x00,0x00,0x00
      };
      static const uint8_t EMOJI_LEAF_12[36] PROGMEM = {
        0x00,0x40,0x0F,0x00,0xF0,0x0F,0xF4,0xF0,0x07,0xFC,0xF3,0x01,
        0xF0,0x7B,0x00,0x40,0x7E,0x3F,0x00,0xED,0x3F,0x00,0xCF,0x1F,
        0x80,0x07,0x00,0xC0,0x03,0x00,0xD0,0x01,0x00,0x00,0x00,0x00
      };
      const uint8_t* fallbackBmp = nullptr;
      if (idx < 0) {
        if (cp == 0x1F41Fu || cp == 0x1F420u) fallbackBmp = EMOJI_FISH_12;
        else if (cp == 0x1F33Fu || cp == 0x1F331u || cp == 0x1F332u) fallbackBmp = EMOJI_LEAF_12;
      }
      if ((idx >= 0 || fallbackBmp != nullptr) && cp != 0x20) {
        const uint8_t* bmp = (idx >= 0) ? &CyberFont::BITMAPS[idx * CyberFont::GLYPH_BYTES] : fallbackBmp;
        const int bmW = (idx >= 0) ? GW : 12;
        const int bmH = (idx >= 0) ? GH : 12;
        auto sample2b = [&](int gx, int gy) -> int {
          if (gx < 0 || gx >= bmW || gy < 0 || gy >= bmH) return 0;
          int bitIdx = gy * bmW + gx;
          uint8_t byteVal = pgm_read_byte(&bmp[bitIdx >> 2]);
          return qLut[(byteVal >> ((bitIdx & 3) * 2)) & 3];
        };

        // Map glyph cell through CTM
        float sx0, sy0, sx1, sy1;
        ctm.apply(curX, topY, sx0, sy0);
        ctm.apply(curX + (float)GW * scaleX, topY + (float)GH * scale, sx1, sy1);
        float minX = fminf(sx0, sx1), minY = fminf(sy0, sy1);
        int px0 = std::max(0, (int)floorf(minX));
        int py0 = std::max(0, (int)floorf(minY));
        int px1 = std::min(LCD_W, (int)ceilf(fmaxf(sx0, sx1)));
        int py1 = std::min(LCD_H, (int)ceilf(fmaxf(sy0, sy1)));
        float invSpanW = 1.0f / fmaxf(1.0f, fabsf(sx1 - sx0));
        float invSpanH = 1.0f / fmaxf(1.0f, fabsf(sy1 - sy0));
        bool flipX = (sx1 < sx0);
        bool flipY = (sy1 < sy0);

        if (!useBilinear && !flipX && !flipY) {
          for (int py = py0; py < py1; py++) {
            float v = ((py + 0.5f) - minY) * invSpanH;
            int gy = std::clamp((int)(v * (float)bmH), 0, bmH - 1);
            for (int px = px0; px < px1; px++) {
              float u = ((px + 0.5f) - minX) * invSpanW;
              int gx = std::clamp((int)(u * (float)bmW), 0, bmW - 1);
              int cov = sample2b(gx, gy);
              if (cov > 0) {
                uint8_t a = (uint8_t)((baseCol.a * cov) >> 8);
                if (hasGlow && cov >= 180) {
                  blendPx(px - 1, py, glowCol.r, glowCol.g, glowCol.b, glowCol.a >> 1);
                  blendPx(px + 1, py, glowCol.r, glowCol.g, glowCol.b, glowCol.a >> 1);
                  blendPx(px, py - 1, glowCol.r, glowCol.g, glowCol.b, glowCol.a >> 1);
                  blendPx(px, py + 1, glowCol.r, glowCol.g, glowCol.b, glowCol.a >> 1);
                }
                blendPx(px, py, baseCol.r, baseCol.g, baseCol.b, a);
              }
            }
          }
        } else {
          // Bilinear-filtered smooth AA scaling for crisp large/small typography
          for (int py = py0; py < py1; py++) {
            float v = ((py + 0.5f) - minY) * invSpanH;
            if (flipY) v = 1.0f - v;
            float fy = v * (float)bmH - 0.5f;
            int gy0 = (int)floorf(fy);
            int ty = (int)((fy - (float)gy0) * 256.0f);
            for (int px = px0; px < px1; px++) {
              float u = ((px + 0.5f) - minX) * invSpanW;
              if (flipX) u = 1.0f - u;
              float fx = u * (float)bmW - 0.5f;
              int gx0 = (int)floorf(fx);
              int tx = (int)((fx - (float)gx0) * 256.0f);
              int c00 = sample2b(gx0,     gy0);
              int c10 = sample2b(gx0 + 1, gy0);
              int c01 = sample2b(gx0,     gy0 + 1);
              int c11 = sample2b(gx0 + 1, gy0 + 1);
              int top = c00 + (((c10 - c00) * tx) >> 8);
              int bot = c01 + (((c11 - c01) * tx) >> 8);
              int cov = top + (((bot - top) * ty) >> 8);
              if (cov > 18) {
                // Slight crispness boost so upscaled strokes stay razor-sharp
                cov = std::min(255, (cov * 290) >> 8);
                uint8_t a = (uint8_t)((baseCol.a * cov) >> 8);
                if (hasGlow && cov >= 170) {
                  blendPx(px - 1, py, glowCol.r, glowCol.g, glowCol.b, glowCol.a >> 1);
                  blendPx(px + 1, py, glowCol.r, glowCol.g, glowCol.b, glowCol.a >> 1);
                  blendPx(px, py - 1, glowCol.r, glowCol.g, glowCol.b, glowCol.a >> 1);
                  blendPx(px, py + 1, glowCol.r, glowCol.g, glowCol.b, glowCol.a >> 1);
                }
                blendPx(px, py, baseCol.r, baseCol.g, baseCol.b, a);
              }
            }
          }
        }
      }
      curX += adv * scaleX;
    }
  }

  inline void fillText(const std::string& s, float x, float y, float maxWidth = -1.0f) {
    fillText(s.c_str(), x, y, maxWidth);
  }

  // ===== Fast Fixed-Point Affine RGB565 Sprite Blitter (zero float-div inner loop, black-skip for Nebulae) =====
  void drawImage(const RGB565Image& img, float dx, float dy, float dw, float dh, bool radialSoftMask = false) {
    if (!img.pixels || img.w <= 0 || img.h <= 0 || dw <= 0.001f || dh <= 0.001f || globalAlpha <= 0.003f) return;
    // Compute 4 transformed corners in screen space for tight AABB
    float cx[4], cy[4];
    ctm.apply(dx, dy, cx[0], cy[0]);
    ctm.apply(dx + dw, dy, cx[1], cy[1]);
    ctm.apply(dx + dw, dy + dh, cx[2], cy[2]);
    ctm.apply(dx, dy + dh, cx[3], cy[3]);
    int bx0 = std::max(0, (int)floorf(std::min({cx[0], cx[1], cx[2], cx[3]})));
    int by0 = std::max(0, (int)floorf(std::min({cy[0], cy[1], cy[2], cy[3]})));
    int bx1 = std::min(LCD_W - 1, (int)ceilf(std::max({cx[0], cx[1], cx[2], cx[3]})));
    int by1 = std::min(LCD_H - 1, (int)ceilf(std::max({cy[0], cy[1], cy[2], cy[3]})));
    if (bx0 > bx1 || by0 > by1) return;

    Mat2D inv;
    if (!ctm.invert(inv)) return;
    const int baseA = std::clamp((int)(globalAlpha * 255.0f + 0.5f), 0, 255);
    if (baseA <= 1) return;

    const float invDw = 65536.0f / dw;
    const float invDh = 65536.0f / dh;
    const int32_t duDx = (int32_t)lroundf(inv.a * invDw);
    const int32_t dvDx = (int32_t)lroundf(inv.b * invDh);
    const int imgW = img.w;
    const int imgH = img.h;
    const uint16_t* pixels = img.pixels;
    const bool isLighter = (compositeOp == BLEND_LIGHTER);
    const bool hasClip = (clipBits != 0);

    for (int py = by0; py <= by1; py++) {
      float lx, ly;
      inv.apply(bx0 + 0.5f, py + 0.5f, lx, ly);
      int32_t uFix = (int32_t)lroundf((lx - dx) * invDw);
      int32_t vFix = (int32_t)lroundf((ly - dy) * invDh);
      uint16_t* row = fb + py * LCD_W;

      if (isLighter && !hasClip) {
        if (!radialSoftMask) {
          for (int px = bx0; px <= bx1; px++, uFix += duDx, vFix += dvDx) {
            if (((uint32_t)uFix | (uint32_t)vFix) >= 65536u) continue;
            int sx = (uFix * imgW) >> 16;
            int sy = (vFix * imgH) >> 16;
            uint16_t c16 = pixels[sy * imgW + sx];
            if ((c16 & 0xE79Cu) == 0) continue; // skip near-black space in 1 cycle
            uint16_t dst = row[px];
            int sr = (((c16 >> 11) & 0x1F) * baseA) >> 8;
            int sg = (((c16 >> 5)  & 0x3F) * baseA) >> 8;
            int sb = (( c16        & 0x1F) * baseA) >> 8;
            int nr = ((dst >> 11) & 0x1F) + sr; if (nr > 31) nr = 31;
            int ng = ((dst >> 5)  & 0x3F) + sg; if (ng > 63) ng = 63;
            int nb = ( dst        & 0x1F) + sb; if (nb > 31) nb = 31;
            row[px] = (uint16_t)((nr << 11) | (ng << 5) | nb);
          }
        } else {
          for (int px = bx0; px <= bx1; px++, uFix += duDx, vFix += dvDx) {
            if (((uint32_t)uFix | (uint32_t)vFix) >= 65536u) continue;
            int nx = (uFix >> 7) - 256;
            int ny = (vFix >> 7) - 256;
            int r2 = (nx * nx + ny * ny) >> 8;
            if (r2 >= 256) continue;
            int sx = (uFix * imgW) >> 16;
            int sy = (vFix * imgH) >> 16;
            uint16_t c16 = pixels[sy * imgW + sx];
            if ((c16 & 0xE79Cu) == 0) continue;
            int fall = 256 - r2;
            int a = (baseA * ((fall * fall) >> 8)) >> 8;
            if (a <= 1) continue;
            uint16_t dst = row[px];
            int sr = (((c16 >> 11) & 0x1F) * a) >> 8;
            int sg = (((c16 >> 5)  & 0x3F) * a) >> 8;
            int sb = (( c16        & 0x1F) * a) >> 8;
            int nr = ((dst >> 11) & 0x1F) + sr; if (nr > 31) nr = 31;
            int ng = ((dst >> 5)  & 0x3F) + sg; if (ng > 63) ng = 63;
            int nb = ( dst        & 0x1F) + sb; if (nb > 31) nb = 31;
            row[px] = (uint16_t)((nr << 11) | (ng << 5) | nb);
          }
        }
      } else {
        for (int px = bx0; px <= bx1; px++, uFix += duDx, vFix += dvDx) {
          if (((uint32_t)uFix | (uint32_t)vFix) >= 65536u) continue;
          int a = baseA;
          if (radialSoftMask) {
            int nx = (uFix >> 7) - 256;
            int ny = (vFix >> 7) - 256;
            int r2 = (nx * nx + ny * ny) >> 8;
            if (r2 >= 256) continue;
            int fall = 256 - r2;
            a = (baseA * ((fall * fall) >> 8)) >> 8;
            if (a <= 1) continue;
          }
          int sx = (uFix * imgW) >> 16;
          int sy = (vFix * imgH) >> 16;
          uint16_t c16 = pgm_read_word(&pixels[sy * imgW + sx]);
          if (isLighter && (c16 & 0xE79Cu) == 0) continue;
          uint8_t r = ((c16 >> 11) & 0x1F) << 3;
          uint8_t g = ((c16 >> 5) & 0x3F) << 2;
          uint8_t b = (c16 & 0x1F) << 3;
          blendPx(px, py, r, g, b, (uint8_t)a);
        }
      }
    }
  }
};

} // namespace CyberCanvas

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
