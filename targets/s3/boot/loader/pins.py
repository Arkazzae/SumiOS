"""Check the two inputs and bind the full files to this emulator build."""
import hashlib
from pathlib import Path
import struct
import sys


def pin(raw, path):
    if not 96 <= len(raw) <= 131072 or len(raw) % 16:
        raise ValueError(f"{path}: invalid size")
    if raw[:2] != b"\xe9\x02" or raw[12:14] != b"\x09\0" or raw[23] != 1:
        raise ValueError(f"{path}: expected two ESP32-S3 segments and a digest")
    if struct.unpack_from("<I", raw, 4)[0] != 0x4038000C:
        raise ValueError(f"{path}: unexpected entry")
    pos = 24
    checksum = 0xEF
    for target in (0x3FCA0000, 0x40380000):
        if pos + 8 > len(raw):
            raise ValueError(f"{path}: missing segment")
        addr, size = struct.unpack_from("<II", raw, pos)
        pos += 8
        if addr != target or not 0 < size <= 65536 or size % 4 or pos + size > len(raw):
            raise ValueError(f"{path}: invalid segment")
        if addr == 0x3FCA0000:
            bss = addr + ((size + 15) & ~15)
        else:
            if size < 16:
                raise ValueError(f"{path}: missing entry")
            top, start, end = struct.unpack_from("<III", raw, pos)
            if start != bss or end <= start or end % 16 or top != end + 12352 or top > 0x3FCC0000:
                raise ValueError(f"{path}: unexpected startup literals")
        for byte in raw[pos:pos + size]:
            checksum ^= byte
        pos += size
    if not 1 <= len(raw) - pos - 32 <= 16 or any(raw[pos:-33]) or raw[-33] != checksum:
        raise ValueError(f"{path}: invalid padding or checksum")
    if hashlib.sha256(raw[:-32]).digest() != raw[-32:]:
        raise ValueError(f"{path}: invalid appended SHA-256")
    return len(raw), hashlib.sha256(raw).digest()


if __name__ == "__main__":
    primary, rescue = (pin(Path(p).read_bytes(), p) for p in sys.argv[1:])
    if primary == rescue:
        raise ValueError("Expected distinct primary and rescue images")
    for name, (size, digest) in (("primary", primary), ("rescue", rescue)):
        words = ", ".join(f"0x{v:08x}" for v in struct.unpack(">8I", digest))
        print(f"static const image_t {name}_image = {{{size}, {{{words}}}}};")
