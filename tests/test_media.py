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
import map as maps
import video
import wiki


class Media(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)

    def test_osm(self):
        path = self.root / "street.osm"
        path.write_text("""<osm>
            <bounds minlat="-1" maxlat="-0.99" minlon="-2" maxlon="-1.99"/>
            <node id="1" lat="-0.999" lon="-1.998"/>
            <node id="2" lat="-0.992" lon="-1.991"/>
            <way id="10"><nd ref="1"/><nd ref="2"/>
              <tag k="highway" v="primary"/><tag k="name" v="Łąkowa"/></way>
            <way id="11"><nd ref="1"/><nd ref="3"/><nd ref="2"/></way>
        </osm>""", encoding="utf-8")
        bounds, features = maps.read(path, None)
        self.assertEqual(bounds, (-1, -2, -.99, -1.99))
        self.assertEqual(len(features), 1)
        self.assertEqual(features[0][0]["name"], "Łąkowa")
        self.assertEqual(maps.dimensions(bounds, 257), (257, 257))
        for lat, lon, km in [(85, 0, 1), (40, 180, 1), (20, 10, 0), (0, 0, 5)]:
            with self.assertRaises(ValueError):
                maps.square(lat, lon, km)
        for xml in ["<osm/>", "<osm><remark>timeout</remark></osm>", "<!DOCTYPE osm><osm/>"]:
            path.write_text(xml)
            with self.assertRaises(ValueError):
                maps.read(path, None)

    @unittest.skipUnless(maps.Image, "Pillow needed")
    def test_map_bmp(self):
        path = self.root / "map.bmp"
        bounds = maps.square(50, 20, 2)
        south, west, north, east = bounds
        street = ({"highway": "primary"}, [(west, south), (east, north)])
        maps.build(path, bounds, [street], 257)
        data = path.read_bytes()
        self.assertEqual(struct.unpack_from("<2sIII", data), (b"BM", len(data), 0, 74))
        self.assertEqual(struct.unpack_from("<IiiHHI", data, 14), (40, 257, -257, 1, 24, 0))
        self.assertEqual(struct.unpack_from("<4s4i", data, 54),
                         (b"OSM1", *(round(v * 1_000_000) for v in bounds)))
        self.assertEqual(len(data), 74 + 257 * 772 + 129 * 388 + 65 * 196)
        with maps.Image.open(path) as bmp:
            self.assertEqual(bmp.size, (257, 257))
            self.assertEqual(bmp.getpixel((128, 128)), (255, 163, 50))
        with self.assertRaises(ValueError):
            maps.build(path, bounds, [], 257)
        self.assertEqual(path.read_bytes(), data)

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
                video.convert(source, dest, legacy=True)
                raw = dest.read_bytes()
                self.assertEqual(raw[:4], b"SVI1")
                self.assertEqual(len(raw), 4 + 15 * 17790)
                self.assertGreater(struct.unpack_from("<H", raw, 4 + 120 * 68)[0] >> 11, 28)
                self.assertEqual(raw[4 + 16320:4 + 17790], bytes(1470))

    @unittest.skipUnless(shutil.which("ffmpeg"), "FFmpeg needed")
    def test_video2(self):
        source, dest = self.root / "tall.mkv", self.root / "tall.svi"
        srt = self.root / "test.srt"
        srt.write_text("1\n00:00:00,250 --> 00:00:00,750\nŻółć\n", encoding="utf-8-sig")
        subprocess.run(["ffmpeg", "-nostdin", "-loglevel", "error", "-f", "lavfi",
                        "-i", "testsrc2=size=128x192:rate=24", "-t", "1",
                        "-c:v", "ffv1", "-y", str(source)], check=True)
        video.convert(source, dest, silent=True, srt=srt)
        raw = dest.read_bytes()
        tag, fps, frames, table = struct.unpack_from("<4sIII", raw)
        self.assertEqual((tag, fps, frames), (b"SVI2", 24, 24))
        self.assertEqual(len(raw), table + 4 * frames)
        pos = 16
        for i in range(frames):
            self.assertEqual(struct.unpack_from("<I", raw, table + i * 4)[0], pos)
            size, length = struct.unpack_from("<HH", raw, pos)
            pos += 4
            pcm = 2 * (((i + 1) * 11025 // fps) - (i * 11025 // fps))
            self.assertEqual(raw[pos:pos + pcm], bytes(pcm))
            pos += pcm
            self.assertEqual(raw[pos:pos + length], "Żółć".encode() if 6 <= i < 18 else b"")
            pos += length
            frame = raw[pos:pos + size]
            self.assertTrue(frame.startswith(b"\xff\xd8") and frame.endswith(b"\xff\xd9"))
            self.assertIn(b"\xff\xc0\x00\x11\x08\x00\x87\x00\xf0\x03\x01\x22", frame)
            self.assertLessEqual(size, video.JPEG_MAX)
            pos += size
        self.assertEqual(pos, table)
        srt.write_text("1\n00:00:00,250 -->\noops\n")
        with self.assertRaises(ValueError):
            video.convert(source, dest, silent=True, srt=srt)
        self.assertEqual(dest.read_bytes(), raw)
        with self.assertRaises(ValueError):
            video.convert(source, dest, fps=14)


if __name__ == "__main__":
    unittest.main()
