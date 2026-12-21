"""ESP32-S3 ROM transfers for the release layout, over USB Serial/JTAG.

Only existing SumiOS partitions are addressable. This is separate from the
temporary RAM launcher. The ROM block digest checks transport integrity.
https://docs.espressif.com/projects/esptool/en/latest/esp32s3/advanced-topics/serial-protocol.html
"""
import argparse
import hashlib
from pathlib import Path
import struct
import tempfile

from flash_layout import FLASH, SECTOR, TABLE, partition_table, partitions
import s3_serial as wire


BEGIN, DATA, PARAMS, ATTACH, READ, DIGEST = 2, 3, 0x0b, 0x0d, 0x0e, 0x13
BLOCK = 1024
READ_BLOCK = 64


def _command(port, op, payload, length=0, checksum=0, timeout=2):
    if op not in (BEGIN, DATA, PARAMS, ATTACH, READ, DIGEST):
        raise ValueError("Unsupported flash command")
    wire.send(port, op, payload, checksum)
    return wire.reply(port, op, length, timeout)


def _read(port, address, size):
    result = bytearray()
    while len(result) < size:
        take = min(READ_BLOCK, size - len(result))
        payload = struct.pack("<II", address + len(result), take)
        result.extend(_command(port, READ, payload, READ_BLOCK)[:take])
    return bytes(result)


def _verify(port, address, data):
    # The mask ROM returns 32 ASCII hex digits. MD5 here detects transfer
    # errors only. Signed updates are checked separately by the system.
    expected = hashlib.md5(data, usedforsecurity=False).hexdigest().encode()
    got = _command(port, DIGEST, struct.pack("<4I", address, len(data), 0, 0),
                   32, timeout=30)
    if got.lower() != expected:
        raise RuntimeError(f"Flash readback mismatch at {address:#x}")


def _configure(port, flags, crypt):
    if flags & 5 or crypt:
        raise RuntimeError("Plain flash access requires an unprotected test board")
    _command(port, ATTACH, bytes(8))
    _command(port, PARAMS, struct.pack("<6I", 0, FLASH, 65536, SECTOR, 256, 0xffff))


def _attach(port, flags, crypt, layout):
    _configure(port, flags, crypt)
    header = _read(port, 0, 24)
    if (header[0] != 0xe9 or not 1 <= header[1] <= 16 or header[3] >> 4 != 3 or
            header[12:14] != b"\x09\x00"):
        raise RuntimeError("Expected the ESP32-S3 8 MiB release bootloader")
    expected = partition_table(layout)
    if _read(port, TABLE, len(expected)) != expected:
        raise RuntimeError("Installed partition table differs from partitions.csv")
    # Require digest support before the first erase.
    _verify(port, TABLE, expected)


def _partition(layout, address, size):
    for name, part in layout.items():
        if 0 < size and part.offset <= address and address + size <= part.offset + part.size:
            return name
    raise ValueError(f"{size} bytes at {address:#x} do not fit one partition")


def _plan(layout, parts):
    """Snapshot every input and validate even the rounded-up erase ranges."""
    plan = []
    end = 0
    for address, source in sorted(parts.items()):
        data = source if isinstance(source, bytes) else Path(source).read_bytes()
        if address < end or address % SECTOR:
            raise ValueError(f"Unaligned or overlapping erase at {address:#x}")
        padded = data + b"\xff" * (-len(data) % SECTOR)
        name = _partition(layout, address, len(padded))
        plan.append((address, padded))
        end = address + len(padded)
        if name == "otadata" and (address != layout[name].offset or len(data) != layout[name].size):
            raise ValueError("Expected complete OTA metadata")
    if not plan:
        raise ValueError("Nothing to write")
    # Never select the next boot slot before its final readback has passed.
    return sorted(plan, key=lambda pair: pair[0] == layout["otadata"].offset)


def _program(port, address, data):
    params = struct.pack("<5I", len(data), len(data) // BLOCK, BLOCK, address, 0)
    _command(port, BEGIN, params, timeout=120)
    for index in range(len(data) // BLOCK):
        chunk = data[index * BLOCK:(index + 1) * BLOCK]
        checksum = 0xef
        for byte in chunk:
            checksum ^= byte
        payload = struct.pack("<4I", BLOCK, index, 0, 0) + chunk
        _command(port, DATA, payload, checksum=checksum)
    _verify(port, address, data)


def check(port):
    """Validate only the public boot header and table. Always reset on exit."""
    layout = partitions()
    with wire.claim(port), wire.connect(port) as (line, flags, crypt):
        try:
            _attach(line, flags, crypt, layout)
        finally:
            wire.hard_reset(line)


def read(port, address, size):
    """Take a verified backup. Leave the ROM waiting for the next command."""
    layout = partitions()
    if address != TABLE or size != len(partition_table(layout)):
        _partition(layout, address, size)
    with wire.connect(port) as (line, flags, crypt):
        _attach(line, flags, crypt, layout)
        data = _read(line, address, size)
        _verify(line, address, data)
        return data


def backup(port, address, size, path):
    """Save only verified data. A failed transfer must leave a prior backup intact."""
    data = read(port, address, size)
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as saved:
        saved.write(data)
    Path(saved.name).replace(path)
    return path


def write(port, parts, *, reset=False):
    """Write and check each part. Tests capture the first boot themselves."""
    layout = partitions()
    plan = _plan(layout, parts)
    with wire.connect(port) as (line, flags, crypt):
        _attach(line, flags, crypt, layout)
        for address, data in plan:
            _program(line, address, data)
        # FLASH_END takes the ROM out of the command loop. Only an explicit
        # reset should start the installed firmware.
        if reset:
            wire.hard_reset(line)


def install_apps(port, data):
    part = partitions()["apps"]
    if len(data) != part.size:
        raise ValueError("Expected exactly the apps partition")
    with wire.claim(port):
        write(port, {part.offset: data}, reset=True)


def main():
    parser = argparse.ArgumentParser(description="Check the SumiOS layout or restore test backups")
    parser.add_argument("port")
    parser.add_argument("--check", action="store_true", help="check the installed layout and reboot without writing")
    names = ("apps", "settings", "otadata")
    for name in names:
        parser.add_argument("--" + name, type=Path, help=f"replace {name} with this backup")
    args = parser.parse_args()
    if args.check:
        if any(getattr(args, name) is not None for name in names):
            parser.error("--check cannot be combined with a backup")
        check(args.port)
        print("Verified ESP32-S3 boot header, 8 MiB layout and partition table digest")
        return
    layout = partitions()
    parts = {}
    for name in names:
        backup = getattr(args, name)
        if backup is not None:
            data = backup.read_bytes()
            if len(data) != layout[name].size:
                parser.error(f"{backup} is not a full {name} backup")
            parts[layout[name].offset] = data
    if not parts:
        parser.error("Choose at least one backup")
    with wire.claim(args.port):
        write(args.port, parts, reset=True)


if __name__ == "__main__":
    main()
