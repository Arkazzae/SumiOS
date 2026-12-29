#!/usr/bin/env python3
"""Makes the installer page for one release in build/site, ready for GitHub Pages.

Give it a release folder, or a tag to download with `gh release download`. The full image is
checked against the release's SHA256SUMS, and then as tools/s3_factory.py checks a build: the
layout, the loader, the system, the rescue image, the apps and the erased rest. An image of another
layout is refused. The page serves the image from its own
address, because GitHub's release downloads do not allow a page elsewhere to read them.
"""

import argparse
import hashlib
import json
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tools" / "release"))
import s3_factory  # noqa: E402
from pack import REPOSITORY, VERSION  # noqa: E402

SITE = ROOT / "site"
OUT = ROOT / "build" / "site"
PAGE = ["index.html", "style.css", "install.js", "page.js", "texts.js", "md5.js", "rom.js", "screen.png"]
BRAND = ["wordmark-black.svg", "wordmark-white.svg"]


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
                    "--pattern", "sumios-*-full.bin", "--pattern", "sumios-*-licences.txt",
                    "--pattern", "SHA256SUMS"], check=True)


def page(out):
    """The page without an image."""
    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    for name in PAGE:
        shutil.copyfile(SITE / name, out / name)
    for name in BRAND:
        shutil.copyfile(ROOT / "brand" / name, out / name)


def build(folder, out, index=s3_factory.INDEX):
    image, version = full_image(folder)
    licences = folder / f"sumios-{version}-licences.txt"
    if not licences.is_file():
        fail(f"{licences} is missing")
    digest = checked(image, folder / "SHA256SUMS")
    checked(licences, folder / "SHA256SUMS")
    try:
        manifest = s3_factory.examine(image.read_bytes(), index)
    except (ValueError, struct.error) as error:
        fail(f"{image.name} is not a full image of this system: {error}")
    if manifest["source_version"] != version:
        fail(f"{image.name} holds {manifest['source_version']}")

    page(out)
    shutil.copyfile(licences, out / "licences.txt")
    shutil.copyfile(image, out / image.name)
    # The page looks for the two systems at these places before it writes anything.
    places = {title: manifest["regions"][name]["offset"]
              for title, name in (("table", "table"), ("system", "system_a"), ("rescue", "system_b"))}
    release = {"version": version, "file": image.name, "size": manifest["bytes"], "sha256": digest,
               "places": places, "repository": REPOSITORY}
    (out / "release.json").write_text(json.dumps(release, indent=2) + "\n")
    print(f"build/site: SumiOS {version}, {image.name}, {digest}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    which = parser.add_mutually_exclusive_group(required=True)
    which.add_argument("--release", type=Path, help="a folder with the release's files")
    which.add_argument("--tag", help="a published release to download, such as v0.1.0-alpha.7")
    which.add_argument("--none", action="store_true", help="no published release: a page that says so")
    parser.add_argument("--out", type=Path, default=OUT, help=argparse.SUPPRESS)
    # For a test with apps that are not published yet.
    parser.add_argument("--index", type=Path, default=s3_factory.INDEX, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.none:
        page(args.out)
        (args.out / "release.json").write_text(json.dumps({"version": None, "repository": REPOSITORY}) + "\n")
        return print("build/site: no version")
    if args.release:
        return build(args.release, args.out, args.index)
    with tempfile.TemporaryDirectory() as folder:
        download(args.tag, Path(folder))
        if full_image(Path(folder))[1] != args.tag.removeprefix("v"):
            fail(f"the full image of {args.tag} has another version in its name")
        build(Path(folder), args.out)


if __name__ == "__main__":
    main()
