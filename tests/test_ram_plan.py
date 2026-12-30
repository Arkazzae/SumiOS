"""The RAM planner, on made-up chips. Layouts are judged by rules written here again, not by the tool's."""
import contextlib
import fnmatch
import io
import itertools
import json
import os
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools/ram/plan.py"
sys.path.insert(0, str(TOOL.parent))
import plan

BASE = 0x1000


def span(name, start, size, use=("data", "dma")):
    return {"name": name, "start": f"0x{start:X}", "end": f"0x{start + size:X}", "use": list(use),
            "note": ""}


def hole(name, start, size):
    return {"name": name, "start": f"0x{start:X}", "end": f"0x{start + size:X}", "note": ""}


def buf(name, size, when=("always",), align=1, **more):
    return {"name": name, "owner": "x.c", "size": size, "align": align, "when": list(when), "dma": False,
            "symbols": [], "why": "made up", **more}


def case(buffers, ranges=None, holes=(), flags="a b c", one_of=(), never=(), needs=None):
    return {"chip.json": {"ranges": ranges or [span("ram", BASE, 1000)], "holes": list(holes)},
            "modes.json": {"flags": {f: f for f in flags.split()}, "one-of": [list(g) for g in one_of],
                           "never": [list(g) for g in never], "needs": needs or {}},
            "buffers.json": {"buffers": buffers}}


def modes_of(files):
    """Every subset of the flags that the rules allow, the slow and obvious way."""
    rules = files["modes.json"]
    flags = list(rules["flags"])
    for count in range(len(flags) + 1):
        for on in map(set, itertools.combinations(flags, count)):
            if (all(len(on & set(g)) == 1 for g in rules["one-of"])
                    and not any(set(n) <= on for n in rules["never"])
                    and all(set(wanted) <= on for f, wanted in rules["needs"].items() if f in on)):
                yield on


def alive(buffer, mode):
    return buffer["when"] == ["always"] or bool(set(buffer["when"]) & mode)


def together(files):
    """Pairs of names that some allowed mode has alive at once."""
    modes = list(modes_of(files))
    return {(a["name"], b["name"]) for a, b in itertools.permutations(files["buffers.json"]["buffers"], 2)
            if any(alive(a, m) and alive(b, m) for m in modes)}


def bytes_for(files, buffer):
    """The addresses a buffer may use, as a set."""
    use = buffer.get("use", "data")
    usable = set()
    for r in files["chip.json"]["ranges"]:
        if use in r["use"] and (not buffer["dma"] or "dma" in r["use"]):
            usable.update(range(int(r["start"], 16), int(r["end"], 16)))
    for h in files["chip.json"]["holes"]:
        usable.difference_update(range(int(h["start"], 16), int(h["end"], 16)))
    return usable


def block_of(files, buffer):
    """Runs of usable bytes. A run ends where the use of the ranges changes, and at a hole."""
    kind = {}
    for r in files["chip.json"]["ranges"]:
        for at in range(int(r["start"], 16), int(r["end"], 16)):
            kind[at] = frozenset(r["use"])
    usable, blocks = bytes_for(files, buffer), []
    for at in sorted(usable):
        if blocks and blocks[-1][-1] == at - 1 and kind[at] == kind[at - 1]:
            blocks[-1].append(at)
        else:
            blocks.append([at])
    return [set(b) for b in blocks]


def rows_in(header):
    text = header.split("#define RAM_PLAN_BUFFERS(X)")[1].split("\n\n")[0]
    return [(int(at, 16), int(size)) for at, size in re.findall(r"X\((\w+)u, (\d+)u\)", text)]


def ranges_in(header):
    text = header.split("#define RAM_DATA_RANGES(X)")[1].split("\n\n")[0]
    return [(int(low, 16), int(high, 16)) for low, high in re.findall(r"X\((\w+)u, (\w+)u\)", text)]


class Base(unittest.TestCase):
    def folder(self, files):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        out = Path(work.name)
        for name, value in files.items():
            (out / name).write_text(value if isinstance(value, str) else json.dumps(value))
        return out

    def run_tool(self, files, *argv):
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            code = plan.main(list(argv), self.folder(files))
        return code, out.getvalue(), err.getvalue()

    def layout(self, files):
        """Plan it and hold the result against the rules written in this file."""
        model = plan.load(self.folder(files))
        placed = plan.place(model)
        self.assertEqual(plan.check(model, placed), [])
        pairs = together(files)
        entries = {b["name"]: b for b in files["buffers.json"]["buffers"]}
        where = {n: set(range(at, at + size)) for n, (at, size) in placed.items()}
        self.assertEqual(set(where), set(entries))
        for name, b in entries.items():
            at, size = placed[name]
            self.assertEqual(at % b["align"], 0, name)
            self.assertTrue(size >= b["size"] if b.get("grow") else size == b["size"], name)
            self.assertTrue(any(where[name] <= k for k in block_of(files, b)), f"{name} is outside")
            if "at" in b:
                self.assertEqual(at, int(b["at"], 16))
        for a, b in pairs:
            self.assertFalse(where[a] & where[b], f"{a} overlaps {b}")
        for a, b in itertools.combinations([n for n in entries if entries[n]["symbols"]], 2):
            self.assertFalse(where[a] & where[b], f"the section {a} overlaps the section {b}")
        return placed


class Modes(Base):
    def test_rules_together(self):
        files = case([buf("x", 1)], flags="s g m j k", one_of=[("s", "g")], never=[("g", "m"), ("g", "j")],
                     needs={"k": ["j"]})
        model = plan.load(self.folder(files))
        self.assertEqual(sorted(model.modes), sorted(tuple(sorted(m)) for m in modes_of(files)))
        self.assertEqual(len(model.modes), 7)

    def test_random_rules(self):
        rng = random.Random(5)
        flags = "a b c d e"
        for _ in range(100):
            pick = lambda: rng.sample(flags.split(), 2)
            files = case([buf("x", 1)], flags=flags, one_of=[pick()], never=[pick()],
                         needs={rng.choice(flags.split()): [rng.choice(flags.split())]})
            expected = sorted(tuple(sorted(m)) for m in modes_of(files))
            code, _, _ = self.run_tool(files)
            self.assertEqual(code, 0 if expected else 2)
            if expected:
                self.assertEqual(sorted(plan.load(self.folder(files)).modes), expected)

    def test_too_many(self):
        flags = " ".join(f"f{i}" for i in range(13))
        code, _, err = self.run_tool(case([buf("x", 1)], flags=flags))
        self.assertEqual(code, 2)
        self.assertIn("more than 4096", err)
        self.assertEqual(self.run_tool(case([buf("x", 1)], flags=flags[:-4]))[0], 0)


