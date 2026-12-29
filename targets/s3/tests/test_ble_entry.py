"""Runs the Bluetooth interrupt's entry in idle.S on a small model of the
CPU: the instructions as the assembler made them, register windows with their
overflow and underflow vectors, loops, levels and the timer. A program that
uses all of it is interrupted once at every one of its instructions, then at
random ones, and must end as if nothing had happened. Its handler destroys
whatever it may.

Needs the Xtensa toolchain, and is skipped without it. The model follows the
Instruction Set Architecture manual; it does not replace a run on the chip.

    python3 targets/s3/tests/test_ble_entry.py
"""
from pathlib import Path
import random
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
S3 = ROOT / "targets/s3"
LINE, TIMER = 23, 15
MASK = 0xffffffff
RAISED = 0x60000000  # The model's interrupt: a store takes it back.

PROGRAM = r"""
    .section .text.program,"ax"
    .align 4
    .global program
program:                        /* The result in a2. */
    entry a1, 64
    movi a10, 13
    movi a11, 7
    call8 deep
    mov a2, a10
    movi a10, 10
    mov a11, a2
    call8 deep
    add a2, a2, a10
    /* The wait: until the timer, whatever else wakes it. */
    movi a4, 0
again:
    rsr.ccount a5
    addi a10, a5, 100
    call8 s3_idle_until
    add a4, a4, a10
    beqz a10, again
    add a2, a2, a4
    rsr.ps a5
    extui a5, a5, 0, 4
    add a2, a2, a5              /* The level that the caller had. */
    retw

/* deep(n, x): calls itself in all three ways and keeps values over each. */
    .align 4
deep:
    entry a1, 64
    beqz a2, 9f
    s32i a3, a1, 0
    addi a4, a2, 1
    ssl a4
    sll a5, a3
    movi a6, 3
    bbci a3, 0, 5f              /* Runs into the loop's end without the loop. */
    loop a6, 1f
    add a5, a5, a4
5:  addx2 a5, a5, a3
1:  addi a2, a2, -1
    bbci a2, 0, 2f
    bbci a2, 1, 3f
    mov a6, a2
    mov a7, a5
    mov a3, a5
    call4 deep
    add a5, a3, a6
    j 4f
2:  mov a10, a2
    mov a11, a5
    movi a7, 77
    call8 deep
    add a5, a5, a10
    add a5, a5, a7
    j 4f
3:  mov a14, a2
    mov a15, a5
    movi a8, 88
    movi a11, 99
    call12 deep
    add a5, a5, a14
    add a5, a5, a8
    add a5, a5, a11
4:  l32i a4, a1, 0
    add a2, a5, a4
    retw
9:  mov a2, a3
    retw

    .global s3_ble_interrupt
    .align 4
s3_ble_interrupt:
    entry a1, 64
    movi a10, 8
    movi a11, 4                 /* Even: skips the loop at once. */
    call8 deep
    movi a2, answer
    s32i a10, a2, 0
    movi a2, count
    l32i a3, a2, 0
    addi a3, a3, 1
    s32i a3, a2, 0
    movi a2, 0x60000000
    s32i a3, a2, 0
    movi a4, -1
    mov a5, a4
    mov a6, a4
    mov a7, a4
    mov a8, a4
    mov a9, a4
    mov a10, a4
    mov a11, a4
    mov a12, a4
    mov a13, a4
    mov a14, a4
    mov a15, a4
    ssl a4
    retw

    .global s3_fault
    .align 4
s3_fault:
    j s3_fault

    .data
    .align 16
    .global ram_ble, ram_core1, answer, count, stack_top, own_top
ram_core1:
ram_ble: .space 80
    .word own_top
count: .word 0
answer: .word 0
    .align 16
    .space 8192
stack_top:
    .space 64
    .space 2048
own_top:
    .space 64
"""
LAYOUT = """
SECTIONS {
    . = 0x40380000; .text : { *(.idle_vectors) *(.literal*) *(.text*) }
    . = 0x3fc90000; .data : { *(.data*) *(.bss*) }
}
"""


def tool(name):
    name = f"xtensa-esp32s3-elf-{name}"
    pattern = f"esp/tools/tools/xtensa-esp-elf/*/xtensa-esp-elf/bin/{name}"
    return shutil.which(name) or next((str(p) for p in sorted(Path.home().glob(pattern))), None)


