#pragma once

#include <stdint.h>

#include "esp_err.h"

/* High-precision measurement, about 10 ms. The heater is not used. */
esp_err_t sht45_read(float *temperature_c, float *humidity_rh);

esp_err_t sht45_read_serial(uint32_t *serial);
