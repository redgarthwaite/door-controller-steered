# Door Controller

ESP32-based access control system with NFC credential reader, mmWave presence sensor, MCUboot secure boot, and a Node.js dashboard.

## Hardware

- **MCU:** ESP32-WROOM-32 DevKitC
- **NFC Reader:** PN532 via I2C (SDA = GPIO 21, SCL = GPIO 22)
- **Presence Sensor:** LD2410c mmWave via UART2 at 256000 baud (ESP32 RX = GPIO 16, TX = GPIO 17)
- **Lock indicator:** Built-in LED on GPIO 2

## Prerequisites

| Tool | Version | Purpose |
|------|---------|---------|
| [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/v4.3/esp32/get-started/) | v4.3 | ESP32 toolchain and SDK |
| [Python 3](https://www.python.org/) | 3.6+ | ESP-IDF build system, serial capture |
| [imgtool](https://pypi.org/project/imgtool/) | latest | MCUboot image signing |
| [Node.js](https://nodejs.org/) | 16+ | Host server and dashboard |
| [Mosquitto](https://mosquitto.org/download/) | latest | MQTT broker |

## Quick Start

### 1. Clone the repo

```bash
git clone https://github.com/redgarthwaite/door-controller-steered.git
cd door-controller-steered
```

### 2. Run the setup script

The setup script installs ESP-IDF v4.3 (if not already present), `imgtool`, clones MCUboot, generates an RSA-2048 signing key, and installs host-side npm dependencies:

```bash
scripts/setup_env.sh
```

> **Note:** Mosquitto and Node.js must be installed manually if they are not already on your system. The script will tell you if they are missing.

After setup, source the ESP-IDF environment in every new terminal:

```bash
. ~/esp/esp-idf/export.sh
```

### 3. Configure the firmware

Set your Wi-Fi credentials, MQTT broker address, and WebSocket server address through `menuconfig`:

```bash
cd firmware
idf.py menuconfig
```

Navigate to **Door Controller Configuration** and set:

| Setting | Description | Example |
|---------|-------------|---------|
| WiFi SSID | Your network name | `MyNetwork` |
| WiFi Password | Your network password | `MyPassword` |
| MQTT Broker URI | Broker address on your laptop | `mqtt://192.168.1.100:1883` |
| WebSocket Server URI | Host server WebSocket endpoint | `ws://192.168.1.100:3000/ws` |
| SNTP Server | Time sync server | `pool.ntp.org` |
| Default unlock time | Seconds to hold unlock | `5` |

### 4. Build the firmware

```bash
cd firmware
idf.py build
```

### 5. Build and flash MCUboot

MCUboot replaces the default ESP-IDF second-stage bootloader:

```bash
scripts/build_mcuboot.sh
```

Flash the bootloader to offset 0x0:

```bash
esptool.py --port <PORT> write_flash 0x0 ~/esp/mcuboot/boot/espressif/build/mcuboot_esp32.bin
```

### 6. Sign and flash the application

Sign the built firmware image:

```bash
scripts/sign_image.sh firmware/build/door_controller.bin 1.0.0 firmware/build/app-signed.bin
```

Flash it to the primary slot (offset 0x10000):

```bash
esptool.py --port <PORT> write_flash 0x10000 firmware/build/app-signed.bin
```

> Replace `<PORT>` with your serial port, e.g. `COM3` on Windows or `/dev/ttyUSB0` on Linux.

### 7. Start the host services

In a separate terminal, start the Mosquitto broker and the Node.js host server:

```bash
scripts/start_services.sh
```

Or start them individually:

```bash
# Terminal 1 - MQTT broker
mosquitto -c scripts/mosquitto.conf

# Terminal 2 - Host server
cd host
npm install
node server.js
```

The dashboard is served at **http://localhost:3000**.

### 8. Verify

Read serial output from the ESP32 to confirm it boots, connects to Wi-Fi, and reaches the broker:

```bash
python scripts/serial_capture.py --port <PORT> --seconds 15
```

## OTA Firmware Upgrade

MCUboot supports over-the-air upgrades with automatic rollback.

### Upgrade from v1 to v2

1. Edit `firmware/main/version.h` to the new version.
2. Rebuild and sign:
   ```bash
   cd firmware && idf.py build
   ../scripts/sign_image.sh build/door_controller.bin 2.0.0 build/app-v2-signed.bin
   ```
3. Flash v2 to the secondary slot and reboot:
   ```bash
   ../scripts/flash_secondary.sh build/app-v2-signed.bin <PORT>
   ```
4. On reset, MCUboot swaps v2 in. The app confirms itself on boot (when `CONFIG_CONFIRM_IMAGE_ON_BOOT=y`).

### Rollback demo

Build with image confirmation disabled, flash to secondary, and reboot twice. The unconfirmed image runs once, then MCUboot rolls back:

```bash
scripts/demo_rollback.sh <PORT>
```

### Tampered image rejection

```bash
scripts/demo_tampered.sh <PORT>
```

Flashes an unsigned and a bit-flipped binary. MCUboot rejects both.

See [mcuboot/README.md](mcuboot/README.md) for the full MCUboot reference.

## Partition Layout

| Offset | Size | Name | Purpose |
|--------|------|------|---------|
| 0x0 | 64 KB | boot | MCUboot bootloader |
| 0x9000 | 24 KB | nvs | Non-volatile storage |
| 0xF000 | 4 KB | phy_init | PHY calibration |
| 0x10000 | 1792 KB | ota_0 | Primary app slot |
| 0x1D0000 | 1792 KB | ota_1 | Secondary (upgrade) slot |
| 0x390000 | 256 KB | scratch | MCUboot swap scratch |
| 0x3D0000 | 8 KB | otadata | OTA state tracking |

## MQTT Topics

| Topic | Direction | QoS | Retained | Payload |
|-------|-----------|-----|----------|---------|
| `door/status` | device -> broker | 1 | yes | `"online"` or `"offline"` (LWT) |
| `door/credential` | device -> broker | 1 | no | `{"uid":"AABBCCDD","timestamp":1702000000}` |
| `door/command` | host -> device | 1 | no | `{"action":"grant","unlock_time":5}` or `{"action":"deny"}` |
| `door/state` | device -> broker | 1 | no | `{"state":"locked"}` or `{"state":"unlocked","remaining":N}` |

## Project Structure

```
door-controller-steered/
  firmware/           ESP32 application (ESP-IDF + FreeRTOS)
    main/             Source files (app_main, tasks, drivers)
    partitions.csv    Partition table
    sdkconfig.defaults
  host/               Node.js server and web dashboard
    server.js         WebSocket + MQTT bridge
    public/           Dashboard UI
    allow-list.json   Authorized card UIDs
  mcuboot/            MCUboot bootloader config and docs
  scripts/            Build, flash, sign, and demo scripts
  keys/               Signing key (generated, not committed)
```

## Scripts Reference

| Script | Purpose |
|--------|---------|
| `scripts/setup_env.sh` | Install ESP-IDF, imgtool, MCUboot, generate signing key |
| `scripts/build_mcuboot.sh` | Build the MCUboot bootloader |
| `scripts/sign_image.sh` | Sign a firmware binary with imgtool |
| `scripts/flash_secondary.sh` | Flash a signed image to the secondary OTA slot |
| `scripts/serial_capture.py` | Capture serial output from the ESP32 |
| `scripts/start_services.sh` | Start Mosquitto and the host server |
| `scripts/demo_upgrade.sh` | End-to-end v1 -> v2 upgrade demo |
| `scripts/demo_rollback.sh` | Demonstrate rollback of unconfirmed image |
| `scripts/demo_tampered.sh` | Demonstrate rejection of tampered images |
