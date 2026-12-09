#pragma once

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

#define LED_CMD_GRANT 0
#define LED_CMD_DENY  1
#define LED_CMD_OFF   2

typedef struct {
    uint8_t type;
    uint8_t duration_s;
} led_cmd_t;

extern QueueHandle_t led_cmd_queue;

void led_mgr_task(void *arg);
