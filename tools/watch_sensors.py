#!/usr/bin/env python3
"""Print HomeAirSensorV1 USB console readings every second.

Reads the ESP32 USB Serial/JTAG console on /dev/ttyACM0 and redraws each second.
The same lines are printed whether Zigbee is joined or not.

    python3 tools/watch_sensors.py
    python3 tools/watch_sensors.py --port /dev/ttyACM0 --interval 1
"""

from __future__ import annotations

import argparse
import os
import re
import select
import sys
import termios
import time
from dataclasses import dataclass, field

SHT45_RE = re.compile(
    r"SHT45\s+(PASS|FAIL)\s+(?:(\d+\.\d+)\s+C\s+(\d+\.\d+)\s+%RH|.*)"
)
SGP40_RE = re.compile(
    r"SGP40\s+(PASS|FAIL)\s+raw\s+(\d+)\s+VOC index\s+(-?\d+)(?:\s+\((blackout)\))?"
)
SCD41_PASS_RE = re.compile(
    r"SCD41\s+PASS\s+CO2\s+(\d+)\s+ppm\s+own\s+(\d+\.\d+)\s+C\s+(\d+\.\d+)\s+%RH"
)
SCD41_WAIT_RE = re.compile(r"SCD41\s+WAIT")
SCD41_OFF_RE = re.compile(r"SCD41\s+OFF")
SCD41_FAIL_RE = re.compile(r"SCD41\s+FAIL")
SERIAL_RE = re.compile(r"(SHT45|SGP40|SCD41)\s+serial\s+(0x[0-9A-Fa-f]+)")
PROBE_RE = re.compile(r"PROBE\s+SHT45\s+(\w+)\s+SGP40\s+(\w+)\s+SCD41\s+(\w+)")


@dataclass
class Reading:
    status: str = "—"
    text: str = "waiting"
    updated: float = 0.0
    serial: str = ""


@dataclass
class State:
    sht45: Reading = field(default_factory=Reading)
    sgp40: Reading = field(default_factory=Reading)
    scd41: Reading = field(default_factory=Reading)
    connected: bool = False
    last_line_at: float = 0.0


def open_console(port: str) -> int:
    fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    attrs = termios.tcgetattr(fd)
    iflag, oflag, cflag, lflag, ispeed, ospeed, cc = attrs
    cflag |= termios.CLOCAL | termios.CREAD
    try:
        cflag &= ~termios.HUPCL
    except Exception:
        pass
    lflag &= ~(termios.ECHO | termios.ICANON | termios.ISIG)
    iflag &= ~(termios.ICRNL | termios.INLCR | termios.IXON | termios.IXOFF)
    oflag &= ~termios.OPOST
    cc[termios.VMIN] = 0
    cc[termios.VTIME] = 0
    termios.tcsetattr(fd, termios.TCSANOW, [iflag, oflag, cflag, lflag, ispeed, ospeed, cc])
    return fd


def age(ts: float, now: float) -> str:
    if ts <= 0:
        return "no data yet"
    seconds = max(0, int(now - ts))
    return f"{seconds}s ago"


