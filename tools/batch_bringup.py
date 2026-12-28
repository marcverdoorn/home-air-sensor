#!/usr/bin/env python3
"""Flash and test many HomeAirSensorV1 boards one after another.

Stdout is only ACTION_REQUIRED / DONE / FAILED so a monitor can wake the
operator. Diagnostics go to the debug log. Plug the next board when asked.
Ctrl-C to stop.
"""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
import termios
import time
from pathlib import Path

PORT = "/dev/ttyACM0"
PROJECT = Path(__file__).resolve().parent.parent
BUILD = PROJECT / "build"
# Run from a shell where ESP-IDF's export.sh has been sourced, so these are set.
IDF_PATH = Path(os.environ.get("IDF_PATH", Path.home() / "esp/esp-idf"))
IDF_PYTHON = Path(os.environ["IDF_PYTHON_ENV_PATH"]) / "bin/python" if "IDF_PYTHON_ENV_PATH" in os.environ else Path(sys.executable)
ESPTOOL = IDF_PATH / "components/esptool_py/esptool/esptool.py"
LOG_DIR = PROJECT / "logs"
DEBUG_LOG = LOG_DIR / f"has_bringup_{os.getpid()}.log"
RESULTS_LOG = LOG_DIR / "has_bringup_results.log"

STABLE_S = 5.0
APP_WAIT_S = 35.0
FLASH_TIMEOUT_S = 90
CONSOLE_TIMEOUT_S = 90

SHT_RE = re.compile(r"SHT45\s+PASS\s+(\d+\.\d+)\s+C\s+(\d+\.\d+)\s+%RH")
SGP_RE = re.compile(r"SGP40\s+PASS\s+raw\s+(\d+)\s+VOC index\s+(-?\d+)")
SCD_RE = re.compile(r"SCD41\s+PASS\s+CO2\s+(\d+)\s+ppm")
PROBE_RE = re.compile(r"PROBE\s+SHT45\s+(\w+)\s+SGP40\s+(\w+)\s+SCD41\s+(\w+)")
SERIAL_RE = re.compile(r"(SHT45|SGP40|SCD41)\s+serial\s+(0x[0-9A-Fa-f]+)")
MAC_RE = re.compile(r"BASE MAC:\s*([0-9a-fA-F]{2}(?::[0-9a-fA-F]{2}){5})", re.I)
DOWNLOAD_RE = re.compile(r"waiting for download|DOWNLOAD\(")
APP_RE = re.compile(r"SPI_FAST_FLASH_BOOT|HomeAirSensorV1|Home Air Sensor starting")


def say(kind: str, msg: str) -> None:
    print(f"{kind}: {msg}", flush=True)
    log(f"{kind}: {msg}")


def log(msg: str) -> None:
    LOG_DIR.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%H:%M:%S")
    with DEBUG_LOG.open("a", encoding="utf-8") as fh:
        fh.write(f"{stamp} {msg}\n")


def record(line: str) -> None:
    LOG_DIR.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%Y-%m-%d %H:%M:%S")
    with RESULTS_LOG.open("a", encoding="utf-8") as fh:
        fh.write(f"{stamp}  {line}\n")


def port_exists() -> bool:
    return os.path.exists(PORT)


