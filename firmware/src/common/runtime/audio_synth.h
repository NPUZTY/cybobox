#pragma once
/*
 * CyberAquarium Runtime · ESP32-S3 原生 I2S PDM 1-Line DAC 全套模拟环境音与拟真交互音效引擎
 *
 * 硬件链路:
 *   ESP32-S3 I2S0 PDM-TX (6.144MHz 1-bit Σ-Δ 硬件调制, GPIO6 单线直出)
 *   -> 板载二阶 RC 低通滤波 (R42 47k/C43 2.2nF + R43 6.8k/C44 3.3nF)
 *   -> 隔直电容 (C45/C46 470nF) -> PAM8302A D 类模拟功放 (U14) -> 1810 8Ω 1W 喇叭
 *
 * 核心设计:
 *   - 16kHz 16-bit PCM 实时程序化模拟声景（零循环接缝、低内存、不占 Flash、不拖累 3D 渲染与 200Hz IMU）
 *   - 轻柔低音量软限幅输出（峰值电流 <60mA，彻底消除 SYS_RAW 压降与屏幕闪烁）
 *   - 11 款全息场景专属环境音无缝淡入淡出 + 叠加多声部拟真交互音效
 */

#include "audio_samples_progmem.h"

namespace HostRuntime {

// ===== 场景环境音枚举 =====
enum AmbientSceneId : uint8_t {
  AMB_NONE = 0,
  AMB_HOME,
  AMB_AQUARIUM,
  AMB_BIKINI,
  AMB_FLORA,
  AMB_NIXIE,
  AMB_CAT,
  AMB_SEASONS,
  AMB_AEROSPACE,
  AMB_GALAXY,
  AMB_FIREWORKS,
  AMB_WIND,
  AMB_LYRIC
};

static constexpr uint32_t AUDIO_SR = 16000u;
static constexpr size_t   AUDIO_FRAME_SAMPLES = 256u; // 16ms / 帧
static constexpr uint32_t FEED_CUE_COOLDOWN_MS = 220u;

// 音量上限精准提升 1.5× (+3.5dB，避免 2× 造成破音或低电压降闪屏)：
// 线性区总增益: (2.45 * 30000) / (1.90 * 25800) = 1.499x；Lua 合成音: (2.21 * 30000) / (1.71 * 25800) = 1.503x
static constexpr float MASTER_AMBIENT_GAIN = 0.0f;    // 关闭常驻底噪
static constexpr float MASTER_SAMPLE_GAIN  = 2.45f;   // 1.90 * 1.290 -> 配合 PCM_SCALE 提升至精准 1.5×
static constexpr float MASTER_SFX_GAIN     = 2.21f;   // 1.71 * 1.290 -> Lua 合成音同步对齐 1.5×
static constexpr float MASTER_PCM_SCALE    = 30000.0f;// 留足余量配合软限幅零削顶失真

// 供 IMU 敲击防误触使用的全局标志（区分功放开关瞬态 POP 与持续发声态，持续烟花声中依然可随时敲击交互！）
volatile bool ampActive = false;
volatile uint32_t audio_last_active_ms = 0;
volatile uint32_t audio_amp_switch_ms = 0;
volatile uint32_t joy_last_action_ms = 0;

// 跨任务共享控制态
volatile uint8_t  g_targetAmbientScene = AMB_HOME;
volatile bool     g_audioPauseReq = false;
volatile bool     g_audioHardFlushReq = false;
volatile int      g_audioInitErr = 0;
volatile uint32_t g_audioFramesWritten = 0;
volatile uint32_t g_audioCueCount = 0;
volatile uint16_t g_audioHoldFrames = 0;
char g_audioLastCue[20] = "none";
static uint32_t   g_lastFeedCueMs = 0;

// ===== 真实 PROGMEM μ-law 录音采样声部池（带防叠加声部分组：烟花升空/爆炸绝不叠加爆音，退出立停） =====
enum SampleVoiceGroup : uint8_t {
  SGRP_NONE     = 0,
  SGRP_FW_RISE  = 1, // 烟花升空呼啸总线：新升空声平滑接替旧升空声，绝不五发齐叠刺耳
  SGRP_FW_BURST = 2, // 烟花绽放与流苏沙沙总线：旧尾音自动闪避压低，总线硬限幅不叠加响度
  SGRP_SOLO     = 3  // 长独奏总线（如章鱼哥 5 秒黑管独奏，重复三击平滑重头吹奏不重影）
};

struct SampleVoice {
  bool             active;
  uint32_t         gen;
  const uint8_t*   data;
  uint32_t         len;
  uint64_t         posQ16;
  uint32_t         rateQ16;
  float            gain;
  float            duckTarget;
  SampleVoiceGroup group;
};

static constexpr int MAX_SAMPLE_VOICES = 8;
static SampleVoice g_sampleVoices[MAX_SAMPLE_VOICES];
static uint32_t g_sampleGenCounter = 0;

// ===== 交互 SFX 多声部池（16 个并发声部：谐波正弦 / 三角 / 带通低通噪声 / 烟花升空长哨 / 流苏金沙持续沙沙声） =====
enum SfxWaveType : uint8_t {
  SFX_SINE = 0,
  SFX_TRI,
  SFX_NOISE_BP,
  SFX_NOISE_LP,
  SFX_WHISTLE,
  SFX_RUSTLE
};

struct SfxVoice {
  bool        active;
  uint32_t    gen;
  SfxWaveType wave;
  uint32_t    delaySamples;
  uint32_t    elapsed;
  uint32_t    durSamples;
  uint32_t    attackSamples;
  float       f0;
  float       f1;
  float       amp;
  float       decayRate;
  float       phase;
  float       lp1;
  float       lp2;
  float       bpState;
};

static constexpr int MAX_SFX_VOICES = 16;
static SfxVoice g_sfxVoices[MAX_SFX_VOICES];
static uint32_t g_sfxGenCounter = 0;
static portMUX_TYPE g_audioMux = portMUX_INITIALIZER_UNLOCKED;

static i2s_chan_handle_t g_pdmTxChan = nullptr;
static TaskHandle_t g_audioTaskHandle = nullptr;
static bool g_audioEngineStarted = false;

// ===== 轻量极速 DSP 工具（无 malloc，纯定点/单精度，单帧 <0.4ms） =====
struct AudioRng {
  uint32_t s = 0x9E3779B9u;
  inline uint32_t nextU32() {
    uint32_t x = s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s = x;
    return x;
  }
  inline float nextSigned() {
    // [-1.0, 1.0]
    return ((int32_t)(nextU32() >> 8) - 8388608) * (1.0f / 8388608.0f);
  }
  inline float next01() {
    return (float)(nextU32() >> 8) * (1.0f / 16777216.0f);
  }
};

// 256 点正弦查找表（线性插值，比 sinf 快 10 倍，谐波失真 <-65dB）
static float g_sinLut[257];
static bool  g_sinLutInit = false;

static inline void initSinLut() {
  if (g_sinLutInit) return;
  for (int i = 0; i <= 256; i++) {
    g_sinLut[i] = sinf((float)i * (6.28318530718f / 256.0f));
  }
  g_sinLutInit = true;
}

static inline float fastSin(float phase01) {
  phase01 -= floorf(phase01);
  float idx = phase01 * 256.0f;
  int i0 = (int)idx;
  float frac = idx - (float)i0;
  return g_sinLut[i0] + (g_sinLut[i0 + 1] - g_sinLut[i0]) * frac;
}

static inline float fastSoftClip(float x) {
  // 三次 Pade 逼近 tanh(x)：中小信号保持高线性度不压扁音量，大信号平滑渐近 ±1.0 零削顶失真
  if (x >= 3.0f) return 1.0f;
  if (x <= -3.0f) return -1.0f;
  float x2 = x * x;
  return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}

// 一阶粉红噪声近似滤波器（Paul Kellet 3 阶精简版）
struct PinkNoise {
  float b0 = 0.0f, b1 = 0.0f, b2 = 0.0f;
  inline float process(float white) {
    b0 = 0.99765f * b0 + white * 0.0990460f;
    b1 = 0.96300f * b1 + white * 0.2965164f;
    b2 = 0.57000f * b2 + white * 1.0526913f;
    return (b0 + b1 + b2 + white * 0.1848f) * 0.22f;
  }
};

// 简易二阶状态变量滤波器（SVF：同时提供低通/带通，极低算力且调频无爆音）
struct SimpleSVF {
  float lp = 0.0f;
  float bp = 0.0f;
  inline void process(float in, float fNorm, float damp, float& outLp, float& outBp) {
    float hp = in - lp - damp * bp;
    bp += fNorm * hp;
    lp += fNorm * bp;
    outLp = lp;
    outBp = bp;
  }
};

// ===== 随机微事件槽（气泡 / 水滴 / 风铃 / 雷达 / 机械滴答 / 黑胶噼啪 / 烟花远响） =====
struct AmbientMicroEvent {
  bool  active = false;
  uint8_t kind = 0; // 0=bubble, 1=drop/chime, 2=tick, 3=crackle, 4=rumble
  float phase = 0.0f;
  float f0 = 400.0f;
  float f1 = 700.0f;
  float amp = 0.0f;
  uint32_t elapsed = 0;
  uint32_t dur = 1600;
  float lp = 0.0f;
};

struct AmbientState {
  AudioRng rng;
  PinkNoise pink;
  SimpleSVF svf1;
  SimpleSVF svf2;
  float brown = 0.0f;
  float lfo1 = 0.0f;
  float lfo2 = 0.0f;
  float osc1 = 0.0f;
  float osc2 = 0.0f;
  float osc3 = 0.0f;
  float osc4 = 0.0f;
  uint32_t sampleClock = 0;
  uint32_t nextEventSample = 4000;
  uint32_t nextEvent2Sample = 12000;
  uint8_t chordStep = 0;
  uint8_t tickToggle = 0;
  AmbientMicroEvent ev[4];

