# MCUboot Integration for ESP32

## Prerequisites

Run `scripts/setup_env.sh` first. It installs ESP-IDF v4.3, imgtool, and
generates the RSA-2048 signing key at `keys/signing-key.pem`.

## Building MCUboot

```bash
scripts/build_mcuboot.sh
```

This clones MCUboot (if needed), copies the bootloader config from
`mcuboot/bootloader.conf`, builds for ESP32 with RSA-2048 signing, and
prints the flash command.

## Flashing the Bootloader

```bash
esptool.py --port COM3 write_flash 0x0 ~/esp/mcuboot/boot/espressif/build/mcuboot_esp32.bin
```

## Partition Layout

| Offset     | Size     | Name     | Purpose                 |
|------------|----------|----------|-------------------------|
| 0x0        | 0x10000  | boot     | MCUboot bootloader      |
| 0x9000     | 0x6000   | nvs      | Non-volatile storage    |
| 0xF000     | 0x1000   | phy_init | PHY calibration         |
| 0x10000    | 0x1C0000 | ota_0    | Primary app slot        |
| 0x1D0000   | 0x1C0000 | ota_1    | Secondary (upgrade) slot|
| 0x390000   | 0x40000  | scratch  | MCUboot swap scratch    |
| 0x3D0000   | 0x2000   | otadata  | OTA state tracking      |

## Demo Scripts

### Full Upgrade (v1 → v2)

```bash
scripts/demo_upgrade.sh COM3
```

Builds v1, flashes MCUboot + v1, then builds v2, flashes to secondary,
and reboots. MCUboot swaps v2 in. v2 confirms itself on boot.

### Rollback (unconfirmed image)

```bash
scripts/demo_rollback.sh COM3
```

Builds an image with `CONFIG_CONFIRM_IMAGE_ON_BOOT` disabled. After
swap, the image runs once without confirming. On the next reset, MCUboot
rolls back to the previous confirmed image.

### Tampered Image Rejection

```bash
scripts/demo_tampered.sh COM3
```

Flashes an unsigned binary and a bit-flipped signed binary to the
secondary slot. MCUboot rejects both — the serial log shows signature
verification failure, and the device stays on the current image.

## Manual Workflow

1. **Build and sign v1:**
   ```bash
   cd firmware && idf.py build
   ../scripts/sign_image.sh build/door_controller.bin 1.0.0 build/app-v1-signed.bin
   ```

2. **Flash bootloader + v1:**
   ```bash
   esptool.py --port COM3 write_flash 0x0 ~/esp/mcuboot/boot/espressif/build/mcuboot_esp32.bin
   esptool.py --port COM3 write_flash 0x10000 build/app-v1-signed.bin
   ```

3. **Build and sign v2:**
   Edit `version.h` to 2.0.0, then:
   ```bash
   idf.py build
   ../scripts/sign_image.sh build/door_controller.bin 2.0.0 build/app-v2-signed.bin
   ```

4. **Flash v2 to secondary and reboot:**
   ```bash
   ../scripts/flash_secondary.sh build/app-v2-signed.bin COM3
   ```
   Press reset. MCUboot swaps v2 in.

5. **Image confirmation:** v2 calls `mcuboot_confirm_image()` on boot
   (when `CONFIG_CONFIRM_IMAGE_ON_BOOT=y`). This marks the image as
   valid so MCUboot keeps it.

6. **Rollback demo:** Build with `CONFIG_CONFIRM_IMAGE_ON_BOOT` disabled
   (`idf.py -D CONFIG_CONFIRM_IMAGE_ON_BOOT= build`). Flash to
   secondary, reboot twice — first boot runs the unconfirmed image,
   second boot rolls back.
