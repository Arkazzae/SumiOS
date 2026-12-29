"""Save, install or restore the full 8 MiB flash on a Cardputer ADV test unit.

Only install writes a new native build. It requires a fresh, verified local
backup. Restore works even if the partition table and loader are unreadable.
"""
import argparse
import hashlib
import os
from pathlib import Path
import stat
import struct
import sys
import tempfile
import time
import zipimport

import s3_flash as flash
import s3_serial as wire
from flash_layout import FLASH, SECTOR, TABLE, partition_table, partitions


TAG = b"SumiOS-S3-copy01"
PREFIX = len(TAG) + 32
CHUNK = 65536
# ESP32-S3 BLOCK1. Factory MAC occupies bits 0..47, FLASH_CAP bits 123..125.
BLOCK1 = 0x60007044


def sha(data):
    return hashlib.sha256(data).digest()


def identity(line):
    def word(index):
        wire.send(line, wire.READ_REG, struct.pack("<I", BLOCK1 + 4 * index))
        return struct.unpack("<I", wire.reply(line, wire.READ_REG))[0]

    low, high, capacity = word(0), word(1) & 0xffff, (word(3) >> 27) & 7
    if capacity != 1:
        raise RuntimeError("Expected ESP32-S3 with 8 MiB of embedded flash")
    mac = struct.pack("<IH", low, high)
    if mac in (bytes(6), b"\xff" * 6):
        raise RuntimeError("Missing factory identity")
    return sha(TAG + mac)


def load_backup(path):
    if not stat.S_ISREG(path.stat().st_mode):
        raise ValueError("Expected a regular backup file")
    with path.open("rb") as file:
        data = file.read(PREFIX + FLASH + 33)
    if (len(data) != PREFIX + FLASH + 32 or not data.startswith(TAG)
            or sha(data[:-32]) != data[-32:]):
        raise ValueError("Invalid or incomplete Cardputer backup")
    return data[len(TAG):PREFIX], data[PREFIX:-32]


