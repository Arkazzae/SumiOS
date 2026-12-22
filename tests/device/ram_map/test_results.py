"""The parser's verdict and the layout rules, with injected faults. Needs no
toolchain and no device."""
import unittest

import layout
import results

GOOD_DCTRL = {32: 0x09, 64: 0x0d}
GOOD_ICTRL = {16: 0x09, 32: 0x0d}


def run_log(change=None, device=None):
    """A complete good run. `change(row)` edits one line's fields."""
    out = ["@ram-map"]

    def emit(tag, fields):
        row = dict(fields, tag=tag)
        if change:
            change(row)
        text = " ".join(f"{k}={v if isinstance(v, str) else format(v, '08x')}"
                        for k, v in row.items() if k != "tag")
        out.append(f"#{len(out) - 1:02x} {row['tag']} {text}".rstrip())

    for tag, phase, r, kind in results.expected():
        fields = {}
        if phase:
            fields["what" if tag == "time" else "phase"] = phase
        if r:
            fields["r"] = r
        if kind is not None:
            fields["kind"] = kind
        if tag == "own":
            fields["overlap"] = 0
        elif tag == "self":
            fields.update(before=5, after=5)
        elif tag == "cache":
            i, d = results.MODES[phase]
            fields.update(dctrl=GOOD_DCTRL[d], ictrl=GOOD_ICTRL[i])
        elif tag == "work":
            fields.update(dmiss=20000, preloads=64, done=64, refused=0)
        elif tag == "stress":
            hit = (phase, r) in (("data64", "high"), ("instr32", "sram0"))
            fields["errors"] = 100 if hit else 0
        elif tag in ("mem", "alias"):
            fields["errors"] = 0
        elif tag == "funcs":
            fields.update(found=80, sets16=50, enough=0)
        elif tag == "time":
            fields.update(n=256, cmed=300, cmax=900, wmed=3, wmax=5, base=2)
        elif tag == "chip":
            fields.update(mhz=40, reset=21)
        elif tag == "spi":
            fields.update(clock=1, coreclk=0)
        elif tag == "verdict":
            fields.update(device or {name: "passed" for name in results.RANGES})
        emit(tag, fields)
        if tag == "flash":
            emit("stage", {"at": "scan"})
    out.append(f"@done lines={len(out) - 1:08x}")
    return "\n".join(out) + "\n"


def edit(tag, phase=None, r=None, **fields):
    def change(row):
        if (row["tag"] == tag and (phase is None or row.get("phase") == phase)
                and (r is None or row.get("r") == r)):
            row.update(fields)
    return change


def rearranged(change):
    """The good run with its numbered lines changed, then numbered and counted
    again, so that only the list of expected lines can tell."""
    rows = [line.split(" ", 1)[1] for line in run_log().split("\n")[1:-2]]
    change(rows)
    out = ["@ram-map"] + [f"#{i:02x} {row}" for i, row in enumerate(rows)]
    return "\n".join(out + [f"@done lines={len(rows):08x}"]) + "\n"


def position(rows, start):
    return next(i for i, row in enumerate(rows) if row.startswith(start))


