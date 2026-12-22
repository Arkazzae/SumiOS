"""The probe's rule and layout check, with injected faults. Needs no
toolchain and no device."""
import unittest

import layout
import parts
import results

GOOD = {
    "chip": dict(trims=0, reset=0x15, systimer=0x46000000, mhz=40),
    "clock": dict(sysclk=0xA8000, period=0xC, options=0x1C008000, conf=0x2100E408, gate=5, enable=4,
                  slaves=0x2101271, rtc=0, regulator=0),
    "pll": dict(zip((f"r{i:x}" for i in range(11)),
                    (0x18, 0x25, 0x50, 8, 0x6B, 0x80, 0x73, 0, 0xC3, 0x93, 3))),
    "supply": dict({f"r{i:x}": 0 for i in range(15)}, r4=0x9F, r6=0x9A, rd=0x42),
    "bandgap": dict({f"r{i}": 0 for i in range(9)}, r5=0x47, r6=0x49),
    "efuse": dict(major=1, minor=2, tested=23, bandgap=0x49, codes=0x1F1A),
    "lower": dict(done=1, good=1, rtc=0x9E, digital=0x99),
    "switch": dict(mhz=240, ticks=4000),
    "again": dict(mhz=240, ticks=10, cycles=60),
    "back": dict(good=1, mhz=40),
}
DIGESTS = {seed: results.digest(seed) for seed in results.SEEDS}


def run_log(change=None, loops=12):
    """A complete good run. `change(row)` edits one line's fields."""
    out, answers, turns = ["@clock"], iter(results.SEEDS), 0
    for tag, at in results.expected(loops):
        row = dict(GOOD.get(tag, {}), tag=tag, at=at)
        fast = at in ("fast", "after")
        if tag == "clock" and fast:
            row.update(sysclk=0xA8400, period=0xE, conf=0x2100E404)
        elif tag == "rate":
            row.update(ticks=3200010, cpu=(48000200 if fast else 8000040), apb=(16000060 if fast else 8000040))
        elif tag == "frames":
            row.update(seen=1000, ticks=16000100, cpu=240000900 if fast else 40000300)
        elif tag == "answer":
            seed = next(answers)
            row.update({f"d{i}": v for i, v in enumerate(DIGESTS[seed])}, seed=seed)
        elif tag == "loop":
            turns += 1
            row.update(ms=5000 * turns + 3, rounds=150 * turns, bad=0, least=7990000, most=7990300, pll=0xC3)
        if change:
            change(row)
        fields = " ".join(f"{k}={v:08x}" for k, v in row.items() if k not in ("tag", "at"))
        out.append(f"#{len(out) - 1:02x} {tag}" + (f" at={at}" if at else "") + f" {fields}")
    return ("\n".join(out) + f"\n@done lines={len(out) - 1:08x}\n").encode()


def edit(tag, at=None, **fields):
    def change(row):
        if row["tag"] == tag and (at is None or row["at"] == at):
            row.update(fields)
    return change


