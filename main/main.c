/*
 * Home Air Sensor firmware.
 *
 * Zigbee runs whenever the board has power. USB Serial/JTAG on GPIO12/13 also
 * prints the same sensor lines the laptop viewer parses. A wall charger has no
 * USB host, so those prints go nowhere and Zigbee is the only output.
 *
 * SCD41_TEMPERATURE_OFFSET_C and SCD41_ASC_ENABLED live at the top of config.h.
 */

#include "climate_cal.h"
#include "config.h"
#include "i2c_bus.h"
#include "scd41.h"
#include "sgp40.h"
#include "sht45.h"
#include "zigbee_air.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

static const char *TAG = "air";

#define POWER_CYCLE_NVS_NAMESPACE "has"
#define POWER_CYCLE_NVS_KEY       "pwr_cycles"

static void power_cycle_store(uint8_t count)
{
    nvs_handle_t handle;
    if (nvs_open(POWER_CYCLE_NVS_NAMESPACE, NVS_READWRITE, &handle) != ESP_OK) {
        return;
    }
    nvs_set_u8(handle, POWER_CYCLE_NVS_KEY, count);
    nvs_commit(handle);
    nvs_close(handle);
}

static void power_cycle_window_end(void *arg)
{
    (void)arg;
    power_cycle_store(0);
}

/*
 * Count power-ons that end within FACTORY_RESET_WINDOW_MS. Returns true on the
 * power-on that reaches FACTORY_RESET_POWER_CYCLES. Only power-on resets count
 * (USB plug-in, or S1 on EN). Every other reset reason starts the count over,
 * so a crash loop or a flash cannot trigger it.
 */
static bool power_cycle_reset_requested(void)
{
    uint8_t count = 0;
    nvs_handle_t handle;
    if (nvs_open(POWER_CYCLE_NVS_NAMESPACE, NVS_READONLY, &handle) == ESP_OK) {
        nvs_get_u8(handle, POWER_CYCLE_NVS_KEY, &count);
        nvs_close(handle);
    }

    const esp_reset_reason_t reason = esp_reset_reason();
    count = reason == ESP_RST_POWERON ? count + 1 : 0;
    const bool reset = count >= FACTORY_RESET_POWER_CYCLES;
    if (reset) {
        count = 0;
    }
    power_cycle_store(count);

    if (count > 0) {
        ESP_LOGI(TAG, "Power cycle %u of %d for factory reset. Leave powered %d s to cancel", count,
                 FACTORY_RESET_POWER_CYCLES, FACTORY_RESET_WINDOW_MS / 1000);
        const esp_timer_create_args_t args = {.callback = power_cycle_window_end, .name = "pwr_window"};
        esp_timer_handle_t timer;
        if (esp_timer_create(&args, &timer) == ESP_OK) {
            esp_timer_start_once(timer, (uint64_t)FACTORY_RESET_WINDOW_MS * 1000ULL);
        }
    }
    return reset;
}

/*
 * USB console commands. "reset" clears the Zigbee network. "scan" lists the
 * Zigbee networks the board hears.
 * The driver drops output when no USB host is attached, so a wall charger
 * does not stall logging.
 */
static void console_task(void *arg)
{
    (void)arg;
    char line[32];
    size_t len = 0;
    while (true) {
        uint8_t c;
        if (usb_serial_jtag_read_bytes(&c, 1, portMAX_DELAY) != 1) {
            continue;
        }
        if (c != '\r' && c != '\n') {
            if (len < sizeof(line) - 1) {
                line[len++] = (char)c;
            }
            continue;
        }
        line[len] = '\0';
        len = 0;
        if (line[0] == '\0') {
            continue;
        }
        if (strcmp(line, "reset") == 0) {
            ESP_LOGW(TAG, "Console: factory reset requested");
            zigbee_air_request_factory_reset();
        } else if (strcmp(line, "scan") == 0) {
            zigbee_air_request_scan();
        } else {
            ESP_LOGI(TAG, "Console: unknown command \"%s\". Commands: reset, scan", line);
        }
    }
}

