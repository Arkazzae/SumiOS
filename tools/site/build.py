#!/usr/bin/env python3
"""Makes the installer page for one release in build/site, ready for GitHub Pages.

Give it a release folder, or a tag to download with `gh release download`. The full image is
checked against the release's SHA256SUMS and served from the page's own address, because GitHub's
release downloads do not allow a page elsewhere to read them.
"""

import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools" / "release"))
from pack import FLASH, REPOSITORY, VERSION, check_image  # noqa: E402
from flash_layout import TABLE, partition_table, partitions  # noqa: E402

SITE = ROOT / "site"
OUT = ROOT / "build" / "site"
PAGE = ["index.html", "style.css", "install.js", "page.js", "texts.js", "md5.js", "rom.js"]
BRAND = {"wordmark-black.svg": "wordmark-black.svg", "wordmark-white.svg": "wordmark-white.svg",
         "screens/home-quiet.png": "screen.png"}


def fail(message):
    sys.exit(f"build.py: {message}")


def full_image(folder):
    """The full image in a release folder, and its version."""
    found = [p for p in folder.glob("sumios-*-full.bin")
             if re.fullmatch(rf"sumios-({VERSION})-full\.bin", p.name)]
    if len(found) != 1:
        fail(f"{folder} should hold one sumios-<version>-full.bin, it holds {len(found)}")
    return found[0], re.fullmatch(rf"sumios-({VERSION})-full\.bin", found[0].name)[1]


def checked(image, sums):
    """The image's SHA-256, if SHA256SUMS lists the same one for it."""
    if not sums.exists():
        fail(f"{sums} is missing")
    listed = {}
    for line in sums.read_text().splitlines():
        parts = line.split()
        if len(parts) == 2:
            listed[parts[1].lstrip("*")] = parts[0].lower()
    if image.name not in listed:
        fail(f"SHA256SUMS does not list {image.name}")
    digest = hashlib.sha256(image.read_bytes()).hexdigest()
    if digest != listed[image.name]:
        fail(f"{image.name} has SHA-256 {digest}, but SHA256SUMS says {listed[image.name]}")
    return digest


def download(tag, folder):
    subprocess.run(["gh", "release", "download", tag, "--repo", REPOSITORY, "--dir", str(folder),
                    "--pattern", "sumios-*-full.bin", "--pattern", "SHA256SUMS"], check=True)


def validate(data):
    layout = partitions()
    table = partition_table(layout)
    if data[TABLE:TABLE + len(table)] != table:
        fail("Unexpected Cardputer partition table")
    check_image(data[:TABLE], embedded=True)
    slot = layout["system_a"]
    check_image(data[slot.offset:slot.offset + slot.size], embedded=True)


def build(folder, out):
    image, version = full_image(folder)
    digest = checked(image, folder / "SHA256SUMS")
    size = image.stat().st_size
    if size != FLASH:
        fail(f"{image.name} has {size} bytes, the flash {FLASH}")
    validate(image.read_bytes())

    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    for name in PAGE:
        shutil.copyfile(SITE / name, out / name)
    for source, name in BRAND.items():
        shutil.copyfile(ROOT / "brand" / source, out / name)
    shutil.copyfile(ROOT / "LICENSE", out / "licences.txt")
    shutil.copyfile(image, out / image.name)
    release = {"version": version, "file": image.name, "size": size, "sha256": digest,
               "repository": REPOSITORY}
    (out / "release.json").write_text(json.dumps(release, indent=2) + "\n")
    print(f"build/site: SumiOS {version}, {image.name}, {digest}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    which = parser.add_mutually_exclusive_group(required=True)
    which.add_argument("--release", type=Path, help="a folder with the release's files")
    which.add_argument("--tag", help="a published release to download, such as v0.1.0-alpha.3")
    parser.add_argument("--out", type=Path, default=OUT, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.release:
        return build(args.release, args.out)
    with tempfile.TemporaryDirectory() as folder:
        download(args.tag, Path(folder))
        if full_image(Path(folder))[1] != args.tag.removeprefix("v"):
            fail(f"the full image of {args.tag} has another version in its name")
        build(Path(folder), args.out)


if __name__ == "__main__":
    main()
