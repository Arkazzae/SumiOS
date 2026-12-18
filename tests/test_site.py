#!/usr/bin/env python3
"""Tests of tools/site/build.py on an invented release and invented npm packages, so they need
neither the network nor npm."""

import hashlib
import json
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "tools" / "site" / "build.py"
VERSION = "0.1.0-alpha.9"
FULL = f"sumios-{VERSION}-full.bin"
PINNED = json.loads((ROOT / "site" / "package.json").read_text())["dependencies"]["esptool-js"]
ZLIB = "// (C) 1995-2013 Jean-loup Gailly and Mark Adler\n//\n// 2. Altered source versions\n"


def image():
    data = bytearray(b"\xff" * 0x800000)
    data[:16] = bytes(range(16))
    return bytes(data)


def package(modules, name, version, licence):
    folder = modules / name
    folder.mkdir(parents=True)
    (folder / "package.json").write_text(json.dumps({"version": version, "license": licence}))
    (folder / "LICENSE").write_text(f"the licence of {name}\n")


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
        self.modules = self.top / "modules"
        package(self.modules, "esptool-js", PINNED, "Apache-2.0")
        (self.modules / "esptool-js" / "bundle.js").write_text("export const ESPLoader = 1\n")
        package(self.modules, "pako", "2.2.0", "(MIT AND Zlib)")
        (self.modules / "pako/lib/zlib").mkdir(parents=True)
        (self.modules / "pako/lib/zlib/deflate.js").write_text("'use strict';\n\n" + ZLIB)
        package(self.modules, "atob-lite", "2.0.0", "MIT")
        self.out = self.top / "site"

    def tearDown(self):
        self.temp.cleanup()

    def sums(self, digest, name=FULL):
        (self.release / "SHA256SUMS").write_text(f"{'0' * 64}  sumios-{VERSION}.bin\n"
                                                 f"{digest}  {name}\n")

    def build(self):
        return subprocess.run([sys.executable, "-B", str(BUILD), "--release", str(self.release),
                               "--modules", str(self.modules), "--out", str(self.out)],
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
                                 "screen.png", "vendor/esptool-js.js", "licences.txt",
                                 "release.json", FULL})
        self.assertEqual((self.out / FULL).read_bytes(), self.data)
        self.assertEqual(json.loads((self.out / "release.json").read_text()),
                         {"version": VERSION, "file": FULL, "size": len(self.data),
                          "sha256": self.digest, "repository": "Arkazzae/SumiOS"})
        licences = (self.out / "licences.txt").read_text()
        for words in ("MIT License", "the licence of esptool-js", "the licence of pako",
                      "the licence of atob-lite", "Jean-loup Gailly"):
            self.assertIn(words, licences)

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

    def test_licence_not_taken(self):
        (self.modules / "atob-lite/package.json").write_text(json.dumps(
            {"version": "2.0.0", "license": "GPL-3.0"}))
        self.refused("which this page does not take")

    def test_other_esptool(self):
        (self.modules / "esptool-js/package.json").write_text(json.dumps(
            {"version": "0.0.1", "license": "Apache-2.0"}))
        self.refused("run `npm ci`")

    def test_no_modules(self):
        self.modules = self.top / "nothing"
        self.refused("run `npm ci`")


if __name__ == "__main__":
    unittest.main()
