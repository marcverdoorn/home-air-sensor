#include "climate_cal.h"

#include "config.h"

#include <math.h>

/* Magnus formula, Sensirion constants for water above 0 °C. Result in hPa. */
static float saturation_vapour_pressure(float temperature_c)
{
    return 6.112f * expf(17.62f * temperature_c / (243.12f + temperature_c));
}

float climate_cal_temperature(float raw_c)
{
    /*
     * The fit is room = GAIN * raw + OFFSET, so the self-heating at a raw
     * reading is raw - room. Outside the calibrated raw range the
     * self-heating stays at the value of the nearest end. The fitted slope is
     * not extrapolated.
     */
    float x = raw_c;
    if (x < SHT45_CAL_RAW_MIN_C) {
        x = SHT45_CAL_RAW_MIN_C;
    }
    if (x > SHT45_CAL_RAW_MAX_C) {
        x = SHT45_CAL_RAW_MAX_C;
    }
    const float self_heating_c = x - (SHT45_CAL_GAIN * x + SHT45_CAL_OFFSET_C);
    return raw_c - self_heating_c;
}

float climate_cal_humidity(float raw_rh, float raw_c, float room_c)
{
    float rh = raw_rh * saturation_vapour_pressure(raw_c) / saturation_vapour_pressure(room_c);
    if (rh < 0.0f) {
        rh = 0.0f;
    }
    if (rh > 100.0f) {
        rh = 100.0f;
    }
    return rh;
}
