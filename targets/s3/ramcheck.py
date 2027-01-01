"""Check a linked image that runs from flash: what runs while the caches are
off, on the way to a restart and while the CPU clock is switched lies in
internal RAM and names no address in flash. Run by the build (sources.sh).

Resident code lies in the window or in SRAM0. SRAM0 is empty until the start
has copied it, so what runs before that, the vectors and the way to a restart
must lie in the window. It is read by whole words only, so it holds no
constant.

The roots are the functions named below, the interrupt vectors and every
function that turns a cache off, which the check finds by itself. All of
such a function counts, not only the part between off and on.

Each function is read along its branches. Between a jump and the next label
lies filler, which a listing from start to end takes for instructions.

The switch of the flash's speed runs from RAM too, but is linked in flash: the
start copies one piece of code to its stack (flash_speed.c). Every way and
constant in that piece has to stay inside it, or lead to the ROM by a constant.
The function that copies it must not call into the piece where it is linked.

The start also has to turn on both coprocessors before its first call. The
emulator runs a vector instruction without that, the chip faults.

With Bluetooth in the image one interrupt handler runs from flash. Then every
function that turns a cache off has to go to interrupt level 5 first, and the
handler must have no instruction whose registers idle.S does not keep.

With a closed radio driver in the image CPU1 runs from flash. Then every such
function has to call vx_hold first, and vx_release after (vendor/across.h).
CPU1's vectors, and all of vendor/ that vendor/ram.list keeps in internal RAM,
must not reach flash either: CPU1 stands there while the caches are off.

Where CPU1 sends the pictures of a large app (send.c), its caches are shut and
CPU0 may erase the flash meanwhile. So nothing that it reaches may lie there."""
import argparse
import bisect
import re
import struct
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import xtensa_elf

OBJDUMP = "xtensa-esp32s3-elf-objdump"
WINDOW = (0x40380000, 0x40390000)  # ram.ld's resident code window.
SRAM0 = (0x40374000, 0x40378000)  # Resident code too, of an image with a RAM plan.
DATA = (0x3FC88000, 0x3FD00000)
ROM = (0x40000000, 0x40060000)
FLASH = ((0x3C000000, 0x3E000000), (0x42000000, 0x44000000))
ROOTS = ("s3_ram_start", "s3_clock_switch", "s3_fault_stop", "s3_fault_record", "s3_fault")
# boot/mapped.ld's bounds of the piece that is copied, its entry, and who copies it.
PIECE, MOVED, MOVER = ("flash_moved", "flash_moved_end"), "s3_flash_speed_switch", "switch_moved"
# What must not lie in SRAM0, and what it reaches: the way to the copy, which
# the check also reads from _start, and the way to a restart.
LOAD, START = "s3_sram0_load", "_start"
EARLY = ("s3_ram_start", LOAD, "s3_fault_stop", "s3_fault_record", "s3_fault")
# The start of another firmware (guest/enter.c) runs before the copy too, with the
# caches as the loader left them, so it may lie in flash. The last does not return.
GUEST, GONE = {"s3_guest_decide", "guest_next"}, "guest_jump"
# boot/sram0.ld's. The copy takes these addresses and calls neither.
BOUNDS = ("sram0_start", "sram0_end")
# boot/rom.ld: a function that names one of these turns a cache off.
OFF = {0x4000186C: "disable_i", 0x40001884: "disable_d"}
VECTORS, VECTOR, VECTORS_SIZE = "idle_vectors", 0x40, 0x400  # idle.S
TABLE = "s3_ram_buffers"
COPROCESSORS = 1 << 0 | 1 << 3  # The FPU and the vector unit, start.S.
# idle.S's way to the handler, and that handler.
ENTRY, HANDLER = "ble_interrupt", "s3_ble_interrupt"
# The start alone calls these: every interrupt is masked and CPU1 is in reset.
UNINTERRUPTED = ("s3_ram_start", "s3_flash_speed_switch", "s3_flash_speed_round")
TASK_ONLY = {"s3_ble_line", "s3_ble_cover"}  # a text for the log, and a picture
UNKEPT = re.compile(r"(ee\.|[a-z]+\.s$|lsi|ssi|lsx|ssx|wfr|rfr|u?mul[as]?\.|ld(inc|dec))")
# CPU1 with a closed radio driver: its start, where it stands, its vectors
# (vendor/port_s3.S), and the calls around a change of the flash.
DRIVER, STAND, VECTORS_1, HOLD, RELEASE = "vp_start", "vx_stand", "vp_vectors", "vx_hold", "vx_release"
# CPU1 while it sends pictures: who asks for it, and what runs there (send.c).
SEND, SENDER = "s3_send", ("s3_send_entry", "s3_send_core1")
# The functions of vendor/ go by these names. Four of them call through a
# pointer, by design: the driver's start, an interrupt's handler, a task's
# function, and the heap for the memory of a task that has ended. Those run
# from flash. CPU1 never stands below them.
OF_VENDOR, POINTS = ("vk_", "vp_", "vx_"), {"vp_main", "vp_dispatch", "vk_task_main", "forget"}
OBJECT, FUNCTION = 1, 2
TABLE_LIMIT = 1024
LINE = re.compile(r"^([0-9a-f]+):\t([0-9a-f]+) *\t([a-z0-9.]+)(?:\t(.*))?$")
LABEL = re.compile("[0-9a-f]{8}")
# Kinds of problem. An address in flash is all right while the caches are on,
# a way that cannot be followed never is.
FLASHED, LOST = "flash", "lost"
END = re.compile(r"(j|jx|retw?(\.n)?|rf[a-z]+|ill(\.n)?)$")  # Nothing runs into what follows.
BRANCH = re.compile("j$|b|loop")
STORE = re.compile(r"(s8i|s16i|s32i|s32ri|s32e|ssi|wsr|wur)(\.|$)")  # Reads its first operand.
CALL = re.compile("callx?([048]|12)$")
REGISTER = re.compile("a([0-9]|1[0-5])$")


