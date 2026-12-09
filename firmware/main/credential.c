#include "credential.h"
#include "driver/i2c.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include <string.h>
#include <time.h>

#define PN532_I2C_PORT   I2C_NUM_0
#define PN532_SDA_PIN    21
#define PN532_SCL_PIN    22
#define PN532_I2C_ADDR   0x24
#define PN532_I2C_FREQ   50000
#define PN532_TIMEOUT_MS 500

static const char *TAG = "credential";

QueueHandle_t credential_evt_queue = NULL;

static esp_err_t pn532_write_command(const uint8_t *cmd, uint8_t cmd_len)
{
    /* I2C write frame: [preamble 0x00] [start 0x00 0xFF] [LEN] [LCS] [TFI=0xD4] [cmd...] [DCS] [postamble 0x00] */
    uint8_t frame[64];
    uint8_t total = cmd_len + 1; /* +1 for TFI */
    uint8_t lcs = (uint8_t)(~total + 1);
    int idx = 0;

    frame[idx++] = 0x00; /* preamble */
    frame[idx++] = 0x00; /* start code byte 1 */
    frame[idx++] = 0xFF; /* start code byte 2 */
    frame[idx++] = total;
    frame[idx++] = lcs;
    frame[idx++] = 0xD4; /* TFI: host to PN532 */

    uint8_t dcs = 0xD4;
    for (int i = 0; i < cmd_len; i++) {
        frame[idx++] = cmd[i];
        dcs += cmd[i];
    }
    frame[idx++] = (uint8_t)(~dcs + 1);
    frame[idx++] = 0x00; /* postamble */

    i2c_cmd_handle_t handle = i2c_cmd_link_create();
    i2c_master_start(handle);
    i2c_master_write_byte(handle, (PN532_I2C_ADDR << 1) | I2C_MASTER_WRITE,
                          true);
    i2c_master_write(handle, frame, idx, true);
    i2c_master_stop(handle);
    esp_err_t err = i2c_master_cmd_begin(PN532_I2C_PORT, handle,
                                          pdMS_TO_TICKS(PN532_TIMEOUT_MS));
    i2c_cmd_link_delete(handle);
    return err;
}

static bool pn532_wait_ready(uint32_t timeout_ms)
{
    uint32_t elapsed = 0;
    while (elapsed < timeout_ms) {
        uint8_t status = 0;
        i2c_cmd_handle_t handle = i2c_cmd_link_create();
        i2c_master_start(handle);
        i2c_master_write_byte(handle, (PN532_I2C_ADDR << 1) | I2C_MASTER_READ,
                              true);
        i2c_master_read_byte(handle, &status, I2C_MASTER_NACK);
        i2c_master_stop(handle);
        esp_err_t err = i2c_master_cmd_begin(PN532_I2C_PORT, handle,
                                              pdMS_TO_TICKS(PN532_TIMEOUT_MS));
        i2c_cmd_link_delete(handle);

        if (err == ESP_OK && (status & 0x01))
            return true;

        vTaskDelay(pdMS_TO_TICKS(10));
        elapsed += 10;
    }
    return false;
}

static int pn532_read_response(uint8_t *resp, uint8_t resp_size)
{
    uint8_t raw[64];
    memset(raw, 0, sizeof(raw));

    i2c_cmd_handle_t handle = i2c_cmd_link_create();
    i2c_master_start(handle);
    i2c_master_write_byte(handle, (PN532_I2C_ADDR << 1) | I2C_MASTER_READ,
                          true);
    /* Read: ready byte + preamble(1) + start(2) + len(1) + lcs(1) + data(up to resp_size+1) + dcs(1) + postamble(1) */
    uint8_t read_len = resp_size + 8;
    if (read_len > sizeof(raw))
        read_len = sizeof(raw);
    i2c_master_read(handle, raw, read_len, I2C_MASTER_LAST_NACK);
    i2c_master_stop(handle);
    esp_err_t err = i2c_master_cmd_begin(PN532_I2C_PORT, handle,
                                          pdMS_TO_TICKS(PN532_TIMEOUT_MS));
    i2c_cmd_link_delete(handle);

    if (err != ESP_OK)
        return -1;

    /* Dump raw bytes for debugging */
    ESP_LOG_BUFFER_HEX_LEVEL(TAG, raw, read_len, ESP_LOG_INFO);

    /* Skip ready byte (raw[0]), find start code 0x00 0xFF */
    int offset = 1;
    while (offset < read_len - 1) {
        if (raw[offset] == 0x00 && raw[offset + 1] == 0xFF)
            break;
        offset++;
    }
    if (offset >= read_len - 1)
        return -1;

    offset += 2; /* past start code */
    uint8_t len = raw[offset++];
    offset++; /* skip LCS */

    if (raw[offset] != 0xD5)
        return -1;
    offset++; /* skip TFI */
    len--;    /* subtract TFI from data length */

    int copy = (len < resp_size) ? len : resp_size;
    memcpy(resp, &raw[offset], copy);
    return copy;
}

