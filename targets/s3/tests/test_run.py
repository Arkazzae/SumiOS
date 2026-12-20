"""Offline loader checks. A fake ROM exposes only the permitted commands."""
import contextlib
import io
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import run

OPTS = SimpleNamespace(port="fake", hold=0, expect_version="0.1.0-alpha.6", expect_apps=17,
                       expect_native=False)
BOOT = b"slots: SumiOS 0.1.0-alpha.6 from system_a,\napps: found 17 listed\nReturned from app_main"
REPORT = (b"@ready\nP008181b3 0000006c 00000001\n@first\nT00000001 00000002 00000003\n"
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
            0xd8e919c9, 0x043f9cbc, 0x2eadabb3, 0xefd2ad3c, 0x17e590aa, 0xa4c90574,
            0x86379754, 0xe387e071, 0x817a96d1, 0x508a2bfd, 0x27b7f876, 0xd8e919c9,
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


if __name__ == "__main__":
    unittest.main()
