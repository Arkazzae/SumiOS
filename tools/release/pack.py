#!/usr/bin/env python3
"""Makes the files of a release from a finished build, in build/release.

Run it after `idf.py build` and `tools/apps/build.py`, in the same environment. With --tag it also
checks that the tag, version.txt and the changelog agree. system.json describes the update for
devices; tools/release/sign.py signs it.
"""

import argparse
import hashlib
import json
import os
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
# Where releases are published, and the board they are made for. Every address is made from these.
REPOSITORY = "Arkazzae/SumiOS"
BOARD = "cardputer-adv"
# What a device reads of system.json, as components/update/include/update/update.h limits it.
TEXT_MAX, NOTES, NOTE_MAX = 2048, 4, 79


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


LICENCE_FILE = re.compile(r"(licen[cs]e|copying)([._-].*)?", re.I)
NOT_SHIPPED = {"test", "tests", "test_apps", "host_test", "examples", "docs", "doc"}


def licences(path, version):
    """Every licence the files of a release come under, in one text: SumiOS, the parts in
    LICENSES/, and ESP-IDF with the licence files of each component the build used. A component
    takes its own as found near its top, so the list follows ESP-IDF without being kept by hand."""
    idf = Path(os.environ["IDF_PATH"]).resolve()
    parts = [("SumiOS", ROOT, ROOT / "LICENSE")]
    parts += [(p.stem, ROOT, p) for p in sorted((ROOT / "LICENSES").iterdir())]
    parts += [("ESP-IDF", idf, idf / "LICENSE"),
              ("ESP-IDF, its parts from others", idf, idf / "docs" / "en" / "COPYRIGHT.rst")]
    built = json.loads((BUILD / "project_description.json").read_text())
    for name in sorted(n for n in built["build_components"] if n):
        top = Path(built["build_component_info"][name]["dir"]).resolve()
        if idf not in top.parents:
            continue
        for folder, inner, files in os.walk(top):
            depth = len(Path(folder).relative_to(top).parts)
            inner[:] = [] if depth >= 3 else sorted(d for d in inner if d not in NOT_SHIPPED)
            parts += [(name, idf, Path(folder, f)) for f in sorted(files) if
                      LICENCE_FILE.fullmatch(f)]
    if not any(base == idf and file.relative_to(idf).parts[0] == "components"
               for _, base, file in parts):
        sys.exit("no licence file was found in the components of ESP-IDF")
    text = [f"SumiOS {version}: the licences of everything in its files.\n"]
    for title, base, file in parts:
        rule = "=" * 100
        text.append(f"\n{rule}\n{title}: {file.relative_to(base)}\n{rule}\n\n")
        text.append(file.read_text(errors="replace").rstrip() + "\n")
    path.write_text("".join(text))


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
    image = (BUILD / "sumios.bin").read_bytes()
    built = built_version(image)
    if built != version:
        sys.exit(f"build/ holds {built}, but version.txt says {version}")
    cache = BUILD / "CMakeCache.txt"
    if cache.exists() and re.search(r"^SUMIOS_TEST_KEY:\w+=.", cache.read_text(), re.M):
        sys.exit("build/ trusts the key of a test, so it cannot be released")

    shutil.rmtree(OUT, ignore_errors=True)
    OUT.mkdir(parents=True)
    full_image(OUT / f"sumios-{version}-full.bin")
    for kind in ("bin", "elf"):
        shutil.copyfile(BUILD / f"sumios.{kind}", OUT / f"sumios-{version}.{kind}")
    (OUT / "system.json").write_text(description(version, image, section))
    licences(OUT / f"sumios-{version}-licences.txt", version)
    sums = [f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in sorted(OUT.iterdir())]
    (OUT / "SHA256SUMS").write_text("".join(sums))
    install = (ROOT / "tools" / "release" / "install.md").read_text().replace("{version}", version)
    (OUT / "notes.md").write_text(f"{section or 'Not released.'}\n\n{install}")
    print("".join(sums), end="")


if __name__ == "__main__":
    main()