class Parser(unittest.TestCase):
    def failed(self, text):
        verdict = results.judge(results.parse(text))
        return {name for name, why in verdict.items() if why != "passed"}

    def test_good_run(self):
        self.assertEqual(self.failed(run_log()), set())
        noisy = "rom noise\n@ram-map\n" + run_log().split("\n", 1)[1].replace("\n", "\r\n")
        self.assertEqual(self.failed(noisy), set())

    def test_missing_line(self):
        rows = run_log().split("\n")
        for i in (1, 9, len(rows) - 3):
            with self.assertRaisesRegex(results.Bad, "missing|sent"):
                results.parse("\n".join(rows[:i] + rows[i + 1:]))

    def test_truncated(self):
        text = run_log()
        for end in (len(text) // 2, text.index("@done"), len(text) - 1):
            with self.assertRaisesRegex(results.Bad, "truncated"):
                results.parse(text[:end])
        with self.assertRaisesRegex(results.Bad, "no @ram-map"):
            results.parse("")

    def test_done_count_and_garbage(self):
        with self.assertRaisesRegex(results.Bad, "sent"):
            results.parse(run_log().replace("@done lines=0", "@done lines=1"))
        with self.assertRaisesRegex(results.Bad, "unreadable"):
            results.parse(run_log().replace("errors=00000000", "errors=0000", 1))

    def test_abort(self):
        text = "@ram-map\n#00 stage at=flash-read\n#01 abort reason=no-image\n"
        with self.assertRaisesRegex(results.Bad, "no-image after flash-read"):
            results.parse(text)

    # In these the synthetic probe claims every range passed, so only the
    # host's own rule can fail them.
    def test_one_range_changed(self):
        for tag, phase in (("stress", "worked"), ("stress", "switch"), ("stress", "data64"),
                           ("mem", None)):
            self.assertEqual(self.failed(run_log(edit(tag, phase, "low", errors=1))), {"low"})
        self.assertEqual(self.failed(run_log(edit("alias", errors=1))), {"low"})

    def test_controls_must_damage(self):
        self.assertEqual(self.failed(run_log(edit("stress", "data64", "high", errors=0))),
                         set(results.RANGES))
        self.assertEqual(self.failed(run_log(edit("stress", "instr32", "sram0", errors=0))),
                         {"sram0"})

    def test_common_faults(self):
        for change in (edit("work", "work-a", dmiss=10), edit("work", "work-b", done=63),
                       edit("work", "restored", refused=1), edit("own", overlap=1),
                       edit("self", after=6), edit("cache", "set", dctrl=GOOD_DCTRL[64]),
                       edit("cache", "instr32", ictrl=GOOD_ICTRL[16])):
            self.assertEqual(self.failed(run_log(change)), set(results.RANGES))

    def test_cache_mode_bits(self):
        # 32 KB data and 16 KB instruction cache, enabled, 32-byte lines,
        # with one thing wrong at a time.
        for field, value in (("dctrl", 0x08), ("ictrl", 0x08), ("dctrl", 0x01),
                             ("dctrl", 0x11), ("ictrl", 0x01)):
            with self.subTest(field=field, value=value):
                text = run_log(edit("cache", "set", **{field: value}))
                verdict = results.judge(results.parse(text))
                for name in results.RANGES:
                    self.assertIn("cache mode wrong in set", verdict[name])

    def test_line_list(self):
        self.assertEqual(rearranged(lambda rows: None), run_log())

        def drop(rows):
            del rows[position(rows, "alias ")]

        def swap(rows):
            i = position(rows, "time what=data")
            rows[i], rows[i + 1] = rows[i + 1], rows[i]

        def repeat(rows):
            i = position(rows, "funcs ")
            rows.insert(i, rows[i])

        for change, message in ((drop, "missing lines"), (swap, "out of order or repeated"),
                                (repeat, "out of order or repeated")):
            with self.subTest(change.__name__):
                with self.assertRaisesRegex(results.Bad, message):
                    results.parse(rearranged(change))

    def test_probe_and_host_must_agree(self):
        said = dict.fromkeys(results.RANGES, "passed") | {"low": "failed"}
        self.assertEqual(self.failed(run_log(device=said)), {"low"})
        self.assertEqual(self.failed(run_log(edit("stress", "worked", "high", errors=2))), {"high"})

    def test_report_raises(self):
        with self.assertRaises(RuntimeError):
            results.report(run_log(edit("alias", errors=1)))


class Layout(unittest.TestCase):
    def test_ranges(self):
        spans = layout.ranges()
        self.assertEqual([s[1:] for s in spans][:2],
                         [(0x40374000, 0x40378000), (0x3fc88000, 0x3fc90000)])
        good = [(".text", 0x40380000, 0x4000), (".data", 0x3fca0000, 0x100)]
        self.assertEqual(layout.placement(good, spans), [])
        for bad in ((0x3fc8f000, 16), (0x4037c000, 16), (0x3fce7000, 16), (0x3fcf0000, 4),
                    (0x40374000, 4), (0x3fcbfff0, 0x20)):
            self.assertTrue(layout.placement([("x", *bad)], spans), bad)

    def test_addresses(self):
        for allowed in (0x60038000, 0x600c4060, 0x600c57fc, 0x60003014, 0x40001a28, 0x40380000,
                        0x85ebca6b):
            self.assertIsNone(layout.address(allowed), hex(allowed))
        for refused in (0x60002000, 0x60003000, 0x60003004, 0x60007000, 0x600c1004, 0x600d0000,
                        0x600ce000, 0x60026000, 0x400009fc, 0x40000a14):
            self.assertIsNotNone(layout.address(refused), hex(refused))

    def test_literals(self):
        blob = bytes(4) + (0x60002000).to_bytes(4, "little")
        listing = "40380008:\tfffe81        \tl32r\ta8, 40380004 <x>\n"
        self.assertEqual(list(layout.literals(listing, [(0x40380000, blob)])), [0x60002000])
        self.assertEqual(list(layout.words(blob, 0x40380000)), [0, 0x60002000])


if __name__ == "__main__":
    unittest.main()