static void console_start(void)
{
    usb_serial_jtag_driver_config_t config = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    esp_err_t err = usb_serial_jtag_driver_install(&config);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "USB console input off: %s", esp_err_to_name(err));
        return;
    }
    usb_serial_jtag_vfs_use_driver();
    if (xTaskCreate(console_task, "console", 3072, NULL, 2, NULL) != pdPASS) {
        ESP_LOGW(TAG, "failed to start the console task");
    }
}

static void sleep_until(int64_t deadline_us)
{
    int64_t remaining_us = deadline_us - esp_timer_get_time();
    if (remaining_us > 0) {
        vTaskDelay(pdMS_TO_TICKS(remaining_us / 1000));
    }
}

static bool probe(uint8_t address)
{
    return i2c_bus_probe(address) == ESP_OK;
}

static void log_boot_sensors(bool sht45_ack, bool sgp40_ack, bool scd41_ack)
{
    ESP_LOGI(TAG, "----------------------------------------------------------------");
    ESP_LOGI(TAG, "HomeAirSensorV1");
    ESP_LOGI(TAG, "SCD41 offset %.2f C, ASC %s, measurement %s", SCD41_TEMPERATURE_OFFSET_C,
             SCD41_ASC_ENABLED ? "on" : "off", SCD41_MEASUREMENT_ENABLED ? "on" : "off");
    ESP_LOGI(TAG, "PROBE  SHT45 %s  SGP40 %s  SCD41 %s", sht45_ack ? "PASS" : "FAIL", sgp40_ack ? "PASS" : "FAIL",
             scd41_ack ? "PASS" : "FAIL");

    if (sht45_ack) {
        uint32_t serial = 0;
        if (sht45_read_serial(&serial) == ESP_OK) {
            ESP_LOGI(TAG, "SHT45  serial 0x%08lX", (unsigned long)serial);
        } else {
            ESP_LOGW(TAG, "SHT45  serial failed");
        }
    }

    if (sgp40_ack) {
        uint64_t serial = 0;
        if (sgp40_read_serial(&serial) == ESP_OK) {
            ESP_LOGI(TAG, "SGP40  serial 0x%012llX", (unsigned long long)serial);
        } else {
            ESP_LOGW(TAG, "SGP40  serial failed");
        }
    }

    if (scd41_ack) {
        uint64_t serial = 0;
        if (scd41_read_serial(&serial) == ESP_OK) {
            ESP_LOGI(TAG, "SCD41  serial 0x%012llX", (unsigned long long)serial);
        } else {
            ESP_LOGW(TAG, "SCD41  serial failed");
        }
    }
}

