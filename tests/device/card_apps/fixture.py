"""Apps on the card for the native library test in the emulator.

    python fixture.py <multipage apps> <probe apps> <board apps.bin> <folder>

From the multi-page test's packages, a four-page `wide` and a one-page
`narrow`, and `probe`, which imports services no pinned app uses, makes
in <folder>:

- foreign.app, mismatch.app and spare.app, copies of narrow under other ids;
- a list of official apps signed by a key made here, which names wide,
  narrow, probe and spare, names mismatch's id for other bytes and
  mismatch's bytes under another id, and leaves foreign out; key.h for the
  build to trust the key;
- card.img, the start of a FAT16 card with these files in /apps, for the
  card model (card.c), which reads the rest of the card as zeros;
- apps.bin, the board's apps partition with the library's pages filled up
  to six free pages by packages that are nowhere else;
- fixture.h with the sizes the test checks.

Nothing here is committed or used for a release.
"""
import hashlib
from pathlib import Path
import struct
import sys
import zlib

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/release"))
sys.path.insert(0, str(ROOT / "tests/device/official"))
from apps_list import render  # noqa: E402
from public_keys import source_keys  # noqa: E402
from vectors import make_key, sign  # noqa: E402

PAGE = 65536
LIBRARY_PAGES = 17  # Below the 28 pinned pages of the 45-page partition.
FREE = 6            # Pages the fillers leave free below the shelf.


def renamed(raw, ident):
    """The same package under another id, its catalog CRC repaired."""
    data = bytearray(raw)
    data[36:52] = ident.encode().ljust(16, b"\0")
    struct.pack_into("<I", data, 12, zlib.crc32(data[16:]))
    return bytes(data)


def entry(ident, raw):
    return ("app", ident, "1.0.0", len(raw), hashlib.sha256(raw).hexdigest())


SECTORS = 16384           # 8 MiB, enough clusters for FAT16.
FAT = 64                  # Sectors per FAT. 32 root sectors follow both.
FOLDER = 2                # /apps, two clusters.


def short(name):
    """The 8.3 alias of the long name: the first six letters and ~1."""
    stem, ext = name.upper().rsplit(".", 1)
    stem = "".join(c for c in stem if c.isalnum())[:6] + "~1"
    return (stem.ljust(8) + ext[:3].ljust(3)).encode()


def checksum(alias):
    total = 0
    for byte in alias:
        total = ((total >> 1) | ((total & 1) << 7)) + byte & 0xff
    return total


def entries(name, cluster, size):
    """The long name's parts, last part first, then the short entry."""
    alias = short(name)
    text = [ord(c) for c in name] + [0]
    text += [0xffff] * (-len(text) % 13)
    parts = len(text) // 13
    out = b""
    for n in range(parts, 0, -1):
        chunk = text[(n - 1) * 13:n * 13]
        raw = bytearray(32)
        raw[0] = n | (0x40 if n == parts else 0)
        raw[11] = 0x0f
        raw[13] = checksum(alias)
        for j, c in enumerate(chunk):
            at = 1 + 2 * j if j < 5 else 14 + 2 * (j - 5) if j < 11 else 28 + 2 * (j - 11)
            struct.pack_into("<H", raw, at, c)
        out += bytes(raw)
    return out + alias + struct.pack("<BBBHHHHHHHI", 0x20, 0, 0, 0, 0, 0, 0, 0, 0, cluster, size)


