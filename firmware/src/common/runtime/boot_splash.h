#pragma once
/*
 * Cybobox · Snappy English-Only Holographic Boot Splash (Platform-Independent)
 * ============================================================================
 * - Pure #000000 holographic background
 * - Centered "Cybobox" neon letters pop sequentially with spring bounce + sparks
 * - Fast diagonal shimmer sweep + smooth fade-out into main carousel (~1.40s total)
 */

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include "../canvas2d.h"
#include "../holo3d.h"
#include "app_interface.h"

namespace HostRuntime {

struct BootSplash {
  static constexpr int EN_COUNT = 7;
  static constexpr int MAX_SPARKS = 64;

  struct Spark {
    bool active = false;
    float x = 0, y = 0;
    float vx = 0, vy = 0;
    float age = 0, life = 0.4f;
    float size = 1.6f;
    uint8_t r = 120, g = 245, b = 255;
  };

  bool active = false;
  float t = 0.0f;
  float totalDur = 1.40f;
  bool enPopped[EN_COUNT] = {};
  uint32_t rng = 0xC7B0B07Au;

  Spark sparks[MAX_SPARKS];
  int sparkCur = 0;

  bool layoutReady = false;
  float enX[EN_COUNT] = {};

  static constexpr float EN_BASE_Y = 120.0f;
  static constexpr float EN_FONT_PX = 56.0f;
  static constexpr float FLOOR_Y = 152.0f;

  static const char* enChar(int i) {
    static const char* const L[EN_COUNT] = { "C", "y", "b", "o", "b", "o", "x" };
    return (i >= 0 && i < EN_COUNT) ? L[i] : "";
  }

  float randf() {
    rng = rng * 1664525u + 1013904223u;
    return (float)((rng >> 8) & 0xFFFFu) / 65535.0f;
  }

  void start() {
    active = true;
    t = 0.0f;
    layoutReady = false;
    sparkCur = 0;
    rng = 0xC7B0B07Au;
    for (int i = 0; i < EN_COUNT; i++) enPopped[i] = false;
    for (int i = 0; i < MAX_SPARKS; i++) sparks[i].active = false;
  }

  void ensureLayout(CyberCanvas::Canvas2D& ctx) {
    if (layoutReady) return;
    ctx.setFont("56px sans-serif");
    float enW[EN_COUNT];
    float totalEn = 0.0f;
    const float enGap = 2.0f;
    for (int i = 0; i < EN_COUNT; i++) {
      enW[i] = ctx.measureText(enChar(i));
      totalEn += enW[i];
      if (i + 1 < EN_COUNT) totalEn += enGap;
    }
    float curX = 160.0f - totalEn * 0.5f;
    for (int i = 0; i < EN_COUNT; i++) {
      enX[i] = curX + enW[i] * 0.5f;
      curX += enW[i] + enGap;
    }
    layoutReady = true;
  }

  void emitPopSparks(float x, float y) {
    for (int k = 0; k < 8; k++) {
      Spark& s = sparks[sparkCur];
      sparkCur = (sparkCur + 1) % MAX_SPARKS;
      float ang = -CyberCanvas::PI_F * (0.12f + 0.76f * randf());
      float spd = 46.0f + randf() * 82.0f;
      s.active = true;
      s.x = x + (randf() - 0.5f) * 14.0f;
      s.y = y + (randf() - 0.5f) * 8.0f;
      s.vx = cosf(ang) * spd;
      s.vy = sinf(ang) * spd - 12.0f;
      s.age = 0.0f;
      s.life = 0.30f + randf() * 0.24f;
      s.size = 1.5f + randf() * 1.6f;
      bool whiteCore = (k % 3 == 0);
      s.r = whiteCore ? 235 : 40;
      s.g = whiteCore ? 255 : 238;
      s.b = 255;
    }
  }

  // Returns optional audio cue name when events fire
  const char* step(float dt, CyberCanvas::Canvas2D* measureCtx = nullptr) {
    if (!active) return nullptr;
    if (measureCtx) ensureLayout(*measureCtx);
    float d = Holo3D::clampf(dt, 0.001f, 0.05f);
    t += d;

    const char* cue = nullptr;

    // Sequential letter pop: 0.04s .. 0.37s
    for (int i = 0; i < EN_COUNT; i++) {
      float t0 = 0.04f + (float)i * 0.055f;
      if (!enPopped[i] && t >= t0 + 0.015f) {
        enPopped[i] = true;
        float lx = layoutReady ? enX[i] : (58.0f + (float)i * 34.0f);
        emitPopSparks(lx, EN_BASE_Y + 6.0f);
        if (i == 0) cue = "boot";
      }
    }

    // Update sparks with gravity
    for (int i = 0; i < MAX_SPARKS; i++) {
      Spark& s = sparks[i];
      if (!s.active) continue;
      s.age += d;
      if (s.age >= s.life) {
        s.active = false;
        continue;
      }
      s.x += s.vx * d;
      s.y += s.vy * d;
      s.vx *= expf(-d * 2.5f);
      s.vy += 185.0f * d;
    }

    if (t >= totalDur) {
      active = false;
    }
    return cue;
  }

