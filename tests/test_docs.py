#!/usr/bin/env python3
"""Checks that the documentation says what the code does.

    python3 tests/test_docs.py [object files of the stage and gfx]

`make test` passes the object files, and with them the steps of docs/first-app.md run on the stage
and are compared with the pictures in docs/first-app/pictures. Without them that part is skipped.
The packages are built only where Xtensa GCC is on PATH. What was skipped is printed.

How a page is read:

- `## name` with the name of a function, type or constant of the SDK is an entry of the reference.
  The first C block below it is the declaration and has to be the one in the header.
- `c type` marks a type or constants copied from a header, without the comments.
- Any other C block is an example and has to compile without a warning. One with an os_app_t is a
  whole file. One with a function is put at the top of a file. The rest goes into a function that has
  the arguments of all an app's functions: app, s, key and now. A comment `<!-- frame ... -->` on
  the page declares what its examples use. A whole file also runs on the stage. `json text/en.json`
  is a text file next to it, and `json app.json` the app's own, for its package and its hosts.
- `c test tally` is a test of docs/first-app.
- `sh check` marks commands that run here. The `text` block after it is what they print, where
  `…` stands for anything.
- `NAME` (123) and the rows `| `NAME` | 123 |` are compared with the constant.
"""

import contextlib
import importlib.util
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DOCS = ROOT / "docs"
REFERENCE = DOCS / "reference"
FIRST = DOCS / "first-app"
OBJECTS = []
SKIPPED = []

HEADERS = [ROOT / "sdk/include/sumios.h", *sorted((ROOT / "sdk/include/sumios").glob("*.h")),
           *(ROOT / "components/gfx/include/gfx" / f"{name}.h"
             for name in ("types", "color", "surface", "shape", "path", "text", "number"))]
CC = os.environ.get("CC", "cc").split()
INCLUDE = [f"-I{ROOT / folder}" for folder in
           ("components/gfx/include", "components/player/include", "sdk/include", "tools", "tests")]
FLAGS = ["-std=c17", "-D_DEFAULT_SOURCE", "-Wall", "-Wextra", "-Werror", *INCLUDE]
SAN = ["-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=undefined"]

# Pages about writing apps, whose C is for an app. The C of the others belongs to the firmware.
APP_PAGES = [DOCS / "README.md", DOCS / "first-app.md", *sorted(REFERENCE.glob("*.md")),
             *sorted((DOCS / "guides").glob("*.md"))]
# Pages whose links are checked.
PAGES = [ROOT / "README.md", ROOT / "CONTRIBUTING.md", ROOT / "SECURITY.md",
         ROOT / "apps/README.md", *sorted(DOCS.rglob("*.md"))]


def flat(code):
    """C without comments, line breaks and doubled spaces."""
    code = re.sub(r"/\*.*?\*/", " ", code, flags=re.S)
    code = re.sub(r"\s+", " ", code).strip()
    return re.sub(r"\s*([(){},;*=])\s*", r"\1", code)


class Block:
    def __init__(self, page, line, info, text, heading):
        self.page, self.line, self.info, self.text = page, line, info.split(), text
        self.heading = heading

    @property
    def at(self):
        return f"{self.page.relative_to(ROOT)}:{self.line}"


class Page:
    def __init__(self, path):
        self.path, self.blocks, self.headings, self.prose = path, [], [], []
        text = path.read_text(encoding="utf-8")
        self.frames = re.findall(r"<!-- frame\n(.*?)-->", text, re.S)
        block, fence, heading = None, None, None
        for number, line in enumerate(text.split("\n"), 1):
            mark = re.match(r"\s*(`{3,})(.*)$", line)
            if fence:
                if mark and len(mark.group(1)) >= len(fence) and not mark.group(2).strip():
                    fence = None
                else:
                    block.text += line + "\n"
            elif mark:
                fence = mark.group(1)
                block = Block(path, number + 1, mark.group(2), "", heading)
                self.blocks.append(block)
            else:
                found = re.match(r"(#+) (.*)$", line)
                if found:
                    heading = found.group(2).strip()
                    self.headings.append(heading)
                self.prose.append((number, line))

    def anchors(self):
        """The anchors GitHub makes from the headings."""
        seen, out = {}, set()
        for heading in self.headings:
            text = re.sub(r"\[([^\]]*)\]\([^)]*\)", r"\1", heading)
            name = re.sub(r"[^\w\- ]", "", text.lower()).replace(" ", "-")
            n = seen.get(name, 0)
            seen[name] = n + 1
            out.add(f"{name}-{n}" if n else name)
        for _, line in self.prose:
            out.update(re.findall(r'<a (?:id|name)="([^"]+)"', line))
        return out


