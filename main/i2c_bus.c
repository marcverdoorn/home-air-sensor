#include "i2c_bus.h"

#include "config.h"

#include "driver/i2c_master.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"

static const char *TAG = "i2c";

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_sht45;
static i2c_master_dev_handle_t s_sgp40;
static i2c_master_dev_handle_t s_scd41;

uint8_t sensirion_crc8(const uint8_t *data, size_t length)
{
    uint8_t crc = 0xFF;
    for (size_t i = 0; i < length; i++) {
        crc ^= data[i];
        for (int bit = 0; bit < 8; bit++) {
            if (crc & 0x80) {
                crc = (uint8_t)((crc << 1) ^ 0x31);
            } else {
                crc <<= 1;
            }
        }
    }
    return crc;
}

static i2c_master_dev_handle_t device_for(uint8_t address)
{
    if (address == SHT45_I2C_ADDR) {
        return s_sht45;
    }
    if (address == SGP40_I2C_ADDR) {
        return s_sgp40;
    }
    if (address == SCD41_I2C_ADDR) {
        return s_scd41;
    }
    return NULL;
}

static esp_err_t add_device(uint8_t address, i2c_master_dev_handle_t *out)
{
    const i2c_device_config_t config = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = address,
        .scl_speed_hz = I2C_FREQUENCY_HZ,
    };
    return i2c_master_bus_add_device(s_bus, &config, out);
}

esp_err_t i2c_bus_init(void)
{
    const i2c_master_bus_config_t bus = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = I2C_SDA_GPIO,
        .scl_io_num = I2C_SCL_GPIO,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = false,
    };

    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus, &s_bus), TAG, "I2C bus");
    ESP_RETURN_ON_ERROR(add_device(SHT45_I2C_ADDR, &s_sht45), TAG, "SHT45");
    ESP_RETURN_ON_ERROR(add_device(SGP40_I2C_ADDR, &s_sgp40), TAG, "SGP40");
    ESP_RETURN_ON_ERROR(add_device(SCD41_I2C_ADDR, &s_scd41), TAG, "SCD41");
    ESP_LOGI(TAG, "SDA GPIO%d SCL GPIO%d at %d Hz", I2C_SDA_GPIO, I2C_SCL_GPIO, I2C_FREQUENCY_HZ);
    return ESP_OK;
}

esp_err_t i2c_bus_probe(uint8_t address)
{
    ESP_RETURN_ON_FALSE(s_bus, ESP_ERR_INVALID_STATE, TAG, "bus not started");
    return i2c_master_probe(s_bus, address, pdMS_TO_TICKS(I2C_TIMEOUT_MS));
}

esp_err_t i2c_bus_write(uint8_t address, const uint8_t *data, size_t length)
{
    i2c_master_dev_handle_t device = device_for(address);
    ESP_RETURN_ON_FALSE(device, ESP_ERR_INVALID_ARG, TAG, "unknown address 0x%02x", address);
    return i2c_master_transmit(device, data, length, pdMS_TO_TICKS(I2C_TIMEOUT_MS));
}

esp_err_t i2c_bus_read(uint8_t address, uint8_t *data, size_t length)
{
    i2c_master_dev_handle_t device = device_for(address);
    ESP_RETURN_ON_FALSE(device, ESP_ERR_INVALID_ARG, TAG, "unknown address 0x%02x", address);
    return i2c_master_receive(device, data, length, pdMS_TO_TICKS(I2C_TIMEOUT_MS));
}
