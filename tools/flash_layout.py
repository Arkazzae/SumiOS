"""The Cardputer's 8 MiB flash layout, shared by builds and offline boot tests."""
import hashlib
import re
import struct
import zipimport
from pathlib import Path
from typing import NamedTuple

ROOT = Path(__file__).resolve().parents[1]
FLASH, SECTOR, PAGE = 8 << 20, 4096, 65536
TABLE = 0x8000
TYPES = {("data", "ota"): (1, 0), ("data", "nvs"): (1, 2), ("data", "coredump"): (1, 3),
         ("data", "0x40"): (1, 0x40), ("app", "ota_0"): (0, 0x10), ("app", "ota_1"): (0, 0x11)}


class Partition(NamedTuple):
    offset: int
    size: int
    kind: int
    subtype: int


CATALOG = "targets/s3/boot/catalog/apps.inc"


def source(name, root=ROOT):
    """Read the same layout inputs from a checkout or the standalone installer."""
    if root == ROOT and isinstance(__loader__, zipimport.zipimporter):
        return __loader__.get_data(name).decode("utf-8")
    return (root / name).read_text()


def native_apps():
    yield "qr"
    for line in source(CATALOG).splitlines():
        match = re.fullmatch(r"S3_PACKAGE\(([a-z]+), ([A-Z]+)\)", line)
        if not match or match[1].upper() != match[2]:
            raise ValueError(f"Bad native package declaration: {line!r}")
        yield match[1]


def partitions(root=ROOT):
    result = {}
    end = TABLE + SECTOR
    for line in source("partitions.csv", root).splitlines():
        line = line.partition("#")[0].strip()
        if not line:
            continue
        name, kind, subtype, offset, size = (c.strip() for c in line.split(","))
        if not name or len(name.encode("ascii")) > 15 or name in result or (kind, subtype) not in TYPES:
            raise ValueError(f"Unknown or duplicate partition: {line}")
        at, length = int(offset, 0), int(size, 0)
        align = PAGE if kind == "app" or name == "apps" else SECTOR
        if at < end or at % align or length <= 0 or length % align or at + length > FLASH:
            raise ValueError(f"Invalid partition bounds: {line}")
        result[name] = Partition(at, length, *TYPES[kind, subtype])
        end = at + length
    if not result:
        raise ValueError("Empty partition layout")
    return result


def apps_identity(layout=None):
    """What a native update and its loader must agree on about apps: the
    format and place of the apps partition, never which apps it holds.
    Raise the number when new firmware could not read the old partition."""
    apps = (layout or partitions())["apps"]
    return hashlib.sha256(b"SumiOS S3 apps 1" + struct.pack("<III", apps.offset, apps.size, PAGE)).digest()


def partition_table(layout):
    """Compatibility with the table on devices using the two OTA slots."""
    entries = b"".join(struct.pack("<HBBII16sI", 0x50aa, p.kind, p.subtype, p.offset,
                                   p.size, name.encode("ascii"), 0) for name, p in layout.items())
    if len(entries) + 32 > 0xc00:
        raise ValueError("Partition table is too large")
    trailer = b"\xeb\xeb" + b"\xff" * 14 + hashlib.md5(entries, usedforsecurity=False).digest()
    return (entries + trailer).ljust(0xc00, b"\xff")


def compose(layout, loader, contents, *, table=False):
    """Place binaries in named regions, leaving gaps and unoccupied bytes erased."""
    if not 0 < len(loader) <= TABLE:
        raise ValueError("Invalid loader size")
    image = bytearray(b"\xff") * FLASH
    image[:len(loader)] = loader
    if table:
        raw = partition_table(layout)
        image[TABLE:TABLE + len(raw)] = raw
    for name, raw in contents.items():
        if name not in layout or not 0 < len(raw) <= layout[name].size:
            raise ValueError(f"Invalid or oversized flash payload for {name}")
        at = layout[name].offset
        image[at:at + len(raw)] = raw
    return bytes(image)
