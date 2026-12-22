#!/usr/bin/env python3
"""Tests of tools/release/apps_list.py. The signing tests make a key in a temporary folder and
need the Python package `cryptography`; without it they are skipped."""

import contextlib
import importlib.util
import io
import json
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "release"))
import apps_list  # noqa: E402

CRYPTOGRAPHY = importlib.util.find_spec("cryptography") is not None


def quiet(argv):
    with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
        return apps_list.main(argv)


class Format(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.entries = apps_list.from_index()
        cls.data = apps_list.render(cls.entries, 5)

    def test_every_published_version(self):
        index = json.loads((ROOT / "sumios.json").read_text())
        versions = sum(len(app["versions"]) for app in index["apps"])
        windows = sum("portal" in version for app in index["apps"] for version in app["versions"])
        self.assertEqual(len(self.entries), versions + windows)
        self.assertTrue(self.data.startswith(b"sumios-apps 1 5\napp calculator "))
        self.assertEqual(self.data.count(b"\n"), versions + windows + 1)

    def test_same_bytes_every_time(self):
        shuffled = list(reversed(self.entries))
        self.assertEqual(apps_list.render(shuffled, 5), self.data)
        self.assertEqual(apps_list.parse(self.data), (5, self.entries))

    def test_refused(self):
        lines = self.data.split(b"\n")
        cases = {
            "crlf": self.data.replace(b"\n", b"\r\n"),
            "trailing space": self.data.replace(b"\n", b" \n"),
            "duplicate": b"\n".join(lines[:2] + lines[1:]),
            "unsorted": b"\n".join([lines[0], lines[2], lines[1]] + lines[3:]),
            "long id": self.data + b"app " + b"a" * 16 + b" 1.0.0 1 " + b"0" * 64 + b"\n",
            "uppercase hex": self.data[:-2] + b"F\n",
            "truncated": self.data[:-1],
            "leading zero": self.data.replace(b" 5\n", b" 05\n", 1),
            "zero": self.data.replace(b" 5\n", b" 0\n", 1),
            "other format": self.data.replace(b"apps 1", b"apps 2", 1),
            "other kind": self.data + b"apps x 1.0.0 1 " + b"0" * 64 + b"\n",
            "update list": (ROOT / "tests/data/signed_list.json").read_bytes(),
            "too long": b"sumios-apps 1 5\n" + b"".join(
                f"app x{i:03d} 1.0.0 1 {i:064x}\n".encode() for i in range(100)),
        }
        for name, data in cases.items():
            with self.subTest(name), self.assertRaises(ValueError):
                apps_list.parse(data)

    def test_not_an_update_list(self):
        with self.assertRaises(json.JSONDecodeError):
            json.loads(self.data)

    def test_portal_entries_parse(self):
        portal = ("portal", "zz", "1.1.0", 4096, "ab" * 32)
        sequence, entries = apps_list.parse(apps_list.render(self.entries + [portal], 9))
        self.assertEqual(sequence, 9)
        self.assertEqual(entries[-1], portal)

    def test_no_sha_or_version_twice(self):
        app = self.entries[0]
        for twin in (app[:3] + (1, "cd" * 32), ("app", "other", "1.0.0", 1, app[4])):
            with self.subTest(twin), self.assertRaises(ValueError):
                apps_list.render(self.entries + [twin], 5)


class Files(unittest.TestCase):
    def setUp(self):
        self.folder = Path(tempfile.mkdtemp(prefix="apps-list-"))
        self.out = self.folder / "sumios-apps.list"

    def tearDown(self):
        for path in sorted(self.folder.rglob("*"), reverse=True):
            path.rmdir() if path.is_dir() else path.unlink()
        self.folder.rmdir()

    def test_check(self):
        self.assertEqual(quiet(["--sequence", "3", "--out", str(self.out)]), 0)
        self.assertEqual(quiet(["--check", str(self.out)]), 0)
        lines = self.out.read_bytes().split(b"\n")
        self.out.write_bytes(b"\n".join(lines[:1] + lines[2:]))
        self.assertEqual(quiet(["--check", str(self.out)]), 1)
        self.assertEqual(apps_list.check(self.out)[0][:9], "missing: ")
        self.out.write_bytes(apps_list.render(apps_list.from_index() + [
            ("app", "zzz", "1.0.0", 1, "ef" * 32)], 3))
        self.assertTrue(apps_list.check(self.out)[0].startswith("not in sumios.json"))
        self.out.write_bytes(b"{}")
        self.assertEqual(quiet(["--check", str(self.out)]), 1)

    def test_numbers_only_grow(self):
        self.assertEqual(quiet(["--sequence", "4", "--out", str(self.out)]), 0)
        first = self.out.read_bytes()
        self.assertEqual(quiet(["--sequence", "3", "--out", str(self.out)]), 1)
        self.assertEqual(quiet(["--sequence", "4", "--out", str(self.out)]), 0)
        self.out.write_bytes(apps_list.render(apps_list.from_index()[1:], 4))
        self.assertEqual(quiet(["--sequence", "4", "--out", str(self.out)]), 1)
        self.assertEqual(quiet(["--sequence", "5", "--out", str(self.out)]), 0)
        self.assertNotEqual(self.out.read_bytes(), first)
        self.assertEqual(quiet(["--sequence", "0", "--out", str(self.out)]), 1)
        self.assertEqual(quiet(["--sequence", str(2**32), "--out", str(self.out)]), 1)

    def test_stale_signature_removed(self):
        sig = self.folder / "sumios-apps.list.sig"
        sig.write_bytes(b"\1\0" + bytes(64))
        self.assertEqual(quiet(["--sequence", "2", "--out", str(self.out)]), 0)
        self.assertFalse(sig.exists())

    def test_package_must_match(self):
        store = self.folder / "store/level"
        store.mkdir(parents=True)
        (store / "1.0.0.app").write_bytes(b"x" * 10)
        index = {"format": 1, "apps": [{"id": "level", "versions": [
            {"version": "1.0.0", "size": 10, "sha256": "00" * 32,
             "file": "store/level/1.0.0.app"}]}]}
        (self.folder / "sumios.json").write_text(json.dumps(index))
        with self.assertRaises(ValueError):
            apps_list.from_index(self.folder / "sumios.json", self.folder)


@unittest.skipUnless(CRYPTOGRAPHY, "needs the Python package cryptography")
class Signature(unittest.TestCase):
    def setUp(self):
        from cryptography.hazmat.primitives import serialization
        from cryptography.hazmat.primitives.asymmetric import ec
        self.folder = Path(tempfile.mkdtemp(prefix="apps-list-"))
        self.key = self.folder / "test.pem"
        private = ec.generate_private_key(ec.SECP256R1())
        self.key.write_bytes(private.private_bytes(serialization.Encoding.PEM,
                                                   serialization.PrivateFormat.PKCS8,
                                                   serialization.NoEncryption()))
        self.point = private.public_key().public_bytes(
            serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
        self.keys = apps_list.source_keys() + [self.point]
        self.out = self.folder / "sumios-apps.list"
        self.data = apps_list.render(apps_list.from_index(), 8)

    def tearDown(self):
        for path in self.folder.iterdir():
            path.unlink()
        self.folder.rmdir()

    def test_signed_with_the_slot_of_the_key(self):
        apps_list.write(self.out, self.data, self.key, self.keys)
        sig = self.out.with_name("sumios-apps.list.sig").read_bytes()
        self.assertEqual(sig[:2], bytes([1, len(self.keys) - 1]))
        self.assertTrue(apps_list.verify(self.keys, self.data, sig))
        changed = bytearray(self.data)
        changed[40] ^= 1
        self.assertFalse(apps_list.verify(self.keys, bytes(changed), sig))
        for at in (0, 1, 2, 34, 65):
            bad = bytearray(sig)
            bad[at] ^= 1
            self.assertFalse(apps_list.verify(self.keys, self.data, bytes(bad)))
        self.assertFalse(apps_list.verify(self.keys, self.data, sig[:-1]))

    def test_key_not_in_the_source(self):
        with self.assertRaises(ValueError):
            apps_list.write(self.out, self.data, self.key)
        self.assertFalse(self.out.exists())
        self.assertEqual(quiet(["--sequence", "8", "--out", str(self.out), "--key", str(self.key)]),
                         1)
        self.assertFalse(self.out.exists())


if __name__ == "__main__":
    unittest.main()
