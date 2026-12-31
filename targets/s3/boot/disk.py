"""Run cold-boot tests using disposable QEMU block devices."""
import argparse
import hashlib
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
sys.path.insert(0, str(HERE.parents[2] / "tools"))
from image import decode
from flash_layout import compose, partitions

OUT = HERE.parents[2] / "build/s3/boot"
LAYOUT = partitions()
PRIMARY = LAYOUT["system_a"].offset
RESCUE = LAYOUT["system_b"].offset
APPS = LAYOUT["apps"].offset


def checked(folder, name):
    raw = (folder / f"{name}.bin").read_bytes()
    try:
        decode(raw, loader=name == "loader", cold=True)
    except ValueError as error:
        raise ValueError(f"{name}: {error}") from error
    return raw


def programs(folder):
    loader = checked(folder, "loader")
    primary = checked(folder, "primary")
    rescue = checked(folder, "rescue")
    check_pins(loader, primary, rescue)
    return loader, {"system_a": primary, "system_b": rescue}


def check_pins(loader, primary, rescue):
    for name, payload in (("primary", primary), ("rescue", rescue)):
        size = decode(payload, cold=True).resident_size
        digest = hashlib.sha256(payload[:size]).digest()
        pin = struct.pack("<9I", size, *struct.unpack(">8I", digest))
        if name == "rescue" and size != len(rescue):
            raise ValueError("The rescue must run entirely in RAM")
        if pin not in loader:
            raise ValueError("Loader and test images are from different builds")


def window_fixture(directory):
    root = OUT.parent / "window"
    loader, images = programs(root)
    a, b = ((root / f"app_{variant}.bin").read_bytes() for variant in "AB")
    corrupt = bytearray(b)
    corrupt[-1] ^= 1
    data, bss = bytearray(a), bytearray(b)
    # Each invalid header would pass a 32-bit check based on adding sizes.
    struct.pack_into("<I", data, 20, 0xfffffffc)
    struct.pack_into("<I", data, 28, len(data) + 4)
    struct.pack_into("<I", bss, 32, 0xffffffff)
    for blob in (data, bss):
        struct.pack_into("<I", blob, 40, 0)
        struct.pack_into("<I", blob, 40, zlib.crc32(blob))
    images["apps"] = b"".join(v.ljust(65536, b"\xff") for v in (a, b, corrupt, data, bss))
    (directory / "window.raw").write_bytes(compose(LAYOUT, loader, images))


def multipage_fixture(directory):
    sys.path.insert(0, str(HERE.parents[2] / "tests/device/multipage"))
    from fixture import partition
    root = OUT.parent / "multipage"
    loader, images = programs(root)
    images["apps"] = partition(root / "apps", LAYOUT["apps"].size)
    (directory / "multipage.raw").write_bytes(compose(LAYOUT, loader, images))


def card_apps_fixture(directory):
    """The card apps test: the card's first sectors after the rescue image,
    and its apps partition."""
    root = OUT.parent / "card_apps"
    loader, images = programs(root)
    card = (root / "card.img").read_bytes()
    at = 0x3a0000 - RESCUE
    if len(images["system_b"]) > at or at + len(card) > LAYOUT["system_b"].size:
        raise ValueError("The card does not fit after the rescue image")
    images["system_b"] = images["system_b"].ljust(at, b"\xff") + card
    images["apps"] = (root / "apps.bin").read_bytes()
    (directory / "card-apps.raw").write_bytes(compose(LAYOUT, loader, images))


def guest_fixture(directory):
    """The file of another firmware where the library's last pages would be, and its length before it."""
    root = OUT.parent / "guest"
    loader, images = programs(root)
    raw = bytearray(compose(LAYOUT, loader, images, table=True))
    file, at = (root / "file.bin").read_bytes(), 0x780000
    raw[at - 4:at] = struct.pack("<I", len(file))
    raw[at:at + len(file)] = file
    (directory / "guest.raw").write_bytes(raw)


