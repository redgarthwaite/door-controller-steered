#pragma once

#include <time.h>

void mqtt_task(void *arg);
void mqtt_publish_credential(const char *uid_hex, time_t timestamp);
void mqtt_publish_state(const char *state, int remaining);
