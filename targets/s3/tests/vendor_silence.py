"""Runs the ways out of the linked system in the model of the CPU (vendor_port.py): a fault, the
hang guard's stop and a restart, while the closed driver runs on CPU1.

    python3 targets/s3/tests/vendor_silence.py primary.elf

CPU1 has to be in reset first, or the driver would take the modem out of its own again. The modem
follows, before anything else is touched, and both stay so until the reset of the chip. A fault can
come while the flash is off, so its way runs from RAM."""
from pathlib import Path
import sys

import vendor_port as port

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
from xtensa_elf import Elf

CORE1, MODEM, OPTIONS = 0x600c0000, 0x60026018, 0x60008000
STOPPED, SILENT, CHIP = 4, 0x2a1f, 1 << 31   # CPU1's reset, every part of the modem's, and the chip's
OWN = (0x600c0000, 0x600c003f), (0x600c2800, 0x600c2800 + 4 * 99)   # what stopping CPU1 takes
RAM = (0x3fc88000, 0x3fd00000), (0x40370000, 0x403e0000), (0x50000000, 0x50002000), (0x600fe000, 0x60100000)
FLASH = (0x3c000000, 0x3e000000), (0x42000000, 0x44000000)


def within(at, places):
    return any(low <= at < high for low, high in places)


class Image:
    """The product as port.Cpu wants it."""
    at = port.Image.at
    read = port.Image.read

    def __init__(self, path):
        self.elf, self.line = path, {}
        self.data = self.text = b""
        program = Elf(path.read_bytes())
        self.symbol = {s.name: s.value for s in program.symbols()}
        self.parts = [(s.address, program.contents(s)) for s in program.sections if s.flags & 2 and s.kind == 1]


class Cpu(port.Cpu):
    def __init__(self, image, seed, places):
        super().__init__(image, seed)
        self.room, self.log, self.places = {}, [], places
        for at, raw in image.parts:
            if within(at, RAM):
                self.room.update((at + i, b) for i, b in enumerate(raw))
        self.port = {CORE1: 2, MODEM: 0}     # both run
        self.sr.update(dbreaka0=0, dbreakc0=0)

    def inside(self, at, what):
        if within(at, self.places):
            return True
        if not 0x60000000 <= at < 0x60100000:
            raise port.Stop(f"{what} {at:#x}, pc {self.pc:#x}")
        return False

    def load(self, at, n=4):
        at &= port.M
        if self.inside(at, "reads") and within(at, FLASH):
            start, raw = next((a, raw) for a, raw in self.image.parts if a <= at < a + len(raw))
            return int.from_bytes(raw[at - start:at - start + n], "little")
        if within(at, RAM):
            return int.from_bytes(bytes(self.room.get(at + i, 0) for i in range(n)), "little")
        return self.port.get(at, 0)

    def store(self, at, v, n=4):
        at &= port.M
        if self.inside(at, "writes"):
            self.room.update((at + i, v >> 8 * i & 255) for i in range(n))
        elif n != 4 or at % 4:
            raise port.Stop(f"writes {n} bytes to {at:#x}, and a register takes whole words, pc {self.pc:#x}")
        else:
            self.port[at] = v
            self.log.append((at, v))


def run(image, name, words, seed, places):
    """What it writes to the hardware, in order, up to the chip's reset."""
    cpu = Cpu(image, seed, places)
    cpu.call(image.symbol[name], 0x3fcf7f00)
    cpu.level = 5
    for i, v in enumerate(words):
        cpu.set(10 + i, v)
    for _ in range(100000):
        if not within(cpu.pc, places):
            raise port.Stop(f"{name} runs from {cpu.pc:#x}")
        cpu.step()
        if cpu.log and cpu.log[-1][0] == OPTIONS and cpu.log[-1][1] & CHIP:
            return cpu.log
    raise port.Stop(f"{name} does not reset the chip")


def wrong(log):
    """The fault in such a list, or None."""
    held = {CORE1: 2, MODEM: 0}
    quiet = False
    for at, v in log:
        held[at] = v
        if at == MODEM and not held[CORE1] & STOPPED:
            return "the modem goes into reset under a running CPU1"
        if quiet and not (held[CORE1] & STOPPED and held[MODEM] & SILENT == SILENT):
            return f"{v:#x} in {at:#x} lets the radio go again"
        quiet = quiet or held[MODEM] & SILENT == SILENT
        if not quiet and not any(low <= at <= high for low, high in OWN):
            return f"{v:#x} in {at:#x} comes before the radio is silent"
    return None if quiet else "the modem is not in reset at the end"


def main(path):
    image, count = Image(Path(path)), 0
    for name, words in (("s3_restart", ()), ("s3_fault_stop", (1,)), ("s3_fault", (0, 0x42000010, 0x42000020, 28, 4)),
                        ("s3_fault", (1, 0x40380000, 0, 0, 0))):
        for seed in range(8):
            log = run(image, name, words, seed, RAM + FLASH if name == "s3_restart" else RAM)
            fault = wrong(log)
            if fault:
                sys.exit(f"{name}: {fault}")
            count += 1
    # The check sees each of its rules broken.
    modem = next(i for i, (at, _) in enumerate(log) if at == MODEM)
    core = [i for i, (at, _) in enumerate(log) if at == CORE1]
    assert wrong([x for x in log if x[0] != MODEM]) and wrong([x for x in log if x[0] != CORE1])
    assert wrong([log[modem]] + log[:modem] + log[modem + 1:]) and wrong([log[-1]] + log)
    assert wrong(log[:modem + 1] + [(CORE1, 2)]) and wrong(log + [(MODEM, 0)]) and max(core) < modem
    print(f"{count} ways out of the system: CPU1 stops, the modem goes into reset, then the rest")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    main(sys.argv[1])
