#include "scd41.h"

#include "config.h"
#include "i2c_bus.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SCD41_START_PERIODIC          0x21B1
#define SCD41_STOP_PERIODIC           0x3F86
#define SCD41_SET_TEMPERATURE_OFFSET  0x241D
#define SCD41_SET_ASC                 0x2416
#define SCD41_GET_DATA_READY          0xE4B8
#define SCD41_READ_MEASUREMENT        0xEC05
#define SCD41_READ_SERIAL             0x3682
#define SCD41_POWER_DOWN              0x36E0

static const char *TAG = "scd41";

static esp_err_t write_command(uint16_t command)
{
    uint8_t tx[2] = {(uint8_t)(command >> 8), (uint8_t)command};
    return i2c_bus_write(SCD41_I2C_ADDR, tx, sizeof(tx));
}

static esp_err_t write_command_word(uint16_t command, uint16_t word)
{
    uint8_t tx[5] = {
        (uint8_t)(command >> 8),
        (uint8_t)command,
        (uint8_t)(word >> 8),
        (uint8_t)word,
        0,
    };
    tx[4] = sensirion_crc8(&tx[2], 2);
    return i2c_bus_write(SCD41_I2C_ADDR, tx, sizeof(tx));
}

static bool word_crc_ok(const uint8_t *word)
{
    return sensirion_crc8(word, 2) == word[2];
}

static uint16_t temperature_offset_word(void)
{
    float offset_c = SCD41_TEMPERATURE_OFFSET_C;
    if (offset_c < 0.0f) {
        offset_c = 0.0f;
    }
    if (offset_c > 175.0f) {
        offset_c = 175.0f;
    }
    /* SCD4x datasheet: word = Toffset[°C] * 2^16 / 175. */
    return (uint16_t)(offset_c * 65536.0f / 175.0f + 0.5f);
}

esp_err_t scd41_read_serial(uint64_t *serial)
{
    ESP_RETURN_ON_FALSE(serial, ESP_ERR_INVALID_ARG, TAG, "null");
    esp_err_t stop = write_command(SCD41_STOP_PERIODIC);
    if (stop != ESP_OK) {
        ESP_LOGW(TAG, "serial stop: %s", esp_err_to_name(stop));
    }
    vTaskDelay(pdMS_TO_TICKS(500));
    ESP_RETURN_ON_ERROR(write_command(SCD41_READ_SERIAL), TAG, "serial cmd");
    vTaskDelay(pdMS_TO_TICKS(10));
    uint8_t rx[9] = {0};
    ESP_RETURN_ON_ERROR(i2c_bus_read(SCD41_I2C_ADDR, rx, sizeof(rx)), TAG, "serial read");
    ESP_RETURN_ON_FALSE(word_crc_ok(&rx[0]) && word_crc_ok(&rx[3]) && word_crc_ok(&rx[6]), ESP_ERR_INVALID_CRC, TAG,
                        "serial crc");
    *serial = ((uint64_t)rx[0] << 40) | ((uint64_t)rx[1] << 32) | ((uint64_t)rx[3] << 24) | ((uint64_t)rx[4] << 16) |
              ((uint64_t)rx[6] << 8) | rx[7];
    return ESP_OK;
}

esp_err_t scd41_stop(void)
{
    return write_command(SCD41_STOP_PERIODIC);
}

esp_err_t scd41_power_down(void)
{
    esp_err_t stop = write_command(SCD41_STOP_PERIODIC);
    if (stop != ESP_OK) {
        ESP_LOGW(TAG, "stop before power down: %s", esp_err_to_name(stop));
    }
    vTaskDelay(pdMS_TO_TICKS(500));
    ESP_RETURN_ON_ERROR(write_command(SCD41_POWER_DOWN), TAG, "power down");
    vTaskDelay(pdMS_TO_TICKS(2));
    ESP_LOGI(TAG, "powered down");
    return ESP_OK;
}

esp_err_t scd41_start(void)
{
    const uint16_t offset_word = temperature_offset_word();
    esp_err_t stop = write_command(SCD41_STOP_PERIODIC);
    if (stop != ESP_OK) {
        ESP_LOGW(TAG, "stop periodic: %s", esp_err_to_name(stop));
    }
    vTaskDelay(pdMS_TO_TICKS(500));

    ESP_RETURN_ON_ERROR(write_command_word(SCD41_SET_TEMPERATURE_OFFSET, offset_word), TAG, "offset");
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(write_command_word(SCD41_SET_ASC, SCD41_ASC_ENABLED ? 1 : 0), TAG, "asc");
    vTaskDelay(pdMS_TO_TICKS(20));
    ESP_RETURN_ON_ERROR(write_command(SCD41_START_PERIODIC), TAG, "start");

    ESP_LOGI(TAG, "periodic measurement started, offset %.2f C (word %u), ASC %s", SCD41_TEMPERATURE_OFFSET_C,
             offset_word, SCD41_ASC_ENABLED ? "on" : "off");
    return ESP_OK;
}

esp_err_t scd41_read(uint16_t *co2_ppm, float *temperature_c, float *humidity_rh, bool *ready)
{
    ESP_RETURN_ON_FALSE(co2_ppm && temperature_c && humidity_rh && ready, ESP_ERR_INVALID_ARG, TAG, "null");
    *ready = false;

    ESP_RETURN_ON_ERROR(write_command(SCD41_GET_DATA_READY), TAG, "ready cmd");
    vTaskDelay(pdMS_TO_TICKS(20));

    uint8_t status[3] = {0};
    ESP_RETURN_ON_ERROR(i2c_bus_read(SCD41_I2C_ADDR, status, sizeof(status)), TAG, "ready read");
    ESP_RETURN_ON_FALSE(word_crc_ok(status), ESP_ERR_INVALID_CRC, TAG, "ready crc");
    const uint16_t ready_word = ((uint16_t)status[0] << 8) | status[1];
    if ((ready_word & 0x07FF) == 0) {
        return ESP_OK;
    }

    ESP_RETURN_ON_ERROR(write_command(SCD41_READ_MEASUREMENT), TAG, "read cmd");
    vTaskDelay(pdMS_TO_TICKS(20));

    uint8_t rx[9] = {0};
    ESP_RETURN_ON_ERROR(i2c_bus_read(SCD41_I2C_ADDR, rx, sizeof(rx)), TAG, "read");
    ESP_RETURN_ON_FALSE(word_crc_ok(&rx[0]) && word_crc_ok(&rx[3]) && word_crc_ok(&rx[6]), ESP_ERR_INVALID_CRC, TAG,
                        "crc");

    const uint16_t raw_co2 = ((uint16_t)rx[0] << 8) | rx[1];
    const uint16_t raw_t = ((uint16_t)rx[3] << 8) | rx[4];
    const uint16_t raw_rh = ((uint16_t)rx[6] << 8) | rx[7];

    *co2_ppm = raw_co2;
    *temperature_c = -45.0f + 175.0f * ((float)raw_t / 65535.0f);
    *humidity_rh = 100.0f * ((float)raw_rh / 65535.0f);
    *ready = true;
    return ESP_OK;
}
