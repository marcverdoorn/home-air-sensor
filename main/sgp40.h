#pragma once

#include <stdint.h>

#include "esp_err.h"

/* Call once before the 1 Hz read loop. */
void sgp40_init(void);

esp_err_t sgp40_read_serial(uint64_t *serial);

/* Turn the hotplate off. Idle until the next measure command. */
esp_err_t sgp40_heater_off(void);

/*
 * One compensated raw measurement plus one VOC-index update.
 * temperature_c and humidity_rh come from the SHT45.
 * voc_index is 0 during the algorithm's 45 s blackout, then 1..500.
 */
esp_err_t sgp40_read_voc_index(float temperature_c, float humidity_rh, int32_t *voc_index, uint16_t *raw_ticks);
