#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
IDF_DIR="${IDF_PATH:-$HOME/esp/esp-idf}"
KEYS_DIR="$PROJECT_DIR/keys"

STATUS_OK=()
STATUS_MANUAL=()

echo "=== Door Controller Environment Setup ==="
echo ""

# ESP-IDF
if [ -d "$IDF_DIR" ] && [ -f "$IDF_DIR/export.sh" ]; then
    echo "[OK] ESP-IDF found at $IDF_DIR"
    STATUS_OK+=("ESP-IDF")
else
    echo "[INSTALL] Cloning ESP-IDF v4.3 to $IDF_DIR ..."
    mkdir -p "$(dirname "$IDF_DIR")"
    git clone --recursive --branch v4.3 https://github.com/espressif/esp-idf.git "$IDF_DIR"
    cd "$IDF_DIR"
    ./install.sh
    cd "$PROJECT_DIR"
    echo "[OK] ESP-IDF v4.3 installed"
    STATUS_OK+=("ESP-IDF")
fi

# imgtool (MCUboot image signing)
if pip show imgtool > /dev/null 2>&1; then
    echo "[OK] imgtool is installed"
    STATUS_OK+=("imgtool")
else
    echo "[INSTALL] Installing imgtool ..."
    pip install imgtool
    echo "[OK] imgtool installed"
    STATUS_OK+=("imgtool")
fi

# Mosquitto
if command -v mosquitto > /dev/null 2>&1; then
    echo "[OK] Mosquitto is installed"
    STATUS_OK+=("Mosquitto")
else
    echo "[MANUAL] Mosquitto not found."
    echo "  Download from: https://mosquitto.org/download/"
    echo "  Install and add to PATH."
    STATUS_MANUAL+=("Mosquitto")
fi

# Node.js
if command -v node > /dev/null 2>&1; then
    echo "[OK] Node.js $(node --version) is installed"
    STATUS_OK+=("Node.js")
else
    echo "[MANUAL] Node.js not found."
    echo "  Download from: https://nodejs.org/"
    STATUS_MANUAL+=("Node.js")
fi

# Host npm dependencies
if [ -f "$PROJECT_DIR/host/package.json" ]; then
    echo "[INSTALL] Installing host dependencies ..."
    cd "$PROJECT_DIR/host"
    npm install
    cd "$PROJECT_DIR"
    echo "[OK] Host dependencies installed"
    STATUS_OK+=("Host deps")
fi

# MCUboot
MCUBOOT_DIR="${MCUBOOT_PATH:-$HOME/esp/mcuboot}"
if [ -d "$MCUBOOT_DIR" ]; then
    echo "[OK] MCUboot found at $MCUBOOT_DIR"
    STATUS_OK+=("MCUboot")
else
    echo "[INSTALL] Cloning MCUboot ..."
    git clone https://github.com/mcu-tools/mcuboot.git "$MCUBOOT_DIR"
    cd "$MCUBOOT_DIR"
    git submodule update --init --recursive
    cd "$PROJECT_DIR"
    echo "[OK] MCUboot cloned"
    STATUS_OK+=("MCUboot")
fi

# Signing key
mkdir -p "$KEYS_DIR"
if [ -f "$KEYS_DIR/signing-key.pem" ]; then
    echo "[OK] Signing key exists"
    STATUS_OK+=("Signing key")
else
    echo "[GENERATE] Creating RSA-2048 signing key ..."
    imgtool keygen -k "$KEYS_DIR/signing-key.pem" -t rsa-2048
    echo "[OK] Signing key generated at keys/signing-key.pem"
    STATUS_OK+=("Signing key")
fi

# Source ESP-IDF
echo ""
echo "Sourcing ESP-IDF environment ..."
. "$IDF_DIR/export.sh"

echo ""
echo "=== Setup Summary ==="
echo "Ready: ${STATUS_OK[*]}"
if [ ${#STATUS_MANUAL[@]} -gt 0 ]; then
    echo "Needs manual install: ${STATUS_MANUAL[*]}"
fi
echo ""
echo "To re-source ESP-IDF in a new shell:"
echo "  . $IDF_DIR/export.sh"
