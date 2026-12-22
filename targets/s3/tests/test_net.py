"""Run a private Ethernet peer against the native controller and a FAT32 image."""
import base64
from contextlib import redirect_stdout
import hashlib
import http.client
import io
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tools/sumi"))
sys.path.insert(0, str(ROOT / "tools/apps"))
sys.path.insert(0, str(ROOT / "targets/s3/net"))
import build
import network
import page as built_page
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


def verify(frame):
    assert 60 <= len(frame) <= 1514
    if frame[12:14] != b"\x08\0":
        return
    size = u16(frame, 16)
    assert 20 <= size <= len(frame) - 14
    assert frame[26:30] == LOCAL and checksum(frame[14:34]) == 0
    data = frame[34:14 + size]
    proto = frame[23]
    if proto in (6, 17):
        assert checksum(frame[26:34] + struct.pack("!HH", proto, len(data)) + data) == 0
    elif proto == 1:
        assert checksum(data) == 0


def package(ident, name=None, declares=None):
    """A package for the apps partition, with a `network` section when it declares one."""
    section = network.pack({"network": declares}) if declares else b""
    header = build.WIDER if section else build.HEADER
    table = (header.size + len(section) + 3) & ~3
    code = table + 64
    fields = [build.MAGIC, build.FORMAT, header.size, code + 64, 0, 4, 1, 0x3D000000 + table, 0, code,
              code + 64, ident.encode(), (name or ident.title()).encode(), b"1.0.0", 0, 0, 0]
    image = bytearray(header.pack(*fields, *([header.size] if section else [])))
    image += section + bytes(code - len(image) - len(section)) + bytes(range(64))
    struct.pack_into("<I", image, 12, zlib.crc32(image[build.CRC_END:]))
    return bytes(image)


def partition(*packages):
    """Each package starts a page of 64 KB."""
    return b"".join(p + b"\xff" * (-len(p) % 65536) for p in packages)


class Cable:
    def __init__(self, language="en", images=()):
        self.frames = []
        with tempfile.TemporaryDirectory() as folder:
            paths = [Path(folder) / str(i) for i in range(len(images))]
            for path, image in zip(paths, images):
                path.write_bytes(image)
            self.start([str(BRIDGE), language, *map(str, paths)])

    def start(self, command):
        self.p = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.initial = self.read()[0]
        self.device = self.initial[6:12]
        self.peer = self.device[:5] + bytes([self.device[5] ^ 1])
        self.port = 39000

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
            verify(frame)
            self.frames.append(frame)
            out.append(frame)
        self.code = self.p.stdout.read(6)
        self.state, self.sessions = self.p.stdout.read(2)
        return out

    def exchange(self, frame=b""):
        self.p.stdin.write(struct.pack("<H", len(frame)) + (frame if len(frame) >= 14 else b""))
        self.p.stdin.flush()
        return self.read()

    def send(self, data, dest=None):
        return self.exchange((dest or self.device) + self.peer + b"\x08\0" + data)

    def tcp(self, frame):
        result = [p for p in self.send(frame) if p[23] == 6]
        assert len(result) <= 1
        if result:
            p = result[0]
            assert p[:6] == self.peer and p[30:34] == PEER
            return p[34:14 + u16(p, 16)]
        return b""

    def request(self, *args, **kwargs):
        return Stream(self).request(*args, **kwargs)


