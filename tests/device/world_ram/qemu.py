"""Boot the cold world probe in QEMU and print its lines.

Espressif's esp32s3 machine keeps the permission registers as plain storage
and has no World Controller, so this checks only the gate code: entry into
the second world's vectors, the syscall round trip, the timer interrupt and
the exit path. The isolation itself needs the chip (run.py).

    sh tests/device/world_ram/build.sh --qemu
    QEMU_XTENSA=... python3 tests/device/world_ram/qemu.py
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BUILD = ROOT / "build/world_ram"
sys.path.insert(0, str(ROOT / "tools"))
from flash_layout import compose, partitions  # noqa: E402

NEEDED = ["@world-ram", "#pms-echo", "#w1-gate", "#w1-timer", "@world-done"]


def main():
    qemu = shutil.which(os.environ.get("QEMU_XTENSA", "qemu-system-xtensa"))
    if not qemu:
        sys.exit("Set QEMU_XTENSA to Espressif qemu-system-xtensa with the esp32s3 machine")
    loader = (BUILD / "loader.bin").read_bytes()
    images = {"system_a": (BUILD / "primary.bin").read_bytes(),
              "system_b": (BUILD / "rescue.bin").read_bytes()}
    with tempfile.TemporaryDirectory() as directory:
        disk = Path(directory) / "world.raw"
        disk.write_bytes(compose(partitions(), loader, images))
        args = [os.path.abspath(qemu), "-machine", "esp32s3", "-nographic", "-monitor", "none",
                "-serial", "stdio", "-nic", "none", "-no-reboot",
                "-drive", f"file={disk.name},if=mtd,format=raw,snapshot=on"]
        env = dict(os.environ)
        if os.environ.get("QEMU_LIBRARY_PATH"):  # macOS drops DYLD_* when starting python
            env["DYLD_LIBRARY_PATH"] = os.environ["QEMU_LIBRARY_PATH"]
        p = subprocess.Popen(args, cwd=directory, env=env, stdin=subprocess.PIPE,
                             stdout=subprocess.PIPE)
        os.set_blocking(p.stdout.fileno(), False)
        text, deadline = b"", time.monotonic() + int(os.environ.get("S3_QEMU_TIMEOUT", "30"))
        try:
            while time.monotonic() < deadline and b"@world-done" not in text and p.poll() is None:
                chunk = p.stdout.read()
                if chunk:
                    text += chunk
                else:
                    time.sleep(0.05)
        finally:
            p.terminate()
            try:
                p.wait(timeout=2)
            except subprocess.TimeoutExpired:
                p.kill()
    lines = [line for line in text.decode(errors="replace").splitlines() if line[:1] in "@#"]
    print("\n".join(lines))
    missing = [marker for marker in NEEDED if not any(line.startswith(marker) for line in lines)]
    if missing:
        sys.exit("missing: " + " ".join(missing))


if __name__ == "__main__":
    main()
