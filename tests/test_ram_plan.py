"""The RAM planner, on made-up chips. Layouts are judged by rules written here again, not by the tool's."""
import contextlib
import io
import itertools
import json
import os
import random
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


def span(name, start, size, use=("data", "dma"), tested=True):
    return {"name": name, "start": f"0x{start:X}", "end": f"0x{start + size:X}", "use": list(use),
            "tested": tested, "note": ""}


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


def brute(files):
    """Try every address. Returns None if nothing fits, else the largest grow block (0 without one)."""
    buffers = files["buffers.json"]["buffers"]
    pairs = together(files)
    plain = [b for b in buffers if not b.get("grow")]
    growing = [b for b in buffers if b.get("grow")]
    places = {}
    for b in plain:
        blocks = block_of(files, b)
        starts = [int(b["at"], 16)] if "at" in b else sorted(set().union(*blocks))
        places[b["name"]] = [set(range(s, s + b["size"])) for s in starts
                             if not s % b["align"] and any(set(range(s, s + b["size"])) <= k for k in blocks)]
    best = None

    def grow_size(b, chosen):
        busy = set().union(*(chosen[n] for n in chosen if (b["name"], n) in pairs), set())
        longest = 0
        for block in block_of(files, b):
            run = 0
            for at in range(min(block), max(block) + 1):
                run = 0 if at in busy else run + 1 if run else int(not at % b["align"])
                longest = max(longest, run)
        return longest

    def walk(index, chosen):
        nonlocal best
        if index == len(plain):
            sizes = [grow_size(b, chosen) for b in growing]
            if all(s >= b["size"] for s, b in zip(sizes, growing)):
                best = max(best or 0, sum(sizes))
            return best is not None and not growing
        name = plain[index]["name"]
        for place in places[name]:
            if not any((name, n) in pairs and place & chosen[n] for n in chosen):
                if walk(index + 1, {**chosen, name: place}):
                    return True
        return False

    walk(0, {})
    return best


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
        self.assertEqual(ld.splitlines()[1:], ["ram_data = 0x3FCF0000;", "iram_early = 0x40374000;",
                                               "ram_late = 0x3FC8F000;", "iram_late = 0x4037F000;"])
        self.assertIn("unsigned char iram_late[RAM_LATE_SIZE];", header)
        self.assertNotIn("ram_early[", header.replace("iram_early[", ""))
        twice = ranges + [span("alias", 0x40378000, 0x100, use=["code"])]
        code, _, err = self.run_tool(case([buf("x", 1)], ranges=twice))
        self.assertEqual(code, 2)
        self.assertIn("same memory", err)

    def test_without(self):
        ranges = [span("low", BASE, 100), span("high", BASE + 200, 100)]
        files = case([buf("x", 80), buf("y", 80)], ranges=ranges)
        self.assertEqual(self.run_tool(files)[0], 0)
        code, _, err = self.run_tool(files, "--without", "high")
        self.assertEqual(code, 1)
        for part in ("without high", "mode no flags", "60 bytes missing", "x 80, y 80"):
            self.assertIn(part, err)
        pinned = case([buf("x", 80, at=f"0x{BASE + 200:X}")], ranges=ranges)
        self.assertEqual(self.run_tool(pinned, "--without", "high")[0], 1)
        self.assertEqual(self.run_tool(files, "--without", "nowhere")[0], 2)

    def test_five_largest(self):
        files = case([buf(f"b{i}", 100 + i * 40, ["a"]) for i in range(7)])
        code, _, err = self.run_tool(files)
        self.assertEqual(code, 1)
        self.assertIn("mode a: 540 bytes missing", err)
        self.assertIn("largest living buffers: b6 340, b5 300, b4 260, b3 220, b2 180\n", err)

    def test_order_alone_decides(self):
        """Largest first at the lowest address does not fit this; another order does."""
        files = case([buf("a", 4, ["a"]), buf("b", 5, ["b"]), buf("ab", 3, ["a", "b"])],
                     ranges=[span("one", BASE, 7), span("two", BASE + 10, 5)])
        self.assertIsNotNone(brute(files))
        self.layout(files)


class Exhaustive(Base):
    """Cases in which every greedy order fails, or gives a smaller block. Found by random search."""

    def test_finds_the_only_kind_of_fit(self):
        sizes = ((15, "a d", 8), (41, "a", 4), (42, "b", 1), (21, "c d", 8), (16, "b", 8), (5, "c", 16),
                 (46, "a b", 4))
        files = case([buf(f"b{i}", size, when.split(), align) for i, (size, when, align) in enumerate(sizes)]
                     + [buf("arena", 16, ["a"], grow=True)], flags="a b c d",
                     ranges=[span("one", 0x1000, 94), span("two", 0x10C8, 69), span("three", 0x1190, 41)])
        self.layout(files)

    def test_finds_the_largest_grow_block(self):
        sizes = ((11, "a c", 1), (16, "b", 4), (24, "c", 1), (18, "a", 4), (57, "b", 4), (32, "a", 1),
                 (21, "d", 8))
        files = case([buf(f"b{i}", size, when.split(), align) for i, (size, when, align) in enumerate(sizes)]
                     + [buf("arena", 18, ["a"], grow=True)], flags="a b c d", never=[("a", "b")],
                     ranges=[span("one", 0x1000, 110), span("two", 0x10C8, 62), span("three", 0x1190, 29)])
        self.assertEqual(self.layout(files)["arena"][1], 89)