def apply_line(state: State, line: str, now: float) -> None:
    state.last_line_at = now
    match = SERIAL_RE.search(line)
    if match:
        name, serial = match.group(1), match.group(2)
        getattr(state, name.lower()).serial = serial
        return

    match = SHT45_RE.search(line)
    if match:
        status = match.group(1)
        if match.group(2) is not None:
            state.sht45 = Reading(
                status=status,
                text=f"{float(match.group(2)):.2f} °C    {float(match.group(3)):.2f} %RH",
                updated=now,
                serial=state.sht45.serial,
            )
        else:
            state.sht45.status = status
            state.sht45.text = line.split("SHT45", 1)[-1].strip()
            state.sht45.updated = now
        return

    match = SGP40_RE.search(line)
    if match:
        status, raw, voc, blackout = match.group(1), match.group(2), match.group(3), match.group(4)
        extra = "    warming up" if blackout else ""
        state.sgp40 = Reading(
            status=status,
            text=f"raw {raw}    VOC index {voc}{extra}",
            updated=now,
            serial=state.sgp40.serial,
        )
        return

    match = SCD41_PASS_RE.search(line)
    if match:
        state.scd41 = Reading(
            status="PASS",
            text=f"{match.group(1)} ppm    own {float(match.group(2)):.2f} °C    {float(match.group(3)):.2f} %RH",
            updated=now,
            serial=state.scd41.serial,
        )
        return

    if SCD41_WAIT_RE.search(line):
        if state.scd41.updated <= 0:
            state.scd41.status = "WAIT"
            state.scd41.text = "waiting for first 5 s sample"
        return

    if SCD41_OFF_RE.search(line):
        state.scd41.status = "OFF"
        state.scd41.text = "measurement disabled, heater idle"
        state.scd41.updated = now
        return

    if SCD41_FAIL_RE.search(line):
        state.scd41.status = "FAIL"
        state.scd41.text = line.split("SCD41", 1)[-1].strip()
        state.scd41.updated = now


def render(state: State, port: str, interval: int) -> str:
    now = time.time()
    clock = time.strftime("%H:%M:%S")
    link = "connected" if state.connected and (now - state.last_line_at) < 5 else "no console data"
    lines = [
        f"HomeAirSensorV1    {clock}    {port}    {link}",
        "",
        f"  SHT45   {state.sht45.status:<5}  {state.sht45.text}",
        f"          {age(state.sht45.updated, now)}"
        + (f"    serial {state.sht45.serial}" if state.sht45.serial else ""),
        "",
        f"  SGP40   {state.sgp40.status:<5}  {state.sgp40.text}",
        f"          {age(state.sgp40.updated, now)}"
        + (f"    serial {state.sgp40.serial}" if state.sgp40.serial else ""),
        "",
        f"  SCD41   {state.scd41.status:<5}  {state.scd41.text}",
        f"          {age(state.scd41.updated, now)}"
        + (f"    serial {state.scd41.serial}" if state.scd41.serial else ""),
        "",
        f"  Updates every {interval} s. Ctrl-C to quit.",
    ]
    return "\n".join(lines)


def draw(state: State, port: str, interval: int) -> None:
    sys.stdout.write("\033[2J\033[H")
    sys.stdout.write(render(state, port, interval))
    sys.stdout.write("\n")
    sys.stdout.flush()


def main() -> int:
    parser = argparse.ArgumentParser(description="Laptop viewer for the USB sensor self-test.")
    parser.add_argument("--port", default="/dev/ttyACM0")
    parser.add_argument("--interval", type=float, default=1.0)
    args = parser.parse_args()

    state = State()
    buf = b""
    fd = None
    next_draw = 0.0

    print(f"Opening {args.port} ...", flush=True)
    while True:
        now = time.time()
        if fd is None:
            try:
                fd = open_console(args.port)
                state.connected = True
                state.last_line_at = now
            except OSError as err:
                state.connected = False
                if now >= next_draw:
                    draw(state, args.port, int(args.interval))
                    next_draw = now + args.interval
                time.sleep(0.5)
                continue

        ready, _, _ = select.select([fd], [], [], 0.25)
        if ready:
            try:
                chunk = os.read(fd, 4096)
            except OSError:
                chunk = b""
            if not chunk:
                os.close(fd)
                fd = None
                state.connected = False
            else:
                buf += chunk
                while b"\n" in buf:
                    raw, buf = buf.split(b"\n", 1)
                    line = raw.decode("utf-8", errors="replace").strip()
                    if line:
                        apply_line(state, line, time.time())

        if now >= next_draw:
            draw(state, args.port, int(args.interval))
            next_draw = now + args.interval


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        print("\nStopped.", file=sys.stderr)
        raise SystemExit(0)
