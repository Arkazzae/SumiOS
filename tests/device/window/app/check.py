"""Checks a linked test app and writes its flash image with the CRC filled in.

    python check.py app.elf app.raw app.bin

Fails unless every allocated section lies in its window, no symbol is left undefined, and every
address the code or the constants contain points into the app's own windows or at an allowed
function in ROM. The system's functions can then only be reached through the table it passes in.
"""

import struct
import sys
import zlib

from elftools.elf.elffile import ELFFile
from elftools.elf.relocation import RelocationSection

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
    for section in elf.iter_sections():
        if not section["sh_flags"] & 2 or not section["sh_size"]:
            continue
        start, end = section["sh_addr"], section["sh_addr"] + section["sh_size"]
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
    symbols = elf.get_section_by_name(".symtab")
    for symbol in symbols.iter_symbols():
        if symbol["st_shndx"] == "SHN_UNDEF" and symbol.name:
            fail(f"undefined symbol {symbol.name}")
    count = 0
    for section in elf.iter_sections():
        if not isinstance(section, RelocationSection):
            continue
        target_section = elf.get_section(section["sh_info"])
        if not target_section["sh_flags"] & 2:
            continue
        for rel in section.iter_relocations():
            kind = rel["r_info_type"]
            if kind == 0:  # R_XTENSA_NONE
                continue
            symbol = symbols.get_symbol(rel["r_info_sym"])
            target = symbol["st_value"] + rel["r_addend"]
            count += 1
            # Sizes and offsets in the header are numbers, not addresses.
            if rel["r_offset"] < CODE + HEADER.size and symbol["st_shndx"] == "SHN_ABS":
                continue
            if any(a <= target <= b for a, b in ranges.values()):
                continue
            if ROM[0] <= target < ROM[1] and symbol.name in ALLOWED:
                continue
            fail(f"{target_section.name}+{rel['r_offset']:#x} points at {target:#x} "
                 f"({symbol.name or 'section'}, type {kind})")
    return count


def main():
    elf_path, raw_path, out_path = sys.argv[1:4]
    with open(elf_path, "rb") as f:
        elf = ELFFile(f)
        ranges = windows(elf)
        count = check_targets(elf, ranges)
        entry = elf["e_entry"]
    image = bytearray(open(raw_path, "rb").read())
    head = HEADER.unpack_from(image)
    magic, abi, base, size, text_end, data_load, data, data_size, bss_size, entry_field, _ = head
    if base != CODE or size != len(image) or entry_field != entry:
        fail(f"header {[hex(v) for v in head]} does not match the image")
    if not ranges["code"][0] <= entry < text_end <= ranges["code"][1]:
        fail("entry point outside the code")
    struct.pack_into("<I", image, CRC_AT, zlib.crc32(image))
    open(out_path, "wb").write(image)
    print(f"{out_path}: {len(image)} bytes, code {text_end - CODE}, data {data_size}, "
          f"bss {bss_size}, {count} relocations checked")


main()
