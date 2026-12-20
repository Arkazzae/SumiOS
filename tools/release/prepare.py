"""Export the release firmware and its notices at the end of the legacy build."""
import hashlib
import json
import os
from pathlib import Path
import re
import sys

FILES = ("bootloader/bootloader.bin", "partition_table/partition-table.bin",
         "ota_data_initial.bin", "sumios.bin", "sumios.elf")


def hashes(build):
    return {name: hashlib.sha256((build / name).read_bytes()).hexdigest() for name in FILES}


def check_key(build):
    if re.search(r"^SUMIOS_TEST_KEY:\w+=.", (build / "CMakeCache.txt").read_text(), re.M):
        sys.exit("This build trusts a test key and cannot be released")


LICENCE_FILE = re.compile(r"(licen[cs]e|copying)([._-].*)?", re.I)
NOT_SHIPPED = {"test", "tests", "test_apps", "host_test", "examples", "docs", "doc"}


def notices(root, build, version):
    """Every licence the files of a release come under, in one text: SumiOS, the parts in
    LICENSES/, and ESP-IDF with the licence files of each component the build used. A component
    takes its own as found near its top, so the list follows ESP-IDF without being kept by hand."""
    built = json.loads((build / "project_description.json").read_text())
    idf = Path(built["idf_path"]).resolve(strict=True)
    parts = [("SumiOS", root, root / "LICENSE")]
    parts += [(p.stem, root, p) for p in sorted((root / "LICENSES").iterdir())]
    parts += [("ESP-IDF", idf, idf / "LICENSE"),
              ("ESP-IDF, its parts from others", idf, idf / "docs" / "en" / "COPYRIGHT.rst")]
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
    return "".join(text)


def prepare(root, build):
    check_key(build)
    version = (root / "version.txt").read_text().strip()
    return {"format": 1, "version": version, "files": hashes(build),
            "licences": notices(root, build, version)}


if __name__ == "__main__":
    root = Path(__file__).resolve().parents[2]
    build = root / "build"
    (build / "firmware.json").write_text(json.dumps(prepare(root, build), ensure_ascii=False) + "\n")
