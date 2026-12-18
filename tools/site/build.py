#!/usr/bin/env python3
"""Makes the installer page for one release in build/site, ready for GitHub Pages.

Give it a release folder, or a tag to download with `gh release download`. The full image is
checked against the release's SHA256SUMS and served from the page's own address, because GitHub's
release downloads do not allow a page elsewhere to read them. esptool-js comes from site/node_modules,
as `npm ci` in site/ installs it from the lockfile.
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
from pack import FLASH, REPOSITORY, VERSION  # noqa: E402

SITE = ROOT / "site"
OUT = ROOT / "build" / "site"
PAGE = ["index.html", "style.css", "install.js", "page.js", "texts.js", "md5.js"]
BRAND = {"wordmark-black.svg": "wordmark-black.svg", "wordmark-white.svg": "wordmark-white.svg",
         "screens/home-quiet.png": "screen.png"}
# What goes into the page from npm, and the licences it may come under. pako, which esptool-js
# compresses with, is MIT with a part under the zlib licence; both allow this.
PACKAGES = {"esptool-js": {"Apache-2.0"}, "pako": {"(MIT AND Zlib)", "MIT"}, "atob-lite": {"MIT"}}
LICENCE_FILE = re.compile(r"(licen[cs]e|copying)(\.\w+)?", re.I)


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


def licences(modules):
    """The licences of esptool-js and the packages it is built with, after checking that each is
    one this page takes."""
    pinned = json.loads((SITE / "package.json").read_text())["dependencies"]["esptool-js"]
    texts = []
    for name, allowed in PACKAGES.items():
        folder = modules / name
        if not folder.is_dir():
            fail(f"{folder} is missing: run `npm ci` in site/")
        info = json.loads((folder / "package.json").read_text())
        if info.get("license") not in allowed:
            fail(f"{name} comes under {info.get('license')}, which this page does not take")
        if name == "esptool-js" and info["version"] != pinned:
            fail(f"site/node_modules holds esptool-js {info['version']}, site/package.json pins "
                 f"{pinned}: run `npm ci` in site/")
        files = sorted(p for p in folder.iterdir() if LICENCE_FILE.fullmatch(p.name))
        if not files:
            fail(f"{name} has no licence file")
        for file in files:
            texts.append((f"{name} {info['version']}: {file.name}", file.read_text()))
    # pako's own licence file is MIT only, and the zlib licence is in the head of its zlib port.
    notice = []
    for line in (modules / "pako/lib/zlib/deflate.js").read_text().splitlines()[2:]:
        if not line.startswith("//"):
            break
        notice.append(line[3:])
    if not any("altered" in line.lower() for line in notice):
        fail("pako's zlib notice was not found")
    texts.append(("pako: the zlib licence of lib/zlib", "\n".join(notice)))
    return texts


def vendor(modules, out, texts):
    """esptool-js as the one module it publishes for browsers, and the licences of all it holds."""
    (out / "vendor").mkdir()
    shutil.copyfile(modules / "esptool-js" / "bundle.js", out / "vendor" / "esptool-js.js")
    rule = "=" * 100
    text = ["The page itself is part of SumiOS, under the MIT licence.\n"]
    text.append(f"\n{rule}\nSumiOS: LICENSE\n{rule}\n\n{(ROOT / 'LICENSE').read_text().rstrip()}\n")
    text.append("\nvendor/esptool-js.js is esptool-js by Espressif, built by them with the packages "
                "it uses. Their licences follow.\n")
    for title, body in texts:
        text.append(f"\n{rule}\n{title}\n{rule}\n\n{body.rstrip()}\n")
    (out / "licences.txt").write_text("".join(text))


def build(folder, modules, out):
    image, version = full_image(folder)
    digest = checked(image, folder / "SHA256SUMS")
    size = image.stat().st_size
    if size != FLASH:
        fail(f"{image.name} has {size} bytes, the flash {FLASH}")
    texts = licences(modules)

    shutil.rmtree(out, ignore_errors=True)
    out.mkdir(parents=True)
    for name in PAGE:
        shutil.copyfile(SITE / name, out / name)
    for source, name in BRAND.items():
        shutil.copyfile(ROOT / "brand" / source, out / name)
    vendor(modules, out, texts)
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
    parser.add_argument("--modules", type=Path, default=SITE / "node_modules",
                        help="where npm installed esptool-js")
    parser.add_argument("--out", type=Path, default=OUT, help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.release:
        return build(args.release, args.modules, args.out)
    with tempfile.TemporaryDirectory() as folder:
        download(args.tag, Path(folder))
        if full_image(Path(folder))[1] != args.tag.removeprefix("v"):
            fail(f"the full image of {args.tag} has another version in its name")
        build(Path(folder), args.modules, args.out)


if __name__ == "__main__":
    main()
