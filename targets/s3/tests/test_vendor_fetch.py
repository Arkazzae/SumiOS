"""vendor/fetch.py against a server on this machine: what it writes, keeps, tries
again and refuses. Nothing here reaches the network."""
import hashlib
import http.server
from pathlib import Path
import sys
import tempfile
import threading
import unittest
import urllib.request
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "vendor"))
import fetch

GOOD = b"a library"


class Server(http.server.BaseHTTPRequestHandler):
    answers = []

    def do_GET(self):
        answer = self.answers.pop(0)
        self.send_response(answer if isinstance(answer, int) else 200)
        if answer == "cut":
            self.send_header("Content-Length", "100")
        self.end_headers()
        self.wfile.write(b"another" if answer == "changed" else GOOD if answer in (200, "cut") else b"")

    def log_message(self, *_):
        pass


class Fetch(unittest.TestCase):
    def setUp(self):
        server = http.server.HTTPServer(("127.0.0.1", 0), Server)
        threading.Thread(target=server.serve_forever, args=(0.02,), daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.out, self.cache = Path(folder.name, "out"), Path(folder.name, "cache")
        self.pauses = []
        opened = urllib.request.build_opener(urllib.request.ProxyHandler({})).open
        for name, value in (("urllib.request.urlopen", lambda url, timeout: opened(
                f"http://127.0.0.1:{server.server_port}/", timeout=5)), ("time.sleep", self.pauses.append)):
            patched = patch(name, value)
            patched.start()
            self.addCleanup(patched.stop)

    def bring(self, *answers, **options):
        Server.answers[:] = answers
        source = {"repository": "a/b", "commit": "c", "folder": ".",
                  "files": {"libx.a": ["lib/libx.a", hashlib.sha256(GOOD).hexdigest()]}}
        return fetch.fetch(self.out, sources=[source], cache=self.cache, **options)

    def test_once(self):
        self.assertEqual(self.bring(200), 1)
        self.assertEqual((self.out / "lib/libx.a").read_bytes(), GOOD)
        self.assertEqual(self.bring(), 0)
        # As after make clean, and with a file that changed on the disk.
        (self.out / "lib/libx.a").write_bytes(b"other")
        self.assertEqual(self.bring(), 1)
        self.assertEqual((self.out / "lib/libx.a").read_bytes(), GOOD)

    def test_damaged_cache(self):
        self.bring(200)
        (self.out / "lib/libx.a").unlink()
        next(self.cache.iterdir()).write_bytes(b"half")
        self.assertEqual(self.bring(200), 1)

    def test_again(self):
        self.assertEqual(self.bring(503, "cut", 200), 1)
        self.assertEqual(self.pauses, [2, 8])

    def test_refused(self):
        for answers, pauses in (((404,), 0), ((500, 429, 503), 2), (("cut",) * 3, 2)):
            self.pauses.clear()
            with self.subTest(answers=answers), self.assertRaisesRegex(SystemExit, "Could not fetch .*Wi-Fi driver"):
                self.bring(*answers)
            self.assertEqual((len(self.pauses), Server.answers), (pauses, []))
        with self.assertRaisesRegex(SystemExit, "libx.a: SHA-256 .* pinned is"):
            self.bring("changed")
        self.assertFalse(self.out.exists() or self.cache.exists())

    def test_open(self):
        self.assertEqual(self.bring(closed=False), 0)
        self.assertFalse(self.out.exists())


if __name__ == "__main__":
    unittest.main()