class Rule(unittest.TestCase):
    def wrong(self, change=None, fresh=False, **options):
        return results.judge(results.parse(run_log(change, **options)), fresh)

    def test_good(self):
        self.assertEqual(self.wrong(), [])
        self.assertEqual(self.wrong(fresh=True), [])

    def test_faults(self):
        for change in (
                edit("chip", mhz=0), edit("chip", reset=1), edit("efuse", codes=0), edit("efuse", codes=0x1C1C),
                edit("lower", good=0), edit("lower", digital=0x9A), edit("lower", done=0),
                edit("rate", "start", cpu=8020000), edit("rate", "fast", cpu=32000000),
                edit("rate", "fast", apb=8000040), edit("rate", "back", cpu=48000000),
                edit("rate", "fast", ticks=0), edit("frames", "fast", cpu=160000000),
                edit("frames", "back", seen=0), edit("answer", d3=1), edit("switch", mhz=80),
                edit("switch", ticks=200000), edit("again", cycles=90000), edit("clock", "fast", gate=6),
                edit("clock", "fast", sysclk=0xA8000), edit("clock", "after", slaves=0x2000),
                edit("clock", "fast", conf=0x2100E408), edit("pll", "fast", r8=0x43),
                edit("pll", "fast", r8=0xE3), edit("pll", "back", r8=3), edit("pll", "fast", r5=0x81),
                edit("pll", "after", r4=0x69), edit("supply", "fast", r6=0x99), edit("supply", "after", rd=0x4E),
                edit("supply", "start", r4=0x94), edit("loop", bad=1), edit("loop", pll=0xFFFFFFFF),
                edit("loop", most=8100000), edit("loop", rounds=1700), edit("loop", rounds=1900),
                edit("clock", "after", period=0xC), edit("back", good=0)):
            self.assertTrue(self.wrong(change), change.__closure__[2].cell_contents)
        self.assertTrue(self.wrong(loops=11))

    def test_a_fresh_start_may_differ(self):
        def change(row):
            edit("supply", "start", r4=0x94, r6=0x94, rd=0x4E)(row)
            edit("pll", "start", r2=0, r8=3)(row)
            edit("lower", done=0, good=0, rtc=0x94, digital=0x94)(row)
        self.assertEqual(self.wrong(change, fresh=True), [])
        self.assertTrue(self.wrong(change))

    def test_a_fresh_start_without_a_trim(self):
        """It may only go to 80 MHz, and must leave the supply alone."""
        def slow(row):
            edit("supply", r4=0x94, r6=0x94, rd=0x4E)(row)
            edit("bandgap", r5=7, r6=0x80)(row)
            edit("lower", done=0, good=0, rtc=0x94, digital=0x94)(row)
            edit("switch", mhz=80)(row)
            edit("again", mhz=80, cycles=30000)(row)
            for at in ("fast", "after"):
                edit("clock", at, period=0xC)(row)
                edit("rate", at, cpu=16000060)(row)
            edit("frames", "fast", cpu=80000300)(row)

        def also(change):
            return lambda row: (slow(row), change(row))
        self.assertEqual(self.wrong(slow, fresh=True, loops=0), [])
        self.assertTrue(self.wrong(slow, loops=0))
        for change in (edit("switch", mhz=240), edit("again", mhz=40), edit("supply", "fast", r6=0x9A),
                       edit("clock", "after", slaves=0), edit("bandgap", "back", r5=0x47),
                       edit("rate", "after", cpu=48000200), edit("clock", "fast", period=0xE)):
            self.assertTrue(self.wrong(also(change), fresh=True, loops=0))

    def test_another_trim_stops_the_run(self):
        log = b"@clock\n#00 chip trims=00000001\n#01 differs found=0000004b efuse=00000049\n@done lines=00000002\n"
        with self.assertRaisesRegex(results.Bad, "4b is in force, the eFuse says 49"):
            results.parse(log)

    def test_the_band_gap(self):
        def trims(start, later):
            def change(row):
                edit("chip", trims=1)(row)
                if row["tag"] == "bandgap":
                    row.update(start if row["at"] == "start" else later)
            return change
        self.assertEqual(self.wrong(trims(dict(r5=7, r6=0x80), {})), [])
        self.assertEqual(self.wrong(trims(dict(r6=0x4B), {})), [])
        self.assertTrue(self.wrong(trims({}, dict(r6=0x4B))))
        self.assertTrue(self.wrong(trims(dict(r5=7), dict(r5=7))))
        self.assertTrue(self.wrong(edit("bandgap", r5=7)))
        self.assertTrue(self.wrong(edit("bandgap", "start", r6=0x4B)))
        self.assertTrue(self.wrong(edit("bandgap", "after", r6=0x4B)))

    def test_broken_logs(self):
        good = run_log()
        for data in (b"", good[:-20], good.replace(b"#05 ", b"#06 "), good.replace(b"@done lines=", b"@done lines=1"),
                     good.replace(b"rate at=fast", b"rate at=soon"), good.replace(b"mhz=000000f0", b"mhz=f0")):
            with self.assertRaises(results.Bad):
                results.parse(data)


