# MCUboot Integration for ESP32

## Building MCUboot

```bash
git clone https://github.com/mcu-tools/mcuboot.git ~/esp/mcuboot
cd ~/esp/mcuboot/boot/espressif

# Copy the project signing key
cp /path/to/door-controller-steered/keys/signing-key.pem .

# Configure for ESP32 with RSA-2048 signature verification
# Edit port/esp32/bootloader.conf if needed:
#   CONFIG_ESP_SIGN_RSA=y
#   CONFIG_ESP_SIGN_RSA_LEN=2048

# Build
cmake -B build -GNinja -DCMAKE_TOOLCHAIN_FILE=$IDF_PATH/tools/cmake/toolchain-esp32.cmake \
    -DMCUBOOT_TARGET=esp32 \
    -DESP_SIGN_KEY=signing-key.pem
ninja -C build
```

## Flashing the Bootloader

```bash
esptool.py --port COM3 write_flash 0x0 build/mcuboot_esp32.bin
```

## Partition Layout

| Offset     | Size   | Name        | Purpose                |
|------------|--------|-------------|------------------------|
| 0x0        | 0x10000 | bootloader | MCUboot                |
| 0x10000    | 0x1E0000| ota_0      | Primary app slot       |
| 0x1F0000   | 0x1E0000| ota_1      | Secondary (upgrade) slot|
| 0x3D0000   | 0x20000 | scratch    | Swap scratch area      |
| 0x3F0000   | 0x10000 | nvs        | Non-volatile storage   |

## Upgrade Demo

1. Build and sign v1, flash to primary slot:
   ```bash
   cd firmware && idf.py build
   ../scripts/sign_image.sh build/app.bin 1.0.0 build/app-v1-signed.bin
   esptool.py --port COM3 write_flash 0x10000 build/app-v1-signed.bin
   ```

2. Verify v1 boots (serial log shows MCUboot verification, dashboard shows version 1.0.0).

3. Build v2 (update VERSION_MAJOR/MINOR in version.h), sign, flash to secondary:
   ```bash
   idf.py build
   ../scripts/sign_image.sh build/app.bin 2.0.0 build/app-v2-signed.bin
   ../scripts/flash_secondary.sh build/app-v2-signed.bin COM3
   ```

4. Reboot. MCUboot swaps v2 into the primary slot and boots it.

5. **To confirm v2** (prevent rollback): v2 calls `boot_set_confirmed()` after verifying itself. Dashboard shows version 2.0.0.

6. **To demo rollback**: build a version that does NOT call `boot_set_confirmed()`, flash it to secondary, reboot. It runs once, and on the next reboot MCUboot rolls back to the confirmed image.

## Rejecting Tampered Images

Flash an unsigned or modified binary to the secondary slot. MCUboot checks the RSA-2048 signature and refuses to boot it. The serial log shows the rejection, and the device stays on the current confirmed image.
