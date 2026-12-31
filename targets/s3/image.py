"""Pack and check the two ESP32-S3 ROM image layouts built by this target."""
import argparse
import hashlib
import struct
import sys
from pathlib import Path
from typing import NamedTuple

TOOLS = Path(__file__).resolve().parents[2] / "tools"
sys.path[:0] = [str(TOOLS), str(TOOLS / "ram"), str(Path(__file__).resolve().parent / "vendor")]
import plan
import ram_plan
import xtensa_elf

DRAM, IRAM = 0x3FCA0000, 0x40380000
ALIAS = IRAM - 0x6F0000  # The code, seen from the data bus.
USB_LIMIT, COLD_LIMIT = DRAM + 160 * 1024, 0x3FCE7000  # The highest stacks.
LOADER_DATA, LOADER_CODE = 0x3FCE2700, 0x403CB700
MAPPED_OFFSET, SLOT_SIZE = 0x20000, 0x280000
IROM, DROM = 0x42100000, 0x3c100000
# The resident code of a planned image that has the instruction bus only
# (boot/resident.list). The ROM and the loader know nothing of it: its bytes
# lie in the mapped payload, and the start copies them (ram_start.c).
SRAM0 = (0x40374000, 0x40378000)
TAG = b"S3MAP001"


def data_place(at, code, cold):
    """Whether the data segment may start at this address, with code this long.
    The loader's rule (boot/loader/image.c) for a cold boot. A download has one
    place for it."""
    if not cold:
        return at == DRAM
    return not at % 64 and ALIAS + (code + 15 & ~15) <= at <= DRAM


def mapped_pin(payload):
    words = struct.unpack(">8I", hashlib.sha256(payload).digest())
    return struct.pack("<8sI8I", TAG, len(payload), *words)


class Segment(NamedTuple):
    addr: int
    data: bytes


class Image(NamedTuple):
    entrypoint: int
    segments: tuple
    resident_size: int


def header(loader):
    # Only the second stage is booted from SPI flash (DIO, 8 MiB, 40 MHz).
    # Chip 9, no revision restriction, appended SHA-256.
    mode, size_freq, entry = (2, 0x30, LOADER_CODE + 4) if loader else (0, 0, IRAM + 12)
    return struct.pack("<BBBBIB3xH3xH4xB", 0xE9, 2, mode, size_freq, entry, 0xEE, 9, 0xFFFF, 1)


def trailer(body, segments):
    # XOR only loaded bytes. The checksum occupies the last byte of a 16-byte block.
    checksum = 0xEF
    for segment in segments:
        for byte in segment.data:
            checksum ^= byte
    padding = bytes(15 - len(body) % 16) + bytes([checksum])
    return padding + hashlib.sha256(body + padding).digest()


