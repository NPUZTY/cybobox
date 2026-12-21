#pragma once
/*
 * CyberAquarium Runtime · Core 0 200Hz MPU6050 姿态融合、五向体感摇杆与 1/2/3 敲击分类器
 */

namespace HostRuntime {

// ===== 背装 MPU6050 + Core 0 200Hz 高通指尖 1敲/2敲/3敲 与四元数姿态任务 =====
bool mpu_ready = false;
volatile bool ota_in_progress = false;
float gx_bias = 0.0f, gy_bias = 0.0f, gz_bias = 0.0f;
volatile float pitch_deg = 0.0f, roll_deg = 0.0f, yaw_deg = 0.0f, imu_temp = 25.0f;
volatile float motion_energy = 0.0f;
volatile float imu_gyro_sum = 0.0f;
Holo3D::Quat imu_quat = {1.0f, 0.0f, 0.0f, 0.0f};
portMUX_TYPE imuMux = portMUX_INITIALIZER_UNLOCKED;
volatile bool joy_neutral_seen = false;
volatile bool joy_zero_primed = false;
volatile float joy_zero_pitch = 0.0f;
volatile float joy_zero_roll  = 0.0f;

enum JoyDir : uint8_t {
  JOY_DIR_NONE  = 0,
  JOY_DIR_LEFT  = 1,
  JOY_DIR_RIGHT = 2,
  JOY_DIR_FWD   = 3,
  JOY_DIR_BACK  = 4
};

// 桌面重机身轻倾角四方向分类器 + 1.35x 主轴占优比：
// 轻微抬起 11.5°~12.5° 即可轻松触发，且兼容快速连续拨动
static inline JoyDir classifyJoyDir(float p, float r) {
  float ap = fabsf(p);
  float ar = fabsf(r);
  if (p <= -12.5f && ap >= ar * 1.35f) return JOY_DIR_BACK;
  if (p >=  11.5f && ap >= ar * 1.35f) return JOY_DIR_FWD;
  if (r <= -11.5f && ar >= ap * 1.35f) return JOY_DIR_LEFT;
  if (r >=  11.5f && ar >= ap * 1.35f) return JOY_DIR_RIGHT;
  return JOY_DIR_NONE;
}

// Core 0 (200Hz) 独立五向摇杆状态机 + 无锁环形事件队列（彻底脱离 Core 1 3D 渲染帧率影响！）
volatile bool joy_neutral_armed = true;
uint32_t joy_last_zero_ms = 0;
JoyDir joy_cand_dir = JOY_DIR_NONE;
uint32_t joy_cand_since_ms = 0;
JoyDir joy_last_trigger_dir = JOY_DIR_NONE;
uint32_t joy_last_trigger_ms = 0;
bool joy_hold_repeating = false;

volatile uint8_t pending_joy_buf[8] = {0};
volatile uint8_t pending_joy_head = 0;
volatile uint8_t pending_joy_tail = 0;

static inline void pushJoyEvent(JoyDir dir) {
  uint8_t next = (uint8_t)((pending_joy_head + 1u) & 7u);
  if (next != pending_joy_tail) {
    pending_joy_buf[pending_joy_head] = (uint8_t)dir;
    pending_joy_head = next;
  }
}

static inline JoyDir popJoyEvent() {
  if (pending_joy_tail == pending_joy_head) return JOY_DIR_NONE;
  JoyDir d = (JoyDir)pending_joy_buf[pending_joy_tail];
  pending_joy_tail = (uint8_t)((pending_joy_tail + 1u) & 7u);
  return d;
}

uint32_t last_imu_us = 0;
uint32_t imu_boot_ready_ms = 900;
bool imu_filter_primed = false;
float imu_g_lpf = 1.0f;
float prev_fax = 0.0f, prev_fay = 0.0f, prev_faz = 1.0f;
int tap_pending_count = 0;
float tap_burst_force = 0.5f;
uint32_t first_tap_impulse_ms = 0;
uint32_t last_tap_impulse_ms = 0;
uint32_t tap_cooldown_until_ms = 0;
uint32_t tap_motion_block_until_ms = 0;
float imu_gyro_quiet = 0.0f;
volatile int pending_tap_event = 0; // 0 = 无, 1 = 1敲(onKnock), 2 = 2敲(onPrimary), 3 = 3敲(onSecondary切子模式)
volatile float imu_last_tap_force = 0.5f; // 0.0..1.0 敲击力度归一化值（供钓鱼按力度变化抛竿距离与深度）
volatile uint32_t imu_last_tap_force_ms = 0;
volatile int pending_sw_event = 0;  // 0 = 无, 1 = 单击, 2 = 双击, -1 = 长按 (Core 0 200Hz 采样零漏检)
volatile bool pending_sw_wake = false;
TaskHandle_t imuTaskHandle = nullptr;

// ===== 体感测试与姿态标定实验室实时遥测快照 =====
volatile float imu_raw_ax = 0.0f, imu_raw_ay = 0.0f, imu_raw_az = 1.0f;
volatile float imu_raw_gx = 0.0f, imu_raw_gy = 0.0f, imu_raw_gz = 0.0f;
volatile float imu_fax = 0.0f, imu_fay = 0.0f, imu_faz = 1.0f;
volatile float imu_gx_dps = 0.0f, imu_gy_dps = 0.0f, imu_gz_dps = 0.0f;
volatile float imu_g_norm = 1.0f;
volatile float imu_shock_inst = 0.0f, imu_jerk_inst = 0.0f, imu_gsum_inst = 0.0f;
volatile float imu_shock_peak = 0.0f, imu_jerk_peak = 0.0f, imu_gsum_peak = 0.0f;
volatile float imu_cur_dp = 0.0f, imu_cur_dr = 0.0f;
volatile uint8_t imu_cur_raw_dir = 0;
volatile uint8_t imu_last_fired_dir = 0;
volatile uint32_t imu_last_fired_ms = 0;
volatile int imu_last_tap_ev = 0;
volatile uint32_t imu_last_tap_ms = 0;

bool imu_test_mode = false;
bool imu_test_recording = false;
bool imu_stream_serial = false;
uint32_t imu_stream_last_ms = 0;
char imu_test_step[32] = "idle";
char imu_test_title[64] = "体感测试准备就绪";
char imu_test_sub[96] = "请在网页点击指令开始采集";

bool readMPURaw(int16_t &ax, int16_t &ay, int16_t &az, int16_t &temp, int16_t &gx, int16_t &gy, int16_t &gz) {
  Wire.beginTransmission(MPU6050_ADDR);
  Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)MPU6050_ADDR, 14) != 14) return false;
  ax   = (Wire.read() << 8) | Wire.read();
  ay   = (Wire.read() << 8) | Wire.read();
  az   = (Wire.read() << 8) | Wire.read();
  temp = (Wire.read() << 8) | Wire.read();
  gx   = (Wire.read() << 8) | Wire.read();
  gy   = (Wire.read() << 8) | Wire.read();
  gz   = (Wire.read() << 8) | Wire.read();
  return true;
}