def pages(paths):
    return [Page(path) for path in paths if path.exists()]


HEADER_TEXT = "\n".join(path.read_text(encoding="utf-8") for path in HEADERS)
EXPORTS = [name for name in re.findall(r"^EXPORT\((\w+)\)", (ROOT / "sdk/exports.h").read_text(),
                                       re.M) if name.startswith(("os_", "gfx_"))]


def declarations():
    """name -> declaration, for every function in the headers. Inline ones end before the body."""
    code = re.sub(r"/\*.*?\*/", " ", HEADER_TEXT, flags=re.S)
    code = re.sub(r"^\s*#.*$", "", code, flags=re.M)
    found = {}
    for match in re.finditer(r"(?:^|(?<=[;}\n]))\s*((?:static inline )?[a-z][\w ]*[ *]+"
                             r"((?:os|gfx)_\w+)\([^;{}]*\))\s*[;{]", code):
        found[match.group(2)] = flat(match.group(1))
    return found


FUNCTIONS = declarations()


def compile_c(source, extra=(), out=None, link=()):
    """The compiler's complaints, or None."""
    args = [*CC, *FLAGS, *extra, "-x", "c", "-", *(["-x", "none", *link] if link else []),
            *(["-o", str(out)] if out else ["-fsyntax-only"])]
    done = subprocess.run(args, input=source, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                          universal_newlines=True, cwd=str(ROOT))
    return done.stdout or "failed" if done.returncode else None


FRAME = """#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sumios.h"
"""


class Reference(unittest.TestCase):
    """Every function has one entry with the declaration of the header."""

    def test_the_headers_are_understood(self):
        self.assertEqual((sum(n.startswith("os_") for n in EXPORTS),
                          sum(n.startswith("gfx_") for n in EXPORTS)), (70, 23))
        self.assertEqual([name for name in EXPORTS if name not in FUNCTIONS], [])

    def test_apps_see_only_what_the_device_has(self):
        """An app that calls anything else would run in the simulator and be no package."""
        seen = subprocess.run([*CC, *FLAGS, "-E", "-P", "-x", "c", "-"], input=FRAME, cwd=str(ROOT),
                              stdout=subprocess.PIPE, universal_newlines=True, check=True).stdout
        names = re.findall(r"\n(?!static|typedef|\s)[^\n;{}]*?\b((?:os|gfx)_\w+)\([^;{}]*\);", seen)
        self.assertGreater(len(names), 80)
        self.assertEqual([name for name in names if name not in EXPORTS], [])

    def test_every_function_has_one_entry(self):
        entries = [h for page in pages(sorted(REFERENCE.glob("*.md"))) for h in page.headings]
        inline = [n for n, code in FUNCTIONS.items() if code.startswith("static inline")]
        for name in EXPORTS + inline:
            with self.subTest(name):
                self.assertEqual(entries.count(name), 1, f"entries of {name} in docs/reference")

    def test_no_entry_is_invented(self):
        for page in pages(sorted(REFERENCE.glob("*.md"))):
            for name in page.headings:
                if re.fullmatch(r"(os|gfx|OS|GFX|SUMIOS)_\w+", name) is None:
                    continue
                with self.subTest(name):
                    self.assertRegex(HEADER_TEXT, rf"\b{name}\b")
                    if name in FUNCTIONS and not FUNCTIONS[name].startswith("static inline"):
                        self.assertIn(name, EXPORTS, f"{name} is declared, but an app cannot call it")

    def test_declarations_are_those_of_the_headers(self):
        for page in pages(sorted(REFERENCE.glob("*.md"))):
            for name in set(page.headings) & set(FUNCTIONS):
                with self.subTest(name):
                    first = next((b for b in page.blocks if b.heading == name and b.info[:1] == ["c"]),
                                 None)
                    self.assertIsNotNone(first, f"{name} has no declaration")
                    self.assertEqual(flat(first.text).rstrip(";"), FUNCTIONS[name], first.at)

    def test_types_are_those_of_the_headers(self):
        known = flat(HEADER_TEXT)
        for page in pages(APP_PAGES):
            for block in page.blocks:
                if block.info == ["c", "type"]:
                    for part in re.split(r"\n\n+", block.text.strip()):
                        with self.subTest(block.at):
                            self.assertIn(flat(part), known)