class Placing(Base):
    def test_sharing_follows_modes_not_flag_lists(self):
        apart = case([buf("x", 600, ["a"]), buf("y", 600, ["b"])], never=[("a", "b")])
        placed = self.layout(apart)
        self.assertEqual(placed["x"][0], placed["y"][0])
        # Different flags, and still alive together.
        code, _, err = self.run_tool(case([buf("x", 600, ["a"]), buf("y", 600, ["b"])]))
        self.assertEqual(code, 1)
        self.assertIn("200 bytes missing", err)

    def test_never_frees_memory(self):
        files = case([buf("game", 900, ["a"]), buf("track", 500, ["b"]), buf("job", 400, ["c"])],
                     never=[("a", "b"), ("a", "c")])
        self.layout(files)

    def test_end_of_range(self):
        self.assertEqual(self.layout(case([buf("x", 1000)]))["x"], (BASE, 1000))
        code, _, err = self.run_tool(case([buf("x", 1001)]))
        self.assertEqual(code, 1)
        self.assertIn("1 bytes missing", err)
        two = case([buf("x", 500, ["a"]), buf("y", 500)])
        self.layout(two)
        self.assertEqual(self.layout(case([buf("g", 1, grow=True)]))["g"], (BASE, 1000))

    def test_alignment(self):
        files = case([buf("a", 10), buf("b", 100, align=256), buf("c", 30, align=64)],
                     ranges=[span("ram", BASE + 8, 600)])
        self.layout(files)

    def test_hole(self):
        files = case([buf("x", 400), buf("y", 400)], holes=[hole("word", BASE + 480, 16)])
        placed = self.layout(files)
        self.assertEqual(sorted(at for at, _ in placed.values()), [BASE, BASE + 496])
        self.assertEqual(self.run_tool(case([buf("x", 600)], holes=[hole("word", BASE + 480, 16)]))[0], 1)

    def test_touching_ranges(self):
        same = [span("low", BASE, 100), span("main", BASE + 100, 100)]
        self.assertEqual(self.layout(case([buf("x", 150)], ranges=same))["x"], (BASE, 150))
        other = [span("low", BASE, 100), span("main", BASE + 100, 100, use=["data"])]
        self.assertEqual(self.run_tool(case([buf("x", 150)], ranges=other))[0], 1)

    def test_dma_and_code(self):
        ranges = [span("irom", BASE, 100, use=["code"]), span("plain", BASE + 200, 100, use=["data"]),
                  span("fast", BASE + 400, 100, use=["data", "dma", "code"])]
        files = case([buf("run", 100, use="code"), buf("wire", 100, dma=True), buf("other", 100)],
                     ranges=ranges)
        placed = self.layout(files)
        self.assertEqual([placed[n][0] - BASE for n in ("run", "wire", "other")], [0, 400, 200])

    def test_fixed_stays(self):
        files = case([buf("pin", 100, at=f"0x{BASE + 450:X}"), buf("x", 450), buf("y", 450)])
        self.assertEqual(self.layout(files)["pin"][0], BASE + 450)

    def test_code_in_ordinary_ram(self):
        ranges = [span("irom", 0x40374000, 0x4000, use=["code"]),
                  span("low", 0x3FC88000, 0x8000, use=["data", "dma", "code"]),
                  span("high", 0x3FCF0000, 0x8000, use=["data", "dma"])]
        files = case([buf("early", 0x4000, use="code", align=16),
                      buf("late", 0x1000, use="code", at="0x3FC8F000"), buf("data", 16, at="0x3FCF0000")],
                     ranges=ranges)
        out = self.folder({})
        self.assertEqual(self.run_tool(files, "--write", str(out))[0], 0)
        ld, header = (out / "ram_plan.ld").read_text(), (out / "ram_plan.h").read_text()
        self.assertEqual([line.strip() for line in ld.splitlines()[1:]],
                         ["SECTIONS {", "ram_data = 0x3FCF0000;", "ram_data_end = 0x3FCF0010;",
                          "iram_early = 0x40374000;", "ram_late = 0x3FC8F000;", "ram_late_end = 0x3FC90000;",
                          "iram_late = 0x4037F000;", "}"])
        self.assertIn("unsigned char iram_late[RAM_LATE_SIZE];", header)
        self.assertNotIn("ram_early[", header.replace("iram_early[", ""))
        twice = ranges + [span("alias", 0x40378000, 0x100, use=["code"])]
        code, _, err = self.run_tool(case([buf("x", 1)], ranges=twice))
        self.assertEqual(code, 2)
        self.assertIn("same memory", err)

    def test_refusal_message(self):
        files = case([buf(f"b{i}", 100 + i * 40, ["a"]) for i in range(7)])
        code, _, err = self.run_tool(files)
        self.assertEqual(code, 1)
        for part in ("mode a: 120 bytes missing for b", '"at" can fix',
                     "largest living buffers: b6 340, b5 300, b4 260, b3 220, b2 180\n"):
            self.assertIn(part, err)

    def test_needs_both_repairs(self):
        """Fits only if what failed is tried first, and only from the top of the ranges."""
        files = case([buf("x", 5, ["c"], 4), buf("y", 2, ["b"], 4), buf("z", 5, ["c"])],
                     ranges=[span("one", BASE, 6), span("two", BASE + 16, 8)])
        self.layout(files)


class Sections(Base):
    """Two buffers with symbols are linker sections, which may not overlap in any mode."""
    @staticmethod
    def pair(size, x=("x.o:.bss",), y=("y.o:.bss",), **more):
        return case([buf("x", size, ["a"], symbols=list(x), **more), buf("y", size, ["b"], symbols=list(y), **more)],
                    never=[("a", "b")])

    def test_placement_keeps_them_apart(self):
        placed = self.layout(self.pair(400))
        self.assertNotEqual(placed["x"][0], placed["y"][0])
        code, _, err = self.run_tool(self.pair(600))
        self.assertEqual(code, 1)
        self.assertIn("200 bytes missing", err)
        # With one section or none they share as before.
        for files in (self.pair(600, y=()), self.pair(600, x=(), y=())):
            placed = self.layout(files)
            self.assertEqual(placed["x"], placed["y"])

    def test_fixed_places(self):
        files = self.pair(64, at="0x1000")
        code, out, err = self.run_tool(files)
        self.assertEqual((code, out), (2, ""))
        self.assertEqual(err, "buffers.json: y: its fixed place overlaps x, and two linker sections cannot overlap\n")
        files["buffers.json"]["buffers"][1]["at"] = "0x1040"
        self.assertEqual(self.run_tool(files)[0], 0)
        self.assertEqual(self.run_tool(self.pair(64, y=(), at="0x1000"))[0], 0)

    def test_checker_finds_them(self):
        model = plan.load(self.folder(self.pair(100)))
        self.assertEqual(plan.check(model, {"x": (BASE, 100), "y": (BASE + 100, 100)}), [])
        for at in (BASE, BASE + 99):
            self.assertEqual(plan.check(model, {"x": (BASE, 100), "y": (at, 100)}),
                             ["y: its section overlaps the section of x"])
        model = plan.load(self.folder(self.pair(100, y=())))
        self.assertEqual(plan.check(model, {"x": (BASE, 100), "y": (BASE, 100)}), [])


class Tightest(Base):
    """A buffer goes into the smallest free stretch that holds it, so that the largest stays whole."""
    @staticmethod
    def files(*more, others=(0x2000,)):
        # The range with fewer uses is the first choice from below and from above.
        ranges = [span("big", BASE, 300, use=["data"])] + [span(f"small{at:x}", at, 100) for at in others]
        return case([buf("x", 100), *more], ranges=ranges)

    def test_leaves_more_to_grow(self):
        files = self.files(buf("arena", 1, grow=True))
        model = plan.load(self.folder(files))
        segments = plan.segments_of(model.ranges, model.holes)
        order = [b for b in model.buffers if not b.grow]
        got = {fit: plan.fill(model.buffers, segments, order, fit)[0]["arena"][1]
               for fit in ("lowest", "highest", "tightest")}
        self.assertEqual(got, {"lowest": 200, "highest": 200, "tightest": 300})
        self.assertEqual(self.layout(files), {"arena": (BASE, 300), "x": (0x2000, 100)})

    def test_lowest_of_equal_stretches(self):
        files = self.files(buf("arena", 1, grow=True), others=(0x2000, 0x3000))
        self.assertEqual(self.layout(files)["x"], (0x2000, 100))

    def test_only_when_it_gives_more(self):
        self.assertEqual(self.layout(self.files())["x"], (BASE, 100))

    def test_comes_after_the_other_ways(self):
        """What the older ways can plan alone stays as it was, so no order tries this one between them."""
        asked, fill = [], plan.fill
        self.addCleanup(setattr, plan, "fill", fill)
        plan.fill = lambda *args: (asked.append(args[3]), fill(*args))[1]
        self.assertEqual(self.run_tool(case([buf("x", 600), buf("y", 600)]))[0], 1)
        self.assertEqual([fit for fit, _ in itertools.groupby(asked)],
                         ["lowest", "highest", "lowest", "highest", "tightest"])


class Grow(Base):
    def test_takes_what_is_left(self):
        files = case([buf("arena", 100, ["a"], grow=True), buf("keep", 100), buf("more", 50),
                      buf("off", 700, ["b"])], never=[("a", "b")])
        self.assertEqual(self.layout(files)["arena"][1], 850)

    def test_report_names_the_size(self):
        code, out, _ = self.run_tool(case([buf("arena", 10, grow=True), buf("keep", 100)]))
        self.assertEqual(code, 0)
        self.assertIn("arena gets 900 bytes", out)

    def test_too_small(self):
        code, _, err = self.run_tool(case([buf("arena", 950, grow=True), buf("keep", 100)]))
        self.assertEqual(code, 1)
        self.assertIn("50 bytes missing", err)

    def test_many_buffers_stay_out_of_the_middle(self):
        files = case([buf("arena", 1, ["a"], grow=True)] + [buf(f"k{i}", 20) for i in range(12)])
        self.assertEqual(self.layout(files)["arena"][1], 1000 - 240)


class Random(Base):
    def test_every_layout_holds(self):
        rng, other = random.Random(17), random.Random(3)
        placed = overlapped = refused = 0
        for number in range(300):
            ranges = [span("one", BASE, rng.randint(6, 14)),
                      span("two", BASE + 16, rng.randint(4, 10), use=rng.choice([["data"], ["data", "dma"]]))]
            holes = [hole("h", BASE + rng.randint(2, 6), 1)] if rng.random() < .3 else []
            buffers = [buf(f"b{i}", rng.randint(1, 7), rng.sample("abc", rng.randint(1, 2)),
                           align=rng.choice([1, 1, 2, 4]), dma=rng.random() < .2)
                       for i in range(rng.randint(2, 5))]
            if rng.random() < .4:
                buffers[0].update(grow=True, size=rng.randint(1, 3))
            files = case(buffers, ranges=ranges, holes=holes, never=[("a", "b")] if rng.random() < .5 else [])
            if any(not any(alive(b, m) for m in modes_of(files)) for b in buffers):
                continue
            code, _, err = self.run_tool(files)
            self.assertIn(code, (0, 1), f"case {number}: {err}{files}")
            if code == 0:
                self.layout(files)
                placed += 1
            # The same with some of the buffers as linker sections.
            linked = [{**b, "symbols": [f"{b['name']}.o:.bss"] if other.random() < .8 else []} for b in buffers]
            sections = {**files, "buffers.json": {"buffers": linked}}
            got, _, err = self.run_tool(sections)
            self.assertIn(got, (0, 1), f"case {number}: {err}{sections}")
            if got == 0:
                self.layout(sections)
            refused += code == 0 and got == 1
            if code == 0:
                free = plan.place(plan.load(self.folder(files)))
                names = [b["name"] for b in linked if b["symbols"]]
                overlapped += any(free[a][0] < sum(free[b]) and free[b][0] < sum(free[a])
                                for a, b in itertools.combinations(names, 2))
        self.assertGreater(placed, 100)
        # Without symbols two of them often lie on top of each other, or fit where sections do not.
        self.assertGreater(overlapped, 5)
        self.assertGreater(refused, 0)


