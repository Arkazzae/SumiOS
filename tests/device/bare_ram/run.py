"""Run the direct and scheduled S3 RAM probes without modifying flash."""
import argparse
import sys
import time
from pathlib import Path
from statistics import median

from buffer_results import rows

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "targets/s3"))
from image import decode
from run import download, temporary, receive

OUT = ROOT / "build/bare_ram"


def checked(path):
    data = path.read_bytes()
    image = decode(data)
    dram, iram = image.segments
    print(path.name, "file, loaded IRAM, loaded DRAM", len(data), len(iram.data), len(dram.data))
    return image


def measure(esp, image):
    start = download(esp, image)
    data = receive(esp.port, b"@ready\n", 4)
    ms = (time.perf_counter() - start) * 1000
    return ms, rows(receive(esp.port, b"@done\n", 4, data))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", nargs="?", help="omit for offline validation")
    parser.add_argument("--expect-apps", type=int)
    parser.add_argument("--expect-version")
    parser.add_argument("--expect-native", action="store_true")
    parser.add_argument("--bare-only", action="store_true")
    parser.add_argument("--pairs", type=int, default=2, choices=range(1, 21))
    opts = parser.parse_args()
    if opts.expect_native and (opts.expect_version is not None or opts.expect_apps is not None):
        parser.error("--expect-native cannot check a release version or app count")
    images = {"direct": checked(OUT / "bare.bin")}
    if not opts.bare_only:
        images["scheduled"] = checked(OUT / "ref/reference.bin")
    if not opts.port:
        return
    samples = {key: [] for key in images}

    def pair(esp):
        first = True
        for i in range(opts.pairs):
            for key in reversed(images) if i % 2 else images:
                if not first:
                    esp.identify()
                first = False
                ms, readings = measure(esp, images[key])
                print(key, ms, "ms", *map(median, zip(*readings)))
                samples[key].append((ms, readings))

    temporary(opts, pair)
    for key, runs in samples.items():
        series = [[ms for ms, _ in runs], *zip(*(r for _, batch in runs for r in batch))]
        for label, values in zip(("ms", "fill", "C", "PIE"), series):
            print(key, label, min(values), median(values), max(values))


if __name__ == "__main__":
    main()
