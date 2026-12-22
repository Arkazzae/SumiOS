#!/usr/bin/env python3
"""Makes the files of a release that need no key, in build/release.

    make s3-release              builds the system and runs this
    make s3-release TAG=v1.2.0   also checks what a release from that tag needs

Everything comes from the build in build/s3/cardputer/with-apps. The full image is the one the
installer carries, checked as the installer checks it. With --tag the tag, version.txt and the
changelog have to agree, and every app in the image has to be the published package.
tools/release/sign.py then adds the update file, its description and the final SHA256SUMS.
"""

import argparse
import functools
import hashlib
import io
import json
import operator
import re
import shutil
import struct
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from native import VERSION  # noqa: E402
from flash_layout import FLASH  # noqa: E402

OUT = ROOT / "build/release"
# Where releases are published. Every address is made from it.
REPOSITORY = "Arkazzae/SumiOS"
BOARD = "cardputer-adv"  # Of the lists in updates/.
# What a device reads of system.json, as components/update/include/update/update.h limits it.
TEXT_MAX, NOTES, NOTE_MAX = 2048, 4, 79
SUMS = "SHA256SUMS"
# How the system says its version to the Portal (targets/s3/net/http.c).
SAID = re.compile(rb'"version":"([^"]*)","language":')


def current_version():
    version = (ROOT / "version.txt").read_text().strip()
    if not re.fullmatch(VERSION, version):
        sys.exit(f"version.txt says {version!r}, which is not a version")
    return version


def changes(version):
    """The changelog's section of this version, or None."""
    text = (ROOT / "CHANGELOG.md").read_text()
    found = re.search(rf"^## {re.escape(version)} \(\d{{4}}-\d\d-\d\d\)\n(.*?)(?=^## |\Z)", text,
                      re.M | re.S)
    return found and found[1].strip()


def api_range():
    """The app interfaces the system runs: only the SDK's own, as targets/s3/card/apps.c says."""
    api = re.search(r"SUMIOS_API = (\d+)", (ROOT / "sdk/include/sumios/app.h").read_text())
    library = (ROOT / "targets/s3/card/apps.c").read_text()
    if not api or ".api_min = SUMIOS_API, .api_max = SUMIOS_API," not in library:
        sys.exit("The range of app interfaces is not where pack.py looks for it")
    return int(api[1]), int(api[1])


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


def said_version(primary, version):
    """The version the system itself shows, which no pin of the loader covers."""
    said = {found.decode(errors="replace") for found in SAID.findall(primary)}
    if said != {version}:
        raise ValueError(f"The system says it is {sorted(said)}, but version.txt says {version}")


def unpublished(packages, root=ROOT):
    """The apps of the image that are not the package published under their version."""
    from bundle import OUT as BUILT
    from build import HEADER
    result = []
    for name, digest in packages.items():
        raw = (BUILT / "apps" / f"{name}.app").read_bytes()
        version = HEADER.unpack_from(raw)[13].rstrip(b"\0").decode("ascii")
        stored = root / "store" / name / f"{version}.app"
        if hashlib.sha256(raw).hexdigest() != digest:
            raise ValueError(f"The package of {name} changed during packing")
        if not stored.is_file():
            result.append(f"{name} {version} is not published")
        elif stored.read_bytes() != raw:
            result.append(f"{name} {version} is not the package published as {version}")
    return result


def release(version):
    """The native build's files by their name, and its manifest. Raises ValueError when the parts
    are not from one build of this version, or trust any other key."""
    import bundle
    import installer
    from image import encode

    packed = installer.package()  # Checks the whole build, and the image as the installer does.
    with zipfile.ZipFile(io.BytesIO(packed)) as archive:
        full = archive.read(bundle.FACTORY_IMAGE)
        manifest = json.loads(archive.read("manifest.json"))
        licences = archive.read("licences.txt")
    if manifest["source_version"] != version:
        raise ValueError(f"The build is {manifest['source_version']}, not {version}")
    # The files on disk once more: nothing may have changed since the checks above.
    parts = {"loader": "loader", "system_a": "primary", "system_b": "rescue", "apps": "apps"}
    for region, name in parts.items():
        raw = (bundle.BOARD / f"{name}.bin").read_bytes()
        at = manifest["regions"][region]["offset"]
        if bundle.digest(raw) != manifest["regions"][region]["sha256"] or full[at:at + len(raw)] != raw:
            raise ValueError(f"{name}.bin is not the one in the full image")
        if region == "system_a":
            primary = raw
    elf = (bundle.BOARD / "primary.elf").read_bytes()
    if encode(elf, cold=True) != primary or len(full) != FLASH:
        raise ValueError("The symbols are not from the system in the full image")
    said_version(primary, version)
    if b"Mozilla-CA-MPL-2.0" not in licences:
        raise ValueError("The licence of the Mozilla roots is missing")
    title = f"SumiOS {version}: the licences of everything in its files.\n\n".encode()
    return {f"sumios-{version}-full.bin": full, f"sumios-{version}-install.pyz": packed,
            f"sumios-{version}.elf": elf, f"sumios-{version}-licences.txt": title + licences}, manifest


def sums(files):
    return "".join(f"{hashlib.sha256(files[name]).hexdigest()}  {name}\n" for name in sorted(files))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--tag", help="the tag this release is made from")
    args = parser.parse_args()

    shutil.rmtree(OUT, ignore_errors=True)  # No file of an earlier try may be taken for this one's.
    version = current_version()
    section = changes(version)
    if args.tag:
        if args.tag != "v" + version:
            sys.exit(f"the tag is {args.tag}, but version.txt says {version}")
        if not section:
            sys.exit(f"CHANGELOG.md has no `## {version} (date)` with changes")
    try:
        files, manifest = release(version)
        waiting = unpublished(manifest["packages"])
    except (OSError, ValueError) as error:
        sys.exit(f"pack.py: {error}")
    if waiting and args.tag:
        sys.exit("pack.py: publish the apps first (tools/apps/publish.py):\n  " + "\n  ".join(waiting))

    OUT.mkdir(parents=True)
    for name, raw in files.items():
        (OUT / name).write_bytes(raw)
        if (OUT / name).read_bytes() != raw:
            sys.exit(f"Could not verify {name}")
    (OUT / SUMS).write_text(sums(files))
    install = (ROOT / "tools/release/install.md").read_text().replace("{version}", version)
    (OUT / "notes.md").write_text(f"{section or 'Not released.'}\n\n{install}")
    print(sums(files), end="")
    if waiting:
        print("Not ready for a tag:\n  " + "\n  ".join(waiting))


if __name__ == "__main__":
    main()
