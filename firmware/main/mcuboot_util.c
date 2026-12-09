#include "mcuboot_util.h"
#include "version.h"

#include "esp_log.h"
#include "esp_ota_ops.h"

static const char *TAG = "mcuboot";

esp_err_t mcuboot_confirm_image(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    esp_err_t err = esp_ota_get_state_partition(running, &state);

    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Could not get OTA state: %s", esp_err_to_name(err));
        return err;
    }

    if (state == ESP_OTA_IMG_PENDING_VERIFY) {
        ESP_LOGI(TAG, "Image is pending verification, confirming...");
        err = esp_ota_mark_app_valid_cancel_rollback();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "Image confirmed — rollback cancelled");
        } else {
            ESP_LOGE(TAG, "Failed to confirm image: %s", esp_err_to_name(err));
        }
        return err;
    }

    ESP_LOGI(TAG, "Image already confirmed (state=%d)", state);
    return ESP_OK;
}

bool mcuboot_is_pending_verify(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(running, &state) != ESP_OK)
        return false;
    return state == ESP_OTA_IMG_PENDING_VERIFY;
}

void mcuboot_log_boot_info(void)
{
    const esp_app_desc_t *desc = esp_ota_get_app_description();
    const esp_partition_t *running = esp_ota_get_running_partition();

    ESP_LOGI(TAG, "=========================================");
    ESP_LOGI(TAG, "  Door Controller v%s", FW_VERSION_STR);
    ESP_LOGI(TAG, "  IDF: %s", desc->idf_ver);
    ESP_LOGI(TAG, "  Built: %s %s", desc->date, desc->time);
    ESP_LOGI(TAG, "  Partition: %s @ 0x%lx",
             running->label, (unsigned long)running->address);

    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(running, &state) == ESP_OK) {
        const char *state_str = "UNKNOWN";
        switch (state) {
            case ESP_OTA_IMG_NEW:            state_str = "NEW"; break;
            case ESP_OTA_IMG_PENDING_VERIFY: state_str = "PENDING_VERIFY"; break;
            case ESP_OTA_IMG_VALID:          state_str = "VALID"; break;
            case ESP_OTA_IMG_INVALID:        state_str = "INVALID"; break;
            case ESP_OTA_IMG_ABORTED:        state_str = "ABORTED"; break;
            default: break;
        }
        ESP_LOGI(TAG, "  Image state: %s", state_str);
    }
    ESP_LOGI(TAG, "=========================================");
}