def save_backup(path, board, raw):
    if len(raw) != FLASH or len(board) != 32:
        raise ValueError("Incomplete backup")
    # Publish only a complete file. link() fails if any entry, even a
    # dangling symlink, already occupies the destination.
    data = TAG + board + raw
    with tempfile.TemporaryDirectory(dir=path.parent) as temp:
        copy = Path(temp) / "flash.s3bak"
        fd = os.open(copy, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
        with os.fdopen(fd, "wb") as file:
            file.write(data)
            file.write(sha(data))
            file.flush()
            os.fsync(file.fileno())
        os.link(copy, path)
    if os.name == "posix":
        fd = os.open(path.parent, os.O_RDONLY)
        try:
            os.fsync(fd)
        finally:
            os.close(fd)
    if load_backup(path) != (board, raw):
        raise RuntimeError("Backup readback failed")


def changes(before, after):
    """Coalesce changed sectors. Finish with the ROM entry sector at zero."""
    if len(before) != FLASH or len(after) != FLASH:
        raise ValueError("Expected two complete flash images")
    # Keep erases inside an aligned 64 KiB page and put the loader last.
    for begin, end in ((TABLE + SECTOR, FLASH), (TABLE, TABLE + SECTOR),
                       (SECTOR, TABLE), (0, SECTOR)):
        pos = begin
        while pos < end:
            start = pos
            pos += SECTOR
            if before[start:pos] == after[start:pos]:
                continue
            while (pos < end and pos % CHUNK
                   and before[pos:pos + SECTOR] != after[pos:pos + SECTOR]):
                pos += SECTOR
            yield start, after[start:pos]


def snapshot(line, report):
    raw = bytearray()
    for pos in range(0, FLASH, CHUNK):
        raw.extend(flash._read(line, pos, CHUNK))
        report("Read", len(raw), FLASH)
    raw = bytes(raw)
    if len(raw) != FLASH:
        raise RuntimeError("Short ROM read")
    flash._verify(line, 0, raw)
    return raw


def with_settings(before, after, apps):
    import s3_settings
    layout = partitions()
    table = partition_table(layout)
    start, size, *_ = layout["settings"]
    volume = before[start:start + size]
    # The native volume names itself. The table is another one while SumiOS
    # keeps a second firmware (targets/s3/guest).
    if volume.startswith(b"SumiOS S3 KV 01\0"):
        if apps:
            raise ValueError("The native settings volume already includes all saved apps")
    elif before[TABLE:TABLE + len(table)] != table:
        raise ValueError("Settings import requires the SumiOS partition layout")
    else:
        volume = s3_settings.convert(volume, apps)
    if len(volume) != size:
        raise ValueError("Bad settings size")
    return after[:start] + volume + after[start + size:]


def factory_image(archive, sha256, embedded):
    if embedded is None:
        import s3_factory
        if not archive or not sha256:
            raise ValueError("Expected a factory archive and trusted SHA-256")
        return s3_factory.read(archive, sha256)
    if not isinstance(__loader__, zipimport.zipimporter):
        raise ValueError("Missing embedded archive")
    raw = __loader__.get_data("sumios-s3-factory.bin")
    if len(raw) != FLASH or sha(raw).hex() != embedded:
        raise ValueError("Damaged embedded firmware")
    table = partition_table(partitions())
    if raw[TABLE:TABLE + len(table)] != table:
        raise ValueError("Incorrect partition table")
    return raw


def confirm_startup(line, timeout=15):
    """Wait for the USB marker sent after the first frame and timer wakeups."""
    end = time.monotonic() + timeout
    data = b""
    while time.monotonic() < end:
        data = data[-32:] + line.read(256)
        if b"@sumios-s3-recovery\n" in data:
            raise RuntimeError("The rescue desktop started")
        if b"@sumios-s3-running\n" in data:
            return
    raise TimeoutError("Missing native startup marker")


def transfer(action, port, backup, *, archive=None, sha256=None, embedded=None, migrate=False, apps=(),
             report=lambda *args: None):
    if action not in ("backup", "install", "restore"):
        raise ValueError("Choose backup, install or restore")
    if action != "restore" and os.path.lexists(backup):
        raise FileExistsError(f"Choose a new backup path. Already exists: {backup}")
    if action == "install":
        if apps and not migrate:
            raise ValueError("Expected an explicit settings choice")
        target = factory_image(archive, sha256, embedded)
    elif action == "restore":
        owner, target = load_backup(backup)

    with wire.claim(port), wire.connect(port) as (line, flags, crypt):
        started = False
        try:
            flash._configure(line, flags, crypt)
            board = identity(line)
            if action == "restore" and board != owner:
                raise ValueError("Backup belongs to a different chip")
            before = snapshot(line, report)
            if action != "restore":
                save_backup(backup, board, before)
                report("Backup verified", FLASH, FLASH)
            if action == "backup":
                wire.hard_reset(line)
                return
            if action == "install" and migrate:
                target = with_settings(before, target, apps)
            plan = list(changes(before, target))
            total = sum(len(data) for _, data in plan)
            done = 0
            if identity(line) != board:
                raise RuntimeError("Chip identity changed")
            for address, data in plan:
                started = True
                flash._program(line, address, data)
                done += len(data)
                report("Write", done, total)
            flash._verify(line, 0, target)
            report("Flash verified", FLASH, FLASH)
        except BaseException:
            if not started:
                wire.hard_reset(line)
            else:
                print(f"Flash may be incomplete. Restore with the private backup at {backup}.",
                      file=sys.stderr)
            raise
        if action == "install":
            try:
                line.reset_input_buffer()
                wire.hard_reset(line)
                confirm_startup(line)
                report("Native desktop started", 1, 1)
            except (OSError, RuntimeError) as error:
                raise RuntimeError(f"Flash verified but startup unconfirmed. {error}. "
                                   f"Keep the backup at {backup}.") from error
        else:
            wire.hard_reset(line)


def progress(stage, count, total):
    print(f"\r{stage}  {count * 100 // total:3}%  ", end="\n" if count == total else "",
          file=sys.stderr, flush=True)


def main(embedded=None):
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    for name in ("check", "backup", "install", "restore"):
        command = commands.add_parser(name, help={
            "check": "verify the factory image offline, without opening a device",
            "backup": "save a new private backup without erasing any flash",
            "install": "back up and replace the entire device with a native factory build",
            "restore": "replace the entire device with its original backup",
        }[name])
        if name != "check":
            command.add_argument("port")
            command.add_argument("backup", type=Path, help="private .s3bak file")
        if name in ("check", "install") and embedded is None:
            command.add_argument("archive", type=Path, help="sumios-s3-factory.zip")
            command.add_argument("--sha256", required=True, help="trusted SHA-256 of the entire archive")
        if name == "install":
            command.add_argument("--import-settings", dest="migrate", action="store_true",
                                 help="import system preferences or retain an existing native volume")
            command.add_argument("--app", dest="apps", action="append", default=[],
                                 help="also import this release app's private values (repeatable)")
    args = parser.parse_args()
    if getattr(args, "apps", ()) and not args.migrate:
        parser.error("--app requires --import-settings")
    try:
        if args.action == "check":
            raw = factory_image(getattr(args, "archive", None), getattr(args, "sha256", None), embedded)
            print(f"{sha(raw).hex()}  sumios-s3-factory.bin")
            return
        transfer(**vars(args), embedded=embedded, report=progress)
    except (OSError, ValueError, RuntimeError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
