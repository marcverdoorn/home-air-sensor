#pragma once

#include <stdbool.h>
#include <stdint.h>

/*
 * Start the Zigbee router task. Sensor reads can run before the network joins.
 * With factory_reset true, the stack clears its network as soon as it is up
 * and restarts the chip factory-new.
 */
void zigbee_air_start(bool factory_reset);

/* Clear the Zigbee network and restart factory-new. Safe from any task. */
void zigbee_air_request_factory_reset(void);

/*
 * Publish the latest samples. Pass false for a value that was not read this
 * cycle. voc_valid is ignored while the VOC index is still 0 (blackout).
 */
void zigbee_air_publish(bool temperature_valid, float temperature_c, bool humidity_valid, float humidity_rh,
                        bool co2_valid, uint16_t co2_ppm, bool voc_valid, int32_t voc_index);

/* Active scan on channels 11-26. Logs every beacon heard (SCAN lines). Safe from any task. */
void zigbee_air_request_scan(void);
