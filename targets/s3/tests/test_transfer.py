"""The unmodified serial client against the C parser, FAT, SHA, the library of apps and the owner's list."""
from contextlib import nullcontext, redirect_stdout
from hashlib import sha256
from io import StringIO
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest import mock
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/portal_usb"))
import transfer as usb
from apps.build import API, DATA, HEADER, WIDER, MAGIC, FORMAT

TRANSFER_H = Path(__file__).resolve().parents[1] / "transfer.h"


def make(name, size=2048, fill=b"+", api=API, needs=3, header=HEADER):
    """A package that the device's own checks take."""
    code = header.size + 24
    head = [MAGIC, FORMAT, header.size, size, 0, api, needs, DATA + header.size, 0, code, size,
            name.encode(), b"Name", b"1.0.0", 0, 0, 0] + [0] * (header is WIDER)
    data = bytearray(header.pack(*head).ljust(size, fill))
    struct.pack_into("<I", data, 12, zlib.crc32(data[16:]))
    return bytes(data)


APP = make("sample")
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
        n, self.state, self.error, outside, code = struct.unpack(
            "<HBBB6s", self.p.stdout.read(11))
        self.output = self.p.stdout.read(n)
        if data[4] in (usb.PUT, usb.GET, usb.APP):
            self.outside = outside  # At the confirmation.
        if self.state == 3 and data[4] in (usb.PUT, usb.GET, usb.APP):
            if code.decode() != usb.fingerprint(data):
                raise AssertionError("Different confirmation codes")
        if self.damage == data[4]:
            self.output = self.output[:-1] + bytes([self.output[-1] ^ 1])
        return len(data)

    def ask(self, command, data, size):
        self.p.stdin.write(command + struct.pack("<H", len(data)) + data)
        self.p.stdin.flush()
        return self.p.stdout.read(size)

    def switch(self, on):
        """The owner's switch for apps from outside."""
        if self.ask(b"O", bytes([on]), 1) != b"\1":
            raise AssertionError("The switch was not saved")

    def permits(self, package):
        return self.ask(b"P", sha256(package).digest(), 1) == b"\1"

    def holds(self, name, package):
        """Whether flash has exactly this build of the app, or with None no build at all."""
        return self.ask(b"F", name.encode(), 32) == (sha256(package).digest() if package else bytes(32))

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

    def send(self, data, command=b"N"):
        self.path.write_bytes(data)
        self.port.command = command
        return usb.upload(self.port, self.path)

    def refused(self, error, data, command=b"N"):
        with self.assertRaisesRegex(ValueError, re.escape(usb.ERRORS[error])):
            self.send(data, command)
        self.assertEqual((self.port.state, self.port.error), (5, error))

    def test_official(self):
        """As without the owner's switch, and never as an app from outside."""
        for on in (False, True):
            self.port.switch(on)
            self.assertEqual(self.send(APP), len(APP))
            self.assertFalse(self.port.outside)
            self.assertTrue(self.port.holds("sample", APP))
            self.assertFalse(self.port.permits(APP))
        self.port.switch(False)
        # Under its id it may be an old version: the Store has the right one.
        self.refused(13, APP[:-1] + b"X")
        # The right bytes under another id, or with another size.
        for size, name, error in ((len(APP), "other", 9), (len(APP) - 4, "sample", 13), (0, "sample", 8)):
            with self.subTest(name=name, size=size), \
                    self.assertRaisesRegex(ValueError, re.escape(usb.ERRORS[error])):
                usb.offer(self.port, usb.APP, size, DIGEST, name)
        self.assertTrue(self.port.holds("sample", APP))

    def test_wrong_bytes(self):
        """What arrives is not what was offered."""
        self.port.switch(True)
        for name, data in (("sample", APP), ("mine", make("mine"))):
            digest = sha256(data).digest()
            usb.offer(self.port, usb.APP, len(data), digest, name)
            usb.exchange(self.port, usb.DATA, 0, data[:1024])
            usb.exchange(self.port, usb.DATA, 1024, bytes(1024))
            with self.assertRaisesRegex(ValueError, "digest mismatch"):
                usb.finish(self.port, len(data), digest)
            self.assertTrue(self.port.holds(name, None))
            self.assertFalse(self.port.permits(data))

    def test_outside_asks(self):
        mine, next_one = make("mine"), make("mine", fill=b"-")
        self.refused(9, mine)
        self.port.switch(True)
        for command, error in ((b"D", 2), (b"T", 3)):
            self.refused(error, mine, command)
            self.assertTrue(self.port.outside)
            self.assertFalse(self.port.permits(mine))
            self.assertTrue(self.port.holds("mine", None))
        self.assertEqual(self.send(mine), len(mine))
        self.assertTrue(self.port.outside)
        self.assertTrue(self.port.permits(mine))
        self.assertTrue(self.port.holds("mine", mine))
        # The same build again is allowed already. Another one is not, and one
        # that breaks off changes nothing.
        self.send(mine)
        self.assertFalse(self.port.outside)
        self.refused(2, next_one, b"D")
        usb.offer(self.port, usb.APP, len(next_one), sha256(next_one).digest(), "mine")
        usb.exchange(self.port, usb.DATA, 0, next_one[:1024])
        with self.assertRaisesRegex(ValueError, "Frame"):
            usb.exchange(self.port, usb.DATA, 0, b"!")
        self.assertTrue(self.port.permits(mine) and self.port.holds("mine", mine))
        self.assertFalse(self.port.permits(next_one))
        self.send(next_one)
        self.assertTrue(self.port.outside and self.port.permits(next_one))
        self.assertFalse(self.port.permits(mine))
        self.assertTrue(self.port.holds("mine", next_one))
        # With the switch off an allowed build is refused too, and stays.
        self.port.switch(False)
        self.refused(9, next_one)
        self.assertTrue(self.port.permits(next_one) and self.port.holds("mine", next_one))

    def test_reserved(self):
        for on in (False, True):
            self.port.switch(on)
            for name in ("passwords", "mail", "ssh"):
                self.refused(10, make(name))
                self.assertFalse(self.port.permits(make(name)))

    def test_own_id(self):
        """The id on the screen is the one that the package has."""
        self.port.switch(True)
        mine = make("mine")
        with mock.patch.object(usb, "package", return_value="yours"):
            self.refused(8, mine)
        self.assertTrue(self.port.outside)
        self.assertFalse(self.port.permits(mine))
        self.assertTrue(self.port.holds("mine", None) and self.port.holds("yours", None))

    def test_not_for_this_system(self):
        self.port.switch(True)
        for data in (make("mine", api=API + 1), make("mine", api=API - 1), make("mine", needs=51)):
            self.refused(12, data)
            self.assertFalse(self.port.permits(data))
            self.assertTrue(self.port.holds("mine", None))

    def test_no_room(self):
        self.port.switch(True)
        old, other = make("mine"), make("other")
        self.send(old)
        self.send(other)
        new, third = make("mine", fill=b"-"), make("third")
        self.refused(11, new)
        self.refused(11, third)
        self.assertTrue(self.port.permits(old) and self.port.permits(other))
        self.assertFalse(self.port.permits(new) or self.port.permits(third))
        self.assertTrue(self.port.holds("mine", old) and self.port.holds("third", None))

    def test_ids(self):
        self.port.switch(True)
        for name in ("slide2048", "a", "2048-by-me", "fifteen-letters"):
            data = make(name)
            self.assertEqual(self.send(data), len(data))
            self.assertTrue(self.port.holds(name, data))
            self.port = Port(BRIDGE)
            self.addCleanup(self.port.close)
            self.port.switch(True)
        for name in ("", "Mine", "my_app", "my app", "sixteen-letters-"):
            with self.subTest(name=name), self.assertRaisesRegex(ValueError, "Expected an app package"):
                self.send(make(name))

    def test_size(self):
        limit = int(re.search(r"S3_TRANSFER_MAX = (\d+)", TRANSFER_H.read_text())[1])
        self.assertEqual(usb.APP_MAX, limit)
        self.port.switch(True)
        data = make("mine", limit)
        self.assertEqual(self.send(data), limit)
        self.assertTrue(self.port.holds("mine", data))
        data = make("mine", limit + 1, b"-")
        with self.assertRaisesRegex(ValueError, f"{limit + 1} bytes .* at most {limit}.* /apps on the card"):
            self.send(data)
        # A client without that check gets no further than the owner's Enter.
        with self.assertRaisesRegex(ValueError, "Package refused"):
            usb.offer(self.port, usb.APP, len(data), sha256(data).digest(), "mine")
        self.assertFalse(self.port.permits(data))

    def test_header(self):
        """Also of an app that names hosts. Anything else is no package."""
        self.port.switch(True)
        data = make("mine", header=WIDER)
        self.assertEqual(self.send(data), len(data))
        for data in (b"", APP[:50], APP + b"+", b"X" + APP[1:]):
            with self.subTest(size=len(data)), self.assertRaisesRegex(ValueError, "Expected an app package"):
                self.send(data)

    def main(self, *args, code=None):
        """The command with a stand-in for the builder. Returns how often it opened the port."""
        folder = self.path.parent
        builder = folder / "build.py"
        if code is not None:
            builder.write_text(code)
        with mock.patch.object(usb, "BUILDER", builder), \
                mock.patch.object(usb, "claim", lambda port: nullcontext()), \
                mock.patch.object(usb, "open_line", return_value=nullcontext(self.port)) as opened:
            self.port.reset_input_buffer = lambda: None
            try:
                usb.main(["PORT", *map(str, args)])
            finally:
                self.opened = opened.call_count

    def test_folder(self):
        self.port.switch(True)
        app = self.path.parent / "my app"
        app.mkdir()
        mine = make("mine")
        (app / "ready").write_bytes(mine)
        self.main("app", app, code="""
import pathlib, sys
flag, out, folder = sys.argv[1:]
assert flag == "--out"
pathlib.Path(out, "apps.bin").write_bytes(b"image")
pathlib.Path(out, "mine.app").write_bytes(pathlib.Path(folder, "ready").read_bytes())
""")
        self.assertEqual(self.opened, 1)
        self.assertTrue(self.port.holds("mine", mine))
        self.assertEqual([p.name for p in app.iterdir()], ["ready"])
        # A package goes as it is.
        self.path.write_bytes(APP)
        self.main("app", self.path, code="raise SystemExit(1)")
        self.assertTrue(self.port.holds("sample", APP))

    def test_folder_that_does_not_build(self):
        app = self.path.parent / "app"
        app.mkdir()
        for code, message in (("import sys; sys.exit('app: it has no table')", "app: it has no table"),
                              ("raise SystemExit(1)", "was not built"), ("", "was not built"),
                              # The package is there, and its Portal window failed.
                              ("import sys; open(sys.argv[2] + '/a.app', 'wb').write(%r); sys.exit('no window')"
                               % APP, "no window"),
                              ("import sys; open(sys.argv[2] + '/a.app', 'w').write('x')", "Expected an app")):
            with self.subTest(message=message), self.assertRaisesRegex(ValueError, message):
                self.main("app", app, code=code)
            self.assertEqual(self.opened, 0)

    def test_builder(self):
        """The real one, as far as it goes without a compiler."""
        folder = self.path.parent / "empty"
        folder.mkdir()
        with self.assertRaisesRegex(ValueError, "app.json|not on PATH"):
            usb.build(folder, self.path.parent)


if __name__ == "__main__":
    BRIDGE = sys.argv.pop(1)
    unittest.main()
