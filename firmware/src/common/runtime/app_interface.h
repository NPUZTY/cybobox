#pragma once
/*
 * CyberAquarium Open App SDK · 应用开发接口契约 (Platform-Independent)
 * =====================================================================
 * 第三方开发者只需继承 SceneBase 并实现以下方法，即可接入 60FPS 全息主机：
 *   - void init()                                 // 场景初始化（PSRAM 懒加载时调用）
 *   - const char* step(const HostInput& in)       // 物理与动画步进，可返回音效 cue 名
 *   - void render(Canvas2D& ctx, const HostInput&)// 320x240 全息渲染（纯黑 #000000 底）
 *   - void onPrimary() / onSecondary() / onKnock()// 2敲/3敲/1敲 & SW 按键交互
 *   - 可选: onCommand / onLyricSync / saveState / loadState
 * 然后在主程序 APPS[] 中通过 HostRuntime::makeAppSlot<YourScene>(...) 注册即可！
 */

// ===== 传递给各场景应用的实时主机上下文 =====
struct HostInput {
  float dt = 0.033f;
  float uptimeSec = 0.0f;
  float pitchDeg = 0.0f;
  float rollDeg = 0.0f;
  float yawDeg = 0.0f;
  float motionEnergy = 0.0f;
  Holo3D::Quat quat = {1.0f, 0.0f, 0.0f, 0.0f};
  // 真实本地时间 (UTC+8)
  int year = 2026, month = 12, day = 11, wday = 5;
  int hour = 22, minute = 30, second = 0, msec = 0;
  double unixSec = 1797000000.0;
  bool mirror = false;
  bool muted = false;
  bool thumbnail = false;
};

// 公共场景基类（提供默认空回调，便于各场景按需覆盖）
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

