"""Exercise the POSIX USB transport using an actual terminal pair, without hardware."""
import os
import select
import threading
import unittest
from unittest.mock import patch

from test_s3_flash import Board
import s3_flash as flash
import s3_serial as wire

if os.name == "posix":
    import termios
    import s3_tty


@unittest.skipUnless(os.name == "posix", "uses POSIX terminals")
class Transport(unittest.TestCase):
    def setUp(self):
        master, slave = os.openpty()
        self.addCleanup(os.close, master)
        self.addCleanup(os.close, slave)
        self.master, self.path = master, os.ttyname(slave)
        # A PTY has no physical control pins. Data, buffering, timeouts
        # and the ROM replies below all pass through the real kernel driver.
        stub = patch.object(s3_tty, "signal")
        self.signal = stub.start()
        self.addCleanup(stub.stop)

    def test_raw(self):
        line = wire.open_line(self.path)
        with line:
            attrs = termios.tcgetattr(line.fd)
            self.assertEqual(attrs[4:6], [termios.B115200] * 2)
            payload = bytes(range(256))
            self.assertEqual(line.write(payload), len(payload))
            observed = bytearray()
            while len(observed) < len(payload):
                self.assertTrue(select.select([self.master], [], [], 1)[0])
                observed.extend(os.read(self.master, len(payload) - len(observed)))
            self.assertEqual(observed, payload)
            line.flush()
            os.write(self.master, payload)
            self.assertTrue(select.select([line.fd], [], [], 1)[0])
            self.assertGreater(line.in_waiting, 0)
            self.assertEqual(line.read(2), payload[:2])
            line.reset_input_buffer()
            self.assertEqual(line.read(0), b"")
            self.assertEqual(line.read(1), b"")
        self.assertIsNone(line.fd)
        line.close()

    def test_writes_are_complete_or_time_out(self):
        with wire.open_line(self.path, write_timeout=0.1) as line:
            with patch.object(s3_tty.os, "write", side_effect=[BlockingIOError(), 1, 2]) as write:
                self.assertEqual(line.write(b"xyz"), 3)
                self.assertEqual(bytes(write.call_args.args[1]), b"yz")
            with patch.object(s3_tty.select, "select", return_value=([], [], [])):
                with self.assertRaises(TimeoutError):
                    line.write(b"x")
            with patch.object(s3_tty.fcntl, "ioctl", return_value=b"\1\0\0\0"):
                with self.assertRaises(TimeoutError):
                    line.flush()

    def test_commands_and_identification(self):
        board = Board()
        board.reset_input_buffer()
        failures = []
        done = threading.Event()

        def run():
            packet = bytearray()
            try:
                while not done.is_set():
                    if not select.select([self.master], [], [], 0.1)[0]:
                        continue
                    for byte in os.read(self.master, 4096):
                        packet.append(byte)
                        if byte == 192 and len(packet) > 1:
                            board.write(bytes(packet))
                            packet.clear()
                            while board.input:
                                chunk = board.read(7)
                                if os.write(self.master, chunk) != len(chunk):
                                    raise RuntimeError("Short test write")
            except BaseException as error:
                failures.append(error)

        worker = threading.Thread(target=run, daemon=True)
        worker.start()
        try:
            flash.check(self.path)
        finally:
            done.set()
            worker.join(timeout=2)
        self.assertFalse(worker.is_alive())
        self.assertFalse(failures)
        self.assertEqual(board.ops[:4], [8, 20, 13, 11])
        self.assertEqual(board.ops[-1], 19)
        self.assertFalse(board.erases)
        commands = [args[1:] for args, _ in self.signal.call_args_list]
        dtr, rts = termios.TIOCM_DTR, termios.TIOCM_RTS
        self.assertEqual(commands[0], (dtr | rts, False))
        self.assertEqual(commands[1:-3], [
            (dtr, False), (rts, False), (dtr, True), (rts, False),
            (dtr, True), (rts, True), (dtr, False), (rts, True),
            (dtr, False), (rts, False)])
        self.assertEqual(commands[-3:], [(dtr, False), (rts, True), (rts, False)])


if __name__ == "__main__":
    unittest.main()
