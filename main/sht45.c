#include "sht45.h"

#include "config.h"
#include "i2c_bus.h"

#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SHT45_MEASURE_HIGH_PRECISION 0xFD
#define SHT45_READ_SERIAL            0x89

static float temperature_c_from_raw(uint16_t raw)
{
    return -45.0f + 175.0f * ((float)raw / 65535.0f);
}

static float humidity_rh_from_raw(uint16_t raw)
{
    float humidity = -6.0f + 125.0f * ((float)raw / 65535.0f);
    if (humidity < 0.0f) {
        return 0.0f;
    }
    if (humidity > 100.0f) {
        return 100.0f;
    }
    return humidity;
}

static bool word_crc_ok(const uint8_t *word)
{
    return sensirion_crc8(word, 2) == word[2];
}

esp_err_t sht45_read(float *temperature_c, float *humidity_rh)
{
    ESP_RETURN_ON_FALSE(temperature_c && humidity_rh, ESP_ERR_INVALID_ARG, "sht45", "null");

    const uint8_t command = SHT45_MEASURE_HIGH_PRECISION;
    ESP_RETURN_ON_ERROR(i2c_bus_write(SHT45_I2C_ADDR, &command, 1), "sht45", "measure");
    vTaskDelay(pdMS_TO_TICKS(20));

    uint8_t rx[6] = {0};
    ESP_RETURN_ON_ERROR(i2c_bus_read(SHT45_I2C_ADDR, rx, sizeof(rx)), "sht45", "read");
    ESP_RETURN_ON_FALSE(word_crc_ok(&rx[0]) && word_crc_ok(&rx[3]), ESP_ERR_INVALID_CRC, "sht45", "crc");

    const uint16_t raw_t = ((uint16_t)rx[0] << 8) | rx[1];
    const uint16_t raw_rh = ((uint16_t)rx[3] << 8) | rx[4];
    *temperature_c = temperature_c_from_raw(raw_t);
    *humidity_rh = humidity_rh_from_raw(raw_rh);
    return ESP_OK;
}

esp_err_t sht45_read_serial(uint32_t *serial)
{
    ESP_RETURN_ON_FALSE(serial, ESP_ERR_INVALID_ARG, "sht45", "null");
    const uint8_t command = SHT45_READ_SERIAL;
    ESP_RETURN_ON_ERROR(i2c_bus_write(SHT45_I2C_ADDR, &command, 1), "sht45", "serial cmd");
    vTaskDelay(pdMS_TO_TICKS(10));
    uint8_t rx[6] = {0};
    ESP_RETURN_ON_ERROR(i2c_bus_read(SHT45_I2C_ADDR, rx, sizeof(rx)), "sht45", "serial read");
    ESP_RETURN_ON_FALSE(word_crc_ok(&rx[0]) && word_crc_ok(&rx[3]), ESP_ERR_INVALID_CRC, "sht45", "serial crc");
    *serial = ((uint32_t)rx[0] << 24) | ((uint32_t)rx[1] << 16) | ((uint32_t)rx[3] << 8) | rx[4];
    return ESP_OK;
}
