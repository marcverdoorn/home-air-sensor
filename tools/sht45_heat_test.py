#!/usr/bin/env python3
"""Flash the SHT45-only heat-test image and stream temperature over USB.

Stdout is ACTION_REQUIRED / DONE / FAILED. Readings also go to the log.
"""

from __future__ import annotations

import os
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import batch_bringup as bb

bb.BUILD = bb.PROJECT / "build-sht45-only"
HEAT_LOG = bb.LOG_DIR / "sht45_heat_test.log"
SHT_BANNER = "SHT45-only heat test"


def append_heat(text: str) -> None:
    bb.LOG_DIR.mkdir(parents=True, exist_ok=True)
    with HEAT_LOG.open("a", encoding="utf-8") as fh:
        fh.write(text)
        if text and not text.endswith("\n"):
            fh.write("\n")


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
        bb.say("ACTION_REQUIRED", "Plug in a HomeAirSensor for the SHT45-only heat test.")
        bb.wait_plug()
    bb.wait_until_ready()

    usb_serial = bb.udev_serial()
    bb.log(f"flashing SHT45-only usb_serial={usb_serial}")
    ok, mac = bb.flash()
    if not ok:
        bb.say("FAILED", f"flash failed: {mac}")
        return 1

    told_chmod = False
    told_release = False
    last_ctime = bb.port_ctime()
    combined = ""
    ser = None
    reported = False
    sht_count = 0
    deadline = time.time() + 90

    try:
        while True:
            if not bb.port_exists():
                bb.close_console(ser)
                ser = None
                time.sleep(0.3)
                continue

            ctime = bb.port_ctime()
            if ctime is not None and last_ctime is not None and ctime != last_ctime:
                last_ctime = ctime
                told_chmod = False
                bb.close_console(ser)
                ser = None
            elif last_ctime is None:
                last_ctime = ctime

            if not bb.port_writable():
                bb.close_console(ser)
                ser = None
                if not told_chmod:
                    bb.say("ACTION_REQUIRED", f"Run: sudo chmod a+rw {bb.PORT}")
                    told_chmod = True
                time.sleep(0.35)
                continue

            if ser is None:
                try:
                    ser = bb.open_console()
                except OSError:
                    time.sleep(0.4)
                    continue

            try:
                buf = b""
                end = time.time() + 2.0
                while time.time() < end:
                    chunk = ser.read(4096)
                    if chunk:
                        buf += chunk
                text = buf.decode("utf-8", errors="replace")
            except OSError:
                bb.close_console(ser)
                ser = None
                time.sleep(0.4)
                continue

            if text:
                combined += text
                append_heat(text)
                bb.log("console chunk:\n" + text[-1500:])

            if bb.DOWNLOAD_RE.search(text) and SHT_BANNER not in combined and not bb.SHT_RE.search(combined):
                if not told_release:
                    bb.say(
                        "ACTION_REQUIRED",
                        "Chip is in download mode. Release S2 fully, then tap S1 (reset).",
                    )
                    told_release = True
                continue

            matches = bb.SHT_RE.findall(combined)
            sht_count = len(matches)
            if sht_count >= 5 and not reported:
                t, rh = matches[-1]
                serials = dict(bb.SERIAL_RE.findall(combined))
                sht_serial = serials.get("SHT45", "?")
                bb.say(
                    "DONE",
                    f"SHT45-only heat test running  MAC {mac or usb_serial or '?'}  "
                    f"SHT45 {t} C {rh} %RH ({sht_count} samples)  serial {sht_serial}  "
                    f"SCD41 powered down, SGP40 heater off, Zigbee off. "
                    f"Readings: {HEAT_LOG}",
                )
                reported = True
            elif not reported and time.time() > deadline:
                bb.say("FAILED", "no SHT45 samples after flash")
                return 1
    finally:
        bb.close_console(ser)

    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        bb.say("DONE", "stopped")
        raise SystemExit(0)
