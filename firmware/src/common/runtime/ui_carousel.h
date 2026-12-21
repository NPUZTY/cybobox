#pragma once
/*
 * CyberAquarium Runtime · 全息主桌面轮盘与系统设置 UI 渲染层 (Platform-Independent)
 */

namespace HostRuntime {

// ===== 零额外 RAM 中心向外原地帧缓冲缩放器 (保留 1px 全息霓虹线框高亮，外部填充纯黑 0x0000) =====
inline uint16_t blendNeonQuad565(uint16_t c0, uint16_t c1, uint16_t c2, uint16_t c3) {
  uint32_t r0 = (c0 >> 11) & 0x1Fu, g0 = (c0 >> 5) & 0x3Fu, b0 = c0 & 0x1Fu;
  uint32_t r1 = (c1 >> 11) & 0x1Fu, g1 = (c1 >> 5) & 0x3Fu, b1 = c1 & 0x1Fu;
  uint32_t r2 = (c2 >> 11) & 0x1Fu, g2 = (c2 >> 5) & 0x3Fu, b2 = c2 & 0x1Fu;
  uint32_t r3 = (c3 >> 11) & 0x1Fu, g3 = (c3 >> 5) & 0x3Fu, b3 = c3 & 0x1Fu;

  uint32_t rMax = r0 > r1 ? r0 : r1; if (r2 > rMax) rMax = r2; if (r3 > rMax) rMax = r3;
  uint32_t gMax = g0 > g1 ? g0 : g1; if (g2 > gMax) gMax = g2; if (g3 > gMax) gMax = g3;
  uint32_t bMax = b0 > b1 ? b0 : b1; if (b2 > bMax) bMax = b2; if (b3 > bMax) bMax = b3;

  uint32_t rAvg = (r0 + r1 + r2 + r3 + 2u) >> 2;
  uint32_t gAvg = (g0 + g1 + g2 + g3 + 2u) >> 2;
  uint32_t bAvg = (b0 + b1 + b2 + b3 + 2u) >> 2;

  // 50% 均值 + 50% 峰值：既平滑抗锯齿，又确保 1px 霓虹细线缩略为小图后依然清晰明亮!
  uint32_t r = (rAvg + rMax) >> 1;
  uint32_t g = (gAvg + gMax) >> 1;
  uint32_t b = (bAvg + bMax) >> 1;
  return (uint16_t)((r << 11) | (g << 5) | b);
}

inline void scaleFramebufferRowInPlace(uint16_t* fb, int y, int sy0, int sy1, int32_t invSQ16) {
  uint16_t* dstRow = fb + y * LCD_W;
  if (sy0 < 0 || sy0 >= LCD_H) {
    memset(dstRow, 0, LCD_W * sizeof(uint16_t));
    return;
  }
  const uint16_t* srcRow0 = fb + sy0 * LCD_W;
  const uint16_t* srcRow1 = fb + sy1 * LCD_W;

  // 左半行: x 从 ZOOM_PIVOT_X 递减到 0 (纯 Q16 整数步进，零 floorf)
  int32_t sxQ16 = ((int32_t)ZOOM_PIVOT_X << 16) + 32768;
  for (int x = ZOOM_PIVOT_X; x >= 0; x--) {
    int sx0 = (int)(sxQ16 >> 16);
    sxQ16 -= invSQ16;
    if (sx0 < 0 || sx0 >= LCD_W) {
      dstRow[x] = 0x0000;
    } else {
      int sx1 = (sx0 > 0) ? (sx0 - 1) : 0;
      dstRow[x] = blendNeonQuad565(srcRow0[sx0], srcRow0[sx1], srcRow1[sx0], srcRow1[sx1]);
    }
  }
  // 右半行: x 从 ZOOM_PIVOT_X + 1 递增到 LCD_W - 1
  sxQ16 = ((int32_t)ZOOM_PIVOT_X << 16) + invSQ16 + 32768;
  for (int x = ZOOM_PIVOT_X + 1; x < LCD_W; x++) {
    int sx0 = (int)(sxQ16 >> 16);
    sxQ16 += invSQ16;
    if (sx0 < 0 || sx0 >= LCD_W) {
      dstRow[x] = 0x0000;
    } else {
      int sx1 = (sx0 + 1 < LCD_W) ? (sx0 + 1) : (LCD_W - 1);
      dstRow[x] = blendNeonQuad565(srcRow0[sx0], srcRow0[sx1], srcRow1[sx0], srcRow1[sx1]);
    }
  }
}

inline void scaleFramebufferInPlace(uint16_t* fb, float scale) {
  if (!fb || scale >= 0.996f) return;
  float s = Holo3D::clampf(scale, 0.25f, 0.996f);
  int32_t invSQ16 = (int32_t)((65536.0f / s) + 0.5f);

  // 上半屏: y 从 ZOOM_PIVOT_Y 递减到 0
  int32_t syQ16 = ((int32_t)ZOOM_PIVOT_Y << 16) + 32768;
  for (int y = ZOOM_PIVOT_Y; y >= 0; y--) {
    int sy0 = (int)(syQ16 >> 16);
    syQ16 -= invSQ16;
    int sy1 = (sy0 > 0) ? (sy0 - 1) : 0;
    scaleFramebufferRowInPlace(fb, y, sy0, sy1, invSQ16);
  }
  // 下半屏: y 从 ZOOM_PIVOT_Y + 1 递增到 LCD_H - 1
  syQ16 = ((int32_t)ZOOM_PIVOT_Y << 16) + invSQ16 + 32768;
  for (int y = ZOOM_PIVOT_Y + 1; y < LCD_H; y++) {
    int sy0 = (int)(syQ16 >> 16);
    syQ16 += invSQ16;
    int sy1 = (sy0 + 1 < LCD_H) ? (sy0 + 1) : (LCD_H - 1);
    scaleFramebufferRowInPlace(fb, y, sy0, sy1, invSQ16);
  }
}

// 极速 Q16 定点缩略图缩放贴图（供进出应用缩放动画全程 60FPS 零掉帧，单帧 <1.5ms）
inline void blitScaledThumbToFb(uint16_t* dstFb, const uint16_t* thumb, int thumbW, int thumbH, float scale) {
  if (!dstFb) return;
  memset(dstFb, 0, LCD_W * LCD_H * sizeof(uint16_t));
  if (!thumb || thumbW <= 0 || thumbH <= 0) return;

  float s = Holo3D::clampf(scale, 0.25f, 1.0f);
  int dstW = (int)(LCD_W * s + 0.5f);
  int dstH = (int)(LCD_H * s + 0.5f);
  if (dstW < 1) dstW = 1;
  if (dstH < 1) dstH = 1;
  int dstX = (int)(ZOOM_PIVOT_X * (1.0f - s) + 0.5f);
  int dstY = (int)(ZOOM_PIVOT_Y * (1.0f - s) + 0.5f);

  int y0 = (dstY < 0) ? 0 : dstY;
  int y1 = (dstY + dstH > LCD_H) ? LCD_H : (dstY + dstH);
  int x0 = (dstX < 0) ? 0 : dstX;
  int x1 = (dstX + dstW > LCD_W) ? LCD_W : (dstX + dstW);
  if (x0 >= x1 || y0 >= y1) return;

  uint32_t stepXQ16 = ((uint32_t)thumbW << 16) / (uint32_t)dstW;
  uint32_t stepYQ16 = ((uint32_t)thumbH << 16) / (uint32_t)dstH;
  uint32_t baseXQ16 = (uint32_t)(x0 - dstX) * stepXQ16;
  uint32_t syQ16    = (uint32_t)(y0 - dstY) * stepYQ16;

  for (int y = y0; y < y1; y++) {
    int sy = (int)(syQ16 >> 16);
    if (sy >= thumbH) sy = thumbH - 1;
    syQ16 += stepYQ16;
    const uint16_t* srcRow = thumb + sy * thumbW;
    uint16_t* dstRow = dstFb + y * LCD_W;
    uint32_t sxQ16 = baseXQ16;
    for (int x = x0; x < x1; x++) {
      int sx = (int)(sxQ16 >> 16);
      if (sx >= thumbW) sx = thumbW - 1;
      dstRow[x] = srcRow[sx];
      sxQ16 += stepXQ16;
    }
  }
}

// ===== 公共矢量几何与全套应用/设置定制图标渲染器 (主机与原生视觉验收 100% 共用) =====
inline void traceRoundRect(CyberCanvas::Canvas2D& ctx, float x, float y, float w, float h, float r) {
  float rr = fminf(r, fminf(w * 0.5f, h * 0.5f));
  ctx.beginPath();
  ctx.moveTo(x + rr, y);
  ctx.lineTo(x + w - rr, y);
  ctx.arcTo(x + w, y, x + w, y + rr, rr);
  ctx.lineTo(x + w, y + h - rr);
  ctx.arcTo(x + w, y + h, x + w - rr, y + h, rr);
  ctx.lineTo(x + rr, y + h);
  ctx.arcTo(x, y + h, x, y + h - rr, rr);
  ctx.lineTo(x, y + rr);
  ctx.arcTo(x, y, x + rr, y, rr);
  ctx.closePath();
}

inline void drawVectorArrow(CyberCanvas::Canvas2D& ctx, float cx, float cy, int dir, const char* color, float alpha, float sz = 3.6f) {
  ctx.save();
  ctx.globalAlpha = alpha;
  ctx.fillStyle = color;
  ctx.beginPath();
  if (dir < 0) {
    ctx.moveTo(cx - sz * 0.9f, cy);
    ctx.lineTo(cx + sz * 0.7f, cy - sz);
    ctx.lineTo(cx + sz * 0.7f, cy + sz);
  } else {
    ctx.moveTo(cx + sz * 0.9f, cy);
    ctx.lineTo(cx - sz * 0.7f, cy - sz);
    ctx.lineTo(cx - sz * 0.7f, cy + sz);
  }
  ctx.closePath();
  ctx.fill();
  ctx.restore();
}

inline void drawCarouselIcon(
    CyberCanvas::Canvas2D& ctx,
    const char* id,
    float cx,
    float cy,
    float r,
    const char* color,
    float phaseSec = 0.0f,
    bool offState = false) {
  if (!id) id = "settings";
  ctx.save();
  ctx.strokeStyle = color;
  ctx.fillStyle = color;
  ctx.lineWidth = fmaxf(1.2f, r * 0.13f);

  if (strcmp(id, "aquarium") == 0) {
    // 灵动小鱼矢量图标
    ctx.beginPath();
    ctx.ellipse(cx - r * 0.16f, cy, r * 0.62f, r * 0.38f, 0.0f, 0.0f, CyberCanvas::TAU);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(cx + r * 0.42f, cy);
    ctx.lineTo(cx + r * 0.86f, cy - r * 0.36f);
    ctx.lineTo(cx + r * 0.86f, cy + r * 0.36f);
    ctx.closePath();
    ctx.stroke();
    Holo3D::disc(ctx, cx - r * 0.42f, cy - r * 0.08f, fmaxf(1.1f, r * 0.10f), "#ffffff", 0.95f);
  } else if (strcmp(id, "nixie") == 0) {
    // 辉光管时钟矢量图标
    ctx.beginPath();
    ctx.arc(cx, cy, r * 0.78f, 0.0f, CyberCanvas::TAU);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(cx, cy - r * 0.46f);
    ctx.lineTo(cx, cy);
    ctx.lineTo(cx + r * 0.36f, cy + r * 0.20f);
    ctx.stroke();
  } else if (strcmp(id, "bikini") == 0) {
    // 水母矢量图标
    ctx.beginPath();
    ctx.arc(cx, cy - r * 0.12f, r * 0.60f, CyberCanvas::PI_F, CyberCanvas::TAU);
    ctx.closePath();
    ctx.stroke();
    for (int k = -1; k <= 1; k++) {
      float tx = cx + k * r * 0.32f;
      ctx.beginPath();
      ctx.moveTo(tx, cy - r * 0.10f);
      ctx.lineTo(tx - r * 0.08f, cy + r * 0.36f);
      ctx.lineTo(tx + r * 0.06f, cy + r * 0.72f);
      ctx.stroke();
    }
  } else if (strcmp(id, "flora") == 0) {
    // 五瓣花朵与嫩叶矢量图标
    for (int k = 0; k < 5; k++) {
      float a = k * (CyberCanvas::TAU / 5.0f) - 1.57f;
      ctx.beginPath();
      ctx.arc(cx + cosf(a) * r * 0.34f, cy - r * 0.14f + sinf(a) * r * 0.34f, r * 0.24f, 0.0f, CyberCanvas::TAU);
      ctx.stroke();
    }
    Holo3D::disc(ctx, cx, cy - r * 0.14f, fmaxf(1.3f, r * 0.16f), "#ffc94d", 0.95f);
    ctx.beginPath();
    ctx.moveTo(cx, cy + r * 0.22f);
    ctx.lineTo(cx, cy + r * 0.82f);
    ctx.stroke();
  } else if (strcmp(id, "aerospace") == 0) {
    // 航天火箭矢量图标
    ctx.beginPath();
    ctx.moveTo(cx, cy - r * 0.85f);
    ctx.lineTo(cx + r * 0.34f, cy - r * 0.15f);
    ctx.lineTo(cx + r * 0.30f, cy + r * 0.45f);
    ctx.lineTo(cx - r * 0.30f, cy + r * 0.45f);
    ctx.lineTo(cx - r * 0.34f, cy - r * 0.15f);
    ctx.closePath();
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(cx - r * 0.32f, cy + r * 0.18f); ctx.lineTo(cx - r * 0.68f, cy + r * 0.54f);
    ctx.moveTo(cx + r * 0.32f, cy + r * 0.18f); ctx.lineTo(cx + r * 0.68f, cy + r * 0.54f);
    ctx.stroke();
    Holo3D::disc(ctx, cx, cy + r * 0.70f, fmaxf(1.3f, r * 0.18f), "#ffc94d", 0.9f);
  } else if (strcmp(id, "cat") == 0) {
    // 萌猫耳朵头像矢量图标
    ctx.beginPath();
    ctx.arc(cx, cy + r * 0.12f, r * 0.56f, 0.0f, CyberCanvas::TAU);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(cx - r * 0.50f, cy - r * 0.20f);
    ctx.lineTo(cx - r * 0.62f, cy - r * 0.78f);
    ctx.lineTo(cx - r * 0.14f, cy - r * 0.40f);
    ctx.moveTo(cx + r * 0.50f, cy - r * 0.20f);
    ctx.lineTo(cx + r * 0.62f, cy - r * 0.78f);
    ctx.lineTo(cx + r * 0.14f, cy - r * 0.40f);
    ctx.stroke();
  } else if (strcmp(id, "seasons") == 0) {
    // 六角晶雪花矢量图标
    for (int k = 0; k < 3; k++) {
      float a = k * (CyberCanvas::PI_F / 3.0f);
      float dx = cosf(a) * r * 0.78f, dy = sinf(a) * r * 0.78f;
      ctx.beginPath();
      ctx.moveTo(cx - dx, cy - dy);
      ctx.lineTo(cx + dx, cy + dy);
      ctx.stroke();
    }
    Holo3D::disc(ctx, cx, cy, fmaxf(1.2f, r * 0.16f), "#ffffff", 0.95f);
  } else if (strcmp(id, "lyric") == 0) {
    // 双八分音符矢量图标
    ctx.beginPath();
    ctx.moveTo(cx - r * 0.30f, cy + r * 0.44f);
    ctx.lineTo(cx - r * 0.30f, cy - r * 0.52f);
    ctx.lineTo(cx + r * 0.48f, cy - r * 0.68f);
    ctx.lineTo(cx + r * 0.48f, cy + r * 0.28f);
    ctx.stroke();
    Holo3D::disc(ctx, cx - r * 0.44f, cy + r * 0.48f, fmaxf(1.6f, r * 0.22f), color, 0.95f);
    Holo3D::disc(ctx, cx + r * 0.34f, cy + r * 0.32f, fmaxf(1.6f, r * 0.22f), color, 0.95f);
  } else if (strcmp(id, "galaxy") == 0) {
    // 星环星云矢量图标
    Holo3D::disc(ctx, cx, cy, fmaxf(2.0f, r * 0.34f), color, 0.88f);
    ctx.beginPath();
    ctx.ellipse(cx, cy, r * 0.88f, r * 0.34f, -0.42f, 0.0f, CyberCanvas::TAU);
    ctx.stroke();
  } else if (!strcmp(id,"fireworks")) {
    for(int i=0;i<10;i++){
      float a=i*CyberCanvas::TAU/10, dx=r*cosf(a), dy=r*sinf(a);
      ctx.beginPath();ctx.moveTo(cx+.22f*dx,cy+.22f*dy);ctx.lineTo(cx+.69f*dx,cy+.69f*dy);ctx.stroke();
      Holo3D::disc(ctx,cx+.91f*dx,cy+.91f*dy,1.1f,color,.95f);
    }
  } else if (!strcmp(id,"wind")) {
    ctx.beginPath();ctx.moveTo(cx-r,cy+.24f*r);ctx.lineTo(cx-.84f*r,cy-.1f*r);
    ctx.lineTo(cx-.45f*r,cy-.2f*r);ctx.lineTo(cx-.1f*r,cy-.56f*r);
    ctx.lineTo(cx+.44f*r,cy-.56f*r);ctx.lineTo(cx+.86f*r,cy-.12f*r);
    ctx.lineTo(cx+.93f*r,cy+.24f*r);ctx.closePath();ctx.stroke();
    for(int i=-1;i<=1;i+=2)Holo3D::disc(ctx,cx+i*.56f*r,cy+.32f*r,r*.21f,color,1);
  } else if (!strcmp(id,"album")) {
    // 电子相册：相框 + 山峰 + 太阳
    ctx.strokeRect(cx - r * 0.78f, cy - r * 0.58f, r * 1.56f, r * 1.16f);
    ctx.beginPath();
    ctx.moveTo(cx - r * 0.62f, cy + r * 0.42f);
    ctx.lineTo(cx - r * 0.16f, cy - r * 0.12f);
    ctx.lineTo(cx + r * 0.14f, cy + r * 0.18f);
    ctx.lineTo(cx + r * 0.40f, cy - r * 0.04f);
    ctx.lineTo(cx + r * 0.64f, cy + r * 0.42f);
    ctx.stroke();
    Holo3D::disc(ctx, cx + r * 0.36f, cy - r * 0.28f, fmaxf(1.4f, r * 0.14f), color, 0.95f);
  } else if (!strcmp(id,"todo")) {
    // 今日事项：极简清单勾选图标
    for (int k = 0; k < 3; k++) {
      float ry = cy - r * 0.44f + (float)k * r * 0.44f;
      ctx.strokeRect(cx - r * 0.72f, ry - r * 0.14f, r * 0.28f, r * 0.28f);
      ctx.beginPath();
      ctx.moveTo(cx - r * 0.28f, ry);
      ctx.lineTo(cx + r * 0.72f, ry);
      ctx.stroke();
    }
  } else if (!strcmp(id,"xmas")) {
    // 流金螺旋圣诞树矢量图标
    ctx.beginPath();
    ctx.moveTo(cx, cy - r * 0.74f);
    ctx.lineTo(cx - r * 0.68f, cy + r * 0.56f);
    ctx.lineTo(cx + r * 0.68f, cy + r * 0.56f);
    ctx.closePath();
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(cx - r * 0.36f, cy - r * 0.08f);
    ctx.quadraticCurveTo(cx, cy + r * 0.08f, cx + r * 0.42f, cy - r * 0.16f);
    ctx.moveTo(cx - r * 0.56f, cy + r * 0.30f);
    ctx.quadraticCurveTo(cx, cy + r * 0.46f, cx + r * 0.58f, cy + r * 0.22f);
    ctx.stroke();
    Holo3D::disc(ctx, cx, cy - r * 0.80f, fmaxf(1.4f, r * 0.16f), "#ffe48a", 0.98f);
  } else if (strcmp(id, "bri") == 0) {
    // 太阳光芒亮度图标
    ctx.beginPath();
    ctx.arc(cx, cy, r * 0.42f, 0.0f, CyberCanvas::TAU);
    ctx.stroke();
    for (int k = 0; k < 8; k++) {
      float a = k * (CyberCanvas::TAU / 8.0f) + phaseSec * 0.5f;
      ctx.beginPath();
      ctx.moveTo(cx + cosf(a) * r * 0.58f, cy + sinf(a) * r * 0.58f);
      ctx.lineTo(cx + cosf(a) * r * 0.88f, cy + sinf(a) * r * 0.88f);
      ctx.stroke();
    }
  } else if (strcmp(id, "wifi") == 0) {
    // 无线电波 Wi-Fi 图标
    Holo3D::disc(ctx, cx, cy + r * 0.54f, fmaxf(1.6f, r * 0.14f), color, 0.95f);
    for (int k = 1; k <= 3; k++) {
      float rr = r * (0.30f + k * 0.23f);
      ctx.beginPath();
      ctx.arc(cx, cy + r * 0.54f, rr, -CyberCanvas::PI_F * 0.78f, -CyberCanvas::PI_F * 0.22f);
      ctx.stroke();
    }
    if (offState) {
      ctx.strokeStyle = "#ff5c9c";
      ctx.beginPath();
      ctx.moveTo(cx - r * 0.75f, cy - r * 0.65f);
      ctx.lineTo(cx + r * 0.75f, cy + r * 0.75f);
      ctx.stroke();
    }
  } else if (strcmp(id, "pwr") == 0) {
    // 电池节能图标
    traceRoundRect(ctx, cx - r * 0.78f, cy - r * 0.42f, r * 1.42f, r * 0.84f, r * 0.16f);
    ctx.stroke();
    ctx.fillRect(cx + r * 0.68f, cy - r * 0.18f, r * 0.16f, r * 0.36f);
    // 内部闪电符号
    ctx.beginPath();
    ctx.moveTo(cx + r * 0.05f, cy - r * 0.28f);
    ctx.lineTo(cx - r * 0.20f, cy + r * 0.04f);
    ctx.lineTo(cx + r * 0.04f, cy + r * 0.04f);
    ctx.lineTo(cx - r * 0.14f, cy + r * 0.30f);
    ctx.stroke();
  } else if (strcmp(id, "rot") == 0) {
    // 45° 分光棱镜图标
    traceRoundRect(ctx, cx - r * 0.68f, cy - r * 0.68f, r * 1.36f, r * 1.36f, r * 0.14f);
    ctx.stroke();
    ctx.beginPath();
    ctx.moveTo(cx - r * 0.62f, cy + r * 0.62f);
    ctx.lineTo(cx + r * 0.62f, cy - r * 0.62f);
    ctx.stroke();
    ctx.strokeStyle = "#3cff96";
    ctx.beginPath();
    ctx.moveTo(cx, cy + r * 0.62f);
    ctx.lineTo(cx, cy);
    ctx.lineTo(cx + r * 0.62f, cy);
    ctx.stroke();
  } else if (strcmp(id, "snd") == 0) {
    // 扬声器音效图标
    ctx.beginPath();
    ctx.moveTo(cx - r * 0.66f, cy - r * 0.24f);
    ctx.lineTo(cx - r * 0.34f, cy - r * 0.24f);
    ctx.lineTo(cx + r * 0.04f, cy - r * 0.58f);
    ctx.lineTo(cx + r * 0.04f, cy + r * 0.58f);
    ctx.lineTo(cx - r * 0.34f, cy + r * 0.24f);
    ctx.lineTo(cx - r * 0.66f, cy + r * 0.24f);
    ctx.closePath();
    ctx.stroke();
    if (!offState) {
      ctx.beginPath();
      ctx.arc(cx + r * 0.12f, cy, r * 0.36f, -0.75f, 0.75f);
      ctx.stroke();
      ctx.beginPath();
      ctx.arc(cx + r * 0.12f, cy, r * 0.64f, -0.82f, 0.82f);
      ctx.stroke();
    } else {
      ctx.strokeStyle = "#ff5c9c";
      ctx.beginPath();
      ctx.moveTo(cx + r * 0.26f, cy - r * 0.28f); ctx.lineTo(cx + r * 0.72f, cy + r * 0.28f);
      ctx.moveTo(cx + r * 0.72f, cy - r * 0.28f); ctx.lineTo(cx + r * 0.26f, cy + r * 0.28f);
      ctx.stroke();
    }
  } else {
    // 动态旋转齿轮设置图标 ("settings")
    float rot = phaseSec * 0.8f;
    ctx.beginPath();
    ctx.arc(cx, cy, r * 0.56f, 0.0f, CyberCanvas::TAU);
    ctx.stroke();
    ctx.beginPath();
    ctx.arc(cx, cy, r * 0.24f, 0.0f, CyberCanvas::TAU);
    ctx.stroke();
    for (int k = 0; k < 8; k++) {
      float a = rot + k * (CyberCanvas::TAU / 8.0f);
      ctx.beginPath();
      ctx.moveTo(cx + cosf(a) * r * 0.56f, cy + sinf(a) * r * 0.56f);
      ctx.lineTo(cx + cosf(a) * r * 0.86f, cy + sinf(a) * r * 0.86f);
      ctx.stroke();
    }
  }
  ctx.restore();
}

inline void drawActionToast(CyberCanvas::Canvas2D& ctx, const char* text, float remainSec, float totalSec) {
  if (!text || !*text || remainSec <= 0.0f) return;
  float fadeIn = Holo3D::clampf((totalSec - remainSec) / 0.10f, 0.25f, 1.0f);
  float fadeOut = Holo3D::clampf(remainSec / 0.32f, 0.0f, 1.0f);
  float a = fminf(fadeIn, fadeOut);
  if (a <= 0.01f) return;

  ctx.resetState();
  ctx.setFont("10px sans-serif");
  float tw = ctx.measureText(text);
  float pw = Holo3D::clampf(tw + 28.0f, 112.0f, 296.0f);
  float ph = 20.0f;
  float px = (LCD_W - pw) * 0.5f;
  float py = 6.0f;

  ctx.globalAlpha = a * 0.86f;
  traceRoundRect(ctx, px, py, pw, ph, 10.0f);
  ctx.fillStyle = "#04111c";
  ctx.fill();

  ctx.globalAlpha = a * 0.78f;
  ctx.strokeStyle = "#00ebff";
  ctx.lineWidth = 1.0f;
  ctx.stroke();

  Holo3D::disc(ctx, px + 11.0f, py + ph * 0.5f, 2.3f, "#3cff96", a);

  ctx.globalAlpha = a;
  ctx.setTextAlign("center");
  ctx.setTextBaseline("middle");
  ctx.fillStyle = "#e6f7ff";
  ctx.fillText(text, px + pw * 0.5f + 4.0f, py + ph * 0.5f);
  ctx.resetState();
}

// ===== Level 0: 全息主桌面动态轮盘渲染器 (动态实时小图 + 图标 + 左右邻居卡片 + 平滑放大过渡) =====
struct HomeCarouselViewState {
  int selectedIdx = 0;          // 0..appCount (appCount == 系统设置卡)
  int appCount = 9;
  const char* curId = "aquarium";
  const char* curTitle = "赛博鱼缸";
  const char* prevId = "settings";
  const char* prevTitle = "系统设置";
  const char* nextId = "nixie";
  const char* nextTitle = "辉光管时钟";
  float zoomScale = HOME_PREVIEW_SCALE; // 0.54f (主轮盘) .. 1.00f (全屏)
  float phaseSec = 0.0f;
  // 供「系统设置」卡片的动态迷你仪表盘预览实时显示当前参数
  uint8_t brightnessPct = 80;
  bool wifiEnabled = true;
  bool wifiConnected = false;
  uint8_t powerMode = 0;
  uint8_t madctlIdx = 0;
  bool muted = false;
  bool dndEnabled = false;
  uint8_t volumePct = 70;
  bool batteryValid = false;
  bool batteryCharging = false;
  uint8_t batteryPct = 100;
  const char* ipStr = "192.168.4.1";
  const char* wifiStatusStr = nullptr;
  const char* apPassStr = nullptr;
  float slideOffsetX = 0.0f;
  bool thumbBlitted = false;
};

inline void drawCarouselStatusBar(CyberCanvas::Canvas2D& ctx, const HomeCarouselViewState& st, float uiAlpha) {
  // 左上角极简状态栏：Wi-Fi + 音量/静音喇叭 + 带内部数字的电池（与右上角页码左右对称）
  const float cy = 14.0f;

  // 1. Wi-Fi 微型电波图标 (x ≈ 16)
  {
    const float cx = 16.0f;
    const float baseY = cy + 3.6f;
    const char* wCol = !st.wifiEnabled ? "#546c7d"
                      : (st.wifiConnected ? "#00ebff" : "#ffc94d");
    ctx.globalAlpha = uiAlpha * (st.wifiEnabled ? 0.95f : 0.72f);
    Holo3D::disc(ctx, cx, baseY, 1.15f, wCol, 0.95f);
    ctx.strokeStyle = wCol;
    ctx.lineWidth = 1.25f;
    for (int k = 1; k <= 3; k++) {
      float rr = 2.1f + k * 2.15f;
      ctx.beginPath();
      ctx.arc(cx, baseY, rr, -CyberCanvas::PI_F * 0.77f, -CyberCanvas::PI_F * 0.23f);
      ctx.stroke();
    }
    if (!st.wifiEnabled) {
      ctx.strokeStyle = "#ff5c9c";
      ctx.lineWidth = 1.35f;
      ctx.beginPath();
      ctx.moveTo(cx - 5.2f, cy - 4.2f);
      ctx.lineTo(cx + 5.2f, cy + 4.4f);
      ctx.stroke();
    }
  }

  // 2. 音量 / 静音喇叭微型图标 (x ≈ 34)
  {
    const float cx = 33.5f;
    const uint8_t effVol = (st.muted || st.dndEnabled) ? 0 : st.volumePct;
    const bool isMuted = (effVol == 0);
    const char* sCol = isMuted ? "#7a95a8" : "#3cff96";

    ctx.globalAlpha = uiAlpha * (isMuted ? 0.85f : 0.95f);
    ctx.fillStyle = sCol;
    ctx.beginPath();
    ctx.moveTo(cx - 4.6f, cy - 2.0f);
    ctx.lineTo(cx - 2.2f, cy - 2.0f);
    ctx.lineTo(cx + 0.6f, cy - 4.4f);
    ctx.lineTo(cx + 0.6f, cy + 4.4f);
    ctx.lineTo(cx - 2.2f, cy + 2.0f);
    ctx.lineTo(cx - 4.6f, cy + 2.0f);
    ctx.closePath();
    ctx.fill();

    if (isMuted) {
      // 静音 / 勿扰：清晰珊瑚粉叉号
      ctx.strokeStyle = "#ff5c9c";
      ctx.lineWidth = 1.35f;
      ctx.beginPath();
      ctx.moveTo(cx + 2.5f, cy - 2.5f);
      ctx.lineTo(cx + 6.3f, cy + 2.5f);
      ctx.moveTo(cx + 6.3f, cy - 2.5f);
      ctx.lineTo(cx + 2.5f, cy + 2.5f);
      ctx.stroke();
    } else {
      // 有声模式：按音量显示 1~2 道声波弧
      ctx.strokeStyle = "#3cff96";
      ctx.lineWidth = 1.2f;
      ctx.beginPath();
      ctx.arc(cx + 0.9f, cy, 2.9f, -0.68f, 0.68f);
      ctx.stroke();
      if (effVol > 50) {
        ctx.beginPath();
        ctx.arc(cx + 0.9f, cy, 5.2f, -0.74f, 0.74f);
        ctx.stroke();
      }
    }
  }

  // 3. 带内部数字的胶囊电池图标 (x = 46..72, 高 12px)
  {
    const float bx = 46.0f;
    const float by = cy - 6.0f;
    const float bw = 24.0f;
    const float bh = 12.0f;
    const uint8_t pct = (st.batteryPct > 100) ? 100 : st.batteryPct;
    const bool hasReading = (st.batteryValid || st.batteryCharging);
    const char* fillCol = !hasReading ? "#5a7384"
                         : (st.batteryCharging ? "#3cff96"
                         : (pct <= 20 ? "#ff5c7c"
                         : (pct <= 50 ? "#ffc94d" : "#3cff96")));
    const char* borderCol = st.batteryCharging ? "#3cff96"
                           : (hasReading && pct <= 20 ? "#ff5c7c" : "#8cb4c9");

    // 内部柔和电量填充条（留出边框余量，保持高对比度）
    if (hasReading && pct > 0) {
      float fillW = fmaxf(2.0f, (bw - 3.0f) * (pct / 100.0f));
      ctx.globalAlpha = uiAlpha * 0.42f;
      ctx.fillStyle = fillCol;
      traceRoundRect(ctx, bx + 1.5f, by + 1.5f, fillW, bh - 3.0f, 1.5f);
      ctx.fill();
    }

    // 电池圆角外框 + 右侧正极小帽
    ctx.globalAlpha = uiAlpha * 0.92f;
    ctx.strokeStyle = borderCol;
    ctx.lineWidth = 1.15f;
    traceRoundRect(ctx, bx, by, bw, bh, 2.5f);
    ctx.stroke();

    ctx.fillStyle = borderCol;
    ctx.fillRect(bx + bw + 0.8f, cy - 2.3f, 2.0f, 4.6f);

    // 电池内部居中电量数字 (如 86 / 100 / --)
    char bbuf[8];
    if (hasReading) snprintf(bbuf, sizeof(bbuf), "%u", (unsigned)pct);
    else snprintf(bbuf, sizeof(bbuf), "--");

    ctx.globalAlpha = uiAlpha;
    ctx.setFont(pct >= 100 && hasReading ? "bold 7px monospace" : "bold 8px monospace");
    ctx.setTextAlign("center");
    ctx.setTextBaseline("middle");
    ctx.fillStyle = "#ffffff";
    ctx.fillText(bbuf, bx + bw * 0.5f, cy + 0.4f);

    // 充电中：正极右侧亮一颗极小青绿闪电
    if (st.batteryCharging) {
      const float lx = bx + bw + 6.0f;
      ctx.strokeStyle = "#3cff96";
      ctx.lineWidth = 1.2f;
      ctx.beginPath();
      ctx.moveTo(lx + 0.8f, cy - 4.0f);
      ctx.lineTo(lx - 1.5f, cy + 0.2f);
      ctx.lineTo(lx + 0.5f, cy + 0.2f);
      ctx.lineTo(lx - 0.9f, cy + 4.1f);
      ctx.stroke();
    }
  }
}

inline void drawHomeCarouselOverlay(CyberCanvas::Canvas2D& ctx, uint16_t* fb, const HomeCarouselViewState& st) {
  const bool isSettingsCard = (st.selectedIdx >= st.appCount);
  const float s = Holo3D::clampf(st.zoomScale, HOME_PREVIEW_SCALE, 1.0f);
  const float uiAlpha = Holo3D::clampf((1.0f - s) / (1.0f - HOME_PREVIEW_SCALE), 0.0f, 1.0f);

  // 计算中心预览窗口在当前缩放系数 s 下的精确屏幕边界
  const float cardX = ZOOM_PIVOT_X * (1.0f - s);
  const float cardY = ZOOM_PIVOT_Y * (1.0f - s);
  const float cardW = LCD_W * s;
  const float cardH = LCD_H * s;

  if (isSettingsCard) {
    // 系统设置卡片：纯黑全息背景 + 镂空悬浮动态大齿轮与 4 项状态文字（无多余深蓝底板）
    ctx.resetState();
    ctx.fillStyle = "#000000";
    ctx.fillRect(0, 0, LCD_W, LCD_H);

    // 左侧动态旋转大齿轮图标 + 右侧 4 项实时状态文字
    drawCarouselIcon(ctx, "settings", cardX + 42.0f, cardY + cardH * 0.5f, 23.0f, "#00ebff", st.phaseSec);

    ctx.setFont("10px sans-serif");
    ctx.setTextAlign("left");
    ctx.setTextBaseline("middle");
    float rx = cardX + 76.0f;
    char mbuf[48];

    snprintf(mbuf, sizeof(mbuf), "亮度  %u%%", (unsigned)st.brightnessPct);
    ctx.fillStyle = "#3cff96";
    ctx.fillText(mbuf, rx, cardY + 30.0f);

    ctx.fillStyle = st.wifiEnabled ? "#00ebff" : "#ffc94d";
    ctx.fillText(st.wifiEnabled ? "Wi-Fi 已开启" : "Wi-Fi 已关闭", rx, cardY + 54.0f);

    snprintf(mbuf, sizeof(mbuf), "省电  %s", POWER_MODE_NAMES[st.powerMode % 3]);
    ctx.fillStyle = "#e6f7ff";
    ctx.fillText(mbuf, rx, cardY + 78.0f);

    uint8_t effVol = (st.muted || st.dndEnabled) ? 0 : st.volumePct;
    ctx.fillStyle = (effVol == 0) ? "#ffc94d" : "#8ef7c2";
    if (st.dndEnabled) ctx.fillText("音效  勿扰静音", rx, cardY + 102.0f);
    else if (effVol == 0) ctx.fillText("音效  已静音", rx, cardY + 102.0f);
    else { snprintf(mbuf, sizeof(mbuf), "音量  %u%%", (unsigned)effVol); ctx.fillText(mbuf, rx, cardY + 102.0f); }
  } else if (!st.thumbBlitted) {
    // 缩放过渡态 (NAV_ZOOMING_IN/OUT)：将实时 320x240 画面按当前 zoomScale 原地缩放
    scaleFramebufferInPlace(fb, s);
  }

  if (uiAlpha <= 0.01f) return;

  ctx.resetState();

  // 1. 中心动态预览仅保留四角青绿全息准星折角（随 slideOffsetX 丝滑跟随卡片滑入）
  const float sx = st.thumbBlitted ? st.slideOffsetX : 0.0f;
  ctx.globalAlpha = uiAlpha;
  ctx.strokeStyle = "#3cff96";
  ctx.lineWidth = 1.6f;
  const float cl = 9.0f;
  ctx.beginPath();
  ctx.moveTo(cardX + sx - 2.0f, cardY + cl); ctx.lineTo(cardX + sx - 2.0f, cardY - 2.0f); ctx.lineTo(cardX + sx + cl, cardY - 2.0f);
  ctx.moveTo(cardX + sx + cardW - cl, cardY - 2.0f); ctx.lineTo(cardX + sx + cardW + 2.0f, cardY - 2.0f); ctx.lineTo(cardX + sx + cardW + 2.0f, cardY + cl);
  ctx.moveTo(cardX + sx - 2.0f, cardY + cardH - cl); ctx.lineTo(cardX + sx - 2.0f, cardY + cardH + 2.0f); ctx.lineTo(cardX + sx + cl, cardY + cardH + 2.0f);
  ctx.moveTo(cardX + sx + cardW - cl, cardY + cardH + 2.0f); ctx.lineTo(cardX + sx + cardW + 2.0f, cardY + cardH + 2.0f); ctx.lineTo(cardX + sx + cardW + 2.0f, cardY + cardH - cl);
  ctx.stroke();

  // 2. 顶部当前卡片矢量图标 + 场景名称 + 序号徽标 (带平滑横滑阻尼位移)
  const char* title = st.curTitle ? st.curTitle : "全息场景";
  ctx.setFont("13px sans-serif");
  float titleW = ctx.measureText(title);
  float hdrTotalW = 20.0f + titleW;
  float hdrStartX = (LCD_W - hdrTotalW) * 0.5f + st.slideOffsetX;
  float hdrY = 25.0f;

  drawCarouselIcon(ctx, isSettingsCard ? "settings" : st.curId, hdrStartX + 7.0f, hdrY, 8.5f, "#3cff96", st.phaseSec);
  ctx.globalAlpha = uiAlpha;
  ctx.setTextAlign("left");
  ctx.setTextBaseline("middle");
  ctx.fillStyle = "#ffffff";
  ctx.fillText(title, hdrStartX + 20.0f, hdrY);

  char idxBadge[24];
  snprintf(idxBadge, sizeof(idxBadge), "%d/%d", st.selectedIdx + 1, st.appCount + 1);
  ctx.setFont("9px monospace");
  ctx.setTextAlign("right");
  ctx.fillStyle = "#00ebff";
  ctx.fillText(idxBadge, LCD_W - 10.0f, 14.0f);

  drawCarouselStatusBar(ctx, st, uiAlpha);

  // 3. 左右相邻卡片悬浮矢量图标 + 左右摇杆箭头（纯黑透明镂空，去掉方框底板）
  const float sideW = 56.0f, sideH = 74.0f, sideY = cardY + (cardH - sideH) * 0.5f;
  drawVectorArrow(ctx, 13.0f, sideY + 26.0f, -1, "#00ebff", uiAlpha * 0.92f, 3.3f);
  ctx.globalAlpha = uiAlpha * 0.90f;
  drawCarouselIcon(ctx, st.prevId, 38.0f, sideY + 26.0f, 10.5f, "#7adfff", st.phaseSec);
  ctx.setFont("9px sans-serif");
  ctx.setTextAlign("center");
  ctx.setTextBaseline("middle");
  ctx.fillStyle = "#8cb4c9";
  ctx.fillText(st.prevTitle ? st.prevTitle : "", 33.0f, sideY + 57.0f);

  float rxCard = LCD_W - 5.0f - sideW;
  drawVectorArrow(ctx, LCD_W - 13.0f, sideY + 26.0f, +1, "#00ebff", uiAlpha * 0.92f, 3.3f);
  ctx.globalAlpha = uiAlpha * 0.90f;
  drawCarouselIcon(ctx, st.nextId, rxCard + 18.0f, sideY + 26.0f, 10.5f, "#7adfff", st.phaseSec);
  ctx.setFont("9px sans-serif");
  ctx.setTextAlign("center");
  ctx.fillStyle = "#8cb4c9";
  ctx.fillText(st.nextTitle ? st.nextTitle : "", rxCard + 27.0f, sideY + 57.0f);

  // 4. 底部分页圆点 + 悬浮极简操作提示（去掉底部实心胶囊底板）
  int totalItems = st.appCount + 1;
  float dotGap = 9.0f;
  float dotsW = (totalItems - 1) * dotGap + 8.0f;
  float dotStartX = (LCD_W - dotsW) * 0.5f;
  float dotY = 198.0f;
  for (int i = 0; i < totalItems; i++) {
    float dx = dotStartX + i * dotGap + (i > st.selectedIdx ? 6.0f : 0.0f);
    if (i == st.selectedIdx) {
      traceRoundRect(ctx, dx - 2.0f, dotY - 2.0f, 10.0f, 4.0f, 2.0f);
      ctx.globalAlpha = uiAlpha;
      ctx.fillStyle = "#3cff96";
      ctx.fill();
    } else {
      Holo3D::disc(ctx, dx + 1.0f, dotY, 1.8f, "#1d4e66", uiAlpha * 0.85f);
    }
  }

  drawVectorArrow(ctx, 64.0f, 220.5f, -1, "#00ebff", uiAlpha * 0.9f, 3.0f);
  drawVectorArrow(ctx, 256.0f, 220.5f, +1, "#00ebff", uiAlpha * 0.9f, 3.0f);
  ctx.globalAlpha = uiAlpha;
  ctx.setFont("10px sans-serif");
  ctx.setTextAlign("center");
  ctx.setTextBaseline("middle");
  ctx.fillStyle = "#bfefff";
  ctx.fillText("左右倾切换 · 前倾进入放大", LCD_W * 0.5f, 220.5f);
  ctx.resetState();
}

// ===== Level 1B & Level 2: 系统设置二级矢量卡片轮盘渲染器 (4项日常设置，屏幕方向移至烧录页一键控制) =====
struct SettingsCarouselViewState {
  int cardIdx = 0;              // 0:亮度控制, 1:Wi-Fi开关, 2:省电模式, 3:交互音效
  bool editing = false;         // false = 左右倾选卡片, true = 左右倾改数值
  uint8_t brightnessPct = 80;
  bool wifiEnabled = true;
  uint8_t powerMode = 0;        // 0..2
  uint8_t madctlIdx = 0;        // 0..3
  bool muted = false;
  bool dndEnabled = false;
  uint8_t volumePct = 70;
  const char* ipStr = "192.168.4.1";
  const char* wifiStatusStr = nullptr;
  const char* apPassStr = nullptr;
  int hour = 23;
  int minute = 58;
  float phaseSec = 0.0f;
};

inline void drawSettingsCarouselScreen(CyberCanvas::Canvas2D& ctx, const SettingsCarouselViewState& st) {
  static const char* const CARD_IDS[4] = { "bri", "wifi", "pwr", "snd" };
  static const char* const CARD_TITLES[4] = { "亮度控制", "Wi-Fi 开关", "省电模式", "交互音效" };
  static const char* const CARD_SHORTS[4] = { "亮度", "Wi-Fi", "省电", "音效" };

  ctx.resetState();
  ctx.fillStyle = "#000000";
  ctx.fillRect(0, 0, LCD_W, LCD_H);

  // 顶栏：系统设置 + 当前时间
  drawCarouselIcon(ctx, "settings", 17.0f, 16.0f, 7.5f, "#00ebff", st.phaseSec);
  ctx.setFont("12px sans-serif");
  ctx.setTextAlign("left");
  ctx.setTextBaseline("middle");
  ctx.fillStyle = "#00ebff";
  ctx.fillText("系统设置", 29.0f, 16.0f);

  char refTag[40];
  snprintf(refTag, sizeof(refTag), "%02d:%02d", st.hour, st.minute);
  ctx.setFont("10px monospace");
  ctx.setTextAlign("right");
  ctx.fillStyle = "#3cff96";
  ctx.fillText(refTag, LCD_W - 10.0f, 16.0f);

  const int idx = ((st.cardIdx % 4) + 4) % 4;
  const int prevIdx = (idx + 3) % 4;
  const int nextIdx = (idx + 1) % 4;

  // 左右邻居设置窥视小卡 (编辑态下自动压暗聚焦中心卡片)
  const float sideAlpha = st.editing ? 0.25f : 0.78f;
  const float sideW = 52.0f, sideH = 92.0f, sideY = 66.0f;

  traceRoundRect(ctx, 6.0f, sideY, sideW, sideH, 9.0f);
  ctx.globalAlpha = sideAlpha * 0.85f;
  ctx.fillStyle = "#05111b";
  ctx.fill();
  ctx.strokeStyle = "#144057";
  ctx.lineWidth = 1.0f;
  ctx.stroke();
  if (!st.editing) drawVectorArrow(ctx, 13.0f, sideY + 34.0f, -1, "#00ebff", 0.9f, 3.2f);
  ctx.globalAlpha = sideAlpha;
  drawCarouselIcon(ctx, CARD_IDS[prevIdx], 35.0f, sideY + 34.0f, 12.0f, "#7adfff", st.phaseSec,
                   (prevIdx == 1 && !st.wifiEnabled) || (prevIdx == 3 && st.muted));
  ctx.setFont("10px sans-serif");
  ctx.setTextAlign("center");
  ctx.fillStyle = "#8cb4c9";
  ctx.fillText(CARD_SHORTS[prevIdx], 32.0f, sideY + 71.0f);

  float rxCard = LCD_W - 6.0f - sideW;
  traceRoundRect(ctx, rxCard, sideY, sideW, sideH, 9.0f);
  ctx.globalAlpha = sideAlpha * 0.85f;
  ctx.fillStyle = "#05111b";
  ctx.fill();
  ctx.strokeStyle = "#144057";
  ctx.lineWidth = 1.0f;
  ctx.stroke();
  if (!st.editing) drawVectorArrow(ctx, LCD_W - 13.0f, sideY + 34.0f, +1, "#00ebff", 0.9f, 3.2f);
  ctx.globalAlpha = sideAlpha;
  drawCarouselIcon(ctx, CARD_IDS[nextIdx], rxCard + 17.0f, sideY + 34.0f, 12.0f, "#7adfff", st.phaseSec,
                   (nextIdx == 1 && !st.wifiEnabled) || (nextIdx == 3 && st.muted));
  ctx.setFont("10px sans-serif");
  ctx.setTextAlign("center");
  ctx.fillStyle = "#8cb4c9";
  ctx.fillText(CARD_SHORTS[nextIdx], rxCard + 26.0f, sideY + 71.0f);

  // 中心主设置大卡片
  const float cxCard = 66.0f, cyCard = 36.0f, cwCard = 188.0f, chCard = 150.0f;
  traceRoundRect(ctx, cxCard, cyCard, cwCard, chCard, 12.0f);
  ctx.globalAlpha = 0.94f;
  ctx.fillStyle = st.editing ? "#071d2c" : "#05131f";
  ctx.fill();
  ctx.globalAlpha = 0.95f;
  ctx.strokeStyle = st.editing ? "#3cff96" : "#00ebff";
  ctx.lineWidth = st.editing ? 1.8f : 1.3f;
  ctx.stroke();

  if (st.editing) {
    traceRoundRect(ctx, cxCard + cwCard - 50.0f, cyCard + 7.0f, 42.0f, 16.0f, 8.0f);
    ctx.globalAlpha = 0.25f;
    ctx.fillStyle = "#3cff96";
    ctx.fill();
    ctx.globalAlpha = 1.0f;
    ctx.setFont("9px sans-serif");
    ctx.setTextAlign("center");
    ctx.fillStyle = "#3cff96";
    ctx.fillText("调节中", cxCard + cwCard - 29.0f, cyCard + 15.0f);
  }

  // 中心大号矢量图标
  bool isOff = (idx == 1 && !st.wifiEnabled) || (idx == 3 && st.muted);
  const char* iconCol = isOff ? "#ffc94d" : (st.editing ? "#3cff96" : "#00ebff");
  ctx.globalAlpha = 1.0f;
  drawCarouselIcon(ctx, CARD_IDS[idx], LCD_W * 0.5f, cyCard + 42.0f, 21.0f, iconCol, st.phaseSec, isOff);

  // 设置项标题
  ctx.setFont("13px sans-serif");
  ctx.setTextAlign("center");
  ctx.setTextBaseline("middle");
  ctx.fillStyle = "#ffffff";
  ctx.fillText(CARD_TITLES[idx], LCD_W * 0.5f, cyCard + 86.0f);

  // 编辑态左右调节箭头
  if (st.editing) {
    drawVectorArrow(ctx, cxCard + 14.0f, cyCard + 116.0f, -1, "#3cff96", 1.0f, 4.2f);
    drawVectorArrow(ctx, cxCard + cwCard - 14.0f, cyCard + 116.0f, +1, "#3cff96", 1.0f, 4.2f);
  }

  // 各设置项实时数值与状态展示
  char vbuf[64];
  if (idx == 0) {
    float bx = cxCard + 26.0f, by = cyCard + 109.0f, bw = cwCard - 52.0f, bh = 9.0f;
    traceRoundRect(ctx, bx, by, bw, bh, 4.5f);
    ctx.fillStyle = "#041019";
    ctx.fill();
    ctx.strokeStyle = "#1b546e";
    ctx.lineWidth = 1.0f;
    ctx.stroke();
    float ratio = Holo3D::clampf((float)st.brightnessPct / 100.0f, 0.08f, 1.0f);
    ctx.fillStyle = st.editing ? "#3cff96" : "#00ebff";
    ctx.fillRect(bx + 1.5f, by + 1.5f, (bw - 3.0f) * ratio, bh - 3.0f);

    snprintf(vbuf, sizeof(vbuf), "%u%%", (unsigned)st.brightnessPct);
    ctx.setFont("bold 12px monospace");
    ctx.fillStyle = "#3cff96";
    ctx.fillText(vbuf, LCD_W * 0.5f, cyCard + 132.0f);
  } else if (idx == 1) {
    bool isAp = (st.wifiStatusStr && strncmp(st.wifiStatusStr, "AP:", 3) == 0);
    const char* line1 = !st.wifiEnabled ? "已关闭" :
                        (isAp ? (st.wifiStatusStr + 3) :
                        (st.wifiStatusStr && strncmp(st.wifiStatusStr, "STA:", 4) == 0 ? (st.wifiStatusStr + 4) : "已开启"));
    ctx.setFont("11px sans-serif");
    ctx.fillStyle = st.wifiEnabled ? (isAp ? "#ffc94d" : "#3cff96") : "#ffc94d";
    ctx.fillText(line1, LCD_W * 0.5f, cyCard + 107.0f, cwCard - 18.0f);
    ctx.setFont("10px monospace");
    ctx.fillStyle = "#8cb4c9";
    ctx.fillText(st.wifiEnabled ? (st.ipStr ? st.ipStr : "0.0.0.0") : "省电离线", LCD_W * 0.5f, cyCard + 124.0f);
    if (st.wifiEnabled && isAp && st.apPassStr && *st.apPassStr) {
      snprintf(vbuf, sizeof(vbuf), "PW:%s", st.apPassStr);
      ctx.setFont("9px monospace");
      ctx.fillStyle = "#ffc94d";
      ctx.fillText(vbuf, LCD_W * 0.5f, cyCard + 139.0f);
    }
  } else if (idx == 2) {
    uint8_t pm = st.powerMode % 3;
    ctx.setFont("12px sans-serif");
    ctx.fillStyle = (pm == 0) ? "#00ebff" : "#3cff96";
    ctx.fillText(POWER_MODE_NAMES[pm], LCD_W * 0.5f, cyCard + 113.0f);
    ctx.setFont("9px sans-serif");
    ctx.fillStyle = "#8cb4c9";
    ctx.fillText(POWER_MODE_DESCS[pm], LCD_W * 0.5f, cyCard + 133.0f);
  } else {
    uint8_t effVol = (st.muted || st.dndEnabled) ? 0 : st.volumePct;
    int ticksLit = constrain(((int)effVol + 5) / 10, 0, 10);
    float bx = cxCard + 22.0f, by = cyCard + 108.0f, bw = cwCard - 44.0f, bh = 10.0f;
    traceRoundRect(ctx, bx, by, bw, bh, 4.0f);
    ctx.fillStyle = "#041019";
    ctx.fill();
    ctx.strokeStyle = "#1b546e";
    ctx.lineWidth = 1.0f;
    ctx.stroke();
    // 10 格独立 10% 音量刻度槽（每格代表 10%，第 6 格即 60% 标准音量）
    float innerW = bw - 6.0f;
    float gap = 1.6f;
    float segW = (innerW - gap * 9.0f) / 10.0f;
    for (int ti = 0; ti < 10; ti++) {
      float sx = bx + 3.0f + ti * (segW + gap);
      ctx.fillStyle = (ti < ticksLit) ? (st.editing ? "#3cff96" : "#00ebff") : "#0b2230";
      ctx.fillRect(sx, by + 2.0f, segW, bh - 4.0f);
    }
    ctx.setFont("bold 12px monospace");
    if (st.dndEnabled) {
      ctx.fillStyle = "#ffc94d";
      ctx.fillText("勿扰静音", LCD_W * 0.5f, cyCard + 132.0f);
    } else if (effVol == 0) {
      ctx.fillStyle = "#ff5c9c";
      ctx.fillText("0% 静音", LCD_W * 0.5f, cyCard + 132.0f);
    } else {
      snprintf(vbuf, sizeof(vbuf), "%u%%", (unsigned)effVol);
      ctx.fillStyle = "#3cff96";
      ctx.fillText(vbuf, LCD_W * 0.5f, cyCard + 132.0f);
    }
  }

  // 底部 4 个分页点 + 操作提示胶囊
  float dotGap = 11.0f;
  float dotStartX = (LCD_W - (3 * dotGap + 8.0f)) * 0.5f;
  for (int i = 0; i < 4; i++) {
    float dx = dotStartX + i * dotGap + (i > idx ? 6.0f : 0.0f);
    if (i == idx) {
      traceRoundRect(ctx, dx - 2.0f, 196.0f, 10.0f, 4.0f, 2.0f);
      ctx.fillStyle = "#3cff96";
      ctx.fill();
    } else {
      Holo3D::disc(ctx, dx + 1.0f, 198.0f, 1.9f, "#1d4e66", 0.85f);
    }
  }

  traceRoundRect(ctx, 18.0f, 209.0f, 284.0f, 22.0f, 11.0f);
  ctx.globalAlpha = 0.86f;
  ctx.fillStyle = "#04121d";
  ctx.fill();
  ctx.strokeStyle = st.editing ? "#1f6e58" : "#12465e";
  ctx.lineWidth = 1.0f;
  ctx.stroke();

  ctx.globalAlpha = 1.0f;
  ctx.setFont("9px sans-serif");
  ctx.setTextAlign("center");
  ctx.setTextBaseline("middle");
  ctx.fillStyle = st.editing ? "#3cff96" : "#bfefff";
  ctx.fillText(
    st.editing ? "左右倾调节数值 · 前倾确认保存" : "左右倾选卡片 · 前倾进入调节 · 后倾两次返回",
    LCD_W * 0.5f, 220.0f
  );
  ctx.resetState();
}


} // namespace HostRuntime
