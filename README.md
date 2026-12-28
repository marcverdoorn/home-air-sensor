# Home Air Sensor

![HomeAirSensorV1 board](hardware/HomeAirSensorV1_top.png)

Firmware for **HomeAirSensorV1**, a small USB-powered Zigbee air-quality sensor. An ESP32-C6 reads temperature, humidity, CO2 and VOC, publishes them over Zigbee to Home Assistant (ZHA or Zigbee2MQTT), and acts as a Zigbee **router**, so each sensor also extends your mesh.

| Value | Sensor | Zigbee cluster | Unit |
| --- | --- | --- | --- |
| Temperature | SHT45 | Temperature Measurement (0x0402) | 0.01 °C |
| Humidity | SHT45 | Relative Humidity (0x0405) | 0.01 %RH |
| CO2 | SCD41 | Carbon Dioxide (0x040D) | fraction of 1 (400 ppm = 0.0004) |
| VOC index | SGP40 | Analog Input (0x000C), present value | 1–500 |

Built on ESP-IDF and the Espressif Zigbee SDK. No ESPHome, no Wi-Fi, no cloud.

> **Status:** hobby project, early hardware. Sensors and calibration work on all boards built so far. Joining a Zigbee network is still being debugged on some setups; see [Troubleshooting](#troubleshooting).

## Contents

- [Hardware](#hardware)
- [Build](#build)
- [Flash](#flash)
- [Pair with Home Assistant](#pair-with-home-assistant)
- [Reset and move to another network](#reset-and-move-to-another-network)
- [USB console](#usb-console)
- [Calibration](#calibration)
- [Configuration](#configuration)
- [Troubleshooting](#troubleshooting)
- [Repository layout](#repository-layout)
- [License](#license)

## Hardware

| Part | Role |
| --- | --- |
| ESP32-C6-MINI-1-N4 | MCU and 802.15.4 radio (PCB antenna, max 20 dBm) |
| Sensirion SHT45 | Temperature and humidity, I2C 0x44 |
| Sensirion SCD41 | CO2 (photoacoustic NDIR), I2C 0x62 |
| Sensirion SGP40 | VOC, I2C 0x59, humidity-compensated with the SHT45 |
| MCP1826 | 5 V USB to 3.3 V regulator |

- **Power and programming:** a USB-A plug. 5 V in, and USB Serial/JTAG on GPIO12/13 for flashing and the console.
- **I2C:** SDA on GPIO6, SCL on GPIO7, 100 kHz, with 4.7 kΩ pull-ups on the board.
- **Buttons:** S1 is reset (EN). S2 is the download strap (GPIO9). There is no user button and no LED, so factory reset works by [power cycling](#reset-and-move-to-another-network).
- **PCB:** the KiCad project, schematic PDF, Gerbers, BOM and pick-and-place files are in [`hardware/`](hardware/).
- **Enclosure:** a two-part plastic enclosure; the STEP files are in [`enclosure/`](enclosure/). The SHT45 is on a PCB tab that sticks out of it. The calibration in `main/config.h` is for that layout.

## Build

You need [ESP-IDF v5.5](https://docs.espressif.com/projects/esp-idf/en/v5.5.4/esp32c6/get-started/) (tested with v5.5.4). The Zigbee library (`espressif/esp-zigbee-lib` 2.x) is downloaded automatically by the component manager, and `dependencies.lock` pins the version.

```sh
. "$HOME/esp/esp-idf/export.sh"    # path to your ESP-IDF install
git clone https://github.com/marcverdoorn/home-air-sensor.git
cd home-air-sensor
idf.py set-target esp32c6
idf.py build
```

There are three build flavours, selected with CMake options:

| Flavour | Command | What it does |
| --- | --- | --- |
| Production (default) | `idf.py build` | Zigbee router, all sensors, calibration, USB console |
| SHT45 heat test | `idf.py -B build-sht45-only -DSHT45_ONLY=ON build` | No Zigbee. SCD41 powered down, SGP40 heater off, SHT45 printed once a second. For measuring self-heating. |
| Sensor self-test | `idf.py -B build-selftest -DSENSOR_SELFTEST=ON build` | No Zigbee. Reads all sensors over USB. |

Use a separate `-B` build directory for each test flavour, so the production build in `build/` isn't overwritten.

## Flash

Plug the board into your computer. It shows up as `/dev/ttyACM0` on Linux, or as a COM port on Windows.

**First flash on a blank module.** The chip must be put in download mode by hand:

1. Hold **S2**.
2. Tap **S1**.
3. Release **S2**.

Then flash right away. An empty chip keeps re-enumerating on USB.

```sh
idf.py -p /dev/ttyACM0 erase-flash flash monitor
```

Later flashes don't need the buttons: `idf.py flash` switches the chip into download mode over USB. Exit the monitor with `Ctrl-]`.

**Use `erase-flash` when:**

- the partition table changes,
- the Zigbee endpoint, cluster or attribute layout changes, or
- you want the board to forget its network.

The Zigbee stack keeps its state in NVS.

**Linux permissions.** If the port is `root:uucp` (or `root:dialout`), add yourself to that group:

```sh
sudo usermod -aG uucp "$USER"   # or dialout; log out and in again
```

For a one-off test, `sudo chmod a+rw /dev/ttyACM0` also works.

## Pair with Home Assistant

1. Open permit-join in ZHA or Zigbee2MQTT.
2. Plug the sensor into any USB power: a charger or a computer.
3. A new (factory-new) sensor scans Zigbee channels 11–26 and joins as a router. If it finds no open network, it tries again every 15 s, so you can open permit-join before or after plugging it in.

The device reports manufacturer `Home Air Sensor` and model `HomeAirSensorV1`.

### ZHA

ZHA recognises the standard temperature, humidity and CO2 clusters on its own. The VOC index shows up as an analog input.

### Zigbee2MQTT

Zigbee2MQTT needs the external converter in [`zigbee2mqtt/home_air_sensor.mjs`](zigbee2mqtt/home_air_sensor.mjs):

1. Copy it into the `external_converters/` folder next to your `configuration.yaml`.
2. Restart Zigbee2MQTT.
3. Permit joining.

The converter exposes `temperature`, `humidity`, `co2` (ppm) and `voc_index`, and sets up reporting.

### Reporting

The sensor reports a value when it changes by more than:

| Value | Change |
| --- | --- |
| Temperature | 0.1 °C |
| Humidity | 0.5 %RH |
| CO2 | 20 ppm |
| VOC index | 5 points |

Reports are at most every 10 s and at least every 5 min. The coordinator can change these after binding.

After power-up:

- **VOC index:** stays unpublished for about 45 s while Sensirion's algorithm warms up.
- **CO2:** the first reading comes after about 5 s.

## Reset and move to another network

There is no button. Pick whichever fits:

| Method | How |
| --- | --- |
| **Remove it from the coordinator** | Remove the device in ZHA or Z2M while it is online. It gets a Leave command, clears its network data, restarts factory-new, and starts looking for a network again. |
| **Power-cycle reset** | Plug the sensor in, unplug it within 5 s, and do that **3 times in a row**. On the 3rd power-up it does a factory reset. Leave it plugged in for more than 5 s at any point and the count starts over. |
| **USB console** | Type `reset` and Enter on the [USB console](#usb-console). |
| **Erase over USB** | `idf.py -p /dev/ttyACM0 erase-flash flash` |

For the power-cycle reset:

- Only real power-ons count, so crashes, watchdog resets and flashing never trigger it.
- A tap of S1 also counts as a power-on.
- Set the number of cycles and the time window in `config.h`.

After a reset, open permit-join on the new network and the sensor joins within about 15 s.

A sensor that is still paired but loses its coordinator (for example after a reboot) keeps its network and keeps trying to rejoin it. It does not wander off to another network.

## USB console

The console prints every reading once a second. It works whether or not Zigbee has joined.

```
SHT45  PASS  25.81 C  41.20 %RH
ROOM   18.62 C  64.37 %RH (self-heating corrected)
SGP40  PASS  raw 28488  VOC index 102
SCD41  PASS  CO2 612 ppm  own 29.10 C  37.92 %RH (not used as room T/RH)
```

- `SHT45` is the raw sensor reading.
- `ROOM` is the calibrated value that goes out over Zigbee.

Commands (type them and press Enter):

| Command | What it does |
| --- | --- |
| `scan` | Lists every Zigbee network the sensor hears: channel, PAN ID, extended PAN ID, and whether permit-join is open. |
| `reset` | Factory reset: forget the network and restart. |

Helper scripts in `tools/` need `pyserial`. The ESP-IDF Python environment already has it.

| Script | What it does |
| --- | --- |
| `watch_sensors.py` | Live view of the console, redrawn every second |
| `watch_every_5s.py` | One snapshot every 5 s |
| `flash_release.py` | Flash the production build and check the sensors |
| `batch_bringup.py` | Flash and test many boards one after another |
| `sht45_heat_test.py` | Flash the SHT45 heat-test build and log temperature |

Run them from a shell where ESP-IDF's `export.sh` is sourced. Logs go to `logs/`.

> **Note:** with default settings, opening the serial port toggles DTR/RTS, which resets the ESP32-C6. The scripts open the port with DTR and RTS off and clear `HUPCL` to avoid this.

## Calibration

The SHT45 shares the board with the MCU, regulator and SCD41, so it reads several degrees above room temperature. The firmware corrects this before publishing:

- **Temperature:** `room = GAIN × raw + OFFSET`, fitted against a reference thermometer. Outside the calibrated raw range, the correction is held at its end value instead of extrapolating the slope.
- **Humidity:** the air at the sensor and in the room hold the same amount of water. The firmware keeps the dew point constant and recalculates RH at the corrected room temperature, using the Magnus formula. Without this step, humidity would read far too low.
- **SGP40:** VOC compensation still uses the raw SHT45 values, because those describe the air at the board.

Current values, for the enclosed board:

```c
#define SHT45_CAL_GAIN          0.7185f
#define SHT45_CAL_OFFSET_C      0.08f
#define SHT45_CAL_RAW_MIN_C     25.8f
#define SHT45_CAL_RAW_MAX_C     27.0f
```

The fit matches the reference to within ±0.2 °C. Values for a bare PCB without the enclosure are in the comment in `config.h`.

The correction assumes the board is warm. For the first 10–30 min after power-up it over-corrects: it reads too cold and too humid.

**To recalibrate your own build:**

1. Put the sensor next to a reference thermometer.
2. Let both settle for at least 30 min.
3. Note the raw `SHT45` console value and the reference.
4. Repeat at a few room temperatures, ideally 5 °C or more apart.
5. Fit a straight line, `reference = GAIN × raw + OFFSET`, and put the numbers in `config.h`.

For no correction, set `GAIN 1.0f` and `OFFSET 0.0f`.

## Configuration

Everything you would normally change is in [`main/config.h`](main/config.h):

| Setting | Default | Meaning |
| --- | --- | --- |
| `SCD41_MEASUREMENT_ENABLED` | 1 | 0 stops the SCD41 (no CO2, less self-heating) |
| `SCD41_TEMPERATURE_OFFSET_C` | 4.0 | Sensirion's offset for the SCD41's own T/RH only. Does not affect CO2 or published values. |
| `SCD41_ASC_ENABLED` | 0 | SCD41 automatic self-calibration. Leave it off indoors unless the sensor sees fresh air (~400 ppm) regularly. |
| `SHT45_CAL_*` | see above | Self-heating correction |
| `FACTORY_RESET_POWER_CYCLES` / `_WINDOW_MS` | 3 / 5000 | Power-cycle reset |
| `ZIGBEE_REPORT_*` | 10 s / 300 s | Default reporting interval and thresholds |
| `ZIGBEE_PRIMARY_CHANNEL_MASK` | 11–26 | Channels to search |
| `ZIGBEE_MAX_CHILDREN` | 10 | End devices this router accepts |
| `ZIGBEE_TX_POWER_DBM` | 20 | Already the hardware maximum |

## Troubleshooting

**The sensor doesn't join.** Watch the USB console. A log line of `Network steering failed (0x03)` means it heard no network that is open for joining. Type `scan`:

| Scan result | Likely cause |
| --- | --- |
| No networks at all | The sensor can't hear the coordinator. Move it closer for the first join. Keep the antenna end away from metal, USB power meters and cables. |
| Your network, `permit-join closed` | Permit-join isn't really open, or it timed out. In Z2M, permit join on all devices, not via one specific router. |
| Your network, `permit-join OPEN`, and still no join | Check the coordinator log for a rejected or failed device. |

**`Joined network: PAN …` appears in the log, but the device doesn't show up in Z2M.** The external converter isn't loaded. Check the Z2M startup log.

**Readings look too cold or too humid.** The board hasn't warmed up yet, or your enclosure differs from the one calibrated here. See [Calibration](#calibration).

**The board ends up in download mode (`waiting for download`).** It was reset with S2 held, or the serial port toggled the straps. Release S2 and tap S1.

## Repository layout

```
main/
  main.c              sensor loop, USB console, power-cycle reset
  zigbee_air.c        Zigbee router: endpoint, reporting, commissioning, scan
  climate_cal.c       self-heating correction (temperature and humidity)
  sht45.c sgp40.c scd41.c i2c_bus.c   sensor drivers
  sht45_only.c        SHT45 heat-test app (-DSHT45_ONLY=ON)
  sensor_test.c       sensor self-test app (-DSENSOR_SELFTEST=ON)
  config.h            settings
  third_party/        Sensirion gas index algorithm (BSD-3-Clause)
hardware/             KiCad project, schematic PDF, Gerbers, BOM, renders
enclosure/            enclosure STEP files (front and back half)
zigbee2mqtt/          Zigbee2MQTT external converter
tools/                flashing, bring-up and console scripts
partitions.csv        flash layout (64 KB NVS for Zigbee data)
```

## License

MIT, see [LICENSE](LICENSE). The Sensirion gas index algorithm in `main/third_party/` is under its own BSD-3-Clause license; see `main/third_party/LICENSE`.
