#!/usr/bin/env python3
"""Offline tests of the installer page's builder with a small synthetic build of the native layout.
tests/test_s3_release.py gives it the real one."""

import hashlib
import json
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "tools" / "site" / "build.py"
VERSION = "0.1.0-alpha.9"
PAYLOAD = 8192
FULL = f"sumios-{VERSION}-full.bin"
LICENCES = f"sumios-{VERSION}-licences.txt"
sys.path.insert(0, str(ROOT / "tools"))
from s3_factory import FORMAT, HEADER, LAYOUT, MAGIC, apps_identity, compose, image as app_partition, known, source_keys
from image import DRAM, IRAM, LOADER_CODE, LOADER_DATA, MAPPED_OFFSET, Segment, decode, header, mapped_pin, trailer


def rom(loader, data, code):
    parts = [Segment(LOADER_DATA if loader else DRAM, data), Segment(LOADER_CODE if loader else IRAM, code)]
    body = header(loader) + b"".join(struct.pack("<II", addr, len(s)) + s for addr, s in parts)
    return body + trailer(body, parts)


def package(name):
    raw = bytearray(HEADER.pack(MAGIC, FORMAT, HEADER.size, HEADER.size, 0, 4, 0, 0, 0, 0, 0,
                                name.encode(), name.title().encode(), b"1.0.0", 0, 0, 0))
    struct.pack_into("<I", raw, 12, zlib.crc32(raw[16:]))
    return bytes(raw)


def image(version=VERSION, layout=LAYOUT):
    """The loader, the system, the rescue image and the starter apps, tied together as a build ties them."""
    keys = b"".join(key or bytes(65) for key in source_keys())
    apps = {name: package(name) for name in (ROOT / "apps/preinstalled.txt").read_text().split()}
    index = json.loads((ROOT / "sumios.json").read_text())
    extra = {a["id"]: a["versions"][0] for a in index["apps"] if a["id"] not in apps}
    pins = [(name, v["size"], v["sha256"]) for name, v in extra.items()]
    payload = (keys + known(apps, extra=pins)).ljust(PAYLOAD, b"\1")
    stack = struct.pack("<IIII", DRAM + 0x3080, DRAM + 48, DRAM + 64, 1)
    system = rom(False, mapped_pin(payload) + bytes(4), stack).ljust(MAPPED_OFFSET, b"\xff") + payload
    rescue = rom(False, b"rescue".ljust(48, b"\0"), stack)
    pins = b"".join(struct.pack("<9I", size, *struct.unpack(">8I", hashlib.sha256(raw[:size]).digest()))
                    for raw, size in ((system, decode(system, cold=True).resident_size), (rescue, len(rescue))))
    data = pins + version.encode().ljust(32, b"\0") + apps_identity(LAYOUT) + keys
    loader = rom(True, data.ljust((len(data) + 3) & ~3, b"\0"), struct.pack("<II", LOADER_DATA + 20 * 1024, 0))
    return compose(layout, loader, {"system_a": system, "system_b": rescue,
                                    "apps": app_partition(apps.values(), layout["apps"].size)}, table=True)


def old_image():
    """The same partition table, with images in another format."""
    raw = bytes.fromhex("e901023fa0883c40ee000000090000000063000000000001")
    raw += struct.pack("<II", 0x403cb700, 4) + bytes([1, 2, 3, 4]) + bytes(11) + bytes([0xeb])
    raw += hashlib.sha256(raw).digest()
    return compose(LAYOUT, raw, {"system_a": raw}, table=True)


class Build(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.top = Path(self.temp.name)
        self.release = self.top / "release"
        self.release.mkdir()
        self.data = image()
        (self.release / FULL).write_bytes(self.data)
        (self.release / LICENCES).write_bytes(b"The licences.\n")
        self.digest = hashlib.sha256(self.data).hexdigest()
        self.sums(self.digest)
        self.out = self.top / "site"

    def tearDown(self):
        self.temp.cleanup()

    def sums(self, digest, name=FULL):
        (self.release / "SHA256SUMS").write_text(f"{'0' * 64}  sumios-{VERSION}.s3u\n"
                                                 f"{hashlib.sha256((self.release / LICENCES).read_bytes()).hexdigest()}  {LICENCES}\n"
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
                          "sha256": self.digest,
                          "places": {"table": 0x8000, "system": LAYOUT["system_a"].offset,
                                     "rescue": LAYOUT["system_b"].offset}, "repository": "Arkazzae/SumiOS"})
        self.assertEqual((self.out / "licences.txt").read_bytes(), b"The licences.\n")
        self.assertEqual((self.out / "rom.js").read_bytes(), (ROOT / "site/rom.js").read_bytes())

    def test_no_release(self):
        self.build()
        run = subprocess.run([sys.executable, "-B", str(BUILD), "--none", "--out", str(self.out)],
                             capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(json.loads((self.out / "release.json").read_text()),
                         {"version": None, "repository": "Arkazzae/SumiOS"})
        self.assertTrue((self.out / "index.html").is_file())
        self.assertFalse(list(self.out.glob("*.bin")) + list(self.out.glob("licences*")))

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

    def give(self, data):
        (self.release / FULL).write_bytes(data)
        self.sums(hashlib.sha256(data).hexdigest())

    def test_other_layout(self):
        self.give(old_image())
        self.refused("not a full image of this system")
        apps = LAYOUT["apps"]
        moved = {**LAYOUT, "apps": apps._replace(offset=apps.offset + 0x10000, size=apps.size - 0x10000)}
        self.give(image(layout=moved))
        self.refused("another flash layout")

    def test_other_version_inside(self):
        self.give(image("0.1.0-alpha.8"))
        self.refused("holds 0.1.0-alpha.8")

    def test_changed_parts(self):
        places = {"table": 0x8004, "loader": 60, "loader digest": 24, "start choice": LAYOUT["otadata"].offset,
                  "settings": LAYOUT["settings"].offset, "system": LAYOUT["system_a"].offset + 40 + 8,
                  "mapped system": LAYOUT["system_a"].offset + MAPPED_OFFSET + 1000,
                  "after the system": LAYOUT["system_a"].offset + MAPPED_OFFSET + PAYLOAD,
                  "rescue": LAYOUT["system_b"].offset + 50, "app": LAYOUT["apps"].offset + 60,
                  "end": len(self.data) - 1}
        for name, at in places.items():
            bad = bytearray(self.data)
            bad[at] ^= 1
            self.give(bytes(bad))
            with self.subTest(name=name):
                self.refused("not a full image of this system")

    def test_no_licences(self):
        (self.release / LICENCES).unlink()
        self.refused("is missing")


if __name__ == "__main__":
    unittest.main()
