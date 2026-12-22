"""The build's check of what runs with the caches off (ramcheck.py), on a made-up
image and listing: no compiler, board or Python packages."""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ramcheck

TEXT, DATA, IROM, DROM = 0x40380000, 0x3FCA0000, 0x42100000, 0x3C100000
ROM = 0x400016B0  # cache_forget, any ROM function but a cache switch.
DISABLE_I, DISABLE_D = ramcheck.OFF
NAMES = ("s3_ram_start", "s3_fault_stop", "s3_fault_record", "s3_fault", "s3_clock_switch",
         "helper")
AT = {name: TEXT + 0x100 + 0x40 * i for i, name in enumerate(NAMES)}
AT["idle_vectors"] = VECTORS = TEXT + 0x400
FAR = IROM + 0x100  # A function in flash.


def l32r_bytes(at, literal):
    offset = literal - (at + 3 & ~3) >> 2 & 0xFFFF
    return bytes((0x81, offset & 255, offset >> 8))


def image(literals=(), functions=AT, table=DATA + 16, sizes={}, data=(), code={}):
    """An ELF with these words at the start of .text and of .irom, the
    functions of 0x40 bytes, the vectors, the table of buffers, data words and
    the bytes of some instructions by address."""
    words = b"".join(struct.pack("<I", v) for v in literals)
    text, irom = bytearray(words.ljust(0x800, b"\0")), bytearray(words.ljust(0x400, b"\0"))
    for at, content in code.items():
        part, base = (irom, IROM) if at >= IROM else (text, TEXT)
        part[at - base:at - base + len(content)] = content
    text, irom = bytes(text), bytes(irom)
    strings, symbols = b"\0", [bytes(16)]
    rows = [(name, at, 0, 0) if name == "idle_vectors" else (name, at, sizes.get(name, 0x40), 2)
            for name, at in functions.items()]
    if table is not None:
        rows.append(("s3_ram_buffers", table, 24, 1))
    if data:
        rows.append(("ways", DROM, 4 * len(data), 1))
    for name, value, size, kind in rows:
        symbols.append(struct.pack("<IIIBBH", len(strings), value, size, 0x10 | kind, 0, 1))
        strings += name.encode() + b"\0"
    parts = [(".text", 1, 6, TEXT, text, 0, 0), (".symtab", 2, 0, 0, b"".join(symbols), 3, 16),
             (".strtab", 3, 0, 0, strings, 0, 0), (".irom", 1, 6, IROM, irom, 0, 0),
             (".drom", 1, 2, DROM, b"".join(struct.pack("<I", v) for v in data), 0, 0)]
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


def objdump(between, bodies, flash={}):
    """The disassembler: each function returns unless it says otherwise.
    between has what it finds when it starts at an address that lies between
    two instructions of the first reading. flash has bodies by address. Also
    the bytes of every l32r there is, by address."""
    first = [line for name, at in AT.items() for line in lines(at, bodies.get(name, []) + [("retw.n", "")])]
    first += [line for at, body in flash.items() for line in lines(at, body + [("retw.n", "")])]
    code = {}
    for at, text in first + [line for at, body in between.items() for line in lines(at, body)]:
        _, _, mnemonic, *operands = text.split("\t")
        if mnemonic == "l32r":
            code[at] = l32r_bytes(at, int(operands[0].split(",")[1].split()[0], 16))

    def disassemble(start, stop):
        if start in between:
            found = lines(start, between[start])
        else:
            found = [line for line in first if line[0] >= start]
        return f"\n{start:08x} <x>:\n" + "\n".join(text for at, text in found if at < stop) + "\n"
    return disassemble, code


def l32r(register, index, pool=TEXT):
    return ("l32r", f"{register}, {pool + 4 * index:08x} <x+0x4> (0 <y>)")


