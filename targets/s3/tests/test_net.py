"""Run a private Ethernet peer against the native controller and a FAT32 image."""
import base64
from contextlib import redirect_stdout
import gzip
import hashlib
import http.client
import io
import json
import re
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import unittest
import urllib.parse
import zlib
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/sumi"))
sys.path.insert(0, str(ROOT / "tools/apps"))
sys.path.insert(0, str(ROOT / "tools/portal"))
import build
import network
import pack
import sumi

BRIDGE = Path(sys.argv.pop(1)).resolve()
LOCAL = bytes([192, 168, 77, 1])
PEER = bytes([192, 168, 77, 2])
ALL = b"\xff" * 6
GROUP = bytes([224, 0, 0, 251])


def u16(b, offset):
    return int.from_bytes(b[offset:offset + 2], "big")


def checksum(b):
    if len(b) % 2:
        b += b"\0"
    total = sum(v for v, in struct.iter_unpack("!H", b))
    while total > 65535:
        total = (total & 65535) + (total >> 16)
    return 65535 - total


def ip(proto, payload, src=PEER, dst=LOCAL):
    head = struct.pack("!BBHHHBBH", 69, 0, len(payload) + 20, 33, 16384, 64, proto, 0) + src + dst
    return head[:10] + struct.pack("!H", checksum(head)) + head[12:] + payload


def transport(proto, data, src=PEER, dst=LOCAL):
    offset = 6 if proto == 17 else 16
    value = checksum(src + dst + struct.pack("!HH", proto, len(data)) + data)
    return data[:offset] + struct.pack("!H", value) + data[offset + 2:]


def verify(frame, local=LOCAL):
    assert 60 <= len(frame) <= 1514
    if frame[12:14] != b"\x08\0":
        return
    size = u16(frame, 16)
    assert 20 <= size <= len(frame) - 14
    assert frame[26:30] == local and checksum(frame[14:34]) == 0
    data = frame[34:14 + size]
    proto = frame[23]
    if proto in (6, 17):
        assert checksum(frame[26:34] + struct.pack("!HH", proto, len(data)) + data) == 0
    elif proto == 1:
        assert checksum(data) == 0


