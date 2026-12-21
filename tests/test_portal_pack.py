#!/usr/bin/env python3
"""Tests of tools/apps/portal.py, which makes the Portal window an app brings. Python alone."""

import gzip
import hashlib
import json
import re
import shutil
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "apps"))
import portal  # noqa: E402


class Pack(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.app = Path(self.dir.name) / "demo"
        shutil.copytree(ROOT / "apps" / "github", self.app)
        self.info = json.loads((self.app / "app.json").read_text(encoding="utf-8"))

    def tearDown(self):
        self.dir.cleanup()

    def declare(self, **portal_key):
        info = dict(self.info, portal=dict(self.info["portal"], **portal_key))
        (self.app / "app.json").write_text(json.dumps(info), encoding="utf-8")

    def refused(self, pattern):
        with self.assertRaisesRegex(portal.Refused, pattern):
            portal.pack(self.app)

    def test_github_round_trip(self):
        data = portal.pack(ROOT / "apps" / "github")
        self.assertEqual(data, portal.pack(ROOT / "apps" / "github"))
        self.assertLessEqual(len(data), portal.MAX)
        found = portal.parse(data)
        self.assertEqual((found["id"], found["version"]), ("github", self.info["version"]))
        self.assertEqual(list(found["files"]), sorted(found["files"]))
        self.assertEqual(set(found["files"]), {"app.js", "icon.svg", "index.html", "portal.json",
                                               "style.css", "sumi.js", "ui.css", "ui.js"})
        self.assertEqual(gzip.decompress(found["files"]["sumi.js"]), portal.CLIENT.read_bytes())
        declared = json.loads(gzip.decompress(found["files"]["portal.json"]))
        self.assertEqual(declared["service"], ["hosts", "list", "read", "diff"])
        self.assertEqual(declared["account"], "repo token? actions!")
        self.assertEqual(declared["id"], "github")
        magic, form, count, size, *_ = portal.HEADER.unpack_from(data)
        self.assertEqual((magic, form, count, size), (b"SUPX", 1, 8, len(data)))

    def test_the_declaration_is_checked(self):
        cases = {
            "unknown keys: files": {"files": "x"},
            "only the Portal makes the calls cancel, poll": {"service": ["poll", "cancel"]},
            "only the Portal makes the calls get, put": {"service": ["get", "put"]},
            "only /ftp, and only for the app ftp": {"folder": "/ftp"},
            "up to 16 different calls": {"service": ["list", "list"]},
            "calls of \"service\" that answer in bytes": {"binary": ["cover"]},
            "calls of \"service\" that answer in bytes$": {"binary": ["list", "list"]},
            "not a field such as": {"account": "repo token?!"},
            "none named name": {"account": "name repo"},
            "up to 8 different fields": {"account": "a b c d e f g h i"},
            "short example for fields": {"examples": {"host": "x"}},
            "at most 240 bytes": {"help": {"en": "x" * 241}},
            r"\[width, height\]": {"window": [100, 100]},
        }
        for pattern, key in cases.items():
            with self.subTest(pattern):
                self.declare(**key)
                self.refused(pattern)
        (self.app / "app.json").write_text(json.dumps(dict(self.info, portal=None)))
        self.refused('no "portal" object')
        for ident in ("poll", "files", "terminal"):
            with self.subTest(ident):
                (self.app / "app.json").write_text(json.dumps(dict(self.info, id=ident)))
                self.refused(f"a window of its own called {ident}")

    def test_only_ftp_declares_its_folder(self):
        ftp = ROOT / "apps" / "ftp"
        self.assertEqual(portal.declaration(json.loads((ftp / "app.json").read_text()))["folder"], "/ftp")
        for folder in ("/", "/ftp/", "/notes", "/ftp/../notes", "ftp", "", 7, ["/ftp"], {}):
            with self.subTest(folder), self.assertRaisesRegex(portal.Refused, "only /ftp"):
                portal.declaration(dict(self.info, id="ftp", portal={"folder": folder}))
        # The browser has the same table and the device names the same folder.
        bridge = (ROOT / "components/portal/web/ext-bridge.js").read_text()
        self.assertIn("const FOLDERS = { ftp: '/ftp' }", bridge)
        self.assertEqual(portal.FOLDERS, {"ftp": "/ftp"})
        calls = re.search(r"CORE_ONLY = new Set\(\[(.*?)\]", bridge)[1]
        self.assertEqual(set(re.findall(r"'([a-z]+)'", calls)), portal.CORE_ONLY)

    def test_every_list_of_taken_ids_agrees(self):
        def ids(path, start):
            text = (ROOT / path).read_text(encoding="utf-8")
            text = text[text.index(start):]
            return set(re.findall(r"[\"']([a-z]+)[\"']", text[:re.search(r"[}\])];?\n", text).end()]))

        carried = set(json.loads((ROOT / "components/portal/extensions.json").read_text()))
        self.assertFalse(carried & portal.RESERVED)
        self.assertEqual(ids("tools/portal/pack.py", "CORE = {"), portal.RESERVED)
        self.assertEqual(ids("components/portal/web/ext-bridge.js", "RESERVED = new"), portal.RESERVED)
        # A file on the card never takes a system service's id, carried or not.
        device = ids("components/portal/src/extension.c", "reserved[] = {")
        self.assertEqual(device, portal.RESERVED | carried - {"github"})
        self.assertEqual(ids("tools/portal/mock.mjs", "RESERVED = new"), device)

    def test_the_files_are_checked(self):
        (self.app / "portal" / "Big.js").write_text("")
        self.refused("not a file named like app.js")
        (self.app / "portal" / "Big.js").unlink()
        for name in ("sumi.js", "ui.js", "ui.css"):
            (self.app / "portal" / name).write_text("")
            self.refused("made by the build")
            (self.app / "portal" / name).unlink()
        (self.app / "portal" / "noise.png").write_bytes(
            b"".join(hashlib.sha256(bytes([i % 256, i // 256])).digest() for i in range(2100)))
        self.refused("the most is 65536")
        (self.app / "portal" / "noise.png").unlink()
        (self.app / "portal" / "index.html").unlink()
        self.refused("no index.html")

    def test_shared_parts_come_only_when_asked_for(self):
        page = self.app / "portal" / "index.html"
        page.write_text(page.read_text().replace('<script src="ui.js"></script>\n', ""))
        files = portal.parse(portal.pack(self.app))["files"]
        self.assertIn("ui.css", files)
        self.assertNotIn("ui.js", files)
        self.assertEqual(gzip.decompress(files["ui.css"]), (portal.SDK / "ui.css").read_bytes())

    def test_what_a_device_refuses(self):
        data = portal.pack(self.app)
        head = portal.HEADER.size

        def changed(at, value):
            return data[:at] + value + data[at + len(value):]

        first = portal.ENTRY.unpack_from(data, head)
        cases = {
            "magic": changed(0, b"SUPY"),
            "format": changed(4, struct.pack("<H", 2)),
            "count": changed(6, struct.pack("<H", 0)),
            "size": changed(8, struct.pack("<I", len(data) + 1)),
            "reserved": changed(44, b"\1"),
            "short": data[:-1],
            "long": data + b"\0",
            "unsorted": changed(head, portal.ENTRY.pack(b"zz.js", first[1], first[2])),
            "gap": changed(head, portal.ENTRY.pack(first[0], first[1] + 1, first[2] - 1)),
            "slash": changed(head, portal.ENTRY.pack(b"../a.js", first[1], first[2])),
            "id": changed(12, b"GitHub"),
        }
        for why, bad in cases.items():
            with self.subTest(why), self.assertRaises(portal.Refused):
                portal.parse(bad)


if __name__ == "__main__":
    unittest.main()
