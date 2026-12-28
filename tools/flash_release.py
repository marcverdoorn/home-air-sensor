#!/usr/bin/env python3
"""Flash the production Zigbee firmware onto the plugged-in board and leave it running."""

from __future__ import annotations

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import batch_bringup as bb

bb.BUILD = bb.PROJECT / "build"


def main() -> int:
    for p in (
        bb.IDF_PYTHON,
        bb.ESPTOOL,
        bb.BUILD / "home_air_sensor.bin",
        bb.BUILD / "bootloader/bootloader.bin",
        bb.BUILD / "partition_table/partition-table.bin",
        bb.BUILD / "ota_data_initial.bin",
    ):
        if not Path(p).is_file():
            bb.say("FAILED", f"missing {p}")
            return 1

    if not bb.port_exists():
        bb.say("ACTION_REQUIRED", "Plug in the HomeAirSensor over USB-C.")
        bb.wait_plug()
    bb.wait_until_ready()

    usb_serial = bb.udev_serial()
    bb.log(f"flashing production usb_serial={usb_serial}")
    ok, mac = bb.flash()
    if not ok:
        bb.say("FAILED", f"flash failed: {mac}")
        return 1

    logs = bb.wait_app_logs()
    report = bb.summarize(logs, mac, usb_serial)
    if report.startswith("PASS"):
        bb.say(
            "DONE",
            f"Release firmware running  {report}  Zigbee on, all sensors on. Leave it plugged for current measurement.",
        )
        return 0
    bb.say("FAILED", f"Release firmware booted but sensors: {report}")
    return 1


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        bb.say("DONE", "stopped")
        raise SystemExit(0)
