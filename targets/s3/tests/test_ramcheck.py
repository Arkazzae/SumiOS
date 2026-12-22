"""The build's check of what runs with the caches off (ramcheck.py), on a made-up
image and listing: no compiler, board or Python packages."""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ramcheck

TEXT, DATA, IROM = 0x40380000, 0x3FCA0000, 0x42100000
ROM = 0x4000186C
NAMES = ("s3_ram_start", "s3_fault_stop", "s3_fault_record", "s3_fault", "s3_clock_switch",
         "helper")
AT = {name: TEXT + 0x100 + 0x40 * i for i, name in enumerate(NAMES)}


def image(literals=(), functions=AT, table=DATA + 16, sizes={}):
    """An ELF with these words at the start of .text, the functions of 0x40
    bytes and the table of buffers."""
    text = b"".join(struct.pack("<I", v) for v in literals).ljust(0x400, b"\0")
    strings, symbols = b"\0", [bytes(16)]
    rows = [(name, at, sizes.get(name, 0x40), 2) for name, at in functions.items()]
    if table is not None:
        rows.append(("s3_ram_buffers", table, 24, 1))
    for name, value, size, kind in rows:
        symbols.append(struct.pack("<IIIBBH", len(strings), value, size, 0x10 | kind, 0, 1))
        strings += name.encode() + b"\0"
    parts = [(".text", 1, 6, TEXT, text, 0, 0), (".symtab", 2, 0, 0, b"".join(symbols), 3, 16),
             (".strtab", 3, 0, 0, strings, 0, 0)]
    names, body, sections = b"\0", b"", [bytes(40)]
    for title, kind, flags, address, content, link, stride in parts + [(".shstrtab", 3, 0, 0, None, 0, 0)]:
        start = len(names)
        names += title.encode() + b"\0"
        content = names if content is None else content
        sections.append(struct.pack("<10I", start, kind, flags, address, 52 + len(body), len(content),
                                    link, 0, 4, stride))
        body += content
    header = struct.pack("<16sHH5I6H", b"\x7fELF\1\1\1", 2, 94, 1, TEXT, 0, 52 + len(body), 0,
                         52, 0, 0, 40, len(sections), len(sections) - 1)
    return header + body + b"".join(sections)


def lines(at, body):
    """objdump -d of three-byte instructions from there on."""
    return [(at + 3 * i, f"{at + 3 * i:08x}:\t004136        \t{mnemonic}\t{operands}".rstrip())
            for i, (mnemonic, operands) in enumerate(body)]


def objdump(between, bodies):
    """The disassembler: each function returns unless it says otherwise.
    between has what it finds when it starts at an address that lies between
    two instructions of the first reading."""
    first = [line for name in NAMES for line in lines(AT[name], bodies.get(name, []) + [("retw.n", "")])]

    def disassemble(start, stop):
        if start in between:
            found = lines(start, between[start])
        else:
            found = [line for line in first if line[0] >= start]
        return f"\n{start:08x} <x>:\n" + "\n".join(text for at, text in found if at < stop) + "\n"
    return disassemble


def l32r(register, index):
    return ("l32r", f"{register}, {TEXT + 4 * index:08x} <x+0x4> (0 <y>)")


