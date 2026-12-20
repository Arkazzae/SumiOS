"""Checks a linked test app and writes its flash image with the CRC filled in.

    python check.py app.elf app.raw app.bin

Fails unless every allocated section lies in its window, no symbol is left undefined, and every
address the code or the constants contain points into the app's own windows or at an allowed
function in ROM. The system's functions can then only be reached through the table it passes in.
"""

import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[4] / "tools"))
from xtensa_elf import ABSOLUTE, UNDEFINED, Elf

CODE, ALIAS, PAGE = 0x43000000, 0x06000000, 0x10000
RAM, RAM_SIZE = 0x3FCE5000, 0x4000
ROM = (0x40000000, 0x40060000)
ALLOWED = {"memcpy", "memset", "memmove", "memcmp", "strlen", "__udivdi3", "__umoddi3",
           "__divdi3", "__moddi3", "__ashldi3", "__ashrdi3", "__lshrdi3", "__muldi3"}
HEADER = struct.Struct("<11I")
CRC_AT = 10 * 4


def fail(message):
    sys.exit(f"{sys.argv[1]}: {message}")


def windows(elf):
    """The address ranges the app may point into, by name."""
    found = {}
    for section in elf.sections:
        if not section.flags & 2 or not section.size:
            continue
        start, end = section.address, section.address + section.size
        name = section.name
        if name == ".text" and CODE <= start and end <= CODE + PAGE:
            found["code"] = (start, end)
        elif name == ".rodata" and CODE - ALIAS <= start and end <= CODE - ALIAS + PAGE:
            found["constants"] = (start, end)
        elif name in (".data", ".bss") and RAM <= start and end <= RAM + RAM_SIZE:
            found[name[1:]] = (start, end)
        else:
            fail(f"section {name} at {start:#x}..{end:#x} is outside the windows")
    return found


def check_targets(elf, ranges):
    for symbol in elf.symbols():
        if symbol.section == UNDEFINED and symbol.name:
            fail(f"undefined symbol {symbol.name}")
    count = 0
    for section, offset, kind, symbol, addend in elf.relocations():
        if not section.flags & 2 or not kind:  # R_XTENSA_NONE
            continue
        target = symbol.value + addend
        count += 1
        # Sizes and offsets in the header are numbers, not addresses.
        if offset < CODE + HEADER.size and symbol.section == ABSOLUTE:
            continue
        if any(a <= target <= b for a, b in ranges.values()):
            continue
        if ROM[0] <= target < ROM[1] and symbol.name in ALLOWED:
            continue
        fail(f"{section.name}+{offset:#x} points at {target:#x} "
             f"({symbol.name or 'section'}, type {kind})")
    return count


def check(elf_path, raw_path, out_path):
    elf = Elf(Path(elf_path).read_bytes())
    ranges = windows(elf)
    count = check_targets(elf, ranges)
    entry = elf.entry
    image = bytearray(Path(raw_path).read_bytes())
    head = HEADER.unpack_from(image)
    magic, abi, base, size, text_end, data_load, data, data_size, bss_size, entry_field, _ = head
    if base != CODE or size != len(image) or entry_field != entry:
        fail(f"header {[hex(v) for v in head]} does not match the image")
    if not ranges["code"][0] <= entry < text_end <= ranges["code"][1]:
        fail("entry point outside the code")
    struct.pack_into("<I", image, CRC_AT, zlib.crc32(image))
    Path(out_path).write_bytes(image)
    print(f"{out_path}: {len(image)} bytes, code {text_end - CODE}, data {data_size}, "
          f"bss {bss_size}, {count} relocations checked")


if __name__ == "__main__":
    check(*sys.argv[1:4])
