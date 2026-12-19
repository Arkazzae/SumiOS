"""Temporary S3 RAM launch. Restore the installed system on exit."""
import argparse
import re
import struct
import sys
import time

import esptool

from check import NAMES, OUT, frames

sys.path.insert(0, str(OUT.parents[1] / "tests/device"))
from device import claim
from bare_ram.run import identify

IRAM = 0x40380000
DRAM = 0x3FCA0000


def checked(demo=False):
    image = esptool.bin_image.LoadFirmwareImage("esp32s3", (OUT / ("demo.bin" if demo else "ram.bin")).read_bytes())
    segments = sorted(image.segments, key=lambda s: s.addr)
    if len(segments) != 2:
        raise ValueError("Expected data and code")
    for s, base in zip(segments, (DRAM, IRAM)):
        if s.addr != base or not 0 < len(s.data) <= 65536 or len(s.data) % 4:
            raise ValueError("Unexpected RAM layout")
        print(f"RAM {base:#x} + {len(s.data)} bytes")
    if image.entrypoint != IRAM + 12 or len(segments[1].data) <= 12:
        raise ValueError("Unexpected startup entry")
    # First three L32R literals from start.S. Keep loaded constants, BSS,
    # stack guard and stack disjoint even if the image is stale.
    top, start, end = struct.unpack_from("<III", segments[1].data)
    if (start != DRAM + ((len(segments[0].data) + 15) & ~15) or
            not start < end or end % 16 or top != end + 64 + 12288 or top > DRAM + 131072):
        raise ValueError("Invalid BSS or stack")
    return image


def receive(line, marker, seconds, data=b""):
    end = time.monotonic() + seconds
    while marker not in data:
        if time.monotonic() >= end:
            raise RuntimeError(f"Missing {marker!r}")
        data += line.read(line.in_waiting or 1)
        error = re.search(rb"!(clock|panel|navigation|frame)\n", data)
        if error:
            raise RuntimeError(error[1].decode())
    return data


def run(esp, image, expected, hold):
    size = esp.ESP_RAM_BLOCK
    for s in image.segments:
        length = len(s.data)
        esp.mem_begin(length, (length + size - 1) // size, size, s.addr)
        for off in range(0, length, size):
            esp.mem_block(s.data[off:off+size], off // size)
    line = esp._port
    line.timeout = 0.1
    args = struct.pack("<II", 0, image.entrypoint)
    start = time.perf_counter()
    esp.command(esp.ESP_CMDS["MEM_END"], args, wait_response=False, timeout=0.1)
    data = receive(line, b"@ready\n", 4)
    print(f"MEM_END to ready {(time.perf_counter() - start)*1000:.3f} ms")
    data = receive(line, b"@first\n", 4, data)
    print(f"MEM_END to first frame {(time.perf_counter() - start)*1000:.3f} ms")
    data = receive(line, b"@interactive\n", 8, data)
    timing = re.search(rb"T([0-9a-f]{8}) ", data)
    if not timing:
        raise RuntimeError("Missing timing")
    print("Entry to first frame", int(timing[1], 16), "cycles")
    if len(expected) > 1:
        pixels = re.search(rb"R([0-9a-f]{8} [0-9a-f]{8} [0-9a-f]{8})\n", data)
        if not pixels:
            raise RuntimeError("Missing panel pixels")
        print("RAMRD", pixels[1].decode())
        if pixels[1] != b"00fcfcfc 00000000 00fcfcfc":
            raise RuntimeError("Unexpected QR pixels")
    rows = re.findall(rb"([PF])([0-9a-f]{8} [0-9a-f]{8} [0-9a-f]{8})\n", data)
    if b"".join(tag for tag, _ in rows) != b"P" + b"F" * len(expected):
        raise RuntimeError("Incomplete telemetry")
    panel, *results = [[int(v, 16) for v in row.split()] for _, row in rows]
    print("Panel ID %06x MADCTL %02x keyboard %d" % tuple(panel))
    for name, (crc, render, spi) in zip(NAMES, results):
        print(f"{name}: CRC32 {crc:08x}, render {render} cycles, SPI {spi} cycles")
    if panel != [0x8181b3, 0x6c, 1] or [row[0] for row in results] != expected:
        raise RuntimeError("Readback or CRC mismatch")
    print(f"Interactive for {hold} s", flush=True)
    time.sleep(hold)


def restore(esp, version, apps):
    print("Resetting to installed firmware", flush=True)
    esp.hard_reset()
    esp._port.timeout = 0.1
    boot = receive(esp._port, b"Returned from app_main", 15)
    system = re.search(rb"slots: SumiOS (\S+) from system_a,", boot)
    listed = re.search(rb"apps: .*? (\d+) listed", boot)
    if not system or not listed or system[1] != version.encode() or int(listed[1]) != apps:
        raise RuntimeError("Unexpected system or app count after reset")
    print(f"Verified system_a {version}, {apps} listed")


def session(opts, image, expected):
    with claim(opts.port), identify(opts.port) as esp:
        try:
            if image is not None:
                run(esp, image, expected, opts.hold)
        finally:
            try:
                restore(esp, opts.expect_version, opts.expect_apps)
            except Exception:
                print("Boot unverified. Reconnect USB, release G0 and use --restore-only "
                      "before another run.", file=sys.stderr)
                raise


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("port", nargs="?", help="omit for offline checks")
    parser.add_argument("--hold", type=int, default=2)
    parser.add_argument("--demo", action="store_true")
    parser.add_argument("--expect-version", default="0.1.0-alpha.6")
    parser.add_argument("--expect-apps", type=int, default=17)
    parser.add_argument("--restore-only", action="store_true")
    opts = parser.parse_args()
    if opts.restore_only:
        if not opts.port:
            parser.error("--restore-only requires a port")
        session(opts, None, [])
        return
    if not 0 <= opts.hold <= 300:
        parser.error("--hold must be between 0 and 300 seconds")
    image = checked(opts.demo)
    expected = frames()
    if opts.demo:
        expected = expected[:1]
    if opts.port:
        session(opts, image, expected)


if __name__ == "__main__":
    main()
