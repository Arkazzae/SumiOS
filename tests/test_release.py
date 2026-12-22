#!/usr/bin/env python3
"""Tests of the release tools that need no Xtensa build. tests/test_s3_release.py has the rest.

Each run makes its own key in a temporary folder and a program of the device's update code that
trusts it, and signs with openssl where the Python package `cryptography` is missing."""

import contextlib
import hashlib
import importlib.util
import io
import json
import os
import re
import struct
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/release"))
sys.path.insert(0, str(ROOT / "tests/device/update"))
import native  # noqa: E402
import ota_vectors  # noqa: E402
import pack  # noqa: E402
import public_keys  # noqa: E402
import sign  # noqa: E402

CRYPTOGRAPHY = importlib.util.find_spec("cryptography") is not None
CLEAN = {k: v for k, v in os.environ.items() if k not in ("MAKEFLAGS", "MFLAGS", "MAKELEVEL")}


def make_key(folder):
    """A key for this run and the device's code that trusts it, in `folder`. Returns its point."""
    subprocess.run([sys.executable, "-BS", ROOT / "tests/device/svc_store/keys.py", folder], check=True)
    subprocess.run(["make", "-s", "-C", ROOT, "check-release-test", f"KEY={folder}",
                    f"PYTHON={sys.executable}"], check=True, env=CLEAN)
    values = re.findall(r"\d+", (folder / "key.h").read_text().partition("KEY ")[2])
    return bytes(map(int, values))


class Keyed(unittest.TestCase):
    """The tools with a key of this run registered in memory, never in the source."""

    @classmethod
    def setUpClass(cls):
        work = tempfile.TemporaryDirectory()
        cls.addClassCleanup(work.cleanup)
        cls.keys = Path(work.name)
        cls.point = make_key(cls.keys)
        cls.key = cls.keys / "key.pem"
        cls.slot = len(public_keys.source_keys())
        cls.program = cls.keys / "check_release"

    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        keys = [*public_keys.source_keys(), self.point]
        self.replace(sign, "source_keys", lambda: keys)
        self.replace(sign, "checker", lambda: self.program)
        if CRYPTOGRAPHY:
            from cryptography.hazmat.primitives import serialization
            private = serialization.load_pem_private_key(self.key.read_bytes(), None)
            self.replace(sign, "signer", lambda path: (private, self.slot, self.point))
        else:
            self.replace(sign, "signer", lambda path: (None, self.slot, self.point))
            self.replace(sign, "signed", lambda key, number, point, text: self.raw(text))

    def replace(self, module, name, value):
        patched = patch.object(module, name, value)
        patched.start()
        self.addCleanup(patched.stop)

    def raw(self, text):
        return bytes([1, self.slot]) + ota_vectors.sign(self.key, text)

    def tool(self, *args):
        """Runs sign.py and returns what it printed."""
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            sign.main([*map(str, args), "--key", str(self.key)])
        return out.getvalue()

    def refused(self, reason, *args):
        with self.assertRaisesRegex(SystemExit, reason):
            self.tool(*args)

    def device(self, *args, program=None):
        """What the device's code says: nothing when it takes the files."""
        run = subprocess.run([program or self.program, *map(str, args)], capture_output=True, text=True)
        self.assertIn(run.returncode, (0, 1), run.stderr)
        self.assertEqual(run.returncode, int(bool(run.stderr)), run.stderr)
        return run.stderr


