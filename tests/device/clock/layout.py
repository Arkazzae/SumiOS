"""Check a linked probe: it lies where the ROM download can put it, and it
names no register and no ROM routine that it must not. The file's name says
which list holds.

The check looks at every value an l32r loads and at every aligned word of the
constants and data. An address that the code computes from parts is not seen
by it."""
from pathlib import Path
import re
import struct
import subprocess
import sys

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "tools"))
import xtensa_elf

# What the ROM download can load, from targets/s3/image.py and ram.ld.
DATA = (0x3FCA0000, 0x3FCC0000)
CODE = (0x40380000, 0x40390000)
# Single registers, with what the probe does to them.
REGISTERS = {
    0x600C0060: "SYSCLK_CONF", 0x600C0010: "CPU_PER_CONF",
    0x60008000: "RTC_CNTL, power of the PLL", 0x600080AC: "RTC watchdog feed",
    0x600080B0: "RTC watchdog key", 0x600080B4: "super watchdog feed", 0x600080B8: "super watchdog key",
    0x60008038: "RTC reset cause, read", 0x60008074: "RTC clocks, read",
    0x60008084: "RTC regulator, read", 0x600081FC: "RTC_DATE, LDO slaves",
    0x6000E000: "analog bus", 0x6000E040: "PLL calibration",
    0x6000E044: "analog gates", 0x6000E048: "analog enable",
    0x60023000: "SYSTIMER", 0x60023004: "SYSTIMER unit 0", 0x60023044: "SYSTIMER unit 0, value",
    0x6001F000: "TIMG0 timer 0", 0x6001F004: "TIMG0 timer 0, value", 0x6001F00C: "TIMG0 timer 0, update",
    0x60038000: "USB serial FIFO", 0x60038004: "USB serial status", 0x60038024: "USB frame number, read",
}
# Loaded by the ROM at reset. The probe only reads these words.
EFUSE = {0x60007050, 0x60007054, 0x60007058, 0x6000706C}
GATES = [(0x600C0018, 0x600C0028, "clocks and resets of the peripherals")]
# What the other images use besides: first register, end, name.
MORE = {
    "clock": [], "trim": [],
    "parts": GATES + [
        (0x60002008, 0x6000200C, "SPI1 mode, read"), (0x60002014, 0x60002018, "SPI1 clock"),
        (0x60003008, 0x6000300C, "SPI0 mode, read"), (0x60003014, 0x60003018, "SPI0 clock"),
        (0x60004000, 0x60004600, "GPIO"), (0x60008800, 0x60008910, "SENS, converters"),
        (0x60009034, 0x600090A8, "pads of the card"), (0x60025000, 0x600250EC, "SPI3, card"),
        (0x60026014, 0x60026018, "clock of the random numbers"), (0x6003507C, 0x60035080, "random number, read"),
        (0x60040000, 0x60040074, "SAR ADC"), (0x600C4004, 0x600C4008, "data cache, bus"),
        (0x600C5100, 0x600C5110, "four entries of the flash map"),
    ],
    "fast": GATES + [
        (0x60004000, 0x60004600, "GPIO"), (0x60019000, 0x600190D4, "LEDC, backlight"),
        (0x60024000, 0x600240EC, "SPI2, panel"), (0x6003F120, 0x6003F16C, "GDMA channel 1"),
    ],
}
# The ROM routines of each image. None writes or erases.
ROUTINES = {
    "parts": {
        0x40000AEC: "attach the flash", 0x40000A20: "read the flash",
        0x4000186C: "instruction cache off", 0x40001884: "data cache off", 0x40001890: "data cache on",
        0x40001974: "owner of the caches", 0x40001998: "clear the flash map", 0x40001A28: "size of the data cache",
        0x40005D54: "analog bus, read", 0x40005D6C: "analog bus, write",
    },
}


def address(value, image="clock"):
    """Why this word may not be in the image, or None."""
    if 0x40000000 <= value < 0x40060000 and value not in ROUTINES.get(image, {}):
        return f"ROM address {value:#x} is not allowed"
    if 0x60000000 <= value < 0x60100000 and value not in EFUSE and not name(value, image):
        return f"register address {value:#x} is not allowed"
    return None


def name(value, image):
    return REGISTERS.get(value) or ROUTINES.get(image, {}).get(value) or next(
        (what for start, end, what in MORE[image] if start <= value < end), None)


def letters(value):
    """Four bytes of a string constant."""
    return all(b == 0 or 32 <= b < 127 for b in struct.pack("<I", value))


def stores(disassembly):
    """Lines that store through a register holding an eFuse address."""
    holds, wrong = set(), []
    for line in disassembly.splitlines():
        if re.match(r"^[0-9a-f]+ <", line):
            holds = set()
        load = re.search(r"\tl32r\t(a\d+), .*\(([0-9a-f]+)", line)
        if load:
            (holds.add if int(load[2], 16) in EFUSE else holds.discard)(load[1])
            continue
        store = re.search(r"\ts\d+i(?:\.n)?\ta\d+, (a\d+),", line)
        if store and store[1] in holds:
            wrong.append(line.strip())
        written = re.search(r"\t[a-z0-9.]+\t(a\d+),", line)
        if written and not store and "\tb" not in line:
            holds.discard(written[1])
    return wrong


def main(path):
    image = Path(path).stem
    elf = xtensa_elf.Elf(Path(path).read_bytes())
    allocated = [s for s in elf.sections if s.flags & 2 and s.size]
    problems = [f"{s.name} {s.address:#x}+{s.size:#x} is outside the download window" for s in allocated
                if not any(a <= s.address and s.address + s.size <= b for a, b in (DATA, CODE))]
    loaded = [(s.address, elf.contents(s)) for s in allocated if s.kind == xtensa_elf.PROGBITS]
    symbols = {s.name: s.value for s in elf.symbols()}
    if not DATA[0] < symbols["stack_top"] <= DATA[1]:
        problems.append("unexpected stack")
    disassembly = subprocess.run(["xtensa-esp32s3-elf-objdump", "-d", path], check=True,
                                 capture_output=True, text=True).stdout
    words = set()
    for at in re.findall(r"\tl32r\ta\d+, ([0-9a-f]+)", disassembly):
        for start, blob in loaded:
            if start <= int(at, 16) <= start + len(blob) - 4:
                words.add(struct.unpack_from("<I", blob, int(at, 16) - start)[0])
    if not words & set(REGISTERS):
        problems.append("the disassembly shows no register: the scan saw nothing")
    for s in allocated:
        if s.kind == xtensa_elf.PROGBITS and not s.flags & 4:
            blob = elf.contents(s)
            words |= {v for (v,) in struct.iter_unpack("<I", blob[:len(blob) // 4 * 4]) if not letters(v)}
    problems += filter(None, (address(v, image) for v in sorted(words)))
    problems += [f"store to eFuse: {line}" for line in stores(disassembly)]
    if problems:
        sys.exit("\n".join(problems))
    for s in allocated:
        print(f"{s.name:8} {s.address:#x}..{s.address + s.size:#x}")
    for value in sorted(words):
        if what := "eFuse, read" if value in EFUSE else name(value, image):
            print(f"{value:#x} {what}")
    print("layout ok")


if __name__ == "__main__":
    main(sys.argv[1])
