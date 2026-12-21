#!/usr/bin/env bash
set -euo pipefail

# Cybobox 开源 3合1 + Lua 5.4 引擎 一键编译与 0x0 合并固件脚本
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SKETCH_DIR="${SCRIPT_DIR}/cybobox_open"
BUILD_PATH="/tmp/cybobox-open-build"
EXPORT_PATH="/tmp/cybobox-open-out"
OUT_BIN="${SCRIPT_DIR}/../cybobox-open-3in1-v1.1.0.bin"
FQBN="esp32:esp32:esp32s3:USBMode=hwcdc,CDCOnBoot=cdc,FlashSize=16M,PartitionScheme=app3M_fat9M_16MB,PSRAM=opi"

mkdir -p "$BUILD_PATH" "$EXPORT_PATH"

arduino-cli compile \
  --fqbn "$FQBN" \
  --build-property "compiler.cpp.extra_flags=-O3 -mtext-section-literals" \
  --build-property "compiler.c.extra_flags=-O3 -mtext-section-literals" \
  --build-property "upload.maximum_size=5242880" \
  --build-path "$BUILD_PATH" \
  --output-dir "$EXPORT_PATH" \
  "$SKETCH_DIR"

ESPTOOL_BIN="$(command -v esptool || command -v esptool.py || find "$HOME/Library/Arduino15/packages/esp32/tools/esptool_py" -name esptool -type f 2>/dev/null | head -n 1)"
BOOT_APP0_BIN="${BUILD_PATH}/boot_app0.bin"
if [ ! -f "$BOOT_APP0_BIN" ]; then
  BOOT_APP0_BIN="$(find "$HOME/Library/Arduino15/packages/esp32/hardware/esp32" -name boot_app0.bin -type f 2>/dev/null | head -n 1)"
fi

"$ESPTOOL_BIN" --chip esp32s3 merge-bin \
  -o "$OUT_BIN" \
  --flash-mode dio \
  --flash-freq 80m \
  --flash-size 16MB \
  0x0 "${EXPORT_PATH}/cybobox_open.ino.bootloader.bin" \
  0x8000 "${EXPORT_PATH}/cybobox_open.ino.partitions.bin" \
  0xe000 "$BOOT_APP0_BIN" \
  0x10000 "${EXPORT_PATH}/cybobox_open.ino.bin"

echo "✅ 编译并导出成功: $OUT_BIN"
ls -lh "$OUT_BIN"
