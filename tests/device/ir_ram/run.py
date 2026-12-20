"""Time the RMT peripheral with no GPIO output. Dry build without PORT."""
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


def test(esp, image):
    download(esp, image)
    end = time.monotonic() + 3
    data = bytearray()
    while len(data) < 1024 and time.monotonic() < end:
        data.extend(esp.port.read(esp.port.in_waiting or 1))
        if any(m in data for m in (b"@ir-done\n", b"!clock\n", b"!data\n")):
            break
    rows = re.findall(rb"^rmt ([01]) ([0-3]) ([0-9]{1,6})$", data, re.M)
    for mode, status, us in rows:
        print("Samsung32" if mode == b"1" else "NEC", int(status), int(us), "us")
    if (b"@ir-ram\n" not in data or b"@ir-done\n" not in data or
            [(m, s) for m, s, _ in rows] != [(b"0", b"2"), (b"1", b"2")]):
        raise RuntimeError("Missing or incorrect RMT timing")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?")
    parser.add_argument("--expect-version")
    parser.add_argument("--expect-apps", type=int)
    parser.add_argument("--expect-native", action="store_true")
    args = parser.parse_args()
    if args.expect_native and (args.expect_version is not None or args.expect_apps is not None):
        parser.error("--expect-native cannot check a release version or app count")
    subprocess.run(["sh", HERE / "build.sh"], cwd=ROOT, check=True)
    image = decode((ROOT / "build/ir_ram/ir.bin").read_bytes())
    if args.port:
        temporary(args, lambda esp: test(esp, image))


if __name__ == "__main__":
    main()
