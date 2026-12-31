"""Make reproducible native archives for QEMU and Cardputer ADV test boards."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import re
import shutil
import sys
import tempfile
import zipfile

from disk import LAYOUT, OUT, programs
from flash_layout import TABLE, apps_identity, compose, partition_table
from emulator.run import all_packages
from catalog.bind import known
from build import image as app_partition, starter
from image import encode
from xtensa_elf import Elf

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/release"))
from public_keys import source_keys

DEST = OUT.parent / "sumios-s3-qemu.zip"
BOARD = OUT.parent / "cardputer/with-apps"
# vendor/fetch.py puts them there for a build with the closed driver.
ESPRESSIF = ROOT / "build/vendor/espressif"
VENDOR = json.loads((ROOT / "targets/s3/vendor/libs.json").read_text())
# The compiler's own libraries, whose notices come with it.
COMPILER = {"libgcc.a", "libm.a"}
DISK = "sumios-s3.raw"
FACTORY = DEST.with_name("sumios-s3-factory.zip")
FACTORY_IMAGE = "sumios-s3-factory.bin"
FACTORY_README = """SumiOS for the Cardputer ADV, experimental first installation

This unsigned image replaces all 8 MiB, including the bootloader, apps
and settings. Use a test device with the matching tools/s3_install.py
and a trusted SHA-256 of this entire archive. The installer saves a
private full backup before its first erase. A power cut can require
manual ROM download mode and a restore from the same computer.
See targets/s3/install.md for the procedure and current limitations.

This is not a microSD update.
"""
README = """SumiOS for the Cardputer ADV, native development build

This is an unsigned QEMU test disk. Keep it separate from installed
systems and OTA files. It has a different loader and storage format.
The test requires Espressif QEMU with its ESP32-S3 ROM. Run in this
directory with the virtual flash in snapshot mode.

qemu-system-xtensa -machine esp32s3 -nographic -monitor none -serial stdio -nic none -drive file=sumios-s3.raw,if=mtd,format=raw,snapshot=on

Look for @first, @interactive and @timer-ok on UART. The emulated board
has no physical keyboard or panel. See targets/s3/boot/README.md in
the SumiOS source for interactive controls and simulated input tests.
"""


def digest(data):
    return hashlib.sha256(data).hexdigest()


def names(elf):
    return {symbol.name for symbol in Elf(elf).symbols()}


def notice_of(file):
    """The entry of libs.json's notices for a fetched file, None for none."""
    found = [(len(start), i) for i, n in enumerate(VENDOR["notices"]) for start in n["covers"]
             if file == start or start.endswith("/") and file.startswith(start)]
    return VENDOR["notices"][max(found)[1]] if found else None


def driver_notices(elf):
    """What Espressif's closed drivers oblige an image that holds them to carry:
    whose they are and the licence, of the libraries and of wpa_supplicant. An
    entry's symbol says whether the image holds it, the Wi-Fi driver's if it
    names none."""
    held, texts = names(elf), []
    for n in VENDOR["notices"]:
        if n.get("symbol", "esp_wifi_init_internal") not in held:
            continue
        path = ESPRESSIF / n["text"]
        if not path.is_file():
            raise ValueError(f"The image holds {n['title']}, and {n['text']} is missing")
        text = path.read_text(errors="replace").rstrip()
        texts.append((n["title"], "\n".join(n["notice"]) + f"\n\n{text}\n"))
    return texts


def check_linked(elf, link_map):
    """Refuses an image with a library in it that no notice speaks of."""
    used = link_map[link_map.index("Linker script and memory map"):]
    ours = "vendor/espressif/"
    theirs = set()
    for path in sorted(set(re.findall(r"(\S+\.a)\([^()\s]+\)", used))):
        name = path.rpartition(ours)[2]
        if ours in path and notice_of(name):
            theirs.add(notice_of(name)["title"])
        elif ours in path or path.rpartition("/")[2] not in COMPILER:
            raise ValueError(f"{name} is linked, and vendor/libs.json has no notice for it")
    held = {title for title, _ in driver_notices(elf)}
    if not theirs <= held or bool(theirs) != bool(held):
        raise ValueError("The link map is not the one of this image")


def check_notices(elf, text):
    """Refuses licences.txt when it lacks one that this image needs."""
    mozilla = ROOT / "LICENSES/Mozilla-CA-MPL-2.0.txt"
    for title, needed in ((mozilla.name, mozilla.read_text()), *driver_notices(elf)):
        if needed.rstrip().encode() not in text:
            raise ValueError(f"licences.txt lacks {title}, and the image holds what it covers")


def notices(elf):
    compiler = shutil.which("xtensa-esp32s3-elf-gcc")
    if not compiler:
        raise ValueError("Put the standalone Xtensa compiler on PATH")
    licenses = Path(compiler).resolve().parents[1] / "share/licenses"
    files = [ROOT / "LICENSE", *(ROOT / "LICENSES" / name for name in (
        "AtkinsonHyperlegibleMono-OFL.txt", "BMI270-BSD-3-Clause.txt", "Inter-OFL.txt", "JetBrainsMono-OFL.txt",
        "Mozilla-CA-MPL-2.0.txt", "D3-Celestial-BSD-3-Clause.txt"))]
    files += [licenses / name for name in ("gcc/COPYING3", "gcc/COPYING.RUNTIME",
                                           "newlib/COPYING.NEWLIB", "picolibc/COPYING.picolibc")]
    parts = [(path.relative_to(next(p for p in (licenses, ROOT) if p in path.parents)),
              path.read_text(errors="replace").rstrip() + "\n") for path in files]
    return "\n".join(f"===== {title} =====\n\n{text}" for title, text in parts + driver_notices(elf)).encode()