def port_writable() -> bool:
    try:
        fd = os.open(PORT, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        os.close(fd)
        return True
    except OSError:
        return False


def port_ctime() -> float | None:
    try:
        return os.stat(PORT).st_ctime
    except OSError:
        return None


def udev_serial() -> str:
    try:
        out = subprocess.check_output(
            ["udevadm", "info", "-q", "property", "-n", PORT],
            text=True,
            stderr=subprocess.DEVNULL,
        )
    except (subprocess.CalledProcessError, FileNotFoundError):
        return ""
    for line in out.splitlines():
        if line.startswith("ID_SERIAL_SHORT="):
            return line.split("=", 1)[1]
    return ""


def wait_until_ready() -> None:
    """Wait until ttyACM0 has stayed the same node for STABLE_S and is writable."""
    told_chmod = False
    told_boot = False
    last_ctime: float | None = None
    recreates = 0
    same_since: float | None = None

    while True:
        if not port_exists():
            last_ctime = None
            same_since = None
            time.sleep(0.25)
            continue

        ctime = port_ctime()
        if ctime is None:
            time.sleep(0.2)
            continue

        if last_ctime is None:
            last_ctime = ctime
            recreates = 1
            same_since = time.time()
            told_chmod = False
            log(f"port appeared ctime={ctime} serial={udev_serial()}")
        elif ctime != last_ctime:
            last_ctime = ctime
            recreates += 1
            same_since = time.time()
            told_chmod = False
            log(f"port recreated #{recreates} ctime={ctime}")
            if recreates >= 2 and not told_boot:
                say(
                    "ACTION_REQUIRED",
                    "Empty chip is USB-cycling. Hold S2 (boot), tap S1 (reset), then release S2. Leave the cable in.",
                )
                told_boot = True

        age = time.time() - same_since if same_since else 0
        cycling = recreates >= 2 and age < STABLE_S
        if cycling:
            time.sleep(0.3)
            continue

        if age < STABLE_S:
            time.sleep(0.25)
            continue

        if not port_writable():
            if not told_chmod:
                say("ACTION_REQUIRED", f"Run: sudo chmod a+rw {PORT}")
                told_chmod = True
            time.sleep(0.35)
            continue

        now_ctime = port_ctime()
        if now_ctime is not None and now_ctime == last_ctime:
            log(f"port ready serial={udev_serial()} age={age:.1f}s")
            return
        time.sleep(0.2)


def flash() -> tuple[bool, str]:
    cmd = [
        str(IDF_PYTHON),
        str(ESPTOOL),
        "--chip",
        "esp32c6",
        "-p",
        PORT,
        "-b",
        "460800",
        "--before",
        "default_reset",
        "--after",
        "hard_reset",
        "write_flash",
        "--flash_mode",
        "dio",
        "--flash_freq",
        "80m",
        "--flash_size",
        "4MB",
        "0x0",
        str(BUILD / "bootloader/bootloader.bin"),
        "0x20000",
        str(BUILD / "home_air_sensor.bin"),
        "0x8000",
        str(BUILD / "partition_table/partition-table.bin"),
        "0xf000",
        str(BUILD / "ota_data_initial.bin"),
    ]
    log("flash start: " + " ".join(cmd))
    try:
        proc = subprocess.run(
            cmd,
            capture_output=True,
            text=True,
            timeout=FLASH_TIMEOUT_S,
        )
    except subprocess.TimeoutExpired:
        log("flash timed out")
        return False, "flash timed out"
    out = (proc.stdout or "") + (proc.stderr or "")
    log("flash rc=" + str(proc.returncode))
    log(out[-4000:])
    mac = ""
    m = MAC_RE.search(out)
    if m:
        mac = m.group(1).lower()
    if proc.returncode != 0:
        tail = " ".join(out.strip().splitlines()[-4:])
        return False, f"flash failed: {tail}"
    return True, mac


def open_console():
    """Open USB Serial/JTAG without holding DTR/RTS, and without dropping DTR on close."""
    import serial

    ser = serial.Serial()
    ser.port = PORT
    ser.baudrate = 115200
    ser.timeout = 0.25
    ser.write_timeout = 0.25
    ser.dsrdtr = False
    ser.rtscts = False
    ser.dtr = False
    ser.rts = False
    ser.open()
    ser.dtr = False
    ser.rts = False
    try:
        fd = ser.fileno()
        attrs = termios.tcgetattr(fd)
        attrs[2] &= ~termios.HUPCL
        termios.tcsetattr(fd, termios.TCSANOW, attrs)
    except Exception as exc:
        log(f"termios HUPCL clear failed: {exc}")
    return ser


def close_console(ser) -> None:
    if ser is None:
        return
    try:
        ser.dtr = False
        ser.rts = False
        ser.close()
    except Exception as exc:
        log(f"console close: {exc}")


def wait_app_logs() -> str:
    told_chmod = False
    told_release = False
    last_ctime = port_ctime()
    combined = ""
    deadline = time.time() + CONSOLE_TIMEOUT_S
    saw_app = False
    app_deadline = deadline
    ser = None

    try:
        while time.time() < deadline:
            if not port_exists():
                close_console(ser)
                ser = None
                time.sleep(0.3)
                continue

            ctime = port_ctime()
            if ctime is not None and last_ctime is not None and ctime != last_ctime:
                last_ctime = ctime
                told_chmod = False
                close_console(ser)
                ser = None
                log("port re-enumerated after flash")
            elif last_ctime is None:
                last_ctime = ctime

            if not port_writable():
                close_console(ser)
                ser = None
                if not told_chmod:
                    say("ACTION_REQUIRED", f"Run: sudo chmod a+rw {PORT}")
                    told_chmod = True
                time.sleep(0.35)
                continue

            if ser is None:
                try:
                    ser = open_console()
                    log("console opened, DTR/RTS off, HUPCL cleared")
                except OSError as exc:
                    log(f"console open error: {exc}")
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
            except OSError as exc:
                log(f"console read error: {exc}")
                close_console(ser)
                ser = None
                time.sleep(0.4)
                continue

            if text:
                combined += text
                log("console chunk:\n" + text[-1500:])

            if DOWNLOAD_RE.search(text) and not APP_RE.search(combined):
                if not told_release:
                    say(
                        "ACTION_REQUIRED",
                        "Chip is in download mode. Release S2 fully, then tap S1 (reset).",
                    )
                    told_release = True
                continue

            if not saw_app and (APP_RE.search(combined) or SHT_RE.search(combined)):
                saw_app = True
                app_deadline = time.time() + APP_WAIT_S
                log("app boot seen, collecting sensor lines")

            if saw_app:
                if SHT_RE.search(combined) and SGP_RE.search(combined) and SCD_RE.search(combined):
                    return combined
                if time.time() >= app_deadline:
                    return combined
    finally:
        close_console(ser)

    return combined


def summarize(text: str, mac: str, usb_serial: str) -> str:
    probe = PROBE_RE.search(text)
    sht = SHT_RE.findall(text)
    sgp = SGP_RE.findall(text)
    scd = SCD_RE.findall(text)
    serials = dict(SERIAL_RE.findall(text))
    parts = [f"MAC {mac or usb_serial or '?'}"]
    if probe:
        parts.append(
            f"probe SHT45={probe.group(1)} SGP40={probe.group(2)} SCD41={probe.group(3)}"
        )
    if sht:
        t, rh = sht[-1]
        parts.append(f"SHT45 {t} C {rh} %RH ({len(sht)} ok)")
    else:
        parts.append("SHT45 FAIL")
    if sgp:
        raw, voc = sgp[-1]
        parts.append(f"SGP40 raw {raw} voc {voc} ({len(sgp)} ok)")
    else:
        parts.append("SGP40 FAIL")
    if scd:
        parts.append(f"SCD41 {scd[-1]} ppm ({len(scd)} ok)")
    else:
        parts.append("SCD41 FAIL")
    if serials:
        parts.append("serials " + " ".join(f"{k}={v}" for k, v in serials.items()))
    ok = bool(sht) and bool(sgp) and bool(scd)
    return ("PASS" if ok else "FAIL") + "  " + " | ".join(parts)


def wait_unplug() -> None:
    while port_exists():
        time.sleep(0.3)
    log("port gone")
    time.sleep(0.4)


def wait_plug() -> None:
    while not port_exists():
        time.sleep(0.25)
    log("port appeared")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--sensors-only-first",
        action="store_true",
        help="Do not flash the board that is already plugged in; only read sensors, then flash later boards.",
    )
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    for p in (
        IDF_PYTHON,
        ESPTOOL,
        BUILD / "home_air_sensor.bin",
        BUILD / "bootloader/bootloader.bin",
        BUILD / "partition_table/partition-table.bin",
        BUILD / "ota_data_initial.bin",
    ):
        if not Path(p).is_file():
            say("FAILED", f"missing {p}")
            return 1

    log(f"bringup start pid={os.getpid()} debug={DEBUG_LOG} sensors_only_first={args.sensors_only_first}")
    n = 0

    if args.sensors_only_first and port_exists():
        usb_serial = udev_serial()
        log(f"sensors-only first board usb_serial={usb_serial}")
        wait_until_ready()
        usb_serial = usb_serial or udev_serial()
        n = 1
        logs = wait_app_logs()
        report = summarize(logs, usb_serial.lower().replace("-", ":") if usb_serial else "", usb_serial)
        record(f"board {n} {report}")
        say(
            "ACTION_REQUIRED",
            f"Board {n} {report} — Unplug this board, plug the next one.",
        )
        wait_unplug()
    elif port_exists():
        say(
            "ACTION_REQUIRED",
            "Unplug the board that is already in, then plug the next HomeAirSensor.",
        )
        wait_unplug()
    else:
        say("ACTION_REQUIRED", "Plug in the next HomeAirSensor.")

    while True:
        wait_plug()
        usb_serial = udev_serial()
        log(f"board seen usb_serial={usb_serial}")
        wait_until_ready()
        usb_serial = usb_serial or udev_serial()

        n += 1
        log(f"flashing board {n} usb_serial={usb_serial}")
        ok, mac = flash()
        if not ok:
            report = f"board {n} FAIL  {mac}  USB {usb_serial or '?'}"
            record(report)
            say(
                "ACTION_REQUIRED",
                f"{report} — Unplug this board, set it aside, plug the next one.",
            )
            wait_unplug()
            continue

        logs = wait_app_logs()
        report = summarize(logs, mac, usb_serial)
        record(f"board {n} {report}")
        say(
            "ACTION_REQUIRED",
            f"Board {n} {report} — Unplug this board, plug the next one.",
        )
        wait_unplug()


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        say("DONE", "stopped")
        raise SystemExit(0)
