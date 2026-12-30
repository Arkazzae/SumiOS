"""Runs the task switch of CPU1 (vendor/port_s3.S) in a small model of the CPU and
lets an interrupt come after every instruction where one can.

    . env.sh; python3 targets/s3/tests/vendor_port.py [--mutants]

It also asks CPU1 for its registers (vp_ask) at places all over the run, and has
it stand still for a change of the flash (vendor/across.c): what CPU1 executes from
its answer until it is let go lies in vx_stand and the vectors.

The model reads the disassembly, so it knows the instructions by name. It has the
register windows, the exceptions, the zero-overhead loop, the FPU's registers and
the interrupts of one CPU, and stops at whatever it does not know. It knows nothing
of the pipeline: a missing RSYNC goes unseen. --mutants leaves out one line of the
switch at a time and expects a wrong result."""
from pathlib import Path
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[3]
TOOL = "xtensa-esp32s3-elf-"
M = 0xffffffff
CODE, DATA, SIZE = 0x40378000, 0x3fcb0000, 0x20000
ROUTES, CALL = 0x600c2800, 0x600c0034  # of CPU1's interrupts, and how CPU0 asks it to stand still
SCRIPT = f"""ENTRY(vendor_test_start)
SECTIONS {{
  . = {CODE};
  .text : {{ *(.vendor_vectors) *(.literal .literal.* .text .text.*) }}
  . = {DATA};
  .data : {{ *(.rodata .rodata.* .data .data.*) }}
  .bss (NOLOAD) : {{ *(.bss .bss.* COMMON) }}
}}
"""


class Stop(Exception):
    pass


def signed(v):
    return v - (1 << 32) if v & 0x80000000 else v


