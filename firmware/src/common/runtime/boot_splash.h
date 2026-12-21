#pragma once
/*
 * Cybobox 赛博盒子 · 60FPS 全息开机动画引擎 (Platform-Independent)
 * ================================================================
 * - 纯黑 #000000 全息背景
 * - 大号「Cybobox」英文字母依次弹跳弹出（高跃拉伸 -> 落地回弹压缩 -> 弹性收敛 + 青白霓虹星火）
 * - 大号「赛博盒子」汉字依次高空重摔落下（加速下坠残影 -> 砸地重压扁平 + 镜头微震 + 冲击波尘星 + 二次弹跳）
 * - 落地后全局扫光高光并丝滑淡出进入主桌面轮盘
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
  static constexpr int CN_COUNT = 4;
  static constexpr int MAX_SPARKS = 96;
  static constexpr int MAX_WAVES = 6;

  struct Spark {
    bool active = false;
    float x = 0, y = 0;
    float vx = 0, vy = 0;
    float age = 0, life = 0.5f;
    float size = 1.6f;
    uint8_t r = 120, g = 245, b = 255;
  };

  struct ShockWave {
    bool active = false;
    float x = 160, y = 186;
    float age = 0, life = 0.36f;
    float maxRx = 42.0f;
  };

  bool active = false;
  float t = 0.0f;
  float totalDur = 3.25f;
  bool enPopped[EN_COUNT] = {};
  bool cnSlammed[CN_COUNT] = {};
  float shakeAmp = 0.0f;
  float shakePhase = 0.0f;
  float floorGlow = 0.0f;
  uint32_t rng = 0xC7B0B07Au;

  Spark sparks[MAX_SPARKS];
  ShockWave waves[MAX_WAVES];
  int sparkCur = 0;
  int waveCur = 0;

  // Precomputed horizontal centers (computed cleanly on first render or reset)
  bool layoutReady = false;
  float enX[EN_COUNT] = {};
  float cnX[CN_COUNT] = {};

  static constexpr float EN_BASE_Y = 78.0f;
  static constexpr float CN_BASE_Y = 162.0f;
  static constexpr float CN_FLOOR_Y = 188.0f;
  static constexpr float EN_FONT_PX = 56.0f;
  static constexpr float CN_FONT_PX = 48.0f;

  static const char* enChar(int i) {
    static const char* const L[EN_COUNT] = { "C", "y", "b", "o", "b", "o", "x" };
    return (i >= 0 && i < EN_COUNT) ? L[i] : "";
  }

  static const char* cnChar(int i) {
    static const char* const C[CN_COUNT] = { "赛", "博", "盒", "子" };
    return (i >= 0 && i < CN_COUNT) ? C[i] : "";
  }

  float randf() {
    rng = rng * 1664525u + 1013904223u;
    return (float)((rng >> 8) & 0xFFFFu) / 65535.0f;
  }

  void start() {
    active = true;
    t = 0.0f;
    shakeAmp = 0.0f;
    shakePhase = 0.0f;
    floorGlow = 0.0f;
    layoutReady = false;
    sparkCur = 0;
    waveCur = 0;
    rng = 0xC7B0B07Au;
    for (int i = 0; i < EN_COUNT; i++) enPopped[i] = false;
    for (int i = 0; i < CN_COUNT; i++) cnSlammed[i] = false;
    for (int i = 0; i < MAX_SPARKS; i++) sparks[i].active = false;
    for (int i = 0; i < MAX_WAVES; i++) waves[i].active = false;
  }

  void ensureLayout(CyberCanvas::Canvas2D& ctx) {
    if (layoutReady) return;
    // Measure exact letter advances for crisp balanced kerning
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

    ctx.setFont("48px sans-serif");
    float cnW[CN_COUNT];
    float totalCn = 0.0f;
    const float cnGap = 8.0f;
    for (int i = 0; i < CN_COUNT; i++) {
      cnW[i] = ctx.measureText(cnChar(i));
      totalCn += cnW[i];
      if (i + 1 < CN_COUNT) totalCn += cnGap;
    }
    curX = 160.0f - totalCn * 0.5f;
    for (int i = 0; i < CN_COUNT; i++) {
      cnX[i] = curX + cnW[i] * 0.5f;
      curX += cnW[i] + cnGap;
    }
    layoutReady = true;
  }

  void emitPopSparks(float x, float y) {
    for (int k = 0; k < 8; k++) {
      Spark& s = sparks[sparkCur];
      sparkCur = (sparkCur + 1) % MAX_SPARKS;
      float ang = -CyberCanvas::PI_F * (0.15f + 0.70f * randf());
      float spd = 48.0f + randf() * 78.0f;
      s.active = true;
      s.x = x + (randf() - 0.5f) * 14.0f;
      s.y = y + (randf() - 0.5f) * 8.0f;
      s.vx = cosf(ang) * spd;
      s.vy = sinf(ang) * spd - 14.0f;
      s.age = 0.0f;
      s.life = 0.38f + randf() * 0.28f;
      s.size = 1.6f + randf() * 1.7f;
      bool whiteCore = (k % 3 == 0);
      s.r = whiteCore ? 235 : 40;
      s.g = whiteCore ? 255 : 238;
      s.b = 255;
    }
  }

  void emitSlamBurst(float x, float y) {
    // Horizontal floor shockwave
    ShockWave& w = waves[waveCur];
    waveCur = (waveCur + 1) % MAX_WAVES;
    w.active = true;
    w.x = x;
    w.y = y;
    w.age = 0.0f;
    w.life = 0.38f;
    w.maxRx = 52.0f;

    // Impact dust & golden sparks shooting sideways + slightly up
    for (int k = 0; k < 16; k++) {
      Spark& s = sparks[sparkCur];
      sparkCur = (sparkCur + 1) % MAX_SPARKS;
      float side = (k & 1) ? 1.0f : -1.0f;
      s.active = true;
      s.x = x + side * (4.0f + randf() * 14.0f);
      s.y = y - randf() * 4.0f;
      s.vx = side * (46.0f + randf() * 105.0f);
      s.vy = -(28.0f + randf() * 76.0f);
      s.age = 0.0f;
      s.life = 0.40f + randf() * 0.30f;
      s.size = 1.7f + randf() * 1.9f;
      bool cyanTint = (k % 4 == 0);
      s.r = cyanTint ? 90 : 255;
      s.g = cyanTint ? 245 : (uint8_t)(195 + (k % 3) * 20);
      s.b = cyanTint ? 255 : 95;
    }
  }

  // Returns optional audio cue name ("click" / "enter") when events fire
  const char* step(float dt, CyberCanvas::Canvas2D* measureCtx = nullptr) {
    if (!active) return nullptr;
    if (measureCtx) ensureLayout(*measureCtx);
    float d = Holo3D::clampf(dt, 0.001f, 0.05f);
    t += d;

    const char* cue = nullptr;

    // Phase 1: English letters jump out sequentially (0.08s .. 0.62s)
    for (int i = 0; i < EN_COUNT; i++) {
      float t0 = 0.08f + (float)i * 0.085f;
      if (!enPopped[i] && t >= t0 + 0.02f) {
        enPopped[i] = true;
        float lx = layoutReady ? enX[i] : (58.0f + (float)i * 34.0f);
        emitPopSparks(lx, EN_BASE_Y + 8.0f);
        if (i == 0) cue = "boot";
      }
    }

    // Phase 2: Chinese characters slam down from top (0.90s .. 1.38s)
    const float fallDur = 0.22f;
    for (int k = 0; k < CN_COUNT; k++) {
      float t0 = 0.90f + (float)k * 0.145f;
      if (!cnSlammed[k] && t >= t0 + fallDur) {
        cnSlammed[k] = true;
        float cx = layoutReady ? cnX[k] : (78.0f + (float)k * 54.0f);
        emitSlamBurst(cx, CN_FLOOR_Y);
        shakeAmp = 4.6f;
        shakePhase = 0.0f;
        floorGlow = fminf(1.0f, floorGlow + 0.30f);
        cue = "click";
      }
    }

    // Update screen shake
    if (shakeAmp > 0.05f) {
      shakePhase += d * 68.0f;
      shakeAmp *= expf(-d * 14.5f);
      if (shakeAmp < 0.05f) shakeAmp = 0.0f;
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
      s.vx *= expf(-d * 2.2f);
      s.vy += 175.0f * d;
    }

    // Update floor shockwaves
    for (int i = 0; i < MAX_WAVES; i++) {
      ShockWave& w = waves[i];
      if (!w.active) continue;
      w.age += d;
      if (w.age >= w.life) w.active = false;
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

    // 1. Soft luminous neon halo (4-way subtle bloom)
    ctx.globalAlpha = alpha * 0.24f;
    ctx.fillStyle = glowCol;
    ctx.fillText(txt, -1.5f, -pivotDy);
    ctx.fillText(txt,  1.5f, -pivotDy);
    ctx.fillText(txt,  0.0f, -pivotDy - 1.5f);
    ctx.fillText(txt,  0.0f, -pivotDy + 1.5f);

    // 2. Crisp main letter/character body
    ctx.globalAlpha = alpha;
    ctx.fillStyle = mainCol;
    ctx.fillText(txt, 0.0f, -pivotDy);

    // 3. Top-edge bright specular highlight for dimensional holographic pop
    if (coreCol && *coreCol) {
      ctx.globalAlpha = alpha * 0.42f;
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

    // Smooth global fade-out in the final 0.38s
    float masterAlpha = 1.0f;
    if (t > totalDur - 0.38f) {
      masterAlpha = Holo3D::clampf((totalDur - t) / 0.38f, 0.0f, 1.0f);
      masterAlpha = masterAlpha * masterAlpha * (3.0f - 2.0f * masterAlpha);
    }
    if (masterAlpha <= 0.005f) return;

    // Micro camera shake when Chinese characters slam onto the floor
    float shakeY = (shakeAmp > 0.05f) ? (sinf(shakePhase) * shakeAmp) : 0.0f;
    float shakeX = (shakeAmp > 0.05f) ? (cosf(shakePhase * 0.73f) * shakeAmp * 0.35f) : 0.0f;

    ctx.save();
    ctx.translate(shakeX, shakeY);

    // Subtle holographic horizon floor line that lights up as Chinese characters slam down
    if (floorGlow > 0.01f) {
      float lineW = 128.0f * Holo3D::clampf(floorGlow, 0.0f, 1.0f);
      auto g = ctx.createLinearGradient(160.0f - lineW, CN_FLOOR_Y, 160.0f + lineW, CN_FLOOR_Y);
      g.addColorStop(0.0f, "rgba(0,220,255,0)");
      g.addColorStop(0.28f, "rgba(0,235,255,0.55)");
      g.addColorStop(0.50f, "rgba(255,222,122,0.85)");
      g.addColorStop(0.72f, "rgba(0,235,255,0.55)");
      g.addColorStop(1.0f, "rgba(0,220,255,0)");
      ctx.globalAlpha = masterAlpha * (0.45f + 0.35f * floorGlow);
      ctx.strokeStyle = g;
      ctx.lineWidth = 1.5f;
      ctx.beginPath();
      ctx.moveTo(160.0f - lineW, CN_FLOOR_Y + 2.0f);
      ctx.lineTo(160.0f + lineW, CN_FLOOR_Y + 2.0f);
      ctx.stroke();
    }

    // Floor impact shockwave ellipses
    for (int i = 0; i < MAX_WAVES; i++) {
      const ShockWave& w = waves[i];
      if (!w.active) continue;
      float p = Holo3D::clampf(w.age / w.life, 0.0f, 1.0f);
      float ease = 1.0f - (1.0f - p) * (1.0f - p);
      float rx = 8.0f + w.maxRx * ease;
      float ry = 2.0f + 5.5f * ease;
      float a = (1.0f - p) * (1.0f - p) * masterAlpha * 0.85f;
      ctx.save();
      ctx.globalAlpha = a;
      ctx.strokeStyle = "#ffd970";
      ctx.lineWidth = 1.8f * (1.0f - p * 0.6f);
      ctx.beginPath();
      ctx.ellipse(w.x, w.y + 1.0f, rx, ry, 0.0f, 0.0f, CyberCanvas::TAU);
      ctx.stroke();
      ctx.restore();
    }

    // ===== ROW 1: "Cybobox" — Letters Jump/Pop Out Sequentially! =====
    // Diagonal shimmer sweep across completed logo (t = 1.95s .. 2.70s)
    float sweepX = -90.0f + Holo3D::clampf((t - 1.95f) / 0.72f, 0.0f, 1.0f) * 480.0f;
    bool sweepOn = (t >= 1.95f && t <= 2.75f);

    for (int i = 0; i < EN_COUNT; i++) {
      float t0 = 0.08f + (float)i * 0.085f;
      float u = t - t0;
      if (u < 0.0f) continue;

      float y = EN_BASE_Y;
      float sx = 1.0f, sy = 1.0f;
      float a = 1.0f;

      if (u < 0.14f) {
        // Explosive spring launch UP from below!
        float p = u / 0.14f;
        float e = 1.0f - (1.0f - p) * (1.0f - p);
        y = Holo3D::lerpf(EN_BASE_Y + 42.0f, EN_BASE_Y - 22.0f, e);
        sx = Holo3D::lerpf(0.22f, 0.80f, e);
        sy = Holo3D::lerpf(0.14f, 1.34f, e);
        a = Holo3D::clampf(u / 0.04f, 0.0f, 1.0f);
      } else if (u < 0.34f) {
        // Arc down from jump apex & land with juicy squash
        float p = (u - 0.14f) / 0.20f;
        float e = p * p;
        y = Holo3D::lerpf(EN_BASE_Y - 22.0f, EN_BASE_Y + 4.5f, e);
        sx = Holo3D::lerpf(0.80f, 1.24f, e);
        sy = Holo3D::lerpf(1.34f, 0.78f, e);
      } else {
        // Elastic damped settle
        float s = u - 0.34f;
        float amp = expf(-s * 9.0f);
        float osc = cosf(s * 22.0f);
        y = EN_BASE_Y + 4.5f * osc * amp;
        sx = 1.0f + 0.24f * osc * amp;
        sy = 1.0f - 0.22f * osc * amp;
      }

      // Subtle shimmer boost when light sweep passes this letter
      bool glint = sweepOn && fabsf(enX[i] - sweepX) < 26.0f;
      const char* mainCol = glint ? "#ffffff" : ((i == 0) ? "#80fbff" : "#3ceeff");
      const char* glowCol = glint ? "#9efbff" : "#00b8ff";
      drawScaledGlyph(ctx, enChar(i), enX[i], y, 16.0f, sx, sy, EN_FONT_PX,
                      glowCol, mainCol, "#ffffff", a * masterAlpha);
    }

    // ===== ROW 2: "赛博盒子" — Chinese Characters Slam Down Heavily! =====
    const float fallDur = 0.22f;
    for (int k = 0; k < CN_COUNT; k++) {
      float t0 = 0.90f + (float)k * 0.145f;
      float u = t - t0;
      if (u < 0.0f) continue;

      float y = CN_BASE_Y;
      float sx = 1.0f, sy = 1.0f;
      float pivotDy = 22.0f; // bottom edge pivot so squash plants cleanly onto CN_FLOOR_Y!

      if (u < fallDur) {
        // Heavy gravity drop from above the top of the screen
        float p = u / fallDur;
        float p2 = p * p;
        y = Holo3D::lerpf(-42.0f, CN_BASE_Y, p2);
        sx = Holo3D::lerpf(0.94f, 0.78f, p);
        sy = Holo3D::lerpf(1.06f, 1.32f, p);

        // Motion-blur ghost trails above the plummeting character
        if (p > 0.22f) {
          float speedTrail = 14.0f + 22.0f * p;
          drawScaledGlyph(ctx, cnChar(k), cnX[k], y - speedTrail * 1.45f, pivotDy, sx * 0.94f, sy,
                          CN_FONT_PX, "#ff9922", "#ffd566", nullptr, 0.14f * p * masterAlpha);
          drawScaledGlyph(ctx, cnChar(k), cnX[k], y - speedTrail * 0.72f, pivotDy, sx * 0.97f, sy,
                          CN_FONT_PX, "#ff9922", "#ffe088", nullptr, 0.28f * p * masterAlpha);
        }
      } else {
        float s = u - fallDur;
        if (s < 0.10f) {
          // Heavy impact squash flat onto the floor!
          float q = sinf((s / 0.10f) * CyberCanvas::PI_F);
          y = CN_BASE_Y;
          sx = 1.0f + 0.44f * q;
          sy = 1.0f - 0.40f * q;
        } else if (s < 0.29f) {
          // Weighty rebound hop
          float p = (s - 0.10f) / 0.19f;
          float arc = sinf(p * CyberCanvas::PI_F);
          y = CN_BASE_Y - 14.0f * arc;
          sx = 1.0f - 0.12f * arc;
          sy = 1.0f + 0.15f * arc;
        } else if (s < 0.37f) {
          // Second heavy thud squash
          float q = sinf(((s - 0.29f) / 0.08f) * CyberCanvas::PI_F);
          y = CN_BASE_Y;
          sx = 1.0f + 0.18f * q;
          sy = 1.0f - 0.16f * q;
        } else if (s < 0.48f) {
          // Tiny micro-hop before resting heavy
          float p = (s - 0.37f) / 0.11f;
          y = CN_BASE_Y - 3.5f * sinf(p * CyberCanvas::PI_F);
        } else {
          y = CN_BASE_Y;
        }
      }

      bool glint = sweepOn && fabsf(cnX[k] - (sweepX - 36.0f)) < 28.0f;
      const char* mainCol = glint ? "#ffffff" : "#ffd666";
      const char* glowCol = glint ? "#ffe89e" : "#ff8c1a";
      drawScaledGlyph(ctx, cnChar(k), cnX[k], y, pivotDy, sx, sy, CN_FONT_PX,
                      glowCol, mainCol, "#fff9e0", masterAlpha);
    }

    // Additive glowing sparks (pop sparks + slam impact dust)
    for (int i = 0; i < MAX_SPARKS; i++) {
      const Spark& s = sparks[i];
      if (!s.active) continue;
      float lifeFrac = 1.0f - (s.age / s.life);
      float a = lifeFrac * lifeFrac * masterAlpha;
      drawAdditiveGlowDot(ctx, s.x + shakeX, s.y + shakeY, s.size * (0.7f + 0.5f * lifeFrac),
                          s.r, s.g, s.b, a);
    }

    ctx.restore();
  }
};

} // namespace HostRuntime