def card(files):
    """The first sectors of a FAT16 superfloppy: boot sector, both FATs,
    the root folder with /apps, and the files, each in whole clusters."""
    fat = [0xfff8, 0xffff, FOLDER + 1, 0xffff]  # Media, reserved, /apps in two.
    folder = dots = b""
    for dot, cluster in ((b".          ", FOLDER), (b"..         ", 0)):
        dots += dot + struct.pack("<BBBHHHHHHHI", 0x10, 0, 0, 0, 0, 0, 0, 0, 0, cluster, 0)
    data = b""
    cluster = FOLDER + 2
    for name, blob in files:
        count = max(1, -(-len(blob) // 512))
        folder += entries(name, cluster, len(blob))
        fat += list(range(cluster + 1, cluster + count)) + [0xffff]
        data += blob.ljust(count * 512, b"\0")
        cluster += count
    folder = (dots + folder).ljust(1024, b"\0")
    if len(folder) != 1024 or len(fat) > FAT * 256:
        raise ValueError("The card's /apps does not fit")
    boot = bytearray(512)
    boot[0:3] = b"\xeb\x3c\x90"
    boot[3:11] = b"MSDOS5.0"
    struct.pack_into("<HBHBHHBHHHII", boot, 11, 512, 1, 1, 2, 512, SECTORS, 0xf8, FAT, 32, 2, 0, 0)
    boot[54:62] = b"FAT16   "
    boot[510:512] = b"\x55\xaa"
    table = struct.pack(f"<{len(fat)}H", *fat).ljust(FAT * 512, b"\0")
    root = bytearray(32 * 512)
    root[0:11] = b"APPS       "
    root[11] = 0x10
    struct.pack_into("<H", root, 26, FOLDER)
    return bytes(boot) + table + table + bytes(root) + folder + data


def main():
    apps, probes = Path(sys.argv[1]), Path(sys.argv[2])
    board, out = Path(sys.argv[3]), Path(sys.argv[4])
    out.mkdir(parents=True, exist_ok=True)
    wide = (apps / "wide.app").read_bytes()
    narrow = (apps / "narrow.app").read_bytes()
    probe = (probes / "probe.app").read_bytes()
    if -(-len(wide) // PAGE) != 4 or -(-len(narrow) // PAGE) != 1:
        raise ValueError("Expected the four-page wide and the one-page narrow package")
    foreign = renamed(narrow, "foreign")
    mismatch = renamed(narrow, "mismatch")
    spare = renamed(narrow, "spare")
    decoy = renamed(narrow, "decoy")

    key = out / "key.pem"
    point = make_key(key)
    slot = len(source_keys())
    listed = render([entry("wide", wide), entry("narrow", narrow), entry("probe", probe),
                     entry("spare", spare), entry("mismatch", decoy),
                     entry("renamed", mismatch)], 9)
    signature = sign(key, listed, slot)
    key.unlink()
    (out / "key.h").write_text("#define SUMIOS_TEST_KEY " + ",".join(map(str, point)) + "\n")

    image = card([
        ("narrow.app", narrow), ("wide.app", wide), ("foreign.app", foreign),
        ("mismatch.app", mismatch), ("probe.app", probe), ("spare.app", spare),
        ("sumios-apps.list", listed), ("sumios-apps.list.sig", signature),
    ])
    (out / "card.img").write_bytes(image)

    # Fillers: wide twice and narrow twice under their own ids, in flash
    # only, so that six pages stay free below the shelf.
    part = bytearray(board.read_bytes())
    fillers = [renamed(wide, "filler-a"), renamed(wide, "filler-b")] + [
        renamed(narrow, f"filler-{c}") for c in "cd"]
    library = bytearray(b"\xff" * (LIBRARY_PAGES * PAGE))
    at = 0
    for blob in fillers:
        library[at:at + len(blob)] = blob
        at += -(-len(blob) // PAGE) * PAGE
    if at != (LIBRARY_PAGES - 1 - FREE) * PAGE:
        raise ValueError("Unexpected filler pages")
    part[:len(library)] = library
    (out / "apps.bin").write_bytes(bytes(part))

    (out / "fixture.h").write_text(
        "/* Made by tests/device/card_apps/fixture.py. */\n"
        f"enum {{ WIDE_SIZE = {len(wide)}, NARROW_SIZE = {len(narrow)}, FILLERS = {len(fillers)},"
        f" FREE_PAGES = {FREE}, CARD_PAGES = {-(-len(image) // PAGE)},"
        f" CARD_SECTORS = {len(image) // 512} }};\n")


if __name__ == "__main__":
    main()
