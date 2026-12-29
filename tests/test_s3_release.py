"""Check the release tools on the files of the real board build. Run after make s3-factory.

Every test works on a copy. The keys are made here, in a temporary folder.
"""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/release"))
sys.path.insert(0, str(ROOT / "targets/s3/boot"))
sys.path.insert(0, str(ROOT / "tests"))
import bundle
import pack
import sign
import test_release
from test_s3_factory import own_index
from build import HEADER
from image import encode
from public_keys import source_keys

VERSION = (ROOT / "version.txt").read_text().strip()


class Build(unittest.TestCase):
    """A copy of the board's build, which a test may damage."""

    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.board = self.root / "board"
        shutil.copytree(bundle.BOARD, self.board)
        self.replace(bundle, "BOARD", self.board)

    def replace(self, module, name, value):
        patched = patch.object(module, name, value)
        patched.start()
        self.addCleanup(patched.stop)

    def loader(self, *key):
        """The loader for the copy's system, as the board build makes it."""
        subprocess.run(["sh", ROOT / "targets/s3/boot/loader/build.sh", self.board / "primary.bin",
                        self.board / "rescue.bin", self.board, "--ota", *key],
                       check=True, stdout=subprocess.DEVNULL, env={**os.environ, "PYTHON": sys.executable})

    def factory(self):
        """The factory archive of the copy, so that a check behind it can be reached."""
        path = self.root / "factory.zip"
        path.write_bytes(bundle.archive(bundle.entries(factory=True)))
        self.replace(bundle, "FACTORY", path)

    def refused(self, reason, version=VERSION):
        with self.assertRaisesRegex((ValueError, SystemExit), reason):
            pack.release(version)


class Pack(Build):
    def test_the_real_build(self):
        files, manifest = pack.release(VERSION)
        self.assertEqual({name.replace(VERSION, "V") for name in files},
                         {"sumios-V-full.bin", "sumios-V-install.pyz", "sumios-V.elf", "sumios-V-licences.txt"})
        full = files[f"sumios-{VERSION}-full.bin"]
        self.assertEqual(bundle.digest(full), manifest["sha256"])
        primary = (self.board / "primary.bin").read_bytes()
        at = bundle.LAYOUT["system_a"].offset
        self.assertEqual(full[at:at + len(primary)], primary)
        licences = files[f"sumios-{VERSION}-licences.txt"]
        for words in ("Mozilla Public License", "Espressif Systems", "Version 2.0, January 2004", "Jouni Malinen",
                      "Redistributions in binary form must reproduce"):
            self.assertIn(words.encode(), licences)
        path = self.root / "install.pyz"
        path.write_bytes(files[f"sumios-{VERSION}-install.pyz"])
        said = subprocess.run([sys.executable, "-IBS", path, "check"], check=True, capture_output=True, text=True)
        self.assertIn(manifest["sha256"], said.stdout)

    def test_changed_or_mixed_files(self):
        for name, at, reason in (("primary.bin", 40, "primary"), ("primary.bin", -1, "primary"),
                                 ("rescue.bin", 60, "rescue"), ("loader.bin", 60, "loader"),
                                 ("apps.bin", 100, "app partition"), ("primary.elf", 20000, "ELF|agree")):
            path = self.board / name
            good = path.read_bytes()
            bad = bytearray(good)
            bad[at] ^= 1
            path.write_bytes(bad)
            with self.subTest(name=name, at=at):
                self.refused(reason)
            path.write_bytes(good)
        pack.release(VERSION)

    def test_no_system_without_wifi(self):
        """As make test-s3-apps leaves one behind, for the emulator."""
        elf = self.board / "primary.elf"
        name = b"\0esp_wifi_init_internal\0"
        raw = elf.read_bytes()
        self.assertEqual(raw.count(name), 1)
        elf.write_bytes(raw.replace(name, name.replace(b"init", b"none")))
        self.refused("The link map is not the one")
        self.replace(bundle, "check_linked", lambda elf, link_map: None)
        self.factory()
        self.refused("The system has no Wi-Fi")

    def test_archive_of_another_build(self):
        old = self.root / "old.zip"
        old.write_bytes(bundle.FACTORY.read_bytes()[:-1] + b"\1")
        self.replace(bundle, "FACTORY", old)
        self.refused("SHA-256 mismatch")

    def test_other_version(self):
        self.refused("The build is", version="9.9.9")
        # An older system under a new loader: only the system itself says so.
        elf = self.board / "primary.elf"
        raw = elf.read_bytes()
        old = VERSION[:-1] + ("0" if VERSION[-1] != "0" else "1")
        self.assertIn(f'"version":"{VERSION}"'.encode(), raw)
        elf.write_bytes(raw.replace(f'"version":"{VERSION}"'.encode(), f'"version":"{old}"'.encode()))
        (self.board / "primary.bin").write_bytes(encode(elf.read_bytes(), cold=True))
        self.loader()
        self.factory()
        self.refused("The system says")

    def test_no_test_key_in_the_loader(self):
        test_release.make_key(self.root)
        self.loader(self.root / "key.h")
        self.refused("Loader contains a test or unknown update key")

    def test_no_test_key_in_the_system(self):
        point = test_release.make_key(self.root)
        elf = self.board / "primary.elf"
        raw = elf.read_bytes()
        spare = source_keys()[1]
        self.assertEqual(raw.count(spare), 1)
        elf.write_bytes(raw.replace(spare, point))
        (self.board / "primary.bin").write_bytes(encode(elf.read_bytes(), cold=True))
        self.loader()  # Pins the changed system, so that nothing but the key is wrong.
        self.refused("Native build contains a test or unknown update key")

    def test_apps_have_to_be_published(self):
        _, manifest = pack.release(VERSION)
        store = self.root / "store"
        for name in manifest["packages"]:
            raw = (bundle.OUT / "apps" / f"{name}.app").read_bytes()
            version = HEADER.unpack_from(raw)[13].rstrip(b"\0").decode()
            (store / name).mkdir(parents=True)
            (store / name / f"{version}.app").write_bytes(raw)
        self.assertEqual(pack.unpublished(manifest["packages"], self.root), [])
        file = next((store / "level").iterdir())
        file.write_bytes(file.read_bytes() + b"\0")
        next((store / "qr").iterdir()).unlink()
        said = pack.unpublished(manifest["packages"], self.root)
        self.assertEqual(len(said), 2)
        self.assertRegex(said[0], "^level .* is not the package published")
        self.assertRegex(said[1], "^qr .* is not published$")


