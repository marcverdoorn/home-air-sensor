# Home Air Sensor

Firmware for the Home Air Sensor board. An ESP32-C6-MINI-1 runs as a Zigbee router, reads the SHT45, SCD41, and SGP40 over I2C, and publishes:

| Value | Sensor | Zigbee cluster |
| --- | --- | --- |
| Temperature | SHT45 | Temperature Measurement (0x0402), 0.01 °C |
| Humidity | SHT45 | Relative Humidity (0x0405), 0.01 %RH |
| CO2 | SCD41 | Carbon Dioxide (0x040D), fraction of 1 (400 ppm is 0.0004) |
| VOC index | SGP40 | Analog Input (0x000C) present value, 1–500 |

The SCD41's own temperature and humidity are logged on USB and are not published. The model identifier is `HomeAirSensorV1`. ZHA picks the standard clusters up by itself. Zigbee2MQTT needs the converter in `zigbee2mqtt/home_air_sensor.mjs`.

There is no user button and no status LED. S1 resets the module (EN to ground). S2 pulls GPIO9 to ground for the ROM download mode. The firmware does not use GPIO8, GPIO9, GPIO12, or GPIO13, so USB Serial/JTAG on GPIO12/GPIO13 stays available for later flashes.

## Adjust the SCD41 during thermal testing

The two settings are at the top of `main/config.h`:

```c
#define SCD41_TEMPERATURE_OFFSET_C 4.0f
#define SCD41_ASC_ENABLED          0
```

`SCD41_TEMPERATURE_OFFSET_C` is the Sensirion default, 4 °C. It is written to the SCD41 on every boot. It corrects only the SCD41's own temperature and humidity. It does not change the CO2 reading and it does not change the published SHT45 temperature.

`SCD41_ASC_ENABLED` is `0` (automatic self-calibration off) or `1` (on).

Change the value, rebuild, and flash. Compare the board with a thermal camera. The USB log line `SCD41  CO2 ... own temperature ...` is the sensor's own reading, after the offset.

## Build

This project is built with ESP-IDF v5.5.4, installed at `~/esp/esp-idf`, and the ESP Zigbee SDK 2.x (`espressif/esp-zigbee-lib` 2.0.4 or newer).

```sh
. "$HOME/esp/esp-idf/export.sh"
cd ~/Work/home-air-sensor
idf.py set-target esp32c6
idf.py build
```

`export.sh` expects `cmake` and `ninja`. ESP-IDF can install both into `~/.espressif` when the system does not have them:

```sh
python3 "$IDF_PATH/tools/idf_tools.py" install cmake ninja
```

`dependencies.lock` pins the Zigbee component that the build resolved. Commit that file when it changes. `managed_components/` and `sdkconfig` stay untracked.

## Flash

The board is powered and programmed from the USB-A plug. The serial port is usually `/dev/ttyACM0`.

The first flash, on an empty module, needs the download strap:

1. Hold S2 (GPIO9 to ground).
2. Tap S1 (EN to ground) and release it.
3. Release S2.
4. Run:

```sh
idf.py -p /dev/ttyACM0 flash monitor
```

After this firmware is on the module, `idf.py flash` can reboot into download mode over USB Serial/JTAG without holding S2. Leave the monitor with Ctrl-].

There is no Zigbee OTA in this version. A changed endpoint, cluster, or attribute layout needs a full erase, because the stack keeps the old data model in NVS:

```sh
idf.py -p /dev/ttyACM0 erase-flash
```

That also makes the router leave its network. There is no button that does this.

## Join Home Assistant

Put the coordinator in permit-join, then power the board. It scans Zigbee channels 11–26 and joins as a router. The USB log prints the PAN id and channel when the join succeeds. If nothing is open, it tries again every 15 seconds.

Reports go out when a value moves by about 0.1 °C, 0.5 %RH, 20 ppm, or 5 VOC-index points, and at least every 5 minutes. The minimum gap is 10 seconds. ZHA or Zigbee2MQTT can overwrite those intervals after they bind the clusters. The VOC index stays at 0 for about 45 seconds while the Sensirion algorithm warms up, and it is published only once it reaches 1–500.

### Zigbee2MQTT

Copy `zigbee2mqtt/home_air_sensor.mjs` into the `external_converters` directory next to `configuration.yaml`, or set:

```yaml
external_converters:
  - home_air_sensor.mjs
```

Restart Zigbee2MQTT and permit joining. The converter asks for the same 10 second / 5 minute reporting intervals. CO2 uses the standard fraction-of-1 scaling, so 0.0004 is shown as 400 ppm.

## Readings

SHT45 and SGP40 are read once a second. The SGP40 raw measurement is compensated with that SHT45 sample. A failed SHT45 read skips the SGP40 for that second. The SCD41 runs its own 5 second periodic measurement. Samples are printed on the USB console even before the Zigbee network joins.

The VOC index algorithm in `main/third_party/` is Sensirion's gas-index algorithm, BSD-3-Clause. The license is in that directory.
