#include "mqtt_task.h"
#include "led_mgr.h"
#include "credential.h"
#include "version.h"

#include <string.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "freertos/timers.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "mqtt_client.h"
#include "cJSON.h"

#define WIFI_CONNECTED_BIT BIT0
#define MQTT_CONNECTED_BIT BIT1

static const char *TAG = "mqtt_task";

extern EventGroupHandle_t app_event_group;
extern QueueHandle_t credential_evt_queue;
extern QueueHandle_t led_cmd_queue;

static esp_mqtt_client_handle_t s_client;
static TimerHandle_t s_lock_timer;

static void publish_locked(void)
{
    if (s_client) {
        const char *payload = "{\"state\":\"locked\"}";
        esp_mqtt_client_publish(s_client, "door/state", payload, 0, 1, 0);
    }
}

static void lock_timer_cb(TimerHandle_t timer)
{
    publish_locked();
    led_cmd_t cmd = { .type = LED_CMD_OFF, .duration_s = 0 };
    xQueueSend(led_cmd_queue, &cmd, 0);
}

static void handle_command(const char *data, int data_len)
{
    cJSON *root = cJSON_ParseWithLength(data, data_len);
    if (!root) {
        ESP_LOGW(TAG, "Failed to parse command JSON");
        return;
    }

    cJSON *action = cJSON_GetObjectItem(root, "action");
    if (!cJSON_IsString(action)) {
        cJSON_Delete(root);
        return;
    }

    if (strcmp(action->valuestring, "grant") == 0) {
        cJSON *ut = cJSON_GetObjectItem(root, "unlock_time");
        int unlock_time = (cJSON_IsNumber(ut)) ? ut->valueint : 5;

        led_cmd_t cmd = { .type = LED_CMD_GRANT, .duration_s = (uint8_t)unlock_time };
        xQueueSend(led_cmd_queue, &cmd, 0);

        char buf[64];
        snprintf(buf, sizeof(buf), "{\"state\":\"unlocked\",\"remaining\":%d}", unlock_time);
        esp_mqtt_client_publish(s_client, "door/state", buf, 0, 1, 0);

        xTimerStop(s_lock_timer, 0);
        xTimerChangePeriod(s_lock_timer, pdMS_TO_TICKS(unlock_time * 1000), 0);
        xTimerStart(s_lock_timer, 0);

    } else if (strcmp(action->valuestring, "deny") == 0) {
        led_cmd_t cmd = { .type = LED_CMD_DENY, .duration_s = 0 };
        xQueueSend(led_cmd_queue, &cmd, 0);
    }

    cJSON_Delete(root);
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base,
                                int32_t event_id, void *event_data)
{
    esp_mqtt_event_handle_t event = event_data;

    switch (event_id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "Connected to broker");
        xEventGroupSetBits(app_event_group, MQTT_CONNECTED_BIT);
        esp_mqtt_client_publish(s_client, "door/status", "online", 0, 1, 1);
        esp_mqtt_client_subscribe(s_client, "door/command", 1);
        publish_locked();
        break;

    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "Disconnected from broker");
        xEventGroupClearBits(app_event_group, MQTT_CONNECTED_BIT);
        break;

    case MQTT_EVENT_DATA:
        if (event->topic_len > 0 &&
            strncmp(event->topic, "door/command", event->topic_len) == 0) {
            handle_command(event->data, event->data_len);
        }
        break;

    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "MQTT error type: %d", event->error_handle->error_type);
        break;

    default:
        break;
    }
}

void mqtt_publish_credential(const char *uid_hex, time_t timestamp)
{
    if (!s_client) return;

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "uid", uid_hex);
    cJSON_AddNumberToObject(root, "timestamp", (double)timestamp);
    char *json = cJSON_PrintUnformatted(root);
    if (json) {
        esp_mqtt_client_publish(s_client, "door/credential", json, 0, 1, 0);
        free(json);
    }
    cJSON_Delete(root);
}

void mqtt_publish_state(const char *state, int remaining)
{
    if (!s_client) return;

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "state", state);
    if (remaining >= 0) {
        cJSON_AddNumberToObject(root, "remaining", remaining);
    }
    char *json = cJSON_PrintUnformatted(root);
    if (json) {
        esp_mqtt_client_publish(s_client, "door/state", json, 0, 1, 0);
        free(json);
    }
    cJSON_Delete(root);
}

void mqtt_task(void *arg)
{
    xEventGroupWaitBits(app_event_group, WIFI_CONNECTED_BIT,
                        pdFALSE, pdTRUE, portMAX_DELAY);

    s_lock_timer = xTimerCreate("lock_tmr", pdMS_TO_TICKS(5000),
                                 pdFALSE, NULL, lock_timer_cb);

    esp_mqtt_client_config_t cfg = {
        .uri = CONFIG_MQTT_BROKER_URI,
        .lwt_topic = "door/status",
        .lwt_msg = "offline",
        .lwt_msg_len = 7,
        .lwt_qos = 1,
        .lwt_retain = 1,
        .keepalive = 10,
    };

    s_client = esp_mqtt_client_init(&cfg);
    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID,
                                    mqtt_event_handler, NULL);
    esp_mqtt_client_start(s_client);

    credential_event_t evt;
    for (;;) {
        if (xQueueReceive(credential_evt_queue, &evt, portMAX_DELAY) == pdTRUE) {
            char uid_hex[15];
            int pos = 0;
            for (int i = 0; i < evt.uid_len && pos < (int)sizeof(uid_hex) - 2; i++) {
                pos += snprintf(uid_hex + pos, sizeof(uid_hex) - pos, "%02X", evt.uid[i]);
            }
            uid_hex[pos] = '\0';
            mqtt_publish_credential(uid_hex, evt.timestamp);
        }
    }
}
