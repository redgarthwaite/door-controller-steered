#pragma once

#include <stdint.h>
#include <time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

typedef struct {
    uint8_t uid[7];
    uint8_t uid_len;
    time_t timestamp;
} credential_event_t;

extern QueueHandle_t credential_evt_queue;

void credential_task(void *arg);
