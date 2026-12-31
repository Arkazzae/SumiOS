"""Check both S3 layouts without a compiler, serial port or Python packages."""
import hashlib
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(1, str(Path(__file__).resolve().parents[1] / "boot/loader"))
import cases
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


def planned(places, *, mapped=True, flags=3, name=".ram.x", kind=8, at=0x3FCA0000, symbols=None):
    """A mapped primary with NOBITS sections of a RAM plan at these (address, size)."""
    tag = b"S3MAP001" + bytes(36) if mapped else bytes(44)
    start = at + ((len(tag) + 15) & ~15)
    end = start + 32
    irom, drom = bytes(32), bytes(16)
    code = struct.pack("<IIII", end + 64 + 12288, start, end, 0)
    rows = [(".data", 1, 3, at, tag), (".text", 1, 6, 0x40380000, code),
            (".bss", 8, 3, start, end + 64 + 12288 - start)]
    if mapped:
        rows += [(".irom", 1, 6, 0x42100000, irom), (".drom", 1, 2, 0x3C100000 + len(irom), drom)]
    rows += [(name, kind, flags, at, size) for at, size in places]
    if symbols is not None:
        strings, entries = b"\0", bytes(16)
        for symbol, value in symbols.items():
            entries += struct.pack("<IIIBBH", len(strings), value, 0, 0x10, 0, 0xFFF1)
            strings += symbol.encode() + b"\0"
        rows += [(".symtab", 2, 0, 0, entries), (".strtab", 3, 0, 0, strings)]
    names, body = b"\0", b""
    table = [bytes(40)]
    for title, tag_, mode, address, content in rows + [(".shstrtab", 3, 0, 0, None)]:
        offset_name = len(names)
        names += title.encode() + b"\0"
        content = names if content is None else content
        size = content if isinstance(content, int) else len(content)
        # A symbol table names its strings, the next section, and its entry size.
        link, stride = (len(table) + 1, 16) if tag_ == 2 else (0, 0)
        table.append(struct.pack("<10I", offset_name, tag_, mode, address, 52 + len(body), size,
                                 link, 0, 0, stride))
        if not isinstance(content, int):
            body += content
    offset = 52 + len(body)
    header = struct.pack("<16sHH5I6H", b"\x7fELF\1\1\1", 2, 94, 1, 0x4038000C, 0, offset, 0,
                         52, 0, 0, 40, len(table), len(table) - 1)
    return header + body + b"".join(table)


class Planned(unittest.TestCase):
    def test_in_the_data_ranges(self):
        good = [(0x3FC88600, 16), (0x3FC8FFF0, 16), (0x3FCE9C00, 64), (0x3FCF7FF0, 16), (0x3FCA4000, 353)]
        raw = image.encode(planned(good), cold=True)
        # Nothing of them is loaded.
        self.assertEqual(raw, image.encode(planned([]), cold=True))

    def test_refused(self):
        start = 0x3FCA0030  # The fixture's BSS, then its guard and stack.
        for places, part in (
                ([(0x3FC88000, 16)], "Invalid planned"),  # World1
                ([(0x3FC885F0, 32)], "Invalid planned"),
                ([(0x3FC8FFF0, 32)], "Invalid planned"),  # into resident code
                ([(0x3FC90000, 16)], "Invalid planned"),
                ([(0x3FCE96F0, 32)], "Invalid planned"),  # ABI word
                ([(0x3FCF7FF0, 32)], "Invalid planned"),
                ([(0x40374000, 16)], "Invalid planned"),
                ([(0x3FCA4002, 16)], "Invalid planned"),
                ([(0x3FCA0000, 16)], "overlaps"),  # .data
                ([(start - 16, 32)], "overlaps"),
                ([(start + 32 + 64 + 12288 - 16, 32)], "overlaps"),  # the stack's end
                ([(0x3FCB0000, 64), (0x3FCB003C, 16)], "overlaps"),
                ([(0x3FCB0040, 64), (0x3FCB0000, 68)], "overlaps")):
            with self.subTest(places=places), self.assertRaisesRegex(ValueError, part):
                image.encode(planned(places), cold=True)
        one = [(0x3FCB0000, 64)]
        for flags in (2, 7):
            with self.assertRaisesRegex(ValueError, "Invalid planned"):
                image.encode(planned(one, flags=flags), cold=True)
        with self.assertRaisesRegex(ValueError, "outside a mapped primary"):
            image.encode(planned(one, mapped=False), cold=True)
        with self.assertRaises(ValueError):
            image.encode(planned(one), cold=False)
        with self.assertRaisesRegex(ValueError, "BSS does not match"):
            image.encode(planned(one, name=".noinit"), cold=True)
        with self.assertRaisesRegex(ValueError, "Expected data and code"):
            image.encode(planned([(0x3FCB0000, b"abcd")], kind=1), cold=True)


