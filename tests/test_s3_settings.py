"""Synthetic NVS v2 backups only. Use an independent decoder for the resulting snapshot."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import s3_settings as settings

WRITER = settings.HELPER
LEVEL = b"app-%08x" % zlib.crc32(b"level")
QR = b"app-%08x" % zlib.crc32(b"qr")
SECRET = b"synthetic-private-value"


def item(ns, key, kind, value, chunk=255):
    data = b""
    if kind in (0x21, 0x41, 0x42):
        data = value.ljust((len(value) + 31) & ~31, b"\xff")
        value = struct.pack("<HHI", len(value), 65535, zlib.crc32(value, -1))
    first = bytes((ns, kind, 1 + len(data) // 32, chunk))
    rest = key.ljust(16, b"\0") + value.ljust(8, b"\xff")
    return first + struct.pack("<I", zlib.crc32(first + rest, -1)) + rest + data


def u8(ns, key, value):
    return item(ns, key, 1, bytes([value]))


def index(size, count, first=128):
    return item(2, b"saved", 0x48, struct.pack("<IBB", size, count, first))


def page(seq, *records):
    body = struct.pack("<I", seq) + b"\xfe" + b"\xff" * 19
    raw = bytearray(b"\xff" * 4096)
    raw[:28] = struct.pack("<I", 0xfffffffe if seq == 9 else 0xfffffffc) + body
    raw[28:32] = struct.pack("<I", zlib.crc32(body, -1))
    slot = 0
    for record in records:
        # A tuple stands for a superseded record and its erased continuations.
        erased = isinstance(record, tuple)
        data = record[0] if erased else record
        start = 64 + 32 * slot
        raw[start:start + len(data)] = data
        for _ in range(len(data) // 32):
            raw[32 + slot // 4] &= ~((3 if erased else 1) << (slot % 4 * 2))
            slot += 1
    assert len(raw) == 4096 and slot <= 126
    return bytes(raw)


def backup(*pages):
    return b"".join(pages).ljust(65536, b"\xff")


SYSTEM = u8(0, b"system", 1)
LANGUAGE = item(1, b"language", 0x21, b"pl\0")
APP = u8(0, LEVEL, 2)
SAMPLE = backup(page(9, u8(0, b"wifi", 5), item(5, b"pass", 0x21, SECRET + b"\0"),
                     u8(1, b"brightness", 2), u8(1, b"face", 8), u8(1, b"city", 84),
                     u8(1, b"done", 0), u8(1, b"automatic", 0), u8(1, b"wifi", 0),
                     u8(1, b"clock_24", 0), u8(1, b"always_on", 1), u8(1, b"icon_style", 2),
                     item(2, b"saved", 0x42, b"second", 129), index(11, 2)),
                page(8, SYSTEM, (u8(1, b"brightness", 8),), LANGUAGE, APP, u8(0, QR, 3),
                     item(3, b"place", 0x41, b"state"), item(3, b"ca", 0x41, SECRET),
                     item(3, b"cp", 0x41, b"last"), item(2, b"saved", 0x42, b"first", 128)))


class Migration(unittest.TestCase):
    def test_portable_writer_matches_firmware(self):
        fixed = [(b"qr", b"c" + bytes([ord("a") + i]), bytes([i]) * (i * 35 + 1))
                 for i in range(16)] + [(b"qr", b"place", b"p" * 571)]
        named = [(b"level", b"xyz", b"v" * 1024), (b"clock", b"alarm", b"q" * 7)]
        for records in (fixed, list(reversed(fixed)), named, named + fixed,
                        fixed[1:] + named, fixed[:1], fixed[:2], fixed[:3]):
            stream = b"S3K1" + b"".join(struct.pack("<16s16sH", app, key, len(value)) + value
                                        for app, key, value in records)
            actual = subprocess.run([WRITER], input=stream, stdout=subprocess.PIPE, check=True)
            self.assertEqual(settings.snapshot(records), actual.stdout)
        # 12 KiB bank, less 54 header bytes and 597 reserved by the desktop.
        full = [(b"level", str(i).encode(), b"x" * 1024) for i in range(10)]
        full += [(b"level", b"end", b"x" * 1023)]
        stream = b"S3K1" + b"".join(settings.row(*r) for r in full)
        proc = subprocess.run([WRITER], input=stream, stdout=subprocess.PIPE, check=True)
        self.assertEqual(settings.snapshot(full), proc.stdout)
        for bad in (full[:-1] + [(b"level", b"end", b"x" * 1024)], named * 2,
                    [(b"qr", b"ca", bytes(572))], [(b"qr", b"cq", b"x")]):
            with self.assertRaises(ValueError):
                settings.snapshot(bad)
            stream = b"S3K1" + b"".join(settings.row(*r) for r in bad)
            self.assertNotEqual(subprocess.run([WRITER], input=stream,
                                               stdout=subprocess.PIPE).returncode, 0)

    def decode(self, raw=SAMPLE, *apps):
        data = settings.convert(raw, apps, WRITER)
        self.assertEqual(len(data), 65536)
        self.assertEqual(data[:4096], b"SumiOS S3 KV 01\0".ljust(4096, b"\xff"))
        blob = data[4096:]
        magic, generation, size, crc = struct.unpack_from("<4sIII", blob)
        self.assertEqual((magic, generation), (b"SKV2", 1))
        self.assertLessEqual(size, 12288)
        self.assertEqual(crc, zlib.crc32(blob[:12] + blob[16:size]))
        self.assertEqual(set(blob[(size + 3) & ~3:]), {255})
        fixed, named = {}, {}
        offset = 54
        for i, length in enumerate(struct.unpack_from("<19H", blob, 16)):
            if length:
                fixed[i] = blob[offset:offset + length]
                offset += length
        while offset < size:
            app, key, length = struct.unpack_from("<16s16sH", blob, offset)
            offset += 34
            named[app.rstrip(b"\0"), key.rstrip(b"\0")] = blob[offset:offset + length]
            offset += length
        self.assertEqual(offset, size)
        self.assertEqual(list(named), sorted(named))
        return fixed, named

    def test_only_preferences_by_default(self):
        self.assertEqual(self.decode(), ({}, {
            (b"!system", b"display"): b"pl\0\x02\x01\x05\x54",
            (b"!system", b"home"): bytes([0, 0, 0, 8, 1, 2]),
        }))
        self.assertNotIn(SECRET, settings.convert(SAMPLE, (), WRITER))

    def test_legacy_defaults_and_app_opt_in(self):
        fixed, values = self.decode(backup(page(9, SYSTEM, u8(1, b"volume", 0))))
        self.assertEqual(values[b"!system", b"home"], bytes([1, 1, 1, 0, 0, 0]))
        self.assertEqual(values[b"!system", b"display"], b"en\0\x07\x01\0\0")
        fixed, values = self.decode(SAMPLE, "qr", "level")
        self.assertEqual(fixed, {2: SECRET, 17: b"last", 18: b"state"})
        self.assertEqual(values[b"level", b"saved"], b"firstsecond")
        self.assertEqual(settings.convert(SAMPLE, ["qr", "level"], WRITER),
                         settings.convert(SAMPLE, ["level", "qr"], WRITER))
        for apps in [["unknown"], ["clock"], ["level", "level"]]:
            with self.assertRaises(ValueError):
                settings.convert(SAMPLE, apps, WRITER)

    def test_single_chunk_and_capacity(self):
        record = item(2, b"saved", 0x42, bytes(range(256)) * 4, 0)
        raw = backup(page(9, APP, record, index(1024, 1, 0)))
        self.assertEqual(self.decode(raw, "level")[1][b"level", b"saved"], bytes(range(256)) * 4)
        pages = [page(i, *(item(2, str(i * 3 + j).encode(), 0x41, b"V" * 1024)
                           for j in range(3))) for i in range(4)]
        with self.assertRaisesRegex(ValueError, "capacity"):
            settings.convert(backup(page(9, APP), *pages), ["level"], WRITER)

    def test_refuse_corrupt_pages_entries_and_data(self):
        raw = backup(page(9, SYSTEM, LANGUAGE))
        for offset in (0, 5, 28, 32, 64, 101, 128, 160):
            damaged = bytearray(raw)
            damaged[offset] ^= 1
            with self.subTest(offset=offset), self.assertRaises(ValueError):
                settings.convert(bytes(damaged), (), WRITER)
        for bad in [raw[:-1], raw + b"\0", backup(), backup(page(9, SYSTEM, LANGUAGE), page(9))]:
            with self.assertRaises(ValueError):
                settings.convert(bad, (), WRITER)

    def test_refuse_ambiguous_or_invalid_selection(self):
        chunk = item(2, b"saved", 0x42, b"x", 128)
        for records in [(SYSTEM,), (u8(0, b"bad", 1),), (LANGUAGE,),
                        (u8(1, b"city", 85),), (u8(1, b"brightness", 0),),
                        (item(1, b"volume", 2, b"\x01\0"),), (item(2, b"x", 0x41, bytes(1025)),),
                        (u8(2, b"key", 1),), (chunk,), (chunk, chunk, index(1, 1)),
                        (chunk, index(2, 1)), (chunk, index(1, 1, 0)), (index(1, 1),)]:
            data = backup(page(9, SYSTEM, LANGUAGE, APP, item(2, b"other", 0x41, b"ok"), *records))
            with self.subTest(kinds=[r[1] for r in records]), self.assertRaises(ValueError):
                settings.convert(data, ["level"], WRITER)
        with self.assertRaises(ValueError):
            settings.convert(backup(page(9, u8(0, QR, 2), item(2, b"cq", 0x41, b"x"))), ["qr"], WRITER)

    def test_writer_refuses_malformed_input(self):
        row = struct.pack("<16s16sH", b"level", b"a", 1) + b"x"
        for stream in (b"", b"S3K1", b"XXXX" + row, b"S3K1" + row * 2, b"S3K1" + row[:-1],
                       b"S3K1" + b"x" * 16 + row[16:], b"S3K1" + row + bytes(65536)):
            proc = subprocess.run([WRITER], input=stream, stdout=subprocess.PIPE)
            self.assertNotEqual(proc.returncode, 0)
            self.assertFalse(proc.stdout)

    def test_private_destination_and_no_overwrite(self):
        with tempfile.TemporaryDirectory() as work:
            source, out = Path(work) / "backup", Path(work) / "native"
            source.write_bytes(SAMPLE)
            with self.assertRaises(ValueError):
                settings.migrate(source, out, ["clock"], WRITER)
            self.assertFalse(out.exists())
            settings.migrate(source, out, [], WRITER)
            self.assertEqual(out.stat().st_mode & 0o077, 0)
            self.assertNotIn(SECRET, out.read_bytes())
            for path in (source, out):
                with self.assertRaises(FileExistsError):
                    settings.migrate(source, path, ["qr"], WRITER)
            self.assertEqual(source.read_bytes(), SAMPLE)
            self.assertNotIn(SECRET, out.read_bytes())


if __name__ == "__main__":
    if len(sys.argv) > 1 and not sys.argv[1].startswith("-"):
        WRITER = Path(sys.argv.pop(1)).resolve()
    unittest.main()
