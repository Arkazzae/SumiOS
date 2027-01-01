"""Run the JavaScript parser's probe from the RAM of a connected board, without touching flash."""
import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "targets/s3"))
from image import decode
from run import download, temporary, receive


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?", help="omit to check the image only")
    parser.add_argument("--expect-apps", type=int)
    parser.add_argument("--expect-version")
    parser.add_argument("--expect-native", action="store_true")
    opts = parser.parse_args()
    if opts.expect_native and (opts.expect_version is not None or opts.expect_apps is not None):
        parser.error("--expect-native cannot check a release version or app count")
    image = decode((ROOT / "build/js_ram/probe.bin").read_bytes())
    for segment in image.segments:
        print(f"RAM {segment.addr:#x} + {len(segment.data)} bytes")
    if not opts.port:
        return

    def measure(esp):
        download(esp, image)
        data = receive(esp.port, b"@ready\n", 4)
        data = receive(esp.port, b"@done\n", 60, data)
        print(data.decode("ascii", "replace"))
        if b"\nwrong 0\n" not in data:
            raise RuntimeError("The assembly and its twins differ")

    temporary(opts, measure)


if __name__ == "__main__":
    main()