class Sram0(unittest.TestCase):
    """The code of SRAM0 goes into the payload, behind the constants."""
    CODE = bytes(range(1, 21))
    SOURCE = 0x3C100000 + 48

    def elf(self, at=0x40374000, code=CODE, flags=6, kind=1, mapped=True, **said):
        names = {"sram0_source": self.SOURCE, "sram0_start": at, "sram0_end": at + len(code), **said}
        return planned([(at, code)], name=".sram0", flags=flags, kind=kind, mapped=mapped,
                       symbols={n: v for n, v in names.items() if v is not None})

    def test_in_the_payload(self):
        raw = image.encode(self.elf(), cold=True)
        payload = raw[image.MAPPED_OFFSET:]
        self.assertEqual(payload, bytes(48) + self.CODE + bytes(12))
        # The pin covers it.
        data = image.decode(raw, cold=True).segments[0].data
        self.assertTrue(data.startswith(image.mapped_pin(payload)))
        broken = bytearray(raw)
        broken[image.MAPPED_OFFSET + 50] ^= 1
        with self.assertRaisesRegex(ValueError, "digest"):
            image.decode(bytes(broken), cold=True)

    def test_refused(self):
        for part, args in (
                ("Invalid SRAM0 section", dict(at=0x40373FFC)),
                ("Invalid SRAM0 section", dict(at=0x40377FF0)),
                ("Invalid SRAM0 section", dict(flags=2)),
                ("Invalid SRAM0 section", dict(flags=7)),
                ("whole words", dict(code=bytes(18))),
                ("whole words", dict(at=0x40374002)),
                ("differently", dict(sram0_source=self.SOURCE + 16)),
                ("differently", dict(sram0_start=0x40374004)),
                ("differently", dict(sram0_end=0x40374010)),
                ("differently", dict(sram0_source=None)),
                ("outside a mapped primary", dict(mapped=False))):
            with self.subTest(args=args), self.assertRaisesRegex(ValueError, part):
                image.encode(self.elf(**args), cold=True)
        with self.assertRaises(ValueError):
            image.encode(self.elf(), cold=False)
        # Symbols for code that is not there.
        with self.assertRaisesRegex(ValueError, "the image lacks"):
            image.encode(planned([], symbols={"sram0_start": 0x40374000, "sram0_end": 0x40374010}), cold=True)
        image.encode(planned([], symbols={"sram0_start": 0x40374000, "sram0_end": 0x40374000}), cold=True)


