#include "mcuboot_util.h"
#include "version.h"

#include "esp_log.h"
#include "esp_spi_flash.h"
#include <string.h>

static const char *TAG = "mcuboot";

#define PRIMARY_SLOT_OFF   0x10000
#define PRIMARY_SLOT_SIZE  0x1C0000
#define BOOT_MAGIC_SZ      16
#define BOOT_MAX_ALIGN     8

#define TRAILER_MAGIC_OFF   (PRIMARY_SLOT_OFF + PRIMARY_SLOT_SIZE - BOOT_MAGIC_SZ)
#define TRAILER_IMAGE_OK    (((TRAILER_MAGIC_OFF - BOOT_MAX_ALIGN) / BOOT_MAX_ALIGN) * BOOT_MAX_ALIGN)
#define TRAILER_COPY_DONE   (TRAILER_IMAGE_OK - BOOT_MAX_ALIGN)

#define BOOT_FLAG_SET     0x01
#define BOOT_FLAG_UNSET   0xFF

static const uint8_t boot_magic[BOOT_MAGIC_SZ] = {
    0x77, 0xc2, 0x95, 0xf3,
    0x60, 0xd2, 0xef, 0x7f,
    0x35, 0x52, 0x50, 0x0f,
    0x2c, 0xb6, 0x79, 0x80,
};

static bool read_trailer(uint8_t *image_ok, uint8_t *copy_done)
{
    uint8_t magic[BOOT_MAGIC_SZ];
    if (spi_flash_read(TRAILER_MAGIC_OFF, magic, BOOT_MAGIC_SZ) != ESP_OK)
        return false;
    if (memcmp(magic, boot_magic, BOOT_MAGIC_SZ) != 0)
        return false;
    if (image_ok)
        spi_flash_read(TRAILER_IMAGE_OK, image_ok, 1);
    if (copy_done)
        spi_flash_read(TRAILER_COPY_DONE, copy_done, 1);
    return true;
}

esp_err_t mcuboot_confirm_image(void)
{
    uint8_t image_ok = 0, copy_done = 0;
    if (!read_trailer(&image_ok, &copy_done)) {
        ESP_LOGI(TAG, "No MCUboot trailer magic — fresh flash, nothing to confirm");
        return ESP_OK;
    }

    if (image_ok == BOOT_FLAG_SET) {
        ESP_LOGI(TAG, "Image already confirmed (image_ok=0x01)");
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Confirming image (image_ok=0x%02x -> 0x01)...", image_ok);
    uint32_t buf;
    spi_flash_read(TRAILER_IMAGE_OK & ~3u, &buf, 4);
    ((uint8_t *)&buf)[TRAILER_IMAGE_OK & 3u] = BOOT_FLAG_SET;
    esp_err_t err = spi_flash_write(TRAILER_IMAGE_OK & ~3u, &buf, 4);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "Image confirmed — rollback cancelled");
    } else {
        ESP_LOGE(TAG, "Failed to write image_ok: %s", esp_err_to_name(err));
    }
    return err;
}

bool mcuboot_is_pending_verify(void)
{
    uint8_t image_ok = 0, copy_done = 0;
    if (!read_trailer(&image_ok, &copy_done))
        return false;
    return (copy_done == BOOT_FLAG_SET && image_ok == BOOT_FLAG_UNSET);
}

void mcuboot_log_boot_info(void)
{
    uint8_t image_ok = 0, copy_done = 0;
    bool has_trailer = read_trailer(&image_ok, &copy_done);

    ESP_LOGI(TAG, "=========================================");
    ESP_LOGI(TAG, "  Door Controller v%s", FW_VERSION_STR);
    ESP_LOGI(TAG, "  Bootloader: MCUboot v1.10.0");
    ESP_LOGI(TAG, "  Slot: primary @ 0x%x", PRIMARY_SLOT_OFF);
    if (has_trailer) {
        ESP_LOGI(TAG, "  image_ok=%s copy_done=%s",
                 image_ok == BOOT_FLAG_SET ? "confirmed" : "unconfirmed",
                 copy_done == BOOT_FLAG_SET ? "yes" : "no");
    } else {
        ESP_LOGI(TAG, "  Trailer: no magic (fresh flash)");
    }
    ESP_LOGI(TAG, "=========================================");
}
