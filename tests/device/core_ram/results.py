"""Require every verification marker and every timing row from the same run."""
import re

CASES = [
    ("rgb", 240, 136, 0), ("rgb", 240, 135, 2), ("rgb", 239, 133, 6),
    ("rgb", 226, 124, 0), ("rgb", 240, 1, 0), ("rgb", 15, 1, 2),
    ("white", 240, 135, 0), ("white", 240, 135, 4), ("white", 217, 119, 0),
    ("white", 240, 1, 0),
    *(("rate", hz, 256, 0) for hz in (8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000)),
    ("rate", 48000, 17, 2), ("rate", 32000, 255, 2), ("rate", 48000, 1024, 2),
]


def check(data):
    lines = re.findall(rb"core: ([^\r\n]*)", data)
    if (len(lines) != len(CASES) + 3 or lines[:2] != [b"graphics same", b"rate same"]
            or lines[-1] != b"done"):
        raise ValueError(f"Incomplete or failed S3 comparison: {lines[-3:]!r}")
    for line, (kind, n, rows, off) in zip(lines[2:-1], CASES):
        prefix = f"{kind} {n} {rows} off={off}".encode()
        if not re.fullmatch(prefix + rb" A=\d+ B=\d+", line):
            raise ValueError(f"Unexpected result for {prefix!r}: {line!r}")
