/*
 * USB sensor self-test. Built with:
 *   idf.py -DSENSOR_SELFTEST=ON flash monitor
 *
 * Prints I2C probe results, serial numbers, and live SHT45 / SGP40 / SCD41
 * readings on the USB Serial/JTAG console. Zigbee is not started.
 */

#include "config.h"
#include "i2c_bus.h"
#include "scd41.h"
#include "sgp40.h"
#include "sht45.h"

#include "esp_check.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "selftest";

static bool word_crc_ok(const uint8_t *word)
{
    return sensirion_crc8(word, 2) == word[2];
}

static void print_separator(void)
{
    ESP_LOGI(TAG, "----------------------------------------------------------------");
}

static const char *err_name(esp_err_t err)
{
    return esp_err_to_name(err);
}

static void scan_bus(bool *sht45_ack, bool *sgp40_ack, bool *scd41_ack)
{
    *sht45_ack = false;
    *sgp40_ack = false;
    *scd41_ack = false;

    ESP_LOGI(TAG, "I2C scan of 0x08..0x77");
    int found = 0;
    for (uint8_t addr = 0x08; addr <= 0x77; addr++) {
        esp_err_t err = i2c_bus_probe(addr);
        if (err != ESP_OK) {
            continue;
        }
        found++;
        const char *name = "";
        if (addr == SHT45_I2C_ADDR) {
            *sht45_ack = true;
            name = "  SHT45";
        } else if (addr == SGP40_I2C_ADDR) {
            *sgp40_ack = true;
            name = "  SGP40";
        } else if (addr == SCD41_I2C_ADDR) {
            *scd41_ack = true;
            name = "  SCD41";
        } else {
            name = "  unexpected";
        }
        ESP_LOGI(TAG, "  ACK 0x%02x%s", addr, name);
    }
    if (found == 0) {
        ESP_LOGE(TAG, "  no devices answered");
    }
}

static esp_err_t read_two_word_serial(uint8_t address, const uint8_t *command, size_t command_length, uint32_t *out)
{
    ESP_RETURN_ON_ERROR(i2c_bus_write(address, command, command_length), TAG, "serial cmd");
    vTaskDelay(pdMS_TO_TICKS(10));
    uint8_t rx[6] = {0};
    ESP_RETURN_ON_ERROR(i2c_bus_read(address, rx, sizeof(rx)), TAG, "serial read");
    ESP_RETURN_ON_FALSE(word_crc_ok(&rx[0]) && word_crc_ok(&rx[3]), ESP_ERR_INVALID_CRC, TAG, "serial crc");
    *out = ((uint32_t)rx[0] << 24) | ((uint32_t)rx[1] << 16) | ((uint32_t)rx[3] << 8) | rx[4];
    return ESP_OK;
}

static esp_err_t read_three_word_serial(uint8_t address, uint16_t command, uint64_t *out)
{
    const uint8_t tx[2] = {(uint8_t)(command >> 8), (uint8_t)command};
    ESP_RETURN_ON_ERROR(i2c_bus_write(address, tx, sizeof(tx)), TAG, "serial cmd");
    vTaskDelay(pdMS_TO_TICKS(10));
    uint8_t rx[9] = {0};
    ESP_RETURN_ON_ERROR(i2c_bus_read(address, rx, sizeof(rx)), TAG, "serial read");
    ESP_RETURN_ON_FALSE(word_crc_ok(&rx[0]) && word_crc_ok(&rx[3]) && word_crc_ok(&rx[6]), ESP_ERR_INVALID_CRC, TAG,
                        "serial crc");
    *out = ((uint64_t)rx[0] << 40) | ((uint64_t)rx[1] << 32) | ((uint64_t)rx[3] << 24) | ((uint64_t)rx[4] << 16) |
           ((uint64_t)rx[6] << 8) | rx[7];
    return ESP_OK;
}

static bool plausible_sht45(float temperature_c, float humidity_rh)
{
    return temperature_c >= -20.0f && temperature_c <= 80.0f && humidity_rh >= 0.0f && humidity_rh <= 100.0f;
}