class Stream:
    def __init__(self, wire):
        self.wire = wire
        wire.port += 1
        self.port, self.seq, self.ack = wire.port, 0xfffffff0, 0
        syn = self.packet(b"", 2, b"\x02\x04\x05\xb4")
        reply = wire.tcp(syn)
        assert reply[13] == 18 and u16(reply, 2) == self.port
        assert wire.tcp(syn) == reply
        self.seq += 1
        self.ack = (int.from_bytes(reply[4:8], "big") + 1) & 0xffffffff
        assert not wire.tcp(self.packet())

    def packet(self, data=b"", flags=16, options=b""):
        seg = struct.pack("!HHIIBBHHH", self.port, 80, self.seq, self.ack,
                          (20 + len(options)) * 4, flags, 8192, 0, 0) + options + data
        return ip(6, transport(6, seg))

    def send(self, data):
        res = self.wire.tcp(self.packet(data, 24))
        self.seq = (self.seq + len(data)) & 0xffffffff
        if res:
            assert int.from_bytes(res[8:12], "big") == self.seq
        return res

    def collect(self, pkt):
        result = b""
        for _ in range(128):
            assert pkt and not pkt[13] & 4 and int.from_bytes(pkt[4:8], "big") == self.ack
            body = pkt[(pkt[12] >> 4) * 4:]
            result += body
            self.ack = (self.ack + len(body) + (pkt[13] & 1)) & 0xffffffff
            if pkt[13] & 1:
                last = self.wire.tcp(self.packet(flags=17))
                assert last[13] == 16
                break
            pkt = self.wire.tcp(self.packet())
        else:
            raise AssertionError("response did not end")
        return result

    def response(self, pkt):
        result = self.collect(pkt)

        class Socket:
            def makefile(self, mode):
                return io.BytesIO(result)

        response = http.client.HTTPResponse(Socket())
        response.begin()
        response.data = response.read()
        assert int(response.getheader("Content-Length")) == len(response.data)
        return response

    def request(self, path, body=b"", method="GET", headers="", host="192.168.77.1", split=1420):
        request = (f"{method} {path} HTTP/1.1\r\nHost: {host}\r\n{headers}"
                   f"Content-Length: {len(body)}\r\n\r\n").encode() + body
        for off in range(0, len(request), split):
            pkt = self.send(request[off:off + split])
        return self.response(pkt)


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

    def test_name_and_page(self):
        self.assertIn(b"\x04sumi\x05local\0", self.w.initial)
        for _ in range(5):
            self.w.exchange()
        page = self.w.request("/", host="sumi.local")
        self.assertEqual(page.status, 200)
        self.assertEqual(page.data, built_page.build())
        js = page.data.split(b"<script>")[1].split(b"</script>")[0]
        digest = base64.b64encode(hashlib.sha256(js).digest()).decode()
        self.assertIn("sha256-" + digest, page.getheader("Content-Security-Policy"))
        question = bytes(5) + b"\1" + bytes(6) + b"\x04sumi\x05local\0\0\1\0\1"
        udp = struct.pack("!HHHH", 5353, 5353, 8 + len(question), 0) + question
        answers = self.w.send(ip(17, udp, dst=GROUP), bytes.fromhex("01005e0000fb"))
        self.assertTrue(any(LOCAL in p[42:] for p in answers))

    def test_access(self):
        w = self.w
        self.assertEqual(w.request("/", host="another.local").status, 403)
        self.assertEqual(w.request("/api/status").status, 401)
        self.assertEqual(w.request("/api/pair", b"{}", "POST", "Origin: http://other\r\n").status, 403)
        self.assertEqual(w.request("/", headers="Host: sumi.local\r\n").status, 400)
        self.assertEqual(w.request("/", headers="Transfer-Encoding: chunked\r\n").status, 400)
        self.assertFalse(json.loads(w.request("/api/hello").data)["paired"])
        self.login()
        self.assertTrue(json.loads(w.request("/api/hello", headers=self.cookie).data)["paired"])
        result = w.request("/api/status", headers=self.auth)
        self.assertEqual(json.loads(result.data)["battery"]["percent"], 67)
        self.assertEqual(w.request("/api/logout", method="POST", headers=self.cookie).status, 403)
        self.assertEqual(w.request("/api/logout", method="POST", headers=self.cookie +
                                   "Origin: http://192.168.77.1\r\n").status, 200)
        self.assertEqual(w.sessions, 0)
        self.assertEqual(w.request("/api/status", headers=self.auth).status, 401)

    def test_lock(self):
        for _ in range(3):
            self.assertEqual(self.w.request("/api/pair", b'{"code":"x"}', "POST").status, 401)
        locked = self.w.request("/api/pair", b'{"code":"' + self.w.code + b'"}', "POST")
        self.assertEqual(locked.status, 429)
        self.assertGreater(int(locked.getheader("Retry-After")), 0)
        for _ in range(31):
            self.w.exchange()
        self.login()

    def test_files(self):
        self.login()
        target = "/api/file?path=/notes%20test.txt"
        data = bytes(range(251)) * 19
        sent = self.w.request(target, data, "PUT", self.auth, split=511)
        self.assertEqual(sent.status, 200, sent.data)
        self.assertEqual(json.loads(sent.data)["size"], len(data))
        self.assertEqual(self.w.request(target, b"other", "PUT", self.auth).status, 409)
        self.assertEqual(self.w.request(target, headers=self.cookie).data, data)
        result = self.w.request("/api/files?path=/", headers=self.auth)
        self.assertIn("notes test.txt", [item["name"] for item in json.loads(result.data)["entries"]])
        for path in ("/vpn/a", "/accounts/a", "/CHAT.TXT", "/../file", "/sumiOS.upd", "/x%00"):
            reply = self.w.request("/api/file?path=" + path, b"x", "PUT", self.auth)
            self.assertIn(reply.status, (400, 403), path)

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
                stream = Stream(wire)
                for off in range(0, len(self.data), 1024):
                    reply = stream.send(bytes(self.data[off:off + 1024]))
                return io.BytesIO(stream.collect(reply))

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

    def test_two_writers(self):
        self.login()
        target = "/api/file?path=/new.txt"
        stream = Stream(self.w)
        first = (f"PUT {target} HTTP/1.1\r\nHost: 192.168.77.1\r\n{self.auth}"
                 "Content-Length: 4\r\n\r\nba").encode()
        self.assertEqual(stream.send(first)[13], 16)
        other = self.w.request(target, b"saved", "PUT", self.auth)
        self.assertEqual(other.status, 200)
        self.assertEqual(stream.response(stream.send(b"ck")).status, 409)
        self.assertEqual(self.w.request(target, headers=self.cookie).data, b"saved")

    def test_logout_during_upload(self):
        self.login()
        target = "/api/file?path=/interrupt.txt"
        stream = Stream(self.w)
        first = (f"PUT {target} HTTP/1.1\r\nHost: 192.168.77.1\r\n{self.auth}"
                 "Content-Length: 1100\r\n\r\n").encode() + b"x" * 1000
        self.assertEqual(stream.send(first)[13], 16)
        self.assertEqual(self.w.request("/api/logout-all", method="POST", headers=self.auth).status, 200)
        self.assertEqual(stream.response(stream.send(b"y" * 100)).status, 401)
        self.login()
        self.assertEqual(self.w.request(target, headers=self.auth).status, 404)

    def test_body_length(self):
        self.login()
        target = "/api/file?path=/size.txt"
        head = (f"PUT {target} HTTP/1.1\r\nHost: 192.168.77.1\r\n{self.auth}").encode()
        for headers, status in [(b"", 411), (b"Content-Length: 0\r\n", 400),
                                (b"Content-Length: 4\r\nContent-Length: 4\r\n", 400),
                                (b"Content-Length: 4294967296\r\n", 400)]:
            stream = Stream(self.w)
            answer = stream.send(head + headers + b"\r\ndata")
            self.assertEqual(stream.response(answer).status, status)
            self.assertEqual(self.w.request(target, headers=self.auth).status, 404)

    def test_retransmit_and_cancel(self):
        self.login()
        target = "/api/file?path=/cancel.txt"
        stream = Stream(self.w)
        head = (f"PUT {target} HTTP/1.1\r\nHost: 192.168.77.1\r\n{self.auth}"
                "Content-Length: 900\r\n\r\n").encode()
        first = stream.packet(head + b"a"*600, 24)
        ack = stream.send(head + b"a"*600)
        self.assertEqual(self.w.tcp(first), ack)
        self.w.tcp(stream.packet(flags=4))
        self.assertEqual(self.w.request(target, headers=self.auth).status, 404)
        sent = self.w.request(target, b"complete", "PUT", self.auth)
        self.assertEqual(sent.status, 200)
        stream = Stream(self.w)
        req = (f"GET {target} HTTP/1.1\r\nHost: 192.168.77.1\r\n{self.auth}\r\n").encode()
        answer = stream.send(req)
        retried = [p for p in self.w.exchange() if p[23] == 6]
        self.assertEqual(retried[0][34:14 + u16(retried[0], 16)], answer)
        self.assertEqual(stream.response(answer).data, b"complete")

    def test_usb_reset(self):
        self.login()
        self.w.exchange(b"x")
        self.assertEqual((self.w.state, self.w.sessions, self.w.code), (3, 0, bytes(6)))

    def test_random_failure(self):
        self.w.exchange(b"xx")
        stream = Stream(self.w)
        body = b'{"code":"' + self.w.code + b'"}'
        response = stream.send((f"POST /api/pair HTTP/1.1\r\nHost: 192.168.77.1\r\n"
                                f"Content-Length: {len(body)}\r\n\r\n").encode() + body)
        self.assertFalse(response)
        self.assertEqual((self.w.state, self.w.sessions, self.w.code), (3, 0, bytes(6)))


