#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Start the Zigbee router task. Sensor reads can run before the network joins. */
void zigbee_air_start(void);

/*
 * Publish the latest samples. Pass false for a value that was not read this
 * cycle. voc_valid is ignored while the VOC index is still 0 (blackout).
 */
void zigbee_air_publish(bool temperature_valid, float temperature_c, bool humidity_valid, float humidity_rh,
                        bool co2_valid, uint16_t co2_ppm, bool voc_valid, int32_t voc_index);
