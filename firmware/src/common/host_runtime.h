#pragma once
/*
 * 赛博鱼缸主机 (R2.1 / R2.2) 公共硬件运行时底座 v2.1 · 显示器五向圆摇杆全息轮盘版
 * 主控: ESP32-S3-WROOM-1-N16R8 (240MHz + 8MB OPI PSRAM + 16MB Flash)
 * 屏幕: 3.2" IPS TFT ST7789 (320x240, 4-Wire SPI, Normally Black #000000, 默认标准正像 0x60)
 * 架构: 支持单应用固件 (setupApp/loopApp) 与 11合1 全场景多应用共存 (setupMultiApp/loopMultiApp, PSRAM 按需懒加载 + 零额外RAM中心原地动态缩放)
 * 交互: 显示器圆按钮五向体感摇杆逻辑 (左右倾切卡片/动态小图 · 前倾放大进入/确认 · 后倾两次退出返回) + 场景内指尖 1/2/3 敲全控 + SW 按键并行兼容
 * 设置: 二级全息卡片轮盘 (亮度控制 / Wi-Fi 开关 / 省电模式 / 棱镜方向 / 交互音效，全部带矢量图标与 NVS 掉电记忆)
 */

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <new>
#include <type_traits>

#ifdef ARDUINO
#include <Arduino.h>
#include <Wire.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <WebServer.h>
#include <Update.h>
#include <Preferences.h>
#include <FFat.h>
#include <esp_heap_caps.h>
#include <driver/spi_master.h>
#include <driver/gpio.h>
#include <driver/i2s_pdm.h>
#include <driver/usb_serial_jtag.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <time.h>
#include <sys/time.h>
#endif

#include "canvas2d.h"
#include "holo3d.h"

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC push_options
#pragma GCC optimize ("O3")
#endif

#if defined(CYBER_BATTERY_ECO) && (CYBER_BATTERY_ECO == 0)
#undef CYBER_BATTERY_ECO
#endif
#ifndef CYBER_APP_ID
#define CYBER_APP_ID "aquarium"
#endif
#ifndef CYBER_APP_NAME
#define CYBER_APP_NAME "赛博鱼缸 · 全息生态版"
#endif
#ifndef CYBER_APP_VERSION
#define CYBER_APP_VERSION "v1.2.0"
#endif

#ifndef CYBER_HOST_INPUT_DEFINED
#define CYBER_HOST_INPUT_DEFINED
#endif
#ifndef CYBER_HOST_INPUT_COMPAT
#define CYBER_HOST_INPUT_COMPAT
#endif
#ifndef CYBER_HOST_INPUT_STANDALONE
#define CYBER_HOST_INPUT_STANDALONE
#endif


// ===== 模块化开源底层框架分区入口 =====
// 1. 平台无关层：应用接口契约 + 全息 UI 轮盘 + 开机动画（macOS 仿真/视觉验收与 ESP32-S3 100% 共用）
#include "runtime/app_interface.h"
#include "runtime/ui_carousel.h"
#include "runtime/boot_splash.h"

#ifdef ARDUINO
// 2. ESP32-S3 硬件运行时分区：状态 / 音频 / 80MHz GDMA 屏幕 / 应用增删管理 / 200Hz IMU / Web & OTA
#include "runtime/runtime_state.h"
#include "runtime/audio_synth.h"
#include "runtime/lcd_driver.h"
#include "runtime/app_manager.h"
#include "runtime/imu_input.h"
#include "runtime/lua_app_engine.h"
#include "runtime/web_ota.h"

