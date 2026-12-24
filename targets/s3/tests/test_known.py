"""The build's table of official packages: this build's own and the published list's."""
import hashlib
import io
from contextlib import redirect_stdout
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "boot/catalog"))
import bind

ROW = struct.Struct("<16s9I")
APPS = {"level": b"level now", "clock": b"clock now"}


def sha(data):
    return hashlib.sha256(data).hexdigest()


def rows(raw):
    return [(name.rstrip(b"\0").decode(), size, struct.pack(">8I", *words).hex())
            for name, size, *words in ROW.iter_unpack(raw)]


class Known(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.list = Path(folder.name) / "sumios-apps.list"

    def known(self, *lines):
        self.list.write_text("sumios-apps 1 7\n" + "".join(f"{line}\n" for line in lines))
        return bind.known(APPS, True, self.list)

    def test_without_a_list(self):
        own = [(name, len(raw), sha(raw)) for name, raw in sorted(APPS.items())]
        self.assertEqual(rows(bind.known(APPS, True, self.list)), own)

    def test_versions_before_this_one(self):
        now = sha(APPS["level"])
        lines = (f"app level 1.0.0 9 {sha(b'first')}", f"app level 1.1.0 12 {sha(b'second')}",
                 f"app level 1.2.0 9 {now}", f"app paint 1.0.0 40 {sha(b'paint')}",
                 f"portal level 1.2.0 77 {sha(b'window')}")
        raw = self.known(*lines)
        self.assertEqual(rows(raw), sorted([
            ("clock", 9, sha(APPS["clock"])), ("level", 9, now), ("level", 9, sha(b"first")),
            ("level", 12, sha(b"second")), ("paint", 40, sha(b"paint"))]))
        # The same bytes, whatever order the packages come in.
        self.assertEqual(raw, bind.known(dict(reversed(APPS.items())), True, self.list))
        out = io.StringIO()
        with redirect_stdout(out):
            bind.table(raw)
        self.assertIn("S3_KNOWN = 5 }", out.getvalue())
        self.assertEqual(out.getvalue().count('{"level", '), 3)

    def test_a_bad_list_stops_the_build(self):
        line = f"app level 1.0.0 9 {sha(b'first')}"
        for lines in ((line[:-1],), (line, line), ("",), (line.replace("app", "game"),)):
            with self.subTest(lines=lines), self.assertRaises(ValueError):
                self.known(*lines)
        self.list.write_bytes(b"")
        with self.assertRaises(ValueError):
            bind.known(APPS, True, self.list)

    def test_none_wanted(self):
        self.known(f"app level 1.0.0 9 {sha(b'first')}")
        self.assertEqual(bind.known(APPS, False, self.list), b"")


if __name__ == "__main__":
    unittest.main()