SECRET = "s3cret-T0ken"
SHOP = {"hosts": ["api.example.com", "{server}"], "account": "server? user? token* all!",
        "auth": {"header": "Authorization", "value": "Bearer {token}", "hosts": ["{server}"]}}
NEWER = {"hosts": ["cdn.example.com", "{server}"], "account": "server? token* region?",
         "auth": {"header": "Authorization", "value": "Bearer {token}", "hosts": ["{server}"]}}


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
        return json.loads(self.w.request("/api/apps", headers=self.auth).data)["apps"]

    def never_sent(self, *secrets):
        self.assertGreater(len(self.w.frames), 5)
        sent = b"".join(frame[54:] for frame in self.w.frames)
        for secret in secrets:
            self.assertNotIn(secret.encode(), sent)

    def test_list(self):
        self.assertEqual(self.list(), [
            {"id": "news", "name": "News", "account": "service"},
            {"id": "shop", "name": "Shop", "account": "app", "agreed": False},
            {"id": "open", "name": "Open", "account": "app", "agreed": False}])
        self.assertEqual(self.w.request("/api/apps", method="POST", headers=self.auth).status, 404)

    def test_session(self):
        for headers in ("", "Cookie: sumi=" + "0" * 32 + "\r\nOrigin: http://192.168.77.1\r\n"):
            self.assertEqual(self.raw("shop", "access", headers=headers).status, 401 if headers else 403)
            self.assertEqual(self.w.request("/api/apps", headers=headers).status, 401)
        self.assertEqual(self.raw("shop", "access", headers=self.cookie).status, 403)
        self.assertEqual(self.raw("shop", "access", headers=self.cookie + "Origin: http://evil.example\r\n").status, 403)
        self.assertEqual(self.raw("shop", "access", headers=self.cookie + "Origin: http://192.168.77.1\r\n").status, 200)
        # Signed out between two pieces of a request: nothing is saved.
        body = f"shop\nagree\n{self.access()['digest']}\ntoken={SECRET}".encode()
        stream = Stream(self.w)
        head = (f"POST /api/service HTTP/1.1\r\nHost: 192.168.77.1\r\n{self.auth}"
                f"Content-Length: {len(body)}\r\n\r\n").encode()
        self.assertEqual(stream.send(head + body[:-4])[13], 16)
        self.w.request("/api/logout-all", method="POST", headers=self.auth)
        self.assertEqual(stream.response(stream.send(body[-4:])).status, 401)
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
        self.assertEqual([app.get("agreed") for app in self.list()], [None, True, False])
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
            stream = Stream(self.w)
            answer = stream.send(f"POST /api/service HTTP/1.1\r\nHost: 192.168.77.1\r\n{self.auth}"
                                 f"Content-Length: {size}\r\n\r\n".encode())
            if status:
                self.assertEqual(json.loads(stream.response(answer).data)["code"], -6)
            else:
                self.assertEqual(len(answer), 20)
                self.w.tcp(stream.packet(flags=4))

    def test_update(self):
        self.agree("server=home.example.com", "user=ann", f"token={SECRET}")
        before = self.access()["section"]
        self.w.exchange(b"xxx")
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
        self.w.exchange(b"xxx")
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
            self.w.exchange(b"xxx")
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
        self.agree(f"token={SECRET}")
        for name in ("shop.net", "shop.had"):
            answer = self.w.request("/api/file?path=/accounts/" + name, headers=self.auth)
            self.assertNotEqual(answer.status, 200)
        self.w.exchange(b"xxxx")
        for answer in (self.raw("shop", "access"), self.w.request("/api/apps", headers=self.auth)):
            self.assertEqual((answer.status, json.loads(answer.data)), (503, {"error": "card"}))
        self.w.exchange(b"xxxx")
        self.assertEqual(self.access()["stored"], ["token"])


if __name__ == "__main__":
    unittest.main()
