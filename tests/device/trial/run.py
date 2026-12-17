"""Installs updates that fail in different ways and checks that the previous system comes back.

Needs a device with CardOS in slot A and the ESP-IDF environment:
    python tests/device/trial/run.py /dev/ttyACM0
It overwrites slot B and leaves slot A running.
"""

import re
import struct
import subprocess
import sys
import time
import zlib
from pathlib import Path

import serial

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
BUILD = ROOT / "build" / "trial"
SLOT_B = 0x220000
OTADATA = 0x9000

# What has to appear in the log, in this order.
TRIAL = r"from system_b on trial"
BACK = r"from system_a,"
CASES = {
    "crash": [TRIAL, r"IllegalInstruction", BACK],
    "late": [TRIAL, r"IllegalInstruction", BACK],
    "spin": [TRIAL, r"Task watchdog got triggered", BACK],
    "idle": [TRIAL, r"nothing on the screen in time", BACK],
    "good": [TRIAL, r"this system stays"],
}
TIMEOUT = 40


def build(name):
    out = BUILD / name
    done = subprocess.run(
        ["idf.py", "-C", HERE, "-B", out, f"-DSDKCONFIG={out}/sdkconfig", f"-DBEHAVIOUR={name}",
         "build"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if done.returncode:
        sys.exit(done.stdout)
    return out / "trial.bin"


def otadata(newest, state):
    """Slot A confirmed, and `newest` (1 for A, 2 for B) as the one to start."""

    def entry(sequence, state):
        crc = zlib.crc32(struct.pack("<I", sequence), 0xFFFFFFFF)
        return struct.pack("<I20xII", sequence, state, crc).ljust(4096, b"\xff")

    valid = 2
    return entry(1, valid) + (entry(newest, state) if newest > 1 else b"\xff" * 4096)


def flash(port, *parts):
    args = [str(a) for part in parts for a in part]
    # The log is read from the first start after writing, so esptool must not cause one itself.
    subprocess.run(
        [sys.executable, "-m", "esptool", "--chip", "esp32s3", "-p", port, "-b", "460800",
         "--after", "no-reset", "write-flash", *args],
        check=True, stdout=subprocess.DEVNULL)


def restart(port):
    """Opening the port with both control lines released restarts the device once."""
    line = serial.Serial()
    line.port, line.baudrate, line.timeout = port, 115200, 0.1
    line.dtr = line.rts = False
    line.open()
    return line


def log_until(port, patterns):
    text, found, end = "", 0, time.time() + TIMEOUT
    line = None
    while time.time() < end and found < len(patterns):
        try:
            line = line or restart(port)
            text += line.read(4096).decode("utf-8", "replace")
        except (serial.SerialException, OSError):
            line = None
            time.sleep(0.1)
        while found < len(patterns) and (match := re.search(patterns[found], text)):
            text, found = text[match.end():], found + 1
    if line:
        line.close()
    return found == len(patterns)


def main():
    port = sys.argv[1]
    BUILD.mkdir(parents=True, exist_ok=True)
    data = BUILD / "otadata.bin"
    failed = 0
    for name, expected in CASES.items():
        image = build(name)
        data.write_bytes(otadata(2, state=0))
        flash(port, (hex(SLOT_B), image), (hex(OTADATA), data))
        ok = log_until(port, expected)
        if ok and name == "good":
            ok = log_until(port, [r"from system_b,"])
        failed += not ok
        print("ok   " if ok else "FAIL ", name, flush=True)
    data.write_bytes(otadata(1, state=2))
    flash(port, (hex(OTADATA), data))
    log_until(port, [BACK])
    sys.exit(failed)


main()
