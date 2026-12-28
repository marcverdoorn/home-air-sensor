#pragma once

/*
 * Change these two, rebuild, and flash again while comparing the board with a
 * thermal camera. The offset is written to the SCD41 on every boot.
 *
 * SCD41_TEMPERATURE_OFFSET_C is the Sensirion default, 4 °C. It corrects only
 * the SCD41's own temperature and humidity. It does not change the CO2 reading
 * and it does not change the published SHT45 temperature.
 *
 * SCD41_ASC_ENABLED is 0 (off) or 1 (on). Automatic self-calibration stays off
 * until it is turned on here.
 */
#define SCD41_TEMPERATURE_OFFSET_C 4.0f
#define SCD41_ASC_ENABLED          0

#if SCD41_ASC_ENABLED != 0 && SCD41_ASC_ENABLED != 1
#error SCD41_ASC_ENABLED must be 0 or 1
#endif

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

/* Channels 11–26, so the router can join whichever channel the coordinator uses. */
#define ZIGBEE_PRIMARY_CHANNEL_MASK 0x07FFF800U
