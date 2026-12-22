"""Where the data may go: one table for the loader (vectors.py, test_loader.c)
and for image.py (tests/test_image.py), so both refuse the same images."""
import struct

from image import IRAM, Segment, header, trailer

ALIAS = 0x3FC90000  # The resident code, seen from the data bus.
STAGE = 0x3FCA0000  # Where the loader reads an image to.
TOP = 0x3FCE7000    # The highest stack of a cold boot.
STACK = 64 + 12288  # Guard and stack above the BSS.
DATA_SALT, CODE_SALT = 1, 2
ROW = (64, 64)      # Data and code bytes where the sizes do not matter.


def case(name, ok, at=STAGE, sizes=ROW, begin=None, end=None, top=None):
    data, code = sizes
    begin = at + (data + 15 & ~15) & 0xFFFFFFFF if begin is None else begin
    end = begin + 32 & 0xFFFFFFFF if end is None else end
    top = end + STACK & 0xFFFFFFFF if top is None else top
    return dict(name=name, ok=ok, at=at, data=data, code=code, begin=begin, end=end, top=top)


PLANNED = 0x3FC92000  # Behind a window of 8 KiB.
HALF = 0x3FC98000     # Behind a window of 32 KiB.
FULL = TOP - STACK    # The last BSS end under the highest stack.

CASES = (
    case("today", True, sizes=(4096, 1024)),
    case("one block down, over the staged source", True, STAGE - 64, (4096, 1024)),
    case("behind the window of a plan", True, PLANNED, (4096, 8192)),
    # The window can grow or shrink without a change to the loader.
    case("behind a window of 20 KiB", True, 0x3FC95000, (4096, 20480)),
    case("behind a window of 24 KiB", True, 0x3FC96000, (4096, 24576)),
    case("behind a window of 28 KiB", True, 0x3FC97000, (4096, 28672)),
    case("odd data length", True, PLANNED, (68, 1024)),
    case("code ends at the data", True, HALF, (4096, 32768)),
    case("code ends 12 bytes short", True, HALF, (4096, 32756)),
    case("lowest address, longest data", True, ALIAS + 64, (65536, 16)),
    case("longest code, highest data", True, STAGE, (65536 - 128, 65536)),
    case("stack at the limit, data low", True, PLANNED, end=FULL),
    case("stack at the limit, data high", True, STAGE, end=FULL),

    case("4 bytes down", False, STAGE - 4),
    case("16 bytes down", False, STAGE - 16),
    case("32 bytes down", False, STAGE - 32),
    case("one block above the stage", False, STAGE + 64),
    case("far above the stage", False, STAGE + 0x10000),
    case("code 4 bytes too long", False, HALF, (64, 32772)),
    case("code 16 bytes too long", False, HALF, (64, 32784)),
    case("longest code, one block down", False, STAGE - 64, (64, 65536)),
    case("at the code", False, ALIAS),
    case("one block under the code", False, ALIAS - 64),
    case("no address", False, 0),
    case("last address", False, 0xFFFFFFC0),
    case("on the instruction bus", False, IRAM),
    case("BSS tied to the stage", False, PLANNED, begin=STAGE + 64),
    case("BSS 16 bytes low", False, PLANNED, begin=PLANNED + 48),
    case("BSS not rounded", False, PLANNED, (68, 64), begin=PLANNED + 68, end=PLANNED + 112),
    case("empty BSS", False, PLANNED, end=PLANNED + 64),
    case("stack over the limit, data low", False, PLANNED, end=FULL + 16),
    case("stack over the limit, data high", False, STAGE, end=FULL + 16),
    case("stack of another size", False, PLANNED, top=PLANNED + 96 + STACK + 16),
)


def words(salt, count):
    """test_loader.c makes the same ones."""
    return b"".join(struct.pack("<I", i * 0x9E3779B1 + salt & 0xFFFFFFFF) for i in range(count))


def build(c):
    """(image, bytes before its trailer)"""
    data = words(DATA_SALT, c["data"] // 4)
    code = struct.pack("<III", c["top"], c["begin"], c["end"]) + words(CODE_SALT, c["code"] // 4)[12:]
    parts = [Segment(c["at"], data), Segment(IRAM, code)]
    body = header(False) + b"".join(struct.pack("<II", s.addr, len(s.data)) + s.data for s in parts)
    return body + trailer(body, parts), len(body)