static void pn532_wakeup(void)
{
    i2c_cmd_handle_t handle = i2c_cmd_link_create();
    i2c_master_start(handle);
    i2c_master_write_byte(handle, (PN532_I2C_ADDR << 1) | I2C_MASTER_WRITE,
                          true);
    i2c_master_write_byte(handle, 0x00, true);
    i2c_master_stop(handle);
    i2c_master_cmd_begin(PN532_I2C_PORT, handle, pdMS_TO_TICKS(PN532_TIMEOUT_MS));
    i2c_cmd_link_delete(handle);
    vTaskDelay(pdMS_TO_TICKS(500));
}

static bool pn532_get_firmware_version(void)
{
    uint8_t cmd[] = {0x02};
    esp_err_t err = pn532_write_command(cmd, sizeof(cmd));
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "FW cmd write failed: %s", esp_err_to_name(err));
        return false;
    }
    if (!pn532_wait_ready(1000)) {
        ESP_LOGW(TAG, "FW cmd: PN532 not ready after 1000ms");
        return false;
    }
    uint8_t resp[12];
    int len = pn532_read_response(resp, sizeof(resp));
    if (len < 0) {
        ESP_LOGW(TAG, "FW cmd: read_response failed");
        return false;
    }
    ESP_LOGI(TAG, "FW resp len=%d data: %02X %02X %02X %02X",
             len, len > 0 ? resp[0] : 0, len > 1 ? resp[1] : 0,
             len > 2 ? resp[2] : 0, len > 3 ? resp[3] : 0);
    if (len >= 4 && resp[0] == 0x03) {
        ESP_LOGI(TAG, "PN532 firmware: IC=0x%02X ver=%d.%d",
                 resp[1], resp[2], resp[3]);
        return true;
    }
    return false;
}

static bool pn532_sam_config(void)
{
    uint8_t cmd[] = {0x14, 0x01, 0x00, 0x01};
    if (pn532_write_command(cmd, sizeof(cmd)) != ESP_OK)
        return false;
    if (!pn532_wait_ready(1000))
        return false;
    uint8_t resp[8];
    return pn532_read_response(resp, sizeof(resp)) >= 0;
}

