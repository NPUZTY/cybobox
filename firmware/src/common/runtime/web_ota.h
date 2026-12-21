#pragma once
/*
 * CyberAquarium Runtime · 时钟同步、HUD/IMU 测试页、Wi-Fi 省电引擎、Web 控制台与智能双兼容 OTA
 */

namespace HostRuntime {

// 天气全局变量已上移至 runtime_state.h，供 Lua net.weather() 与辉光管时钟共享

void loadWeatherPrefs() {
  prefs.begin("weather", true);
  String cityS = prefs.getString("city", "");
  float lat    = prefs.getFloat("lat", 0.0f);
  float lon    = prefs.getFloat("lon", 0.0f);
  bool hasc    = prefs.getBool("hasc", false);
  String condS = prefs.getString("cond", "sunny");
  int temp     = prefs.getInt("temp", 22);
  int hum      = prefs.getInt("hum", 58);
  bool valid   = prefs.getBool("valid", false);
  prefs.end();

  taskENTER_CRITICAL(&g_weatherMux);
  strncpy(g_weather_city, cityS.c_str(), sizeof(g_weather_city) - 1);
  g_weather_city[sizeof(g_weather_city) - 1] = '\0';
  g_weather_lat = lat;
  g_weather_lon = lon;
  g_weather_has_coords = hasc;
  strncpy(g_weather_cond, condS.length() ? condS.c_str() : "sunny", sizeof(g_weather_cond) - 1);
  g_weather_cond[sizeof(g_weather_cond) - 1] = '\0';
  g_weather_temp = temp;
  g_weather_hum  = hum;
  g_weather_valid = valid;
  taskEXIT_CRITICAL(&g_weatherMux);
}

void saveWeatherPrefs() {
  char cityBuf[48], condBuf[16];
  float lat, lon;
  bool hasc, valid;
  int temp, hum;
  taskENTER_CRITICAL(&g_weatherMux);
  memcpy(cityBuf, g_weather_city, sizeof(cityBuf));
  memcpy(condBuf, g_weather_cond, sizeof(condBuf));
  lat = g_weather_lat;
  lon = g_weather_lon;
  hasc = g_weather_has_coords;
  temp = g_weather_temp;
  hum = g_weather_hum;
  valid = g_weather_valid;
  taskEXIT_CRITICAL(&g_weatherMux);

  prefs.begin("weather", false);
  prefs.putString("city", cityBuf);
  prefs.putFloat("lat", lat);
  prefs.putFloat("lon", lon);
  prefs.putBool("hasc", hasc);
  prefs.putString("cond", condBuf);
  prefs.putInt("temp", temp);
  prefs.putInt("hum", hum);
  prefs.putBool("valid", valid);
  prefs.end();
}

void onAppInstantiatedHook(int idx) {
  if (!g_apps || idx < 0 || idx >= g_app_count) return;
  HostAppDesc& slot = g_apps[idx];
  if (!slot.instance || !slot.onCommandFn || !slot.id || strcmp(slot.id, "nixie") != 0) return;
  char condBuf[16];
  int temp, hum;
  bool valid;
  taskENTER_CRITICAL(&g_weatherMux);
  memcpy(condBuf, g_weather_cond, sizeof(condBuf));
  temp = g_weather_temp;
  hum = g_weather_hum;
  valid = g_weather_valid;
  taskEXIT_CRITICAL(&g_weatherMux);
  if (!valid) return;
  char arg[40];
  snprintf(arg, sizeof(arg), "%s,%d,%d", condBuf, temp, hum);
  slot.onCommandFn(slot.instance, "weather", arg);
}

void refreshNixieThumbIfBackground() {
  if (!g_apps || !work_fb) return;
  for (int i = 0; i < g_app_count; i++) {
    if (g_apps[i].id && strcmp(g_apps[i].id, "nixie") == 0) {
      if (isAppEnabled(i) && (i != active_app_idx || nav_state != NAV_IN_SCENE)) {
        warmupAppThumb(i, g_apps[i].instance != nullptr);
      }
      break;
    }
  }
}

void applyWeatherToNixie() {
  if (!g_apps) return;
  char condBuf[16];
  int temp, hum;
  bool valid;
  taskENTER_CRITICAL(&g_weatherMux);
  memcpy(condBuf, g_weather_cond, sizeof(condBuf));
  temp = g_weather_temp;
  hum = g_weather_hum;
  valid = g_weather_valid;
  taskEXIT_CRITICAL(&g_weatherMux);
  if (!valid) return;

  char arg[40];
  snprintf(arg, sizeof(arg), "%s,%d,%d", condBuf, temp, hum);
  for (int i = 0; i < g_app_count; i++) {
    if (g_apps[i].id && strcmp(g_apps[i].id, "nixie") == 0) {
      if (g_apps[i].instance && g_apps[i].onCommandFn) {
        g_apps[i].onCommandFn(g_apps[i].instance, "weather", arg);
        saveAppStateToNvs(i);
      }
      if (isAppEnabled(i) && (i != active_app_idx || nav_state != NAV_IN_SCENE)) {
        warmupAppThumb(i, g_apps[i].instance != nullptr);
      }
      break;
    }
  }
}

static bool httpGetPlain(const char* host, const String& path, String& bodyOut, uint32_t timeoutMs = 3500u) {
  WiFiClient client;
  client.setTimeout(timeoutMs);
  if (!client.connect(host, 80, (int)timeoutMs)) return false;
  client.print(String("GET ") + path + " HTTP/1.0\r\nHost: " + host +
               "\r\nUser-Agent: curl/8.0\r\nConnection: close\r\n\r\n");
  uint32_t t0 = millis();
  String raw;
  raw.reserve(768);
  while (client.connected() || client.available()) {
    while (client.available()) {
      char c = (char)client.read();
      if (raw.length() < 1536) raw += c;
    }
    if (millis() - t0 > timeoutMs) break;
    delay(2);
  }
  client.stop();
  int hdrEnd = raw.indexOf("\r\n\r\n");
  if (hdrEnd < 0) return false;
  bodyOut = raw.substring(hdrEnd + 4);
  bodyOut.trim();
  return bodyOut.length() > 0;
}

bool syncWeatherOnline(bool fromCore1 = false) {
  if (!wifi_enabled || WiFi.status() != WL_CONNECTED) return false;
  char citySnap[48];
  float latSnap, lonSnap;
  bool hasCoordsSnap;
  taskENTER_CRITICAL(&g_weatherMux);
  memcpy(citySnap, g_weather_city, sizeof(citySnap));
  latSnap = g_weather_lat;
  lonSnap = g_weather_lon;
  hasCoordsSnap = g_weather_has_coords;
  taskEXIT_CRITICAL(&g_weatherMux);

  String body;
  bool ok = false;
  const char* newCond = "sunny";
  int newTemp = 22;
  int newHum = 58;

  // 方式 A：已选城市坐标 → Open-Meteo 极速明文 HTTP (温度/湿度/WMO天气码)
  if (hasCoordsSnap) {
    char path[160];
    snprintf(path, sizeof(path),
             "/v1/forecast?latitude=%.4f&longitude=%.4f&current=temperature_2m,relative_humidity_2m,weather_code",
             latSnap, lonSnap);
    if (httpGetPlain("api.open-meteo.com", String(path), body, 3500u)) {
      int curPos = body.indexOf("\"current\":");
      if (curPos >= 0) {
        String sub = body.substring(curPos);
        int tPos = sub.indexOf("\"temperature_2m\":");
        int hPos = sub.indexOf("\"relative_humidity_2m\":");
        int cPos = sub.indexOf("\"weather_code\":");
        if (tPos >= 0 && hPos >= 0) {
          float tf = sub.substring(tPos + 17).toFloat();
          int hum = sub.substring(hPos + 23).toInt();
          int wmo = (cPos >= 0) ? sub.substring(cPos + 15).toInt() : 0;
          newTemp = std::clamp((int)roundf(tf), -50, 60);
          newHum  = std::clamp(hum, 0, 100);
          if (wmo <= 1) newCond = "sunny";
          else if (wmo <= 3 || wmo == 45 || wmo == 48) newCond = "cloudy";
          else if ((wmo >= 71 && wmo <= 77) || wmo == 85 || wmo == 86) newCond = "snow";
          else newCond = "rain";
          ok = true;
        }
      }
    }
  }

  // 方式 B：自动 IP 定位或城市拼音 → wttr.in 明文 HTTP
  if (!ok) {
    String path = "/";
    if (citySnap[0] != '\0' && !hasCoordsSnap) {
      for (size_t i = 0; citySnap[i] != '\0'; i++) {
        char c = citySnap[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') path += c;
      }
    }
    path += "?format=%25C|%25t|%25h";
    if (httpGetPlain("wttr.in", path, body, 4500u)) {
      int p1 = body.indexOf('|');
      int p2 = (p1 >= 0) ? body.indexOf('|', p1 + 1) : -1;
      if (p1 > 0 && p2 > p1) {
        String cStr = body.substring(0, p1); cStr.toLowerCase();
        String tStr = body.substring(p1 + 1, p2);
        String hStr = body.substring(p2 + 1);
        newTemp = std::clamp((int)tStr.toInt(), -50, 60);
        newHum  = std::clamp((int)hStr.toInt(), 0, 100);
        if (cStr.indexOf("snow") >= 0 || cStr.indexOf("sleet") >= 0 || cStr.indexOf("blizzard") >= 0) newCond = "snow";
        else if (cStr.indexOf("rain") >= 0 || cStr.indexOf("drizzle") >= 0 || cStr.indexOf("shower") >= 0 || cStr.indexOf("thunder") >= 0) newCond = "rain";
        else if (cStr.indexOf("cloud") >= 0 || cStr.indexOf("overcast") >= 0 || cStr.indexOf("fog") >= 0 || cStr.indexOf("mist") >= 0 || cStr.indexOf("haze") >= 0 || cStr.indexOf("smoke") >= 0) newCond = "cloudy";
        else newCond = "sunny";
        ok = true;
      }
    }
  }

  g_weather_last_sync_ms = millis();
  if (ok) {
    taskENTER_CRITICAL(&g_weatherMux);
    strncpy(g_weather_cond, newCond, sizeof(g_weather_cond) - 1);
    g_weather_cond[sizeof(g_weather_cond) - 1] = '\0';
    g_weather_temp = newTemp;
    g_weather_hum  = newHum;
    g_weather_valid = true;
    g_weather_rev = g_weather_rev + 1;
    taskEXIT_CRITICAL(&g_weatherMux);

    if (fromCore1) saveWeatherPrefs();
    else g_weather_save_pending = true;

    Serial.printf("[WEATHER] 同步成功: city=%s cond=%s temp=%dC hum=%d%%\n",
                  citySnap[0] ? citySnap : "AUTO", newCond, newTemp, newHum);
  }
  return ok;
}

volatile bool g_weather_sync_busy = false;
static void weatherSyncTaskFn(void*) {
  syncWeatherOnline(false);
  g_weather_sync_busy = false;
  vTaskDelete(nullptr);
}
void triggerWeatherSyncAsync() {
  if (g_weather_sync_busy || !wifi_enabled || WiFi.status() != WL_CONNECTED) return;
  g_weather_sync_busy = true;
  if (xTaskCreatePinnedToCore(weatherSyncTaskFn, "wsync", 4096, nullptr, 1, nullptr, 0) != pdPASS) {
    g_weather_sync_busy = false;
  }
}

// ===== Wi-Fi 真实硬件开关控制与智能双兼容 OTA =====
DNSServer dnsServer;
bool captive_portal_active = false;
String wifi_status_str = "INIT";
String ip_str = "0.0.0.0";
String wifi_static_ip = "";
String wifi_static_gw = "";
String wifi_static_mask = "255.255.255.0";
String wifi_static_dns = "223.5.5.5";
bool wifi_using_static_ip = false;
bool wifi_static_fallback_tried = false;
bool wifi_sta_connecting = false;
uint32_t wifi_sta_connect_start_ms = 0;
uint32_t wifi_sta_timeout_ms = 8500;
bool wifi_sta_serial_ack = false;
String wifi_connecting_ssid = "";
String wifi_connecting_pass = "";
int ota_percent = 0;

String getDeviceMac() {
  uint64_t mac = ESP.getEfuseMac();
  char buf[24];
  snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
           (unsigned)(mac & 0xFFu), (unsigned)((mac >> 8) & 0xFFu),
           (unsigned)((mac >> 16) & 0xFFu), (unsigned)((mac >> 24) & 0xFFu),
           (unsigned)((mac >> 32) & 0xFFu), (unsigned)((mac >> 40) & 0xFFu));
  return String(buf);
}

String getDeviceId() {
  uint64_t mac = ESP.getEfuseMac();
  char buf[16];
  snprintf(buf, sizeof(buf), "CA-%02X%02X%02X",
           (unsigned)((mac >> 24) & 0xFFu),
           (unsigned)((mac >> 32) & 0xFFu),
           (unsigned)((mac >> 40) & 0xFFu));
  return String(buf);
}

void startMdnsService() {
  MDNS.end();
  if (MDNS.begin(MDNS_HOST)) {
    MDNS.addService("http", "tcp", 80);
    MDNS.addServiceTxt("http", "tcp", "app", "cyber-aquarium");
    MDNS.addServiceTxt("http", "tcp", "id", getDeviceId().c_str());
    MDNS.addServiceTxt("http", "tcp", "ver", CYBER_APP_VERSION);
  }
}

void loadStaticIpPrefs() {
  prefs.begin("wifi", true);
  wifi_static_ip   = prefs.getString("sip", "");
  wifi_static_gw   = prefs.getString("sgw", "");
  wifi_static_mask = prefs.getString("smask", "255.255.255.0");
  wifi_static_dns  = prefs.getString("sdns", "223.5.5.5");
  prefs.end();
  wifi_static_ip.trim();
  wifi_static_gw.trim();
  wifi_static_mask.trim();
  wifi_static_dns.trim();
  if (wifi_static_mask.length() == 0) wifi_static_mask = "255.255.255.0";
  if (wifi_static_dns.length() == 0) wifi_static_dns = "223.5.5.5";
}

bool applyStaticIpConfigIfEnabled() {
  IPAddress ip, gw, mask, dns;
  if (wifi_static_ip.length() > 0 && ip.fromString(wifi_static_ip)) {
    if (wifi_static_gw.length() == 0 || !gw.fromString(wifi_static_gw)) {
      gw = IPAddress(ip[0], ip[1], ip[2], 1);
    }
    if (!mask.fromString(wifi_static_mask)) {
      mask = IPAddress(255, 255, 255, 0);
    }
    if (!dns.fromString(wifi_static_dns)) {
      dns = gw;
    }
    if (WiFi.config(ip, gw, mask, dns)) {
      wifi_using_static_ip = true;
      Serial.printf("[WIFI] 启用固定局域网 IP=%s GW=%s MASK=%s DNS=%s\n",
                    ip.toString().c_str(), gw.toString().c_str(),
                    mask.toString().c_str(), dns.toString().c_str());
      return true;
    }
  }
  WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE, INADDR_NONE);
  wifi_using_static_ip = false;
  return false;
}

uint8_t ota_probe_buf[64];
size_t ota_probe_len = 0;
size_t ota_stream_offset = 0;
bool ota_is_merged_bin = false;
bool ota_header_decided = false;
bool ota_write_ok = false;
uint32_t ota_last_activity_ms = 0;

void abortOTAState(const char* reason = nullptr) {
  if (Update.isRunning()) {
    Update.abort();
  }
  ota_in_progress = false;
  ota_write_ok = false;
  ota_percent = 0;
  ota_probe_len = 0;
  ota_stream_offset = 0;
  ota_is_merged_bin = false;
  ota_header_decided = false;
  if (reason && reason[0]) {
    Serial.printf("[OTA] %s\n", reason);
  }
}

void drawOTAScreen(int pct, const char* label) {
  canvas.resetState();
  canvas.fillStyle = "#000000";
  canvas.fillRect(0, 0, LCD_W, LCD_H);
  canvas.strokeStyle = "#00ebff";
  canvas.lineWidth = 1.2f;
  canvas.strokeRect(10, 10, LCD_W - 20, LCD_H - 20);

  canvas.setFont("bold 16px monospace");
  canvas.setTextAlign("center");
  canvas.setTextBaseline("middle");
  canvas.fillStyle = "#00ebff";
  canvas.fillText("WIRELESS OTA UPDATE", LCD_W / 2, 62);

  canvas.setFont("12px sans-serif");
  canvas.fillStyle = "#e6f7ff";
  canvas.fillText(label, LCD_W / 2, 96);

  canvas.strokeStyle = "#00ebff";
  canvas.strokeRect(36, 124, 248, 22);
  int barW = (242 * constrain(pct, 0, 100)) / 100;
  if (barW > 0) {
    canvas.fillStyle = "#3cff96";
    canvas.fillRect(39, 127, barW, 16);
  }
  char buf[32];
  snprintf(buf, sizeof(buf), "%d%%", pct);
  canvas.setFont("bold 16px monospace");
  canvas.fillStyle = "#ffc33c";
  canvas.fillText(buf, LCD_W / 2, 168);
  lcdFlush(true);
}