namespace HostRuntime {

// 主机 R2.2 真实锂电池电量 ADC (GPIO4, 100k+100k 1:1 分压) & USB 供电检测 (GPIO5, 100k+100k 1:1 分压)
// 自动兼容旧版 R2.1 无分压电阻板卡（电压异常时回退为充电态/未知态，不跳乱数）
static uint8_t voltsToLipoPct(float v) {
  if (v <= 3.30f) return 0;
  if (v >= 4.15f) return 100;
  if (v < 3.60f) return (uint8_t)lroundf((v - 3.30f) / 0.30f * 15.0f);
  if (v < 3.75f) return (uint8_t)lroundf(15.0f + (v - 3.60f) / 0.15f * 30.0f);
  if (v < 3.92f) return (uint8_t)lroundf(45.0f + (v - 3.75f) / 0.17f * 30.0f);
  return (uint8_t)lroundf(75.0f + (v - 3.92f) / 0.23f * 25.0f);
}

static void updateBatteryStatus(uint32_t nowMs, bool forceImmediate = false) {
  if (!forceImmediate && (nowMs - last_bat_check_ms < 1000u)) return;
  last_bat_check_ms = nowMs;

  int samples = forceImmediate ? 4 : 1;
  uint32_t batMvSum = 0;
  uint32_t vbusMvSum = 0;
  for (int i = 0; i < samples; i++) {
    batMvSum  += (uint32_t)analogReadMilliVolts(PIN_BAT_ADC);
    vbusMvSum += (uint32_t)analogReadMilliVolts(PIN_VBUS_DET);
  }
  const float batV  = ((float)batMvSum  / (float)samples) * 2.0f / 1000.0f;
  const float vbusV = ((float)vbusMvSum / (float)samples) * 2.0f / 1000.0f;

  battery_charging = usb_host_connected || (vbusV >= 3.40f && vbusV <= 5.80f);

  if (batV >= 2.75f && batV <= 4.45f) {
    battery_volts = battery_valid ? (battery_volts * 0.80f + batV * 0.20f) : batV;
    battery_valid = true;
    battery_pct   = voltsToLipoPct(battery_volts);
  } else {
    battery_valid = false;
    battery_volts = 0.0f;
    if (battery_charging) battery_pct = 100;
  }
}

void setupMultiApp(HostAppDesc* apps, int count, int defaultIdx = 0) {
  int builtinN = constrain(count, 1, MAX_TOTAL_APPS);
  g_builtin_backup = (HostAppDesc*)ps_malloc((size_t)builtinN * sizeof(HostAppDesc));
  if (!g_builtin_backup) g_builtin_backup = (HostAppDesc*)malloc((size_t)builtinN * sizeof(HostAppDesc));
  for (int i = 0; i < builtinN; i++) {
    g_app_storage[i] = apps[i];
    if (g_builtin_backup) g_builtin_backup[i] = apps[i];
  }
  g_apps = g_app_storage;
  g_builtin_app_count = builtinN;
  g_app_count = builtinN;

#ifdef CYBER_BATTERY_ECO
  // 降主频至 160MHz（APB 仍 80MHz，60MHz SPI/400kHz I2C/20kHz PWM 零影响）
  setCpuFrequencyMhz(160);
#endif

  pinMode(PIN_AMP_SD, OUTPUT);
  digitalWrite(PIN_AMP_SD, LOW);
  pinMode(PIN_USER_SW, INPUT_PULLUP);
  analogReadResolution(12);
  analogSetPinAttenuation(PIN_BAT_ADC, ADC_11db);
  analogSetPinAttenuation(PIN_VBUS_DET, ADC_11db);

  Serial.begin(115200);
  delay(120);
  usb_host_connected = isUsbHostConnected();
  last_usb_check_ms = millis();
  updateBatteryStatus(last_usb_check_ms, true);
#ifdef CYBER_BATTERY_ECO
  setCpuFrequencyMhz(usb_host_connected ? 240 : 160);
#endif

  spi_fb  = (uint16_t*)ps_malloc(LCD_W * LCD_H * sizeof(uint16_t));
  cov_buf = (uint8_t*)ps_malloc(LCD_W * LCD_H);
  clp_buf = (uint8_t*)ps_malloc(LCD_W * LCD_H);
  if (!spi_fb)  spi_fb  = (uint16_t*)malloc(LCD_W * LCD_H * sizeof(uint16_t));
  if (!cov_buf) cov_buf = (uint8_t*)malloc(LCD_W * LCD_H);
  if (!clp_buf) clp_buf = (uint8_t*)malloc(LCD_W * LCD_H);

  // 读取 NVS 持久化设置：未设置时 rot 默认为 0 (0x60 标准正像显示!)，亮度 80%，Wi-Fi 开启，省电模式 0
  prefs.begin("disp", true);
  uint8_t saved_rot = prefs.getUChar("rot", 0) % 4;
  uint8_t saved_bri = (uint8_t)constrain((int)prefs.getUChar("bri", 80), 10, 100);
  power_save_mode = prefs.getUChar("pwr", 0) % 3;
  wifi_enabled = prefs.getBool("wifi_on", true);
  pending_wifi_enabled = wifi_enabled;
  audio_muted = prefs.getBool("mut2", true); // 默认静音，用户在设置中手动开启后掉电记忆
  if (prefs.isKey("vol3")) {
    int v3 = constrain((int)prefs.getUChar("vol3", 60), 0, 100);
    audio_volume = (uint8_t)(((v3 + 5) / 10) * 10);
  } else {
    // 自动将旧版 NVS 音量按「旧 80 -> 新 60」比例平滑迁移并对齐 10% 刻度
    int oldVol = constrain((int)prefs.getUChar("vol", 80), 0, 100);
    int mapped = constrain((oldVol * 60 + 40) / 80, 0, 100);
    audio_volume = (uint8_t)(((mapped + 5) / 10) * 10);
    if (oldVol > 0 && audio_volume == 0) audio_volume = 10;
  }
  dnd_enabled = prefs.getBool("dnd", false);
  auto_sleep_enabled = prefs.getBool("aslp", false);
  mirror_mode = prefs.getBool("mir", false);
  int saved_app = (int)prefs.getUChar("app", (uint8_t)constrain(defaultIdx, 0, g_app_count - 1));
  prefs.end();

  nav_state = NAV_HOME_CAROUSEL;
  zoom_t = 0.0f;

  lcdInit(saved_rot, saved_bri);

  canvas.init(spi_fb, cov_buf, clp_buf);
  canvas.fillStyle = "#000000";
  canvas.fillRect(0, 0, LCD_W, LCD_H);
  work_fb = spi_fb;
  lcdFlush();

  Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL, 400000);
  mpu_ready = initMPU6050();
  startImuTask();

  setenv("TZ", "CST-8", 1);
  tzset();
  loadSyncedEpochFromNvs();
  if (wifi_enabled) {
    setupWiFi();
  } else {
    WiFi.mode(WIFI_OFF);
    wifi_status_str = "OFF (省电离线)";
    ip_str = "0.0.0.0";
  }

  // Wi-Fi + 多应用常驻预留 >=136KB 内部 DRAM（优先保 work_fb 放 SRAM，cov_buf 放 OPI PSRAM，彻底杜绝开机/切应用 OOM 重启）
  constexpr size_t RESERVE_INTERNAL = 136 * 1024;
  constexpr size_t RESERVE_COV_INTERNAL = 128 * 1024;
  constexpr size_t FB_BYTES = LCD_W * LCD_H * sizeof(uint16_t);
  constexpr size_t COV_BYTES = LCD_W * LCD_H;
  bool work_in_sram = false;
  bool cov_in_sram = false;