def verify_primary(elf, primary, apps, extra=()):
    if encode(elf, cold=True) != primary:
        raise ValueError("Board ELF and primary image disagree")
    program = Elf(elf)
    keys = source_keys()
    if not keys or program.constant("KEYS") != b"".join(k or bytes(65) for k in keys):
        raise ValueError("Native build contains a test or unknown update key")
    symbols = names(elf)
    if "usb_model_setup" in symbols:
        raise ValueError("Test USB host in board firmware")
    if "__wrap_vault_random" in symbols:
        raise ValueError("Test entropy source in board firmware")
    if {"oeth_open", "oeth_close"} & symbols:
        raise ValueError("QEMU test Ethernet in board firmware")
    if not {"probe", "s3_home_render", "s3_key_event"} <= symbols or "s3_key_typing" in symbols:
        raise ValueError("Expected the interactive board firmware")
    if not {"vault_random", "s3_battery_yield", "vault_aes", "vault_sha"} <= symbols:
        raise ValueError("Expected the board entropy source and crypto engines")
    if not {"otg_read", "otg_write", "otg_start", "s3_hid_step", "os_turn"} <= symbols:
        raise ValueError("Expected the board USB and motion drivers")
    if not {"ncm_open", "s3_portal_step", "net_step", "portal_auth_pair", "tcp_input", "ip_input"} <= symbols:
        raise ValueError("Expected the native USB Portal")
    # The table ends with an empty row (bind.py), so it is never empty.
    if program.constant("known_apps") != known(apps, extra=extra) + bytes(52):
        raise ValueError("The table of official packages names other packages")


def verify_loader(elf, loader, version):
    if encode(elf) != loader:
        raise ValueError("Loader ELF and image disagree")
    program = Elf(elf)
    keys = source_keys()
    if not keys or program.constant("KEYS") != b"".join(k or bytes(65) for k in keys):
        raise ValueError("Loader contains a test or unknown update key")
    if program.constant("ota_identity") != version.encode().ljust(32, b"\0") + apps_identity():
        raise ValueError("Loader version or apps layout disagree")


def catalog():
    # The apps and their order come from the source manifests.
    # all_packages() checks the CRC, size and ID of every current package.
    return {name: (OUT / "apps" / f"{name}.app").read_bytes() for name in all_packages()}


def app_image(apps):
    raw = app_partition(starter(apps).values(), LAYOUT["apps"].size)
    if raw != (OUT / "apps/apps.bin").read_bytes():
        raise ValueError("Release app partition does not match the packages")
    if raw != (BOARD / "apps.bin").read_bytes():
        raise ValueError("The board's app partition is not the release's")
    return raw


def entries(*, factory=False):
    loader, slots = programs(BOARD)
    apps = catalog()
    elf = (BOARD / "primary.elf").read_bytes()
    verify_primary(elf, slots["system_a"], apps)
    check_linked(elf, (BOARD / "primary.map").read_text(errors="replace"))
    version = (ROOT / "version.txt").read_text().strip()
    verify_loader((BOARD / "loader.elf").read_bytes(), loader, version)
    slots["apps"] = app_image(apps)
    if len(slots["system_a"]) > LAYOUT["system_a"].size - 0x20000:
        raise ValueError("Primary image exceeds the native A/B slot")
    raw = compose(LAYOUT, loader, slots, table=factory)
    disk = FACTORY_IMAGE if factory else DISK
    parts = {"loader": loader, **slots}
    included = starter(apps)
    manifest = {
        "format": 1, "target": "cardputer-adv", "machine": "esp32s3",
        "channel": "native-factory" if factory else "native-qemu",
        "source_version": version, "known_sha256": digest(known(apps)),
        "bytes": len(raw), "sha256": digest(raw),
        "regions": {name: {"offset": 0 if name == "loader" else LAYOUT[name].offset,
                            "bytes": len(data), "sha256": digest(data)} for name, data in parts.items()},
        "packages": {name: digest(blob) for name, blob in apps.items()},
        # Only the starter is in flash. These lengths let the installer verify
        # the complete table of package digests without shipping the other apps.
        "store_sizes": {name: len(blob) for name, blob in apps.items() if name not in included},
    }
    if factory:
        table = partition_table(LAYOUT)
        manifest["regions"]["table"] = {"offset": TABLE, "bytes": len(table), "sha256": digest(table)}
    files = {disk: raw, "README.txt": (FACTORY_README if factory else README).encode(), "licences.txt": notices(elf),
             "manifest.json": (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode()}
    check_notices(elf, files["licences.txt"])
    files["SHA256SUMS"] = "".join(f"{digest(blob)}  {name}\n" for name, blob in files.items()).encode()
    return files


def archive(files):
    # Fixed timestamps, paths, permissions and ordering. Use stored entries
    # to keep the result independent of the host compression library.
    stream = io.BytesIO()
    with zipfile.ZipFile(stream, "w") as out:
        for name, blob in files.items():
            entry = zipfile.ZipInfo(name)
            entry.create_system = 3
            entry.external_attr = 0o100644 << 16
            out.writestr(entry, blob)
    return stream.getvalue()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="compare against the current board build")
    parser.add_argument("--factory", action="store_true", help="include the real partition table for first installation")
    args = parser.parse_args()
    dest = FACTORY if args.factory else DEST
    expected = archive(entries(factory=args.factory))
    if not args.check:
        with tempfile.TemporaryDirectory(dir=dest.parent) as tmp:
            path = Path(tmp) / dest.name
            path.write_bytes(expected)
            path.replace(dest)
    if dest.read_bytes() != expected:
        raise ValueError("Archive differs from the native board build")
    print(f"{digest(expected)}  {dest.name}")


if __name__ == "__main__":
    main()
