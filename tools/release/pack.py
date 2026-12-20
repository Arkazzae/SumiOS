#!/usr/bin/env python3
"""Makes the files of a release from a finished build, in build/release.

Run after building the firmware and the apps. Use --prepared with inputs from prepare.py on
a machine with Python alone. With --tag it also
checks that the tag, version.txt and the changelog agree. system.json describes the update for
devices; tools/release/sign.py signs it.
"""

import argparse
import hashlib
import json
import functools
import operator
import re
import shutil
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from flash_layout import FLASH, compose, partition_table, partitions
from prepare import check_key, hashes, prepare

BUILD = ROOT / "build"
OUT = BUILD / "release"
VERSION = r"\d+\.\d+\.\d+(-(alpha|beta|rc)\.\d+)?"
DESCRIPTION_AT = 0x20  # Of the system's image: a magic number, 12 bytes, and the version.
DESCRIPTION = 0xABCD5432
# Where releases are published, and the board they are made for. Every address is made from these.
REPOSITORY = "Arkazzae/SumiOS"
BOARD = "cardputer-adv"
# What a device reads of system.json, as components/update/include/update/update.h limits it.
TEXT_MAX, NOTES, NOTE_MAX = 2048, 4, 79


def changes(version):
    """The changelog's section of this version, or None."""
    text = (ROOT / "CHANGELOG.md").read_text()
    found = re.search(rf"^## {re.escape(version)} \(\d{{4}}-\d\d-\d\d\)\n(.*?)(?=^## |\Z)", text,
                      re.M | re.S)
    return found and found[1].strip()


def built_version(image):
    if int.from_bytes(image[DESCRIPTION_AT:DESCRIPTION_AT + 4], "little") != DESCRIPTION:
        sys.exit("build/sumios.bin has no description")
    return image[DESCRIPTION_AT + 16:DESCRIPTION_AT + 48].split(b"\0")[0].decode()


def api_range():
    """The app interfaces the system runs: RUN_API_MIN in run.h to SUMIOS_API in the sdk."""
    low = re.search(r"RUN_API_MIN = (\d+)",
                    (ROOT / "components/system/include/system/run.h").read_text())
    high = re.search(r"SUMIOS_API = (\d+)", (ROOT / "sdk/include/sumios/app.h").read_text())
    if not low or not high:
        sys.exit("RUN_API_MIN or SUMIOS_API is not where pack.py looks for them")
    return int(low[1]), int(high[1])


def shorten(line):
    """A line of the changelog as a note: plain text, at most NOTE_MAX bytes, cut at a word."""
    line = re.sub(r"\[([^]]*)\]\([^)]*\)", r"\1", line).replace("`", "")
    if len(line.encode()) <= NOTE_MAX:
        return line
    while len((line + "…").encode()) > NOTE_MAX:
        line = line.rsplit(" ", 1)[0].rstrip(",;:")
    return line + "…"


def notes(section):
    """The first lines of the changelog's section."""
    return [shorten(m[1]) for m in re.finditer(r"^- (.+)$", section or "", re.M)][:NOTES]


def description(version, image, section):
    """system.json: what a device needs to decide on this version and to check its image."""
    low, high = api_range()
    url = f"https://github.com/{REPOSITORY}/releases/download/v{version}/sumios-{version}.bin"
    text = json.dumps({"format": 1, "version": version, "board": BOARD, "api_min": low,
                       "api_max": high, "size": len(image),
                       "sha256": hashlib.sha256(image).hexdigest(), "url": url,
                       "notes": notes(section)}, indent=2, ensure_ascii=False) + "\n"
    if len(text.encode()) > TEXT_MAX:
        sys.exit(f"system.json would have {len(text.encode())} bytes, a device reads {TEXT_MAX}")
    return text


