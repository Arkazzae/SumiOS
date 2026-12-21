"""Convert a healthy SumiOS settings backup to a separate native image, offline.

Legacy page and item format:
https://docs.espressif.com/projects/esp-idf/en/stable/esp32s3/api-reference/storage/nvs_flash.html#internals
"""
import argparse
import os
from pathlib import Path
import re
import stat
import struct
import subprocess
import zlib

ROOT = Path(__file__).resolve().parents[1]
ID = re.compile(r"[a-z0-9-]{1,15}")  # Of any app, as in system/catalog.h.

VOLUME, PAGE, ENTRY = 65536, 4096, 32
U8, STRING, BLOB, CHUNK, INDEX = 1, 0x21, 0x41, 0x42, 0x48
FIXED = (1, 2, 4, 8, 0x11, 0x12, 0x14, 0x18, 0x24, 0x28, INDEX)
HELPER = ROOT / "build/host/settings_image"


def crc(data):
    return zlib.crc32(data, 0xffffffff)


def entries(raw):
    if len(raw) != VOLUME:
        raise ValueError("Expected a 64 KiB settings backup")
    seen = set()
    for base in range(0, VOLUME, PAGE):
        page = raw[base:base + PAGE]
        if page == b"\xff" * PAGE:
            continue
        state, seq, version, reserved, check = struct.unpack_from("<IIB19sI", page)
        if (state not in (0xfffffffe, 0xfffffffc) or version != 0xfe or
                reserved != b"\xff" * 19 or seq in seen or check != crc(page[4:28])):
            raise ValueError("Unsupported or damaged NVS v2 page")
        seen.add(seq)
        bits = int.from_bytes(page[32:64], "little")
        slots = [(bits >> (2 * i)) & 3 for i in range(126)]
        if 1 in slots or bits >> 252 != 15:
            raise ValueError("Invalid NVS bitmap")
        i = 0
        while i < len(slots):
            offset = 64 + i * ENTRY
            item = page[offset:offset + ENTRY]
            if slots[i] != 2:
                if slots[i] == 3 and item != b"\xff" * ENTRY:
                    raise ValueError("Incomplete NVS write")
                i += 1
                continue
            ns, kind, span, chunk, check, field, value = struct.unpack("<BBBBI16s8s", item)
            key = field.rstrip(b"\0")
            if (not key or len(key) == 16 or b"\0" in key or ns == 255 or
                    check != crc(item[:4] + item[8:]) or (chunk != 255) != (kind == CHUNK)):
                raise ValueError("Invalid NVS entry")
            if not span or slots[i:i + span] != [2] * span:
                raise ValueError("Incomplete NVS entry")
            if kind in (STRING, BLOB, CHUNK):
                size, check = struct.unpack("<H2xI", value)
                if span != 1 + (size + ENTRY - 1) // ENTRY:
                    raise ValueError("Invalid NVS value size")
                value = page[offset + ENTRY:offset + ENTRY + size]
                if crc(value) != check or (kind == STRING and not value.endswith(b"\0")):
                    raise ValueError("Invalid NVS value")
            elif kind not in FIXED or span != 1:
                raise ValueError("Unsupported NVS entry")
            yield ns, key, kind, chunk, value
            i += span


def namespaces(raw):
    names, items, chunks = {}, {}, {}
    for ns, key, kind, chunk, value in entries(raw):
        if not ns:
            number = value[0]
            if (kind != U8 or not 1 <= number <= 254 or
                    number in names or key in names.values()):
                raise ValueError("Ambiguous NVS namespace")
            names[number] = key
        elif kind == CHUNK:
            parts = chunks.setdefault((ns, key), {})
            if chunk in parts:
                raise ValueError("Duplicate NVS chunk")
            parts[chunk] = value
        elif (ns, key) in items:
            raise ValueError("Duplicate live NVS key")
        else:
            items[ns, key] = kind, value

    result = {}
    for (ns, key), (kind, value) in items.items():
        if ns not in names:
            raise ValueError("Undefined NVS namespace")
        if kind == INDEX:
            size, count, first = struct.unpack("<IBB2x", value)
            parts = chunks.pop((ns, key), {})
            indices = range(first, first + count)
            if first not in (0, 128) or not 1 <= count <= 127 or set(indices) != parts.keys():
                raise ValueError("Incomplete or ambiguous NVS blob")
            value = b"".join(parts[i] for i in indices)
            if len(value) != size:
                raise ValueError("Invalid NVS blob length")
            kind = BLOB
        result.setdefault(names[ns], {})[key] = kind, value
    if chunks:
        raise ValueError("Orphaned NVS chunks")
    return result


