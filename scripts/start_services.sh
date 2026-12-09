#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
MOSQUITTO_PID=""

cleanup() {
    if [ -n "$MOSQUITTO_PID" ]; then
        echo "Stopping Mosquitto (PID $MOSQUITTO_PID) ..."
        kill "$MOSQUITTO_PID" 2>/dev/null || true
    fi
}
trap cleanup EXIT

echo "Starting Mosquitto broker ..."
mosquitto -c "$SCRIPT_DIR/mosquitto.conf" -d &
MOSQUITTO_PID=$!
echo "Mosquitto started (PID $MOSQUITTO_PID)"

echo "Starting host server ..."
cd "$PROJECT_DIR/host"
node server.js
