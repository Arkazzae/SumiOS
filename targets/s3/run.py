"""Temporary S3 RAM launch. Restore the installed system on exit."""
import argparse
import re
import sys
import time
from pathlib import Path

from check import NAMES, OUT, frames
from image import DRAM, IRAM, decode

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from s3_serial import claim


def checked(demo=False):
    image = decode((OUT / ("demo.bin" if demo else "ram.bin")).read_bytes())
    for s in image.segments:
        print(f"RAM {s.addr:#x} + {len(s.data)} bytes")
    return image


def identify(port):
    from rom import connect
    return connect(port)


def display(data):
    # The product and the RAM images send their pictures by DMA.
    if b"@display-cpu" in data:
        raise RuntimeError("The panel is fed by the CPU: the DMA does not work")


def receive(line, marker, seconds, data=b""):
    end = time.monotonic() + seconds
    while marker not in data:
        if time.monotonic() >= end:
            raise RuntimeError(f"Missing {marker!r}")
        data += line.read(line.in_waiting or 1)
        display(data)
        if b"@sumios-s3-recovery\n" in data:
            raise RuntimeError("The native rescue desktop started in RAM-only mode")
        error = re.search(rb"!(clock|panel|navigation|frame|data)\n", data)
        if error:
            raise RuntimeError(error[1].decode())
    return data


def download(esp, image):
    size = esp.block_size
    for s in image.segments:
        length = len(s.data)
        esp.mem_begin(length, (length + size - 1) // size, size, s.addr)
        for off in range(0, length, size):
            esp.mem_block(s.data[off:off+size], off // size)
    line = esp.port
    line.timeout = 0.1
    start = time.perf_counter()
    esp.start(image.entrypoint)
    return start


def run(esp, image, expected, hold):
    start = download(esp, image)
    line = esp.port
    data = receive(line, b"@ready\n", 4)
    print(f"MEM_END to ready {(time.perf_counter() - start)*1000:.3f} ms")
    data = receive(line, b"@first\n", 4, data)
    print(f"MEM_END to first frame {(time.perf_counter() - start)*1000:.3f} ms")
    data = receive(line, b"@interactive\n", 8, data)
    if b"\n@display-dma\n" not in data:
        raise RuntimeError("Missing display line")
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
    data = receive(line, b"@timer-ok\n", 2, data.split(b"@interactive\n", 1)[1])
    print(f"Timer awake, interactive for {hold} s", flush=True)
    # A reset or stalled interrupt loop must not pass a long RAM run
    # merely because the desktop completed its first frame.
    pending = data.split(b"@timer-ok\n", 1)[1]
    deadline = time.monotonic() + hold + 2
    for _ in range(hold):
        data = receive(line, b"@tick\n", min(2, deadline - time.monotonic()), pending)
        pending = data.split(b"@tick\n", 1)[1]
    if hold:
        print(f"Verified {hold} scheduler heartbeats", flush=True)


def restore(esp, opts):
    print("Resetting to installed firmware", flush=True)
    esp.hard_reset()
    esp.port.timeout = 0.1
    if opts.expect_native:
        receive(esp.port, b"@sumios-s3-running\n", 15)
        print("Native desktop reached the timer loop")
        return
    boot = receive(esp.port, b"Returned from app_main", 15)
    system = re.search(rb"slots: SumiOS ([A-Za-z0-9._+-]{1,32}) from (system_[ab])( on trial)?,", boot)
    listed = re.search(rb"apps: .*? (\d{1,5}) listed", boot)
    if not system or not listed:
        raise RuntimeError("Missing SumiOS slot or installed app count after reset")
    current = f"{system[2].decode()} {system[1].decode()}, {int(listed[1])} listed"
    if (system[2] != b"system_a" or system[3] or
            (opts.expect_version is not None and system[1] != opts.expect_version.encode()) or
            (opts.expect_apps is not None and int(listed[1]) != opts.expect_apps)):
        raise RuntimeError(f"Unexpected restored system {current}" + (" on trial" if system[3] else ""))
    print(f"Verified {current}")


def temporary(opts, work):
    with claim(opts.port), identify(opts.port) as esp:
        try:
            work(esp)
        finally:
            try:
                restore(esp, opts)
            except Exception:
                print("Boot unverified. Reconnect USB, release G0 and use --restore-only "
                      "with the same expectations before another run.", file=sys.stderr)
                raise


def session(opts, image, expected):
    def work(esp):
        if image is not None:
            run(esp, image, expected, opts.hold)
    temporary(opts, work)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("port", nargs="?", help="omit for offline checks")
    parser.add_argument("--hold", type=int, default=2)
    parser.add_argument("--demo", action="store_true")
    parser.add_argument("--expect-native", action="store_true",
                        help="check for a native flash boot after reset")
    parser.add_argument("--expect-version")
    parser.add_argument("--expect-apps", type=int)
    parser.add_argument("--restore-only", action="store_true")
    opts = parser.parse_args()
    if opts.expect_native and (opts.expect_version is not None or opts.expect_apps is not None):
        parser.error("--expect-native cannot check a release version or app count")
    if opts.expect_version is None:
        opts.expect_version = "0.1.0-alpha.6"
    if opts.expect_apps is None:
        opts.expect_apps = 17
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
