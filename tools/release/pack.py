#!/usr/bin/env python3
"""Makes the files of a release from a finished build, in build/release.

Run it after `idf.py build` and `tools/apps/build.py`, in the same environment. With --tag it also
checks that the tag, version.txt and the changelog agree.
"""

import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BUILD = ROOT / "build"
OUT = BUILD / "release"
FLASH = 0x800000
VERSION = r"\d+\.\d+\.\d+(-(alpha|beta|rc)\.\d+)?"
DESCRIPTION_AT = 0x20  # Of the system's image: a magic number, 12 bytes, and the version.
DESCRIPTION = 0xABCD5432


def partition(name):
    for line in (ROOT / "partitions.csv").read_text().splitlines():
        cells = [c.strip() for c in line.split(",")]
        if cells[0] == name:
            return int(cells[3], 0)
    sys.exit(f"partitions.csv has no `{name}`")


def changes(version):
    """The changelog's section of this version, or None."""
    text = (ROOT / "CHANGELOG.md").read_text()
    found = re.search(rf"^## {re.escape(version)} \(\d{{4}}-\d\d-\d\d\)\n(.*?)(?=^## |\Z)", text,
                      re.M | re.S)
    return found and found[1].strip()


def built_version(image):
    if int.from_bytes(image[DESCRIPTION_AT:DESCRIPTION_AT + 4], "little") != DESCRIPTION:
        sys.exit("build/cardos.bin has no description")
    return image[DESCRIPTION_AT + 16:DESCRIPTION_AT + 48].split(b"\0")[0].decode()


def full_image(path):
    """Everything a new device needs, from address 0 to the end of the flash."""
    args = json.loads((BUILD / "flasher_args.json").read_text())
    files = {int(at, 0): BUILD / name for at, name in args["flash_files"].items()}
    files[partition("apps")] = BUILD / "apps" / "apps.bin"
    subprocess.run([sys.executable, "-m", "esptool", "--chip", "esp32s3", "merge-bin", "-o",
                    str(path), *args["write_flash_args"],
                    *(str(x) for at in sorted(files) for x in (hex(at), files[at]))],
                   check=True, stdout=subprocess.DEVNULL)
    image = path.read_bytes()
    if len(image) != FLASH:
        sys.exit(f"the full image has {len(image)} bytes, the flash {FLASH}")
    for at, name in files.items():
        data = name.read_bytes()
        if image[at:at + len(data)] != data:
            sys.exit(f"the full image does not hold {name.name} at {at:#x}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--tag", help="the tag this release is made from")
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
    built = built_version((BUILD / "cardos.bin").read_bytes())
    if built != version:
        sys.exit(f"build/ holds {built}, but version.txt says {version}")

    shutil.rmtree(OUT, ignore_errors=True)
    OUT.mkdir(parents=True)
    full_image(OUT / f"cardos-{version}-full.bin")
    for kind in ("bin", "elf"):
        shutil.copyfile(BUILD / f"cardos.{kind}", OUT / f"cardos-{version}.{kind}")
    sums = [f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in sorted(OUT.iterdir())]
    (OUT / "SHA256SUMS").write_text("".join(sums))
    install = (ROOT / "tools" / "release" / "install.md").read_text().replace("{version}", version)
    (OUT / "notes.md").write_text(f"{section or 'Not released.'}\n\n{install}")
    print("".join(sums), end="")


if __name__ == "__main__":
    main()
