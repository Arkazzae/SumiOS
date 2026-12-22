"""Run the probe from RAM through the ROM download path, then reset and check
that the installed system still boots. Nothing is written to flash and no
lock register is touched. Without PORT it only builds and checks the image.
See README.md.
"""
import argparse
import os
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

LOG = ROOT / "build/display_probe/last.log"


def probe(esp, image, seconds, mhz, strips):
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
    report(bytes(data), mhz)
    if strips and b" strips=%08x" % strips not in data:
        raise RuntimeError("The strips were somewhere else")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?")
    parser.add_argument("--seconds", type=float, default=90)
    parser.add_argument("--fast", action="store_true", help="after the system's clock start, at 240 MHz")
    parser.add_argument("--strips-at", type=lambda s: int(s, 16), help="their address, in hex")
    parser.add_argument("--expect-version")
    parser.add_argument("--expect-apps", type=int)
    parser.add_argument("--expect-native", action="store_true")
    args = parser.parse_args()
    if args.expect_native and (args.expect_version is not None or args.expect_apps is not None):
        parser.error("--expect-native cannot check a release version or app count")
    if args.port and not args.expect_native and (args.expect_version is None or
                                                 args.expect_apps is None):
        parser.error("say what the installed system is: --expect-version and --expect-apps")
    place = {"STRIPS_AT": f"{args.strips_at:#x}"} if args.strips_at else {}
    subprocess.run(["sh", HERE / "build.sh"], cwd=ROOT, check=True, env={**os.environ, **place})
    image = decode((ROOT / f"build/display_probe/{'fast' if args.fast else 'display'}.bin").read_bytes())
    if args.port:
        temporary(args, lambda esp: probe(esp, image, args.seconds, 240 if args.fast else 40, args.strips_at))


if __name__ == "__main__":
    main()
