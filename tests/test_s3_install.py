"""Exercise full-device backup, update ordering and ROM recovery on virtual flash."""
from contextlib import redirect_stderr
from io import StringIO
import os
from pathlib import Path
import random
import stat
import tempfile
import unittest
from unittest.mock import patch

from test_s3_flash import Board
import s3_flash as flash
import s3_install as installer
from flash_layout import FLASH, SECTOR, TABLE, partition_table, partitions


class Device(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.path = self.root / "private.s3bak"
        self.board = Board()
        self.port = f"model-{os.getpid()}"
        for mock in (patch.object(flash.wire, "open_line", lambda port: self.board),
                     patch.object(flash.wire.time, "sleep")):
            mock.start()
            self.addCleanup(mock.stop)


class Settings(unittest.TestCase):
    def test_native_volume_under_another_table(self):
        start, size, *_ = partitions()["settings"]
        ours = partition_table(partitions())
        after = bytes(FLASH)
        for table in (ours, bytes([ours[0] ^ 1]) + ours[1:], b"\xff" * len(ours)):
            before = bytearray(b"\xff" * FLASH)
            before[TABLE:TABLE + len(table)] = table
            volume = b"SumiOS S3 KV 01\0".ljust(size, b"\x5a")
            before[start:start + size] = volume
            got = installer.with_settings(bytes(before), after, ())
            self.assertEqual(got, after[:start] + volume + after[start + size:])
            with self.assertRaisesRegex(ValueError, "already includes"):
                installer.with_settings(bytes(before), after, ("level",))
            # An older volume says nothing of itself, so its table has to.
            if table != ours:
                before[start] ^= 1
                with self.assertRaisesRegex(ValueError, "partition layout"):
                    installer.with_settings(bytes(before), after, ())


class Recovery(Device):
    def setUp(self):
        super().setUp()
        # The factory integration test uses real SLIP frames even for the full
        # 131072 ROM reads. Here accelerate repeated power-cut simulations.
        quick = patch.object(flash, "_read", lambda line, pos, n: bytes(line.flash[pos:pos+n]))
        quick.start()
        self.addCleanup(quick.stop)
        self.original = bytes(self.board.flash)

    def transfer(self, action):
        installer.transfer(action, self.port, self.path)

    def test_backup_only(self):
        self.transfer("backup")
        owner, raw = installer.load_backup(self.path)
        self.assertEqual(len(owner), 32)
        self.assertEqual(raw, self.original)
        if os.name == "posix":
            self.assertEqual(stat.S_IMODE(self.path.stat().st_mode), 0o600)
        self.assertEqual(self.board.rts_log[-2:], [True, False])
        self.assertEqual(self.board.erases, [])
        self.board.rts_log.clear()
        with self.assertRaises(FileExistsError):
            self.transfer("backup")
        self.assertFalse(self.board.rts_log)

    def test_bad_archive_before_usb(self):
        archive = self.root / "wrong.zip"
        archive.write_bytes(b"not the expected firmware")
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            installer.transfer("install", self.port, self.path, archive=archive, sha256="0" * 64)
        self.assertFalse(self.board.ops)
        self.assertFalse(self.path.exists())

    def test_wrong_device(self):
        self.transfer("backup")
        self.board.registers[0x60007044] ^= 0x100
        self.board.flash[0] = 0
        with self.assertRaisesRegex(ValueError, "different chip"):
            self.transfer("restore")
        self.assertFalse(self.board.erases)

    def test_split_or_missing_boot_report(self):
        parts = iter([b"noise" * 50 + b"@sum", b"", b"ios-s3-", b"running\n"])
        with patch.object(self.board, "read", lambda n: next(parts)):
            installer.confirm_startup(self.board)
        with self.assertRaises(TimeoutError):
            installer.confirm_startup(self.board, timeout=0)

    def test_corrupt_backup_before_usb(self):
        self.transfer("backup")
        raw = self.path.read_bytes()
        self.board.ops.clear()
        for offset in (0, 19, 512, len(raw) - 1):
            damaged = bytearray(raw)
            damaged[offset] ^= 1
            self.path.write_bytes(damaged)
            with self.assertRaises(ValueError):
                self.transfer("restore")
        for damaged in (raw[:-1], raw + b"\0"):
            self.path.write_bytes(damaged)
            with self.assertRaises(ValueError):
                self.transfer("restore")
        self.assertFalse(self.board.ops)

    def test_fail_closed(self):
        for failure in ("secure", "crypt", "size", "identity", "digest", "register"):
            self.board = Board()
            if failure == "secure":
                self.board.flags = 1
            elif failure == "crypt":
                self.board.crypt = 2
            elif failure == "size":
                self.board.registers[0x60007050] = 2 << 27
            elif failure == "identity":
                self.board.registers[0x60007044] = 0
                self.board.registers[0x60007048] = 0xffff0000
            elif failure == "digest":
                self.board.wrong_digest = 0
            else:
                self.board.fail = 10
            with self.subTest(failure=failure), self.assertRaises(RuntimeError):
                self.transfer("backup")
            self.assertFalse(self.board.erases)
            self.assertFalse(self.path.exists())

    def test_plan_covers_all_sectors_once(self):
        rng = random.Random(49012)
        for changed in ([], list(range(FLASH // SECTOR)), rng.sample(range(FLASH // SECTOR), 743)):
            target = bytearray(self.original)
            for i in changed:
                target[(i + 1) * SECTOR - 1] ^= 1
            written = bytearray(self.original)
            pages = []
            for start, data in installer.changes(self.original, bytes(target)):
                end = start + len(data)
                self.assertEqual((start % SECTOR, end % SECTOR), (0, 0))
                self.assertEqual(start >> 16, (end - 1) >> 16)
                pages.extend(range(start // SECTOR, end // SECTOR))
                written[start:end] = data
            self.assertEqual(sorted(pages), sorted(changed))
            self.assertEqual(written, target)
            if 0 in changed:
                self.assertEqual(pages[-1], 0)
        with self.assertRaises(ValueError):
            list(installer.changes(self.original, b"short"))

    def test_after_interrupted_erase(self):
        self.transfer("backup")
        self.board.flash[0:SECTOR * 2] = bytes(SECTOR * 2)
        self.board.flash[TABLE] ^= 1
        self.board.flash[0x10000] ^= 1
        self.board.flash[-1] ^= 1
        self.board.fail = 3
        with patch.object(flash.wire, "hard_reset") as reset, redirect_stderr(StringIO()), self.assertRaises(RuntimeError):
            self.transfer("restore")
        self.assertTrue(self.board.erases)
        reset.assert_not_called()
        self.board.fail = None
        self.board.erases.clear()
        self.transfer("restore")
        self.assertEqual(self.board.erases[-3:], [(TABLE, SECTOR), (SECTOR, SECTOR), (0, SECTOR)])
        self.assertEqual(self.board.flash, self.original)

    def test_restore_after_loss_of_boot_sector(self):
        self.transfer("backup")
        for start in (0, SECTOR, TABLE, 0x10000):
            self.board.flash[start] ^= 0x40
        program = flash._program
        for stop in (0x10000, TABLE, SECTOR, 0):
            def lose_power(line, address, data):
                if address == stop:
                    line.flash[address:address + len(data)] = b"\xff" * len(data)
                    raise OSError("power cut")
                program(line, address, data)

            with patch.object(flash, "_program", lose_power), redirect_stderr(StringIO()):
                with self.assertRaisesRegex(OSError, "power cut"):
                    self.transfer("restore")
            self.assertEqual(installer.load_backup(self.path)[1], self.original)
        self.assertEqual(self.board.flash[:SECTOR], b"\xff" * SECTOR)
        self.transfer("restore")
        self.assertEqual(self.board.flash, self.original)

    def test_final_readback_includes_unchanged_bytes(self):
        self.transfer("backup")
        self.board.flash[0x20000] = 0
        program = flash._program

        def corrupt_elsewhere(line, address, data):
            program(line, address, data)
            line.flash[-1] ^= 1

        with patch.object(flash, "_program", corrupt_elsewhere), redirect_stderr(StringIO()):
            with self.assertRaisesRegex(RuntimeError, "readback"):
                self.transfer("restore")


if __name__ == "__main__":
    unittest.main()