  void spawnEvent(uint8_t kind, float f0, float f1, float amp, uint32_t durSamples) {
    int slot = -1;
    for (int i = 0; i < 4; i++) {
      if (!ev[i].active) { slot = i; break; }
    }
    if (slot < 0) slot = 0;
    ev[slot].active = true;
    ev[slot].kind = kind;
    ev[slot].phase = 0.0f;
    ev[slot].f0 = f0;
    ev[slot].f1 = f1;
    ev[slot].amp = amp;
    ev[slot].elapsed = 0;
    ev[slot].dur = (durSamples < 64u) ? 64u : durSamples;
    ev[slot].lp = 0.0f;
  }

  float renderEvents(float white) {
    float sum = 0.0f;
    for (int i = 0; i < 4; i++) {
      AmbientMicroEvent& e = ev[i];
      if (!e.active) continue;
      float p = (float)e.elapsed / (float)e.dur;
      if (p >= 1.0f) {
        e.active = false;
        continue;
      }
      e.elapsed++;
      float out = 0.0f;
      if (e.kind == 0) {
        // 拟真水下气泡：指数上滑正弦 + 柔和包络
        float env = (p < 0.14f) ? (p / 0.14f) : expf(-(p - 0.14f) * 4.5f);
        float freq = e.f0 + (e.f1 - e.f0) * (p * p);
        e.phase += freq * (1.0f / (float)AUDIO_SR);
        out = fastSin(e.phase) * env * e.amp;
      } else if (e.kind == 1) {
        // 晶莹水滴 / 风铃 / 雷达泛音：纯净正弦 + 自然指数余韵
        float env = (p < 0.02f) ? (p / 0.02f) : expf(-(p - 0.02f) * 5.2f);
        float freq = e.f0 + (e.f1 - e.f0) * p;
        e.phase += freq * (1.0f / (float)AUDIO_SR);
        out = (fastSin(e.phase) * 0.78f + fastSin(e.phase * 2.0f) * 0.22f) * env * e.amp;
      } else if (e.kind == 2) {
        // 机械辉光钟滴答：极短木质/金属阻尼脉冲
        float env = expf(-p * 11.0f);
        e.phase += e.f0 * (1.0f / (float)AUDIO_SR);
        out = (fastSin(e.phase) * 0.65f + white * 0.35f) * env * e.amp;
      } else if (e.kind == 3) {
        // 黑胶微弱噼啪 / 烟花星火尾音
        float env = expf(-p * 9.0f);
        e.lp += 0.35f * (white - e.lp);
        out = (white - e.lp) * env * e.amp;
      } else if (e.kind == 4) {
        // 远方礼花低沉回响
        float env = (p < 0.06f) ? (p / 0.06f) : expf(-(p - 0.06f) * 4.2f);
        e.lp += 0.045f * (white - e.lp);
        out = e.lp * env * e.amp * 2.4f;
      }
      sum += out;
    }
    return sum;
  }

