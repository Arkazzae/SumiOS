"""Compiler-independent object, symbol and relocation checks."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools/apps"))
import build
import xtensa_elf as elf


def fixture(section=b".rodata", kind=1, index=2):
    names = b"\0.names\0.rela.code\0.symtab\0.strtab\0" + section + b"\0"
    symbols = bytes(16) + struct.pack("<IIIBBH", 1, 0x1234, 4, kind, 0, index)
    reloc = struct.pack("<IIi", 8, 0x101, -4)
    data = bytearray(struct.pack("<16sHH5I6H", b"\x7fELF\1\1\1", 1, 94, 1, 0, 0, 52, 0,
                                 52, 0, 0, 40, 6, 1) + bytes(6 * 40))

    def add(i, name, tag, body, link=0, info=0, stride=0):
        struct.pack_into("<10I", data, 52 + i * 40, names.index(name), tag, 0, 0, len(data),
                         len(body), link, info, 1, stride)
        data.extend(body)

    add(1, b".names", 3, names)
    add(2, section, 1, b"data")
    add(3, b".symtab", 2, symbols, 4, 1, 16)
    add(4, b".strtab", 3, b"\0value\0")
    add(5, b".rela.code", 4, reloc, 3, 2, 12)
    return data


class Xtensa(unittest.TestCase):
    def test_gba_dispatch(self):
        # Both outcomes of the branch still land on the original labels.
        jumps = "\tj\t.L1\n\tbnez\ta2, .L1\n\tj\t.L2\n\tj\t.L1\n"
        targets = ".L1:\n\t.loc 3 750 8 view .LVU1354\n\tjx\ta9\n.L2:\n\tjx\ta10\n"
        expected = "\tjx\ta9\n\tbnez\ta2, .L1\n\tjx\ta10\n\tjx\ta9\n" + targets
        self.assertEqual(build.direct_dispatch(jumps + targets), expected)
        self.assertEqual(build.direct_dispatch(expected), expected)

    def test_gba_dispatch_keeps_other_targets(self):
        for other in ("\tmov.n\ta9, a2\n", "\t.align\t4\n", "\t.byte\t0\n", ".L2:\n"):
            source = "\tj\t.L1\n.L1:\n" + other + "\tjx\ta9\n"
            self.assertEqual(build.direct_dispatch(source), source)
        source = "\tj\t.L12\n.L1:\n\tjx\ta8\n.L12:\n\tjx\ta16\n"
        self.assertEqual(build.direct_dispatch(source), source)

    def test_sections_and_signed_relocations(self):
        obj = elf.Elf(fixture(), elf.OBJECT)
        section = obj.section(".rodata")
        self.assertEqual(obj.contents(section), b"data")
        symbol = elf.Symbol("value", 0x1234, 1, 2, 4)
        self.assertEqual(list(obj.symbols())[1], symbol)
        self.assertEqual(list(obj.relocations()), [(section, 8, 1, symbol, -4)])
        with self.assertRaises(ValueError):
            elf.Elf(fixture())

    def test_constant_must_fit_the_section(self):
        data = fixture()
        start = elf.Elf(data, elf.OBJECT).section(".symtab").offset + elf.SYMBOL.size
        struct.pack_into("<I", data, start + 4, 0)
        obj = elf.Elf(data, elf.OBJECT)
        self.assertEqual(obj.constant("value"), b"data")
        with self.assertRaises(ValueError):
            obj.constant("another")
        struct.pack_into("<I", data, start + 8, 5)
        with self.assertRaises(ValueError):
            elf.Elf(data, elf.OBJECT).constant("value")

    def test_truncation_and_invalid_indices(self):
        data = fixture()
        for i in range(len(data)):
            with self.assertRaises(ValueError):
                elf.Elf(data[:i], elf.OBJECT)
        for at in (52 + 40 + 16, 52 + 80, 52 + 120 + 24, 52 + 120 + 36,
                   52 + 200 + 24, 52 + 200 + 28, 52 + 200 + 36, len(data) - 8):
            bad = fixture()
            struct.pack_into("<I", bad, at, 0xffffffff)
            with self.subTest(at=at), self.assertRaises(ValueError):
                list(elf.Elf(bad, elf.OBJECT).relocations())

    def test_mutable_globals_still_rejected(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "app.o"
            path.write_bytes(fixture())
            build.changing([path])
            for value in (fixture(b".bss.value"), fixture(b".data"), fixture(b".tdata", 6),
                          fixture(b".tbss", 6), fixture(index=elf.COMMON)):
                path.write_bytes(value)
                with self.assertRaisesRegex(build.Refused, "value can change"):
                    build.changing([path])


if __name__ == "__main__":
    unittest.main()
