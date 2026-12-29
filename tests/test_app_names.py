"""No two apps may share a public name: a host program links them all together
(targets/s3/build.sh --apps). This reads the sources, so it shows a clash without that build.
Names that come in through an #include of another source are not seen."""

import re
import sys
import unittest
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "targets/s3/boot/catalog"), str(ROOT / "tools/apps")]
from bind import CLASHES  # noqa: E402
from build import own_component  # noqa: E402

ASIDE = re.compile(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'', re.S)
START = r"^(?![^\n(]*\bstatic\b)(?!(?:extern|typedef)\b)[A-Za-z_][\w \t*]*?[ \t*]"
FUNCTION = re.compile(START + r"(\w+)\((?:[^;{}()]|\([^()]*\))*\)\s*\{", re.M)
DATA = re.compile(START + r"(\w+)(?:\[[^\]\n]*\])*\s*(?:=|;)", re.M)


def public(text):
    """The names that a source defines for the linker."""
    text = ASIDE.sub(" ", text)
    return set(FUNCTION.findall(text)) | set(DATA.findall(text))


def sources(app):
    own = own_component(app, ROOT)
    return [s for s in sorted(app.glob("*.c")) if s.name != "test.c"] + (sorted(own.glob("src/*.c")) if own else [])


class AppNames(unittest.TestCase):
    def test_reads_c(self):
        self.assertEqual(public("static int a(void)\n{\n    int b = 1;\n}\nint c(void);\nextern int d;\n"
                                "const char *e(int (*f)(void),\n              int g)\n{\n}\n"
                                "/* int h(void) { */\nint i[2] = {1};\nstatic int j;\nint k;\n"), {"e", "i", "k"})

    def test_one_owner(self):
        owners = defaultdict(set)
        for manifest in sorted((ROOT / "apps").glob("*/app.json")):
            app = manifest.parent
            for source in sources(app):
                for name in public(source.read_text()):
                    owners[name].add(app.name)
        # bind.py gives these names their app's in front before they meet.
        twice = {name: sorted(apps) for name, apps in owners.items()
                 if sum(name not in CLASHES.get(app, ()) for app in apps) > 1}
        self.assertEqual(twice, {}, "rename them, or list them in CLASHES of targets/s3/boot/catalog/bind.py")
        self.assertIn("files", owners["picture_step"])


if __name__ == "__main__":
    unittest.main()
