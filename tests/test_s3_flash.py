"""An in-memory SPI device and independent ROM packet decoder, no serial port."""
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import flash_layout
import s3_flash as flash


LAYOUT = flash_layout.partitions()
APPS, OTA, SLOT = (LAYOUT[n].offset for n in ("apps", "otadata", "system_b"))


def encode(data):
    return b"\xc0" + data.replace(b"\xdb", b"\xdb\xdd").replace(b"\xc0", b"\xdb\xdc") + b"\xc0"


class Board:
    def __init__(self):
        header = bytes.fromhex("e9 03 02 3f a0 88 3c 40 ee 00 00 00 09 00 00 00 00 63 00 00 00 00 00 01")
        self.flash = bytearray(flash_layout.compose(LAYOUT, header, {}, table=True))
        self.flags = self.crypt = 0
        self.registers = {0x60007044: 0xc0db0201, 0x60007048: 0x81446655, 0x60007050: 1 << 27}
        self.fail = self.wrong_digest = None
        self.erases = []
        self.ops = []
        self.ready = self.closed = False
        self.rts_log = []
        self.boot = b""

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.closed = True

    def set_rts(self, rts):
        self.rts_log.append(rts)
        if self.ready and self.rts_log[-2:] == [True, False]:
            self.input += self.boot

    rts = property(fset=set_rts)

    def reset_input_buffer(self):
        self.input = b""

    def read(self, size):
        data, self.input = self.input[:size], self.input[size:]
        return data

    def write(self, packet):
        assert not self.input and packet[0] == packet[-1] == 192
        raw = packet[1:-1].replace(b"\xdb\xdc", b"\xc0").replace(b"\xdb\xdd", b"\xdb")
        assert encode(raw) == packet
        direction, op, size, check = struct.unpack_from("<BBHI", raw)
        self.ops.append(op)
        data = raw[8:]
        assert direction == 0 and size == len(data) and (op == 3 or check == 0)
        value, payload, repeat = 0, b"", 1
        if op == 8:
            assert data == bytes.fromhex("07071220") + b"U" * 32
            value, repeat = 0x20120707, 8
        elif op == 10:
            address, = struct.unpack("<I", data)
            value = self.registers[address]
        elif op == 20:
            payload = struct.pack("<IB7xII", self.flags, self.crypt, 9, 0)
        elif op == 13:
            assert data == bytes(8)
            self.attached = True
        elif op == 11:
            assert self.attached and struct.unpack("<6I", data) == (0, 8388608, 65536, 4096, 256, 65535)
            self.ready = True
        elif op == 14:
            address, length = struct.unpack("<2I", data)
            assert self.ready and 0 < length <= 64
            payload = self.flash[address:address + length].ljust(64, b"\0")
        elif op == 19:
            address, length, a, b = struct.unpack("<4I", data)
            assert self.ready and not (a or b)
            payload = hashlib.md5(self.flash[address:address + length], usedforsecurity=False).hexdigest().encode()
            if address == self.wrong_digest:
                payload = b"0" * 32
        elif op == 2:
            n, blocks, unit, start, encrypted = struct.unpack("<5I", data)
            assert self.ready and n == blocks * unit and unit == 1024 and not encrypted
            assert not (start % 4096 or n % 4096)
            self.erases.append((start, n))
            self.flash[start:start + n] = b"\xff" * n
            self.start, self.block, self.blocks = start, 0, blocks
        elif op == 3:
            n, seq, a, b = struct.unpack_from("<4I", data)
            assert n == 1024 and seq == self.block < self.blocks and not (a or b)
            assert len(data) == n + 16
            for byte in data[16:]:
                check ^= byte
            assert check == 0xef
            address = self.start + n * seq
            self.flash[address:address + n] = data[16:]
            self.block += 1
        else:
            raise AssertionError(f"Forbidden command {op:#x}")
        status = b"\1\x05\0\0" if self.fail == op else bytes(4)
        head = struct.pack("<BBHI", 1, op, len(payload) + 4, value)
        self.input = encode(head + payload + status) * repeat
        return len(packet)


