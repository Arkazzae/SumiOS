"""Build the freestanding comparison and optionally run it from RAM over USB."""
import argparse
from pathlib import Path
import re
import subprocess
import sys
import time

from results import check

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / "targets/s3"))
from image import decode
from run import download, temporary


def compare(esp, image):
    download(esp, image)
    started = time.monotonic()
    end = started + 30
    data = bytearray()
    reported = 0
    while time.monotonic() < end and len(data) < 8192:
        data.extend(esp.port.read(esp.port.in_waiting or 1))
        # Report only completed probe lines, including progress before
        # a disconnect. Never dump a ROM packet or a subsequent boot log.
        while (eol := data.find(b"\n", reported)) != -1:
            line = re.search(rb"(@core-|core: )[ -~]{1,112}$", data[reported:eol])
            if line:
                print(f"{time.monotonic() - started:.3f}s", line[0].decode("ascii"), flush=True)
            reported = eol + 1
        if b"core: done\n" in data or b"core: FAIL" in data:
            break
    check(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?", help="omit for an offline build and validation")
    parser.add_argument("--expect-native", action="store_true")
    parser.add_argument("--expect-version")
    parser.add_argument("--expect-apps", type=int)
    args = parser.parse_args()
    if args.expect_native and (args.expect_version is not None or args.expect_apps is not None):
        parser.error("--expect-native cannot check a release version or app count")
    subprocess.run(["sh", HERE / "build.sh"], cwd=ROOT, check=True)
    image = decode((ROOT / "build/core_ram/core_ram.bin").read_bytes())
    if args.port:
        temporary(args, lambda esp: compare(esp, image))


if __name__ == "__main__":
    main()
