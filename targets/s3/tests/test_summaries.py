"""The translated summaries for the Store (svc/summaries.py), with and without
the Portal's dictionaries."""
import json
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / "svc"))
import summaries


class Summaries(unittest.TestCase):
    def test_catalogue(self):
        translated = summaries.summaries()
        manifests = list((HERE.parents[1] / "apps").glob("*/app.json"))
        self.assertTrue(manifests)
        for manifest in manifests:
            info = json.loads(manifest.read_text(encoding="utf-8"))
            app = info["id"]
            texts = translated[app]
            self.assertEqual(texts[0], info["summary"], app)
            self.assertEqual(len(texts), 1 + len(summaries.LANGUAGES), app)
            for text in texts:
                self.assertTrue(text, app)
                self.assertLessEqual(len(text.encode()), summaries.MOST, app)

    def made(self, **languages):
        with tempfile.TemporaryDirectory() as folder:
            for lang, text in languages.items():
                (Path(folder) / f"{lang}.json").write_text(json.dumps({"shopSummary_level": text}), encoding="utf-8")
            shelves = {"level": ("daily", 2, True)}
            with mock.patch.object(summaries, "TEXTS", Path(folder)), \
                    mock.patch.object(summaries, "shelves", lambda: shelves):
                return summaries.header()

    def test_portal(self):
        row = f'{{"level", 0x{summaries.fnv1a("A level"):08x}, '
        shelf = f", {summaries.publish.CATEGORIES.index('daily')}, 2, 1}}"
        for translations in ({}, {"pl": "Poziomica"}, {"pl": "Poziomica", "ru": "Uroven"},
                             {lang: lang.upper() for lang in summaries.LANGUAGES}):
            with self.subTest(translations=translations):
                columns = [f'"{translations[lang]}"' if lang in translations else "0"
                           for lang in summaries.LANGUAGES]
                self.assertIn(row + "{" + ", ".join(columns) + "}" + shelf, self.made(en="A level", **translations))
        self.assertIn(summaries.c_string("Уровень"), self.made(en="A level", ru="Уровень"))

    def test_bounds(self):
        self.made(en="A level", ru="я" * 63)
        for text in ("я" * 64, "a\nb"):
            with self.assertRaisesRegex(ValueError, "level, ru"):
                self.made(en="A level", ru=text)


if __name__ == "__main__":
    unittest.main()
