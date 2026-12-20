"""What the device tests share: building, writing to flash and reading the log."""

import re
import struct
import subprocess
import sys
import tempfile
import time
import zlib
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import flash_layout
import s3_flash
from s3_serial import claim


def partitions():
    """Name, offset and size of every partition in partitions.csv."""
    return [(name, p.offset, p.size) for name, p in flash_layout.partitions().items()]


def partition(name):
    """Offset and size of a partition in partitions.csv."""
    for row in partitions():
        if row[0] == name:
            return row[1:]
    sys.exit(f"partitions.csv has no `{name}`")


SLOT_B = partition("system_b")[0]
OTADATA = partition("otadata")[0]

# States of a slot. A new one is on trial once it has started.
NEW, CONFIRMED = 0, 2


def build(project, out, *options):
    """Builds an ESP-IDF project in `out` and returns what the build printed."""
    out.mkdir(parents=True, exist_ok=True)
    done = subprocess.run(
        ["idf.py", "-C", project, "-B", out, f"-DSDKCONFIG={out}/sdkconfig", *options, "build"],
        stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if done.returncode:
        sys.exit(done.stdout)
    return done.stdout


def start_next(slot, state=CONFIRMED):
    """The contents of `otadata` that start slot "a" or "b". Slot A is always confirmed."""

    def entry(sequence, state):
        crc = zlib.crc32(struct.pack("<I", sequence), 0xFFFFFFFF)
        return struct.pack("<I20xII", sequence, state, crc).ljust(4096, b"\xff")

    return entry(1, CONFIRMED) + (entry(2, state) if slot == "b" else b"\xff" * 4096)


def flash(port, out, parts):
    """Test builds share this interface. The ROM stays in download mode until restart()."""
    s3_flash.write(port, parts)


def backup(port, address, size, path):
    """Save only verified data. A failed transfer must leave a prior backup intact."""
    data = s3_flash.read(port, address, size)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as saved:
        saved.write(data)
    Path(saved.name).replace(path)
    return path


def restart(port):
    """Opening the port with both control lines released restarts the device once."""
    line = serial.Serial()
    line.port, line.baudrate, line.timeout = port, 115200, 0.1
    line.dtr = line.rts = False
    line.open()
    return line


def log_until(port, *patterns, timeout, stop=None):
    """Restarts the device and reads its log until every pattern has appeared, in this order, or for
    `timeout` seconds. An optional failure pattern stops the wait early. Returns whether they all
    appeared, and the log."""
    text, seen, found, end = "", 0, 0, time.time() + timeout
    line = None
    while time.time() < end and found < len(patterns):
        try:
            line = line or restart(port)
            text += line.read(4096).decode("utf-8", "replace")
        except (serial.SerialException, OSError):
            line = None
            time.sleep(0.1)
        if stop and re.search(stop, text):
            break
        while found < len(patterns) and (match := re.search(patterns[found], text[seen:])):
            seen, found = seen + match.end(), found + 1
    if line:
        line.close()
    return found == len(patterns), text
