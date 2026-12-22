"""The pass rule of results.py on a made up run."""
import contextlib
import io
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
    pixels("reference")
    add("panel", id=0x8181b3, madctl=0x48)
    add("corners", errors=0, error=0)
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

    def test_missing_lines_fail(self):
        for tag in ("panel", "pixel", "part", "scan", "rate", "time", "loss", "corners"):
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
