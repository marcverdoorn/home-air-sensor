# Hardware

KiCad design for the HomeAirSensorV1 board, with ready-to-order fabrication files.

| Top | Bottom |
| --- | --- |
| ![Top](HomeAirSensorV1_top.png) | ![Bottom](HomeAirSensorV1_bottom.png) |

## Files

| Path | What it is |
| --- | --- |
| [`kicad/`](kicad/) | KiCad 10 project: schematic, PCB and project settings |
| [`HomeAirSensorV1_schematic.pdf`](HomeAirSensorV1_schematic.pdf) | Schematic as PDF |
| [`HomeAirSensorV1_board.step`](HomeAirSensorV1_board.step) | 3D model of the assembled board, for enclosure design |
| [`fabrication/HomeAirSensorV1-gerbers.zip`](fabrication/HomeAirSensorV1-gerbers.zip) | Gerbers and drill file, ready to upload to a PCB fab |
| [`fabrication/gerbers/`](fabrication/gerbers/) | The same files unzipped, plus a drill map PDF |
| [`fabrication/HomeAirSensorV1-bom.csv`](fabrication/HomeAirSensorV1-bom.csv) | Bill of materials |
| [`fabrication/HomeAirSensorV1-positions.csv`](fabrication/HomeAirSensorV1-positions.csv) | Pick-and-place positions, top and bottom |

## Board

- Two layers, with components on both sides. The SCD41 is on the bottom. The SHT45 sits on the tab that sticks out of the [enclosure](../enclosure/).
- **Power:** USB-A plug, 5 V, through the PTC fuse F1. The MCP1826 regulator makes 3.3 V. A NUP4202 protects the USB data lines from ESD.
- **USB-A pinout:** looking into the plug, contacts on the lower tongue, logo up, the pins from left to right are GND, D+, D−, 5 V.
- **I2C:** GPIO6 SDA, GPIO7 SCL, with 4.7 kΩ pull-ups. The sensor addresses are 0x44 (SHT45), 0x59 (SGP40) and 0x62 (SCD41).
- **Buttons:** S1 is RST (EN) and S2 is BOOT (GPIO9). Each SKRPABE010 shorts its pads in pairs internally, so one pad of each pair is left unrouted on purpose. DRC reports those two pads as unconnected. Solder all four pads anyway, for strength.

## Main parts

| Ref | Part |
| --- | --- |
| U1 | Espressif ESP32-C6-MINI-1-N4 |
| U2 | Microchip MCP1826ST-3302E/EB (3.3 V LDO) |
| U3 | onsemi NUP4202 (USB ESD protection) |
| IC1 | Sensirion SGP40-D-R4 |
| IC2 | Sensirion SHT45-AD1B-R2 |
| IC3 | Sensirion SCD41-D-R2 |
| J1 | USB-A plug, right-angle SMT |
| S1, S2 | Alps SKRPABE010 |
| F1 | PTC fuse, 1812 |

The full list with values is in the [BOM](fabrication/HomeAirSensorV1-bom.csv).

## Opening the project

Open `kicad/HomeAirSensorV1.kicad_pro` in KiCad 10 or later. The schematic and PCB contain copies of every symbol and footprint, so you don't need any extra libraries to view, edit or plot them.

The manufacturer 3D models are **not included**, because their licenses generally don't allow redistribution. Without them, the KiCad 3D viewer shows those parts as empty footprints. To get the full 3D view:

1. Download the STEP models from the manufacturers (Espressif, Sensirion, Microchip, Alps, and the USB-A plug maker).
2. Put them in `kicad/3dmodels/` under these file names: `ESP32-C6-MINI-1-N4.stp`, `SCD41-D-R2.stp`, `SGP40-D-R4.stp`, `SHT45-AD1B-R2.stp`, `DDPAK3_MC_MCH.step`, `SKRPABE010.step`, `480372200.stp`.

Git ignores that folder.

## Ordering

1. Upload `fabrication/HomeAirSensorV1-gerbers.zip` to any PCB fab. It is a standard 2-layer board.
2. For assembly, upload the BOM and positions files as well. The SCD41 and the SGP40 are fine-pitch, no-lead packages (QFN/DFN-style), which are much easier to get right with a stencil and reflow than by hand.

The SCD41's center pad (pad 21) has a solid paste opening on purpose. Leave it that way.

## License

MIT, like the rest of the repository. Part names and trademarks belong to their manufacturers.