static bool plausible_sgp40_raw(uint16_t raw)
{
    return raw != 0 && raw != 0xFFFF;
}

static bool plausible_scd41(uint16_t co2_ppm, float temperature_c, float humidity_rh)
{
    return co2_ppm >= 350 && co2_ppm <= 10000 && temperature_c >= -20.0f && temperature_c <= 80.0f &&
           humidity_rh >= 0.0f && humidity_rh <= 100.0f;
}

static void sensor_test_task(void *arg)
{
    (void)arg;

    print_separator();
    ESP_LOGI(TAG, "HomeAirSensorV1 USB sensor self-test");
    ESP_LOGI(TAG, "SCD41 offset %.2f C, ASC %s", SCD41_TEMPERATURE_OFFSET_C, SCD41_ASC_ENABLED ? "on" : "off");
    print_separator();

    esp_err_t err = i2c_bus_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "I2C init failed: %s", err_name(err));
        ESP_LOGE(TAG, "RESULT  I2C FAIL  sensors not started");
        vTaskDelete(NULL);
        return;
    }

    bool sht45_ack = false;
    bool sgp40_ack = false;
    bool scd41_ack = false;
    scan_bus(&sht45_ack, &sgp40_ack, &scd41_ack);
    ESP_LOGI(TAG, "PROBE  SHT45 %s  SGP40 %s  SCD41 %s", sht45_ack ? "PASS" : "FAIL", sgp40_ack ? "PASS" : "FAIL",
             scd41_ack ? "PASS" : "FAIL");

    if (sht45_ack) {
        uint32_t serial = 0;
        const uint8_t command = 0x89;
        err = read_two_word_serial(SHT45_I2C_ADDR, &command, 1, &serial);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "SHT45  serial 0x%08lX", (unsigned long)serial);
        } else {
            ESP_LOGW(TAG, "SHT45  serial failed: %s", err_name(err));
        }
    }

    if (sgp40_ack) {
        uint64_t serial = 0;
        err = read_three_word_serial(SGP40_I2C_ADDR, 0x3682, &serial);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "SGP40  serial 0x%012llX", (unsigned long long)serial);
        } else {
            ESP_LOGW(TAG, "SGP40  serial failed: %s", err_name(err));
        }
        sgp40_init();
    }

    if (scd41_ack) {
        const uint8_t stop[2] = {0x3F, 0x86};
        err = i2c_bus_write(SCD41_I2C_ADDR, stop, sizeof(stop));
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "SCD41  stop periodic: %s", err_name(err));
        }
        vTaskDelay(pdMS_TO_TICKS(500));

        uint64_t serial = 0;
        err = read_three_word_serial(SCD41_I2C_ADDR, 0x3682, &serial);
        if (err == ESP_OK) {
            ESP_LOGI(TAG, "SCD41  serial 0x%012llX", (unsigned long long)serial);
        } else {
            ESP_LOGW(TAG, "SCD41  serial failed: %s", err_name(err));
        }

        if (SCD41_MEASUREMENT_ENABLED) {
            while (scd41_start() != ESP_OK) {
                ESP_LOGW(TAG, "SCD41  start failed, retrying");
                vTaskDelay(pdMS_TO_TICKS(2000));
            }
        } else {
            ESP_LOGI(TAG, "SCD41  OFF  idle, heater stopped for heat test");
        }
    }

    print_separator();
    ESP_LOGI(TAG, "Live readings every 1 s. SCD41 first sample takes about 5 s.");
    ESP_LOGI(TAG, "SGP40 VOC index stays 0 for about 45 s (algorithm blackout).");
    print_separator();

    unsigned sample = 0;
    unsigned sht45_ok_count = 0;
    unsigned sgp40_ok_count = 0;
    unsigned scd41_ok_count = 0;
    unsigned scd41_ready_count = 0;

    int64_t next_us = esp_timer_get_time();
    while (true) {
        next_us += (int64_t)SENSOR_PERIOD_MS * 1000;
        sample++;

        float temperature_c = 0.0f;
        float humidity_rh = 0.0f;
        bool sht45_ok = false;
        if (sht45_ack) {
            err = sht45_read(&temperature_c, &humidity_rh);
            sht45_ok = err == ESP_OK && plausible_sht45(temperature_c, humidity_rh);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "SHT45  FAIL  %s", err_name(err));
            } else if (!sht45_ok) {
                ESP_LOGW(TAG, "SHT45  FAIL  out of range  %.2f C  %.2f %%RH", temperature_c, humidity_rh);
            } else {
                sht45_ok_count++;
                ESP_LOGI(TAG, "SHT45  PASS  %.2f C  %.2f %%RH", temperature_c, humidity_rh);
            }
        } else {
            ESP_LOGW(TAG, "SHT45  FAIL  no ACK");
        }

        if (sgp40_ack && sht45_ok) {
            int32_t voc_index = 0;
            uint16_t voc_raw = 0;
            err = sgp40_read_voc_index(temperature_c, humidity_rh, &voc_index, &voc_raw);
            const bool raw_ok = err == ESP_OK && plausible_sgp40_raw(voc_raw);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "SGP40  FAIL  %s", err_name(err));
            } else if (!raw_ok) {
                ESP_LOGW(TAG, "SGP40  FAIL  raw %u", voc_raw);
            } else {
                sgp40_ok_count++;
                ESP_LOGI(TAG, "SGP40  PASS  raw %u  VOC index %ld%s", voc_raw, (long)voc_index,
                         voc_index == 0 ? " (blackout)" : "");
            }
        } else if (sgp40_ack) {
            ESP_LOGW(TAG, "SGP40  SKIP  no SHT45 compensation");
        } else {
            ESP_LOGW(TAG, "SGP40  FAIL  no ACK");
        }

        if (scd41_ack && SCD41_MEASUREMENT_ENABLED) {
            uint16_t co2_ppm = 0;
            float scd_t = 0.0f;
            float scd_rh = 0.0f;
            bool ready = false;
            err = scd41_read(&co2_ppm, &scd_t, &scd_rh, &ready);
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "SCD41  FAIL  %s", err_name(err));
            } else if (!ready) {
                ESP_LOGI(TAG, "SCD41  WAIT  data not ready yet");
            } else if (!plausible_scd41(co2_ppm, scd_t, scd_rh)) {
                ESP_LOGW(TAG, "SCD41  FAIL  CO2 %u ppm  own %.2f C  %.2f %%RH", co2_ppm, scd_t, scd_rh);
                scd41_ready_count++;
            } else {
                scd41_ok_count++;
                scd41_ready_count++;
                ESP_LOGI(TAG, "SCD41  PASS  CO2 %u ppm  own %.2f C  %.2f %%RH (not used as room T/RH)", co2_ppm, scd_t,
                         scd_rh);
            }
        } else if (scd41_ack) {
            ESP_LOGI(TAG, "SCD41  OFF  measurement disabled");
        } else {
            ESP_LOGW(TAG, "SCD41  FAIL  no ACK");
        }

        if (sample == 12 || sample % 30 == 0) {
            print_separator();
            ESP_LOGI(TAG, "SUMMARY after %u s", sample);
            ESP_LOGI(TAG, "  SHT45  %u/%u good reads  %s", sht45_ok_count, sample,
                     sht45_ok_count > 0 ? "WORKING" : "NOT WORKING");
            ESP_LOGI(TAG, "  SGP40  %u/%u good reads  %s", sgp40_ok_count, sample,
                     sgp40_ok_count > 0 ? "WORKING" : "NOT WORKING");
            ESP_LOGI(TAG, "  SCD41  %u good / %u ready / %u s  %s", scd41_ok_count, scd41_ready_count, sample,
                     scd41_ok_count > 0 ? "WORKING" : (scd41_ready_count > 0 ? "TALKING, VALUES BAD" : "NOT WORKING"));
            print_separator();
        }

        int64_t remaining_us = next_us - esp_timer_get_time();
        if (remaining_us > 0) {
            vTaskDelay(pdMS_TO_TICKS(remaining_us / 1000));
        } else {
            next_us = esp_timer_get_time();
        }
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "starting");
    if (xTaskCreate(sensor_test_task, "selftest", 8192, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "failed to start the self-test task");
    }
}
