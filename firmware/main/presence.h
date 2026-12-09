#pragma once

#include <stdint.h>
#include <stdbool.h>

extern volatile uint16_t presence_distance_cm;
extern volatile bool presence_detected;

void presence_task(void *arg);
