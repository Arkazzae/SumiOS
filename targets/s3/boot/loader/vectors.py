"""Generate little-endian fixtures without esptool, including deliberately rehashed errors."""
import hashlib
import struct

from pins import pin


def make(fill):
    buf = bytearray(24)
    struct.pack_into("<BB2xI4xH", buf, 0, 0xE9, 2, 0x4038000C, 9)
    buf[23] = 1
    buf += struct.pack("<II", 0x3FCA0000, 16) + bytes([fill]) * 16
    buf += struct.pack("<II", 0x40380000, 1024)
    buf += struct.pack("<III", 0x3FCA3060, 0x3FCA0010, 0x3FCA0020)
    buf += bytes([fill]) * (1024 - 12)
    return buf


def seal(buf):
    checksum = 0xEF
    for byte in buf[32:48] + buf[56:]:
        checksum ^= byte
    data = buf + bytes(15 - len(buf) % 16) + bytes([checksum])
    return data + hashlib.sha256(data).digest()


def emit(name, raw, valid):
    digest = hashlib.sha256(raw).digest()
    try:
        actual = pin(raw, name)
    except ValueError:
        if valid:
            raise
    else:
        if not valid or actual != (len(raw), digest):
            raise ValueError(f"Incorrect acceptance for {name}")
    words = ", ".join(hex(x) for x in struct.unpack(">8I", digest))
    print(f"static const image_t {name} = {{{len(raw)}, {{{words}}}}};")


a, b = seal(make(1)), seal(make(2))
for name, data in (("primary", a), ("rescue", b)):
    emit(name, data, True)
    print(f"static const uint8_t {name}_bytes[] = {{" + ",".join(map(str, data)) + "};")
errors = []
for offset, value in [(0, 0), (1, 3), (4, 0), (12, 0), (23, 0), (24, 0), (28, 0xFFFFFFFF),
                      (48, 0), (52, 4), (56, 1), (60, 0x3FCA0000), (64, 0xFFFFFFF0)]:
    sample = make(1)
    struct.pack_into("<I" if offset >= 24 else "<B", sample, offset, value)
    raw = seal(sample)
    emit(f"bad_{offset}", raw, False)
    trailer = ", ".join(map(str, raw[-33:]))
    errors.append(f"    {{{offset}, 0x{value:x}u, &bad_{offset}, {{{trailer}}}}},")
print("static const bad_t errors[] = {")
print("\n".join(errors))
print("};")
for offset in (-1, -33, -34):
    broken = bytearray(a)
    broken[offset] ^= 1
    if offset < -32:
        broken[-32:] = hashlib.sha256(broken[:-32]).digest()
    try:
        pin(broken, "broken")
    except ValueError:
        pass
    else:
        raise ValueError(f"Invalid trailer accepted at {offset}")