class Check(unittest.TestCase):
    def wrong(self, part, literals=(), elf={}, between={}, flash={}, planned=True, **bodies):
        """elf has the arguments of image(), but for the words."""
        disassemble, code = objdump(between, bodies, flash)
        found = ramcheck.check(image(literals, code=code, **elf), disassemble, planned)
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
                self.wrong(f"{name} is at 0x{IROM + 0x100:08X}", elf=dict(functions=moved),
                           **{"s3_ram_start" if name != "s3_ram_start" else "s3_fault": calls})
        # Straddling the window's end.
        self.wrong("helper is at", elf=dict(functions={**AT, "helper": TEXT + 0xFFE0}),
                   s3_fault=[("call8", f"{TEXT + 0xFFE0:x} <helper>")])

    def test_ways_to_flash(self):
        self.wrong(f"goes to 0x{IROM:08X}", s3_fault=[("call8", f"{IROM:x} <gone>")])
        self.wrong(f"goes to 0x{IROM:08X}", s3_fault=[("j", f"{IROM:x} <gone>")])
        self.wrong("calls through a pointer", s3_ram_start=[("callx8", "a8")])
        self.wrong("jumps through a register", s3_fault=[("jx", "a8")])
        self.wrong("no function starts", [TEXT + 0x10], s3_fault=[l32r("a8", 0), ("callx8", "a8")])
        self.wrong("is not in the resident code", s3_fault=[("l32r", f"a2, {IROM:08x}")])

    def test_table_and_roots(self):
        self.wrong("s3_ram_buffers is at 0x3C100010", elf=dict(table=0x3C100010))
        self.wrong("s3_ram_buffers is at", elf=dict(table=0x3FCFFFF0))
        self.wrong("s3_ram_buffers is not linked", elf=dict(table=None))
        for name in ramcheck.ROOTS:
            with self.subTest(name=name):
                self.wrong(f"{name} is not linked",
                           elf=dict(functions={n: a for n, a in AT.items() if n != name}))
        self.wrong("s3_fault cannot be read", elf=dict(functions={**AT, "s3_fault": TEXT + 0x800}))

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
                   elf=dict(sizes={"s3_fault": 0x3F}))
        self.wrong(None, s3_fault=full[1:] + [("call8", f"{AT['helper']:x} <helper>")],
                   elf=dict(sizes={"s3_fault": 0x3F}))
        self.wrong("s3_fault: no size", elf=dict(sizes={"s3_fault": 0}))

    def test_branch_out_of_the_function(self):
        self.wrong(f"goes to 0x{IROM:08X}", s3_fault=[("beqz", f"a2, {IROM:x} <gone>")])
        self.wrong("helper: loads", [IROM], s3_fault=[("beqz", f"a2, {AT['helper']:x} <helper>")],
                   helper=[l32r("a2", 0)])

    def test_switching_functions_are_found(self):
        """A function that turns a cache off is a root wherever it is."""
        far = {**AT, "writer": FAR}
        for off in ramcheck.OFF:
            with self.subTest(off=off):
                self.wrong(f"writer is at 0x{FAR:08X}", [off], elf=dict(functions=far),
                           flash={FAR: [l32r("a8", 0, IROM), ("callx8", "a8")]})
                body = [l32r("a8", 0), ("callx8", "a8")]
                self.wrong(None, [off], helper=body)
                self.wrong("helper: loads", [off, IROM], helper=body + [l32r("a2", 1)])
        switch = [l32r("a8", 0), ("callx8", "a8")]
        # What it reaches has to stay too.
        self.wrong(f"worker is at 0x{FAR:08X}", [DISABLE_D], elf=dict(functions={**AT, "worker": FAR}),
                   helper=switch + [("call8", f"{FAR:x} <worker>")])
        # An image without a plan is held to the same.
        self.wrong(f"writer is at 0x{FAR:08X}", [DISABLE_I], elf=dict(functions=far),
                   flash={FAR: [l32r("a8", 0, IROM)]}, planned=False)

    def test_switch_behind_filler_or_nowhere(self):
        label = AT["helper"] + 8
        self.wrong("helper: loads", [DISABLE_I, IROM],
                   helper=[("j", f"{label:x} <helper+0x8>"), ("retw.n", ""), ("nop", ""), ("nop", "")],
                   between={label: [l32r("a8", 0), l32r("a2", 1), ("retw.n", "")]})
        self.wrong("outside any function", [DISABLE_I], elf=dict(sizes={"helper": 3}),
                   helper=[("nop", ""), l32r("a8", 0)])
        self.wrong("ways holds the address of disable_d", elf=dict(data=[0, DISABLE_D]))
        self.wrong(None, elf=dict(data=[0, DISABLE_D] + [0] * ramcheck.TABLE_LIMIT))

    def test_bytes_inside_an_instruction(self):
        """What reads as a switch from the middle of an instruction is none."""
        at = AT["helper"]
        disassemble, _ = objdump({}, {})
        for inside in (at + 1, at + 2):
            with self.subTest(inside=inside - at):
                code = {inside: l32r_bytes(inside, TEXT)}
                self.assertEqual(ramcheck.check(image([DISABLE_I, IROM], code=code), disassemble), [])

    def test_pointer_in_a_used_register(self):
        """A register does not keep a constant that something else wrote over
        or that a call took: what is called then is a pointer."""
        off, says = [l32r("a8", 0), ("callx8", "a8")], "helper: calls through a pointer"
        words = [DISABLE_I, AT["s3_fault"]]
        member, copy = ("l32i.n", "a8, a2, 8"), ("mov.n", "a8, a3")
        for name, body in {
            "a member after a ROM call": [member, ("callx8", "a8")],
            "a member after a call": [l32r("a8", 1), ("callx8", "a8"), member, ("callx8", "a8")],
            "written over before the call": [l32r("a8", 1), member, ("callx8", "a8")],
            "taken by the call": [l32r("a8", 1), ("call8", f"{AT['s3_fault']:x} <s3_fault>"), ("callx8", "a8")],
            "a copy of a pointer": [("l32i.n", "a3, a2, 8"), copy, ("callx8", "a8")],
            "set again in a loop": [l32r("a3", 1), ("callx8", "a3"), ("l32i.n", "a3, a2, 8")],
        }.items():
            with self.subTest(name=name):
                self.wrong(says, words, helper=off + body)
        for name, body in {
            "a store reads it": [l32r("a8", 1), ("s32i.n", "a8, a2, 0"), ("callx8", "a8")],
            "kept over a call": [l32r("a3", 1), ("callx8", "a3"), ("callx8", "a3")],
            "a copy of a constant": [l32r("a3", 1), copy, ("callx8", "a8")],
        }.items():
            with self.subTest(name=name):
                self.wrong(None, words, helper=off + body)

    def test_vectors(self):
        moved = {**AT, "idle_vectors": FAR}
        self.wrong(f"idle_vectors is at 0x{FAR:08X}", elf=dict(functions=moved))
        self.wrong("idle_vectors is not linked",
                   elf=dict(functions={n: a for n, a in AT.items() if n != "idle_vectors"}))
        # What a handler reaches, from the first slot and from a later one.
        self.wrong(f"goes to 0x{IROM:08X}", idle_vectors=[("j", f"{IROM:x} <gone>")])
        later = VECTORS + 0x2C0
        self.wrong(f"idle_vectors: loads 0x{IROM:08X}", [IROM], between={later: [l32r("a2", 0), ("rfi", "7")]})
        self.wrong("helper: loads", [IROM, AT["helper"]], helper=[l32r("a2", 0)],
                   between={later: [l32r("a8", 1), ("callx8", "a8"), ("rfi", "7")]})
        self.wrong(None, between={later: [("jx", "a0")]})

    def test_coprocessors(self):
        on = [("movi.n", "a2, 9"), ("wsr.cpenable", "a2")]
        call = ("call8", f"{AT['s3_ram_start']:x} <s3_ram_start>")
        for name, good, body in (
                ("both", True, [*on, call]),
                ("the FPU alone", False, [("movi.n", "a2, 1"), on[1], call]),
                ("neither", False, [call]),
                ("too late", False, [call, *on])):
            with self.subTest(name=name):
                # Constants in front of the start can read as a call.
                disassemble, _ = objdump({}, {}, {TEXT: [call], TEXT + 12: body})
                elf = image(functions={**AT, "_start": TEXT + 12})
                self.assertEqual(not ramcheck.coprocessors(elf, disassemble), good)
        self.assertTrue(ramcheck.coprocessors(image(), None))

    def test_without_a_plan(self):
        few = {"helper": AT["helper"]}
        self.wrong(None, elf=dict(functions=few, table=None), planned=False)


if __name__ == "__main__":
    unittest.main()