void drawHUD(float fps) {
  canvas.resetState();
  canvas.fillStyle = "#000000";
  canvas.fillRect(0, 0, LCD_W, LCD_H);

  canvas.strokeStyle = "#163846";
  canvas.lineWidth = 1.0f;
  canvas.strokeRect(4, 4, LCD_W - 8, LCD_H - 8);
  canvas.beginPath();
  canvas.moveTo(4, 28); canvas.lineTo(LCD_W - 4, 28);
  canvas.strokeStyle = "#007891";
  canvas.stroke();

  HostAppDesc* cur = activeApp();
  const char* title = (cur && cur->name) ? cur->name : CYBER_APP_NAME;

  canvas.setFont("11px sans-serif");
  canvas.setTextAlign("left");
  canvas.setTextBaseline("middle");
  canvas.fillStyle = "#00ebff";
  canvas.fillText(title, 12, 16);

  char vbuf[48];
  snprintf(vbuf, sizeof(vbuf), "%s · %.0fFPS", CYBER_APP_VERSION, fps);
  canvas.setTextAlign("right");
  canvas.fillStyle = "#3cff96";
  canvas.fillText(vbuf, LCD_W - 12, 16);

  float cx = 80, cy = 108, r = 50;
  canvas.beginPath(); canvas.arc(cx, cy, r, 0, CyberCanvas::TAU);
  canvas.strokeStyle = "#007891"; canvas.stroke();
  canvas.beginPath(); canvas.arc(cx, cy, r - 17, 0, CyberCanvas::TAU);
  canvas.strokeStyle = "#163846"; canvas.stroke();

  float yrad = (float)yaw_deg * PI / 180.0f;
  canvas.beginPath();
  canvas.moveTo(cx, cy);
  canvas.lineTo(cx + sinf(yrad) * (r - 5), cy - cosf(yrad) * (r - 5));
  canvas.strokeStyle = "#ffc33c"; canvas.lineWidth = 1.5f; canvas.stroke();

  float bx = cx + constrain((float)roll_deg * 0.7f, -38.0f, 38.0f);
  float by = cy + constrain((float)pitch_deg * 0.7f, -38.0f, 38.0f);
  Holo3D::disc(canvas, bx, by, 4.5f, "#00ebff", 0.9f);
  Holo3D::disc(canvas, bx, by, 2.0f, "#ffffff", 1.0f);

  canvas.setTextAlign("left");
  int rx = 148;
  char buf[64];
  snprintf(buf, sizeof(buf), "FLASH:%uMB  PSRAM:%uMB",
           (unsigned)(ESP.getFlashChipSize() / (1024 * 1024)),
           (unsigned)(ESP.getPsramSize() / (1024 * 1024)));
  canvas.fillStyle = "#e6f7ff"; canvas.fillText(buf, rx, 48);
  snprintf(buf, sizeof(buf), "PITCH : %+6.1f°", (float)pitch_deg);
  canvas.fillStyle = "#00ebff"; canvas.fillText(buf, rx, 70);
  snprintf(buf, sizeof(buf), "ROLL  : %+6.1f°", (float)roll_deg);
  canvas.fillText(buf, rx, 90);
  snprintf(buf, sizeof(buf), "YAW   : %+6.1f°", (float)yaw_deg);
  canvas.fillStyle = "#ffc33c"; canvas.fillText(buf, rx, 110);
  snprintf(buf, sizeof(buf), "BRI:%u%%  %s%s", (unsigned)lcd_brightness,
           POWER_MODE_NAMES[power_save_mode % 3], usb_host_connected ? " [USB]" : "");
  canvas.setFont("10px sans-serif");
  canvas.fillStyle = "#8ef7c2"; canvas.fillText(buf, rx, 132);
  snprintf(buf, sizeof(buf), "R:%.1fms  SPI:%.1fms (%dM)", stat_render_ms, (float)stat_spi_ms, (int)(CYBER_LCD_SPI_HZ / 1000000));
  canvas.fillStyle = "#00ebff"; canvas.fillText(buf, rx, 150);
  snprintf(buf, sizeof(buf), "TEMP  : %5.1f°C", (float)imu_temp);
  canvas.setFont("10px sans-serif");
  canvas.fillStyle = "#e6f7ff"; canvas.fillText(buf, rx, 166);

  canvas.fillStyle = "#3cff96";
  canvas.fillText(("WIFI: " + wifi_status_str).c_str(), 14, 182);
  canvas.fillStyle = "#00ebff";
  canvas.fillText(("WEB : http://" + ip_str + "/").c_str(), 14, 200);
  canvas.fillStyle = "#ff6ca8";
  canvas.fillText("按键: 单击归零Yaw · 双击或长按返回全息场景", 14, 219);
}

void drawImuTestScreen(float fps) {
  canvas.resetState();
  canvas.fillStyle = "#000000";
  canvas.fillRect(0, 0, LCD_W, LCD_H);

  const char* accent = imu_test_recording ? "#ff5c9c" : "#00ebff";
  canvas.strokeStyle = imu_test_recording ? "#7a1d44" : "#153a4d";
  canvas.lineWidth = 1.5f;
  canvas.strokeRect(4, 4, LCD_W - 8, LCD_H - 8);

  // Header
  canvas.beginPath();
  canvas.moveTo(4, 28); canvas.lineTo(LCD_W - 4, 28);
  canvas.strokeStyle = accent;
  canvas.lineWidth = 1.0f;
  canvas.stroke();

  canvas.setFont("11px sans-serif");
  canvas.setTextAlign("left");
  canvas.setTextBaseline("middle");
  canvas.fillStyle = "#00ebff";
  canvas.fillText("体感测试 · MPU6050", 12, 16);

  char badge[40];
  snprintf(badge, sizeof(badge), "%s %.0fFPS", imu_test_recording ? "● 采集中" : "● 已联机", fps);
  canvas.setTextAlign("right");
  canvas.fillStyle = imu_test_recording ? "#ff5c9c" : "#3cff96";
  canvas.fillText(badge, LCD_W - 12, 16);

  // Center Prompt Box
  canvas.fillStyle = imu_test_recording ? "#180812" : "#06131c";
  canvas.fillRect(10, 34, LCD_W - 20, 108);
  canvas.strokeStyle = accent;
  canvas.lineWidth = 1.5f;
  canvas.strokeRect(10, 34, LCD_W - 20, 108);

  // Draw directional/action icon at top-center of prompt box (cx=160, cy=66)
  float icx = 160.0f, icy = 66.0f;
  float pulse = 0.5f + 0.5f * sinf(millis() * 0.008f);
  canvas.strokeStyle = accent;
  canvas.fillStyle = accent;
  canvas.lineWidth = 2.5f;
  if (strcmp(imu_test_step, "tilt_left") == 0) {
    float ox = -6.0f * pulse;
    canvas.beginPath();
    canvas.moveTo(icx + 22 + ox, icy); canvas.lineTo(icx - 18 + ox, icy);
    canvas.moveTo(icx - 8 + ox, icy - 12); canvas.lineTo(icx - 20 + ox, icy); canvas.lineTo(icx - 8 + ox, icy + 12);
    canvas.stroke();
  } else if (strcmp(imu_test_step, "tilt_right") == 0) {
    float ox = 6.0f * pulse;
    canvas.beginPath();
    canvas.moveTo(icx - 22 + ox, icy); canvas.lineTo(icx + 18 + ox, icy);
    canvas.moveTo(icx + 8 + ox, icy - 12); canvas.lineTo(icx + 20 + ox, icy); canvas.lineTo(icx + 8 + ox, icy + 12);
    canvas.stroke();
  } else if (strcmp(imu_test_step, "tilt_fwd") == 0) {
    float oy = -5.0f * pulse;
    canvas.beginPath();
    canvas.moveTo(icx, icy + 18 + oy); canvas.lineTo(icx, icy - 16 + oy);
    canvas.moveTo(icx - 12, icy - 6 + oy); canvas.lineTo(icx, icy - 18 + oy); canvas.lineTo(icx + 12, icy - 6 + oy);
    canvas.stroke();
  } else if (strcmp(imu_test_step, "tilt_back") == 0) {
    float oy = 5.0f * pulse;
    canvas.beginPath();
    canvas.moveTo(icx, icy - 18 + oy); canvas.lineTo(icx, icy + 16 + oy);
    canvas.moveTo(icx - 12, icy + 6 + oy); canvas.lineTo(icx, icy + 18 + oy); canvas.lineTo(icx + 12, icy + 6 + oy);
    canvas.stroke();
  } else if (strncmp(imu_test_step, "tap_", 4) == 0) {
    canvas.beginPath(); canvas.arc(icx, icy, 8.0f + pulse * 10.0f, 0, CyberCanvas::TAU); canvas.stroke();
    canvas.beginPath(); canvas.arc(icx, icy, 4.0f, 0, CyberCanvas::TAU); canvas.fill();
  } else if (strcmp(imu_test_step, "shake_false") == 0) {
    canvas.beginPath();
    for (int i = -24; i <= 24; i += 6) {
      float wx = icx + i;
      float wy = icy + sinf(i * 0.35f + millis() * 0.015f) * 9.0f;
      if (i == -24) canvas.moveTo(wx, wy); else canvas.lineTo(wx, wy);
    }
    canvas.stroke();
  } else {
    // neutral / free: level crosshair
    canvas.beginPath(); canvas.arc(icx, icy, 14.0f, 0, CyberCanvas::TAU); canvas.stroke();
    canvas.beginPath();
    canvas.moveTo(icx - 20, icy); canvas.lineTo(icx + 20, icy);
    canvas.moveTo(icx, icy - 20); canvas.lineTo(icx, icy + 20);
    canvas.stroke();
  }

  canvas.setTextAlign("center");
  canvas.setTextBaseline("middle");
  canvas.setFont("bold 16px sans-serif");
  canvas.fillStyle = "#ffffff";
  canvas.fillText(imu_test_title[0] ? imu_test_title : "体感测试准备就绪", LCD_W / 2, 102);

  canvas.setFont("11px sans-serif");
  canvas.fillStyle = "#9be8ff";
  canvas.fillText(imu_test_sub[0] ? imu_test_sub : "请按网页提示操作机身", LCD_W / 2, 126);

  // Bottom Left: live tilt radar (cx=56, cy=188, r=32)
  float rcx = 56.0f, rcy = 188.0f, rr = 30.0f;
  canvas.beginPath(); canvas.arc(rcx, rcy, rr, 0, CyberCanvas::TAU);
  canvas.strokeStyle = "#19485e"; canvas.lineWidth = 1.0f; canvas.stroke();
  canvas.beginPath(); canvas.arc(rcx, rcy, 12.0f, 0, CyberCanvas::TAU);
  canvas.strokeStyle = "#123242"; canvas.stroke();
  canvas.beginPath();
  canvas.moveTo(rcx - rr, rcy); canvas.lineTo(rcx + rr, rcy);
  canvas.moveTo(rcx, rcy - rr); canvas.lineTo(rcx, rcy + rr);
  canvas.stroke();
  float bx = rcx + constrain((float)imu_cur_dr * 0.9f, -26.0f, 26.0f);
  float by = rcy - constrain((float)imu_cur_dp * 0.9f, -26.0f, 26.0f);
  Holo3D::disc(canvas, bx, by, 4.5f, "#00ebff", 0.95f);
  Holo3D::disc(canvas, bx, by, 2.0f, "#ffffff", 1.0f);

  // Bottom Right: live MPU6050 numbers
  canvas.setTextAlign("left");
  canvas.setFont("10px monospace");
  char line[64];
  snprintf(line, sizeof(line), "P:%+5.1f R:%+5.1f Y:%+5.1f", (float)pitch_deg, (float)roll_deg, (float)yaw_deg);
  canvas.fillStyle = "#00ebff";
  canvas.fillText(line, 102, 160);

  snprintf(line, sizeof(line), "dP:%+5.1f dR:%+5.1f G:%.2f", (float)imu_cur_dp, (float)imu_cur_dr, (float)imu_g_norm);
  canvas.fillStyle = "#3cff96";
  canvas.fillText(line, 102, 178);

  snprintf(line, sizeof(line), "SHK:%.2f JRK:%.2f GY:%.0f", (float)imu_shock_inst, (float)imu_jerk_inst, (float)imu_gsum_inst);
  canvas.fillStyle = "#ffc33c";
  canvas.fillText(line, 102, 196);

  snprintf(line, sizeof(line), "RAW A:%+.2f %+.2f %+.2f", (float)imu_raw_ax, (float)imu_raw_ay, (float)imu_raw_az);
  canvas.fillStyle = "#94b8c9";
  canvas.fillText(line, 102, 214);

  canvas.setTextAlign("right");
  canvas.setFont("9px sans-serif");
  canvas.fillStyle = "#5c7d8f";
  canvas.fillText("长按按键退出", LCD_W - 10, 228);
}

#include "web_index_gz.h"


#ifdef CYBER_BATTERY_ECO
// ===== 零显示改动 · 电池续航优化引擎 (CYBER_BATTERY_ECO，默认全系开启) =====
static constexpr uint32_t ECO_FRAME_INTERVAL_MS  = 33u;    // 30FPS 平滑封顶（不降低画面表现）

inline uint32_t ecoWifiIdleTimeoutMs() {
  if (power_save_mode == 2) return 30000u; // 超长续航：30s 无网络请求关闭 Wi-Fi 射频
  if (power_save_mode == 1) return 45000u; // 均衡省电：45s 无网络请求关闭 Wi-Fi 射频
  return 90000u;                           // 标准智能：90s 无网络请求关闭 Wi-Fi 射频 (立省 ~85-110mA)
}

bool eco_wifi_sleeping = false;
bool eco_wifi_waking = false;
uint32_t eco_wifi_last_act_ms = 0;
uint32_t eco_wifi_wake_ms = 0;
String eco_saved_ssid = "";
String eco_saved_pass = "";

inline void ecoTouchWiFi() {
  eco_wifi_last_act_ms = millis();
}

inline void ecoBoostForOTA() {
  setCpuFrequencyMhz(240);
  WiFi.setSleep(false);
  eco_wifi_last_act_ms = millis();
}

void ecoSleepWiFi() {
  if (eco_wifi_sleeping || !wifi_stack_running) return;
  MDNS.end();
  WiFi.disconnect(false, false);
  WiFi.mode(WIFI_OFF);
  eco_wifi_sleeping = true;
  eco_wifi_waking = false;
  Serial.println("[ECO] Wi-Fi 闲置 90s 自动休眠 (进系统设置/HUD/歌词页/串口指令即非阻塞唤醒)");
}

void ecoWakeWiFi() {
  eco_wifi_last_act_ms = millis();
  if (!eco_wifi_sleeping || !wifi_enabled) return;
  eco_wifi_sleeping = false;
  if (eco_saved_ssid.length() > 0) {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(true);
    WiFi.setTxPower(WIFI_POWER_11dBm);
    applyStaticIpConfigIfEnabled();
    WiFi.begin(eco_saved_ssid.c_str(), eco_saved_pass.c_str());
    eco_wifi_waking = true;
    eco_wifi_wake_ms = millis();
    Serial.printf("[ECO] 非阻塞唤醒 Wi-Fi STA -> %s\n", eco_saved_ssid.c_str());
  } else {
    WiFi.mode(WIFI_AP_STA);
    WiFi.setSleep(true);
    WiFi.setTxPower(WIFI_POWER_11dBm);
    WiFi.softAP(AP_SSID, AP_PASS);
    startMdnsService();
    wifi_status_str = "AP:" + String(AP_SSID);
    ip_str = WiFi.softAPIP().toString();
    eco_wifi_waking = false;
    Serial.printf("[ECO] 唤醒热点 %s IP=%s\n", AP_SSID, ip_str.c_str());
  }
}

void ecoUpdateWiFi(uint32_t now, HostAppDesc* cur) {
  if (!wifi_enabled) return;
  // 标准满血档 (power_save_mode == 0) 始终保持 Wi-Fi 局域网常在线，避免手机网页端 90 秒闲置断联！
  bool stayOnline = (power_save_mode == 0);
  bool luaNetBusy = false;
#ifdef CYBER_ENABLE_LUA_STORE
  luaNetBusy = g_luaHttpWorkerBusy;
#endif
  bool needWifi = stayOnline || luaNetBusy || ota_in_progress || imu_test_mode || (app_mode == 1) ||
                  (nav_state == NAV_SETTINGS_CAROUSEL) || (nav_state == NAV_SETTINGS_EDIT) ||
                  (cur && cur->id && strcmp(cur->id, "lyric") == 0);
  if (needWifi) {
    eco_wifi_last_act_ms = now;
    if (eco_wifi_sleeping) {
      ecoWakeWiFi();
    }
  }

  if (eco_wifi_waking) {
    if (WiFi.status() == WL_CONNECTED) {
      eco_wifi_waking = false;
      wifi_status_str = "STA:" + eco_saved_ssid;
      ip_str = WiFi.localIP().toString();
      startMdnsService();
      Serial.printf("[ECO] Wi-Fi 唤醒重连成功 IP=%s\n", ip_str.c_str());
    } else if (now - eco_wifi_wake_ms > 10000u) {
      eco_wifi_waking = false;
      WiFi.mode(WIFI_AP_STA);
      WiFi.setSleep(true);
      WiFi.setTxPower(WIFI_POWER_11dBm);
      WiFi.softAP(AP_SSID, AP_PASS);
      startMdnsService();
      wifi_status_str = "AP:" + String(AP_SSID);
      ip_str = WiFi.softAPIP().toString();
      Serial.printf("[ECO] STA 超时，回退热点 %s IP=%s\n", AP_SSID, ip_str.c_str());
    }
    return;
  }

  if (!eco_wifi_sleeping && wifi_stack_running && !needWifi && (now - eco_wifi_last_act_ms >= ecoWifiIdleTimeoutMs())) {
    ecoSleepWiFi();
  }
}
#endif

