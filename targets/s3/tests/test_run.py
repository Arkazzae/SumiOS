"""Offline loader checks. A fake ROM exposes only the permitted commands."""
import contextlib
import io
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import run
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "boot"))
from emulator import run as emulator

OPTS = SimpleNamespace(port="fake", hold=0, expect_version="0.1.0-alpha.6", expect_apps=17,
                       expect_native=False)
BOOT = b"slots: SumiOS 0.1.0-alpha.6 from system_a,\napps: found 17 listed\nReturned from app_main"
REPORT = (b"@ready\nP008181b3 0000006c 00000001\n@first\n@display-dma\nT00000001 00000002 00000003\n"
          b"F00112233 00000001 00000002\nR00fcfcfc 00000000 00fcfcfc\n"
          b"F00445566 00000001 00000002\n@interactive\n@timer-ok\n")


class ROM:
    block_size = 1024
    in_waiting = 1

    def __init__(self, report=REPORT, boot=BOOT):
        self.port = self
        self.report = report
        self.boot = boot
        self.resets = 0
        self.addresses = []

    def mem_begin(self, length, blocks, size, address):
        self.addresses.append(address)

    def mem_block(self, data, index):
        pass

    def start(self, entry):
        if entry != run.IRAM + 12:
            raise AssertionError("Unexpected ROM command")
        if self.report is None:
            raise KeyboardInterrupt

    def hard_reset(self):
        self.resets += 1
        self.report = self.boot

    def read(self, size):
        if not self.report:
            raise AssertionError("No further input")
        result, self.report = self.report[:size], self.report[size:]
        return result


class Loader(unittest.TestCase):
    def setUp(self):
        stack = contextlib.ExitStack()
        self.addCleanup(stack.close)
        stack.enter_context(contextlib.redirect_stdout(io.StringIO()))
        stack.enter_context(contextlib.redirect_stderr(io.StringIO()))

    def test_invalid_image_stays_offline(self):
        broken = (run.OUT / "ram.bin").read_bytes()[:-1]
        with patch.object(Path, "read_bytes", return_value=broken), \
             patch.object(sys, "argv", ["run.py", "fake"]), patch.object(run, "session") as session:
            with self.assertRaises(ValueError):
                run.main()
            session.assert_not_called()

    def session(self, rom, image, expected=(0x112233, 0x445566)):
        with patch.object(run, "claim", return_value=contextlib.nullcontext()), \
             patch.object(run, "identify", return_value=contextlib.nullcontext(rom)) as identify:
            try:
                run.session(OPTS, image, list(expected))
            finally:
                identify.assert_called_once_with("fake")
                self.assertEqual(rom.resets, 1)

    def test_transfer(self):
        rom = ROM()
        self.session(rom, run.checked())
        self.assertCountEqual(rom.addresses, [run.DRAM, run.IRAM])

    def test_carousel_and_demo(self):
        expected = run.frames()
        self.assertEqual(expected, [
            0x08290992, 0x9a93e369, 0xd671e1af, 0xd11dc510, 0x7622a5ad, 0xcd3299c7,
            0x0df58a69, 0x50b4bd0e, 0xa85c3d75, 0x3e966bc8, 0x19ac869a, 0x08290992,
        ])
        for demo in (False, True):
            series = expected[:1] if demo else expected
            report = REPORT[:REPORT.index(b"F0011")]
            for index, crc in enumerate(series):
                if run.NAMES[index] == "qr":
                    report += b"R00fcfcfc 00000000 00fcfcfc\n"
                report += b"F%08x 00000001 00000002\n" % crc
            self.session(ROM(report + b"@interactive\n@timer-ok\n"), run.checked(demo), series)

    def test_idle_wake_and_heartbeats(self):
        with patch.object(OPTS, "hold", 2):
            rom = ROM(REPORT + b"@tick\n@tick\n")
            rom.in_waiting = 4096
            self.session(rom, run.checked())
            for truncated in (REPORT.split(b"@timer-ok")[0], REPORT + b"@tick\n"):
                with self.assertRaisesRegex(RuntimeError, "frame"):
                    self.session(ROM(truncated + b"!frame\n"), run.checked())
            with patch.object(run.time, "monotonic", side_effect=range(100)):
                with self.assertRaisesRegex(RuntimeError, "Missing"):
                    stalled = ROM(REPORT + b"@tick\n")
                    stalled.in_waiting = len(REPORT)
                    self.session(stalled, run.checked())

    def test_interrupted(self):
        with self.assertRaises(KeyboardInterrupt):
            self.session(ROM(None), run.checked())

    def test_bad_frame_or_panel(self):
        for token in (b"00112233", b"00fcfcfc", b"008181b3"):
            with self.assertRaises(RuntimeError):
                self.session(ROM(REPORT.replace(token, b"00000000")), run.checked())

    def test_fed_by_the_cpu(self):
        line = b"@display-dma\n"
        for report in (REPORT.replace(line, b"@display-cpu\n"),
                       REPORT.replace(b"F0044", b"@display-cpu 00000001 00000002\nF0044")):
            with self.assertRaisesRegex(RuntimeError, "fed by the CPU"):
                self.session(ROM(report), run.checked())
        with self.assertRaisesRegex(RuntimeError, "Missing display line"):
            self.session(ROM(REPORT.replace(line, b"")), run.checked())
        # Also when the way changes while the desktop runs.
        with patch.object(OPTS, "hold", 2), self.assertRaisesRegex(RuntimeError, "fed by the CPU"):
            self.session(ROM(REPORT + b"@tick\n@display-cpu 00000001 00000002\n@tick\n"), run.checked())

    def test_restore_only(self):
        rom = ROM()
        self.session(rom, None)
        self.assertEqual(rom.addresses, [])
        for token in (b"17", b"system_a", b"alpha.6"):
            with self.assertRaises(RuntimeError):
                self.session(ROM(boot=BOOT.replace(token, b"wrong")), None)

    def test_native_restore(self):
        with patch.object(OPTS, "expect_native", True):
            rom = ROM(boot=b"@sumios-s3-running\n")
            self.session(rom, None)
            self.assertEqual(rom.addresses, [])
            with self.assertRaisesRegex(RuntimeError, "rescue"):
                self.session(ROM(boot=b"@sumios-s3-recovery\n"), None)
            with patch.object(run.time, "monotonic", side_effect=[0, 0, 16]):
                with self.assertRaisesRegex(RuntimeError, "Missing"):
                    self.session(ROM(boot=BOOT), None)
        with patch.object(sys, "argv", ["run.py", "fake", "--expect-native", "--expect-apps", "17"]):
            with self.assertRaises(SystemExit):
                run.main()


