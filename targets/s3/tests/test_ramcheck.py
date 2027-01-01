"""The build's check of what runs with the caches off (ramcheck.py), on a made-up
image and listing: no compiler, board or Python packages."""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ramcheck

TEXT, DATA, IROM, DROM = 0x40380000, 0x3FCA0000, 0x42100000, 0x3C100000
SRAM = ramcheck.SRAM0[0]
ROM = 0x400016B0  # cache_forget, any ROM function but a cache switch.
DISABLE_I, DISABLE_D = ramcheck.OFF
NAMES = ("s3_ram_start", "s3_fault_stop", "s3_fault_record", "s3_fault", "s3_clock_switch",
         "helper")
AT = {name: TEXT + 0x100 + 0x40 * i for i, name in enumerate(NAMES)}
AT["idle_vectors"] = VECTORS = TEXT + 0x400
FAR = IROM + 0x100  # A function in flash.
# The piece that the start copies to RAM: a constant, its entry and one more.
MOVED, MOVED_END = IROM + 0x300, IROM + 0x3C0
SWITCH, ROUND, MOVER = MOVED + 0x40, MOVED + 0x80, IROM + 0x3C0
AT |= {"s3_flash_speed_switch": SWITCH, "round_trip": ROUND, "switch_moved": MOVER}


def l32r_bytes(at, literal):
    offset = literal - (at + 3 & ~3) >> 2 & 0xFFFF
    return bytes((0x81, offset & 255, offset >> 8))


