# Cybobox 赛博盒子 · 开源 3 合 1 固件一键烧录教程

本目录中的 **`cybobox-open-3in1-v1.0.0.bin`** 为已合并好引导区与分区表的 **`0x0` 单文件一体化固件**（内置：**赛博鱼缸 + 赛博时钟 + 赛博养花 + 系统设置**，适配 `ESP32-S3-WROOM-1-N16R8` 16MB Flash + 8MB OPI PSRAM）。

无需安装 Arduino / VSCode 编译环境，3 步即可刷入！

---

## 方法一：网页浏览器免装软件在线直刷（最简单 · 推荐）

1. 使用电脑 **Chrome** 或 **Edge** 浏览器打开乐鑫官方网页刷机工具：
   - 🔗 **https://espressif.github.io/esptool-js/**
2. 用 **带数据传输功能** 的 Type-C 数据线将主板连接电脑：
   - 点击网页上的 **`Connect`**，在弹出窗口选中 `USB JTAG/serial debug unit`（或 `usbmodem` / `COMx`）连接。
   - *提示：若是全新空白芯片首次插电不断重连，可在上电前短接主板背面 `BOOT` 相关引脚或插稳后重试连接。*
3. 在网页填入烧录参数并刷入：
   - **Flash Address（起始地址）**：必须填 **`0x0`**
   - **File（选择文件）**：选择本文件夹内的 **`cybobox-open-3in1-v1.0.0.bin`**
   - 点击 **`Program`**，等待进度条走完（约 25 秒），拔插一次电源或长按开关开机即点亮！

---

## 方法二：Windows 乐鑫官方 Flash Download Tool 烧录

1. 打开乐鑫 `Flash Download Tool`，芯片选择 **`ESP32-S3`**，WorkMode 选 `Develop`，LoadMode 选 **`USB`**。
2. 第一行勾选并选择 **`cybobox-open-3in1-v1.0.0.bin`**，右侧地址框填 **`0x0`**。
3. 参数选择：`SPI SPEED = 80MHz`，`SPI MODE = DIO`，选择对应 `COM` 口，点击 **`START`** 等待显示 `FINISH`，重新上电即可。

---

## 方法三：macOS / Linux 命令行一行命令刷入（开发者）

```bash
esptool.py --chip esp32s3 --baud 921600 write_flash -z --flash_mode dio --flash_freq 80m --flash_size 16MB 0x0 cybobox-open-3in1-v1.0.0.bin
```
