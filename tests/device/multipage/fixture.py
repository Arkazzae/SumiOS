"""Pins and the apps partition of the multi-page mapping test."""
import hashlib
from pathlib import Path
import struct
import sys
import zlib

PAGE = 65536
CHANGED = 5  # First page of the four changed copies, after wide and narrow.


def package(folder, name):
    raw = (folder / f"{name}.app").read_bytes()
    pages = -(-len(raw) // PAGE)
    if (name, pages) not in (("wide", 4), ("narrow", 1)):
        raise ValueError(f"Expected a four-page wide and a one-page narrow package, got {name}")
    return raw


def pins(folder):
    lines = []
    for name in ("wide", "narrow"):
        raw = package(folder, name)
        words = ", ".join(f"0x{w:08x}" for w in struct.unpack(">8I", hashlib.sha256(raw).digest()))
        lines.append(f"static const image_t {name}_pin = {{{len(raw)}, {{{words}}}}};")
    return "\n".join(lines) + "\n"


def partition(folder, size):
    """Wide, narrow, wide with one byte changed on page 0, 1, 2 and 3 (its
    catalog CRC repaired), and wide again in the last four pages."""
    wide, narrow = package(folder, "wide"), package(folder, "narrow")
    raw = bytearray(b"\xff" * size)
    raw[:len(wide)] = wide
    raw[4 * PAGE:4 * PAGE + len(narrow)] = narrow
    for page in range(4):
        copy = bytearray(wide)
        at = page * PAGE + PAGE // 2 if page < 3 else len(wide) - 1
        copy[at] ^= 0x10
        struct.pack_into("<I", copy, 12, zlib.crc32(copy[16:]))
        start = (CHANGED + 4 * page) * PAGE
        raw[start:start + len(copy)] = copy
    raw[size - 4 * PAGE:size - 4 * PAGE + len(wide)] = wide
    return bytes(raw)


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(pins(Path(sys.argv[1])))
