# Door controller steered


## Project

- ESP32 (ESP32-WROOM-32 DevKitC), ESP-IDF 4.3, FreeRTOS.
- Bootloader is MCUboot, not the ESP-IDF second-stage bootloader.
- Development environment is on a Windows Machine.
- project must be linked to this git repository. https://github.com/redgarthwaite/door-controller-steered.git
- branch name is door-controller-v2

## Commands

- Build: cd firmware && idf.py build
- Flash: idf.py -p <port> flash
- Read serial: python scripts/serial_capture.py --port <port> --seconds 15
  (idf.py monitor needs an interactive terminal)

## Rules

- Check ESP-IDF APIs against the docs for our IDF version or the headers under
  $IDF_PATH/components before using them. Never guess a function signature.
- One FreeRTOS task per job, talking through queues or event groups.
  No busy-wait loops.
- No Wi-Fi credentials or host addresses in code. Use Kconfig or NVS.
- After any firmware change: build, flash, and read serial output before
  saying it works.
- Never print, copy, or commit a signing key.
- Plan first. Do not implement a feature until i approve
- If a bug is found, show it. Plan the change and do not implement until i approve.

## System

- ESP32: MCUboot boots a FreeRTOS app with presence sensor, credential reader, MQTT client, and WebSocket client tasks.
- Laptop: an MQTT broker (such as Mosquitto), a host server (WebSocket endpoint, web UI, access decisions), and a browser dashboard.
- WebSocket (device to server): the continuous presence-distance stream.
- MQTT (both directions): credentials go up, unlock decisions come down, and Last Will reports online/offline.

## Credential Reader

- PN532 NFC/RFID reader using I2C. Use PIN 21 for SDA and PIN 22 for SDL


## Presence sesnor

- LD2410c mmWave sensor using UART2 at 256000 baud. Use PIN 16 for ESP32 Rx and PIN 17 for ESP32 Tx.

## Bootloader (MCUboot)

- MCUboot replaces the ESP-IDF second-stage bootloader.
- Sign app images with imgtool. MCUboot must reject an image that is unsigned or tampered with.
- Show an upgrade: run v1, load a signed v2 into the secondary slot, let MCUboot swap it in, and have v2 confirm itself. Then show that an image that doesn't confirm rolls back on the next reset.
- Show the firmware version on the dashboard.


## Firmware (FreeRTOS)

- Use ESP-IDF with FreeRTOS. Give the presence sensor, LED manager, credential reader, WebSocket, and MQTT their own tasks, communicating through queues or event groups, with no busy-wait loops.
- Set Wi-Fi credentials and host addresses by configuration (menuconfig or NVS), not hard-coded in the repo.
- Recover without rebooting when Wi-Fi drops or the server or broker restarts.

## WebSocket: presence stream

- The device is a WebSocket client of the host server. It streams presence distance as JSON at 10 Hz or faster. Each message carries a sequence number, a timestamp, distance in cm, and the firmware version.
- The dashboard shows a person moving toward or away from the sensor within 500 ms.

## MQTT: credentials and unlock

- Use mosquitto. 
- The device connects to a broker on your laptop, publishes a retained online status, and registers a Last Will of offline. When the board is unplugged, the dashboard shows it offline within the keepalive window.
- On a badge read, the device publishes the credential (card UID and timestamp) at QoS 1. Use SNTP for time sync.
- The host checks the UID against an allow list and publishes a grant or deny to the device at QoS 1. A grant carries the unlock time in seconds (default 5).
- On a grant, the device holds the LED on for the unlock time, relocks, and publishes door state (unlocked, locked). On a deny, it gives visible feedback, such as a quick blink, and stays locked.

## MQTT Topics
| Topic | Direction | QoS | Retained | Payload |
|-------|-----------|-----|----------|---------|
| `door/status` | device→broker | 1 | yes | `"online"` or `"offline"` (LWT) |
| `door/credential` | device→broker | 1 | no | `{"uid":"AABBCCDD","timestamp":1702000000}` |
| `door/command` | host→device | 1 | no | `{"action":"grant","unlock_time":5}` or `{"action":"deny"}` |
| `door/state` | device→broker | 1 | no | `{"state":"locked"}` or `{"state":"unlocked","remaining":N}` |

## Host side

- Use Node.js. The server accepts the device's WebSocket, serves the dashboard, makes the access decision for each credential, and bridges MQTT to the browser.
- The dashboard shows live presence distance (a number plus a rolling chart), the last 5 credential reads with its grant or deny, door state with the unlock countdown, online/offline state, and firmware version. It also has a manual unlock button and a way to edit the allow list.