class Grow(Base):
    def test_takes_what_is_left(self):
        files = case([buf("arena", 100, ["a"], grow=True), buf("keep", 100), buf("more", 50),
                      buf("off", 700, ["b"])], never=[("a", "b")])
        self.assertEqual(self.layout(files)["arena"][1], 850)

    def test_reports_the_bound(self):
        files = case([buf("arena", 10, grow=True), buf("keep", 100)])
        code, out, _ = self.run_tool(files)
        self.assertEqual(code, 0)
        self.assertIn("arena gets 900 bytes", out)
        self.assertIn("Upper bound for grow buffers 900, short of it by 0", out)

    def test_too_small(self):
        code, _, err = self.run_tool(case([buf("arena", 950, grow=True), buf("keep", 100)]))
        self.assertEqual(code, 1)
        self.assertIn("50 bytes missing", err)

    def test_many_buffers_stay_out_of_the_middle(self):
        files = case([buf("arena", 1, ["a"], grow=True)] + [buf(f"k{i}", 20) for i in range(12)])
        self.assertEqual(self.layout(files)["arena"][1], 1000 - 240)


class Against(Base):
    def test_random_small_cases(self):
        rng = random.Random(17)
        seen = {0: 0, 1: 0}
        grown = 0
        for number in range(300):
            ranges = [span("one", BASE, rng.randint(6, 12)),
                      span("two", BASE + 16, rng.randint(4, 8), use=rng.choice([["data"], ["data", "dma"]]))]
            holes = [hole("h", BASE + rng.randint(2, 6), 1)] if rng.random() < .3 else []
            buffers = []
            for i in range(rng.randint(2, 5)):
                buffers.append(buf(f"b{i}", rng.randint(1, 7), rng.sample("abc", rng.randint(1, 2)),
                                   align=rng.choice([1, 1, 2, 4]), dma=rng.random() < .2))
            if rng.random() < .4:
                buffers[0].update(grow=True, size=rng.randint(1, 3))
            files = case(buffers, ranges=ranges, holes=holes,
                         never=[("a", "b")] if rng.random() < .5 else [])
            if any(not any(b["when"][0] in m or b["when"][-1] in m for m in modes_of(files)) for b in buffers):
                continue
            best = brute(files)
            code, _, err = self.run_tool(files)
            self.assertEqual(code, 1 if best is None else 0, f"case {number}: {err}{files}")
            seen[code] += 1
            if best:
                placed = self.layout(files)
                self.assertEqual(sum(placed[b["name"]][1] for b in buffers if b.get("grow")), best,
                                 f"case {number}: {files}")
                grown += 1
        self.assertGreater(min(seen.values()), 50)
        self.assertGreater(grown, 50)


