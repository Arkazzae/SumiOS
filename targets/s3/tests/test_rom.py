"""Wire-level tests with a simulated USB serial bridge. No pyserial or port."""
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import rom

SYNC = bytes.fromhex("c0 01 08 0400 07071220 00000000 c0")
INFO = bytes.fromhex("c0 01 14 1800 07071220") + bytes(12) + b"\x09" + bytes(11) + b"\xc0"
BEGIN = bytes.fromhex("c0 01 05 0400 00000000 00000000 c0")
DATA = bytes.fromhex("c0 01 07 0400 dbdc dbdd 0000 00000000 c0")


class Bridge:
    def __init__(self):
        self.responses = {8: b"ESP-ROM:esp32s3\n" + SYNC * 8, 20: INFO, 5: BEGIN, 7: DATA,
                          6: b"@ready\n"}
        self.writes = []
        self.states = []
        self.closed = False

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.closed = True

    def set_rts(self, rts):
        self.states.append((self.dtr, rts))

    rts = property(fset=set_rts)

    def reset_input_buffer(self):
        self.queue = b""

    def write(self, data):
        self.writes.append(data)
        self.queue += self.responses[data[2]]
        return len(data)

    def read(self, size):
        part, self.queue = self.queue[:size], self.queue[size:]
        return part


class Transport(unittest.TestCase):
    def setUp(self):
        self.line = Bridge()
        module = SimpleNamespace(Serial=lambda **kwargs: self.line)
        for mock in (patch.dict(sys.modules, serial=module), patch.object(rom.wire.time, "sleep")):
            mock.start()
            self.addCleanup(mock.stop)

    def test_download(self):
        with rom.connect("fake") as link:
            self.assertEqual(self.line.states[-5:], [(False, False), (True, False),
                                                    (True, True), (False, True), (False, False)])
            self.assertEqual(self.line.writes, [
                bytes.fromhex("c0 00 08 2400 00000000 07071220") + b"\x55" * 32 + b"\xc0",
                bytes.fromhex("c0 00 14 0000 00000000 c0")])
            link.mem_begin(4100, 2, 4096, rom.DRAM)
            link.mem_block(bytes(4096), 0)
            link.mem_block(b"\xc0\xdb\0\1", 1)
            self.assertEqual(self.line.writes[-3], bytes.fromhex(
                "c0 00 05 1000 00000000 04100000 02000000 00100000 0000ca3f c0"))
            self.assertEqual(self.line.writes[-1], bytes.fromhex(
                "c0 00 07 1400 f5000000 04000000 01000000 00000000 00000000 dbdc dbdd 0001 c0"))
            link.mem_begin(16, 1, 4096, rom.IRAM)
            link.mem_block(bytes(16), 0)
            with self.assertRaises(ValueError):
                link.start(rom.DRAM)
            link.start(rom.IRAM + 12)
            self.assertEqual(self.line.writes[-1], bytes.fromhex(
                "c0 00 06 0800 00000000 00000000 0c003840 c0"))
            self.assertEqual(link.port.read(7), b"@ready\n")
            with self.assertRaises(ValueError):
                link.start(rom.IRAM + 12)
            link.hard_reset()
        self.assertEqual(self.line.states[-2:], [(False, True), (False, False)])
        self.assertTrue(self.line.closed)

    def test_pair_requires_new_identification(self):
        with rom.connect("fake") as link:
            for attempt in range(2):
                if attempt:
                    link.identify()
                link.mem_begin(4, 1, 4096, rom.DRAM)
                with self.assertRaises(ValueError):
                    link.identify()
                link.mem_block(bytes(4), 0)
                link.mem_begin(16, 1, 4096, rom.IRAM)
                link.mem_block(bytes(16), 0)
                link.start(rom.IRAM + 12)
                self.assertEqual(link.port.read(7), b"@ready\n")
            self.line.responses[20] = INFO.replace(b"\x09", b"\x05")
            with self.assertRaises(RuntimeError):
                link.identify()
            with self.assertRaises(ValueError):
                link.mem_begin(4, 1, 4096, rom.DRAM)
        self.assertEqual([frame[2] for frame in self.line.writes],
                         [8, 20, 5, 7, 5, 7, 6] * 2 + [8, 20])

    def test_identification_required(self):
        for op, bad in [
                (8, bytes.fromhex("c0 01 08 0200 00000000 0000 c0") * 8),  # stub
                (8, bytes.fromhex("c0 01 08 0400 00000000 00000000 c0") * 8),
                (20, INFO.replace(b"\x09", b"\x05")),  # other chip
                (20, INFO[:9] + b"\x04" + INFO[10:]),  # secure download mode
                (20, INFO[:3] + b"\x14" + INFO[4:]),  # wrong length
                (20, DATA), (20, b"\xc0\xdb\x01\xc0"), (20, b"\xc0" + bytes(33))]:
            with self.subTest(op=op, bad=bad):
                self.line = Bridge()
                self.line.responses[op] = bad
                with self.assertRaises(RuntimeError), rom.connect("fake"):
                    self.fail("Accepted a bad response")
                self.assertTrue(self.line.closed)
                self.assertEqual(self.line.states[-2:], [(False, True), (False, False)])
                self.assertTrue(all(packet[2] in (8, 20) for packet in self.line.writes))

    def test_sync_timeout(self):
        self.line.responses[8] = b""
        with patch.object(rom.wire.time, "monotonic", side_effect=(i / 2 for i in range(10))), \
                self.assertRaises(TimeoutError), rom.connect("fake"):
            self.fail("Missing SYNC")
        self.assertEqual([packet[2] for packet in self.line.writes], [8, 8, 8])
        self.assertTrue(self.line.closed)

    def test_reject_out_of_order_or_failed_transfer(self):
        with rom.connect("fake") as link:
            with self.assertRaises(ValueError):
                rom._send(link.port, 2)  # FLASH_BEGIN
            for args in [(4, 1, 4096, 0x42000000), (65540, 17, 4096, rom.DRAM),
                         (4, 2, 4096, rom.DRAM), (3, 1, 4096, rom.DRAM)]:
                with self.assertRaises(ValueError):
                    link.mem_begin(*args)
            link.mem_begin(4, 1, 4096, rom.DRAM)
            with self.assertRaises(ValueError):
                link.mem_block(bytes(4), 1)
            with self.assertRaises(ValueError):
                link.mem_block(bytes(8), 0)
            with self.assertRaises(ValueError):
                link.mem_begin(16, 1, 4096, rom.IRAM)
            self.line.responses[7] = DATA[:-5] + bytes.fromhex("01 07 0000 c0")
            with self.assertRaisesRegex(RuntimeError, "failed"):
                link.mem_block(bytes(4), 0)
            with self.assertRaises(ValueError):
                link.start(rom.IRAM + 12)
        self.assertEqual([packet[2] for packet in self.line.writes], [8, 20, 5, 7])


if __name__ == "__main__":
    unittest.main()
