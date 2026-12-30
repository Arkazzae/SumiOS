#!/usr/bin/env python3
"""Tests of tools/apps/openers.py, which makes the system's table of the apps that open files. Needs
a C compiler."""

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools" / "apps"))
import openers  # noqa: E402

READER = r"""
#include <stdio.h>
#include "openers.h"
int main(void)
{
    for (const opener_known_t *k = openers_known; k->ending; k++) {
        printf("%s %s %s", k->ending, k->id, k->name);
        for (const char *n = k->names; n && *n; n += strlen(n) + 1)
            printf("/%s", n);
        printf("\n");
    }
}
"""


class Openers(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.root = Path(self.dir.name)
        self.app("zoo", "Zoo", opens=["txt", "gb"], names={"ru": "Зоо", "pl": 'Z"o\\o1?'})
        self.app("ant", "Ant 2", opens=["txt"])
        self.app("bee", "Bee", names={"pl": "Pszczoła"})

    def tearDown(self):
        self.dir.cleanup()

    def app(self, ident, name, **more):
        folder = self.root / "apps" / ident
        folder.mkdir(parents=True)
        (folder / "app.json").write_text(json.dumps(dict(id=ident, name=name, **more)),
                                         encoding="utf-8")

    def read(self, text):
        (self.root / "openers.h").write_text(text, encoding="utf-8")
        (self.root / "reader.c").write_text("#include <string.h>\n" + READER)
        subprocess.run([os.environ.get("CC", "cc"), "-std=c17", "-Wall", "-Wextra", "-Werror",
                        f"-I{ROOT / 'components/system/include'}", f"-I{self.root}",
                        "-o", str(self.root / "reader"), str(self.root / "reader.c")], check=True)
        return subprocess.run([str(self.root / "reader")], check=True, encoding="utf-8",
                              stdout=subprocess.PIPE).stdout.splitlines()

    def test_the_rows(self):
        text = openers.table(self.root)
        self.assertEqual(self.read(text), ['gb zoo Zoo/pl/Z"o\\o1?/ru/Зоо', "txt ant Ant 2",
                                           'txt zoo Zoo/pl/Z"o\\o1?/ru/Зоо'])
        self.assertTrue(text.isascii())
        self.assertEqual(text, openers.table(self.root))

    def test_no_app_opens_files(self):
        for path in self.root.glob("apps/*/app.json"):
            path.write_text('{"id": "x", "name": "X"}')
        self.assertEqual(self.read(openers.table(self.root)), [])

    def test_a_broken_key_names_the_app(self):
        self.app("cow", "Cow", opens=["TXT"])
        with self.assertRaisesRegex(ValueError, 'cow: "opens" in app.json cannot be used'):
            openers.table(self.root)

    def test_the_apps_of_the_project(self):
        self.read(openers.table())


if __name__ == "__main__":
    unittest.main()