class Check(unittest.TestCase):
    def wrong(self, part, literals=(), elf=None, between={}, **bodies):
        found = ramcheck.check(elf or image(literals), objdump(between, bodies))
        if part is None:
            self.assertEqual(found, [])
        else:
            self.assertTrue(any(part in line for line in found), found)

    def test_good(self):
        # A ROM call, a call through a constant, a direct call, RTC memory and a branch within.
        self.wrong(None, [ROM, AT["helper"], 0x50000100],
                   s3_ram_start=[l32r("a8", 0), ("callx8", "a8"), l32r("a9", 1), ("callx8", "a9"),
                                 ("call8", f"{AT['s3_fault_stop']:x} <s3_fault_stop>"),
                                 ("j", f"{AT['s3_ram_start'] + 3:x} <s3_ram_start+0x3>")],
                   s3_fault_stop=[("call8", f"{AT['s3_fault']:x} <s3_fault>")],
                   s3_fault=[("call8", f"{AT['s3_fault_record']:x} <s3_fault_record>")],
                   s3_fault_record=[l32r("a6", 2)])

    def test_flash_addresses(self):
        for value in (0x3C000000, 0x3C147000, 0x3DFFFFFC, 0x42000000, IROM, 0x43FFFFFC):
            for name in ramcheck.ROOTS:
                with self.subTest(value=value, name=name):
                    self.wrong(f"{name}: loads 0x{value:08X}", [value], **{name: [l32r("a2", 0)]})
        # And of a function that one of them calls.
        self.wrong("helper: loads", [IROM], s3_fault=[("call8", f"{AT['helper']:x} <helper>")],
                   helper=[l32r("a2", 0)])

    def test_functions_outside_the_resident_code(self):
        for name in NAMES:
            with self.subTest(name=name):
                moved = {**AT, name: IROM + 0x100}
                calls = [("call8", f"{IROM + 0x100:x} <{name}>")]
                self.wrong(f"{name} is at 0x{IROM + 0x100:08X}", elf=image(functions=moved),
                           **{"s3_ram_start" if name != "s3_ram_start" else "s3_fault": calls})
        # Straddling the window's end.
        self.wrong("helper is at", elf=image(functions={**AT, "helper": TEXT + 0xFFE0}),
                   s3_fault=[("call8", f"{TEXT + 0xFFE0:x} <helper>")])

    def test_ways_to_flash(self):
        self.wrong(f"goes to 0x{IROM:08X}", s3_fault=[("call8", f"{IROM:x} <gone>")])
        self.wrong(f"goes to 0x{IROM:08X}", s3_fault=[("j", f"{IROM:x} <gone>")])
        self.wrong("calls through a pointer", s3_ram_start=[("callx8", "a8")])
        self.wrong("jumps through a register", s3_fault=[("jx", "a8")])
        self.wrong("no function starts", [TEXT + 0x10], s3_fault=[l32r("a8", 0), ("callx8", "a8")])
        self.wrong("is not in the resident code", s3_fault=[("l32r", f"a2, {IROM:08x}")])

    def test_table_and_roots(self):
        self.wrong("s3_ram_buffers is at 0x3C100010", elf=image(table=0x3C100010))
        self.wrong("s3_ram_buffers is at", elf=image(table=0x3FCFFFF0))
        self.wrong("s3_ram_buffers is not linked", elf=image(table=None))
        for name in ramcheck.ROOTS:
            with self.subTest(name=name):
                self.wrong(f"{name} is not linked",
                           elf=image(functions={n: a for n, a in AT.items() if n != name}))
        self.wrong("s3_fault cannot be read", elf=image(functions={**AT, "s3_fault": TEXT + 0x800}))

    def test_behind_filler(self):
        """A return, then two bytes of filler that swallow the start of what a branch leads to."""
        for branch, before in (("j", ""), ("bnez.n", "a10, "), ("bbsi", "a5, 3, "), ("loop", "a2, ")):
            label = AT["s3_fault"] + 8
            fault = [(branch, f"{before}{label:x} <s3_fault+0x8>"), ("retw.n", ""), ("nop", ""), ("nop", "")]
            with self.subTest(branch=branch):
                self.wrong(f"s3_fault: loads 0x{IROM:08X}", [IROM], s3_fault=fault,
                           between={label: [l32r("a2", 0), ("retw.n", "")]})
                self.wrong("helper: loads", [IROM], s3_fault=fault, helper=[l32r("a2", 0)],
                           between={label: [("call8", f"{AT['helper']:x} <helper>"), ("retw.n", "")]})
                self.wrong(None, [ROM], s3_fault=fault, between={label: [l32r("a2", 0), ("retw.n", "")]})
                self.wrong(f"s3_fault cannot be read at 0x{label:08X}", s3_fault=fault, between={label: []})
                self.wrong(f"s3_fault cannot be read at 0x{label + 3:08X}", s3_fault=fault,
                           between={label: [("nop", ""), (".byte", "0xff")]})

    def test_filler_is_not_code(self):
        self.wrong(None, [IROM], s3_fault=[("retw.n", ""), l32r("a2", 0)])
        self.wrong(None, [IROM], s3_fault=[("j", f"{AT['s3_fault']:x} <s3_fault>"), l32r("a2", 0)])

    def test_unreadable(self):
        fault = AT["s3_fault"]
        # A branch into an instruction that also runs.
        self.wrong("reads in two ways", s3_fault=[("bnez.n", f"a10, {fault + 4:x} <x>"), ("nop", "")],
                   between={fault + 4: [("retw.n", "")]})
        # Into the next function, but for a call that does not come back.
        full = [("nop", "")] * 21
        self.wrong("s3_fault cannot be read", s3_fault=full)
        self.wrong(f"s3_fault runs over its end at 0x{fault + 0x3F:08X}", s3_fault=full,
                   elf=image(sizes={"s3_fault": 0x3F}))
        self.wrong(None, s3_fault=full[1:] + [("call8", f"{AT['helper']:x} <helper>")],
                   elf=image(sizes={"s3_fault": 0x3F}))
        self.wrong("s3_fault: no size", elf=image(sizes={"s3_fault": 0}))

    def test_branch_out_of_the_function(self):
        self.wrong(f"goes to 0x{IROM:08X}", s3_fault=[("beqz", f"a2, {IROM:x} <gone>")])
        self.wrong("helper: loads", [IROM], s3_fault=[("beqz", f"a2, {AT['helper']:x} <helper>")],
                   helper=[l32r("a2", 0)])


if __name__ == "__main__":
    unittest.main()
