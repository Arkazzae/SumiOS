"""Measure stationary yaw drift on a Cardputer ADV. Omit PORT to build only."""
import argparse
import re
import subprocess
import sys
from pathlib import Path
from statistics import mean, pstdev

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
OUT = ROOT / "build/nightsky"
sys.path.insert(0, str(ROOT / "targets/s3"))
from image import decode
from run import download, temporary, receive


def sample(esp, image):
    download(esp, image)
    start = receive(esp.port, b"@sensor\n", 4)
    print("Leave the Cardputer flat and still for 64 seconds.", flush=True)
    data = receive(esp.port, b"@done\n", 70, start).split(b"@sensor\n", 1)[1]
    rows = re.findall(rb"^[0-9]+(?: -?[0-9]+){6}$", data, re.M)
    if len(rows) < 3780:
        raise RuntimeError(f"Only {len(rows)} samples")
    (OUT / "still.txt").write_bytes(b"\n".join(rows) + b"\n")


def report():
    path = OUT / "still.txt"
    rows = [list(map(int, row.split())) for row in path.read_text().splitlines()]
    print(f"{len(rows)} samples in {(rows[-1][0] - rows[0][0]) / 1e6:.2f} seconds")
    for i, col in enumerate(list(zip(*rows))[1:]):
        if i >= 3:
            col = [x/16.4 for x in col]
        print(("ax", "ay", "az", "gx", "gy", "gz")[i], "mg" if i < 3 else "deg/s",
              f"mean {mean(col):.4f}, std dev {pstdev(col):.4f}, range {min(col):.3f}..{max(col):.3f}")
    with path.open("rb") as f:
        subprocess.run([OUT / "replay"], stdin=f, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group()
    source.add_argument("port", nargs="?", help="restart this Cardputer and run the RAM probe")
    source.add_argument("--replay", action="store_true", help="use the saved samples without a device")
    parser.set_defaults(expect_native=True)
    opts = parser.parse_args()
    subprocess.run(["sh", HERE / "build.sh", *(["--replay"] if opts.replay else [])], cwd=ROOT, check=True)
    if not opts.replay:
        image = decode((OUT / "imu.bin").read_bytes())
        if opts.port:
            temporary(opts, lambda esp: sample(esp, image))
    if opts.port or opts.replay:
        report()


if __name__ == "__main__":
    main()
