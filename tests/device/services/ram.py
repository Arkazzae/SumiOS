"""Build a read-only service probe. Optionally run it from RAM on an ADV."""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / "targets/s3"))
from image import decode
from run import download, temporary


def check(esp, image, require_card):
    download(esp, image)
    end = time.monotonic() + 10
    data = bytearray()
    while time.monotonic() < end and len(data) < 4096:
        data.extend(esp.port.read(esp.port.in_waiting or 1))
        if any(s in data for s in (b"@services-ok\n", b"@services-failed\n", b"!clock\n")):
            break
    if b"@services-ram\n" not in data:
        raise RuntimeError("Missing RAM entry marker")
    rows = []
    for line in data.split(b"@services-ram\n", 1)[1].splitlines():
        if re.fullmatch(rb"service [a-z0-9]+( -?[0-9]+){3} (ok|fail)", line):
            print(line.decode("ascii"), flush=True)
            rows.append(line.split())
    expected = b"keyboard rng vault scheduler adc bmi270 sd codec tx rx stack".split()
    if ([r[1] for r in rows] != expected or any(r[-1] != b"ok" for r in rows)
            or b"@services-ok\n" not in data):
        raise RuntimeError("Incomplete or failed RAM tests")
    if rows[expected.index(b"sd")][3] not in (b"16", b"32"):
        if require_card:
            raise RuntimeError("Expected FAT16 or FAT32 on a test card")
        print("No readable SD volume. Card check skipped.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?")
    parser.add_argument("--require-card", action="store_true")
    parser.add_argument("--expect-native", action="store_true")
    parser.add_argument("--expect-version")
    parser.add_argument("--expect-apps", type=int)
    args = parser.parse_args()
    if args.expect_native and (args.expect_version is not None or args.expect_apps is not None):
        parser.error("--expect-native cannot check a release version or app count")
    subprocess.run(["sh", HERE / "ram.sh"], cwd=ROOT, check=True)
    image = decode((ROOT / "build/services-ram/services.bin").read_bytes())
    if args.port:
        temporary(args, lambda esp: check(esp, image, args.require_card))


if __name__ == "__main__":
    main()
