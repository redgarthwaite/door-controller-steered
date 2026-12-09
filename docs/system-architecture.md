# Door Controller System Architecture

## Firmware Tasks and Queues

The firmware runs five FreeRTOS tasks on the ESP32. Two queues carry structured events between tasks, and one event group gates network-dependent tasks on Wi-Fi connectivity.

| Task | Stack | Priority | Role |
| --- | --- | --- | --- |
| `presence_task` | 4 KB | 5 | Reads LD2410c mmWave sensor over UART2 (256000 baud, GPIO16/17). Parses binary frames, extracts distance. Updates a global variable read by `ws_task`. |
| `credential_task` | 4 KB | 5 | Drives PN532 NFC reader over I2C (0x24, GPIO21/22, 50 kHz). Polls every 200 ms with 1 s debounce. Sends `credential_event_t` to `credential_evt_queue`. |
| `mqtt_task` | 8 KB | 5 | Waits for `WIFI_CONNECTED_BIT`. Publishes status, credentials, and door state. Subscribes to `door/command`. On grant/deny, sends LED commands and starts the auto-relock timer. |
| `ws_task` | 8 KB | 5 | Waits for `WIFI_CONNECTED_BIT`. Sends JSON to the host server at 10 Hz: `{seq, timestamp, distance_cm, fw_version}`. |
| `led_mgr_task` | 2 KB | 4 | Receives `led_cmd_t` from `led_cmd_queue`. GRANT = solid on, DENY = 3× blink, OFF = off. |

**Queues:** `credential_evt_queue` (depth 4) carries NFC tap events from `credential_task` to `mqtt_task`. `led_cmd_queue` (depth 8) carries LED commands from `mqtt_task` to `led_mgr_task`.

**Event group:** `app_event_group` with `WIFI_CONNECTED_BIT` (set by the Wi-Fi event handler on IP acquisition) gates `mqtt_task` and `ws_task` at startup.

**Timer:** `s_lock_timer` is a one-shot FreeRTOS timer started on grant. On expiry it publishes `{"state":"locked"}` and sends `LED_CMD_OFF`.

## MCUboot Partitioning and Image Swap

The ESP32's 4 MB flash is divided into six partitions. MCUboot sits at offset 0x1000 and manages two equal application slots for atomic over-the-air updates with automatic rollback.

| Partition | Type | Offset | Size | Purpose |
| --- | --- | --- | --- | --- |
| nvs | data/nvs | 0xB000 | 16 KB | Non-volatile storage (Wi-Fi credentials, config) |
| phy_init | data/phy | 0xF000 | 4 KB | PHY calibration data |
| ota_0 | app/ota_0 | 0x10000 | 1.75 MB | Primary image slot (running firmware) |
| ota_1 | app/ota_1 | 0x1D0000 | 1.75 MB | Secondary image slot (staged update) |
| scratch | data/0x81 | 0x390000 | 256 KB | MCUboot scratch area for swap operations |
| otadata | data/ota | 0x3D0000 | 8 KB | OTA data partition |

### Signing

Images are signed with RSA-2048 via `imgtool sign`. The signing key lives at `keys/signing-key.pem` and is never committed to the repository. MCUboot validates the signature in about 1 second before booting any image.

### Swap lifecycle

1. **Write:** A new signed image is flashed to the secondary slot (ota_1).
2. **Reboot:** MCUboot detects the new image, validates its RSA-2048 signature, and begins a swap.
3. **Test boot:** MCUboot swaps primary and secondary using the scratch partition (~8 seconds). It sets `copy_done = 0x01` and leaves `image_ok = 0xFF` (unconfirmed). The new image boots from primary.
4. **Confirm:** If `CONFIG_CONFIRM_IMAGE_ON_BOOT` is enabled, the firmware calls `mcuboot_confirm_image()` which writes `image_ok = 0x01` to the trailer. The image is now permanent.
5. **Revert:** If the image never confirms (crash or missing config), MCUboot detects `copy_done = yes, image_ok = unconfirmed` on the next reboot and swaps the old image back automatically.
6. **Tampered image:** If the RSA signature check fails, MCUboot rejects the image and boots the primary slot unchanged.

