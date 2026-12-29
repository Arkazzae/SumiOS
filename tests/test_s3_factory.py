"""Exercise the actual factory archive, ROM transfer, native boots and recovery."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import unittest
from unittest.mock import patch
import zipfile

from test_s3_install import Device, installer
from test_s3_settings import SAMPLE, SECRET
import s3_flash as flash
import s3_factory as factory
import bundle
from emulator.run import boot, catalog, first_picture, packages
from flash_layout import FLASH, SECTOR, TABLE, partition_table


def checksums(files):
    return "".join(f"{factory.digest(data)}  {name}\n"
                   for name, data in files.items() if name != "SHA256SUMS").encode()


def own_index(manifest, folder):
    """A sumios.json with the optional packages of this build, as if they were published."""
    path = folder / "sumios.json"
    path.write_text(json.dumps({"apps": [
        {"id": name, "versions": [{"size": size, "sha256": manifest["packages"][name]}]}
        for name, size in manifest["store_sizes"].items()]}))
    return path


class Factory(Device):
    @classmethod
    def setUpClass(cls):
        cls.archive = bundle.FACTORY
        cls.trusted = factory.digest(cls.archive.read_bytes())
        cls.clean = factory.read(cls.archive, cls.trusted)
        cls.files = bundle.entries(factory=True)

    def setUp(self):
        super().setUp()
        self.board.boot = b"ESP-ROM:esp32s3\n@sumios-s3-running\n"
        self.board.flash[0x10000:0x20000] = SAMPLE
        self.board.flash[0x9000:0x9008] = b"old slot"
        self.board.flash[0x2a0000:0x2a0004] = b"test"
        self.board.flash[-128:] = bytes(range(128))
        self.start = bytes(self.board.flash)

    def install(self, **kw):
        installer.transfer("install", self.port, self.path, archive=self.archive, sha256=self.trusted, **kw)

    def startup(self, image, frame):
        disk = self.root / "factory.raw"
        disk.write_bytes(image)
        boot(os.environ.get("QEMU_XTENSA", "qemu-system-xtensa"), self.root, disk.name,
             ["S3:primary", "@ready", "@store-ready", *catalog(packages()),
              *first_picture(frame), "@interactive", "@timer-ok"], persist=True)
        self.assertEqual(disk.read_bytes(), image)

    def test_exact_factory_boot(self):
        self.assertEqual(bundle.archive(self.files), self.archive.read_bytes())
        table = partition_table(factory.LAYOUT)
        expected = bytearray(bundle.entries()[bundle.DISK])
        expected[TABLE:TABLE + len(table)] = table
        self.assertEqual(self.clean, expected)
        self.startup(self.clean, "start-apps")

    def test_optional_packages_are_pinned_but_not_installed(self):
        manifest = json.loads(self.files["manifest.json"])
        apps = factory.LAYOUT["apps"]
        initial = factory.scan(self.clean[apps.offset:apps.offset + apps.size])
        self.assertEqual(list(initial), ["calculator", "clock", "keyboard", "level", "qr", "snake"])
        catalog = bundle.catalog()
        self.assertEqual(manifest["store_sizes"],
                         {name: len(blob) for name, blob in catalog.items() if name not in initial})
        self.assertTrue({"pedometer", "video", "map", "flashcards", "wikipedia"} <=
                        manifest["store_sizes"].keys())
        # A release has the published packages. This build may be ahead of them.
        index = own_index(manifest, self.root)
        recovered = factory.examine(self.clean, index)
        self.assertEqual(recovered["packages"], manifest["packages"])
        self.assertEqual(recovered["store_sizes"], manifest["store_sizes"])
        # The signed catalogue can still name Snake after its flash page is gone.
        missing = bytearray(self.clean)
        at = missing.index(initial["snake"], apps.offset)
        missing[at:at + len(initial["snake"])] = b"\xff" * len(initial["snake"])
        with self.assertRaisesRegex(ValueError, "preinstalled"):
            factory.examine(bytes(missing), index)
        manifest["packages"]["pedometer"] = "0" * 64
        with self.assertRaisesRegex(ValueError, "table"):
            factory.validate(self.clean, manifest)

    def test_portable_installer(self):
        # Only the zipapp crosses into the empty working directory. Isolated
        # mode ignores PYTHONPATH and -S disables third-party packages.
        name = "sumios-s3-install.pyz"
        path = self.root / name
        shutil.copyfile(self.archive.with_name(name), path)
        def run(*args, data=b"", check=True):
            return subprocess.run([sys.executable, "-IBS", *args], cwd=self.root, input=data,
                                  capture_output=True, check=check, timeout=15)

        self.assertEqual(run(name, "check").stdout.decode().split()[0], factory.digest(self.clean))
        with zipfile.ZipFile(path) as archive:
            files = {item: archive.read(item) for item in archive.namelist()}
        self.assertEqual(files["SHA256SUMS"], checksums(files))
        self.assertEqual(files[bundle.FACTORY_IMAGE], self.clean)
        # Exercise the embedded NVS reader, layout and writer without a C
        # compiler. The separate host suite compares the result with C.
        probe = """import sys
