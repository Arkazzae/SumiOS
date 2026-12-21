"""Check the real archive, including a boot from its raw disk in snapshot mode."""
import hashlib
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
import zipfile
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "boot"))
import bundle
from emulator.run import boot, catalog, packages, FRAMES


class Bundle(unittest.TestCase):
    def test_exact_inputs(self):
        raw = bundle.DEST.read_bytes()
        self.assertEqual(raw, bundle.archive(bundle.entries()))
        with zipfile.ZipFile(bundle.DEST) as archive:
            lines = archive.read("SHA256SUMS").decode().splitlines()
            sums = {name: digest for digest, name in (line.split() for line in lines)}
            self.assertEqual(set(sums), {bundle.DISK, "manifest.json", "licences.txt", "README.txt"})
            for name, digest in sums.items():
                self.assertEqual(hashlib.sha256(archive.read(name)).hexdigest(), digest)
            manifest = json.loads(archive.read("manifest.json"))
            disk = archive.read(bundle.DISK)
        self.assertEqual(manifest["sha256"], sums[bundle.DISK])
        self.assertEqual(manifest["packages"], {
            name: hashlib.sha256(blob).hexdigest() for name, blob in bundle.catalog().items()})
        expected = bytearray(b"\xff") * (8 << 20)
        for file, address in (("loader", 0), ("primary", 0x20000), ("rescue", 0x2a0000),
                              ("apps", 0x530000)):
            data = (bundle.BOARD / f"{file}.bin").read_bytes()
            expected[address:address + len(data)] = data
        self.assertEqual(disk, expected)
        with tempfile.TemporaryDirectory() as name:
            folder = Path(name)
            (folder / bundle.DISK).write_bytes(disk)
            frame = FRAMES.with_name("flash-apps.rgb565").read_bytes()
            boot(os.environ.get("QEMU_XTENSA", "qemu-system-xtensa"), folder, bundle.DISK,
                 ["S3:primary", "@ready", "@store-ready", *catalog(packages()), "@first",
                  f"F{zlib.crc32(frame):08x}", "@interactive", "@timer-ok"])

    def test_notices_cover_the_compiled_roots(self):
        # The Mozilla roots are compiled into the services image.
        text = bundle.notices().decode()
        notice = (bundle.ROOT / "LICENSES/Mozilla-CA-MPL-2.0.txt").read_text().rstrip()
        self.assertIn(f"===== LICENSES/Mozilla-CA-MPL-2.0.txt =====\n\n{notice}\n", text)

    def test_test_firmware_is_rejected(self):
        for name, reason in (("session", "interactive"), ("vault", "entropy"), ("card", "key"),
                             ("hid", "USB host"), ("portal", "USB host")):
            folder = bundle.OUT / "with-apps" / name
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, reason):
                bundle.verify_primary((folder / "primary.elf").read_bytes(),
                                      (folder / "primary.bin").read_bytes(), bundle.catalog())

    def test_mixed_builds(self):
        elf = (bundle.BOARD / "primary.elf").read_bytes()
        data = (bundle.BOARD / "primary.bin").read_bytes()
        apps = bundle.catalog()
        with self.assertRaisesRegex(ValueError, "ELF"):
            bundle.verify_primary(elf, data[:-16], apps)
        apps["qr"] = apps["level"]
        with self.assertRaisesRegex(ValueError, "table"):
            bundle.verify_primary(elf, data, apps)
        with self.assertRaisesRegex(ValueError, "partition"):
            bundle.app_image(apps)


if __name__ == "__main__":
    unittest.main()
