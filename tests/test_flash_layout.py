"""Verify the shipped partition format and the composition of a flash image."""
import hashlib
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from flash_layout import PAGE, apps_identity, compose, partition_table, partitions


class Layout(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.out = Path(work.name)
        self.layout = partitions()

    def test_device_format(self):
        raw = partition_table(self.layout)
        self.assertEqual(len(raw), 3072)
        # SHA-256 of the existing alpha.6 device table.
        self.assertEqual(hashlib.sha256(raw).hexdigest(),
                         "fd13422b6c127f8812f8b3a18ed85b3151530d7a091d061a3107597fd981b7ad")
        self.assertEqual(self.layout["settings"][:2], (0x10000, 0x10000))
        self.assertEqual(self.layout["system_b"][:2], (0x2a0000, 0x280000))

    def test_invalid_layout(self):
        original = (ROOT / "partitions.csv").read_text()
        for token, invalid in (("system_b", "system_a"), ("0x2A0000", "0x290000"),
                               ("0x2D0000", "0x2E0000"), ("0x530000", "0x531000"),
                               ("0x9000", "0x8000"), ("0x2000\n", "0\n")):
            data = original.replace(token, invalid)
            self.assertNotEqual(data, original)
            (self.out / "partitions.csv").write_text(data)
            with self.subTest(token=token), self.assertRaises(ValueError):
                partitions(self.out)

    def test_native_placement_and_erased_gaps(self):
        raw = compose(self.layout, b"boot", {"system_a": b"main", "system_b": b"rescue"})
        expected = bytearray(b"\xff") * 0x800000
        expected[:4] = b"boot"
        expected[0x20000:0x20004] = b"main"
        expected[0x2a0000:0x2a0006] = b"rescue"
        self.assertEqual(raw, expected)
        for loader, files in ((b"", {}), (bytes(0x8001), {}), (b"b", {"invalid": b"x"}),
                              (b"b", {"system_a": b""}), (b"b", {"system_b": bytes(0x280001)})):
            with self.assertRaises(ValueError):
                compose(self.layout, loader, files)

    def test_apps_identity(self):
        # An update is bound to the place of the apps, not to a build's
        # list: the loader in a device knows no newer one.
        apps = self.layout["apps"]
        expected = hashlib.sha256(b"SumiOS S3 apps 1" + struct.pack("<III", 0x530000, 45 * PAGE, PAGE))
        self.assertEqual(apps_identity(), expected.digest())
        for moved in (apps._replace(offset=apps.offset + PAGE), apps._replace(size=apps.size - PAGE)):
            self.assertNotEqual(apps_identity({**self.layout, "apps": moved}), expected.digest())


if __name__ == "__main__":
    unittest.main()
