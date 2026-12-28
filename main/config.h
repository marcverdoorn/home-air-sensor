#pragma once

/*
 * Change these, rebuild, and flash again while comparing the board with a
 * thermal camera.
 *
 * SCD41_MEASUREMENT_ENABLED is 0 (idle, heater off) or 1 (5 s CO2 cycle).
 * Set it to 0 to see the SHT45 temperature without SCD41 self-heating.
 *
 * SCD41_TEMPERATURE_OFFSET_C is the Sensirion default, 4 °C. It is written
 * only when measurement is enabled. It corrects only the SCD41's own
 * temperature and humidity. It does not change CO2 or the published SHT45
 * temperature.
 *
 * SCD41_ASC_ENABLED is 0 (off) or 1 (on).
 */
#define SCD41_MEASUREMENT_ENABLED  1
#define SCD41_TEMPERATURE_OFFSET_C 4.0f
#define SCD41_ASC_ENABLED          0

#if SCD41_MEASUREMENT_ENABLED != 0 && SCD41_MEASUREMENT_ENABLED != 1
#error SCD41_MEASUREMENT_ENABLED must be 0 or 1
#endif
#if SCD41_ASC_ENABLED != 0 && SCD41_ASC_ENABLED != 1
#error SCD41_ASC_ENABLED must be 0 or 1
#endif

/*
 * SHT45 self-heating calibration (production image only), for the board in
 * its plastic enclosure with the SHT45 on the PCB tab outside it. All final
 * sensors are enclosed.
 *
 * Slope from the bare-PCB fit (four reference points, raw 20.7..25.4 °C,
 * room = 0.7185 * raw + 0.6513). Offset refitted to two enclosed points,
 * reference thermometer vs raw SHT45:
 *
 *   raw SHT45 °C   25.8   27.0
 *   reference °C   18.8   19.3
 *
 * Gives room = 0.7185 * raw + 0.08, residuals ±0.18 °C. Self-heating is
 * 7.0 °C at raw 25.8 and 7.7 °C at raw 27.0. Outside the raw range
 * SHT45_CAL_RAW_MIN_C..MAX_C the self-heating is held at the end value
 * instead of following the slope. Humidity is corrected from the same
 * temperatures (same dew point).
 *
 * Bare PCB (no enclosure): GAIN 0.7185f, OFFSET 0.6513f, RAW 20.7f..25.4f.
 * For no correction, set GAIN 1.0f and OFFSET 0.0f.
 */
#define SHT45_CAL_GAIN          0.7185f
#define SHT45_CAL_OFFSET_C      0.08f
#define SHT45_CAL_RAW_MIN_C     25.8f
#define SHT45_CAL_RAW_MAX_C     27.0f

/*
 * Factory reset with no button. FACTORY_RESET_POWER_CYCLES power-ons in a row,
 * each ended within FACTORY_RESET_WINDOW_MS, clear the Zigbee network. A tap
 * of S1 (EN) counts as a power-on too. Software, watchdog and USB resets
 * clear the count.
 */
#define FACTORY_RESET_POWER_CYCLES  3
#define FACTORY_RESET_WINDOW_MS     5000

/* I2C. External 4.7 kΩ pull-ups are on the board. 100 kHz is the SGP40 maximum. */
#define I2C_SDA_GPIO        6
#define I2C_SCL_GPIO        7
#define I2C_FREQUENCY_HZ    100000
#define I2C_TIMEOUT_MS      100

#define SHT45_I2C_ADDR      0x44
#define SGP40_I2C_ADDR      0x59
#define SCD41_I2C_ADDR      0x62

/* SHT45 and SGP40 are read once a second. SCD41 periodic measurement is 5 s. */
#define SENSOR_PERIOD_MS    1000
#define SCD41_SAMPLE_MS     5000

/*
 * Zigbee reporting. The coordinator (ZHA or Zigbee2MQTT) can overwrite these
 * after it binds the clusters. These are the values the device uses until then.
 */
#define ZIGBEE_REPORT_MIN_S         10
#define ZIGBEE_REPORT_MAX_S         300
#define ZIGBEE_REPORT_DELTA_TEMP_C  0.1f
#define ZIGBEE_REPORT_DELTA_RH      0.5f
#define ZIGBEE_REPORT_DELTA_CO2_PPM 20.0f
#define ZIGBEE_REPORT_DELTA_VOC     5.0f

#define ZIGBEE_ENDPOINT             1
#define ZIGBEE_STEER_RETRY_S        15
#define ZIGBEE_MAX_CHILDREN         10
/* ESP32-C6 802.15.4 max is 20 dBm (index 15). The module datasheet rates 19 dBm. */
#define ZIGBEE_TX_POWER_DBM         20

/* Channels 11–26, so the router can join whichever channel the coordinator uses. */
#define ZIGBEE_PRIMARY_CHANNEL_MASK 0x07FFF800U
