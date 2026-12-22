"""Check a linked image with a RAM plan: what runs while s3_ram_start has the
caches off, on the way to its restart and while the CPU clock is switched
lies in internal RAM and names no address in flash. Run by the build
(sources.sh)."""
import argparse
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
TABLE = "s3_ram_buffers"
FUNCTION = 2
LINE = re.compile(r"^([0-9a-f]+):\t[0-9a-f]+ +\t([a-z0-9.]+)(?:\t(.*))?$")


def within(at, span):
    return span[0] <= at < span[1]


def instructions(listing):
    """(address, mnemonic, operands) of each line of objdump -d."""
    found = (LINE.match(line.rstrip()) for line in listing.splitlines())
    return [(int(m[1], 16), m[2], [o.strip() for o in (m[3] or "").split("<")[0].split(",")])
            for m in found if m]


def check(elf, listing):
    """What is wrong, as lines. elf is the image's bytes, listing its .text from objdump."""
    program = xtensa_elf.Elf(elf)
    symbols = list(program.symbols())
    functions, named = {}, {}
    for s in symbols:
        named.setdefault(s.name, s)
        if s.kind == FUNCTION:
            functions.setdefault(s.value, s)
    code = instructions(listing)

    def word(at):
        for s in program.sections:
            if s.kind == xtensa_elf.PROGBITS and s.flags & 2 and s.address <= at <= s.address + s.size - 4:
                return struct.unpack_from("<I", program.contents(s), at - s.address)[0]
        return None

    wrong = []
    table = named.get(TABLE)
    if not table:
        wrong.append(f"{TABLE} is not linked")
    elif not (within(table.value, DATA) and within(table.value + table.size - 1, DATA)):
        wrong.append(f"{TABLE} is at 0x{table.value:08X}, not in internal RAM")
    queue = []
    for name in ROOTS:
        if name in named:
            queue.append(named[name])
        else:
            wrong.append(f"{name} is not linked")
    seen = set()
    while queue:
        f = queue.pop(0)
        if f.value in seen:
            continue
        seen.add(f.value)
        if not (within(f.value, CODE) and within(f.value + max(f.size, 1) - 1, CODE)):
            wrong.append(f"{f.name} is at 0x{f.value:08X}, not in the resident code")
            continue
        body = [i for i in code if f.value <= i[0] < f.value + f.size]
        if not body:
            wrong.append(f"{f.name}: no size or no instructions to check")
        loaded = {}  # Register: the constant last loaded into it.
        targets = []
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
                value = loaded.get(operands[0])
                if value is None:
                    wrong.append(f"{f.name}: calls through a pointer at 0x{at:08X}")
                elif not within(value, ROM):
                    targets.append(value)
            elif mnemonic.startswith("call") or mnemonic == "j":
                target = int(operands[0], 16)
                if not (within(target, (f.value, f.value + f.size)) or within(target, ROM)):
                    targets.append(target)
            elif mnemonic == "jx":
                wrong.append(f"{f.name}: jumps through a register at 0x{at:08X}")
        for target in targets:
            if target in functions:
                queue.append(functions[target])
            else:
                wrong.append(f"{f.name}: goes to 0x{target:08X}, where no function starts")
    return wrong


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    args = parser.parse_args()
    listing = subprocess.run([OBJDUMP, "-d", "-j", ".text", str(args.elf)], check=True,
                             capture_output=True, text=True).stdout
    wrong = check(args.elf.read_bytes(), listing)
    for line in wrong:
        print(f"ramcheck: {line}", file=sys.stderr)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main())
