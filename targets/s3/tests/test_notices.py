"""An image with Espressif's closed driver carries the notices and licences of all its
parts, on made-up ELFs and link maps."""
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
BOTH = planned([], symbols={"esp_wifi_init_internal": 0x42000100, "btdm_controller_init": 0x42000200})
MAP = "LOAD /x/libunused.a\nLinker script and memory map\n .text.a\n    0x42000000  0x10 "
TOOLS = "/x/lib/esp32s3/libm.a(sf_sin.o)\n .text 0x42000010 0x10 /x/libgcc.a(_divsi3.o)\n"
WIFI = "../../build/vendor/espressif/lib/libpp.a(pp.o)\n"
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
        radio, supplicant = (text for _, text in bundle.driver_notices(THEIRS))
        self.assertRegex(radio, r"(?s)^Copyright .*Espressif.*Apache License, Version 2\.0.*The one of the libraries\.\n$")
        self.assertRegex(supplicant, r"(?s)^Copyright .*Malinen.*BSD.*The one of the supplicant\.\n$")
        self.assertNotIn("btdm", radio)
        self.assertEqual([title for title, _ in bundle.driver_notices(BOTH)],
                         ["Espressif's Wi-Fi driver", "Espressif's Bluetooth controller", "wpa_supplicant"])
        controller = dict(bundle.driver_notices(BOTH))["Espressif's Bluetooth controller"]
        self.assertRegex(controller, r"(?s)^Copyright .*Espressif.*libbtdm_app_flash\.a and libbtbb\.a.*Apache License, "
                         r"Version 2\.0.*The one of the libraries\.\n$")

    def test_every_file(self):
        """Whatever fetch.py brings has a notice, and the text that it names is pinned too."""
        files = {where for s in bundle.VENDOR["sources"] for where, _ in s["files"].values()}
        texts = {n["text"] for n in bundle.VENDOR["notices"]}
        self.assertLessEqual(texts, files)
        self.assertEqual([f for f in sorted(files - texts) if not bundle.notice_of(f)], [])
        for file, title in (("lib/libpp.a", "Espressif's Wi"), ("lib/libbtbb.a", "Espressif's Bl"),
                            ("lib/libbtdm_app_flash.a", "Espressif's Bl"), ("src/phy_init_data.c", "Espressif"),
                            ("wpa/esp_supplicant/src/esp_wpa3.c", "Espressif"), ("wpa/src/common/sae.c", "wpa_"),
                            ("wpa/port/include/os.h", "wpa_")):
            self.assertTrue(bundle.notice_of(file)["title"].startswith(title), file)
        # A library has to be named: another one may have another licence.
        for file in ("lib/libbtdm_app.a", "lib/libpp.a.new", "more/x.c"):
            self.assertIsNone(bundle.notice_of(file), file)

    def test_linked(self):
        bundle.check_linked(OURS, MAP + TOOLS)
        bundle.check_linked(THEIRS, MAP + TOOLS + " .text 0x42000020 0x10 " + WIFI)
        bluetooth = WIFI.replace("libpp", "libbtdm_app_flash")
        bundle.check_linked(BOTH, MAP + WIFI + " .text 0 0 " + bluetooth)
        for elf, text, reason in ((THEIRS, WIFI + " .text 0 0 " + WIFI.replace("libpp", "libbtdm_app"), "lib/libbtdm_app.a is linked"),
                                  (OURS, "/x/libother.a(a.o)\n", "libother.a is linked"),
                                  (THEIRS, "/x/libpp.a(pp.o)\n", "libpp.a is linked"),
                                  (THEIRS, TOOLS, "not the one"), (OURS, WIFI, "not the one"),
                                  (THEIRS, WIFI + " .text 0 0 " + bluetooth, "not the one")):
            with self.subTest(text=text), self.assertRaisesRegex(ValueError, reason):
                bundle.check_linked(elf, MAP + text)

    def test_none_without_its_text(self):
        for name in ("LICENSE.txt", "wpa/README.txt"):
            text = (self.folder / name).read_text()
            (self.folder / name).unlink()
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, f"{name} is missing"):
                bundle.driver_notices(THEIRS)
            bundle.driver_notices(OURS)
            (self.folder / name).write_text(text)

    def test_checked(self):
        whole = MOZILLA + b"".join(text.encode() for _, text in bundle.driver_notices(THEIRS))
        bundle.check_notices(THEIRS, whole)
        bundle.check_notices(OURS, MOZILLA)
        for elf, text, name in ((OURS, whole[len(MOZILLA):], "Mozilla"), (THEIRS, MOZILLA, "Espressif"),
                                (THEIRS, whole.replace(b"supplicant.", b""), "wpa_supplicant"),
                                (THEIRS, whole.replace(b"Malinen", b""), "wpa_supplicant"),
                                (THEIRS, whole.replace(b"libraries.", b""), "Espressif"),
                                (THEIRS, whole.replace(b"Shanghai", b""), "Espressif")):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, f"lacks {name}"):
                bundle.check_notices(elf, text)


if __name__ == "__main__":
    unittest.main()
