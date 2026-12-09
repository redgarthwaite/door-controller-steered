#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
MCUBOOT_DIR="${MCUBOOT_PATH:-$HOME/esp/mcuboot}"
KEY="$PROJECT_DIR/keys/signing-key.pem"
BOOT_CONF="$PROJECT_DIR/mcuboot/bootloader.conf"

if [ ! -d "$MCUBOOT_DIR" ]; then
    echo "MCUboot not found at $MCUBOOT_DIR"
    echo "Cloning MCUboot..."
    git clone https://github.com/mcu-tools/mcuboot.git "$MCUBOOT_DIR"
    cd "$MCUBOOT_DIR"
    git submodule update --init --recursive
    cd "$PROJECT_DIR"
fi

if [ ! -f "$KEY" ]; then
    echo "Error: Signing key not found at $KEY"
    echo "Run scripts/setup_env.sh first."
    exit 1
fi

cd "$MCUBOOT_DIR/boot/espressif"

cp "$KEY" signing-key.pem

cmake -B build -GNinja \
    -DCMAKE_TOOLCHAIN_FILE="$IDF_PATH/tools/cmake/toolchain-esp32.cmake" \
    -DMCUBOOT_TARGET=esp32 \
    -DESP_SIGN_KEY=signing-key.pem \
    -DMCUBOOT_CONFIG_FILE="$BOOT_CONF"

ninja -C build

rm -f signing-key.pem

echo ""
echo "MCUboot built successfully."
echo "Bootloader binary: $MCUBOOT_DIR/boot/espressif/build/mcuboot_esp32.bin"
echo ""
echo "Flash with:"
echo "  esptool.py --port <PORT> write_flash 0x0 $MCUBOOT_DIR/boot/espressif/build/mcuboot_esp32.bin"