sys.path.insert(0, sys.argv[1])
import s3_install, s3_settings
assert s3_install.__file__.startswith(sys.argv[1])
assert s3_settings.__file__.startswith(sys.argv[1])
sys.stdout.buffer.write(s3_settings.convert(sys.stdin.buffer.read(), ['level']))
"""
        output = run("-c", probe, str(path), data=SAMPLE).stdout
        self.assertEqual(output, installer.with_settings(self.start, self.clean, ["level"])[0x10000:0x20000])
        self.assertNotIn(SECRET, output)
        files[bundle.FACTORY_IMAGE] = self.clean[:-1] + bytes([self.clean[-1] ^ 1])
        path.write_bytes(bundle.archive(files))
        bad = run(name, "check", check=False)
        self.assertNotEqual(bad.returncode, 0)
        self.assertIn(b"Damaged embedded firmware", bad.stderr)

    def test_full_rom_migration_and_restore(self):
        # Exercise all 131072 ROM reads and the exact BEGIN/DATA/digest wire
        # protocol. Check the on-disk backup at the first flash erase.
        program = flash._program
        def verified(line, address, data):
            if not line.erases:
                self.assertEqual(installer.load_backup(self.path)[1], self.start)
            program(line, address, data)

        with patch.object(flash, "_program", verified):
            self.install(migrate=True, apps=["level"])
        self.assertEqual(self.board.ops.count(flash.READ), FLASH // flash.READ_BLOCK)
        self.assertEqual(self.board.erases[-1], (0, SECTOR))
        image = bytes(self.board.flash)
        self.assertEqual(image[:0x10000], self.clean[:0x10000])
        self.assertEqual(image[0x20000:], self.clean[0x20000:])
        self.assertIn(b"firstsecond", image[0x10000:0x20000])
        self.assertNotIn(SECRET, image)
        self.startup(image, "start-apps-pl")
        self.board.erases.clear()
        installer.transfer("restore", self.port, self.path)
        self.assertEqual(self.board.erases[-1], (0, SECTOR))
        self.assertEqual(self.board.flash, self.start)
        self.assertEqual(installer.load_backup(self.path)[1], self.start)

    def test_backup_or_conversion_failure_skips_erase(self):
        with patch.object(installer, "snapshot", return_value=self.start):
            with patch.object(installer.os, "fsync", side_effect=OSError("disk full")):
                with self.assertRaises(OSError):
                    self.install()
            self.assertFalse(self.path.exists())
            with patch.object(installer, "load_backup", return_value=(bytes(32), b"bad")):
                with self.assertRaisesRegex(RuntimeError, "readback"):
                    self.install()
            self.path = self.root / "another.s3bak"
            with self.assertRaisesRegex(ValueError, "Missing"):
                self.install(migrate=True, apps=["notes"])
        self.assertFalse(self.board.erases)
        self.assertEqual(self.board.flash, self.start)

    def test_rescue_is_not_a_successful_install(self):
        self.board.boot = b"@sumios-s3-recovery\n"
        with patch.object(installer, "snapshot", return_value=self.start):
            with self.assertRaisesRegex(RuntimeError, "rescue"):
                self.install()
        self.assertEqual(self.board.flash, self.clean)
        self.assertEqual(installer.load_backup(self.path)[1], self.start)

    def test_blank_board_and_native_settings(self):
        self.board.flash[:] = b"\xff" * FLASH
        with patch.object(installer, "snapshot", return_value=bytes(self.board.flash)):
            self.install()
        self.assertEqual(self.board.flash, self.clean)
        self.assertEqual(installer.load_backup(self.path)[1], b"\xff" * FLASH)
        imported = installer.with_settings(self.start, self.clean, ["level"])
        self.assertEqual(installer.with_settings(imported, self.clean, []), imported)
        with self.assertRaises(ValueError):
            installer.with_settings(imported, self.clean, ["level"])

    def test_mixed_or_modified_images_before_usb(self):
        self.assertEqual(self.files["SHA256SUMS"], checksums(self.files))
        self.archive = self.root / "bad.zip"
        for offset in (TABLE, 0x9000, 0x10000, 0x20110, 0x40020, 0x2a0044, 0x530004, FLASH - 1):
            # Even a repacked archive with matching file and region hashes
            # still needs a good envelope, the packages of its table and blank gaps.
            raw = bytearray(self.clean)
            raw[offset] ^= 1
            files = dict(self.files)
            manifest = json.loads(files["manifest.json"])
            manifest["sha256"] = factory.digest(raw)
            for region in manifest["regions"].values():
                at = region["offset"]
                region["sha256"] = factory.digest(raw[at:at + region["bytes"]])
            files[bundle.FACTORY_IMAGE] = bytes(raw)
            files["manifest.json"] = json.dumps(manifest).encode()
            files["SHA256SUMS"] = checksums(files)
            archive = bundle.archive(files)
            self.trusted = factory.digest(archive)
            self.archive.write_bytes(archive)
            with self.subTest(offset=hex(offset)), self.assertRaises(ValueError):
                self.install()
        self.archive = bundle.DEST
        self.trusted = hashlib.sha256(self.archive.read_bytes()).hexdigest()
        with self.assertRaises(ValueError):
            self.install()
        self.assertFalse(self.board.ops)
        self.assertFalse(self.path.exists())


if __name__ == "__main__":
    unittest.main()
