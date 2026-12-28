#pragma once

/*
 * SHT45 self-heating correction. The SHT45 sits on the same board as the
 * MCU, regulator and SCD41, so it reads warmer than the room. These functions
 * turn the raw SHT45 values into room values. The SHT45_CAL_* numbers are in
 * config.h.
 */

/* Room temperature from the raw SHT45 temperature. */
float climate_cal_temperature(float raw_c);

/*
 * Room humidity. The air at the sensor and in the room holds the same amount
 * of water (same dew point). Only the temperature differs, so the raw RH is
 * scaled by the ratio of saturation vapour pressures. Clamped to 0..100 %.
 */
float climate_cal_humidity(float raw_rh, float raw_c, float room_c);
