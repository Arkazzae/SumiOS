"""send_s3.S as it was assembled, in a model of the few instructions it has: the
picture that the two CPUs turn between them comes out as gfx_transpose would have
turned it, nothing beside it is written, and the copy takes 0.02 ms of CPU0's time.
The model counts one cycle an instruction, and one more where a vector register is
used right after its load. Needs the cross compiler."""
import random
import re
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOL = "xtensa-esp32s3-elf-"
LINE = re.compile(r"^\s*([0-9a-f]+):\t[0-9a-f]+ *\t([a-z0-9.]+)(?:\t(.*))?$")
WIDTH, ROWS, SPLIT, HIGH, LOW = 240, 136, 160, 15, 2  # as send.c has them


def listing(elf, name):
    out = subprocess.run([TOOL + "objdump", "-d", f"--disassemble={name}", str(elf)], capture_output=True, text=True,
                         check=True).stdout
    body = out[out.index(f"<{name}>:"):]
    code = [(int(m[1], 16), m[2], [o.strip() for o in (m[3] or "").split(",")])
            for m in map(LINE.match, body.splitlines()) if m]
    return code


def word(elf, at):
    out = subprocess.run([TOOL + "objdump", "-s", f"--start-address={at}", f"--stop-address={at + 4}", str(elf)],
                         capture_output=True, text=True, check=True).stdout.splitlines()[-1].split()[1]
    return int.from_bytes(bytes.fromhex(out), "little")


def run(elf, code, memory, *arguments):
    """Calls it and returns the cycles. memory is {address: 16-bit word}."""
    a = [0] * 16
    a[2:2 + len(arguments)] = arguments
    q, fresh, cycles, i, loop = [[0] * 8 for _ in range(8)], None, 0, 0, None
    where = {at: i for i, (at, _, _) in enumerate(code)}
    r = lambda name: int(name[1:])
    while True:
        at, op, o = code[i]
        if loop and at == loop[1]:
            loop[2] -= 1
            if loop[2]:
                i = loop[0]
                at, op, o = code[i]
            else:
                loop = None
        op = op.removesuffix(".n")
        cycles += 1 + (fresh in o[1 if op.startswith("ee.vld") else 0:])
        fresh, i = None, i + 1
        if op.startswith(("ee.vld.128", "ee.vst.128")):
            base = a[r(o[1])]
            place = base & ~15
            assert base == place, f"{op} at 0x{at:x} from 0x{base:x}"
            if "vld" in op:
                q[r(o[0])] = [memory[place + 2 * k] for k in range(8)]
                fresh = o[0]
            else:
                for k in range(8):
                    assert place + 2 * k in memory, f"a store beside the buffers: 0x{place:x}"
                    memory[place + 2 * k] = q[r(o[0])][k]
            a[r(o[1])] = (base + (a[r(o[2])] if op.endswith("xp") else int(o[2], 0))) & 0xFFFFFFFF
        elif op == "ee.vzip.16":
            low, high = q[r(o[0])], q[r(o[1])]
            both = [v for pair in zip(low, high) for v in pair]
            q[r(o[0])], q[r(o[1])] = both[:8], both[8:]
        elif op in ("entry", "nop"):
            pass
        elif op == "retw":
            return cycles
        elif op == "mov":
            a[r(o[0])] = a[r(o[1])]
        elif op == "movi":
            a[r(o[0])] = int(o[1], 0) & 0xFFFFFFFF
        elif op == "l32r":
            a[r(o[0])] = word(elf, int(o[1].split()[0], 16))
        elif op == "or" and o[1] == o[2]:  # a mov that is not short
            a[r(o[0])] = a[r(o[1])]
        elif op in ("addi", "add", "srli", "slli"):
            x = a[r(o[1])]
            y = a[r(o[2])] if o[2][0] == "a" else int(o[2], 0)
            a[r(o[0])] = (x >> y if op == "srli" else x << y if op == "slli" else x + y) & 0xFFFFFFFF
        elif op == "loop":
            loop = [i, int(o[1].split()[0], 16), a[r(o[0])]]
        elif op in ("beqz", "bnez"):
            if (a[r(o[0])] == 0) == (op == "beqz"):
                i = where[int(o[1].split()[0], 16)]
        else:
            sys.exit(f"0x{at:x}: the model does not know {op}")


def main():
    with tempfile.TemporaryDirectory() as folder:
        elf = Path(folder) / "send.elf"
        # Its entry names the system's symbols. Nothing here runs it.
        names = ("idle_vectors", "ram_core1", "ram_core1_end", "s3_send_core1")
        subprocess.run([TOOL + "gcc", "-nostdlib", "-mtext-section-literals", "-mlongcalls", "-I", str(HERE.parent),
                        "-Wl,-e,s3_send_entry,-Ttext=0x40380000", *(f"-Wl,--defsym={n}=0x3fce0000" for n in names),
                        "-o", str(elf), str(HERE.parent / "send_s3.S")], check=True)
        copy, turn = listing(elf, "s3_send_copy"), listing(elf, "s3_send_turn")
        random.seed(1)
        frame = [random.randrange(65536) for _ in range(WIDTH * ROWS)]
        memory = {0x3FC90000 + 2 * i: v for i, v in enumerate(frame)}
        at, row, copied, pieces = 0x3FCD0000, 0, 0, []
        for blocks in (HIGH, LOW):
            pieces.append((at, blocks))
            memory.update({at + 2 * i: 0 for i in range(blocks * 8 * (WIDTH - SPLIT))})
            copied += run(elf, copy, memory, 0x3FC90000 + 2 * (row * WIDTH + SPLIT), at, blocks * 8, WIDTH - SPLIT)
            at += blocks * 8 * 2 * (WIDTH - SPLIT) + 0x100
            row += blocks * 8
        strip = 0x3FC88000
        turned = [0, 0]
        for x in range(0, WIDTH, 16):
            memory.update({strip + 2 * i: 0 for i in range(16 * ROWS)})
            if x < SPLIT:
                turned[0] += run(elf, turn, memory, 0x3FC90000 + 2 * x, 16, strip, WIDTH * 2, ROWS // 8)
            else:
                out = strip
                for place, blocks in pieces:
                    turned[1] += run(elf, turn, memory, place + 2 * (x - SPLIT), 16, out, 2 * (WIDTH - SPLIT), blocks)
                    out += blocks * 16
            for column in range(16):
                got = [memory[strip + 2 * (column * ROWS + y)] for y in range(ROWS)]
                if got != [frame[y * WIDTH + x + column] for y in range(ROWS)]:
                    sys.exit(f"column {x + column} is another one")
        strips = turned[0] * 16 // SPLIT, turned[1] * 16 // (WIDTH - SPLIT)
        print(f"the copy: {copied} cycles. A strip: {strips[0]} on CPU0, {strips[1]} on CPU1")
        # The copy is made while a strip is on the wire, 0.87 ms.
        if copied > 5000 or max(strips) > 1200:
            sys.exit("the picture takes longer than it should")


if __name__ == "__main__":
    main()
