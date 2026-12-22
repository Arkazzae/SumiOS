"""Check the linked probe: it lies where the ROM download can put it and
outside every range under test, and it names no register or ROM routine
that it must not.

The check looks at every value an l32r loads, taken from the disassembly, and
at every aligned word of the constants and data. An address that the code
computes from parts is not seen by this check."""
import re
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "tools"))
import xtensa_elf

# What the ROM download can load, from targets/s3/image.py and ram.ld.
DATA = (0x3fca0000, 0x3fcc0000)
CODE = (0x40380000, 0x40390000)

# Register blocks of 4 KiB the image may name.
BLOCKS = {0x60008000: "RTC_CNTL", 0x600c0000: "SYSTEM", 0x600c4000: "EXTMEM",
          0x600c5000: "MMU table", 0x60038000: "USB_SERIAL_JTAG"}
# SPI0 is the cache's flash controller: only these registers, which are read.
SPI0 = {0x60003000 + off for off in (0x08, 0x14, 0x18, 0x1c, 0x20, 0xec)}
# Named for the message only: anything not allowed above is refused.
REFUSED = {0x60002000: "SPI1, the flash command registers", 0x60003000: "SPI0 command registers",
           0x60007000: "eFuse", 0x600c1000: "SENSITIVE (permission control)",
           0x60026000: "SYSCON (external memory permission control)",
           0x600d0000: "World Controller", 0x600ce000: "ASSIST_DEBUG"}
# ROM entry points from esp32s3.rom.ld that the probe calls.
ROM = {0x40000aec: "spi_flash_attach", 0x400016d4: "Cache_Invalidate_ICache_All",
       0x400016e0: "Cache_Invalidate_DCache_All", 0x4000174c: "Cache_Start_ICache_Preload",
       0x40001758: "Cache_ICache_Preload_Done", 0x40001764: "Cache_End_ICache_Preload",
       0x4000186c: "Cache_Disable_ICache", 0x40001884: "Cache_Disable_DCache",
       0x40001890: "Cache_Enable_DCache", 0x40001974: "Cache_Owner_Init",
       0x40001998: "Cache_MMU_Init", 0x40001a1c: "rom_config_instruction_cache_mode",
       0x40001a28: "rom_config_data_cache_mode"}


def ranges(path=HERE / "ranges.h"):
    text = path.read_text()
    found = [(name, int(a, 16), int(b, 16)) for name, a, b in
             re.findall(r"RM_SPAN\((RM_\w+), (0x[0-9a-f]+), (0x[0-9a-f]+)\)", text)]
    alias = int(re.search(r"#define RM_LOW_IBUS (0x[0-9a-f]+)", text)[1], 16)
    if len(found) != 5:
        raise ValueError("ranges.h: expected five spans")
    return found + [("RM_LOW (instruction bus)", alias, alias + 0x8000)]


def placement(sections, spans):
    """`sections` is (name, start, size) of everything allocated."""
    problems = []
    for name, start, size in sections:
        end = start + size
        if not any(a <= start and end <= b for a, b in (DATA, CODE)):
            problems.append(f"{name} {start:#x}+{size:#x} is outside the download window")
        for span, a, b in spans:
            if start < b and a < end:
                problems.append(f"{name} {start:#x}+{size:#x} overlaps {span}")
    return problems


def address(value):
    """Why this word may not be in the image, or None."""
    if 0x40000000 <= value < 0x40060000:
        return None if value in ROM else f"ROM address {value:#x} is not an allowed routine"
    if not 0x60000000 <= value < 0x60100000:
        return None
    if value in SPI0 or value & ~0xfff in BLOCKS:
        return None
    what = REFUSED.get(value & ~0xfff, "not an allowed block")
    return f"register address {value:#x}: {what}"


def words(blob, base):
    skip = -base % 4
    for (value,) in struct.iter_unpack("<I", blob[skip:skip + (len(blob) - skip) // 4 * 4]):
        yield value


def literals(disassembly, loaded):
    """The values the l32r instructions load. `loaded` is (start, bytes)."""
    for at in re.findall(r"\tl32r\ta\d+, ([0-9a-f]+)", disassembly):
        at = int(at, 16)
        for start, blob in loaded:
            if start <= at <= start + len(blob) - 4:
                yield struct.unpack_from("<I", blob, at - start)[0]


def main(path):
    elf = xtensa_elf.Elf(Path(path).read_bytes())
    allocated = [s for s in elf.sections if s.flags & 2 and s.size]
    spans = ranges()
    problems = placement([(s.name, s.address, s.size) for s in allocated], spans)
    loaded = [(s.address, elf.contents(s)) for s in allocated if s.kind == xtensa_elf.PROGBITS]
    sym = {s.name: s.value for s in elf.symbols()}
    if not DATA[0] < sym["stack_top"] <= DATA[1] or sym["stack_top"] - sym["stack_guard"] != 64 + 12288:
        problems.append("unexpected stack")
    disassembly = subprocess.run(["xtensa-esp32s3-elf-objdump", "-d", path], check=True,
                                 capture_output=True, text=True).stdout
    referenced = set(literals(disassembly, loaded))
    if not referenced:
        problems.append("the disassembly shows no literal: the scan saw nothing")
    constants = [(s.address, elf.contents(s)) for s in allocated
                 if s.kind == xtensa_elf.PROGBITS and not s.flags & 4]
    everything = referenced | {w for base, blob in constants for w in words(blob, base)}
    problems += filter(None, map(address, sorted(everything)))
    if problems:
        sys.exit("\n".join(problems))
    for s in allocated:
        print(f"{s.name:8} {s.address:#x}..{s.address + s.size:#x}")
    print(f"stack    {sym['stack_guard']:#x}..{sym['stack_top']:#x}")
    print("tested   " + ", ".join(f"{a:#x}..{b:#x}" for _, a, b in spans))
    print("ROM      " + ", ".join(f"{v:#x} {ROM[v]}" for v in sorted(referenced & set(ROM))))
    print("registers " + ", ".join(f"{v:#x}" for v in sorted(referenced)
                                  if 0x60000000 <= v < 0x60100000))
    print("refused blocks: " + ", ".join(f"{a:#x} {n}" for a, n in sorted(REFUSED.items())))
    print("layout ok")


if __name__ == "__main__":
    main(sys.argv[1])