def decode(raw, *, loader=False, cold=False):
    limit = 32768 if loader else SLOT_SIZE if cold else MAPPED_OFFSET
    if not 96 <= len(raw) <= limit or len(raw) % 16 or raw[:24] != header(loader):
        raise ValueError("Invalid ESP32-S3 image header or size")
    layout = ((LOADER_DATA, 8 * 1024), (LOADER_CODE, 28 * 1024)) if loader else (
        (DRAM, 65536), (IRAM, 65536))
    segments = []
    pos = 24
    for address, capacity in layout:
        if pos + 8 > len(raw):
            raise ValueError("Missing segment")
        addr, size = struct.unpack_from("<II", raw, pos)
        pos += 8
        # The data's address is held against the code's length, further down.
        if ((addr != address and address != DRAM) or size % 4 or not 0 < size <= capacity or
                pos + size > len(raw)):
            raise ValueError("Invalid RAM segment")
        segments.append(Segment(addr, raw[pos:pos + size]))
        pos += size
    seal = trailer(raw[:pos], segments)
    resident = pos + len(seal)
    if resident > MAPPED_OFFSET or raw[pos:resident] != seal:
        raise ValueError("Invalid padding, checksum or SHA-256")

    data, code = segments
    if not loader and not data_place(data.addr, len(code.data), cold):
        raise ValueError("Invalid data address")
    if data.data.startswith(TAG):
        if (loader or not cold or len(raw) <= MAPPED_OFFSET or
                raw[resident:MAPPED_OFFSET] != bytes([255]) * (MAPPED_OFFSET - resident) or
                not data.data.startswith(mapped_pin(raw[MAPPED_OFFSET:]))):
            raise ValueError("Invalid mapped payload or digest")
    elif len(raw) != resident:
        raise ValueError("Unexpected trailing bytes")
    entry, = struct.unpack_from("<I", raw, 4)
    if entry >= code.addr + len(code.data):
        raise ValueError("Missing startup code")
    # start.S literals. The loader reserves at least 12 KiB above its data.
    if loader:
        if struct.unpack_from("<I", code.data)[0] != LOADER_DATA + 20 * 1024:
            raise ValueError("Invalid loader stack")
    else:
        top, start, end = struct.unpack_from("<III", code.data)
        if (start != data.addr + (len(data.data) + 15 & ~15) or not start < end or end % 16
                or top != end + 64 + 12288 or top > (COLD_LIMIT if cold else USB_LIMIT)):
            raise ValueError("Invalid BSS or stack")
    return Image(entry, tuple(segments), resident)


def symbols(program, *names):
    if not any(s.name == ".symtab" for s in program.sections):
        return {}
    return {s.name: s.value for s in program.symbols() if s.name in names}


def carried(program, sram0, source):
    """What the payload carries for SRAM0, from the data-bus address source on.
    The linker says where the start looks (boot/sram0.ld), and that must be it."""
    said = symbols(program, "sram0_source", "sram0_start", "sram0_end")
    if not sram0:
        if said and said.get("sram0_start") != said.get("sram0_end"):
            raise ValueError("The linker has SRAM0 code that the image lacks")
        return b""
    if said != {"sram0_source": source, "sram0_start": sram0.addr, "sram0_end": sram0.addr + len(sram0.data)}:
        raise ValueError("The linker and the packer place the SRAM0 code differently")
    return sram0.data.ljust(len(sram0.data) + 15 & ~15, b"\0")


def driver_data(program, section, source):
    """The first values of the closed driver's data, which it takes from there
    at each of its starts (vendor/data.c)."""
    if not section:
        return b""
    said = symbols(program, "vendor_data", "vendor_data_end", "vendor_data_load")
    if said != {"vendor_data": section.address, "vendor_data_end": section.address + section.size,
                "vendor_data_load": source}:
        raise ValueError("The linker and the packer place the driver's data differently")
    return program.contents(section).ljust(section.size + 15 & ~15, b"\0")


def data_ranges(driver=False):
    model = ram_plan.load() if driver else plan.load(TOOLS / "ram")
    return plan.data_ranges(model, plan.place(model))


def check_planned(sections, taken, driver=False):
    """The planned buffers (tools/ram) are empty sections of their own. Each
    lies in data RAM and over nothing else that the image uses."""
    ranges = data_ranges(driver) if sections else []
    for section in sections:
        start, end = section.address, section.address + section.size
        if section.flags != 3 or start % 4 or not any(low <= start and end <= high for low, high in ranges):
            raise ValueError(f"Invalid planned section {section.name}")
        if any(start < high and low < end for low, high in taken):
            raise ValueError(f"Planned section {section.name} overlaps")
        taken.append((start, end))


