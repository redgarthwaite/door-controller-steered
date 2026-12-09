#include "led_mgr.h"
#include "driver/gpio.h"
#include "freertos/task.h"

#define LED_GPIO GPIO_NUM_2

QueueHandle_t led_cmd_queue;

static void led_set(bool on)
{
    gpio_set_level(LED_GPIO, on ? 1 : 0);
}

void led_mgr_task(void *arg)
{
    gpio_reset_pin(LED_GPIO);
    gpio_set_direction(LED_GPIO, GPIO_MODE_OUTPUT);
    led_set(false);

    led_cmd_t cmd;
    for (;;) {
        if (xQueueReceive(led_cmd_queue, &cmd, portMAX_DELAY) != pdTRUE)
            continue;

        switch (cmd.type) {
        case LED_CMD_GRANT:
            led_set(true);
            vTaskDelay(pdMS_TO_TICKS((uint32_t)cmd.duration_s * 1000));
            led_set(false);
            break;

        case LED_CMD_DENY:
            for (int i = 0; i < 3; i++) {
                led_set(true);
                vTaskDelay(pdMS_TO_TICKS(100));
                led_set(false);
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            break;

        case LED_CMD_OFF:
        default:
            led_set(false);
            break;
        }
    }
}
