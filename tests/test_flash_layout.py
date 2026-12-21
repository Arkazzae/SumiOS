"""Verify the shipped partition format and both types of full flash image."""
import hashlib
import json
import struct
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/release"))
import pack
import prepare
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

    def test_release_payloads(self):
        boot = bytes.fromhex("e901023fa0883c40ee000000090000000063000000000001")
        boot += struct.pack("<II", 0x403cb700, 4) + b"\1\2\3\4" + bytes(11) + b"\xeb"
        boot += hashlib.sha256(boot).digest()
        pack.check_image(boot)
        for offset in (0, 1, 2, 3, 12, 23, 28, 31, 32, 45, 47, 79):
            bad = bytearray(boot)
            bad[offset] ^= 1
            if offset < 48:
                bad[48:] = hashlib.sha256(bad[:48]).digest()
            with self.subTest(offset=offset), self.assertRaises(SystemExit):
                pack.check_image(bad)
        inputs = {"bootloader/bootloader.bin": (0, boot),
                  "partition_table/partition-table.bin": (0x8000, partition_table(self.layout)),
                  "ota_data_initial.bin": (0x9000, b"\xff" * 8192),
                  "sumios.bin": (0x20000, boot),
                  "apps/apps.bin": (0x530000, b"A" * 0x2d0000)}
        expected = bytearray(b"\xff") * 0x800000
        for name, (at, raw) in inputs.items():
            path = self.out / name
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(raw)
            expected[at:at + len(raw)] = raw
        dest = self.out / "full.bin"
        with patch.object(pack, "BUILD", self.out):
            pack.full_image(dest)
            self.assertEqual(dest.read_bytes(), expected)
            for name in inputs:
                path = self.out / name
                path.write_bytes(b"")
                with self.subTest(name=name), self.assertRaises((ValueError, SystemExit)):
                    pack.full_image(dest)
                path.write_bytes(inputs[name][1])
            self.assertEqual(dest.read_bytes(), expected)

    def test_apps_identity(self):
        # An update is bound to the place of the apps, not to a build's
        # list: the loader in a device knows no newer one.
        apps = self.layout["apps"]
        expected = hashlib.sha256(b"SumiOS S3 apps 1" + struct.pack("<III", 0x530000, 45 * PAGE, PAGE))
        self.assertEqual(apps_identity(), expected.digest())
        for moved in (apps._replace(offset=apps.offset + PAGE), apps._replace(size=apps.size - PAGE)):
            self.assertNotEqual(apps_identity({**self.layout, "apps": moved}), expected.digest())

    def test_prepared_build(self):
        for file in prepare.FILES:
            path = self.out / file
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(file.encode())
        text = "SumiOS 0.1: notices"
        manifest = {"format": 1, "version": "0.1", "files": prepare.hashes(self.out), "licences": text}
        (self.out / "firmware.json").write_text(json.dumps(manifest))
        with patch.object(pack, "BUILD", self.out):
            self.assertEqual(pack.licences("0.1", True), text)
            with self.assertRaises(SystemExit):
                pack.licences("0.2", True)
            (self.out / "CMakeCache.txt").write_text("SUMIOS_TEST_KEY:STRING=test\n")
            with self.assertRaises(SystemExit):
                pack.licences("0.1", True)
            (self.out / "CMakeCache.txt").write_text("")
            (self.out / "sumios.elf").write_bytes(b"other build")
            with self.assertRaises(SystemExit):
                pack.licences("0.1", True)


if __name__ == "__main__":
    unittest.main()