class Image:
    def __init__(self, folder, port, vendor=ROOT / "targets/s3/vendor"):
        elf = folder / "port.elf"
        (folder / "port.ld").write_text(SCRIPT)
        v, t = vendor, ROOT / "targets/s3/tests"
        subprocess.run([TOOL + "gcc", "-std=gnu17", "-Os", "-mlongcalls", "-mtext-section-literals", "-Wall",
                        "-Wextra", "-Werror", "-ffreestanding", "-nostdlib", "-ffunction-sections",
                        "-Wl,--wrap=vk_switch", "-I", str(v),
                        "-T", str(folder / "port.ld"), "-o", str(elf), str(port),
                        str(v / "port_s3.c"), str(v.parent / "core1.c"), str(v / "across.c"), str(v / "kernel.c"), str(v / "heap.c"),
                        str(t / "vendor_port_test.c"), str(t / "vendor_port_spoil.S"), "-lgcc", "-lc"], check=True)
        self.elf = elf
        self.symbol, self.size = {}, {}
        for line in subprocess.run([TOOL + "nm", "-S", str(elf)], capture_output=True, text=True,
                                   check=True).stdout.splitlines():
            where, *size, _, name = line.split()
            self.symbol[name] = int(where, 16)
            self.size[name] = int(size[0], 16) if size else 0
        self.text, self.data = bytearray(SIZE), bytearray(SIZE)
        for name, at, to in ((".text", CODE, self.text), (".data", DATA, self.data)):
            out = folder / "section"
            subprocess.run([TOOL + "objcopy", "-O", "binary", "-j", name, str(elf), str(out)], check=True)
            raw = out.read_bytes()
            to[:len(raw)] = raw
        self.line = {}
        self.read([])

    def read(self, options):
        out = subprocess.run([TOOL + "objdump", "-d", *options, str(self.elf)], capture_output=True,
                             text=True, check=True).stdout
        for m in re.finditer(r"^([0-9a-f]+):\t([0-9a-f]+) +\t(\S+)(?:\t(.*))?$", out, re.M):
            operands = re.sub(r"<[^>]*>|\([^)]*\)", "", m[4] or "").replace(" ", "")
            self.line[int(m[1], 16)] = (len(m[2]) // 2, m[3], operands.split(",") if operands else [])

    def at(self, pc):
        """Linear disassembly loses its step at data between functions, so ask again there."""
        if pc not in self.line or self.line[pc][1] in (".byte", "ill"):
            self.read([f"--start-address={pc}", f"--stop-address={pc + 48}"])
        return self.line[pc]


class Cpu:
    def __init__(self, image, seed=0):
        self.image = image
        self.rng = random.Random(seed)
        self.data = bytearray(image.data)
        self.ar = [self.rng.getrandbits(32) for _ in range(64)]
        self.fr = [0.0] * 16
        self.wb = 0
        self.ws = 1
        self.pc = 0
        self.sr = dict.fromkeys(("sar lbeg lend lcount br scompare1 epc1 epc6 depc excsave1 excsave2 exccause excvaddr "
                                 "vecbase intenable cpenable ccompare0 debugcause epc5 eps5 excsave4 excsave5").split(), 0)
        self.fcr = self.fsr = 0
        self.woe, self.um, self.excm, self.level, self.owb, self.inc = 1, 1, 0, 0, 0, 0
        self.cycles = self.rng.getrandbits(32)
        self.soft = self.tick = self.request = False
        self.port = {}
        self.ran = {}
        self.taken = 0
        self.stood = ""

    # Registers and memory
    def a(self, n):
        return self.ar[(self.wb * 4 + n) & 63]

    def set(self, n, v):
        self.ar[(self.wb * 4 + n) & 63] = v & M

    def ps(self):
        return self.woe << 18 | self.inc << 16 | self.owb << 8 | self.um << 5 | self.excm << 4 | self.level

    def set_ps(self, v):
        self.woe, self.inc, self.owb = v >> 18 & 1, v >> 16 & 3, v >> 8 & 15
        self.um, self.excm, self.level = v >> 5 & 1, v >> 4 & 1, v & 15

    def space(self, at, n):
        if at % n:
            raise Stop(f"{n} bytes at {at:#x}, pc {self.pc:#x}")
        if DATA <= at < DATA + SIZE:
            return self.data, at - DATA
        if CODE <= at < CODE + SIZE:
            return self.image.text, at - CODE
        return None, at

    def load(self, at, n=4):
        room, i = self.space(at & M, n)
        if room is None:
            return self.port.get(i, 0)
        return int.from_bytes(room[i:i + n], "little")

    def store(self, at, v, n=4):
        room, i = self.space(at & M, n)
        if room is None:
            if not 0x60000000 <= i < 0x60100000:
                raise Stop(f"write to {i:#x}, pc {self.pc:#x}")
            if i == 0x60000000:
                self.request = False
            self.port[i] = v
        elif room is self.image.text:
            raise Stop(f"write into the code, pc {self.pc:#x}")
        else:
            room[i:i + n] = (v & ((1 << 8 * n) - 1)).to_bytes(n, "little")

    def pending(self):
        still = self.port.get(CALL, 0) & 1 and self.port.get(ROUTES + 4 * 80, 16)
        return self.request | self.tick << 6 | self.soft << 7 | (1 << still if still else 0)

    # Exceptions
    def vector(self, offset):
        self.sr["epc1"] = self.pc
        self.excm = 1
        self.pc = self.sr["vecbase"] + offset

    def user(self, cause):
        self.sr["exccause"] = cause
        self.vector(0x340 if self.um else 0x300)

    def reaches(self, quad):
        """The window check: False after an overflow exception."""
        if self.excm or not self.woe:
            return True
        for n in range(1, quad + 1):
            if self.ws >> ((self.wb + n) & 15) & 1:
                self.owb = self.wb
                m = (self.wb + n) & 15
                kind = 0x000 if self.ws >> ((m + 1) & 15) & 1 else 0x080 if self.ws >> ((m + 2) & 15) & 1 else 0x100
                self.vector(kind)
                self.wb = m
                return False
        return True

    def step(self):
        """True after an instruction of a task or handler, False after one of a window handler or
        an exception. Interrupts at every step would never let a RETW get past its underflow."""
        pc, plain = self.pc, not self.excm
        op = self.ran.get(pc)
        if op is None:
            op = self.ran[pc] = self.decode(pc)
        size, quad, run = op
        self.cycles = (self.cycles + 1) & M
        if self.cycles == self.sr["ccompare0"]:
            self.tick = True
        if quad and not self.reaches(quad):
            return False
        after = run()
        if after is None:
            after = pc + size
            if after == self.sr["lend"] and self.sr["lcount"] and not self.excm:
                self.sr["lcount"] -= 1
                after = self.sr["lbeg"]
        if after < 0:
            return False
        self.pc = after
        return plain

    def open(self):
        """Whether an interrupt would be taken here."""
        return not self.excm and not self.level

    def interrupt(self):
        if self.open() and self.pending() & self.sr["intenable"]:
            self.taken += 1
            self.user(4)

    def decode(self, pc):
        size, name, o = self.image.at(pc)
        regs = [int(x[1:]) if re.fullmatch(r"a\d+", x) else None for x in o]
        used = max([r >> 2 for r in regs if r is not None], default=0)
        a, put, sr = self.a, self.set, self.sr

        def number(i):
            return int(o[i], 0)

        def target(i):
            return int(o[i], 16)

        r = regs + [None] * 4
        base = name[:-2] if name.endswith(".n") else name
        three = {
            "add": lambda x, y: x + y, "sub": lambda x, y: x - y, "and": lambda x, y: x & y,
            "or": lambda x, y: x | y, "xor": lambda x, y: x ^ y, "mull": lambda x, y: x * y,
            "muluh": lambda x, y: x * y >> 32, "quou": lambda x, y: x // y, "remu": lambda x, y: x % y,
            "maxu": max, "minu": min, "max": lambda x, y: max(signed(x), signed(y)),
            "min": lambda x, y: min(signed(x), signed(y)), "saltu": lambda x, y: int(x < y),
            "addx2": lambda x, y: 2 * x + y, "addx4": lambda x, y: 4 * x + y, "addx8": lambda x, y: 8 * x + y,
            "subx8": lambda x, y: 8 * x - y,
            "src": lambda x, y: (x << 32 | y) >> sr["sar"],
        }
        branch = {
            "beq": lambda x, y: x == y, "bne": lambda x, y: x != y, "bltu": lambda x, y: x < y,
            "bgeu": lambda x, y: x >= y, "blt": lambda x, y: signed(x) < signed(y),
            "bge": lambda x, y: signed(x) >= signed(y), "bbs": lambda x, y: x >> (y & 31) & 1,
            "bbc": lambda x, y: not x >> (y & 31) & 1, "bany": lambda x, y: x & y, "bnone": lambda x, y: not x & y,
        }
        zero = {"beqz": lambda x: x == 0, "bnez": lambda x: x != 0, "bltz": lambda x: x >> 31,
                "bgez": lambda x: not x >> 31}
        move = {"moveqz": lambda x: x == 0, "movnez": lambda x: x != 0, "movltz": lambda x: x >> 31,
                "movgez": lambda x: not x >> 31}
        if base in three:
            fn = three[base]
            return size, used, lambda: put(r[0], fn(a(r[1]), a(r[2])))
        if base in branch:
            fn, to = branch[base], target(2)
            return size, used, lambda: to if fn(a(r[0]), a(r[1])) else None
        if base[:-1] in branch and base[-1] == "i":
            fn, v, to = branch[base[:-1]], number(1) & M, target(2)
            return size, used, lambda: to if fn(a(r[0]), v) else None
        if base in ("bltui", "bgeui"):
            v, to, less = number(1), target(2), base == "bltui"
            return size, used, lambda: to if (a(r[0]) < v) == less else None
        if base in zero:
            fn, to = zero[base], target(1)
            return size, used, lambda: to if fn(a(r[0])) else None
        if base in move:
            fn = move[base]
            return size, used, lambda: put(r[0], a(r[1])) if fn(a(r[2])) else None
        if base in ("addi", "addmi"):
            v = number(2)
            return size, used, lambda: put(r[0], a(r[1]) + v)
        if base == "movi":
            v = number(1)
            return size, used, lambda: put(r[0], v)
        if base == "mov":
            return size, used, lambda: put(r[0], a(r[1]))
        if base == "neg":
            return size, used, lambda: put(r[0], -a(r[1]))
        if base == "nsau":
            return size, used, lambda: put(r[0], 32 - a(r[1]).bit_length())
        if base == "extui":
            s, w = number(2), number(3)
            return size, used, lambda: put(r[0], a(r[1]) >> s & ((1 << w) - 1))
        if base in ("slli", "srli", "srai"):
            n = number(2)
            return size, used, {"slli": lambda: put(r[0], a(r[1]) << n), "srli": lambda: put(r[0], a(r[1]) >> n),
                                "srai": lambda: put(r[0], signed(a(r[1])) >> n)}[base]
        if base in ("sll", "srl", "sra"):
            return size, used, {"sll": lambda: put(r[0], a(r[1]) << (32 - sr["sar"])),
                                "srl": lambda: put(r[0], a(r[1]) >> sr["sar"]),
                                "sra": lambda: put(r[0], signed(a(r[1])) >> sr["sar"])}[base]
        if base in ("ssl", "ssr", "ssa8l", "ssai"):
            def shift():
                sr["sar"] = {"ssl": lambda: 32 - (a(r[0]) & 31), "ssr": lambda: a(r[0]) & 31,
                             "ssa8l": lambda: (a(r[0]) & 3) * 8, "ssai": lambda: number(0)}[base]()
            return size, used, shift
        if base in ("l32i", "l32e", "l16ui", "l8ui"):
            v, n = number(2), {"l32i": 4, "l32e": 4, "l16ui": 2, "l8ui": 1}[base]
            return size, used, lambda: put(r[0], self.load(a(r[1]) + v, n))
        if base in ("s32i", "s32e", "s16i", "s8i"):
            v, n = number(2), {"s32i": 4, "s32e": 4, "s16i": 2, "s8i": 1}[base]
            return size, used, lambda: self.store(a(r[1]) + v, a(r[0]), n)
        if base == "s32c1i":
            v = number(2)

            def swap():
                at, new = a(r[1]) + v, a(r[0])
                old = self.load(at)
                if old == sr["scompare1"]:
                    self.store(at, new)
                put(r[0], old)
            return size, used, swap
        if base == "l32r":
            v = target(1)
            return size, used, lambda: put(r[0], self.load(v))
        if base == "j":
            to = target(0)
            return size, used, lambda: to
        if base == "jx":
            return size, used, lambda: a(r[0])
        if base in ("nop", "memw", "isync", "rsync", "esync", "extw"):
            return size, used, lambda: None
        if base in ("call4", "call8", "call12", "callx4", "callx8", "callx12"):
            n = int(base.strip("callx")) // 4
            back = (pc + size) & 0x3fffffff | n << 30

            def call():
                to = a(r[0]) if "x" in base else target(0)
                put(4 * n, back)
                self.inc = n
                return to
            return size, max(used, n), call
        if base == "entry":
            v = number(1)

            def entry():
                if not self.reaches(self.inc):
                    return -1
                sp = a(r[0])
                self.wb = (self.wb + self.inc) & 15
                self.ws |= 1 << self.wb
                put(r[0], sp - v)
            return size, 0, entry
        if base == "retw":
            def retw():
                back = a(0)
                n, old = back >> 30, self.wb
                if not n or not self.ws >> old & 1:
                    raise Stop(f"retw to {back:#x}, pc {pc:#x}")
                self.wb = (old - n) & 15
                if self.ws >> self.wb & 1:
                    self.ws &= ~(1 << old)
                    return pc & 0xc0000000 | back & 0x3fffffff
                if any(self.ws >> ((old - i) & 15) & 1 for i in range(1, n)):
                    raise Stop(f"a window between, pc {pc:#x}")
                self.owb = old
                self.vector({1: 0x040, 2: 0x0c0, 3: 0x140}[n])
                return -1
            return size, 0, retw
        if base in ("rfwo", "rfwu"):
            def rfw():
                self.excm = 0
                self.ws = self.ws & ~(1 << self.wb) if base == "rfwo" else self.ws | 1 << self.wb
                self.wb = self.owb
                return sr["epc1"]
            return size, 0, rfw
        if base == "rfe":
            def rfe():
                self.excm = 0
                return sr["epc1"]
            return size, 0, rfe
        if base == "rotw":
            v = number(0)

            def rotw():
                self.wb = (self.wb + v) & 15
            return size, 0, rotw
        if base == "movsp":
            def movsp():
                if not any(self.ws >> ((self.wb - i) & 15) & 1 for i in (1, 2, 3)):
                    self.user(5)
                    return -1
                put(r[0], a(r[1]))
            return size, used, movsp
        if base in ("loop", "loopnez"):
            end = target(1)

            def loop():
                n = a(r[0])
                sr["lbeg"], sr["lend"], sr["lcount"] = pc + size, end, (n - 1) & M
                if base == "loopnez" and not n:
                    return end
            return size, used, loop
        if base == "waiti":
            v = number(0)

            def waiti():
                self.level = v
                if v:
                    raise Stop("halt")
                if not self.pending() & sr["intenable"]:
                    self.cycles = (sr["ccompare0"] - 1) & M
            return size, used, waiti
        if base == "rsil":
            v = number(1)

            def rsil():
                old = self.ps()
                self.level = v
                put(r[0], old)
            return size, used, rsil
        if base.startswith("rsr."):
            what = base[4:]
            read = {"ps": self.ps, "windowbase": lambda: self.wb, "windowstart": lambda: self.ws, "ccount": lambda: self.cycles,
                    "interrupt": self.pending}.get(what, lambda: sr[what])
            return size, used, lambda: put(r[0], read())
        if base.startswith("wsr."):
            what = base[4:]

            def write():
                v = a(r[0])
                if what == "ps":
                    self.set_ps(v)
                elif what == "windowstart":
                    self.ws = v & 0xffff
                elif what == "intset":
                    self.soft |= bool(v & 1 << 7)
                elif what == "intclear":
                    self.soft &= not v & 1 << 7
                else:
                    sr[what]        # known
                    sr[what] = v
                    if what == "ccompare0":
                        self.tick = False
            return size, used, write
        if base in ("rur.fcr", "rur.fsr"):
            return size, used, lambda: put(r[0], getattr(self, base[4:]))
        if base in ("wur.fcr", "wur.fsr"):
            return size, used, lambda: setattr(self, base[4:], a(r[0]))
        f = [int(x[1:]) if re.fullmatch(r"f\d+", x) else None for x in o]
        if base in ("ssi", "lsi"):
            v = number(2)
            if base == "ssi":
                return size, used, lambda: self.store(a(r[1]) + v, self.bits(f[0]))
            return size, used, lambda: self.float(f[0], self.load(a(r[1]) + v))
        if base == "wfr":
            return size, used, lambda: self.float(f[0], a(r[1]))
        if base == "rfr":
            return size, used, lambda: put(r[0], self.bits(f[1]))
        sums = {"add.s": lambda d, x, y: x + y, "sub.s": lambda d, x, y: x - y, "mul.s": lambda d, x, y: x * y,
                "madd.s": lambda d, x, y: d + x * y, "msub.s": lambda d, x, y: d - x * y}
        if name in sums:
            fn = sums[name]

            def compute():
                x, y, d = (struct.unpack("<f", struct.pack("<I", self.bits(i)))[0] for i in (f[1], f[2], f[0]))
                self.float(f[0], struct.unpack("<I", struct.pack("<f", fn(d, x, y)))[0])
            return size, used, compute
        if name == "mov.s":
            return size, used, lambda: self.float(f[0], self.bits(f[1]))
        if name == "trunc.s":
            scale = number(2)

            def trunc():
                x = struct.unpack("<f", struct.pack("<I", self.bits(f[1])))[0]
                put(r[0], int(x * (1 << scale)))
            return size, used, trunc
        raise Stop(f"{name} {o} at {pc:#x} is not in the model")

    def bits(self, n):
        return self.fr[n] or 0

    def float(self, n, bits):
        self.fr[n] = bits

    # Runs
    def call(self, where, sp):
        """A call8 from code that is gone, as from the ROM."""
        self.wb = self.rng.randrange(16)
        self.ws = 1 << self.wb
        self.woe, self.um, self.excm, self.level, self.inc = 1, 1, 0, 0, 2
        self.set(1, sp)
        self.store(sp - 12, sp + 64)
        self.set(8, 2 << 30 | 0x12345)
        self.set(9, sp)
        self.pc = where


def boot(image, seed):
    """vp_start on CPU0, then CPU1 as its ROM leaves it."""
    s = image.symbol
    sp = DATA + SIZE - 256
    cpu = Cpu(image, seed)
    cpu.port = {0x60008000: 0x2, 0x600080bc: 0x21 << 20 | 5, 0x600c0000: 4, 0x600c4004: 2, 0x600c4064: 6}
    cpu.level = 5
    cpu.sr["vecbase"] = s["vp_vectors"]
    cpu.call(s["vendor_test_start"], sp)
    for _ in range(20000):
        cpu.step()
        if cpu.pc & 0x3fffffff == 0x12345:
            break
    else:
        raise Stop("vp_start does not return")
    want = {0x60008000: 0, 0x600080bc: 5, 0x600c0004: s["vp_entry"], 0x600c0000: 2, 0x600c2800: 16,
            0x600c2800 + 4 * 82: 26, 0x600c2800 + 4 * 80: 18, 0x600c4004: 0, 0x600c4064: 4}
    for at, v in want.items():
        if cpu.port.get(at) != v:
            raise Stop(f"vp_start leaves {cpu.port.get(at)} in {at:#x}")
    one = Cpu(image, seed)
    one.data, one.port = cpu.data, cpu.port
    one.call(s["vp_entry"], sp)
    return one


class Flash:
    """CPU0 changes the flash now and then (vx_hold, vx_release), sometimes with the analog bus
    in its hands, sometimes twice before CPU1 can look."""

    def __init__(self, cpu, seed):
        s = cpu.image.symbol
        self.cpu, self.rng, self.x = cpu, random.Random(seed), s["x"]
        self.places = [(s[n], s[n] + cpu.image.size[n]) for n in ("vx_stand", "vp_vectors")]
        self.counts = s["vk_facts"], s["vk_facts"] + cpu.image.size["vk_facts"]
        self.asked, self.left, self.state = 0, 200, "off"
        self.stood = self.longest = self.since = 0
        self.bus = s["x"] + 5 * 4

    def ask(self):
        self.asked += 1
        self.cpu.store(self.x, self.asked)
        self.cpu.port[CALL] = 1
        self.state, self.since, self.counted = "asks", 0, False

    def step(self):
        """Before each instruction of CPU1."""
        cpu = self.cpu
        if self.state == "stands" and not any(a <= cpu.pc < b for a, b in self.places):
            raise Stop(f"CPU1 stands and goes on at {cpu.pc:#x}")
        if self.state == "asks":
            self.since += 1
            if self.since > 200000:
                raise Stop("CPU1 does not answer")
            # That one looks at every stack with interrupts masked, 0.2 ms long.
            self.counted = self.counted or self.counts[0] <= cpu.pc < self.counts[1]
            if cpu.load(self.x + 4) == self.asked:
                self.stood += 1
                if not self.counted:
                    self.longest = max(self.longest, self.since)
                self.state, self.left = "stands", self.rng.randint(1, 60)
            return
        self.left -= 1
        if self.left > 0:
            return
        if self.state == "stands":
            cpu.port[CALL] = 0
            self.asked += 1
            cpu.store(self.x, self.asked)
            self.state, self.left = "off", self.rng.randint(1, 4000)
            if self.rng.random() < 0.3:
                self.ask()
            elif cpu.load(self.bus) == 1:
                cpu.store(self.bus, 0)
        elif self.state == "off" and not cpu.load(self.bus) and self.rng.random() < 0.5:
            cpu.store(self.bus, 1)
            self.state, self.left = "has the bus", self.rng.randint(1, 3000)
        else:
            self.ask()


def run(image, seed, when, most=30000000, flash=False):
    """All results, after an interrupt wherever `when` says so."""
    s = image.symbol
    cpu = boot(image, seed)
    beside = Flash(cpu, seed) if flash else None
    for _ in range(most):
        if beside and cpu.sr["intenable"]:
            beside.step()
        cpu.interrupt()
        if cpu.pc == s["restore"] and cpu.ws != 1 << cpu.wb:
            raise Stop("a window of whoever ran before is left")
        if cpu.step() and cpu.open() and cpu.sr["intenable"] & 1 and not cpu.request and when(cpu):
            cpu.request = True
        if cpu.pc == s["vk_port_idle"] and cpu.load(s["finished"]):
            break
        if cpu.load(s["vp_fault"]):
            raise Stop(f"fault {cpu.load(s['vp_fault'])} at {cpu.load(s['vp_fault'] + 4):#x}")
    else:
        raise Stop("does not end")
    words = [cpu.load(s["result"] + 4 * i) for i in range(8)]
    kept = [cpu.load(s["kept"] + 4 * i) for i in range(38)]
    if beside:
        if beside.stood < 20:
            raise Stop(f"CPU1 stood still only {beside.stood} times")
        cpu.stood = f", stood still {beside.stood} times, at most {beside.longest} instructions after it was asked"
    return words, kept, cpu.load(s["spoiled"]), f"{cpu.taken} interrupts{cpu.stood}"


def deep(n, a, b, c):
    if not n:
        return a ^ b ^ c
    d, e = (a * 31 + n) & M, b << (n & 31) & M
    f = c ^ d
    return (deep(n - 1, d, e, f) + d + (e >> 3) - f) & M


def expected():
    grown = 0
    for n, more in ((40, 0), (24, 0x1300), (56, 0x1ff00)):
        one = deep(8, n, 1, 2) ^ deep(3, n, 5, 7)
        for i in range(n):
            one = (one * 33 + (i * 7 & 255)) & M
        grown = (grown * 31 + one + more) & M
    items = given = 0
    for i in range(6):
        items = (items * 31 + deep(5, i * 1000, i, 1)) & M
        given = (given + deep(2, i, i, i)) & M
    kept = [0x109, 0, 18] + [0x100 + i for i in range(3, 16)]
    kept += [0x3f800001 + i for i in range(16)]
    kept += [0x11, 0xa5c3, 0x1234567, 2, 0x280, 0]
    return [deep(14, 1, 2, 3), grown, None, items, given, 1, 1, 0], kept


def check(image, runs):
    """None, or what is wrong."""
    want, keep = expected()
    first = None
    for seed, what, when, *flash in runs:
        try:
            words, kept, spoiled, taken = run(image, seed, when, flash=bool(flash))
        except Stop as e:
            return f"{what}: {e}"
        except (ArithmeticError, LookupError, ValueError, RecursionError, subprocess.SubprocessError) as e:
            return f"{what}: {type(e).__name__} {e}"
        first = first or words[2]
        want[2] = first
        kept[1] = 0
        if words != want or kept != keep:
            return f"{what}: {[hex(w) for w in words]} {[hex(w) for w in kept]}"
        yield_line = f"{what}: {taken}, {spoiled} switches to the task that spoils registers"
        if len(runs) > 3:
            print("ok   ", yield_line, flush=True)
    return None


def asked(image):
    """None, or what is wrong with the registers that CPU0 gets (vp_ask), at forty places in the
    run. Its interrupt has level 5: it comes behind the mask and into every other handler too."""
    s, rng = image.symbol, random.Random(5)
    try:
        for seed in range(40):
            cpu, when = boot(image, seed), sometimes(seed, 50)
            for _ in range(rng.randint(2000, 60000)):
                cpu.interrupt()
                if cpu.step() and cpu.open() and cpu.sr["intenable"] & 1 and not cpu.request and when(cpu):
                    cpu.request = True
            if not cpu.sr["intenable"] >> 26 & 1:
                return "CPU1 does not listen"
            want = [cpu.a(n) for n in range(64)] + [cpu.wb, cpu.ws, cpu.pc, cpu.ps(), cpu.sr["epc1"], 1]
            cpu.store(s["vp_shot"], s["shot"])
            cpu.sr["epc5"], cpu.sr["eps5"] = cpu.pc, cpu.ps()
            cpu.level, cpu.excm, cpu.pc = 5, 1, cpu.sr["vecbase"] + 0x240
            try:
                for _ in range(1000):
                    cpu.step()
                return "vp_ask: CPU1 goes on"
            except Stop as e:
                if str(e) != "halt":
                    raise
            got = [cpu.load(s["shot"] + 4 * n) for n in range(70)]
            if got != want:
                return f"vp_ask: {[hex(v) for v in got]}, not {[hex(v) for v in want]}"
    except (Stop, LookupError, subprocess.SubprocessError) as e:
        return f"vp_ask: {type(e).__name__} {e}"
    return None


def asked_while_it_stands(image):
    """None, or what is wrong when that interrupt of level 5 comes while the caches are off."""
    s, rng = image.symbol, random.Random(6)
    first, last = s["vp_vectors"], s["vp_vectors"] + image.size["vp_vectors"]
    try:
        for seed in range(20):
            cpu, when = boot(image, seed), sometimes(seed, 50)
            beside, wait = Flash(cpu, seed), rng.randint(1, 40)
            while wait:
                if cpu.sr["intenable"]:
                    beside.step()
                if beside.state == "stands":
                    beside.left = 100
                    wait -= 1
                cpu.interrupt()
                if cpu.step() and cpu.open() and cpu.sr["intenable"] & 1 and not cpu.request and when(cpu):
                    cpu.request = True
            where = cpu.pc
            cpu.store(s["vp_shot"], s["shot"])
            cpu.sr["epc5"], cpu.sr["eps5"] = cpu.pc, cpu.ps()
            cpu.level, cpu.excm, cpu.pc = 5, 1, cpu.sr["vecbase"] + 0x240
            try:
                for _ in range(1000):
                    if not first <= cpu.pc < last:
                        return f"vp_ask while it stands: goes to {cpu.pc:#x}"
                    cpu.step()
                return "vp_ask while it stands: CPU1 goes on"
            except Stop as e:
                if str(e) != "halt":
                    raise
            if [cpu.load(s["shot"] + 4 * n) for n in (66, 69)] != [where, 1]:
                return "vp_ask while it stands: not where it stood"
    except (Stop, LookupError, subprocess.SubprocessError) as e:
        return f"vp_ask while it stands: {type(e).__name__} {e}"
    return None


def every(n):
    """In the tasks that compute. The one that spoils would never let go of the CPU."""
    count = [0]

    def when(cpu):
        if cpu.load(cpu.image.symbol["spoiling"]):
            return False
        count[0] += 1
        return count[0] % n == 0
    return when


def sometimes(seed, most):
    rng = random.Random(seed)
    left = [1]

    def when(cpu):
        if most < 300 and cpu.load(cpu.image.symbol["spoiling"]):
            return False
        left[0] -= 1
        if left[0]:
            return False
        left[0] = rng.randint(1, most)
        return True
    return when


RUNS = [(0, "no interrupt", lambda cpu: False)]
ALL = RUNS + [(n, f"after every {n}. instruction", every(n)) for n in (1, 2, 3, 5, 7, 16, 61)] + \
    [(100 + i, f"at random, up to {n} apart", sometimes(i, n)) for i, n in enumerate((10, 50, 50, 300, 300, 1000))] + \
    [(200 + i, f"at random, up to {n} apart, beside the flash", sometimes(i, n), True)
     for i, n in enumerate((50, 300, 1000, 1000))]
# No model of the pipeline or of other masters of the bus, and nothing reads why it stopped.
# The first of the five: the calls below vp_dispatch reach the same registers, as
# it is compiled today. The RSIL: vk_run comes from vp_entry, which has done it.
KNOWN = {("and a12, a12, a12", 1), ("rsil a3, 3", 1)}
UNSEEN = re.compile(r"\s*(rsync|isync|memw|\.|#|/?\*|\w+:|$)")


# What only this model sees of the request to stand still. The rest is in vendor_mutants.py.
OF_THE_PORT = [
    ("the request's line is not enabled", "port_s3.c", "1u << SOFT | 1u << STILL |", "1u << SOFT |"),
    ("the request leads nowhere", "port_s3.c", "    REG(ROUTE(STILLING)) = STILL;\n", ""),
    ("the request is taken and not followed", "port_s3.c", "            vx_stand();\n",
     "            SET(intenable, GET(intenable) & ~(1u << STILL));\n"),
    ("CPU1's way to the caches stays shut", "port_s3.c", "    REG(0x600c4064) &= ~2u;", "    ;"),
    ("a stall that software asked for stays", "../core1.c", "    CORE1_REG(0x60008000) &= ~3u;\n", ""),
    ("no answer while it waits for the bus", "across.c", "        if (get(&x.asked) & 1)\n            vx_stand();", "        ;"),
    ("CPU1 goes on by the caller's code", "across.c", "        put(&x.stands, n);\n", "        put(&x.stands, n), vk_now();\n"),
]


def mutants_of_the_port(folder):
    alive = 0
    for name, file, old, new in OF_THE_PORT:
        vendor = folder / "vendor"
        shutil.copytree(ROOT / "targets/s3/vendor", vendor, dirs_exist_ok=True)
        for beside in ("core1.c", "core1.h"):
            shutil.copy(ROOT / "targets/s3" / beside, folder)
        text = (vendor / file).read_text()
        if text.count(old) != 1:
            sys.exit(f"{name}: {file} has changed")
        (vendor / file).write_text(text.replace(old, new))
        how = None
        try:
            image = Image(folder, vendor / "port_s3.S", vendor)
        except subprocess.CalledProcessError:
            sys.exit(f"{name}: does not compile")
        how = check(image, ALL[-3:]) or asked_while_it_stands(image)
        print(f"{'ok   ' if how else 'ALIVE'} {name}: {how}", flush=True)
        alive += not how
    return alive


def mutants(folder):
    source = (ROOT / "targets/s3/vendor/port_s3.S").read_text()
    lines = source.split("\n")
    start = next(i for i, x in enumerate(lines) if x.startswith("interrupt:"))
    end = next(i for i, x in enumerate(lines) if i > start and x.strip() == "rfe")
    move = next(i for i, x in enumerate(lines) if x.startswith("alloca:"))
    moved = next(i for i, x in enumerate(lines) if i > move and x.startswith("2:"))
    begin = next(i for i, x in enumerate(lines) if x.startswith("vk_port_begin:"))
    started = next(i for i, x in enumerate(lines) if i > begin and "j restore" in x)
    macro = next(i for i, x in enumerate(lines) if ".macro shot" in x)
    shoot = next(i for i, x in enumerate(lines) if x.startswith("shoot:"))
    shot = next(i for i, x in enumerate(lines) if i > shoot and "j vp_halt" in x)
    asks = {*range(macro + 1, shot)}
    alive, seen = 0, {}
    for i in [*sorted(asks), *range(start + 1, end), *range(move + 1, moved), *range(begin + 1, started)]:
        text = lines[i].split("/*")[0].strip()
        if UNSEEN.match(lines[i]) or not text:
            continue
        seen[text] = seen.get(text, 0) + 1
        if (text, seen[text]) in KNOWN:
            print(f"      line {i + 1} is not looked at: {text}", flush=True)
            continue
        changed = lines[:i] + lines[i + 1:]
        port = folder / "mutant.S"
        port.write_text("\n".join(changed))
        runs = [(0, "none", lambda cpu: False), (1, "every 1", every(1)), (102, "random", sometimes(1, 50))]
        how = asked(Image(folder, port)) if i in asks else check(Image(folder, port), runs)
        print(f"{'ok   ' if how else 'ALIVE'} without line {i + 1}: {text}", flush=True)
        alive += not how
    return alive


def main():
    with tempfile.TemporaryDirectory() as tmp:
        if sys.argv[1:] == ["--mutants"]:
            alive = mutants_of_the_port(Path(tmp)) + mutants(Path(tmp))
            sys.exit(f"{alive} not noticed" if alive else 0)
        image = Image(Path(tmp), ROOT / "targets/s3/vendor/port_s3.S")
        sys.exit(asked(image) or asked_while_it_stands(image) or check(image, ALL))


if __name__ == "__main__":
    main()
