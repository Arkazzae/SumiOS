"""Run one world probe from RAM through the ROM download path, then reset and
check that the installed system still boots. Nothing is written to flash and
no lock register is touched, so a reset clears every permission the probe set.
Dry build without PORT. See README.md for the steps and what each line means.
"""
import argparse
from pathlib import Path
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / "targets/s3"))
from image import decode
from run import download, temporary

LINES = (b"@world-ram", b"#pms-before", b"#pms-echo", b"#self-deny", b"#w1-reads",
         b"#w1-monitors", b"#w1-gate", b"#w1-timer", b"#w1-entries", b"@world-done")


def test(esp, image, seconds):
    download(esp, image)
    end = time.monotonic() + seconds
    data = bytearray()
    while len(data) < 4096 and time.monotonic() < end:
        data.extend(esp.port.read(esp.port.in_waiting or 1))
        if b"@world-done\n" in data:
            break
    for line in data.splitlines():
        if line[:1] in b"@#!":
            print(line.decode(errors="replace"))
    # A probe that stops early is a result too: the last line says how far
    # it got before the chip hung or the USB link dropped.
    missing = [name.decode() for name in LINES if name not in data]
    if missing:
        raise RuntimeError("Stopped before: " + " ".join(missing))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?")
    parser.add_argument("--variant", choices=["gate", "vector"], default="gate",
                        help="gate: monitored entries are the gates; vector: the second world's vectors")
    parser.add_argument("--seconds", type=float, default=3)
    parser.add_argument("--expect-version")
    parser.add_argument("--expect-apps", type=int)
    parser.add_argument("--expect-native", action="store_true")
    args = parser.parse_args()
    if args.expect_native and (args.expect_version is not None or args.expect_apps is not None):
        parser.error("--expect-native cannot check a release version or app count")
    subprocess.run(["sh", HERE / "build.sh"], cwd=ROOT, check=True)
    image = decode((ROOT / f"build/world_ram/{args.variant}/world.bin").read_bytes())
    if args.port:
        temporary(args, lambda esp: test(esp, image, args.seconds))


if __name__ == "__main__":
    main()