  float sampleScene(AmbientSceneId scene) {
    sampleClock++;
    float white = rng.nextSigned();
    float pinkVal = pink.process(white);
    brown = brown * 0.985f + white * 0.032f;

    lfo1 += 0.11f / (float)AUDIO_SR;
    if (lfo1 >= 1.0f) lfo1 -= 1.0f;
    lfo2 += 0.23f / (float)AUDIO_SR;
    if (lfo2 >= 1.0f) lfo2 -= 1.0f;
    float breathe1 = 0.5f + 0.5f * fastSin(lfo1);
    float breathe2 = 0.5f + 0.5f * fastSin(lfo2);

    float lp1 = 0.0f, bp1 = 0.0f, lp2 = 0.0f, bp2 = 0.0f;
    float out = 0.0f;

    switch (scene) {
      case AMB_AQUARIUM: {
        // 赛博鱼缸：深海温暖水流低鸣 + 气石自然上升气泡群 + 偶发水面微漾
        float cut = 0.055f + 0.045f * breathe1;
        svf1.process(pinkVal * 0.85f + brown * 0.55f, cut, 0.85f, lp1, bp1);
        out = lp1 * 0.65f + bp1 * 0.25f;
        if (sampleClock >= nextEventSample) {
          float fBase = 240.0f + rng.next01() * 260.0f;
          float fTop  = fBase * (1.65f + rng.next01() * 0.65f);
          uint32_t dur = (uint32_t)(AUDIO_SR * (0.045f + rng.next01() * 0.065f));
          spawnEvent(0, fBase, fTop, 0.24f + rng.next01() * 0.16f, dur);
          // 偶尔连冒 2~3 个小气泡
          bool burst = (rng.next01() < 0.42f);
          nextEventSample = sampleClock + (uint32_t)(AUDIO_SR * (burst ? (0.09f + rng.next01() * 0.14f) : (0.35f + rng.next01() * 0.85f)));
        }
        out += renderEvents(white);
        break;
      }

      case AMB_BIKINI: {
        // 比奇堡：阳光浅海珊瑚礁水流 + 活泼连珠泡泡 + 轻柔热带海浪
        float cut = 0.085f + 0.065f * breathe2;
        svf1.process(pinkVal, cut, 0.72f, lp1, bp1);
        out = lp1 * 0.48f + bp1 * 0.34f;
        if (sampleClock >= nextEventSample) {
          float fBase = 320.0f + rng.next01() * 340.0f;
          uint32_t dur = (uint32_t)(AUDIO_SR * (0.040f + rng.next01() * 0.055f));
          spawnEvent(0, fBase, fBase * 1.95f, 0.26f + rng.next01() * 0.15f, dur);
          bool burst = (rng.next01() < 0.55f);
          nextEventSample = sampleClock + (uint32_t)(AUDIO_SR * (burst ? (0.07f + rng.next01() * 0.11f) : (0.28f + rng.next01() * 0.65f)));
        }
        out += renderEvents(white);
        break;
      }

      case AMB_FLORA: {
        // 赛博养花：生态箱细雨微雾 + 叶片清脆滴露 + 偶发疗愈风铃
        float cut = 0.22f + 0.10f * breathe1;
        svf1.process(pinkVal, cut, 0.90f, lp1, bp1);
        out = bp1 * 0.52f + lp1 * 0.22f;
        if (sampleClock >= nextEventSample) {
          // 叶片露珠滴落
          float f0 = 620.0f + rng.next01() * 380.0f;
          spawnEvent(0, f0, f0 * 1.45f, 0.18f + rng.next01() * 0.12f, (uint32_t)(AUDIO_SR * 0.045f));
          nextEventSample = sampleClock + (uint32_t)(AUDIO_SR * (0.55f + rng.next01() * 1.35f));
        }
        if (sampleClock >= nextEvent2Sample) {
          // 五声音阶柔和风铃
          static const float PENTA[5] = { 523.25f, 587.33f, 659.25f, 783.99f, 880.00f };
          float f = PENTA[rng.nextU32() % 5u];
          spawnEvent(1, f, f, 0.14f, (uint32_t)(AUDIO_SR * 0.75f));
          nextEvent2Sample = sampleClock + (uint32_t)(AUDIO_SR * (2.6f + rng.next01() * 3.4f));
        }
        out += renderEvents(white);
        break;
      }

      case AMB_NIXIE: {
        // 辉光管时钟：温暖电子管极微弱底嗡 + 精准 1Hz 机械擒纵滴答声
        osc1 += 100.0f / (float)AUDIO_SR; if (osc1 >= 1.0f) osc1 -= 1.0f;
        osc2 += 200.0f / (float)AUDIO_SR; if (osc2 >= 1.0f) osc2 -= 1.0f;
        out = (fastSin(osc1) * 0.07f + fastSin(osc2) * 0.03f) + brown * 0.08f;
        if (sampleClock >= nextEventSample) {
          tickToggle ^= 1u;
          float fTick = tickToggle ? 1180.0f : 920.0f;
          spawnEvent(2, fTick, fTick, 0.30f, (uint32_t)(AUDIO_SR * 0.018f));
          nextEventSample = sampleClock + AUDIO_SR; // 严格 1.000 秒一响
        }
        out += renderEvents(white);
        break;
      }

      case AMB_CAT: {
        // Q版萌猫：真实呼噜声（~25Hz 喉部震颤 + 3.2 秒自然呼吸起伏）
        osc1 += 25.5f / (float)AUDIO_SR; if (osc1 >= 1.0f) osc1 -= 1.0f;
        osc2 += 51.0f / (float)AUDIO_SR; if (osc2 >= 1.0f) osc2 -= 1.0f;
        osc3 += 0.31f / (float)AUDIO_SR; if (osc3 >= 1.0f) osc3 -= 1.0f; // 呼吸节拍 ~3.2s
        float breathCycle = fastSin(osc3);
        float purrEnv = (breathCycle > -0.15f) ? (0.35f + 0.65f * fmaxf(0.0f, breathCycle)) : 0.14f;
        float rumble = (0.55f + 0.45f * fastSin(osc1)) * (0.65f * fastSin(osc2) + 0.35f * pinkVal);
        svf1.process(rumble, 0.095f + 0.03f * purrEnv, 0.70f, lp1, bp1);
        out = (lp1 * 0.72f + bp1 * 0.28f) * purrEnv * 0.85f;
        break;
      }

      case AMB_SEASONS: {
        // 四季壁纸：山谷微风拂过树叶 + 悠远五声风铃
        float cut = 0.09f + 0.14f * breathe1 * breathe2;
        svf1.process(pinkVal, cut, 0.55f, lp1, bp1);
        svf2.process(pinkVal, 0.32f, 0.90f, lp2, bp2);
        out = bp1 * 0.55f + lp1 * 0.25f + bp2 * (0.14f * breathe2);
        if (sampleClock >= nextEventSample) {
          static const float CHIME[6] = { 523.25f, 587.33f, 659.25f, 783.99f, 880.00f, 1046.5f };
          float f = CHIME[rng.nextU32() % 6u];
          spawnEvent(1, f, f, 0.16f + rng.next01() * 0.07f, (uint32_t)(AUDIO_SR * (0.75f + rng.next01() * 0.55f)));
          nextEventSample = sampleClock + (uint32_t)(AUDIO_SR * (1.8f + rng.next01() * 2.8f));
        }
        out += renderEvents(white);
        break;
      }

      case AMB_AEROSPACE: {
        // 中国航天：轨道舱柔和低频涡轮/循环风声 + 偶尔深空遥测雷达滴声
        osc1 += 92.0f / (float)AUDIO_SR;  if (osc1 >= 1.0f) osc1 -= 1.0f;
        osc2 += 138.0f / (float)AUDIO_SR; if (osc2 >= 1.0f) osc2 -= 1.0f;
        svf1.process(pinkVal * 0.7f + brown * 0.6f, 0.06f + 0.025f * breathe1, 0.80f, lp1, bp1);
        out = lp1 * 0.60f + (fastSin(osc1) * 0.10f + fastSin(osc2) * 0.06f) * (0.7f + 0.3f * breathe2);
        if (sampleClock >= nextEventSample) {
          spawnEvent(1, 1320.0f, 1320.0f, 0.13f, (uint32_t)(AUDIO_SR * 0.26f));
          nextEventSample = sampleClock + (uint32_t)(AUDIO_SR * (3.2f + rng.next01() * 2.8f));
        }
        out += renderEvents(white);
        break;
      }

      case AMB_GALAXY: {
        // 宇宙星云：深空空灵和声铺底（C3-G3-D4-G4 缓慢呼吸）+ 星尘闪烁
        osc1 += 130.81f / (float)AUDIO_SR; if (osc1 >= 1.0f) osc1 -= 1.0f;
        osc2 += 196.00f / (float)AUDIO_SR; if (osc2 >= 1.0f) osc2 -= 1.0f;
        osc3 += 293.66f / (float)AUDIO_SR; if (osc3 >= 1.0f) osc3 -= 1.0f;
        osc4 += 392.40f / (float)AUDIO_SR; if (osc4 >= 1.0f) osc4 -= 1.0f; // 轻微失谐产生星云流动感
        float pad = fastSin(osc1) * 0.22f
                  + fastSin(osc2) * (0.16f + 0.08f * breathe1)
                  + fastSin(osc3) * (0.11f + 0.07f * breathe2)
                  + fastSin(osc4) * (0.07f * breathe1);
        svf1.process(brown, 0.045f, 0.90f, lp1, bp1);
        out = pad + lp1 * 0.25f;
        if (sampleClock >= nextEventSample) {
          static const float STARS[5] = { 784.0f, 880.0f, 1046.5f, 1174.7f, 1318.5f };
          float f = STARS[rng.nextU32() % 5u];
          spawnEvent(1, f, f * 1.01f, 0.10f, (uint32_t)(AUDIO_SR * 0.95f));
          nextEventSample = sampleClock + (uint32_t)(AUDIO_SR * (2.2f + rng.next01() * 3.0f));
        }
        out += renderEvents(white);
        break;
      }

      case AMB_FIREWORKS: {
        // 赛博烟花：江畔夜风 + 偶尔远方礼花低沉闷响与星火噼啪
        svf1.process(pinkVal, 0.075f + 0.045f * breathe1, 0.80f, lp1, bp1);
        out = lp1 * 0.42f + bp1 * 0.20f;
        if (sampleClock >= nextEventSample) {
          spawnEvent(4, 90.0f, 50.0f, 0.28f + rng.next01() * 0.14f, (uint32_t)(AUDIO_SR * 0.42f));
          nextEventSample = sampleClock + (uint32_t)(AUDIO_SR * (2.2f + rng.next01() * 3.2f));
        }
        if (sampleClock >= nextEvent2Sample) {
          spawnEvent(3, 1800.0f, 1200.0f, 0.16f + rng.next01() * 0.10f, (uint32_t)(AUDIO_SR * 0.06f));
          nextEvent2Sample = sampleClock + (uint32_t)(AUDIO_SR * (0.25f + rng.next01() * 0.95f));
        }
        out += renderEvents(white);
        break;
      }

      case AMB_WIND: {
        // 汽车风洞：逼真空气动力学流场风噪 + 风机低沉稳态声
        float cut1 = 0.12f + 0.13f * breathe1;
        float cut2 = 0.26f + 0.10f * breathe2;
        svf1.process(pinkVal, cut1, 0.58f, lp1, bp1);
        svf2.process(pinkVal, cut2, 0.78f, lp2, bp2);
        osc1 += 115.0f / (float)AUDIO_SR; if (osc1 >= 1.0f) osc1 -= 1.0f;
        out = bp1 * 0.56f + lp1 * 0.26f + bp2 * 0.24f + fastSin(osc1) * 0.07f;
        break;
      }

      case AMB_LYRIC: {
        // 网易云歌词：温暖 Lo-Fi 黑胶轻柔底噪 + 舒缓电钢琴四和弦循环（Cmaj7 -> Am7 -> Fmaj7 -> G6）
        static const float CHORDS[4][3] = {
          { 261.63f, 329.63f, 392.00f }, // Cmaj
          { 220.00f, 261.63f, 329.63f }, // Am
          { 174.61f, 220.00f, 261.63f }, // Fmaj
          { 196.00f, 246.94f, 293.66f }  // Gmaj
        };
        if (sampleClock >= nextEvent2Sample) {
          chordStep = (chordStep + 1u) & 3u;
          nextEvent2Sample = sampleClock + AUDIO_SR * 4u; // 每 4 秒柔和切换和弦
        }
        const float* ch = CHORDS[chordStep];
        osc1 += ch[0] / (float)AUDIO_SR; if (osc1 >= 1.0f) osc1 -= 1.0f;
        osc2 += ch[1] / (float)AUDIO_SR; if (osc2 >= 1.0f) osc2 -= 1.0f;
        osc3 += ch[2] / (float)AUDIO_SR; if (osc3 >= 1.0f) osc3 -= 1.0f;
        float chordEnv = 0.55f + 0.45f * breathe2;
        float pad = (fastSin(osc1) * 0.16f + fastSin(osc2) * 0.13f + fastSin(osc3) * 0.11f) * chordEnv;
        svf1.process(pinkVal, 0.16f, 0.90f, lp1, bp1);
        out = pad + lp1 * 0.10f;
        if (sampleClock >= nextEventSample) {
          // 轻微黑胶噼啪颗粒感
          spawnEvent(3, 2000.0f, 1500.0f, 0.10f + rng.next01() * 0.08f, (uint32_t)(AUDIO_SR * 0.012f));
          nextEventSample = sampleClock + (uint32_t)(AUDIO_SR * (0.28f + rng.next01() * 1.1f));
        }
        out += renderEvents(white);
        break;
      }

      case AMB_HOME:
      default: {
        // 主轮盘 / 设置页：极轻微的静谧全息空气底音，进入场景后展开丰富声景
        svf1.process(brown, 0.05f, 0.90f, lp1, bp1);
        out = lp1 * 0.12f;
        break;
      }
    }
    return out;
  }
};

static AmbientState g_amb;

// ===== 辅助：往并发 SFX 声部池压入模拟声部 =====
static void pushSfxVoice(SfxWaveType wave, uint32_t delayMs, uint32_t durMs, uint32_t attackMs,
                         float f0, float f1, float amp, float decayRate = 2.0f) {
  taskENTER_CRITICAL(&g_audioMux);
  int slot = -1;
  uint32_t maxAge = 0;
  int oldestSlot = 0;
  for (int i = 0; i < MAX_SFX_VOICES; i++) {
    if (!g_sfxVoices[i].active) { slot = i; break; }
    if (g_sfxVoices[i].elapsed >= maxAge) {
      maxAge = g_sfxVoices[i].elapsed;
      oldestSlot = i;
    }
  }
  if (slot < 0) slot = oldestSlot;
  SfxVoice& v = g_sfxVoices[slot];
  v.active = true;
  v.gen = ++g_sfxGenCounter;
  v.wave = wave;
  v.delaySamples = (delayMs * AUDIO_SR) / 1000u;
  v.elapsed = 0;
  v.durSamples = max((uint32_t)64u, (durMs * AUDIO_SR) / 1000u);
  v.attackSamples = max((uint32_t)24u, (attackMs * AUDIO_SR) / 1000u);
  v.f0 = f0;
  v.f1 = f1;
  v.amp = amp;
  v.decayRate = decayRate;
  v.phase = 0.0f;
  v.lp1 = 0.0f;
  v.lp2 = 0.0f;
  v.bpState = 0.0f;
  taskEXIT_CRITICAL(&g_audioMux);

  if (amp >= 0.35f) {
    ampActive = true;
    audio_last_active_ms = millis();
  }
  if (g_audioTaskHandle) xTaskNotifyGive(g_audioTaskHandle);
}

// 供动态 Lua 应用直接调用的自定义实时合成器接口
inline void playCustomTone(int waveId, uint32_t delayMs, uint32_t durMs, float f0, float f1, float amp = 0.85f) {
  if (audio_muted || dnd_enabled || audio_volume == 0) return;
  SfxWaveType w = (waveId >= 0 && waveId <= (int)SFX_RUSTLE) ? (SfxWaveType)waveId : SFX_SINE;
  uint32_t clampedDur = constrain(durMs, (uint32_t)15u, (uint32_t)4000u);
  float clampedAmp = constrain(amp, 0.05f, 1.25f);
  float dec = (w == SFX_WHISTLE || w == SFX_RUSTLE) ? 0.35f : 2.0f;
  pushSfxVoice(w, min(delayMs, (uint32_t)2000u), clampedDur, min((uint32_t)12u, clampedDur / 3u),
               constrain(f0, 60.0f, 5200.0f), constrain(f1, 60.0f, 5200.0f), clampedAmp, dec);
}

static bool pushSampleClip(const char* clipId, float gain = 1.0f, float pitchRate = 1.0f,
                           SampleVoiceGroup group = SGRP_NONE) {
  const CyberAudioBank::SampleClip* clip = CyberAudioBank::findClip(clipId);
  if (!clip || !clip->data || clip->len == 0) return false;

  uint32_t rateQ16 = (uint32_t)constrain((int)(pitchRate * 65536.0f + 0.5f), 32768, 114688);
  taskENTER_CRITICAL(&g_audioMux);

  // 防叠加策略：
  // 1) SGRP_FW_RISE / SGRP_SOLO：同组直接原位接替（零叠加）
  // 2) SGRP_FW_BURST：将仍在响的旧烟花爆炸/流苏自动压低至 0.28x 背景余韵，保持杂浪层次但响度绝不叠加！
  // 3) 普通音效：若同一采样短时间连按，直接原位刷新，防止同音双倍叠加炸音
  int slot = -1;
  if (group == SGRP_FW_RISE || group == SGRP_SOLO) {
    for (int i = 0; i < MAX_SAMPLE_VOICES; i++) {
      if (g_sampleVoices[i].active && g_sampleVoices[i].group == group) {
        slot = i;
        break;
      }
    }
  } else if (group == SGRP_FW_BURST) {
    // 当礼花在最高点炸开时，同步压低残余升空呼啸，并对旧爆炸尾音做自动闪避
    for (int i = 0; i < MAX_SAMPLE_VOICES; i++) {
      if (!g_sampleVoices[i].active) continue;
      if (g_sampleVoices[i].group == SGRP_FW_RISE) {
        g_sampleVoices[i].duckTarget = fminf(g_sampleVoices[i].duckTarget, 0.22f);
      } else if (g_sampleVoices[i].group == SGRP_FW_BURST) {
        g_sampleVoices[i].duckTarget *= 0.36f;
        if (g_sampleVoices[i].duckTarget < 0.08f) g_sampleVoices[i].active = false;
      }
    }
  } else {
    for (int i = 0; i < MAX_SAMPLE_VOICES; i++) {
      if (g_sampleVoices[i].active && g_sampleVoices[i].data == clip->data) {
        slot = i;
        break;
      }
    }
  }

  if (slot < 0) {
    uint32_t oldestPos = 0;
    int oldestSlot = 0;
    for (int i = 0; i < MAX_SAMPLE_VOICES; i++) {
      if (!g_sampleVoices[i].active) { slot = i; break; }
      uint32_t p = (uint32_t)(g_sampleVoices[i].posQ16 >> 16);
      if (p >= oldestPos && g_sampleVoices[i].group != SGRP_SOLO) {
        oldestPos = p;
        oldestSlot = i;
      }
    }
    if (slot < 0) slot = oldestSlot;
  }

  SampleVoice& sv = g_sampleVoices[slot];
  sv.active     = true;
  sv.gen        = ++g_sampleGenCounter;
  sv.data       = clip->data;
  sv.len        = clip->len;
  sv.posQ16     = 0;
  sv.rateQ16    = rateQ16;
  sv.gain       = gain;
  sv.duckTarget = gain;
  sv.group      = group;
  taskEXIT_CRITICAL(&g_audioMux);

  if (gain >= 0.30f) {
    ampActive = true;
    audio_last_active_ms = millis();
  }
  if (g_audioTaskHandle) xTaskNotifyGive(g_audioTaskHandle);
  return true;
}

inline void stopVoiceGroup(SampleVoiceGroup group) {
  taskENTER_CRITICAL(&g_audioMux);
  for (int i = 0; i < MAX_SAMPLE_VOICES; i++) {
    if (g_sampleVoices[i].active && g_sampleVoices[i].group == group) {
      g_sampleVoices[i].active = false;
    }
  }
  taskEXIT_CRITICAL(&g_audioMux);
}

static void clearAllSfxVoices() {
  taskENTER_CRITICAL(&g_audioMux);
  for (int i = 0; i < MAX_SFX_VOICES; i++) g_sfxVoices[i].active = false;
  for (int i = 0; i < MAX_SAMPLE_VOICES; i++) g_sampleVoices[i].active = false;
  taskEXIT_CRITICAL(&g_audioMux);
  ampActive = false;
}

static AmbientSceneId mapSceneIdToAmbient(const char* id) {
  if (!id || !*id) return AMB_HOME;
  if (strcmp(id, "aquarium") == 0)  return AMB_AQUARIUM;
  if (strcmp(id, "bikini") == 0)    return AMB_BIKINI;
  if (strcmp(id, "flora") == 0)     return AMB_FLORA;
  if (strcmp(id, "nixie") == 0)     return AMB_NIXIE;
  if (strcmp(id, "cat") == 0)       return AMB_CAT;
  if (strcmp(id, "seasons") == 0)   return AMB_SEASONS;
  if (strcmp(id, "aerospace") == 0) return AMB_AEROSPACE;
  if (strcmp(id, "galaxy") == 0)    return AMB_GALAXY;
  if (strcmp(id, "fireworks") == 0) return AMB_FIREWORKS;
  if (strcmp(id, "wind") == 0)      return AMB_WIND;
  if (strcmp(id, "lyric") == 0)     return AMB_LYRIC;
  return AMB_HOME;
}

void setAmbientScene(const char* sceneId, bool inScene) {
  g_targetAmbientScene = inScene ? (uint8_t)mapSceneIdToAmbient(sceneId) : (uint8_t)AMB_HOME;
}

void stopAudioImmediate() {
  // 立即物理关断 PAM8302A 功放 (<0.5ms 零延迟静音) + 请求 I2S GDMA 冲刷环形缓冲残留采样
  digitalWrite(PIN_AMP_SD, LOW);
  ampActive = false;
  uint32_t nowMs = millis();
  audio_amp_switch_ms = nowMs;
  audio_last_active_ms = nowMs;
  clearAllSfxVoices();
  g_audioHoldFrames = 0;
  g_audioHardFlushReq = true;
}

// ===== 真实录音/乐器采样交互音效库（13 款内置应用每款拥有完全独立的乐器与自然拟音，零重复！） =====
void playCue(const char* cue) {
  if (audio_muted || dnd_enabled || audio_volume == 0 || !cue) return;
  g_audioCueCount++;
  strncpy(g_audioLastCue, cue, sizeof(g_audioLastCue) - 1);
  g_audioLastCue[sizeof(g_audioLastCue) - 1] = '\0';

  // 0) 系统轮盘与设置页 UI 音效（温润木鱼微敲 / 马林巴木琴 / 八音盒）
  if (strcmp(cue, "click") == 0 || strcmp(cue, "switch") == 0 || strcmp(cue, "tap") == 0) {
    pushSampleClip("ui_click", 0.78f, 1.0f);
  } else if (strcmp(cue, "mode") == 0) {
    pushSampleClip("ui_click", 0.82f, 1.14f);
  } else if (strcmp(cue, "enter") == 0 || strcmp(cue, "save") == 0) {
    pushSampleClip("ui_enter", 0.88f, 1.0f);
  } else if (strcmp(cue, "back") == 0) {
    pushSampleClip("ui_back", 0.86f, 1.0f);
  } else if (strcmp(cue, "boot") == 0 || strcmp(cue, "test") == 0) {
    pushSampleClip("ui_boot", 0.92f, 1.0f);

  // 1) 赛博鱼缸（真实水滴落水 / 甩竿溅水 / 渔轮收线 / 钢片琴起鱼 / 深海声呐敲缸 / 海流涌动）
  } else if (strcmp(cue, "feed") == 0 || strcmp(cue, "aqua_feed") == 0) {
    uint32_t now = millis();
    if (g_lastFeedCueMs != 0 && (now - g_lastFeedCueMs) < FEED_CUE_COOLDOWN_MS) return;
    g_lastFeedCueMs = now;
    pushSampleClip("aqua_feed", 0.92f, 1.0f);
  } else if (strcmp(cue, "cast") == 0 || strcmp(cue, "aqua_cast") == 0) {
    pushSampleClip("aqua_cast", 0.94f, 1.0f);
  } else if (strcmp(cue, "reel") == 0 || strcmp(cue, "aqua_reel") == 0) {
    pushSampleClip("aqua_reel", 0.86f, 1.0f);
  } else if (strcmp(cue, "catch") == 0 || strcmp(cue, "aqua_catch") == 0) {
    pushSampleClip("aqua_catch", 0.95f, 1.0f);
  } else if (strcmp(cue, "knock") == 0 || strcmp(cue, "aqua_scare") == 0) {
    pushSampleClip("aqua_scare", 0.90f, 1.0f);
  } else if (strcmp(cue, "aqua_tank") == 0) {
    pushSampleClip("aqua_tank", 0.88f, 1.0f);

  // 2) 辉光管时钟（精密擒纵继电器级联滴答 / 复古颤音琴钟声）
  } else if (strcmp(cue, "nixie_roll") == 0) {
    pushSampleClip("nixie_roll", 0.88f, 1.0f);
  } else if (strcmp(cue, "nixie_mode") == 0) {
    pushSampleClip("nixie_mode", 0.90f, 1.0f);
  } else if (strcmp(cue, "pomo") == 0 || strcmp(cue, "nixie_pomo") == 0) {
    pushSampleClip("nixie_pomo", 0.96f, 1.0f);

  // 3) 比奇堡（夏威夷钢鼓捕水母 / 拨弦蟹黄堡 / 复古电翼琴触电 / 章鱼哥 5.0 秒真实单簧管黑管独奏！）
  } else if (strcmp(cue, "bikini_net") == 0 || strcmp(cue, "bubble") == 0) {
    pushSampleClip("bikini_net", 0.92f, 1.0f);
  } else if (strcmp(cue, "bikini_patty") == 0) {
    pushSampleClip("bikini_patty", 0.94f, 1.0f);
  } else if (strcmp(cue, "bikini_jelly") == 0) {
    pushSampleClip("bikini_jelly", 0.95f, 1.0f);
  } else if (strcmp(cue, "bikini_zap") == 0 || strcmp(cue, "shock") == 0) {
    pushSampleClip("bikini_zap", 0.88f, 1.0f);
  } else if (strcmp(cue, "clarinet_solo") == 0) {
    pushSampleClip("clarinet_solo", 0.96f, 1.0f, SGRP_SOLO);

  // 4) 赛博养花（非洲卡林巴拇指琴雨露 / 音乐厅竖琴泛音与滑音）
  } else if (strcmp(cue, "flora_water") == 0 || strcmp(cue, "water") == 0) {
    pushSampleClip("flora_water", 0.94f, 1.0f);
  } else if (strcmp(cue, "flora_glow") == 0) {
    pushSampleClip("flora_glow", 0.90f, 1.0f);
  } else if (strcmp(cue, "flora_plant") == 0) {
    pushSampleClip("flora_plant", 0.94f, 1.0f);

  // 5) 中国航天（加力涡轮低沉轰鸣 / 液压作动筒锁扣 / 航电雷达回波）
  } else if (strcmp(cue, "aero_burn") == 0 || strcmp(cue, "burn") == 0) {
    pushSampleClip("aero_burn", 0.95f, 1.0f);
  } else if (strcmp(cue, "aero_deploy") == 0) {
    pushSampleClip("aero_deploy", 0.90f, 1.0f);
  } else if (strcmp(cue, "aero_craft") == 0) {
    pushSampleClip("aero_craft", 0.90f, 1.0f);

  // 6) Q版萌猫（真实猫咪呼噜颤音 / 黄铜猫铃铛 / 木质逗猫玩具）
  } else if (strcmp(cue, "cat_purr") == 0 || strcmp(cue, "purr") == 0) {
    pushSampleClip("cat_purr", 0.95f, 1.0f);
  } else if (strcmp(cue, "cat_bell") == 0) {
    pushSampleClip("cat_bell", 0.88f, 1.0f);
  } else if (strcmp(cue, "cat_toy") == 0) {
    pushSampleClip("cat_toy", 0.88f, 1.0f);

  // 7) 四季壁纸（尺八竹笛清风风铃 / 日本古筝五声拨弦）
  } else if (strcmp(cue, "seasons_breeze") == 0 || strcmp(cue, "gust") == 0) {
    pushSampleClip("seasons_breeze", 0.92f, 1.0f);
  } else if (strcmp(cue, "seasons_turn") == 0) {
    pushSampleClip("seasons_turn", 0.92f, 1.0f);

  // 8) 网易云歌词（Rhodes 爵士电钢七和弦 / 尼龙古典吉他扫弦 / 复古放克切歌）
  } else if (strcmp(cue, "lyric_play") == 0) {
    pushSampleClip("lyric_play", 0.92f, 1.0f);
  } else if (strcmp(cue, "lyric_next") == 0) {
    pushSampleClip("lyric_next", 0.92f, 1.0f);
  } else if (strcmp(cue, "lyric_theme") == 0) {
    pushSampleClip("lyric_theme", 0.88f, 1.0f);

  // 9) 宇宙星云（深空温暖合成铺底跃迁 / 星晶流星闪烁 / 圣咏光环切星云）
  } else if (strcmp(cue, "galaxy_warp") == 0 || strcmp(cue, "warp") == 0) {
    pushSampleClip("galaxy_warp", 0.92f, 1.0f);
  } else if (strcmp(cue, "galaxy_meteor") == 0 || strcmp(cue, "meteor") == 0) {
    pushSampleClip("galaxy_meteor", 0.90f, 1.0f);
  } else if (strcmp(cue, "galaxy_nebula") == 0) {
    pushSampleClip("galaxy_nebula", 0.92f, 1.0f);

  // 10) 赛博烟花（真实江畔礼花弹：低沉炮筒出膛+柔和破空气流“嗖—”，高空浑厚开膛+金柳流苏自然雨丝“沙沙声”，严格防叠加！）
  } else if (strcmp(cue, "fw_rise_0") == 0) {
    pushSampleClip("fw_rise", 0.78f, 0.96f, SGRP_FW_RISE);
  } else if (strcmp(cue, "fw_rise_1") == 0) {
    pushSampleClip("fw_rise", 0.78f, 1.03f, SGRP_FW_RISE);
  } else if (strcmp(cue, "fw_rise_2") == 0) {
    pushSampleClip("fw_rise", 0.76f, 1.08f, SGRP_FW_RISE);
  } else if (strcmp(cue, "fw_rise_3") == 0) {
    pushSampleClip("fw_rise", 0.80f, 0.90f, SGRP_FW_RISE);
  } else if (strcmp(cue, "fw_burst_willow") == 0) {
    pushSampleClip("fw_burst_willow", 0.90f, 1.00f, SGRP_FW_BURST);
  } else if (strcmp(cue, "fw_burst_peony") == 0) {
    pushSampleClip("fw_burst_peony",  0.88f, 1.00f, SGRP_FW_BURST);
  } else if (strcmp(cue, "fw_burst_strobe") == 0) {
    pushSampleClip("fw_burst_strobe", 0.88f, 1.00f, SGRP_FW_BURST);
  } else if (strcmp(cue, "fw_burst_palm") == 0) {
    pushSampleClip("fw_burst_palm",   0.90f, 1.00f, SGRP_FW_BURST);
  } else if (strcmp(cue, "xmas_sleigh") == 0) {
    pushSampleClip("cat_bell", 0.90f, 1.14f);
  } else if (strcmp(cue, "xmas_chime") == 0) {
    pushSampleClip("flora_glow", 0.88f, 1.10f);
  } else if (strcmp(cue, "firework") == 0 || strcmp(cue, "fw_burst") == 0) {
    pushSampleClip("fw_burst_willow", 0.86f, 1.00f, SGRP_FW_BURST);

  // 11) 汽车风洞（空气动力学风洞层流声 / 运动机械换挡排气声）
  } else if (strcmp(cue, "wind_flow") == 0) {
    pushSampleClip("wind_flow", 0.90f, 1.0f);
  } else if (strcmp(cue, "wind_car") == 0) {
    pushSampleClip("wind_car", 0.92f, 1.0f);

  // 12) 全息相册（真实单反机械快门咔嚓声 / 木质相框切换声）
  } else if (strcmp(cue, "album_shutter") == 0) {
    pushSampleClip("album_shutter", 0.88f, 1.0f);
  } else if (strcmp(cue, "album_frame") == 0) {
    pushSampleClip("album_frame", 0.88f, 1.0f);

  // 13) 今日事项（清脆完成勋章音 / 纸卡轻翻声 / 双音筛选切换）
  } else if (strcmp(cue, "todo_done") == 0) {
    pushSampleClip("todo_done", 0.94f, 1.0f);
  } else if (strcmp(cue, "todo_scroll") == 0) {
    pushSampleClip("todo_scroll", 0.82f, 1.0f);
  } else if (strcmp(cue, "todo_filter") == 0) {
    pushSampleClip("todo_filter", 0.88f, 1.0f);

  } else if (!pushSampleClip(cue, 0.88f, 1.0f)) {
    pushSampleClip("ui_click", 0.78f, 1.0f);
  }
}

void playSceneActionCue(HostAppDesc* app, const char* slot) {
  if (audio_muted || dnd_enabled || audio_volume == 0 || !app || !app->id || !slot) return;
  const char* id = app->id;
  if (strncmp(id, "lua_", 4) == 0) {
    // Lua 动态应用优先使用脚本内自定义 sfx.play / sfx.tone，仅在切子模式时补轻提示音
    if (strcmp(slot, "secondary") == 0) playCue("mode");
    return;
  }

  // 13 款内置应用 100% 独立专属音效路由（零跨应用重复、零双触发冲突）
  if (strcmp(id, "aquarium") == 0) {
    // primary / knock / tilt 已由 AquariumScene::pendingCue 精确返回 cast / catch / reel / feed / aqua_tank
    if (strcmp(slot, "secondary") == 0) playCue("aqua_scare");
  } else if (strcmp(id, "nixie") == 0) {
    if (strcmp(slot, "primary") == 0 || strcmp(slot, "knock") == 0) playCue("nixie_roll");
    else playCue("nixie_mode");
  } else if (strcmp(id, "bikini") == 0) {
    if (strcmp(slot, "primary") == 0) playCue("bikini_patty");
    else if (strcmp(slot, "knock") == 0) playCue("bikini_net");
    else if (strcmp(slot, "secondary") == 0) playCue("clarinet_solo");
  } else if (strcmp(id, "flora") == 0) {
    if (strcmp(slot, "primary") == 0) playCue("flora_water");
    else if (strcmp(slot, "knock") == 0) playCue("flora_glow");
    else playCue("flora_plant");
  } else if (strcmp(id, "aerospace") == 0) {
    if (strcmp(slot, "primary") == 0) playCue("aero_burn");
    else if (strcmp(slot, "knock") == 0) playCue("aero_deploy");
    else playCue("aero_craft");
  } else if (strcmp(id, "cat") == 0) {
    if (strcmp(slot, "primary") == 0) playCue("cat_purr");
    else if (strcmp(slot, "knock") == 0) playCue("cat_bell");
    // 猫咪三击已取消，不再播放任何三击音效
  } else if (strcmp(id, "seasons") == 0) {
    if (strcmp(slot, "primary") == 0 || strcmp(slot, "knock") == 0) playCue("seasons_breeze");
    else playCue("seasons_turn");
  } else if (strcmp(id, "lyric") == 0) {
    if (strcmp(slot, "primary") == 0) playCue("lyric_play");
    else if (strcmp(slot, "knock") == 0 || strcmp(slot, "tilt") == 0) playCue("lyric_next");
    else playCue("lyric_theme");
  } else if (strcmp(id, "galaxy") == 0) {
    if (strcmp(slot, "primary") == 0) playCue("galaxy_warp");
    else if (strcmp(slot, "knock") == 0) playCue("galaxy_meteor");
    else playCue("galaxy_nebula");
  } else if (strcmp(id, "fireworks") == 0) {
    // 由 FireworksScene::step() 精确按每一发出膛升空与到达顶点绽放触发
    return;
  } else if (strcmp(id, "wind") == 0) {
    if (strcmp(slot, "primary") == 0 || strcmp(slot, "knock") == 0) playCue("wind_flow");
    else playCue("wind_car");
  } else if (strcmp(id, "album") == 0) {
    // AlbumScene 内部已精确通过 pendingCue 触发 album_shutter / album_frame
    return;
  } else if (strcmp(id, "todo") == 0) {
    // TodoScene 内部已精确通过 pendingCue 触发 todo_done / todo_scroll / todo_filter
    return;
  }
}

// ===== Core 0 独立低优先级 I2S PDM 音频混音与 GDMA 推送任务 =====
static void audioPdmTask(void*) {
  static int16_t pcmBuf[AUDIO_FRAME_SAMPLES];
  static SfxVoice localVoices[MAX_SFX_VOICES];
  static SampleVoice localSamples[MAX_SAMPLE_VOICES];
  AudioRng sfxRng;
  sfxRng.s = 0x13579BDFu;

  bool hwEnabled = false;
  float masterEnv = 0.0f;
  float dcPrevIn = 0.0f, dcPrevOut = 0.0f;
  float warmLp = 0.0f;
  uint16_t sfxHoldFrames = 0;
  AmbientSceneId curScene = AMB_HOME;
  AmbientSceneId nextScene = AMB_HOME;
  float sceneGain = 1.0f;

  for (;;) {
    if (g_audioHardFlushReq) {
      g_audioHardFlushReq = false;
      digitalWrite(PIN_AMP_SD, LOW);
      if (hwEnabled && g_pdmTxChan) {
        i2s_channel_disable(g_pdmTxChan);
      }
      hwEnabled = false;
      ampActive = false;
      sfxHoldFrames = 0;
      g_audioHoldFrames = 0;
      masterEnv = 0.0f;
      dcPrevIn = 0.0f;
      dcPrevOut = 0.0f;
      warmLp = 0.0f;
      uint32_t nowMs = millis();
      audio_amp_switch_ms = nowMs;
      audio_last_active_ms = nowMs;
    }
    bool audioAllowed = (!audio_muted && !dnd_enabled && audio_volume > 0 && !panel_sleeping && !g_audioPauseReq);
    bool hasActiveSfx = false;
    if (audioAllowed) {
      taskENTER_CRITICAL(&g_audioMux);
      for (int vi = 0; vi < MAX_SFX_VOICES; vi++) {
        if (g_sfxVoices[vi].active) { hasActiveSfx = true; break; }
      }
      if (!hasActiveSfx) {
        for (int si = 0; si < MAX_SAMPLE_VOICES; si++) {
          if (g_sampleVoices[si].active) { hasActiveSfx = true; break; }
        }
      }
      taskEXIT_CRITICAL(&g_audioMux);
      if (hasActiveSfx) sfxHoldFrames = 375; // 保持约 6.0s 静音热待机，连续交互 0ms 瞬时出声、不反复开关功放
      else if (sfxHoldFrames > 0) sfxHoldFrames--;
    } else {
      sfxHoldFrames = 0;
    }
    bool wantAudio = audioAllowed && (hasActiveSfx || sfxHoldFrames > 0);
    g_audioHoldFrames = sfxHoldFrames;
    AmbientSceneId targetSc = (AmbientSceneId)g_targetAmbientScene;

    if (!wantAudio && !hwEnabled) {
      ampActive = false;
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(25));
      continue;
    }

    if (wantAudio && !hwEnabled) {
      // 在拉高 PAM8302A 前记录上下电瞬态时间戳，防止功放开启瞬间的咔哒声误触发 1 敲
      ampActive = true;
      audio_amp_switch_ms = millis();
      audio_last_active_ms = audio_amp_switch_ms;
      memset(pcmBuf, 0, sizeof(pcmBuf));
      size_t bw = 0;
      if (g_pdmTxChan) {
        i2s_channel_enable(g_pdmTxChan);
        // 连送 2 帧静音 (~32ms)，让 PDM RC 低通滤波器稳定在 50% 中点后再唤醒功放，消除开机 POP 音
        for (int z = 0; z < 2; z++) {
          i2s_channel_write(g_pdmTxChan, pcmBuf, sizeof(pcmBuf), &bw, pdMS_TO_TICKS(40));
        }
      }
      pinMode(PIN_AMP_SD, OUTPUT);
      digitalWrite(PIN_AMP_SD, HIGH);
      audio_amp_switch_ms = millis();
      // PAM8302A 手册从关断唤醒内部防爆音静音窗口 T_WU 约 40~50ms (3 帧 = 48ms)
      if (g_pdmTxChan) {
        for (int z = 0; z < 3; z++) {
          i2s_channel_write(g_pdmTxChan, pcmBuf, sizeof(pcmBuf), &bw, pdMS_TO_TICKS(40));
        }
      }
      audio_amp_switch_ms = millis();
      audio_last_active_ms = audio_amp_switch_ms;
      hwEnabled = true;
      masterEnv = 0.0f;
      dcPrevIn = 0.0f;
      dcPrevOut = 0.0f;
      warmLp = 0.0f;
      curScene = targetSc;
      nextScene = targetSc;
      sceneGain = 1.0f;
    }

    // 拷贝当前真实采样声部与 Lua 合成声部（临界区极短）
    bool anyLoudSfx = false;
    taskENTER_CRITICAL(&g_audioMux);
    memcpy(localVoices, g_sfxVoices, sizeof(localVoices));
    memcpy(localSamples, g_sampleVoices, sizeof(localSamples));
    taskEXIT_CRITICAL(&g_audioMux);

    // 场景平滑淡出再切换淡入，避免突兀跳变
    if (targetSc != curScene) {
      nextScene = targetSc;
    }

    const float envStepUp   = 1.0f / (0.012f * (float)AUDIO_SR); // 12ms 极速无爆音淡入
    const float envStepDown = 1.0f / (0.09f * (float)AUDIO_SR); //  90ms 柔缓淡出
    const float xfadeStep   = 1.0f / (0.28f * (float)AUDIO_SR); // 280ms 场景声景淡入淡出

    for (size_t i = 0; i < AUDIO_FRAME_SAMPLES; i++) {
      if (wantAudio) {
        masterEnv += envStepUp;
        if (masterEnv > 1.0f) masterEnv = 1.0f;
      } else {
        masterEnv -= envStepDown;
        if (masterEnv < 0.0f) masterEnv = 0.0f;
      }

      if (nextScene != curScene) {
        sceneGain -= xfadeStep;
        if (sceneGain <= 0.0f) {
          sceneGain = 0.0f;
          curScene = nextScene;
        }
      } else if (sceneGain < 1.0f) {
        sceneGain += xfadeStep;
        if (sceneGain > 1.0f) sceneGain = 1.0f;
      }

      // 1) 环境声景样本（MASTER_AMBIENT_GAIN == 0 时跳过计算，彻底零底噪）
      float amb = (MASTER_AMBIENT_GAIN > 0.001f) ? (g_amb.sampleScene(curScene) * (MASTER_AMBIENT_GAIN * sceneGain)) : 0.0f;

      // 2) 叠加拟真交互 SFX 样本
      float sfxSum = 0.0f;
      for (int vi = 0; vi < MAX_SFX_VOICES; vi++) {
        SfxVoice& v = localVoices[vi];
        if (!v.active) continue;
        if (v.delaySamples > 0) {
          v.delaySamples--;
          continue;
        }
        if (v.elapsed >= v.durSamples) {
          v.active = false;
          continue;
        }
        float p = (float)v.elapsed / (float)v.durSamples;
        float relP = fmaxf(0.0f, p - (float)v.attackSamples / (float)v.durSamples);
        float tailFade = (p > 0.84f) ? ((1.0f - p) / 0.16f) : 1.0f;
        float env = (v.elapsed < v.attackSamples)
          ? ((float)v.elapsed / (float)v.attackSamples)
          : (expf(-relP * v.decayRate) * tailFade);
        float freq = v.f0 + (v.f1 - v.f0) * p;
        v.elapsed++;

        float sample = 0.0f;
        if (v.wave == SFX_SINE) {
          // 叠加 2/3 次温润泛音，把能量精准投射到 1810 小喇叭 800~2600Hz 最高灵敏度发声甜区，响度翻倍且清亮饱满
          v.phase += freq * (1.0f / (float)AUDIO_SR);
          sample = fastSin(v.phase) * 0.76f + fastSin(v.phase * 2.0f) * 0.34f + fastSin(v.phase * 3.0f) * 0.14f;
        } else if (v.wave == SFX_TRI) {
          v.phase += freq * (1.0f / (float)AUDIO_SR);
          float ph = v.phase - floorf(v.phase);
          float tri = (ph < 0.5f) ? (4.0f * ph - 1.0f) : (3.0f - 4.0f * ph);
          sample = tri * 0.82f + fastSin(v.phase * 2.0f) * 0.28f;
        } else if (v.wave == SFX_WHISTLE) {
          // 烟花升空持续旋哨 + 尾焰破空气流（全程随高度平滑攀升）
          float flutter = 1.0f + 0.028f * fastSin((float)v.elapsed * 0.0022f);
          v.phase += (freq * flutter) * (1.0f / (float)AUDIO_SR);
          float whistle = fastSin(v.phase) * 0.68f + fastSin(v.phase * 2.0f) * 0.24f;
          float w = sfxRng.nextSigned();
          v.lp1 += 0.36f * (w - v.lp1);
          v.lp2 += 0.11f * (v.lp1 - v.lp2);
          float airRush = (v.lp1 - v.lp2) * 0.95f;
          sample = whistle + airRush;
        } else if (v.wave == SFX_RUSTLE) {
          // 流苏烟花专属持续金沙“沙沙沙——噼哩”声：高频丝绒噪声基底 + 高密度随机微星火闪烁颗粒包络
          float w = sfxRng.nextSigned();
          float alpha = fminf(0.92f, fmaxf(0.08f, freq * (6.2831853f / (float)AUDIO_SR)));
          v.lp1 += alpha * (w - v.lp1);
          v.lp2 += (alpha * 0.28f) * (v.lp1 - v.lp2);
          float band = (w * 0.35f + (v.lp1 - v.lp2) * 1.65f);
          if (sfxRng.next01() < 0.018f) {
            v.bpState = 0.65f + sfxRng.next01() * 0.75f; // 随机金沙微粒噼啪爆闪
          } else {
            v.bpState *= 0.965f;
          }
          sample = band * (0.62f + v.bpState * 0.95f);
        } else {
          float w = sfxRng.nextSigned();
          float alpha = fminf(0.88f, fmaxf(0.02f, freq * (6.2831853f / (float)AUDIO_SR)));
          v.lp1 += alpha * (w - v.lp1);
          if (v.wave == SFX_NOISE_LP) {
            v.lp2 += alpha * (v.lp1 - v.lp2);
            sample = v.lp2 * 2.1f;
          } else {
            v.lp2 += (alpha * 0.32f) * (v.lp1 - v.lp2);
            sample = (v.lp1 - v.lp2) * 2.4f;
          }
        }
        sfxSum += sample * env * v.amp;
        if (v.amp >= 0.35f && env > 0.12f) anyLoudSfx = true;
      }

      // 3) 解码真实 PROGMEM μ-law 录音/乐器采样（烟花总线独立软限幅，彻底杜绝多发齐射响度叠加！）
      float sampleNormalSum = 0.0f;
      float sampleFireworkSum = 0.0f;
      for (int si = 0; si < MAX_SAMPLE_VOICES; si++) {
        SampleVoice& sv = localSamples[si];
        if (!sv.active || !sv.data) continue;
        uint32_t idx = (uint32_t)(sv.posQ16 >> 16);
        if (idx >= sv.len) {
          sv.active = false;
          continue;
        }
        // 平滑闪避包络过渡（~16ms 时间常数，无咔哒声）
        sv.gain += 0.004f * (sv.duckTarget - sv.gain);
        uint8_t u0 = pgm_read_byte(&sv.data[idx]);
        float s0 = (float)CyberAudioBank::ULAW_DECODE_LUT[u0] * (1.0f / 32768.0f);
        float sVal = s0;
        if (idx + 1u < sv.len) {
          uint8_t u1 = pgm_read_byte(&sv.data[idx + 1u]);
          float s1 = (float)CyberAudioBank::ULAW_DECODE_LUT[u1] * (1.0f / 32768.0f);
          float frac = (float)((uint32_t)sv.posQ16 & 0xFFFFu) * (1.0f / 65536.0f);
          sVal = s0 + (s1 - s0) * frac;
        }
        sv.posQ16 += (uint64_t)sv.rateQ16;
        float weighted = sVal * sv.gain;
        if (sv.group == SGRP_FW_RISE || sv.group == SGRP_FW_BURST) {
          sampleFireworkSum += weighted;
        } else {
          sampleNormalSum += weighted;
        }
        if (fabsf(weighted) > 0.06f) anyLoudSfx = true;
      }
      // 烟花总线独立防叠加限幅：无论同时有几发升空/绽放/流苏沙沙，总峰值恒定不超过单发舒适响度！
      float fwBus = 0.76f * fastSoftClip(sampleFireworkSum * 1.25f);
      float totalSampleOut = (sampleNormalSum + fwBus) * MASTER_SAMPLE_GAIN;

      // 线性直观的音量映射 + 温暖平滑低通滤波（~3.6kHz 柔化毛刺，彻底告别尖锐刺耳）
      float volGain = (float)audio_volume * 0.01f;
      float rawMixed = (amb + totalSampleOut + sfxSum * MASTER_SFX_GAIN) * masterEnv * volGain;
      float mixed = rawMixed - dcPrevIn + 0.995f * dcPrevOut;
      dcPrevIn = rawMixed;
      dcPrevOut = mixed;
      warmLp += 0.74f * (mixed - warmLp);
      float limited = fastSoftClip(warmLp);
      int32_t s16 = (int32_t)(limited * MASTER_PCM_SCALE);
      if (s16 > 31800) s16 = 31800;
      else if (s16 < -31800) s16 = -31800;
      pcmBuf[i] = (int16_t)s16;
    }

    // 写回已推进的采样声部与合成声部（若期间未被主线程新音效或 stopAudioImmediate 覆盖，则安全回写）
    taskENTER_CRITICAL(&g_audioMux);
    for (int vi = 0; vi < MAX_SFX_VOICES; vi++) {
      if (g_sfxVoices[vi].active && g_sfxVoices[vi].gen == localVoices[vi].gen) {
        g_sfxVoices[vi] = localVoices[vi];
      }
    }
    for (int si = 0; si < MAX_SAMPLE_VOICES; si++) {
      if (g_sampleVoices[si].active && g_sampleVoices[si].gen == localSamples[si].gen) {
        g_sampleVoices[si] = localSamples[si];
      }
    }
    taskEXIT_CRITICAL(&g_audioMux);

    ampActive = hwEnabled && anyLoudSfx;
    if (ampActive) audio_last_active_ms = millis();

    size_t bw = 0;
    if (g_pdmTxChan) {
      i2s_channel_write(g_pdmTxChan, pcmBuf, sizeof(pcmBuf), &bw, pdMS_TO_TICKS(60));
      if (bw > 0) g_audioFramesWritten++;
    }

    // 淡出归零后彻底关断 PAM8302A (<1uA) 并暂停 I2S DMA
    if (!wantAudio && masterEnv <= 0.0005f) {
      ampActive = true;
      audio_amp_switch_ms = millis();
      audio_last_active_ms = audio_amp_switch_ms;
      memset(pcmBuf, 0, sizeof(pcmBuf));
      if (g_pdmTxChan) {
        i2s_channel_write(g_pdmTxChan, pcmBuf, sizeof(pcmBuf), &bw, pdMS_TO_TICKS(40));
      }
      digitalWrite(PIN_AMP_SD, LOW);
      if (g_pdmTxChan) {
        i2s_channel_disable(g_pdmTxChan);
      }
      dcPrevIn = 0.0f;
      dcPrevOut = 0.0f;
      warmLp = 0.0f;
      audio_amp_switch_ms = millis();
      audio_last_active_ms = audio_amp_switch_ms;
      hwEnabled = false;
      ampActive = false;
    }
  }
}

