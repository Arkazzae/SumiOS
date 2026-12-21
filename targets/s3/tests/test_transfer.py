"""The unmodified serial client against the C parser, FAT, SHA and app install."""
from contextlib import redirect_stdout
from hashlib import sha256
from io import StringIO
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/portal_usb"))
import transfer as usb
from apps.build import HEADER, MAGIC, FORMAT

APP = HEADER.pack(MAGIC, FORMAT, HEADER.size, 2048, 0, 4, 0, 0, 0, 0, 0, b"sample", b"Sample",
                  b"", 0, 0, 0).ljust(2048, b"+")
DIGEST = sha256(APP).digest()
OFFICIAL = struct.pack("<16sI32s", b"sample", len(APP), DIGEST)


class Port:
    def __init__(self, path):
        self.p = subprocess.Popen([path], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.p.stdin.write(OFFICIAL)
        self.command = b"N"
        self.damage = None

    def close(self):
        self.p.stdin.close()
        self.p.stdout.close()
        if self.p.wait(timeout=5):
            raise AssertionError("C fixture failed")

    def write(self, data):
        self.p.stdin.write(self.command + struct.pack("<H", len(data)) + data)
        self.p.stdin.flush()
        self.command = b"N"
        n, self.state, self.error, self.staged, code = struct.unpack(
            "<HBBB6s", self.p.stdout.read(11))
        self.output = self.p.stdout.read(n)
        if self.state == 3 and data[4] in (usb.PUT, usb.GET, usb.APP):
            if code.decode() != usb.fingerprint(data):
                raise AssertionError("Different confirmation codes")
        if self.damage == data[4]:
            self.output = self.output[:-1] + bytes([self.output[-1] ^ 1])
        return len(data)

    def read(self, size):
        if not self.output:
            raise TimeoutError("No reply")
        n = min(size, 3)
        data, self.output = self.output[:n], self.output[n:]
        return data


class Transfers(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.path = Path(temp.name) / "data"
        self.path.write_bytes(APP)
        self.port = Port(BRIDGE)
        self.addCleanup(self.port.close)
        output = redirect_stdout(StringIO())
        output.__enter__()
        self.addCleanup(output.__exit__, None, None, None)

    def test_roundtrip(self):
        for i, size in enumerate((0, 1, 1024, 3141)):
            data = (bytes(range(256)) * 13)[:size]
            remote = f"/żółw {i}.bin"
            self.path.write_bytes(data)
            self.assertEqual(usb.upload(self.port, self.path, remote), size)
            self.assertEqual(self.port.state, 4)
            self.path.unlink()
            self.assertEqual(usb.download(self.port, remote, self.path), size)
            self.assertEqual(self.path.read_bytes(), data)
            self.assertEqual(self.port.state, 4)

    def test_no_replace(self):
        usb.upload(self.port, self.path, "/test.bin")
        self.path.write_bytes(b"new")
        with self.assertRaisesRegex(ValueError, "exists"):
            usb.upload(self.port, self.path, "/TEST.BIN")
        with self.assertRaises(FileExistsError):
            usb.download(self.port, "/test.bin", self.path)
        self.assertEqual(self.path.read_bytes(), b"new")
        self.path.unlink()
        self.path.symlink_to("missing")
        with self.assertRaises(FileExistsError):
            usb.download(self.port, "/test.bin", self.path)
        self.path.unlink()
        usb.download(self.port, "/test.bin", self.path)
        self.assertEqual(self.path.read_bytes(), APP)

    def test_decline_and_timeout(self):
        for command, error in ((b"D", "Declined"), (b"T", "timed out")):
            self.port.command = command
            with self.assertRaisesRegex(ValueError, error):
                usb.upload(self.port, self.path, "/new.bin")
        self.port.command = b"S"
        with self.assertRaises(TimeoutError):
            usb.upload(self.port, self.path, "/new.bin")
        self.assertEqual((self.port.state, self.port.error), (5, 3))
        usb.upload(self.port, self.path, "/new.bin")

    def test_restricted(self):
        for path in ("/", "/x/../y", "/VPN/wg.conf", "/sumios.upd", "/Chat.txt", "/LINK.TXT",
                     "/VPN~1/secret", "/CHAT~1.TXT", "/LINK~1.TXT", "/ACCOUNTS/file",
                     "/ACCOUN~1/name", "/SUMIOS.S3U", "/bad\npath", "relative"):
            for op in (usb.PUT, usb.GET):
                with self.subTest(path=path, op=op), self.assertRaisesRegex(ValueError, "Private"):
                    usb.offer(self.port, op, 0, bytes(32), path)
        for raw in (b"/bad\x00x", b"/\xff", b"/a//b"):
            with self.assertRaises(ValueError):
                usb.exchange(self.port, usb.PUT, 0, bytes(48) + raw)

    def test_reject_incomplete_and_bad_data(self):
        for op, pos, data in ((usb.DATA, 33, b"!"), (usb.DATA, 1024, b""),
                              (usb.FINISH, 1024, b""), (usb.PULL, 1024, b"")):
            usb.offer(self.port, usb.PUT, 2048, DIGEST, "/new.bin")
            usb.exchange(self.port, usb.DATA, 0, APP[:1024])
            with self.assertRaisesRegex(ValueError, "Frame"):
                usb.exchange(self.port, op, pos, data)
        usb.offer(self.port, usb.PUT, 1, DIGEST, "/new.bin")
        usb.exchange(self.port, usb.DATA, 0, b"!")
        with self.assertRaisesRegex(ValueError, "digest mismatch"):
            usb.finish(self.port, 1, DIGEST)
        usb.offer(self.port, usb.PUT, 2048, DIGEST, "/new.bin")
        usb.exchange(self.port, usb.DATA, 0, APP[:1024])
        self.port.command = b"R"
        usb.upload(self.port, self.path, "/new.bin")

    def test_wire_protection(self):
        bad = bytearray(usb.packet(usb.PUT, 0, bytes(48) + b"/file"))
        bad[-1] ^= 1
        self.port.write(bad)
        self.assertEqual((self.port.state, self.port.error), (5, 1))
        self.port.write(usb.HEAD.pack(b"SFT1", usb.GET, 0, 1025))
        self.assertEqual((self.port.state, self.port.error), (5, 1))
        usb.upload(self.port, self.path, "/file")
        self.path.unlink()
        self.port.damage = usb.FINISH
        with self.assertRaisesRegex(ValueError, "checksum"):
            usb.download(self.port, "/file", self.path)
        self.assertEqual(list(self.path.parent.iterdir()), [])

    def test_exact_package_only(self):
        self.path.write_bytes(APP[:-1] + b"X")
        with self.assertRaisesRegex(ValueError, "Package"):
            usb.upload(self.port, self.path)
        self.assertEqual(self.port.staged, 0)
        # The right bytes under another id, or with another size.
        for size, name in ((len(APP), "other"), (len(APP) - 4, "sample"), (0, "sample")):
            with self.subTest(name=name, size=size), self.assertRaisesRegex(ValueError, "Package"):
                usb.offer(self.port, usb.APP, size, DIGEST, name)
        usb.offer(self.port, usb.APP, len(APP), DIGEST, "sample")
        usb.exchange(self.port, usb.DATA, 0, APP[:1024])
        usb.exchange(self.port, usb.DATA, 1024, bytes(1024))
        with self.assertRaisesRegex(ValueError, "digest mismatch"):
            usb.finish(self.port, len(APP), DIGEST)
        self.assertEqual(self.port.staged, 0)
        self.path.write_bytes(APP)
        self.assertEqual(usb.upload(self.port, self.path), len(APP))
        self.assertEqual(self.port.staged, 1)


if __name__ == "__main__":
    BRIDGE = sys.argv.pop(1)
    unittest.main()
