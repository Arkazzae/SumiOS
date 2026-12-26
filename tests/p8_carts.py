"""Small PNG cartridges for the P8 player test. No files or third-party assets."""
import struct
import zlib


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def pxa(code):
    # A PXA literal run, terminated by zero, followed by the same four-byte
    # suffix as a short back reference. Bits are read low to high.
    bits = 2
    pos = 13
    for ch in code[:-4] + b"\0":
        bits |= ch << pos
        pos += 8
    bits |= (6 | (3 << 3) | (1 << 8)) << pos
    data = bits.to_bytes((pos + 11 + 7) // 8, "little")
    return b"\0pxa" + struct.pack(">HH", len(code), len(data) + 8) + data


def legacy(code):
    alphabet = b"\n 0123456789abcdefghijklmnopqrstuvwxyz!#%(){}[]<>+=/*:;.,~_"
    return b":c:\0" + struct.pack(">HH", len(code), 0) + bytes(
        1 + alphabet.index(ch) for ch in code[:-4]) + b"\x3c\x24"


def png(code, mode):
    rom = bytearray(160 * 205)
    rom[4] = 0x7b
    rom[0x4300:0x4300 + len(code)] = code
    raw = bytearray()
    last = bytes(640)
    for y in range(205):
        line = bytes((n >> shift) & 3 for n in rom[y * 160:(y + 1) * 160] for shift in (4, 2, 0, 6))
        raw.append(y % 5)
        for i, pixel in enumerate(line):
            a, b, c = line[i - 4] if i >= 4 else 0, last[i], last[i - 4] if i >= 4 else 0
            paeth = min((a, b, c), key=lambda x: abs(a + b - c - x))
            raw.append((pixel - (0, a, b, (a + b) // 2, paeth)[y % 5]) & 255)
        last = line
    stream = zlib.compressobj(9, strategy=mode)
    data = stream.compress(raw) + stream.flush()
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 160, 205, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", data[:15]) + chunk(b"IDAT", data[15:]) + chunk(b"IEND", b""))


if __name__ == "__main__":
    code = b"function _draw() cls(12) spr(1,0,0) end        "
    for name, program, mode in [("plain", code, zlib.Z_FIXED), ("legacy", legacy(code), 0),
                                ("pxa", pxa(code), 0), ("bad", b"\0pxa\0\x01\0\x09\0", 0)]:
        print(f"static const uint8_t png_{name}[] = {{")
        data = png(program, mode)
        for start in range(0, len(data), 24):
            print(",".join(map(str, data[start:start + 24])) + ",")
        print("};")