class Driver(unittest.TestCase):
    """The first values of the closed driver's data go behind SRAM0's code. Its RAM stays as it is."""
    AT = 0x3FCE9C00
    VALUES = bytes(range(1, 23))

    def elf(self, at=AT, values=VALUES, flags=3, mapped=True, **said):
        names = {"vendor_data": at, "vendor_data_end": at + len(values), "vendor_data_load": 0x3C100000 + 48, **said}
        return planned([(at, values)], name=".vendor_data", flags=flags, kind=1, mapped=mapped,
                       symbols={n: v for n, v in names.items() if v is not None})

    def test_in_the_payload(self):
        raw = image.encode(self.elf(), cold=True)
        self.assertEqual(raw[image.MAPPED_OFFSET:], bytes(48) + self.VALUES + bytes(10))
        # The loader copies nothing to that address.
        self.assertFalse(any(s.addr == self.AT for s in image.decode(raw, cold=True).segments))

    def test_refused(self):
        for part, args in (
                ("differently", dict(vendor_data_load=0x3C100000 + 64)),
                ("differently", dict(vendor_data=self.AT + 4)),
                ("differently", dict(vendor_data_end=self.AT + 24)),
                ("differently", dict(vendor_data_load=None)),
                ("Invalid planned", dict(at=0x3FCE9700)),
                ("Invalid planned", dict(flags=2)),
                ("overlaps", dict(at=0x3FCA0030)),
                ("outside a mapped primary", dict(mapped=False))):
            with self.subTest(args=args), self.assertRaisesRegex(ValueError, part):
                image.encode(self.elf(**args), cold=True)
        with self.assertRaises(ValueError):
            image.encode(self.elf(), cold=False)

    def test_its_plan(self):
        """Its image has another plan: the resident code reaches further up."""
        below = 0x3FC92000
        self.assertTrue(any(a <= below < b for a, b in image.data_ranges()))
        self.assertFalse(any(a <= below < b for a, b in image.data_ranges(driver=True)))
        image.encode(planned([(below, 16)], at=0x3FCA0000), cold=True)
        with self.assertRaisesRegex(ValueError, "Invalid planned"):
            image.encode(self.elf(at=below), cold=True)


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

    def test_menu_workspace(self):
        def loader_with_workspace(base, size):
            elf = bytearray(executable(True))
            struct.pack_into("<6I", elf, 52 + 3 * 40, 0, 8, 3, base, 0, size)
            return image.encode(bytes(elf))

        for size in (4, 24620, 32768):
            self.assertEqual(loader_with_workspace(0x3FCC0000, size), LOADER)
        for base, size in ((0x3FCBFFFC, 12), (0x3FCC0004, 100), (0x3FCC0000, 32772), (0x3FCC0000, 5)):
            with self.subTest(base=base, size=size), self.assertRaises(ValueError):
                loader_with_workspace(base, size)

    def test_cold_stack_reclaims_loader_but_stays_below_rom(self):
        for top in (0x3fcc8000, 0x3fcc8010, 0x3fcdb700, 0x3fce2700, 0x3fce7000,
                    0x3fce7010, 0x3fce9700):
            elf = bytearray(executable())
            struct.pack_into("<I", elf, 192, top - 0x3fca0010)
            struct.pack_into("<I", elf, 216, top)
            struct.pack_into("<I", elf, 224, top - 0x3040)
            for cold in (False, True):
                if top > (0x3fce7000 if cold else 0x3fcc8000):
                    with self.assertRaises(ValueError):
                        image.encode(elf, cold=cold)
                else:
                    raw = image.encode(elf, cold=cold)
                    image.decode(raw, cold=cold)
                    if top > 0x3fcc8000:
                        with self.assertRaises(ValueError):
                            image.decode(raw)

    def test_data_address(self):
        """The loader's table (cases.py). A download keeps its data at the stage."""
        for c in cases.CASES:
            raw, _ = cases.build(c)
            with self.subTest(c["name"]):
                if c["ok"]:
                    program = image.decode(raw, cold=True)
                    self.assertEqual(program.segments[0].addr, c["at"])
                else:
                    with self.assertRaises(ValueError):
                        image.decode(raw, cold=True)
                if c["ok"] and c["at"] == image.DRAM and c["top"] <= image.USB_LIMIT:
                    image.decode(raw)
                else:
                    with self.assertRaises(ValueError):
                        image.decode(raw)

    def test_data_address_from_elf(self):
        for mapped in (False, True):
            elf = planned([], mapped=mapped, at=0x3FC96000)
            raw = image.encode(elf, cold=True)
            self.assertEqual(image.decode(raw, cold=True).segments[0].addr, 0x3FC96000)
            with self.assertRaises(ValueError):
                image.encode(elf)
        for at in (0x3FC96010, 0x3FCA0040, 0x3FC90000):
            with self.subTest(at=hex(at)), self.assertRaises(ValueError):
                image.encode(planned([], at=at), cold=True)
        # A planned buffer over the data, the BSS or the stack, wherever they are.
        for place in (0x3FC96000, 0x3FC96040, 0x3FC99000):
            with self.subTest(place=hex(place)), self.assertRaisesRegex(ValueError, "overlaps"):
                image.encode(planned([(place, 16)], at=0x3FC96000), cold=True)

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
