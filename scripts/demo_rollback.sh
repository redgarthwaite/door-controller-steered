#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
FW_DIR="$PROJECT_DIR/firmware"
PORT="${1:-COM3}"

echo "=== MCUboot Rollback Demo ==="
echo "Port: $PORT"
echo ""
echo "This demo builds an image that does NOT confirm itself."
echo "MCUboot will swap it in, run it once, then roll back on the next reset."
echo ""

echo "--- Step 1: Build unconfirmed image ---"
cd "$FW_DIR"

cat > main/version.h << 'HEADER'
#pragma once
#define FW_VERSION_MAJOR 2
#define FW_VERSION_MINOR 0
#define FW_VERSION_PATCH 0
#define FW_VERSION_STR "2.0.0-noconfirm"
HEADER

idf.py -D CONFIG_CONFIRM_IMAGE_ON_BOOT= build
"$SCRIPT_DIR/sign_image.sh" build/door_controller.bin 2.0.0 build/app-noconfirm-signed.bin

echo ""
echo "--- Step 2: Flash to secondary slot ---"
"$SCRIPT_DIR/flash_secondary.sh" build/app-noconfirm-signed.bin "$PORT"

echo ""
echo "--- Step 3: First reboot — MCUboot swaps in unconfirmed image ---"
echo "Press reset on the board."
echo "Serial should show v2.0.0-noconfirm booting WITHOUT confirmation."
echo ""
python "$SCRIPT_DIR/serial_capture.py" --port "$PORT" --seconds 15

echo ""
echo "--- Step 4: Second reboot — MCUboot rolls back ---"
echo "Press reset again."
echo "Serial should show MCUboot reverting to the previous confirmed image."
echo ""
python "$SCRIPT_DIR/serial_capture.py" --port "$PORT" --seconds 15

echo ""
echo "=== Rollback complete. Previous confirmed version should be running. ==="
echo ""
echo "To restore version.h:"
echo "  git checkout firmware/main/version.h"