static bool pn532_init(void)
{
    for (int attempt = 0; attempt < 3; attempt++) {
        pn532_wakeup();

        if (!pn532_get_firmware_version()) {
            ESP_LOGW(TAG, "PN532 firmware check failed (attempt %d/3)", attempt + 1);
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        if (!pn532_sam_config()) {
            ESP_LOGW(TAG, "PN532 SAM config failed (attempt %d/3)", attempt + 1);
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        ESP_LOGI(TAG, "PN532 initialized successfully");
        return true;
    }
    return false;
}

void credential_task(void *arg)
{
    credential_evt_queue = xQueueCreate(4, sizeof(credential_event_t));

    vTaskDelay(pdMS_TO_TICKS(1000));

    /* I2C bus recovery BEFORE driver install: bit-bang SCL to unstick a hung slave */
    {
        gpio_config_t scl_cfg = {
            .pin_bit_mask = (1ULL << PN532_SCL_PIN),
            .mode = GPIO_MODE_OUTPUT_OD,
            .pull_up_en = GPIO_PULLUP_ENABLE,
        };
        gpio_config(&scl_cfg);
        gpio_config_t sda_cfg = {
            .pin_bit_mask = (1ULL << PN532_SDA_PIN),
            .mode = GPIO_MODE_OUTPUT_OD,
            .pull_up_en = GPIO_PULLUP_ENABLE,
        };
        gpio_config(&sda_cfg);

        gpio_set_level(PN532_SDA_PIN, 1);
        gpio_set_level(PN532_SCL_PIN, 1);
        esp_rom_delay_us(50);

        ESP_LOGI(TAG, "Pre-recovery: SDA=%d SCL=%d",
                 gpio_get_level(PN532_SDA_PIN), gpio_get_level(PN532_SCL_PIN));

        for (int i = 0; i < 20; i++) {
            gpio_set_level(PN532_SCL_PIN, 0);
            esp_rom_delay_us(50);
            gpio_set_level(PN532_SCL_PIN, 1);
            esp_rom_delay_us(50);
        }
        /* Send STOP: SDA low->high while SCL is high */
        gpio_set_level(PN532_SDA_PIN, 0);
        esp_rom_delay_us(50);
        gpio_set_level(PN532_SCL_PIN, 1);
        esp_rom_delay_us(50);
        gpio_set_level(PN532_SDA_PIN, 1);
        esp_rom_delay_us(50);

        ESP_LOGI(TAG, "Post-recovery: SDA=%d SCL=%d",
                 gpio_get_level(PN532_SDA_PIN), gpio_get_level(PN532_SCL_PIN));
    }

    /* Now install I2C driver */
    i2c_config_t i2c_cfg = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = PN532_SDA_PIN,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_io_num = PN532_SCL_PIN,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = PN532_I2C_FREQ,
    };
    ESP_ERROR_CHECK(i2c_param_config(PN532_I2C_PORT, &i2c_cfg));
    ESP_ERROR_CHECK(i2c_driver_install(PN532_I2C_PORT, I2C_MODE_MASTER,
                                        0, 0, 0));
    ESP_LOGI(TAG, "I2C bus recovery done, driver installed");

    /* Check I2C line levels before scan */
    int sda_level = gpio_get_level(PN532_SDA_PIN);
    int scl_level = gpio_get_level(PN532_SCL_PIN);
    ESP_LOGI(TAG, "I2C line levels: SDA(GPIO%d)=%d SCL(GPIO%d)=%d",
             PN532_SDA_PIN, sda_level, PN532_SCL_PIN, scl_level);
    if (sda_level == 0 || scl_level == 0) {
        ESP_LOGW(TAG, "I2C line held LOW — possible short, stuck bus, or missing pull-up");
    }

    ESP_LOGI(TAG, "Scanning I2C bus...");
    for (uint8_t addr = 1; addr < 127; addr++) {
        i2c_cmd_handle_t probe = i2c_cmd_link_create();
        i2c_master_start(probe);
        i2c_master_write_byte(probe, (addr << 1) | I2C_MASTER_WRITE, true);
        i2c_master_stop(probe);
        esp_err_t ret = i2c_master_cmd_begin(PN532_I2C_PORT, probe,
                                              pdMS_TO_TICKS(50));
        i2c_cmd_link_delete(probe);
        if (ret == ESP_OK) {
            ESP_LOGI(TAG, "I2C device found at 0x%02X", addr);
        }
    }

    /* Raw I2C write test: send a single data byte to 0x24 */
    {
        i2c_cmd_handle_t test = i2c_cmd_link_create();
        i2c_master_start(test);
        i2c_master_write_byte(test, (PN532_I2C_ADDR << 1) | I2C_MASTER_WRITE, true);
        i2c_master_write_byte(test, 0x00, true);
        i2c_master_stop(test);
        esp_err_t ret = i2c_master_cmd_begin(PN532_I2C_PORT, test, pdMS_TO_TICKS(1000));
        i2c_cmd_link_delete(test);
        ESP_LOGI(TAG, "Raw 1-byte write to 0x24: %s", esp_err_to_name(ret));
    }

    /* Raw I2C read test: read 1 byte from 0x24 */
    {
        uint8_t status = 0;
        i2c_cmd_handle_t test = i2c_cmd_link_create();
        i2c_master_start(test);
        i2c_master_write_byte(test, (PN532_I2C_ADDR << 1) | I2C_MASTER_READ, true);
        i2c_master_read_byte(test, &status, I2C_MASTER_NACK);
        i2c_master_stop(test);
        esp_err_t ret = i2c_master_cmd_begin(PN532_I2C_PORT, test, pdMS_TO_TICKS(1000));
        i2c_cmd_link_delete(test);
        ESP_LOGI(TAG, "Raw 1-byte read from 0x24: %s, status=0x%02X", esp_err_to_name(ret), status);
    }

    if (!pn532_init()) {
        ESP_LOGE(TAG, "PN532 init failed — check wiring on SDA=%d SCL=%d",
                 PN532_SDA_PIN, PN532_SCL_PIN);
    }

    uint8_t last_uid[7] = {0};
    uint8_t last_uid_len = 0;
    TickType_t last_read_tick = 0;

    while (1) {
        /* InListPassiveTarget: 1 card, 106 kbps ISO14443A */
        uint8_t cmd[] = {0x4A, 0x01, 0x00};
        if (pn532_write_command(cmd, sizeof(cmd)) != ESP_OK) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        if (!pn532_wait_ready(500)) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }

        uint8_t resp[32];
        int len = pn532_read_response(resp, sizeof(resp));

        /* resp[0] = cmd echo 0x4B, resp[1] = num targets */
        if (len >= 2 && resp[0] == 0x4B && resp[1] > 0) {
            /* resp[2]=tg, resp[3..4]=SENS_RES, resp[5]=SEL_RES, resp[6]=uid_len, resp[7..]=uid */
            if (len >= 7) {
                uint8_t uid_len = resp[6];
                if (uid_len > 7) uid_len = 7;
                uint8_t *uid = &resp[7];

                /* Debounce: skip if same card within 1 second */
                bool same = (uid_len == last_uid_len &&
                             memcmp(uid, last_uid, uid_len) == 0 &&
                             (xTaskGetTickCount() - last_read_tick) <
                                 pdMS_TO_TICKS(1000));

                if (!same) {
                    credential_event_t evt = {0};
                    memcpy(evt.uid, uid, uid_len);
                    evt.uid_len = uid_len;
                    time(&evt.timestamp);

                    xQueueSend(credential_evt_queue, &evt, 0);

                    memcpy(last_uid, uid, uid_len);
                    last_uid_len = uid_len;
                    last_read_tick = xTaskGetTickCount();

                    ESP_LOGI(TAG, "Card UID len=%d", uid_len);
                }
            }
        }

        vTaskDelay(pdMS_TO_TICKS(200));
    }
}
