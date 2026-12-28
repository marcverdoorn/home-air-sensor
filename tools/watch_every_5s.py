#!/usr/bin/env python3
"""Print one USB sensor snapshot every 5 seconds."""

from __future__ import annotations

import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import batch_bringup as bb

INTERVAL_S = 5.0


def main() -> int:
    if not bb.port_exists():
        bb.say("ACTION_REQUIRED", "Plug in the HomeAirSensor.")
        bb.wait_plug()
    bb.wait_until_ready()

    ser = None
    buf = ""
    last_sht = last_sgp = last_scd = ""
    next_print = time.time() + INTERVAL_S
    n = 0
    told_release = False

    try:
        while True:
            if not bb.port_exists() or not bb.port_writable():
                bb.close_console(ser)
                ser = None
                told_release = False
                bb.wait_until_ready()
                continue
            if ser is None:
                try:
                    ser = bb.open_console()
                except OSError:
                    time.sleep(0.4)
                    continue
            try:
                chunk = ser.read(4096)
            except OSError:
                bb.close_console(ser)
                ser = None
                time.sleep(0.4)
                continue
            if chunk:
                text = chunk.decode("utf-8", errors="replace")
                buf += text
                if len(buf) > 20000:
                    buf = buf[-10000:]
                if bb.DOWNLOAD_RE.search(text) and not bb.SHT_RE.search(buf):
                    if not told_release:
                        bb.say(
                            "ACTION_REQUIRED",
                            "Chip is in download mode. Release S2 fully, then tap S1 (reset).",
                        )
                        told_release = True
                sht = bb.SHT_RE.findall(buf)
                sgp = bb.SGP_RE.findall(buf)
                scd = bb.SCD_RE.findall(buf)
                if sht:
                    t, rh = sht[-1]
                    last_sht = f"{t} C {rh} %RH"
                    told_release = False
                if sgp:
                    raw, voc = sgp[-1]
                    last_sgp = f"raw {raw} voc {voc}"
                if scd:
                    last_scd = f"{scd[-1]} ppm"

            now = time.time()
            if last_sht and now >= next_print:
                n += 1
                clock = time.strftime("%H:%M:%S")
                print(
                    f"READING {n} {clock}  SHT45 {last_sht}  |  "
                    f"SGP40 {last_sgp or '—'}  |  SCD41 {last_scd or '—'}",
                    flush=True,
                )
                next_print = now + INTERVAL_S
            time.sleep(0.05)
    except KeyboardInterrupt:
        bb.say("DONE", "stopped")
        return 0
    finally:
        bb.close_console(ser)


if __name__ == "__main__":
    raise SystemExit(main())