namespace HostRuntime {

static constexpr int LCD_W = 320;
static constexpr int LCD_H = 240;
static constexpr float HOME_PREVIEW_SCALE = 0.54f;
static constexpr int ZOOM_PIVOT_X = 160;
static constexpr int ZOOM_PIVOT_Y = 114;

// 0x60: 标准正像(出厂默认!), 0x20: 左右水平镜像, 0xA0: 180°旋转翻转, 0xE0: 上下垂直镜像
static const uint8_t MADCTL_TABLE[4] = { 0x60, 0x20, 0xA0, 0xE0 };
static const char* const MADCTL_LABELS[4] = {
  "标准正像 (默认)",
  "左右水平镜像",
  "180° 旋转翻转",
  "上下垂直镜像"
};

static const char* const POWER_MODE_NAMES[3] = {
  "标准智能",
  "均衡省电",
  "超长续航"
};
static const char* const POWER_MODE_DESCS[3] = {
  "满血GDMA极速 · 80MHz刷屏",
  "35FPS省电 · 限亮60% · GDMA",
  "24FPS续航 · 限亮35% · 静止息屏"
};

enum NavState : uint8_t {
  NAV_HOME_CAROUSEL = 0,     // Level 0: 主桌面动态小图轮盘 (9款场景 + 系统设置卡)
  NAV_ZOOMING_IN = 1,        // 0.28s 动态小图平滑放大进入全屏
  NAV_IN_SCENE = 2,          // Level 1A: 全屏场景沉浸互动 (指尖1/2/3敲 + 3D体感，后倾两次退出)
  NAV_ZOOMING_OUT = 3,       // 0.26s 全屏场景平滑缩小回主桌面轮盘
  NAV_SETTINGS_CAROUSEL = 4, // Level 1B: 系统设置二级图标轮盘 (左右倾选卡片，前倾调节，后倾两次返回)
  NAV_SETTINGS_EDIT = 5      // Level 2: 单项设置调节态 (左右倾改值，前倾确认保存)
};

namespace detail {
template <typename T, typename = void>
struct HasOnCommand : std::false_type {};
template <typename T>
struct HasOnCommand<T, std::void_t<decltype(std::declval<T&>().onCommand("", ""))>> : std::true_type {};

template <typename T, typename = void>
struct HasOnLyricSync : std::false_type {};
template <typename T>
struct HasOnLyricSync<T, std::void_t<decltype(std::declval<T&>().onLyricSync("", "", "", "", "", "", 0.0f, true))>> : std::true_type {};

template <typename T, typename = void>
struct HasSaveState : std::false_type {};
template <typename T>
struct HasSaveState<T, std::void_t<decltype(std::declval<const T&>().saveState(static_cast<uint8_t*>(nullptr), size_t(0)))>> : std::true_type {};

template <typename T, typename = void>
struct HasLoadState : std::false_type {};
template <typename T>
struct HasLoadState<T, std::void_t<decltype(std::declval<T&>().loadState(static_cast<const uint8_t*>(nullptr), size_t(0)))>> : std::true_type {};

template <typename T, typename = void>
struct HasGetConfigJson : std::false_type {};
template <typename T>
struct HasGetConfigJson<T, std::void_t<decltype(std::declval<const T&>().getConfigJson(static_cast<char*>(nullptr), size_t(0)))>> : std::true_type {};

template <typename T, typename = void>
struct HasApplyConfig : std::false_type {};
template <typename T>
struct HasApplyConfig<T, std::void_t<decltype(std::declval<T&>().applyConfig("", "", static_cast<char*>(nullptr), size_t(0)))>> : std::true_type {};
} // namespace detail

// ===== 多应用共存描述槽位（PSRAM 按需懒加载，零静态 SRAM .bss 占用） =====
struct HostAppDesc {
  const char* id;
  const char* name;
  const char* shortName;
  const char* primaryTip;   // 2敲 / 单击SW 主互动提示
  const char* secondTip;    // 3敲 / 双击SW 子模式提示
  const char* knockTip;     // 1敲 轻互动彩蛋提示
  size_t sceneBytes;
  void* instance;
  void* (*createInPsram)();
  void (*destroyFn)(void*);
  void (*initFn)(void*);
  const char* (*stepFn)(void*, const HostInput&);
  void (*renderFn)(void*, CyberCanvas::Canvas2D&, const HostInput&);
  void (*onPrimaryFn)(void*);
  void (*onSecondaryFn)(void*);
  void (*onKnockFn)(void*);
  void (*onCommandFn)(void*, const char*, const char*);
  void (*onLyricSyncFn)(void*, const char*, const char*, const char*, const char*, const char*, const char*, float, bool);
  size_t (*saveStateFn)(const void*, uint8_t*, size_t);
  void (*loadStateFn)(void*, const uint8_t*, size_t);
  size_t (*getConfigJsonFn)(const void*, char*, size_t);
  bool (*applyConfigFn)(void*, const char*, const char*, char*, size_t);
};

template <typename SceneT>
HostAppDesc makeAppSlot(
    const char* id,
    const char* name,
    const char* shortName,
    const char* primaryTip,
    const char* secondTip,
    const char* knockTip) {
  HostAppDesc d{};
  d.id = id;
  d.name = name;
  d.shortName = shortName;
  d.primaryTip = primaryTip;
  d.secondTip = secondTip;
  d.knockTip = knockTip;
  d.sceneBytes = sizeof(SceneT);
  d.instance = nullptr;
  d.createInPsram = []() -> void* {
#ifdef ARDUINO
    void* mem = ps_malloc(sizeof(SceneT));
    if (!mem) mem = malloc(sizeof(SceneT));
#else
    void* mem = malloc(sizeof(SceneT));
#endif
    if (!mem) return nullptr;
    SceneT* obj = new (mem) SceneT();
    obj->init();
    return obj;
  };
  d.destroyFn = [](void* p) {
    if (!p) return;
    static_cast<SceneT*>(p)->~SceneT();
    free(p);
  };
  d.initFn = [](void* p) {
    if (p) static_cast<SceneT*>(p)->init();
  };
  d.stepFn = [](void* p, const HostInput& in) -> const char* {
    return p ? static_cast<SceneT*>(p)->step(in) : nullptr;
  };
  d.renderFn = [](void* p, CyberCanvas::Canvas2D& ctx, const HostInput& in) {
    if (p) static_cast<SceneT*>(p)->render(ctx, in);
  };
  d.onPrimaryFn = [](void* p) {
    if (p) static_cast<SceneT*>(p)->onPrimary();
  };
  d.onSecondaryFn = [](void* p) {
    if (p) static_cast<SceneT*>(p)->onSecondary();
  };
  d.onKnockFn = [](void* p) {
    if (p) static_cast<SceneT*>(p)->onKnock();
  };
  d.onCommandFn = [](void* p, const char* cmd, const char* val) {
    if (!p) return;
    if constexpr (detail::HasOnCommand<SceneT>::value) {
      static_cast<SceneT*>(p)->onCommand(cmd, val);
    }
  };
  d.onLyricSyncFn = [](void* p, const char* t, const char* a, const char* pr, const char* l0, const char* l1, const char* nx, float prog, bool pl) {
    if (!p) return;
    if constexpr (detail::HasOnLyricSync<SceneT>::value) {
      static_cast<SceneT*>(p)->onLyricSync(t, a, pr, l0, l1, nx, prog, pl);
    }
  };
  d.saveStateFn = [](const void* p, uint8_t* buf, size_t maxLen) -> size_t {
    if (!p || !buf || maxLen == 0) return 0;
    if constexpr (detail::HasSaveState<SceneT>::value) {
      return static_cast<const SceneT*>(p)->saveState(buf, maxLen);
    }
    return 0;
  };
  d.loadStateFn = [](void* p, const uint8_t* buf, size_t len) {
    if (!p || !buf || len == 0) return;
    if constexpr (detail::HasLoadState<SceneT>::value) {
      static_cast<SceneT*>(p)->loadState(buf, len);
    }
  };
  d.getConfigJsonFn = [](const void* p, char* buf, size_t maxLen) -> size_t {
    if (!p || !buf || maxLen == 0) return 0;
    if constexpr (detail::HasGetConfigJson<SceneT>::value) {
      return static_cast<const SceneT*>(p)->getConfigJson(buf, maxLen);
    }
    return 0;
  };
  d.applyConfigFn = [](void* p, const char* action, const char* payload, char* errBuf, size_t errMax) -> bool {
    if (!p) return false;
    if constexpr (detail::HasApplyConfig<SceneT>::value) {
      return static_cast<SceneT*>(p)->applyConfig(action, payload, errBuf, errMax);
    }
    if (errBuf && errMax > 0) snprintf(errBuf, errMax, "not supported");
    return false;
  };
  return d;
}

inline void applyDefaultTipsForId(HostAppDesc& d) {
  if (!d.id) return;
  if (strcmp(d.id, "aquarium") == 0) {
    d.shortName = "赛博鱼缸"; d.primaryTip = "投喂 / 使用工具"; d.secondTip = "切换工具"; d.knockTip = "轻敲惊鱼/水草吐泡";
  } else if (strcmp(d.id, "nixie") == 0) {
    d.shortName = "辉光管时钟"; d.primaryTip = "报时闪烁 / 整点特效"; d.secondTip = "切换显示页"; d.knockTip = "轻敲电弧脉冲";
  } else if (strcmp(d.id, "bikini") == 0) {
    d.shortName = "比奇堡"; d.primaryTip = "发射水母网 / 吹泡泡"; d.secondTip = "切换角色焦点"; d.knockTip = "轻敲惊起水母群";
  } else if (strcmp(d.id, "flora") == 0) {
    d.shortName = "赛博养花"; d.primaryTip = "浇水滋养 / 催花绽放"; d.secondTip = "切换奇异植物"; d.knockTip = "轻敲昼夜荧光";
  } else if (strcmp(d.id, "aerospace") == 0) {
    d.shortName = "中国航天"; d.primaryTip = "加力点火 / 姿态机动"; d.secondTip = "切换航天器/歼20/歼35"; d.knockTip = "展开机构 / 战机翼展";
  } else if (strcmp(d.id, "cat") == 0) {
    d.shortName = "Q版萌猫"; d.primaryTip = "逗猫互动 / 抚摸呼噜"; d.secondTip = "切换猫咪动作"; d.knockTip = "轻敲猫咪惊喜";
  } else if (strcmp(d.id, "seasons") == 0) {
    d.shortName = "四季壁纸"; d.primaryTip = "触发节气粒子特效"; d.secondTip = "切换春夏秋冬"; d.knockTip = "轻敲风吹落英";
  } else if (strcmp(d.id, "lyric") == 0) {
    d.shortName = "网易云歌词"; d.primaryTip = "播放 / 暂停律动"; d.secondTip = "切换歌词/频谱样式"; d.knockTip = "轻敲律动波纹";
  } else if (strcmp(d.id, "galaxy") == 0) {
    d.shortName = "宇宙星云"; d.primaryTip = "超新星爆发 / 跃迁"; d.secondTip = "切换深空星云"; d.knockTip = "轻敲引力涟漪";
  } else if (strcmp(d.id, "fireworks") == 0) {
    d.shortName = "赛博烟花"; d.primaryTip = "启停烟花秀"; d.secondTip = "直达齐放高潮"; d.knockTip = "轻敲加放礼花";
  } else if (strcmp(d.id, "wind") == 0) {
    d.shortName = "汽车风洞"; d.primaryTip = "风洞气流开关"; d.secondTip = "切换超跑/越野/F1"; d.knockTip = "启停烟流可视化";
  } else if (strcmp(d.id, "album") == 0) {
    d.shortName = "全息相册"; d.primaryTip = "下一张照片"; d.secondTip = "切换相框样式"; d.knockTip = "启停自动轮播";
  } else if (strcmp(d.id, "todo") == 0) {
    d.shortName = "今日事项"; d.primaryTip = "勾选/取消待办"; d.secondTip = "切换全部/未完成"; d.knockTip = "跳至下条未完成";
  } else if (strcmp(d.id, "xmas") == 0) {
    d.shortName = "圣诞树"; d.primaryTip = "召唤圣诞老人驯鹿"; d.secondTip = "切换圣诞光带配色"; d.knockTip = "触发星光螺旋波浪";
  }
}


} // namespace HostRuntime