class Sign(test_release.Keyed):
    """The signed files of the real build, with a key made for this run."""

    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        cls.files, cls.manifest = pack.release(VERSION)

    def setUp(self):
        super().setUp()
        self.folder = self.root / "release"
        self.folder.mkdir()
        self.update = self.folder / f"sumios-{VERSION}.s3u"
        self.unsigned(self.files)

    def unsigned(self, files):
        for path in self.folder.iterdir():
            path.unlink()
        for name, raw in files.items():
            (self.folder / name).write_bytes(raw)
        (self.folder / "SHA256SUMS").write_text(pack.sums(files))

    def not_signed(self, reason):
        self.refused(reason, self.folder)
        self.assertFalse(self.update.exists() or (self.folder / "system.json").exists())

    def test_sign_then_offer(self):
        self.tool(self.folder)
        names = {path.name for path in self.folder.iterdir()}
        self.assertEqual(names, {*self.files, self.update.name, "system.json", "SHA256SUMS"})
        # The sums are of the files as they lie there now, all but themselves.
        run = subprocess.run(["shasum", "-a", "256", "-c", "SHA256SUMS"], cwd=self.folder,
                             capture_output=True, text=True, check=True)
        self.assertEqual(run.stdout.count(": OK"), len(names) - 1)
        update = self.update.read_bytes()
        self.assertEqual(update[256:], (bundle.BOARD / "primary.bin").read_bytes())
        described = json.loads((self.folder / "system.json").read_text())
        self.assertEqual((described["version"], described["size"], described["sha256"]),
                         (VERSION, len(update), bundle.digest(update)))
        self.assertNotIn("expires", described)
        self.assertEqual(self.device(self.update), "")
        for at in (100, 256 + 40, 256 + 0x20000, len(update) - 1):
            bad = bytearray(update)
            bad[at] ^= 1
            broken = self.root / "broken.s3u"
            broken.write_bytes(bad)
            self.assertIn("refused", self.device(broken))
        # The page takes these files as they are.
        site = self.root / "site"
        subprocess.run([sys.executable, "-B", ROOT / "tools/site/build.py", "--release", self.folder, "--out", site,
                        "--index", own_index(self.manifest, self.root)], check=True, stdout=subprocess.DEVNULL)
        node = shutil.which("node")
        if node:
            subprocess.run([node, ROOT / "site/test_image.mjs", site], check=True)
        else:
            print("skipped: the page's own check of the image needs node on PATH")
        lists = self.root / "updates"
        self.tool("--offer", self.folder, "--lists", lists)
        for channel in ["test"] + ([] if "-" in VERSION else ["stable"]):
            self.assertEqual(self.device(self.update, lists / f"s3-{channel}.json"), "")
        # A second signature would make another file than the one described.
        self.refused("signed already", self.folder)
        self.assertEqual(self.update.read_bytes(), update)
        subprocess.run(["make", "-s", "-C", ROOT, "build/host/check_release", "BUILD=build/host",
                        f"PYTHON={sys.executable}"], check=True, env=test_release.CLEAN)
        self.assertIn("refused", self.device(self.update, program=ROOT / "build/host/check_release"))

    def test_files_that_are_not_signed(self):
        for name in self.files:
            path = self.folder / name
            path.write_bytes(self.files[name][:-1] + b"\1")
            with self.subTest(changed=name):
                self.not_signed("not the file that SHA256SUMS describes")
            path.write_bytes(self.files[name])
        # With matching sums the parts still have to be from one build.
        full, elf = f"sumios-{VERSION}-full.bin", f"sumios-{VERSION}.elf"
        for name, at, reason in ((full, 0x20100, "another image"), (elf, 20000, "cannot be signed")):
            bad = bytearray(self.files[name])
            bad[at] ^= 1
            self.unsigned({**self.files, name: bytes(bad)})
            with self.subTest(name=name):
                self.not_signed(reason)
        self.unsigned({name: raw for name, raw in self.files.items() if name != elf})
        self.not_signed("exactly the files")
        self.unsigned(self.files)
        self.replace(pack, "current_version", lambda: "9.9.9")
        self.replace(pack, "changes", lambda version: "- One.")
        self.not_signed("exactly the files of pack.py for 9.9.9")


if __name__ == "__main__":
    unittest.main()
