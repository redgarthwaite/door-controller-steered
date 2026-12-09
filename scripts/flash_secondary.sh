#!/bin/bash
set -e

IMAGE="$1"
PORT="$2"

if [ -z "$IMAGE" ] || [ -z "$PORT" ]; then
    echo "Usage: $0 <signed_image> <port>"
    echo "Example: $0 build/app-v2-signed.bin COM3"
    exit 1
fi

if [ ! -f "$IMAGE" ]; then
    echo "Error: Image file not found: $IMAGE"
    exit 1
fi

# Secondary slot (ota_1) offset in the partition table
SECONDARY_OFFSET=0x1F0000

echo "Flashing $IMAGE to secondary slot at offset $SECONDARY_OFFSET on $PORT ..."
esptool.py --port "$PORT" write_flash "$SECONDARY_OFFSET" "$IMAGE"
echo "Done. Reboot the device to trigger MCUboot swap."