def declares(page, block):
    return (block.heading in FUNCTIONS and
            block is next(b for b in page.blocks if b.heading == block.heading and
                          b.info[:1] == ["c"]))


class Examples(unittest.TestCase):
    """What the pages show compiles, and the steps of the first app run."""

    def stage(self, folder, files, extra=()):
        """Builds C files with the stage and runs them. The output if they fail."""
        run = Path(folder) / "run"
        wrong = compile_c("", [*SAN, *extra], run, [*map(str, files), *map(str, OBJECTS), "-lm"])
        if wrong:
            return wrong
        done = subprocess.run([str(run)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              universal_newlines=True, cwd=str(ROOT))
        return done.stdout or "failed" if done.returncode else None

    def test_whole_examples_run(self):
        """The apps in the guides are opened, get keys and are closed, and the example test passes."""
        if not OBJECTS:
            SKIPPED.append("the apps of the guides did not run, make test passes the objects")
            return
        ran = 0
        for page in pages(APP_PAGES):
            for block in page.blocks:
                table = re.search(r"const os_app_t (app_\w+) = \{", block.text)
                test = block.info == ["c", "test", "tally"]
                if page.path.name == "first-app.md" or not (test or block.info == ["c"] and table):
                    continue
                with self.subTest(block.at), tempfile.TemporaryDirectory() as folder:
                    app = Path(folder) / "app.c"
                    app.write_text(block.text)
                    if test:
                        files, extra = [app, FIRST / "app.c"], ['-DAPP_FOLDER="docs/first-app"']
                    else:
                        files = [app, ROOT / "tests/data/docs_guide_app.c", *self.texts(page, folder)]
                        extra = [f"-DAPP={table.group(1)}", '-DAPP_FOLDER="docs"', f"-I{folder}"]
                        info = self.info(page, table.group(1)[4:])
                        if "network" in info:
                            network = load(ROOT / "tools/apps/network.py")
                            (Path(folder) / "network.h").write_text(
                                network.c_array(network.pack(info)))
                            extra.append("-DAPP_NETWORK")
                    self.assertIsNone(self.stage(folder, files, extra))
                    ran += 1
                    if not test and shutil.which("xtensa-esp32s3-elf-gcc"):
                        self.package(folder, table.group(1)[4:], self.info(page, table.group(1)[4:]))
                    elif not test:
                        SKIPPED.append("packages of the guides' apps need xtensa-esp32s3-elf-gcc")
        self.assertGreater(ran, 5)

    @staticmethod
    def info(page, name):
        """The app.json on the page, or a small one."""
        found = [b for b in page.blocks if b.info == ["json", "app.json"]]
        return json.loads(found[0].text) if found else {"id": name, "name": name,
                                                        "version": "1.0.0"}

    @staticmethod
    def package(folder, name, info):
        """The package builder takes the app too. It refuses what a computer lets pass."""
        app = Path(folder) / name
        app.mkdir()
        shutil.copy(Path(folder) / "app.c", app)
        if (Path(folder) / "text").exists():
            shutil.copytree(Path(folder) / "text", app / "text")
        (app / "app.json").write_text(json.dumps(info))
        load(ROOT / "tools/apps/build.py").build(app, Path(folder) / "out")

    @staticmethod
    def texts(page, folder):
        """The C made from the text files on the page."""
        found = [b for b in page.blocks if b.info[:1] == ["json"] and b.info[1:] and
                 b.info[1] != "app.json"]
        if not found:
            return []
        (Path(folder) / "text").mkdir()
        for block in found:
            (Path(folder) / block.info[1]).write_text(block.text)
        done = subprocess.run([sys.executable, str(ROOT / "tools/text/make.py"), f"{folder}/text",
                               str(folder)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              universal_newlines=True)
        assert not done.returncode, done.stdout
        return [Path(folder) / "text.c"]

    def test_examples_compile(self):
        for page in pages(APP_PAGES):
            if page.path.name == "first-app.md":
                continue
            source, whole = [FRAME], []
            source += page.frames or ["typedef struct { int count; } state_t;\n"]
            for i, block in enumerate(page.blocks):
                if block.info != ["c"] or declares(page, block):
                    continue
                line = f'#line {block.line} "{page.path.relative_to(ROOT)}"\n'
                if re.search(r"const os_app_t app_\w+ =", block.text):
                    whole.append(line + block.text)
                elif re.search(r"\)\n\{$", block.text, re.M):
                    source.append(line + block.text)
                else:
                    source.append(f"static int64_t example{i}(state_t *a, void *app, "
                                  "gfx_surface_t *s, const os_key_t *key, int64_t now)\n"
                                  f"{{\n{line}{block.text}\n}}\n")
            with tempfile.TemporaryDirectory() as folder:
                self.texts(page, folder)
                for text in ["\n".join(source), *whole]:
                    with self.subTest(str(page.path.relative_to(ROOT))):
                        self.assertIsNone(compile_c(text, [f"-I{folder}", "-Wno-unused",
                                                           "-Wno-unused-parameter",
                                                           "-Wno-return-type"]))

    def steps(self):
        """The file app.c after each C block of docs/first-app.md. A block after the first replaces
        the functions and types it holds, and new ones go in front of the next in the block."""
        page = Page(DOCS / "first-app.md")
        file, out = [], []
        for block in page.blocks:
            if block.info != ["c"]:
                continue
            parts = [p for p in re.split(r"\n\n(?=[^\s}])", block.text.strip("\n"))]
            if not file:
                file = parts
            else:
                names = [self.name(p) for p in parts]
                have = [self.name(p) for p in file]
                for i, (name, part) in enumerate(zip(names, parts)):
                    if name in have:
                        file[have.index(name)] = part
                    else:
                        after = next(n for n in names[i + 1:] if n in have)
                        file.insert(have.index(after), part)
                        have.insert(have.index(after), name)
            out.append((block.at, "\n\n".join(file) + "\n"))
        return out

    @staticmethod
    def name(part):
        part = re.sub(r"/\*.*?\*/\s*", "", part, flags=re.S)
        found = (re.match(r"(?:static |const )*[\w ]+?[ *]+(\w+)\(", part) or
                 re.search(r"^\} (\w+);", part, re.M) or re.match(r"enum \{ (\w+)", part) or
                 re.match(r"(#include)", part) or re.match(r"const os_app_t (\w+)", part))
        assert found, f"what is this? {part}"
        return found.group(1)

    def test_first_app(self):
        steps = self.steps()
        self.assertEqual(steps[-1][1], (FIRST / "app.c").read_text(),
                         "docs/first-app/app.c is the file after the last step")
        page = Page(DOCS / "first-app.md")
        for kind, name in (("json", "app.json"), ("svg", "icon.svg")):
            block = next(b for b in page.blocks if b.info == [kind])
            self.assertEqual(block.text, (FIRST / name).read_text(), block.at)
        if not OBJECTS:
            SKIPPED.append("the steps of the first app did not run, make test passes the objects")
            for at, source in steps:
                self.assertIsNone(compile_c(source), at)
            return
        with tempfile.TemporaryDirectory() as folder:
            stage = [str(p) for p in OBJECTS]
            for number, (at, source) in enumerate(steps, 1):
                with self.subTest(at):
                    path, run = Path(folder) / "app.c", Path(folder) / f"step{number}"
                    path.write_text(source)
                    driver = (ROOT / "tests/data/docs_first_app.c").read_text()
                    self.assertIsNone(compile_c(driver, [*SAN, f"-DSTEP={number}",
                                                         '-DAPP_FOLDER="docs/first-app"'],
                                                run, [str(path), *stage, "-lm"]))
                    done = subprocess.run([str(run)], stdout=subprocess.PIPE, cwd=str(ROOT),
                                          stderr=subprocess.STDOUT, universal_newlines=True)
                    self.assertEqual(done.returncode, 0, done.stdout)


def load(path):
    spec = importlib.util.spec_from_file_location(path.stem, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def matches(want, got):
    parts = [re.escape(p) for p in re.sub(r"\s+", " ", want).strip().split("…")]
    return re.search(".*".join(parts), re.sub(r"\s+", " ", got)) is not None


class Commands(unittest.TestCase):
    def test_marked_commands(self):
        """`../tally` is a copy of docs/first-app, and packages go to a folder of their own."""
        for page in pages(APP_PAGES):
            for block, after in zip(page.blocks, page.blocks[1:] + [None]):
                if block.info[:2] != ["sh", "check"]:
                    continue
                if "gcc" in block.info and not shutil.which("xtensa-esp32s3-elf-gcc"):
                    SKIPPED.append(f"{block.at} needs xtensa-esp32s3-elf-gcc")
                    continue
                with self.subTest(block.at), tempfile.TemporaryDirectory() as folder:
                    shutil.copytree(FIRST, Path(folder) / "tally")
                    command = block.text.replace("../tally", f"{folder}/tally")
                    command = re.sub(r"(tools/apps/build\.py)", rf"\1 --out {folder}/out", command)
                    done = subprocess.run(["sh", "-c", command], stdout=subprocess.PIPE,
                                          stderr=subprocess.STDOUT, universal_newlines=True,
                                          cwd=str(ROOT))
                    self.assertTrue(after and after.info == ["text"], "no output to compare")
                    self.assertTrue(matches(after.text, done.stdout),
                                    f"want:\n{after.text}\ngot:\n{done.stdout}")


class BuildErrors(unittest.TestCase):
    """docs/reference/build-errors.md quotes the messages of the tools."""

    PAGE = REFERENCE / "build-errors.md"

    def quoted(self):
        return [h.strip("`") for h in Page(self.PAGE).headings if h.startswith("`")]

    def test_quoted_messages_exist(self):
        files = [*(ROOT / "tools/apps").glob("*.py"), ROOT / "tools/text/make.py",
                 ROOT / "tools/icons/pack.py", ROOT / "tools/sim/sim.mjs", ROOT / "sdk/app.ld",
                 ROOT / "tools/stage/stage.c", ROOT / "tools/stage/card.c",
                 ROOT / "tools/stage/play.c"]
        text = "\n".join(path.read_text(encoding="utf-8") for path in files)
        text = re.sub(r""""\s*\n\s*f?"|"\s*\n\s*'|'\s*\n\s*f?\"""", "", text)
        text += "\n" + "".join(f"{what} failed:" for what in re.findall(r'f?"([^"]+)"\)', text))
        for message in self.quoted():
            for part in message.split("…"):
                part = part.strip(" ")
                with self.subTest(message):
                    self.assertIn(part, text)

    def refusal(self, change, needs_gcc=False):
        build = load(ROOT / "tools/apps/build.py")
        with tempfile.TemporaryDirectory() as folder:
            app = Path(folder) / "tally"
            shutil.copytree(FIRST, app)
            info = json.loads((app / "app.json").read_text())
            raw = change(app, info)
            if raw is None:
                raw = json.dumps(info)
            if raw:
                (app / "app.json").write_text(raw)
            with contextlib.redirect_stderr(io.StringIO()):
                with self.assertRaises(build.Refused) as refused:
                    build.build(app, Path(folder) / "out")
        return str(refused.exception)

    def documented(self, message):
        self.assertTrue(any(matches(q, message) for q in self.quoted()),
                        f"docs/reference/build-errors.md does not have: {message}")

    def test_refusals_before_the_compiler(self):
        def put(**keys):
            return lambda app, info: info.update(keys)
        for change in (put(id="Tally!"), put(version="1.0.0-with-a-tail"), put(group="tools"),
                       put(names={"polish": "Licznik"}), put(name=""), put(names={"ja": "数"}),
                       put(cover="none.png"), put(version=1), put(names=["pl"]), put(icon="no.svg"),
                       put(network={"hosts": ["https://a.example"]}), put(network={}),
                       lambda app, info: info.pop("version") and None,
                       lambda app, info: (app / "app.json").unlink() or "",
                       lambda app, info: '{\n  "id": "tally"\n  "name": "Tally"\n}',
                       lambda app, info: "[]"):
            message = self.refusal(change)
            with self.subTest(message):
                self.documented(message)

    def test_refusals_of_icons(self):
        def draw(*paths):
            def change(app, info):
                svg = "".join(f'<path d="{d}"/>' for d in paths)
                (app / "icon.svg").write_text(f"<svg>{svg}</svg>")
            return change
        for change, says in ((draw(), "0 paths"), (draw("M1 1L2 2Z", "M1 1L2 2Z"), "2 paths"),
                             (draw("m10 10l50 0l0 50z"), "uses l m z"),
                             (draw("M10 10C1 2 3 4 5 6Z"), "uses C"), (draw("M10 10H50Z"), "uses H"),
                             (draw("M10.5 10L50 10Z"), "fractions"), (draw("M10 10L256 10Z"), "256"),
                             (draw("M10-5L50 10Z"), "-5"), (draw(""), "is empty"),
                             (draw("M10 10Z"), "is empty"), (draw("M10 10L50Z"), "cannot be read"),
                             (draw("L10 10Z"), "cannot be read")):
            message = self.refusal(change)
            with self.subTest(message):
                self.assertIn(says, message)
                self.documented(message)

    def test_missing_compiler(self):
        done = subprocess.run([sys.executable, str(ROOT / "tools/apps/build.py"), str(FIRST)],
                              env={**os.environ, "PATH": "/usr/bin:/bin"}, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, universal_newlines=True)
        self.assertEqual(done.returncode, 1)
        self.assertEqual(done.stdout.count("\n"), 1, done.stdout)
        self.documented(done.stdout)

    def test_refusals_of_the_code(self):
        if not shutil.which("xtensa-esp32s3-elf-gcc"):
            SKIPPED.append("the refusals of compiled code need xtensa-esp32s3-elf-gcc")
            return

        def swap(old, new):
            def change(app, info):
                text = (app / "app.c").read_text()
                self.assertIn(old, text)
                (app / "app.c").write_text(text.replace(old, new))
            return change
        table = "const os_app_t app_tally = {"
        for change in (swap("(void)now;\n    os_load", "(void)now;\n    malloc(3);\n    os_load"),
                       swap("#include <stdio.h>", "#include <stdio.h>\nint changes;"),
                       swap("app_tally", "app_other"), swap("const os_app_t app_tally", "const os_app_t tally"),
                       swap(table + "SUMIOS_API", table + "3"),
                       swap("sizeof(tally_t), open", "64 * 1024, open"),
                       swap("snprintf(text", "int unused; snprintf(text"),
                       swap("    snprintf(text, sizeof text, \"%d\", t->count);",
                            "    static const char big[300000] = {1};\n"
                            "    snprintf(text, sizeof text, \"%d\", big[t->count]);")):
            message = self.refusal(change)
            with self.subTest(message[:80]):
                self.documented(message)


class Facts(unittest.TestCase):
    def test_constants(self):
        """Numbers next to the name of a constant."""
        found = []
        for page in pages(APP_PAGES):
            for number, line in page.prose:
                for name, value in (re.findall(r"`([A-Z][A-Z0-9_]+)` \((-?[\d,]+)\)", line) +
                                    re.findall(r"^\| `([A-Z][A-Z0-9_]+)` \| (-?[\d,]+) \|", line)):
                    found.append((name, int(value.replace(",", "")),
                                  f"{page.path.relative_to(ROOT)}:{number}"))
        self.assertGreater(len(found), 20)
        self.assertIsNone(compile_c(FRAME + "".join(
            f'_Static_assert({name} == {value}, "{name} is not {value}, {at}");\n'
            for name, value, at in found)))

    def test_limits_without_a_constant(self):
        """| what | number | [file](path) <!-- source text ; rest --> |: the text is in the file, and
        the number in it, with the rest behind it, gives the number of the table."""
        rows = []
        for number, line in Page(REFERENCE / "limits.md").prose:
            rows += [(*row, number) for row in re.findall(
                r"\| ([\d,]+)[^|]*\| \[[^\]]*\]\(\.\./\.\./([^)]+)\) <!-- (.*?) -->", line)]
        self.assertGreater(len(rows), 8)
        for value, file, code, number in rows:
            with self.subTest(f"docs/reference/limits.md:{number}"):
                code, _, rest = code.partition(" ; ")
                self.assertIn(code, (ROOT / file).read_text(encoding="utf-8"))
                sum_of = re.search(r"\d+(?: \* \d+)*", code.partition(" ")[2]).group(0)
                self.assertEqual(eval(f"({sum_of}) {rest}"), int(value.replace(",", "")), code)

    def test_c_library(self):
        """docs/reference/c-library.md has exactly what the package builder links."""
        rom = (ROOT / "tools/apps/rom.py").read_text()
        libc = re.findall(r'"(\w+)":', rom[rom.index("LIBC = {"):rom.index("}", rom.index("LIBC = {"))])
        table = [n for n in re.findall(r"^EXPORT\((\w+)\)", (ROOT / "sdk/exports.h").read_text(), re.M)
                 if not n.startswith(("os_", "gfx_"))]
        own = re.findall(r"^[a-z][\w ]*[ *](\w+)\(", (ROOT / "sdk/libc.c").read_text(), re.M)
        listed = [name for _, line in Page(REFERENCE / "c-library.md").prose
                  if re.match(r"\| `\w+\.h` \|", line) for name in re.findall(r"`(\w+)`", line)]
        self.assertEqual(sorted(listed), sorted(libc + table + own))


class Links(unittest.TestCase):
    def test_links(self):
        cache = {}
        for page in pages(PAGES):
            for number, line in page.prose:
                line = re.sub(r"`[^`]*`", "", line)
                targets = re.findall(r"\]\(([^)\s]+)\)", line) + re.findall(r'(?:src|srcset|href)="([^"]+)"', line)
                for target in targets:
                    if re.match(r"[a-z]+:|(\.\./)+(releases|issues)$", target):
                        continue
                    path, _, anchor = target.partition("#")
                    file = (page.path.parent / path).resolve() if path else page.path
                    at = f"{page.path.relative_to(ROOT)}:{number}: {target}"
                    with self.subTest(at):
                        self.assertTrue(file.exists(), at)
                        if anchor and file.suffix == ".md":
                            if file not in cache:
                                cache[file] = Page(file).anchors()
                            self.assertIn(anchor, cache[file], at)

    def test_every_page_is_reachable(self):
        """From docs/README.md, or nobody finds it."""
        seen, todo = set(), [DOCS / "README.md"]
        while todo:
            path = todo.pop()
            if path in seen or not path.exists():
                continue
            seen.add(path)
            for _, line in Page(path).prose:
                for target in re.findall(r"\]\(([^)\s#]+\.md)", line):
                    if not re.match(r"[a-z]+:", target):
                        todo.append((path.parent / target).resolve())
        self.assertEqual([str(p.relative_to(ROOT)) for p in sorted(DOCS.rglob("*.md"))
                          if p not in seen], [])


if __name__ == "__main__":
    OBJECTS = [Path(a).resolve() for a in sys.argv[1:] if a.endswith((".o", ".c"))]
    result = unittest.main(argv=[sys.argv[0], *(a for a in sys.argv[1:] if not a.endswith((".o", ".c")))],
                           exit=False, verbosity=0).result
    for what in sorted(set(SKIPPED)):
        print(f"skipped: {what}")
    sys.exit(not result.wasSuccessful())
