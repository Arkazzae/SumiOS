"""Check the S3 ROM boot path on three disposable disk.py fixtures."""
import hashlib
import os
import selectors
import shutil
import subprocess
import sys
import time
import zlib
from pathlib import Path

FRAMES = Path(__file__).resolve().parents[4] / "build/s3/frames.rgb565"
FRAME_SIZE = 240 * 135 * 2


def desktop():
    raw = FRAMES.read_bytes()
    if len(raw) != 12 * FRAME_SIZE:
        raise ValueError("Expected 12 native RGB565 frames")
    crcs = [zlib.crc32(raw[i:i + FRAME_SIZE]) for i in range(0, len(raw), FRAME_SIZE)]
    if len(set(crcs)) != 11 or crcs[0] != crcs[-1]:
        raise ValueError("Invalid host navigation sequence")
    return ["S3:primary", "@desktop", *(f"@frame {crc:08x}" for crc in crcs), "@desktop-ok"]


def check_uart(process, expected):
    # Keep stdin open. Closing the stdio backend also stops UART output on macOS.
    deadline = time.monotonic() + 15
    trace = bytearray()
    with selectors.DefaultSelector() as selector:
        selector.register(process.stdout, selectors.EVENT_READ)
        while time.monotonic() < deadline:
            if not selector.select(max(0, deadline - time.monotonic())):
                raise RuntimeError(f"Boot timeout: {bytes(trace[-1024:])!r}")
            chunk = os.read(process.stdout.fileno(), 4096)
            if not chunk or len(trace) + len(chunk) > 65536:
                raise RuntimeError(f"Unexpected emulator output: {bytes(trace[-1024:])!r}")
            trace.extend(chunk)
            lines = trace.decode("ascii", "replace").split("\n")[:-1]
            markers = [line.rstrip("\r") for line in lines if line.startswith(("S3:", "@", "!"))]
            if markers != expected[:len(markers)]:
                raise RuntimeError(f"Expected {expected}, received {markers}")
            if markers == expected:
                if trace.count(b"ESP-ROM:esp32s3") != 1 or trace.count(b"SPI_FLASH_BOOT") != 1:
                    raise RuntimeError("Missing ESP32-S3 flash boot banner")
                if expected[-1] == "S3:halt":
                    # The loader must stay stopped. With -no-reboot, a reset yields EOF.
                    if not trace.endswith(b"S3:halt\n") or selector.select(1.0) or process.poll() is not None:
                        raise RuntimeError("Unexpected output, reset or exit after halt")
                return
        raise RuntimeError(f"Boot timeout: {bytes(trace[-1024:])!r}")


def digest(disk):
    with disk.open("rb") as stream:
        result = hashlib.sha256()
        for block in iter(lambda: stream.read(65536), b""):
            result.update(block)
        return result.digest()


def boot(qemu, directory, name, sequence):
    disk = directory / name
    if disk.is_symlink() or not disk.is_file() or disk.stat().st_size != 8 * 1024 * 1024:
        raise ValueError(f"{name}: expected an 8 MiB regular file")
    before = digest(disk)
    # Only the fixed basename enters QEMU's option syntax. Snapshot mode discards writes.
    args = [qemu, "-machine", "esp32s3", "-nographic", "-monitor", "none", "-serial", "stdio",
            "-nic", "none", "-no-reboot", "-drive", f"file={name},if=mtd,format=raw,snapshot=on"]
    with subprocess.Popen(args, cwd=directory, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as p:
        try:
            check_uart(p, ["S3:loader", *sequence])
        finally:
            p.terminate()
            try:
                p.wait(timeout=2)
            except subprocess.TimeoutExpired:
                p.kill()
    if digest(disk) != before:
        raise RuntimeError(f"{name}: backing file changed")
    print(name, "ROM -> S3:loader ->", " ".join(sequence), flush=True)


def main():
    if len(sys.argv) != 2:
        sys.exit("Usage: run.py FIXTURE_DIRECTORY")
    directory = Path(sys.argv[1]).resolve(strict=True)
    qemu = shutil.which(os.environ.get("QEMU_XTENSA", "qemu-system-xtensa"))
    if not qemu:
        sys.exit("Set QEMU_XTENSA to Espressif qemu-system-xtensa with the esp32s3 machine")
    qemu = os.path.abspath(qemu)
    sequence = desktop()
    for _ in range(2):
        boot(qemu, directory, "disk.raw", sequence)
    boot(qemu, directory, "fallback.raw", ["S3:rescue", "@recovery-check", "@recovery"])
    boot(qemu, directory, "rejected.raw", ["S3:halt"])


if __name__ == "__main__":
    main()