bool initMPU6050() {
  Wire.beginTransmission(MPU6050_ADDR);
  if (Wire.endTransmission() != 0) return false;
  Wire.beginTransmission(MPU6050_ADDR);
  Wire.write(0x6B); Wire.write(0x00);
  if (Wire.endTransmission() != 0) return false;
  // DLPF 94Hz 带宽 (0x1A = 0x02)，保留指尖敲击高频瞬态脉冲并滤除机械谐振噪底
  Wire.beginTransmission(MPU6050_ADDR);
  Wire.write(0x1A); Wire.write(0x02);
  Wire.endTransmission();
  Wire.beginTransmission(MPU6050_ADDR);
  Wire.write(0x1B); Wire.write(0x00); // ±250 dps
  Wire.endTransmission();
  delay(25);

  long sx = 0, sy = 0, sz = 0;
  int ok = 0;
  for (int i = 0; i < 36; i++) {
    int16_t ax, ay, az, t, gx, gy, gz;
    if (readMPURaw(ax, ay, az, t, gx, gy, gz)) {
      sx += gx; sy += gy; sz += gz; ok++;
    }
    delay(4);
  }
  if (ok > 0) {
    gx_bias = (float)sx / ok;
    gy_bias = (float)sy / ok;
    gz_bias = (float)sz / ok;
  }
  last_imu_us = micros();
  imu_boot_ready_ms = millis() + 850;
  return true;
}

