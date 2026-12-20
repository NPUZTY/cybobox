#pragma once
/*
 * CyberAquarium Runtime · ST7789 80MHz 原生 GDMA 双通道驱动与 USB 满血检测
 */

namespace HostRuntime {

// ===== ST7789 320x240 原生 80MHz GDMA 乒乓条带驱动 + TE VSync + 省电联动背光 PWM + Core 0 双核异步推屏 =====
SemaphoreHandle_t spiMutex = nullptr;
SemaphoreHandle_t flushReqSem = nullptr;
SemaphoreHandle_t flushIdleSem = nullptr;
SemaphoreHandle_t teSem = nullptr;
TaskHandle_t spiFlushTaskHandle = nullptr;
volatile bool async_spi_ready = false;
volatile bool te_sync_enabled = false;
uint8_t te_timeout_streak = 0;

void IRAM_ATTR lcdTeIsr() {
  if (teSem) {
    BaseType_t hpw = pdFALSE;
    xSemaphoreGiveFromISR(teSem, &hpw);
    if (hpw) portYIELD_FROM_ISR();
  }
}

inline void lcdPollBytes(const uint8_t* data, size_t len, bool isData) {
  spi_device_handle_t dev = lcd_cmd_dev ? lcd_cmd_dev : lcd_spi_dev;
  if (!dev || len == 0) return;
  gpio_set_level((gpio_num_t)PIN_LCD_DC, isData ? 1 : 0);
  gpio_set_level((gpio_num_t)PIN_LCD_CS, 0);
  spi_transaction_t t{};
  t.length = len * 8;
  if (len <= 4) {
    t.flags = SPI_TRANS_USE_TXDATA;
    memcpy(t.tx_data, data, len);
  } else {
    t.tx_buffer = data;
  }
  spi_device_polling_transmit(dev, &t);
  gpio_set_level((gpio_num_t)PIN_LCD_CS, 1);
}

inline void lcdCmd(uint8_t cmd) {
  lcdPollBytes(&cmd, 1, false);
}

inline void lcdData(uint8_t data) {
  lcdPollBytes(&data, 1, true);
}

inline bool isUsbHostConnected() {
  return usb_serial_jtag_is_connected();
}

uint8_t computeEffectiveBrightnessPct() {
  uint8_t eff = lcd_brightness;
  if (!usb_host_connected) {
    if (power_save_mode == 1 && eff > 60) eff = 60;
    else if (power_save_mode == 2 && eff > 35) eff = 35;
    if (power_save_mode == 2 && idle_dimmed && eff > 12) eff = 12;
  }
  return eff;
}

void applyEffectiveBacklight() {
  if (panel_sleeping) {
    ledcWrite(PIN_BL_PWM, 0);
    return;
  }
  uint8_t eff = computeEffectiveBrightnessPct();
  uint32_t pwm = ((uint32_t)eff * 255u + 50u) / 100u;
  ledcWrite(PIN_BL_PWM, pwm);
}

void lcdSetPanelSleep(bool sleep) {
  if (sleep == panel_sleeping) return;
  if (sleep) {
    ledcWrite(PIN_BL_PWM, 0);
    if (async_spi_ready) xSemaphoreTake(flushIdleSem, portMAX_DELAY);
    if (spiMutex) xSemaphoreTake(spiMutex, portMAX_DELAY);
    lcdCmd(0x28); // DISPOFF
    lcdCmd(0x10); // SLPIN (<20uA ST7789 深度休眠)
    if (spiMutex) xSemaphoreGive(spiMutex);
    if (async_spi_ready) xSemaphoreGive(flushIdleSem);
    panel_sleeping = true;
  } else {
    if (async_spi_ready) xSemaphoreTake(flushIdleSem, portMAX_DELAY);
    if (spiMutex) xSemaphoreTake(spiMutex, portMAX_DELAY);
    lcdCmd(0x11); // SLPOUT
    delay(120);
    lcdCmd(0x29); // DISPON
    if (spiMutex) xSemaphoreGive(spiMutex);
    if (async_spi_ready) xSemaphoreGive(flushIdleSem);
    panel_sleeping = false;
    applyEffectiveBacklight();
  }
}

void applyBrightness(uint8_t pct) {
  lcd_brightness = (uint8_t)constrain((int)pct, 10, 100);
  idle_dimmed = false;
  if (panel_sleeping) lcdSetPanelSleep(false);
  else applyEffectiveBacklight();
}

static inline void swapCopyStripToDma(uint16_t* dstDma, const uint16_t* srcFb, int pixelCount) {
  const uint32_t* s32 = (const uint32_t*)srcFb;
  uint32_t* d32 = (uint32_t*)dstDma;
  int n32 = pixelCount >> 1;
  for (int i = 0; i < n32; i++) {
    uint32_t v = s32[i];
    d32[i] = ((v & 0x00FF00FFu) << 8) | ((v & 0xFF00FF00u) >> 8);
  }
}

void lcdTransmitSpiFb() {
  if (!spi_fb || !lcd_spi_dev || !lcd_dma_ready) return;
  if (spiMutex) xSemaphoreTake(spiMutex, portMAX_DELAY);

#ifdef CYBER_LCD_TE_VSYNC
  // 可选硬件 TE VSync 同步（默认关闭以避免 60Hz 面板边缘抖动触发半帧掉档至 30FPS）
  if (te_sync_enabled && teSem) {
    xSemaphoreTake(teSem, 0);
    if (xSemaphoreTake(teSem, pdMS_TO_TICKS(18)) == pdTRUE) {
      te_timeout_streak = 0;
    } else if (++te_timeout_streak >= 3) {
      te_sync_enabled = false;
    }
  }
#endif

  uint32_t t0 = micros();

  static const uint8_t colData[4] = { 0x00, 0x00, (uint8_t)((LCD_W - 1) >> 8), (uint8_t)((LCD_W - 1) & 0xFF) };
  static const uint8_t rowData[4] = { 0x00, 0x00, (uint8_t)((LCD_H - 1) >> 8), (uint8_t)((LCD_H - 1) & 0xFF) };
  lcdCmd(0x2A); lcdPollBytes(colData, 4, true);
  lcdCmd(0x2B); lcdPollBytes(rowData, 4, true);
  lcdCmd(0x2C);

  gpio_set_level((gpio_num_t)PIN_LCD_DC, 1);
  gpio_set_level((gpio_num_t)PIN_LCD_CS, 0);

  constexpr int STRIPS = LCD_H / LCD_DMA_LINES;
  constexpr int STRIP_PIXELS = LCD_W * LCD_DMA_LINES;
  spi_transaction_t trans[2];
  memset(trans, 0, sizeof(trans));
  trans[0].length = LCD_DMA_CHUNK_BYTES * 8;
  trans[0].tx_buffer = dma_buf[0];
  trans[1].length = LCD_DMA_CHUNK_BYTES * 8;
  trans[1].tx_buffer = dma_buf[1];

  // 启动第 0 条带 GDMA 传输
  swapCopyStripToDma(dma_buf[0], spi_fb, STRIP_PIXELS);
  spi_device_queue_trans(lcd_spi_dev, &trans[0], portMAX_DELAY);

  spi_transaction_t* retTrans = nullptr;
  for (int s = 1; s < STRIPS; s++) {
    int cur = s & 1;
    // 在后台 GDMA 发送上一条带的同时，提前把当前条带字节翻转填入另一块内部 DMA 缓冲
    swapCopyStripToDma(dma_buf[cur], spi_fb + s * STRIP_PIXELS, STRIP_PIXELS);
    spi_device_queue_trans(lcd_spi_dev, &trans[cur], portMAX_DELAY);
    // 回收上一条带完成事件，确保下一轮覆写安全且 Core 0 在等待时自动休眠
    spi_device_get_trans_result(lcd_spi_dev, &retTrans, portMAX_DELAY);
  }
  // 等待最后一条带完成
  spi_device_get_trans_result(lcd_spi_dev, &retTrans, portMAX_DELAY);

  gpio_set_level((gpio_num_t)PIN_LCD_CS, 1);

  float ms = (float)(micros() - t0) * 0.001f;
  stat_spi_ms = (stat_spi_ms <= 0.1f) ? ms : (stat_spi_ms * 0.85f + ms * 0.15f);
  if (spiMutex) xSemaphoreGive(spiMutex);
}

void spiFlushTask(void*) {
  for (;;) {
    if (xSemaphoreTake(flushReqSem, portMAX_DELAY) == pdTRUE) {
      lcdTransmitSpiFb();
      xSemaphoreGive(flushIdleSem);
    }
  }
}

void startAsyncSpiTask() {
  if (async_spi_ready) return;
  spiMutex = xSemaphoreCreateMutex();
  flushReqSem = xSemaphoreCreateBinary();
  flushIdleSem = xSemaphoreCreateBinary();
  if (spiMutex && flushReqSem && flushIdleSem) {
    xSemaphoreGive(flushIdleSem);
    BaseType_t rc = xTaskCreatePinnedToCore(
      spiFlushTask, "lcd_spi", 4096, nullptr, 3, &spiFlushTaskHandle, 0
    );
    if (rc == pdPASS) {
      async_spi_ready = true;
    }
  }
}

void applyLcdRotation(uint8_t idx) {
  lcd_madctl_idx = idx % 4;
  if (async_spi_ready) xSemaphoreTake(flushIdleSem, portMAX_DELAY);
  if (spiMutex) xSemaphoreTake(spiMutex, portMAX_DELAY);
  lcdCmd(0x36);
  lcdData(MADCTL_TABLE[lcd_madctl_idx]);
  if (spiMutex) xSemaphoreGive(spiMutex);
  if (async_spi_ready) xSemaphoreGive(flushIdleSem);
}

void lcdInit(uint8_t initialMadctlIdx, uint8_t targetBriPct) {
  lcd_madctl_idx = initialMadctlIdx % 4;
  lcd_brightness = (uint8_t)constrain((int)targetBriPct, 10, 100);

  pinMode(PIN_LCD_CS, OUTPUT);
  pinMode(PIN_LCD_DC, OUTPUT);
  pinMode(PIN_LCD_RST, OUTPUT);
  gpio_set_level((gpio_num_t)PIN_LCD_CS, 1);
  gpio_set_level((gpio_num_t)PIN_LCD_DC, 1);

  gpio_set_level((gpio_num_t)PIN_LCD_RST, 1); delay(10);
  gpio_set_level((gpio_num_t)PIN_LCD_RST, 0); delay(20);
  gpio_set_level((gpio_num_t)PIN_LCD_RST, 1); delay(120);

  // 分配双块内部 SRAM DMA 乒乓条带缓冲 (各 15.36KB，共 30.72KB)
  if (!dma_buf[0]) dma_buf[0] = (uint16_t*)heap_caps_malloc(LCD_DMA_CHUNK_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  if (!dma_buf[1]) dma_buf[1] = (uint16_t*)heap_caps_malloc(LCD_DMA_CHUNK_BYTES, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  lcd_dma_ready = (dma_buf[0] != nullptr && dma_buf[1] != nullptr);

  // 初始化 ESP32-S3 原生 SPI2 (FSPI IOMUX 直连脚 SCK=12, MOSI=11) + GDMA 自动通道
  spi_bus_config_t buscfg{};
  buscfg.mosi_io_num = PIN_LCD_MOSI;
  buscfg.miso_io_num = -1;
  buscfg.sclk_io_num = PIN_LCD_SCK;
  buscfg.quadwp_io_num = -1;
  buscfg.quadhd_io_num = -1;
  buscfg.max_transfer_sz = LCD_DMA_CHUNK_BYTES + 64;
  spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO);

  // 1) 26MHz 安全命令设备句柄（ST7789 初始化、窗口设定、旋转与休眠命令 100% 稳定不丢包）
  spi_device_interface_config_t cmdcfg{};
  cmdcfg.clock_speed_hz = 26000000;
  cmdcfg.mode = 0;
  cmdcfg.spics_io_num = -1;
  cmdcfg.queue_size = 2;
  cmdcfg.flags = SPI_DEVICE_NO_DUMMY;
  spi_bus_add_device(SPI2_HOST, &cmdcfg, &lcd_cmd_dev);

  // 2) 80MHz 高速 GDMA 像素流设备句柄（专用于 10 条带乒乓刷屏）
  spi_device_interface_config_t devcfg{};
  devcfg.clock_speed_hz = CYBER_LCD_SPI_HZ;
  devcfg.mode = 0;
  devcfg.spics_io_num = -1; // 手动片选，整帧 10 条带连续 RAMWR 零 CS 抖动
  devcfg.queue_size = 4;
  devcfg.flags = SPI_DEVICE_NO_DUMMY;
  spi_bus_add_device(SPI2_HOST, &devcfg, &lcd_spi_dev);

  lcdCmd(0x01); delay(120);
  lcdCmd(0x11); delay(120);
  lcdCmd(0x3A); lcdData(0x55); // RGB565
  lcdCmd(0x36); lcdData(MADCTL_TABLE[lcd_madctl_idx]); // 开机第一帧即按默认标准正像 0x60 初始化!
  lcdCmd(0x21);                // INVON (IPS Normally Black #000000)
#ifdef CYBER_LCD_TE_VSYNC
  lcdCmd(0x35); lcdData(0x00); // TEON (V-Blank Tearing Effect 硬件防撕裂输出至 GPIO15)
#endif
  lcdCmd(0x13);
  lcdCmd(0x29); delay(20);

#ifdef CYBER_LCD_TE_VSYNC
  if (!teSem) teSem = xSemaphoreCreateBinary();
  if (teSem) {
    pinMode(PIN_LCD_TE, INPUT);
    attachInterrupt(digitalPinToInterrupt(PIN_LCD_TE), lcdTeIsr, RISING);
    te_timeout_streak = 0;
    te_sync_enabled = true;
  }
#endif

  ledcAttach(PIN_BL_PWM, 20000, 8);
  int targetPwm = ((int)computeEffectiveBrightnessPct() * 255 + 50) / 100;
  for (int b = 0; b <= targetPwm; b += 16) {
    ledcWrite(PIN_BL_PWM, b);
    delay(5);
  }
  ledcWrite(PIN_BL_PWM, targetPwm);
}

void lcdFlush(bool waitComplete = false) {
  if (!work_fb || !spi_fb) return;
  if (async_spi_ready) {
    xSemaphoreTake(flushIdleSem, portMAX_DELAY);
  }

  // 仅当双缓冲独立时极速拷贝快照给 Core 0（字节序翻转卸载到 Core 0 GDMA 乒乓流水线）
  if (work_fb != spi_fb) {
    memcpy(spi_fb, work_fb, LCD_W * LCD_H * sizeof(uint16_t));
  }

  if (!async_spi_ready) {
    lcdTransmitSpiFb();
    return;
  }

  if (waitComplete) {
    lcdTransmitSpiFb();
    xSemaphoreGive(flushIdleSem);
  } else {
    xSemaphoreGive(flushReqSem);
  }
}


} // namespace HostRuntime
