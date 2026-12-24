"""An image with Espressif's closed driver carries the licences of its parts, on a
made-up ELF."""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest import mock

HERE = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(HERE / "boot"), str(HERE)]
import bundle
from test_image import planned

OURS = planned([], symbols={"wifi_mac_start": 0x42000000})
THEIRS = planned([], symbols={"wifi_mac_start": 0x42000000, "esp_wifi_init_internal": 0x42000100})
MOZILLA = (bundle.ROOT / "LICENSES/Mozilla-CA-MPL-2.0.txt").read_bytes()


class Notices(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(dir=bundle.ROOT / "build")
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name) / "espressif"
        (self.folder / "wpa").mkdir(parents=True)
        (self.folder / "LICENSE.txt").write_text("The one of the libraries.\n")
        (self.folder / "wpa/README.txt").write_text("The one of the supplicant.\n")
        patched = mock.patch.object(bundle, "ESPRESSIF", self.folder)
        patched.start()
        self.addCleanup(patched.stop)

    def test_whose(self):
        self.assertEqual(bundle.driver_notices(OURS), [])
        self.assertEqual([p.read_text()[:19] for p in bundle.driver_notices(THEIRS)], ["The one of the libr", "The one of the supp"])

    def test_none_without_its_text(self):
        for name in ("LICENSE.txt", "wpa/README.txt"):
            text = (self.folder / name).read_text()
            (self.folder / name).unlink()
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, f"{name} is missing"):
                bundle.driver_notices(THEIRS)
            bundle.driver_notices(OURS)
            (self.folder / name).write_text(text)

    def test_checked(self):
        whole = MOZILLA + b"The one of the libraries.\nThe one of the supplicant.\n"
        bundle.check_notices(THEIRS, whole)
        bundle.check_notices(OURS, MOZILLA)
        for elf, text, name in ((OURS, whole[len(MOZILLA):], "Mozilla"), (THEIRS, MOZILLA, "LICENSE"),
                                (THEIRS, whole.replace(b"supplicant", b""), "README"),
                                (THEIRS, whole.replace(b"libraries", b""), "LICENSE")):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, f"lacks {name}"):
                bundle.check_notices(elf, text)


if __name__ == "__main__":
    unittest.main()
