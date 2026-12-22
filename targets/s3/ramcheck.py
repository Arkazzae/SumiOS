"""Check a linked image that runs from flash: what runs while the caches are
off, on the way to a restart and while the CPU clock is switched lies in
internal RAM and names no address in flash. Run by the build (sources.sh).

The roots are the functions named below, the interrupt vectors and every
function that turns a cache off, which the check finds by itself. All of
such a function counts, not only the part between off and on.

Each function is read along its branches. Between a jump and the next label
lies filler, which a listing from start to end takes for instructions.

The start also has to turn on both coprocessors before its first call. The
emulator runs a vector instruction without that, the chip faults."""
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
CODE = (0x40380000, 0x40390000)  # ram.ld's resident code window.
DATA = (0x3FC88000, 0x3FD00000)
ROM = (0x40000000, 0x40060000)
FLASH = ((0x3C000000, 0x3E000000), (0x42000000, 0x44000000))
ROOTS = ("s3_ram_start", "s3_clock_switch", "s3_fault_stop", "s3_fault_record", "s3_fault")
# boot/rom.ld: a function that names one of these turns a cache off.
OFF = {0x4000186C: "disable_i", 0x40001884: "disable_d"}
VECTORS, VECTOR, VECTORS_SIZE = "idle_vectors", 0x40, 0x400  # idle.S
TABLE = "s3_ram_buffers"
COPROCESSORS = 1 << 0 | 1 << 3  # The FPU and the vector unit, start.S.
OBJECT, FUNCTION = 1, 2
TABLE_LIMIT = 1024
LINE = re.compile(r"^([0-9a-f]+):\t([0-9a-f]+) *\t([a-z0-9.]+)(?:\t(.*))?$")
LABEL = re.compile("[0-9a-f]{8}")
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
    operands) in order, and what could not be read. entries are more places
    where the code is entered."""
    read, reached, owner, wrong = {}, set(), {}, []
    labels = [start, *entries]
    while labels:
        at, after = labels.pop(), ""
        while at not in reached:
            if at >= end:
                # A call that does not return may be the last instruction.
                if not after.startswith("call"):
                    wrong.append(f"runs over its end at 0x{end:08X}")
                break
            if at not in read:
                read.update(instructions(disassemble(at, end)))
            length, mnemonic, operands = read.get(at, (1, ".byte", []))
            if mnemonic.startswith(".") or at + length > end:
                wrong.append(f"cannot be read at 0x{at:08X}")
                break
            if any(owner.setdefault(b, at) != at for b in range(at, at + length)):
                wrong.append(f"reads in two ways at 0x{at:08X}")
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


def switching(program, functions, objects, word, disassemble):
    """The functions that turn a cache off, and what is wrong. Its address is
    too far for a call, so code gets it with l32r. The bytes are searched, not
    a listing, in which filler can swallow the start of an instruction. Three
    bytes that would read as such an l32r count, unless the function's own
    reading has them inside another instruction."""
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
                    wrong.append(f"0x{at:08X} turns a cache off ({name}) outside any function")
                    continue
                if f.value not in read:
                    read[f.value] = follow(f.value, f.value + f.size, disassemble)[0]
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


def check(elf, disassemble, planned=True):
    """What is wrong, as lines. elf is the image's bytes, disassemble(start, stop)
    gives objdump's listing of that part, decoded from start. An image without
    a RAM plan has no table and need not link every named root."""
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

    objects = [s for s in symbols if s.kind == OBJECT]
    roots, wrong = switching(program, functions, objects, word, disassemble)
    table = named.get(TABLE)
    if planned:
        if not table:
            wrong.append(f"{TABLE} is not linked")
        elif not (within(table.value, DATA) and within(table.value + table.size - 1, DATA)):
            wrong.append(f"{TABLE} is at 0x{table.value:08X}, not in internal RAM")
    queue = []
    for name in ROOTS:
        if name in named:
            queue.append(named[name])
        elif planned:
            wrong.append(f"{name} is not linked")
    queue += roots
    vectors = named.get(VECTORS)
    if vectors:
        # The handlers: one piece of code, entered at every 64th byte.
        queue.append(vectors._replace(size=VECTORS_SIZE))
    elif planned:
        wrong.append(f"{VECTORS} is not linked")
    seen = set()
    while queue:
        f = queue.pop(0)
        if f.value in seen:
            continue
        seen.add(f.value)
        if not (within(f.value, CODE) and within(f.value + max(f.size, 1) - 1, CODE)):
            wrong.append(f"{f.name} is at 0x{f.value:08X}, not in the resident code")
            continue
        if not f.size:
            wrong.append(f"{f.name}: no size, so nothing to check")
            continue
        handlers = f.name == VECTORS
        entries = range(f.value + VECTOR, f.value + f.size, VECTOR) if handlers else ()
        body, unread = follow(f.value, f.value + f.size, disassemble, entries)
        # A slot that nothing fills holds zeroes.
        wrong += [f"{f.name} {what}" for what in unread if not (handlers and "cannot be read" in what)]
        loaded = {}  # Register: the constant that it holds.
        targets = []
        # A register that something else writes too, maybe further down in a
        # loop. One that a call does not keep is set anew before each call.
        kept = {operands[0] for _, mnemonic, operands in body
                if mnemonic != "l32r" and written(mnemonic, operands) and int(operands[0][1:]) < 8}
        for at, mnemonic, operands in body:
            if mnemonic == "l32r":
                literal = int(operands[1], 16)
                value = word(literal)
                loaded[operands[0]] = value
                if value is None or not within(literal, CODE):
                    wrong.append(f"{f.name}: constant at 0x{literal:08X} is not in the resident code")
                elif any(within(value, span) for span in FLASH):
                    wrong.append(f"{f.name}: loads 0x{value:08X}, an address in flash")
                elif within(value, CODE) and value in functions:
                    targets.append(value)
            elif mnemonic.startswith("callx"):
                value = None if operands[0] in kept else loaded.get(operands[0])
                if value is None:
                    wrong.append(f"{f.name}: calls through a pointer at 0x{at:08X}")
                elif not within(value, ROM):
                    targets.append(value)
            elif mnemonic.startswith("call") or BRANCH.match(mnemonic) and LABEL.fullmatch(operands[-1]):
                target = int(operands[-1], 16)
                if not (within(target, (f.value, f.value + f.size)) or within(target, ROM)):
                    targets.append(target)
            elif mnemonic == "jx" and not handlers:  # MOVSP's goes on in the ROM.
                wrong.append(f"{f.name}: jumps through a register at 0x{at:08X}")
            call = CALL.match(mnemonic)
            if call:  # The callee's registers begin there.
                loaded = {r: value for r, value in loaded.items() if int(r[1:]) < int(call[1])}
            elif mnemonic in ("mov", "mov.n") and operands[1] in loaded:
                loaded[operands[0]] = loaded[operands[1]]
            elif mnemonic != "l32r" and written(mnemonic, operands):
                loaded.pop(operands[0], None)
        for target in targets:
            if target in functions:
                queue.append(functions[target])
            else:
                wrong.append(f"{f.name}: goes to 0x{target:08X}, where no function starts")
    return wrong


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--no-plan", action="store_true", help="an image without a RAM plan")
    parser.add_argument("elf", type=Path)
    args = parser.parse_args()

    def disassemble(start, stop):
        return subprocess.run([OBJDUMP, "-d", f"--start-address={start}", f"--stop-address={stop}",
                               str(args.elf)], check=True, capture_output=True, text=True).stdout

    elf = args.elf.read_bytes()
    wrong = coprocessors(elf, disassemble) + check(elf, disassemble, not args.no_plan)
    for line in wrong:
        print(f"ramcheck: {line}", file=sys.stderr)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
