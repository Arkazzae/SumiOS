#!/usr/bin/env python3
"""Tests of the release tools that need no Xtensa build. tests/test_s3_release.py has the rest."""

import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools/release"))
import pack  # noqa: E402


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


class Sources(unittest.TestCase):
    def test_api_range(self):
        low, high = pack.api_range()
        self.assertTrue(0 < low <= high)


if __name__ == "__main__":
    unittest.main()
