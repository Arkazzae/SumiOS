"""The SD converters and the on-device readers agree about binary formats."""
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import video
import wiki


class Media(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)

    def test_book(self):
        article = "Zażółć " * 3750
        for title in ("Łódź", "Ёж", "Gdańsk", "Еда"):
            (self.root / (title + ".txt")).write_text(
                article if title == "Łódź" else title, encoding="utf-8")
        dest = self.root / "pl.swk"
        wiki.build(self.root, dest)
        data = dest.read_bytes()
        self.assertEqual(struct.unpack_from("<4sI", data), (b"SWK1", 5))
        entries = {}
        for i in range(5):
            title, pos, size = struct.unpack_from("<96sII", data, 8 + 104 * i)
            self.assertLessEqual(size, 24576)
            self.assertGreaterEqual(pos, 8 + 104 * 5)
            self.assertLessEqual(pos + size, len(data))
            entries[title.rstrip(b"\0").decode()] = data[pos:pos + size].decode()
        self.assertEqual(list(entries), ["Gdańsk", "Łódź", "Łódź (0002)", "Еда", "Ёж"])
        self.assertEqual(entries["Łódź"] + entries["Łódź (0002)"], article.strip())

    def test_jsonl(self):
        source, dest = self.root / "wiki.jsonl", self.root / "uk.swk"
        source.write_text(json.dumps({"title": "Mock", "text": "Test", "url": "source"}))
        wiki.build(source, dest)
        data = dest.read_bytes()
        self.assertEqual(data[112:], b"Test\n\nsource")
        for broken in ("", "{}", "{"):
            source.write_text(broken)
            with self.assertRaises((ValueError, KeyError)):
                wiki.build(source, dest)
            self.assertEqual(dest.read_bytes(), data)

    @unittest.skipUnless(shutil.which("ffmpeg") and shutil.which("ffprobe"), "FFmpeg needed")
    def test_clip(self):
        source, dest = self.root / "clip.mkv", self.root / "clip.svi"
        for audio in (False, True):
            with self.subTest(audio=audio):
                sound = ["-f", "lavfi", "-i", "anullsrc=r=44100:cl=mono"] if audio else []
                subprocess.run(["ffmpeg", "-nostdin", "-loglevel", "error", "-f", "lavfi",
                                "-i", "color=c=red:size=160x90:rate=15", *sound,
                                "-t", "1", "-c:v", "ffv1", "-y", str(source)], check=True)
                video.convert(source, dest)
                raw = dest.read_bytes()
                self.assertEqual(raw[:4], b"SVI1")
                self.assertEqual(len(raw), 4 + 15 * 17790)
                self.assertGreater(struct.unpack_from("<H", raw, 4 + 120 * 68)[0] >> 11, 28)
                self.assertEqual(raw[4 + 16320:4 + 17790], bytes(1470))


if __name__ == "__main__":
    unittest.main()