// ===== 多 Wi-Fi 记忆与优先级自动连接引擎 (最多 6 个，索引 0 优先级最高) =====
static constexpr int MAX_WIFI_PROFILES = 6;
struct WifiProfile {
  String ssid;
  String pass;
};
WifiProfile g_wifi_list[MAX_WIFI_PROFILES];
int g_wifi_count = 0;
int g_wifi_try_queue[MAX_WIFI_PROFILES];
int g_wifi_try_len = 0;
int g_wifi_try_pos = 0;
String wifi_static_ssid = "";

static String jsonEscWifi(const String& in) {
  String out;
  out.reserve(in.length() + 16);
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '\"' || c == '\\') { out += '\\'; out += c; }
    else if (c == '\n') { out += "\\n"; }
    else if (c == '\r') { out += "\\r"; }
    else if (c == '\t') { out += "\\t"; }
    else if ((uint8_t)c >= 0x20) out += c;
  }
  return out;
}

void saveWifiProfiles() {
  prefs.begin("wifilist", false);
  prefs.putInt("cnt", g_wifi_count);
  for (int i = 0; i < MAX_WIFI_PROFILES; i++) {
    char ks[6], kp[6];
    snprintf(ks, sizeof(ks), "s%d", i);
    snprintf(kp, sizeof(kp), "p%d", i);
    if (i < g_wifi_count) {
      prefs.putString(ks, g_wifi_list[i].ssid);
      prefs.putString(kp, g_wifi_list[i].pass);
    } else {
      prefs.remove(ks);
      prefs.remove(kp);
    }
  }
  prefs.end();
  // 同步最高优先级到旧版单 Wi-Fi 键，保持完全向后兼容
  prefs.begin("wifi", false);
  if (g_wifi_count > 0) {
    prefs.putString("ssid", g_wifi_list[0].ssid);
    prefs.putString("pass", g_wifi_list[0].pass);
  } else {
    prefs.putString("ssid", "");
    prefs.putString("pass", "");
  }
  prefs.end();
}

void loadWifiProfiles() {
  g_wifi_count = 0;
  prefs.begin("wifilist", true);
  int cnt = prefs.getInt("cnt", 0);
  if (cnt > MAX_WIFI_PROFILES) cnt = MAX_WIFI_PROFILES;
  for (int i = 0; i < cnt; i++) {
    char ks[6], kp[6];
    snprintf(ks, sizeof(ks), "s%d", i);
    snprintf(kp, sizeof(kp), "p%d", i);
    String s = prefs.getString(ks, "");
    String p = prefs.getString(kp, "");
    s.trim();
    if (s.length() > 0 && g_wifi_count < MAX_WIFI_PROFILES) {
      g_wifi_list[g_wifi_count++] = { s, p };
    }
  }
  prefs.end();

  // 无缝迁移旧版单 Wi-Fi 记忆，升级后不会丢失当前已连路由器
  prefs.begin("wifi", true);
  String legacySsid = prefs.getString("ssid", "");
  String legacyPass = prefs.getString("pass", "");
  wifi_static_ssid = prefs.getString("sssid", "");
  prefs.end();
  legacySsid.trim();
  wifi_static_ssid.trim();
  if (g_wifi_count == 0 && legacySsid.length() > 0) {
    g_wifi_list[g_wifi_count++] = { legacySsid, legacyPass };
    saveWifiProfiles();
  }
  if (wifi_static_ssid.length() == 0 && g_wifi_count > 0) {
    wifi_static_ssid = g_wifi_list[0].ssid;
  }
}

int findWifiProfile(const String& ssid) {
  for (int i = 0; i < g_wifi_count; i++) {
    if (g_wifi_list[i].ssid == ssid) return i;
  }
  return -1;
}

bool upsertWifiProfile(String ssid, const String& pass, bool moveToTop) {
  ssid.trim();
  if (ssid.length() == 0) return false;
  int idx = findWifiProfile(ssid);
  if (idx >= 0) {
    if (pass.length() > 0 || g_wifi_list[idx].pass.length() == 0) {
      g_wifi_list[idx].pass = pass;
    }
    if (moveToTop && idx > 0) {
      WifiProfile tmp = g_wifi_list[idx];
      for (int i = idx; i > 0; i--) g_wifi_list[i] = g_wifi_list[i - 1];
      g_wifi_list[0] = tmp;
    }
  } else {
    if (moveToTop) {
      int end = (g_wifi_count < MAX_WIFI_PROFILES) ? g_wifi_count : (MAX_WIFI_PROFILES - 1);
      for (int i = end; i > 0; i--) g_wifi_list[i] = g_wifi_list[i - 1];
      g_wifi_list[0] = { ssid, pass };
      if (g_wifi_count < MAX_WIFI_PROFILES) g_wifi_count++;
    } else {
      if (g_wifi_count >= MAX_WIFI_PROFILES) g_wifi_count = MAX_WIFI_PROFILES - 1;
      g_wifi_list[g_wifi_count++] = { ssid, pass };
    }
  }
  saveWifiProfiles();
  return true;
}

bool moveWifiProfile(int idx, int delta) {
  int dst = idx + delta;
  if (idx < 0 || idx >= g_wifi_count || dst < 0 || dst >= g_wifi_count || idx == dst) return false;
  WifiProfile tmp = g_wifi_list[idx];
  g_wifi_list[idx] = g_wifi_list[dst];
  g_wifi_list[dst] = tmp;
  saveWifiProfiles();
  return true;
}

bool deleteWifiProfile(int idx) {
  if (idx < 0 || idx >= g_wifi_count) return false;
  for (int i = idx; i + 1 < g_wifi_count; i++) g_wifi_list[i] = g_wifi_list[i + 1];
  g_wifi_count--;
  saveWifiProfiles();
  return true;
}

String buildWifiListJson() {
  String curSsid = (WiFi.status() == WL_CONNECTED) ? WiFi.SSID() : "";
  String out = "{\"ok\":true,\"max\":" + String(MAX_WIFI_PROFILES) +
               ",\"current\":\"" + jsonEscWifi(curSsid) + "\",\"list\":[";
  for (int i = 0; i < g_wifi_count; i++) {
    if (i > 0) out += ",";
    bool conn = (curSsid.length() > 0 && curSsid == g_wifi_list[i].ssid);
    out += "{\"idx\":" + String(i) + ",\"ssid\":\"" + jsonEscWifi(g_wifi_list[i].ssid) +
           "\",\"connected\":" + String(conn ? "true" : "false") + "}";
  }
  out += "]}";
  return out;
}

void startWiFiAPFallback() {
  // 切入热点配网前必须彻底停止后台 STA 自动重连，否则 ESP32-S3 在 AP+STA 模式下扫描附近 Wi-Fi 会直接失败 (-1)
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false, false);
  delay(40);
  WiFi.mode(WIFI_AP_STA);
#ifdef CYBER_BATTERY_ECO
  WiFi.setSleep(true);
  WiFi.setTxPower(WIFI_POWER_11dBm);
#endif
  WiFi.softAP(AP_SSID, AP_PASS);
  dnsServer.stop();
  dnsServer.start(53, "*", WiFi.softAPIP());
  captive_portal_active = true;
  startMdnsService();
  wifi_status_str = "AP:" + String(AP_SSID);
  ip_str = WiFi.softAPIP().toString();
  ap_banner_timer = 6.0f;
  Serial.printf("[WIFI] 热点模式 %s IP=%s\n", AP_SSID, ip_str.c_str());
}

void beginWiFiSTANonBlocking(const String& ssid, const String& pass, uint32_t timeoutMs, bool serialAck) {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
#ifdef CYBER_BATTERY_ECO
  WiFi.setSleep(true);
  WiFi.setTxPower(WIFI_POWER_11dBm);
#endif
  WiFi.disconnect(false, false);
  wifi_static_fallback_tried = false;
  // 静态 IP 仅应用于其绑定的路由器，带去其他局域网或手机热点时自动走 DHCP 避免连不上
  if (wifi_static_ip.length() > 0 && (wifi_static_ssid.length() == 0 || wifi_static_ssid == ssid)) {
    applyStaticIpConfigIfEnabled();
  } else {
    WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE, INADDR_NONE);
    wifi_using_static_ip = false;
  }
  WiFi.begin(ssid.c_str(), pass.c_str());
  wifi_sta_connecting = true;
  wifi_sta_connect_start_ms = millis();
  wifi_sta_timeout_ms = timeoutMs;
  wifi_sta_serial_ack = serialAck;
  wifi_connecting_ssid = ssid;
  wifi_connecting_pass = pass;
  wifi_status_str = "CONNECTING:" + ssid;
  ip_str = "0.0.0.0";
  Serial.printf("[WIFI] 非阻塞连接 %s ...\n", ssid.c_str());
}

void updateWiFiConnection(uint32_t now) {
  if (!wifi_sta_connecting || !wifi_enabled) return;
#ifdef CYBER_BATTERY_ECO
  eco_wifi_last_act_ms = now;
#endif
  if (WiFi.status() == WL_CONNECTED) {
    wifi_sta_connecting = false;
    g_wifi_try_len = 0;
    if (captive_portal_active) { dnsServer.stop(); captive_portal_active = false; }
    wifi_status_str = "STA:" + wifi_connecting_ssid;
    ip_str = WiFi.localIP().toString();
#ifdef CYBER_BATTERY_ECO
    eco_saved_ssid = wifi_connecting_ssid;
    eco_saved_pass = wifi_connecting_pass;
#endif
    startMdnsService();
    configTime(8 * 3600, 0, "ntp.aliyun.com", "ntp.ntsc.ac.cn", "pool.ntp.org");
    if (!wifi_stack_running) {
      server.begin();
      ArduinoOTA.begin();
      wifi_stack_running = true;
    }
    Serial.printf("[WIFI] 已连接 %s IP=%s (%s)\n", wifi_connecting_ssid.c_str(), ip_str.c_str(),
                  wifi_using_static_ip ? "STATIC" : "DHCP");
    if (wifi_sta_serial_ack) {
      wifi_sta_serial_ack = false;
      Serial.printf("@WIFI_OK:{\"ssid\":\"%s\",\"ip\":\"%s\"}\n", wifi_connecting_ssid.c_str(), ip_str.c_str());
      playCue("mode");
    }
    return;
  }
  if (now - wifi_sta_connect_start_ms >= wifi_sta_timeout_ms) {
    if (wifi_using_static_ip && !wifi_static_fallback_tried) {
      wifi_static_fallback_tried = true;
      wifi_using_static_ip = false;
      Serial.println("[WIFI] 静态 IP 连接超时，自动回退 DHCP 重试...");
      WiFi.disconnect(false, false);
      WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE, INADDR_NONE);
      WiFi.begin(wifi_connecting_ssid.c_str(), wifi_connecting_pass.c_str());
      wifi_sta_connect_start_ms = now;
      return;
    }
    wifi_sta_connecting = false;
    // 若还有下一个候选优先级 Wi-Fi，自动顺延尝试
    if (g_wifi_try_pos + 1 < g_wifi_try_len) {
      g_wifi_try_pos++;
      int nextIdx = g_wifi_try_queue[g_wifi_try_pos];
      if (nextIdx >= 0 && nextIdx < g_wifi_count) {
        Serial.printf("[WIFI] 连接超时，按优先级顺延尝试 #%d %s ...\n", nextIdx + 1, g_wifi_list[nextIdx].ssid.c_str());
        beginWiFiSTANonBlocking(g_wifi_list[nextIdx].ssid, g_wifi_list[nextIdx].pass, 6500u, false);
        return;
      }
    }
    g_wifi_try_len = 0;
    if (wifi_sta_serial_ack) {
      wifi_sta_serial_ack = false;
      Serial.println("@WIFI_ERR:连接超时，请检查 2.4G 网络及密码");
    }
    startWiFiAPFallback();
    if (!wifi_stack_running) {
      server.begin();
      ArduinoOTA.begin();
      wifi_stack_running = true;
    }
  }
}

void setupWiFi() {
  loadWifiProfiles();
  loadStaticIpPrefs();
  g_wifi_try_len = 0;
  g_wifi_try_pos = 0;

#ifdef CYBER_BATTERY_ECO
  eco_saved_ssid = (g_wifi_count > 0) ? g_wifi_list[0].ssid : "";
  eco_saved_pass = (g_wifi_count > 0) ? g_wifi_list[0].pass : "";
  eco_wifi_sleeping = false;
  eco_wifi_waking = false;
  eco_wifi_last_act_ms = millis();
  WiFi.setSleep(true);
#else
  WiFi.setSleep(false);
#endif
  setenv("TZ", "CST-8", 1);
  tzset();

  if (g_wifi_count == 0) {
    startWiFiAPFallback();
    return;
  }

  if (g_wifi_count == 1) {
    g_wifi_try_queue[g_wifi_try_len++] = 0;
  } else {
    // 快速扫描附近 2.4G 热点，优先按记忆顺序连接当前在身边的网络（避免外出时傻等家里路由器超时）
    WiFi.mode(WIFI_STA);
    WiFi.disconnect(false, false);
    int n = WiFi.scanNetworks(false, true, false, 160);
    bool seen[MAX_WIFI_PROFILES] = { false };
    for (int s = 0; s < n; s++) {
      String found = WiFi.SSID(s);
      for (int i = 0; i < g_wifi_count; i++) {
        if (!seen[i] && g_wifi_list[i].ssid == found) seen[i] = true;
      }
    }
    WiFi.scanDelete();
    for (int i = 0; i < g_wifi_count; i++) {
      if (seen[i]) g_wifi_try_queue[g_wifi_try_len++] = i;
    }
    // 若附近全未扫到，再兜底尝试前 2 个最高优先级（兼容隐藏 SSID）
    if (g_wifi_try_len == 0) {
      int fallbackN = min(g_wifi_count, 2);
      for (int i = 0; i < fallbackN; i++) g_wifi_try_queue[g_wifi_try_len++] = i;
    }
  }

  int first = g_wifi_try_queue[0];
  Serial.printf("[WIFI] 记忆 %d 个网络，本次候选 %d 个，优先连接 #%d %s\n",
                g_wifi_count, g_wifi_try_len, first + 1, g_wifi_list[first].ssid.c_str());
  beginWiFiSTANonBlocking(g_wifi_list[first].ssid, g_wifi_list[first].pass, 7000u, false);
}

void setWiFiEnabled(bool en) {
  wifi_enabled = en;
  if (!en) {
    wifi_sta_connecting = false;
    wifi_sta_serial_ack = false;
#ifdef CYBER_BATTERY_ECO
    eco_wifi_sleeping = false;
    eco_wifi_waking = false;
#endif
    if (wifi_stack_running) {
      if (captive_portal_active) { dnsServer.stop(); captive_portal_active = false; }
      ArduinoOTA.end();
      server.stop();
      MDNS.end();
      WiFi.disconnect(true, false);
      wifi_stack_running = false;
    }
    WiFi.mode(WIFI_OFF);
    wifi_status_str = "OFF (省电离线)";
    ip_str = "0.0.0.0";
    Serial.println("[WIFI] 已关闭无线模块 (省电离线模式)");
  } else {
    if (!wifi_stack_running) {
      setupWiFi();
      server.begin();
      ArduinoOTA.begin();
      wifi_stack_running = true;
    }
#ifdef CYBER_BATTERY_ECO
    else if (eco_wifi_sleeping) {
      ecoWakeWiFi();
    }
    ecoTouchWiFi();
#endif
  }
}

void setImuTestState(bool active, const char* step, bool rec, const char* title, const char* sub) {
  imu_test_mode = active;
  imu_test_recording = active && rec;
  if (step && *step) {
    strncpy(imu_test_step, step, sizeof(imu_test_step) - 1);
    imu_test_step[sizeof(imu_test_step) - 1] = '\0';
  }
  if (title && *title) {
    strncpy(imu_test_title, title, sizeof(imu_test_title) - 1);
    imu_test_title[sizeof(imu_test_title) - 1] = '\0';
  }
  if (sub) {
    strncpy(imu_test_sub, sub, sizeof(imu_test_sub) - 1);
    imu_test_sub[sizeof(imu_test_sub) - 1] = '\0';
  }
  last_user_activity_ms = millis();
  if (panel_sleeping) lcdSetPanelSleep(false);
  if (idle_dimmed) { idle_dimmed = false; applyEffectiveBacklight(); }
#ifdef CYBER_BATTERY_ECO
  ecoTouchWiFi();
#endif
}

