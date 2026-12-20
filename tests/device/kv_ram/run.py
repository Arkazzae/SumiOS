"""Exercise scheduled saves and torn writes against a disposable NOR model in RAM."""
import argparse
from pathlib import Path
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
sys.path.insert(0, str(ROOT / "targets/s3"))
from image import decode
from run import download, receive, temporary


def test(esp, image):
    start = download(esp, image)
    data = b""
    for marker in (b"@kv-ram", b"@kv-five-banks", b"@kv-recovered-5", b"@kv-reused-7", b"@kv-done"):
        data = receive(esp.port, marker + b"\n", 8, data)
        data = data.split(marker + b"\n", 1)[1]
        print(f"{marker.decode()} {time.perf_counter() - start:.3f} s", flush=True)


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
    image = decode((ROOT / "build/kv_ram/kv.bin").read_bytes())
    if args.port:
        temporary(args, lambda esp: test(esp, image))


if __name__ == "__main__":
    main()
