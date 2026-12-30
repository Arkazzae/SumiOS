#!/usr/bin/env python3
"""Tests of tools/apps/opens.py, which packs the endings of app.json, and of the header
tools/apps/build.py makes for them. The packages need xtensa-esp32s3-elf-gcc and are left out
without it. The device's side is catalog_opens, in test_catalog.c."""

import importlib.util
import json
import shutil
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "apps"))
import opens  # noqa: E402

BAD = {
    "a list of at least one": ["epub", [], {}, None, 1],
    "has 9 endings": [list("abcdefghi")],
    "is not an ending such as epub": [["EPUB"], [".txt"], ["epub2"], [""], ["a b"], [1], ["ł"],
                                      ["txt\n"], ["txt", None]],
    "has an ending twice": [["gb", "gbc", "gb"]],
}


class Opens(unittest.TestCase):
    def test_the_section(self):
        self.assertEqual(opens.pack({"id": "x"}), b"")
        self.assertEqual(opens.pack({"opens": ["epub", "txt"]}), b"epub\0txt\0\0")
        self.assertEqual(opens.pack({"opens": list("abcdefg") + ["7z"]}),
                         b"a\0b\0c\0d\0e\0f\0g\x007z\0\0")

    def test_what_is_refused(self):
        for says, values in BAD.items():
            for value in values:
                with self.subTest(value), self.assertRaisesRegex(opens.Refused, says):
                    opens.pack({"opens": value})

    def test_the_limits_are_those_of_the_system(self):
        header = (ROOT / "sdk" / "package.h").read_text()
        self.assertIn(f"OS_OPENS_MAX = {opens.ENDINGS},", header)
        self.assertIn("{1,4}", opens.ENDING.pattern)
        self.assertIn("OS_ENDING_MAX = 4,", header)

    @unittest.skipUnless(shutil.which("xtensa-esp32s3-elf-gcc"), "needs xtensa-esp32s3-elf-gcc")
    def test_the_package(self):
        spec = importlib.util.spec_from_file_location("build", ROOT / "tools" / "apps" / "build.py")
        build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(build)
        network = {"hosts": ["a.example"]}
        made = {}
        with tempfile.TemporaryDirectory() as work:
            for name, more in {"plain": {}, "files": {"opens": ["epub", "txt"]},
                               "hosts": {"network": network},
                               "both": {"opens": ["epub", "txt"], "network": network}}.items():
                app = Path(work) / name / "tally"
                shutil.copytree(ROOT / "docs" / "first-app", app)
                info = json.loads((app / "app.json").read_text())
                info["names"] = {"pl": "Licznik"}
                (app / "app.json").write_text(json.dumps(dict(info, **more)))
                build.build(app, Path(work) / "out")
                made[name] = (Path(work) / "out" / f"{info['id']}.app").read_bytes()
        size = {name: struct.unpack_from("<H", data, 6)[0] for name, data in made.items()}
        self.assertEqual(size, {"plain": build.HEADER.size, "files": build.WIDEST.size,
                                "hosts": build.WIDER.size, "both": build.WIDEST.size})
        for name in ("files", "both"):
            at_hosts, at = build.WIDEST.unpack_from(made[name])[-2:]
            self.assertEqual(made[name][at:at + 10], b"epub\0txt\0\0")
            self.assertLess(at + 10, build.HEAD)
            self.assertEqual(at_hosts != 0, name == "both")
            if at_hosts:
                self.assertTrue(made[name][at_hosts:].startswith(b"ha.example\0\0"))


if __name__ == "__main__":
    unittest.main()
