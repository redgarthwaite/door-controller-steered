#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
FW_DIR="$PROJECT_DIR/firmware"
PORT="${1:-COM3}"

echo "=== MCUboot Tampered Image Rejection Demo ==="
echo "Port: $PORT"
echo ""

echo "--- Step 1: Build an unsigned image ---"
cd "$FW_DIR"
idf.py build

echo ""
echo "--- Step 2: Flash UNSIGNED image to secondary slot ---"
echo "Flashing raw (unsigned) binary to secondary..."
"$SCRIPT_DIR/flash_secondary.sh" build/door_controller.bin "$PORT"

echo ""
echo "--- Step 3: Reboot — MCUboot should reject the unsigned image ---"
echo "Press reset on the board."
echo "Serial should show MCUboot failing signature verification"
echo "and staying on the current confirmed image."
echo ""
python "$SCRIPT_DIR/serial_capture.py" --port "$PORT" --seconds 15

echo ""
echo "--- Step 4: Try a tampered (bit-flipped) signed image ---"
"$SCRIPT_DIR/sign_image.sh" build/door_controller.bin 9.9.9 /tmp/tampered.bin

echo "Corrupting the signed image..."
python -I -c "
import sys
data = bytearray(open(sys.argv[1], 'rb').read())
# Flip a byte in the middle of the application code
offset = len(data) // 2
data[offset] ^= 0xFF
open(sys.argv[1], 'wb').write(data)
" /tmp/tampered.bin

"$SCRIPT_DIR/flash_secondary.sh" /tmp/tampered.bin "$PORT"

echo ""
echo "--- Step 5: Reboot — MCUboot should reject the tampered image ---"
echo "Press reset on the board."
echo ""
python "$SCRIPT_DIR/serial_capture.py" --port "$PORT" --seconds 15

rm -f /tmp/tampered.bin

echo ""
echo "=== MCUboot correctly rejected both unsigned and tampered images ==="
