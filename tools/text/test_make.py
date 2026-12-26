#!/usr/bin/env python3
"""Tests of make.py. `make test` runs them with the compiler and flags of the tests in CC and
CFLAGS, and the C that the tool writes is compiled and run with them."""

import contextlib
import io
import json
import os
import shlex
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import make  # noqa: E402

# CLDR's samples for whole numbers up to 200: the numbers of each form, and the form of the rest.
ENDS_IN_1 = "1, 21, 31, 41, 51, 61, 71, 81, 91, 101, 121, 131, 141, 151, 161, 171, 181, 191"
ENDS_IN_2_TO_4 = ("2~4, 22~24, 32~34, 42~44, 52~54, 62~64, 72~74, 82~84, 92~94, 102~104, "
                  "122~124, 132~134, 142~144, 152~154, 162~164, 172~174, 182~184, 192~194")
SAMPLES = {
    "en de nl sv da nb nn fi et hu it es ca gl eu sq tr": ({"one": "1"}, "other"),
    "fr pt": ({"one": "0, 1"}, "other"),
    "pl": ({"one": "1", "few": ENDS_IN_2_TO_4}, "many"),
    "ru uk be": ({"one": ENDS_IN_1, "few": ENDS_IN_2_TO_4}, "many"),
    "cs sk": ({"one": "1", "few": "2~4"}, "other"),
    "ro": ({"one": "1", "few": "0, 2~19, 101~119"}, "other"),
    "lt": ({"one": ENDS_IN_1,
            "few": "2~9, 22~29, 32~39, 42~49, 52~59, 62~69, 72~79, 82~89, 92~99, 102~109, "
                   "122~129, 132~139, 142~149, 152~159, 162~169, 172~179, 182~189, 192~199"},
           "other"),
    "lv": ({"zero": "0, 10~20, 30, 40, 50, 60, 70, 80, 90, 100, 110~120, 130, 140, 150, 160, "
                    "170, 180, 190, 200",
            "one": ENDS_IN_1}, "other"),
    "sl": ({"one": "1, 101", "two": "2, 102", "few": "3, 4, 103, 104"}, "other"),
    "hr bs": ({"one": ENDS_IN_1, "few": ENDS_IN_2_TO_4}, "other"),
    "is": ({"one": ENDS_IN_1}, "other"),
    "ga": ({"one": "1", "two": "2", "few": "3~6", "many": "7~10"}, "other"),
    "cy": ({"zero": "0", "one": "1", "two": "2", "few": "3", "many": "6"}, "other"),
    "mt": ({"one": "1", "two": "2", "few": "0, 3~10, 103~110", "many": "11~19, 111~119"},
           "other"),
}


def numbers(samples):
    out = set()
    for part in samples.split(", "):
        first, _, last = part.partition("~")
        out.update(range(int(first), int(last or first) + 1))
    return out


