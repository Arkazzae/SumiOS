"""The pass rule of results.py on a made up run."""
import contextlib
import io
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from results import Bad, judge, parse, report

REFERENCE = {"tl": 0xfcfcfc, "tr": 0xfc0000, "bl": 0x00fc00, "br": 0x0000fc, "mid": 0}


def run():
    rows = []

    def add(tag, **fields):
        rows.append((tag, fields))

    def pixels(phase):
        for at, raw in REFERENCE.items():
            add("pixel", phase=phase, at=at, raw=raw)

    add("chip", reset=21, sysclk=0, cpuper=0, mhz=40)
    add("stage", at="panel")
    add("panel", id=0x8181b3, madctl=0x6c)
    add("time", what="draw", n=20, total=20 * 26500 * 40, longest=1070000, errors=0)
    pixels("reference")
    add("panel", id=0x8181b3, madctl=0x48)
    add("corners", errors=0, error=0)
    add("way", at="first", cpu=0)
    pixels("strips")
    add("part", errors=0, before=0, first=0xfcfcfc, last=0xfcfcfc, after=0)
    add("scan", n=400, min=14, max=333, ones=25, bad=0, read=2200, longest=2400)
    add("rate", lines=103, cycles=103 * 49 * 40)
    for what in ("trivial", "real"):
        for strips in (2, 3, 4):
            add("time", what=what, strips=strips, n=60, atonce=50, total=60 * 14000 * 40,
                longest=600000, waited=1000, composed=1000, refresh=1000, window=5000,
                errors=0, error=0)
            add("int", what=what, spi=0x1000, dma=0xb)
    add("loss", when="idle", errors=0, error=0, us=0)
    add("loss", when="flight", errors=1, error=2, us=30)
    add("loss", when="after", errors=0, error=0, us=0)
    pixels("recovered")
    add("panel", id=0x8181b3, madctl=0x6c)
    add("way", at="last", cpu=0)
    add("way", at="change", cpu=1)
    add("cpu", lost1=2, again1=1, early=0, lost2=2, again2=1, bycpu=1, errors=0, error=0)
    pixels("cpu")
    add("time", what="cpu", strips=2, n=20, total=20 * 27000 * 40, longest=1100000, errors=0, error=0)
    return rows


def log(rows):
    out, number = ["ESP-ROM", "@display"], 0
    for tag, fields in rows:
        text = " ".join(f"{k}={v}" if isinstance(v, str) else f"{k}={v:08x}" for k, v in fields.items())
        out.append(f"#{number:02x} {tag} {text}")
        number += 1
    out.append(f"@done lines={number:08x}")
    return ("\n".join(out) + "\n").encode()


