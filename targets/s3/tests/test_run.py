"""Offline loader checks. A fake ROM exposes only the permitted commands."""
import contextlib
import io
import struct
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import run

OPTS = SimpleNamespace(port="fake", hold=0, expect_version="0.1.0-alpha.6", expect_apps=17)
BOOT = b"slots: SumiOS 0.1.0-alpha.6 from system_a,\napps: found 17 listed\nReturned from app_main"
REPORT = (b"@ready\nP008181b3 0000006c 00000001\n@first\nT00000001 00000002 00000003\n"
          b"F00112233 00000001 00000002\nR00fcfcfc 00000000 00fcfcfc\n"
          b"F00445566 00000001 00000002\n@interactive\n")


class ROM:
    ESP_RAM_BLOCK = 1024
    ESP_CMDS = {"MEM_END": 6}
    in_waiting = 1

    def __init__(self, report=REPORT, boot=BOOT):
        self._port = self
        self.report = report
        self.boot = boot
        self.resets = 0
        self.addresses = []

    def mem_begin(self, length, blocks, size, address):
        self.addresses.append(address)

    def mem_block(self, data, index):
        pass

    def command(self, cmd, args, wait_response, timeout):
        if cmd != 6 or args != struct.pack("<II", 0, run.IRAM + 12):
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
        self.enterContext(contextlib.redirect_stdout(io.StringIO()))
        self.enterContext(contextlib.redirect_stderr(io.StringIO()))

    def test_map(self):
        run.checked(True)
        for field in ("entry", "data", "overlap", "stack", "extra"):
            image = run.checked()
            data, code = sorted(image.segments, key=lambda s: s.addr)
            if field == "entry":
                image.entrypoint = run.DRAM
            elif field == "data":
                data.addr = 0x42000000
            elif field == "overlap":
                data.addr = run.IRAM - 0x6f0000
            elif field == "stack":
                code.data = bytes(4) + code.data[4:]
            else:
                image.segments.append(data)
            with patch.object(run.esptool.bin_image, "LoadFirmwareImage", return_value=image):
                with self.assertRaises(ValueError):
                    run.checked()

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
            0x0eb77f82, 0xe387e071, 0x817a96d1, 0x508a2bfd, 0x27b7f876, 0xd8e919c9,
        ])
        for demo in (False, True):
            series = expected[:1] if demo else expected
            report = REPORT[:REPORT.index(b"F0011")]
            for index, crc in enumerate(series):
                if run.NAMES[index] == "qr":
                    report += b"R00fcfcfc 00000000 00fcfcfc\n"
                report += b"F%08x 00000001 00000002\n" % crc
            self.session(ROM(report + b"@interactive\n"), run.checked(demo), series)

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


if __name__ == "__main__":
    unittest.main()
