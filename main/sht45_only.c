/*
 * USB SHT45 heat test. Built with:
 *   idf.py -DSHT45_ONLY=ON flash
 *
 * Zigbee is not started. SCD41 is powered down. SGP40 heater is off.
 * SHT45 is read once a second over USB Serial/JTAG.
 */

#include "config.h"
#include "i2c_bus.h"
#include "scd41.h"
#include "sgp40.h"
#include "sht45.h"

#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

static const char *TAG = "sht45only";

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
    vTaskDelay(pdMS_TO_TICKS(20));

    bool sht45_ack = false;
    for (int i = 0; i < 5 && !sht45_ack; i++) {
        sht45_ack = i2c_bus_probe(SHT45_I2C_ADDR) == ESP_OK;
        if (!sht45_ack) {
            vTaskDelay(pdMS_TO_TICKS(50));
        }
    }
    const bool sgp40_ack = i2c_bus_probe(SGP40_I2C_ADDR) == ESP_OK;
    const bool scd41_ack = i2c_bus_probe(SCD41_I2C_ADDR) == ESP_OK;

    ESP_LOGI(TAG, "----------------------------------------------------------------");
    ESP_LOGI(TAG, "HomeAirSensorV1 SHT45-only heat test");
    ESP_LOGI(TAG, "Zigbee off, SCD41 power_down, SGP40 heater off, USB console on");
    ESP_LOGI(TAG, "PROBE  SHT45 %s  SGP40 %s  SCD41 %s", sht45_ack ? "PASS" : "FAIL",
             sgp40_ack ? "PASS" : "FAIL", scd41_ack ? "PASS" : "FAIL");

    if (sht45_ack) {
        uint32_t serial = 0;
        if (sht45_read_serial(&serial) == ESP_OK) {
            ESP_LOGI(TAG, "SHT45  serial 0x%08lX", (unsigned long)serial);
        } else {
            ESP_LOGW(TAG, "SHT45  serial failed");
        }
    } else {
        ESP_LOGE(TAG, "SHT45  FAIL  no ACK");
    }

    if (sgp40_ack) {
        esp_err_t err = sgp40_heater_off();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "SGP40  OFF  heater off");
        } else {
            ESP_LOGW(TAG, "SGP40  FAIL  heater off: %s", esp_err_to_name(err));
        }
    } else {
        ESP_LOGW(TAG, "SGP40  FAIL  no ACK");
    }

    if (scd41_ack) {
        esp_err_t err = scd41_power_down();
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "SCD41  OFF  powered down");
        } else {
            ESP_LOGW(TAG, "SCD41  FAIL  power down: %s", esp_err_to_name(err));
        }
    } else {
        ESP_LOGW(TAG, "SCD41  FAIL  no ACK");
    }

    int64_t next_us = esp_timer_get_time();
    while (true) {
        next_us += (int64_t)SENSOR_PERIOD_MS * 1000;
        if (next_us < esp_timer_get_time()) {
            next_us = esp_timer_get_time() + (int64_t)SENSOR_PERIOD_MS * 1000;
        }

        float temperature_c = 0.0f;
        float humidity_rh = 0.0f;
        esp_err_t err = sht45_read(&temperature_c, &humidity_rh);
        if (err == ESP_OK) {
            sht45_ack = true;
            ESP_LOGI(TAG, "SHT45  PASS  %.2f C  %.2f %%RH", temperature_c, humidity_rh);
        } else {
            ESP_LOGW(TAG, "SHT45  FAIL  %s", esp_err_to_name(err));
        }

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

    ESP_LOGI(TAG, "SHT45-only heat test starting. Zigbee is not started.");
    if (xTaskCreate(sensor_task, "sht45", 4096, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "failed to start the sensor task");
    }
}
