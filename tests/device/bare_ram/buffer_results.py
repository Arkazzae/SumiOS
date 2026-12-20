"""Common report checks for the native paired USB probes and QEMU."""
import re


def rows(data):
    matches = re.findall(rb"#([0-9a-f]{8} [0-9a-f]{8} [0-9a-f]{8})\n", data)
    if len(matches) != 11 or b"!data" in data or b"!clock" in data:
        raise RuntimeError(f"Expected 11 verified rows, got {len(matches)}")
    readings = [[int(n, 16) for n in row.split()] for row in matches]
    if not all(all(row) for row in readings):
        raise RuntimeError("Zero cycle count")
    return readings
