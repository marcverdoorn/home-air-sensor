#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

/* Stop, apply the config.h offset and ASC setting, then start the 5 s cycle. */
esp_err_t scd41_start(void);

/*
 * *ready is false when the sensor has no new sample yet. That is not an error.
 * temperature_c and humidity_rh are the sensor's own readings and are not published.
 */
esp_err_t scd41_read(uint16_t *co2_ppm, float *temperature_c, float *humidity_rh, bool *ready);
