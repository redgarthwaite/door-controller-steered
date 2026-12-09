#include "ws_task.h"
#include "presence.h"
#include "version.h"

#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_log.h"
#include "esp_websocket_client.h"
#include "cJSON.h"

#define WIFI_CONNECTED_BIT BIT0

static const char *TAG = "ws_task";

extern EventGroupHandle_t app_event_group;

static esp_websocket_client_handle_t s_ws_client;

static void ws_event_handler(void *handler_args, esp_event_base_t base,
                              int32_t event_id, void *event_data)
{
    switch (event_id) {
    case WEBSOCKET_EVENT_CONNECTED:
        ESP_LOGI(TAG, "WebSocket connected");
        break;
    case WEBSOCKET_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "WebSocket disconnected");
        break;
    case WEBSOCKET_EVENT_ERROR:
        ESP_LOGE(TAG, "WebSocket error");
        break;
    default:
        break;
    }
}

void ws_task(void *arg)
{
    xEventGroupWaitBits(app_event_group, WIFI_CONNECTED_BIT,
                        pdFALSE, pdTRUE, portMAX_DELAY);

    esp_websocket_client_config_t ws_cfg = {
        .uri = CONFIG_WS_SERVER_URI,
    };

    s_ws_client = esp_websocket_client_init(&ws_cfg);
    esp_websocket_register_events(s_ws_client, WEBSOCKET_EVENT_ANY,
                                   ws_event_handler, NULL);
    esp_websocket_client_start(s_ws_client);

    static uint32_t seq = 0;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(100));

        if (!esp_websocket_client_is_connected(s_ws_client))
            continue;

        cJSON *root = cJSON_CreateObject();
        cJSON_AddNumberToObject(root, "seq", seq++);
        cJSON_AddNumberToObject(root, "timestamp", (double)time(NULL));
        cJSON_AddNumberToObject(root, "distance_cm", presence_distance_cm);
        cJSON_AddStringToObject(root, "fw_version", FW_VERSION_STR);

        char *json = cJSON_PrintUnformatted(root);
        if (json) {
            esp_websocket_client_send_text(s_ws_client, json, strlen(json),
                                            pdMS_TO_TICKS(500));
            free(json);
        }
        cJSON_Delete(root);
    }
}