void updateMPU200Hz() {
  if (!mpu_ready || ota_in_progress) return;
  int16_t ax, ay, az, t, gx, gy, gz;
  if (!readMPURaw(ax, ay, az, t, gx, gy, gz)) return;

  uint32_t nowUs = micros();
  float dt = (nowUs - last_imu_us) * 1e-6f;
  last_imu_us = nowUs;
  if (dt <= 0.0f || dt > 0.10f) dt = 0.005f;

  float rawAx = ax / 16384.0f;
  float rawAy = ay / 16384.0f;
  float rawAz = az / 16384.0f;
  // 实测背装倒扣 MPU6050 (元件面朝底壳 + 180° Y 轴旋转) 精确右手坐标系变换：
  // (x', y', z') = (-rawAx, +rawAy, -rawAz)
  // -> 左倾: roll < 0, 右倾: roll > 0, 面向用户前倾(确认): pitch > 0, 后倾(返回): pitch < 0
  float fax = -rawAx;
  float fay =  rawAy;
  float faz = -rawAz;
  float gNorm = sqrtf(fax * fax + fay * fay + faz * faz);

  if (!imu_filter_primed) {
    imu_g_lpf = gNorm;
    prev_fax = fax; prev_fay = fay; prev_faz = faz;
    float acc_roll0  = atan2f(fay, faz) * 180.0f / PI;
    float acc_pitch0 = atan2f(-fax, sqrtf(fay * fay + faz * faz)) * 180.0f / PI;
    pitch_deg = acc_pitch0;
    roll_deg = acc_roll0;
    imu_filter_primed = true;
  }

  float rawGx = (gx - gx_bias) / 131.0f;
  float rawGy = (gy - gy_bias) / 131.0f;
  float rawGz = (gz - gz_bias) / 131.0f;
  float gx_dps = -rawGx;
  float gy_dps =  rawGy;
  float gz_dps = -rawGz;

  imu_raw_ax = rawAx; imu_raw_ay = rawAy; imu_raw_az = rawAz;
  imu_raw_gx = rawGx; imu_raw_gy = rawGy; imu_raw_gz = rawGz;
  imu_fax = fax; imu_fay = fay; imu_faz = faz;
  imu_gx_dps = gx_dps; imu_gy_dps = gy_dps; imu_gz_dps = gz_dps;
  imu_g_norm = gNorm;

  float acc_roll  = atan2f(fay, faz) * 180.0f / PI;
  float acc_pitch = atan2f(-fax, sqrtf(fay * fay + faz * faz)) * 180.0f / PI;

  // 自适应陀螺仪互补滤波：
  // 坐标系变换 (-x, +y, -z) 下，roll 变化率对应 +gx_dps (-rawGx)，pitch 变化率对应 +gy_dps (+rawGy)。
  // 当存在明显线性加速度（平移/拿起/敲击，|gNorm - 1| >= 0.14g）时大幅降低加速度计权重，防止假倾角误触发！
  bool linAccDisturbed = (fabsf(gNorm - 1.0f) >= 0.14f);
#ifdef CYBER_BATTERY_ECO
  imu_g_lpf = imu_g_lpf * 0.88f + gNorm * 0.12f;
  float shock = fabsf(gNorm - imu_g_lpf);
  float jerk = fabsf(fax - prev_fax) + fabsf(fay - prev_fay) + fabsf(faz - prev_faz);
  prev_fax = fax; prev_fay = fay; prev_faz = faz;

  float effShock = (shock > 0.16f) ? (shock - 0.16f) : 0.0f;
  motion_energy = fmaxf(effShock * 1.6f, (float)motion_energy * 0.92f);

  float accWeight = linAccDisturbed ? 0.016f : 0.08f;
  float predPitch = (float)pitch_deg + (gy_dps) * dt;
  float predRoll  = (float)roll_deg  + (gx_dps) * dt;
  pitch_deg = predPitch * (1.0f - accWeight) + acc_pitch * accWeight;
  roll_deg  = predRoll  * (1.0f - accWeight) + acc_roll  * accWeight;
#else
  imu_g_lpf = imu_g_lpf * 0.94f + gNorm * 0.06f;
  float shock = fabsf(gNorm - imu_g_lpf);
  float jerk = fabsf(fax - prev_fax) + fabsf(fay - prev_fay) + fabsf(faz - prev_faz);
  prev_fax = fax; prev_fay = fay; prev_faz = faz;

  float effShock = (shock > 0.16f) ? (shock - 0.16f) : 0.0f;
  motion_energy = fmaxf(effShock * 1.6f, (float)motion_energy * 0.96f);

  float accWeight = linAccDisturbed ? 0.008f : 0.04f;
  float predPitch = (float)pitch_deg + (gy_dps) * dt;
  float predRoll  = (float)roll_deg  + (gx_dps) * dt;
  pitch_deg = predPitch * (1.0f - accWeight) + acc_pitch * accWeight;
  roll_deg  = predRoll  * (1.0f - accWeight) + acc_roll  * accWeight;
#endif

  // 静止动态零偏自学习：消除 MPU6050 温漂与开机微动，彻底杜绝平放不动时 yaw 持续漂移
  static uint32_t bias_still_ms = 0;
  bool gyroQuietRaw = (fabsf(gNorm - 1.0f) < 0.045f && shock < 0.035f && jerk < 0.045f &&
                       fabsf(rawGx) < 2.2f && fabsf(rawGy) < 2.2f && fabsf(rawGz) < 2.6f);
  if (gyroQuietRaw) {
    uint32_t dtMs = (uint32_t)fmaxf(1.0f, dt * 1000.0f);
    if (bias_still_ms < 2000u) bias_still_ms += dtMs;
    if (bias_still_ms >= 500u) {
      constexpr float BIAS_ALPHA = 0.015f;
      gx_bias += ((float)gx - gx_bias) * BIAS_ALPHA;
      gy_bias += ((float)gy - gy_bias) * BIAS_ALPHA;
      gz_bias += ((float)gz - gz_bias) * BIAS_ALPHA;
      // 静止锁定 yaw，不再累积任何微小噪声
      gz_dps = 0.0f;
    }
  } else {
    bias_still_ms = 0;
  }

  if (fabsf(gz_dps) > 0.85f) {
    float ny = (float)yaw_deg + gz_dps * dt;
    if (ny > 180.0f)  ny -= 360.0f;
    if (ny < -180.0f) ny += 360.0f;
    yaw_deg = ny;
  }
  constexpr float D2R = 3.14159265f / 180.0f;
  Holo3D::Quat newQuat = Holo3D::quatFromEuler((float)yaw_deg * D2R, (float)pitch_deg * D2R, (float)roll_deg * D2R);
  taskENTER_CRITICAL(&imuMux);
  imu_quat = newQuat;
  taskEXIT_CRITICAL(&imuMux);
  imu_temp = t / 340.0f + 36.53f;
  float gyroSum = fabsf(gx_dps) + fabsf(gy_dps) + fabsf(gz_dps);
  imu_gyro_sum = (float)imu_gyro_sum * 0.80f + gyroSum * 0.20f;
  imu_shock_inst = shock;
  imu_jerk_inst  = jerk;
  imu_gsum_inst  = gyroSum;
  if (shock > (float)imu_shock_peak) imu_shock_peak = shock;
  if (jerk  > (float)imu_jerk_peak)  imu_jerk_peak  = jerk;
  if (gyroSum > (float)imu_gsum_peak) imu_gsum_peak = gyroSum;

  uint32_t ms = millis();

  // ===== Core 0 200Hz 独立五向体感摇杆状态机（100% 脱离 Core 1 重场景渲染帧率影响！） =====
  if (ms > imu_boot_ready_ms) {
    float p = (float)pitch_deg;
    float r = (float)roll_deg;
    if (!joy_zero_primed) {
      joy_zero_pitch = constrain(p, -35.0f, 35.0f);
      joy_zero_roll  = constrain(r, -35.0f, 35.0f);
      joy_zero_primed = true;
      joy_last_zero_ms = ms;
    } else if (ms - joy_last_zero_ms >= 25u) {
      static uint32_t joy_still_since_ms = 0;
      float zDt = fminf((ms - joy_last_zero_ms) * 0.001f, 0.1f);
      joy_last_zero_ms = ms;
      float dp0 = p - (float)joy_zero_pitch;
      float dr0 = r - (float)joy_zero_roll;
      bool isVeryStill = ((float)imu_gyro_sum < 8.0f && fabsf(gNorm - 1.0f) < 0.08f);
      bool isDeskDeadStill = ((float)imu_gyro_sum < 4.5f && fabsf(gNorm - 1.0f) < 0.05f);
      if (isVeryStill && fabsf(dp0) < 4.5f && fabsf(dr0) < 4.5f) {
        float rate = fminf(1.0f, zDt * 0.25f);
        joy_zero_pitch = constrain((float)joy_zero_pitch + dp0 * rate, -35.0f, 35.0f);
        joy_zero_roll  = constrain((float)joy_zero_roll  + dr0 * rate, -35.0f, 35.0f);
        joy_still_since_ms = 0;
      } else if (isDeskDeadStill && !joy_neutral_armed && (fabsf(dp0) >= 10.0f || fabsf(dr0) >= 10.0f)) {
        // 防死锁自愈：仅在真正死静止平放超过 2.5s 且未上膛时才重锚零点，绝不干扰手持双后倾节奏
        if (joy_still_since_ms == 0u) joy_still_since_ms = ms;
        else if (ms - joy_still_since_ms >= 2500u) {
          joy_zero_pitch = constrain(p, -35.0f, 35.0f);
          joy_zero_roll  = constrain(r, -35.0f, 35.0f);
          joy_neutral_armed = true;
          joy_neutral_seen = true;
          joy_hold_repeating = false;
          joy_cand_dir = JOY_DIR_NONE;
          joy_still_since_ms = 0;
        }
      } else {
        joy_still_since_ms = 0;
      }
    }

    float dp = p - (float)joy_zero_pitch;
    float dr = r - (float)joy_zero_roll;
    imu_cur_dp = dp;
    imu_cur_dr = dr;

    // 触发门槛仍保持 -12.5° / 1.35x / 90ms（防一碰就退），但回中上膛放宽至 ±8.5°（对齐原始 imu-joystick 丝滑回中）
    if (fabsf(dp) < 8.5f && fabsf(dr) < 8.5f) {
      joy_neutral_armed = true;
      joy_neutral_seen = true;
      joy_hold_repeating = false;
    }

    JoyDir rawDir = classifyJoyDir(dp, dr);
    imu_cur_raw_dir = (uint8_t)rawDir;
    if (rawDir != joy_cand_dir) {
      joy_cand_dir = rawDir;
      joy_cand_since_ms = ms;
      if (rawDir != JOY_DIR_LEFT && rawDir != JOY_DIR_RIGHT) joy_hold_repeating = false;
    }
    constexpr uint32_t JOY_LR_DWELL_MS = 25u;
    constexpr uint32_t JOY_FWD_DWELL_MS = 45u;
    constexpr uint32_t JOY_BACK_DWELL_MS = 85u;
    constexpr uint32_t JOY_SAME_DIR_COOLDOWN_MS = 130u;
    constexpr uint32_t JOY_CROSS_DIR_COOLDOWN_MS = 170u;
    constexpr uint32_t JOY_HOLD_INITIAL_MS = 340u;
    constexpr uint32_t JOY_HOLD_REPEAT_MS  = 230u;

    uint32_t needDwell = (joy_cand_dir == JOY_DIR_BACK) ? JOY_BACK_DWELL_MS
                       : ((joy_cand_dir == JOY_DIR_FWD) ? JOY_FWD_DWELL_MS : JOY_LR_DWELL_MS);
    JoyDir stableDir = (joy_cand_dir != JOY_DIR_NONE && (ms - joy_cand_since_ms >= needDwell))
      ? joy_cand_dir : JOY_DIR_NONE;

    uint32_t needCooldown = (stableDir == joy_last_trigger_dir) ? JOY_SAME_DIR_COOLDOWN_MS : JOY_CROSS_DIR_COOLDOWN_MS;
    bool cooldownReady = (joy_last_trigger_ms == 0u) || (ms - joy_last_trigger_ms >= needCooldown);

    bool inMenuLR = (!imu_test_mode && app_mode == 0 &&
                     (nav_state == NAV_HOME_CAROUSEL || nav_state == NAV_SETTINGS_CAROUSEL || nav_state == NAV_SETTINGS_EDIT) &&
                     (stableDir == JOY_DIR_LEFT || stableDir == JOY_DIR_RIGHT));
    bool holdRepeatReady = false;
    if (inMenuLR && !joy_neutral_armed && stableDir == joy_last_trigger_dir) {
      uint32_t sinceLast = ms - joy_last_trigger_ms;
      uint32_t holdInterval = joy_hold_repeating ? JOY_HOLD_REPEAT_MS : JOY_HOLD_INITIAL_MS;
      if (sinceLast >= holdInterval) {
        holdRepeatReady = true;
        joy_hold_repeating = true;
      }
    }

    if (stableDir != JOY_DIR_NONE && ((joy_neutral_armed && cooldownReady) || holdRepeatReady)) {
      imu_last_fired_dir = (uint8_t)stableDir;
      imu_last_fired_ms = ms;
      joy_neutral_armed = false;
      joy_neutral_seen = false;
      joy_last_trigger_dir = stableDir;
      joy_last_trigger_ms = ms;
      joy_last_action_ms = ms;
      if (!imu_test_mode) {
        pushJoyEvent(stableDir);
      }
    }
  }

  // 仅在 PAM8302A 功放硬件上下电 70ms 瞬态屏蔽敲击；持续发声期间 (如烟花连放/流苏沙沙声) 绝不锁死敲击，而是动态抬高门限过滤喇叭微振！
  bool ampPopBusy = (ms - (uint32_t)audio_amp_switch_ms < 70u);
  bool joyBusy    = (ms - (uint32_t)joy_last_action_ms < 260u);
  bool tapAllowed = ((imu_test_mode || (app_mode == 0 && nav_state == NAV_IN_SCENE)) &&
                     ms > imu_boot_ready_ms && !ampPopBusy && !joyBusy && ms >= tap_cooldown_until_ms);

  // 仅在非敲击冲击静默期更新慢速角速度基线，精准区分「手持微晃 (<38 dps)」与「大幅翻转挥舞 (>44 dps)」
  if (shock < 0.025f && jerk < 0.065f) {
    imu_gyro_quiet = imu_gyro_quiet * 0.90f + gyroSum * 0.10f;
  }

  if (tapAllowed) {
    // 敲击后 130ms 回弹保护窗：手持机身被手指敲击瞬间会产生旋转力矩回弹，保护窗内绝不误清空已捕获的第 1 敲！
    bool inTapRecoil = (tap_pending_count > 0 && (ms > last_tap_impulse_ms) && (ms - last_tap_impulse_ms < 130u));
    bool grossRotation = (!inTapRecoil) && (imu_gyro_quiet > 44.0f || (gyroSum > 68.0f && shock < 0.032f));

    if (grossRotation) {
      tap_pending_count = 0;
      tap_motion_block_until_ms = ms + 200u;
    } else if (ms >= tap_motion_block_until_ms &&
               imu_gyro_quiet < 42.0f &&
               (ms > last_tap_impulse_ms) && (ms - last_tap_impulse_ms > 115u)) {
      bool isDesk = (imu_gyro_quiet < 9.5f && gyroSum < 24.0f);
      bool spkOn  = ampActive;
      bool validImpulse = spkOn
        ? (isDesk
            ? ((shock > 0.075f && jerk > 0.175f) || (shock > 0.060f && jerk > 0.29f))
            : (((shock > 0.056f && jerk > 0.135f) || (shock > 0.044f && jerk > 0.24f)) && (jerk > gyroSum * 0.0022f)))
        : (isDesk
            ? ((shock > 0.058f && jerk > 0.135f) || (shock > 0.046f && jerk > 0.25f))
            : (((shock > 0.038f && jerk > 0.086f) || (shock > 0.028f && jerk > 0.18f)) && (jerk > gyroSum * 0.0020f)));

      if (validImpulse) {
        float impForce = constrain(((shock - 0.028f) / 0.145f) * 0.62f + ((jerk - 0.065f) / 0.34f) * 0.38f, 0.05f, 1.0f);
        if (tap_pending_count > 0 && (ms - last_tap_impulse_ms <= 380u)) {
          tap_pending_count++;
          if (impForce > tap_burst_force) tap_burst_force = impForce;
        } else {
          tap_pending_count = 1;
          tap_burst_force = impForce;
          first_tap_impulse_ms = ms;
        }
        last_tap_impulse_ms = ms;

        if (tap_pending_count >= 3) {
          imu_last_tap_ev = 3;
          imu_last_tap_ms = ms;
          imu_last_tap_force = tap_burst_force;
          imu_last_tap_force_ms = ms;
          if (!imu_test_mode) pending_tap_event = 3;
          tap_pending_count = 0;
          tap_cooldown_until_ms = ms + 220u;
        }
      }
    }
    if (tap_pending_count > 0 && (ms > last_tap_impulse_ms) && (ms - last_tap_impulse_ms >= 255u)) {
      imu_last_tap_ev = tap_pending_count;
      imu_last_tap_ms = ms;
      imu_last_tap_force = tap_burst_force;
      imu_last_tap_force_ms = ms;
      if (!imu_test_mode) pending_tap_event = tap_pending_count;
      tap_pending_count = 0;
      tap_cooldown_until_ms = ms + 190u;
    }
  } else {
    tap_pending_count = 0;
  }
}