The trailer lives at the end of the primary slot (offset 0x1CFFF0). Its boot magic (`77 c2 95 f3 60 d2 ef 7f 35 52 50 0f 2c b6 79 80`) identifies a valid MCUboot-managed slot. Writes to the trailer use 4-byte aligned read-modify-write with `CONFIG_SPI_FLASH_DANGEROUS_WRITE_ALLOWED` enabled, since the trailer shares the running app's flash region.

## MQTT Protocol

The ESP32 communicates with the host server through a Mosquitto MQTT broker. All topics use QoS 1 (at least once delivery). The broker URI is configured via Kconfig, not hardcoded.

| Topic | Direction | Retain | Payload | Purpose |
| --- | --- | --- | --- | --- |
| `door/status` | ESP32 → Broker | Yes | `"online"` or `"offline"` | Device availability. Published on connect; LWT publishes `"offline"` on unexpected disconnect. |
| `door/credential` | ESP32 → Broker | No | `{"uid":"AABBCCDD", "timestamp":1733...}` | NFC card tap. UID as hex string, Unix timestamp. |
| `door/state` | ESP32 → Broker | No | `{"state":"locked"}` or `{"state":"unlocked", "remaining":5}` | Current door lock state. Published on grant and on auto-relock timer expiry. |
| `door/command` | Broker → ESP32 | No | `{"action":"grant", "unlock_time":5}` or `{"action":"deny"}` | Server's access decision after checking the allow list. Grant unlocks for N seconds; deny flashes the LED. |

### Last Will and Testament

The MQTT client registers an LWT on connect: topic `door/status`, message `"offline"`, QoS 1, retain enabled, keepalive 10 seconds. If the ESP32 loses connectivity or crashes, the broker automatically publishes the offline status so the dashboard reflects the true device state.

### Access control flow

1. Card tap detected by `credential_task`
2. Event sent through `credential_evt_queue` to `mqtt_task`
3. `mqtt_task` publishes to `door/credential`
4. Host server receives the credential, checks the UID against `allow-list.json`
5. Server publishes grant or deny to `door/command`
6. `mqtt_task` receives the command, sends LED instruction to `led_cmd_queue`, publishes door state
7. On grant, `s_lock_timer` starts; on expiry, door relocks and state is published

## Host Communication

The Node.js server bridges two protocols: it receives presence data over WebSocket and credentials/status over MQTT, then feeds everything to the browser dashboard over a second WebSocket connection.

### WebSocket endpoints

| Endpoint | Direction | Data |
| --- | --- | --- |
| `/ws` | ESP32 → Server | Presence stream at 10 Hz: `{seq, timestamp, distance_cm, fw_version}` |
| `/dashboard` | Server → Browser | On connect: full state snapshot. Then live stream of presence, status, credential, and state events. |

### MQTT bridge

The server subscribes to `door/status`, `door/credential`, and `door/state` (QoS 1). When a credential arrives, it checks the UID against `allow-list.json` and publishes a grant or deny to `door/command`.

### REST API

| Endpoint | Method | Purpose |
| --- | --- | --- |
| `/api/state` | GET | Returns the full current state object |
| `/api/unlock` | POST | Manual unlock — publishes a grant command to `door/command` |
| `/api/allowlist` | GET | Returns the allow list |
| `/api/allowlist` | POST | Updates the allow list (`{allowed_uids:[], default_unlock_time:N}`) |

### Dashboard

Static files served from `host/public/`. The dashboard connects to the `/dashboard` WebSocket and renders device status, door state, a presence distance chart, credential access log, manual unlock button, and an allow list editor.