class Speed(Base):
    def test_hundred_buffers(self):
        rng = random.Random(3)
        buffers = [buf(f"b{i:02}", rng.randint(1, 60) * 16, rng.sample(["a", "b", "c", "d"], 1), align=16)
                   for i in range(99)]
        buffers.append(buf("arena", 16, ["a"], grow=True))
        files = case(buffers, ranges=[span("one", BASE, 40000), span("two", 0x20000, 20000)],
                     flags="a b c d", never=[("a", "b")])
        folder = self.folder(files)
        start = time.process_time()
        placed = plan.place(plan.load(folder))
        self.assertLess(time.process_time() - start, 2)
        self.assertEqual(plan.check(plan.load(folder), placed), [])

    def test_hundred_tight_buffers(self):
        """Little more room than must be alive: many greedy passes fail or fall short."""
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
        placed = plan.place(plan.load(folder))
        self.assertLess(time.process_time() - start, 2)
        self.assertEqual(plan.check(plan.load(folder), placed), [])

    def test_exhaustive_refusal(self):
        """Seven buffers that only just cannot fit: every arrangement has to be ruled out."""
        # Three of them are over half a range, so two ranges cannot hold them, though the sum fits.
        sizes = (51, 52, 53, 11, 12, 13, 6)
        files = case([buf(f"b{i}", s) for i, s in enumerate(sizes)] + [buf("arena", 1, grow=True)],
                     ranges=[span("one", BASE, 100), span("two", BASE + 200, 99)])
        folder = self.folder(files)
        start = time.process_time()
        with self.assertRaises(plan.NoFit):
            plan.place(plan.load(folder))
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
                ({"when": []}, "list of flags"), ({"when": ["z"]}, "unknown flag"),
                ({"when": ["always", "a"]}, "alone"), ({"dma": 1}, "true or false"),
                ({"use": "bss"}, "data or code"), ({"at": 4096}, "string"), ({"at": "4096"}, "string"),
                ({"at": f"0x{BASE + 1:X}", "align": 4}, "aligned"), ({"at": "0x10"}, "usable range"),
                ({"at": f"0x{BASE + 995:X}"}, "usable range"), ({"grow": True, "at": "0x1000"}, "fixed"),
                ({"symbols": ["p"]}, "object:section"), ({"symbols": "a:b"}, "list of strings"),
                ({"colour": 1}, "unknown key"), ({"why": 1}, "strings"), ({"rest": 1}, "true or false"),
                ({"rest": True, "symbols": ["a.o:.bss"]}, "no symbols"), ({"rest": True, "grow": True}, "cannot grow")):
            with self.subTest(change=change):
                self.refused(case([{**buf("x", 10), **change}]), "buffers.json: x:", reason)
        missing = buf("x", 10)
        del missing["why"]
        self.refused(case([missing]), "missing")
        self.refused(case([buf("x", 1, rest=True), buf("y", 1, rest=True)]), "y: a second rest")
        self.refused(case([buf("X_y", 1)]), "lower case")
        self.refused(case([buf("x", 1), buf("x", 1)]), "twice")
        self.refused(case([]), "entries")
        self.refused(case([buf("x", 1, ["a"])], never=[("a",)]), "alive in no allowed mode")
        self.refused(case([buf("x", 1, grow=True), buf("y", 1, grow=True)]), "grows")
        self.refused(case([buf("x", 9, at="0x1000"), buf("y", 9, at="0x1008")]), "overlaps x")
        self.refused(case([buf("x", 1, symbols=["1-a.o:.bss"]), buf("y", 1, symbols=["2-a.o:.bss"])]),
                     "already named by x")

    def test_modes(self):
        good = [buf("x", 1)]
        self.refused(case(good, one_of=[("z",)]), "unknown flag")
        self.refused(case(good, never=[()]), "list of flags")
        self.refused(case(good, needs={"z": ["a"]}), "needs.z")
        self.refused(case(good, never=[("a",)], one_of=[("a",)]), "no mode")
        self.refused(case(good, flags="always"), "flag name")

    def test_chip(self):
        good = [buf("x", 1)]
        self.refused(case(good, ranges=[span("r", BASE, 10), span("s", BASE + 9, 10)]), "chip.json: s", "overlaps")
        self.refused(case(good, ranges=[span("r", BASE, 0)]), "below")
        self.refused(case(good, ranges=[span("r", BASE, 10, use=["dram"])]), "use")
        self.refused(case(good, ranges=[span("r", BASE, 10)], holes=[hole("r", BASE, 1)]), "twice")

    def test_files(self):
        files = case([buf("x", 1)])
        for name in files:
            with self.subTest(name=name):
                self.refused({**files, name: "{"}, name)
                self.refused({k: v for k, v in files.items() if k != name}, name)
                self.refused({**files, name: {**files[name], "extra": 1}}, name, "unknown key")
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
        path = self.folder({"primary.map": text}) / "primary.map"

        def compared(budget):
            files = case([buf("others", budget, rest=True), buf("stray", 256, symbols=["*:.bss.stray"]),
                          buf("state", 128, symbols=["*:.bss.st"])],
                         ranges=[span("ram", BASE, 9000)])
            code, out, err = self.run_tool(files, "--map", str(path))
            self.assertEqual((code, err), (0, ""))
            self.assertIn(f"others: 275 bytes of small static data, budget {budget}\n", out)
            return out.split("\n\n")[1].splitlines()[1:]

        self.assertEqual(compared(275), ["  none"])
        self.assertEqual(compared(500), ["  none"])
        self.assertEqual(compared(274), ["  others: budget 274, map 275, +1"])
        # 256 bytes that nobody names are a finding of their own, not small static data.
        files = case([buf("others", 275, rest=True), buf("state", 128, symbols=["*:.bss.st"])],
                     ranges=[span("ram", BASE, 9000)])
        self.assertIn("others: 275 bytes", self.run_tool(files, "--map", str(path))[1])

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
                 ranges=[span("ram", BASE, 768, use=["data", "code"], tested=False)])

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
                            "_Static_assert(RAM_Z_SIZE == 8, \"z\");\n")
            subprocess.run(["cc", "-std=c17", "-Werror", "-Wall", "-fsyntax-only", str(unit)], check=True)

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

    def test_untested_ranges_are_marked(self):
        ranges = [span("sure", BASE, 100), span("rtc", BASE + 200, 100, tested=False)]
        code, out, _ = self.run_tool(case([buf("first", 100), buf("second", 100)], ranges=ranges))
        self.assertEqual(code, 0)
        lines = {line.split()[3]: line for line in out.splitlines() if line.startswith("0x")}
        self.assertNotIn("untested", lines["first"])
        self.assertIn("[untested rtc]", lines["second"])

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
        self.assertIn("untested ram", out)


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


if __name__ == "__main__":
    unittest.main()
