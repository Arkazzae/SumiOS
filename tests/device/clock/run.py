"""Run the probe from RAM through the ROM download path, then reset and check
that the installed system still boots. Nothing is written to flash. Without
PORT it only builds and checks the image. See README.md.
"""
import argparse
from pathlib import Path
import subprocess
import sys
import time

from results import report

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / "targets/s3"))
from image import decode
from run import download, temporary

LOG = ROOT / "build/clock_probe/last.log"


def probe(esp, image, seconds, fresh):
    download(esp, image)
    end = time.monotonic() + seconds
    data = bytearray()
    shown = 0
    try:
        while len(data) < 65536 and time.monotonic() < end:
            data.extend(esp.port.read(esp.port.in_waiting or 1))
            while (eol := data.find(b"\n", shown)) != -1:
                line = data[shown:eol]
                shown = eol + 1
                if line[:1] in (b"#", b"@"):
                    print(line.decode(errors="replace"), flush=True)
            if b"@done " in data[:shown]:
                break
    finally:
        LOG.write_bytes(data)
    report(bytes(data), fresh)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?")
    parser.add_argument("--seconds", type=float, default=100)
    parser.add_argument("--trim", action="store_true", help="also set the band-gap trim")
    parser.add_argument("--fresh", action="store_true",
                        help="the board was without power and went straight into download mode; with --trim")
    parser.add_argument("--expect-version")
    parser.add_argument("--expect-apps", type=int)
    parser.add_argument("--expect-native", action="store_true")
    args = parser.parse_args()
    if args.expect_native and (args.expect_version is not None or args.expect_apps is not None):
        parser.error("--expect-native cannot check a release version or app count")
    if args.port and not args.expect_native and (args.expect_version is None or
                                                 args.expect_apps is None):
        parser.error("say what the installed system is: --expect-version and --expect-apps")
    subprocess.run(["sh", HERE / "build.sh"], cwd=ROOT, check=True)
    image = decode((ROOT / f"build/clock_probe/{'trim' if args.trim or args.fresh else 'clock'}.bin").read_bytes())
    if args.port:
        temporary(args, lambda esp: probe(esp, image, args.seconds, args.fresh))


if __name__ == "__main__":
    main()
