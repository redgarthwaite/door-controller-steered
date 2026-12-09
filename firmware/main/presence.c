#include "presence.h"
#include "driver/uart.h"
#include "esp_log.h"

#define LD2410_UART      UART_NUM_2
#define LD2410_TX_PIN    17
#define LD2410_RX_PIN    16
#define LD2410_BAUD      256000
#define BUF_SIZE         1024

static const char *TAG = "presence";

volatile uint16_t presence_distance_cm = 0;
volatile bool presence_detected = false;

typedef enum {
    WAIT_HEADER,
    READ_LENGTH,
    READ_DATA,
    WAIT_FOOTER,
} parse_state_t;

static const uint8_t FRAME_HEADER[] = {0xF4, 0xF2, 0xF1, 0xF0};
static const uint8_t FRAME_FOOTER[] = {0xF8, 0xF7, 0xF6, 0xF5};

void presence_task(void *arg)
{
    uart_config_t uart_cfg = {
        .baud_rate = LD2410_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity    = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_APB,
    };
    ESP_ERROR_CHECK(uart_param_config(LD2410_UART, &uart_cfg));
    ESP_ERROR_CHECK(uart_set_pin(LD2410_UART, LD2410_TX_PIN, LD2410_RX_PIN,
                                 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    ESP_ERROR_CHECK(uart_driver_install(LD2410_UART, BUF_SIZE, BUF_SIZE,
                                        0, NULL, 0));

    ESP_LOGI(TAG, "LD2410c UART initialized (baud=%d, RX=GPIO%d, TX=GPIO%d)",
             LD2410_BAUD, LD2410_RX_PIN, LD2410_TX_PIN);

    uint8_t buf[BUF_SIZE];
    parse_state_t state = WAIT_HEADER;
    uint8_t header_idx = 0;
    uint16_t frame_len = 0;
    uint8_t frame_data[64];
    uint16_t data_idx = 0;
    uint8_t footer_idx = 0;
    uint32_t frame_count = 0;
    TickType_t last_log = 0;

    while (1) {
        int len = uart_read_bytes(LD2410_UART, buf, sizeof(buf),
                                  pdMS_TO_TICKS(100));
        if (len <= 0)
            continue;

        for (int i = 0; i < len; i++) {
            uint8_t b = buf[i];

            switch (state) {
            case WAIT_HEADER:
                if (b == FRAME_HEADER[header_idx]) {
                    header_idx++;
                    if (header_idx == 4) {
                        header_idx = 0;
                        state = READ_LENGTH;
                        data_idx = 0;
                        frame_len = 0;
                    }
                } else {
                    header_idx = (b == FRAME_HEADER[0]) ? 1 : 0;
                }
                break;

            case READ_LENGTH:
                if (data_idx == 0) {
                    frame_len = b;
                    data_idx = 1;
                } else {
                    frame_len |= (uint16_t)b << 8;
                    data_idx = 0;
                    if (frame_len > sizeof(frame_data)) {
                        state = WAIT_HEADER;
                    } else {
                        state = READ_DATA;
                    }
                }
                break;

            case READ_DATA:
                frame_data[data_idx++] = b;
                if (data_idx >= frame_len) {
                    state = WAIT_FOOTER;
                    footer_idx = 0;
                }
                break;

            case WAIT_FOOTER:
                if (b == FRAME_FOOTER[footer_idx]) {
                    footer_idx++;
                    if (footer_idx == 4) {
                        /* Complete frame — extract distance.
                           Data byte 0: target state, 1-2: moving distance,
                           4-5: stationary distance. We report the closer
                           non-zero target. */
                        if (frame_len >= 7) {
                            uint8_t target_state = frame_data[0];
                            uint16_t moving_dist =
                                frame_data[1] | ((uint16_t)frame_data[2] << 8);
                            uint16_t static_dist =
                                frame_data[4] | ((uint16_t)frame_data[5] << 8);

                            if (target_state != 0) {
                                uint16_t dist = 0;
                                if (target_state == 1)
                                    dist = moving_dist;
                                else if (target_state == 2)
                                    dist = static_dist;
                                else
                                    dist = (moving_dist && moving_dist < static_dist)
                                               ? moving_dist : static_dist;
                                presence_distance_cm = dist;
                                presence_detected = true;
                            } else {
                                presence_detected = false;
                            }
                        }
                        frame_count++;
                        if (xTaskGetTickCount() - last_log > pdMS_TO_TICKS(5000)) {
                            ESP_LOGI(TAG, "frames=%u dist=%ucm detected=%d",
                                     frame_count, presence_distance_cm, presence_detected);
                            last_log = xTaskGetTickCount();
                        }
                        state = WAIT_HEADER;
                    }
                } else {
                    state = WAIT_HEADER;
                    header_idx = 0;
                }
                break;
            }
        }
    }
}
