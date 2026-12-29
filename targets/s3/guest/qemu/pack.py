"""Packs guest.elf as esptool's elf2image does, inside a whole flash image: pack.py guest.elf file.bin"""
import hashlib
import struct
import sys
from pathlib import Path


def sections(elf):
    """(address, bytes) of what is loaded, constants first, by their place in the file."""
    at, = struct.unpack_from("<I", elf, 0x20)
    size, count, _ = struct.unpack_from("<HHH", elf, 0x2E)
    found = []
    for i in range(count):
        _, kind, flags, address, offset, length = struct.unpack_from("<6I", elf, at + i * size)
        if kind == 1 and flags & 2 and length:  # PROGBITS that is loaded.
            found.append((address, elf[offset:offset + length].ljust((length + 3) & ~3, b"\0")))
    return sorted(found)


def image(segments, entry):
    def mapped(address):
        return address >> 24 in (0x3C, 0x42)

    body, count, check = bytearray(), 0, 0xEF
    for address, data in sorted(segments, key=lambda s: not mapped(s[0])):
        if mapped(address):
            gap = (address - 24 - len(body) - 8) % 65536
            if gap:
                body += struct.pack("<II", 0, gap - 8) + bytes(gap - 8)
                count += 1
        body += struct.pack("<II", address, len(data)) + data
        count += 1
        for byte in data:
            check ^= byte
    head = struct.pack("<BBBBIB3xH3xH4xB", 0xE9, count, 2, 0x3F, entry, 0xEE, 9, 0xFFFF, 1)
    out = head + body
    out += bytes(15 - len(out) % 16) + bytes([check])
    return out + hashlib.sha256(out).digest()


def main(source, target):
    elf = Path(source).read_bytes()
    app = image(sections(elf), struct.unpack_from("<I", elf, 0x18)[0])
    stage = image([(0x3FCE2820, bytes(16)), (0x403C8700, bytes(16))], 0x403C8700)
    rows = [(1, 2, 0x9000, 0x4000, b"nvs"), (1, 0, 0xD000, 0x2000, b"otadata"),
            (0, 0, 0x10000, 0x100000, b"factory"), (1, 0x82, 0x110000, 0x20000, b"spiffs")]
    table = b"".join(struct.pack("<HBBII16sI", 0x50AA, *row, 0) for row in rows)
    table += b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(table).digest()
    raw = stage.ljust(0x8000, b"\xff") + table.ljust(0x8000, b"\xff") + app
    Path(target).write_bytes(raw)


if __name__ == "__main__":
    main(*sys.argv[1:])