class Transfers(unittest.TestCase):
    def setUp(self):
        self.board = Board()
        for mock in (patch.object(flash.wire, "open_line", lambda port: self.board),
                     patch.object(flash.wire.time, "sleep")):
            mock.start()
            self.addCleanup(mock.stop)

    def test_preflight_is_read_only(self):
        for fail in (False, True):
            self.board.ops.clear()
            if fail:
                self.board.wrong_digest = flash_layout.TABLE
                with self.assertRaises(RuntimeError):
                    flash.check("test")
            else:
                flash.check("test")
            self.assertEqual(set(self.board.ops), {8, 20, 0x0d, 0x0b, 0x0e, 0x13})
            self.assertEqual(self.board.erases, [])
            self.assertEqual(self.board.rts_log[-2:], [True, False])

    def test_backup(self):
        data = bytes(range(256)) + b"\xdb\xc0"
        self.board.flash[SLOT:SLOT + len(data)] = data
        self.assertEqual(flash.read("test", SLOT, len(data)), data)
        self.assertEqual(self.board.erases, [])
        self.assertTrue(self.board.closed)
        self.board.wrong_digest = SLOT
        with self.assertRaises(RuntimeError):
            flash.read("test", SLOT, len(data))

    def test_device_backup_and_table(self):
        sys.path.insert(0, str(Path(__file__).resolve().parent / "device"))
        import device
        with tempfile.TemporaryDirectory() as work:
            path = Path(work) / "copy.bin"
            table = flash_layout.partition_table(LAYOUT)
            self.assertEqual(device.backup("test", flash_layout.TABLE, len(table), path), path)
            self.assertEqual(path.read_bytes(), table)
            self.board.wrong_digest = APPS
            with self.assertRaises(RuntimeError):
                device.backup("test", APPS, 256, path)
            self.assertEqual(path.read_bytes(), table)
            self.assertFalse(self.board.erases)

    def test_install(self):
        payload = bytes(range(256)) * (LAYOUT["apps"].size // 256)
        before = self.board.flash[:APPS]
        flash.install_apps("test", payload)
        self.assertEqual(self.board.flash[:APPS], before)
        self.assertEqual(self.board.flash[APPS:], payload)
        self.assertEqual(self.board.erases, [(APPS, len(payload))])
        self.assertEqual(self.board.rts_log[-2:], [True, False])

    def test_metadata_last(self):
        data = b"\xc0\xdb" * 2401
        flash.write("test", {OTA: bytes(8192), SLOT: data})
        self.assertEqual(self.board.erases, [(SLOT, 8192), (OTA, 8192)])
        self.assertEqual(self.board.flash[SLOT:SLOT + 8192], data.ljust(8192, b"\xff"))

    def test_failed_write_does_not_select(self):
        for failure in ("checksum", "data"):
            self.board = Board()
            if failure == "checksum":
                self.board.wrong_digest = SLOT
            else:
                self.board.fail = 3
            with self.assertRaises(RuntimeError):
                flash.write("test", {OTA: bytes(8192), SLOT: bytes(101)})
            self.assertEqual(self.board.erases, [(SLOT, 4096)])
            self.assertTrue(self.board.closed)

    def test_checks_before_erase(self):
        for condition in ("encryption", "secure", "layout", "size", "digest", "attach"):
            self.board = Board()
            if condition == "encryption":
                self.board.crypt = 1
            if condition == "secure":
                self.board.flags = 1
            if condition == "layout":
                self.board.flash[0x8034] ^= 1
            if condition == "size":
                self.board.flash[3] = 0x2f
            if condition == "digest":
                self.board.wrong_digest = 0x8000
            if condition == "attach":
                self.board.fail = 13
            with self.subTest(condition=condition), self.assertRaises(RuntimeError):
                flash.write("test", {APPS: bytes(1024)})
            self.assertEqual(self.board.erases, [])

    def test_bounds_checked_before_open(self):
        for bad in ({}, {APPS: b""}, {0: b"loader"}, {APPS + 1: b"x"}, {OTA: b"x"},
                    {SLOT: bytes(4100), SLOT + 4096: b"x"}, {8388608 - 4096: bytes(4097)}):
            with self.assertRaises(ValueError):
                flash.write("test", bad)
        with self.assertRaises(ValueError):
            flash.read("test", SLOT - 1, 2)
        with self.assertRaises(ValueError):
            flash.install_apps("test", b"x")
        self.assertFalse(self.board.rts_log)


if __name__ == "__main__":
    unittest.main()