class Rule(unittest.TestCase):
    def reasons(self, change, tag, **match):
        rows = run()
        row = next(f for t, f in rows if t == tag and all(f.get(k) == v for k, v in match.items()))
        row.update(change)
        return judge(parse(log(rows)))

    def test_passes(self):
        self.assertEqual(judge(parse(log(run()))), [])
        with contextlib.redirect_stdout(io.StringIO()) as out:
            report(log(run()))
        self.assertIn("passed", out.getvalue())

    def test_at_full_speed(self):
        """The same microseconds, six times the cycles."""
        rows = run()
        for tag, fields in rows:
            for key in ("total", "longest", "cycles", "read", "window"):
                if key in fields:
                    fields[key] *= 6
            if tag == "chip":
                fields["mhz"] = 240
        self.assertEqual(judge(parse(log(rows)), 240), [])
        self.assertTrue(judge(parse(log(rows))))
        self.assertTrue(judge(parse(log(run())), 240))

    def test_each_rule_fails(self):
        cases = [
            ({"mhz": 80}, "chip", {}),
            ({"madctl": 0x6c}, "panel", {"madctl": 0x48}),
            ({"raw": 0}, "pixel", {"phase": "reference", "at": "tl"}),
            ({"raw": 0xfcfcfc}, "pixel", {"phase": "reference", "at": "br"}),
            ({"raw": 0}, "pixel", {"phase": "strips", "at": "br"}),
            ({"raw": 0}, "pixel", {"phase": "recovered", "at": "tr"}),
            ({"errors": 1, "error": 4}, "corners", {}),
            ({"after": 0xfcfcfc}, "part", {}),
            ({"first": 0}, "part", {}),
            ({"bad": 1}, "scan", {}),
            ({"max": 100}, "scan", {}),
            ({"lines": 60}, "rate", {}),
            ({"errors": 1, "error": 1}, "time", {"what": "real", "strips": 3}),
            ({"total": 60 * 26000 * 40}, "time", {"what": "trivial"}),
            ({"total": 60 * 9000 * 40}, "time", {"what": "trivial"}),
            ({"n": 1}, "time", {"what": "trivial"}),
            ({"window": 40000}, "time", {"what": "real"}),
            ({"errors": 1, "error": 2}, "loss", {"when": "idle"}),
            ({"errors": 0, "error": 0}, "loss", {"when": "flight"}),
            ({"error": 1}, "loss", {"when": "flight"}),
            ({"us": 20000}, "loss", {"when": "flight"}),
            ({"errors": 1, "error": 8}, "loss", {"when": "after"}),
            ({"raw": 0}, "pixel", {"phase": "cpu", "at": "bl"}),
        ]
        for change, tag, match in cases:
            with self.subTest(change=change, tag=tag, **match):
                self.assertTrue(self.reasons(change, tag, **match))

    def test_faults_are_printed_and_not_judged(self):
        rows = run()
        rows.insert(-1, ("fault", {"at": "real", "code": 4, "spi": 0x41002, "dma": 0x2, "wire": 0}))
        self.assertEqual(judge(parse(log(rows))), [])
        with contextlib.redirect_stdout(io.StringIO()) as out:
            report(log(rows))
        self.assertIn("fault at real, code 4, transfer over: SPI_DMA_INT_RAW 00041002 "
                      "(1 DMA out FIFO empty, 12 transfer done, 18 TX FIFO read empty), "
                      "OUT_INT_RAW 00000002 (1 EOF)", out.getvalue())

    def test_slow_real_scene_is_only_reported(self):
        self.assertEqual(self.reasons({"total": 60 * 45000 * 40}, "time", what="real"), [])

    def test_each_condition_has_its_own_reason(self):
        """A bad log for one condition, so that no other rule can cover it."""
        reference = "the reference picture does not read back as white and black"
        part = "a part of the picture did not land in its own columns"
        cases = [
            # rows to change, the change, the only reason
            ("panel", {"madctl": 0x48}, {"id": 0x8181b2}, "panel 8181b2 MADCTL 48"),
            ("pixel", {"at": "tl"}, {"raw": 0xf8f8f8}, reference),
            ("pixel", {"at": "mid"}, {"raw": 0x040404}, reference),
            ("pixel", {"at": "br"}, {"raw": REFERENCE["bl"]}, "the reference corners do not differ"),
            ("part", {}, {"before": 0xfcfcfc}, part),
            ("part", {}, {"last": 0}, part),
            ("time", {"what": "real", "strips": 4}, {"n": 59}, "59 pictures instead of 60"),
            ("loss", {"when": "flight"}, {"errors": 2}, "failed=2 error 2"),
            ("way", {"at": "first"}, {"cpu": 1}, "before the last stage (first)"),
            ("way", {"at": "last"}, {"cpu": 1}, "before the last stage (last)"),
            ("cpu", {}, {"lost1": 0}, "the first loss was not reported"),
            ("cpu", {}, {"again1": 0}, "refused after one loss"),
            ("cpu", {}, {"early": 1}, "one loss was enough"),
            ("cpu", {}, {"lost2": 4}, "the second loss was not reported"),
            ("cpu", {}, {"again2": 0}, "refused after two losses"),
            ("cpu", {}, {"bycpu": 0}, "did not lead to the CPU's way"),
            ("cpu", {}, {"errors": 1}, "the first picture by the CPU failed"),
            ("time", {"what": "cpu"}, {"errors": 1, "error": 16}, "by the CPU: error 10"),
            ("time", {"what": "cpu"}, {"n": 19}, "19 pictures instead of 20"),
            ("time", {"what": "cpu"}, {"total": 20 * 25999 * 40}, "faster than the wire"),
            ("time", {"what": "cpu"}, {"total": 20 * 26500 * 40 * 106 // 100}, "1.060 times s3_panel_draw"),
            ("time", {"what": "draw"}, {"n": 19}, "s3_panel_draw: 19 pictures instead of 20"),
            ("time", {"what": "draw"}, {"errors": 1}, "s3_panel_draw: 1 errors"),
        ]
        for tag, match, change, reason in cases:
            rows = run()
            # A pixel changes in every phase, so the pictures still agree.
            for t, fields in rows:
                if t == tag and all(fields.get(k) == v for k, v in match.items()):
                    fields.update(change)
            with self.subTest(tag=tag, **change):
                why = judge(parse(log(rows)))
                self.assertEqual(len(why), 1, why)
                self.assertIn(reason, why[0])

    def test_the_cpu_against_draw(self):
        cpu = {"what": "cpu"}
        for total in (20 * 26000 * 40, 20 * 26500 * 40 * 105 // 100):
            self.assertEqual(self.reasons({"total": total}, "time", **cpu), [])
        # No absolute limit above: only s3_panel_draw's.
        rows = run()
        for tag, fields in rows:
            if tag == "time" and fields["what"] in ("draw", "cpu"):
                fields["total"] = 20 * 40000 * 40
        self.assertEqual(judge(parse(log(rows))), [])
        with contextlib.redirect_stdout(io.StringIO()) as out:
            report(log(run()))
        self.assertIn("s3_panel_draw: 26500 us a picture", out.getvalue())
        self.assertIn("by the CPU: 27000 us a picture", out.getvalue())
        self.assertIn("by the CPU / s3_panel_draw: 1.019", out.getvalue())
        rows = [r for r in run() if not (r[0] == "time" and r[1]["what"] == "draw")]
        why = judge(parse(log(rows)))
        self.assertEqual(len(why), 1, why)
        self.assertIn("0 time lines", why[0])
        self.assertIn("draw", why[0])

    def test_a_late_change_fails(self):
        """A change that only its own line tells of."""
        rows = run()
        at = next(i for i, (t, _) in enumerate(rows) if t == "loss")
        rows.insert(at, ("way", {"at": "change", "cpu": 1}))
        why = judge(parse(log(rows)))
        self.assertEqual(why, ["the DMA's way was left before the last stage (change)"])

    def test_line_count(self):
        whole = log(run())
        count = len(run())
        wrong = whole.replace(f"@done lines={count:08x}".encode(), f"@done lines={count + 1:08x}".encode())
        self.assertNotEqual(wrong, whole)
        with self.assertRaisesRegex(Bad, "lines received"):
            parse(wrong)

    def test_a_reason_fails_the_run(self):
        rows = run()
        next(f for t, f in rows if t == "chip")["mhz"] = 80
        with contextlib.redirect_stdout(io.StringIO()), self.assertRaises(RuntimeError):
            report(log(rows))
        script = Path(__file__).with_name("results.py")
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "log"
            for data, passes in ((log(run()), True), (log(rows), False)):
                path.write_bytes(data)
                done = subprocess.run([sys.executable, "-B", script, path], capture_output=True)
                self.assertEqual(done.returncode == 0, passes, done.stderr)

    def test_missing_lines_fail(self):
        for tag in ("panel", "pixel", "part", "scan", "rate", "time", "loss", "corners", "way", "cpu"):
            rows = run()
            if tag == "rate":
                rows = [r for r in rows if r[0] != tag]
            else:
                rows.remove(next(r for r in rows if r[0] == tag))
            with self.subTest(tag=tag):
                self.assertTrue(judge(parse(log(rows))))

    def test_broken_logs(self):
        whole = log(run())
        for data in (b"", whole.replace(b"@done", b"@gone"), whole[:len(whole) // 2],
                     whole.replace(b"#05 ", b"#06 ", 1),
                     b"@display\n#00 abort reason=start\n@done lines=00000001\n"):
            with self.subTest(data=data[:40]), self.assertRaises(Bad):
                parse(data)


if __name__ == "__main__":
    unittest.main()