def preferences(system):
    # name, default, minimum, maximum, in native record order
    display = ((b"brightness", 7, 1, 10), (b"screen_off", 1, 0, 4),
               (b"volume", 5, 0, 10), (b"city", 0, 0, 84))
    home = ((b"done", 1, 0, 1), (b"clock_24", 1, 0, 1), (b"face", 0, 0, 8),
            (b"always_on", 0, 0, 1), (b"icon_style", 0, 0, 2))
    if b"language" not in system and not any(k in system for k, *_ in display + home):
        return

    def fields(spec):
        for key, default, low, high in spec:
            kind, value = system.get(key, (U8, bytes([default])))
            if kind != U8 or not low <= value[0] <= high:
                raise ValueError("Invalid system preference")
            yield value[0]

    kind, language = system.get(b"language", (STRING, b"en\0"))
    if kind != STRING or language not in (b"en\0", b"pl\0"):
        raise ValueError("Unsupported system language")
    yield b"!system", b"display", language + bytes(fields(display))
    desktop = bytes(fields(home))
    yield b"!system", b"home", desktop[:1] + desktop


def selected(raw, apps):
    spaces = namespaces(raw)
    yield from preferences(spaces.get(b"system", {}))
    chosen = set()
    for app in apps:
        if not ID.fullmatch(app):
            raise ValueError("Expected an app ID")
        ident = app.encode()
        name = b"app-%08x" % zlib.crc32(ident)
        if name in chosen or name not in spaces:
            raise ValueError("Missing or repeated app selection")
        chosen.add(name)
        for key, (kind, value) in spaces[name].items():
            if kind != BLOB or not 1 <= len(value) <= 1024:
                raise ValueError("Invalid package value")
            yield ident, key, value


def row(ident, key, value):
    return struct.pack("<16s16sH", ident, key, len(value)) + value


def snapshot(records):
    """Encode the first native commit, leaving the other four banks erased."""
    if not records:
        raise ValueError("No matching settings")
    fixed = [b""] * 19
    qr = [b"c" + bytes([letter]) for letter in range(ord("a"), ord("q"))] + [b"place"]
    named = {}
    for ident, key, value in records:
        if (not 0 < len(ident) < 16 or not 0 < len(key) < 16
                or b"\0" in ident + key or not 0 < len(value) <= 1024):
            raise ValueError("Invalid native settings record")
        if ident == b"qr":
            if key not in qr or len(value) > 571 or fixed[2 + qr.index(key)]:
                raise ValueError("Invalid or repeated QR value")
            fixed[2 + qr.index(key)] = value
        elif (ident, key) in named:
            raise ValueError("Duplicate native settings key")
        else:
            named[ident, key] = value
    payload = struct.pack("<19H", *map(len, fixed)) + b"".join(fixed)
    payload += b"".join(row(*key, named[key]) for key in sorted(named))
    # Reserve Notes, Timer and absent system preferences, as in store.c.
    reserve = 512 + 4
    for key, size in ((b"display", 7), (b"home", 6)):
        if (b"!system", key) not in named:
            reserve += 34 + size
    size = 16 + len(payload)
    if size + reserve > 3 * PAGE:
        raise ValueError("Selected records exceed the native settings bank capacity")
    header = struct.pack("<4sII", b"SKV2" if named else b"SKV1", 1, size)
    data = header + struct.pack("<I", zlib.crc32(header + payload)) + payload + bytes(-size % 4)
    return (b"SumiOS S3 KV 01\0".ljust(PAGE, b"\xff") + data).ljust(VOLUME, b"\xff")


def convert(raw, apps=(), helper=None):
    records = list(selected(raw, apps))
    data = snapshot(records)
    if helper is not None:
        # Host and emulator tests compare every byte against the actual C
        # writer after it has mounted and read back its own output.
        stream = b"S3K1" + b"".join(row(*record) for record in records)
        result = subprocess.run([helper], input=stream, stdout=subprocess.PIPE)
        if result.returncode or result.stdout != data:
            raise ValueError("Native store and portable settings writer disagree")
    return data


def migrate(source, target, apps, helper=None):
    info = source.stat()
    if not stat.S_ISREG(info.st_mode) or info.st_size != VOLUME:
        raise ValueError("Expected a 64 KiB regular file")
    with source.open("rb") as file:
        image = convert(file.read(VOLUME + 1), apps, helper)
    fd = os.open(target, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
    try:
        with os.fdopen(fd, "wb") as file:
            file.write(image)
            file.flush()
            os.fsync(file.fileno())
    except BaseException:
        target.unlink(missing_ok=True)
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("backup", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--app", action="append", default=[], metavar="ID",
                        help="also copy this app's values, possibly including secrets (repeatable)")
    args = parser.parse_args()
    try:
        migrate(args.backup, args.output, args.app)
    except (ValueError, OSError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