PARTS = {
    "chip": dict(reset=0x15, mhz=40),
    "switch": dict(mhz=240, sysclk=0xA8400, period=0xE),
    "bus": dict(keys=1, bad=0, codec=0x8311, sensor=0x24, us=250000),
    "card": dict(sectors=62333952, bad=0, us=240000, d0=1, d1=2),
    "flash": dict(cache=0, clock=0x30103, mode=0x2C2000, bad=0, us=230000, d0=3, d1=4),
    "random": dict(good=1, differ=1, us=8000),
}


def parts_log(change=None):
    out, seen = ["@parts", "#00 stage at=flash"], 0
    for tag, at in parts.expected():
        row = dict(PARTS[tag], tag=tag, at=at)
        if tag == "flash":
            row["cache"] = seen % 2
            seen += 1
            if at == "wire":
                row.update(clock=0x10001, us=130000)
        if change:
            change(row)
        fields = " ".join(f"{k}={v:08x}" for k, v in row.items() if k not in ("tag", "at"))
        out.append(f"#{len(out) - 1:02x} {tag}" + (f" at={at}" if at else "") + f" {fields}")
    return ("\n".join(out) + f"\n@done lines={len(out) - 1:08x}\n").encode()


class Parts(unittest.TestCase):
    def wrong(self, change=None):
        return parts.judge(parts.parse(parts_log(change)))

    def test_good(self):
        self.assertEqual(self.wrong(), [])
        self.assertEqual(self.wrong(edit("card", sectors=0, us=0)), [])

    def test_faults(self):
        for change in (
                edit("chip", mhz=80), edit("switch", mhz=80), edit("switch", period=0xC),
                edit("bus", "fast", keys=0), edit("bus", "fast", bad=1), edit("bus", "slow", codec=0),
                edit("bus", "fast", sensor=0xFF), edit("bus", "fast", us=90000), edit("bus", "fast", us=900000),
                edit("card", "fast", sectors=0), edit("card", "fast", d1=0), edit("card", "fast", bad=1),
                edit("card", "fast", us=90000), edit("flash", "fast", d0=0), edit("flash", "wire", d1=0),
                edit("flash", "slow", bad=1), edit("flash", "wire", clock=0x30103), edit("flash", "wire", us=230000),
                edit("random", "fast", good=0), edit("random", "slow", differ=0)):
            self.assertTrue(self.wrong(change), change.__closure__[2].cell_contents)

    def test_a_short_run(self):
        good = parts_log()
        with self.assertRaises(results.Bad):
            parts.parse(good[:good.index(b"switch")])
        with self.assertRaises(results.Bad):
            parts.parse(good.replace(b"#04 flash", b"#04 float"))


class Layout(unittest.TestCase):
    def test_addresses(self):
        for value in (0x600C0060, 0x60007054, 0x3FCA0000, 0x40380000, 240):
            self.assertIsNone(layout.address(value))
        for value in (0x60002000, 0x60007000, 0x600070CC, 0x40000A14, 0x60026000):
            self.assertTrue(layout.address(value))

    def test_no_flash_write(self):
        self.assertIsNone(layout.address(0x40000A20, "parts"))
        self.assertIsNone(layout.address(0x60025098, "parts"))
        self.assertIsNone(layout.address(0x60024000, "fast"))
        for image in layout.MORE:
            # Write, erase, unlock, and the registers that send a command.
            for value in (0x40000A14, 0x400009FC, 0x400009C0, 0x40000A08, 0x60002000, 0x60003000):
                self.assertTrue(layout.address(value, image))
        self.assertTrue(layout.letters(0x40006572))
        self.assertFalse(layout.letters(0x40000A14))

    def test_stores_to_efuse(self):
        read = ["40380000 <f>:", "40380003:\tffff81\tl32r\ta8, 4037fffc <x> (60007054 <y>)",
                "40380006:\t0888\tl32i.n\ta8, a8, 0"]
        self.assertEqual(layout.stores("\n".join(read + ["40380008:\t0889\ts32i.n\ta8, a8, 0"])), [])
        write = read[:2] + ["40380006:\t0999\ts32i.n\ta9, a8, 0"]
        self.assertEqual(len(layout.stores("\n".join(write))), 1)


if __name__ == "__main__":
    unittest.main()
