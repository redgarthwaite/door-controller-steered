#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"

#include "esp_system.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_sntp.h"
#include "esp_ota_ops.h"
#include "nvs_flash.h"

#include "version.h"
#include "led_mgr.h"
#include "presence.h"
#include "credential.h"
#include "mqtt_task.h"
#include "ws_task.h"

static const char *TAG = "app_main";

#define WIFI_CONNECTED_BIT BIT0

EventGroupHandle_t app_event_group;

static void wifi_event_handler(void *arg, esp_event_base_t base,
                               int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        ESP_LOGW(TAG, "Wi-Fi disconnected, reconnecting...");
        xEventGroupClearBits(app_event_group, WIFI_CONNECTED_BIT);
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "Got IP: " IPSTR, IP2STR(&event->ip_info.ip));
        xEventGroupSetBits(app_event_group, WIFI_CONNECTED_BIT);
    }
}

static void wifi_init(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));

    wifi_config_t wifi_cfg = {
        .sta = {
            .ssid = CONFIG_WIFI_SSID,
            .password = CONFIG_WIFI_PASSWORD,
            .threshold.authmode = WIFI_AUTH_WPA2_PSK,
        },
    };
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(esp_wifi_connect());

    ESP_LOGI(TAG, "Waiting for Wi-Fi...");
    xEventGroupWaitBits(app_event_group, WIFI_CONNECTED_BIT,
                        pdFALSE, pdTRUE, portMAX_DELAY);
}

static void sntp_init_time(void)
{
    ESP_LOGI(TAG, "Initializing SNTP");
    esp_sntp_setoperationmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, CONFIG_SNTP_SERVER);
    esp_sntp_init();
}

static void log_boot_info(void)
{
    const esp_app_desc_t *desc = esp_ota_get_app_description();
    ESP_LOGI(TAG, "=== Door Controller v%s ===", FW_VERSION_STR);
    ESP_LOGI(TAG, "IDF version: %s", desc->idf_ver);
    ESP_LOGI(TAG, "Build: %s %s", desc->date, desc->time);

    const esp_partition_t *running = esp_ota_get_running_partition();
    ESP_LOGI(TAG, "Running from partition: %s @ 0x%lx",
             running->label, (unsigned long)running->address);
}

void app_main(void)
{
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES ||
        ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ESP_ERROR_CHECK(nvs_flash_init());
    }

    app_event_group = xEventGroupCreate();

    log_boot_info();

    // Confirm this image so MCUboot doesn't roll back on next reset
    esp_ota_mark_app_valid_cancel_rollback();

    wifi_init();
    sntp_init_time();

    led_cmd_queue = xQueueCreate(8, sizeof(led_cmd_t));

    xTaskCreate(presence_task, "presence", 4096, NULL, 5, NULL);
    xTaskCreate(credential_task, "credential", 4096, NULL, 5, NULL);
    xTaskCreate(mqtt_client_task, "mqtt", 8192, NULL, 5, NULL);
    xTaskCreate(ws_client_task, "websocket", 8192, NULL, 5, NULL);
    xTaskCreate(led_mgr_task, "led_mgr", 2048, NULL, 4, NULL);
}