class Pack(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        (self.root / "version.txt").write_text("1.2.0-beta.3\n")
        (self.root / "CHANGELOG.md").write_text(
            "# Changelog\n\n## 1.2.0-beta.3 (2026-01-02)\n\n### Added\n\n- One [link](x.md).\n"
            "- `Two`\n\n## 1.2.0-beta.2 (2026-01-01)\n\n- Old.\n")
        for name, value in (("ROOT", self.root), ("OUT", self.root / "build/release")):
            patched = patch.object(pack, name, value)
            patched.start()
            self.addCleanup(patched.stop)

    def run_pack(self, *args):
        """What pack.py says when it stops. It must stop before it reads a build."""
        with patch.object(sys, "argv", ["pack.py", *args]), \
                patch.object(pack, "release", side_effect=ValueError("reached the build")), \
                contextlib.redirect_stdout(io.StringIO()), self.assertRaises(SystemExit) as stopped:
            pack.main()
        return str(stopped.exception)

    def test_tag_version_and_changelog(self):
        self.assertIn("reached the build", self.run_pack("--tag", "v1.2.0-beta.3"))
        self.assertIn("version.txt says", self.run_pack("--tag", "v1.2.0"))
        self.assertIn("version.txt says", self.run_pack("--tag", "1.2.0-beta.3"))
        (self.root / "version.txt").write_text("1.2.0\n")
        self.assertIn("CHANGELOG.md has no", self.run_pack("--tag", "v1.2.0"))
        self.assertIn("reached the build", self.run_pack())
        # The device's reader refuses a leading zero and an unknown stage too.
        for bad in ("1.2", "1.02.0", "1.2.0-dev.1", "1.2.0-beta", "v1.2.0", "123456.0.0", ""):
            (self.root / "version.txt").write_text(bad)
            with self.subTest(bad=bad):
                self.assertIn("not a version", self.run_pack())

    def test_old_files_go_first(self):
        pack.OUT.mkdir(parents=True)
        (pack.OUT / "sumios-1.0.0-full.bin").write_bytes(b"old")
        self.run_pack("--tag", "v9.9.9")
        self.assertFalse(pack.OUT.exists())

    def test_notes(self):
        section = pack.changes("1.2.0-beta.3")
        self.assertEqual(pack.notes(section), ["One link.", "Two"])
        self.assertIsNone(pack.changes("1.2.0"))
        long = pack.shorten("word, " * 30)
        self.assertLessEqual(len(long.encode()), pack.NOTE_MAX)
        self.assertTrue(long.endswith("word…"))

    def test_version_the_system_says(self):
        text = b'x"version":"1.2.0","language":"%.2s"\0'
        pack.said_version(text * 2, "1.2.0")
        for bad in (b"", text.replace(b"1.2.0", b"1.2.1"), text + text.replace(b"1.2.0", b"1.1.0")):
            with self.assertRaises(ValueError):
                pack.said_version(bad, "1.2.0")


class UpdateFile(Keyed):
    """The device's code over update files the tools made, and over broken ones."""

    def setUp(self):
        super().setUp()
        self.image = ota_vectors.synthetic(1)
        self.path = self.root / "sumios-1.2.0.s3u"

    def file(self, change=lambda head: head, version="1.2.0", image=None):
        head = change(native.describe(self.image, version, self.slot))
        self.path.write_bytes(head + self.raw(head)[2:] + (image or self.image))
        return self.path

    def test_good(self):
        for version in ("1.2.0", "0.1.0-alpha.7", "99999.0.10-rc.99999"):
            self.assertEqual(self.device(self.file(version=version)), "")
        self.assertEqual(self.device("--from", "1.2.0-rc.9", self.file()), "")

    def test_only_a_newer_version(self):
        for running in ("1.2.0", "1.2.1-alpha.1", "2.0.0", "not a version"):
            with self.subTest(running=running):
                self.assertIn("does not offer", self.device("--from", running, self.file()))

    def test_wrong_fields_with_a_good_signature(self):
        def put(at, value):
            return lambda head: head[:at] + value + head[at + len(value):]
        cases = {"magic": put(15, b"2"), "board": put(16, b"cardputer\0\0\0\0"), "board name": put(29, b"s"),
                 "version": put(32, b"1.02.0\0"), "after the version": put(60, b"1"),
                 "layout": put(68, struct.pack("<I", 2)), "size": put(72, struct.pack("<I", len(self.image) - 16)),
                 "resident size": put(76, struct.pack("<I", 112)), "resident hash": put(80, bytes(4)),
                 "image hash": put(112, bytes(4)), "place of the apps": put(144, bytes(32)),
                 "reserved": put(190, b"1"), "key": put(64, struct.pack("<I", 0)), "no key": put(64, b"\xff" * 4)}
        for name, change in cases.items():
            with self.subTest(name=name):
                self.assertIn("refused", self.device(self.file(change)))

    def test_changed_and_cut_files(self):
        good = self.file().read_bytes()
        for at in (0, 20, 33, 100, 191, 192, 255, 256, 256 + 60, 256 + 0x1ffff, 256 + 0x20000, len(good) - 1):
            bad = bytearray(good)
            bad[at] ^= 1
            self.path.write_bytes(bad)
            with self.subTest(at=at):
                self.assertIn("refused", self.device(self.path))
        for cut in (b"", good[:100], good[:256], good[:-1], good[:-16], good[:0x20100], good + b"\0"):
            self.path.write_bytes(cut)
            with self.subTest(size=len(cut)):
                self.assertIn("refused", self.device(self.path))

    def test_too_large_or_not_mapped(self):
        for image in (self.image[:0x20000], self.image + bytes(native.LIMIT)):
            with self.assertRaises(ValueError):
                native.describe(image, "1.2.0", self.slot)

    def test_the_real_program_refuses_a_test_key(self):
        path = self.file()
        self.assertEqual(self.device(path), "")
        subprocess.run(["make", "-s", "-C", ROOT, "build/host/check_release", "BUILD=build/host",
                        f"PYTHON={sys.executable}"], check=True, env=CLEAN)
        self.assertIn("refused", self.device(path, program=ROOT / "build/host/check_release"))
        # Nor can the released program be built with one.
        run = subprocess.run([*os.environ.get("CC", "cc").split(), "-fsyntax-only", "-include",
                              self.keys / "key.h", ROOT / "tools/release/check_release.c"],
                             capture_output=True, text=True)
        self.assertIn("only accepts the device's public release keys", run.stderr)


class Lists(Keyed):
    """The lists that sign.py --offer makes, and lists it must not make."""

    def setUp(self):
        super().setUp()
        self.release = self.root / "release"
        self.lists = self.root / "updates"
        self.release.mkdir()
        self.replace(pack, "changes", lambda version: "- One.\n- Two: żółw.")
        self.publish("1.2.0")

    def publish(self, version):
        for path in self.release.iterdir():
            path.unlink()
        image = ota_vectors.synthetic(1)
        head = native.describe(image, version, self.slot)
        self.update = self.release / f"sumios-{version}.s3u"
        self.update.write_bytes(head + self.raw(head)[2:] + image)
        self.describe(sign.described(self.update.read_bytes(), version))

    def describe(self, text):
        (self.release / "system.json").write_bytes(text)
        self.sums()

    def sums(self):
        files = {n: (self.release / n).read_bytes() for n in (self.update.name, "system.json")}
        (self.release / "SHA256SUMS").write_text(pack.sums(files))

    def offer(self, *more):
        return self.tool("--offer", self.release, "--lists", self.lists, *more)

    def not_offered(self, reason):
        self.refused(reason, "--offer", self.release, "--lists", self.lists)
        self.assertFalse(self.lists.exists())

    def test_channels(self):
        self.offer()
        names = {path.name for path in self.lists.iterdir()}
        self.assertEqual(names, {f"s3-{c}.json{s}" for c in ("test", "stable") for s in ("", ".sig")})
        for channel in ("test", "stable"):
            self.assertEqual(self.device(self.update, self.lists / f"s3-{channel}.json"), "")
        self.publish("1.3.0-beta.1")
        stable = (self.lists / "s3-stable.json").read_bytes()
        self.offer()
        self.assertEqual((self.lists / "s3-stable.json").read_bytes(), stable)
        self.assertEqual(self.device("--from", "1.2.0", self.update, self.lists / "s3-test.json"), "")
        # A test version never comes from the stable list.
        for suffix in ("", ".sig"):
            (self.lists / f"s3-stable.json{suffix}").write_bytes((self.lists / f"s3-test.json{suffix}").read_bytes())
        self.assertIn("finds no update", self.device(self.update, self.lists / "s3-stable.json"))

    def test_expired(self):
        self.offer("--days", "30")
        path = self.lists / "s3-test.json"
        now = int(time.time())
        self.assertEqual(self.device("--now", now + 29 * 86400, self.update, path), "")
        self.assertIn("finds no update", self.device("--now", now + 31 * 86400, self.update, path))
        self.assertIn("finds no update", self.device("--now", 0, self.update, path))

    def test_not_newer(self):
        self.offer()
        path = self.lists / "s3-test.json"
        self.assertEqual(self.device("--from", "1.2.0-rc.1", path), "")
        for running in ("1.2.0", "1.3.0-alpha.1"):
            self.assertIn("finds no update", self.device("--from", running, path))

    def test_changed_list_or_signature(self):
        self.offer()
        path, sig = self.lists / "s3-test.json", self.lists / "s3-test.json.sig"
        for file in (path, sig):
            good = file.read_bytes()
            for at in (0, 1, 2, len(good) // 2, len(good) - 1):
                bad = bytearray(good)
                bad[at] ^= 1
                file.write_bytes(bad)
                with self.subTest(file=file.name, at=at):
                    self.assertIn("finds no update", self.device(self.update, path))
            for cut in (good[:-1], good + b"\n"):
                file.write_bytes(cut)
                self.assertIn("finds no update", self.device(self.update, path))
            file.write_bytes(good)
        self.assertEqual(self.device(self.update, path), "")

    def test_wrong_descriptions(self):
        """Each is signed by a key the device trusts, so only its content is wrong. The device's
        code refuses it, and so does the tool."""
        good = json.loads((self.release / "system.json").read_text())
        other = self.root / "other.s3u"
        other.write_bytes(self.update.read_bytes()[:-1] + b"\1")
        cases = {
            "other board": {"board": "cardputer-adv"}, "format": {"format": 2},
            "another file's hash": {"sha256": hashlib.sha256(other.read_bytes()).hexdigest()},
            "another file's address": {"url": good["url"].replace("sumios-1.2.0", "sumios-1.1.0")},
            "size": {"size": good["size"] - 1}, "size of nothing": {"size": 0},
            "size over a slot": {"size": native.HEADER + native.LIMIT + 1},
            "version": {"version": "1.2.1"}, "no version": {"version": "1.2"},
            "address": {"url": "http://example.org/" + self.update.name},
            "range": {"api_min": 5, "api_max": 4}, "notes": {"notes": ["x"] * 5},
            "a long note": {"notes": ["x" * 80]},
        }
        for name, change in cases.items():
            text = (json.dumps({**good, **change}) + "\n").encode()
            with self.subTest(name=name):
                self.describe(text)
                self.not_offered("cannot be signed")
                path = self.root / "s3-test.json"
                text = sign.expiring(text, 30)
                path.write_bytes(text)
                path.with_name(path.name + ".sig").write_bytes(self.raw(text))
                self.assertIn("refused", self.device(self.update, path))
        self.describe(json.dumps({**good, "more": "x" * pack.TEXT_MAX}).encode())
        self.not_offered("bytes, a device reads")
        self.describe(json.dumps(good).encode())
        self.offer()

    def test_files_that_are_not_the_published_ones(self):
        good = self.update.read_bytes()
        self.update.write_bytes(good[:-1] + b"\1")
        self.not_offered("not the file that SHA256SUMS describes")
        # With a matching list the device's code still finds the changed byte.
        self.describe(sign.described(self.update.read_bytes(), "1.2.0"))
        self.not_offered("The device's own code refuses")
        self.update.unlink()
        self.not_offered("should hold one")

    def test_the_tool_stops_when_the_device_would(self):
        self.replace(sign, "check", lambda text, *args, **more: json.loads(text))
        self.describe((json.dumps({**json.loads((self.release / "system.json").read_text()),
                                   "board": "cardputer-adv"}) + "\n").encode())
        self.not_offered("The device's own code refuses")

    def test_renew(self):
        self.offer("--days", "1")
        for suffix in ("", ".sig"):
            (self.lists / f"test.json{suffix}").write_bytes((ROOT / f"updates/test.json{suffix}").read_bytes())
        before = {path.name: json.loads(path.read_text()) for path in self.lists.glob("*.json")}
        self.assertEqual(set(before), {"test.json", "s3-test.json", "s3-stable.json"})
        self.tool("--renew", "--lists", self.lists, "--days", "90")
        for name, old in before.items():
            text = (self.lists / name).read_bytes()
            new = json.loads(text)
            self.assertAlmostEqual(new.pop("expires"), time.time() + 90 * 86400, delta=60)
            del old["expires"]
            self.assertEqual(new, old)
        self.assertEqual(self.device(self.update, self.lists / "s3-test.json"), "")
        # A list under the name of the other system is refused, whichever way round.
        (self.lists / "s3-test.json").write_bytes((ROOT / "updates/test.json").read_bytes())
        self.refused("the board is not", "--renew", "--lists", self.lists)
        (self.lists / "s3-test.json").write_bytes((self.lists / "s3-stable.json").read_bytes())
        (self.lists / "test.json").write_bytes((self.lists / "s3-stable.json").read_bytes())
        self.refused("the board is not", "--renew", "--lists", self.lists)


@unittest.skipUnless(CRYPTOGRAPHY, "needs the Python package cryptography")
class Signer(unittest.TestCase):
    def test_a_key_outside_the_source_is_refused(self):
        with tempfile.TemporaryDirectory() as work:
            from cryptography.hazmat.primitives import serialization
            from cryptography.hazmat.primitives.asymmetric import ec
            path = Path(work) / "key.pem"
            private = ec.generate_private_key(ec.SECP256R1())
            path.write_bytes(private.private_bytes(
                serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                serialization.BestAvailableEncryption(b"a test passphrase")))
            with patch.dict(os.environ, SUMIOS_KEY_PASSPHRASE="a test passphrase"), \
                    self.assertRaisesRegex(SystemExit, "devices would refuse it"):
                sign.signer(path)
            point = private.public_key().public_bytes(serialization.Encoding.X962,
                                                      serialization.PublicFormat.UncompressedPoint)
            with patch.dict(os.environ, SUMIOS_KEY_PASSPHRASE="a test passphrase"), \
                    patch.object(sign, "source_keys", lambda: [None, point]):
                key, number, _ = sign.signer(path)
                self.assertEqual(number, 1)
                self.assertEqual(sign.signed(key, number, point, b"text")[:2], b"\1\1")


class Sources(unittest.TestCase):
    def test_api_range(self):
        low, high = pack.api_range()
        self.assertTrue(0 < low <= high)

    def test_boards_and_limits_are_the_device_s(self):
        header = (ROOT / "targets/s3/svc/system_update.h").read_text()
        self.assertIn(f'#define SVC_UPDATE_BOARD "{sign.BOARDS[True]}"', header)
        old = (ROOT / "targets/s3/update/verify.h").read_text()
        self.assertIn(f'#define S3_RELEASE_BOARD "{sign.BOARDS[False]}"', old)
        update = (ROOT / "components/update/include/update/update.h").read_text()
        for name, value in (("TEXT_MAX", pack.TEXT_MAX), ("NOTES", pack.NOTES), ("NOTE_MAX", pack.NOTE_MAX)):
            self.assertRegex(update, rf"UPDATE_{name} = {value}\b")


if __name__ == "__main__":
    unittest.main()
