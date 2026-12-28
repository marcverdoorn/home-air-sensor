# Enclosure

A two-part plastic enclosure for the HomeAirSensorV1 board. The SHT45 sits on a PCB tab that sticks out of the enclosure, so it measures room air instead of air warmed by the electronics inside.

| File | Part | Size (W × D × H) |
| --- | --- | --- |
| [`enclosure_front_v2.step`](enclosure_front_v2.step) | Front half | 96.9 × 94.9 × 10.8 mm |
| [`enclosure_back_v2.step`](enclosure_back_v2.step) | Back half | 96.9 × 99.6 × 10.7 mm |

Both files are STEP (AP242), in millimetres, with one solid each. They open in any CAD program (FreeCAD, Fusion, Onshape, SolidWorks), and most slicers can import STEP directly or after an export to STL or 3MF.

GitHub shows a 3D preview of STL files but not STEP. To look at the model, download it and open it in a CAD program or a slicer.

The temperature calibration in [`main/config.h`](../main/config.h) was measured with the board inside this enclosure. A different enclosure, or the bare PCB, changes how much the board heats the sensor, so recalibrate if you change it. See [Calibration](../README.md#calibration).

The enclosure is under the same MIT license as the rest of the repository.
