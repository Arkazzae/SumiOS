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
from emulator.run import boot, catalog, packages

OTA = OUT / "with-apps/ota"
A = LAYOUT["system_a"].offset
B = LAYOUT["system_b"].offset + 0x20000
META = LAYOUT["otadata"].offset
MARK = b"MOCS"


def insert(raw, at, payload):
    raw[at:at + len(payload)] = payload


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
        verify_loader((OTA / "loader.elf").read_bytes(), loader, first[144:176], "unused")
    except ValueError as error:
        if "key" not in str(error):
            raise
    else:
        raise RuntimeError("The packager accepted an installer test key")
    images["apps"] = (BOARD / "apps.bin").read_bytes()
    disk = bytearray(compose(LAYOUT, loader, images))
    # A real, nonempty SKV1 record must survive the entire update.
    note = b"Preserve this note"
    record = bytearray(struct.pack("<4sIII19H", b"SKV1", 9, 54 + len(note), 0,
                                    len(note), *([0] * 18)) + note)
    struct.pack_into("<I", record, 12, zlib.crc32(record[:12] + record[16:]))
    insert(disk, 0x10000, b"SumiOS S3 KV 01\0")
    insert(disk, 0x11000, record)
    crc = zlib.crc32((OUT.parent / "flash-apps.rgb565").read_bytes())
    startup = ["S3:primary", "@ready", *catalog(packages()), "@store-ready", "@first",
               f"F{crc:08x}", "@interactive"]
    with tempfile.TemporaryDirectory(prefix="sumi-ota-") as work:
        root = Path(work)

        def run(name, before, after=None, slot=None, install=False, trial=False):
            sequence = ([f"S3:slot-{slot}"] if slot else []) + startup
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
        run("foreign-key", plain)


if __name__ == "__main__":
    main()
