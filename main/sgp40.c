#include "sgp40.h"

#include "config.h"
#include "i2c_bus.h"

#include "sensirion_gas_index_algorithm.h"

#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SGP40_MEASURE_RAW 0x260F

static GasIndexAlgorithmParams s_voc;

static uint16_t clamp_u16_from_float(float value)
{
    if (value <= 0.0f) {
        return 0;
    }
    if (value >= 65535.0f) {
        return 65535;
    }
    return (uint16_t)(value + 0.5f);
}

static void append_word(uint8_t *dest, uint16_t word)
{
    dest[0] = (uint8_t)(word >> 8);
    dest[1] = (uint8_t)word;
    dest[2] = sensirion_crc8(dest, 2);
}

void sgp40_init(void)
{
    GasIndexAlgorithm_init_with_sampling_interval(&s_voc, GasIndexAlgorithm_ALGORITHM_TYPE_VOC,
                                                  SENSOR_PERIOD_MS / 1000.0f);
}

esp_err_t sgp40_read_voc_index(float temperature_c, float humidity_rh, int32_t *voc_index, uint16_t *raw_ticks)
{
    ESP_RETURN_ON_FALSE(voc_index && raw_ticks, ESP_ERR_INVALID_ARG, "sgp40", "null");

    if (humidity_rh < 0.0f) {
        humidity_rh = 0.0f;
    } else if (humidity_rh > 100.0f) {
        humidity_rh = 100.0f;
    }
    if (temperature_c < -45.0f) {
        temperature_c = -45.0f;
    } else if (temperature_c > 130.0f) {
        temperature_c = 130.0f;
    }

    const uint16_t humidity_ticks = clamp_u16_from_float(humidity_rh / 100.0f * 65535.0f);
    const uint16_t temperature_ticks = clamp_u16_from_float((temperature_c + 45.0f) / 175.0f * 65535.0f);

    uint8_t tx[8];
    tx[0] = (uint8_t)(SGP40_MEASURE_RAW >> 8);
    tx[1] = (uint8_t)SGP40_MEASURE_RAW;
    append_word(&tx[2], humidity_ticks);
    append_word(&tx[5], temperature_ticks);

    ESP_RETURN_ON_ERROR(i2c_bus_write(SGP40_I2C_ADDR, tx, sizeof(tx)), "sgp40", "measure");
    vTaskDelay(pdMS_TO_TICKS(40));

    uint8_t rx[3] = {0};
    ESP_RETURN_ON_ERROR(i2c_bus_read(SGP40_I2C_ADDR, rx, sizeof(rx)), "sgp40", "read");
    ESP_RETURN_ON_FALSE(sensirion_crc8(rx, 2) == rx[2], ESP_ERR_INVALID_CRC, "sgp40", "crc");

    const uint16_t raw = ((uint16_t)rx[0] << 8) | rx[1];
    int32_t index = 0;
    GasIndexAlgorithm_process(&s_voc, raw, &index);

    *raw_ticks = raw;
    *voc_index = index;
    return ESP_OK;
}
