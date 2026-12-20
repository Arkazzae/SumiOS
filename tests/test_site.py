#!/usr/bin/env python3
"""Offline tests of the installer with a synthetic full S3 image."""

import hashlib
import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "tools" / "site" / "build.py"
VERSION = "0.1.0-alpha.9"
FULL = f"sumios-{VERSION}-full.bin"
sys.path.insert(0, str(ROOT / "tools"))
from flash_layout import compose, partitions


def image():
    rom = bytes.fromhex("e901023fa0883c40ee000000090000000063000000000001")
    rom += struct.pack("<II", 0x403cb700, 4) + bytes([1, 2, 3, 4]) + bytes(11) + bytes([0xeb])
    rom += hashlib.sha256(rom).digest()
    return compose(partitions(), rom, {"system_a": rom}, table=True)


class Build(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.top = Path(self.temp.name)
        self.release = self.top / "release"
        self.release.mkdir()
        self.data = image()
        (self.release / FULL).write_bytes(self.data)
        self.digest = hashlib.sha256(self.data).hexdigest()
        self.sums(self.digest)
        self.out = self.top / "site"

    def tearDown(self):
        self.temp.cleanup()

    def sums(self, digest, name=FULL):
        (self.release / "SHA256SUMS").write_text(f"{'0' * 64}  sumios-{VERSION}.bin\n"
                                                 f"{digest}  {name}\n")

    def build(self):
        return subprocess.run([sys.executable, "-B", str(BUILD), "--release", str(self.release),
                               "--out", str(self.out)],
                              capture_output=True, text=True)

    def refused(self, words):
        run = self.build()
        self.assertNotEqual(run.returncode, 0, run.stdout)
        self.assertIn(words, run.stderr)
        self.assertFalse((self.out / FULL).exists())

    def test_matching_release(self):
        run = self.build()
        self.assertEqual(run.returncode, 0, run.stderr)
        names = {str(p.relative_to(self.out)) for p in self.out.rglob("*") if p.is_file()}
        self.assertEqual(names, {"index.html", "style.css", "install.js", "page.js", "texts.js",
                                 "md5.js", "wordmark-black.svg", "wordmark-white.svg",
                                 "screen.png", "rom.js", "licences.txt",
                                 "release.json", FULL})
        self.assertEqual((self.out / FULL).read_bytes(), self.data)
        self.assertEqual(json.loads((self.out / "release.json").read_text()),
                         {"version": VERSION, "file": FULL, "size": len(self.data),
                          "sha256": self.digest, "repository": "Arkazzae/SumiOS"})
        self.assertEqual((self.out / "licences.txt").read_bytes(), (ROOT / "LICENSE").read_bytes())
        self.assertEqual((self.out / "rom.js").read_bytes(), (ROOT / "site/rom.js").read_bytes())

    def test_mismatch(self):
        self.sums("1" * 64)
        self.refused("but SHA256SUMS says")

    def test_not_listed(self):
        self.sums(self.digest, name="something-else.bin")
        self.refused("does not list")

    def test_no_sums(self):
        (self.release / "SHA256SUMS").unlink()
        self.refused("SHA256SUMS is missing")

    def test_not_the_whole_flash(self):
        (self.release / FULL).write_bytes(self.data[:-4096])
        self.sums(hashlib.sha256(self.data[:-4096]).hexdigest())
        self.refused("the flash")

    def changed(self, at):
        bad = bytearray(self.data)
        bad[at] ^= 1
        (self.release / FULL).write_bytes(bad)
        self.sums(hashlib.sha256(bad).hexdigest())

    def test_other_layout(self):
        self.changed(0x8004)
        self.refused("partition table")

    def test_bad_loader_digest(self):
        self.changed(79)
        self.refused("Bad S3 image trailer")

    def test_bad_firmware_checksum(self):
        self.changed(0x20000 + 32)
        self.refused("Bad S3 image trailer")


if __name__ == "__main__":
    unittest.main()