class StackDepth(unittest.TestCase):
    """The "K" lines of the emulator's boots."""
    FIRST = b"K00001000 00000000 00000000\n"
    END = b"K00002800 00000001 00000000\r\n"

    def test_deepest_of_each_moment(self):
        trace = b"@ready\n" + self.FIRST + b"F00112233\n" + self.END + b"K00000800 00000000 00000000\n@done\n"
        self.assertEqual(emulator.stack_depths(trace, (0, 1)), {0: 0x1000, 1: 10240})
        self.assertEqual(emulator.stack_depths(b"@ready\n"), {})

    def test_missing_line(self):
        for trace, required in ((b"@ready\n", (0,)), (self.FIRST, (0, 1)), (self.END, (0, 1)),
                                (b"@ready\nK00001000 00000000 00000000", (0,))):
            with self.subTest(trace=trace), self.assertRaisesRegex(RuntimeError, "Missing stack"):
                emulator.stack_depths(trace, required)

    def test_over_the_limit(self):
        self.assertEqual(emulator.STACK_LIMIT, 10240)
        for used in (10241, 12288):
            line = b"K%08x 00000001 00000000\n" % used
            for trace in (self.FIRST + line, line + self.FIRST):
                with self.subTest(trace=trace), self.assertRaisesRegex(RuntimeError, "over 10240"):
                    emulator.stack_depths(trace)

    def test_damaged_line(self):
        for line in (b"K0000100 00000000 00000000", b"K00001000 00000002 00000000",
                     b"K00001000 00000000", b"K00001000 00000000 00000000 ", b"K0000100g 00000000 00000000",
                     b"K00000000 00000000 00000000", b"K00001000 00000000 00000000K", b"K"):
            with self.subTest(line=line), self.assertRaisesRegex(RuntimeError, "Damaged"):
                emulator.stack_depths(line + b"\n" + self.FIRST)

    def boot(self, trace, **options):
        """emulator.boot with the trace of an emulator that never ran."""
        with tempfile.TemporaryDirectory() as work:
            with open(Path(work) / "a.raw", "wb") as disk:
                disk.truncate(8 * 1024 * 1024)
            out = io.StringIO()
            with patch.object(emulator.subprocess, "Popen"), \
                 patch.object(emulator, "check_uart", return_value=trace), contextlib.redirect_stdout(out):
                emulator.boot("qemu", Path(work), "a.raw", [], **options)
            return out.getvalue()

    def test_boot_checks_and_prints(self):
        self.assertIn("deepest use 10240 of 12288", self.boot(self.FIRST + self.END, stack=(0, 1)))
        with self.assertRaisesRegex(RuntimeError, "Missing stack"):
            self.boot(self.FIRST, stack=(0, 1))
        with self.assertRaisesRegex(RuntimeError, "over"):
            self.boot(b"K00002801 00000000 00000000\n")

    def test_sessions_ask_for_their_lines(self):
        for startup, stack in ((["@apps 2"], (0, 1)), ([], ())):
            with tempfile.TemporaryDirectory() as work:
                with open(Path(work) / "session.raw", "wb") as disk:
                    disk.truncate(8 * 1024 * 1024)
                with patch.object(emulator, "boot", side_effect=KeyboardInterrupt) as boot, \
                     self.assertRaises(KeyboardInterrupt):
                    emulator.persistence("qemu", Path(work), startup, startup)
                self.assertEqual(boot.call_args.kwargs["stack"], stack)


if __name__ == "__main__":
    unittest.main()
