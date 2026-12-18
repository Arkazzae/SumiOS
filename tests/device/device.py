"""What the device tests share: building, writing to flash and reading the log."""

import fcntl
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


def partitions():
    """Name, offset and size of every partition in partitions.csv."""
    rows = []
    for line in (ROOT / "partitions.csv").read_text().splitlines():
        cells = [c.strip() for c in line.split(",")]
        if len(cells) == 5 and not cells[0].startswith("#"):
            rows.append((cells[0], int(cells[3], 0), int(cells[4], 0)))
    return rows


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


def claim(port):
    """Waits until no other test uses the device. Keep the result for as long as you need it."""
    lock = open(Path(tempfile.gettempdir()) / f"sumios-{Path(port).name}.lock", "w")
    fcntl.flock(lock, fcntl.LOCK_EX)
    return lock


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
    """Writes `parts`, a dictionary from address to file or bytes. `out` is for temporary files.
    Each part must lie inside one partition and apart from the others, so that a test image that
    grew too large stops the test instead of overwriting what comes after it."""
    args, end = [], 0
    for address, part in sorted(parts.items()):
        size = len(part) if isinstance(part, bytes) else Path(part).stat().st_size
        inside = [name for name, at, length in partitions() if at <= address < at + length
                and address + size <= at + length]
        if not inside or address < end:
            sys.exit(f"{size} bytes at {address:#x} do not fit one partition on their own")
        end = address + size
        if isinstance(part, bytes):
            file = out / f"{address:x}.bin"
            file.write_bytes(part)
            part = file
        args += [hex(address), str(part)]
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
