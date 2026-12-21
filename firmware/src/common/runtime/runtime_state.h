#pragma once
/*
 * CyberAquarium Runtime · 硬件引脚定义与全局运行时状态 (ESP32-S3)
 */

namespace HostRuntime {

// ===== 主机 R2.1 / R2.2 硬件引脚 =====
static constexpr int PIN_I2C_SDA   = 8;
static constexpr int PIN_I2C_SCL   = 18;
static constexpr int PIN_IMU_INT   = 17;
static constexpr int PIN_AUDIO_PWM = 6;
static constexpr int PIN_AMP_SD    = 13;
static constexpr int PIN_USER_SW   = 7;
static constexpr int PIN_LCD_DC    = 9;
static constexpr int PIN_LCD_CS    = 10;
static constexpr int PIN_LCD_MOSI  = 11;
static constexpr int PIN_LCD_SCK   = 12;
static constexpr int PIN_LCD_RST   = 14;
static constexpr int PIN_LCD_TE    = 15;
static constexpr int PIN_BL_PWM    = 21;
static constexpr int PIN_BAT_ADC   = 4;   // 主机 R2.2: BAT+ 经 R24/R25 (100k+100k) 1:1 分压
static constexpr int PIN_VBUS_DET  = 5;   // 主机 R2.2: VBUS 经 R22/R23 (100k+100k) 1:1 分压

static constexpr uint8_t MPU6050_ADDR = 0x68;

static const char* AP_SSID   = "cybobox";
static const char* AP_PASS   = "12345678";
static const char* MDNS_HOST = "cyber-aquarium";

#ifndef CYBER_LCD_SPI_HZ
#define CYBER_LCD_SPI_HZ 80000000
#endif

static constexpr int    LCD_DMA_LINES       = 24; // 240 / 24 = 10 条带乒乓 GDMA
static constexpr size_t LCD_DMA_CHUNK_BYTES = LCD_W * LCD_DMA_LINES * sizeof(uint16_t); // 15360 B

uint16_t* work_fb = nullptr;     // 小端原生 RGB565 (优先内部高速 SRAM)
uint16_t* spi_fb  = nullptr;     // 帧快照 RGB565 (PSRAM，供 Core 0 异步 GDMA 推屏)
uint16_t* dma_buf[2] = {nullptr, nullptr}; // 双块内部 SRAM DMA 乒乓条带缓冲 (共 30KB)
uint8_t*  cov_buf = nullptr;     // 抗锯齿覆盖缓冲 (优先内部 SRAM / PSRAM)
uint8_t*  clp_buf = nullptr;     // 8层裁剪蒙版缓冲 (PSRAM)

CyberCanvas::Canvas2D canvas;
spi_device_handle_t lcd_cmd_dev = nullptr; // 26MHz 安全命令通道 (初始化/旋转/休眠/窗口命令，100% 稳不丢命令)
spi_device_handle_t lcd_spi_dev = nullptr; // 80MHz 高速 GDMA 像素通道
bool lcd_dma_ready = false;
volatile float stat_spi_ms = 0.0f;
float stat_render_ms = 0.0f;
float current_fps = 30.0f;
bool usb_host_connected = false;
uint32_t last_usb_check_ms = 0;
bool battery_valid = false;        // 是否读到有效锂电池分压 (主机 R2.2)
bool battery_charging = false;     // USB VBUS 在线或原生 USB 连接
uint8_t battery_pct = 100;         // 滤波后电量百分比 0..100
float battery_volts = 0.0f;        // 滤波后电池电压 (V)
uint32_t last_bat_check_ms = 0;
WebServer server(80);
Preferences prefs;

// ===== 运行时导航层级、多应用与硬件设置状态 =====
volatile int app_mode = 0;                   // 0 = 全息主界面/场景, 1 = 硬件详情页 HUD (Core 0/1 共享)
volatile NavState nav_state = NAV_HOME_CAROUSEL; // 开机默认展示全息动态预览主轮盘 (Core 0/1 共享)
int home_sel_idx = 0;                        // 0..g_app_count (g_app_count 为「系统设置」卡)
int settings_card_idx = 0;                   // 0:亮度, 1:Wi-Fi, 2:省电, 3:交互音效
float zoom_t = 0.0f;                         // 0.0 (0.54x 缩略卡) <-> 1.0 (1.00x 全屏)

// ===== 异步防抖 NVS/FFat 持久化脏标记（交互当下绝不写 Flash，零双核卡顿！） =====
bool     nvs_prefs_dirty = false;
uint32_t nvs_prefs_dirty_ms = 0;
uint32_t nvs_app_dirty_mask = 0;
uint32_t nvs_app_dirty_ms = 0;

uint8_t lcd_madctl_idx = 0;                  // 出厂默认 0 = 0x60 (标准正像显示!)
uint8_t lcd_brightness = 80;                 // 用户设定亮度 10..100%
uint8_t power_save_mode = 0;                 // 0:标准满帧, 1:均衡省电, 2:超长续航
bool wifi_enabled = true;                    // NVS 持久化 Wi-Fi 开关
bool pending_wifi_enabled = true;            // 设置编辑态下的待确认 Wi-Fi 状态
bool wifi_stack_running = false;
bool mirror_mode = false;
bool audio_muted = true; // 开机默认静音模式
uint8_t audio_volume = 60; // 音效音量 0..100%（默认 60% 标准档位，10% 步进）
bool dnd_enabled = false; // 勿扰模式（开启后自动静音，取消后恢复）
bool auto_sleep_enabled = false; // 默认常亮不熄屏；开启后无操作 30 秒自动熄屏
bool idle_dimmed = false;
bool panel_sleeping = false;
uint32_t last_user_activity_ms = 0;
float boot_ip_banner_timer = 4.2f;
float ap_banner_timer = 0.0f;
BootSplash g_boot_splash;

bool ffat_ready = false;                         // FFat 文件分区挂载状态（供 Lua 动态应用商店、电子相册与今日事项持久化）
static constexpr int MAX_TOTAL_APPS        = 24; // 14 款原生 C++ 旗舰应用 + 最多 10 款动态安装的 Lua 全息应用
static constexpr int MAX_ENABLED_APPS_HARD = 24; // 主桌面最多支持同时挂载 24 个应用
HostAppDesc g_app_storage[MAX_TOTAL_APPS];
HostAppDesc* g_builtin_backup = nullptr;
HostAppDesc* g_apps = nullptr;
int g_builtin_app_count = 0;
int g_app_count = 0;
int active_app_idx = 0;                          // 当前运行应用在 g_apps 中的真实下标
uint8_t max_enabled_apps = MAX_ENABLED_APPS_HARD;// 动态桌面容量上限
uint8_t enabled_apps[MAX_ENABLED_APPS_HARD] = {0};
int enabled_app_count = 0;                       // 当前已启用并展示在主轮盘上的应用数

// ===== 辉光管时钟 · 天气与温湿度 NVS 记忆 + 联网自动同步 (双核线程安全定长缓冲) =====
portMUX_TYPE g_weatherMux = portMUX_INITIALIZER_UNLOCKED;
char   g_weather_city[48] = {0};
float  g_weather_lat = 0.0f;
float  g_weather_lon = 0.0f;
bool   g_weather_has_coords = false;
char   g_weather_cond[16] = "sunny";
int    g_weather_temp = 22;
int    g_weather_hum  = 58;
bool   g_weather_valid = false;
bool   g_weather_boot_synced = false;
volatile bool g_weather_save_pending = false;
uint32_t g_weather_last_sync_ms = 0;
volatile uint32_t g_weather_rev = 0;
void triggerWeatherSyncAsync();

// ===== 全局实时歌词同步快照缓存 (PSRAM 按需懒分配，零内部 DRAM .bss 占用，供 Lua sys.lyric() 随时读取) =====
struct LyricSyncSnapshot {
  bool synced = false;
  bool playing = true;
  float progress = 0.0f;
  uint32_t updatedMs = 0;
  char title[96] = {0};
  char artist[80] = {0};
  char prev[128] = {0};
  char line0[128] = {0};
  char line1[128] = {0};
  char next[128] = {0};
};
LyricSyncSnapshot* g_lyric_snap = nullptr;

inline void updateGlobalLyricSnapshot(const char* t, const char* a, const char* pr,
                                      const char* l0, const char* l1, const char* nx,
                                      float prog, bool pl) {
  if (!g_lyric_snap) {
    g_lyric_snap = (LyricSyncSnapshot*)ps_malloc(sizeof(LyricSyncSnapshot));
    if (!g_lyric_snap) g_lyric_snap = (LyricSyncSnapshot*)malloc(sizeof(LyricSyncSnapshot));
    if (!g_lyric_snap) return;
    memset(g_lyric_snap, 0, sizeof(LyricSyncSnapshot));
  }
  auto cp = [](char* dst, size_t cap, const char* src) {
    if (!src) { dst[0] = '\0'; return; }
    strncpy(dst, src, cap - 1);
    dst[cap - 1] = '\0';
  };
  cp(g_lyric_snap->title,  sizeof(g_lyric_snap->title),  t);
  cp(g_lyric_snap->artist, sizeof(g_lyric_snap->artist), a);
  cp(g_lyric_snap->prev,   sizeof(g_lyric_snap->prev),   pr);
  cp(g_lyric_snap->line0,  sizeof(g_lyric_snap->line0),  l0);
  cp(g_lyric_snap->line1,  sizeof(g_lyric_snap->line1),  l1);
  cp(g_lyric_snap->next,   sizeof(g_lyric_snap->next),   nx);
  g_lyric_snap->progress  = prog;
  g_lyric_snap->playing   = pl;
  g_lyric_snap->updatedMs = millis();
  g_lyric_snap->synced    = true;
}

char toast_text[96] = {0};
float toast_timer = 0.0f;
float toast_duration = 1.1f;

// ===== 本地时钟同步与掉电时间基准记忆 (NVS) =====
bool time_synced = false;
double fallback_epoch_base = 1797000000.0; // 出厂兜底基准，开机后由 NVS 最近同步时间覆盖
time_t last_saved_epoch_s = 0;

inline void loadSyncedEpochFromNvs() {
  prefs.begin("disp", true);
  uint32_t savedSec = prefs.getULong("epoch_s", 0);
  prefs.end();
  if (savedSec > 1700000000UL) {
    fallback_epoch_base = (double)savedSec;
    last_saved_epoch_s = (time_t)savedSec;
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    if (tv.tv_sec < 1700000000) {
      tv.tv_sec = (time_t)savedSec;
      tv.tv_usec = 0;
      settimeofday(&tv, nullptr);
    }
  }
}

inline void saveSyncedEpochToNvs(time_t sec, bool forceWrite = false) {
  if (sec <= 1700000000) return;
  fallback_epoch_base = (double)sec - millis() * 0.001;
  if (!forceWrite && last_saved_epoch_s > 0 && llabs((long long)sec - (long long)last_saved_epoch_s) < 300LL) {
    return;
  }
  last_saved_epoch_s = sec;
  prefs.begin("disp", false);
  prefs.putULong("epoch_s", (uint32_t)sec);
  prefs.end();
}

inline void fillTime(HostInput& in) {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  double nowUnix = (double)tv.tv_sec + (double)tv.tv_usec * 1e-6;
  if (tv.tv_sec < 1700000000) {
    nowUnix = fallback_epoch_base + millis() * 0.001;
  }
  in.unixSec = nowUnix;
  time_t sec = (time_t)nowUnix;
  struct tm tminfo;
  localtime_r(&sec, &tminfo);
  in.year   = tminfo.tm_year + 1900;
  in.month  = tminfo.tm_mon + 1;
  in.day    = tminfo.tm_mday;
  in.wday   = tminfo.tm_wday;
  in.hour   = tminfo.tm_hour;
  in.minute = tminfo.tm_min;
  in.second = tminfo.tm_sec;
  in.msec   = (int)((nowUnix - floor(nowUnix)) * 1000.0);
}

void showToast(const char* text, float durationSec = 1.1f) {
  (void)text;
  (void)durationSec;
}

void showAppActionToast(const HostAppDesc* app, const char* tip) {
  if (!app || !tip || !*tip) return;
  char buf[96];
  snprintf(buf, sizeof(buf), "%s · %s", app->shortName ? app->shortName : app->name, tip);
  showToast(buf, 1.15f);
}


} // namespace HostRuntime
