"""Validate a native factory archive before opening a serial port.

The independent SHA-256 supplied by the operator identifies a trusted build.
The internal checks detect mixed images and keep QEMU fixtures out of flash.
"""
import hashlib
import io
import json
from pathlib import Path
import struct
import sys
import zipfile
import zlib

from flash_layout import FLASH, PAGE, TABLE, compose, partition_table

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "targets/s3/boot"))
from disk import LAYOUT, check_pins
from image import MAPPED_OFFSET, decode
from bundle import FACTORY_IMAGE, NAMES, digest, native_image, source_keys
from build import HEADER, MAGIC, FORMAT


def packages(raw, primary, manifest):
    """Derive the pins from the actual flash pages, including their order."""
    found = {}
    at = 0
    while at < len(raw):
        if raw[at:at + 4] == b"\xff" * 4:
            at += PAGE
            continue
        magic, fmt, _, size, crc, *fields = HEADER.unpack_from(raw, at)
        name = fields[6].rstrip(b"\0").decode("ascii")
        if (magic != MAGIC or fmt != FORMAT or not HEADER.size <= size <= len(raw) - at
                or not name or name in found):
            raise ValueError("Invalid app header")
        blob = raw[at:at + size]
        if zlib.crc32(blob[16:]) != crc:
            raise ValueError("Invalid app CRC")
        found[name] = blob
        at += (size + PAGE - 1) // PAGE * PAGE
    expected = {name: {"launchable": name in NAMES, "sha256": digest(blob)}
                for name, blob in found.items()}
    if not set(NAMES) <= found.keys() or expected != manifest["packages"]:
        raise ValueError("Incorrect package catalog")
    if native_image(found, len(raw)) != raw:
        raise ValueError("Invalid cache layout or package tag")
    pins = b"".join(struct.pack("<9I", len(found[name]),
                                *struct.unpack(">8I", hashlib.sha256(found[name]).digest()))
                    for name in NAMES)
    if pins not in primary or digest(pins) != manifest["catalog_sha256"]:
        raise ValueError("App pins do not match firmware")
    return hashlib.sha256(pins).digest()


def validate(raw, manifest):
    if (manifest["format"] != 1 or manifest["channel"] != "native-factory"
            or manifest["target"] != "cardputer-adv" or manifest["machine"] != "esp32s3"
            or len(raw) != FLASH or manifest["bytes"] != FLASH or manifest["sha256"] != digest(raw)):
        raise ValueError("Expected a complete native Cardputer ADV factory image")
    offsets = {"loader": 0, "table": TABLE,
               **{name: LAYOUT[name].offset for name in ("system_a", "system_b", "apps")}}
    regions = manifest["regions"]
    if set(regions) != set(offsets):
        raise ValueError("Unexpected factory regions")
    parts = {}
    for name, at in offsets.items():
        region = regions[name]
        size = region["bytes"]
        if region["offset"] != at or not 0 < size <= FLASH - at:
            raise ValueError(f"Bad {name} bounds")
        parts[name] = raw[at:at + size]
        if region["sha256"] != digest(parts[name]):
            raise ValueError(f"Damaged {name}")
    loader, table = parts.pop("loader"), parts.pop("table")
    primary, rescue = parts["system_a"], parts["system_b"]
    if (table != partition_table(LAYOUT) or len(parts["apps"]) != LAYOUT["apps"].size
            or not MAPPED_OFFSET < len(primary) <= LAYOUT["system_a"].size - MAPPED_OFFSET
            or compose(LAYOUT, loader, parts, table=True) != raw):
        raise ValueError("Expected the factory layout with erased settings and OTA records")
    decode(loader, loader=True)
    check_pins(loader, primary, rescue)
    catalog = packages(parts["apps"], primary, manifest)
    version = manifest["source_version"].encode("ascii")
    keys = b"".join(key or bytes(65) for key in source_keys())
    if (not 0 < len(version) < 32 or version.ljust(32, b"\0") + catalog not in loader
            or not keys or keys not in loader or keys not in primary):
        raise ValueError("Factory loader, signing keys or version do not match")
    return raw


def read(path, sha256):
    # Bound both the file and every member before reading them. Never extract paths.
    limit = FLASH + (1 << 20)
    with path.open("rb") as file:
        data = file.read(limit + 1)
    if len(data) > limit or digest(data) != sha256.lower():
        raise ValueError("Factory archive SHA-256 mismatch")
    names = {FACTORY_IMAGE, "manifest.json", "licences.txt", "README.txt", "SHA256SUMS"}
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as archive:
            if len(archive.infolist()) != len(names) or set(archive.namelist()) != names:
                raise ValueError("Expected only the five native factory files")
            for item in archive.infolist():
                if (item.compress_type != zipfile.ZIP_STORED or item.flag_bits & 1
                        or item.file_size > (FLASH if item.filename == FACTORY_IMAGE else 1 << 20)):
                    raise ValueError("Unsupported factory archive entry")
            files = {name: archive.read(name) for name in names}
        sums = files.pop("SHA256SUMS").decode().splitlines()
        if sorted(sums) != sorted(f"{digest(blob)}  {name}" for name, blob in files.items()):
            raise ValueError("Invalid archive checksums")
        return validate(files[FACTORY_IMAGE], json.loads(files["manifest.json"]))
    except (AttributeError, KeyError, TypeError, struct.error, zipfile.BadZipFile) as error:
        raise ValueError("Malformed native factory archive") from error