class Tool(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.root = Path(self.dir.name)
        self.runs = 0

    def tearDown(self):
        self.dir.cleanup()

    def run_tool(self, files, folder=None):
        """Writes the files, given as text or as dicts, into a new folder and runs the tool."""
        self.runs += 1
        folder = folder or f"run{self.runs}"
        where = self.root / folder
        where.mkdir()
        for name, content in files.items():
            text = content if isinstance(content, str) else json.dumps(content, ensure_ascii=False)
            (where / name).write_text(text, encoding="utf-8")
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = make.main(["make.py", str(where), str(self.root / "out" / folder)])
        self.made = self.root / "out" / folder
        return code, out.getvalue() + err.getvalue()

    def fails(self, files, *messages):
        code, out = self.run_tool(files)
        self.assertEqual(code, 1, out)
        for message in messages:
            self.assertIn(message, out)
        self.assertFalse((self.made / "text.c").exists())

    def works(self, files, folder=None):
        code, out = self.run_tool(files, folder)
        self.assertEqual(code, 0, out)
        return out

    EN = {"language": "English", "low": "Battery low, {{percent, number}}%",
          "moved": "{{name}} moved to {{place}}",
          "items_one": "One item", "items_other": "{{count}} items"}


class Errors(Tool):
    def test_broken_json(self):
        self.fails({"en.json": '{"time": "Time"\n "app": "App"}'}, "en.json, line 2, column 2",
                   "not valid JSON")

    def test_byte_order_mark(self):
        self.works({"en.json": '\ufeff{"a": "A"}'})

    def test_not_an_object(self):
        self.fails({"en.json": '["English"]'}, "has to be one object")

    def test_key_twice(self):
        self.fails({"en.json": '{"time": "Time", "time": "Clock"}'},
                   "en.json: time is there twice")

    def test_nested_value(self):
        self.fails({"en.json": {"menu": {"open": "Open"}}}, "menu: the value has to be text")
        self.fails({"en.json": {"size": 12}}, "size: the value has to be text")

    def test_line_break(self):
        self.fails({"en.json": {"a": "One\nTwo"}}, "a: the text has a line break")
        self.fails({"en.json": {"a": "Bell\u0007"}}, "a: the text has a line break")
        self.fails({"en.json": {"a": "C1\u0085"}}, "a: the text has a line break")

    def test_bad_key(self):
        self.fails({"en.json": {"Time": "Time"}}, "Time: a key has only lower case")

    def test_typo(self):
        self.fails({"en.json": self.EN, "pl.json": {"languag": "Polski"}},
                   "pl.json: languag is not a key in en.json. Check the spelling")
        self.fails({"en.json": self.EN, "pl.json": {"low_one": "x"}}, "low_one is not a key")
        self.fails({"en.json": self.EN, "pl.json": {"items": "x"}}, "items is not a key")

    def test_placeholder_name(self):
        self.fails({"en.json": self.EN, "pl.json": {"low": "Bateria {{procent, number}}%"}},
                   "low: {{procent}} is not in the English text. It has {{percent, number}}.",
                   "low: {{percent, number}} is missing")

    def test_placeholder_type(self):
        self.fails({"en.json": self.EN, "pl.json": {"low": "Bateria {{percent}}%"}},
                   "low: write {{percent, number}}, as in English")
        self.fails({"en.json": self.EN, "pl.json": {"moved": "{{name, number}} {{place}}"}},
                   "moved: write {{name}}, as in English")
        self.fails({"en.json": {"a": "{{x}} and {{x, number}}"}}, "once a number and once not")

    def test_placeholder_unknown(self):
        self.fails({"en.json": {"a": "{{price, currency}}"}},
                   "{{price, currency}} is not a placeholder this system knows")

    def test_missing_form(self):
        self.fails({"en.json": self.EN,
                    "pl.json": {"items_one": "Jeden", "items_few": "{{count}} elementy"}},
                   "pl.json: items_many is needed as well, for numbers such as 0, 5, 6, 7.")
        self.fails({"en.json": {"items_other": "{{count}} items"}}, "items_one is needed")

    def test_fraction(self):
        en = {"hours_one": "{{count, fraction}} hour", "hours_other": "{{count, fraction}} hours"}
        self.fails({"en.json": en, "pl.json": {"hours_one": "{{count, fraction}} godzina",
                                               "hours_few": "{{count, fraction}} godziny",
                                               "hours_many": "{{count, fraction}} godzin"}},
                   "pl.json: hours_other is needed as well, for numbers such as 1.5.")
        self.fails({"en.json": en, "pl.json": {"hours_one": "{{count}} godzina"}},
                   "hours_one: write {{count, fraction}}, as in English")
        self.fails({"en.json": {"a": "{{count, fraction}}"}}, "a: {{count, fraction}} needs plural")
        self.fails({"en.json": {"a": "{{x, fraction}}"}}, "only {{count, fraction}} can be")

    def test_unknown_rule(self):
        self.fails({"en.json": self.EN, "ja.json": {"items_other": "{{count}} 個"}},
                   "the plural forms of language ja are not known yet")
        self.works({"en.json": self.EN, "ja.json": {"language": "Nihongo"}})

    def test_font(self):
        self.fails({"en.json": self.EN, "el.json": {"language": "Ελληνικά"}},
                   "el.json: language: the fonts have no Ε (U+0395)")

    def test_names(self):
        self.fails({"en.json": self.EN, "pl_PL.json": {}}, "pl_PL.json: the name has to be")
        self.fails({"pl.json": {}}, "en.json: there is no English text")
        self.fails({"en.json": {"count": "Count"}}, "count: the code uses this name")
        self.fails({"en.json": {"a": "{{size}}"}}, "the code uses the name {{size}}")
        self.fails({"en.json": {"a": "{{written}}"}}, "the code uses the name {{written}}")


class Output(Tool):
    def test_unused_forms(self):
        self.works({"en.json": self.EN, "es.json": {
            "items_one": "Un elemento", "items_many": "{{count}} de elementos",
            "items_other": "{{count}} elementos"}})
        self.assertNotIn("de elementos", (self.made / "text.c").read_text())

    def test_missing_is_english(self):
        out = self.works({"en.json": self.EN, "pl.json": {"language": "Polski", "low": ""}})
        self.assertIn("pl.json: 3 of 4 texts are not translated yet", out)
        out = self.works({"en.json": self.EN})
        self.assertEqual(out, "")

    def test_written_only_when_changed(self):
        folder = self.root / "text"
        folder.mkdir()
        (folder / "en.json").write_text(json.dumps(self.EN))
        made = [self.root / "out" / name for name in ("text.h", "text.c")]

        def run(language=None):
            if language:
                (folder / "pl.json").write_text(json.dumps({"language": language}))
            self.assertEqual(make.main(["make.py", str(folder), str(self.root / "out")]), 0)

        run()
        for path in made:
            os.utime(path, (1, 1))
        run()
        self.assertEqual([p.stat().st_mtime for p in made], [1, 1])
        with contextlib.redirect_stdout(io.StringIO()):
            run("Polski")
        self.assertEqual([p.stat().st_mtime > 1 for p in made], [True, True])
        os.utime(made[0], (1, 1))
        with contextlib.redirect_stdout(io.StringIO()):
            run("Polszczyzna")
        self.assertEqual(made[0].stat().st_mtime, 1, "the header does not hold translations")

    def test_plural_rules(self):
        self.assertEqual({c for codes in SAMPLES for c in codes.split()}, set(make.RULE))
        for codes, (forms, rest) in SAMPLES.items():
            for code in codes.split():
                for n in range(201):
                    want = next((f for f, s in forms.items() if n in numbers(s)), rest)
                    self.assertEqual(make.plural(code, n), want, f"{code} {n}")

    def test_app_translations(self):
        for manifest in sorted((make.ROOT / "apps").glob("*/app.json")):
            folder = manifest.parent / "text"
            if not folder.is_dir():
                continue  # An app may have no text.
            with self.subTest(app=manifest.parent.name):
                order, _, missing = make.load(folder)
                for code in ("en", "pl", "ru"):
                    self.assertIn(code, order)
                    self.assertEqual(missing[code], 0, code)

    def test_shell(self):
        order, texts, missing = make.load(make.ROOT / "components" / "shell" / "text")
        self.assertEqual(order[0], "en")
        self.assertEqual((missing["en"], missing["pl"], missing["ru"]), (0, 0, 0),
                         "pl and ru are complete")

    def test_built_in(self):
        for folder in ("targets/s3/text", "targets/s3/vendor/text"):
            with self.subTest(folder=folder):
                order, _, missing = make.load(make.ROOT / folder)
                self.assertEqual(order, ["en", "pl", "ru"])
                self.assertEqual(set(missing.values()), {0})


MAIN = r"""
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "text.h"

static void show(const char *s)
{
    printf("[%s]\n", s);
}

int main(void)
{
    char out[48];
    show(text_moved("pl", out, sizeof out, "a.txt", "Notes"));
    show(text_moved("en", out, sizeof out, "a.txt", "Notes"));
    show(text_moved("pl", out, sizeof out, "", ""));
    show(text_moved("cs", out, sizeof out, "a", "b"));
    show(text_moved("pl", out, 8, "żółw", "x"));
    show(text_moved("pl", out, 9, "żółw", "x"));
    memset(out, 'x', sizeof out);
    show(text_moved("pl", out, 1, "a", "b"));
    show(out[1] == 'x' ? "kept" : "written");
    show(text_low("pl", out, sizeof out, INT_MIN));
    show(text_low("pl", out, sizeof out, 0));
    for (int n = 0; n <= 25; n++)
        show(text_items("pl", out, sizeof out, n));
    show(text_items("pl", out, sizeof out, -2));
    show(text_items("cs", out, sizeof out, 0));
    show(text_items("cs", out, sizeof out, 1));
    show(text_items("xx", out, sizeof out, 3));
    show(text_in(NULL, TEXT_LANGUAGE));
    show(text_in("cs", TEXT_LANGUAGE));
    show(text_in("cs", TEXT_QUESTION));
    printf("%d %s %s %s\n", TEXT_LANGUAGES, text_codes[0], text_codes[1], text_codes[2]);
    return 0;
}
"""


class Compiled(Tool):
    """The C the tool writes, with the compiler and the flags of the tests."""

    def compile(self, folder, *extra):
        cc = shlex.split(os.environ.get("CC", "cc"))
        flags = shlex.split(os.environ.get("CFLAGS", "-std=c17 -Wall -Wextra -Werror"))
        flags = [f for f in flags if not f.startswith("-I")]
        made = self.root / "out" / folder
        run = subprocess.run([*cc, *flags, f"-I{made}", *extra, str(made / "text.c")],
                             capture_output=True, text=True, cwd=self.root)
        self.assertEqual(run.returncode, 0, run.stdout + run.stderr)

    def test_run(self):
        en = {**self.EN, "question": "What??!", "moved": "{{name}} moved to {{place}}"}
        self.works({"en.json": en, "cs.json": {"language": "Čeština", "moved": "{{place}}"
                    " ← {{name}}"}, "pl.json": {
            "language": "Polski", "question": "Co?", "low": "{{percent, number}}% {{percent, number}}",
            "moved": "Do {{place}} przeniesiono {{name}} ({{name}})",
            "items_one": "Jeden element", "items_few": "{{count}} elementy",
            "items_many": "{{count}} elementów", "items_other": "{{count}} elementu"}})
        (self.root / "main.c").write_text(MAIN)
        self.compile(self.made.name, "-o", "run", "main.c")
        run = subprocess.run([str(self.root / "run")], capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        pl = ["0 elementów", "Jeden element"] + [f"{n} elementy" for n in (2, 3, 4)] + \
             [f"{n} elementów" for n in range(5, 22)] + [f"{n} elementy" for n in (22, 23, 24)] + \
             ["25 elementów", "-2 elementy"]
        want = ["Do Notes przeniesiono a.txt (a.txt)", "a.txt moved to Notes", "Do  przeniesiono  ()",
                "b ← a", "Do x pr", "Do x prz", "", "kept", "-2147483648% -2147483648", "0% 0",
                *pl, "0 items", "One item", "3 items", "English", "Čeština", "What??!",
                ]
        lines = run.stdout.splitlines()
        self.assertEqual([s[1:-1] for s in lines[:len(want)]], want)
        self.assertEqual(lines[len(want):], ["3 en cs pl"])

    def test_fraction(self):
        self.works({"en.json": {"hours_one": "{{count, fraction}} hour",
                                "hours_other": "{{count, fraction}} hours"},
                    "pl.json": {"hours_one": "{{count, fraction}} godzina",
                                "hours_few": "{{count, fraction}} godziny",
                                "hours_many": "{{count, fraction}} godzin",
                                "hours_other": "{{count, fraction}} godziny"},
                    "cs.json": {}})
        (self.root / "main.c").write_text(r"""
#include <stdio.h>
#include "text.h"
int main(void)
{
    static const char *const counts[] = {"1", "2", "5", "1,5", "0,5", "-1", "22", "112", "1.",
                                         "1,0", "100000000000000000000000000000002"};
    char pl[64], en[64], cs[16];
    for (size_t i = 0; i < sizeof counts / sizeof *counts; i++)
        printf("%s|%s|%s\n", text_hours("pl", pl, sizeof pl, counts[i]),
               text_hours("en", en, sizeof en, counts[i]), text_hours("cs", cs, sizeof cs, "1.5"));
    return 0;
}
""")
        self.compile(self.made.name, "-o", "run", "main.c")
        run = subprocess.run([str(self.root / "run")], capture_output=True, text=True)
        self.assertEqual(run.returncode, 0, run.stderr)
        pl = ["1 godzina", "2 godziny", "5 godzin", "1,5 godziny", "0,5 godziny", "-1 godzina",
              "22 godziny", "112 godzin", "1. godzina", "1,0 godziny",
              "100000000000000000000000000000002 godziny"]
        en = ["1 hour", "2 hours", "5 hours", "1,5 hours", "0,5 hours", "-1 hour", "22 hours",
              "112 hours", "1. hour", "1,0 hours", "100000000000000000000000000000002 hours"]
        # Czech has not been translated, so it is English.
        self.assertEqual(run.stdout.splitlines(), [f"{p}|{e}|1.5 hours" for p, e in zip(pl, en)])

    def test_cut_between_characters(self):
        self.works({"en.json": {"a": "{{s}}"}})
        (self.root / "main.c").write_text(r"""
#include <stdio.h>
#include "text.h"
int main(void)
{
    char out[8];
    for (size_t size = 1; size <= 8; size++)
        printf("%s|", text_a(NULL, out, size, "aż\xc5"));
    printf("\n");
    return 0;
}
""")
        self.compile(self.made.name, "-o", "run", "main.c")
        run = subprocess.run([str(self.root / "run")], capture_output=True)
        # "ż" is c5 bc, and the last c5 is a broken character on its own.
        self.assertEqual(run.stdout, b"|a|a|a\xc5\xbc|" + b"a\xc5\xbc\xc5|" * 4 + b"\n")

    def test_only_what_is_used(self):
        self.works({"en.json": {"a": "A"}}, "plain")
        self.works({"en.json": {"a": "{{s}}"}}, "words")
        self.works({"en.json": {"a_one": "One", "a_other": "Many"}}, "plural")
        for folder in ("plain", "words", "plural"):
            self.compile(folder, "-c", "-o", f"{folder}.o")
        plain = (self.root / "out" / "plain" / "text.c").read_text()
        self.assertNotIn("fill", plain)
        self.assertNotIn("number", (self.root / "out" / "words" / "text.c").read_text())
        self.assertNotIn("TEXT_COUNT", (self.root / "out" / "plural" / "text.h").read_text())


if __name__ == "__main__":
    unittest.main(verbosity=0)