inline String buildLuaListJson() {
  size_t freeKB = ffat_ready ? (FFat.freeBytes() / 1024u) : 0u;
  size_t freeDramKB = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024u;
  size_t freePsramKB = ESP.getFreePsram() / 1024u;
  String out = "{\"ok\":true,\"builtinCount\":" + String(g_builtin_app_count) +
               ",\"totalCount\":" + String(g_app_count) +
               ",\"maxTotal\":" + String(MAX_TOTAL_APPS) +
               ",\"freeKB\":" + String((unsigned long)freeKB) +
               ",\"freeDRAM\":" + String((unsigned long)freeDramKB) +
               ",\"freePSRAM\":" + String((unsigned long)freePsramKB) + ",\"items\":[";
  bool first = true;
  for (int i = 0; i < g_app_count; i++) {
    bool isOv = (i < g_builtin_app_count) ? isBuiltinOverridden(i) : false;
    if (i < g_builtin_app_count && !isOv) continue;
    const char* aid = g_apps[i].id ? g_apps[i].id : "";
    if (!isOv && strncmp(aid, "lua_", 4) != 0) continue;
    if (!first) out += ",";
    first = false;
    size_t sz = 0;
    if (ffat_ready) {
      String p = String("/apps/") + aid + ".lua";
      if (FFat.exists(p)) {
        File f = FFat.open(p, "r");
        if (f) { sz = f.size(); f.close(); }
      }
    }
    bool diagOk = true;
    char diagErr[192] = {0};
    getLuaSlotDiag(i, diagOk, diagErr, sizeof(diagErr));
    out += "{\"idx\":" + String(i) +
           ",\"id\":\"" + jsonEscWifi(String(aid)) + "\"" +
           ",\"ver\":\"" + jsonEscWifi(String(getLuaAppVersion(aid))) + "\"" +
           ",\"override\":" + String(isOv ? "true" : "false") +
           ",\"loadedOk\":" + String(diagOk ? "true" : "false") +
           ",\"lastErr\":\"" + jsonEscWifi(String(diagErr)) + "\"" +
           ",\"name\":\"" + jsonEscWifi(String(g_apps[i].name ? g_apps[i].name : aid)) + "\"" +
           ",\"shortName\":\"" + jsonEscWifi(String(g_apps[i].shortName ? g_apps[i].shortName : aid)) + "\"" +
           ",\"pTip\":\"" + jsonEscWifi(String(g_apps[i].primaryTip ? g_apps[i].primaryTip : "")) + "\"" +
           ",\"sTip\":\"" + jsonEscWifi(String(g_apps[i].secondTip ? g_apps[i].secondTip : "")) + "\"" +
           ",\"kTip\":\"" + jsonEscWifi(String(g_apps[i].knockTip ? g_apps[i].knockTip : "")) + "\"" +
           ",\"enabled\":" + String(isAppEnabled(i) ? "true" : "false") +
           ",\"active\":" + String(i == active_app_idx ? "true" : "false") +
           ",\"bytes\":" + String((unsigned long)sz) + "}";
  }
  out += "],\"builtins\":[";
  bool bFirst = true;
  for (int i = 0; i < g_builtin_app_count; i++) {
    const HostAppDesc& b = g_builtin_backup ? g_builtin_backup[i] : g_apps[i];
    if (!b.id) continue;
    if (!bFirst) out += ",";
    bFirst = false;
    out += "{\"idx\":" + String(i) +
           ",\"id\":\"" + jsonEscWifi(String(b.id)) + "\"" +
           ",\"shortName\":\"" + jsonEscWifi(String(b.shortName ? b.shortName : b.id)) + "\"" +
           ",\"name\":\"" + jsonEscWifi(String(b.name ? b.name : b.id)) + "\"" +
           ",\"pTip\":\"" + jsonEscWifi(String(b.primaryTip ? b.primaryTip : "")) + "\"" +
           ",\"sTip\":\"" + jsonEscWifi(String(b.secondTip ? b.secondTip : "")) + "\"" +
           ",\"kTip\":\"" + jsonEscWifi(String(b.knockTip ? b.knockTip : "")) + "\"" +
           ",\"overridden\":" + String(isBuiltinOverridden(i) ? "true" : "false") + "}";
  }
  out += "]}";
  return out;
}

inline String buildLuaGetJson(const String& rawId, bool* okOut = nullptr) {
  String id = rawId;
  id.trim();
  int appIdx = findAppIdxByIdOrNum(id);
  if (!ffat_ready || appIdx < 0 || (appIdx < g_builtin_app_count && !isBuiltinOverridden(appIdx))) {
    if (okOut) *okOut = false;
    return "{\"ok\":false,\"msg\":\"未找到该 Lua 应用\"}";
  }
  String aid = g_apps[appIdx].id ? String(g_apps[appIdx].id) : id;
  String p = "/apps/" + aid + ".lua";
  File f = FFat.open(p, "r");
  if (!f) {
    if (okOut) *okOut = false;
    return "{\"ok\":false,\"msg\":\"源码文件不存在\"}";
  }
  String code = f.readString();
  f.close();
  const HostAppDesc& d = g_apps[appIdx];
  String out;
  out.reserve(code.length() + 320);
  out += "{\"ok\":true,\"id\":\"" + jsonEscWifi(aid) + "\"";
  out += ",\"ver\":\"" + jsonEscWifi(String(getLuaAppVersion(aid.c_str()))) + "\"";
  out += ",\"name\":\"" + jsonEscWifi(String(d.name ? d.name : "")) + "\"";
  out += ",\"shortName\":\"" + jsonEscWifi(String(d.shortName ? d.shortName : "")) + "\"";
  out += ",\"pTip\":\"" + jsonEscWifi(String(d.primaryTip ? d.primaryTip : "")) + "\"";
  out += ",\"sTip\":\"" + jsonEscWifi(String(d.secondTip ? d.secondTip : "")) + "\"";
  out += ",\"kTip\":\"" + jsonEscWifi(String(d.knockTip ? d.knockTip : "")) + "\"";
  out += ",\"code\":\"" + jsonEscWifi(code) + "\"}";
  if (okOut) *okOut = true;
  return out;
}

inline int openAppByIdCommon(const String& rawId) {
  String id = rawId;
  id.trim();
  int idx = findAppIdxByIdOrNum(id);
  if (idx < 0) return -1;
  last_user_activity_ms = millis();
  if (panel_sleeping) lcdSetPanelSleep(false);
  if (idle_dimmed) { idle_dimmed = false; applyEffectiveBacklight(); }
  app_mode = 0;
  if (!isAppEnabled(idx)) addEnabledApp(idx);
  switchToApp(idx, true, false);
  int ep = findEnabledPos(idx);
  home_sel_idx = (ep >= 0) ? ep : 0;
  zoom_t = 1.0f;
  nav_state = NAV_IN_SCENE;
  playCue("enter");
  return idx;
}

static constexpr size_t SER_LUA_MAX_CODE = 160u * 1024u;
struct SerialLuaStage {
  char id[28];
  char shortName[32];
  char name[64];
  char kTip[48];
  char pTip[48];
  char sTip[48];
  char ver[16];
  bool openNow;
  size_t len;
  uint32_t lastMs;
  char code[SER_LUA_MAX_CODE + 1];
};
static SerialLuaStage* g_serLuaStage = nullptr;

inline void freeSerialLuaStage() {
  if (g_serLuaStage) {
    free(g_serLuaStage);
    g_serLuaStage = nullptr;
  }
}

inline int hexNibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}

inline void serialWriteLongLine(const char* prefix, const String& payload) {
  if (prefix && *prefix) Serial.print(prefix);
  const char* p = payload.c_str();
  size_t len = payload.length();
  for (size_t off = 0; off < len; off += 64) {
    size_t n = min((size_t)64, len - off);
    Serial.write((const uint8_t*)(p + off), n);
    if (off + 64 < len) delayMicroseconds(250);
  }
  Serial.println();
  Serial.flush();
}

inline void handleSerialCommandLine(const String& buf) {
  if (buf == "IMU_STREAM:1") {
    imu_stream_serial = true;
    imu_stream_last_ms = 0;
    Serial.println("@IMU_STREAM_OK:1");
  } else if (buf == "IMU_STREAM:0") {
    imu_stream_serial = false;
    Serial.println("@IMU_STREAM_OK:0");
  } else if (buf == "IMU_ZERO") {
    yaw_deg = 0.0f;
    imu_last_tap_ev = 0;
    imu_last_fired_dir = 0;
    Serial.println("@IMU_ZERO_OK");
  } else if (buf == "IMU_TEST:STOP") {
    imu_stream_serial = false;
    setImuTestState(false, "idle", false, "体感测试准备就绪", "");
    Serial.println("@IMU_TEST_OK:0");
  } else if (buf == "IMU_TEST:MONITOR") {
    setImuTestState(false, "monitor", false, "", "");
    imu_stream_serial = true;
    imu_stream_last_ms = 0;
    Serial.println("@IMU_TEST_OK:MONITOR");
  } else if (buf.startsWith("IMU_TEST:START\t")) {
    String p = buf.substring(15);
    int t1 = p.indexOf('\t');
    int t2 = (t1 >= 0) ? p.indexOf('\t', t1 + 1) : -1;
    int t3 = (t2 >= 0) ? p.indexOf('\t', t2 + 1) : -1;
    String step  = (t1 >= 0) ? p.substring(0, t1) : p;
    bool rec     = (t1 >= 0 && t2 >= 0) ? (p.substring(t1 + 1, t2).toInt() != 0) : false;
    String title = (t2 >= 0 && t3 >= 0) ? p.substring(t2 + 1, t3) : ((t2 >= 0) ? p.substring(t2 + 1) : "体感测试");
    String sub   = (t3 >= 0) ? p.substring(t3 + 1) : "";
    setImuTestState(true, step.c_str(), rec, title.c_str(), sub.c_str());
    Serial.printf("@IMU_TEST_OK:1:%s\n", imu_test_step);
  } else if (buf == "AUDIO_STAT") {
    uint8_t amask = 0;
    for (int vi = 0; vi < MAX_SFX_VOICES; vi++) if (g_sfxVoices[vi].active) amask |= (1u << vi);
    Serial.printf("@AUDIO:{\"started\":%d,\"err\":%d,\"muted\":%d,\"dnd\":%d,\"vol\":%u,\"sd\":%d,\"ampActive\":%d,\"frames\":%lu,\"cues\":%lu,\"last\":\"%s\",\"mask\":%u,\"hold\":%u}\n",
                  g_audioEngineStarted ? 1 : 0, (int)g_audioInitErr,
                  audio_muted ? 1 : 0, dnd_enabled ? 1 : 0, (unsigned)audio_volume,
                  (int)digitalRead(PIN_AMP_SD), ampActive ? 1 : 0, (unsigned long)g_audioFramesWritten,
                  (unsigned long)g_audioCueCount, g_audioLastCue, (unsigned)amask, (unsigned)g_audioHoldFrames);
  } else if (buf == "AUDIO_DIAG") {
    audio_muted = false;
    dnd_enabled = false;
    if (audio_volume == 0) audio_volume = 60;
    playCue("test");
    Serial.printf("@AUDIO:{\"started\":%d,\"err\":%d,\"muted\":%d,\"dnd\":%d,\"vol\":%u,\"sd\":%d,\"frames\":%lu}\n",
                  g_audioEngineStarted ? 1 : 0, (int)g_audioInitErr,
                  audio_muted ? 1 : 0, dnd_enabled ? 1 : 0, (unsigned)audio_volume,
                  (int)digitalRead(PIN_AMP_SD), (unsigned long)g_audioFramesWritten);
  } else if (buf == "GET_WIFI") {
#ifdef CYBER_BATTERY_ECO
    ecoWakeWiFi();
#endif
    HostAppDesc* cur = activeApp();
    Serial.printf("@WIFI_INFO:{\"status\":\"%s\",\"ip\":\"%s\",\"app\":\"%s\"}\n",
                  wifi_status_str.c_str(), ip_str.c_str(),
                  (cur && cur->id) ? cur->id : CYBER_APP_ID);
  } else if (buf == "SCAN_WIFI") {
#ifdef CYBER_BATTERY_ECO
    ecoWakeWiFi();
#endif
    int n = WiFi.scanNetworks();
    String out = "@WIFI_LIST:[";
    for (int i = 0; i < min(n, 15); i++) {
      String s = WiFi.SSID(i);
      s.replace("\\", "\\\\"); s.replace("\"", "\\\"");
      if (i > 0) out += ",";
      out += "{\"ssid\":\"" + s + "\",\"rssi\":" + String(WiFi.RSSI(i)) + "}";
    }
    out += "]";
    WiFi.scanDelete();
    Serial.println(out);
  } else if (buf == "LUA_LIST") {
    serialWriteLongLine("@LUA_LIST:", buildLuaListJson());
  } else if (buf.startsWith("LUA_GET:")) {
    serialWriteLongLine("@LUA_GET:", buildLuaGetJson(buf.substring(8)));
  } else if (buf.startsWith("LUA_BEGIN\t")) {
    freeSerialLuaStage();
    g_serLuaStage = (SerialLuaStage*)ps_malloc(sizeof(SerialLuaStage));
    if (!g_serLuaStage) {
      Serial.println("@LUA_RES:{\"ok\":false,\"msg\":\"PSRAM 暂存区分配失败\"}");
      Serial.flush();
      return;
    }
    memset(g_serLuaStage, 0, sizeof(SerialLuaStage) - sizeof(g_serLuaStage->code));
    g_serLuaStage->code[0] = '\0';
    g_serLuaStage->openNow = true;
    g_serLuaStage->lastMs = millis();

    String rest = buf.substring(10);
    String flds[8];
    int fi = 0, pos = 0;
    while (fi < 8) {
      int tab = rest.indexOf('\t', pos);
      if (tab < 0) { flds[fi++] = rest.substring(pos); break; }
      flds[fi++] = rest.substring(pos, tab);
      pos = tab + 1;
    }
    for (int k = 0; k < 6; k++) flds[k].trim();
    strncpy(g_serLuaStage->id,        flds[0].c_str(), sizeof(g_serLuaStage->id) - 1);
    strncpy(g_serLuaStage->shortName, flds[1].c_str(), sizeof(g_serLuaStage->shortName) - 1);
    strncpy(g_serLuaStage->name,      flds[2].c_str(), sizeof(g_serLuaStage->name) - 1);
    strncpy(g_serLuaStage->kTip,      flds[3].c_str(), sizeof(g_serLuaStage->kTip) - 1);
    strncpy(g_serLuaStage->pTip,      flds[4].c_str(), sizeof(g_serLuaStage->pTip) - 1);
    strncpy(g_serLuaStage->sTip,      flds[5].c_str(), sizeof(g_serLuaStage->sTip) - 1);
    if (fi >= 7) {
      flds[6].trim();
      g_serLuaStage->openNow = (flds[6] != "0" && flds[6] != "false");
    }
    if (fi >= 8) {
      flds[7].trim();
      strncpy(g_serLuaStage->ver, flds[7].c_str(), sizeof(g_serLuaStage->ver) - 1);
    }
    Serial.printf("@LUA_READY:{\"ok\":true,\"id\":\"%s\"}\n", g_serLuaStage->id);
    Serial.flush();
  } else if (buf.startsWith("LUA_HEX:")) {
    if (!g_serLuaStage) {
      Serial.println("@LUA_RES:{\"ok\":false,\"msg\":\"未收到 LUA_BEGIN\"}");
      Serial.flush();
      return;
    }
    const char* hex = buf.c_str() + 8;
    size_t hLen = strlen(hex);
    if ((hLen & 1u) != 0 || g_serLuaStage->len + (hLen >> 1) > SER_LUA_MAX_CODE) {
      freeSerialLuaStage();
      Serial.println("@LUA_RES:{\"ok\":false,\"msg\":\"HEX 数据超长或校验格式错误\"}");
      Serial.flush();
      return;
    }
    for (size_t i = 0; i < hLen; i += 2) {
      int hi = hexNibble(hex[i]), lo = hexNibble(hex[i + 1]);
      if (hi < 0 || lo < 0) {
        freeSerialLuaStage();
        Serial.println("@LUA_RES:{\"ok\":false,\"msg\":\"非法十六进制字符\"}");
        Serial.flush();
        return;
      }
      g_serLuaStage->code[g_serLuaStage->len++] = (char)((hi << 4) | lo);
    }
    g_serLuaStage->code[g_serLuaStage->len] = '\0';
    g_serLuaStage->lastMs = millis();
    Serial.printf("@LUA_ACK:%lu\n", (unsigned long)g_serLuaStage->len);
    Serial.flush();
  } else if (buf == "LUA_COMMIT") {
    if (!g_serLuaStage) {
      Serial.println("@LUA_RES:{\"ok\":false,\"msg\":\"无待提交的 Lua 代码\"}");
      Serial.flush();
      return;
    }
    String id = g_serLuaStage->id;
    String sn = g_serLuaStage->shortName;
    String nm = g_serLuaStage->name;
    String kt = g_serLuaStage->kTip;
    String pt = g_serLuaStage->pTip;
    String st = g_serLuaStage->sTip;
    String ver = g_serLuaStage->ver;
    bool openNow = g_serLuaStage->openNow;
    size_t totalBytes = g_serLuaStage->len;

    char errBuf[192] = {0};
    int appIdx = -1;
    // 直接从 PSRAM 暂存区零拷贝提交，彻底消除最多 96KB 的内部 DRAM String 二次分配
    bool ok = installOrUpdateLuaApp(id, nm, sn, pt, st, kt,
                                    g_serLuaStage->code, totalBytes,
                                    openNow, errBuf, sizeof(errBuf), &appIdx, ver);
    freeSerialLuaStage();
    if (ok) {
      playCue("save");
      Serial.printf("@LUA_RES:{\"ok\":true,\"id\":\"%s\",\"appIdx\":%d,\"bytes\":%lu}\n",
                    jsonEscWifi(id).c_str(), appIdx, (unsigned long)totalBytes);
    } else {
      playCue("back");
      Serial.printf("@LUA_RES:{\"ok\":false,\"msg\":\"%s\"}\n",
                    jsonEscWifi(String(errBuf[0] ? errBuf : "Lua 安装/编译失败")).c_str());
    }
    Serial.flush();
  } else if (buf.startsWith("LUA_UNINSTALL:")) {
    String id = buf.substring(14); id.trim();
    char errBuf[160] = {0};
    if (uninstallLuaApp(id, errBuf, sizeof(errBuf))) {
      playCue("back");
      Serial.printf("@LUA_RES:{\"ok\":true,\"id\":\"%s\"}\n", jsonEscWifi(id).c_str());
    } else {
      Serial.printf("@LUA_RES:{\"ok\":false,\"msg\":\"%s\"}\n", jsonEscWifi(String(errBuf)).c_str());
    }
    Serial.flush();
  } else if (buf.startsWith("LUA_OPEN:")) {
    String id = buf.substring(9); id.trim();
    int appIdx = openAppByIdCommon(id);
    if (appIdx >= 0) {
      Serial.printf("@LUA_RES:{\"ok\":true,\"id\":\"%s\",\"appIdx\":%d}\n", jsonEscWifi(id).c_str(), appIdx);
    } else {
      Serial.println("@LUA_RES:{\"ok\":false,\"msg\":\"应用未安装\"}");
    }
    Serial.flush();
  } else if (buf.startsWith("LUA_CMD:")) {
    String p = buf.substring(8);
    int tab = p.indexOf('\t');
    String cmd = (tab >= 0) ? p.substring(0, tab) : p;
    String val = (tab >= 0) ? p.substring(tab + 1) : "";
    cmd.trim();
    HostAppDesc* cur = activeApp();
    if (cur && cur->instance && cur->onCommandFn) {
      cur->onCommandFn(cur->instance, cmd.c_str(), val.c_str());
      Serial.printf("@LUA_RES:{\"ok\":true,\"cmd\":\"%s\"}\n", jsonEscWifi(cmd).c_str());
    } else {
      Serial.println("@LUA_RES:{\"ok\":false,\"msg\":\"active scene unavailable\"}");
    }
    Serial.flush();
  } else if (buf == "BOOT_SPLASH") {
    g_boot_splash.start();
    Serial.println("@BOOT_SPLASH:OK");
    Serial.flush();
  } else if (buf == "SYS_INFO") {
    HostAppDesc* cur = (g_apps && active_app_idx >= 0 && active_app_idx < g_app_count) ? &g_apps[active_app_idx] : nullptr;
    Serial.printf("@SYS_INFO:{\"ver\":\"%s\",\"appId\":\"%s\",\"appCount\":%d,\"fps\":%.1f,\"renderMs\":%.2f,\"freeDRAM\":%u,\"freePSRAM\":%u}\n",
                  CYBER_APP_VERSION,
                  (cur && cur->id) ? cur->id : CYBER_APP_ID,
                  g_app_count, current_fps, stat_render_ms,
                  (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024u),
                  (unsigned)(ESP.getFreePsram() / 1024u));
    Serial.flush();
  } else if (buf.startsWith("SET_TIME:")) {
    long long sec = atoll(buf.substring(9).c_str());
    if (sec > 1700000000LL) {
      struct timeval tv;
      tv.tv_sec = (time_t)sec;
      tv.tv_usec = 0;
      settimeofday(&tv, nullptr);
      time_synced = true;
      saveSyncedEpochToNvs(tv.tv_sec, true);
      refreshNixieThumbIfBackground();
      Serial.printf("@TIME_OK:{\"sec\":%lld}\n", sec);
    }
  } else if (buf.startsWith("SET_WEATHER:")) {
    String p = buf.substring(12);
    int c1 = p.indexOf(',');
    int c2 = (c1 > 0) ? p.indexOf(',', c1 + 1) : -1;
    int c3 = (c2 > 0) ? p.indexOf(',', c2 + 1) : -1;
    if (c1 > 0 && c2 > c1) {
      String cond = p.substring(0, c1);
      int temp = std::clamp((int)p.substring(c1 + 1, c2).toInt(), -50, 60);
      int hum  = std::clamp((int)(c3 > c2 ? p.substring(c2 + 1, c3) : p.substring(c2 + 1)).toInt(), 0, 100);
      String city = (c3 > c2) ? p.substring(c3 + 1) : "";
      city.trim();
      taskENTER_CRITICAL(&g_weatherMux);
      if (cond == "sunny" || cond == "cloudy" || cond == "rain" || cond == "snow") {
        strncpy(g_weather_cond, cond.c_str(), sizeof(g_weather_cond) - 1);
        g_weather_cond[sizeof(g_weather_cond) - 1] = '\0';
      }
      g_weather_temp = temp;
      g_weather_hum = hum;
      if (city.length() > 0) {
        strncpy(g_weather_city, city.c_str(), sizeof(g_weather_city) - 1);
        g_weather_city[sizeof(g_weather_city) - 1] = '\0';
      }
      g_weather_valid = true;
      g_weather_rev = g_weather_rev + 1;
      taskEXIT_CRITICAL(&g_weatherMux);
      saveWeatherPrefs();
      applyWeatherToNixie();
      Serial.printf("@WEATHER_OK:{\"cond\":\"%s\",\"tempC\":%d,\"hum\":%d}\n", cond.c_str(), temp, hum);
    }
  } else if (buf.startsWith("SET_ROT:")) {
    uint8_t nextRot = (uint8_t)(buf.substring(8).toInt() % 4);
    applyLcdRotation(nextRot);
    saveDisplayPrefs();
    showToast(MADCTL_LABELS[lcd_madctl_idx], 1.25f);
    playCue("click");
    Serial.printf("@ROT_OK:{\"rot\":%u,\"label\":\"%s\"}\n",
                  (unsigned)lcd_madctl_idx, MADCTL_LABELS[lcd_madctl_idx]);
  } else if (buf.startsWith("SET_WIFI:")) {
    String payload = buf.substring(9);
    int tab = payload.indexOf('\t');
    String ssid = (tab >= 0) ? payload.substring(0, tab) : payload;
    String pass = (tab >= 0) ? payload.substring(tab + 1) : "";
    ssid.trim();
    if (ssid.length() == 0) {
      Serial.println("@WIFI_ERR:SSID 不能为空");
    } else {
      upsertWifiProfile(ssid, pass, true);
#ifdef CYBER_BATTERY_ECO
      eco_saved_ssid = ssid;
      eco_saved_pass = pass;
      eco_wifi_sleeping = false;
      eco_wifi_waking = false;
      ecoTouchWiFi();
#endif
      wifi_enabled = true;
      saveDisplayPrefs();
      g_wifi_try_len = 0;
      beginWiFiSTANonBlocking(ssid, pass, 11000u, true);
    }
  }
}