def encode(elf, *, cold=False):
    # Read allocated sections. A LOAD program header can also include the ELF
    # header and file padding below the loader's actual DRAM origin.
    program = xtensa_elf.Elf(elf)
    entry = program.entry
    if entry not in (IRAM + 12, LOADER_CODE + 4):
        raise ValueError("Expected a known entry")
    segments, bss, planned, occupied, mapped = [], [], [], [], {}
    sram0 = driver = None
    for section in program.sections:
        if not (section.flags & 2) or not section.size:  # SHF_ALLOC
            continue
        addr, off, size = section.address, section.offset, section.size
        if section.kind == xtensa_elf.NOBITS:  # Includes guard and stack in ram.ld.
            if section.name.startswith(".ram."):
                planned.append(section)
            else:
                bss.append((addr, addr + size))
            continue
        if section.kind != xtensa_elf.PROGBITS:
            raise ValueError("Invalid allocated ELF section")
        if any(off < end and start < off + size for start, end in occupied):
            raise ValueError("Overlapping ELF sections")
        occupied.append((off, off + size))
        if section.name in (".irom", ".drom"):
            executable = section.name == ".irom"
            if (not cold or entry != IRAM + 12 or section.name in mapped or
                    size % 16 or size > SLOT_SIZE - MAPPED_OFFSET or
                    bool(section.flags & 4) != executable or section.flags & 1):
                raise ValueError("Invalid mapped ELF section")
            mapped[section.name] = Segment(addr, program.contents(section))
            continue
        if section.name == ".sram0":
            if (not cold or entry != IRAM + 12 or sram0 or section.flags & 1 or not section.flags & 4 or
                    not SRAM0[0] <= addr <= addr + size <= SRAM0[1]):
                raise ValueError("Invalid SRAM0 section")
            if addr % 4 or size % 4:
                raise ValueError("SRAM0 takes whole words only")
            sram0 = Segment(addr, program.contents(section))
            continue
        if section.name == ".vendor_data":
            if not cold or entry != IRAM + 12 or driver:
                raise ValueError("Invalid data of the closed driver")
            driver = section
            planned.append(section)
            continue
        if size > 65536 or bool(section.flags & 4) != (addr in (IRAM, LOADER_CODE)):
            raise ValueError("Invalid executable section")
        segments.append(Segment(addr, program.contents(section)))
    if len(segments) != 2:
        raise ValueError("Expected data and code")
    segments.sort()
    loader = entry == LOADER_CODE + 4
    if mapped:
        if set(mapped) != {".irom", ".drom"}:
            raise ValueError("Incomplete mapping")
        text, constants = mapped[".irom"], mapped[".drom"]
        payload = text.data + constants.data + carried(program, sram0, DROM + len(text.data) + len(constants.data))
        payload += driver_data(program, driver, DROM + len(payload))
        pin = mapped_pin(payload)
        if (text.addr != IROM or constants.addr != DROM + len(text.data) or
                len(payload) > SLOT_SIZE - MAPPED_OFFSET or
                not segments[0].data.startswith(TAG + bytes(36))):
            raise ValueError("Invalid mapped layout")
        segments[0] = Segment(segments[0].addr, pin + segments[0].data[len(pin):])
    if sram0 and not mapped:
        raise ValueError("SRAM0 code outside a mapped primary")
    body = header(loader)
    for addr, data in segments:
        body += struct.pack("<II", addr, len(data)) + data
    raw = body + trailer(body, segments)
    if mapped:
        raw = raw.ljust(MAPPED_OFFSET, bytes([255])) + payload
    decode(raw, loader=loader, cold=cold)
    expected = []
    if loader and bss:
        # The menu clears its own workspace, above staging and below loader code.
        base = DRAM + MAPPED_OFFSET
        end = bss[0][1]
        if end % 4 or not base < end <= base + 32768:
            raise ValueError("Loader menu outside its workspace")
        expected = [(base, end)]
    if not loader:
        top, start = struct.unpack_from("<II", segments[1].data)
        expected.append((start, top))
    if bss != expected:
        raise ValueError("ELF BSS does not match startup")
    if planned:
        # Only the system that runs from flash sets the caches up for them.
        if not (cold and mapped and not loader):
            raise ValueError("Planned sections outside a mapped primary")
        data = segments[0]
        check_planned(planned, [(data.addr, data.addr + len(data.data))] + bss, bool(driver))
    return raw


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cold", action="store_true", help="use the flash boot BSS and stack limit")
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_bytes(encode(args.elf.read_bytes(), cold=args.cold))
