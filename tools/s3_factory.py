"""Validate a native factory archive before opening a serial port.

The independent SHA-256 supplied by the operator identifies a trusted build.
The internal checks detect mixed images and keep QEMU fixtures out of flash.
"""
import io
import json
from pathlib import Path
import struct
import sys
import zipfile
import zlib

from flash_layout import FLASH, PAGE, TABLE, apps_identity, compose, partition_table

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "targets/s3/boot"))
from disk import LAYOUT, check_pins
from image import MAPPED_OFFSET, decode
from bundle import FACTORY_IMAGE, digest, known, source_keys
from build import HEADER, MAGIC, FORMAT, image, Refused, starter


def scan(raw):
    """Read the apps from the actual flash pages, as the library does."""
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
    return found


def store_rows(manifest):
    for name, size in manifest.get("store_sizes", {}).items():
        yield name, size, manifest["packages"][name]


def packages(raw, primary, manifest):
    """The apps by name, after checking them against the manifest and the system's table."""
    found = scan(raw)
    extra = manifest.get("store_sizes", {})
    pins = manifest["packages"]
    if (not found or found.keys() & extra.keys() or found.keys() | extra.keys() != pins.keys()
            or any(pins[name] != digest(blob) for name, blob in found.items())):
        raise ValueError("Unexpected apps")
    if image(found.values(), len(raw)) != raw:
        raise ValueError("Unexpected bytes between the apps")
    if extra:
        try:
            expected = starter(pins)
        except Refused as error:
            raise ValueError("Missing preinstalled apps") from error
        if list(found) != list(expected):
            raise ValueError("Unexpected preinstalled apps")
    rows = known(found, extra=store_rows(manifest))
    if rows not in primary or digest(rows) != manifest["known_sha256"]:
        raise ValueError("The firmware's table names other packages")
    return found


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
    packages(parts["apps"], primary, manifest)
    version = manifest["source_version"].encode("ascii")
    keys = b"".join(key or bytes(65) for key in source_keys())
    if (not 0 < len(version) < 32 or version.ljust(32, b"\0") + apps_identity(LAYOUT) not in loader
            or not keys or keys not in loader or keys not in primary):
        raise ValueError("Factory loader, signing keys or version do not match")
    return raw


def length(raw):
    """Bytes of the image at the start of `raw`, with its mapped payload."""
    end = 24
    for _ in range(2):
        end += 8 + int.from_bytes(raw[end + 4:end + 8], "little")
    end = (end + 16 & ~15) + 32  # Padding, checksum and SHA-256.
    if raw[32:40] == b"S3MAP001":
        end = MAPPED_OFFSET + int.from_bytes(raw[40:44], "little")
    return end


def examine(raw, index=None):
    """Check a full image that comes without its manifest, as a release has it. Every check of an
    archive is made, but the parts and the version are found in the image itself. `index` is
    sumios.json unless the build has apps that are not published yet."""
    table = partition_table(LAYOUT)
    if len(raw) != FLASH:
        raise ValueError(f"The image has {len(raw)} bytes, the flash {FLASH}")
    if raw[TABLE:TABLE + len(table)] != table:
        raise ValueError("The image has another flash layout")
    sizes = {"loader": length(raw), "table": len(table), "apps": LAYOUT["apps"].size}
    for name, title in (("system_a", "system"), ("system_b", "rescue")):
        at, size, *_ = LAYOUT[name]
        sizes[name] = length(raw[at:at + size])
        if not 0 < sizes[name] <= size:
            raise ValueError(f"No {title} image where this layout has it")
    if sizes["loader"] > TABLE:
        raise ValueError("No loader where this layout has it")
    offsets = {"loader": 0, "table": TABLE, **{name: LAYOUT[name].offset for name in ("system_a", "system_b", "apps")}}
    parts = {name: raw[at:at + sizes[name]] for name, at in offsets.items()}
    before, found, _ = parts["loader"].partition(apps_identity(LAYOUT))
    if not found:
        raise ValueError("The loader is not one of this layout")
    apps = scan(parts["apps"])
    # known() also folds in the signed list. Once that list is current,
    # even known(starter) names every optional app. Only the flash pages
    # tell us which packages from the release index are preinstalled.
    index = index or json.loads((ROOT / "sumios.json").read_text())
    extra = {a["id"]: a["versions"][0] for a in index["apps"] if a["id"] not in apps}
    manifest = {
        "format": 1, "channel": "native-factory", "target": "cardputer-adv", "machine": "esp32s3",
        "bytes": len(raw), "sha256": digest(raw),
        "source_version": before[-32:].rstrip(b"\0").decode("ascii"),
        "regions": {name: {"offset": at, "bytes": sizes[name], "sha256": digest(parts[name])}
                    for name, at in offsets.items()},
        "packages": {name: digest(blob) for name, blob in apps.items()},
    }
    manifest["store_sizes"] = {name: v["size"] for name, v in extra.items()}
    manifest["packages"].update({name: v["sha256"] for name, v in extra.items()})
    manifest["known_sha256"] = digest(known(apps, extra=store_rows(manifest)))
    validate(raw, manifest)
    return manifest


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
