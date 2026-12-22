"""Check the release tools on the files of the real board build. Run after make s3-factory.

Every test works on a copy. The keys are made here, in a temporary folder.
"""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/release"))
sys.path.insert(0, str(ROOT / "targets/s3/boot"))
import bundle
import pack
from build import HEADER
from image import encode
from public_keys import source_keys

VERSION = (ROOT / "version.txt").read_text().strip()


def make_key(folder):
    """A key for this run. Returns its public point. The key's row for C lies next to it."""
    subprocess.run([sys.executable, "-BS", ROOT / "tests/device/svc_store/keys.py", folder], check=True)
    values = re.findall(r"\d+", (folder / "key.h").read_text().partition("KEY ")[2])
    return bytes(map(int, values))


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
        self.assertIn(b"Mozilla Public License", files[f"sumios-{VERSION}-licences.txt"])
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
        make_key(self.root)
        self.loader(self.root / "key.h")
        self.refused("Loader contains a test or unknown update key")

    def test_no_test_key_in_the_system(self):
        point = make_key(self.root)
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


if __name__ == "__main__":
    unittest.main()