def run(*cmd):
    return subprocess.run([str(c) for c in cmd], check=True, capture_output=True, text=True).stdout


class Image:
    """The linked program: decoded instructions, words and names."""

    def __init__(self, tmp, idle):
        (tmp / "idle.S").write_text(idle)
        (tmp / "program.S").write_text(PROGRAM)
        (tmp / "layout.ld").write_text(LAYOUT)
        out = tmp / "entry.elf"
        run(tool("gcc"), "-nostdlib", "-mlongcalls", "-mtext-section-literals", "-DS3_GUARD", "-DS3_BLE_ON=1",
            "-include", S3 / "ble/on.h", f"-I{S3}", "-T", tmp / "layout.ld", "-Wl,-e,program", "-Wl,--no-relax",
            tmp / "idle.S", tmp / "program.S", "-o", out)
        self.code, self.words = {}, {}
        for line in run(tool("objdump"), "-d", "-z", out).splitlines():
            m = re.match(r"^([0-9a-f]+):\t([0-9a-f]+) *\t([a-z0-9.]+)(?:\t([^<]*))?", line)
            if m:
                operands = [x.strip() for x in (m[4] or "").split(",") if x.strip()]
                self.code[int(m[1], 16)] = (len(m[2]) // 2, m[3], operands)
        for section in (".text", ".data"):
            raw = tmp / "raw"
            run(tool("objcopy"), "-O", "binary", "-j", section, out, raw)
            data = raw.read_bytes()
            base = 0x40380000 if section == ".text" else 0x3fc90000
            for at in range(0, len(data) - 3, 4):
                self.words[base + at] = int.from_bytes(data[at:at + 4], "little")
        self.names = {x.split()[2]: int(x.split()[0], 16) for x in run(tool("nm"), out).splitlines()
                      if len(x.split()) == 3}


class Cpu:
    def __init__(self, image, level=2):
        self.image, self.memory = image, dict(image.words)
        self.ar = [0xdead0000 + i for i in range(64)]
        self.wb, self.ws, self.owb, self.callinc = 0, 1, 0, 0
        self.level, self.excm, self.woe = level, 0, 1
        self.special = dict.fromkeys(("sar", "lbeg", "lend", "lcount", "intenable", "ccompare1", "excsave3",
                                      "epc1", "epc3", "eps3", "excsave1"), 0)
        self.special["vecbase"] = image.names["idle_vectors"]
        self.special["intenable"] = 1 << LINE
        self.cycle, self.pending, self.steps, self.taken = 0, 0, 0, 0
        self.answers = set()  # What the handler computed.
        self.pc = image.names["program"]
        # As start.S leaves them, and a way back that ends the run.
        top = image.names["stack_top"]
        self.ar[1] = top - 64
        self.memory[top - 64 - 12] = top
        self.callinc = 2
        self.ar[8], self.ar[9] = 2 << 30 | 0x100, top - 64
        self.end = self.pc & 3 << 30 | 0x100

    def ps(self):
        return self.level | self.excm << 4 | 1 << 5 | self.owb << 8 | self.callinc << 16 | self.woe << 18

    def set_ps(self, v):
        self.level, self.excm, self.owb = v & 15, v >> 4 & 1, v >> 8 & 15
        self.callinc, self.woe = v >> 16 & 3, v >> 18 & 1

    def get(self, r):
        return self.ar[(self.wb * 4 + r) % 64]

    def put(self, r, v):
        self.ar[(self.wb * 4 + r) % 64] = v & MASK

    def live(self, wb):
        return self.ws >> wb % 16 & 1

    def vector(self, offset):
        self.pc = self.special["vecbase"] + offset

    def overflow(self, highest):
        """The window check for registers up to this one."""
        if self.excm or not self.woe:
            return False
        for q in range(1, highest // 4 + 1):
            if self.live(self.wb + q):
                self.owb, self.wb = self.wb, (self.wb + q) % 16
                self.special["epc1"], self.excm = self.pc, 1
                self.vector(0x000 if self.live(self.wb + 1) else 0x080 if self.live(self.wb + 2) else 0x100)
                return True
        return False

    def interrupted(self):
        ready = self.pending << LINE
        if self.special["ccompare1"] and self.cycle >= self.special["ccompare1"]:
            ready |= 1 << TIMER
        self.ready = ready
        if ready & self.special["intenable"] and max(self.level, 3 * self.excm) < 3:
            self.special["epc3"], self.special["eps3"] = self.pc, self.ps()
            self.level, self.excm = 3, 1
            self.vector(0x1c0)
            self.taken += 1
            return True
        return False

    def step(self):
        self.steps += 1
        self.cycle += 1
        self.interrupted()
        length, name, o = self.image.code[self.pc]
        name = name[:-2] if name.endswith(".n") else name
        regs = [int(x[1:]) for x in o if re.fullmatch(r"a\d+", x)]
        if name == "entry":
            regs.append(self.callinc * 4 + regs[0])
        elif name.startswith("callx"):
            regs.append(int(name[5:]))
        elif name.startswith("call"):
            regs.append(int(name[4:]))
        if regs and self.overflow(max(regs)):
            return
        after = self.pc + length
        value = [self.get(int(x[1:])) if re.fullmatch(r"a\d+", x) else int(x, 0) if re.fullmatch(r"-?(0x)?[0-9a-f]+", x)
                 and not re.fullmatch(r"[0-9a-f]{8}", x) else int(x, 16) if re.fullmatch(r"[0-9a-f]{8}", x) else x for x in o]
        to = regs[0] if regs else None
        if name in ("mov", "movi"):
            self.put(to, value[1])
        elif name == "l32r":
            self.put(to, self.memory[value[1]])
        elif name in ("l32i", "l32e"):
            self.put(to, self.memory.get(value[1] + value[2] & MASK, 0xbadbad))
        elif name in ("s32i", "s32e"):
            at = value[1] + value[2] & MASK
            if at == RAISED:
                self.pending = 0
            self.memory[at] = value[0]
            if at == self.image.names["answer"]:
                self.answers.add(value[0])
        elif name in ("add", "addi", "addmi"):
            self.put(to, value[1] + value[2])
        elif name == "addx2":
            self.put(to, 2 * value[1] + value[2])
        elif name == "sub":
            self.put(to, value[1] - value[2])
        elif name in ("and", "or", "xor"):
            self.put(to, {"and": value[1] & value[2], "or": value[1] | value[2], "xor": value[1] ^ value[2]}[name])
        elif name == "slli":
            self.put(to, value[1] << value[2])
        elif name == "extui":
            self.put(to, value[1] >> value[2] & (1 << value[3]) - 1)
        elif name == "ssl":
            self.special["sar"] = 32 - (value[0] & 31)
        elif name == "sll":
            self.put(to, value[1] << 32 - self.special["sar"])
        elif name == "beqz":
            after = value[1] if value[0] == 0 else after
        elif name == "bbci":
            after = value[2] if not value[0] >> value[1] & 1 else after
        elif name == "blti":
            after = value[2] if (value[0] ^ 1 << 31) - (1 << 31) < value[1] else after
        elif name == "j":
            after = value[0]
        elif name == "loop":
            self.special.update(lbeg=after, lend=value[1], lcount=value[0] - 1 & MASK)
        elif name.startswith("call"):
            n = regs[-1]
            self.callinc = n // 4
            self.put(n, n // 4 << 30 | after & 0x3fffffff)
            after = value[0]
        elif name == "entry":
            sp = value[0] - value[1]
            self.wb = (self.wb + self.callinc) % 16
            self.put(to, sp)
            self.ws |= 1 << self.wb
        elif name == "retw":
            back = self.get(0)
            n = back >> 30
            assert n, "a return without a window"
            if not self.live(self.wb - n):
                self.owb, self.special["epc1"], self.excm = self.wb, self.pc, 1
                self.wb = (self.wb - n) % 16
                self.vector((0, 0x040, 0x0c0, 0x140)[n])
                return
            self.ws &= ~(1 << self.wb)
            self.wb = (self.wb - n) % 16
            after = self.pc & 3 << 30 | back & 0x3fffffff
        elif name in ("rfwo", "rfwu"):
            self.ws = self.ws & ~(1 << self.wb) if name == "rfwo" else self.ws | 1 << self.wb
            self.wb, self.excm, after = self.owb, 0, self.special["epc1"]
        elif name == "rotw":
            self.wb = (self.wb + value[0]) % 16
        elif name == "rfi":
            assert value[0] == 3
            self.set_ps(self.special["eps3"])
            after = self.special["epc3"]
        elif name == "rsil":
            old = self.ps()
            self.level = value[1]
            self.put(to, old)
        elif name == "waiti":
            self.level = value[0]
            self.pc = after
            for _ in range(1000):  # The next step takes it.
                if self.interrupted():
                    return
                self.cycle += 1
            raise AssertionError("asleep for ever")
        elif name.startswith("rsr."):
            which = name[4:]
            self.put(to, self.ps() if which == "ps" else self.cycle if which == "ccount" else
                     self.ready if which == "interrupt" else self.special[which])
        elif name.startswith("wsr."):
            self.set_ps(value[0]) if name == "wsr.ps" else self.special.__setitem__(name[4:], value[0])
        elif name not in ("rsync", "isync", "nop", "memw"):
            raise AssertionError(f"0x{self.pc:08x}: {name} {o} is not in the model")
        if after == self.special["lend"] and self.special["lcount"] and not self.excm:
            self.special["lcount"] -= 1
            after = self.special["lbeg"]
        self.pc = after

    def finish(self, when=()):
        """Runs to the end, with an interrupt raised before each of these steps."""
        when = set(when)
        while self.pc != self.end:
            if self.steps in when:
                self.pending = 1
            self.step()
            assert self.steps < 200000, "never ends"
        assert self.ws == 1 and self.wb == 0, "windows left"
        assert self.level == 2 and self.special["intenable"] == 1 << LINE, "level or lines left"
        return self.ar[10]


def survives(image):
    plain = Cpu(image)
    want = plain.finish()
    length = plain.steps
    assert plain.taken == 1, "the timer alone"
    seen, answers = 0, set()
    for at in range(length):
        cpu = Cpu(image)
        got = cpu.finish([at])
        assert got == want, f"interrupted at step {at}: 0x{got:08x}, not 0x{want:08x}"
        seen += cpu.memory[image.names["count"]]
        answers |= cpu.answers
    random.seed(8)
    for turn in range(40):
        cpu = Cpu(image)
        got = cpu.finish(random.sample(range(length * 4), 60))
        assert got == want, f"random {turn}: 0x{got:08x}, not 0x{want:08x}"
        seen += cpu.memory[image.names["count"]]
        answers |= cpu.answers
    assert len(answers) == 1, "the handler itself went wrong"
    assert seen > length // 2, "hardly any interrupt came"
    return length, seen


BROKEN = [
    ("one round of the spill less", "    and a12, a12, a12\n    rotw 3\n    and a12, a12, a12\n    rotw 4\n",
     "    rotw 3\n    rotw 4\n"),
    ("no spill", "    and a12, a12, a12\n", ""),
    ("the old stack left first", "    wsr.ps a2\n    rsync\n    /* Every older", "    l32i a1, a0, 80\n    wsr.ps a2\n    rsync\n    /* Every older"),
    ("LCOUNT left on", "    wsr.lcount a2               /* The handler", "    /* The handler"),
    ("SAR lost", "1:  l32i a2, a0, 64\n    wsr.sar a2\n", "1:\n"),
    ("a register lost", "    l32i a11, a0, 44\n", ""),
    ("the loop's count lost", "    l32i a2, a0, 76\n    wsr.lcount a2\n", ""),
    ("the timer forgotten", "    s32i a3, a0, 8\n    slli", "    slli"),
    ("interrupts let in before waiti", "    rsil a8, 5\n", "    rsr.ps a8\n"),
    ("the caller's level lost", "    wsr.ps a8\n", ""),
]


def main():
    if not tool("gcc"):
        print("skipped, no Xtensa toolchain")
        return
    idle = (S3 / "idle.S").read_text()
    with tempfile.TemporaryDirectory() as tmp:
        length, seen = survives(Image(Path(tmp), idle))
        print(f"{length} instructions, {seen} interrupts: nothing of the interrupted code is lost")
        for what, old, new in BROKEN:
            assert old in idle, what
            try:
                survives(Image(Path(tmp), idle.replace(old, new)))
            except (AssertionError, KeyError):
                continue
            raise SystemExit(f"not caught: {what}")
    print(f"{len(BROKEN)} broken copies are caught")


if __name__ == "__main__":
    sys.exit(main())