class Speed(Base):
    def test_hundred_buffers(self):
        """Little more room than must be alive, so that many passes fail."""
        rng = random.Random(1)
        buffers = [buf(f"b{i:02}", rng.randint(1, 60) * 16, rng.sample("abcd", rng.randint(1, 2)), align=16)
                   for i in range(99)] + [buf("arena", 16, ["a"], grow=True)]
        need = max(sum(b["size"] for b in buffers if alive(b, mode))
                   for mode in modes_of(case(buffers, flags="a b c d")))
        room = int(need * 1.002) // 16 * 16
        files = case(buffers, flags="a b c d", ranges=[span("one", BASE, room * 2 // 3),
                     span("two", 0x40000, room - room * 2 // 3), span("three", 0x80000, 64)])
        folder = self.folder(files)
        start = time.process_time()
        try:
            plan.place(plan.load(folder))
        except plan.NoFit:
            pass
        self.assertLess(time.process_time() - start, 2)


class Checker(Base):
    """The checker on layouts that are wrong on purpose."""

    def test_finds_each_fault(self):
        files = case([buf("x", 100, ["a"], align=8), buf("y", 100, ["b"]), buf("p", 8, at=f"0x{BASE + 800:X}"),
                      buf("g", 4, ["c"], grow=True)], holes=[hole("h", BASE + 600, 8)])
        model = plan.load(self.folder(files))
        good = {"x": (BASE, 100), "y": (BASE + 100, 100), "p": (BASE + 800, 8), "g": (BASE + 200, 10)}
        self.assertEqual(plan.check(model, good), [])
        for name, bad, text in (("y", (BASE + 99, 100), "overlaps"), ("x", (BASE + 4, 100), "aligned"),
                                ("y", (BASE + 550, 100), "hole"), ("y", (BASE + 901, 100), "outside"),
                                ("y", (BASE - 1, 100), "outside"), ("p", (BASE + 810, 8), "moved"),
                                ("x", (BASE, 99), "size"), ("g", (BASE + 200, 3), "size")):
            with self.subTest(text=text, bad=bad):
                self.assertIn(text, " ".join(plan.check(model, {**good, name: bad})))
        self.assertIn("no address", " ".join(plan.check(model, {})))
        # A long buffer hides a later one behind a short neighbour.
        nested = plan.load(self.folder(case([buf("x", 100), buf("y", 10), buf("z", 10)])))
        found = plan.check(nested, {"x": (BASE, 100), "y": (BASE + 10, 10), "z": (BASE + 40, 10)})
        self.assertEqual({f.split(" in mode")[0] for f in found}, {"y: overlaps x", "z: overlaps x"})

    def test_use_of_the_range(self):
        ranges = [span("irom", BASE, 100, use=["code"]), span("ram", BASE + 200, 100, use=["data"])]
        model = plan.load(self.folder(case([buf("run", 10, use="code"), buf("kept", 10)], ranges=ranges)))
        self.assertEqual(plan.check(model, {"run": (BASE, 10), "kept": (BASE + 200, 10)}), [])
        self.assertEqual(plan.check(model, {"run": (BASE + 220, 10), "kept": (BASE + 200, 10)}),
                         ["run: outside its ranges"])
        self.assertEqual(plan.check(model, {"run": (BASE, 10), "kept": (BASE + 20, 10)}),
                         ["kept: outside its ranges"])

    def test_failed_check_is_exit_3(self):
        original = plan.place
        plan.place = lambda model: {b.name: (BASE, b.size) for b in model.buffers}
        self.addCleanup(setattr, plan, "place", original)
        code, out, err = self.run_tool(case([buf("x", 10), buf("y", 10)]))
        self.assertEqual((code, out), (3, ""))
        self.assertIn("planner bug", err)


class Refusals(Base):
    def refused(self, files, *parts, argv=()):
        code, out, err = self.run_tool(files, *argv)
        self.assertEqual((code, out), (2, ""), err)
        self.assertEqual(err.count("\n"), 1, err)
        for part in parts:
            self.assertIn(part, err)

    def test_buffers(self):
        for change, reason in (
                ({"size": 0}, "positive"), ({"size": "4"}, "positive"), ({"size": True}, "positive"),
                ({"size": 1.5}, "positive"), ({"align": 3}, "power of two"), ({"align": 0}, "power of two"),
                ({"when": []}, "alive in no allowed mode"), ({"when": ["z"]}, "unknown flag"),
                ({"when": "always"}, "unknown flag"), ({"dma": 1}, "true or false"), ({"rest": 1}, "true or false"),
                ({"use": "bss"}, "data or code"), ({"at": 4096}, "string"), ({"at": "4096"}, "string"),
                ({"at": f"0x{BASE + 1:X}", "align": 4}, "aligned"), ({"at": "0x10"}, "usable range"),
                ({"at": f"0x{BASE + 995:X}"}, "usable range"), ({"grow": True, "at": "0x1000"}, "has none"),
                ({"symbols": "a:b"}, "list of strings"), ({"colour": 1}, "keys must be"),
                ({"rest": True, "symbols": ["a.o:.bss"]}, "names no symbols"),
                ({"assert": "a < {end}"}, "needs a fixed address"),
                ({"assert": 1, "at": "0x1000"}, "needs a fixed address"),
                ({"assert": "a", "at": "0x1000", "symbols": ["a.o:.bss"]}, "needs a fixed address")):
            with self.subTest(change=change):
                self.refused(case([{**buf("x", 10), **change}]), "buffers.json: x:", reason)
        missing = buf("x", 10)
        del missing["why"]
        self.refused(case([missing]), "keys must be")
        self.refused(case([buf("x", 1, rest=True), buf("y", 1, rest=True)]), "y: one rest buffer")
        self.refused(case([buf("X_y", 1)]), "lower case")
        self.refused(case([buf("x", 1), buf("x", 1)]), "twice")
        self.refused(case([buf("x", 1, ["a"])], never=[("a",)]), "alive in no allowed mode")
        self.refused(case([buf("x", 1, grow=True), buf("y", 1, grow=True)]), "two grow buffers")
        self.refused(case([buf("x", 9, at="0x1000"), buf("y", 9, at="0x1008")]), "overlaps x")

    def test_modes(self):
        good = [buf("x", 1)]
        self.refused(case(good, one_of=[("z",)]), "one-of: unknown flag")
        self.refused(case(good, never=[("z",)]), "never: unknown flag")
        self.refused(case(good, needs={"z": ["a"]}), "needs: unknown flag")
        self.refused(case(good, needs={"a": ["z"]}), "needs.a: unknown flag")
        self.refused(case(good, never=[("a",)], one_of=[("a",)]), "no mode")

    def test_chip(self):
        good = [buf("x", 1)]
        self.refused(case(good, ranges=[span("r", BASE, 10), span("s", BASE + 9, 10)]), "chip.json: s", "overlaps")
        self.refused(case(good, ranges=[span("r", BASE, 0)]), "below")
        self.refused(case(good, ranges=[span("r", BASE, 10, use=["dram"])]), "use")

    def test_files(self):
        files = case([buf("x", 1)])
        for name in files:
            with self.subTest(name=name):
                self.refused({**files, name: "{"}, name)
                self.refused({k: v for k, v in files.items() if k != name}, name)
                self.refused({**files, name: {**files[name], "extra": 1}}, name, "keys must be")
        self.refused({**files, "buffers.json": '{"buffers": [], "buffers": []}'}, "appears twice")


MAP = """Discarded input sections
 .bss.p         0x0000000000000000     0x9999 build/9-old.c.o
Linker script and memory map
.text           0x40380000      0x200
 .text.run      0x40380000      0x200 build/2-run.c.o
.bss            0x3fca0000     0x3000
 *(.bss .bss.*)
 .bss.p         0x3fca0000     0x1000 build/37-playback.c.o
                0x3fca0000                p
 .bss.a_very_long_section_name
                0x3fca1000      0x200 build/4-long.c.o
 *fill*         0x3fca1200      0x100
 COMMON         0x3fca1300      0x180 lib/libx.a(y.o)
 .bss.small     0x3fca1480       0xff build/5-small.c.o
 .bss.stray     0x3fca1580      0x100 build/6-stray.c.o
 .bss.st        0x3fca1680       0x80 build/svc-7-stack.c.o
.irom           0x42100000      0x500
 .text.far      0x42100000      0x500 build/2-run.c.o
"""


class Map(Base):
    def test_compare(self):
        def one(name, size, symbol):
            return buf(name, size, symbols=[symbol])

        files = case([one("player", 4096, "99-playback.c.o:.bss.p"), one("long", 512, "long.c.o:.bss.a_very_long_section_name"),
                      one("common", 300, "y.o:COMMON"), one("gone", 8, "1-gone.c.o:.bss.z"),
                      one("state", 128, "svc-stack.c.o:.bss.st"), buf("new", 50)],
                     ranges=[span("ram", BASE, 9000)])
        path = self.folder({"primary.map": MAP}) / "primary.map"
        code, out, err = self.run_tool(files, "--map", str(path))
        self.assertEqual((code, err), (0, ""))
        self.assertIn(f"today's total {0x3200:>12}", out)
        self.assertIn(f"declared total {4096 + 512 + 300 + 8 + 128 + 50:>11}", out)
        differs, gone, unnamed = out.split("\n\n")[1:]
        self.assertEqual(differs.splitlines()[1:], ["  common: declared 300, map 384, +84"])
        self.assertEqual(gone.splitlines()[1:], ["  gone: 1-gone.c.o:.bss.z"])
        self.assertEqual(unnamed.splitlines()[1:], ["      256  stray.c.o:.bss.stray"])

    def test_code_budget(self):
        """The sections of resident code, against the places that the linker checks."""
        text = MAP.replace(".irom ", ".sram0          0x40374000       0x40\n.irom ")
        path = self.folder({"primary.map": text}) / "primary.map"

        def compared(window, sram0):
            files = case([buf("resident-code", window, use="code", at="0x3FC90000", **{"assert": "1"}),
                          buf("resident-sram0", sram0, use="code", at="0x40374000", **{"assert": "1"})],
                         ranges=[span("far", 0x40374000, 0x4000, ["code"]),
                                 span("ram", 0x3FC90000, 0x1000, ["data", "code"])])
            code, out, err = self.run_tool(files, "--map", str(path))
            self.assertEqual((code, err), (0, ""))
            self.assertIn(f"resident-sram0: 64 bytes of code, budget {sram0}\n", out)
            return out.split("\n\n")[1].splitlines()[1:]

        self.assertEqual(compared(0x200, 64), ["  none"])
        self.assertEqual(compared(0x1FF, 64), ["  resident-code: budget 511, map 512, +1"])
        self.assertEqual(compared(0x200, 63), ["  resident-sram0: budget 63, map 64, +1"])

    def test_any_object(self):
        path = self.folder({"primary.map": MAP}) / "primary.map"
        good = case([buf("x", 256, symbols=["*:.bss.stray"])], ranges=[span("ram", BASE, 9000)])
        code, out, err = self.run_tool(good, "--map", str(path))
        self.assertEqual((code, err), (0, ""))
        self.assertIn("Declared size differs\n  none", out)
        self.assertNotIn("stray.c.o", out)
        two = MAP.replace(" .bss.st       ", " .bss.stray    ")
        path = self.folder({"two.map": two}) / "two.map"
        code, out, err = self.run_tool(good, "--map", str(path))
        self.assertEqual((code, out), (2, ""))
        for part in ("buffers.json: x:", "matches 2", "stray.c.o at 0x3FCA1580", "svc-stack.c.o at 0x3FCA1680"):
            self.assertIn(part, err)
        code, _, err = self.run_tool(case([buf("x", 1, symbols=["*:.bss.nothing"])]), "--map", str(path))
        self.assertEqual(code, 2)
        self.assertIn("matches 0: none", err)
        both = case([buf("x", 1, symbols=["*:.bss.p"]), buf("y", 1, symbols=["playback.c.o:.bss.p"])])
        code, _, err = self.run_tool(both, "--map", str(path))
        self.assertEqual(code, 2)
        self.assertIn("already counted for x", err)

    def test_data_folder(self):
        folder = self.folder(case([buf("elsewhere", 1)]))
        code, out, _ = self.run_tool(case([buf("x", 1)]), "--data", str(folder))
        self.assertEqual(code, 0)
        self.assertIn("elsewhere", out)

    def test_rest(self):
        # 255 + 1 in front and 16 + 3 in front. The 128 that another buffer names are its own, and what
        # follows the last section is not counted.
        text = MAP.replace(" .bss.small ", " *fill*         0x3fca147f        0x1 \n .bss.small ").replace(
            ".irom ", " *fill*         0x3fca1700        0x3\n .bss.tiny      0x3fca1703       0x10 build/8-t.c.o\n"
                      " *fill*         0x3fca1713     0x3000 \n.irom ")
        # Nor is it carried into the next output section.
        text = text.replace(".irom ", ".data           0x3fcb0000       0x10\n .data.next     0x3fcb0000       0x10 "
                            "build/8-t.c.o\n.irom ")
        path = self.folder({"primary.map": text}) / "primary.map"

        def compared(budget):
            files = case([buf("others", budget, rest=True), buf("stray", 256, symbols=["*:.bss.stray"]),
                          buf("state", 128, symbols=["*:.bss.st"])],
                         ranges=[span("ram", BASE, 9000)])
            code, out, err = self.run_tool(files, "--map", str(path))
            self.assertEqual((code, err), (0, ""))
            self.assertIn(f"others: 291 bytes of small static data, budget {budget}\n", out)
            return out.split("\n\n")[1].splitlines()[1:]

        self.assertEqual(compared(291), ["  none"])
        self.assertEqual(compared(500), ["  none"])
        self.assertEqual(compared(290), ["  others: budget 290, map 291, +1"])
        # 256 bytes that nobody names are a finding of their own, not small static data.
        files = case([buf("others", 291, rest=True), buf("state", 128, symbols=["*:.bss.st"])],
                     ranges=[span("ram", BASE, 9000)])
        self.assertIn("others: 291 bytes", self.run_tool(files, "--map", str(path))[1])

    def test_checked_place(self):
        """What another linker script puts into the place that it is checked for needs no name."""
        path = self.folder({"primary.map": MAP}) / "primary.map"

        def compared(size, **more):
            files = case([buf("driver", size, at="0x3FCA1580", **{"assert": "1", **more})],
                         ranges=[span("ram", 0x3FCA0000, 0x4000)])
            code, out, err = self.run_tool(files, "--map", str(path))
            self.assertEqual((code, err), (0, ""))
            return out, out.split("\n\n")[3].splitlines()[1:]

        stray = "      256  stray.c.o:.bss.stray"
        out, unnamed = compared(0x180)
        self.assertIn("driver: 384 bytes, budget 384\n", out)
        self.assertNotIn(stray, unnamed)
        self.assertIn("     4096  playback.c.o:.bss.p", unnamed)
        # A section that ends behind the place is not in it.
        self.assertIn("driver: 256 bytes, budget 383\n", compared(0x17F)[0])
        self.assertIn(stray, compared(0xFF)[1])
        # Without the linker's check nothing says that it stays inside.
        out, unnamed = compared(0x180, **{"assert": ""})
        self.assertIn(stray, unnamed)

    def test_strict(self):
        path = str(self.folder({"primary.map": MAP}) / "primary.map")
        named = [buf("player", 4096, symbols=["playback.c.o:.bss.p"]), buf("stray", 256, symbols=["*:.bss.stray"]),
                 buf("long", 512, symbols=["*:.bss.a_very_long_section_name"]),
                 buf("common", 384, symbols=["y.o:COMMON"])]

        def strict(buffers, *argv):
            files = case(buffers, ranges=[span("ram", BASE, 9000)])
            return self.run_tool(files, "--map", path, "--strict", *argv)

        code, out, err = strict(named)
        self.assertEqual((code, err), (0, ""))
        for heading, buffers in (("differs", named[:-1] + [buf("common", 300, symbols=["y.o:COMMON"])]),
                                 ("not in the map", named + [buf("gone", 8, symbols=["g.o:.bss.z"])]),
                                 ("no buffer names", named[:-1])):
            with self.subTest(heading=heading):
                target = self.folder({}) / "out"
                code, out, err = strict(buffers, "--write", str(target))
                self.assertEqual(code, 1)
                self.assertIn(heading, out)
                self.assertIn("does not match", err)
                self.assertFalse(target.exists())
                files = case(buffers, ranges=[span("ram", BASE, 9000)])
                self.assertEqual(self.run_tool(files, "--map", path)[0], 0)
        code, out, err = self.run_tool(case(named), "--strict")
        self.assertEqual((code, out), (2, ""))
        self.assertIn("together with --map", err)

    def test_not_a_map(self):
        files = case([buf("x", 1)])
        path = self.folder({"bad.map": "nothing"}) / "bad.map"
        self.assertEqual(self.run_tool(files, "--map", str(path))[0], 2)
        self.assertEqual(self.run_tool(files, "--map", str(path) + ".no")[0], 2)


class Output(Base):
    FILES = case([buf("big-one", 64, ["a"], align=16), buf("run", 32, use="code"), buf("z", 8, ["b"]),
                  buf("arena", 1, ["c"], grow=True)] + [buf(f"same{i}", 64, ["a"], align=16) for i in range(4)],
                 ranges=[span("ram", BASE, 768, use=["data", "code"])])

    def test_written_files(self):
        out = self.folder({})
        code, text, _ = self.run_tool(self.FILES, "--write", str(out / "deep"))
        self.assertEqual((code, text), (0, ""))
        ld, header = (out / "deep/ram_plan.ld").read_text(), (out / "deep/ram_plan.h").read_text()
        self.assertIn("tools/ram/plan.py", ld.splitlines()[0])
        self.assertIn("tools/ram/plan.py", header.splitlines()[0])
        self.assertIn("ram_big_one = 0x", ld)
        self.assertNotIn("iram_", ld + header)
        self.assertIn("#define RAM_BIG_ONE_SIZE 64\n", header)
        self.assertIn("extern _Alignas(16) unsigned char ram_big_one[RAM_BIG_ONE_SIZE];", header)
        # A grow buffer is as large as it was placed, not as large as it asked.
        given = self.layout(self.FILES)["arena"][1]
        self.assertGreater(given, 1)
        self.assertIn(f"#define RAM_ARENA_SIZE {given}\n", header)
        if shutil.which("cc"):
            unit = out / "unit.c"
            unit.write_text('#include "deep/ram_plan.h"\n#include "deep/ram_plan.h"\n'
                            "_Static_assert(RAM_Z_SIZE == 8, \"z\");\n"
                            "#define ONE(at, size) size,\n#define TWO(low, high) low, high,\n"
                            "const unsigned sizes[] = {RAM_PLAN_BUFFERS(ONE) 0};\n"
                            "const unsigned ranges[] = {RAM_DATA_RANGES(TWO) 0};\n")
            subprocess.run(["cc", "-std=c17", "-Werror", "-Wall", "-fsyntax-only", str(unit)], check=True)

    def test_link_options(self):
        files = case([buf("resident-code", 0x200, use="code", at="0x1000", **{"assert": "1"}),
                      buf("resident-far", 0x100, use="code", at="0x1400", **{"assert": "1"}),
                      buf("small", 0x80, rest=True, at="0x1200", **{"assert": "1"}),
                      buf("other", 0x40, use="code"), buf("x", 16)],
                     ranges=[span("ram", BASE, 0x1000, ["data", "code"])])
        out = self.folder({})
        self.assertEqual(self.run_tool(files, "--write", str(out))[0], 0)
        self.assertEqual((out / "ram_link.opts").read_text(),
                         "-Wl,--defsym=resident_code=512\n-Wl,--defsym=resident_far=256\n"
                         "-Wl,--defsym=resident_data=0x00001200\n")
        # A plan that names neither leaves the link's own window and address.
        self.assertEqual(self.run_tool(case([buf("x", 16)]), "--write", str(out))[0], 0)
        self.assertEqual((out / "ram_link.opts").read_text(), "")

    def data_ranges(self, files):
        out = self.folder({})
        self.assertEqual(self.run_tool(files, "--write", str(out))[0], 0)
        return ranges_in((out / "ram_plan.h").read_text())

    def test_sections(self):
        files = case([buf("files", 353, align=4, at="0x1000", symbols=["7-files.c.o:.bss.slots"]),
                      buf("blocks", 16, align=4, at="0x1200", symbols=["*:.bss.blocks"]),
                      buf("stack", 64, at="0x1300", **{"assert": "top <= {end} && low >= {at}"})],
                     holes=[hole("isolation", BASE + 0x340, 16)])
        out = self.folder({})
        self.assertEqual(self.run_tool(files, "--write", str(out))[0], 0)
        ld, header = (out / "ram_plan.ld").read_text(), (out / "ram_plan.h").read_text()
        line = next(l for l in ld.splitlines() if l.startswith("    .ram.files 0x00001000 (NOLOAD)"))
        patterns = re.findall(r"(\S+)\(\.bss\.slots\)", line)
        for name, taken in (("a/b/7-files.c.o", True), ("a/31-files.c.o", True), ("a/105-files.c.o", True),
                            ("a/x-files.c.o", False), ("a/7-x-files.c.o", False), ("a/x7-files.c.o", False),
                            ("a/files.c.o", False)):
            self.assertEqual(any(fnmatch.fnmatchcase(name, p) for p in patterns), taken, name)
        self.assertIn(".ram.blocks 0x00001200 (NOLOAD) : { *(.bss.blocks) }", ld)
        self.assertIn("ASSERT(SIZEOF(.ram.files) == 353,", ld)
        self.assertIn("ASSERT(top <= 0x00001340 && low >= 0x00001300,", ld)
        self.assertNotIn("ram_files =", ld)
        self.assertIn("ram_stack = 0x00001300;", ld)
        # Only what has a section is cleared, in whole words. The stack never.
        self.assertEqual(rows_in(header), [(0x1000, 356), (0x1200, 16)])
        self.assertEqual(ranges_in(header), [(0x1000, 0x1340), (0x1350, 0x13E8)])
        for bad in (dict(align=2), dict(use="code"), dict(symbols=["a.o:.data.x"])):
            entry = {**buf("x", 8, align=4, symbols=["a.o:.bss.x"]), **bad}
            code, _, err = self.run_tool(case([entry], ranges=[span("ram", BASE, 64, ["data", "code"])]),
                                         "--write", str(out))
            self.assertEqual(code, 2, bad)
            self.assertIn("a buffer with symbols must be", err)

    def test_data_ranges_leave_out_code(self):
        files = case([buf("middle", 0x100, use="code", at="0x1400"), buf("edge", 0x100, use="code", at="0x1F00"),
                      buf("data", 16, at="0x1000")], ranges=[span("ram", BASE, 0x1000, ["data", "code"])])
        self.assertEqual(self.data_ranges(files), [(0x1000, 0x1400), (0x1500, 0x1F00)])

    def test_same_bytes_every_time(self):
        """Other processes, other hash seeds, entries and keys in another order."""
        rng = random.Random(1)
        results = set()
        for seed in range(4):
            files = json.loads(json.dumps(self.FILES))
            rng.shuffle(files["buffers.json"]["buffers"])
            flags = list(files["modes.json"]["flags"])
            rng.shuffle(flags)
            files["modes.json"]["flags"] = {f: f for f in flags}
            folder = self.folder(files)
            shutil.copy(TOOL, folder)
            env = {**os.environ, "PYTHONHASHSEED": str(seed)}
            tool = [sys.executable, "-B", str(folder / "plan.py")]
            report = subprocess.run(tool, env=env, capture_output=True, check=True).stdout
            subprocess.run(tool + ["--write", str(folder / "out")], env=env, check=True)
            results.add((report, (folder / "out/ram_plan.ld").read_bytes(), (folder / "out/ram_plan.h").read_bytes()))
        self.assertEqual(len(results), 1)

    def test_write_replaces_only_what_differs(self):
        out = self.folder({})
        files = case([buf("x", 16)])
        self.assertEqual(self.run_tool(files, "--write", str(out))[0], 0)
        names = ["ram_link.opts", "ram_plan.h", "ram_plan.ld"]
        for name in names:
            os.utime(out / name, ns=(10**9, 10**9))
        inodes = [(out / name).stat().st_ino for name in names]
        self.assertEqual(self.run_tool(files, "--write", str(out))[0], 0)
        self.assertEqual([(out / name).stat().st_mtime_ns for name in names], [10**9] * 3)
        self.assertEqual([(out / name).stat().st_ino for name in names], inodes)
        # Another size changes both. A reader of the old file keeps it whole.
        old = (out / "ram_plan.h").read_bytes()
        with (out / "ram_plan.h").open("rb") as reader:
            self.assertEqual(self.run_tool(case([buf("x", 32)]), "--write", str(out))[0], 0)
            self.assertEqual(reader.read(), old)
        self.assertIn("#define RAM_X_SIZE 32\n", (out / "ram_plan.h").read_text())
        self.assertEqual(sorted(p.name for p in out.iterdir()), names)
        # A write that fails leaves the old file and no temporary one.
        def broken(source, target):
            raise OSError("no room")

        self.addCleanup(setattr, os, "replace", os.replace)
        os.replace = broken
        before = (out / "ram_plan.h").read_bytes()
        with self.assertRaises(OSError):
            plan.put(out / "ram_plan.h", "other")
        self.assertEqual((out / "ram_plan.h").read_bytes(), before)
        self.assertEqual(sorted(p.name for p in out.iterdir()), names)

    def test_code_only_ranges_are_not_data(self):
        ranges = [span("irom", BASE, 5000, use=["code"]), span("ram", 0x8000, 300, use=["data"])]
        code, out, _ = self.run_tool(case([buf("x", 100)], ranges=ranges))
        self.assertEqual(code, 0)
        self.assertIn("300 bytes of data RAM\n", out)
        self.assertIn("code only, not counted below: 5000 bytes\n", out)
        row = out.split("Modes, tightest first\n")[1].splitlines()[1]
        self.assertEqual(row.split()[:3], ["100", "200", "200"])

    def test_report(self):
        files = json.loads(json.dumps(self.FILES))
        files["modes.json"]["flags"]["d"] = "changes nothing"
        code, out, _ = self.run_tool(files)
        self.assertEqual(code, 0)
        modes = out.split("Modes, tightest first\n")[1].split("\n\n")[0].splitlines()[1:]
        free = [int(line.split()[1]) for line in modes]
        self.assertEqual(free, sorted(free))
        self.assertIn(" and ", "".join(modes))


class Cleared(Base):
    """The rows of RAM_PLAN_BUFFERS: what the program clears at its start."""
    @staticmethod
    def linked(name, at, size, when=("a",)):
        return buf(name, size, when, align=4, at=f"0x{at:X}", symbols=[f"{name}.o:.bss"])

    def files(self, *more, holes=()):
        # Touching, 12 bytes apart, 16 apart, 12 apart, and an end that is no whole word.
        linked = [self.linked("a", 0x1000, 32), self.linked("b", 0x1020, 32), self.linked("c", 0x104C, 16),
                  self.linked("d", 0x106C, 16), self.linked("e", 0x1088, 10)]
        return case([*linked, *more], holes=holes, never=[("a", "b")])

    def rows(self, files):
        out = self.folder({})
        code, _, err = self.run_tool(files, "--write", str(out))
        self.assertEqual((code, err), (0, ""))
        return rows_in((out / "ram_plan.h").read_text())

    def test_neighbours_share_a_row(self):
        self.assertEqual(self.rows(self.files()), [(0x1000, 0x5C), (0x106C, 40)])

    def test_nothing_else_is_cleared(self):
        apart = [(0x1000, 0x5C), (0x106C, 16), (0x1088, 12)]
        fixed = buf("f", 4, ["a"], align=4, at="0x1080")
        self.assertEqual(self.rows(self.files(fixed)), apart)
        self.assertEqual(self.rows(self.files({**fixed, "when": ["b"]})), apart)
        self.assertEqual(self.rows(self.files(holes=[hole("h", 0x1080, 4)])), apart)
        ranges = self.files()
        ranges["chip.json"]["ranges"] = [span("low", BASE, 0x80), span("high", 0x1084, 0x100)]
        self.assertEqual(self.rows(ranges), apart)

    def test_a_buffer_that_lies_over_them_changes_nothing(self):
        files = self.files(buf("arena", 1, ["b"], align=16, grow=True))
        self.assertEqual(self.layout(files)["arena"], (BASE, 1000))
        self.assertEqual(self.rows(files), self.rows(self.files()))

    def test_last_word_of_another(self):
        files = self.files(buf("f", 2, ["a"], at="0x1092"))
        code, _, err = self.run_tool(files, "--write", str(self.folder({})))
        self.assertEqual(code, 2)
        self.assertIn("buffers.json: e: its last word", err)

    def holds(self, files, placed):
        """Every byte of a buffer with symbols in one row, and nothing in a row that may not be."""
        model = plan.load(self.folder(files))
        rows = rows_in(plan.outputs(model, placed)["ram_plan.h"])
        times = {}
        for at, size in rows:
            self.assertEqual((at % 4, size % 4), (0, 0), rows)
            for byte in range(at, at + size):
                times[byte] = times.get(byte, 0) + 1
        entries = files["buffers.json"]["buffers"]
        span_of = {b["name"]: set(range(placed[b["name"]][0], sum(placed[b["name"]]))) for b in entries}
        own = set().union(set(), *(span_of[b["name"]] for b in entries if b["symbols"]))
        self.assertTrue(all(times.get(byte) == 1 for byte in own), rows)
        closed = set()
        for b in entries:
            if not b["symbols"] and not span_of[b["name"]] & own:
                closed |= span_of[b["name"]]
        usable = set()
        for r in files["chip.json"]["ranges"]:
            usable.update(range(int(r["start"], 16), int(r["end"], 16)))
        for h in files["chip.json"]["holes"]:
            usable.difference_update(range(int(h["start"], 16), int(h["end"], 16)))
        self.assertFalse((set(times) - own) & closed, rows)
        self.assertLessEqual(set(times), usable)
        # What is not a buffer's own is what alignment left: less than 16 bytes, rounding aside.
        run = 0
        for byte in sorted(times):
            run = 0 if byte in own else run + 1
            self.assertLess(run, 16, rows)
        # No two rows could have been one.
        for (at, size), (after, _) in zip(rows, rows[1:]):
            between = set(range(at + size, after))
            self.assertTrue(len(between) >= 16 or between & closed or between - usable, rows)
        return rows

    def test_every_byte_once(self):
        rng = random.Random(9)
        placed = joined = 0
        for number in range(200):
            buffers = [buf(f"b{i}", rng.randint(1, 40), rng.sample("abc", rng.randint(1, 2)),
                           align=rng.choice([4, 8, 16, 32]),
                           symbols=[f"{i}.o:.bss"] if rng.random() < .7 else [])
                       for i in range(rng.randint(2, 8))]
            if rng.random() < .3:
                buffers[0].update(grow=True, symbols=[])
            holes = [hole("h", BASE + rng.randrange(8, 200, 4), 4)] if rng.random() < .3 else []
            files = case(buffers, ranges=[span("ram", BASE, 400)], holes=holes, never=[("a", "b")])
            if self.run_tool(files)[0]:
                continue
            rows = self.holds(files, plan.place(plan.load(self.folder(files))))
            placed += 1
            joined += len(rows) < sum(bool(b["symbols"]) for b in buffers)
        self.assertGreater(placed, 150)
        self.assertGreater(joined, 50)

    def test_the_shipped_rows(self):
        files = {name: json.loads((TOOL.parent / name).read_text()) for name in
                 ("chip.json", "modes.json", "buffers.json")}
        rows = self.holds(files, plan.place(plan.load(TOOL.parent)))
        self.assertLess(len(rows), sum(bool(b["symbols"]) for b in files["buffers.json"]["buffers"]) // 2)


class Room(Base):
    """--room: more small static data for the sessions that link test data."""
    @staticmethod
    def files(*more, size=0x1000, holes=(), rest=128, **stack):
        return case([buf("small", rest, rest=True, at=f"0x{BASE:X}"),
                     buf("stack", 128, at=f"0x{BASE + rest:X}", **{"assert": "top <= {end}", **stack}), *more],
                    ranges=[span("ram", BASE, size)], holes=holes)

    def test_only_what_is_covered_moves(self):
        files = self.files(buf("first", 64, align=4, symbols=["a.o:.bss"]), buf("second", 64))
        old = self.layout(files)
        self.assertEqual((old["first"][0], old["second"][0]), (0x1100, 0x1140))
        out = self.folder({})
        code, text, err = self.run_tool(files, "--room", "64", "--write", str(out))
        self.assertEqual((code, err), (0, ""))
        # With --write the list is all that is printed.
        self.assertEqual([line.split() for line in text.strip().splitlines()[2:]],
                         [["small", "0x00001000", "0x00001000", "128", "192"],
                          ["stack", "0x00001080", "0x000010C0", "128", "128"],
                          ["first", "0x00001100", "0x00001180", "64", "64", "covered"]])
        ld, header = (out / "ram_plan.ld").read_text(), (out / "ram_plan.h").read_text()
        self.assertIn("ASSERT(top <= 0x00001140,", ld)
        self.assertIn(".ram.first 0x00001180 ", ld)
        self.assertIn("X(0x00001180u, 64u)", header)
        self.assertIn("#define RAM_SMALL_SIZE 192\n", header)
        report = self.run_tool(files, "--room", "64")[1]
        self.assertTrue(report.startswith("Differs from the product's plan with --room 64\n"))
        self.assertIn("0x00001140 0x00001180       64  second", report)

    def test_a_buffer_of_other_modes_stays(self):
        files = self.files()
        files["buffers.json"]["buffers"] = [
            buf("small", 128, ["a"], rest=True, at="0x1000"), buf("stack", 128, ["a"], at="0x1080"),
            buf("other", 64, ["b"], at="0x1100")]
        files["modes.json"]["one-of"] = [["a", "b"]]
        code, text, _ = self.run_tool(files, "--room", "64")
        self.assertEqual(code, 0)
        self.assertNotIn("other", text.split("\n\n")[0])

    def test_refused(self):
        def refused(code, part, files, room="64"):
            got, _, err = self.run_tool(files, "--room", room)
            self.assertEqual(got, code, err)
            self.assertIn(part, err)

        for room in ("0", "63", "100", "-64"):
            refused(2, "positive multiple of 64", self.files(), room)
        refused(2, "no buffer has rest", case([buf("x", 1)]))
        refused(2, "no fixed buffer starts", case([buf("small", 128, rest=True, at="0x1000")]))
        refused(1, "covers pin, which has a fixed address", self.files(buf("pin", 8, at="0x1100")))
        refused(1, "missing for big", self.files(buf("big", 700), size=1000))
        refused(1, "stack with --room 64 leaves its range", self.files(size=300))
        refused(1, "stack with --room 64 leaves its range", self.files(holes=[hole("h", BASE + 0x110, 16)]))
        # The arena starts at 0x1100 and the stack moves up to 0x1140.
        refused(1, "--room leaves arena 192 bytes, less than its 193",
                self.files(buf("arena", 193, grow=True), size=0x200))
        refused(1, "--room leaves arena 0 bytes, less than its 1", self.files(buf("arena", 1, grow=True), size=0x200),
                "256")

    def test_grow_gives_up_its_lower_end(self):
        files = self.files(buf("arena", 192, grow=True), size=0x200)
        self.assertEqual(self.layout(files)["arena"], (0x1100, 256))
        out = self.folder({})
        code, text, err = self.run_tool(files, "--room", "64", "--write", str(out))
        self.assertEqual((code, err), (0, ""))
        self.assertEqual(text.strip().splitlines()[-1].split(),
                         ["arena", "0x00001100", "0x00001140", "256", "192", "covered"])
        self.assertIn("ram_arena = 0x00001140;", (out / "ram_plan.ld").read_text())
        self.assertIn("#define RAM_ARENA_SIZE 192\n", (out / "ram_plan.h").read_text())
        # To the next aligned address, not just behind the stack.
        files = self.files(buf("arena", 1, align=256, grow=True), size=0x300)
        model = plan.load(self.folder(files))
        product = plan.place(model)
        self.assertEqual(product["arena"], (0x1100, 512))
        self.assertEqual(plan.widen(model, product, 64)[1]["arena"], (0x1200, 256))

    def test_grow_under_two_changed_buffers(self):
        # Both now reach into the arena. "aback" ends higher and comes before "small" by name.
        files = case([buf("small", 128, rest=True, at="0x1000"), buf("aback", 128, at="0x1080"),
                      buf("arena", 1, grow=True)], ranges=[span("ram", BASE, 0x200)])
        model = plan.load(self.folder(files))
        product = plan.place(model)
        wider, placed = plan.widen(model, product, 192)
        self.assertEqual((placed["small"], placed["aback"]), ((0x1000, 320), (0x1140, 128)))
        self.assertEqual(placed["arena"], (0x11C0, 64))
        self.assertEqual(plan.check(wider, placed), [])
        self.assertEqual(plan.check_room(model, product, placed), ({"arena"}, []))

    def test_grow_changed_otherwise(self):
        files = self.files(buf("arena", 1, grow=True), size=0x200)
        model = plan.load(self.folder(files))
        product = plan.place(model)
        _, placed = plan.widen(model, product, 64)
        self.assertEqual(plan.check_room(model, product, placed), ({"arena"}, []))
        wrong = ["arena: --room may only move its start, up to what covers it"]
        for name, bad in (("end down", (0x1140, 188)), ("end up", (0x1140, 196)), ("start too far", (0x1144, 188)),
                          ("start short", (0x113C, 196)), ("not moved", product["arena"])):
            with self.subTest(name):
                self.assertEqual(plan.check_room(model, product, {**placed, "arena": bad}), ({"arena"}, wrong))
        # Of another mode than the stack: nothing covers it.
        files = self.files()
        files["buffers.json"]["buffers"] = [
            buf("small", 128, ["a"], rest=True, at="0x1000"), buf("stack", 128, ["a"], at="0x1080"),
            buf("arena", 1, ["b"], grow=True)]
        files["modes.json"]["one-of"] = [["a", "b"]]
        model = plan.load(self.folder(files))
        product = plan.place(model)
        _, placed = plan.widen(model, product, 64)
        self.assertEqual(placed["arena"], product["arena"])
        at, size = placed["arena"]
        self.assertEqual(plan.check_room(model, product, {**placed, "arena": (at + 64, size - 64)}),
                         (set(), ["arena: --room changed it, and nothing covers it"]))

    def test_a_section_covers_a_section_of_other_modes(self):
        def files(symbols):
            made = case([buf("small", 128, ["a"], rest=True, at="0x1000"),
                         buf("stack", 128, ["a"], at="0x1080", symbols=["s.o:.bss"]),
                         buf("other", 64, ["b"], symbols=symbols)], ranges=[span("ram", BASE, 0x200)],
                        never=[("a", "b")])
            made["buffers.json"]["buffers"][2]["at"] = "0x1100"
            return made

        # "other" has a fixed place right behind the stack, which moves over it.
        code, _, err = self.run_tool(files(["o.o:.bss"]), "--room", "64")
        self.assertEqual(code, 1, err)
        self.assertIn("covers other, which has a fixed address", err)
        self.assertEqual(self.run_tool(files([]), "--room", "64")[0], 0)
        # Without the fixed place it is moved, and the checker of --room agrees.
        free = files(["o.o:.bss"])
        del free["buffers.json"]["buffers"][2]["at"]
        model = plan.load(self.folder(free))
        product = {"small": (0x1000, 128), "stack": (0x1080, 128), "other": (0x1100, 64)}
        wider, placed = plan.widen(model, product, 64)
        # Over the rest buffer, which is no section and of the other mode.
        self.assertEqual(placed["other"], (BASE, 64))
        self.assertEqual(plan.check(wider, placed), [])
        self.assertEqual(plan.check_room(model, product, placed), ({"other"}, []))

    def test_test_data_in_the_map(self):
        path = str(self.folder({"primary.map": MAP}) / "primary.map")
        named = [buf("player", 4096, symbols=["playback.c.o:.bss.p"]),
                 buf("long", 512, symbols=["*:.bss.a_very_long_section_name"]),
                 buf("common", 384, symbols=["y.o:COMMON"])]

        def strict(budget, *argv):
            files = self.files(*named, size=16000, rest=budget)
            return self.run_tool(files, "--map", path, "--strict", *argv)

        code, out, _ = strict(2000)
        self.assertEqual(code, 1)
        small = int(re.search(r"small: (\d+) bytes of small static data,", out)[1])
        code, out, err = strict(small + 256 - 64, "--room", "64")
        self.assertEqual((code, err), (0, ""))
        self.assertIn(f"small: {small + 256} bytes of small static data and test data, budget {small + 256}\n", out)
        self.assertIn("no buffer names, 256 bytes, test data\n      256  stray.c.o:.bss.stray\n", out)
        code, out, _ = strict(small + 256 - 65, "--room", "64")
        self.assertEqual(code, 1)
        self.assertIn(f"small: budget {small + 255}, map {small + 256}, +1", out)

    @staticmethod
    def behind_stack(product, room):
        """What lies in the bytes that the stack moves over, whichever buffers the plan has there."""
        end = sum(product["stack"])
        return {n for n, (at, size) in product.items() if at < end + room and at + size > end}

    def test_nothing_else_may_change(self):
        model = plan.load(TOOL.parent)
        product = plan.place(model)
        _, placed = plan.widen(model, product, 1536)
        behind = self.behind_stack(product, 1536)
        self.assertTrue(behind)
        self.assertEqual(plan.check_room(model, product, placed), (behind, []))
        # And one buffer in each of the two ranges at the ends of the RAM.
        ends = [next(n for n, (at, _) in sorted(product.items()) if low <= at < high)
                for low, high in ((0x3FC88000, 0x3FC90000), (0x3FCF0000, 0x3FCF8000))]
        self.assertFalse({"chat-shown", "pixels", "page", *ends} & behind)
        for name in ("pixels", "page", *ends):
            moved = {**placed, name: (placed[name][0] + 64, placed[name][1])}
            wrong = plan.check_room(model, product, moved)[1]
            self.assertEqual(wrong, [f"{name}: --room changed it, and nothing covers it"])
        widen = plan.widen

        def bad(*args):
            wider, placed = widen(*args)
            return wider, {**placed, "chat-shown": (0x3FCEA000, placed["chat-shown"][1])}

        self.addCleanup(setattr, plan, "widen", widen)
        plan.widen = bad
        err = io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(err):
            self.assertEqual(plan.main(["--room", "1536"]), 3)
        self.assertEqual(err.getvalue(), "planner bug: chat-shown: overlaps send-high in mode game\n"
                                         "planner bug: chat-shown: --room changed it, and nothing covers it\n")

    def test_every_kind_of_stray_change(self):
        files = self.files(buf("sized", 64), buf("edge", 64, at=f"0x{BASE + 128 + 64 + 128:X}"))
        model = plan.load(self.folder(files))
        product = plan.place(model)
        _, placed = plan.widen(model, product, 64)
        self.assertEqual(placed["stack"], (BASE + 192, 128))
        covered, wrong = plan.check_room(model, product, placed)
        self.assertEqual(wrong, [])
        # Only the size.
        name = next(n for n in ("sized", "edge") if n not in covered)
        at, size = placed[name]
        self.assertEqual(plan.check_room(model, product, {**placed, name: (at, size + 4)})[1],
                         [f"{name}: --room changed it, and nothing covers it"])
        # edge begins where the moved stack ends: touched, not covered.
        self.assertEqual(product["edge"][0], sum(placed["stack"]))
        self.assertNotIn("edge", covered)
        self.assertEqual(plan.check_room(model, product, {**placed, "edge": (0x1300, 64)})[1],
                         ["edge: --room changed it, and nothing covers it"])

    def test_a_stray_change_in_other_modes(self):
        # other lies where the grown stack reaches, but is never alive with it or with small.
        files = self.files()
        files["buffers.json"]["buffers"] = [
            buf("small", 128, ["a"], rest=True, at="0x1000"), buf("stack", 128, ["a"], at="0x1080"),
            buf("other", 64, ["b"], at="0x1100")]
        files["modes.json"]["one-of"] = [["a", "b"]]
        model = plan.load(self.folder(files))
        product = plan.place(model)
        _, placed = plan.widen(model, product, 64)
        covered, wrong = plan.check_room(model, product, {**placed, "other": (0x1200, 64)})
        self.assertEqual((covered, wrong), (set(), ["other: --room changed it, and nothing covers it"]))

    def test_stack_one_step_past_its_range(self):
        end = 128 + 64 + 128
        self.assertEqual(self.run_tool(self.files(size=end), "--room", "64")[0], 0)
        code, _, err = self.run_tool(self.files(size=end - 1), "--room", "64")
        self.assertEqual(code, 1, err)
        self.assertIn("stack with --room 64 leaves its range", err)

    def test_the_shipped_plan(self):
        model = plan.load(TOOL.parent)
        product = plan.place(model)
        wider, placed = plan.widen(model, product, 1536)
        self.assertEqual(plan.check(wider, placed), [])
        self.assertEqual({n for n in product if placed[n] != product[n]},
                         {"small-state", "stack"} | self.behind_stack(product, 1536))
        self.assertEqual(placed["small-state"], (0x3FC92000, product["small-state"][1] + 1536))
        self.assertEqual(placed["stack"], (product["stack"][0] + 1536, product["stack"][1]))


class Shipped(unittest.TestCase):
    def test_chip_and_modes(self):
        folder = TOOL.parent
        plan.load_chip(folder)
        modes, _ = plan.load_modes(folder)
        for mode in modes:
            if "game" in mode:
                self.assertFalse({"music", "job-1", "job-2", "wifi", "ble"} & set(mode))
            if "job-2" in mode:
                self.assertIn("job-1", mode)

    def test_portal(self):
        """What runs beside the USB Portal, spelled out, and that its memory is nobody else's there."""
        flags = json.loads((TOOL.parent / "modes.json").read_text())["flags"]
        modes, _ = plan.load_modes(TOOL.parent)
        beside = set().union(*(m for m in modes if "portal" in m))
        self.assertEqual(beside, {"portal", "shell", "app", "job-1", "job-2", "wifi", "ble"})
        self.assertEqual(set(flags) - beside, {"game", "install", "transfer", "drive", "music"})
        model = plan.load(TOOL.parent)
        placed = plan.place(model)
        when = {b["name"]: set(b["when"]) for b in json.loads((TOOL.parent / "buffers.json").read_text())["buffers"]}
        for name in ("portal-net", "portal-files"):
            self.assertEqual(when[name], {"portal"})
            shares = {other for pair in self.shared(placed) if name in pair for other in pair} - {name}
            self.assertLessEqual(shares, {"arena", "player-work"}, name)
        self.assertNotIn("portal", when["page"] | when["arena"])

    @staticmethod
    def shared(placed):
        """The pairs of buffers that have an address in common, by name."""
        return [(a, b) for a, b in itertools.combinations(sorted(placed), 2)
                if placed[a][0] < sum(placed[b]) and placed[b][0] < sum(placed[a])]

    def test_plan(self):
        """Only the arena, the Portal and the copy for CPU1 lie over others, and the buffers that code still finds by itself stay put."""
        model = plan.load(TOOL.parent)
        placed = plan.place(model)
        self.assertEqual(plan.check(model, placed), [])
        buffers = {b.name: b for b in model.buffers}
        flags = json.loads((TOOL.parent / "buffers.json").read_text())["buffers"]
        when = {b["name"]: set(b["when"]) for b in flags}
        under = {a if b == "arena" else b for a, b in self.shared(placed) if "arena" in (a, b)}
        # What the copy for CPU1 lies over has no owner in a game: jobs and music have ended.
        self.assertEqual([p for p in self.shared(placed) if "arena" not in p],
                         [("file-stream", "send-low"), ("player-work", "portal-net"),
                          ("send-low", "svc-heap-large"), ("send-low", "svc-heap-small")])
        for name in under:
            self.assertFalse({"game", "always"} & when[name], name)
        self.assertLessEqual({"player-work", "page"}, under)
        # Two linker sections never share, and the arena is none.
        linked = [n for n, b in buffers.items() if b.symbols]
        self.assertEqual(self.shared({n: placed[n] for n in linked}), [])
        self.assertEqual(buffers["arena"].symbols, [])
        # All of it from behind the stack to the app's pixels, in one piece.
        self.assertGreaterEqual(placed["arena"][1], buffers["arena"].size)
        self.assertEqual((placed["arena"][0], sum(placed["arena"])), (sum(placed["stack"]), placed["pixels"][0]))
        self.assertEqual((placed["page"][0], placed["pixels"][0]), (0x3FCC9800, 0x3FCD9800))
        # GDMA has read this range on a device.
        low, high = next(r[1:3] for r in plan.load_chip(TOOL.parent)[0] if r[0] == "low")
        self.assertEqual((placed["strips"][0], placed["i2s-blocks"][0]), (0x3FC88600, 0x3FC8A800))
        for name in ("strips", "i2s-blocks"):
            self.assertTrue(low <= placed[name][0] and sum(placed[name]) <= high, name)
        # Spelled out: the holes of the later isolation and the code window are not data.
        header = plan.outputs(model, placed)["ram_plan.h"]
        self.assertEqual(ranges_in(header), [(0x3FC88600, 0x3FC90000), (0x3FC92000, 0x3FCE9700),
                                             (0x3FCE9C00, 0x3FCEEE34), (0x3FCF0000, 0x3FCF8000)])
        # One source for the link: the window and the data address that memory.ld gets are the
        # plan's, and the build writes neither down a second time.
        self.assertEqual(plan.outputs(model, placed)["ram_link.opts"],
                         f"-Wl,--defsym=resident_code={placed['resident-code'][1]}\n"
                         f"-Wl,--defsym=resident_sram0={placed['resident-sram0'][1]}\n"
                         f"-Wl,--defsym=resident_data=0x{placed['small-state'][0]:08X}\n")
        build = (TOOL.parents[2] / "targets/s3/sources.sh").read_text()
        self.assertNotRegex(build, r"resident_(code|data|sram0)=")
        self.assertEqual(placed["resident-sram0"], (0x40374000, 0x4000))
        # The arena for code: two symbols, and their declarations.
        ld = plan.outputs(model, placed)["ram_plan.ld"]
        self.assertIn(f"ram_arena = 0x{sum(placed['stack']):08X};\n    ram_arena_end = 0x3FCD9800;\n", ld)
        self.assertIn("extern unsigned char ram_arena_end[];\n", header)
        # What ram.ld places has a fixed entry that the linker checks, with no gap between data and stack.
        # The parts for CPU1 are addresses alone, and one of them goes wherever there is room.
        linked = {b.name: b for b in model.buffers if not b.symbols and not b.grow}
        sends = {name: linked.pop(name) for name in ("core1", "send-high", "send-low")}
        self.assertEqual([n for n, b in sends.items() if b.at is None], ["send-low"])
        self.assertIn(f"ram_send_low = 0x{placed['send-low'][0]:08X};\n", ld)
        self.assertEqual(sorted(linked), ["ble", "portal-net", "resident-code", "resident-sram0", "small-state", "stack"])
        self.assertTrue(all(b.at is not None for b in linked.values()))
        self.assertEqual([n for n, b in linked.items() if not b.check], ["ble", "portal-net"])
        # The data begins where the resident code ends and leaves no gap above the window.
        self.assertEqual(placed["small-state"][0], sum(placed["resident-code"]))
        self.assertEqual(placed["small-state"][0], 0x3FC92000)
        self.assertEqual(sum(placed["small-state"]), placed["stack"][0])

    def test_arena_with_room(self):
        """A session with test data still has the size that was declared."""
        model = plan.load(TOOL.parent)
        product = plan.place(model)
        declared = next(b.size for b in model.buffers if b.name == "arena")
        for room in (1536, 5120):
            wider, placed = plan.widen(model, product, room)
            self.assertEqual(plan.check(wider, placed), [])
            self.assertEqual(plan.check_room(model, product, placed)[1], [])
            self.assertGreaterEqual(placed["arena"][1], declared)
            self.assertEqual(sum(placed["arena"]), sum(product["arena"]))
            # The end stays and the start moves up, by the linker's symbols.
            before, after = (dict(re.findall(r"(ram_arena\w*) = 0x([0-9A-F]+);", plan.outputs(m, p)["ram_plan.ld"]))
                             for m, p in ((model, product), (wider, placed)))
            self.assertEqual(int(after["ram_arena_end"], 16), int(before["ram_arena_end"], 16))
            self.assertEqual(int(after["ram_arena_end"], 16), sum(product["arena"]))
            self.assertGreater(int(after["ram_arena"], 16), int(before["ram_arena"], 16))


if __name__ == "__main__":
    unittest.main()
