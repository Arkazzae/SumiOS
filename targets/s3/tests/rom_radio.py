"""Checks that nothing calls the radio code in the boot ROM.

The system may use the ROM routines in KNOWN, for flash and caches. A source
that names any other address in the ROM is refused. So is a linked image whose
code holds the address of a radio routine: Bluetooth, Wi-Fi, coexistence or
PHY, with the ones for the analog bus.

    python3 targets/s3/tests/rom_radio.py            the sources
    python3 targets/s3/tests/rom_radio.py IMAGE.elf  one linked image (sources.sh)
"""
import re
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools"))
import xtensa_elf  # noqa: E402

ROM = (0x40000404, 0x40060000)      # below: vectors and the reset entry
RADIO = range(0x40002A78, 0x40006438, 12)   # the entry of each routine
KNOWN = {
    0x400009FC, 0x40000A14, 0x40000A20, 0x40000A50, 0x40000A5C, 0x40000AEC, # flash
    0x400011F4,                                                     # memcpy
    0x40001650, 0x400016B0, 0x400016D4, 0x400016E0, 0x4000174C, 0x40001758, 0x40001764,
    0x4000186C, 0x40001878, 0x40001884, 0x40001890, 0x400018B4, 0x400018C0,
    0x40001974, 0x40001998, 0x400019B0, 0x40001A1C, 0x40001A28,                                         # caches
    0x400577A8, 0x40057D28, 0x40057D34, 0x40057E98,     # no code: first values of the radio's variables (vendor/data.c)
}
NUMBER = re.compile(r"\b0[xX]([0-9a-fA-F]{8})[uUlL]*\b")
SOURCES = {".c", ".h", ".S", ".ld", ".inc", ".sh"}
MAY_NAME = {"targets/s3/tests/test_battery.c"}      # register values that look alike


def fault(address):
    if not ROM[0] <= address < ROM[1] or address in KNOWN:
        return None
    what = "the ROM's radio code" if address in RADIO else "an unknown ROM address"
    return f"0x{address:08x}, {what}"


def in_text(text):
    """Faults by line of a source."""
    return [(n, bad) for n, line in enumerate(text.splitlines(), 1)
            for m in NUMBER.finditer(line) if (bad := fault(int(m[1], 16)))]


def in_image(data):
    """Radio addresses in the code of a linked image: the literals of calls lie
    there. Symbols are absolute and cost nothing, so they are not judged."""
    program = xtensa_elf.Elf(data)
    found = []
    for s in program.sections:
        if s.kind != xtensa_elf.PROGBITS or not s.flags & 4:
            continue
        skip = -s.address % 4
        body = program.contents(s)[skip:]
        for i, (word,) in enumerate(struct.iter_unpack("<I", body[:len(body) & ~3])):
            if word in RADIO:
                found.append((s.address + skip + 4 * i, fault(word)))
    return found


def sources():
    names = subprocess.run(["git", "-C", str(ROOT), "ls-files", "-co", "--exclude-standard", "targets/s3",
                            "tests/device", "components"], check=True, capture_output=True, text=True).stdout
    for name in names.splitlines():
        path = ROOT / name
        if path.suffix in SOURCES and path.is_file() and name not in MAY_NAME:
            yield name, path


def main(images):
    wrong, count = [], 0
    if not images:
        for name, path in sources():
            count += 1
            wrong += [f"{name}:{n}: {bad}" for n, bad in in_text(path.read_text(errors="replace"))]
        assert count > 200, "the sources were not found"
        print(f"{count} sources call no radio code in the ROM" if not wrong else f"{count} sources")
    for image in images:
        wrong += [f"{image}: 0x{at:08x} holds {bad}" for at, bad in in_image(Path(image).read_bytes())]
    for line in wrong:
        print(line, file=sys.stderr)
    return 1 if wrong else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