void pollSerialCommands() {
  static String buf = "";
  if (g_serLuaStage && (millis() - g_serLuaStage->lastMs) > 4000u) {
    freeSerialLuaStage();
  }
  uint32_t burstStart = millis();
  while (true) {
    while (Serial.available()) {
      char c = (char)Serial.read();
      if (c == '\n') {
        buf.trim();
        if (buf.length() > 0) handleSerialCommandLine(buf);
        buf = "";
      } else if (c != '\r' && buf.length() < 512) {
        buf += c;
      }
    }
    if (!g_serLuaStage) break;
    if ((millis() - g_serLuaStage->lastMs) >= 40u || (millis() - burstStart) >= 2400u) break;
    delayMicroseconds(120);
  }
}



inline void registerWebAndOtaRoutes() {
  // 注册 Web & 智能 OTA 路由（即使开机时 Wi-Fi 关闭也预先绑定，以便在设置轮盘开启 Wi-Fi 后立即生效）
  server.enableCORS(true);
  server.on("/", HTTP_GET, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    server.sendHeader("Content-Encoding", "gzip");
    server.send_P(200, "text/html; charset=utf-8", (const char*)HOST_PORTAL_HTML_GZ, HOST_PORTAL_HTML_GZ_LEN);
  });
  server.onNotFound([]() {
    if (captive_portal_active) {
      server.sendHeader("Location", String("http://") + WiFi.softAPIP().toString() + "/", true);
      server.send(302, "text/plain", "");
      return;
    }
    server.send(404, "text/plain", "Not found: " + server.uri());
  });

  server.on("/api/status", HTTP_GET, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    // 零副作用只读元数据：避免网页轮询在主轮盘翻页时强行实例化未打开的悬停应用！
    HostAppDesc* cur = (g_apps && active_app_idx >= 0 && active_app_idx < g_app_count) ? &g_apps[active_app_idx] : nullptr;
    static String out;
    out = "";
    out.reserve(1024);
    out += "{\"appId\":\"";
    out += (cur && cur->id) ? cur->id : CYBER_APP_ID;
    out += "\",\"firmwareId\":\"";
    out += CYBER_APP_ID;
    out += "\",\"appName\":\"";
    out += (cur && cur->name) ? cur->name : CYBER_APP_NAME;
    out += "\",\"version\":\"";
    out += CYBER_APP_VERSION;
    char hdr[192];
    snprintf(hdr, sizeof(hdr),
             "\",\"appIdx\":%d,\"appCount\":%d,\"enabledCount\":%d,\"maxApps\":%u,\"nav\":%d,\"bri\":%u,\"pwr\":%u,\"wifiOn\":%s,\"rot\":%u,\"muted\":%s,\"wifi\":\"",
             active_app_idx, g_app_count, enabled_app_count, (unsigned)max_enabled_apps,
             (int)nav_state, (unsigned)lcd_brightness, (unsigned)power_save_mode,
             wifi_enabled ? "true" : "false", (unsigned)lcd_madctl_idx, audio_muted ? "true" : "false");
    out += hdr;
    out += wifi_status_str;
    out += "\",\"ip\":\"";
    out += ip_str;
    out += "\",\"deviceId\":\"";
    out += getDeviceId();
    out += "\",\"mac\":\"";
    out += getDeviceMac();
    out += "\",\"mdns\":\"";
    out += MDNS_HOST;
    out += ".local\",\"ipMode\":\"";
    out += wifi_using_static_ip ? "static" : "dhcp";
    out += "\",\"staticIp\":\"";
    out += wifi_static_ip;
    out += "\",\"gateway\":\"";
    out += wifi_static_gw;
    out += "\",\"subnet\":\"";
    out += wifi_static_mask;
    out += "\",\"dns\":\"";
    out += wifi_static_dns;
    out += "\",\"vol\":";
    out += String((unsigned)audio_volume);
    out += ",\"dnd\":";
    out += dnd_enabled ? "true" : "false";
    out += ",\"autoSleep\":";
    out += auto_sleep_enabled ? "true" : "false";
    out += ",\"pTip\":\"";
    out += (cur && cur->primaryTip) ? cur->primaryTip : "主互动";
    out += "\",\"sTip\":\"";
    out += (cur && cur->secondTip) ? cur->secondTip : "切子模式";
    out += "\",\"kTip\":\"";
    out += (cur && cur->knockTip) ? cur->knockTip : "轻敲互动";
    out += "\"";
    char metrics[256];
    snprintf(metrics, sizeof(metrics),
             ",\"pitch\":%.2f,\"roll\":%.2f,\"yaw\":%.2f,\"temp\":%.1f,\"fps\":%.1f,\"renderMs\":%.2f,\"spiMs\":%.2f,\"spiMhz\":%d,\"usb\":%s,\"psram\":%u,\"apps\":[",
             (float)pitch_deg, (float)roll_deg, (float)yaw_deg, (float)imu_temp, current_fps,
             stat_render_ms, (float)stat_spi_ms, (int)(CYBER_LCD_SPI_HZ / 1000000),
             usb_host_connected ? "true" : "false",
             (unsigned)(ESP.getPsramSize() / (1024 * 1024)));
    out += metrics;
    for (int i = 0; i < g_app_count; i++) {
      if (i > 0) out += ",";
      const char* aid = g_apps[i].id ? g_apps[i].id : "";
      bool isOv = (i < g_builtin_app_count) ? isBuiltinOverridden(i) : false;
      bool isLua = isOv || (strncmp(aid, "lua_", 4) == 0);
      char itemBuf[224];
      snprintf(itemBuf, sizeof(itemBuf), "{\"idx\":%d,\"id\":\"%s\",\"name\":\"%s\",\"enabled\":%s,\"lua\":%s,\"override\":%s}",
               i, aid,
               g_apps[i].shortName ? g_apps[i].shortName : (g_apps[i].name ? g_apps[i].name : ""),
               isAppEnabled(i) ? "true" : "false",
               isLua ? "true" : "false",
               isOv ? "true" : "false");
      out += itemBuf;
    }
    out += "]}";
    server.send(200, "application/json; charset=utf-8", out);
  });

  server.on("/api/imu", HTTP_GET, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    uint32_t ms = millis();
    float pkShock = (float)imu_shock_peak;
    float pkJerk  = (float)imu_jerk_peak;
    float pkGsum  = (float)imu_gsum_peak;
    imu_shock_peak = 0.0f;
    imu_jerk_peak  = 0.0f;
    imu_gsum_peak  = 0.0f;
    char buf[512];
    snprintf(buf, sizeof(buf),
      "{\"ms\":%lu,\"rax\":%.4f,\"ray\":%.4f,\"raz\":%.4f,"
      "\"rgx\":%.2f,\"rgy\":%.2f,\"rgz\":%.2f,"
      "\"ax\":%.4f,\"ay\":%.4f,\"az\":%.4f,"
      "\"gx\":%.2f,\"gy\":%.2f,\"gz\":%.2f,"
      "\"pitch\":%.2f,\"roll\":%.2f,\"yaw\":%.2f,\"temp\":%.1f,"
      "\"dp\":%.2f,\"dr\":%.2f,\"gNorm\":%.4f,"
      "\"shock\":%.4f,\"jerk\":%.4f,\"gsum\":%.2f,"
      "\"shockPk\":%.4f,\"jerkPk\":%.4f,\"gsumPk\":%.2f,"
      "\"rawDir\":%u,\"firedDir\":%u,\"firedAge\":%lu,"
      "\"tapEv\":%d,\"tapAge\":%lu,"
      "\"testMode\":%s,\"rec\":%s,\"step\":\"%s\"}",
      (unsigned long)ms,
      (float)imu_raw_ax, (float)imu_raw_ay, (float)imu_raw_az,
      (float)imu_raw_gx, (float)imu_raw_gy, (float)imu_raw_gz,
      (float)imu_fax, (float)imu_fay, (float)imu_faz,
      (float)imu_gx_dps, (float)imu_gy_dps, (float)imu_gz_dps,
      (float)pitch_deg, (float)roll_deg, (float)yaw_deg, (float)imu_temp,
      (float)imu_cur_dp, (float)imu_cur_dr, (float)imu_g_norm,
      (float)imu_shock_inst, (float)imu_jerk_inst, (float)imu_gsum_inst,
      pkShock, pkJerk, pkGsum,
      (unsigned)imu_cur_raw_dir, (unsigned)imu_last_fired_dir,
      (unsigned long)(imu_last_fired_ms ? (ms - (uint32_t)imu_last_fired_ms) : 99999u),
      (int)imu_last_tap_ev,
      (unsigned long)(imu_last_tap_ms ? (ms - (uint32_t)imu_last_tap_ms) : 99999u),
      imu_test_mode ? "true" : "false",
      imu_test_recording ? "true" : "false",
      imu_test_step);
    server.send(200, "application/json; charset=utf-8", buf);
  });

  server.on("/api/imu-test", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    if (server.hasArg("zero") && server.arg("zero") == "1") {
      yaw_deg = 0.0f;
      imu_last_tap_ev = 0;
      imu_last_fired_dir = 0;
    }
    if (server.hasArg("active")) {
      bool act = (server.arg("active") == "1" || server.arg("active") == "true");
      if (!act) {
        setImuTestState(false, "idle", false, "体感测试准备就绪", "");
      } else {
        String step  = server.hasArg("step") ? server.arg("step") : "free";
        bool rec     = server.hasArg("rec") && (server.arg("rec") == "1" || server.arg("rec") == "true");
        String title = server.hasArg("title") ? server.arg("title") : "体感测试中";
        String sub   = server.hasArg("sub") ? server.arg("sub") : "";
        setImuTestState(true, step.c_str(), rec, title.c_str(), sub.c_str());
      }
    }
    server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
  });

  server.on("/api/time", HTTP_POST, []() {
    String msStr = server.arg("ms");
    if (msStr.length() >= 10) {
      long long ms = atoll(msStr.c_str());
      if (ms > 1700000000000LL) {
        struct timeval tv;
        tv.tv_sec = (time_t)(ms / 1000LL);
        tv.tv_usec = (suseconds_t)((ms % 1000LL) * 1000LL);
        settimeofday(&tv, nullptr);
        time_synced = true;
        saveSyncedEpochToNvs(tv.tv_sec, true);
        refreshNixieThumbIfBackground();
      }
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/action", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    String cmd = server.arg("cmd");
    String val = server.arg("val");
    HostAppDesc* cur = activeApp();
    last_user_activity_ms = millis();
    if (panel_sleeping) lcdSetPanelSleep(false);
    if (idle_dimmed) { idle_dimmed = false; applyEffectiveBacklight(); }

    if (cmd == "app") {
      int targetIdx = -1;
      if (val == "next") targetIdx = (active_app_idx + 1) % g_app_count;
      else if (val == "prev") targetIdx = (active_app_idx + g_app_count - 1) % g_app_count;
      else if (val.length() > 0 && isDigit(val[0])) targetIdx = val.toInt();
      else {
        for (int i = 0; i < g_app_count; i++) {
          if (g_apps[i].id && val == g_apps[i].id) { targetIdx = i; break; }
        }
      }
      if (targetIdx >= 0 && targetIdx < g_app_count) {
        app_mode = 0;
        if (!isAppEnabled(targetIdx)) addEnabledApp(targetIdx);
        switchToApp(targetIdx, true, true);
        int ep = findEnabledPos(active_app_idx);
        home_sel_idx = (ep >= 0) ? ep : 0;
        if (nav_state == NAV_HOME_CAROUSEL) {
          zoom_t = 0.0f;
          nav_state = NAV_ZOOMING_IN;
        } else if (nav_state != NAV_IN_SCENE) {
          zoom_t = 1.0f;
          nav_state = NAV_IN_SCENE;
        }
        playCue("mode");
      }
    } else if (cmd == "home") {
      stopAudioImmediate();
      app_mode = 0;
      if (nav_state == NAV_IN_SCENE) {
        captureAppThumb(active_app_idx, work_fb);
        saveAppStateToNvs(active_app_idx);
      }
      int ep = findEnabledPos(active_app_idx);
      home_sel_idx = (ep >= 0) ? ep : 0;
      if (nav_state == NAV_IN_SCENE) {
        zoom_t = 1.0f;
        nav_state = NAV_ZOOMING_OUT;
      } else {
        zoom_t = 0.0f;
        nav_state = NAV_HOME_CAROUSEL;
      }
      playCue("mode");
    } else if (cmd == "osd") {
      stopAudioImmediate();
      app_mode = 0;
      if (nav_state == NAV_SETTINGS_CAROUSEL || nav_state == NAV_SETTINGS_EDIT) {
        nav_state = NAV_HOME_CAROUSEL;
        zoom_t = 0.0f;
      } else {
        nav_state = NAV_SETTINGS_CAROUSEL;
      }
      playCue("mode");
    } else if (cmd == "bri") {
      int b = val.length() > 0 ? val.toInt() : ((int)lcd_brightness + 20);
      applyBrightness((uint8_t)constrain(b, 10, 100));
      saveDisplayPrefs();
      char tbuf[48];
      snprintf(tbuf, sizeof(tbuf), "亮度控制 · %u%%", (unsigned)lcd_brightness);
      showToast(tbuf, 1.0f);
    } else if (cmd == "pwr") {
      power_save_mode = (val.length() > 0) ? ((uint8_t)val.toInt() % 3) : ((power_save_mode + 1) % 3);
      idle_dimmed = false;
      applyEffectiveBacklight();
      saveDisplayPrefs();
      showToast(POWER_MODE_NAMES[power_save_mode], 1.1f);
      playCue("click");
    } else if (cmd == "rot") {
      uint8_t nextRot = (val.length() > 0) ? ((uint8_t)val.toInt() % 4) : ((lcd_madctl_idx + 1) % 4);
      applyLcdRotation(nextRot);
      saveDisplayPrefs();
      showToast(MADCTL_LABELS[lcd_madctl_idx], 1.25f);
      playCue("click");
    } else if (cmd == "primary" || cmd == "feed") {
      if (app_mode == 1) app_mode = 0;
      else if (cur) {
        if (nav_state != NAV_IN_SCENE) { zoom_t = 1.0f; nav_state = NAV_IN_SCENE; }
        cur->onPrimaryFn(cur->instance);
        playSceneActionCue(cur, "primary");
        showAppActionToast(cur, cur->primaryTip);
        markAppStateDirty(active_app_idx);
      }
    } else if (cmd == "secondary") {
      if (cur) {
        if (nav_state != NAV_IN_SCENE) { zoom_t = 1.0f; nav_state = NAV_IN_SCENE; }
        cur->onSecondaryFn(cur->instance);
        playSceneActionCue(cur, "secondary");
        showAppActionToast(cur, cur->secondTip);
        markAppStateDirty(active_app_idx);
      }
    } else if (cmd == "knock") {
      if (cur) {
        if (nav_state != NAV_IN_SCENE) { zoom_t = 1.0f; nav_state = NAV_IN_SCENE; }
        cur->onKnockFn(cur->instance);
        playSceneActionCue(cur, "knock");
        showAppActionToast(cur, cur->knockTip);
        markAppStateDirty(active_app_idx);
      }
    } else if (cmd == "hud" || cmd == "mode") {
      app_mode = (app_mode == 0) ? 1 : 0;
      playCue("mode");
    } else if (cmd == "mirror") {
      mirror_mode = !mirror_mode;
      markDisplayPrefsDirty();
    } else if (cmd == "joy") {
      if (val == "left") {
        pushJoyEvent(JOY_DIR_LEFT);
      } else if (val == "right") {
        pushJoyEvent(JOY_DIR_RIGHT);
      } else if (val == "fwd" || val == "up") {
        pushJoyEvent(JOY_DIR_FWD);
      } else if (val == "back" || val == "down") {
        pushJoyEvent(JOY_DIR_BACK);
      } else if (val == "ok") {
        if (nav_state == NAV_IN_SCENE && cur) {
          bool isSpecial = (cur->id && (strcmp(cur->id, "fireworks") == 0 ||
                                        strcmp(cur->id, "bikini") == 0 ||
                                        strcmp(cur->id, "cat") == 0));
          if (isSpecial) {
            cur->onKnockFn(cur->instance);
            if (strcmp(cur->id, "fireworks") != 0) playSceneActionCue(cur, "knock");
          } else {
            cur->onPrimaryFn(cur->instance);
            playSceneActionCue(cur, "primary");
          }
          markAppStateDirty(active_app_idx);
        } else {
          pushJoyEvent(JOY_DIR_FWD);
        }
      }
    } else if (cmd == "zero") {
      yaw_deg = 0.0f;
      joy_zero_pitch = constrain((float)pitch_deg, -35.0f, 35.0f);
      joy_zero_roll  = constrain((float)roll_deg, -35.0f, 35.0f);
      showToast("姿态航向已归零", 1.0f);
    } else if (cmd == "mute") {
      audio_muted = !audio_muted;
      if (audio_muted) stopAudioImmediate();
      saveDisplayPrefs();
      if (!audio_muted && !dnd_enabled) playCue("switch");
      showToast(audio_muted ? "交互音效 · 已静音" : "交互音效 · 开启", 1.0f);
    } else if (cmd == "vol") {
      int v = val.length() > 0 ? val.toInt() : 60;
      int snapped = ((constrain(v, 0, 100) + 5) / 10) * 10;
      audio_volume = (uint8_t)constrain(snapped, 0, 100);
      if (audio_volume > 0 && audio_muted && !dnd_enabled) audio_muted = false;
      if (audio_volume == 0) { audio_muted = true; stopAudioImmediate(); }
      saveDisplayPrefs();
      if (!audio_muted && !dnd_enabled && audio_volume > 0) playCue("click");
    } else if (cmd == "dnd") {
      dnd_enabled = val.length() > 0 ? (val == "1" || val == "true") : !dnd_enabled;
      if (dnd_enabled) stopAudioImmediate();
      saveDisplayPrefs();
      if (!dnd_enabled && !audio_muted && audio_volume > 0) playCue("switch");
      showToast(dnd_enabled ? "勿扰模式 · 已静音" : "勿扰模式 · 已关闭", 1.1f);
    } else if (cmd == "autosleep") {
      auto_sleep_enabled = val.length() > 0 ? (val == "1" || val == "true") : !auto_sleep_enabled;
      last_user_activity_ms = millis();
      saveDisplayPrefs();
      showToast(auto_sleep_enabled ? "自动熄屏 · 30秒" : "自动熄屏 · 常亮关闭", 1.1f);
    } else if (cmd == "beep") {
      if (audio_muted) { audio_muted = false; saveDisplayPrefs(); }
      if (dnd_enabled) { dnd_enabled = false; saveDisplayPrefs(); }
      if (audio_volume < 30) { audio_volume = 60; saveDisplayPrefs(); }
      playCue("test");
    } else if (cur && cur->onCommandFn) {
      cur->onCommandFn(cur->instance, cmd.c_str(), val.c_str());
      saveAppStateToNvs(active_app_idx);
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/lyric", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    String title = server.arg("title");
    String artist = server.arg("artist");
    String line0 = server.arg("line");
    String line1 = server.arg("sub");
    String prev = server.arg("prev");
    String next = server.arg("next");
    float prog = server.arg("progress").toFloat();
    bool playing = (server.arg("playing") != "0");
    updateGlobalLyricSnapshot(
      title.c_str(), artist.c_str(), prev.c_str(),
      line0.c_str(), line1.c_str(), next.c_str(), prog, playing
    );
    for (int i = 0; i < g_app_count; i++) {
      if (g_apps[i].instance && g_apps[i].onLyricSyncFn) {
        g_apps[i].onLyricSyncFn(
          g_apps[i].instance,
          title.c_str(), artist.c_str(), prev.c_str(),
          line0.c_str(), line1.c_str(), next.c_str(), prog, playing
        );
      }
    }
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/scan", HTTP_GET, []() {
    WiFi.scanDelete();
    // AP 热点模式下确保 STA 处于空闲态再扫描，避免 ESP-IDF 返回 WIFI_SCAN_FAILED (-1)
    if (captive_portal_active || WiFi.status() != WL_CONNECTED) {
      WiFi.setAutoReconnect(false);
      WiFi.disconnect(false, false);
      if (WiFi.getMode() == WIFI_AP) WiFi.mode(WIFI_AP_STA);
      delay(30);
    }
    int n = WiFi.scanNetworks(false, false, false, 120);
    if (n < 0) {
      WiFi.scanDelete();
      delay(80);
      n = WiFi.scanNetworks(false, false, false, 120);
    }
    String out = "[";
    int added = 0;
    String seen[15];
    for (int i = 0; i < n && added < 15; i++) {
      String s = WiFi.SSID(i);
      s.trim();
      if (s.length() == 0) continue;
      bool dup = false;
      for (int k = 0; k < added; k++) {
        if (seen[k] == s) { dup = true; break; }
      }
      if (dup) continue;
      seen[added++] = s;
      if (added > 1) out += ",";
      out += "{\"ssid\":\"" + jsonEscWifi(s) + "\",\"rssi\":" + String(WiFi.RSSI(i)) + "}";
    }
    out += "]";
    WiFi.scanDelete();
    server.send(200, "application/json; charset=utf-8", out);
  });

  server.on("/api/wifi/list", HTTP_GET, []() {
    server.send(200, "application/json; charset=utf-8", buildWifiListJson());
  });
  server.on("/api/wifi/add", HTTP_POST, []() {
    String s = server.arg("s"); s.trim();
    String p = server.arg("p");
    bool top = (server.arg("top") == "1");
    if (!upsertWifiProfile(s, p, top)) {
      server.send(400, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"SSID 不能为空\"}");
      return;
    }
    server.send(200, "application/json; charset=utf-8", buildWifiListJson());
  });
  server.on("/api/wifi/move", HTTP_POST, []() {
    int idx = server.arg("idx").toInt();
    int delta = (server.arg("dir") == "up") ? -1 : 1;
    moveWifiProfile(idx, delta);
    server.send(200, "application/json; charset=utf-8", buildWifiListJson());
  });
  server.on("/api/wifi/del", HTTP_POST, []() {
    deleteWifiProfile(server.arg("idx").toInt());
    server.send(200, "application/json; charset=utf-8", buildWifiListJson());
  });
  server.on("/api/wifi/connect", HTTP_POST, []() {
    int idx = -1;
    if (server.hasArg("s")) {
      String s = server.arg("s"); s.trim();
      idx = findWifiProfile(s);
    } else if (server.hasArg("idx")) {
      idx = server.arg("idx").toInt();
    }
    if (idx < 0 || idx >= g_wifi_count) {
      server.send(404, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"未找到该 Wi-Fi\"}");
      return;
    }
    server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
    delay(250);
    g_wifi_try_len = 0;
    wifi_enabled = true;
    saveDisplayPrefs();
    beginWiFiSTANonBlocking(g_wifi_list[idx].ssid, g_wifi_list[idx].pass, 8500u, false);
  });

  server.on("/wifi", HTTP_POST, []() {
    String s = server.arg("s"); s.trim();
    String p = server.arg("p");
    upsertWifiProfile(s, p, true);
    prefs.begin("wifi", false);
    if (server.hasArg("ip")) {
      String sip = server.arg("ip"); sip.trim();
      String sgw = server.arg("gw"); sgw.trim();
      String smask = server.arg("mask"); smask.trim();
      String sdns = server.arg("dns"); sdns.trim();
      if (sip.length() == 0) {
        prefs.putString("sip", "");
        prefs.putString("sgw", "");
        prefs.putString("sssid", "");
      } else {
        IPAddress chk;
        if (chk.fromString(sip)) {
          prefs.putString("sip", sip);
          prefs.putString("sgw", sgw);
          prefs.putString("smask", smask.length() ? smask : "255.255.255.0");
          prefs.putString("sdns", sdns.length() ? sdns : "223.5.5.5");
          prefs.putString("sssid", s);
        }
      }
    }
    prefs.end();
    wifi_enabled = true;
    saveDisplayPrefs();
    server.send(200, "application/json", "{\"ok\":true}");
    delay(600);
    ESP.restart();
  });

  server.on("/api/network", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    String sip = server.arg("ip"); sip.trim();
    String sgw = server.arg("gw"); sgw.trim();
    String smask = server.arg("mask"); smask.trim();
    String sdns = server.arg("dns"); sdns.trim();
    if (sip.length() > 0) {
      IPAddress chk;
      if (!chk.fromString(sip)) {
        server.send(400, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"固定 IP 格式无效，例如 192.168.1.200\"}");
        return;
      }
      if (sgw.length() > 0 && !chk.fromString(sgw)) {
        server.send(400, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"网关 IP 格式无效，例如 192.168.1.1\"}");
        return;
      }
      if (smask.length() > 0 && !chk.fromString(smask)) {
        server.send(400, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"子网掩码格式无效，例如 255.255.255.0\"}");
        return;
      }
      if (sdns.length() > 0 && !chk.fromString(sdns)) {
        server.send(400, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"DNS 格式无效，例如 223.5.5.5\"}");
        return;
      }
    }
    prefs.begin("wifi", false);
    prefs.putString("sip", sip);
    prefs.putString("sgw", sgw);
    prefs.putString("smask", smask.length() ? smask : "255.255.255.0");
    prefs.putString("sdns", sdns.length() ? sdns : "223.5.5.5");
    String curBind = (WiFi.status() == WL_CONNECTED) ? WiFi.SSID() : (g_wifi_count > 0 ? g_wifi_list[0].ssid : "");
    prefs.putString("sssid", sip.length() ? curBind : "");
    prefs.end();
    loadStaticIpPrefs();
    server.send(200, "application/json; charset=utf-8",
                sip.length() ? "{\"ok\":true,\"ipMode\":\"static\",\"reboot\":true}"
                             : "{\"ok\":true,\"ipMode\":\"dhcp\",\"reboot\":true}");
    delay(600);
    ESP.restart();
  });

  server.on("/api/aquarium/config", HTTP_GET, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    int idx = findAppIdxByIdOrNum("aquarium");
    HostAppDesc* slot = (idx >= 0) ? ensureAppInstance(idx) : nullptr;
    if (!slot || !slot->instance || !slot->getConfigJsonFn) {
      server.send(404, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"aquarium scene unavailable\"}");
      return;
    }
    char* cfgBuf = (char*)ps_malloc(2048);
    if (!cfgBuf) cfgBuf = (char*)malloc(2048);
    size_t n = cfgBuf ? slot->getConfigJsonFn(slot->instance, cfgBuf, 2048) : 0;
    if (n == 0) {
      if (cfgBuf) free(cfgBuf);
      server.send(500, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"config buffer error\"}");
      return;
    }
    server.send(200, "application/json; charset=utf-8", cfgBuf);
    free(cfgBuf);
  });

  server.on("/api/aquarium/config", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    int idx = findAppIdxByIdOrNum("aquarium");
    HostAppDesc* slot = (idx >= 0) ? ensureAppInstance(idx) : nullptr;
    if (!slot || !slot->instance || !slot->applyConfigFn || !slot->getConfigJsonFn) {
      server.send(404, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"aquarium scene unavailable\"}");
      return;
    }
    String payload = "";
    if (server.hasArg("tank")) { payload += "tank="; payload += server.arg("tank"); }
    if (server.hasArg("fish")) {
      if (payload.length()) payload += "&";
      payload += "fish="; payload += server.arg("fish");
    }
    if (server.hasArg("plants")) {
      if (payload.length()) payload += "&";
      payload += "plants="; payload += server.arg("plants");
    }
    char errBuf[160] = {0};
    bool ok = slot->applyConfigFn(slot->instance, "set", payload.c_str(), errBuf, sizeof(errBuf));
    if (!ok) {
      char resp[224];
      snprintf(resp, sizeof(resp), "{\"ok\":false,\"msg\":\"%s\"}", errBuf[0] ? errBuf : "配置参数无效");
      server.send(400, "application/json; charset=utf-8", resp);
      return;
    }
    saveAppStateToNvs(idx);
    playCue("click");
    char* cfgBuf = (char*)ps_malloc(2048);
    if (!cfgBuf) cfgBuf = (char*)malloc(2048);
    size_t n = cfgBuf ? slot->getConfigJsonFn(slot->instance, cfgBuf, 2048) : 0;
    server.send(200, "application/json; charset=utf-8", (cfgBuf && n > 0) ? cfgBuf : "{\"ok\":true}");
    if (cfgBuf) free(cfgBuf);
  });

  server.on("/api/aquarium/reset-default", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    int idx = findAppIdxByIdOrNum("aquarium");
    HostAppDesc* slot = (idx >= 0) ? ensureAppInstance(idx) : nullptr;
    if (!slot || !slot->instance || !slot->applyConfigFn || !slot->getConfigJsonFn) {
      server.send(404, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"aquarium scene unavailable\"}");
      return;
    }
    String payload = server.hasArg("tank") ? ("tank=" + server.arg("tank")) : "";
    char errBuf[160] = {0};
    bool ok = slot->applyConfigFn(slot->instance, "reset", payload.c_str(), errBuf, sizeof(errBuf));
    if (!ok) {
      server.send(400, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"reset failed\"}");
      return;
    }
    saveAppStateToNvs(idx);
    playCue("click");
    char* cfgBuf = (char*)ps_malloc(2048);
    if (!cfgBuf) cfgBuf = (char*)malloc(2048);
    size_t n = cfgBuf ? slot->getConfigJsonFn(slot->instance, cfgBuf, 2048) : 0;
    server.send(200, "application/json; charset=utf-8", (cfgBuf && n > 0) ? cfgBuf : "{\"ok\":true}");
    if (cfgBuf) free(cfgBuf);
  });

  // 通用应用配置总线 (/api/app/config)，同时支持原生 C++ 应用与任意实现 on_config_get/on_config_set 的 Lua 应用
  server.on("/api/app/config", HTTP_GET, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    int idx = server.hasArg("id") ? findAppIdxByIdOrNum(server.arg("id")) : active_app_idx;
    HostAppDesc* slot = (idx >= 0) ? ensureAppInstance(idx) : nullptr;
    if (!slot || !slot->instance || !slot->getConfigJsonFn) {
      server.send(404, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"scene config unavailable\"}");
      return;
    }
    char* cfgBuf = (char*)ps_malloc(2048);
    if (!cfgBuf) cfgBuf = (char*)malloc(2048);
    size_t n = cfgBuf ? slot->getConfigJsonFn(slot->instance, cfgBuf, 2048) : 0;
    if (n == 0) {
      if (cfgBuf) free(cfgBuf);
      server.send(404, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"no config exported\"}");
      return;
    }
    server.send(200, "application/json; charset=utf-8", cfgBuf);
    free(cfgBuf);
  });

  server.on("/api/app/config", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    int idx = server.hasArg("id") ? findAppIdxByIdOrNum(server.arg("id")) : active_app_idx;
    HostAppDesc* slot = (idx >= 0) ? ensureAppInstance(idx) : nullptr;
    if (!slot || !slot->instance || !slot->applyConfigFn) {
      server.send(404, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"scene config unavailable\"}");
      return;
    }
    String action = server.hasArg("action") ? server.arg("action") : "set";
    String payload = server.hasArg("payload") ? server.arg("payload") : server.arg("plain");
    char errBuf[160] = {0};
    bool ok = slot->applyConfigFn(slot->instance, action.c_str(), payload.c_str(), errBuf, sizeof(errBuf));
    if (!ok) {
      String out = "{\"ok\":false,\"msg\":\"" + jsonEscWifi(String(errBuf[0] ? errBuf : "applyConfig failed")) + "\"}";
      server.send(400, "application/json; charset=utf-8", out);
      return;
    }
    saveAppStateToNvs(idx);
    playCue("click");
    if (slot->getConfigJsonFn) {
      char* cfgBuf = (char*)ps_malloc(2048);
      if (!cfgBuf) cfgBuf = (char*)malloc(2048);
      size_t n = cfgBuf ? slot->getConfigJsonFn(slot->instance, cfgBuf, 2048) : 0;
      if (cfgBuf && n > 0) {
        server.send(200, "application/json; charset=utf-8", cfgBuf);
        free(cfgBuf);
        return;
      }
      if (cfgBuf) free(cfgBuf);
    }
    server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
  });

  server.on("/update", HTTP_GET, []() {
    server.sendHeader("Location", "/");
    server.send(302, "text/plain", "");
  });

  server.on("/update", HTTP_POST, []() {
    bool ok = ota_write_ok && !Update.hasError() && Update.isFinished();
    if (!ok) {
      abortOTAState("Web OTA failed or incomplete");
    }
    server.send(ok ? 200 : 500, "text/plain; charset=utf-8", ok ? "OK! Rebooting..." : "Update Failed!");
    if (ok) {
      drawOTAScreen(100, "DONE! REBOOTING...");
      delay(500);
      ESP.restart();
    }
  }, []() {
    HTTPUpload& upload = server.upload();
    auto otaWriteChecked = [](const uint8_t* ptr, size_t n) {
      if (n == 0 || !ota_write_ok) return;
      if (Update.write((uint8_t*)ptr, n) != n) {
        ota_write_ok = false;
        if (Update.isRunning()) Update.abort();
      }
    };
    if (upload.status == UPLOAD_FILE_START) {
#ifdef CYBER_BATTERY_ECO
      ecoBoostForOTA();
#endif
      if (Update.isRunning()) Update.abort();
      ota_percent = 0;
      ota_probe_len = 0;
      ota_stream_offset = 0;
      ota_is_merged_bin = false;
      ota_header_decided = false;
      ota_last_activity_ms = millis();
      ota_write_ok = Update.begin(UPDATE_SIZE_UNKNOWN);
      if (!ota_write_ok) {
        abortOTAState("Web OTA Update.begin failed");
        return;
      }
      ota_in_progress = true;
      drawOTAScreen(0, "WEB OTA RECEIVING...");
    } else if (upload.status == UPLOAD_FILE_WRITE) {
      ota_last_activity_ms = millis();
      if (!ota_write_ok || Update.hasError()) return;
      const uint8_t* data = upload.buf;
      size_t len = upload.currentSize;

      if (!ota_header_decided) {
        size_t need = min(len, (size_t)64 - ota_probe_len);
        memcpy(ota_probe_buf + ota_probe_len, data, need);
        ota_probe_len += need;
        if (ota_probe_len >= 0x24) {
          uint32_t magic20 = 0;
          memcpy(&magic20, ota_probe_buf + 0x20, 4);
          ota_is_merged_bin = (magic20 != 0xABCD5432u);
          ota_header_decided = true;
          if (!ota_is_merged_bin) {
            otaWriteChecked(ota_probe_buf, ota_probe_len);
            if (len > need) otaWriteChecked(data + need, len - need);
          } else {
            size_t totalAfter = ota_stream_offset + len;
            if (totalAfter > 0x10000) {
              size_t skipInChunk = 0x10000 - ota_stream_offset;
              otaWriteChecked(data + skipInChunk, len - skipInChunk);
            }
          }
          ota_stream_offset += len;
          return;
        }
        ota_stream_offset += len;
        return;
      }

      if (!ota_is_merged_bin) {
        otaWriteChecked(data, len);
      } else {
        if (ota_stream_offset >= 0x10000) {
          otaWriteChecked(data, len);
        } else if (ota_stream_offset + len > 0x10000) {
          size_t skip = 0x10000 - ota_stream_offset;
          otaWriteChecked(data + skip, len - skip);
        }
      }
      ota_stream_offset += len;

      int pseudo = min(95, (int)(ota_stream_offset / 16000));
      if (pseudo - ota_percent >= 3) {
        ota_percent = pseudo;
        drawOTAScreen(ota_percent, ota_is_merged_bin ? "FLASHING MERGED BIN..." : "FLASHING OVER WI-FI...");
      }
    } else if (upload.status == UPLOAD_FILE_END) {
      ota_last_activity_ms = millis();
      if (ota_write_ok) {
        if (ota_is_merged_bin && ota_stream_offset <= 0x10000) {
          ota_write_ok = false;
          if (Update.isRunning()) Update.abort();
        } else if (!Update.end(true)) {
          ota_write_ok = false;
          if (Update.isRunning()) Update.abort();
        }
      } else if (Update.isRunning()) {
        Update.abort();
      }
      ota_in_progress = false;
    } else if (upload.status == UPLOAD_FILE_ABORTED) {
      abortOTAState("Web OTA aborted by client");
    }
  });


  server.on("/api/app/add", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    String key = server.hasArg("idx") ? server.arg("idx") : server.arg("id");
    int idx = findAppIdxByIdOrNum(key);
    const char* err = nullptr;
    bool ok = addEnabledApp(idx, &err);
    if (ok) playCue("enter");
    char resp[160];
    snprintf(resp, sizeof(resp), "{\"ok\":%s,\"enabledCount\":%d,\"maxApps\":%u,\"msg\":\"%s\"}",
             ok ? "true" : "false", enabled_app_count, (unsigned)max_enabled_apps, err ? err : "ok");
    server.send(ok ? 200 : 400, "application/json; charset=utf-8", resp);
  });

  server.on("/api/app/remove", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    String key = server.hasArg("idx") ? server.arg("idx") : server.arg("id");
    int idx = findAppIdxByIdOrNum(key);
    const char* err = nullptr;
    bool ok = removeEnabledApp(idx, &err);
    if (ok) playCue("back");
    char resp[160];
    snprintf(resp, sizeof(resp), "{\"ok\":%s,\"enabledCount\":%d,\"maxApps\":%u,\"msg\":\"%s\"}",
             ok ? "true" : "false", enabled_app_count, (unsigned)max_enabled_apps, err ? err : "ok");
    server.send(ok ? 200 : 400, "application/json; charset=utf-8", resp);
  });

  server.on("/api/app/reset", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    int idx = active_app_idx;
    if (server.hasArg("idx") || server.hasArg("id")) {
      String key = server.hasArg("idx") ? server.arg("idx") : server.arg("id");
      int found = findAppIdxByIdOrNum(key);
      if (found >= 0) idx = found;
    }
    bool ok = resetAppState(idx);
    if (ok) {
      playCue("click");
      if (g_apps && idx >= 0 && idx < g_app_count) {
        char tbuf[80];
        snprintf(tbuf, sizeof(tbuf), "已刷新重置 · %s", g_apps[idx].shortName ? g_apps[idx].shortName : g_apps[idx].name);
        showToast(tbuf, 1.25f);
      }
    }
    server.send(ok ? 200 : 400, "application/json; charset=utf-8", ok ? "{\"ok\":true}" : "{\"ok\":false}");
  });

  server.on("/api/app/limit", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    int lim = server.hasArg("max") ? server.arg("max").toInt() : MAX_ENABLED_APPS_HARD;
    setMaxEnabledApps(lim);
    playCue("click");
    char resp[128];
    snprintf(resp, sizeof(resp), "{\"ok\":true,\"enabledCount\":%d,\"maxApps\":%u}",
             enabled_app_count, (unsigned)max_enabled_apps);
    server.send(200, "application/json; charset=utf-8", resp);
  });

  // ===== 辉光管天气与温湿度同步 (/api/weather*) =====
  server.on("/api/weather", HTTP_GET, []() {
    char cityB[48], condB[16];
    int temp, hum;
    bool valid;
    taskENTER_CRITICAL(&g_weatherMux);
    memcpy(cityB, g_weather_city, sizeof(cityB));
    memcpy(condB, g_weather_cond, sizeof(condB));
    temp = g_weather_temp;
    hum = g_weather_hum;
    valid = g_weather_valid;
    taskEXIT_CRITICAL(&g_weatherMux);

    String out = "{\"ok\":true,\"city\":\"" + jsonEscWifi(String(cityB)) + "\",\"cond\":\"" + String(condB) +
                 "\",\"tempC\":" + String(temp) + ",\"humidity\":" + String(hum) +
                 ",\"valid\":" + String(valid ? "true" : "false") + "}";
    server.send(200, "application/json; charset=utf-8", out);
  });
  server.on("/api/weather/sync", HTTP_POST, []() {
    if (server.hasArg("city")) {
      String cIn = server.arg("city"); cIn.trim();
      bool hasc = (server.hasArg("lat") && server.hasArg("lon") && server.arg("lat").length() > 0);
      float lat = hasc ? server.arg("lat").toFloat() : 0.0f;
      float lon = hasc ? server.arg("lon").toFloat() : 0.0f;
      taskENTER_CRITICAL(&g_weatherMux);
      strncpy(g_weather_city, cIn.c_str(), sizeof(g_weather_city) - 1);
      g_weather_city[sizeof(g_weather_city) - 1] = '\0';
      g_weather_lat = lat;
      g_weather_lon = lon;
      g_weather_has_coords = hasc;
      taskEXIT_CRITICAL(&g_weatherMux);
      saveWeatherPrefs();
    }
    bool ok = syncWeatherOnline(true);
    if (ok) applyWeatherToNixie();
    char cityB[48], condB[16];
    int temp, hum;
    taskENTER_CRITICAL(&g_weatherMux);
    memcpy(cityB, g_weather_city, sizeof(cityB));
    memcpy(condB, g_weather_cond, sizeof(condB));
    temp = g_weather_temp;
    hum = g_weather_hum;
    taskEXIT_CRITICAL(&g_weatherMux);
    String out = "{\"ok\":" + String(ok ? "true" : "false") + ",\"city\":\"" + jsonEscWifi(String(cityB)) +
                 "\",\"cond\":\"" + String(condB) + "\",\"tempC\":" + String(temp) +
                 ",\"humidity\":" + String(hum) + "}";
    server.send(200, "application/json; charset=utf-8", out);
  });
  server.on("/api/weather/set", HTTP_POST, []() {
    taskENTER_CRITICAL(&g_weatherMux);
    if (server.hasArg("city")) {
      String cIn = server.arg("city"); cIn.trim();
      strncpy(g_weather_city, cIn.c_str(), sizeof(g_weather_city) - 1);
      g_weather_city[sizeof(g_weather_city) - 1] = '\0';
      if (server.hasArg("lat") && server.hasArg("lon") && server.arg("lat").length() > 0) {
        g_weather_lat = server.arg("lat").toFloat();
        g_weather_lon = server.arg("lon").toFloat();
        g_weather_has_coords = true;
      }
    }
    if (server.hasArg("cond")) {
      String c = server.arg("cond");
      if (c == "sunny" || c == "cloudy" || c == "rain" || c == "snow") {
        strncpy(g_weather_cond, c.c_str(), sizeof(g_weather_cond) - 1);
        g_weather_cond[sizeof(g_weather_cond) - 1] = '\0';
      }
    }
    if (server.hasArg("tempC")) g_weather_temp = std::clamp((int)server.arg("tempC").toInt(), -50, 60);
    if (server.hasArg("humidity")) g_weather_hum = std::clamp((int)server.arg("humidity").toInt(), 0, 100);
    g_weather_valid = true;
    g_weather_rev = g_weather_rev + 1;
    taskEXIT_CRITICAL(&g_weatherMux);
    saveWeatherPrefs();
    applyWeatherToNixie();
    server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
  });

  // ===== 今日事项 (/api/todo*) =====
  auto notifySceneById = [](const char* id, const char* cmd, const char* arg) {
    if (!g_apps || !id) return;
    for (int i = 0; i < g_app_count; i++) {
      if (g_apps[i].id && strcmp(g_apps[i].id, id) == 0) {
        if (g_apps[i].instance && g_apps[i].onCommandFn) {
          g_apps[i].onCommandFn(g_apps[i].instance, cmd, arg ? arg : "");
          saveAppStateToNvs(i);
          if (i != active_app_idx || nav_state != NAV_IN_SCENE) {
            warmupAppThumb(i, true);
          }
        } else if (isAppEnabled(i)) {
          // 即使该应用此前已按需释放，仍在后台刷新其主轮盘缩略图并释放临时实例，确保切回桌面时预览图实时同步！
          warmupAppThumb(i, false);
        }
        break;
      }
    }
  };

  auto loadTodoLines = [](String lines[], bool dones[], int maxN) -> int {
    int n = 0;
    if (!ffat_ready || !FFat.exists("/todo.txt")) return 0;
    File f = FFat.open("/todo.txt", "r");
    if (!f) return 0;
    while (f.available() && n < maxN) {
      String ln = f.readStringUntil('\n');
      ln.trim();
      if (ln.length() < 3 || ln[1] != '|') continue;
      dones[n] = (ln[0] == '1');
      lines[n] = ln.substring(2);
      lines[n].trim();
      if (lines[n].length() > 0) n++;
    }
    f.close();
    return n;
  };

  auto saveTodoLines = [](const String lines[], const bool dones[], int n) {
    if (!ffat_ready) return;
    File f = FFat.open("/todo.txt", "w");
    if (!f) return;
    for (int i = 0; i < n; i++) {
      f.print(dones[i] ? '1' : '0');
      f.print('|');
      f.println(lines[i]);
    }
    f.close();
  };

  server.on("/api/todo", HTTP_GET, [loadTodoLines]() {
    String lines[16]; bool dones[16];
    int n = loadTodoLines(lines, dones, 16);
    String out = "{\"ok\":true,\"items\":[";
    for (int i = 0; i < n; i++) {
      String esc = lines[i];
      esc.replace("\\", "\\\\"); esc.replace("\"", "\\\"");
      if (i > 0) out += ",";
      out += "{\"text\":\"" + esc + "\",\"done\":" + String(dones[i] ? "true" : "false") + "}";
    }
    out += "]}";
    server.send(200, "application/json; charset=utf-8", out);
  });

  server.on("/api/todo/add", HTTP_POST, [loadTodoLines, saveTodoLines, notifySceneById]() {
    String txt = server.arg("text");
    txt.trim(); txt.replace("|", " "); txt.replace("\r", " "); txt.replace("\n", " ");
    if (txt.length() > 0 && ffat_ready) {
      String lines[16]; bool dones[16];
      int n = loadTodoLines(lines, dones, 16);
      if (n < 16) {
        lines[n] = txt.substring(0, 48);
        dones[n] = false;
        n++;
        saveTodoLines(lines, dones, n);
        notifySceneById("todo", "reload", "");
        playCue("click");
      }
    }
    server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
  });

  server.on("/api/todo/toggle", HTTP_POST, [loadTodoLines, saveTodoLines, notifySceneById]() {
    int idx = server.hasArg("idx") ? server.arg("idx").toInt() : -1;
    String lines[16]; bool dones[16];
    int n = loadTodoLines(lines, dones, 16);
    if (idx >= 0 && idx < n) {
      dones[idx] = !dones[idx];
      saveTodoLines(lines, dones, n);
      notifySceneById("todo", "reload", "");
      playCue(dones[idx] ? "enter" : "click");
    }
    server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
  });

  server.on("/api/todo/del", HTTP_POST, [loadTodoLines, saveTodoLines, notifySceneById]() {
    int idx = server.hasArg("idx") ? server.arg("idx").toInt() : -1;
    String lines[16]; bool dones[16];
    int n = loadTodoLines(lines, dones, 16);
    if (idx >= 0 && idx < n) {
      for (int i = idx; i + 1 < n; i++) { lines[i] = lines[i + 1]; dones[i] = dones[i + 1]; }
      n--;
      saveTodoLines(lines, dones, n);
      notifySceneById("todo", "reload", "");
      playCue("back");
    }
    server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
  });

  server.on("/api/todo/clear", HTTP_POST, [loadTodoLines, saveTodoLines, notifySceneById]() {
    String mode = server.arg("mode");
    String lines[16]; bool dones[16];
    int n = loadTodoLines(lines, dones, 16);
    if (mode == "all") {
      n = 0;
    } else {
      int w = 0;
      for (int i = 0; i < n; i++) {
        if (!dones[i]) { lines[w] = lines[i]; dones[w] = false; w++; }
      }
      n = w;
    }
    saveTodoLines(lines, dones, n);
    notifySceneById("todo", "reload", "");
    playCue("back");
    server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
  });

  // ===== 全息电子相册 (/api/album/*) =====
  server.on("/api/album/list", HTTP_GET, []() {
    String names[48];
    int cnt = 0;
    if (ffat_ready) {
      if (!FFat.exists("/album")) FFat.mkdir("/album");
      File dir = FFat.open("/album");
      if (dir && dir.isDirectory()) {
        File entry = dir.openNextFile();
        while (entry && cnt < 48) {
          if (!entry.isDirectory() && entry.size() == 153600u) {
            const char* raw = entry.name();
            const char* base = strrchr(raw, '/');
            base = base ? (base + 1) : raw;
            size_t len = strlen(base);
            if (len > 4 && strcmp(base + len - 4, ".rgb") == 0) {
              names[cnt++] = String(base);
            }
          }
          entry.close();
          entry = dir.openNextFile();
        }
        dir.close();
      }
    }
    // 与 AlbumScene::rescanAndLoad 保持严格一致的升序排列
    for (int i = 0; i < cnt - 1; i++) {
      for (int j = i + 1; j < cnt; j++) {
        if (names[i] > names[j]) {
          String tmp = names[i]; names[i] = names[j]; names[j] = tmp;
        }
      }
    }
    String out = "{\"ok\":true,\"files\":[";
    for (int i = 0; i < cnt; i++) {
      if (i > 0) out += ",";
      out += "\"" + names[i] + "\"";
    }
    size_t freeKB = ffat_ready ? (FFat.freeBytes() / 1024u) : 0u;
    out += "],\"count\":" + String(cnt) + ",\"freeKB\":" + String((unsigned long)freeKB) + "}";
    server.send(200, "application/json; charset=utf-8", out);
  });

  static File albUploadFile;
  static String albUploadPath;
  static size_t albUploadBytes = 0;
  server.on(
    "/api/album/upload", HTTP_POST,
    [notifySceneById]() {
      bool ok = (albUploadBytes == 153600u);
      if (ok) {
        notifySceneById("album", "reload", "last");
        playCue("save");
      }
      server.send(ok ? 200 : 400, "application/json; charset=utf-8", ok ? "{\"ok\":true}" : "{\"ok\":false}");
    },
    []() {
      HTTPUpload& up = server.upload();
      if (up.status == UPLOAD_FILE_START) {
        albUploadBytes = 0;
        if (albUploadFile) albUploadFile.close();
        if (ffat_ready) {
          if (!FFat.exists("/album")) FFat.mkdir("/album");
          char p[48];
          snprintf(p, sizeof(p), "/album/p_%010lu.rgb", (unsigned long)millis());
          albUploadPath = p;
          albUploadFile = FFat.open(albUploadPath, "w");
        }
      } else if (up.status == UPLOAD_FILE_WRITE) {
        if (albUploadFile && up.currentSize > 0 && albUploadBytes + up.currentSize <= 153600u) {
          albUploadBytes += albUploadFile.write(up.buf, up.currentSize);
        }
      } else if (up.status == UPLOAD_FILE_END || up.status == UPLOAD_FILE_ABORTED) {
        if (albUploadFile) albUploadFile.close();
        if (up.status == UPLOAD_FILE_ABORTED || albUploadBytes != 153600u) {
          if (ffat_ready && albUploadPath.length() > 0 && FFat.exists(albUploadPath)) {
            FFat.remove(albUploadPath);
          }
        }
      }
    }
  );

  server.on("/api/album/thumb", HTTP_GET, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    String fn = server.arg("name");
    if (!ffat_ready || fn.length() <= 4 || fn.indexOf('/') >= 0 || fn.indexOf("..") >= 0 || !fn.endsWith(".rgb")) {
      server.send(404, "text/plain", "Not Found");
      return;
    }
    String path = "/album/" + fn;
    File f = FFat.open(path, "r");
    if (!f || f.size() != 153600u) {
      if (f) f.close();
      server.send(404, "text/plain", "Not Found");
      return;
    }
    // 生成极速无损 64x48 24-bit BMP 缩略图 (54 + 64*48*3 = 9270 B，PSRAM 临时分配零内部 DRAM .bss 占用)
    static constexpr int TW = 64, TH = 48;
    static constexpr size_t BMP_BYTES = 54u + (size_t)(TW * TH * 3);
    uint8_t* bmpBuf = (uint8_t*)ps_malloc(BMP_BYTES + 320u * sizeof(uint16_t));
    if (!bmpBuf) bmpBuf = (uint8_t*)malloc(BMP_BYTES + 320u * sizeof(uint16_t));
    if (!bmpBuf) {
      f.close();
      server.send(500, "text/plain", "OOM");
      return;
    }
    uint16_t* row565 = (uint16_t*)(bmpBuf + BMP_BYTES);
    memset(bmpBuf, 0, 54);
    bmpBuf[0] = 'B'; bmpBuf[1] = 'M';
    uint32_t fsz = (uint32_t)BMP_BYTES, off = 54u, dib = 40u, w32 = TW, h32 = TH, imgSz = TW * TH * 3;
    uint16_t planes = 1u, bpp = 24u;
    memcpy(bmpBuf + 2,  &fsz, 4);
    memcpy(bmpBuf + 10, &off, 4);
    memcpy(bmpBuf + 14, &dib, 4);
    memcpy(bmpBuf + 18, &w32, 4);
    memcpy(bmpBuf + 22, &h32, 4);
    memcpy(bmpBuf + 26, &planes, 2);
    memcpy(bmpBuf + 28, &bpp, 2);
    memcpy(bmpBuf + 34, &imgSz, 4);

    for (int ty = 0; ty < TH; ty++) {
      int sy = (TH - 1 - ty) * 5 + 2; // BMP 自底向上存储
      f.seek((size_t)sy * 320u * 2u);
      if (f.read((uint8_t*)row565, 320u * sizeof(uint16_t)) != 320u * sizeof(uint16_t)) memset(row565, 0, 320u * sizeof(uint16_t));
      uint8_t* dst = bmpBuf + 54 + ty * (TW * 3);
      for (int tx = 0; tx < TW; tx++) {
        uint16_t px = row565[tx * 5 + 2];
        uint8_t r5 = (uint8_t)((px >> 11) & 0x1Fu);
        uint8_t g6 = (uint8_t)((px >> 5)  & 0x3Fu);
        uint8_t b5 = (uint8_t)(px & 0x1Fu);
        dst[tx * 3 + 0] = (uint8_t)((b5 << 3) | (b5 >> 2));
        dst[tx * 3 + 1] = (uint8_t)((g6 << 2) | (g6 >> 4));
        dst[tx * 3 + 2] = (uint8_t)((r5 << 3) | (r5 >> 2));
      }
    }
    f.close();
    server.sendHeader("Cache-Control", "public, max-age=86400");
    server.send_P(200, "image/bmp", (const char*)bmpBuf, BMP_BYTES);
    free(bmpBuf);
  });

  server.on("/api/album/show", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    String idxStr = server.hasArg("idx") ? server.arg("idx") : "0";
    int albIdx = findAppIdxByIdOrNum("album");
    if (albIdx >= 0) {
      last_user_activity_ms = millis();
      if (panel_sleeping) lcdSetPanelSleep(false);
      if (idle_dimmed) { idle_dimmed = false; applyEffectiveBacklight(); }
      app_mode = 0;
      if (!isAppEnabled(albIdx)) addEnabledApp(albIdx);
      switchToApp(albIdx, true, false);
      int ep = findEnabledPos(albIdx);
      home_sel_idx = (ep >= 0) ? ep : 0;
      zoom_t = 1.0f;
      nav_state = NAV_IN_SCENE;
      HostAppDesc* slot = ensureAppInstance(albIdx);
      if (slot && slot->instance && slot->onCommandFn) {
        slot->onCommandFn(slot->instance, "show", idxStr.c_str());
        saveAppStateToNvs(albIdx);
      }
    }
    playCue("click");
    server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
  });

  server.on("/api/album/del", HTTP_POST, [notifySceneById]() {
    String fn = server.arg("name");
    if (ffat_ready && fn.length() > 4 && fn.indexOf('/') < 0 && fn.indexOf("..") < 0 && fn.endsWith(".rgb")) {
      String path = "/album/" + fn;
      if (FFat.exists(path)) FFat.remove(path);
      notifySceneById("album", "reload", "");
      playCue("back");
    }
    server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
  });

  // ===== Lua 动态应用商店与在线秒级热更工坊 (/api/lua/*) =====
  server.on("/api/lua/list", HTTP_GET, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    server.send(200, "application/json; charset=utf-8", buildLuaListJson());
  });

  server.on("/api/lua/get", HTTP_GET, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    bool ok = false;
    String out = buildLuaGetJson(server.arg("id"), &ok);
    server.send(ok ? 200 : 404, "application/json; charset=utf-8", out);
  });

  server.on("/api/lua/install", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    String id = server.arg("id"); id.trim();
    String name = server.arg("name"); name.trim();
    String shortName = server.arg("shortName"); shortName.trim();
    String pTip = server.arg("pTip"); pTip.trim();
    String sTip = server.arg("sTip"); sTip.trim();
    String kTip = server.arg("kTip"); kTip.trim();
    String ver = server.arg("ver"); ver.trim();
    String code = server.arg("code");
    bool openNow = (!server.hasArg("open") || server.arg("open") == "1" || server.arg("open") == "true");

    char errBuf[192] = {0};
    int appIdx = -1;
    bool ok = installOrUpdateLuaApp(id, name, shortName, pTip, sTip, kTip, code, openNow, errBuf, sizeof(errBuf), &appIdx, ver);
    if (ok) {
      playCue("save");
      String out = "{\"ok\":true,\"appIdx\":" + String(appIdx) + ",\"id\":\"" + jsonEscWifi(id) + "\"}";
      server.send(200, "application/json; charset=utf-8", out);
    } else {
      playCue("back");
      String out = "{\"ok\":false,\"msg\":\"" + jsonEscWifi(String(errBuf[0] ? errBuf : "Lua 安装/编译失败")) + "\"}";
      server.send(400, "application/json; charset=utf-8", out);
    }
  });

  server.on("/api/lua/uninstall", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    String id = server.arg("id"); id.trim();
    char errBuf[160] = {0};
    bool ok = uninstallLuaApp(id, errBuf, sizeof(errBuf));
    if (ok) {
      playCue("back");
      server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
    } else {
      String out = "{\"ok\":false,\"msg\":\"" + jsonEscWifi(String(errBuf)) + "\"}";
      server.send(400, "application/json; charset=utf-8", out);
    }
  });

  server.on("/api/lua/open", HTTP_POST, []() {
#ifdef CYBER_BATTERY_ECO
    ecoTouchWiFi();
#endif
    int idx = openAppByIdCommon(server.arg("id"));
    if (idx < 0) {
      server.send(404, "application/json; charset=utf-8", "{\"ok\":false,\"msg\":\"应用未安装\"}");
      return;
    }
    server.send(200, "application/json; charset=utf-8", "{\"ok\":true}");
  });

  ArduinoOTA.setHostname(MDNS_HOST);
  ArduinoOTA.onStart([]() {
#ifdef CYBER_BATTERY_ECO
    ecoBoostForOTA();
#endif
    if (Update.isRunning()) Update.abort();
    ota_last_activity_ms = millis();
    ota_in_progress = true; ota_percent = 0; drawOTAScreen(0, "ARDUINO OTA...");
  });
  ArduinoOTA.onProgress([](unsigned int p, unsigned int t) {
    ota_last_activity_ms = millis();
    int pct = (t > 0) ? (p * 100 / t) : 0;
    if (pct - ota_percent >= 4 || pct == 100) { ota_percent = pct; drawOTAScreen(pct, "FLASHING..."); }
  });
  ArduinoOTA.onEnd([]() { drawOTAScreen(100, "REBOOTING..."); ota_in_progress = false; });
  ArduinoOTA.onError([](ota_error_t) { abortOTAState("ArduinoOTA error"); });

  if (wifi_enabled) {
    server.begin();
    ArduinoOTA.begin();
    wifi_stack_running = true;
  }
}

} // namespace HostRuntime
