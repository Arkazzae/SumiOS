"""Offline USB package provisioning, using miniature ZIPs and no network."""
import hashlib
from pathlib import Path
import stat
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/portal_usb"))
import prepare as usb


class Packages(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.archive = Path(temp.name)
        self.output = self.archive / "managed_components"
        self.package = usb.Package("sample", "1.2.3~4", "", "")
        self.root = self.output / self.package.directory
        self.zip = self.archive / self.package.filename
        self.make([("lib/test.c", b"code")])
        self.package = self.package._replace(tree=hashlib.sha256(
            b"lib/test.c" + hashlib.sha256(b"code").hexdigest().encode()).hexdigest())

    def make(self, entries):
        with zipfile.ZipFile(self.zip, "w") as archive:
            for name, data in entries:
                archive.writestr(name, data)
        self.package = self.package._replace(archive=hashlib.sha256(self.zip.read_bytes()).hexdigest())

    def test_existing_tree_and_archive(self):
        self.assertEqual(self.zip.name, "espressif__sample-v1.2.3_4.zip")
        usb.prepare(self.package, self.output, self.archive)
        self.assertEqual((self.root / "lib/test.c").read_bytes(), b"code")
        (self.root / "CHECKSUMS.json").write_text("{}")
        with patch.object(usb, "urlopen", side_effect=AssertionError):
            usb.prepare(self.package, self.output)
            usb.prepare(self.package, self.output, check=True)
        (self.root / "lib/test.c").write_bytes(b"edited")
        with self.assertRaises(ValueError):
            usb.prepare(self.package, self.output, self.archive)
        self.assertEqual((self.root / "lib/test.c").read_bytes(), b"edited")

    def test_pins(self):
        cmake = (ROOT / "components/portal_usb/deps.cmake").read_text()
        for package in usb.PACKAGES:
            self.assertIn(f"usb_dependency({package.name} {package.tree})", cmake)

    def test_check_does_not_install(self):
        with patch.object(usb, "urlopen", side_effect=AssertionError), self.assertRaises(ValueError):
            usb.prepare(self.package, self.output, check=True)
        self.assertFalse(self.output.exists())

    def test_changed_zip_and_wrong_tree(self):
        with self.assertRaises(ValueError):
            usb.prepare(self.package._replace(tree="wrong"), self.output, self.archive)
        self.assertFalse(self.root.exists())
        self.zip.write_bytes(b"truncated")
        with self.assertRaises(ValueError):
            usb.prepare(self.package, self.output, self.archive)
        self.assertFalse(self.root.exists())

    def test_bad_paths_and_links(self):
        link = zipfile.ZipInfo("socket")
        link.external_attr = (stat.S_IFLNK | 0o777) << 16
        for item in ("../outside", "/absolute", "a/../outside", "a\\outside", "C:/bad",
                     ".component_hash", link):
            with self.subTest(item=item):
                self.make([(item, b"x")])
                with self.assertRaisesRegex(ValueError, "Unsupported archive entry"):
                    usb.prepare(self.package, self.output, self.archive)
                self.assertFalse(self.root.exists())
        usb_root = self.output / "real"
        usb_root.mkdir()
        self.root.symlink_to(usb_root, target_is_directory=True)
        with self.assertRaises(ValueError):
            usb.prepare(self.package, self.output, self.archive)


if __name__ == "__main__":
    unittest.main()
