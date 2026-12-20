"""Check both S3 layouts without a compiler, serial port or Python packages."""
import hashlib
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import image

# Independent expected bytes for the two small ELF fixtures below.
RAM = bytes.fromhex("""
    e9020000 0c003840 ee000000 09000000 00ffff00 00000001
    0000ca3f 04000000 53756d69
    00003840 10000000 6030ca3f 1000ca3f 2000ca3f 01020304 0000005c
    0a001ac2a421cd5588fbf49ed8060767f16008cc160b260ac199015346e13706
""")
LOADER = bytes.fromhex("""
    e9020230 04b73c40 ee000000 09000000 00ffff00 00000001
    0027ce3f 04000000 53756d69
    00b73c40 08000000 0077ce3f 01020304 00000000 00000000 0000004f
    f9aae48bbd34471093f66510f1f8e120d8c2a318d625eb49819897981f8b3bcf
""")


def executable(loader=False):
    if loader:
        dram, iram = 0x3FCE2700, 0x403CB700
        literals = struct.pack("<I", 0x3FCE7700)
    else:
        dram, iram = 0x3FCA0000, 0x40380000
        literals = struct.pack("<III", 0x3FCA3060, 0x3FCA0010, 0x3FCA0020)
    code = literals + bytes([1, 2, 3, 4])
    entry = iram + len(literals)
    header = struct.pack("<16sHH5I6H", b"\x7fELF\1\1\1", 2, 94, 1, entry, 0, 52, 0,
                         52, 0, 0, 40, 4, 0)
    # The code section precedes the data section in the table and follows it in the file.
    section = struct.Struct("<I5I16x")
    text = section.pack(0, 1, 6, iram, 216, len(code))
    data = section.pack(0, 1, 3, dram, 212, 4)
    bss = section.pack(0, 8, 3, dram + 16, 0, 0x3050) if not loader else bytes(40)
    return header + bytes(40) + text + data + bss + b"Sumi" + code


class Images(unittest.TestCase):
    def test_exact_bytes(self):
        for loader, expected in ((False, RAM), (True, LOADER)):
            self.assertEqual(image.encode(executable(loader)), expected)
            program = image.decode(expected, loader=loader)
            self.assertEqual(program.segments[0].data, b"Sumi")
            self.assertEqual(program.segments[1].data[-4:], bytes([1, 2, 3, 4]))
            with self.assertRaises(ValueError):
                image.decode(expected, loader=not loader)

    def test_bad_elf(self):
        elf = executable()
        for n in range(len(elf)):
            with self.assertRaises(ValueError):
                image.encode(elf[:n])
        # ELF magic, endianness, machine, entry, section table, executable flag,
        # data address, file offset, BSS size and startup stack literal.
        for offset in (0, 5, 18, 24, 32, 46, 48, 100, 144, 148, 192, 216):
            broken = bytearray(elf)
            broken[offset] ^= 4
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                image.encode(broken)

    def test_cold_stack_reclaims_loader_but_stays_below_rom(self):
        for top in (0x3fcc0000, 0x3fcc0010, 0x3fcdb700, 0x3fce2700, 0x3fce7000,
                    0x3fce7010, 0x3fce9700):
            elf = bytearray(executable())
            struct.pack_into("<I", elf, 192, top - 0x3fca0010)
            struct.pack_into("<I", elf, 216, top)
            struct.pack_into("<I", elf, 224, top - 0x3040)
            for cold in (False, True):
                if top > (0x3fce7000 if cold else 0x3fcc0000):
                    with self.assertRaises(ValueError):
                        image.encode(elf, cold=cold)
                else:
                    raw = image.encode(elf, cold=cold)
                    image.decode(raw, cold=cold)
                    if top > 0x3fcc0000:
                        with self.assertRaises(ValueError):
                            image.decode(raw)

    def test_mapped(self):
        # A resident two-segment ROM image plus one independently hashed range.
        payload = bytes(range(256)) * 300
        digest = struct.unpack(">8I", hashlib.sha256(payload).digest())
        tag = struct.pack("<8sI8I", b"S3MAP001", len(payload), *digest)
        data = image.Segment(image.DRAM, tag)
        code = image.Segment(image.IRAM, struct.pack("<4I", 0x3fca3080, 0x3fca0030,
                                                     0x3fca0040, 0x12345678))
        body = image.header(False)
        for seg in (data, code):
            body += struct.pack("<II", seg.addr, len(seg.data)) + seg.data
        resident = body + image.trailer(body, [data, code])
        raw = resident.ljust(0x20000, bytes([255])) + payload
        self.assertEqual(image.decode(raw, cold=True).resident_size, len(resident))
        for offset in (32, 40, len(resident), 0x1ffff, 0x20000, 0x30000, len(raw) - 1):
            corrupt = bytearray(raw)
            corrupt[offset] ^= 1
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                image.decode(corrupt, cold=True)
        for bad in (resident, raw[:-16], raw + bytes(16)):
            with self.assertRaises(ValueError):
                image.decode(bad, cold=True)
        with self.assertRaises(ValueError):
            image.decode(raw)

    def test_bad_image(self):
        for loader, raw in ((False, RAM), (True, LOADER)):
            for offset in range(len(raw)):
                broken = bytearray(raw)
                broken[offset] ^= 1
                # Recompute the digest and, for startup literals, the XOR too.
                if 44 <= offset < (48 if loader else 56):
                    broken[-33] ^= 1
                if offset < len(raw) - 32:
                    broken[-32:] = hashlib.sha256(broken[:-32]).digest()
                with self.subTest(loader=loader, offset=offset), self.assertRaises(ValueError):
                    image.decode(broken, loader=loader)
            for broken in (raw[:-1], raw + bytes(16), raw[:-32] + bytes(16) + raw[-32:]):
                with self.assertRaises(ValueError):
                    image.decode(broken, loader=loader)


if __name__ == "__main__":
    unittest.main()
