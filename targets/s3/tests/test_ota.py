"""Run native A/B installation and rollback on disposable writable QEMU disks."""
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "boot"))
from bundle import BOARD, verify_loader
from disk import LAYOUT, OUT, compose, programs
from emulator.run import boot, catalog, first_picture, packages

OTA = OUT / "with-apps/ota"
A = LAYOUT["system_a"].offset
B = LAYOUT["system_b"].offset + 0x20000
META = LAYOUT["otadata"].offset
MARK = b"MOCS"


def insert(raw, at, payload):
    raw[at:at + len(payload)] = payload


def skv1(note):
    """A store with only a note."""
    record = bytearray(struct.pack("<4sIII19H", b"SKV1", 9, 54 + len(note), 0,
                                    len(note), *([0] * 18)) + note)
    struct.pack_into("<I", record, 12, zlib.crc32(record[:12] + record[16:]))
    return record


def main():
    qemu = shutil.which(os.environ.get("QEMU_XTENSA", "qemu-system-xtensa"))
    if not qemu:
        sys.exit("Set QEMU_XTENSA to qemu-system-xtensa with the esp32s3 machine")
    qemu = os.path.abspath(qemu)
    loader, images = programs(OTA)
    first, second = ((OTA / name).read_bytes() for name in ("first.s3u", "second.s3u"))
    if first[256:] != (BOARD / "primary.bin").read_bytes() or first[256:] != second[256:]:
        raise RuntimeError("The test updates must carry the interactive board image")
    try:
        verify_loader((OTA / "loader.elf").read_bytes(), loader, "unused")
    except ValueError as error:
        if "key" not in str(error):
            raise
    else:
        raise RuntimeError("The packager accepted an installer test key")
    images["apps"] = (BOARD / "apps.bin").read_bytes()
    disk = bytearray(compose(LAYOUT, loader, images))
    # A real, nonempty SKV1 record must survive the entire update.
    note = b"Preserve this note"
    insert(disk, 0x10000, b"SumiOS S3 KV 01\0")
    insert(disk, 0x11000, skv1(note))
    startup = ["S3:primary", "@ready", "@store-ready", *catalog(packages()),
               *first_picture("flash-apps"), "@interactive"]
    # The updates carry the board as delivered, which starts in its first setup.
    delivered = first_picture("start-apps")[-1]
    with tempfile.TemporaryDirectory(prefix="sumi-ota-") as work:
        root = Path(work)

        def run(name, before, after=None, slot=None, install=False, trial=False, board=False):
            sequence = ([f"S3:slot-{slot}"] if slot else []) + startup
            if slot or board:
                sequence = [delivered if line[0] == "F" else line for line in sequence]
            sequence.append("@timer-ok")
            if trial:
                sequence.append("@native-confirmed")
            if install:
                sequence.extend(("@native-verified", "@native-staged"))
            path = root / f"{name}.raw"
            path.write_bytes(before)
            boot(qemu, root, path.name, sequence, persist=True)
            actual = path.read_bytes()
            expected = before if after is None else after
            if actual != expected:
                offset = next((i for i in range(min(len(actual), len(expected)))
                               if actual[i] != expected[i]), len(actual))
                raise RuntimeError(f"{name} unexpected flash change at {offset:#x}")

        pending = disk.copy()
        insert(pending, META + 4096, first[:256])
        insert(pending, B, first[256:])
        run("install", disk, pending, install=True)
        for name, pos in (("bad-signature", META + 4096 + 205), ("bad-image", B + 51),
                          ("bad-mapping", B + len(first) - 257)):
            damaged = pending.copy()
            damaged[pos] ^= 1
            run(name, damaged)
        unconfirmed = pending.copy()
        insert(unconfirmed, META + 4096 + 256, MARK)
        run("lost-power", unconfirmed)
        stable = unconfirmed.copy()
        insert(stable, META + 4096 + 512, MARK)
        run("trial-b", pending, stable, "b", trial=True)
        run("confirmed-b", stable, slot="b")

        # The same from Settings, which restarts by itself. The home screen
        # has a record of its own in the store, and the launcher writes the
        # index of the card into the last page. Nothing else may differ.
        from_settings = disk.copy()
        insert(from_settings, 0x11000, skv1(b"Settings " + note))
        path = root / "settings.raw"
        path.write_bytes(from_settings)
        shell = ["F" if line[0] == "F" else line for line in startup]
        boot(qemu, root, path.name,
             [*shell, "@timer-ok", "@native-verified", "@native-staged", "S3:loader", "S3:slot-b", *shell,
              "@timer-ok", "@native-confirmed"], persist=True)
        actual = path.read_bytes()
        shelf = LAYOUT["apps"].offset + LAYOUT["apps"].size - 0x10000
        if actual[:0x10000] != stable[:0x10000] or actual[0x20000:shelf] != stable[0x20000:shelf]:
            raise RuntimeError("The update from Settings left other flash than from the card view")
        if b"Settings " + note not in actual[0x10000:0x20000]:
            raise RuntimeError("The update from Settings lost the note")

        # A newer A can fail before confirming. Even with the original
        # primary overwritten, the loader must still find confirmed B.
        next_a = stable.copy()
        insert(next_a, A, second[256:])
        insert(next_a, META, second[:256])
        failed_a = next_a.copy()
        insert(failed_a, META + 256, MARK)
        run("rollback-b", failed_a, slot="b")
        accepted = failed_a.copy()
        insert(accepted, META + 512, MARK)
        run("trial-a", next_a, accepted, "a", trial=True)
        run("confirmed-a", accepted, slot="a")

        # A development archive must never trust the disposable signing key.
        production, original = programs(BOARD)
        original["apps"] = images["apps"]
        plain = bytearray(compose(LAYOUT, production, original))
        insert(plain, B, first[256:])
        insert(plain, META + 4096, first[:256])
        run("foreign-key", plain, board=True)


if __name__ == "__main__":
    main()