def check_image(raw, *, embedded=False):
    """Verify an S3 ROM envelope and digest, optionally inside a larger slot."""
    if (len(raw) < 80 or len(raw) % 16 or raw[0] != 0xe9 or not 1 <= raw[1] <= 16 or
            raw[2:4] != b"\x02\x3f" or raw[12:14] != b"\x09\0" or raw[23] != 1):
        sys.exit("Expected an S3 image with DIO, 8 MiB, 80 MHz and a digest")
    offset, checksum = 24, 0xef
    for _ in range(raw[1]):
        if offset + 8 > len(raw) - 32:
            sys.exit("Truncated segment header")
        size = struct.unpack_from("<I", raw, offset + 4)[0]
        offset += 8
        if size % 4 or size > len(raw) - offset - 32:
            sys.exit("Invalid S3 segment size")
        checksum = functools.reduce(operator.xor, raw[offset:offset + size], checksum)
        offset += size
    tail = bytes(15 - offset % 16) + bytes([checksum])
    if embedded:
        raw = raw[:offset + len(tail) + 32]
    if raw[offset:-32] != tail or hashlib.sha256(raw[:-32]).digest() != raw[-32:]:
        sys.exit("Bad S3 image trailer")


def full_image(path):
    """Everything a new device needs, from address 0 to the end of the flash."""
    layout = partitions(ROOT)
    loader = (BUILD / "bootloader/bootloader.bin").read_bytes()
    firmware = (BUILD / "sumios.bin").read_bytes()
    check_image(loader)
    check_image(firmware)
    if (BUILD / "partition_table/partition-table.bin").read_bytes() != partition_table(layout):
        sys.exit("Built partition table does not match partitions.csv")
    apps = (BUILD / "apps/apps.bin").read_bytes()
    if len(apps) != layout["apps"].size:
        sys.exit("Expected the full apps partition")
    if (BUILD / "ota_data_initial.bin").read_bytes() != b"\xff" * layout["otadata"].size:
        sys.exit("Expected empty OTA selection data")
    image = compose(layout, loader, {"system_a": firmware, "apps": apps}, table=True)
    path.write_bytes(image)
    if len(image) != FLASH or path.read_bytes() != image:
        sys.exit("Could not verify the full image")


def licences(version, prepared):
    if (BUILD / "CMakeCache.txt").exists():
        check_key(BUILD)
    inputs = (json.loads((BUILD / "firmware.json").read_text()) if prepared
              else prepare(ROOT, BUILD))
    text = inputs.get("licences")
    if (inputs.get("format") != 1 or inputs.get("version") != version or
            inputs.get("files") != hashes(BUILD) or not isinstance(text, str) or
            not text.startswith(f"SumiOS {version}: ") or not text.strip()):
        sys.exit("Firmware inputs and notices do not match this build")
    return text


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--tag", help="the tag this release is made from")
    parser.add_argument("--prepared", action="store_true", help="use the exported build and notices")
    args = parser.parse_args()

    version = (ROOT / "version.txt").read_text().strip()
    if not re.fullmatch(VERSION, version):
        sys.exit(f"version.txt says {version!r}, which is not a version")
    section = changes(version)
    if args.tag:
        if args.tag != "v" + version:
            sys.exit(f"the tag is {args.tag}, but version.txt says {version}")
        if not section:
            sys.exit(f"CHANGELOG.md has no `## {version} (date)` with changes")
    image = (BUILD / "sumios.bin").read_bytes()
    built = built_version(image)
    if built != version:
        sys.exit(f"build/ holds {built}, but version.txt says {version}")
    notices = licences(version, args.prepared)

    shutil.rmtree(OUT, ignore_errors=True)
    OUT.mkdir(parents=True)
    full_image(OUT / f"sumios-{version}-full.bin")
    for kind in ("bin", "elf"):
        shutil.copyfile(BUILD / f"sumios.{kind}", OUT / f"sumios-{version}.{kind}")
    (OUT / "system.json").write_text(description(version, image, section))
    (OUT / f"sumios-{version}-licences.txt").write_text(notices)
    sums = [f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in sorted(OUT.iterdir())]
    (OUT / "SHA256SUMS").write_text("".join(sums))
    install = (ROOT / "tools" / "release" / "install.md").read_text().replace("{version}", version)
    (OUT / "notes.md").write_text(f"{section or 'Not released.'}\n\n{install}")
    print("".join(sums), end="")


if __name__ == "__main__":
    main()
