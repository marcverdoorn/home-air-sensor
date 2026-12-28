/*
 * Home Air Sensor firmware.
 *
 * SCD41_TEMPERATURE_OFFSET_C and SCD41_ASC_ENABLED live at the top of config.h.
 * Change those, rebuild, and flash again while comparing the board with a
 * thermal camera. The offset does not change CO2 or the published temperature.
 */

#include "config.h"
#include "i2c_bus.h"
#include "scd41.h"
#include "sgp40.h"
#include "sht45.h"
#include "zigbee_air.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

static const char *TAG = "air";

static void sleep_until(int64_t deadline_us)
{
    int64_t remaining_us = deadline_us - esp_timer_get_time();
    if (remaining_us > 0) {
        vTaskDelay(pdMS_TO_TICKS(remaining_us / 1000));
    }
}

static void sensor_task(void *arg)
{
    (void)arg;

    ESP_ERROR_CHECK(i2c_bus_init());
    sgp40_init();

    while (scd41_start() != ESP_OK) {
        ESP_LOGW(TAG, "SCD41 start failed, retrying");
        vTaskDelay(pdMS_TO_TICKS(2000));
    }

    int64_t next_us = esp_timer_get_time();
    while (true) {
        next_us += (int64_t)SENSOR_PERIOD_MS * 1000;
        if (next_us < esp_timer_get_time()) {
            next_us = esp_timer_get_time() + (int64_t)SENSOR_PERIOD_MS * 1000;
        }

        float temperature_c = 0.0f;
        float humidity_rh = 0.0f;
        bool climate_ok = sht45_read(&temperature_c, &humidity_rh) == ESP_OK;
        if (climate_ok) {
            ESP_LOGI(TAG, "SHT45  %.2f C  %.2f %%RH", temperature_c, humidity_rh);
        } else {
            ESP_LOGW(TAG, "SHT45 read failed");
        }

        int32_t voc_index = 0;
        uint16_t voc_raw = 0;
        bool voc_ok = false;
        if (climate_ok) {
            voc_ok = sgp40_read_voc_index(temperature_c, humidity_rh, &voc_index, &voc_raw) == ESP_OK;
            if (voc_ok) {
                ESP_LOGI(TAG, "SGP40  raw %u  index %ld%s", voc_raw, (long)voc_index,
                         voc_index == 0 ? " (blackout)" : "");
            } else {
                ESP_LOGW(TAG, "SGP40 read failed");
            }
        }

        uint16_t co2_ppm = 0;
        float scd_temperature_c = 0.0f;
        float scd_humidity_rh = 0.0f;
        bool scd_ready = false;
        bool co2_ok = false;
        esp_err_t scd_err = scd41_read(&co2_ppm, &scd_temperature_c, &scd_humidity_rh, &scd_ready);
        if (scd_err != ESP_OK) {
            ESP_LOGW(TAG, "SCD41 read failed: %s", esp_err_to_name(scd_err));
        } else if (scd_ready) {
            co2_ok = true;
            ESP_LOGI(TAG, "SCD41  CO2 %u ppm, own temperature %.2f C, own humidity %.2f %%RH (not published)",
                     co2_ppm, scd_temperature_c, scd_humidity_rh);
        }

        zigbee_air_publish(climate_ok, temperature_c, climate_ok, humidity_rh, co2_ok, co2_ppm, voc_ok, voc_index);
        sleep_until(next_us);
    }
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    ESP_LOGI(TAG, "Home Air Sensor starting. SCD41 offset %.2f C, automatic self-calibration %s",
             SCD41_TEMPERATURE_OFFSET_C, SCD41_ASC_ENABLED ? "on" : "off");

    zigbee_air_start();
    if (xTaskCreate(sensor_task, "sensors", 8192, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "failed to start the sensor task");
    }
}