void startAudioEngine() {
  if (g_audioEngineStarted) return;
  initSinLut();
  clearAllSfxVoices();

  pinMode(PIN_AMP_SD, OUTPUT);
  digitalWrite(PIN_AMP_SD, LOW);

  // 初始化 ESP32-S3 原生 I2S0 PDM-TX 1-Line DAC (GPIO6 -> RC 低通 -> PAM8302A)
  i2s_chan_config_t chanCfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chanCfg.dma_desc_num = 6;
  chanCfg.dma_frame_num = AUDIO_FRAME_SAMPLES;
  chanCfg.auto_clear = true;

  esp_err_t e1 = i2s_new_channel(&chanCfg, &g_pdmTxChan, nullptr);
  if (e1 == ESP_OK && g_pdmTxChan) {
    i2s_pdm_tx_config_t pdmCfg{};
    pdmCfg.clk_cfg = I2S_PDM_TX_CLK_DAC_DEFAULT_CONFIG(AUDIO_SR);
    pdmCfg.slot_cfg = I2S_PDM_TX_SLOT_PCM_FMT_DAC_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
    pdmCfg.gpio_cfg.clk = I2S_GPIO_UNUSED;
    pdmCfg.gpio_cfg.dout = (gpio_num_t)PIN_AUDIO_PWM;
#if SOC_I2S_PDM_MAX_TX_LINES > 1
    pdmCfg.gpio_cfg.dout2 = I2S_GPIO_UNUSED;
#endif
    pdmCfg.gpio_cfg.invert_flags.clk_inv = 0;

    esp_err_t e2 = i2s_channel_init_pdm_tx_mode(g_pdmTxChan, &pdmCfg);
    if (e2 == ESP_OK) {
      BaseType_t rc = xTaskCreatePinnedToCore(
        audioPdmTask, "audio_pdm", 3072, nullptr, 2, &g_audioTaskHandle, 0
      );
      if (rc == pdPASS) {
        g_audioEngineStarted = true;
        g_audioInitErr = 0;
        Serial.println("[AUDIO] I2S0 PDM-TX DAC 启动成功");
      } else {
        g_audioInitErr = -3;
        Serial.println("[AUDIO] 任务创建失败");
      }
    } else {
      g_audioInitErr = (int)e2;
      Serial.printf("[AUDIO] i2s_channel_init_pdm_tx_mode 失败: %d\n", (int)e2);
    }
  } else {
    g_audioInitErr = (int)e1;
    Serial.printf("[AUDIO] i2s_new_channel 失败: %d\n", (int)e1);
  }
}

void updateAudio(bool pauseForOta = false) {
  // 音频已卸载至 Core 0 独立 GDMA I2S PDM 任务，主循环仅需维护暂停状态
  g_audioPauseReq = pauseForOta;
}


} // namespace HostRuntime