  work_fb = nullptr;
  size_t freeIntTotal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  size_t freeIntBlock = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (freeIntTotal >= (FB_BYTES + RESERVE_INTERNAL) && freeIntBlock >= FB_BYTES) {
    work_fb = (uint16_t*)heap_caps_malloc(FB_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (work_fb) work_in_sram = true;
  }
  if (!work_fb) {
    work_fb = (uint16_t*)ps_malloc(FB_BYTES);
    if (!work_fb) work_fb = (uint16_t*)malloc(FB_BYTES);
  }

  freeIntTotal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  freeIntBlock = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (freeIntTotal >= (COV_BYTES + RESERVE_COV_INTERNAL) && freeIntBlock >= COV_BYTES) {
    uint8_t* sram_cov = (uint8_t*)heap_caps_malloc(COV_BYTES, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (sram_cov) {
      free(cov_buf);
      cov_buf = sram_cov;
      cov_in_sram = true;
    }
  }

  canvas.init(work_fb, cov_buf, clp_buf);
  startAsyncSpiTask();
  ffat_ready = FFat.begin(true);
  bool newlySeededLua = initLuaAppStore();
  active_app_idx = constrain(saved_app, 0, g_app_count - 1);
  loadEnabledAppsFromNvs();
  if (newlySeededLua) {
    for (int i = g_builtin_app_count; i < g_app_count; i++) {
      if (!isAppEnabled(i) && enabled_app_count < MAX_ENABLED_APPS_HARD) {
        enabled_apps[enabled_app_count++] = (uint8_t)i;
      }
    }
    saveEnabledAppsToNvs();
  }
  loadWeatherPrefs();
  if (g_weather_valid) g_weather_rev++;
  // 开机预生成已启用应用的轮盘缩略图：非当前应用生成完缩略图后先释放临时实例（不删 NVS 记忆），彻底避免开机占满内部 DRAM
  for (int pos = 0; pos < enabled_app_count; pos++) {
    int appIdx = getEnabledAppIdx(pos);
    warmupAppThumb(appIdx, appIdx == active_app_idx);
  }
  ensureAppInstance(active_app_idx);
  applyWeatherToNixie();
  last_user_activity_ms = millis();

  Serial.printf("[ENGINE] work_fb=%s cov_buf=%s gdmaSPI=%dMHz asyncSPI=%d usb=%d imu200Hz=%d rot=%u bri=%u%% pwr=%u wifi=%d apps=%d active=%d freeDRAM=%uKB freePSRAM=%uKB\n",
                work_in_sram ? "SRAM" : "PSRAM",
                cov_in_sram ? "SRAM" : "PSRAM",
                (int)(CYBER_LCD_SPI_HZ / 1000000),
                async_spi_ready ? 1 : 0,
                usb_host_connected ? 1 : 0,
                imuTaskHandle ? 1 : 0,
                (unsigned)lcd_madctl_idx,
                (unsigned)lcd_brightness,
                (unsigned)power_save_mode,
                wifi_enabled ? 1 : 0,
                g_app_count,
                active_app_idx,
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024),
                (unsigned)(ESP.getFreePsram() / 1024));


  registerWebAndOtaRoutes();
  startAudioEngine();
  g_boot_splash.start();
}

// ===== 显示器圆按钮五向体感摇杆状态机 + SW 按键并行控制 =====
bool sw_down = false;
bool sw_long_handled = false;
uint32_t sw_down_ms = 0;
int sw_pending_clicks = 0;
uint32_t sw_last_release_ms = 0;
uint32_t last_frame_us = 0;
float home_slide_x = 0.0f;
uint32_t scene_back_armed_ms = 0;

void adjustSettingCardValue(int card, int dir, bool fromClick = false) {
  if (card == 0) {
    if (fromClick) {
      int nextBri = (((int)lcd_brightness / 20) * 20) + 20;
      if (nextBri > 100) nextBri = 20;
      applyBrightness((uint8_t)nextBri);
      playCue("click");
    } else {
      int nextBri = constrain((int)lcd_brightness + dir * 10, 10, 100);
      if (nextBri != (int)lcd_brightness) {
        applyBrightness((uint8_t)nextBri);
        playCue("click");
      }
    }
  } else if (card == 1) {
    pending_wifi_enabled = !pending_wifi_enabled;
    playCue("click");
  } else if (card == 2) {
    power_save_mode = (uint8_t)((power_save_mode + dir + 3) % 3);
    idle_dimmed = false;
    applyEffectiveBacklight();
    playCue("click");
  } else if (card == 3) {
    int curVol = (audio_muted || dnd_enabled) ? 0 : (int)audio_volume;
    int snapped = ((curVol + 5) / 10) * 10;
    int nextVol = 0;
    if (fromClick) {
      // 编辑态敲 1 下按 10% 循环步进 (0% -> 10% -> ... -> 100% -> 0%)
      nextVol = snapped + 10;
      if (nextVol > 100) nextVol = 0;
    } else {
      // 左右倾按 10% 刻度精细调节音量 (0% -> 10% -> 20% -> ... -> 60% -> ... -> 100%)
      nextVol = constrain(snapped + dir * 10, 0, 100);
    }
    audio_volume = (uint8_t)nextVol;
    if (nextVol == 0) {
      audio_muted = true;
      stopAudioImmediate();
    } else {
      audio_muted = false;
      dnd_enabled = false;
      playCue("click");
    }
  }
}

void joystickStepLeftRight(int dir) {
  if (nav_state == NAV_HOME_CAROUSEL) {
    int total = enabled_app_count + 1;
    home_sel_idx = (home_sel_idx + dir + total) % total;
    home_slide_x = (dir > 0) ? 38.0f : -38.0f;
    if (home_sel_idx < enabled_app_count) {
      // 主轮盘直接显示 PSRAM 静态缩略图，翻页零分配、零初始化开销！仅在进入时实例化
      active_app_idx = getEnabledAppIdx(home_sel_idx);
    }
    playCue("click");
  } else if (nav_state == NAV_SETTINGS_CAROUSEL) {
    settings_card_idx = (settings_card_idx + dir + 4) % 4;
    playCue("click");
  } else if (nav_state == NAV_SETTINGS_EDIT) {
    adjustSettingCardValue(settings_card_idx, dir, false);
  }
}

void joystickEnter() {
  joy_neutral_armed = false; // 触发后必须回中再上膛，彻底杜绝跳级或连续误触
  joy_neutral_seen = false;

  if (nav_state == NAV_HOME_CAROUSEL) {
    if (home_sel_idx < enabled_app_count) {
      switchToApp(getEnabledAppIdx(home_sel_idx), false, false);
      home_slide_x = 0.0f;
      zoom_t = 0.0f;
      nav_state = NAV_ZOOMING_IN;
      last_frame_us = micros(); // 防止实例初始化耗时吃掉缩放首帧
      playCue("enter");
    } else {
      pending_wifi_enabled = wifi_enabled;
      nav_state = NAV_SETTINGS_CAROUSEL;
      playCue("enter");
    }
  } else if (nav_state == NAV_SETTINGS_CAROUSEL) {
    pending_wifi_enabled = wifi_enabled;
    nav_state = NAV_SETTINGS_EDIT;
    playCue("enter");
  } else if (nav_state == NAV_SETTINGS_EDIT) {
    if (settings_card_idx == 1 && pending_wifi_enabled != wifi_enabled) {
      showToast(pending_wifi_enabled ? "Wi-Fi 已开启" : "Wi-Fi 已关闭 (省电离线)", 1.25f);
      setWiFiEnabled(pending_wifi_enabled);
    } else {
      showToast("设置已保存", 1.0f);
    }
    markDisplayPrefsDirty();
    nav_state = NAV_SETTINGS_CAROUSEL;
    playCue("save");
  }
}

void joystickBack() {
  toast_timer = 0.0f;
  scene_back_armed_ms = 0;
  joy_neutral_armed = false;
  joy_neutral_seen = false;

  if (app_mode == 1) {
    app_mode = 0;
    playCue("back");
    return;
  }

  if (nav_state == NAV_IN_SCENE || nav_state == NAV_ZOOMING_IN) {
    bool wasFireworks = (g_apps && active_app_idx >= 0 && active_app_idx < g_app_count &&
                         g_apps[active_app_idx].id && strcmp(g_apps[active_app_idx].id, "fireworks") == 0);
    // 退出场景立即物理关断功放并冲刷 I2S GDMA 残留采样（烟花退出 0ms 瞬时静音）
    stopAudioImmediate();
    if (nav_state == NAV_IN_SCENE) {
      // 退出前将当前全屏动态画面定格为该应用的最新静态缩略图，回主轮盘后保留上次退出瞬间！
      captureAppThumb(active_app_idx, work_fb);
      if (wasFireworks && g_apps[active_app_idx].instance && g_apps[active_app_idx].onCommandFn) {
        g_apps[active_app_idx].onCommandFn(g_apps[active_app_idx].instance, "exit", "");
      }
      markAppStateDirty(active_app_idx); // 延迟到缩小动画完成后静默落盘，杜绝退出瞬间卡顿
      zoom_t = 1.0f;
    } else if (wasFireworks && g_apps[active_app_idx].instance && g_apps[active_app_idx].onCommandFn) {
      g_apps[active_app_idx].onCommandFn(g_apps[active_app_idx].instance, "exit", "");
    }
    int ep = findEnabledPos(active_app_idx);
    home_sel_idx = (ep >= 0) ? ep : 0;
    home_slide_x = 0.0f;
    nav_state = NAV_ZOOMING_OUT;
    last_frame_us = micros(); // 防止定格截图耗时吃掉缩小首帧
    if (!wasFireworks) playCue("back");
  } else if (nav_state == NAV_SETTINGS_EDIT) {
    if (settings_card_idx == 1 && pending_wifi_enabled != wifi_enabled) {
      setWiFiEnabled(pending_wifi_enabled);
    }
    markDisplayPrefsDirty();
    nav_state = NAV_SETTINGS_CAROUSEL;
    playCue("back");
    showToast("设置已保存", 1.0f);
  } else if (nav_state == NAV_SETTINGS_CAROUSEL) {
    home_sel_idx = enabled_app_count;
    zoom_t = 0.0f;
    nav_state = NAV_HOME_CAROUSEL;
    playCue("back");
  }
}

void loopMultiApp() {
  pollSerialCommands();
#ifdef CYBER_BATTERY_ECO
  if (wifi_stack_running && !eco_wifi_sleeping) {
    ArduinoOTA.handle();
    if (captive_portal_active) dnsServer.processNextRequest();
    server.handleClient();
  }
#else
  if (wifi_stack_running) {
    ArduinoOTA.handle();
    if (captive_portal_active) dnsServer.processNextRequest();
    server.handleClient();
  }
#endif
  updateAudio(ota_in_progress);
  if (ota_in_progress) {
    if (millis() - ota_last_activity_ms > 30000u) {
      abortOTAState("OTA watchdog timeout (30s)");
    }
    return;
  }

  HostAppDesc* cur = (nav_state == NAV_HOME_CAROUSEL && g_apps && active_app_idx >= 0 &&
                      active_app_idx < g_app_count && active_app_idx < MAX_THUMB_SLOTS &&
                      app_thumb_valid[active_app_idx])
    ? &g_apps[active_app_idx]
    : activeApp();
  if (!cur) return;
  setAmbientScene(cur->id, (app_mode == 0 && (nav_state == NAV_IN_SCENE || nav_state == NAV_ZOOMING_IN)));

  uint32_t now = millis();
  // 后台防抖持久化（交互静默 >=2.5s 且不在缩放动画中才落盘，彻底消除交互写 Flash 卡顿）
  flushPendingNvsSaves(now);
  // 每 15 秒静默检查并持久化当前场景状态与时间基准（仅非交互期才写 NVS，零 Flash 损耗）
  static uint32_t last_autosave_ms = 0;
  if (now - last_autosave_ms >= 15000u && (now - last_user_activity_ms) >= 3000u) {
    last_autosave_ms = now;
    if (nav_state == NAV_IN_SCENE) {
      saveAppStateToNvs(active_app_idx);
    }
    struct timeval tvNow;
    gettimeofday(&tvNow, nullptr);
    if (tvNow.tv_sec > 1700000000) {
      time_synced = true;
      saveSyncedEpochToNvs(tvNow.tv_sec, false);
    }
  }
  // 每 250ms 检测原生 USB 主机连接（插电脑自动解锁满血 80MHz 60FPS，拔线自动恢复用户省电档位）
  if (now - last_usb_check_ms >= 250u) {
    last_usb_check_ms = now;
    bool usbNow = isUsbHostConnected();
    if (usbNow != usb_host_connected) {
      usb_host_connected = usbNow;
#ifdef CYBER_BATTERY_ECO
      setCpuFrequencyMhz(usb_host_connected ? 240 : 160);
#endif
      if (usb_host_connected) {
        last_user_activity_ms = now;
        idle_dimmed = false;
        if (panel_sleeping) lcdSetPanelSleep(false);
        else applyEffectiveBacklight();
      } else {
        applyEffectiveBacklight();
      }
    }
  }
  updateWiFiConnection(now);
  updateBatteryStatus(now);
  if (g_weather_save_pending) {
    g_weather_save_pending = false;
    saveWeatherPrefs();
  }
  // 辉光管天气自动联网同步（Core 0 异步后台任务，零阻塞屏幕渲染）：连上 Wi-Fi 5 秒后首次同步，此后每 30 分钟自动刷新
  if (wifi_enabled && WiFi.status() == WL_CONNECTED && !panel_sleeping && !ota_in_progress) {
    if ((!g_weather_boot_synced && now > 5000u) ||
        (g_weather_boot_synced && (now - g_weather_last_sync_ms >= 1800000u))) {
      g_weather_boot_synced = true;
      triggerWeatherSyncAsync();
    }
  }
  {
    static uint32_t last_nixie_weather_rev = 0;
    if (g_weather_valid && last_nixie_weather_rev != g_weather_rev &&
        cur && cur->id && strcmp(cur->id, "nixie") == 0 && cur->instance) {
      applyWeatherToNixie();
      last_nixie_weather_rev = g_weather_rev;
    }
  }
#ifdef CYBER_BATTERY_ECO
  ecoUpdateWiFi(now, cur);
#endif

  // 默认常亮不熄屏；仅在用户开启「自动熄屏」(或超长续航档) 且非 USB 插电时，静止 30 秒自动熄屏
  if (usb_host_connected || imu_test_mode || (float)motion_energy > 0.18f) {
    last_user_activity_ms = now;
    if (panel_sleeping) lcdSetPanelSleep(false);
    if (idle_dimmed) { idle_dimmed = false; applyEffectiveBacklight(); }
  } else if (auto_sleep_enabled || power_save_mode == 2) {
    if (!panel_sleeping && (now - last_user_activity_ms) >= 30000u) {
      lcdSetPanelSleep(true);
    }
  }

  if (nav_state != NAV_IN_SCENE) {
    scene_back_armed_ms = 0;
  }

  // 1. 指尖 1敲 / 2敲 / 3敲 机身事件
  int tapEv = pending_tap_event;
  if (tapEv != 0) {
    pending_tap_event = 0;
    scene_back_armed_ms = 0;
    ap_banner_timer = 0.0f;
    last_user_activity_ms = now;
    if (panel_sleeping) {
      lcdSetPanelSleep(false);
      idle_dimmed = false;
      playCue("click");
      tapEv = 0; // 首敲仅点亮唤醒屏幕，不提前 return，继续完成本帧 Wi-Fi/遥测/推屏
    } else if (idle_dimmed) {
      idle_dimmed = false;
      applyEffectiveBacklight();
    }

    if (tapEv != 0 && app_mode == 0) {
      if (nav_state == NAV_IN_SCENE) {
        if (tapEv == 1) {
          cur->onKnockFn(cur->instance);
          playSceneActionCue(cur, "knock");
          showAppActionToast(cur, cur->knockTip);
          markAppStateDirty(active_app_idx);
        } else if (tapEv == 2) {
          cur->onPrimaryFn(cur->instance);
          playSceneActionCue(cur, "primary");
          showAppActionToast(cur, cur->primaryTip);
          markAppStateDirty(active_app_idx);
        } else if (tapEv >= 3) {
          // 猫咪应用已取消三击交互，不执行动作也不出声
          if (!(cur && cur->id && strcmp(cur->id, "cat") == 0)) {
            cur->onSecondaryFn(cur->instance);
            playSceneActionCue(cur, "secondary");
            showAppActionToast(cur, cur->secondTip);
            markAppStateDirty(active_app_idx);
          }
        }
      } else if (nav_state == NAV_HOME_CAROUSEL || nav_state == NAV_SETTINGS_CAROUSEL || nav_state == NAV_SETTINGS_EDIT) {
        // 轮盘态下：敲2下直接确认/进入，编辑态下敲1下步进数值
        if (tapEv >= 2) {
          joystickEnter();
          cur = activeApp();
        } else if (tapEv == 1 && nav_state == NAV_SETTINGS_EDIT) {
          adjustSettingCardValue(settings_card_idx, +1, true);
        }
      }
    }
  }

  // 2. SW 物理按键 (由 Core 0 200Hz 5ms 独立采样消抖，100% 捕获清脆短单击，零帧率耦合)
  if (pending_sw_wake) {
    pending_sw_wake = false;
    ap_banner_timer = 0.0f;
    last_user_activity_ms = now;
    if (panel_sleeping) lcdSetPanelSleep(false);
    if (idle_dimmed) { idle_dimmed = false; applyEffectiveBacklight(); }
  }
  int swEv = pending_sw_event;
  if (swEv != 0) {
    pending_sw_event = 0;
    scene_back_armed_ms = 0;
    ap_banner_timer = 0.0f;
    last_user_activity_ms = now;
    if (panel_sleeping) lcdSetPanelSleep(false);
    if (idle_dimmed) { idle_dimmed = false; applyEffectiveBacklight(); }

    if (swEv < 0) {
      // 长按=返回上一级
      if (imu_test_mode) {
        imu_test_mode = false;
        imu_test_recording = false;
        imu_stream_serial = false;
        playCue("back");
      } else if (app_mode == 1) {
        app_mode = 0;
        playCue("mode");
      } else if (nav_state == NAV_HOME_CAROUSEL) {
        if (home_sel_idx >= enabled_app_count) {
          app_mode = 1;
          playCue("mode");
        } else {
          home_sel_idx = enabled_app_count;
          nav_state = NAV_SETTINGS_CAROUSEL;
          playCue("mode");
        }
      } else {
        joystickBack();
        cur = activeApp();
      }
    } else {
      int clicks = swEv;
      if (imu_test_mode) {
        yaw_deg = 0.0f;
        joy_zero_pitch = constrain((float)pitch_deg, -18.0f, 18.0f);
        joy_zero_roll  = constrain((float)roll_deg, -18.0f, 18.0f);
        playCue("click");
      } else if (app_mode == 1) {
        yaw_deg = 0.0f;
        if (clicks >= 2) app_mode = 0;
        playCue("click");
      } else if (nav_state == NAV_IN_SCENE) {
        bool isFw  = (cur && cur->id && strcmp(cur->id, "fireworks") == 0);
        bool isBik = (cur && cur->id && strcmp(cur->id, "bikini") == 0);
        bool isCat = (cur && cur->id && strcmp(cur->id, "cat") == 0);
        if (clicks == 1) {
          if (isFw) {
            cur->onKnockFn(cur->instance);
          } else if (isBik || isCat) {
            cur->onKnockFn(cur->instance);
            playSceneActionCue(cur, "knock");
          } else {
            cur->onPrimaryFn(cur->instance);
            playSceneActionCue(cur, "primary");
            showAppActionToast(cur, cur->primaryTip);
          }
          markAppStateDirty(active_app_idx);
        } else if (clicks == 2) {
          if (isFw) {
            cur->onPrimaryFn(cur->instance);
          } else if (isBik || isCat) {
            cur->onPrimaryFn(cur->instance);
            playSceneActionCue(cur, "primary");
          } else {
            cur->onSecondaryFn(cur->instance);
            playSceneActionCue(cur, "secondary");
            showAppActionToast(cur, cur->secondTip);
          }
          markAppStateDirty(active_app_idx);
        } else if (!isCat) {
          // 物理按键三击：fireworks/bikini 触发 secondary；其余应用触发 knock，避免与双击重复
          if (isFw || isBik) {
            cur->onSecondaryFn(cur->instance);
            playSceneActionCue(cur, "secondary");
            showAppActionToast(cur, cur->secondTip);
          } else {
            cur->onKnockFn(cur->instance);
            playSceneActionCue(cur, "knock");
            showAppActionToast(cur, cur->knockTip);
          }
          markAppStateDirty(active_app_idx);
        }
      } else {
        if (clicks == 1) {
          joystickEnter();
          cur = activeApp();
        } else {
          joystickStepLeftRight(+1);
          cur = activeApp();
        }
      }
    }
  }

  // 3. 消费 Core 0 200Hz 独立五向体感摇杆事件队列（彻底零丢帧、不受重场景 3D 渲染帧率拖累！）
  while (true) {
    JoyDir stableDir = popJoyEvent();
    if (stableDir == JOY_DIR_NONE) break;
    if (imu_test_mode) continue;

    last_user_activity_ms = now;
    if (panel_sleeping) lcdSetPanelSleep(false);
    if (idle_dimmed) { idle_dimmed = false; applyEffectiveBacklight(); }

    const bool isActiveAppLua = (cur && cur->id &&
                                 (strncmp(cur->id, "lua_", 4) == 0 || isBuiltinOverridden(active_app_idx)));

    if (stableDir == JOY_DIR_BACK) {
      if (app_mode == 0 && nav_state == NAV_IN_SCENE) {
        // 有后倾体感操控的应用保留双后倾防误退 (Lua 1400ms / 内置 1600ms)；没有后倾体感的一律单次后倾直接退出
        bool needDoubleBack = isActiveAppLua ||
                              (cur && cur->id && (
                                strcmp(cur->id, "aerospace") == 0 ||
                                strcmp(cur->id, "wind") == 0 ||
                                strcmp(cur->id, "galaxy") == 0 ||
                                strcmp(cur->id, "cat") == 0));
        if (needDoubleBack) {
          uint32_t backConfirmMs = isActiveAppLua ? 1400u : 1600u;
          if (scene_back_armed_ms != 0 && (now - scene_back_armed_ms) <= backConfirmMs) {
            scene_back_armed_ms = 0;
            joystickBack();
            cur = activeApp();
          } else {
            scene_back_armed_ms = now;
            if (isActiveAppLua && cur->onCommandFn) {
              cur->onCommandFn(cur->instance, "tilt_back", "");
              markAppStateDirty(active_app_idx);
            }
          }
        } else {
          scene_back_armed_ms = 0;
          joystickBack();
          cur = activeApp();
        }
      } else if (app_mode == 1 || nav_state == NAV_ZOOMING_IN ||
                 nav_state == NAV_SETTINGS_CAROUSEL || nav_state == NAV_SETTINGS_EDIT) {
        scene_back_armed_ms = 0;
        joystickBack();
        cur = activeApp();
      }
    } else {
      // 场景内左右轻微手腕回弹不再清空双后倾计时器，仅在前倾或非场景态清零
      if (stableDir == JOY_DIR_FWD || nav_state != NAV_IN_SCENE) {
        scene_back_armed_ms = 0;
      }
      if (app_mode == 0 && (nav_state == NAV_HOME_CAROUSEL || nav_state == NAV_SETTINGS_CAROUSEL || nav_state == NAV_SETTINGS_EDIT)) {
        if (stableDir == JOY_DIR_LEFT || stableDir == JOY_DIR_RIGHT) {
          int dir = (stableDir == JOY_DIR_RIGHT) ? +1 : -1;
          joystickStepLeftRight(dir);
          cur = activeApp();
        } else if (stableDir == JOY_DIR_FWD) {
          joystickEnter();
          cur = activeApp();
        }
      } else if (app_mode == 0 && nav_state == NAV_IN_SCENE && zoom_t >= 0.99f &&
                 cur && cur->id &&
                 (isActiveAppLua ||
                  strcmp(cur->id, "aquarium") == 0 || strcmp(cur->id, "wind") == 0 ||
                  strcmp(cur->id, "album") == 0 || strcmp(cur->id, "todo") == 0 ||
                  strcmp(cur->id, "nixie") == 0 || strcmp(cur->id, "lyric") == 0 ||
                  strcmp(cur->id, "seasons") == 0 || strcmp(cur->id, "fireworks") == 0) &&
                 (stableDir == JOY_DIR_LEFT || stableDir == JOY_DIR_RIGHT)) {
        // 全屏场景内左右倾切换鱼缸生态/烟花城市/风洞车型/照片/待办项/Lua四向操作（含同名热覆盖 Lua）
        if (cur->onCommandFn) {
          cur->onCommandFn(cur->instance, (stableDir == JOY_DIR_RIGHT) ? "tilt_right" : "tilt_left", "");
          markAppStateDirty(active_app_idx);
        }
        if (!isActiveAppLua) playSceneActionCue(cur, "tilt");
      } else if (app_mode == 0 && nav_state == NAV_IN_SCENE && zoom_t >= 0.99f &&
                 cur && cur->id &&
                 (isActiveAppLua || strcmp(cur->id, "todo") == 0 || strcmp(cur->id, "album") == 0) &&
                 stableDir == JOY_DIR_FWD) {
        // 待办场景前倾完成当前待办；电子相册前倾切换下一张照片；Lua 动态应用（含同名热覆盖 Lua）前倾触发交互
        if (cur->onCommandFn) {
          cur->onCommandFn(cur->instance, "tilt_fwd", "");
          markAppStateDirty(active_app_idx);
        }
      }
    }
  }

  // USB 串口 40Hz 高速 IMU 遥测流（仅在体感测试页开启 IMU_STREAM:1 时输出）
  if (imu_stream_serial && (now - imu_stream_last_ms >= 25u)) {
    imu_stream_last_ms = now;
    float pkShock = (float)imu_shock_peak;
    float pkJerk  = (float)imu_jerk_peak;
    float pkGsum  = (float)imu_gsum_peak;
    imu_shock_peak = 0.0f;
    imu_jerk_peak  = 0.0f;
    imu_gsum_peak  = 0.0f;
    Serial.printf("@IMU:%lu,%.4f,%.4f,%.4f,%.2f,%.2f,%.2f,%.4f,%.4f,%.4f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.4f,%.4f,%.4f,%.2f,%.4f,%.4f,%.2f,%u,%u,%lu,%d,%lu\n",
      (unsigned long)now,
      (float)imu_raw_ax, (float)imu_raw_ay, (float)imu_raw_az,
      (float)imu_raw_gx, (float)imu_raw_gy, (float)imu_raw_gz,
      (float)imu_fax, (float)imu_fay, (float)imu_faz,
      (float)imu_gx_dps, (float)imu_gy_dps, (float)imu_gz_dps,
      (float)pitch_deg, (float)roll_deg, (float)yaw_deg,
      (float)imu_cur_dp, (float)imu_cur_dr, (float)imu_g_norm,
      (float)imu_shock_inst, (float)imu_jerk_inst, (float)imu_gsum_inst,
      pkShock, pkJerk, pkGsum,
      (unsigned)imu_cur_raw_dir, (unsigned)imu_last_fired_dir,
      (unsigned long)(imu_last_fired_ms ? (now - (uint32_t)imu_last_fired_ms) : 99999u),
      (int)imu_last_tap_ev,
      (unsigned long)(imu_last_tap_ms ? (now - (uint32_t)imu_last_tap_ms) : 99999u));
  }

  // ST7789 0x10 息屏休眠期间停止全息光栅化与 SPI 传输，Core 1 深度让出 CPU 进入 WAITI 待机
  if (panel_sleeping) {
    vTaskDelay(pdMS_TO_TICKS(15));
    return;
  }

  // 4. 分档动态帧率调度（底层统一 80MHz GDMA 乒乓异步推屏）
  //    - 标准模式 / 插电脑 USB / 缩放动画：0 人工限帧，顶满物理极限 (~55-64FPS)
  //    - 均衡省电：35FPS (28.5ms) + 帧间 WAITI 休眠，比原版更省电
  //    - 超长续航：24FPS (41.6ms) + 限亮 35% + 静止息屏
  uint32_t targetFrameUs = 0u;
  if (!usb_host_connected && !g_boot_splash.active && nav_state != NAV_ZOOMING_IN && nav_state != NAV_ZOOMING_OUT) {
    if (power_save_mode == 1) targetFrameUs = 28500u;
    else if (power_save_mode == 2) targetFrameUs = 41600u;
  }

  uint32_t nowUs = micros();
  if (last_frame_us == 0u || (uint32_t)(nowUs - last_frame_us) >= targetFrameUs) {
    float raw_dt = (last_frame_us == 0u) ? 0.016f : ((float)(uint32_t)(nowUs - last_frame_us) * 1e-6f);
    last_frame_us = nowUs;
    current_fps = current_fps * 0.85f + (1.0f / fmaxf(0.005f, raw_dt)) * 0.15f;
    float sim_dt = fminf(raw_dt, 0.25f);
    uint32_t renderStartUs = micros();

    if (g_boot_splash.active) {
      if (digitalRead(PIN_USER_SW) == LOW && g_boot_splash.t > 0.55f) {
        g_boot_splash.active = false;
      } else {
        const char* bcue = g_boot_splash.step(sim_dt, &canvas);
        if (bcue) playCue(bcue);
        g_boot_splash.render(canvas);
        stat_render_ms = stat_render_ms * 0.85f + ((float)(micros() - renderStartUs) * 0.001f) * 0.15f;
        lcdFlush();
        return;
      }
    }

    if (imu_test_mode) {
      drawImuTestScreen(current_fps);
      stat_render_ms = stat_render_ms * 0.85f + ((float)(micros() - renderStartUs) * 0.001f) * 0.15f;
      lcdFlush();
      return;
    }

    if (app_mode == 1) {
      drawHUD(current_fps);
      stat_render_ms = stat_render_ms * 0.85f + ((float)(micros() - renderStartUs) * 0.001f) * 0.15f;
      lcdFlush();
      return;
    }

    // 推进平滑放大 / 缩小动画（单帧步进钳位 <=0.035s，彻底杜绝首帧跳格）
    if (nav_state == NAV_ZOOMING_IN) {
      zoom_t += fminf(sim_dt, 0.035f) / 0.24f;
      if (zoom_t >= 1.0f) {
        zoom_t = 1.0f;
        nav_state = NAV_IN_SCENE;
      }
    } else if (nav_state == NAV_ZOOMING_OUT) {
      zoom_t -= fminf(sim_dt, 0.035f) / 0.22f;
      if (zoom_t <= 0.0f) {
        zoom_t = 0.0f;
        nav_state = NAV_HOME_CAROUSEL;
      }
    }

    HostInput in;
    in.uptimeSec = now * 0.001f;
    // 在主轮盘/设置等非全屏沉浸态下完全隔离体感倾角，避免左右切换应用时触发预览场景内部交互；进入全屏后 100% 释放真实 3D 姿态!
    bool fullImuToScene = (nav_state == NAV_IN_SCENE);
    in.thumbnail = !fullImuToScene;
    in.pitchDeg = fullImuToScene ? (float)pitch_deg : 0.0f;
    in.rollDeg  = fullImuToScene ? (float)roll_deg  : 0.0f;
    in.yawDeg   = fullImuToScene ? (float)yaw_deg   : 0.0f;
    in.motionEnergy = fullImuToScene ? (float)motion_energy : 0.0f;
    if (fullImuToScene) {
      taskENTER_CRITICAL(&imuMux);
      in.quat = imu_quat;
      taskEXIT_CRITICAL(&imuMux);
    } else {
      in.quat = Holo3D::Quat{1.0f, 0.0f, 0.0f, 0.0f};
    }
    in.mirror = mirror_mode;
    in.muted = audio_muted;
    fillTime(in);

    if (nav_state == NAV_SETTINGS_CAROUSEL || nav_state == NAV_SETTINGS_EDIT) {
      SettingsCarouselViewState sst;
      sst.cardIdx = settings_card_idx;
      sst.editing = (nav_state == NAV_SETTINGS_EDIT);
      sst.brightnessPct = lcd_brightness;
      sst.wifiEnabled = sst.editing ? pending_wifi_enabled : wifi_enabled;
      sst.powerMode = power_save_mode;
      sst.madctlIdx = lcd_madctl_idx;
      sst.muted = audio_muted;
      sst.dndEnabled = dnd_enabled;
      sst.volumePct = audio_volume;
      sst.ipStr = ip_str.c_str();
      sst.wifiStatusStr = wifi_status_str.c_str();
      sst.apPassStr = AP_PASS;
      sst.hour = in.hour;
      sst.minute = in.minute;
      sst.phaseSec = in.uptimeSec;
      drawSettingsCarouselScreen(canvas, sst);
    } else {
      // 主桌面轮盘与进出缩放过渡态：优先使用 PSRAM 缩略图 + Q16 极速缩放 (<1.5ms，锁满 60FPS 极度丝滑！)
      // 全屏场景态：实时运行完整 3D 动画！
      bool isHomeSettingsCard = (nav_state == NAV_HOME_CAROUSEL && home_sel_idx >= enabled_app_count);
      bool usedThumbCache = false;
      float zoomCurScale = 1.0f;
      if (nav_state != NAV_IN_SCENE) {
        float u = Holo3D::clampf(zoom_t, 0.0f, 1.0f);
        float eased = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
        zoomCurScale = HOME_PREVIEW_SCALE + (1.0f - HOME_PREVIEW_SCALE) * eased;
      }
      if (!isHomeSettingsCard && cur) {
        bool hasValidThumb = (active_app_idx >= 0 && active_app_idx < MAX_THUMB_SLOTS && app_thumb_valid[active_app_idx]);
        if (nav_state == NAV_HOME_CAROUSEL && hasValidThumb) {
          home_slide_x *= expf(-sim_dt * 18.0f);
          if (fabsf(home_slide_x) < 0.25f) home_slide_x = 0.0f;
          int tx = (int)roundf(ZOOM_PIVOT_X * (1.0f - HOME_PREVIEW_SCALE) + home_slide_x);
          int ty = (int)roundf(ZOOM_PIVOT_Y * (1.0f - HOME_PREVIEW_SCALE));
          blitAppThumb(work_fb, app_thumbs[active_app_idx], tx, ty);
          usedThumbCache = true;
        } else if ((nav_state == NAV_ZOOMING_IN || nav_state == NAV_ZOOMING_OUT) && hasValidThumb) {
          blitScaledThumbToFb(work_fb, app_thumbs[active_app_idx], THUMB_W, THUMB_H, zoomCurScale);
          usedThumbCache = true;
        } else {
          bool isCurLua = false;
#ifdef CYBER_ENABLE_LUA_STORE
          isCurLua = (cur && cur->id && (strncmp(cur->id, "lua_", 4) == 0 || isBuiltinOverridden(active_app_idx)));
#endif
          if (isCurLua) {
            in.dt = fminf(sim_dt, 0.10f);
            const char* soundCue = cur->stepFn(cur->instance, in);
            if (fullImuToScene && soundCue && *soundCue) playCue(soundCue);
          } else {
            float rem = fminf(sim_dt, 0.10f);
            while (rem > 0.0005f) {
              float step_dt = fminf(rem, 0.04f);
              in.dt = step_dt;
              const char* soundCue = cur->stepFn(cur->instance, in);
              if (fullImuToScene && soundCue && *soundCue) playCue(soundCue);
              rem -= step_dt;
            }
          }
          in.dt = sim_dt;
          canvas.resetState();
          cur->renderFn(cur->instance, canvas, in);
        }
      }

      if (nav_state != NAV_IN_SCENE) {
        // cubic ease-out 缩放插值
        float u = Holo3D::clampf(zoom_t, 0.0f, 1.0f);
        float eased = 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
        float curScale = HOME_PREVIEW_SCALE + (1.0f - HOME_PREVIEW_SCALE) * eased;

        int totalHome = enabled_app_count + 1;
        int sel = constrain(home_sel_idx, 0, totalHome - 1);
        int prevI = (sel - 1 + totalHome) % totalHome;
        int nextI = (sel + 1) % totalHome;

        auto itemId = [&](int pos) -> const char* {
          if (pos >= enabled_app_count) return "settings";
          int realIdx = getEnabledAppIdx(pos);
          return g_apps[realIdx].id ? g_apps[realIdx].id : "aquarium";
        };
        auto itemTitle = [&](int pos) -> const char* {
          if (pos >= enabled_app_count) return "系统设置";
          int realIdx = getEnabledAppIdx(pos);
          return g_apps[realIdx].shortName ? g_apps[realIdx].shortName : g_apps[realIdx].name;
        };

        HomeCarouselViewState hst;
        hst.selectedIdx = sel;
        hst.appCount = enabled_app_count;
        hst.curId = itemId(sel);
        hst.curTitle = itemTitle(sel);
        hst.prevId = itemId(prevI);
        hst.prevTitle = itemTitle(prevI);
        hst.nextId = itemId(nextI);
        hst.nextTitle = itemTitle(nextI);
        hst.zoomScale = curScale;
        hst.phaseSec = in.uptimeSec;
        hst.brightnessPct = lcd_brightness;
        hst.wifiEnabled = wifi_enabled;
        hst.wifiConnected = (wifi_enabled && WiFi.status() == WL_CONNECTED);
        hst.powerMode = power_save_mode;
        hst.madctlIdx = lcd_madctl_idx;
        if (!usedThumbCache) {
          home_slide_x *= expf(-sim_dt * 18.0f);
          if (fabsf(home_slide_x) < 0.25f) home_slide_x = 0.0f;
        }
        hst.muted = audio_muted;
        hst.dndEnabled = dnd_enabled;
        hst.volumePct = audio_volume;
        hst.batteryValid = battery_valid;
        hst.batteryCharging = battery_charging;
        hst.batteryPct = battery_pct;
        hst.ipStr = ip_str.c_str();
        hst.slideOffsetX = (nav_state == NAV_HOME_CAROUSEL) ? home_slide_x : 0.0f;
        hst.thumbBlitted = usedThumbCache;
        drawHomeCarouselOverlay(canvas, work_fb, hst);
      }
    }

    if (toast_timer > 0.0f) {
      toast_timer = 0.0f;
    }

    if (ap_banner_timer > 0.0f && wifi_enabled && captive_portal_active) {
      ap_banner_timer = fmaxf(0.0f, ap_banner_timer - sim_dt);
      float a = Holo3D::clampf(ap_banner_timer / 1.0f, 0.0f, 0.92f);
      canvas.resetState();
      canvas.globalAlpha = a * 0.78f;
      canvas.fillStyle = "#04131d";
      canvas.fillRect(36, 4, 248, 17);
      canvas.globalAlpha = a;
      canvas.strokeStyle = "#00d8f0";
      canvas.lineWidth = 1.0f;
      canvas.strokeRect(36, 4, 248, 17);
      canvas.setFont("9.5px monospace");
      canvas.setTextAlign("center");
      canvas.setTextBaseline("middle");
      canvas.fillStyle = "#7ef8ff";
      char apTip[64];
      snprintf(apTip, sizeof(apTip), "AP: %s · %s", AP_SSID, ip_str.c_str());
      canvas.fillText(apTip, LCD_W / 2, 12.5f);
    }

    if (boot_ip_banner_timer > 0.0f && wifi_enabled) {
      boot_ip_banner_timer = fmaxf(0.0f, boot_ip_banner_timer - sim_dt);
      float a = Holo3D::clampf(boot_ip_banner_timer / 1.2f, 0.0f, 0.65f);
      canvas.resetState();
      canvas.globalAlpha = a;
      canvas.setFont("9px monospace");
      canvas.setTextAlign("center");
      canvas.setTextBaseline("bottom");
      canvas.fillStyle = "#5ad8f0";
      char ipTip[64];
      snprintf(ipTip, sizeof(ipTip), "OTA http://%s/", ip_str.c_str());
      canvas.fillText(ipTip, LCD_W / 2, LCD_H - 3);
    }

    float rMs = (float)(micros() - renderStartUs) * 0.001f;
    stat_render_ms = (stat_render_ms <= 0.1f) ? rMs : (stat_render_ms * 0.85f + rMs * 0.15f);
    lcdFlush();
  } else {
    // 省电档按剩余帧间隔自适应休眠 1~4ms 进入 WAITI，减少 Core 1 无谓唤醒同时保持按键/体感延迟 < 4ms
    uint32_t elapsedUs = (uint32_t)(nowUs - last_frame_us);
    uint32_t remMs = (targetFrameUs > elapsedUs) ? ((targetFrameUs - elapsedUs) / 1000u) : 1u;
    uint32_t sleepMs = (remMs > 4u) ? 4u : ((remMs < 1u) ? 1u : remMs);
    vTaskDelay(pdMS_TO_TICKS(sleepMs));
  }
}

// ===== 单应用固件 100% 兼容包装器（在主轮盘同样拥有 [当前场景动态小图, 系统设置卡] 五向摇杆体验!） =====
template <typename SceneT>
void setupApp(SceneT& scene) {
  static HostAppDesc singleSlot;
  singleSlot = makeAppSlot<SceneT>(
    CYBER_APP_ID,
    CYBER_APP_NAME,
    CYBER_APP_NAME,
    "主互动",
    "切换子模式",
    "体感互动"
  );
  applyDefaultTipsForId(singleSlot);
  singleSlot.instance = &scene;
  singleSlot.createInPsram = nullptr;
  scene.init();
  setupMultiApp(&singleSlot, 1, 0);
}

template <typename SceneT>
void loopApp(SceneT&) {
  loopMultiApp();
}

#endif // ARDUINO

} // namespace HostRuntime

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC pop_options
#endif
