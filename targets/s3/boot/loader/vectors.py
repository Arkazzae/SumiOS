"""Generate little-endian fixtures without esptool, including deliberately rehashed errors."""
import hashlib
import struct

from pins import pin
from cases import CASES, build


def make(fill):
    buf = bytearray.fromhex("e9 02 00 00 0c 00 38 40 ee 00 00 00 09 00 00 00 00 ff ff 00 00 00 00 01")
    buf += struct.pack("<II", 0x3FCA0000, 16) + bytes([fill]) * 16
    buf += struct.pack("<II", 0x40380000, 1024)
    # Also exercise a valid image with a stack at the cold-boot limit.
    top = 0x3FCE7000 if fill == 2 else 0x3FCA3060
    buf += struct.pack("<III", top, 0x3FCA0010, top - 0x3040)
    buf += bytes([fill]) * (1024 - 12)
    return buf


def seal(buf):
    checksum = 0xEF
    data_end = 32 + struct.unpack_from("<I", buf, 28)[0]
    for byte in buf[32:data_end] + buf[data_end + 8:]:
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


# Keep the size of primary_bytes. The mapping and any extension take
# space from the end of the code. Each variant has its own resident pin.
def mapping(name, extension):
    payload = bytes(range(96))
    words = struct.unpack(">8I", hashlib.sha256(payload).digest())
    length = 44 + len(extension)
    code = 1040 - length
    begin = 0x3fca0000 + ((length + 15) & ~15)
    prefix = make(1)[:28] + struct.pack("<I8sI8I", length, b"S3MAP001", len(payload), *words) + extension
    prefix += struct.pack("<5I", 0x40380000, code, begin + 0x3050, begin, begin + 16)
    resident = seal(prefix + bytes(code - 12))
    assert len(resident) == len(a)
    size, digest = pin(resident.ljust(0x20000, bytes([255])) + payload, name)
    assert size == len(a) and digest == hashlib.sha256(resident).digest()
    words = ", ".join(hex(x) for x in struct.unpack(">8I", digest))
    print(f"static const image_t {name} = {{{size}, {{{words}}}}};")
    print(f"static const uint8_t {name}_bytes[] = {{" + ",".join(map(str, resident)) + "};")


mapping("mapped", bytes(4))
print("#ifdef S3_BOOT_PICKER")
mapping("picker", b"S3PICK01" + bytes(4))
mapping("short_tag", b"S3PICK01")
mapping("reserved", b"S3PICK01" + bytes([1, 0, 0, 0]))
print("#endif")

# cases.py, as image.py and the loader must both see them.
print("#ifdef LOADER_CASES")
print("typedef struct {\n    const char *name;\n    bool ok;\n"
      "    uint32_t at, data, code, begin, end, top, body;\n"
      "    image_t pin;\n    uint8_t trailer[48];\n} case_t;")
print("static const case_t cases[] = {")
for c in CASES:
    raw, body = build(c)
    try:
        pin(raw, c["name"])
        accepted = True
    except ValueError:
        accepted = False
    if accepted != c["ok"]:
        raise ValueError(f"Incorrect acceptance for {c['name']}")
    words = ", ".join(hex(x) for x in struct.unpack(">8I", hashlib.sha256(raw).digest()))
    values = ", ".join(f"{c[k]:#x}u" for k in ("at", "data", "code", "begin", "end", "top"))
    tail = ", ".join(map(str, raw[body:]))
    print(f'    {{"{c["name"]}", {int(c["ok"])}, {values}, {body}, {{{len(raw)}, {{{words}}}}}, {{{tail}}}}},')
print("};\n#endif")