  static inline void addPixel565(CyberCanvas::Canvas2D& ctx, int x, int y, int r, int g, int b, int a) {
    if (!ctx.fb || x < 0 || x >= LCD_W || y < 0 || y >= LCD_H || a <= 0) return;
    uint16_t dst = ctx.fb[y * LCD_W + x];
    int dr = ((dst >> 11) & 0x1F) << 3;
    int dg = ((dst >> 5) & 0x3F) << 2;
    int db = (dst & 0x1F) << 3;
    int nr = dr + ((r * a) >> 8); if (nr > 255) nr = 255;
    int ng = dg + ((g * a) >> 8); if (ng > 255) ng = 255;
    int nb = db + ((b * a) >> 8); if (nb > 255) nb = 255;
    ctx.fb[y * LCD_W + x] = (uint16_t)(((nr & 0xF8) << 8) | ((ng & 0xFC) << 3) | (nb >> 3));
  }

  static void drawAdditiveGlowDot(CyberCanvas::Canvas2D& ctx, float fx, float fy, float rad,
                                  uint8_t r, uint8_t g, uint8_t b, float alpha) {
    if (!ctx.fb || alpha <= 0.01f) return;
    int cx = (int)lroundf(fx);
    int cy = (int)lroundf(fy);
    int ir = (int)ceilf(rad);
    if (ir < 1) ir = 1;
    if (ir > 5) ir = 5;
    float invR2 = 1.0f / (rad * rad + 0.01f);
    int baseA = (int)(Holo3D::clampf(alpha, 0.0f, 1.0f) * 255.0f);
    for (int dy = -ir; dy <= ir; dy++) {
      int py = cy + dy;
      if (py < 0 || py >= LCD_H) continue;
      for (int dx = -ir; dx <= ir; dx++) {
        int px = cx + dx;
        if (px < 0 || px >= LCD_W) continue;
        float dist2 = (float)(dx * dx + dy * dy) * invR2;
        if (dist2 >= 1.0f) continue;
        float w = (1.0f - dist2);
        w = w * w;
        int a = (int)(baseA * w);
        if (a > 3) addPixel565(ctx, px, py, r, g, b, a);
      }
    }
  }

  void drawScaledGlyph(CyberCanvas::Canvas2D& ctx, const char* txt, float x, float y,
                       float pivotDy, float sx, float sy, float fontPx,
                       const char* glowCol, const char* mainCol, const char* coreCol,
                       float alpha) {
    if (alpha <= 0.01f || sx <= 0.02f || sy <= 0.02f) return;
    ctx.save();
    ctx.translate(x, y + pivotDy);
    ctx.scale(sx, sy);
    ctx.setTextAlign("center");
    ctx.setTextBaseline("middle");
    char fbuf[24];
    snprintf(fbuf, sizeof(fbuf), "%.0fpx sans-serif", fontPx);
    ctx.setFont(fbuf);

    // 1. Soft luminous neon halo
    ctx.globalAlpha = alpha * 0.25f;
    ctx.fillStyle = glowCol;
    ctx.fillText(txt, -1.5f, -pivotDy);
    ctx.fillText(txt,  1.5f, -pivotDy);
    ctx.fillText(txt,  0.0f, -pivotDy - 1.5f);
    ctx.fillText(txt,  0.0f, -pivotDy + 1.5f);

    // 2. Crisp main letter body
    ctx.globalAlpha = alpha;
    ctx.fillStyle = mainCol;
    ctx.fillText(txt, 0.0f, -pivotDy);

    // 3. Top specular highlight
    if (coreCol && *coreCol) {
      ctx.globalAlpha = alpha * 0.45f;
      ctx.fillStyle = coreCol;
      ctx.fillText(txt, 0.0f, -pivotDy - 0.8f);
    }
    ctx.restore();
  }