def within(at, span):
    return span[0] <= at < span[1]


def instructions(listing):
    """{address: (length, mnemonic, operands)} of objdump -d."""
    found = (LINE.match(line.rstrip()) for line in listing.splitlines())
    return {int(m[1], 16): (len(m[2]) // 2, m[3], [o.strip() for o in (m[4] or "").split("<")[0].split(",")])
            for m in found if m}


def written(mnemonic, operands):
    """Whether the instruction may write its first operand, a register."""
    return bool(REGISTER.match(operands[0]) and not (STORE.match(mnemonic) or BRANCH.match(mnemonic) or
                                                     mnemonic.startswith("call")))


def follow(start, end, disassemble, entries=()):
    """The instructions that a function can reach, as (address, mnemonic,
    operands) in order, and what could not be read, as (address, text). entries
    are more places where the code is entered."""
    read, reached, owner, wrong = {}, set(), {}, []
    labels = [start, *entries]
    while labels:
        at, after = labels.pop(), ""
        while at not in reached:
            if at >= end:
                # A call that does not return may be the last instruction.
                if not after.startswith("call"):
                    wrong.append((end, f"runs over its end at 0x{end:08X}"))
                break
            if at not in read:
                read.update(instructions(disassemble(at, end)))
            length, mnemonic, operands = read.get(at, (1, ".byte", []))
            if mnemonic.startswith(".") or at + length > end:
                wrong.append((at, f"cannot be read at 0x{at:08X}"))
                break
            if any(owner.setdefault(b, at) != at for b in range(at, at + length)):
                wrong.append((at, f"reads in two ways at 0x{at:08X}"))
                break
            reached.add(at)
            if BRANCH.match(mnemonic) and LABEL.fullmatch(operands[-1]):
                label = int(operands[-1], 16)
                if within(label, (start, end)):
                    labels.append(label)
            if END.match(mnemonic):
                break
            at, after = at + length, mnemonic
    return [(at, *read[at][1:]) for at in sorted(reached)], wrong


def resident(at, size=1):
    """Whether all of this lies in one place for resident code."""
    return any(within(at, span) and within(at + max(size, 1) - 1, span) for span in (WINDOW, SRAM0))


def whole(f, disassemble, data):
    """The instructions of a function with the cases of its switches. Such a
    jump takes its way from a table among the constants, which is read from its
    start as long as its words lie in the function. A way that does not fit to
    the rest of the reading leaves the cases out."""
    start, end = f.value, f.value + f.size
    body, known = follow(start, end, disassemble)[0], set()
    while any(mnemonic == "jx" for _, mnemonic, _ in body):
        ways = set()
        for _, mnemonic, operands in body:
            at = data(int(operands[1], 16), True) if mnemonic == "l32r" else None
            while at is not None and at % 4 == 0 and within(data(at) or 0, (start, end)):
                ways.add(data(at))
                at += 4
        if ways <= known:
            break
        known |= ways
        more, unread = follow(start, end, disassemble, sorted(known))
        if unread:
            break
        body = more
    return body


def switching(program, functions, objects, word, disassemble):
    """The functions that turn a cache off, and what is wrong. Its address is
    too far for a call, so code gets it with l32r. The bytes are searched, not
    a listing, in which filler can swallow the start of an instruction. Three
    bytes that would read as such an l32r count, unless the function's own
    reading has them inside another instruction, or they lie outside any
    function in a constant that is an address of the program itself."""
    found, wrong, read = {}, [], {}
    starts = sorted(functions)
    literals, code = {}, []
    for s in program.sections:
        if not (s.flags & 2 and s.kind == xtensa_elf.PROGBITS):
            continue
        content = program.contents(s)
        if s.flags & 4:
            code.append((s.address, content))
            for at in range(-s.address % 4, len(content) - 3, 4):
                name = OFF.get(struct.unpack_from("<I", content, at)[0])
                if name:
                    literals[s.address + at] = name
            continue
        # A pointer in a table would be a way that nothing here follows. A
        # large object is not a table: a test carries a whole image of code.
        for o in objects:
            if o.size > TABLE_LIMIT or not (s.address <= o.value and o.value + o.size <= s.address + s.size):
                continue
            for at in range(o.value + 3 & ~3, o.value + o.size - 3, 4):
                name = OFF.get(word(at))
                if name:
                    wrong.append(f"{o.name} holds the address of {name}, a way that cannot be followed")

    def data(at, anywhere=False):
        """The word there, unless it is code."""
        code_there = any(s.flags & 4 and s.address <= at < s.address + s.size for s in program.sections)
        return None if code_there and not anywhere else word(at)

    def constant(address, content, i):
        """Whether the three bytes lie in one word of a pool of constants."""
        first = i - (address + i) % 4
        if first < 0 or i + 3 > first + 4 or first + 4 > len(content):
            return False
        value = struct.unpack_from("<I", content, first)[0]
        return any(s.flags & 2 and s.address <= value < s.address + s.size for s in program.sections)

    for address, content in code:
        for i in range(len(content) - 2):
            if content[i] & 15 != 1:
                continue
            at = address + i
            name = literals.get((at + 3 & ~3) - ((0x10000 - content[i + 1] - (content[i + 2] << 8)) << 2))
            if name:
                k = bisect.bisect_right(starts, at) - 1
                f = functions[starts[k]] if k >= 0 else None
                if not (f and at < f.value + f.size):
                    if not constant(address, content, i):
                        wrong.append(f"0x{at:08X} turns a cache off ({name}) outside any function")
                    continue
                if f.value not in read:
                    read[f.value] = whole(f, disassemble, data)
                # The instructions are three bytes long, or two with .n.
                if not any(a < at < a + (2 if mnemonic.endswith(".n") else 3) for a, mnemonic, _ in read[f.value]):
                    found[f.value] = f
    return [found[at] for at in sorted(found)], wrong


def coprocessors(elf, disassemble):
    """What is wrong in the start. Its constants lie in front of it."""
    start = next((s.value for s in xtensa_elf.Elf(elf).symbols() if s.name == "_start"), None)
    if start is None:
        return ["_start is not linked"]
    held = {}
    for _, (_, mnemonic, operands) in sorted(instructions(disassemble(start, start + 128)).items()):
        if mnemonic in ("movi", "movi.n"):
            held[operands[0]] = int(operands[1], 0)
        elif mnemonic == "wsr.cpenable" and held.get(operands[0]) == COPROCESSORS:
            return []
        elif mnemonic == "wsr.cpenable" or mnemonic.startswith("call"):
            break
    return [f"the start does not set CPENABLE to {COPROCESSORS} before its first call"]


def check(elf, disassemble, planned=True, alone=False):
    """What is wrong, as lines. elf is the image's bytes, disassemble(start, stop)
    gives objdump's listing of that part, decoded from start. An image without
    a RAM plan has no table and need not link every named root. alone is the
    link of vendor/ by itself, with nothing of the system."""
    program = xtensa_elf.Elf(elf)
    symbols = list(program.symbols())
    functions, named = {}, {}
    for s in symbols:
        named.setdefault(s.name, s)
        if s.kind == FUNCTION:
            functions.setdefault(s.value, s)

    def word(at):
        for s in program.sections:
            if s.kind == xtensa_elf.PROGBITS and s.flags & 2 and s.address <= at <= s.address + s.size - 4:
                return struct.unpack_from("<I", program.contents(s), at - s.address)[0]
        return None

    handler = named.get(HANDLER)
    # Its functions and labels all lie in one piece.
    piece = named.get(VECTORS_1) if DRIVER in named else None
    inside = [at for at in functions if piece and piece.value < at < piece.value + piece.size]
    objects = [s for s in symbols if s.kind == OBJECT]
    moved = tuple(named[n].value if n in named else 0 for n in PIECE)
    roots, wrong = switching(program, functions, objects, word, disassemble)
    table = named.get(TABLE)
    if planned:
        if not table:
            wrong.append(f"{TABLE} is not linked")
        elif not (within(table.value, DATA) and within(table.value + table.size - 1, DATA)):
            wrong.append(f"{TABLE} is at 0x{table.value:08X}, not in internal RAM")
    def scan(f):
        """What a function reaches, as (instruction, literal, target), and what
        is wrong with it, as (instruction, kind, text)."""
        wrong, targets = [], []
        handlers = f.name in (VECTORS, VECTORS_1)
        entries = [*range(f.value + VECTOR, f.value + VECTORS_SIZE, VECTOR)] if handlers else []
        entries += inside if f is piece else []
        body, unread = follow(f.value, f.value + f.size, disassemble, entries)
        # A slot that nothing fills holds zeroes.
        wrong += [(at, LOST, f"{f.name} {what}") for at, what in unread
                  if not (handlers and "cannot be read" in what)]
        loaded = {}  # Register: the constant that it holds.
        # A register that something else writes too, maybe further down in a
        # loop. One that a call does not keep is set anew before each call.
        kept = {operands[0] for _, mnemonic, operands in body
                if mnemonic != "l32r" and written(mnemonic, operands) and int(operands[0][1:]) < 8}
        bounds = {named[n].value for n in BOUNDS if n in named} if f.name == LOAD else set()
        for at, mnemonic, operands in body:
            if mnemonic == "l32r":
                literal = int(operands[1], 16)
                value = word(literal)
                loaded[operands[0]] = value
                if value is None or not (within(literal, moved) if within(f.value, moved) else resident(literal, 4)):
                    wrong.append((at, FLASHED, f"{f.name}: constant at 0x{literal:08X} is not in the resident code"))
                    continue
                # A constant of what runs before the copy is not there either.
                targets.append((at, literal, None))
                if f.name == ENTRY and handler and value == handler.value:
                    continue
                if any(within(value, span) for span in FLASH):
                    wrong.append((at, FLASHED, f"{f.name}: loads 0x{value:08X}, an address in flash"))
                elif resident(value) and value in functions and value not in bounds:
                    targets.append((at, None, value))
            elif mnemonic.startswith("callx"):
                value = None if operands[0] in kept else loaded.get(operands[0])
                if value is None and f.name in POINTS:
                    pass
                elif value is None:
                    wrong.append((at, LOST, f"{f.name}: calls through a pointer at 0x{at:08X}"))
                elif not (within(value, ROM) or f.name == ENTRY and handler and value == handler.value):
                    targets.append((at, None, value))
            elif mnemonic.startswith("call") or BRANCH.match(mnemonic) and LABEL.fullmatch(operands[-1]):
                target = int(operands[-1], 16)
                if not (within(target, (f.value, f.value + f.size)) or within(target, ROM)):
                    targets.append((at, None, target))
            elif mnemonic == "jx" and not handlers:  # MOVSP's goes on in the ROM.
                wrong.append((at, LOST, f"{f.name}: jumps through a register at 0x{at:08X}"))
            call = CALL.match(mnemonic)
            if call:  # The callee's registers begin there.
                loaded = {r: value for r, value in loaded.items() if int(r[1:]) < int(call[1])}
            elif mnemonic in ("mov", "mov.n") and operands[1] in loaded:
                loaded[operands[0]] = loaded[operands[1]]
            elif mnemonic != "l32r" and written(mnemonic, operands):
                loaded.pop(operands[0], None)
        return targets, wrong

    def closure(queue, visit):
        """Every function reached from these, each once. visit says whether to read on."""
        seen = set()
        while queue:
            f = queue.pop(0)
            if f.value in seen:
                continue
            seen.add(f.value)
            queue += visit(f)

    def reached(f, targets, problems):
        found = []
        for at, _, target in targets:
            if target is None:
                continue
            if piece and within(target, (piece.value, piece.value + piece.size)):
                found.append(piece)
            elif target in functions:
                found.append(functions[target])
            else:
                problems.append((at, LOST, f"{f.name}: goes to 0x{target:08X}, where no function starts"))
        return found

    queue = []
    for name in ROOTS:
        if name in named:
            queue.append(named[name])
        elif planned:
            wrong.append(f"{name} is not linked")
    if MOVED in named:
        queue.append(named[MOVED])
        if not within(named[MOVED].value, moved):
            wrong.append(f"{MOVED} is at 0x{named[MOVED].value:08X}, not in the piece that is copied")
        mover = named.get(MOVER)
        if not (mover and mover.size):
            wrong.append(f"{MOVER} is not linked")
        else:
            wrong += [f"{MOVER} goes to 0x{target:08X}, into the piece where it is linked"
                      for _, _, target in scan(mover)[0] if target is not None and within(target, moved)]
    elif planned:
        wrong.append(f"{MOVED} is not linked")
    queue += roots
    vectors = named.get(VECTORS)
    if vectors:
        # The handlers: one piece of code, entered at every 64th byte.
        vectors = vectors._replace(size=VECTORS_SIZE)
        queue.append(vectors)
    elif planned:
        wrong.append(f"{VECTORS} is not linked")
    for name in SENDER:
        if name in named:
            queue.append(named[name])
        elif SEND in named:
            wrong.append(f"{name} is not linked")
    if DRIVER in named:
        for name in (VECTORS_1, STAND, HOLD, RELEASE):
            if name in named:
                queue.append(named[name])
            else:
                wrong.append(f"{name} is not linked")
        queue += [f for f in functions.values() if f.name.startswith(OF_VENDOR) and f.size and
                  resident(f.value) and f.value not in inside]
    elif alone:
        wrong.append(f"{DRIVER} is not linked")

    def held(f):
        copied = within(f.value, moved)
        if copied and f.value + f.size > moved[1]:
            wrong.append(f"{f.name} runs over the end of the piece that is copied")
        if not (copied or resident(f.value, f.size)):
            wrong.append(f"{f.name} is at 0x{f.value:08X}, not in the resident code")
            return []
        if not f.size:
            wrong.append(f"{f.name}: no size, so nothing to check")
            return []
        targets, problems = scan(f)
        if copied:  # A distance to anything else changes with the copy.
            problems += [(at, LOST, f"{f.name}: goes to 0x{target:08X}, out of the piece that is copied")
                         for at, _, target in targets if target is not None and not within(target, moved)]
        found = reached(f, targets, problems)
        wrong.extend(text for _, _, text in problems)
        return found

    closure(queue, held)
    if handler:
        wrong += interruptible(roots, functions, word, scan, reached, closure, disassemble)
    if DRIVER in named and HOLD in named and RELEASE in named:
        wrong += parked(roots, named, word, scan, reached, closure, disassemble)
    return wrong + too_early(program, symbols, named, functions, vectors, scan, reached, closure, wrong)


def switches(f, word, disassemble):
    """Where a function turns a cache off."""
    held, found = {}, []
    for at, mnemonic, operands in follow(f.value, f.value + f.size, disassemble)[0]:
        if mnemonic == "l32r":
            held[operands[0]] = word(int(operands[1], 16))
        elif mnemonic.startswith("callx") and held.get(operands[0]) in OFF:
            found.append(at)
    return found


def parked(roots, named, word, scan, reached, closure, disassemble):
    """The functions that turn a cache off while CPU1 may read flash."""
    wrong = []
    for f in roots:
        if f.name in UNINTERRUPTED:  # CPU1 is in reset.
            continue
        held = [at for at, _, target in scan(f)[0] if target == named[HOLD].value]
        for at in switches(f, word, disassemble):
            if not held or min(held) > at:
                wrong.append(f"{f.name} turns a cache off at 0x{at:08X} without {HOLD}")
        below = set()
        closure([f], lambda g: below.add(g.value) or reached(g, scan(g)[0], []))
        if named[RELEASE].value not in below:
            wrong.append(f"{f.name} turns a cache off and never calls {RELEASE}")
    return wrong


def interruptible(roots, functions, word, scan, reached, closure, disassemble):
    """What is wrong with the handler that runs from flash."""
    wrong = []
    for f in roots:
        if f.name in UNINTERRUPTED:
            continue
        body = follow(f.value, f.value + f.size, disassemble)[0]
        # The literal may be loaded early: the call is what counts.
        level = [at for at, mnemonic, operands in body if mnemonic == "rsil" and operands[-1] == "5"]
        for at in switches(f, word, disassemble):
            if not level or min(level) > at:
                wrong.append(f"{f.name} turns a cache off at 0x{at:08X} without holding the interrupt")

    def kept(f):
        for at, mnemonic, _ in follow(f.value, f.value + f.size, disassemble)[0]:
            if UNKEPT.match(mnemonic):
                wrong.append(f"{f.name}: {mnemonic} at 0x{at:08X} loses a register of what it interrupts")
        return reached(f, scan(f)[0], [])

    # It calls through pointers, so all of Bluetooth counts, but for what the task
    # alone calls by name. Called from anything else here, that counts again.
    closure([f for f in functions.values() if f.name.startswith(("ble_", "s3_ble_")) and f.size and
             f.name not in TASK_ONLY], kept)
    return wrong


def too_early(program, symbols, named, functions, vectors, scan, reached, closure, said):
    """What is wrong with SRAM0: a constant in it, or something that runs before
    the copy, the vectors or the way to a restart. A way that cannot be followed
    from there counts too, unless it is among what was said already."""
    wrong = [f"{s.name} is a constant in SRAM0, which is read by whole words only"
             for s in symbols if s.kind == OBJECT and s.size and within(s.value, SRAM0)]
    if not (any(within(at, SRAM0) for at in functions) or
            any(s.size and s.flags & 2 and within(s.address, SRAM0) for s in program.sections)):
        return wrong

    def unfollowed(problems):
        wrong.extend(text for _, kind, text in problems if kind == LOST and text not in said)

    queue = [named[n] for n in EARLY if n in named] + ([vectors] if vectors else [])
    # The start itself, up to the copy.
    start, load = named.get(START), named.get(LOAD)
    calls = []
    if start and start.size and load:
        targets, problems = scan(start)
        # Without that call all of the start counts.
        end = max((at for at, _, target in targets if target == load.value), default=1 << 32)
        calls = [(at, None, target) for at, _, target in targets if target is not None and at <= end]
        reached(start, calls, problems)
        unfollowed([problem for problem in problems if problem[0] <= end])
        calls = [target for _, _, target in calls]
    if not load or load.value not in calls:
        return wrong + [f"{START} does not call {LOAD}: nothing copies SRAM0"]
    queue += [functions[t] for t in calls if t in functions]

    def early(f):
        mapped = any(within(f.value, span) for span in FLASH)
        if mapped and f.name == GONE:
            return []
        if not within(f.value, WINDOW) and not (mapped and f.name in GUEST):
            wrong.append(f"{f.name} is at 0x{f.value:08X}, not in the window: it may run before SRAM0 is copied")
            return []
        if not f.size:
            unfollowed([(f.value, LOST, f"{f.name}: no size, so nothing to check")])
            return []
        targets, problems = scan(f)
        wrong.extend(f"{f.name}: constant at 0x{literal:08X} is in SRAM0, maybe before it is copied"
                     for _, literal, _ in targets if literal is not None and within(literal, SRAM0))
        found = reached(f, targets, problems)
        unfollowed(problems)
        return found

    closure(queue, early)
    return wrong


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--no-plan", action="store_true", help="an image without a RAM plan")
    parser.add_argument("--driver", action="store_true", help="the link of vendor/ by itself")
    parser.add_argument("elf", type=Path)
    args = parser.parse_args()

    def disassemble(start, stop):
        return subprocess.run([OBJDUMP, "-d", f"--start-address={start}", f"--stop-address={stop}",
                               str(args.elf)], check=True, capture_output=True, text=True).stdout

    elf = args.elf.read_bytes()
    wrong = [] if args.driver else coprocessors(elf, disassemble)
    wrong += check(elf, disassemble, not (args.no_plan or args.driver), args.driver)
    for line in wrong:
        print(f"ramcheck: {line}", file=sys.stderr)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