static void sensor_task(void *arg)
{
    (void)arg;

    ESP_ERROR_CHECK(i2c_bus_init());

    const bool sht45_ack = probe(SHT45_I2C_ADDR);
    const bool sgp40_ack = probe(SGP40_I2C_ADDR);
    const bool scd41_ack = probe(SCD41_I2C_ADDR);
    log_boot_sensors(sht45_ack, sgp40_ack, scd41_ack);

    if (sgp40_ack) {
        sgp40_init();
    }

    if (scd41_ack && SCD41_MEASUREMENT_ENABLED) {
        while (scd41_start() != ESP_OK) {
            ESP_LOGW(TAG, "SCD41  FAIL  start, retrying");
            vTaskDelay(pdMS_TO_TICKS(2000));
        }
    } else if (scd41_ack) {
        esp_err_t stop = scd41_stop();
        if (stop != ESP_OK) {
            ESP_LOGW(TAG, "SCD41  FAIL  stop: %s", esp_err_to_name(stop));
        } else {
            ESP_LOGI(TAG, "SCD41  OFF  idle, heater stopped for heat test");
        }
    }

    int64_t next_us = esp_timer_get_time();
    while (true) {
        next_us += (int64_t)SENSOR_PERIOD_MS * 1000;
        if (next_us < esp_timer_get_time()) {
            next_us = esp_timer_get_time() + (int64_t)SENSOR_PERIOD_MS * 1000;
        }

        float temperature_c = 0.0f;
        float humidity_rh = 0.0f;
        bool climate_ok = false;
        if (sht45_ack) {
            esp_err_t err = sht45_read(&temperature_c, &humidity_rh);
            climate_ok = err == ESP_OK;
            if (climate_ok) {
                ESP_LOGI(TAG, "SHT45  PASS  %.2f C  %.2f %%RH", temperature_c, humidity_rh);
            } else {
                ESP_LOGW(TAG, "SHT45  FAIL  %s", esp_err_to_name(err));
            }
        } else {
            ESP_LOGW(TAG, "SHT45  FAIL  no ACK");
        }

        int32_t voc_index = 0;
        uint16_t voc_raw = 0;
        bool voc_ok = false;
        if (sgp40_ack && climate_ok) {
            esp_err_t err = sgp40_read_voc_index(temperature_c, humidity_rh, &voc_index, &voc_raw);
            voc_ok = err == ESP_OK && voc_raw != 0 && voc_raw != 0xFFFF;
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "SGP40  FAIL  %s", esp_err_to_name(err));
            } else if (!voc_ok) {
                ESP_LOGW(TAG, "SGP40  FAIL  raw %u", voc_raw);
            } else {
                ESP_LOGI(TAG, "SGP40  PASS  raw %u  VOC index %ld%s", voc_raw, (long)voc_index,
                         voc_index == 0 ? " (blackout)" : "");
            }
        } else if (sgp40_ack) {
            ESP_LOGW(TAG, "SGP40  FAIL  no SHT45 compensation");
        } else {
            ESP_LOGW(TAG, "SGP40  FAIL  no ACK");
        }

        uint16_t co2_ppm = 0;
        float scd_temperature_c = 0.0f;
        float scd_humidity_rh = 0.0f;
        bool scd_ready = false;
        bool co2_ok = false;
        if (scd41_ack && SCD41_MEASUREMENT_ENABLED) {
            esp_err_t scd_err = scd41_read(&co2_ppm, &scd_temperature_c, &scd_humidity_rh, &scd_ready);
            if (scd_err != ESP_OK) {
                ESP_LOGW(TAG, "SCD41  FAIL  %s", esp_err_to_name(scd_err));
            } else if (!scd_ready) {
                ESP_LOGI(TAG, "SCD41  WAIT  data not ready yet");
            } else {
                co2_ok = true;
                ESP_LOGI(TAG, "SCD41  PASS  CO2 %u ppm  own %.2f C  %.2f %%RH (not used as room T/RH)", co2_ppm,
                         scd_temperature_c, scd_humidity_rh);
            }
        } else if (scd41_ack) {
            ESP_LOGI(TAG, "SCD41  OFF  measurement disabled");
        } else {
            ESP_LOGW(TAG, "SCD41  FAIL  no ACK");
        }

        /*
         * SGP40 compensation above uses the raw SHT45 values, the conditions at
         * the board. Zigbee gets room values with the self-heating removed.
         */
        float room_temperature_c = 0.0f;
        float room_humidity_rh = 0.0f;
        if (climate_ok) {
            room_temperature_c = climate_cal_temperature(temperature_c);
            room_humidity_rh = climate_cal_humidity(humidity_rh, temperature_c, room_temperature_c);
            ESP_LOGI(TAG, "ROOM   %.2f C  %.2f %%RH (self-heating corrected)", room_temperature_c, room_humidity_rh);
        }

        zigbee_air_publish(climate_ok, room_temperature_c, climate_ok, room_humidity_rh, co2_ok, co2_ppm, voc_ok,
                           voc_index);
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

    ESP_LOGI(TAG, "Home Air Sensor starting. SCD41 offset %.2f C, ASC %s, measurement %s",
             SCD41_TEMPERATURE_OFFSET_C, SCD41_ASC_ENABLED ? "on" : "off",
             SCD41_MEASUREMENT_ENABLED ? "on" : "off");

    const bool factory_reset = power_cycle_reset_requested();
    if (factory_reset) {
        ESP_LOGW(TAG, "Power-cycle sequence complete: factory reset");
    }

    console_start();
    zigbee_air_start(factory_reset);
    if (xTaskCreate(sensor_task, "sensors", 8192, NULL, 4, NULL) != pdPASS) {
        ESP_LOGE(TAG, "failed to start the sensor task");
    }
}