def package(ident, name=None, declares=None, version="1.0.0", api=4, icon=b"", code=64):
    """A package for the apps partition, with a `network` section when it declares one."""
    section = network.pack({"network": declares}) if declares else b""
    header = build.WIDER if section else build.HEADER
    drawn = header.size + len(section)
    table = (drawn + len(icon) + 3) & ~3
    start = table + 64
    fields = [build.MAGIC, build.FORMAT, header.size, start + code, 0, api, 1, 0x3D000000 + table,
              drawn if icon else 0, start, start + code, ident.encode(), (name or ident.title()).encode(),
              version.encode(), 0, 0, 0]
    image = bytearray(header.pack(*fields, *([header.size] if section else [])))
    image += section + icon
    image += bytes(start - len(image)) + bytes(range(64)) * (code // 64)
    struct.pack_into("<I", image, 12, zlib.crc32(image[build.CRC_END:]))
    return bytes(image)


def partition(*packages):
    """Each package starts a page of 64 KB."""
    return b"".join(p + b"\xff" * (-len(p) % 65536) for p in packages)


class Cable:
    """The host's end of the cable. Every frame from the device is checked and TCP goes to its Stream."""

    local, there, host = LOCAL, PEER, "192.168.77.1"

    def __init__(self, language="en", images=()):
        self.frames, self.sent = [], []
        self.now = 0  # The device's clock in ms.
        self.redrawn = False
        self.streams = {}
        self.unanswered = 0  # SYNs, which cost a browser a second each.
        self.lock = threading.RLock()
        with tempfile.TemporaryDirectory() as folder:
            paths = [Path(folder) / str(i) for i in range(len(images))]
            for path, image in zip(paths, images):
                path.write_bytes(image)
            self.start([str(BRIDGE), language, *map(str, paths)])

    def start(self, command):
        self.p = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.initial = self.read()[0]
        self.port = 39000
        self.meet(self.initial)

    def meet(self, frame):
        self.device = frame[6:12]
        self.peer = self.device[:5] + bytes([self.device[5] ^ 1])

    def replug(self):
        self.streams.clear()
        self.meet(self.command(2002)[0])

    def leave(self):
        """Two hosts leave the link, as net_bridge checks, and the last frame is for the next one."""
        self.streams.clear()
        self.meet(self.command(2010)[-1])

    def close(self):
        self.p.stdin.close()
        self.p.stdout.close()
        assert self.p.wait(timeout=10) == 0

    def read(self):
        out = []
        while True:
            size, = struct.unpack("<H", self.p.stdout.read(2))
            if not size:
                break
            frame = self.p.stdout.read(size)
            verify(frame, self.local)
            self.frames.append(frame)
            out.append(frame)
        self.code = self.p.stdout.read(6)
        self.state, self.sessions, clock, redrawn = struct.unpack("<BBH?", self.p.stdout.read(5))
        self.redrawn |= redrawn
        self.now += (clock - self.now) & 0xffff
        for frame in out:
            if frame[12:14] == b"\x08\0" and frame[23] == 6:
                assert frame[:6] == self.mac(frame[30:34])
                segment = frame[34:14 + u16(frame, 16)]
                stream = self.streams.get(u16(segment, 2))
                if stream:
                    stream.arrive(segment)
        return out

    def mac(self, address):
        assert address == PEER
        return self.peer

    def exchange(self, frame=b""):
        with self.lock:
            if 14 <= len(frame) <= 1514:
                self.sent.append(frame)
            self.p.stdin.write(struct.pack("<H", len(frame)) + (frame if 14 <= len(frame) <= 1514 else b""))
            self.p.stdin.flush()
            return self.read()

    def together(self, segments):
        """TCP segments in one block, as a host sends them that has many."""
        with self.lock:
            frames = [self.device + self.peer + b"\x08\0" + data for data in segments]
            for i, frame in enumerate(frames):
                last = i == len(frames) - 1
                self.p.stdin.write(struct.pack("<H", len(frame) | (not last) << 15) + frame)
            self.p.stdin.flush()
            return self.read()

    def command(self, code):
        """What net_bridge does for a frame of this size, which is no frame."""
        return self.exchange(b"x" * code)

    def second(self):
        return self.command(0)

    def tick(self):
        return self.command(5)

    def send(self, data, dest=None):
        return self.exchange((dest or self.device) + self.peer + b"\x08\0" + data)

    def tcp(self, frame):
        """The TCP segments that come back for one."""
        return [p[34:14 + u16(p, 16)] for p in self.send(frame) if p[23] == 6]

    def request(self, *args, **kwargs):
        return Stream(self).request(*args, **kwargs)


class Stream:
    """One TCP connection of the host. Many can be open on the cable."""

    def __init__(self, wire, tries=8, source=None):
        self.wire, self.source = wire, source or wire.there
        with wire.lock:
            wire.port += 1
            self.port = wire.port
            wire.streams[self.port] = self
        self.seq, self.ack, self.una, self.window = 0xfffffff0, None, 0xfffffff0, 0
        self.data = b""
        self.owed = 0       # Segments not acknowledged yet.
        self.repeated = 0   # Segments that came again.
        self.ended = self.reset = False
        for _ in range(tries):
            wire.tcp(self.packet(flags=2, options=b"\x02\x04\x05\xb4"))
            if self.ack is not None:
                break
            wire.unanswered += 1
            wire.second()
        else:
            raise TimeoutError("no answer to a SYN")
        self.seq += 1
        assert not wire.tcp(self.packet())

    def arrive(self, segment):
        flags, number = segment[13], int.from_bytes(segment[4:8], "big")
        if flags & 4:
            self.reset = True
            return
        self.window = u16(segment, 14)
        if flags & 2:
            assert flags == 18 and segment[20:24] == b"\x02\x04\x05\xb4"
            self.ack = (number + 1) & 0xffffffff
            return
        self.una = int.from_bytes(segment[8:12], "big")
        body = segment[(segment[12] >> 4) * 4:]
        if number != self.ack:
            assert (self.ack - number) & 0xffffffff < 1 << 20, "a gap"
            self.repeated += 1
            return
        self.ack = (self.ack + len(body) + (flags & 1)) & 0xffffffff
        self.data += body
        self.owed += bool(body) or flags & 1
        if flags & 1:
            self.ended = True

    def packet(self, data=b"", flags=16, options=b""):
        seg = struct.pack("!HHIIBBHHH", self.port, 80, self.seq, self.ack or 0,
                          (20 + len(options)) * 4, flags, 8192, 0, 0) + options + data
        return ip(6, transport(6, seg, self.source, self.wire.local), self.source, self.wire.local)

    def step(self):
        """Acknowledge what came, or let time pass."""
        with self.wire.lock:
            if self.owed:
                self.owed = 0
                self.wire.tcp(self.packet())
            else:
                self.wire.tick()

    def send(self, data, split=1460, patience=4000):
        """As far as the device's window goes, piece by piece."""
        while data and not self.reset:
            with self.wire.lock:
                free = self.window - (self.seq - self.una & 0xffffffff)
                piece = data[:min(split, max(free, 0))]
                if piece:
                    frame = self.packet(piece, 24)
                    self.seq = (self.seq + len(piece)) & 0xffffffff
                    self.owed = 0
                    self.wire.tcp(frame)
                    data = data[len(piece):]
            if not piece:
                self.step()
                patience -= 1
                assert patience, "the window stays closed"
        return self

    def finish(self, patience=8000):
        """The whole answer. Raises when the device cut it off."""
        while not self.ended and not self.reset:
            self.step()
            patience -= 1
            assert patience, "the answer did not end"
        if self.reset:
            raise ConnectionResetError
        self.close()
        return self.data

    def close(self):
        """The host's own end. Closed again, the place on the device is free."""
        self.wire.tcp(self.packet(flags=17))
        self.seq = (self.seq + 1) & 0xffffffff

    def abort(self):
        self.wire.tcp(self.packet(flags=4))

    def response(self):
        data = self.finish()

        class Socket:
            def makefile(self, mode):
                return io.BytesIO(data)

        response = http.client.HTTPResponse(Socket())
        response.begin()
        response.data = response.read()
        if response.status != 304:
            assert int(response.getheader("Content-Length")) == len(response.data)
        assert response.getheader("Connection") == "close"
        for name, value in PROTECTION.items():
            assert response.getheader(name) == value, name
        assert "frame-ancestors 'none'" in response.getheader("Content-Security-Policy")
        return response

    def ask(self, path, body=b"", method="GET", headers="", host=None, split=1460, length=None):
        """Send a request, and the answer is for later."""
        size = len(body) if length is None else length
        return self.send((f"{method} {path} HTTP/1.1\r\nHost: {self.wire.host if host is None else host}\r\n{headers}"
                          f"Content-Length: {size}\r\n\r\n").encode() + body, split)

    def request(self, *args, **kwargs):
        return self.ask(*args, **kwargs).response()


class Air(Cable):
    """The same over Wi-Fi, once start() turned the Portal on there. The device is 192.168.1.23."""

    ROUTER = bytes([192, 168, 1, 1])

    def start(self, command):
        super().start(command)
        self.command(2023)
        self.local, self.there, self.host = bytes([192, 168, 1, 23]), bytes([192, 168, 1, 50]), "192.168.1.23"
        self.device, self.peer = bytes([2, 0, 0, 0, 0, 9]), self.mac(self.there)

    def mac(self, address):
        """What is not in the subnet, or for everyone, goes by the router or the group."""
        if address == GROUP:
            return bytes.fromhex("01005e0000fb")
        return bytes([2, 0, 0, 0, 0, address[3] if address[:3] == self.local[:3] else 1])

    def close(self):
        self.command(2021)  # Its goodbye has to have a reader.
        super().close()

    def turn_on(self):
        self.command(2014)
        self.command(2025)
        return self

    def send(self, data, dest=None):
        return self.exchange((dest or self.device) + self.mac(data[12:16]) + b"\x08\0" + data)

    listens = property(lambda self: self.state & 7 == 2)
    why = property(lambda self: (self.state >> 3) & 15 if self.state >> 7 else None)


PROTECTION = {"X-Content-Type-Options": "nosniff", "X-Frame-Options": "DENY", "Referrer-Policy": "no-referrer"}


class Portal(unittest.TestCase):
    def setUp(self):
        self.w = Cable()
        self.addCleanup(self.w.close)

    def login(self):
        prior = self.w.code
        answer = self.w.request("/api/pair", json.dumps({"code": prior.decode()}).encode(),
                                "POST", split=7)
        self.assertEqual(answer.status, 200)
        self.assertNotEqual(prior, self.w.code)
        self.assertEqual(self.w.sessions, 1)
        token = json.loads(answer.data)["token"]
        self.assertRegex(token, "^[0-9a-f]{32}$")
        self.assertIn("HttpOnly; SameSite=Strict", answer.getheader("Set-Cookie"))
        self.cookie = f"Cookie: sumi={token}\r\n"
        self.auth = f"Authorization: Bearer {token}\r\n"

    def test_host_leaves(self):
        """After a host that left the link, and one that reset the bus, the Portal opens again."""
        self.w.leave()
        self.login()
        self.assertEqual(self.w.request("/api/settings", headers=self.auth).status, 200)

    def test_addressing(self):
        w = self.w
        arp = struct.pack("!HHBBH", 1, 0x800, 6, 4, 1) + w.peer + PEER + bytes(6) + LOCAL
        response = w.exchange(ALL + w.peer + b"\x08\x06" + arp)[0]
        self.assertEqual(response[:14], w.peer + w.device + b"\x08\x06")
        self.assertEqual(response[20:42], b"\0\2" + w.device + LOCAL + w.peer + PEER)
        for kind in (1, 3):
            boot = (bytes([1, 1, 6, 0, 6, 7, 8, 9]) + bytes(20) + w.peer + bytes(202) +
                    bytes([99, 130, 83, 99, 53, 1, kind, 50, 4]) + PEER + b"\xff")
            data = struct.pack("!HHHH", 68, 67, 8 + len(boot), 0) + boot
            response = [p for p in w.send(ip(17, data, bytes(4), ALL[:4]), ALL)
                        if u16(p, 34) == 67][0]
            self.assertEqual(response[:6], ALL)
            self.assertEqual(response[58:62], PEER)
            self.assertEqual(response[284], 2 if kind == 1 else 5)
            self.assertEqual(response[282:304], bytes([53, 1, response[284], 54, 4]) + LOCAL +
                             bytes([51, 4, 0, 0, 14, 16, 1, 4, 255, 255, 255, 252, 255]))
        echo = b"\x08\0\0\0\x12\x34\0\1abc"
        echo = echo[:2] + struct.pack("!H", checksum(echo)) + echo[4:]
        self.assertEqual(w.send(ip(1, echo))[0][34:36], b"\0\0")
        for p in [ip(1, echo, dst=b"\x01\x01\x01\x01"), ip(1, echo, src=bytes(4)),
                  ip(1, echo[:-1]+b"x"), ip(1, echo)[:-1]]:
            self.assertFalse(any(f[23] == 1 for f in w.send(p)))

    def test_other_peers(self):
        """Only 192.168.77.2 reaches 192.168.77.1, and only from the computer's own hardware address."""
        w = self.w

        def syn(src=PEER, dst=LOCAL, port=41000):
            return ip(6, transport(6, struct.pack("!HHIIBBHHH", port, 80, 7, 0, 80, 2, 8192, 0, 0), src, dst), src, dst)

        others = [bytes(a) for a in ((192, 168, 77, 0), (192, 168, 77, 1), (192, 168, 77, 3), (192, 168, 77, 6), (192, 168, 1, 1),
                                     (10, 0, 0, 1), (127, 0, 0, 1), (224, 0, 0, 251), (255,) * 4, (0,) * 4)]
        question = bytes(5) + b"\1" + bytes(6) + b"\x04sumi\x05local\0\0\1\0\1"
        udp = struct.pack("!HHHH", 5353, 5353, 8 + len(question), 0) + question
        echo = b"\x08\0" + struct.pack("!H", checksum(b"\x08\0\0\0\x12\x34\0\1")) + b"\x12\x34\0\1"
        for _ in range(5):
            w.second()  # The name is the device's by now.
        for number, other in enumerate(others):
            with self.subTest(source=".".join(map(str, other))):
                # It says where it is first, so an answer would know the way.
                w.exchange(ALL + w.peer + b"\x08\x06" + struct.pack("!HHBBH", 1, 0x800, 6, 4, 1) + w.peer + other + bytes(6) + LOCAL)
                for again in range(9):  # More than there are places.
                    self.assertEqual(w.send(syn(other, port=42000 + 10 * number + again)), [])
                self.assertEqual(w.send(ip(1, echo, src=other)), [])
                self.assertEqual(w.send(ip(17, udp, other, GROUP), bytes.fromhex("01005e0000fb")), [])
                self.assertEqual([f for f in w.second() if f[30:34] == other], [])
            if other != LOCAL:
                with self.subTest(destination=".".join(map(str, other))):
                    self.assertEqual(w.tcp(syn(dst=other)), [])
        self.assertEqual(w.tcp(syn(dst=PEER)), [])
        stranger = w.peer[:5] + bytes([w.peer[5] ^ 0x55])
        self.assertEqual(w.exchange(w.device + stranger + b"\x08\0" + syn()), [])
        self.assertEqual(w.send(syn(), stranger), [])
        # Not in the middle of a connection of the computer either.
        stream = Stream(w)
        line = b"GET /api/hello HTTP/1.1\r\nHost: 192.168.77.1\r\n\r\n"
        for other in others:
            segment = struct.pack("!HHIIBBHHH", stream.port, 80, stream.seq, stream.ack, 80, 24, 8192, 0, 0) + line
            self.assertEqual(w.tcp(ip(6, transport(6, segment, other), other)), [])
        self.assertEqual(stream.send(line).response().status, 200)
        self.assertEqual(w.unanswered, 0)

    def test_other_hosts(self):
        """A page of somewhere else whose name was pointed here sends that name."""
        for _ in range(5):
            self.w.second()
        self.login()
        for host in ("", "192.168.77.2", "192.168.77.10", "192.168.77.1:8080", "192.168.77.1:80:80", "192.168.77.1.",
                     "192.168.077.1", "3232255233", "192.168.77.1.example.com", "example.com", "sumi.local.example.com",
                     "sumi", "sumi.local:8080", "sumi2.local", "localhost", "127.0.0.1", "[::ffff:192.168.77.1]", "x@192.168.77.1"):
            for path, method in (("/", "GET"), ("/api/hello", "GET"), ("/api/status", "GET"), ("/api/logout", "POST")):
                answer = self.w.request(path, method=method, headers=self.auth, host=host)
                self.assertIn((answer.status, host), ((421, host), (400, "")), path)
        self.assertEqual(self.w.sessions, 1)
        for host in "192.168.77.1", "192.168.77.1:80", "sumi.local", "SUMI.local":
            self.assertEqual(self.w.request("/api/status", headers=self.auth, host=host).status, 200, host)

    def test_name_and_page(self):
        self.assertIn(b"\x04sumi\x05local\0", self.w.initial)
        for _ in range(5):
            self.w.second()
        page = self.w.request("/", host="sumi.local")
        self.assertEqual((page.status, gzip.decompress(page.data)), (200, pack.content("index.html")))
        question = bytes(5) + b"\1" + bytes(6) + b"\x04sumi\x05local\0\0\1\0\1"
        udp = struct.pack("!HHHH", 5353, 5353, 8 + len(question), 0) + question
        answers = self.w.send(ip(17, udp, dst=GROUP), bytes.fromhex("01005e0000fb"))
        self.assertTrue(any(LOCAL in p[42:] for p in answers))

    def test_desktop(self):
        """Every file of the bundle, as the release's Portal sends it."""
        for name in pack.files():
            answer = self.w.request("/" + name)
            self.assertEqual((answer.status, answer.getheader("Content-Encoding"), answer.getheader("Cache-Control")),
                             (200, "gzip", "no-cache"), name)
            self.assertEqual(gzip.decompress(answer.data), pack.content(name), name)
            self.assertEqual(answer.getheader("Content-Type"), pack.TYPES[Path(name).suffix])
            policy = dict(part.split(" ", 1) for part in answer.getheader("Content-Security-Policy").split("; "))
            worker = name == "terminal-worker.js"
            self.assertEqual("wasm-unsafe-eval" in policy["script-src" if worker else "default-src"], worker)
            # The catalogue and its packages, and nowhere but there.
            source = "https://raw.githubusercontent.com/Arkazzae/SumiOS/HEAD/"
            self.assertEqual(policy.pop("connect-src"), "'self'" + (
                "" if worker else f" {source}sumios.json {source}apps/showcase.json {source}store/"))
            if not worker:  # And the pictures of the apps.
                self.assertEqual(policy.pop("img-src"), f"'self' blob: data: {source}apps/")
            self.assertNotIn("//", str(policy))
            tag = answer.getheader("ETag")
            self.assertEqual(tag, '"%s"' % hashlib.sha256(answer.data).hexdigest()[:16])
            for match, status in ((tag, 304), (f'"0", W/{tag}', 304), ("*", 304), ('"0"', 200)):
                again = self.w.request("/" + name, headers=f"If-None-Match: {match}\r\n")
                self.assertEqual((again.status, again.getheader("ETag"), len(again.data)),
                                 (status, tag, 0 if status == 304 else len(answer.data)))
        self.assertEqual(self.w.request("/").data, self.w.request("/index.html").data)
        self.assertEqual(self.w.request("/?a=1").status, 200)
        for path in ("/missing", "/index.htm", "/app.js/", "/usb.htm", "/../app.js"):
            answer = self.w.request(path)
            self.assertEqual((answer.status, answer.getheader("Content-Type")), (404, "text/html; charset=utf-8"), path)
        self.assertEqual(self.w.request("/x/mail/portal.json").status, 404)
        self.assertEqual(self.w.request("/", method="POST", headers="Origin: http://192.168.77.1\r\n").status, 404)

    def test_access(self):
        w = self.w
        self.assertEqual(w.request("/", host="another.local").status, 421)
        self.assertEqual(w.request("/api/status").status, 401)
        self.assertEqual(w.request("/api/pair", b"{}", "POST", "Origin: http://other\r\n").status, 403)
        self.assertEqual(w.request("/", headers="Host: sumi.local\r\n").status, 400)
        self.assertEqual(w.request("/", headers="Transfer-Encoding: chunked\r\n").status, 400)
        self.assertEqual(w.request("/", headers="X: " + "x" * 2700 + "\r\n").status, 200)
        self.assertEqual(w.request("/", headers="X: " + "x" * 3000 + "\r\n").status, 400)
        self.assertFalse(json.loads(w.request("/api/hello").data)["paired"])
        self.login()
        hello = json.loads(w.request("/api/hello", headers=self.cookie).data)
        self.assertEqual(hello, {"name": "SumiOS", "version": (ROOT / "version.txt").read_text().strip(),
                                 "language": "en", "paired": True})
        self.assertEqual(json.loads(w.request("/api/status", headers=self.auth).data), {
            "version": hello["version"], "language": "en", "time": 1700000000, "zone": 60,
            "battery": {"percent": 67, "charging": False}, "usb": True, "wifi": None, "app": None, "dev": False})
        self.assertEqual(w.request("/api/logout", method="POST", headers=self.cookie).status, 403)
        self.assertEqual(w.request("/api/logout", b"{}", "POST", self.cookie +
                                   "Origin: http://192.168.77.1\r\n").status, 200)
        self.assertEqual(w.sessions, 0)
        self.assertEqual(w.request("/api/status", headers=self.auth).status, 401)

    def test_time(self):
        """The computer's clock, from a paired page of the device only."""
        w = self.w
        # Noon of the last day it may be, and the very day of the build.
        good, built = 4102401600, int(re.search(r"INT64_C\((\d+)\)", BRIDGE.with_name("s3_version.h").read_text())[1])

        def ask(query, headers=None, status=200, method="POST"):
            reply = w.request("/api/time" + query, method=method, headers=self.auth if headers is None else headers)
            self.assertEqual(reply.status, status, query)
            return json.loads(reply.data)

        ask(f"?utc={good}", "", 403)
        ask(f"?utc={good}", "Origin: http://192.168.77.1\r\n", 401)
        self.login()
        ask(f"?utc={good}", self.cookie, 403)
        ask(f"?utc={good}", self.cookie + "Origin: http://other\r\n", 403)
        ask(f"?utc={good}", status=405, method="GET")
        w.redrawn = False
        # Set by hand, and it is not to be corrected.
        self.assertEqual(ask(f"?utc={good}"), {"taken": False, "time": 1700000000})
        w.command(2009)
        for query in ("", "?ms=1", "?utc=", "?utc=x", "?utc=-1", "?utc=1.5", "?utc=4294967296", f"?utc={good}&ms=1000",
                      f"?utc={good}&ms=x"):
            self.assertEqual(ask(query, status=400), {"error": "bad_request"})
        for utc in (0, 1700000000, built - 1):
            self.assertEqual(ask(f"?utc={utc}&ms=999"), {"taken": False, "time": 0})
        self.assertFalse(w.redrawn)
        self.assertEqual(ask(f"?utc={good}&ms=999", self.cookie + "Origin: http://192.168.77.1\r\n"), {"taken": True, "time": good})
        self.assertTrue(w.redrawn)
        # The session was last used in 2023 by the clock before, so it is over.
        self.assertEqual(w.request("/api/status", headers=self.auth).status, 401)
        self.login()
        self.assertEqual(json.loads(w.request("/api/status", headers=self.auth).data)["time"], good)

    def test_zone(self):
        """The city's offset in minutes, with its summer time."""
        for city, offsets in (("Warsaw", (60, 120)), ("New York", (-300, -240)), ("Delhi", (330, 330)), ("London", (0, 60))):
            with self.subTest(city=city):
                w = self.w = Cable()
                self.addCleanup(w.close)
                self.login()
                settings = json.loads(w.request("/api/settings", headers=self.auth).data)
                patch = json.dumps({"version": settings["version"], "city": settings["cities"].index(city)}).encode()
                self.assertEqual(w.request("/api/settings", patch, "POST", self.auth).status, 200)
                for utc, zone in zip((1799496000, 1815134400), offsets):  # 9 January and 9 July 2027.
                    w.command(2009)
                    self.assertEqual(w.request(f"/api/time?utc={utc}", method="POST", headers=self.auth).status, 200)
                    self.login()  # Months went by, so the session is over.
                    status = json.loads(w.request("/api/status", headers=self.auth).data)
                    self.assertEqual((status["time"], status["zone"]), (utc, zone))

    def test_routes(self):
        """What this build does not have says so in the words the desktop knows."""
        self.login()
        for method, path, status, answer in (
                ("GET", "/api/extensions", 200, {"extensions": [], "folders": {}}),
                ("GET", "/api/dev", 200, {"on": False}),
                ("POST", "/api/dev/system", 403, {"error": "dev_off"}),
                ("GET", "/api/apps", 200, {"next": 0, "apps": []}),
                ("POST", "/api/apps", 409, {"error": "portal"}),
                ("GET", "/api/store", 200, {"usb": True, "api": 4, "state": "idle", "why": "", "id": "", "token": 0,
                                            "apps": []}),
                ("GET", "/api/store/installed", 404, {"error": "missing"}),
                ("GET", "/api/screen", 400, {"error": "bad_request"}), # No WebSocket.
                ("GET", "/api/nothing", 404, {"error": "missing"}),
                ("PUT", "/api/status", 405, {"error": "bad_request"}),
                ("HEAD", "/api/hello", 405, {"error": "bad_request"})):
            reply = self.w.request(path, b"{}" if method == "POST" else b"", method, self.auth)
            self.assertEqual((reply.status, json.loads(reply.data)), (status, answer), path)

    def test_settings(self):
        """What the device has, changed by its own rules and only on what the browser has seen."""
        w = self.w
        self.assertEqual(w.request("/api/settings").status, 401)
        self.login()

        def ask(patch=None, status=200, word=None):
            body = b"" if patch is None else patch if isinstance(patch, bytes) else json.dumps(patch).encode()
            reply = w.request("/api/settings", body, "GET" if patch is None else "POST", self.auth)
            data = json.loads(reply.data)
            self.assertEqual((reply.status, data.get("error")), (status, word), patch)
            return data

        first = ask()
        cities, version = first.pop("cities"), first.pop("version")
        self.assertEqual(first, {"language": "en", "brightness": 7, "volume": 5, "screen_off": 1, "city": 0,
                                 "face": 0, "icon_style": 0, "clock_24": True, "always_on": False, "accounts": True,
                                 "networks": True})
        self.assertEqual((len(cities), cities[0]), (85, "Warsaw"))
        self.assertEqual(json.loads(w.request("/api/settings", b"{}", headers=self.auth).data)["version"], version)
        w.redrawn = False
        for patch in (b"{}", b"x", {"version": version}, {"brightness": 3}, {"version": version, "brightness": 11},
                      {"version": version, "brightness": 0}, {"version": version, "city": 85},
                      {"version": version, "screen_off": 5}, {"version": version, "language": "it"},
                      {"version": version, "always_on": 1}, {"version": version, "brightness": 3, "automatic": False},
                      {"version": version, "bluetooth": True}, {"version": version, "wifi": True},
                      {"version": version, "face": 9}, {"version": version, "face": 7}, {"version": version, "icon_style": 3},
                      {"version": version, "brightness": 3, "face": 7}, {"version": version, "city": 85, "face": 2},
                      {"version": version, "always_on": True, "screen_off": 4},
                      b'{"version":%d,"brightness":3}' % version + b" " * 500):
            ask(patch, 400, "bad_request")
        self.assertEqual(w.request("/api/settings", method="POST", headers=self.auth).status, 400)
        self.assertEqual((ask()["version"], w.redrawn), (version, False))
        # The answer has the new language's names, and the screen shows it.
        new = ask({"version": version, "language": "pl", "brightness": 10, "volume": 0, "screen_off": 4, "city": 84})
        self.assertEqual([new[k] for k in ("language", "brightness", "volume", "screen_off", "city")], ["pl", 10, 0, 4, 84])
        self.assertEqual(new["cities"][0], "Warszawa")
        self.assertTrue(w.redrawn)
        self.assertEqual(json.loads(w.request("/api/hello").data)["language"], "pl")
        ask({"version": version, "brightness": 3}, 409, "conflict")
        same = ask({"version": new["version"], "volume": 6})
        self.assertEqual((same["volume"], same["brightness"], same["city"]), (6, 10, 84))
        # Changed with the keys meanwhile.
        w.command(8)
        ask({"version": same["version"], "volume": 9}, 409, "conflict")
        now = ask()
        self.assertEqual(now["volume"], 5)
        # What the shell keeps, by the same rules.
        new = ask({"version": now["version"], "face": 8, "icon_style": 2, "clock_24": False, "volume": 6})
        self.assertEqual([new[k] for k in ("face", "icon_style", "clock_24", "always_on", "volume")], [8, 2, False, False, 6])
        self.assertEqual(new["screen_off"], 4)
        ask({"version": new["version"], "always_on": True}, 400, "bad_request")
        new = ask({"version": new["version"], "always_on": True, "screen_off": 0})
        self.assertEqual((new["always_on"], new["screen_off"]), (True, 0))
        ask({"version": new["version"], "screen_off": 4}, 400, "bad_request")
        self.assertEqual(ask(), new)
        w.command(10)
        ask({"version": new["version"], "face": 1}, 409, "conflict")
        now = ask()
        self.assertEqual((now["face"], now["clock_24"]), (8, True))
        # The small launcher has none of them.
        w.command(11)
        less = ask()
        self.assertEqual(set(now) - set(less), {"face", "icon_style", "clock_24", "always_on"})
        ask({"version": now["version"], "volume": 9}, 409, "conflict")
        ask({"version": less["version"], "face": 1}, 400, "bad_request")
        self.assertEqual(ask({"version": less["version"], "screen_off": 4})["screen_off"], 4)
        w.command(11)
        now = ask()
        # Nothing changes when it cannot be saved.
        w.command(9)
        for patch in ({"volume": 9}, {"face": 1}, {"volume": 9, "face": 1}):
            ask({"version": now["version"], **patch}, 400, "bad_request")
        self.assertEqual(ask(), now)

    def test_lock(self):
        for _ in range(3):
            self.assertEqual(self.w.request("/api/pair", b'{"code":"x"}', "POST").status, 401)
        locked = self.w.request("/api/pair", b'{"code":"' + self.w.code + b'"}', "POST")
        self.assertEqual(locked.status, 429)
        self.assertGreater(int(locked.getheader("Retry-After")), 0)
        self.assertEqual(json.loads(locked.data), {"error": "wait", "wait": int(locked.getheader("Retry-After"))})
        for _ in range(31):
            self.w.second()
        self.login()

    def test_locked_device(self):
        """Behind the PIN no browser is paired, not even with the right code, and no try counts."""
        self.w.command(2013)
        for code in [self.w.code, b"x"] * 4:
            refused = self.w.request("/api/pair", b'{"code":"' + code + b'"}', "POST")
            self.assertEqual((refused.status, json.loads(refused.data)), (403, {"error": "locked"}))
            self.assertIsNone(refused.getheader("Set-Cookie"))
        self.w.command(2013)
        self.login()
        # A browser that is paired already goes on.
        self.w.command(2013)
        self.assertEqual(self.w.request("/api/status", headers=self.auth).status, 200)
        self.w.command(2013)

    def test_cli(self):
        """Route the real CLI and Python HTTP library through the simulated cable."""
        wire = self.w

        class Socket:
            def __init__(self):
                self.data = bytearray()

            def sendall(self, data):
                self.data.extend(data)

            def setsockopt(self, *args):
                pass

            def makefile(self, mode):
                return io.BytesIO(Stream(wire).send(bytes(self.data)).finish())

            def close(self):
                pass

        def run(*args):
            with redirect_stdout(io.StringIO()) as out:
                self.assertEqual(sumi.main(["-d", "192.168.77.1", *args]), 0)
                return out.getvalue()

        with tempfile.TemporaryDirectory() as work, patch.object(sumi, "CONFIG", Path(work) / "devices.json"), \
                patch("builtins.input", return_value=wire.code.decode()), \
                patch("socket.create_connection", side_effect=lambda *a, **k: Socket()):
            run("pair", "192.168.77.1")
            self.assertIn("67%", run("status"))
            file = Path(work) / "data.bin"
            file.write_bytes(bytes(range(256)) * 12)
            run("put", str(file), "/test + ż.txt")
            run("get", "/test + ż.txt", str(Path(work) / "copy"))
            self.assertEqual((Path(work) / "copy").read_bytes(), file.read_bytes())
            file.write_bytes(b"")
            for i in range(23):
                run("put", str(file), f"/extra-{i:02}.txt")
            listing = run("ls")
            self.assertIn("test + ż.txt", listing)
            self.assertEqual(listing.count("extra-"), 23)
            run("logout")
            self.assertEqual(wire.sessions, 0)

    def test_body_length(self):
        self.login()
        target = "/api/file?path=/size.txt"
        head = (f"PUT {target} HTTP/1.1\r\nHost: 192.168.77.1\r\n{self.auth}").encode()
        for headers in (b"", b"Content-Length: 4\r\nContent-Length: 4\r\n", b"Content-Length: 4294967296\r\n",
                        b"Content-Length: -1\r\n", b"Content-Length: 3\r\n"):
            self.assertEqual(Stream(self.w).send(head + headers + b"\r\ndata").response().status, 400)
            self.assertEqual(self.w.request(target, headers=self.auth).status, 404)
        # What comes after an empty body belongs to no request.
        self.assertEqual(Stream(self.w).send(head + b"Content-Length: 0\r\n\r\ndata").response().status, 200)
        answer = self.w.request(target, headers=self.auth)
        self.assertEqual((answer.status, answer.data), (200, b""))

    def test_retransmit_and_cancel(self):
        self.login()
        target = "/api/file?path=/cancel.txt"
        stream = Stream(self.w)
        head = (f"PUT {target} HTTP/1.1\r\nHost: 192.168.77.1\r\n{self.auth}"
                "Content-Length: 900\r\n\r\n").encode()
        first = stream.packet(head + b"a"*600, 24)
        stream.send(head + b"a"*600)
        ack = self.w.tcp(first)
        self.assertEqual(int.from_bytes(ack[0][8:12], "big"), stream.seq)
        stream.abort()
        self.assertEqual(self.w.request(target, headers=self.auth).status, 404)
        sent = self.w.request(target, b"complete", "PUT", self.auth)
        self.assertEqual(sent.status, 200)
        stream = Stream(self.w)
        stream.ask(target, headers=self.auth)
        self.w.second()
        self.assertGreater(stream.repeated, 0)
        self.assertEqual(stream.response().data, b"complete")

    def test_usb_reset(self):
        self.login()
        self.w.command(1)
        self.assertEqual((self.w.state, self.w.sessions, self.w.code), (3, 0, bytes(6)))

    def test_random_failure(self):
        self.w.command(2)
        stream = Stream(self.w)
        stream.ask("/api/pair", b'{"code":"' + self.w.code + b'"}', "POST")
        self.assertEqual((stream.data, stream.ended), (b"", False))
        self.assertEqual((self.w.state, self.w.sessions, self.w.code), (3, 0, bytes(6)))


def together(streams):
    """Read many answers side by side, as a browser does."""
    while any(not s.ended and not s.reset for s in streams):
        for s in streams:
            if not s.ended and not s.reset:
                s.step()


class Connections(unittest.TestCase):
    """More than one connection at a time: places, waiting and giving up."""
    login = Portal.login

    def setUp(self):
        self.w = Cable(images=[partition(package("news"))])
        self.addCleanup(self.w.close)

    def slow(self, name="/slow.bin", size=40000):
        """A file whose download stays open until somebody reads it."""
        self.assertEqual(self.w.request("/api/file?path=" + name, bytes(size), "PUT", self.auth).status, 200)
        return Stream(self.w).ask("/api/file?path=" + name, headers=self.auth)

    def test_eight(self):
        """Six from the browser and two that are closing, with no SYN lost."""
        streams = [Stream(self.w).ask("/fonts/inter.woff2") for _ in range(8)]
        self.assertEqual(self.w.unanswered, 0)
        for s in streams[:-1]:
            self.assertFalse(s.ended)
        together(streams)
        picture = self.w.unanswered, {s.response().data for s in streams}
        self.assertEqual(picture, (0, {gzip.compress(pack.content("fonts/inter.woff2"), pack.LEVEL, mtime=0)}))
        # A ninth waits for its next SYN, and nothing is reset for it.
        streams = [Stream(self.w).ask("/fonts/inter.woff2") for _ in range(8)]
        with self.assertRaises(TimeoutError):
            Stream(self.w, tries=1)
        together(streams)
        self.assertEqual({s.response().status for s in streams}, {200})
        self.assertEqual(self.w.request("/api/hello").status, 200)

    def test_unhurried(self):
        """Who has the whole answer and does not close yet keeps nobody waiting."""
        done = [Stream(self.w).ask("/api/hello") for _ in range(8)]
        together(done)
        for s in done:
            s.step()
        new = [Stream(self.w, tries=1) for _ in range(8)]
        for s in done:
            s.close()
        self.assertFalse(any(s.reset for s in done))
        for s in new:
            self.assertEqual(s.ask("/api/hello").response().status, 200)

    def test_silent(self):
        """Connections opened in advance go when a place is needed, and after 10 s."""
        few = [Stream(self.w) for _ in range(6)]
        for _ in range(9):
            self.w.second()
        self.assertEqual(self.w.request("/").status, 200)
        self.assertFalse(any(s.reset for s in few))
        self.assertFalse(any(s.ended for s in few))
        for _ in range(2):
            self.w.second()
        # The end comes as a FIN, which the browser sees before it asks for anything.
        self.assertEqual([(s.ended, s.reset) for s in few], [(True, False)] * 6)
        for s in few:
            s.step()
        self.w.tick()
        self.assertTrue(all(s.reset for s in few))
        many = [Stream(self.w) for _ in range(8)]
        for _ in range(2):
            self.w.second()
        self.assertFalse(any(s.ended for s in many))
        for _ in range(2):
            self.w.second()
        self.assertTrue(all(s.ended for s in many))
        for s in many:
            s.step()
        self.assertEqual(self.w.request("/").status, 200)
        self.assertEqual(self.w.unanswered, 0)

    def test_slow_head(self):
        """A head that comes a byte at a time does not keep its place."""
        s = Stream(self.w)
        for i in range(12):
            if not s.reset:
                s.send(b"GET / HTTP/1"[i:i + 1])
            self.w.second()
            self.assertEqual(s.reset, i >= 9, i)

    def test_stalled(self):
        """Nobody reads: the place is free again after 30 s."""
        self.login()
        s = self.slow()
        for _ in range(29):
            self.w.second()
        self.assertFalse(s.reset)
        for _ in range(3):
            self.w.second()
        self.assertTrue(s.reset)
        # Three end in one turn, and the cable takes one frame at a time. Each of
        # them hears of it, though it sends nothing more.
        few = [Stream(self.w).ask(f"/api/file?path=/{i}", b"part", "PUT", self.auth, length=99) for i in range(3)]
        for _ in range(31):
            self.w.second()
        self.assertEqual([s.reset for s in few], [True] * 3)

    def test_refused_upload(self):
        """The answer to an upload that is refused arrives, whatever is still on its way."""
        for headers, status in (("Origin: http://192.168.77.1\r\n", 401), ("Origin: http://evil\r\n", 403)):
            answer = self.w.request("/api/file?path=/a.bin", bytes(200000), "PUT", headers)
            self.assertEqual(answer.status, status)

    def test_room(self):
        """One request at a time has the room. The others wait for it and lose nothing."""
        self.login()
        body = b"news\nsettings\n"
        first = Stream(self.w).ask("/api/service", body[:-3], "POST", self.auth, length=len(body))
        second = Stream(self.w).ask("/api/service", body, "POST", self.auth)
        others = [Stream(self.w).ask(path, headers=self.auth) for path in ("/api/apps?accounts=1", "/api/files?path=/")]
        for _ in range(8):
            self.w.second()
        self.assertEqual(self.w.request("/api/status", headers=self.auth).status, 200)
        self.assertEqual([s.data for s in (second, *others)], [b""] * 3)
        self.assertEqual(first.send(body[-3:]).response().status, 200)
        together([second, *others])
        self.assertEqual([s.response().status for s in (second, *others)], [200] * 3)
        # Who stops in the middle has it for 10 s, however often a byte comes.
        first = Stream(self.w).ask("/api/service", body[:2], "POST", self.auth, length=len(body))
        second = Stream(self.w).ask("/api/files?path=/", headers=self.auth)
        for i in range(9):
            first.send(body[i + 2:i + 3])
            self.w.second()
        self.assertEqual((first.reset, second.data), (False, b""))
        for _ in range(2):
            self.w.second()
        self.assertTrue(first.reset)
        self.assertEqual(second.response().status, 200)

    def test_files_wait(self):
        """Three connections may hold a file. The next waits, and is told after 20 s."""
        self.login()
        slow = [self.slow(f"/{i}.bin") for i in range(3)]
        late = Stream(self.w).ask("/api/file?path=/0.bin", headers=self.auth)
        body = Stream(self.w).ask("/api/file?path=/new.txt", b"waits", "PUT", self.auth)
        self.w.second()
        self.assertEqual((late.data, body.data), (b"", b""))
        # The fourth place is for work that ends at once.
        self.assertEqual(self.w.request("/api/files?path=/", headers=self.auth).status, 200)
        self.assertEqual(len(slow[0].response().data), 40000)
        self.assertEqual(len(slow[1].response().data), 40000)
        together([late, body])
        self.assertEqual((late.response().status, body.response().status), (200, 200))
        self.assertEqual(self.w.request("/api/file?path=/new.txt", headers=self.auth).data, b"waits")
        slow = slow[2:] + [self.slow(f"/{i}.bin") for i in range(2)]
        late = Stream(self.w).ask("/api/file?path=/0.bin", headers=self.auth)
        for _ in range(21):
            self.w.second()
        answer = late.response()
        self.assertEqual((answer.status, json.loads(answer.data)), (503, {"error": "busy"}))

    def test_logout_cuts(self):
        """Who signs out ends the downloads and what still waits."""
        self.login()
        s = self.slow()
        body = b"news\nsettings\n"
        Stream(self.w).ask("/api/service", body[:2], "POST", self.auth, length=len(body))
        waits = Stream(self.w).ask("/api/files?path=/", headers=self.auth)
        self.assertEqual(self.w.request("/api/logout-all", method="POST", headers=self.auth).status, 200)
        with self.assertRaises(ConnectionResetError):
            s.response()
        self.assertEqual(waits.response().status, 401)


class Socket:
    """The live screen as a browser has it: the messages, and the picture they make."""

    KEY = b"dGhlIHNhbXBsZSBub25jZQ=="

    def __init__(self, wire, cookie, path="/api/screen"):
        self.stream, self.rest = Stream(wire), b""
        self.pixels, self.known = [None] * (240 * 135), set()
        self.said, self.ends, self.groups, self.pings, self.code = [], 0, 0, 0, None
        self.stream.send((f"GET {path} HTTP/1.1\r\nHost: {wire.host}\r\nOrigin: http://{wire.host}\r\n{cookie}"
                          "Upgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Version: 13\r\n"
                          f"Sec-WebSocket-Key: {self.KEY.decode()}\r\n\r\n").encode())
        while b"\r\n\r\n" not in self.stream.data:
            self.stream.step()
        self.head, self.stream.data = self.stream.data.split(b"\r\n\r\n", 1)

    def frame(self, kind, data=b"", first=0x80, mask=b"\x5a\x01\xff\x37"):
        self.stream.send(bytes([first | kind, 0x80 | len(data)]) + mask +
                         bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

    def key(self, code, *kinds, held=0):
        for kind in kinds or ("press", "release"):
            self.frame(1, json.dumps({"key": code, "held": held, "kind": kind}).encode())

    def group(self, data):
        x, n, runs = data[1:4]
        self.groups += 1
        values, at = [], 4
        while at < len(data):
            count, repeat = (n * 135, False) if not runs else (data[at] - 126, True) if data[at] > 127 else (data[at] + 1, False)
            at += bool(runs)
            size = 1 if repeat else count
            values += list(struct.unpack_from(f"<{size}H", data, at)) * (count if repeat else 1)
            at += 2 * size
        assert len(values) == n * 135 and at == len(data)
        for i, value in enumerate(values):
            self.pixels[i % 135 * 240 + x + i // 135] = value
        self.known.update(range(x, x + n))

    def turn(self, answers=True):
        self.stream.step()
        self.rest, self.stream.data = self.rest + self.stream.data, b""
        while len(self.rest) >= 2:
            at, size = 2, self.rest[1]
            assert self.rest[0] & 0xf0 == 0x80 and size < 127
            if size == 126:
                at, size = 4, u16(self.rest, 2) if len(self.rest) > 3 else 1 << 16
            if len(self.rest) < at + size:
                break
            kind, data, self.rest = self.rest[0] & 15, self.rest[at:at + size], self.rest[at + size:]
            if kind == 1:
                self.said.append(json.loads(data)["screen"])
            elif kind == 2 and data == b"\2":
                self.ends += 1
            elif kind == 2:
                self.group(data)
            elif kind == 8:
                self.code = u16(data, 0)
            elif kind == 9:
                self.pings += 1
                if answers:
                    self.frame(10, data)
            else:
                self.said.append((kind, data))
        return self

    def wait(self, true, patience=3000):
        while not true():
            self.turn()
            patience -= 1
            assert patience and not self.stream.reset, "it did not come"
        return self

    def picture(self):
        """The next one that is complete."""
        before = self.ends
        return self.wait(lambda: self.ends > before)

    def rests(self, turns=60):
        for _ in range(turns):
            self.turn()
        return self


def glass(x=112, y=60, colour=0, time=0):
    """What net_bridge has on its screen."""
    def at(column, row):
        if 0 <= column - x < 16 and 0 <= row - y < 16:
            return 0xffff
        if column // 16 == 4:
            return (column * 211 + row) * 40503 & 0xffff
        return time & 0xffff if column // 16 == 12 else (row // 9 * 2 + colour * 64) & 0xffff
    return [at(column, row) for row in range(135) for column in range(240)]


class LiveScreen(unittest.TestCase):
    PRIVATE, MOVES, DARK, SHOOTING, UP = 2031, 2030, 2032, 2033, 2034
    login = Portal.login

    def setUp(self):
        self.w = Cable()
        self.addCleanup(self.w.close)
        self.login()

    def open(self):
        return Socket(self.w, self.cookie)

    def test_picture(self):
        live = self.open()
        self.assertTrue(live.head.startswith(b"HTTP/1.1 101 "))
        self.assertIn(b"Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=", live.head)
        live.picture()
        self.assertEqual((live.said, live.known), (["on"], set(range(240))))
        self.assertEqual(live.pixels, glass())
        groups = live.groups
        live.rests()
        self.assertEqual((live.ends, live.groups), (1, groups))  # It stands, so nothing travels.

    def test_keys(self):
        live = self.open().picture()
        live.known.clear()
        live.key(0xF703)
        live.picture().rests()
        self.assertEqual(live.pixels, glass(x=120, time=1))
        self.assertLessEqual(live.known, {*range(112, 136), *range(192, 208)})  # Only what changed.
        self.w.command(self.UP)
        live.key(ord("a"), "press", "repeat", "release", held=1)
        live.picture().rests()
        self.assertEqual(live.pixels, glass(x=120, colour=98, time=3))
        for _ in range(30):  # More than the device keeps: the rest waits with the computer.
            live.key(0xF701)
        live.rests(200)
        self.assertEqual(live.pixels, glass(x=120, y=(60 + 240) , colour=98, time=33))
        self.w.command(self.UP)

    def test_keys_in_pieces(self):
        live = self.open().picture()
        text = b'{"key":63234,"held":0,"kind":"press"}'
        frame = bytes([0x81, 0x80 | len(text), 0, 0, 0, 0]) + text
        live.stream.send(frame + frame.replace(b'"press"', b'"other"') + frame, split=3)
        live.rests(100)
        self.assertEqual(live.pixels, glass(x=96, time=2))

    def test_key_left_down(self):
        for end in ("abort", "close", "frame"):
            live = self.open().picture()
            live.key(ord("x"), "press")
            live.key(ord("y"), "press")
            live.rests(5)
            live.frame(8, b"\x03\xe8") if end == "frame" else getattr(live.stream, end)()
            for _ in range(5):
                self.w.tick()
            self.w.command(self.UP)

    def test_private(self):
        live = self.open().picture()
        groups = live.groups
        self.w.command(self.PRIVATE)
        live.key(0xF703)
        live.rests()
        self.assertEqual((live.said, live.groups), (["on", "private"], groups))
        self.w.command(self.PRIVATE)
        live.rests()
        self.assertEqual(live.said, ["on", "private", "on"])
        self.assertEqual(live.pixels, glass())  # The key is gone.
        self.w.command(self.PRIVATE)
        other = Stream(self.w)
        live.stream.close()
        other.close()
        live = self.open().rests()
        self.assertEqual((live.said, live.groups), (["private"], 0))

    def test_dark_and_screenshot(self):
        live = self.open().picture()
        self.w.command(self.DARK)
        self.assertEqual(live.rests().said, ["on", "off"])
        self.w.command(self.DARK)
        self.assertEqual(live.rests().said, ["on", "off", "on"])
        self.w.command(self.SHOOTING)  # It has the memory.
        self.w.command(self.MOVES)
        groups = live.groups
        self.assertEqual(live.rests().groups, groups)
        self.w.command(self.SHOOTING)
        live.picture()

    def test_moving(self):
        self.w.command(self.MOVES)
        live = self.open().picture()
        began, ends = self.w.now, live.ends
        live.wait(lambda: self.w.now - began > 1000)
        self.assertLessEqual(live.ends - ends, 17)
        self.assertGreater(live.ends - ends, 9)
        data = bytes(range(256)) * 120  # A file on its way beside it.
        self.assertEqual(self.w.request("/api/file?path=/live.bin", data, "PUT", self.auth).status, 200)
        ends = live.ends
        self.assertEqual(self.w.request("/api/file?path=/live.bin", headers=self.auth).data, data)
        live.rests()
        self.assertGreater(live.ends, ends)
        self.w.command(self.MOVES)
        live.rests(100)
        self.assertEqual(live.pixels, glass(time=live.pixels[200]))

    def test_one_viewer(self):
        live = self.open().picture()
        other = self.open()
        other.wait(lambda: other.code is not None)
        self.assertEqual((other.code, other.groups, other.said), (1013, 0, []))
        other.stream.close()
        live.key(0xF703)
        live.picture()
        live.frame(8)
        live.wait(lambda: live.code is not None)
        self.assertEqual(live.code, 1000)
        self.open().picture()

    def test_logout(self):
        live = self.open().picture()
        self.assertEqual(self.w.request("/api/logout", method="POST", headers=self.auth).status, 200)
        live.wait(lambda: live.code is not None)
        self.assertEqual(live.code, 1008)

    def test_gone(self):
        live = self.open().picture()
        for _ in range(65):  # A browser that is there answers, for as long as it likes.
            self.w.second()
            live.turn().turn()
        self.assertGreaterEqual(live.pings, 5)
        self.assertFalse(live.stream.reset)
        for _ in range(45):
            self.w.second()
            live.turn(answers=False)
        self.assertTrue(live.stream.reset)

    def test_refusals(self):
        for lines, status in (("", 400), ("Upgrade: websocket\r\n", 400),
                              ("Upgrade: websocket\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: c2hvcnQ=\r\n", 400),
                              ("Upgrade: h2c\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n", 400)):
            answer = self.w.request("/api/screen", headers=f"{self.cookie}Origin: http://{self.w.host}\r\n{lines}")
            self.assertEqual(answer.status, status, lines)
        self.assertEqual(self.w.request("/api/screen", headers=self.cookie).status, 403)
        self.assertEqual(self.w.request("/api/screen", headers=f"Origin: http://{self.w.host}\r\n").status, 401)
        for kind, data, first, code in ((2, b"x", 0x80, 1003), (1, b"x", 0, 1002), (1, b"x" * 100, 0x80, 1009),
                                        (1, b"x", 0xc0, 1002), (3, b"", 0x80, 1003)):
            live = self.open()
            live.frame(kind, data, first)
            live.wait(lambda: live.code is not None)
            self.assertEqual(live.code, code)
        live = self.open().picture()
        live.stream.send(b"\x81\x01x")  # Without a mask.
        live.wait(lambda: live.code is not None)
        self.assertEqual(live.code, 1002)
        live = self.open().picture()
        live.frame(9, b"there?")
        live.frame(1, b"no key")
        live.key(0xF703)
        live.rests()
        self.assertIn((10, b"there?"), live.said)
        self.assertEqual(live.pixels, glass(x=120, time=1))

    def test_free_space(self):
        """It is counted while somebody watches."""
        def free():
            return json.loads(self.w.request("/api/files?path=/", headers=self.auth).data)["free"]
        self.w.command(6)
        self.assertEqual(free(), 0)
        self.open().picture()
        for _ in range(100):
            self.w.tick()
        self.assertGreater(free(), 0)


class Files(unittest.TestCase):
    """The card as the Files window uses it. The card has 2 MB."""
    login = Portal.login

    def setUp(self):
        self.w = Cable()
        self.addCleanup(self.w.close)
        self.login()

    def call(self, method, route, /, body=b"", status=200, word=None, **query):
        target = "/api/" + route + ("?" + urllib.parse.urlencode(query) if query else "")
        answer = self.w.request(target, body, method, self.auth)
        self.assertEqual(answer.status, status, (method, target, answer.data[:80]))
        if word:
            self.assertEqual(json.loads(answer.data)["error"], word, (method, target))
        return answer

    def put(self, path, data=b"", status=200, word=None, **query):
        return json.loads(self.call("PUT", "file", data, status, word, path=path, **query).data)

    def get(self, path):
        return self.call("GET", "file", path=path).data

    def folder(self, path="/", after=0):
        """Every piece of a listing: its entries, and the free space."""
        found, free = [], None
        while True:
            answer = self.call("GET", "files", path=path, after=after)
            self.assertLessEqual(len(answer.data), 14112)
            page = json.loads(answer.data)
            self.assertEqual(page["path"], path)
            found += page["entries"]
            free = page["free"]
            if "next" not in page:
                return found, free
            self.assertGreater(page["next"], after)
            after = page["next"]

    def names(self, path="/"):
        return [e["name"] for e in self.folder(path)[0]]

    def test_life_of_a_file(self):
        data = bytes(range(251)) * 19
        sent = self.put("/notes test.txt", data)
        self.assertEqual((sent["name"], sent["dir"], sent["size"]), ("notes test.txt", False, len(data)))
        self.assertGreater(sent["time"], 1699999999 - 86400)
        self.assertIn(sent, self.folder()[0])
        answer = self.call("GET", "file", path="/notes test.txt", download=1)
        self.assertEqual((answer.data, answer.getheader("Content-Type"), answer.getheader("Content-Disposition")),
                         (data, "text/plain; charset=utf-8", "attachment; filename*=UTF-8''notes%20test.txt"))
        self.assertIsNone(self.call("GET", "file", path="/notes test.txt").getheader("Content-Disposition"))
        name = "ł" * 100 + "🌲.wav"
        self.put("/" + name, b"RIFF")
        answer = self.call("GET", "file", path="/" + name, download=1)
        self.assertEqual(answer.getheader("Content-Disposition"), "attachment; filename*=UTF-8''" + urllib.parse.quote(name))
        self.assertEqual(json.loads(self.call("POST", "folder", path="/New one").data)["dir"], True)
        self.call("POST", "folder", path="/new ONE", status=409, word="exists")
        moved = json.loads(self.call("POST", "move", **{"from": "/notes test.txt", "to": "/New one/Ż.txt"}).data)
        self.assertEqual((moved["name"], moved["size"], moved["time"]), ("Ż.txt", len(data), sent["time"]))
        self.assertEqual(self.get("/New one/Ż.txt"), data)
        self.call("DELETE", "file", path="/New one", status=409, word="not_empty")
        self.assertEqual(self.call("DELETE", "file", path="/New one/Ż.txt").data, b"{}")
        self.call("DELETE", "file", path="/New one/Ż.txt", status=404, word="missing")
        self.call("DELETE", "file", path="/New one")
        self.assertEqual(self.names(), ["DOCS", "info.txt", "EMPTY.TXT", name])

    def test_replace(self):
        """The old file stays until the whole new one is there."""
        free = self.folder()[1]
        old = self.put("/a.bin", b"old" * 1000)
        for part in (b"n" * 100, b"n" * 30000):
            s = Stream(self.w).ask("/api/file?path=/a.bin", part, "PUT", self.auth, length=40000)
            self.assertEqual(self.get("/a.bin"), b"old" * 1000)
            s.abort()
            self.assertEqual(self.get("/a.bin"), b"old" * 1000)
        self.w.second()
        self.w.second()
        new = self.put("/A.BIN", b"new" * 9000, since=old["time"])
        self.assertEqual((new["name"], new["size"]), ("a.bin", 27000))
        self.assertGreater(new["time"], old["time"])
        self.assertEqual(self.get("/a.bin"), b"new" * 9000)
        self.assertEqual(self.put("/a.bin", b"other", 409, "changed", since=old["time"]),
                         {"error": "changed", "time": new["time"]})
        # Changed only while the body was on its way.
        late = Stream(self.w).ask(f"/api/file?path=/a.bin&since={new['time']}", b"la", "PUT", self.auth, length=4)
        self.w.second()
        self.w.second()
        self.put("/a.bin", b"first", since=new["time"])
        self.assertEqual(late.send(b"te").response().status, 409)
        self.assertEqual(self.get("/a.bin"), b"first")
        self.put("/a.bin", b"")
        self.assertEqual(self.get("/a.bin"), b"")
        self.assertEqual(self.names().count("a.bin"), 1)
        # No cluster is lost on the way.
        self.call("DELETE", "file", path="/a.bin")
        self.assertEqual(self.folder()[1], free)

    def test_logout_during_upload(self):
        s = Stream(self.w).ask("/api/file?path=/interrupt.txt", b"x" * 1000, "PUT", self.auth, length=1100)
        self.assertEqual(self.w.request("/api/logout-all", method="POST", headers=self.auth).status, 200)
        self.assertEqual(s.send(b"y" * 100).response().status, 401)
        self.login()
        self.call("GET", "file", path="/interrupt.txt", status=404, word="missing")

    def test_large(self):
        data = b"".join(hashlib.sha256(struct.pack("<I", i)).digest() for i in range(22000))
        self.put("/large.bin", data)
        self.assertEqual(self.get("/large.bin"), data)
        both = [Stream(self.w).ask("/api/file?path=/large.bin", headers=self.auth) for _ in range(2)]
        # A small request goes between the pieces of two downloads.
        before = len(both[0].data)
        self.assertEqual(self.w.request("/api/status", headers=self.auth).status, 200)
        self.assertLess(len(both[0].data) - before, 30000)
        together(both)
        self.assertTrue(all(s.response().data == data for s in both))
        self.put("/large.bin", data[::-1])
        self.assertEqual(self.get("/large.bin"), data[::-1])

    def part(self, path, wanted, *headers, status=206, **query):
        """A request with a Range and what it brings: the bytes and where they lie."""
        target = "/api/file?" + urllib.parse.urlencode({"path": path, **query})
        answer = self.w.request(target, headers=self.auth + "".join(h + "\r\n" for h in (f"Range: {wanted}", *headers)))
        self.assertEqual(answer.status, status, (wanted, answer.data[:80]))
        return answer

    def test_ranges(self):
        data = b"".join(hashlib.sha256(struct.pack("<I", i)).digest() for i in range(3000))
        size = len(data)
        self.put("/song.mp3", data)
        for wanted, a, b in (("bytes=0-1", 0, 1), ("bytes=0-0", 0, 0), ("bytes=0-", 0, size - 1), ("bytes=511-512", 511, 512),
                             ("bytes=70001-", 70001, size - 1), (f"bytes={size - 1}-", size - 1, size - 1),
                             ("bytes=5000-9000", 5000, 9000), (f"bytes=5-{size}", 5, size - 1), ("Bytes=6-7 ", 6, 7),
                             ("bytes=9-99999999999999999999", 9, size - 1), ("bytes=-1", size - 1, size - 1),
                             ("bytes=-700", size - 700, size - 1), (f"bytes=-{size}", 0, size - 1),
                             ("bytes=-99999999999", 0, size - 1)):
            answer = self.part("/song.mp3", wanted)
            self.assertEqual(answer.data, data[a:b + 1], wanted)
            self.assertEqual([answer.getheader(k) for k in ("Content-Range", "Accept-Ranges", "Content-Length", "Content-Type")],
                             [f"bytes {a}-{b}/{size}", "bytes", str(b - a + 1), "audio/mpeg"], wanted)
        # None of it is there.
        self.put("/empty.txt", b"")
        for path, wanted, all_of in (("/song.mp3", f"bytes={size}-", size), ("/song.mp3", "bytes=99999999999-", size),
                                     ("/song.mp3", "bytes=-0", size), ("/empty.txt", "bytes=0-", 0), ("/empty.txt", "bytes=-5", 0)):
            answer = self.part(path, wanted, status=416)
            self.assertEqual((answer.getheader("Content-Range"), json.loads(answer.data)),
                             (f"bytes */{all_of}", {"error": "bad_request"}))
        # What it does not understand is no range, and without one nothing says that there are any.
        for wanted in ("bytes=5-4", "bytes=1-2,4-5", "bytes=-", "bytes=", "bytes=a-b", "items=0-1", "bytes 0-1", "0-1",
                       "bytes=1-2x", "bytes=1 -2", "bytes=--1", ""):
            answer = self.part("/song.mp3", wanted, status=200)
            self.assertEqual((answer.data, answer.getheader("Content-Range")), (data, None), wanted)
        answer = self.part("/song.mp3", "bytes=0-1", 'If-Range: "a"', status=200)
        self.assertEqual((answer.data, answer.getheader("Accept-Ranges")), (data, None))
        self.part("/song.mp3", "bytes=0-1", "Range: bytes=2-3", status=400)
        answer = self.part("/song.mp3", "bytes=3-", download=1)
        self.assertEqual((answer.data, answer.getheader("Content-Disposition")),
                         (data[3:], "attachment; filename*=UTF-8''song.mp3"))
        self.part("/nothing.mp3", "bytes=0-", status=404)
        self.part("/DOCS", "bytes=0-", status=400)
        # A range is for a file and nothing else.
        self.assertEqual(self.w.request("/api/status", headers=self.auth + "Range: bytes=0-1\r\n").status, 200)
        self.assertEqual(self.w.request("/", headers="Range: bytes=0-1\r\n").status, 200)

    def test_range_of_a_long_file(self):
        """The clusters before it are looked up in steps, and net_bridge has a bound for each. The file closes
        when the browser leaves, as it does to move within a track."""
        data = b"".join(hashlib.sha256(struct.pack("<I", i)).digest() for i in range(30000))
        self.put("/long.wav", data)
        for at in (len(data) - 5, 200000, 700000):
            self.assertEqual(self.part("/long.wav", f"bytes={at}-{at + 3999}").data, data[at:at + 4000])
        for i in range(6):
            s = Stream(self.w).ask("/api/file?path=/long.wav", headers=self.auth + f"Range: bytes={i * 100000}-\r\n")
            s.abort()
        both = [Stream(self.w).ask("/api/file?path=/long.wav", headers=self.auth + f"Range: bytes={at}-\r\n")
                for at in (900000, 100000, 500000)]
        together(both)
        self.assertEqual([s.response().data for s in both], [data[at:] for at in (900000, 100000, 500000)])
        self.call("DELETE", "file", path="/long.wav")

    def test_range_without_the_card(self):
        self.put("/song.mp3", bytes(300000))
        s = Stream(self.w).ask("/api/file?path=/song.mp3", headers=self.auth + "Range: bytes=250000-\r\n")
        self.w.command(4)
        self.assertEqual(json.loads(self.part("/song.mp3", "bytes=1-2", status=503).data), {"error": "card"})
        self.w.command(4)
        self.assertEqual(self.part("/song.mp3", "bytes=299999-").data, b"\0")
        s.abort()

    def test_pace(self):
        """Bytes do not wait for the next millisecond, which is 64 KB/s, and nobody waits for the others."""
        data = bytes(range(256)) * 600
        for work in (lambda: self.put("/pace.bin", data), lambda: self.get("/pace.bin")):
            began = self.w.now
            work()
            self.assertLess(self.w.now - began, len(data) / 200)
        streams = [Stream(self.w).ask("/api/file?path=/pace.bin", headers=self.auth) for _ in range(3)]
        streams += [Stream(self.w).ask("/fonts/inter.woff2") for _ in range(4)]
        while not all(s.ended for s in streams):
            self.w.together([s.packet() for s in streams])
            sizes = [len(s.data) for s in streams[:3]]
            self.assertLessEqual(max(sizes) - min(sizes), 2920)
        self.assertTrue(all(s.response().data == data for s in streams[:3]))
        # Without work the processor rests.
        began = self.w.now
        for _ in range(3):
            self.w.tick()
        self.assertGreaterEqual(self.w.now - began, 29)

    def test_full(self):
        """Known before the body when the card knows how much is free, and after it when it does not."""
        self.put("/a.txt", b"stays")
        entries, free = self.folder()
        self.assertGreater(free, 1900000)
        s = Stream(self.w).ask("/api/file?path=/a.txt", b"", "PUT", self.auth, length=free + 1)
        self.assertEqual((s.response().status, self.get("/a.txt")), (413, b"stays"))
        self.w.command(6)
        s = Stream(self.w).ask("/api/file?path=/a.txt", bytes(free + 513), "PUT", self.auth)
        answer = s.response()
        self.assertEqual((answer.status, json.loads(answer.data)), (413, {"error": "full"}))
        self.assertEqual(self.get("/a.txt"), b"stays")
        self.folder()
        for _ in range(60):
            self.w.tick()
        self.assertEqual(self.folder(), (entries, free))

    def test_counting(self):
        """A card that does not say how much is free is counted between requests, not during one."""
        _, free = self.folder()
        self.w.command(6)
        page = json.loads(self.call("GET", "files", path="/").data)
        self.assertEqual((page["free"], page["total"]), (0, 0))
        # What changes meanwhile counts as well.
        self.w.tick()
        self.put("/b.bin", bytes(5120))
        for _ in range(60):
            self.w.tick()
        self.assertEqual(self.folder()[1], free - 5120)

    def test_long_folder(self):
        """A folder in pieces. What goes away between two of them hides nothing else."""
        self.call("POST", "folder", path="/many")
        names = [f"{i:03} " + "abcdefghij" * 4 + ".txt" for i in range(260)]
        for name in names:
            self.put("/many/" + name)
        self.assertEqual(self.names("/many"), names)
        # A small request does not wait for a long one.
        long, small = Stream(self.w), Stream(self.w)
        self.w.frames.clear()
        self.w.together([s.packet(f"GET {path} HTTP/1.1\r\nHost: 192.168.77.1\r\n{self.auth}\r\n".encode(), 24)
                         for s, path in ((long, "/api/files?path=/many"), (small, "/api/hello"))])
        self.assertTrue(long.data and small.data)
        self.assertEqual(u16(next(f for f in self.w.frames if b"HTTP/1.1 200" in f), 36), small.port)
        first = json.loads(self.call("GET", "files", path="/many").data)
        self.assertGreater(len(first["entries"]), 90)
        for e in first["entries"]:
            self.call("DELETE", "file", path="/many/" + e["name"])
        self.put("/many/new.txt")
        rest = [e["name"] for e in self.folder("/many", first["next"])[0]]
        self.assertEqual([e["name"] for e in first["entries"]] + rest, names)
        self.assertEqual(self.names("/many"), ["new.txt"] + rest)
        for after, status in ((99999999, 200), (4294967295, 200), ("4294967296", 400), ("x", 400), ("", 400)):
            self.call("GET", "files", path="/many", after=after, status=status)

    def test_names(self):
        for name in ("a?b", "a:b", "end.", "end ", "x*", "|"):
            self.put("/" + name, b"", 400, "path")
            self.call("POST", "folder", path="/" + name, status=400, word="path")
            self.call("POST", "move", status=400, word="path", **{"from": "/info.txt", "to": "/" + name})
        part = ".portal-0123456789ab.part"
        self.put("/" + part, b"", 400, "path")
        self.put("/a", b"left behind")
        self.call("POST", "move", status=400, word="path", **{"from": "/a", "to": "/" + part})
        for method, route, query in (("GET", "files", {}), ("GET", "file", {}), ("PUT", "file", {}), ("DELETE", "file", {}),
                                    ("POST", "folder", {}), ("POST", "move", {"to": "/a"})):
            key = "from" if route == "move" else "path"
            for value in ("", "a", "/a/", "//a", "/a/../b", "/./a", "/a\\b", "/x\n"):
                self.call(method, route, status=400, word="path", **{key: value, **query})
            for value in ("/x\0", "/" + "x" * 255):
                self.call(method, route, status=400, word="bad_request", **{key: value, **query})
            self.call(method, route, status=400, word="path", **query)
        self.assertEqual(self.w.request("/api/file?path=/a&path=/b", headers=self.auth).status, 400)

    def test_move(self):
        self.put("/a.txt", b"a")
        self.put("/b.txt", b"b")
        move = lambda a, b, *more: self.call("POST", "move", b"", *more, **{"from": a, "to": b})
        move("/a.txt", "/b.txt", 409, "exists")
        move("/a.txt", "/B.TXT", 409, "exists")
        self.assertEqual(json.loads(move("/a.txt", "/A.txt").data)["name"], "A.txt")
        self.assertIn("A.txt", self.names())
        self.assertNotIn("a.txt", self.names())
        move("/A.txt", "/A.txt")
        self.call("POST", "folder", path="/F")
        self.call("POST", "folder", path="/F/G")
        move("/F", "/F/G/H", 400, "path")
        move("/F", "/f/x", 400, "path")
        move("/A.txt", "/nowhere/a.txt", 404, "missing")
        move("/nothing", "/x", 404, "missing")
        move("/A.txt", "/F/G/A.txt")
        move("/F", "/DOCS/F")
        self.assertEqual(self.get("/DOCS/F/G/A.txt"), b"a")
        self.assertEqual(self.get("/b.txt"), b"b")
        self.put("/nowhere/a.txt", b"x", 404, "missing")
        self.put("/b.txt/a.txt", b"x", 404, "missing")
        self.put("/DOCS", b"x", 409, "exists")

    def test_held(self):
        """A file that is being sent is not changed under the one who reads it."""
        self.put("/a.bin", bytes(40000))
        s = Stream(self.w).ask("/api/file?path=/a.bin", headers=self.auth)
        self.put("/a.bin", b"x", 409, "busy")
        self.call("DELETE", "file", path="/a.bin", status=409, word="busy")
        self.call("POST", "move", status=409, word="busy", **{"from": "/a.bin", "to": "/b.bin"})
        self.assertEqual(s.response().data, bytes(40000))
        self.put("/a.bin", b"x")

    def test_private(self):
        """No request reaches the accounts, the VPN or the chat, under any name they answer to."""
        self.put("/a", b"")
        for name in ("/vpn", "/VPN/wg.conf", "/Vpn~1", "/accounts", "/ACCOUNTS/mail.txt", "/accoun~1/mail.txt",
                     "/chat.txt", "/CHAT.TXT", "/chat~1.txt", "/link.txt", "/accounts./mail.txt", "/PUBLIC", "/public/x"):
            for method, path, query in (("GET", "files", {"path": name}), ("GET", "file", {"path": name}),
                                        ("PUT", "file", {"path": name}), ("DELETE", "file", {"path": name}),
                                        ("POST", "folder", {"path": name}), ("POST", "move", {"from": name, "to": "/b"}),
                                        ("POST", "move", {"from": "/a", "to": name})):
                target = f"/api/{path}?" + urllib.parse.urlencode(query)
                answer = self.w.request(target, b"", method, self.auth)
                self.assertGreaterEqual(answer.status, 400, (method, target))
        self.assertEqual(self.names(), ["DOCS", "info.txt", "EMPTY.TXT", "a"])
        for name in ("/sumios.upd", "/SumiOS-tests", "/SUMIOS~1.UPD"):
            self.put(name, b"", 403, "path")
            self.call("DELETE", "file", path=name, status=403, word="path")
            self.call("POST", "folder", path=name, status=403, word="path")
            self.call("POST", "move", status=403, word="path", **{"from": "/a", "to": name})
        for method in ("DELETE", "PUT"):
            self.call(method, "file", path="/", status=400, word="path")

    def test_vault(self):
        """The vault can be copied to the computer, and nothing in its folder changes, under either name."""
        self.put("/a", b"mine")
        self.w.command(7)
        short = 2166136261  # The card layer makes the short name of a long one from its hash.
        for c in b"passwords":
            short = (short ^ c) * 16777619 & 0xffffffff
        short = f"/f{short & 0xfffffff:07x}"
        self.assertIn("passwords", self.names())
        files = {"vault.bin": b"SV01", "vault.bak": b"SV01 before", "vault.tmp": b"SV01 not whole"}
        for folder in ("/passwords", "/PassWords", short, short.upper()):
            self.assertEqual(self.names(folder), list(files))
            for name, data in files.items():
                self.assertEqual(self.get(f"{folder}/{name}"), data)
            for name in ("", "/vault.bin", "/VAULT.BAK", "/vault.tmp", "/new", "/new/deeper"):
                path = folder + name
                self.put(path, b"x", 403, "path")
                self.call("DELETE", "file", path=path, status=403, word="path")
                self.call("POST", "folder", path=path, status=403, word="path")
                self.call("POST", "move", status=403, word="path", **{"from": path, "to": "/b"})
                self.call("POST", "move", status=403, word="path", **{"from": "/a", "to": path})
        self.assertEqual(self.names(), ["DOCS", "info.txt", "EMPTY.TXT", "a", "passwords"])
        self.assertEqual({name: self.get("/passwords/" + name) for name in self.names("/passwords")}, files)
        self.assertEqual(self.get("/a"), b"mine")
        self.w.command(4)
        self.call("DELETE", "file", path=short + "/vault.bin", status=503, word="card")
        self.w.command(4)

    def test_card_out(self):
        """The card pulled out in the middle of everything."""
        self.put("/a.bin", b"old" * 10000)
        load = Stream(self.w).ask("/api/file?path=/a.bin", headers=self.auth)
        save = Stream(self.w).ask("/api/file?path=/a.bin2", b"n" * 5000, "PUT", self.auth, length=40000)
        self.w.command(4)
        answer = save.send(b"n" * 35000).response()
        self.assertEqual((answer.status, json.loads(answer.data)), (503, {"error": "card"}))
        # Cut off, so that no browser takes a part for the file.
        with self.assertRaises(ConnectionResetError):
            load.response()
        for method, route, query in (("GET", "files", {"path": "/"}), ("GET", "file", {"path": "/a.bin"}),
                                    ("PUT", "file", {"path": "/b"}), ("DELETE", "file", {"path": "/a.bin"}),
                                    ("POST", "folder", {"path": "/b"}), ("POST", "move", {"from": "/a.bin", "to": "/b"})):
            self.call(method, route, status=503, word="card", **query)
        self.assertEqual(self.w.request("/api/status", headers=self.auth).status, 200)
        self.w.command(4)
        self.assertEqual(self.get("/a.bin"), b"old" * 10000)
        self.assertNotIn("a.bin2", self.names())
        # Out and in again between two pieces: the rest does not go to a card that may be another one.
        save = Stream(self.w).ask("/api/file?path=/a.bin", b"n" * 5000, "PUT", self.auth, length=40000)
        self.w.command(4)
        self.call("GET", "files", path="/", status=503, word="card")
        self.w.command(4)
        self.assertEqual(save.send(b"n" * 35000).response().status, 503)
        self.assertEqual(self.get("/a.bin"), b"old" * 10000)

    def test_card_out_of_a_listing(self):
        self.call("POST", "folder", path="/many")
        for i in range(200):
            self.put(f"/many/{i:03} " + "abcdefghij" * 5)
        page = json.loads(self.call("GET", "files", path="/many").data)
        self.w.command(4)
        self.call("GET", "files", path="/many", after=page["next"], status=503, word="card")
        self.w.command(4)
        self.assertEqual(len(page["entries"]) + len(self.folder("/many", page["next"])[0]), 200)


SECRET = "s3cret-T0ken"
SHOP = {"hosts": ["api.example.com", "{server}"], "account": "server? user? token* all!",
        "auth": {"header": "Authorization", "value": "Bearer {token}", "hosts": ["{server}"]}}
NEWER = {"hosts": ["cdn.example.com", "{server}"], "account": "server? token* region?",
         "auth": {"header": "Authorization", "value": "Bearer {token}", "hosts": ["{server}"]}}


class BesideAnApp(unittest.TestCase):
    """The owner opens an app on the device, uses it and closes it, while the browser goes on. The app has as many
    files open as it may, and the bridge checks its last error after every step and that neither side can use a
    handle of the other."""
    login = Portal.login
    call, put, get, folder, names = Files.call, Files.put, Files.get, Files.folder, Files.names
    OPEN, USE, CLOSE = 2004, 2005, 2006

    def setUp(self):
        self.w = Cable()
        self.addCleanup(self.w.close)
        self.login()

    def left(self, uses):
        """What the app closed or added to a file is there, and what it had not finished is dropped."""
        for name, times in ("/app0.txt", uses), ("/app1.txt", uses), ("/app2.txt", 0):
            self.assertEqual(self.get(name), b"beside " * times, name)
            self.call("DELETE", "file", path=name)

    def test_upload(self):
        data = bytes(range(251)) * 100
        for opened, used, closed in (0, 1000, 5000), (3000, 3000, len(data)), (len(data), len(data), len(data)):
            with self.subTest(opened=opened, closed=closed):
                s = Stream(self.w).ask("/api/file?path=/up.bin", data[:opened], "PUT", self.auth, length=len(data))
                self.w.command(self.OPEN)
                s.send(data[opened:used])
                self.w.command(self.USE)
                s.send(data[used:closed])
                self.w.command(self.USE)
                self.w.command(self.CLOSE)
                self.assertEqual(s.send(data[closed:]).response().status, 200)
                self.assertEqual(self.get("/up.bin"), data)
                self.left(2)
                self.call("DELETE", "file", path="/up.bin")

    def test_download(self):
        data = bytes(range(251)) * 400
        self.put("/down.bin", data)
        s = Stream(self.w).ask("/api/file?path=/down.bin", headers=self.auth)
        for command in self.OPEN, self.USE, self.USE, self.CLOSE:
            s.step()
            self.assertLess(len(s.data), len(data))
            self.w.command(command)
        self.assertEqual(s.response().data, data)
        self.left(2)

    def test_three_and_three(self):
        """The Portal has its own places for files, so nobody waits for the app's."""
        data = bytes(range(256)) * 300
        self.put("/pace.bin", data)
        self.w.command(self.OPEN)
        streams = [Stream(self.w).ask("/api/file?path=/pace.bin", headers=self.auth) for _ in range(3)]
        self.w.command(self.USE)
        together(streams)
        self.assertTrue(all(s.response().data == data for s in streams))
        self.w.command(self.CLOSE)
        self.left(1)

    def test_same_file(self):
        """What the app writes is busy for the browser, and not half there."""
        self.put("/app0.txt", b"before")
        self.w.command(self.OPEN)
        self.w.command(self.USE)
        self.call("GET", "file", path="/app0.txt", status=409, word="busy")
        self.put("/app0.txt", b"browser", 409, "busy")
        self.call("DELETE", "file", path="/app0.txt", status=409, word="busy")
        self.call("POST", "move", status=409, word="busy", **{"from": "/app0.txt", "to": "/gone.txt"})
        self.w.command(self.CLOSE)
        self.left(1)
        self.put("/app0.txt", b"browser")
        self.assertEqual(self.get("/app0.txt"), b"browser")

    def test_settings_and_pairing(self):
        """These go on."""
        self.w.command(self.OPEN)
        other = self.w.request("/api/pair", b'{"code":"' + self.w.code + b'"}', "POST")
        self.assertEqual((other.status, self.w.sessions), (200, 2))
        version = json.loads(self.call("GET", "settings").data)["version"]
        self.w.redrawn = False
        self.call("POST", "settings", json.dumps({"version": version, "brightness": 3}).encode())
        self.assertTrue(self.w.redrawn)
        self.w.command(self.CLOSE)

    def test_portal_ends(self):
        """The Portal goes, by a reset of the bus or closed on the device, and the app keeps its files."""
        s = Stream(self.w).ask("/api/file?path=/up.bin", b"x" * 5000, "PUT", self.auth, length=9000)
        self.w.command(self.OPEN)
        self.w.command(self.USE)
        self.w.command(2008)
        self.w.command(self.USE)
        self.assertEqual((s.ended, self.w.state), (False, 0))
        self.w.command(self.CLOSE)
        self.w.replug()
        self.login()
        self.left(2)
        self.assertNotIn("up.bin", self.names())
        self.w.command(self.OPEN)
        self.w.command(1)
        self.assertEqual((self.w.state, self.w.sessions, self.w.code), (3, 0, bytes(6)))
        self.w.command(self.USE)
        self.w.command(self.CLOSE)


class Accounts(unittest.TestCase):
    """The forms for accounts, over the cable, with the files on the FAT32 fixture."""
    login = Portal.login

    def setUp(self):
        old = partition(package("news"), package("shop", declares=SHOP), package("snake"),
                        package("other", "Foreign", SHOP), package("open", declares={"hosts": ["a.example.com"]}))
        new = partition(package("shop", declares=NEWER), package("news"))
        self.w = Cable(images=[old, new])
        self.addCleanup(self.w.close)
        self.login()

    def raw(self, *parts, **more):
        more.setdefault("headers", self.auth)
        return self.w.request("/api/service", "\n".join(parts).encode(), "POST", **more)

    def call(self, *parts, code=None):
        answer = self.raw(*parts)
        if code is None:
            self.assertEqual(answer.status, 200, answer.data)
            return answer.data.decode()
        self.assertEqual(answer.status, 409, parts)
        self.assertEqual((answer.status, json.loads(answer.data)), (409, {"error": "service", "code": code}))

    def access(self, ident="shop"):
        return json.loads(self.call(ident, "access"))

    def agree(self, *lines, ident="shop", digest=None, code=None):
        return self.call(ident, "agree", digest or self.access(ident)["digest"], *lines, code=code)

    def list(self):
        return json.loads(self.w.request("/api/apps?accounts=1", headers=self.auth).data)["apps"]

    def never_sent(self, *secrets):
        self.assertGreater(len(self.w.frames), 5)
        sent = b"".join(frame[54:] for frame in self.w.frames)
        for secret in secrets:
            self.assertNotIn(secret.encode(), sent)

    def test_list(self):
        self.assertEqual(self.list(), [
            {"id": "news", "name": "News", "account": "service", "profiles": 0},
            {"id": "shop", "name": "Shop", "account": "app", "agreed": False, "profiles": 0},
            {"id": "open", "name": "Open", "account": "app", "agreed": True, "profiles": 0}])

    def test_profiles(self):
        """How many accounts there are and what the first is called, without a secret."""
        def said(ident):
            app = {app["id"]: app for app in self.list()}[ident]
            return app.get("profiles"), app.get("label")
        news = "[profile]\nname=%s\nurl=https://example.com/feed.xml\n"
        self.call("news", "save", news % 'Kawa "ł"' + news % "Two")
        self.assertEqual(said("news"), (2, 'Kawa "ł"'))
        self.call("news", "save", news % ("ż" * 24) * 8)
        self.assertEqual(said("news"), (8, "ż" * 24))
        self.call("news", "save")
        self.assertEqual(said("news"), (0, None))
        # The first plain value of an app: no secret and no switch.
        self.agree(f"token={SECRET}", "all=1")
        self.assertEqual(said("shop"), (1, None))
        self.agree("user=" + "a" + "ł" * 60)
        self.assertEqual(said("shop"), (1, "a" + "ł" * 23))
        self.agree("server=home.example.com", f"token={SECRET}")
        self.assertEqual(said("shop"), (1, "home.example.com"))
        self.assertEqual(said("open"), (0, None))
        # Without a card nobody can tell, but for servers that are fixed.
        self.w.command(4)
        self.assertEqual([said(i) for i in ("news", "shop", "open")], [(None, None), (None, None), (0, None)])
        self.w.command(4)
        self.assertEqual(said("shop"), (1, "home.example.com"))
        self.call("shop", "forget")
        self.assertEqual(said("shop"), (0, None))
        self.never_sent(SECRET)

    def test_session(self):
        for headers in ("", "Cookie: sumi=" + "0" * 32 + "\r\nOrigin: http://192.168.77.1\r\n"):
            self.assertEqual(self.raw("shop", "access", headers=headers).status, 401 if headers else 403)
            self.assertEqual(self.w.request("/api/apps?accounts=1", headers=headers).status, 401)
        self.assertEqual(self.raw("shop", "access", headers=self.cookie).status, 403)
        self.assertEqual(self.raw("shop", "access", headers=self.cookie + "Origin: http://evil.example\r\n").status, 403)
        self.assertEqual(self.raw("shop", "access", headers=self.cookie + "Origin: http://192.168.77.1\r\n").status, 200)
        # Signed out between two pieces of a request: nothing is saved.
        body = f"shop\nagree\n{self.access()['digest']}\ntoken={SECRET}".encode()
        stream = Stream(self.w).ask("/api/service", body[:-4], "POST", self.auth, length=len(body))
        self.w.request("/api/logout-all", method="POST", headers=self.auth)
        self.assertEqual(stream.send(body[-4:]).response().status, 401)
        self.login()
        self.assertEqual(self.access()["state"], "new")

    def test_agree(self):
        first = self.access()
        self.assertEqual(first, {
            "digest": hashlib.sha256(network.pack({"network": SHOP})).hexdigest(), "state": "new",
            "section": ["fserver?", "fuser?", "ftoken*", "fall!", "hapi.example.com", "H{server}",
                        "aAuthorization: Bearer {token}"], "values": {}, "stored": []})
        self.assertEqual(self.agree("server=home.example.com:8443", "user=Łucja \"L\"", f"token={SECRET}", "all=1"), "")
        now = self.access()
        self.assertEqual((now["state"], now["values"], now["stored"]),
                         ("agreed", {"server": "home.example.com:8443", "user": 'Łucja "L"', "all": "1"}, ["token"]))
        self.assertEqual([app.get("agreed") for app in self.list()], [None, True, True])
        # What is not sent stays, what is empty goes.
        self.agree("user=", "all=0")
        now = self.access()
        self.assertEqual((now["values"], now["stored"]), ({"server": "home.example.com:8443", "all": "0"}, ["token"]))
        # The secret never goes to another server without being typed again.
        self.agree("server=evil.example.com", code=-8)
        self.assertEqual(self.access()["values"]["server"], "home.example.com:8443")
        self.agree("server=new.example.com", "token=other-one")
        self.assertEqual(self.access()["values"]["server"], "new.example.com")
        self.assertEqual(self.call("shop", "forget"), "")
        self.assertEqual(self.access(), first)
        self.assertEqual(self.list()[1]["agreed"], False)
        self.never_sent(SECRET, "other-one")

    def test_official(self):
        """Fixed servers only: allowed without a word, until the owner takes it back."""
        def agreed():
            return next(app["agreed"] for app in self.list() if app["id"] == "open")
        first = self.access("open")
        self.assertEqual((first["state"], first["section"], first["values"], first["stored"], agreed()),
                         ("official", ["ha.example.com"], {}, [], True))
        self.assertEqual(self.agree(ident="open"), "")
        self.assertEqual(self.access("open"), first)
        for _ in range(2):
            self.assertEqual(self.call("open", "withdraw"), "")
            self.assertEqual((self.access("open")["state"], agreed()), ("new", False))
        # Forgetting is not allowing.
        self.assertEqual(self.call("open", "forget"), "")
        self.assertEqual((self.access("open")["state"], agreed()), ("new", False))
        self.agree(ident="open", digest="0" * 64, code=-8)
        self.agree("user=ann", ident="open", code=-4)
        self.assertEqual((self.access("open")["state"], agreed()), ("new", False))
        # The store refuses, and nothing changes.
        self.w.command(9)
        self.assertEqual(self.raw("open", "agree", first["digest"]).status, 409)
        self.assertFalse(agreed())
        self.w.command(9)
        self.assertEqual(self.agree(ident="open"), "")
        self.assertEqual(self.access("open"), first)
        self.w.command(9)
        self.assertEqual(self.raw("open", "withdraw").status, 409)
        self.assertTrue(agreed())

    def test_withdraw(self):
        """The word goes, and what was typed stays for the next one."""
        self.agree("server=home.example.com", "user=ann", f"token={SECRET}")
        self.assertEqual(self.call("shop", "withdraw"), "")
        now = self.access()
        self.assertEqual((now["state"], now["values"], now["stored"]),
                         ("new", {"server": "home.example.com", "user": "ann"}, ["token"]))
        self.assertFalse(self.list()[1]["agreed"])
        self.assertEqual(self.call("shop", "withdraw"), "")
        self.agree()
        self.assertEqual((self.access()["state"], self.access()["stored"]), ("agreed", ["token"]))
        for request in (("news", "withdraw"), ("other", "withdraw"), ("snake", "withdraw")):
            self.call(*request, code=-4)
        self.never_sent(SECRET)

    def test_refusals(self):
        digest = self.access()["digest"]
        self.agree(f"token={SECRET}", digest="0" * 64, code=-8)
        self.agree(f"token={SECRET}", digest=digest[:-1], code=-8)
        for lines in ([], ["token="], ["token=a", "token=b"], ["token=a", "keep=0"], ["token=a", "noise"],
                      ["token=" + "x" * 257], ["token=a", "all=2"], ["token=a", "user=\x01"],
                      ["token=a", "server=https://home.example.com"], ["token=a", "server=192.168.1.1"],
                      ["token=a", "agreed " + digest], ["token=a", "Token=b"], ["token=a", "=b"]):
            self.agree(*lines, code=-4)
        self.assertEqual(self.access()["state"], "new")
        for request in (("snake", "access"), ("other", "access"), ("chat", "settings"), ("", "access"),
                        ("shop", "settings"), ("shop", "save"), ("news", "access"), ("news", "list"),
                        ("news", "forget"), ("shop",), ("x" * 40, "access"), ("shop", "access\0"), ("poll", "0")):
            self.call(*request, code=-4)
        self.assertEqual(self.raw().status, 400)
        # Too long is known before the body.
        for size, status in ((4159, None), (4160, 409), (4294967295, 409)):
            stream = Stream(self.w).ask("/api/service", b"", "POST", self.auth, length=size)
            if status:
                self.assertEqual(json.loads(stream.response().data)["code"], -6)
            else:
                self.assertEqual(stream.data, b"")
                stream.abort()

    def test_update(self):
        self.agree("server=home.example.com", "user=ann", f"token={SECRET}")
        before = self.access()["section"]
        self.w.command(3)
        self.assertFalse(self.list()[0]["agreed"])
        now = self.access()
        self.assertEqual((now["state"], now["before"], now["values"], now["stored"]),
                         ("changed", before, {"server": "home.example.com"}, ["token"]))
        self.assertEqual(self.agree("region=eu"), "")
        now = self.access()
        self.assertEqual((now["state"], now["values"], now["stored"]),
                         ("agreed", {"server": "home.example.com", "region": "eu"}, ["token"]))
        self.assertNotIn("before", now)
        self.never_sent(SECRET)

    def test_field_becomes_secret(self):
        """A value saved in the open is not shown once the app calls it a secret."""
        self.w.close()
        hidden = dict(SHOP, account="server? user?* token* all!")
        self.w = Cable(images=[partition(package("shop", declares=d)) for d in (SHOP, hidden)])
        self.addCleanup(self.w.close)
        self.login()
        self.agree("user=ann-in-the-open", "token=t")
        self.w.command(3)
        now = self.access()
        self.assertEqual((now["state"], now["values"], now["stored"]), ("changed", {}, ["user", "token"]))
        self.agree()
        self.assertEqual(self.access()["stored"], ["user", "token"])
        self.never_sent("ann-in-the-open")

    def test_longest(self):
        """The most of everything, changed by an update, and answered in one connection."""
        fields = ["f" * 14 + letter for letter in "abcdefgh"]
        def section(first):
            hosts = [f"{first}{i}." + "x" * 60 + "." + "y" * 60 + "." + "z" * 60 + "." + "w" * 55 + ".example.com:65535"
                     for i in range(8)]
            return {"hosts": hosts, "account": " ".join(name + "?" for name in fields)}
        self.w.close()
        self.w = Cable(images=[partition(package("shop", declares=section(c))) for c in "ab"])
        self.addCleanup(self.w.close)
        self.login()
        for value in ("v" * 256, '"' * 256, "\u0142" * 128):
            self.agree(*[f"{name}={value}" for name in fields])
            self.assertEqual(self.access()["values"], {name: value for name in fields})
            self.w.command(3)
            now = self.access()
            self.assertEqual((now["state"], now["values"]), ("changed", {name: value for name in fields}))
            if value[0] != '"':
                self.assertEqual(len(now["before"]), 16)

    def test_service(self):
        self.assertEqual(self.call("news", "settings"), "")
        profile = "[profile]\nname=Tech\nurl=https://example.com/feed.xml\n"
        self.assertEqual(self.call("news", "save", profile), "")
        self.assertEqual(self.call("news", "settings"), profile)
        self.call("news", "save", "[profile]\nname=Tech\nurl=http://example.com\n", code=-4)
        self.assertEqual(self.call("news", "settings"), profile)
        self.assertEqual(self.call("news", "save", profile * 8), "")
        self.assertEqual(self.call("news", "settings"), profile * 8)
        # The longest text that fits, with the room for both copies in one connection.
        tight = "".join(f"[profile]\nname={i}\nurl=https://example.com/{'x' * 290}\nuser={'y' * 120}\n"
                        for i in range(8))
        self.assertEqual(self.call("news", "save", tight), "")
        self.assertEqual(self.call("news", "settings"), tight)
        self.assertEqual(self.call("news", "save", ""), "")
        self.assertEqual(self.call("news", "settings"), "")

    def test_service_secret(self):
        self.w.close()
        self.w = Cable(images=[partition(package("nami"))])
        self.addCleanup(self.w.close)
        self.login()
        account = "[profile]\nname=Home\nurl=https://music.example.com\nuser=ann\npassword="
        self.call("nami", "save", account + SECRET + "\n")
        shown = self.call("nami", "settings")
        self.assertIn("stored=1", shown)
        self.call("nami", "save", account + "\nkeep=0\n")
        self.call("nami", "save", account.replace("music", "evil") + "\nkeep=0\n", code=-8)
        self.assertEqual(self.call("nami", "settings"), shown)
        self.never_sent(SECRET)

    def test_card(self):
        """The files are out of reach of the file requests, and a missing card is no empty form."""
        def no_card(*request):
            answer = self.raw(*request)
            self.assertEqual((answer.status, json.loads(answer.data)), (503, {"error": "card"}), request)
        self.agree(f"token={SECRET}")
        for name in ("shop.net", "shop.had"):
            answer = self.w.request("/api/file?path=/accounts/" + name, headers=self.auth)
            self.assertNotEqual(answer.status, 200)
        digest = self.access()["digest"]
        self.w.command(4)
        for request in (("shop", "access"), ("shop", "agree", digest), ("shop", "withdraw"), ("shop", "forget"),
                        ("open", "forget"), ("news", "settings"),
                        ("news", "save", "[profile]\nname=Tech\nurl=https://example.com/feed.xml\n")):
            no_card(*request)
        self.w.command(4)
        self.assertEqual((self.access()["state"], self.access()["stored"]), ("agreed", ["token"]))

    def test_words_without_card(self):
        """The word on an app with fixed servers is in flash, and on any other app on the card."""
        self.agree(f"token={SECRET}")
        digests = {ident: self.access(ident)["digest"] for ident in ("shop", "open")}
        for ident, action, works in (("open", "withdraw", True), ("open", "agree", True),
                                     ("shop", "withdraw", False), ("shop", "agree", False)):
            with self.subTest(app=ident, action=action):
                rest = [digests[ident]] if action == "agree" else []
                if ident == "open":
                    self.call(ident, *(["withdraw"] if action == "agree" else ["agree", digests[ident]]))
                before = self.access(ident)
                self.w.command(4)
                answer = self.raw(ident, action, *rest)
                self.w.command(4)
                now = self.access(ident)
                self.assertEqual((answer.status, answer.data), (200, b"") if works else (503, b'{"error":"card"}'))
                if works:
                    self.assertEqual(now["state"], "official" if action == "agree" else "new")
                else:
                    self.assertEqual((now, now["state"]), (before, "agreed"))
        self.never_sent(SECRET)

    def test_shown_without_card(self):
        """The list and the form lead to what works, and nobody is said to have agreed or not when only
        the card knows."""
        def listed():
            return {app["id"]: app.get("agreed") for app in self.list()}
        self.agree(f"token={SECRET}")
        shown = self.access("open")
        self.w.command(4)
        self.assertEqual((listed(), self.access("open")), ({"news": None, "shop": None, "open": True}, shown))
        self.call("open", "withdraw")
        self.assertEqual((listed()["open"], self.access("open")["state"]), (False, "new"))
        self.w.command(4)
        self.assertEqual(listed(), {"news": None, "shop": True, "open": False})


def pem(label="CERTIFICATE", size=600, ends="\n", fill=b"\x30\x82"):
    data = base64.b64encode((fill * size)[:size]).decode()
    lines = [f"-----BEGIN {label}-----", *(data[i:i + 64] for i in range(0, len(data), 64)), f"-----END {label}-----", ""]
    return ends.join(lines)


class Docker(unittest.TestCase):
    """The three files of each profile. Cuts at every write are in test_files.c."""
    login = Portal.login
    raw, call, list, never_sent = Accounts.raw, Accounts.call, Accounts.list, Accounts.never_sent

    def setUp(self):
        self.w = Cable(images=[partition(package("docker"), package("news"))])
        self.addCleanup(self.w.close)
        self.login()

    def save(self, *names):
        self.call("docker", "save", *(f"[profile]\nname={n}\nhost={n.lower()}.example.com" for n in names), "")

    def key(self, n, kind, text, code=None):
        return self.call("docker", "key", f"{n} {kind}", text, code=code)

    def keys(self):
        """The files that are there, as 1ca."""
        found = json.loads(self.call("docker", "keys"))
        self.assertEqual((set(found), [list(k) for k in found["keys"]]), ({"keys"}, [["ca", "crt", "key"]] * 8))
        return [f"{i}{kind}" for i, k in enumerate(found["keys"], 1) for kind in k if k[kind]]

    def names(self):
        text = self.call("docker", "settings")
        return re.findall("name=(.*)", text)

    def files(self):
        self.w.command(13)
        return sorted(self.w.request("/api/file?path=/accounts.txt", headers=self.auth).data.decode().split())

    def test_files(self):
        self.assertEqual(self.keys(), [])
        secret = pem("PRIVATE KEY", fill=b"secret bytes")
        self.save("Home", "Work")
        for n, kind, text in ((1, "ca", pem()), (1, "crt", "Bag Attributes\n" + pem(ends="\r\n")), (1, "key", secret),
                              (2, "key", pem("RSA PRIVATE KEY")), (8, "key", pem("EC PRIVATE KEY")), (2, "ca", pem() + pem())):
            self.assertEqual(self.key(n, kind, text), "")
        self.assertEqual(self.keys(), ["1ca", "1crt", "1key", "2ca", "2key", "8key"])
        self.key(1, "ca", pem(size=900))
        self.key(1, "crt", "")
        self.key(1, "crt", "")  # Nothing to take away.
        self.assertEqual(self.keys(), ["1ca", "1key", "2ca", "2key", "8key"])
        self.assertEqual(self.files(), ["dock1.ca", "dock1.key", "dock2.ca", "dock2.key", "dock8.key", "docker.ini"])
        # Nothing brings them back.
        for path in ("/accounts/dock1.key", "/ACCOUN~1/dock1.key"):
            self.assertNotEqual(self.w.request("/api/file?path=" + path, headers=self.auth + "Range: bytes=0-9\r\n").status, 206)
        for action in ("settings", "hosts", "access"):
            self.raw("docker", action)
        self.never_sent(*secret.split("\n")[1:3], "BEGIN")

    def test_refused(self):
        self.key(1, "key", pem("PRIVATE KEY"))
        for kind, text in (("key", pem()), ("ca", pem("PRIVATE KEY")), ("crt", pem("PUBLIC KEY")),
                           ("key", pem("ENCRYPTED PRIVATE KEY")),
                           ("key", pem("RSA PRIVATE KEY").replace("\n", "\nProc-Type: 4,ENCRYPTED\nDEK-Info: AES-128-CBC,00\n\n", 1)),
                           ("ca", "x"), ("ca", " "), ("ca", "-----BEGIN CERTIFICATE-----\nMIIB"),
                           ("ca", "-----BEGIN CERTIFICATE-----\n!!!!\n-----END CERTIFICATE-----"),
                           ("ca", "-----BEGIN CERTIFICATE-----\n-----END CERTIFICATE-----"),
                           ("ca", pem()[:-60] + "\0" + pem()[-59:])):
            self.key(1, kind, text, code=-4)
        for head in ("", "1", "0 ca", "9 ca", "1 CA", "1 pem", "1  ca", "1 ca ", "11 ca", "1ca", "x ca", "-1 ca", "1 " + "c" * 30):
            self.call("docker", "key", head, pem(), code=-4)
        self.call("docker", "key", code=-4)
        self.assertEqual(self.keys(), ["1key"])
        self.assertEqual(self.raw("news", "keys").status, 409)
        self.assertEqual(self.raw("news", "drop", "1").status, 409)
        self.assertEqual(self.raw("docker", "keys", headers="Origin: http://192.168.77.1\r\n").status, 401)
        self.assertEqual(self.files(), ["dock1.key"])

    def test_longest(self):
        text = pem(size=2220)
        text = "#" * (3071 - len(text)) + text
        self.key(8, "crt", text)
        self.assertEqual(self.keys(), ["8crt"])
        self.key(1, "crt", "#" + text, code=-6)
        self.key(1, "crt", "#" * 2000 + text, code=-6)
        self.assertEqual(self.keys(), ["8crt"])

    def test_drop(self):
        self.save("A", "B", "C")
        for name in ("1ca", "1key", "2ca", "2crt", "2key", "3ca", "4crt"):
            self.key(name[0], name[1:], pem("PRIVATE KEY" if name[1:] == "key" else "CERTIFICATE"))
        for rest in ("", "0", "9", "4", "x", "1 ", "11", "1\n"):
            self.call("docker", "drop", rest, code=-4)
        self.assertEqual(len(self.keys()), 7)
        self.assertEqual(self.call("docker", "drop", "2"), "")
        self.assertEqual((self.names(), self.keys()), (["A", "C"], ["1ca", "1key", "2ca", "3crt"]))
        self.assertEqual({a["id"]: a for a in self.list()}["docker"],
                         {"id": "docker", "name": "Docker", "account": "service", "profiles": 2, "label": "A"})
        self.call("docker", "drop", "1")
        self.assertEqual((self.names(), self.keys()), (["C"], ["1ca", "2crt"]))
        self.call("docker", "drop", "1")
        self.assertEqual((self.names(), self.keys(), self.files()), ([], ["1crt"], ["dock1.crt"]))
        self.call("docker", "drop", "1", code=-4)

    def test_eight(self):
        """The longest of everything still fits, also the answer to `drop` for a full list."""
        names = ["n" * 47 + str(i) for i in range(8)]
        self.save(*names)
        for i in range(1, 9):
            for kind in ("ca", "crt", "key"):
                self.key(i, kind, pem("PRIVATE KEY" if kind == "key" else "CERTIFICATE", size=60 + i))
        self.assertEqual(len(self.keys()), 24)
        self.call("docker", "drop", "1")
        self.assertEqual((self.names(), len(self.keys()), len(self.files())), (names[1:], 21, 22))

    def test_card(self):
        self.save("A", "B")
        self.key(2, "ca", pem())
        self.w.command(4)
        for request in (("keys",), ("key", "1 ca", pem()), ("key", "2 ca", ""), ("drop", "1")):
            answer = self.raw("docker", *request)
            self.assertEqual((answer.status, json.loads(answer.data)), (503, {"error": "card"}), request)
        self.w.command(4)
        self.assertEqual((self.names(), self.keys()), (["A", "B"], ["2ca"]))


def ssh_keygen(kind, password="", *options):
    """A key file of OpenSSH and its public line without the comment."""
    with tempfile.TemporaryDirectory() as folder:
        path = str(Path(folder, "key"))
        subprocess.run(["ssh-keygen", "-q", "-t", kind, "-N", password, "-C", "somebody", *options, "-f", path],
                       check=True, stdin=subprocess.DEVNULL)
        return Path(path).read_text(), Path(path + ".pub").read_text().rsplit(" ", 1)[0]


class SshKeys(unittest.TestCase):
    """The login keys of SSH hosts. The files and cuts are in test_files.c, the key files in test_ssh_key.c."""
    login = Portal.login
    raw, call, list, never_sent, files = Accounts.raw, Accounts.call, Accounts.list, Accounts.never_sent, Docker.files

    def setUp(self):
        self.w = Cable(images=[partition(package("ssh"), package("news"))])
        self.addCleanup(self.w.close)
        self.login()
        self.signed_in = len(self.w.frames)  # The session is such a number too.

    def host(self, name, key="", user="ola", port="22", password="", keep=None, at=None, pin=None):
        """Each host has a pin of its own, by its name."""
        return f"[profile]\nname={name}\nhost={at or name}.example.com\nport={port}\nuser={user}\npassword={password}\n" \
               f"pin=SHA256:{(pin or name) * 43}\nkey={key}\n" + ("" if keep is None else f"keep={keep}\n")

    def save(self, *hosts, code=None):
        return self.call("ssh", "save", "".join(hosts), code=code)

    def new(self, text="new"):
        answer = self.call("ssh", "key", text)
        self.assertRegex(answer, r"^key=[1-9][0-9]? [A-Za-z0-9+/]{43}\n$")
        return answer[4:-1]

    def keys(self):
        return re.findall("\nkey=(.+)", self.call("ssh", "settings"))

    def nothing_private(self):
        """The bridge's random numbers count up, so any part of a private key would show."""
        sent, run = b"".join(frame[54:] for frame in self.w.frames[self.signed_in:]), bytes(range(256)) * 2
        self.assertGreater(len(sent), 1000)
        for i in range(256):
            part = run[i:i + 12]
            self.assertFalse(part in sent or base64.b64encode(part) in sent or part.hex().encode() in sent.lower())

    def test_new(self):
        first = self.new()
        self.assertEqual(self.save(self.host("a", first)), "")
        second = self.new()
        self.assertEqual((first[:2], second[:2], first[2:] == second[2:]), ("1 ", "2 ", False))
        self.save(self.host("a", first), self.host("b", second))
        self.assertEqual((self.keys(), self.files()), ([first, second], ["ssh.ini", "ssh1.key", "ssh2.key"]))
        for path in ("/accounts/ssh1.key", "/ACCOUN~1/ssh1.key"):
            self.assertNotEqual(self.w.request("/api/file?path=" + path, headers=self.auth + "Range: bytes=0-9\r\n").status, 206)
        for action in ("hosts", "access", "tidy", "keys"):
            self.raw("ssh", action)
        self.nothing_private()

    def test_places_shift(self):
        """What is removed takes its key along, and nobody else gets it."""
        a, b, c = self.new(), self.new(), self.new()
        self.save(self.host("a", a), self.host("b", b), self.host("c", c))
        self.save(self.host("b", b), self.host("c", c))
        self.assertEqual((self.keys(), self.files()), ([b, c], ["ssh.ini", "ssh2.key", "ssh3.key"]))
        self.save(self.host("c", c), self.host("b", b))  # Another order is no other host.
        self.assertEqual(self.keys(), [c, b])
        for hosts in ((self.host("c", b), self.host("b", c)), (self.host("c", b),), (self.host("c", c), self.host("d", c)),
                      (self.host("d", c),), (self.host("c", b[:2] + c[2:]),),
                      (self.host("c", a),), (self.host("c", "9 " + c[2:]),)):
            self.save(*hosts, code=-8)
        for bad in ("3", "0 " + c[2:], "17 " + c[2:], c + "A", c[:-1], "x " + c[2:], c[:-1] + "=", "3  " + c[3:]):
            self.save(self.host("c", bad), code=-4)
        self.assertEqual((self.keys(), self.files()), ([c, b], ["ssh.ini", "ssh2.key", "ssh3.key"]))
        # The user may change, and an empty port is 22.
        self.save(self.host("c", c, user="jan", port=""), self.host("b"), code=-4)  # Neither key nor password.
        self.save(self.host("c", c, user="jan", port=""), self.host("b", password="x"))
        self.assertEqual((self.keys(), self.files()), ([c], ["ssh.ini", "ssh3.key"]))
        # A free place is used again, for another key.
        again = self.new()
        self.assertEqual(again[:2], "1 ")
        self.save("")
        self.assertEqual(self.files(), [])

    def test_same_server(self):
        """A key goes only where the pin or the address is the old one."""
        key = self.new()
        self.save(self.host("a", key))
        for change, works in (({"at": "b"}, True), ({"port": "2222"}, True), ({"pin": "z"}, True), ({}, True),
                              ({"at": "b", "pin": "z"}, False), ({"port": "2222", "pin": "z"}, False),
                              ({"port": "", "pin": "z"}, True)):
            with self.subTest(change):
                self.save(self.host("a", key))  # From the same place each time, in two saves if need be.
                before = self.call("ssh", "settings")
                self.save(self.host("a", key, **change), code=None if works else -8)
                self.assertEqual((self.keys(), self.files()), ([key], ["ssh.ini", "ssh1.key"]))
                self.assertEqual(self.call("ssh", "settings") == before, not works or not change)

    def test_password_beside(self):
        key = self.new()
        self.save(self.host("a", key, password=SECRET))
        self.save(self.host("a", key, keep=0))
        self.assertIn("stored=1", self.call("ssh", "settings"))
        self.save(self.host("a", key, port="2222", keep=0), code=-8)
        self.never_sent(SECRET)

    def test_orphans(self):
        """Keys that nobody saved go with the next form, and never stand in the way of a new one."""
        kept = self.new()
        self.save(self.host("a", kept))
        for _ in range(40):
            last = self.new()
        self.save(self.host("a", kept), self.host("b", last))
        self.assertEqual((self.keys(), len(self.files())), ([kept, last], 3))
        gone = self.new()
        self.assertEqual((len(self.files()), self.call("ssh", "tidy"), len(self.files())), (4, "", 3))
        self.save(self.host("a", kept), self.host("b", last), self.host("c", gone), code=-8)

    @unittest.skipUnless(shutil.which("ssh-keygen"), "no ssh-keygen")
    def test_import(self):
        text, line = ssh_keygen("ed25519")
        for ends in ("\n", "\r\n"):
            key = self.new(text.replace("\n", ends))
            self.assertEqual("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAI" + key[2:], line)
        self.save(self.host("a", key))
        self.assertEqual(self.keys(), [key])
        body = base64.b64decode("".join(text.split("\n")[1:-2]))
        seed = body[body.rindex(b"\0\0\0\x40") + 4:][:32]
        self.assertNotIn(seed, b"".join(frame[54:] for frame in self.w.frames))
        self.never_sent(*text.split("\n")[1:-2], "OPENSSH")
        files = self.files()
        for file, why in ((ssh_keygen("ed25519", "a password")[0], "locked"), (ssh_keygen("rsa", "", "-b", "2048")[0], "rsa"),
                          (ssh_keygen("ecdsa")[0], "ecdsa"), (pem("RSA PRIVATE KEY"), "rsa"), (pem("EC PRIVATE KEY"), "ecdsa"),
                          (pem("ENCRYPTED PRIVATE KEY"), "locked"), (pem("PRIVATE KEY"), "none"), (line, "none"), ("", "none"),
                          ("new\n", "none"), (text[:200], "none"), (text.replace("OPENSSH", "OTHER"), "none")):
            self.assertEqual(self.call("ssh", "key", file), f"refused={why}\n")
        self.assertEqual(self.files(), files)

    def test_refused(self):
        self.assertEqual(self.raw("news", "key", "new").status, 409)
        self.assertEqual(self.raw("news", "tidy").status, 409)
        self.assertEqual(self.raw("ssh", "key", "new", headers="Origin: http://192.168.77.1\r\n").status, 401)
        key = self.new()
        self.save(self.host("a", key))
        self.w.command(4)
        for request in (("key", "new"), ("tidy",), ("save", self.host("a", key))):
            answer = self.raw("ssh", *request)
            self.assertEqual((answer.status, json.loads(answer.data)), (503, {"error": "card"}), request)
        self.w.command(4)
        self.w.command(2)  # No random numbers from here on, and so no key.
        self.call("ssh", "key", "new", code=-5)
        self.assertEqual((self.keys(), self.files()), ([key], ["ssh.ini", "ssh1.key"]))


# A move and a line, as gfx/path.h packs them.
ICON = b"\x41\x08\x08\x81\xf8\xf8\x00"


class Networks(unittest.TestCase):
    """What Settings has of Wi-Fi. The rules of the list itself are in test_wifi_manager.py."""
    login = Portal.login

    def setUp(self):
        self.w = Cable()
        self.addCleanup(self.w.close)
        self.login()

    def add(self, name, password=None, status=200, word=None, **more):
        body = {"name": name} if password is None else {"name": name, "password": password}
        self.send(json.dumps(body, ensure_ascii=False).encode(), status, word, **more)

    def send(self, body, status=200, word=None, **more):
        answer = self.w.request("/api/networks", body, "POST", self.auth, **more)
        self.assertEqual((answer.status, json.loads(answer.data)), (status, {"error": word} if word else {}), body)

    def forget(self, ident, status=200, word=None):
        answer = self.w.request("/api/networks" + ident, b"", "DELETE", self.auth)
        self.assertEqual((answer.status, json.loads(answer.data)), (status, {"error": word} if word else {}), ident)

    def list(self):
        answer = self.w.request("/api/networks", headers=self.auth)
        self.assertEqual((answer.status, answer.getheader("Cache-Control")), (200, "no-store"))
        data = json.loads(answer.data)
        self.assertEqual((set(data), data["max"]), ({"max", "networks"}, 8))
        for n in data["networks"]:
            self.assertEqual(set(n), {"id", "name", "locked"})
        return [(n["id"], n["name"], n["locked"]) for n in data["networks"]]

    def test_life(self):
        self.assertEqual(self.list(), [])
        self.add("Dom", SECRET)
        self.add("Café ☕", "")
        self.add("Open")
        found = [("446f6d", "Dom", True), ("Café ☕".encode().hex(), "Café ☕", False), ("4f70656e", "Open", False)]
        self.assertEqual(self.list(), found)
        self.add("Dom", "another key")  # In its place.
        self.assertEqual(self.list(), found)
        self.forget("?id=" + found[1][0])
        self.assertEqual(self.list(), [found[0], found[2]])
        self.forget("?id=" + found[1][0], 404, "missing")
        sent = b"".join(frame[54:] for frame in self.w.frames)
        for secret in (SECRET, "another key"):
            self.assertNotIn(secret.encode(), sent)

    def test_session(self):
        for method, body in (("GET", b""), ("POST", b'{"name":"a"}'), ("DELETE", b"")):
            for headers, status in (("", 401 if method == "GET" else 403),
                                    ("Origin: http://192.168.77.1\r\n", 401),
                                    (self.cookie + "Origin: http://evil.example\r\n", 200 if method == "GET" else 403)):
                answer = self.w.request("/api/networks?id=61", body, method, headers)
                self.assertEqual(answer.status, status, (method, headers))
        self.assertEqual(self.list(), [])

    def test_limits(self):
        self.add("a" * 32, "p" * 63)
        self.add("ż" * 16, "12345678")
        for name, password in (("", ""), ("a" * 33, ""), ("ż" * 16 + "a", ""), ("b", "1234567"), ("b", "p" * 64),
                               ("b", "p" * 200)):
            self.add(name, password, 400, "network")
        for body in (b"{}", b"x", b"[]", b'{"name":1}', b'{"name":"b","password":null}', b'{"name":"b","name":"c"}',
                     b'{"name":"b","password":"12345678"', b'{"name":"b\\u0000c"}',
                     b'{"password":"12345678"}', b'{"name":"b"}' + b" " * 501):
            self.send(body, 400, "bad_request")
        self.assertEqual(self.w.request("/api/networks", method="POST", headers=self.auth).status, 400)
        self.assertEqual(len(self.list()), 2)
        self.send(b'{"name":"\xff\xfe"}')  # A name is bytes, whatever they are.
        self.assertEqual(self.list()[2], ("fffe", "\ufffd\ufffd", False))
        self.forget("?id=fffe")
        self.send(b'{"name":"b"}' + b" " * 500, split=100)
        for i in range(5):
            self.add(f"n{i}")
        self.add("ninth", "12345678", 409, "full")
        self.add("n4", "12345678")  # One that it knows still takes a new password.
        self.assertEqual([n[1] for n in self.list()], ["a" * 32, "ż" * 16, "b", "n0", "n1", "n2", "n3", "n4"])
        self.assertTrue(self.list()[7][2])

    def test_ids(self):
        self.w.command(2011)
        found = self.list()
        self.assertEqual(found[0], ("ff004122", '\ufffd\0A"', True))
        self.assertEqual(found[1], ("01" * 32, "\1" * 32, False))
        for ident, status, word in (("", 400, "bad_request"), ("?id=", 404, "missing"), ("?id=f", 404, "missing"),
                                    ("?id=FF004122", 404, "missing"), ("?id=ff00412", 404, "missing"),
                                    ("?id=ff0041220", 404, "missing"), ("?id=" + "01" * 33, 404, "missing"),
                                    ("?id=zz", 404, "missing"), ("?id=ff004122&id=ff004122", 404, "missing")):
            self.forget(ident, status, word)
        self.assertEqual(self.list(), found)
        self.forget("?id=ff004122")
        self.assertEqual(self.list(), found[1:])
        # The longest answer there can be.
        for i in range(7):
            self.add(json.loads('"' + "\\u0001" * 31 + chr(97 + i) + '"'))
        self.assertEqual(len(self.list()), 8)

    def test_not_saved(self):
        self.add("Dom", SECRET)
        before = self.list()
        self.w.command(9)
        self.add("Other", SECRET, 507, "full")
        self.add("Dom", "", 507, "full")
        self.forget("?id=446f6d", 507, "full")
        self.assertEqual(self.list(), before)
        self.w.command(9)
        self.forget("?id=446f6d")
        self.assertEqual(self.list(), [])

    def test_signed_out(self):
        """Signed out in the middle of a request: nothing is kept."""
        body = json.dumps({"name": "Dom", "password": SECRET}).encode()
        stream = Stream(self.w).ask("/api/networks", body[:-4], "POST", self.auth, length=len(body))
        self.w.request("/api/logout-all", method="POST", headers=self.auth)
        self.assertEqual(stream.send(body[-4:]).response().status, 401)
        self.login()
        self.assertEqual(self.list(), [])


class Store(unittest.TestCase):
    """What is installed, taking it away and adding from the card, on eight pages of flash.

    The other images only make their packages official."""
    login = Portal.login
    call, put, get, folder, names = Files.call, Files.put, Files.get, Files.folder, Files.names
    form, raw, never_sent = Accounts.call, Accounts.raw, Accounts.never_sent

    def setUp(self):
        self.snake, self.shop = package("snake", version="1.9.0", icon=ICON), package("shop", declares=SHOP)
        self.extra = package("extra", code=70016)
        self.newer = package("snake", version="1.10.0", code=8192)
        self.older = package("snake", version="1.0.0-rc.1")
        self.shop2 = package("shop", version="1.1.0", declares=NEWER)
        self.later, self.large = package("later", api=5), package("large", code=180032)
        self.start(package("news"), self.shop, self.snake)

    def start(self, *installed):
        coming = [self.extra, self.newer, self.older, self.shop2, self.later]
        self.w = Cable(images=[partition(*installed), partition(*coming), partition(self.large)])
        self.addCleanup(self.w.close)
        self.login()

    def access(self, ident="shop"):
        return json.loads(self.form(ident, "access"))

    def agree(self, *lines, ident="shop"):
        self.assertEqual(self.form(ident, "agree", self.access(ident)["digest"], *lines), "")

    def store(self, *words, status=200):
        """A command, and the answer without what every answer has."""
        answer = self.w.request("/api/store", " ".join(map(str, words)).encode(), "POST", self.auth)
        return self.plain(answer, status)

    def add(self, path, token=None, status=200):
        query = {"path": path, **({} if token is None else {"token": token})}
        return self.plain(self.w.request("/api/store?" + urllib.parse.urlencode(query), method="POST",
                                         headers=self.auth), status)

    def plain(self, answer, status):
        self.assertEqual(answer.status, status, answer.data)
        answer = json.loads(answer.data)
        if status == 200:
            self.assertEqual((answer.pop("usb"), answer.pop("api")), (True, 4))
        return answer

    def failed(self, answer, why, ident=None):
        self.assertEqual((answer["state"], answer["why"], answer["apps"]), ("failed", why, []))
        if ident:
            self.assertEqual(answer["id"], ident)

    def list(self):
        found, offset = [], 0
        while True:
            page = json.loads(self.call("GET", "apps", offset=offset).data)
            found += page["apps"]
            if not page["next"]:
                return found
            self.assertGreaterEqual(page["next"], offset + 5)
            self.assertEqual(len(page["apps"]), 5)
            offset = page["next"]

    def ids(self):
        return sorted(app["id"] for app in self.list())

    def accounts(self):
        """The names in the folder that no request can read."""
        self.w.command(13)
        return sorted(self.get("/accounts.txt").decode().split())

    def token(self, ident):
        return self.store("select", ident)["token"]

    def remove(self, ident):
        return self.store("remove", ident, self.token(ident))

    def on_card(self, image, name=None):
        """The launcher has seen this file in /apps."""
        ident = image[36:52].rstrip(b"\0").decode()
        name = name or f"sumi-{ident}-{struct.unpack_from('<I', image, 12)[0]:08x}.app"
        self.put("/apps/" + name, image)
        self.w.command(12)
        return "/apps/" + name

    def test_list(self):
        self.call("POST", "folder", path="/apps")
        self.assertEqual(self.list(), [
            {"id": "news", "name": "News", "version": "1.0.0"}, {"id": "shop", "name": "Shop", "version": "1.0.0"},
            {"id": "snake", "name": "Snake", "version": "1.9.0", "icon": base64.b64encode(ICON).decode()}])
        for i in range(4):
            path = self.on_card(package(f"more{i}"))
        self.assertEqual(self.ids(), ["more0", "more1", "more2", "more3", "news", "shop", "snake"])
        self.assertEqual(json.loads(self.call("GET", "apps", offset=7).data), {"next": 0, "apps": []})
        self.call("GET", "apps", status=400, offset="x")
        # Deleted in Files, it is gone at once. With the card out it stays, as in the launcher.
        self.call("DELETE", "file", path=path)
        self.assertNotIn("more3", self.ids())
        self.w.command(4)
        self.assertIn("more2", self.ids())
        self.w.command(4)

    def test_select(self):
        self.assertEqual(self.store("select", "snake"), {
            "state": "ready", "why": "", "id": "snake", "token": struct.unpack_from("<I", self.snake, 12)[0], "apps": [
                {"state": "installed", "id": "snake", "name": "Snake", "version": "1.9.0", "have": "1.9.0", "api": 4,
                 "size": len(self.snake), "card": False, "card_error": False, "card_foreign": False,
                 "account": False, "left": False}]})
        # There is no signed list, and so nothing to install.
        self.failed(self.store("select", "extra"), "unknown", "extra")
        for words in (["install", "extra", 1], ["install", "snake", self.token("snake")], ["remove", "extra", 1], ["stop", 1]):
            self.assertEqual(self.store(*words, status=409), {"error": "conflict"})
        for words in ([], ["select"], ["select", "Snake"], ["remove", "snake"], ["remove", "snake", 0], ["open", "snake"],
                      ["select", "../snake"], ["select", "s" * 40], ["install", "snake"], ["stop"], ["stop", "snake"]):
            self.store(*words, status=400)
        for headers in ("", self.cookie, self.cookie + "Origin: http://evil.example\r\n"):
            for path, body in (("/api/store", b"select snake"), ("/api/store?path=/a", b"")):
                self.assertEqual(self.w.request(path, body, "POST", headers).status, 403)

    def test_remove(self):
        token = self.store("select", "snake")["token"]
        self.assertEqual(self.store("remove", "snake", token + 1, status=409), {"error": "conflict"})
        self.assertEqual(self.store("remove", "shop", token, status=409), {"error": "conflict"})
        self.assertEqual(self.ids(), ["news", "shop", "snake"])
        self.assertEqual(self.store("remove", "snake", token),
                         {"state": "done", "why": "", "id": "snake", "token": token, "apps": []})
        self.assertEqual(self.ids(), ["news", "shop"])
        self.store("remove", "snake", token, status=409)
        self.failed(self.store("select", "snake"), "unknown", "snake")
        self.w.command(12)
        self.assertEqual(self.ids(), ["news", "shop"])
        self.assertEqual(self.accounts(), [])

    def test_remove_with_account(self):
        """Everything the card has of that app goes, and nothing of another."""
        self.assertFalse(self.store("select", "shop")["apps"][0]["account"])
        self.agree("server=home.example.com", f"token={SECRET}")
        profile = "[profile]\nname=Tech\nurl=https://example.com/feed.xml\n"
        self.form("news", "save", profile)
        self.assertEqual(self.accounts(), ["news.ini", "shop.had", "shop.net"])
        for ident in ("shop", "news"):
            self.assertTrue(self.store("select", ident)["apps"][0]["account"])
        self.assertEqual(self.remove("shop")["state"], "done")
        self.assertEqual(self.accounts(), ["news.ini"])
        self.assertEqual(self.form("news", "settings"), profile)
        self.assertEqual(self.remove("news")["state"], "done")
        self.assertEqual((self.accounts(), self.ids()), ([], ["snake"]))
        # Added again, the app has to ask first.
        self.call("POST", "folder", path="/apps")
        self.on_card(self.shop)
        path = "/apps/" + self.names("/apps")[0]
        self.assertEqual(self.add(path, self.add(path)["token"])["state"], "done")
        now = self.access()
        self.assertEqual((now["state"], now["values"], now["stored"]), ("new", {}, []))
        self.never_sent(SECRET)

    def test_agreed_alone(self):
        """The owner's word on the servers is no account, and goes with the app too."""
        self.start(package("open", declares={"hosts": ["a.example.com"], "account": "user?"}))
        self.agree(ident="open")
        self.assertEqual(self.accounts(), ["open.had", "open.net"])
        self.assertFalse(self.store("select", "open")["apps"][0]["account"])
        self.assertEqual(self.remove("open")["state"], "done")
        self.assertEqual(self.accounts(), [])

    def test_taken_back(self):
        """What the owner took back stays with an app that stays, and goes with one that goes."""
        app = package("open", declares={"hosts": ["a.example.com"]}, code=40000)
        self.start(app)
        self.call("POST", "folder", path="/apps")
        path = self.on_card(app)
        self.assertEqual(self.access("open")["state"], "official")
        self.assertEqual(self.form("open", "withdraw"), "")
        reader = Stream(self.w).ask("/api/file?" + urllib.parse.urlencode({"path": path}), headers=self.auth)
        self.failed(self.remove("open"), "card_error", "open")
        self.assertEqual(self.access("open")["state"], "new")
        self.assertEqual(reader.response().data, app)
        self.w.command(9)
        self.failed(self.remove("open"), "write", "open")
        self.w.command(9)
        self.assertEqual(self.access("open")["state"], "new")
        self.assertEqual(self.remove("open")["state"], "done")
        self.put("/open.app", app)
        self.assertEqual(self.add("/open.app", self.add("/open.app")["token"])["state"], "done")
        self.assertEqual(self.access("open")["state"], "official")

    def test_remove_from_card(self):
        self.call("POST", "folder", path="/apps")
        both, alone = self.on_card(self.snake), self.on_card(self.extra)
        for ident, name in (("snake", both), ("extra", alone)):
            app = self.store("select", ident)["apps"][0]
            self.assertEqual((app["card"], app["card_error"], app["card_foreign"]), (True, False, False))
            self.assertEqual(self.remove(ident)["state"], "done")
            self.assertNotIn(name[6:], self.names("/apps"))
            self.assertNotIn(ident, self.ids())
            self.w.command(12)
            self.assertNotIn(ident, self.ids())
        # A file with another name is the owner's, also when the app is in flash.
        path = self.on_card(self.shop, "my shop.app")
        chosen = self.store("select", "shop")
        self.assertTrue(chosen["apps"][0]["card_foreign"])
        self.store("remove", "shop", chosen["token"], status=409)
        self.assertEqual((self.get(path), "shop" in self.ids()), (self.shop, True))
        # As is one with the name of the Store and something else in it.
        path = self.on_card(self.extra)
        self.put(path, self.newer)
        chosen = self.store("select", "extra")
        self.assertTrue(chosen["apps"][0]["card_foreign"])
        self.store("remove", "extra", chosen["token"], status=409)
        self.assertEqual(self.get(path), self.newer)

    def test_remove_without_card(self):
        """An account or a file cannot be left behind, so an app that may have one stays."""
        self.start(package("news"), self.shop, self.snake, self.extra)
        self.agree(f"token={SECRET}")
        self.call("POST", "folder", path="/apps")
        self.on_card(self.extra)  # Also in flash.
        self.on_card(self.large)
        apps = ("shop", "news", "extra", "large")
        tokens = [self.store("select", ident)["token"] for ident in apps]
        self.w.command(4)
        for ident, token in zip(apps, tokens):
            chosen = self.store("select", ident)
            self.failed(chosen, "no_card", ident)
            self.assertEqual(chosen["token"], token)
            self.failed(self.store("remove", ident, token), "no_card", ident)
            self.assertEqual(self.store("remove", ident, token + 1, status=409), {"error": "conflict"})
        self.assertEqual(self.remove("snake")["state"], "done")
        self.assertEqual(self.ids(), ["extra", "large", "news", "shop"])
        self.w.command(4)
        self.assertEqual(self.accounts(), ["shop.had", "shop.net"])
        self.assertEqual(self.remove("shop")["state"], "done")
        self.assertEqual(self.accounts(), [])

    def test_left_by_an_older_version(self):
        """An app with fixed servers keeps no account, but the version before it did."""
        now = package("shop", version="1.1.0", declares={"hosts": ["a.example.com"]})
        self.w = Cable(images=[partition(self.shop), partition(now)])
        self.addCleanup(self.w.close)
        self.login()
        self.agree(f"token={SECRET}")
        self.put("/shop.app", now)
        self.assertEqual(self.add("/shop.app", self.add("/shop.app")["token"])["state"], "done")
        self.assertEqual(self.access()["state"], "official")
        chosen = self.store("select", "shop")
        self.assertTrue(chosen["apps"][0]["account"])
        self.w.command(4)
        self.failed(self.store("select", "shop"), "no_card", "shop")
        self.failed(self.store("remove", "shop", chosen["token"]), "no_card", "shop")
        self.w.command(4)
        self.assertEqual((self.ids(), self.accounts()), (["shop"], ["shop.had", "shop.net"]))
        self.assertEqual(self.remove("shop")["state"], "done")
        self.assertEqual((self.ids(), self.accounts()), ([], []))

    def test_certificates_stay(self):
        """What the owner copied for Docker is said to stay, and stays."""
        self.start(package("docker"), package("news"))
        def said(ident="docker"):
            app = self.store("select", ident)["apps"][0]
            return app["account"], app["left"]
        self.assertEqual(said(), (False, False))
        self.form("docker", "save", "[profile]\nname=Home\nhost=home.example.com\n")
        self.assertEqual(said(), (True, False))
        self.w.command(2000)
        self.assertEqual((said(), said("news")), ((True, True), (False, False)))
        self.assertEqual(self.remove("docker")["state"], "done")
        self.assertEqual(self.accounts(), ["dock1.ca", "dock1.key"])

    def test_flash_refuses(self):
        self.put("/new.app", self.newer)
        token = self.add("/new.app")["token"]
        self.w.command(9)
        self.failed(self.remove("snake"), "write", "snake")
        self.failed(self.add("/new.app", token), "write", "snake")
        self.w.command(9)
        self.assertEqual(self.store("select", "snake")["apps"][0]["version"], "1.9.0")
        self.assertEqual(self.add("/new.app", token)["state"], "done")

    def test_add(self):
        self.put("/extra.app", self.extra)
        offer = self.add("/extra.app")
        token = struct.unpack_from("<I", self.extra, 12)[0]
        self.assertEqual(offer, {"state": "ready", "why": "", "id": "extra", "token": token, "apps": [
            {"state": "new", "id": "extra", "name": "Extra", "version": "1.0.0", "have": "", "api": 4,
             "size": len(self.extra), "card": False, "card_error": False, "card_foreign": False, "account": False, "left": False}]})
        self.assertNotIn("extra", self.ids())  # The check wrote nothing.
        self.assertEqual(self.add("/extra.app", token + 1, status=409), {"error": "conflict"})
        self.assertEqual(self.add("/extra.app", token),
                         {"state": "done", "why": "", "id": "extra", "token": token, "apps": []})
        self.assertIn("extra", self.ids())
        self.assertEqual(self.add("/extra.app")["apps"][0]["state"], "installed")
        self.assertEqual(self.get("/extra.app"), self.extra)
        # By their numbers: 1.10.0 is newer than 1.9.0. An older one is offered, but as no update.
        for image, state, have in ((self.newer, "update", "1.9.0"), (self.older, "new", "1.10.0")):
            self.put("/snake.app", image)
            offer = self.add("/snake.app")
            self.assertEqual((offer["apps"][0]["state"], offer["apps"][0]["have"]), (state, have))
            self.assertEqual(self.add("/snake.app", offer["token"])["state"], "done")
            self.w.command(12)
            self.assertEqual(self.ids(), ["extra", "news", "shop", "snake"])
        self.assertEqual(self.store("select", "snake")["apps"][0]["version"], "1.0.0-rc.1")

    def test_add_asks_again(self):
        """The account stays with an update, and only the owner agrees to other servers."""
        self.agree("server=home.example.com", f"token={SECRET}")
        self.put("/shop.app", self.shop2)
        self.assertEqual(self.add("/shop.app", self.add("/shop.app")["token"])["state"], "done")
        apps = json.loads(self.call("GET", "apps", accounts=1).data)["apps"]
        self.assertEqual([app["agreed"] for app in apps if app["id"] == "shop"], [False])
        self.assertEqual(self.accounts(), ["shop.had", "shop.net"])
        now = self.access()
        self.assertEqual((now["state"], now["values"], now["stored"]),
                         ("changed", {"server": "home.example.com"}, ["token"]))

    def test_add_refused(self):
        damaged = bytearray(self.newer)
        damaged[-1] ^= 1
        for name, data, why in (("empty", b"", "damaged"), ("text", b"not an app" * 1000, "damaged"),
                                ("cut", self.newer[:-1], "damaged"), ("long", self.newer + b"\0", "damaged"),
                                ("other", package("snake", version="9.0.0", code=256), "unknown"),
                                ("byte", bytes(damaged), "unknown")):
            self.put("/" + name, data)
            self.failed(self.add("/" + name), why)
        # Only its header has been read by then, so the app that is there must survive it.
        self.failed(self.add("/byte", struct.unpack_from("<I", self.newer, 12)[0]), "unknown", "snake")
        self.assertEqual(self.store("select", "snake")["apps"][0]["version"], "1.9.0")
        self.put("/later", self.later)
        offer = self.add("/later")
        self.assertEqual((offer["apps"][0]["state"], offer["apps"][0]["api"]), ("too_new", 5))
        self.failed(self.add("/later", offer["token"]), "too_new", "later")
        self.call("POST", "folder", path="/folder")
        for path, status in (("/none", 404), ("/folder", 400), ("/", 400), ("/a/../b", 400), ("", 400),
                             ("/accounts/shop.net", 400), ("/ACCOUN~1/shop.net", 400), ("/vpn/key", 400),
                             ("/chat.txt", 400)):
            self.add(path, status=status)
        for token in (0, "x", -1, 1 << 32):
            self.add("/later", token, status=400)
        self.assertEqual(self.ids(), ["news", "shop", "snake"])
        self.w.command(4)
        self.assertEqual(self.add("/later", status=503), {"error": "card"})
        self.w.command(4)

    def test_no_room(self):
        self.start(*[package(f"app{i}") for i in range(6)])
        self.put("/extra.app", self.extra)
        self.failed(self.add("/extra.app"), "no_room", "extra")
        self.assertEqual(self.remove("app3")["state"], "done")
        self.failed(self.add("/extra.app"), "no_room", "extra")  # Two pages, but apart.
        self.assertEqual(self.remove("app5")["state"], "done")
        self.assertEqual(self.add("/extra.app", self.add("/extra.app")["token"])["state"], "done")
        self.assertEqual(self.ids(), ["app0", "app1", "app2", "app4", "extra"])

    def test_cut(self):
        """The browser goes, the card goes, the cable goes: no part of an app is taken for one."""
        self.put("/large.app", self.large)
        token = self.add("/large.app")["token"]

        def begin():
            stream = Stream(self.w).ask(f"/api/store?path=/large.app&token={token}", b"", "POST", self.auth)
            self.assertEqual(stream.data, b"", "it was over before it could be cut")
            return stream
        for _ in range(5):  # A place for a file that is not given back is missing by then.
            begin().abort()
        self.assertEqual(self.ids(), ["news", "shop", "snake"])
        stream = begin()
        self.w.command(4)
        self.failed(json.loads(stream.response().data), "card_error")
        self.w.command(4)
        self.assertEqual(self.ids(), ["news", "shop", "snake"])
        self.assertEqual(self.add("/large.app", token)["state"], "done")
        self.assertEqual(self.remove("large")["state"], "done")
        begin()
        self.w.command(1)
        self.assertEqual(self.w.sessions, 0)

    def test_with_others(self):
        """The Store has the room for seconds. The others wait or go on, and all get their answer."""
        self.put("/large.app", self.large)
        token = self.add("/large.app")["token"]
        paths = "/api/files?path=/", "/api/apps", "/api/file?path=/large.app", "/api/status"
        stream, *others = [Stream(self.w) for _ in range(1 + len(paths))]
        stream.ask(f"/api/store?path=/large.app&token={token}", b"", "POST", self.auth)
        others[3].ask(paths[3], headers=self.auth)
        self.assertEqual((stream.data, others[3].data[:15]), (b"", b"HTTP/1.1 200 OK"))
        for other, path in zip(others, paths[:3]):
            other.ask(path, headers=self.auth)
        folder, apps, file, _ = [other.response().data for other in others]
        self.assertEqual(json.loads(stream.response().data)["state"], "done")
        self.assertEqual((json.loads(folder)["path"], file), ("/", self.large))
        self.assertEqual(len(json.loads(apps)["apps"]), 4)


class Catalogue(unittest.TestCase):
    """Installing an app that the signed list in flash names. The browser sends the package."""
    login = Portal.login
    call, put, get, folder, names = Files.call, Files.put, Files.get, Files.folder, Files.names
    form, raw, access, agree = Accounts.call, Accounts.raw, Store.access, Store.agree
    store, plain, failed, list, ids = Store.store, Store.plain, Store.failed, Store.list, Store.ids
    token, remove, on_card, add, accounts = Store.token, Store.remove, Store.on_card, Store.add, Store.accounts
    PIECE = 2048

    def setUp(self):
        self.snake, self.shop = package("snake", version="1.9.0"), package("shop", declares=SHOP)
        self.newer = package("snake", version="1.10.0", code=8192)
        self.extra = package("extra", code=70016)
        self.shop2 = package("shop", version="1.1.0", declares=NEWER)
        self.start(package("news"), self.shop, self.snake)

    def start(self, *installed, more=()):
        coming = [package("snake", version="1.2.0", code=8192), self.newer, self.extra, self.shop2, *more]
        self.w = Cable(images=[partition(*installed), partition(*coming)])
        self.addCleanup(self.w.close)
        self.login()
        self.w.command(2001)

    def state(self, headers=None):
        return self.plain(self.w.request("/api/store", headers=headers or self.auth), 200)

    def begin(self, ident):
        """An install without a byte yet, and its token."""
        token = self.token(ident)
        answer = self.store("install", ident, token)
        self.assertEqual((answer["state"], answer["id"], answer["token"], answer["done"]),
                         ("downloading", ident, token, 0), answer)
        return token

    def target(self, ident, token, offset):
        return "/api/store/package?" + urllib.parse.urlencode({"id": ident, "token": token, "offset": offset})

    def piece(self, ident, token, offset, data, status=200, headers=None):
        answer = self.w.request(self.target(ident, token, offset), data, "PUT", headers or self.auth)
        self.assertEqual(answer.status, status, answer.data)
        return json.loads(answer.data)

    def send(self, image, ident, token, begin=0, end=None, size=PIECE):
        """The bytes from begin to end. Tells where a piece was refused, or None."""
        end = len(image) if end is None else end
        for at in range(begin, end, size):
            data = image[at:min(at + size, end)]
            answer = self.w.request(self.target(ident, token, at), data, "PUT", self.auth)
            if answer.status != 200:
                self.assertEqual((answer.status, json.loads(answer.data)), (409, {"error": "conflict"}))
                return at
            self.assertEqual(json.loads(answer.data), {"next": at + len(data)})

    def install(self, image, ident):
        token = self.begin(ident)
        self.assertIsNone(self.send(image, ident, token))
        answer = self.state()
        self.assertEqual((answer["state"], answer["done"], answer["total"]), ("done", len(image), len(image)))

    def version(self, ident):
        """The one that opens."""
        return self.store("select", ident)["apps"][0]["have"]

    def files(self):
        return self.names("/apps") if "apps" in self.names() else []

    def untouched(self):
        """After any stop: the same apps and the same files, also for the launcher after a restart."""
        for _ in range(2):
            self.assertEqual((self.ids(), self.version("snake")), (["news", "shop", "snake"], "1.9.0"))
            self.w.command(12)

    def own(self, image):
        ident = image[36:52].rstrip(b"\0").decode()
        return f"sumi-{ident}-{struct.unpack_from('<I', image, 12)[0]:08x}.app"

    def test_offer(self):
        sha = hashlib.sha256(self.newer).hexdigest()
        app = {"state": "update", "id": "snake", "name": "Snake", "version": "1.10.0", "have": "1.9.0",
               "size": len(self.newer), "file": "store/snake/1.10.0.app", "sha256": sha, "to_card": True,
               "card": False, "card_error": False, "card_foreign": False, "account": False, "left": False}
        offer = self.store("select", "snake")
        self.assertEqual((offer["state"], offer["apps"]), ("ready", [app]))
        new = self.store("select", "extra")["apps"][0]
        self.assertEqual((new["state"], new["name"], new["have"], new["version"]), ("new", "", "", "1.0.0"))
        # The newest is there. An older one on the list is no offer.
        self.w.command(4)
        self.assertFalse(self.store("select", "snake")["apps"][0]["to_card"])
        self.w.command(4)
        self.put("/newer.app", self.newer)
        self.assertEqual(self.add("/newer.app", self.add("/newer.app")["token"])["state"], "done")
        self.assertEqual(self.store("select", "snake")["apps"][0]["state"], "installed")
        self.store("install", "snake", self.token("snake"), status=409)
        self.failed(self.store("select", "other"), "unknown", "other")
        # Without the list the build's own table is no catalogue.
        self.w.command(2001)
        self.failed(self.store("select", "extra"), "unknown", "extra")

    def test_to_card(self):
        self.install(self.newer, "snake")
        self.assertEqual(self.files(), [self.own(self.newer)])
        self.assertEqual(self.get("/apps/" + self.own(self.newer)), self.newer)
        chosen = self.store("select", "snake")["apps"][0]
        self.assertEqual((chosen["state"], chosen["have"], chosen["card"], chosen["card_foreign"]),
                         ("installed", "1.10.0", True, False))
        self.w.command(4)  # The copy in flash opens without the card.
        apps = json.loads(self.call("GET", "apps").data)["apps"]
        self.assertIn("snake", [app["id"] for app in apps])
        self.w.command(4)
        self.install(self.extra, "extra")
        self.w.command(12)
        self.assertEqual(self.ids(), ["extra", "news", "shop", "snake"])
        self.assertEqual(self.remove("snake")["state"], "done")
        self.assertEqual((self.ids(), self.files()), (["extra", "news", "shop"], [self.own(self.extra)]))

    def test_replaces_outside(self):
        """A build from outside that the owner allowed gives way to the official one, whatever its version."""
        for version in ("9.0.0", "1.10.0"):
            for card in (True, False):
                self.start(package("news"), package("snake", "Foreign", version=version, code=4096))
                if not card:
                    self.w.command(4)
                have = self.store("select", "snake")["apps"][0]
                self.assertEqual((have["state"], have["have"]), ("installed", version))
                self.w.command(2020)
                offer = self.store("select", "snake")["apps"][0]
                self.assertEqual((offer["state"], offer["have"], offer["version"]), ("update", version, "1.10.0"))
                self.install(self.newer, "snake")
                chosen = self.store("select", "snake")["apps"][0]
                self.assertEqual((chosen["state"], chosen["have"], chosen["size"]), ("installed", "1.10.0", len(self.newer)))
                if not card:
                    self.w.command(4)
                self.assertEqual(self.files(), [self.own(self.newer)] if card else [])

    def test_replaces_on_card(self):
        """The Store's own file goes with the update. A file with the owner's name stops it."""
        self.call("POST", "folder", path="/apps")
        self.on_card(self.snake)
        self.install(self.newer, "snake")
        self.assertEqual(self.files(), [self.own(self.newer)])
        self.on_card(self.shop, "my shop.app")
        chosen = self.store("select", "shop")
        self.assertEqual((chosen["apps"][0]["state"], chosen["apps"][0]["card_foreign"]), ("update", True))
        self.store("install", "shop", chosen["token"], status=409)
        self.assertEqual(self.get("/apps/my shop.app"), self.shop)

    def test_to_flash(self):
        """Without a card. An app that may have something on the card waits for it."""
        self.w.command(4)
        self.install(self.newer, "snake")
        self.install(self.extra, "extra")
        self.failed(self.store("select", "shop"), "no_card", "shop")
        self.w.command(4)
        self.assertEqual((self.ids(), self.files()), (["extra", "news", "shop", "snake"], []))
        self.assertEqual((self.version("snake"), self.version("extra")), ("1.10.0", "1.0.0"))
        self.w.command(12)
        self.assertEqual(self.version("snake"), "1.10.0")

    def test_hostile_pieces(self):
        """No request but the next piece moves the install, and none of them ends it."""
        other = f"Authorization: Bearer {self.second()}\r\n"
        for card in (True, False):
            token, first, rest = self.begin("extra"), self.extra[:2048], self.extra[2048:4096]
            self.piece("extra", token, 0, first[:64], 400)  # Not even a header.
            self.piece("extra", token, 0, first)
            for ident, number, offset, data, status in (
                    ("extra", token, 0, first, 409), ("extra", token, 2047, rest, 409), ("extra", token, 4096, rest, 409),
                    ("extra", token, 0xffffffff - 2048, rest, 409), ("extra", token + 1, 2048, rest, 409),
                    ("snake", token, 2048, rest, 409), ("extra", token, 2048, b"", 400),
                    ("extra", token, 2048, bytes(2049), 400), ("../extra", token, 2048, rest, 400),
                    ("extra", 0, 2048, rest, 400), ("extra", token, -1, rest, 400), ("extra", token, 1 << 32, rest, 400),
                    ("extra", token, "2048&offset=0", rest, 400), ("extra", token, "02048", rest, 400)):
                self.piece(ident, number, offset, data, status)
            self.piece("extra", token, 2048, rest, 409, other)
            self.piece("extra", token, 2048, rest, 401, "Authorization: Bearer " + "0" * 32 + "\r\n")
            self.piece("extra", token, 2048, rest, 403, self.cookie)  # Without an Origin.
            self.assertEqual(self.w.request("/api/store/package?id=extra", b"", "GET", self.auth).status, 405)
            self.assertIsNone(self.send(self.extra, "extra", token, 2048, len(self.extra) - 100))
            self.piece("extra", token, len(self.extra) - 100, self.extra[-100:] + b"\0", 409)  # One byte too many.
            self.assertIsNone(self.send(self.extra, "extra", token, len(self.extra) - 100))
            self.assertEqual(self.state()["state"], "done")
            self.piece("extra", token, len(self.extra), b"x", 409)
            self.assertEqual(self.remove("extra")["state"], "done")
            self.w.command(4)

    def test_same_piece_twice(self):
        """Both are the next one when they begin. The one that ends first is taken."""
        for _ in range(2):
            token, size = self.begin("snake"), self.PIECE
            for at in 0, size:
                head, tail = self.newer[at:at + 500], self.newer[at + 500:at + size]
                both = [Stream(self.w).ask(self.target("snake", token, at), head, "PUT", self.auth, length=size)
                        for _ in range(2)]
                statuses = [stream.send(tail).response().status for stream in both]
                self.assertEqual(statuses, [200, 409])
            self.assertIsNone(self.send(self.newer, "snake", token, 2 * size))
            self.assertEqual(self.version("snake"), "1.10.0")
            self.assertEqual(self.remove("snake")["state"], "done")
            self.w.command(4)

    def second(self):
        answer = self.w.request("/api/pair", json.dumps({"code": self.w.code.decode()}).encode(), "POST")
        return json.loads(answer.data)["token"]

    def test_wrong_bytes(self):
        """Another package than the one on the list, whatever it says about itself."""
        def changed(at):
            data = bytearray(self.newer)
            data[at] ^= 1
            return bytes(data)
        again = bytearray(self.newer)  # Its own checksum is right.
        again[-1] ^= 1
        struct.pack_into("<I", again, 12, zlib.crc32(again[build.CRC_END:]))
        wrong = {**{f"byte {at}": changed(at) for at in (0, 4, 6, 8, 12, 36, 100, 2047, 2048, 5000, len(self.newer) - 1)},
                 "old": package("snake", version="1.2.0", code=8192), "id": package("shake", version="1.10.0", code=8192),
                 "valid": bytes(again), "zeros": bytes(len(self.newer)), "ones": b"\xff" * len(self.newer)}
        for card in (True, False):
            for name, image in wrong.items():
                with self.subTest(name, card=card):
                    self.assertEqual(len(image), len(self.newer))
                    self.assertIsNotNone(self.send(image, "snake", self.begin("snake")))
                    self.failed(self.state(), "damaged", "snake")
                    self.assertEqual(self.version("snake"), "1.9.0")
            self.w.command(4)
        self.assertEqual(self.files(), [])
        self.untouched()
        self.install(self.newer, "snake")

    def test_wrong_size(self):
        """A package that is shorter or longer than the list says does not begin, and an honest one is never cut."""
        for card in (True, False):
            for image in (package("snake", version="1.10.0", code=8128), package("snake", version="1.10.0", code=8256)):
                self.assertNotEqual(len(image), len(self.newer))
                token = self.begin("snake")
                self.assertEqual(self.send(image, "snake", token), 0)
                self.failed(self.state(), "damaged", "snake")
            token = self.begin("snake")
            self.assertIsNone(self.send(self.newer, "snake", token, 0, len(self.newer) - 1))
            self.assertEqual((self.state()["state"], self.version("snake")), ("downloading", "1.9.0"))
            self.piece("snake", token, len(self.newer) - 1, self.newer[-1:] + b"\0", 409)
            self.store("stop", token)
            self.w.command(4)
        self.untouched()

    def test_the_other_official_one(self):
        """An official package with the same id, version and size is still not the one that was offered."""
        twin = bytearray(self.newer)
        twin[-1] ^= 1
        struct.pack_into("<I", twin, 12, zlib.crc32(twin[build.CRC_END:]))
        self.start(package("news"), self.shop, self.snake, more=[bytes(twin)])
        for _ in range(2):
            self.assertIsNotNone(self.send(bytes(twin), "snake", self.begin("snake")))
            self.failed(self.state(), "damaged", "snake")
            self.w.command(4)
            self.untouched()

    def test_apps_inside(self):
        """Each page of what was sent begins like a newer Snake. None of them is ever one."""
        fake = package("snake", version="9.0.0", code=65536 - 192) + bytes(16)
        self.assertEqual(len(fake), 65536)
        real = package("large", code=180032)
        self.start(package("news"), self.shop, self.snake, more=[real])
        hostile = real[:65536] + fake + fake + real[196608:]
        for end in (65536 + 2048, 2 * 65536, 2 * 65536 + 4096, len(hostile)):
            for card in (True, False):
                token = self.begin("large")
                refused = self.send(hostile[:len(real)], "large", token, 0, min(end, len(real)))
                self.assertEqual(refused is not None, end >= len(real))
                if refused is None:
                    self.store("stop", token)
                self.w.command(12)
                self.assertEqual(self.store("select", "snake")["apps"][0]["have"], "1.9.0")
                self.w.command(4)
            self.untouched()
        self.assertEqual(self.files(), [])

    def ways(self):
        """Every way to stop, with what the status says then."""
        def stop(token):
            self.assertEqual(self.store("stop", token)["why"], "stopped")

        def wait(token):
            for _ in range(29):
                self.w.second()
            self.assertEqual(self.state()["state"], "downloading")
            self.w.second()
            self.w.second()

        def leave(token):
            self.w.request("/api/logout", b"", "POST", self.auth)
            self.login()

        def cable(token):
            self.w.replug()
            self.login()

        def half(token):
            """In the middle of a piece, and the browser is gone."""
            done = self.state()["done"]
            size = min(self.PIECE, len(self.newer) - done)
            stream = Stream(self.w).ask(self.target("snake", token, done), self.newer[done:done + size // 2], "PUT",
                                        self.auth, length=size)
            stream.abort()
            self.assertEqual(self.state()["done"], done)
            cable(token)
        return {stop: "stopped", wait: "cut", leave: None, cable: None, half: None}

    def test_stops_anywhere(self):
        """The installed version stays, and what has come is no app, whoever stops it and when."""
        cuts = [0, 256, 2048, 4096, 6144, len(self.newer) - 1]
        for stop, why in self.ways().items():
            for card in (True, False):
                for cut in cuts:
                    with self.subTest(stop.__name__, card=card, cut=cut):
                        token = self.begin("snake")
                        self.send(self.newer, "snake", token, 0, min(cut, 2048))
                        self.send(self.newer, "snake", token, 2048, cut)
                        self.assertEqual(self.state()["done"], cut)
                        stop(token)
                        answer = self.state()
                        self.assertEqual((answer["state"], answer["why"]), ("failed", why) if why else ("idle", ""))
                        self.piece("snake", token, cut, self.newer[cut:cut + 100], 409)
                        self.assertEqual(self.version("snake"), "1.9.0")
                        if card:
                            self.assertEqual(self.files(), [])
                            self.untouched()
                self.w.command(4)
            self.untouched()
        self.install(self.newer, "snake")

    def test_stops_while_copying(self):
        """The card has the whole new version. Its copy in flash is begun and never finished."""
        large = package("snake", version="1.11.0", code=180032)
        for name in "browser", "cable", "card":
            with self.subTest(name):
                self.start(package("news"), self.shop, self.snake, more=[large])
                token, last = self.begin("snake"), (len(large) - 1) // self.PIECE * self.PIECE
                self.assertIsNone(self.send(large, "snake", token, 0, last))
                stream = Stream(self.w).ask(self.target("snake", token, last), large[last:], "PUT", self.auth)
                self.assertEqual(stream.data, b"", "it was over before it could be cut")
                if name == "browser":
                    stream.abort()
                    self.assertEqual(self.state()["state"], "done")
                elif name == "cable":
                    self.w.replug()
                    self.login()
                else:
                    self.w.command(4)
                    self.assertEqual(json.loads(stream.response().data), {"next": len(large)})
                    self.w.command(4)
                for _ in range(2):
                    self.assertEqual((self.version("snake"), self.files()), ("1.11.0", [self.own(large)]))
                    self.w.command(12)
                self.assertEqual(self.remove("snake")["state"], "done")
                self.assertEqual((self.ids(), self.files()), (["news", "shop"], []))

    def test_app_opens(self):
        """An app that opens on the device ends an install at any place, and none begins or goes on beside it."""
        cuts = [0, 2048, 6144, len(self.newer) - 1]
        for card in (True, False):
            for cut in cuts:
                with self.subTest(card=card, cut=cut):
                    token = self.begin("snake")
                    self.assertIsNone(self.send(self.newer, "snake", token, 0, min(cut, 2048)))
                    self.assertIsNone(self.send(self.newer, "snake", token, 2048, cut))
                    if card:
                        self.w.command(BesideAnApp.OPEN)
                        self.w.command(BesideAnApp.USE)
                        answer = self.piece("snake", token, cut, self.newer[cut:cut + 2048], 409)
                        self.assertEqual(answer, {"error": "app"})
                        self.w.command(BesideAnApp.CLOSE)
                    else:
                        self.w.command(2007)
                        self.w.command(2007)
                    self.failed(self.state(), "app", "snake")
                    self.assertEqual(self.piece("snake", token, cut, self.newer[cut:cut + 2048], 409),
                                     {"error": "conflict"})
                    self.assertEqual(self.version("snake"), "1.9.0")
                    if card:
                        self.assertEqual([f for f in self.files() if f.startswith("sumi-")], [])
            self.w.command(4)
        self.install(self.newer, "snake")

    def test_app_opens_while_copying(self):
        """The card has the whole new version and the app takes the place in flash, so there is no copy."""
        large = package("snake", version="1.11.0", code=180032)
        self.start(package("news"), self.shop, self.snake, more=[large])
        token, last = self.begin("snake"), (len(large) - 1) // self.PIECE * self.PIECE
        self.assertIsNone(self.send(large, "snake", token, 0, last))
        stream = Stream(self.w).ask(self.target("snake", token, last), large[last:], "PUT", self.auth)
        self.assertEqual(stream.data, b"", "it was over before it could be cut")
        self.w.command(BesideAnApp.OPEN)
        self.assertEqual(json.loads(stream.response().data), {"next": len(large)})
        self.w.command(BesideAnApp.CLOSE)
        for _ in range(2):
            self.assertEqual((self.version("snake"), self.files()), ("1.11.0", [self.own(large)]))
            self.w.command(12)

    def test_refused_beside_an_app(self):
        """Nothing changes the apps, the accounts or what may connect, and the rest answers."""
        self.agree("server=home.example.com", f"token={SECRET}")
        self.call("POST", "folder", path="/apps")
        path = self.on_card(self.extra)
        snake, before = self.token("snake"), (self.ids(), self.access(), self.accounts())
        added = self.add(path)
        self.w.command(BesideAnApp.OPEN)
        for request in ("remove snake %d" % snake, "install snake %d" % snake):
            answer = self.w.request("/api/store", request.encode(), "POST", self.auth)
            self.assertEqual((answer.status, json.loads(answer.data)), (409, {"error": "app"}))
        self.assertEqual(self.add(path, added["token"], 409), {"error": "app"})
        for action in "agree\n", "forget", "withdraw", "access", "save\nx":
            answer = self.w.request("/api/service", ("shop\n" + action).encode(), "POST", self.auth)
            self.assertEqual((answer.status, json.loads(answer.data)), (409, {"error": "app"}), action)
        self.assertEqual(self.add(path)["state"], "ready") # Only looked at.
        self.assertEqual((self.ids(), self.token("snake")), (before[0], snake))
        self.w.command(BesideAnApp.CLOSE)
        self.assertEqual((self.ids(), self.access(), self.accounts()), before)
        self.assertEqual(self.remove("snake")["state"], "done")

    def test_card_out(self):
        token = self.begin("snake")
        self.send(self.newer, "snake", token, 0, 4096)
        self.w.command(4)
        self.piece("snake", token, 4096, self.newer[4096:6144], 409)
        self.failed(self.state(), "card_error", "snake")
        self.w.command(4)
        self.piece("snake", token, 4096, self.newer[4096:6144], 409)
        self.untouched()
        # Out and in again between two pieces: it may be another card by now.
        token = self.begin("snake")
        self.send(self.newer, "snake", token, 0, 4096)
        self.w.command(4)
        self.call("GET", "files", path="/", status=503, word="card")
        self.w.command(4)
        self.assertEqual(self.send(self.newer, "snake", token, 4096), 4096)
        self.assertEqual(self.files(), [])
        self.untouched()

    def test_card_full(self):
        free = self.folder()[1]
        self.put("/most", bytes(free - 12000))
        token = self.begin("snake")
        self.send(self.newer, "snake", token, 0, 2048)
        self.put("/more", bytes(6000))  # Something else takes the place meanwhile.
        self.assertIsNotNone(self.send(self.newer, "snake", token, 2048))
        self.failed(self.state(), "card_error", "snake")
        self.assertEqual(self.files(), [])
        self.untouched()
        self.failed(self.store("install", "snake", self.token("snake")), "card_error", "snake")
        for path in "/most", "/more":
            self.call("DELETE", "file", path=path)
        self.assertEqual(self.folder()[1], free)  # Nothing of it stays on the card.
        self.install(self.newer, "snake")

    def test_flash_full(self):
        """The card has it all the same, and it is copied when it is opened. Without a card there is no room."""
        self.start(*[package(f"app{i}") for i in range(7)])
        self.install(self.extra, "extra")
        self.assertEqual(self.files(), [self.own(self.extra)])
        self.assertTrue(self.store("select", "extra")["apps"][0]["card"])
        self.assertEqual(self.remove("extra")["state"], "done")
        self.w.command(12)
        self.w.command(4)
        self.failed(self.store("install", "extra", self.token("extra")), "no_room", "extra")
        self.assertEqual(self.state()["state"], "failed")
        self.w.command(4)

    def test_flash_refuses(self):
        self.w.command(9)
        self.install(self.newer, "snake")
        self.assertEqual((self.version("snake"), self.files()), ("1.10.0", [self.own(self.newer)]))
        self.w.command(4)
        self.assertIsNotNone(self.send(self.extra, "extra", self.begin("extra")))
        self.failed(self.state(), "write", "extra")
        self.w.command(9)
        self.w.command(4)

    def test_one_at_a_time(self):
        """While a package comes, nothing else changes the apps. Looking at one is fine."""
        self.put("/extra.app", self.extra)
        other = f"Authorization: Bearer {self.second()}\r\n"
        extra, news, added = self.token("extra"), self.token("news"), self.add("/extra.app")["token"]
        token = self.begin("snake")
        self.send(self.newer, "snake", token, 0, 4096)
        for words in (("install", "extra", extra), ("install", "snake", token), ("remove", "news", news)):
            for headers in (self.auth, other):
                answer = self.w.request("/api/store", " ".join(map(str, words)).encode(), "POST", headers)
                self.assertEqual((answer.status, json.loads(answer.data)), (503, {"error": "busy"}))
        self.assertEqual(self.add("/extra.app", added, status=503), {"error": "busy"})
        self.assertEqual(self.add("/extra.app")["apps"][0]["state"], "new")
        self.assertEqual(self.store("select", "extra")["apps"][0]["state"], "new")
        self.assertEqual({k: v for k, v in self.state(other).items() if v}, {"state": "busy"})
        self.assertEqual(self.w.request("/api/store", f"stop {token}".encode(), "POST", other).status, 409)
        self.store("stop", token + 1, status=409)
        self.assertIsNone(self.send(self.newer, "snake", token, 4096))
        self.assertEqual((self.state()["state"], self.state(other)["state"]), ("done", "idle"))
        self.assertEqual(self.remove("news")["state"], "done")

    def test_offer_changes(self):
        """The token stands for all the owner has seen."""
        token = self.token("snake")
        self.w.command(4)
        self.store("install", "snake", token, status=409)  # It would go somewhere else.
        self.w.command(4)
        self.put("/snake.app", package("snake", version="1.2.0", code=8192))
        self.assertEqual(self.add("/snake.app", self.add("/snake.app")["token"])["state"], "done")
        self.store("install", "snake", token, status=409)
        token = self.token("snake")
        self.w.command(2001)
        self.store("install", "snake", token, status=409)
        self.w.command(2001)
        self.assertEqual(self.store("install", "snake", token)["state"], "downloading")
        # Another version on the list, with everything on the device as before.
        self.start(self.snake, more=[package("snake", version="3.0.0", code=8192)])
        token = self.token("snake")
        self.w.command(2003)
        self.assertEqual(self.store("select", "snake")["apps"][0]["version"], "1.10.0")
        self.store("install", "snake", token, status=409)

    def test_asks_again(self):
        """The account stays, and only the owner agrees to other servers."""
        self.agree("server=home.example.com", f"token={SECRET}")
        self.install(self.shop2, "shop")
        now = self.access()
        self.assertEqual((now["state"], now["values"], now["stored"]),
                         ("changed", {"server": "home.example.com"}, ["token"]))

    def test_too_new(self):
        """The list has no interface, so the first piece says it."""
        self.start(self.snake, more=[package("snake", version="2.0.0", api=5, code=4096)])
        self.assertEqual(self.send(package("snake", version="2.0.0", api=5, code=4096), "snake", self.begin("snake")), 0)
        self.failed(self.state(), "too_new", "snake")
        self.assertEqual(self.version("snake"), "1.9.0")

    def test_with_others(self):
        """The rest of the Portal goes on between the pieces."""
        self.put("/large.bin", bytes(40000))
        readers = [Stream(self.w).ask("/api/file?path=/large.bin", headers=self.auth) for _ in range(3)]
        self.assertEqual(self.store("install", "snake", self.token("snake"), status=503), {"error": "busy"})
        for reader in readers:
            self.assertEqual(len(reader.response().data), 40000)
        token = self.begin("snake")
        for at in range(0, len(self.newer), 2048):
            self.assertEqual(len(self.get("/large.bin")), 40000)
            self.piece("snake", token, at, self.newer[at:at + 2048])
        self.assertEqual(self.version("snake"), "1.10.0")
        # Its file counts as one of the open ones, so there is still a place for the account of an app.
        token = self.begin("shop")
        readers = [Stream(self.w).ask("/api/file?path=/large.bin", headers=self.auth) for _ in range(3)]
        self.agree(f"token={SECRET}")
        self.assertIsNone(self.send(self.shop2, "shop", token))
        for reader in readers:
            self.assertEqual(len(reader.response().data), 40000)


@unittest.skipUnless(BRIDGE.name == "net_bridge_dev", "dev firmware")
class DevStore(unittest.TestCase):
    """The real dev signature and packages, through the USB API without a preinstalled list."""
    login, target, send = Portal.login, Catalogue.target, Catalogue.send

    def setUp(self):
        self.w = Cable(images=[partition(package("snake", version="0.1.0"))])
        self.addCleanup(self.w.close)
        self.login()

    def post(self, query, data, status=200):
        answer = self.w.request("/api/store?" + query, data, "POST", self.auth)
        self.assertEqual(answer.status, status, answer.data)
        return json.loads(answer.data)

    def test_store_sources(self):
        response = self.w.request("/store-package.js")
        self.assertEqual(response.status, 200)
        policy = dict(part.split(" ", 1) for part in response.getheader("Content-Security-Policy").split("; "))
        self.assertEqual(policy["connect-src"].split(), [
            "'self'", "https://api.github.com/repos/Arkazzae/SumiOS/git/ref/heads/dev",
            "https://raw.githubusercontent.com/Arkazzae/SumiOS/",
        ])

    def test_no_wifi(self):
        """This build has none, so it lists no networks and Settings has no place for them."""
        self.assertNotIn("networks", json.loads(self.w.request("/api/settings", headers=self.auth).data))
        for method, body in (("GET", b""), ("POST", b'{"name":"a"}'), ("DELETE", b"")):
            answer = self.w.request("/api/networks?id=61", body, method, self.auth)
            self.assertEqual((answer.status, json.loads(answer.data)["error"]), (404, "missing"))

    def test_signed_list(self):
        def signed(channel):
            path = ROOT / channel / "sumios-apps.list"
            return path.read_bytes() + path.with_suffix(".list.sig").read_bytes()
        body = signed("updates/dev")
        self.post("list=1", signed("updates"), 400)
        self.post("list=1", body[:-1], 400)
        self.post("list=1", bytes(7680 + 67), 400)
        self.assertEqual(self.post("version=1.0.0", b"select pedometer")["why"], "unknown")
        self.post("list=1", body)
        self.post("list=1", body)  # Identical on refresh.
        self.assertEqual(self.post("version=9.9.9", b"select pedometer")["why"], "unknown")
        index = json.loads((ROOT / "sumios.json").read_text())
        for ident, action in [("pedometer", "new"), ("snake", "update")]:
            v = next(a["versions"][0] for a in index["apps"] if a["id"] == ident)
            query = "version=" + v["version"]
            offer = self.post(query, f"select {ident}".encode())
            app, token = offer["apps"][0], offer["token"]
            self.assertEqual((app["state"], app["sha256"]), (action, v["sha256"]))
            self.assertGreaterEqual(offer["services"], v["needs"])
            cmd = f"install {ident} {token}".encode()
            self.post("version=9.9.9", cmd, 409)
            self.assertEqual(self.post(query, cmd)["state"], "downloading")
            self.post("list=1", body, 503)
            self.assertIsNone(self.send((ROOT / v["file"]).read_bytes(), ident, token))
            after = self.post(query, f"select {ident}".encode())["apps"][0]
            self.assertEqual((after["state"], after["have"]), ("installed", v["version"]))


# As link_portal_why_t counts them.
NO_WIFI, WIFI_OFF, OPEN_NETWORK, FORGOTTEN, WRONG_CODES = 0, 1, 5, 6, 7


@unittest.skipIf("_dev" in BRIDGE.name, "a build without Wi-Fi")
class OverWifi(unittest.TestCase):
    """The Portal on the link of the services. Each of its rules has a test here."""

    login = Portal.login

    def setUp(self):
        self.w = Air()
        self.addCleanup(self.w.close)

    def on(self):
        self.w.turn_on()
        self.assertTrue(self.w.listens)
        return self.w

    def ended(self, why):
        """By itself, for this reason. Nobody hears it then, and nothing of it is left."""
        self.assertEqual((self.w.why, self.w.state & 7), (why, 0))
        self.w.command(2022)

    def question(self, source):
        data = bytes(5) + b"\1" + bytes(6) + b"\x04sumi\x05local\0\0\1\0\1"
        udp = struct.pack("!HHHH", 5353, 5353, 8 + len(data), 0) + data
        return self.w.send(ip(17, udp, source, GROUP), bytes.fromhex("01005e0000fb"))

    def syn(self, source, dst=None, port=41000):
        dst = dst or self.w.local
        return self.w.send(ip(6, transport(6, struct.pack("!HHIIBBHHH", port, 80, 7, 0, 80, 2, 8192, 0, 0), source, dst),
                              source, dst))

    def test_off_until_asked(self):
        """Joined to a network, nothing listens and nothing says the name."""
        self.w.command(2014)
        self.assertEqual([f for _ in range(5) for f in self.w.second()], [])
        answer = [f for f in self.syn(self.w.there) if f[23] == 6]
        self.assertEqual([f[47] for f in answer], [20])  # RST and ACK, as for any port.

    def test_waits_for_the_network(self):
        self.w.command(2025)
        self.assertEqual((self.w.state, self.w.code), (1, bytes(6)))
        self.w.second()
        self.assertEqual(self.w.state, 1)
        self.w.command(2014)
        self.assertTrue(self.w.listens)
        self.assertRegex(self.w.code, b"^[0-9]{6}$")

    def test_no_network(self):
        self.w.command(2025)
        self.w.command(2017)
        self.assertEqual(self.w.state, 1)
        self.w.command(2017)
        self.ended(NO_WIFI)
        self.w.command(2026)
        self.w.command(2025)
        self.ended(NO_WIFI)

    def test_wifi_is_off(self):
        self.w.command(2018)
        self.w.command(2025)
        self.ended(WIFI_OFF)
        self.w.command(2018)
        self.on()
        self.w.command(2018)
        self.ended(WIFI_OFF)

    def test_closed_networks_only(self):
        """Only WPA2 and WPA3 count as a password. The others are open, WEP, WPA and one with no name."""
        heard = {}
        for security in (3, 4, 5, 0, 1, 2):
            self.w.turn_on()
            heard[security] = self.w.listens
            if self.w.listens:
                self.w.command(2021)
            else:
                self.ended(OPEN_NETWORK)
            self.w.command(2015)
            self.w.command(2016)
        self.assertEqual(heard, {3: True, 4: True, 5: False, 0: False, 1: False, 2: False})

    def test_network_becomes_another(self):
        """The link stays, but the network behind it has no password."""
        self.on()
        for _ in range(3):
            self.w.command(2016)
        self.ended(OPEN_NETWORK)

    def test_wifi_goes(self):
        self.on()
        self.login()
        stream = Stream(self.w).send(b"GET /api/hello HTTP/1.1\r\n")
        self.w.command(2015)
        self.ended(NO_WIFI)
        self.assertFalse(stream.ended)
        self.on()
        self.login()

    def test_device_ends_it(self):
        """The name says goodbye, open connections are cut and the stack goes on without the Portal."""
        self.on()
        for _ in range(5):
            self.w.second()
        stream = Stream(self.w)
        last = self.w.command(2021)
        self.assertTrue(stream.reset)
        goodbye = [f for f in last if f[23] == 17]
        self.assertEqual(len(goodbye), 1)
        self.assertIn(b"\0\1\0\1\0\0\0\0\0\4" + self.w.local, goodbye[0])
        self.assertEqual([f[47] for f in self.syn(self.w.there)], [20])
        self.assertEqual(self.question(self.w.there), [])

    def test_only_the_subnet(self):
        """Nothing answers hosts behind the router, nor the subnet's own two other addresses."""
        self.on()
        for _ in range(5):
            self.w.second()
        self.assertTrue(any(self.w.local in f[42:] for f in self.question(self.w.there)))
        for other in ((8, 8, 8, 8), (192, 168, 2, 50), (10, 0, 0, 1), (192, 168, 1, 0), (192, 168, 1, 255), (192, 168, 1, 23)):
            with self.subTest(source=other):
                for again in range(9):  # More than there are places.
                    self.assertEqual(self.syn(bytes(other), port=42000 + again), [])
                self.assertEqual(self.question(bytes(other)), [])
                self.assertEqual([f for f in self.w.second() if f[30:34] == bytes(other)], [])
        for destination in ((192, 168, 1, 255), (255,) * 4):
            self.assertEqual(self.syn(self.w.there, bytes(destination)), [])
        self.assertEqual(self.w.request("/api/hello").status, 200)
        self.assertEqual(self.w.unanswered, 0)

    def test_only_its_names(self):
        """A page of somewhere else whose name was pointed here sends that name."""
        self.on()
        for _ in range(5):
            self.w.second()
        self.login()
        for host in ("", "192.168.77.1", "192.168.1.2", "192.168.1.23:8080", "192.168.1.23.example.com", "example.com",
                     "sumi", "sumi-2.local", "sumi.local.example.com", "localhost", "x@192.168.1.23"):
            for path in ("/", "/api/hello", "/api/status"):
                answer = self.w.request(path, headers=self.auth, host=host)
                self.assertIn((answer.status, host), ((421, host), (400, "")), path)
        for host in "192.168.1.23", "192.168.1.23:80", "sumi.local", "SUMI.local":
            self.assertEqual(self.w.request("/api/status", headers=self.auth, host=host).status, 200, host)

    def test_name_is_taken(self):
        """Another device answers for sumi.local, so this one takes the next name."""
        self.w.turn_on()
        taken = (bytes(2) + b"\x84\0\0\0\0\1\0\0\0\0" + b"\x04sumi\x05local\0\0\1\x80\1\0\0\0\x78\0\4" +
                 bytes([192, 168, 1, 51]))
        udp = struct.pack("!HHHH", 5353, 5353, 8 + len(taken), 0) + taken
        self.w.send(ip(17, udp, bytes([192, 168, 1, 51]), GROUP), bytes.fromhex("01005e0000fb"))
        for _ in range(6):
            self.w.second()
        self.assertEqual(self.w.request("/api/hello", host="sumi.local").status, 421)
        self.assertEqual(self.w.request("/api/hello", host="sumi-2.local").status, 200)

    def test_second_announcement(self):
        """A host asks for the name and then does not answer ARP. The announcement does not wait for it."""
        def announcements():
            return [f for f in self.w.second() if f[30:34] == GROUP and f[44] & 0x80]

        self.w.turn_on()
        while not announcements():
            pass
        data = bytes(5) + b"\1" + bytes(6) + b"\x04sumi\x05local\0\0\1\0\1"
        udp = struct.pack("!HHHH", 5000, 5353, 8 + len(data), 0) + data
        missing = bytes([192, 168, 1, 99])
        out = self.w.send(ip(17, udp, missing, GROUP), bytes.fromhex("01005e0000fb"))
        self.assertEqual([f[38:42] for f in out if f[12:14] == b"\x08\x06"], [missing])
        self.assertEqual(len(announcements()), 1)

    def test_another_address(self):
        """A new lease: the page has it, the old one is no name of the device any more."""
        self.on()
        self.login()
        self.w.command(2019)
        self.assertTrue(self.w.listens)
        self.w.local, old = bytes([192, 168, 1, 24]), self.w.host
        self.w.host = "192.168.1.24"
        self.assertEqual(self.w.request("/api/status", headers=self.auth).status, 200)
        self.assertEqual(self.w.request("/api/status", headers=self.auth, host=old).status, 421)

    def test_says_what_it_is(self):
        self.on()
        hello = json.loads(self.w.request("/api/hello").data)
        self.assertEqual((hello["paired"], hello["usb"]), (False, False))
        self.login()
        status = json.loads(self.w.request("/api/status", headers=self.auth).data)
        self.assertEqual((status["usb"], status["wifi"]), (False, {"name": 'Home "', "bars": 2}))

    def test_files(self):
        """The same requests as over the cable, of several browsers at once."""
        self.on()
        self.login()
        data = bytes(range(256)) * 300
        self.assertEqual(self.w.request("/api/file?path=/air.bin", data, "PUT", self.auth).status, 200)
        streams = [Stream(self.w, source=bytes([192, 168, 1, 50 + i % 3])) for i in range(6)]
        for stream in streams[:3]:
            stream.ask("/api/file?path=/air.bin", headers=self.auth)
        for stream in streams[3:]:
            stream.ask("/api/files?path=/", headers=self.auth)
        for stream in streams[:3]:
            self.assertEqual(stream.response().data, data)
        for stream in streams[3:]:
            self.assertIn(b'"air.bin"', stream.response().data)

    def refused(self, *args):
        answer = self.w.request(*args, headers=self.auth)
        return (answer.status, json.loads(answer.data) if answer.status == 403 else None) == (403, {"error": "cable"})

    def test_networks_need_the_cable(self):
        self.on()
        self.login()
        body = json.dumps({"name": "Home", "password": "correct horse"}).encode()
        self.assertTrue(self.refused("/api/networks", body, "POST"))
        self.assertEqual(json.loads(self.w.request("/api/networks", headers=self.auth).data)["networks"], [])
        # Before the body, which then never has to come.
        stream = Stream(self.w).ask("/api/networks", method="POST", headers=self.auth, length=len(body))
        self.assertEqual(stream.response().status, 403)

    def test_vault_needs_the_cable(self):
        self.on()
        self.login()
        self.w.command(7)
        short = 2166136261  # As in test_vault.
        for c in b"passwords":
            short = (short ^ c) * 16777619 & 0xffffffff
        for path in ("/passwords/vault.bin", "/PASSWORDS/vault.bak", f"/f{short & 0xfffffff:07x}/vault.bin",
                     "/passwords/vault.bin&download=1"):
            with self.subTest(path=path):
                self.assertTrue(self.refused("/api/file?path=" + path))
        for path in "/passwords", "/PassWords", f"/f{short & 0xfffffff:07x}", "/passwords&after=1", "/passwords&auto=1":
            with self.subTest(folder=path):
                self.assertTrue(self.refused("/api/files?path=" + path))
        self.assertEqual(self.w.request("/api/files?path=/", headers=self.auth).status, 200)
        self.assertEqual(self.w.request("/api/file?path=/info.txt", headers=self.auth).status, 200)

    def test_accounts_need_the_cable(self):
        """What somebody typed is refused, also in an action this build does not know. The rest works."""
        self.on()
        self.login()
        for body in (b"mail\nsave\n[profile]\npassword=x\n", b"docker\nkey\n1 key\nPEM", b"notes\nfill\ndigest\ntoken=x",
                     b"notes\nagree\ndigest\ntoken=x", b"notes\nnew\nx", b"notes\nsettingsx\n", b"notes\nset\n", b"notes",
                     b"mail\ninvented\n", b"ssh\ninvented", b"later\ninvented\nx", b"ssh\nkey\n-----BEGIN",
                     b"ssh\nkey\nnew", b"ssh\ntidyx"):
            with self.subTest(body=body):
                self.assertTrue(self.refused("/api/service", body, "POST"))
        for body in (b"mail\nsettings\n", b"mail\nsettings", b"docker\nkeys\n", b"docker\ndrop\n1", b"notes\naccess\n",
                     b"notes\nfields\n", b"notes\nwithdraw\n", b"notes\nforget\n", b"notes\nagree\ndigest\n",
                     b"notes\nagree\ndigest", b"ssh\ntidy", b"ssh\ntidy\n"):
            with self.subTest(body=body):
                self.assertFalse(self.refused("/api/service", body, "POST"))

    def test_live_screen(self):
        """It shows, takes no key, and watching keeps the Portal on no longer."""
        self.on()
        self.login()
        began = self.w.now
        live = Socket(self.w, self.cookie, "/api/screen?auto=1").picture()
        live.key(0xF703)
        live.key(ord("a"), "press")
        live.rests()
        self.assertEqual((live.pixels, live.ends), (glass(), 1))
        self.w.command(2034)
        while self.w.now - began < 590000:
            self.w.second()
            live.turn()
        self.assertTrue(self.w.listens)
        while self.w.listens and self.w.now - began < 610000:
            self.w.second()
        self.ended(FORGOTTEN)

    def test_ten_minutes(self):
        """From the last request of a paired browser. What the timers of an open page ask is marked and counts
        for nothing: the state, the widgets with the pieces of a long folder, Settings, the log and the screen."""
        self.on()
        self.login()
        for _ in range(9):
            self.w.command(2017)
        self.assertEqual(self.w.request("/api/files?path=/", headers=self.auth).status, 200)
        for _ in range(9):
            self.w.command(2017)
            for path in ("status?auto=1", "files?path=/&auto=1", "files?path=/&after=1&auto=1",
                         "file?path=/info.txt&auto=1", "settings?auto=1"):
                self.assertEqual(self.w.request("/api/" + path, headers=self.auth).status, 200, path)
            for path in "files?path=/notes&auto=1", "log?auto=1", "screen?auto=1":
                self.w.request("/api/" + path, headers=self.auth)
            self.assertEqual(self.w.request("/api/hello").status, 200)
            self.assertEqual(self.w.request("/api/files?path=/").status, 401)
        self.assertTrue(self.w.listens)
        self.w.command(2017)
        self.ended(FORGOTTEN)

    def test_use_is_not_marked(self):
        """Whatever has no mark keeps the Portal on, and so does a transfer as long as its bytes move."""
        self.on()
        self.login()
        for path in "status", "status?auto=0", "status?auto=x", "settings", "files?path=/":
            for _ in range(9):
                self.w.command(2017)
            self.assertEqual(self.w.request("/api/" + path, headers=self.auth).status, 200)
        upload = Stream(self.w).ask("/api/file?path=/long.bin", method="PUT", headers=self.auth, length=40)
        for _ in range(39):
            upload.send(b"x")
            for _ in range(18):
                self.w.second()
        self.assertTrue(self.w.listens)
        self.assertEqual(upload.send(b"x").response().status, 200)

    def test_clock(self):
        """A browser gives the time to a device without one, and never changes it. By cable it may."""
        def offer(utc):
            return json.loads(self.w.request(f"/api/time?utc={utc}", method="POST", headers=self.auth).data)["taken"]

        self.on()
        self.login()
        self.w.command(2024)
        self.assertFalse(offer(4102401600))
        self.w.command(2009)
        self.assertTrue(offer(4102401600))
        cable = self.w = Cable()
        self.addCleanup(cable.close)
        self.login()
        cable.command(2024)
        self.assertTrue(offer(4102401600))

    def test_places_come_back(self):
        """A host without a session whose bytes trickle holds each place for a fixed time. A transfer with
        one goes on."""
        self.on()
        self.login()
        held = [Stream(self.w, source=bytes([192, 168, 1, 51])).ask("/api/pair", method="POST", length=256,
                                                                   headers="Origin: http://192.168.1.23\r\n")
                for _ in range(7)]
        upload = Stream(self.w).ask("/api/file?path=/slow.bin", method="PUT", headers=self.auth, length=9)
        for _ in range(8):
            for _ in range(5):
                self.w.second()
            for s in held + [upload]:
                if not s.reset:
                    s.send(b" ")
        self.assertTrue(all(s.reset for s in held))
        self.assertEqual(upload.send(b" ").response().status, 200)
        self.assertEqual(self.w.request("/api/hello").status, 200)

    def test_slow_link(self):
        """The largest file of the page at two segments a second, and pairing with a byte each second."""
        self.on()
        page = Stream(self.w).ask("/fonts/inter.woff2")
        while not page.ended:
            self.assertFalse(page.reset)
            page.step()
            self.w.second()
        self.assertEqual(page.response().status, 200)
        body = json.dumps({"code": self.w.code.decode()}).encode()
        pair = Stream(self.w).ask("/api/pair", method="POST", length=len(body), headers="Origin: http://192.168.1.23\r\n")
        for at in body:
            pair.send(bytes([at]))
            self.w.second()
        self.assertEqual(pair.response().status, 200)

    def test_ten_wrong_codes(self):
        """Over the whole run, from any host and with right ones between."""
        self.on()
        wrong = 0
        for host in 50, 51, 52, 50:
            for _ in range(3 if host != 50 or not wrong else 1):
                stream = Stream(self.w, source=bytes([192, 168, 1, host]))
                body = b'{"code":"%06d"}' % ((int(self.w.code) + 1) % 1000000)
                stream.ask("/api/pair", body, "POST")
                wrong += 1
                if wrong < 10:
                    self.assertEqual(stream.response().status, 401)
                    self.assertTrue(self.w.listens)
            if wrong == 9:
                # The right one is taken, and makes nothing undone.
                for _ in range(31):
                    self.w.second()
                self.login()
        self.assertEqual(wrong, 10)
        self.assertTrue(stream.reset)
        self.ended(WRONG_CODES)

    def test_waits_count_for_each_host(self):
        self.on()
        body = b'{"code":"%06d"}' % ((int(self.w.code) + 1) % 1000000)
        host = bytes([192, 168, 1, 51])
        answers = [Stream(self.w, source=host).ask("/api/pair", body, "POST").response().status for _ in range(5)]
        self.assertEqual(answers, [401, 401, 401, 429, 429])
        self.login()  # From another one.

if __name__ == "__main__":
    unittest.main()
