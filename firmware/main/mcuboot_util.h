#pragma once

#include "esp_err.h"
#include <stdbool.h>

esp_err_t mcuboot_confirm_image(void);
bool mcuboot_is_pending_verify(void);
void mcuboot_log_boot_info(void);
