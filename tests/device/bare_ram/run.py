"""Cardputer ADV, ROM download only. Run after building the probes."""
import argparse
import re
import struct
import sys
import time
from pathlib import Path
from statistics import median

import esptool

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from device import ROOT, claim

OUT = ROOT / "build/bare_ram"
IRAM = (0x40370000, 0x403E0000)
DRAM = (0x3FC88000, 0x3FD00000)


def checked(path):
    data = path.read_bytes()
    image = esptool.bin_image.LoadFirmwareImage("esp32s3", data)
    sizes = [0, 0, 0]
    entry = False
    for s in image.segments:
        end = s.addr + len(s.data)
        for i, (lo, hi) in enumerate((IRAM, DRAM, (0x50000000, 0x50002000))):
            if lo <= s.addr < end <= hi:
                sizes[i] += len(s.data)
                entry |= i == 0 and s.addr <= image.entrypoint < end
                break
        else:
            raise ValueError(f"Outside RAM at {s.addr:#x}")
    if not entry:
        raise ValueError("Entry outside loaded IRAM")
    print(path.name, "file, loaded IRAM, loaded DRAM, RTC:", len(data), *sizes)
    return image


def identify(port):
    esp = esptool.detect_chip(port)
    if esp.CHIP_NAME != "ESP32-S3" or esp.IS_STUB:
        esp._port.close()
        sys.exit("ESP32-S3 ROM required")
    return esp


def receive(line, marker, seconds):
    end = time.monotonic() + seconds
    data = b""
    while time.monotonic() < end:
        data += line.read(line.in_waiting or 1)
        if marker in data:
            return data
    raise RuntimeError(f"Missing {marker!r}, received {data[-160:]!r}")


def measure(esp, image):
    size = esp.ESP_RAM_BLOCK
    for s in image.segments:
        length = len(s.data)
        esp.mem_begin(length, (length + size - 1) // size, size, s.addr)
        for off in range(0, length, size):
            esp.mem_block(s.data[off:off+size], off // size)
    # Read the ACK and the marker together so SLIP decoding cannot consume the marker.
    line = esp._port
    line.timeout = 0.1
    args = struct.pack("<II", 0, image.entrypoint)
    start = time.perf_counter_ns()
    esp.command(esp.ESP_CMDS["MEM_END"], args, wait_response=False, timeout=0.1)
    data = receive(line, b"@ready\n", 4)
    ms = (time.perf_counter_ns() - start) / 1e6
    if b"@done\n" not in data:
        data += receive(line, b"@done\n", 4)
    rows = re.findall(rb"#([0-9a-f]{8} [0-9a-f]{8} [0-9a-f]{8})\n", data)
    if len(rows) != 11:
        raise RuntimeError(f"Expected 11 rows, got {len(rows)}")
    return ms, [[int(n, 16) for n in row.split()] for row in rows]


def restore(port, expected=None):
    with identify(port) as esp:
        esp.hard_reset()
        esp._port.timeout = 0.1
        boot = receive(esp._port, b"Returned from app_main", 15)
        system = re.search(rb"slots: SumiOS (\S+) from system_a,", boot)
        apps = re.search(rb"apps: .*? (\d+) listed", boot)
        if not system or not apps:
            raise RuntimeError("Unexpected boot")
        listed = int(apps[1])
        print("Verified system_a", system[1].decode(), listed, "listed")
        if expected is not None and listed != expected:
            raise RuntimeError(f"Expected {expected} apps, found {listed}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("port")
    parser.add_argument("--expect-apps", type=int)
    parser.add_argument("--bare-only", action="store_true")
    parser.add_argument("--pairs", type=int, default=2, choices=range(1, 21))
    opts = parser.parse_args()
    images = {"bare": checked(OUT / "bare.bin")}
    if not opts.bare_only:
        images["ref"] = checked(OUT / "ref/reference.bin")
    samples = {key: [] for key in images}
    with claim(opts.port):
        try:
            for i in range(opts.pairs):
                for key in reversed(images) if i % 2 else images:
                    with identify(opts.port) as esp:
                        ms, rows = measure(esp, images[key])
                        print(key, ms, "ms", *map(median, zip(*rows)))
                        samples[key].append((ms, rows))
        finally:
            restore(opts.port, opts.expect_apps)
    for key, runs in samples.items():
        series = [[ms for ms, _ in runs], *zip(*(r for _, rows in runs for r in rows))]
        for label, values in zip(("ms", "fill", "C", "PIE"), series):
            print(key, label, min(values), median(values), max(values))


if __name__ == "__main__":
    main()