  void render(CyberCanvas::Canvas2D& ctx) {
    ctx.resetState();
    ctx.fillStyle = "#000000";
    ctx.fillRect(0, 0, LCD_W, LCD_H);
    ensureLayout(ctx);

    // Smooth global fade-out: 1.05s .. 1.40s
    float masterAlpha = 1.0f;
    if (t > 1.05f) {
      masterAlpha = Holo3D::clampf((totalDur - t) / 0.35f, 0.0f, 1.0f);
      masterAlpha = masterAlpha * masterAlpha * (3.0f - 2.0f * masterAlpha);
    }
    if (masterAlpha <= 0.005f) return;

    // Subtle expanding cyan horizon accent line under "Cybobox"
    float lineProg = Holo3D::clampf(t / 0.55f, 0.0f, 1.0f);
    float lineEase = 1.0f - (1.0f - lineProg) * (1.0f - lineProg);
    float lineW = 112.0f * lineEase;
    if (lineW > 2.0f) {
      auto g = ctx.createLinearGradient(160.0f - lineW, FLOOR_Y, 160.0f + lineW, FLOOR_Y);
      g.addColorStop(0.0f, "rgba(0,220,255,0)");
      g.addColorStop(0.28f, "rgba(0,235,255,0.48)");
      g.addColorStop(0.50f, "rgba(180,252,255,0.82)");
      g.addColorStop(0.72f, "rgba(0,235,255,0.48)");
      g.addColorStop(1.0f, "rgba(0,220,255,0)");
      ctx.globalAlpha = masterAlpha * (0.42f + 0.35f * lineEase);
      ctx.strokeStyle = g;
      ctx.lineWidth = 1.2f;
      ctx.beginPath();
      ctx.moveTo(160.0f - lineW, FLOOR_Y);
      ctx.lineTo(160.0f + lineW, FLOOR_Y);
      ctx.stroke();
    }

    // Fast diagonal shimmer sweep: 0.55s .. 1.05s
    float sweepX = -70.0f + Holo3D::clampf((t - 0.55f) / 0.50f, 0.0f, 1.0f) * 460.0f;
    bool sweepOn = (t >= 0.55f && t <= 1.05f);

    for (int i = 0; i < EN_COUNT; i++) {
      float t0 = 0.04f + (float)i * 0.055f;
      float u = t - t0;
      if (u < 0.0f) continue;

      float y = EN_BASE_Y;
      float sx = 1.0f, sy = 1.0f;
      float a = 1.0f;

      if (u < 0.11f) {
        float p = u / 0.11f;
        float e = 1.0f - (1.0f - p) * (1.0f - p);
        y = Holo3D::lerpf(EN_BASE_Y + 34.0f, EN_BASE_Y - 18.0f, e);
        sx = Holo3D::lerpf(0.28f, 0.84f, e);
        sy = Holo3D::lerpf(0.18f, 1.28f, e);
        a = Holo3D::clampf(u / 0.03f, 0.0f, 1.0f);
      } else if (u < 0.25f) {
        float p = (u - 0.11f) / 0.14f;
        float e = p * p;
        y = Holo3D::lerpf(EN_BASE_Y - 18.0f, EN_BASE_Y + 3.5f, e);
        sx = Holo3D::lerpf(0.84f, 1.20f, e);
        sy = Holo3D::lerpf(1.28f, 0.82f, e);
      } else {
        float s = u - 0.25f;
        float amp = expf(-s * 11.0f);
        float osc = cosf(s * 24.0f);
        y = EN_BASE_Y + 3.5f * osc * amp;
        sx = 1.0f + 0.20f * osc * amp;
        sy = 1.0f - 0.18f * osc * amp;
      }

      bool glint = sweepOn && fabsf(enX[i] - sweepX) < 28.0f;
      const char* mainCol = glint ? "#ffffff" : ((i == 0) ? "#80fbff" : "#3ceeff");
      const char* glowCol = glint ? "#9efbff" : "#00b8ff";
      drawScaledGlyph(ctx, enChar(i), enX[i], y, 16.0f, sx, sy, EN_FONT_PX,
                      glowCol, mainCol, "#ffffff", a * masterAlpha);
    }

    // Additive glowing sparks
    for (int i = 0; i < MAX_SPARKS; i++) {
      const Spark& s = sparks[i];
      if (!s.active) continue;
      float lifeFrac = 1.0f - (s.age / s.life);
      float a = lifeFrac * lifeFrac * masterAlpha;
      drawAdditiveGlowDot(ctx, s.x, s.y, s.size * (0.7f + 0.5f * lifeFrac),
                          s.r, s.g, s.b, a);
    }
  }
};

} // namespace HostRuntime