def arena_apps():
    """Give each card app its own cache pages. QEMU keeps translated code
    when a second package reuses a physical flash page in the same boot.
    Only this fixture swaps Radio for the large test app and the two-page
    Files for Flashcards. Neither replaced app is used in this session."""
    from apps.build import PAGE, image

    names = (HERE / "emulator/tour.txt").read_text().split()
    names.remove("radio")
    names[names.index("files")] = "flashcards"
    packages = [(OUT / f"apps/{name}.app").read_bytes() for name in names]
    packages.append((OUT / "with-apps/arena/apps/large.app").read_bytes())
    cards = ("gameboy", "snes", "sms", "pce")
    sizes = [len(pkg) for pkg in packages] + [(OUT / f"apps/{name}.app").stat().st_size for name in cards]
    size = LAYOUT["apps"].size
    if sum((n + PAGE - 1) // PAGE for n in sizes) + 1 > size // PAGE:
        raise ValueError("Arena needs room for its four microSD packages and the shelf")
    return image(packages, size)


def fixtures(directory, apps=False):
    window_fixture(directory)
    multipage_fixture(directory)
    fiber = programs(OUT.parent / "fiber")
    (directory / "fiber.raw").write_bytes(compose(LAYOUT, *fiber))
    p256 = programs(OUT.parent / "p256")
    (directory / "p256.raw").write_bytes(compose(LAYOUT, *p256))
    update = programs(OUT.parent / "update")
    (directory / "update.raw").write_bytes(compose(LAYOUT, *update))
    official = programs(OUT.parent / "official")
    (directory / "official.raw").write_bytes(compose(LAYOUT, *official))
    for variant in ("direct", "scheduled"):
        pair = programs(OUT.parents[1] / "bare_ram" / variant)
        (directory / f"{variant}.raw").write_bytes(compose(LAYOUT, *pair))
    bench = programs(OUT.parent / "bench")
    (directory / "bench.raw").write_bytes(compose(LAYOUT, *bench))
    core = programs(OUT.parents[1] / "core_ram")
    (directory / "core.raw").write_bytes(compose(LAYOUT, *core))
    snapshots = programs(OUT.parents[1] / "kv_ram")
    (directory / "kv.raw").write_bytes(compose(LAYOUT, *snapshots))
    transfer = programs(OUT.parents[1] / "transfer_ram")
    (directory / "file.raw").write_bytes(compose(LAYOUT, *transfer))
    desktop = programs(OUT / "with-apps" if apps else OUT)
    board = programs(OUT.parent / "cardputer" / ("with-apps" if apps else ""))
    session = programs(OUT / ("with-apps" if apps else "") / "session")
    trial = programs(OUT / ("with-apps" if apps else "") / "trial")
    (directory / "trial.raw").write_bytes(compose(LAYOUT, *trial))
    stops = programs(OUT / ("with-apps" if apps else "") / "stops")
    (directory / "stops.raw").write_bytes(compose(LAYOUT, *stops))
    guest_fixture(directory)
    rtc = programs(OUT / ("with-apps" if apps else "") / "rtc")
    (directory / "rtc.raw").write_bytes(compose(LAYOUT, *rtc))
    # Change one byte of payload data in each failed slot. The loader, headers
    # and expected digests stay identical between the three boot cases.
    cases = [("cardputer", ()), ("session", ()), ("disk", ()), ("fallback", (PRIMARY,)),
             ("rejected", (PRIMARY, RESCUE))]
    if apps:
        data = (OUT.parent / "cardputer/with-apps/apps.bin").read_bytes()
        release = (OUT / "apps/apps.bin").read_bytes()
        if data != release or len(data) != LAYOUT["apps"].size:
            raise ValueError("The board's app partition is not the release's")
        # The tour and service fixtures exercise optional packages as well.
        data = (OUT / "apps/tour.bin").read_bytes()
        card_apps_fixture(directory)
        for source in ("voice", "vault", "hid", "portal", "recovery", "start", "flow", "arena"):
            loader, images = programs(OUT / "with-apps" / source)
            images["apps"] = arena_apps() if source == "arena" else data
            (directory / f"{source}.raw").write_bytes(compose(LAYOUT, loader, images))
        early = checked(OUT / "with-apps/early", "loader")
        _, images = programs(OUT / "with-apps/flow")
        check_pins(early, images["system_a"], images["system_b"])
        images["apps"] = data
        (directory / "early.raw").write_bytes(compose(LAYOUT, early, images))
        # The card test looks for an update only. In the USB test Level has to
        # be installed first.
        level = (OUT / "apps/level.app").read_bytes()
        start = data.index(level)
        without = data[:start] + bytes([255]) * len(level) + data[start + len(level):]
        for source, apps_data in (("card", data), ("transfer", without)):
            card_loader, card_images = programs(OUT / "with-apps" / source)
            card_images["apps"] = apps_data
            (directory / f"{source}.raw").write_bytes(compose(LAYOUT, card_loader, card_images))
        qr = (OUT / "apps/qr.app").read_bytes()
        if start % 65536 or data.index(qr) % 65536 or len(qr) <= 16:
            raise ValueError("Unexpected package layout")
        cases.extend([("mapped-error", (PRIMARY + 0x20000,)),
                      ("mapped-tail", (PRIMARY + len(desktop[1]["system_a"]) - 1,)),
                      ("bad-app", ()), ("changed-app", ()), ("changed-level", ())])
    for name, bad in cases:
        loader, contents = {"cardputer": board, "session": session}.get(name, desktop)
        if apps:
            contents = {**contents, "apps": release if name == "cardputer" else data}
        raw = bytearray(compose(LAYOUT, loader, contents))
        for offset in bad:
            raw[offset if name.startswith("mapped-") else offset + 32] ^= 1
        if name in ("bad-app", "changed-app", "changed-level"):
            altered = bytearray((OUT / "apps/level.app").read_bytes() if name == "changed-level" else qr)
            start = data.index(altered)
            altered[-1] ^= 1
            if name != "bad-app":
                # Pass the catalog CRC. The gate still refuses the digest.
                struct.pack_into("<I", altered, 12, zlib.crc32(altered[16:]))
            raw[APPS + start:APPS + start + len(altered)] = altered
        with (directory / f"{name}.raw").open("xb") as disk:
            disk.write(raw)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--apps", action="store_true")
    parser.add_argument("--guest", action="store_true", help="only the start of another firmware")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="sumi-qemu-") as directory:
        if args.guest:
            guest_fixture(Path(directory))
        else:
            fixtures(Path(directory), args.apps)
        subprocess.run([sys.executable, "-B", HERE / "emulator/run.py", directory, *sys.argv[1:]], check=True)


if __name__ == "__main__":
    main()
