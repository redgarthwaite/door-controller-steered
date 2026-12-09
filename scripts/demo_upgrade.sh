#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
FW_DIR="$PROJECT_DIR/firmware"
PORT="${1:-COM3}"

echo "=== MCUboot Upgrade Demo ==="
echo "Port: $PORT"
echo ""

echo "--- Step 1: Build and sign v1 (confirms itself) ---"
cd "$FW_DIR"

cat > main/version.h << 'HEADER'
#pragma once
#define FW_VERSION_MAJOR 1
#define FW_VERSION_MINOR 0
#define FW_VERSION_PATCH 0
#define FW_VERSION_STR "1.0.0"
HEADER

idf.py build
"$SCRIPT_DIR/sign_image.sh" build/door_controller.bin 1.0.0 build/app-v1-signed.bin

echo ""
echo "--- Step 2: Flash MCUboot + v1 ---"
echo "Flashing bootloader..."
esptool.py --port "$PORT" write_flash 0x0 "$(cat "$PROJECT_DIR/mcuboot/.bootloader_path" 2>/dev/null || echo "$HOME/esp/mcuboot/boot/espressif/build/mcuboot_esp32.bin")"
echo "Flashing v1 to primary slot..."
esptool.py --port "$PORT" write_flash 0x10000 build/app-v1-signed.bin

echo ""
echo "--- Step 3: Verify v1 boots ---"
echo "Read serial for 15 seconds to see MCUboot verification and v1 boot..."
python "$SCRIPT_DIR/serial_capture.py" --port "$PORT" --seconds 15

echo ""
echo "--- Step 4: Build and sign v2 ---"
cat > main/version.h << 'HEADER'
#pragma once
#define FW_VERSION_MAJOR 2
#define FW_VERSION_MINOR 0
#define FW_VERSION_PATCH 0
#define FW_VERSION_STR "2.0.0"
HEADER

idf.py build
"$SCRIPT_DIR/sign_image.sh" build/door_controller.bin 2.0.0 build/app-v2-signed.bin

echo ""
echo "--- Step 5: Flash v2 to secondary slot ---"
"$SCRIPT_DIR/flash_secondary.sh" build/app-v2-signed.bin "$PORT"

echo ""
echo "--- Step 6: Reboot to trigger MCUboot swap ---"
echo "Press reset on the board, or power cycle."
echo "MCUboot will swap v2 into the primary slot."
echo ""
echo "Read serial to see the upgrade..."
python "$SCRIPT_DIR/serial_capture.py" --port "$PORT" --seconds 20

echo ""
echo "=== Upgrade complete. Dashboard should show v2.0.0 ==="
echo ""
echo "To restore version.h to v1:"
echo "  git checkout firmware/main/version.h"