def image(literals=(), functions=AT, table=DATA + 16, sizes={}, data=(), code={}, sram=False, marks={}, piece=(), far=None):
    """An ELF with these words at the start of .text and of .irom, the
    functions of 0x40 bytes, the vectors, the table of buffers, data words and
    the bytes of some instructions by address. piece has the first words of the
    piece that is copied. sram adds .sram0 with the words
    too, marks more symbols as name: (address, size, kind). far is one more
    section of code, as (address, bytes)."""
    words = b"".join(struct.pack("<I", v) for v in literals)
    text, irom = bytearray(words.ljust(0x800, b"\0")), bytearray(words.ljust(0x400, b"\0"))
    copied = b"".join(struct.pack("<I", v) for v in piece)[:0x40]
    irom[MOVED - IROM:MOVED - IROM + len(copied)] = copied
    for at, content in code.items():
        if at < TEXT:
            continue  # Nothing here turns a cache off in SRAM0.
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
    marks = {"flash_moved": (MOVED, 0, 0), "flash_moved_end": (MOVED_END, 0, 0), **marks}
    rows += [(name, *mark) for name, mark in marks.items()]
    for name, value, size, kind in rows:
        symbols.append(struct.pack("<IIIBBH", len(strings), value, size, 0x10 | kind, 0, 1))
        strings += name.encode() + b"\0"
    parts = [(".text", 1, 6, TEXT, text, 0, 0), (".symtab", 2, 0, 0, b"".join(symbols), 3, 16),
             (".strtab", 3, 0, 0, strings, 0, 0), (".irom", 1, 6, IROM, irom, 0, 0),
             (".drom", 1, 2, DROM, b"".join(struct.pack("<I", v) for v in data), 0, 0)]
    if sram:
        parts.append((".sram0", 1, 6, SRAM, words.ljust(0x200, b"\0"), 0, 0))
    if far:
        parts.append((".far", 1, 6, *far, 0, 0))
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
        found = ramcheck.check(image(literals, code=code, piece=literals, **elf), disassemble, planned)
        if part is None:
            self.assertEqual(found, [])
        else:
            self.assertTrue(any(part in line for line in found), found)
        return found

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

    def test_the_piece_that_is_copied(self):
        def switch(part, literals=(), elf={}, body=(), round=(), mover=()):
            self.wrong(part, literals, elf=elf, s3_flash_speed_switch=list(body), round_trip=list(round),
                       switch_moved=list(mover))

        words = [ROM, DISABLE_D, IROM, AT["helper"], ROUND]
        ok = [l32r("a8", 1, MOVED), ("callx8", "a8"), ("call8", f"{ROUND:x} <round_trip>")]
        switch(None, words, body=ok, round=[l32r("a8", 0, MOVED), ("callx8", "a8")])
        for way in ("call8", "j"):
            for target in (AT["helper"], FAR):  # In RAM too: the distance changes.
                switch("out of the piece that is copied", words, body=[(way, f"{target:x} <x>")])
                switch("out of the piece that is copied", words, body=ok, round=[(way, f"{target:x} <x>")])
        switch("out of the piece that is copied", words, body=[l32r("a8", 3, MOVED), ("callx8", "a8")])
        # Its own address, where it is linked.
        switch(f"loads 0x{ROUND:08X}", words, body=[l32r("a8", 4, MOVED), ("callx8", "a8")])
        switch(f"loads 0x{IROM:08X}", words, body=ok, round=[l32r("a2", 2, MOVED)])
        # A constant that stays behind.
        switch("is not in the resident code", words, body=[l32r("a2", 0, IROM)])
        switch("is not in the resident code", words, body=[l32r("a2", 0, TEXT)])
        switch("calls through a pointer", words, body=[("callx8", "a8")])
        # The copy is what runs, not the piece itself.
        switch("into the piece where it is linked", mover=[("call8", f"{SWITCH:x} <x>")])
        switch("into the piece where it is linked", mover=[("j", f"{SWITCH:x} <x>")])
        switch("into the piece where it is linked", [SWITCH], mover=[l32r("a8", 0, IROM), ("callx8", "a8")])
        switch(None, [SWITCH, IROM], mover=[l32r("a8", 0, IROM), ("add.n", "a8, a8, a9"), ("callx8", "a8")])
        switch("runs over the end", elf=dict(sizes={"round_trip": 0x41}), body=ok, literals=words)
        switch("not in the piece", elf=dict(marks={"flash_moved": (SWITCH + 4, 0, 0)}))
        switch("not in the piece", elf=dict(marks={"flash_moved_end": (MOVED, 0, 0)}))
        for name in ("s3_flash_speed_switch", "switch_moved"):
            switch(f"{name} is not linked", elf=dict(functions={n: a for n, a in AT.items() if n != name}))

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

    def test_switch_in_a_constant(self):
        """Outside the functions an address can hold the bytes of the l32r. Only
        one of the program is taken for that, and only whole in its word."""
        base, at = 0x42100000, 0x2F800
        disassemble, _ = objdump({}, {})
        for value, shift, what in ((0x42108100, 0, None), (0x42208100, 0, "outside any function"),
                                   (0x42108100, 1, "outside any function")):
            with self.subTest(value=hex(value), shift=shift):
                content = bytearray(0x30000)
                struct.pack_into("<I", content, at + shift, value)
                place, low = at + shift + 1, value >> 16
                struct.pack_into("<I", content, (place + 3 & ~3) - (0x10000 - low << 2), DISABLE_D)
                found = ramcheck.check(image([ROM], far=(base, bytes(content))), disassemble)
                self.assertEqual([what in line for line in found] if what else found, [True] if what else [])

    def test_bytes_inside_an_instruction(self):
        """What reads as a switch from the middle of an instruction is none."""
        at = AT["helper"]
        disassemble, _ = objdump({}, {})
        for inside in (at + 1, at + 2):
            with self.subTest(inside=inside - at):
                code = {inside: l32r_bytes(inside, TEXT)}
                self.assertEqual(ramcheck.check(image([DISABLE_I, IROM], code=code), disassemble), [])

    def test_bytes_inside_a_case(self):
        """A switch jumps through a table, and the instructions behind it count
        as any other. What is not read for certain is still taken for a switch."""
        start, says = AT["helper"], "helper: jumps through a register"
        case, hidden = start + 0x10, start + 0x11
        plain, switch = [("add", "a2, a2, a3"), ("retw.n", "")], [l32r("a8", 0), ("retw.n", "")]
        for name, table, between, what in (
                ("inside an instruction", [case], {case: plain}, None),
                ("no table", [IROM], {case: plain}, says),
                ("a table that ends before", [IROM, case], {case: plain}, says),
                ("a case of its own", [case, hidden], {case: plain, hidden: switch}, says),
                ("the case is the switch", [hidden], {hidden: switch}, says),
                ("a case that cannot be read", [case, case + 8], {case: plain, case + 8: [(".byte", "0xff")]}, says)):
            with self.subTest(name=name):
                disassemble, code = objdump(between, {"helper": [l32r("a9", 1), ("jx", "a8")]})
                code = {**code, hidden: l32r_bytes(hidden, TEXT)}
                found = ramcheck.check(image([DISABLE_I, DROM], code=code, data=table), disassemble)
                if what is None:
                    self.assertEqual(found, [])
                else:
                    self.assertTrue(any(what in line for line in found), found)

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

    def test_interrupt_handler_in_flash(self):
        """Bluetooth's: it may lie in flash if nothing takes the caches away from it."""
        names = {**AT, "ble_interrupt": AT["helper"] + 0x40, "s3_ble_interrupt": FAR, "ble_far": FAR + 0x40}
        entry = {names["ble_interrupt"]: [l32r("a8", 0), ("callx8", "a8")]}
        off = [l32r("a8", 1), ("callx8", "a8")]
        words = [FAR, DISABLE_I]
        vectors = dict(between={VECTORS + 0x1C0: [("j", f"{names['ble_interrupt']:x} <ble_interrupt>")]})
        good = dict(elf=dict(functions=names), **vectors)
        self.wrong(None, words, helper=[("rsil", "a3, 5")] + off, flash=entry, **good)
        self.wrong("without holding the interrupt", words, helper=off, flash=entry, **good)
        self.wrong("without holding the interrupt", words, helper=[("rsil", "a3, 2")] + off, flash=entry, **good)
        self.wrong("without holding the interrupt", words, helper=off + [("rsil", "a3, 5")], flash=entry, **good)
        # The start turns them off before there is an interrupt.
        self.wrong(None, words, s3_ram_start=off, flash=entry, **good)
        self.wrong(None, words, s3_flash_speed_switch=[l32r("a8", 1, MOVED), ("callx8", "a8")], flash=entry, **good)
        # Registers that the entry does not keep.
        for mnemonic, operands in (("add.s", "f1, f2, f3"), ("ee.vld.128.ip", "q0, a2, 16"), ("lsi", "f0, a2, 0"),
                                   ("muls.aa.ll", "a2, a3"), ("umul.aa.hh", "a2, a3")):
            with self.subTest(mnemonic=mnemonic):
                self.wrong(f"ble_far: {mnemonic}", words, flash={**entry, FAR + 0x40: [(mnemonic, operands)]}, **good)
        # The high half of a product goes to an ordinary register, not to the accumulator.
        self.wrong(None, words, flash={**entry, FAR + 0x40: [("mulsh", "a2, a3, a4"), ("muluh", "a2, a3, a4")]}, **good)
        # A picture is the task's own, unless something else of Bluetooth draws it.
        cover = {**names, "s3_ble_cover": FAR + 0x80}
        vector = [("ee.vld.128.ip", "q0, a2, 16")]
        self.wrong(None, words, flash={**entry, FAR + 0x80: vector}, elf=dict(functions=cover), **vectors)
        self.wrong("s3_ble_cover: ee.vld.128.ip", words, elf=dict(functions=cover),
                   flash={**entry, FAR + 0x40: [("call8", f"{FAR + 0x80:x} <s3_ble_cover>")], FAR + 0x80: vector},
                   **vectors)
        # Only this handler, and only from its entry.
        self.wrong(f"ble_interrupt: loads 0x{FAR + 0x40:08X}", [FAR + 0x40], flash=entry, **good)
        self.wrong(f"s3_fault: loads 0x{FAR:08X}", words, s3_fault=[l32r("a2", 0)], flash=entry, **good)
        # Without Bluetooth no function has to hold anything.
        self.wrong(None, words, helper=off)

    def test_closed_driver_on_the_other_cpu(self):
        hold, release, stand, send = (AT["helper"] + 0x40 * i for i in range(1, 5))
        piece = TEXT + 0x800
        names = {**AT, "vp_start": FAR, "vx_hold": hold, "vx_release": release, "vx_stand": stand,
                 "vk_send": send, "vp_vectors": piece}
        elf = dict(functions=names, sizes={"vp_vectors": 0x480})
        words = [DISABLE_I, IROM]
        held, let_go = ("call8", f"{hold:x} <vx_hold>"), ("call8", f"{release:x} <vx_release>")
        off = [l32r("a8", 0), ("callx8", "a8")]
        good = dict(elf=elf, helper=[held, *off, let_go], s3_ram_start=off)  # CPU1 is in reset at the start.
        rest = {hold: [], release: [], stand: [], send: [],
                piece + 0x440: [("waiti", "15"), ("j", f"{piece + 0x440:x} <vp_vectors+0x440>")]}
        self.wrong(None, words, flash=rest, **good)
        self.wrong(None, words, elf=elf, flash=rest, s3_fault=[let_go],
                   helper=[held, *off, ("call8", f"{AT['s3_fault']:x} <s3_fault>")])
        for body, part in ((off + [let_go], "without vx_hold"), (off + [held, let_go], "without vx_hold"),
                           ([held, *off], "never calls vx_release")):
            self.assertEqual(len(self.wrong(part, words, elf=elf, flash=rest, helper=body)), 1)
        # Without the driver nobody asks.
        self.wrong(None, words, helper=off)
        for name in ("vx_hold", "vx_release", "vx_stand", "vp_vectors"):
            with self.subTest(name=name):
                less = {n: at for n, at in names.items() if n != name}
                self.wrong(f"{name} is not linked", words, flash=rest, elf={**elf, "functions": less})
                moved = {**names, name: FAR + 0x40}
                self.wrong(f"{name} is at 0x{FAR + 0x40:08X}", words, flash=rest, elf={**elf, "functions": moved})
        # Where it stands, a function that the list keeps in RAM, and the vectors by their slot.
        for at, name in ((stand, "vx_stand"), (send, "vk_send"), (piece + 0x240, "vp_vectors")):
            with self.subTest(at=at):
                self.wrong(f"{name}: loads 0x{IROM:08X}", words, flash={**rest, at: [l32r("a2", 1)]}, **good)
                self.wrong(f"{name}: calls through a pointer", words, flash={**rest, at: [("callx8", "a3")]}, **good)
        # A function inside the vectors' piece is part of it, and a way to its label is no way out.
        inside = {**elf, "functions": {**names, "vp_entry": piece + 0x460}}
        self.wrong("vp_vectors: loads", words, **{**good, "elf": inside}, flash={**rest, piece + 0x460: [l32r("a2", 1)]})
        self.wrong(None, words, flash={**rest, send: [("j", f"{piece + 0x443:x} <vp_vectors+0x443>")]}, **good)
        # In flash itself it may do as it likes, and what calls the driver may use a pointer.
        far = {**elf, "functions": {**names, "vk_send": FAR + 0x40}}
        self.wrong(None, words, **{**good, "elf": far}, flash={**rest, FAR + 0x40: [l32r("a2", 1), ("callx8", "a2")]})
        calls = {**elf, "functions": {"vp_dispatch" if n == "vk_send" else n: at for n, at in names.items()}}
        self.wrong(None, words, **{**good, "elf": calls}, flash={**rest, send: [("callx8", "a3")]})

    def test_cpu1_that_sends_pictures(self):
        entry, sends, core1 = TEXT + 0x280, IROM + 0x200, TEXT + 0x2C0
        names = {**AT, "s3_send": sends, "s3_send_entry": entry, "s3_send_core1": core1}
        good = dict(elf=dict(functions=names))
        start = {entry: [l32r("a8", 1), ("callx8", "a8")], core1: [("retw.n", "")], sends: [("retw.n", "")]}
        words = [IROM, core1]
        self.wrong(None, words, flash=start, **good)
        # s3_send itself runs from flash and may reach it. What CPU1 runs may not.
        self.wrong(None, words, flash={**start, sends: [l32r("a2", 0)]}, **good)
        self.wrong("s3_send_core1: loads", words, flash={**start, core1: [l32r("a2", 0)]}, **good)
        self.wrong("s3_send_core1: calls through a pointer", words, flash={**start, core1: [("callx8", "a3")]}, **good)
        self.wrong("helper: loads", words, helper=[l32r("a2", 0)],
                   flash={**start, core1: [("call8", f"{AT['helper']:x} <helper>")]}, **good)
        self.wrong("s3_send_core1 is at", words, flash=start, elf=dict(functions={**names, "s3_send_core1": FAR + 0x40}))
        for name in ramcheck.SENDER:
            self.wrong(f"{name} is not linked", words, flash=start,
                       elf=dict(functions={n: at for n, at in names.items() if n != name}))

    def test_the_driver_alone(self):
        few = {name: at for name, at in AT.items() if name == "helper"}
        for alone, faults in ((True, 1), (False, 0)):
            found = ramcheck.check(image(functions=few, table=None), objdump({}, {})[0], False, alone)
            self.assertEqual(len(found), faults, found)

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

    # An image with code in SRAM0: the start, the copy and a function there.
    BOTH = {**AT, "_start": TEXT + 0x280, "s3_sram0_load": TEXT + 0x2C0, "work": SRAM + 0x100}

    def copying(self, part, literals=(), moved={}, start=None, flash={}, elf={}, **bodies):
        """_start calls s3_ram_start and s3_sram0_load and, as the real one,
        ends with a call into flash. helper turns a cache off and reaches work
        in SRAM0."""
        functions = {**self.BOTH, **moved}
        functions = {name: at for name, at in functions.items() if at is not None}

        def call(name):
            if isinstance(name, tuple):
                return name  # An instruction as it is.
            return ("call8", f"{functions.get(name, TEXT):x} <{name}>")
        if start is None:
            start = [call("s3_ram_start"), call("s3_sram0_load"), call("after")]
        else:
            start = [call(name) for name in start]
        # The last literal is probe's address: the call of the real start.
        start += [l32r("a8", len(literals) + 1), ("callx8", "a8")]
        more = {"_start": start, "helper": [call("work")], "work": [], "after": [], "s3_sram0_load": []}
        more.update(bodies)
        # Those of AT keep their place in the listing unless they moved.
        for name in [n for n in AT if n in moved]:
            more.setdefault(name, [])
        extra = {at: more[name] for name, at in functions.items()
                 if name in more and (name not in AT or name in moved)}
        here = {name: body for name, body in more.items() if name in AT and name not in moved}
        return self.wrong(part, [DISABLE_I, *literals, FAR], elf=dict(functions=functions, sram=True, **elf),
                   flash={**extra, **flash},
                   **{**here, "helper": [l32r("a8", 0), ("callx8", "a8"), *here.get("helper", [])]})

    def test_sram0(self):
        self.copying(None, moved={"after": SRAM + 0x140})
        # The copy takes the address of the first function there and calls none.
        marks = {"sram0_start": (SRAM + 0x100, 0, 0)}
        self.copying(None, [SRAM + 0x100], elf=dict(marks=marks), s3_sram0_load=[l32r("a2", 1)])
        self.copying("work is at", [SRAM + 0x100], s3_sram0_load=[l32r("a2", 1)])
        # What a function there reaches is held to the same as before.
        self.copying("far is at 0x", moved={"far": FAR}, work=[("call8", f"{FAR:x} <far>")])
        self.copying("work: loads", [IROM], work=[l32r("a2", 1)])
        self.copying(f"work is at 0x{SRAM + 0x3FE0:08X}, not in the resident code",
                     moved={"work": SRAM + 0x3FE0})

    def test_before_the_copy(self):
        for name in ("s3_ram_start", "s3_sram0_load", "s3_fault_stop", "s3_fault_record", "s3_fault"):
            with self.subTest(name=name):
                at = SRAM + 0x180
                calls = {"s3_fault": [("call8", f"{at:x} <{name}>")]} if name == "s3_fault_record" else {}
                self.copying(f"{name} is at 0x{at:08X}, not in the window", moved={name: at}, **calls)
        self.copying(f"idle_vectors is at 0x{SRAM:08X}, not in the window", moved={"idle_vectors": SRAM})
        # What they reach, and the handlers reach.
        for name in ("s3_ram_start", "s3_sram0_load", "s3_fault_stop"):
            with self.subTest(caller=name):
                self.copying("work is at", **{name: [("call8", f"{SRAM + 0x100:x} <work>")]})
        self.copying("work is at", idle_vectors=[("j", f"{SRAM + 0x100:x} <work>")])

    def test_start(self):
        self.copying(None, start=["s3_ram_start", "s3_sram0_load", "work"])
        self.copying("work is at", start=["work", "s3_ram_start", "s3_sram0_load"])
        self.copying("work is at", start=["s3_ram_start", "work", "s3_sram0_load"])
        self.copying("nothing copies SRAM0", start=["s3_ram_start"])
        self.copying("nothing copies SRAM0", moved={"s3_sram0_load": None}, start=["s3_ram_start"])

    def test_ways_that_cannot_be_followed_before_the_copy(self):
        nowhere = TEXT + 0x500
        ways = {("callx8", "a8"): "calls through a pointer", ("jx", "a8"): "jumps through a register",
                ("call8", f"{nowhere:x} <gone>"): f"goes to 0x{nowhere:08X}, where no function starts"}
        order = ["s3_ram_start", "s3_sram0_load", "after"]
        for way, says in ways.items():
            with self.subTest(way=way[0]):
                self.copying(f"s3_sram0_load: {says}", s3_sram0_load=[way])
                # In what only the way to the copy reaches.
                self.copying(f"deeper: {says}", moved={"deeper": TEXT + 0x300}, deeper=[way],
                             s3_sram0_load=[("call8", f"{TEXT + 0x300:x} <deeper>")])
                self.copying(f"_start: {says}", start=[way, *order])
                # Behind the copy the start may do as it likes.
                self.copying(None, start=[*order, way])
                # Said once, though both passes see it.
                found = self.copying(f"s3_fault: {says}", s3_fault=[way])
                self.assertEqual(len([line for line in found if says in line]), 1, found)
        # The caches are on: the copy reads flash.
        self.copying(None, [IROM], s3_sram0_load=[l32r("a2", 1)])
        self.copying("s3_sram0_load: no size", elf=dict(sizes={"s3_sram0_load": 0}))

    def test_another_firmware(self):
        """The decision may lie in flash. What it calls is checked as the rest."""
        way = ["s3_guest_decide", "s3_ram_start", "s3_sram0_load"]
        at = {"s3_guest_decide": FAR, "guest_jump": FAR + 0x40}
        jump = ("call8", f"{FAR + 0x40:x} <guest_jump>")
        self.copying(None, moved=at, start=way, s3_guest_decide=[jump])
        self.copying("work is at", moved=at, start=way,
                     s3_guest_decide=[jump, ("call8", f"{SRAM + 0x100:x} <work>")])
        self.copying("other is at", moved={**at, "other": FAR + 0x80}, start=way,
                     s3_guest_decide=[("call8", f"{FAR + 0x80:x} <other>")])
        self.copying("s3_guest_decide is at", moved={"s3_guest_decide": SRAM + 0x180}, start=way)

    def test_the_shape_of_the_start(self):
        order = ["s3_ram_start", "s3_sram0_load"]
        probe = [l32r("a8", 1), ("callx8", "a8")]
        # Behind the copy: an address in flash, as the start ends with one, and
        # a constant outside the resident code.
        self.copying(None, [IROM], start=[*order, *probe])
        self.copying(None, start=[*order, ("l32r", f"a2, {IROM + 0x200:08x}")])
        # Before the copy nothing in flash is in the window.
        self.copying(f"_start: goes to 0x{IROM:08X}, where no function starts", [IROM],
                     start=["s3_ram_start", *probe, "s3_sram0_load"])
        self.copying(f"probe is at 0x{FAR:08X}, not in the window", [FAR], moved={"probe": FAR},
                     start=["s3_ram_start", *probe, "s3_sram0_load"])

    def test_constants_in_sram0(self):
        self.copying("table is a constant in SRAM0", elf=dict(marks={"table": (SRAM + 0x1C0, 16, 1)}))
        self.copying(f"s3_fault: constant at 0x{SRAM:08X} is in SRAM0",
                     s3_fault=[("l32r", f"a2, {SRAM:08x} <x>")])
        # A function there reads its own.
        self.copying(None, work=[("l32r", f"a2, {SRAM:08x} <x>")])

    def test_without_a_plan(self):
        few = {"helper": AT["helper"]}
        self.wrong(None, elf=dict(functions=few, table=None), planned=False)


if __name__ == "__main__":
    unittest.main()