static inline void sampleUserSw200Hz() {
  static uint8_t sw_deb_cnt = 0;
  static bool sw_stable_down = false;
  static bool sw_c0_long_fired = false;
  static uint32_t sw_c0_down_ms = 0;
  static uint32_t sw_c0_rel_ms = 0;
  static int sw_c0_clicks = 0;

  bool rawDown = (digitalRead(PIN_USER_SW) == LOW);
  if (rawDown) {
    if (sw_deb_cnt < 2) sw_deb_cnt++;
  } else {
    if (sw_deb_cnt > 0) sw_deb_cnt--;
  }
  bool debDown = sw_stable_down ? (sw_deb_cnt > 0) : (sw_deb_cnt >= 2); // 10ms 对称消抖，绝不漏掉清脆短按
  uint32_t now = millis();
  if (debDown && !sw_stable_down) {
    sw_stable_down = true;
    sw_c0_long_fired = false;
    sw_c0_down_ms = now;
    pending_sw_wake = true;
  } else if (debDown && sw_stable_down && !sw_c0_long_fired && (now - sw_c0_down_ms >= 480u)) {
    sw_c0_long_fired = true;
    sw_c0_clicks = 0;
    pending_sw_event = -1;
  } else if (!debDown && sw_stable_down) {
    sw_stable_down = false;
    if (!sw_c0_long_fired) {
      sw_c0_clicks++;
      sw_c0_rel_ms = now;
      if (sw_c0_clicks >= 3) {
        pending_sw_event = 3;
        sw_c0_clicks = 0;
      }
    }
  }
  if ((sw_c0_clicks == 1 || sw_c0_clicks == 2) && !sw_stable_down && (now - sw_c0_rel_ms >= 195u)) {
    pending_sw_event = sw_c0_clicks;
    sw_c0_clicks = 0;
  }
}

void imuTask(void*) {
  for (;;) {
    sampleUserSw200Hz();
    if (mpu_ready) updateMPU200Hz();
#ifdef CYBER_BATTERY_ECO
    vTaskDelay(pdMS_TO_TICKS(10)); // 100Hz 采样：保持敲击与五向摇杆灵敏度同时将 Core 0 I2C 唤醒减半
#else
    vTaskDelay(pdMS_TO_TICKS(5));
#endif
  }
}

void startImuTask() {
  if (imuTaskHandle) return;
  xTaskCreatePinnedToCore(imuTask, "imu_200hz", 3072, nullptr, 4, &imuTaskHandle, 0);
}


} // namespace HostRuntime
