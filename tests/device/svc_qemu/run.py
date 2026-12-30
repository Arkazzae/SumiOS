"""Run the release Weather, News and Nami services and the chat service on
the native image in QEMU, end to end.

Nothing leaves the machine. QEMU's network is a hub with three ports:
the guest's OpenCores MAC, slirp with restrict=on, and a UDP socket on
127.0.0.1 that this script reads. slirp gives the lease and forwards one
TCP port through guestfwd to an HTTPS server here, through a small relay
that guestfwd starts for each connection. Under restrict=on it
drops every other packet, and guestfwd carries only TCP, so DNS and SNTP
reach this script through the hub instead: it answers ARP for a test
address on the guest's subnet and relays the UDP payloads to a resolver
and an SNTP server that it runs on 127.0.0.1. Every frame the guest sends
is checked: none may be addressed to anything but these test addresses.

The resolver knows the NTP pool, which points at the test address, and
the Weather host and three test hosts for News, Nami and chat, which
point at the guestfwd address. The HTTPS server presents a certificate
for all four from a CA made for each build, which only the test image
trusts. It answers each request by its path and keeps every request for
the checks: the Subsonic token must be md5(password + salt).

Mail and FTP talk to scripted IMAP, SMTP and FTP servers (scripted.py)
through guestfwd ports of their own on the same forward address: 993,
465, 21 and the passive data port that EPSV names. FTP's files go to a
FAT card in RAM inside the image.

The stream player plays Nami's chosen track from the HTTPS server, and a
station from a plain ICY server on port 80 of the same address: the
repository's test MP3 (tests/data/mp3/cbr128.mp3) end to end with a title
every 8,000 bytes. The guest hashes the samples that reach its speaker;
build.sh's reference decodes the same stream here to compare. Nothing is
played aloud.

GitHub reaches the same HTTPS server as api.github.com and must send its
token. Docker reaches a daemon on port 2376 of the forward address, by
address, with a certificate from a CA of its own that also signed the
client certificate on the card. The daemon refuses a client without one.

SSH runs against OpenSSH's sshd, started here unprivileged on 127.0.0.1
with the host keys build.sh made (ssh_keys.py), through guestfwd port 22.
An unprivileged sshd logs in only the user who runs it and checks no
password, so the image logs in with an Ed25519 key from its card, listed
in an authorized_keys file in the build directory; the password path is
checked as a refusal. Without sshd the SSH checks are skipped.
"""
import atexit
import collections
import hashlib
import os
import re
import selectors
import shutil
import socket
import ssl
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BUILD = ROOT / "build/svc_qemu"
sys.path.insert(0, str(ROOT / "targets/s3/boot"))
sys.path.insert(0, str(ROOT / "targets/s3"))
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(Path(__file__).resolve().parent))

import scripted  # noqa: E402

GUEST = "10.0.2.15"
RESOLVER = "10.0.2.53"  # answered by this script through the hub
FORWARD = "10.0.2.100"  # guestfwd to the HTTPS server
ROUTER = "10.0.2.2"     # slirp, which forwards nothing under restrict=on
MAC = bytes.fromhex("020000000053")
HOSTS = ["api.open-meteo.com", "news.example.test", "music.example.test", "chat.example.test",
         "mail.example.test", "smtp.example.test", "ftp.example.test", "radio.example.test",
         "api.github.com", "ssh.example.test"]
APP_HOSTS = ["app.example.test", "cdn.example.test"]  # the test app's, on APP_PORT
APP_PORT = 8443
APP_TOKEN = "asker-token-1"
VPN_HOST = "vpn.example.test"  # the WireGuard server, on RESOLVER's address through the hub
NAMES = {"pool.ntp.org": RESOLVER, **{host: FORWARD for host in HOSTS + APP_HOSTS}, VPN_HOST: RESOLVER}
WG_PORT = 51820
NTP_EPOCH = 2208988800

# Open-Meteo's shape. 2.5 checks that lround rounds halves away from zero.
FORECAST = (b'{"latitude":52.23,"longitude":21.01,"generationtime_ms":0.05,"utc_offset_seconds":0,'
            b'"timezone":"GMT","elevation":113.0,"hourly_units":{"time":"unixtime",'
            b'"temperature_2m":"\\u00b0C","precipitation_probability":"%","weather_code":"wmo code"},'
            b'"hourly":{"time":[1766300400,1766304000,1766307600,1766311200,1766314800,1766318400],'
            b'"temperature_2m":[1.4,0.6,-0.5,2.5,-2.4,-3.0],'
            b'"precipitation_probability":[10,20,35,0,5,100],'
            b'"weather_code":[3,61,71,0,2,95]}}')
EXPECTED = [1766300400, 1, 10, 3, 1, 20, 61, -1, 35, 71, 3, 0, 0, -2, 5, 2, -3, 100, 95]
MIRROR = "GET /v1/mirror HTTP/1.1"
PATH = ("/v1/forecast?latitude=52.229&longitude=21.012"
        "&hourly=temperature_2m,precipitation_probability,weather_code"
        "&timeformat=unixtime&forecast_hours=6")

RSS = (b'<?xml version="1.0"?><rss version="2.0"><channel><title>Tech</title>'
       b'<item><title>Chips &amp; boards</title><description><![CDATA[<p>New <b>board</b> out]]>'
       b'</description><pubDate>Mon, 21 Dec 2026 09:41:00 GMT</pubDate></item></channel></rss>')
ATOM = (b'<feed xmlns="http://www.w3.org/2005/Atom"><entry><title>Atom &lt;one&gt;</title>'
        b'<summary>Short</summary><content>Longer text</content>'
        b'<updated>2026-12-21T07:24:00Z</updated></entry></feed>')
NEWS = "Tech|Chips & boards|09:41|New board out/Atom|Atom <one>|07:24|Longer text/"
ALBUMS = (b'{"subsonic-response":{"status":"ok","version":"1.16.1","albumList2":{"album":['
          b'{"id":"al-1","name":"First Light","artist":"Quiet Band","year":2024},'
          b'{"id":"al-2","name":"Second","artist":"Other","songCount":3}]}}}')
ALBUM = (b'{"subsonic-response":{"status":"ok","album":{"id":"al-1","name":"First Light",'
         b'"artist":"Quiet Band","coverArt":"cv-1","song":['
         b'{"id":"tr-1","title":"Dawn","duration":201},{"id":"tr-2","title":"Noon","duration":185}]}}}')
SUBSONIC = ("anna", "sesame")
# The 31x29 JPEG of tests/test_album_jpeg.c: red, green, blue and white quarters.
COVER = bytes([
    255, 216, 255, 224, 0, 16, 74, 70, 73, 70, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 255, 219, 0, 67,
    0, 3, 2, 2, 3, 2, 2, 3, 3, 3, 3, 4, 3, 3, 4, 5, 8, 5, 5, 4, 4, 5, 10, 7,
    7, 6, 8, 12, 10, 12, 12, 11, 10, 11, 11, 13, 14, 18, 16, 13, 14, 17, 14, 11, 11, 16, 22, 16,
    17, 19, 20, 21, 21, 21, 12, 15, 23, 24, 22, 20, 24, 18, 20, 21, 20, 255, 219, 0, 67, 1, 3, 4,
    4, 5, 4, 5, 9, 5, 5, 9, 20, 13, 11, 13, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
    20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20,
    20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 255, 192, 0, 17, 8, 0, 29, 0, 31, 3,
    1, 34, 0, 2, 17, 1, 3, 17, 1, 255, 196, 0, 23, 0, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 8, 9, 10, 255, 196, 0, 20, 16, 1, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 255, 196, 0, 23, 1, 0, 3, 1, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 6, 7, 9, 10, 255, 196, 0, 20, 17, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 255, 221, 0, 4, 0, 2, 255, 218, 0, 12, 3, 1, 0, 2, 17, 3, 17,
    0, 63, 0, 157, 0, 35, 21, 77, 99, 0, 73, 51, 30, 255, 208, 207, 112, 21, 76, 14, 233, 108, 4, 172,
    28, 63, 255, 217])
MP3 = (ROOT / "tests/data/mp3/cbr128.mp3").read_bytes()
METAINT = 8000
TITLE = "Quiet Band - Night Train"
STREAM = "&id=tr-2&format=mp3&maxBitRate=192 HTTP/1.1"
CHAT = (b': keep-alive\n\n'
        b'data: {"choices":[{"index":0,"delta":{"role":"assistant","content":"Hello"}}]}\n\n'
        b'data: {"choices":[{"index":0,"delta":{"content":" there"}}]}\n\n'
        b'data: {"choices":[{"index":0,"delta":{},"finish_reason":"stop"}]}\n\n'
        b'data: [DONE]\n\n')
CHAT_BODY = b'{"model":"demo-1","stream":true,"messages":[{"role":"user","content":"Say hello"}]}'
REPO = "/repos/sumi-test/board/"
ISSUES = (b'[{"number":42,"title":"Crash on boot","user":{"login":"anna"},"comments":2,'
          b'"updated_at":"2026-12-21T09:41:00Z"},{"number":7,"title":"Faster screen","user":{"login":"bo"},'
          b'"pull_request":{"merged_at":null},"updated_at":"2026-12-20T18:05:00Z"}]')
RUNS = (b'{"total_count":1,"workflow_runs":[{"id":9001,"name":"CI","head_branch":"main",'
        b'"conclusion":"failure","updated_at":"2026-12-21T08:05:00Z","actor":{"login":"robot"}}]}')
ISSUE = b'{"number":42,"title":"Crash on boot","comments":2,"body":"Steps:\\r\\n1. Boot"}'
COMMENTS = b'[{"user":{"login":"bo"},"body":"Seen it too"}]'
FILES = (b'[{"filename":"src/boot.c","status":"modified","additions":3,"deletions":1,'
         b'"patch":"@@ -1 +1 @@\\n-old\\n+new"}]')
JOBS = (b'{"total_count":2,"jobs":[{"id":5,"name":"build","conclusion":"success"},'
        b'{"id":6,"name":"test","conclusion":"failure"}]}')
GITHUB = {"list": "sumi-test/board|i|Crash on boot|#42|42|@anna|09:41/"
                  "sumi-test/board|p|Faster screen|#7|7|@bo|18:05/sumi-test/board|x|CI|main|9001|@robot|08:05/",
          "issue": "Steps:/1. Boot//@bo/Seen it too", "diff": "src/boot.c|+3|???1/@@ -1 +1 @@/-old/+new",
          "jobs": "build  success/test  failure/"}
CONTAINER = "4f9a3c2d1e0b8a7f6e5d4c3b2a1908f7e6d5c4b3a291807f6e5d4c3b2a190807"
CONTAINERS = (b'[{"Id":"%s","Names":["/web"],"Image":"nginx:1.27","State":"running","Status":"Up 2 hours"}]'
              % CONTAINER.encode())
LOG_LINES = [b"server up\n", b"warn: slow\n"]
LOGS = b"".join(bytes([1 + i % 2, 0, 0, 0]) + len(line).to_bytes(4, "big") + line
                for i, line in enumerate(LOG_LINES))
RELAY = """import os, socket, sys, threading
s = socket.create_connection(("127.0.0.1", int(sys.argv[1])))
def up():
    while True:
        data = os.read(0, 4096)
        if not data:
            s.shutdown(socket.SHUT_WR)
            return
        s.sendall(data)
threading.Thread(target=up, daemon=True).start()
while True:
    data = s.recv(4096)
    if not data:
        break
    os.write(1, data)
"""


def chunked(body, step=61):
    out = b"".join(b"%x\r\n" % len(body[i:i + step]) + body[i:i + step] + b"\r\n"
                   for i in range(0, len(body), step))
    return out + b"0\r\n\r\n"


def answer(method, path):
    """The reply for one request line, with its expected Host."""
    def ok(kind, body):
        return b"HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %d\r\n\r\n" % (kind, len(body)) + body
    if method == "GET" and path == PATH:
        return "api.open-meteo.com", ok(b"application/json", FORECAST)
    if method == "GET" and path == "/v1/mirror":
        return "api.open-meteo.com", ok(b"application/json", FORECAST)
    if method == "GET" and path == "/rss":
        return "news.example.test", ok(b"application/rss+xml", RSS)
    if method == "GET" and path == "/atom.xml":
        return "news.example.test", ok(b"application/atom+xml", ATOM)
    if method == "GET" and path.startswith("/rest/getAlbumList2.view?"):
        return "music.example.test", ok(b"application/json", ALBUMS)
    if method == "GET" and path.startswith("/rest/getAlbum.view?"):
        return "music.example.test", ok(b"application/json", ALBUM)
    if method == "GET" and path.startswith("/rest/getCoverArt.view?"):
        return "music.example.test", ok(b"image/jpeg", COVER)
    if method == "GET" and path.startswith("/rest/stream.view?"):
        return "music.example.test", ok(b"audio/mpeg", MP3)
    if method == "POST" and path == "/v1/chat":
        return "chat.example.test", (b"HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\n"
                                     b"Transfer-Encoding: chunked\r\n\r\n" + chunked(CHAT))
    github = {"issues?state=open&sort=updated&per_page=20": ISSUES,
              "actions/runs?status=failure&per_page=5": RUNS, "issues/42": ISSUE,
              "issues/42/comments?per_page=10": COMMENTS, "pulls/7/files?per_page=10": FILES,
              "actions/runs/9001/jobs?per_page=20": JOBS}
    if method == "GET" and path.startswith(REPO) and path[len(REPO):] in github:
        return "api.github.com", ok(b"application/json; charset=utf-8", github[path[len(REPO):]])
    return None, b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n"


def docker_answer(method, path):
    """The Docker Engine API's reply for one request line."""
    host = "10.0.2.100:2376"
    if method == "GET" and path == "/containers/json?all=1&limit=28":
        return host, (b"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: %d\r\n\r\n"
                      % len(CONTAINERS) + CONTAINERS)
    if method == "GET" and path == f"/containers/{CONTAINER}/logs?stdout=1&stderr=1&tail=60":
        return host, (b"HTTP/1.1 200 OK\r\nContent-Type: application/vnd.docker.multiplexed-stream\r\n"
                      b"Transfer-Encoding: chunked\r\n\r\n" + chunked(LOGS, 7))
    if method == "POST" and path == f"/containers/{CONTAINER}/restart":
        return host, b"HTTP/1.1 204 No Content\r\n\r\n"
    return None, b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n"


APP_ANSWERS = {
    "GET /me": ("app", b"HTTP/1.1 200 OK\r\nContent-Type: Application/JSON; charset=utf-8\r\n"
                       b"Transfer-Encoding: chunked\r\n\r\n" + chunked(b'{"name":"Anna"}', 4)),
    "PUT /items/1": ("app", b"HTTP/1.1 201 Created\r\nContent-Length: 5\r\n\r\nsaved"),
    "GET /move": ("app", b"HTTP/1.1 302 Found\r\nLocation: https://cdn.example.test:8443/file\r\n"
                         b"Content-Length: 5\r\n\r\nmoved"),
    "GET /file": ("cdn", b"HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 8\r\n\r\nthe file"),
    "GET /missing": ("app", b"HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\nContent-Length: 4\r\n\r\nnone"),
    "GET /slow": ("app", b"HTTP/1.1 200 OK\r\nContent-Length: 100\r\n\r\nhalf"),
}


def app_answer(method, path):
    """The test app's server (app/asks.h) for one request line."""
    name, reply = APP_ANSWERS.get(f"{method} {path}", (None, b"HTTP/1.1 500 Unexpected\r\nContent-Length: 0\r\n\r\n"))
    return name and f"{name}.example.test:{APP_PORT}", reply


def signed(path):
    """The Subsonic token is md5(password + salt), the salt 24 hex digits."""
    query = dict(part.split("=", 1) for part in path.split("?", 1)[1].split("&"))
    user, password = SUBSONIC
    salt = query.get("s", "")
    return (query.get("u") == user and len(salt) == 24 and
            query.get("t") == hashlib.md5((password + salt).encode()).hexdigest() and
            query.get("v") == "1.16.1" and query.get("c") == "SumiOS" and query.get("f") == "json")


def checksum(data):
    if len(data) % 2:
        data += b"\0"
    total = sum(struct.unpack(f"!{len(data) // 2}H", data))
    while total >> 16:
        total = (total & 0xffff) + (total >> 16)
    return ~total & 0xffff


class Udp(threading.Thread):
    """A UDP server on 127.0.0.1 that answers with handle(payload)."""

    def __init__(self, handle):
        super().__init__(daemon=True)
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.socket.bind(("127.0.0.1", 0))
        self.address = self.socket.getsockname()
        self.handle = handle
        self.asked = []
        self.error = None

    def run(self):
        while True:
            data, peer = self.socket.recvfrom(2048)
            try:
                answer = self.handle(self, data)
            except Exception as error:  # Reported by the main thread.
                self.error = error
                continue
            if answer:
                self.socket.sendto(answer, peer)


def resolve(server, query):
    ident, flags, count = struct.unpack("!HHH", query[:6])
    at, labels = 12, []
    while query[at]:
        labels.append(query[at + 1:at + 1 + query[at]].decode("ascii").lower())
        at += 1 + query[at]
    kind, = struct.unpack("!H", query[at + 1:at + 3])
    question = query[12:at + 5]
    name = ".".join(labels)
    server.asked.append(name)
    head = struct.pack("!HHHHHH", ident, 0x8180 | (flags & 0x100), 1, 0, 0, 0)
    if count != 1 or kind != 1 or name not in NAMES:
        return head[:3] + bytes([0x83]) + head[4:] + question
    answer = b"\xc0\x0c" + struct.pack("!HHIH", 1, 1, 300, 4) + socket.inet_aton(NAMES[name])
    return head[:6] + struct.pack("!H", 1) + head[8:] + question + answer


def ntp(server, query):
    if len(query) < 48 or query[0] & 7 != 3:
        return None
    server.asked.append(query[40:48].hex())
    stamp = time.time() + NTP_EPOCH
    seconds, fraction = int(stamp), int((stamp % 1) * 2**32)
    now = struct.pack("!II", seconds, fraction)
    return (bytes([0x24, 2, query[2], 0xec]) + struct.pack("!II", 0x100, 0x100) + b"TEST" +
            now + query[40:48] + now + now)


class Hub(threading.Thread):
    """The third hub port: ARP and UDP for RESOLVER, relayed to 127.0.0.1."""

    def __init__(self, dns, sntp, wg=None):
        super().__init__(daemon=True)
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.socket.bind(("127.0.0.1", 0))
        self.port = self.socket.getsockname()[1]
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        probe.bind(("127.0.0.1", 0))
        self.qemu = probe.getsockname()[1]
        probe.close()
        self.relay = {53: dns.address, 123: sntp.address}
        # WireGuard needs both directions at any time: one socket to the
        # server, read by its own thread.
        self.wg = wg
        self.wg_socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.wg_socket.bind(("127.0.0.1", 0))
        self.wg_port = None
        self.wg_frames = 0
        self.guest_mac = None
        self.destinations = set()
        self.relayed = 0
        self.error = None
        self.seen = collections.deque(maxlen=120)

    def send(self, frame):
        self.note("to guest", frame)
        self.socket.sendto(frame, ("127.0.0.1", self.qemu))

    def note(self, way, frame):
        """One line on a frame, for a run that fails. Every port of the hub
        gets the TCP frames too, both ways."""
        line = f"{time.monotonic():.3f} {way} {len(frame)}"
        if frame[12:14] == b"\x08\x06":
            line += f" arp {frame[21]} {socket.inet_ntoa(frame[28:32])} {socket.inet_ntoa(frame[38:42])}"
        elif frame[12:14] == b"\x08\x00" and len(frame) >= 42:
            at = 14 + (frame[14] & 15) * 4
            sport, dport = struct.unpack("!HH", frame[at:at + 4])
            line += (f" ip {frame[23]} {socket.inet_ntoa(frame[26:30])}:{sport} "
                     f"{socket.inet_ntoa(frame[30:34])}:{dport}")
            if frame[23] == 6 and len(frame) >= at + 16:
                seq, ack, _, flags, window = struct.unpack("!IIBBH", frame[at + 4:at + 16])
                line += f" flags {flags:02x} seq {seq} ack {ack} window {window}"
        self.seen.append(line)

    def arp(self, frame):
        op, = struct.unpack("!H", frame[20:22])
        if op == 1 and frame[38:42] == socket.inet_aton(RESOLVER):
            reply = (frame[6:12] + MAC + b"\x08\x06" + frame[14:20] + b"\x00\x02" + MAC +
                     frame[38:42] + frame[22:28] + frame[28:32])
            self.send(reply)

    def deliver(self, mac, source, destination, sport, dport, answer):
        udp = struct.pack("!HHHH", sport, dport, 8 + len(answer), 0) + answer
        pseudo = source + destination + struct.pack("!BBH", 0, 17, len(udp))
        udp = udp[:6] + struct.pack("!H", checksum(pseudo + udp) or 0xffff) + udp[8:]
        ip = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(udp), 0, 0x4000, 64, 17, 0,
                         source, destination)
        ip = ip[:10] + struct.pack("!H", checksum(ip)) + ip[12:]
        self.send(mac + MAC + b"\x08\x00" + ip + udp)

    def wg_back(self):
        while True:
            data, _ = self.wg_socket.recvfrom(2048)
            if self.guest_mac and self.wg_port:
                self.deliver(self.guest_mac, socket.inet_aton(RESOLVER), socket.inet_aton(GUEST),
                             WG_PORT, self.wg_port, data)

    def udp(self, frame, header):
        source, destination = frame[26:30], frame[30:34]
        sport, dport, length = struct.unpack("!HHH", frame[14 + header:20 + header])
        payload = frame[22 + header:14 + header + length]
        if destination == socket.inet_aton(RESOLVER) and dport == WG_PORT and self.wg:
            self.wg_port = sport
            self.wg_frames += 1
            self.wg_socket.sendto(payload, self.wg)
            return
        target = self.relay.get(dport)
        if destination != socket.inet_aton(RESOLVER) or not target:
            return
        relay = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        relay.settimeout(2)
        relay.sendto(payload, target)
        try:
            answer = relay.recv(2048)
        except socket.timeout:
            return  # NXDOMAIN or a refused query still answers. Silence is the guest's to retry.
        finally:
            relay.close()
        self.relayed += 1
        udp = struct.pack("!HHHH", dport, sport, 8 + len(answer), 0) + answer
        pseudo = destination + source + struct.pack("!BBH", 0, 17, len(udp))
        udp = udp[:6] + struct.pack("!H", checksum(pseudo + udp) or 0xffff) + udp[8:]
        ip = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(udp), 0, 0x4000, 64, 17, 0,
                         destination, source)
        ip = ip[:10] + struct.pack("!H", checksum(ip)) + ip[12:]
        self.send(frame[6:12] + MAC + b"\x08\x00" + ip + udp)

    def run(self):
        threading.Thread(target=self.wg_back, daemon=True).start()
        while True:
            frame, _ = self.socket.recvfrom(2048)
            try:
                self.note("from hub", frame)
                kind, = struct.unpack("!H", frame[12:14])
                if kind == 0x806:
                    if frame[28:32] == socket.inet_aton(GUEST):
                        self.guest_mac = frame[6:12]
                    self.arp(frame)
                elif kind == 0x800:
                    source = socket.inet_ntoa(frame[26:30])
                    if source in (GUEST, "0.0.0.0"):
                        self.guest_mac = frame[6:12]
                        self.destinations.add(socket.inet_ntoa(frame[30:34]))
                    if frame[23] == 17:
                        self.udp(frame, (frame[14] & 15) * 4)
            except Exception as error:  # Reported by the main thread.
                self.error = error


class Https(threading.Thread):
    """HTTPS for every connection the guest opens through guestfwd."""

    answer = staticmethod(answer)

    def __init__(self, work):
        super().__init__(daemon=True)
        chain = Path(work) / "chain.pem"
        chain.write_bytes((BUILD / "leaf.pem").read_bytes() + (BUILD / "ca.pem").read_bytes())
        self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.context.load_cert_chain(chain, BUILD / "leaf.key")
        # The same version on every host: the system Python on macOS has
        # no TLS 1.3. ip_qemu and test_svc cover TLS 1.3.
        self.context.maximum_version = ssl.TLSVersion.TLSv1_2
        self.server = socket.socket()
        self.server.bind(("127.0.0.1", 0))
        self.server.listen(4)
        self.port = self.server.getsockname()[1]
        self.exchanges = []
        self.version = None
        self.error = None

    def run(self):
        try:
            self.server.settimeout(120)
            while True:
                conn, _ = self.server.accept()
                exchange = {"request": b"", "body": b"", "notified": False, "host": None}
                self.exchanges.append(exchange)
                threading.Thread(target=self.serve, args=(conn, exchange), daemon=True).start()
        except socket.timeout:
            pass
        except Exception as error:  # Reported by the main thread.
            self.error = error

    def serve(self, conn, exchange):
        try:
            conn.settimeout(120)
            tls = self.context.wrap_socket(conn, server_side=True)
            self.version = f"{tls.version()} {tls.cipher()[0]}"
            data = b""
            while b"\r\n\r\n" not in data:
                chunk = tls.recv(4096)
                if not chunk:
                    raise EOFError("request ended early")
                data += chunk
            head, body = data.split(b"\r\n\r\n", 1)
            length = re.search(rb"\r\nContent-Length: (\d+)\r\n", head + b"\r\n")
            while length and len(body) < int(length[1]):
                chunk = tls.recv(4096)
                if not chunk:
                    raise EOFError("body ended early")
                body += chunk
            exchange["request"], exchange["body"] = head + b"\r\n\r\n", body
            method, path = head.decode("ascii", "replace").split(" ")[:2]
            exchange["host"], reply = self.answer(method, path)
            exchange["peer"] = dict(x[0] for x in (tls.getpeercert() or {}).get("subject", ()))
            tls.sendall(reply)
            # The client ends with close_notify before its FIN.
            tls.settimeout(30)
            try:
                exchange["notified"] = tls.recv(1) == b""
            except (ssl.SSLError, ConnectionResetError):
                exchange["notified"] = False
            conn.close()
        except Exception as error:  # Reported by the main thread.
            self.error = error


class Radio(threading.Thread):
    """A plain ICY station: the test MP3 end to end, a title block after
    every METAINT bytes, as fast as the guest reads."""

    def __init__(self):
        super().__init__(daemon=True)
        self.server = socket.socket()
        self.server.bind(("127.0.0.1", 0))
        self.server.listen(4)
        self.port = self.server.getsockname()[1]
        self.requests = []
        self.error = None

    def run(self):
        try:
            self.server.settimeout(120)
            while True:
                conn, _ = self.server.accept()
                threading.Thread(target=self.serve, args=(conn,), daemon=True).start()
        except (socket.timeout, OSError):
            pass

    def serve(self, conn):
        try:
            conn.settimeout(60)
            data = b""
            while b"\r\n\r\n" not in data:
                chunk = conn.recv(4096)
                if not chunk:
                    return
                data += chunk
            self.requests.append(data.split(b"\r\n\r\n", 1)[0].decode("ascii", "replace"))
            conn.sendall(b"ICY 200 OK\r\nicy-name: Test Radio\r\nicy-metaint: %d\r\n"
                         b"Content-Type: audio/mpeg\r\n\r\n" % METAINT)
            text = f"StreamTitle='{TITLE}';".encode()
            block = bytes([(len(text) + 15) // 16]) + text.ljust((len(text) + 15) // 16 * 16, b"\0")
            at = 0
            while True:
                piece = b""
                while len(piece) < METAINT:
                    take = min(METAINT - len(piece), len(MP3) - at)
                    piece += MP3[at:at + take]
                    at = (at + take) % len(MP3)
                conn.sendall(piece + block)
        except (BrokenPipeError, ConnectionResetError, socket.timeout):
            pass
        except Exception as error:  # Reported by the main thread.
            self.error = error
        finally:
            conn.close()


class AppServer(Https):
    """What the test app asks through os_http."""

    answer = staticmethod(app_answer)


class Docker(Https):
    """The Docker daemon: a certificate from its own CA, and only clients
    with a certificate from that CA, as dockerd --tlsverify."""

    answer = staticmethod(docker_answer)

    def __init__(self, work):
        super().__init__(work)
        self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.context.load_cert_chain(BUILD / "docker-leaf.pem", BUILD / "docker-leaf.key")
        self.context.maximum_version = ssl.TLSVersion.TLSv1_2
        self.context.verify_mode = ssl.CERT_REQUIRED
        self.context.load_verify_locations(BUILD / "docker-ca.pem")


def check_github(lines, exchanges):
    """The four GitHub jobs: their answers, requests and token."""
    want = [f"GET {REPO}issues?state=open&sort=updated&per_page=20", f"GET {REPO}actions/runs?status=failure&per_page=5",
            f"GET {REPO}issues/42", f"GET {REPO}issues/42/comments?per_page=10", f"GET {REPO}pulls/7/files?per_page=10",
            f"GET {REPO}actions/runs/9001/jobs?per_page=20"]
    got = [e["request"].split(b"\r\n", 1)[0].decode("ascii", "replace") for e in exchanges]
    if got != [f"{w} HTTP/1.1" for w in want]:
        raise RuntimeError(f"Unexpected GitHub requests {got}")
    for e in exchanges:
        head = e["request"].decode("ascii", "replace")
        if "\r\nAuthorization: Bearer test-token-1\r\n" not in head or "\r\nUser-Agent: SumiOS\r\n" not in head:
            raise RuntimeError(f"Unexpected GitHub request {head!r}")
    peaks = []
    for line, name in zip(lines, ("list", "issue", "diff", "jobs")):
        parts = line.split(" ", 4)
        if int(parts[2]) <= 0 or parts[4] != GITHUB[name]:
            raise RuntimeError(f"Unexpected GitHub {name}: {line}")
        peaks.append(f"{name} {parts[3]}")
    return ", ".join(peaks)


def check_docker(lines, daemon):
    """The three Docker jobs, each over mutual TLS with the card's client."""
    want = ["GET /containers/json?all=1&limit=28", f"GET /containers/{CONTAINER}/logs?stdout=1&stderr=1&tail=60",
            f"POST /containers/{CONTAINER}/restart"]
    got = [e["request"].split(b"\r\n", 1)[0].decode("ascii", "replace") for e in daemon.exchanges]
    if got != [f"{w} HTTP/1.1" for w in want]:
        raise RuntimeError(f"Unexpected Docker requests {got}")
    for e in daemon.exchanges:
        head = e["request"].decode("ascii", "replace")
        if (e["peer"].get("commonName") != "sumi docker client" or not e["notified"] or
                f"\r\nHost: {e['host']}\r\n" not in head or "Authorization" in head):
            raise RuntimeError(f"Unexpected Docker exchange {head!r} {e['peer']}")
    if "\r\nContent-Length: 0\r\n" not in daemon.exchanges[2]["request"].decode("ascii"):
        raise RuntimeError("The restart was not an empty POST")
    listed, logs, restart = (line.split(" ", 4) for line in lines)
    if listed[4] != f"{CONTAINER}|web|running|nginx:1.27/" or logs[4] != "server up/warn: slow/" or restart[2] != "0":
        raise RuntimeError(f"Unexpected Docker answers {lines}")
    return f"list {listed[3]}, logs {logs[3]}, restart {restart[3]}"


def expect(process, markers, timeout):
    trace = bytearray()
    found, times = [], []
    with selectors.DefaultSelector() as selector:
        selector.register(process.stdout, selectors.EVENT_READ)
        deadline = time.monotonic() + timeout
        while len(found) < len(markers):
            if time.monotonic() > deadline or not selector.select(max(0, deadline - time.monotonic())):
                raise RuntimeError(f"Timeout after {found}: {bytes(trace[-800:])!r}")
            chunk = os.read(process.stdout.fileno(), 4096)
            if not chunk:
                raise RuntimeError(f"QEMU exited: {bytes(trace[-800:])!r}")
            trace += chunk
            lines = [l.strip() for l in trace.decode("ascii", "replace").split("\n")[:-1]]
            events = [l for l in lines if l.startswith(("@", "!"))]
            for line in events[len(found):]:
                if line.startswith("!") or not line.startswith(markers[len(found)]):
                    raise RuntimeError(f"Expected {markers[len(found)]} after {found}, got {line}: {bytes(trace[-600:])!r}")
                found.append(line)
                times.append(time.monotonic())
                deadline = time.monotonic() + timeout
    return found, times


def fields(line, count):
    """The marker, guest ms, result and peak, then the rest."""
    parts = line.split(" ", count)
    return parts + [""] * (count + 1 - len(parts))


def check_mail(lines, imap, smtp):
    listed, read, star, send = (fields(line, 4) for line in lines)
    if listed[2] != str(len(scripted.MAIL_LIST)) or listed[4] != scripted.MAIL_LIST:
        raise RuntimeError(f"Unexpected mail list {lines[0]}")
    if read[4] != scripted.MAIL_TEXT:
        raise RuntimeError(f"Unexpected message {lines[1]}")
    if star[2] != "0" or send[2] != "0":
        raise RuntimeError(f"Unexpected star or send {lines[2]} {lines[3]}")
    login = f'A LOGIN "{scripted.MAIL_USER}" "{scripted.MAIL_PASSWORD}"'
    want = [login, "A SELECT INBOX",
            "A FETCH 1:* (UID FLAGS BODY.PEEK[HEADER.FIELDS (FROM REPLY-TO SUBJECT DATE)])",
            login, "A SELECT INBOX", "A UID FETCH 42 (UID BODY[]<0.12288>)",
            login, "A SELECT INBOX", "A UID STORE 42 +FLAGS.SILENT (\\Flagged)",
            login, "A SELECT INBOX", "A UID FETCH 43 (UID BODY.PEEK[HEADER.FIELDS (MESSAGE-ID)])"]
    if imap.log != want or imap.notified != [True] * 4:
        raise RuntimeError(f"Unexpected IMAP exchange {imap.log} {imap.notified}")
    if (f"auth {scripted.MAIL_USER} {scripted.MAIL_PASSWORD}" not in smtp.log or
            "MAIL FROM:<reader@example.test>" not in smtp.log or "RCPT TO:<friend@example.test>" not in smtp.log or
            smtp.data[:3] != ["From: reader@example.test", "To: friend@example.test",
                              f"In-Reply-To: {scripted.MESSAGE_ID}"] or
            "Subject: =?UTF-8?B?UmU6IFBsYW4=?=" not in smtp.data or smtp.body() != scripted.REPLY or
            smtp.notified != [True]):
        raise RuntimeError(f"Unexpected SMTP exchange {smtp.log} {smtp.data}")
    return ", ".join(f"{name} {line[3]}" for name, line in zip(("list", "read", "star", "send"),
                                                              (listed, read, star, send)))


def check_ftp(lines, ftp):
    listed, got, put, cut = fields(lines[0], 4), *(line.split() for line in lines[1:])
    if listed[4] != scripted.FTP_LIST:
        raise RuntimeError(f"Unexpected FTP list {lines[0]}")
    # The size, the date from the guest's clock (UTC, two-second steps) and the bytes.
    if (got[2] != "0" or got[4] != "6000" or abs(int(got[5]) - time.time()) > 120 or int(got[5]) % 2 or
            int(got[6], 16) != scripted.fnv(scripted.REPORT)):
        raise RuntimeError(f"Unexpected FTP get {lines[1]}")
    up = bytes((i * 13 + 5) & 255 for i in range(3000))
    if put[2] != "0" or int(put[4], 16) != scripted.fnv(up) or ftp.files.get("up.bin") != up or ftp.stored:
        raise RuntimeError(f"Unexpected FTP put {lines[2]} {sorted(ftp.files)}")
    if cut[2] != "-5" or cut[4:] != ["1", "0"]:
        raise RuntimeError(f"Unexpected cut transfer {lines[3]}")
    stor = [line for line in ftp.log if line.startswith("STOR ")]
    if (len(stor) != 1 or not re.fullmatch(r"STOR \.sumi-[0-9a-f]{8}\.part", stor[0]) or
            f"RNFR {stor[0][5:]}" not in ftp.log or "RNTO up.bin" not in ftp.log):
        raise RuntimeError(f"Unexpected FTP upload {ftp.log}")
    if ftp.log.count("AUTH TLS") != 4 or ftp.log.count(f"PASS {scripted.FTP_PASSWORD}") != 4:
        raise RuntimeError(f"Unexpected FTP logins {ftp.log}")
    if ftp.notified != [True] * 4 or ftp.data_notified != [True] * 3:
        raise RuntimeError(f"The guest did not end FTP with close_notify {ftp.notified} {ftp.data_notified}")
    return ", ".join(f"{name} {line[3]}" for name, line in zip(("list", "get", "put", "cut"),
                                                              (listed, got, put, cut)))


SSH_MARKERS = ["@svc-ssh-exec", "@svc-ssh-limit", "@svc-ssh-status", "@svc-ssh-pin", "@svc-ssh-password"]


class Sshd:
    """sshd on a free port of 127.0.0.1, from its own config in the build."""

    def __init__(self, work):
        self.binary = os.environ.get("SSHD", "/usr/sbin/sshd")
        keys = BUILD / "ssh"
        self.ready = os.access(self.binary, os.X_OK) and (keys / "authorized_keys").exists()
        self.process = None
        self.log = Path(work) / "sshd.log"
        if not self.ready:
            return
        with socket.socket() as s:
            s.bind(("127.0.0.1", 0))
            self.port = s.getsockname()[1]
        config = Path(work) / "sshd_config"
        config.write_text("".join(f"HostKey {keys / kind}\n" for kind in ("ed25519", "ecdsa", "rsa")) +
                          f"Port {self.port}\nListenAddress 127.0.0.1\nPidFile {work}/sshd.pid\n"
                          f"AuthorizedKeysFile {keys}/authorized_keys\nStrictModes no\nUsePAM no\n"
                          "PasswordAuthentication yes\nKbdInteractiveAuthentication no\n"
                          "PermitUserRC no\nPermitUserEnvironment no\nPermitTTY no\n"
                          "AllowAgentForwarding no\nAllowTcpForwarding no\nX11Forwarding no\n")
        self.process = subprocess.Popen([self.binary, "-f", str(config), "-D", "-e"],
                                        stdout=open(self.log, "w"), stderr=subprocess.STDOUT)
        for _ in range(100):
            try:
                socket.create_connection(("127.0.0.1", self.port), timeout=0.2).close()
                return
            except OSError:
                time.sleep(0.05)
        raise RuntimeError("sshd did not start")

    def stop(self):
        if self.process:
            self.process.terminate()
            self.process.wait(timeout=10)


def check_ssh(lines, sshd):
    """The output's FNV-1a hash, the release's results, and in sshd's log
    one key login per successful job, one failed password and no login
    attempt for the wrong pin."""
    if not sshd.ready:
        return "skipped: no sshd"
    fields = [line.split(" ", 5) for line in lines]
    want = [("0", len(b"hello\nthere\n"), b"hello\nthere\n"), ("0", 4096, b"x" * 4096),
            ("0", None, None), ("-4", None, None), ("-4", None, None)]
    for f, (status, size, body) in zip(fields, want):
        result = f[2]
        if status == "0" and (int(result) <= 0 or (size and int(result) != size) or
                              (body and int(f[4], 16) != scripted.fnv(body))):
            raise RuntimeError(f"Unexpected SSH answer {' '.join(f)}")
        if status != "0" and result != status:
            raise RuntimeError(f"Unexpected SSH refusal {' '.join(f)}")
    status = fields[2][5] if len(fields[2]) > 5 else ""
    if sorted(status.strip("/").split("/")) != ["err", "out"]:
        raise RuntimeError(f"Unexpected output of a failing command {lines[2]}")
    log = sshd.log.read_text()
    if log.count("Accepted publickey") != 3 or log.count("Failed password") != 1:
        raise RuntimeError(f"Unexpected sshd log {log}")
    return ", ".join(f"{name} {f[3]}" for name, f in zip(("exec", "limit", "status", "pin", "password"), fields))


class WgServer:
    """The build's WireGuard server (wg_peer serve) on a port of 127.0.0.1."""

    def __init__(self):
        binary = BUILD / "wg_peer"
        self.ready = binary.exists() and (BUILD / "wg_peer.txt").exists()
        self.lines = []
        self.address = None
        if not self.ready:
            return
        self.process = subprocess.Popen([binary, "serve", BUILD], stdout=subprocess.PIPE,
                                        stderr=subprocess.DEVNULL, text=True)
        atexit.register(self.stop)
        first = self.process.stdout.readline().split()
        self.address = ("127.0.0.1", int(first[1]))
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for line in self.process.stdout:
            self.lines.append(line.strip())

    def stop(self):
        if self.ready and self.process.poll() is None:
            self.process.terminate()
            self.process.wait(timeout=5)


VPN_MARKERS = ["@svc-vpn-none", "@svc-vpn-up", "@svc-vpn-udp", "@svc-vpn-off"]
VPN_TEXT = b"through the tunnel and back"


def check_vpn(lines, server, hub):
    """As the app sees it: OpenVPN and WireGuard with no profile (state 11),
    then CONNECTED (4) with 10.9.0.2, one peer, mode WireGuard; UDP echoed
    through the tunnel from 10.9.0.1; the server's view: a handshake, the
    keepalive that confirms it, the echo and its ping answered; then OFF."""
    none = lines[0].split()
    if none[1:] != ["11", "11"]:
        raise RuntimeError(f"Unexpected VPN states with no profile {lines[0]}")
    up = lines[1].split()
    if up[2:] != ["4", "10.9.0.2", "1", "1"]:
        raise RuntimeError(f"Unexpected VPN status {lines[1]}")
    udp = lines[2].split()
    if udp[2] != str(len(VPN_TEXT)) or udp[4] != "0a090001" or udp[5] != "1":
        raise RuntimeError(f"Unexpected UDP through the tunnel {lines[2]}")
    off = lines[3].split()
    if off[1:] != ["4", "1", "1"]:
        raise RuntimeError(f"Unexpected VPN close {lines[3]}")
    seen = server.lines
    for want in ("handshake", "keepalive", f"udp {len(VPN_TEXT)}", "ping-reply"):
        if want not in seen:
            raise RuntimeError(f"The WireGuard server did not see {want}: {seen}")
    bad = [line for line in seen if line.split()[0] in ("refused", "bad-data", "bad-ip", "other",
                                                         "other-data", "unknown", "cookie")]
    if bad or seen.count("handshake") != 1:
        raise RuntimeError(f"Unexpected WireGuard traffic {seen}")
    return f"up in {up[1]} guest ms, echo in {udp[1]} ms, {hub.wg_frames} datagrams to the server"


HTTP_MARKERS = ["@svc-http-rules", "@svc-http-get", "@svc-http-put", "@svc-http-move", "@svc-http-missing",
                "@svc-http-cancel"]


def check_http(lines, server):
    """os_http for the test app: what the guest said, and what the server
    saw, in order. Nothing came for the refused requests, and the account's
    header went to its own host only."""
    if lines[0].split() != ["@svc-http-rules", "-4", "0", "-4", "0", "anna"]:
        raise RuntimeError(f"Unexpected os_http refusals {lines[0]}")
    want = [("15", "200", "application/json", '{"name":"Anna"}'), ("5", "201", "-", "saved"),
            ("8", "200", "text/plain", "the file"), ("4", "404", "text/plain", "none")]
    peaks = []
    for line, answer in zip(lines[1:5], want):
        parts = fields(line, 6)
        if (parts[2], *parts[4:]) != answer:
            raise RuntimeError(f"Unexpected os_http answer {line}")
        peaks.append(f"{parts[0][len('@svc-http-'):]} {parts[3]}")
    cancel = lines[5].split()
    if cancel[2:] != ["-5", "-1", "-5", "1", "-4"]:
        raise RuntimeError(f"Unexpected os_http cancel {lines[5]}")
    asked = [e["request"].split(b" HTTP/1.1\r\n", 1)[0].decode("ascii", "replace") for e in server.exchanges]
    if asked != ["GET /me", "PUT /items/1", "GET /move", "GET /file", "GET /missing", "GET /slow"]:
        raise RuntimeError(f"Unexpected os_http requests {asked}")
    for e, request in zip(server.exchanges, asked):
        head = e["request"].decode("ascii", "replace")
        auth = re.findall(r"\r\nAuthorization: ([^\r]*)", head, re.IGNORECASE)
        expected = [] if request in ("GET /file", "GET /missing") else [f"Bearer {APP_TOKEN}"]
        if auth != expected or f"\r\nHost: {e['host']}\r\n" not in head or APP_TOKEN in head.split("\r\n")[0]:
            raise RuntimeError(f"Unexpected os_http request {head!r}")
        if not e["notified"] and request != "GET /slow":
            raise RuntimeError(f"The guest did not end TLS with close_notify after {request}")
    first, second = (server.exchanges[i] for i in (0, 1))
    if b"\r\nAccept: application/json\r\n" not in first["request"]:
        raise RuntimeError(f"The app's header is missing in {first['request']!r}")
    if second["body"] != b"two\nlines" or b"\r\nContent-Type: text/plain\r\n" not in second["request"]:
        raise RuntimeError(f"Unexpected os_http body {second['request']!r} {second['body']!r}")
    return f"fiber peaks {', '.join(peaks)}, dropped in {cancel[1]} guest ms"


def main():
    qemu = shutil.which(os.environ.get("QEMU_XTENSA", "qemu-system-xtensa"))
    if not qemu:
        print("skip  QEMU service test: set QEMU_XTENSA to Espressif qemu-system-xtensa")
        return
    if not (BUILD / "primary.bin").exists():
        print("skip  QEMU service test: build.sh made no image")
        return
    from disk import programs, compose, LAYOUT
    timeout = int(os.environ.get("S3_QEMU_TIMEOUT", "60"))
    dns, sntp = Udp(resolve), Udp(ntp)
    dns.start()
    sntp.start()
    wg = WgServer()
    hub = Hub(dns, sntp, wg.address)
    hub.start()
    with tempfile.TemporaryDirectory(prefix="sumi-svc-") as work:
        https, daemon, apps_server = Https(work), Docker(work), AppServer(work)
        https.start()
        apps_server.start()
        daemon.start()
        imap, smtp, ftp = (kind(https.context) for kind in (scripted.Imap, scripted.Smtp, scripted.Ftp))
        for server in (imap, smtp, ftp):
            server.start()
        radio = Radio()
        radio.start()
        relay = Path(work) / "relay.py"
        relay.write_text(RELAY)
        disk = Path(work) / "svc.raw"
        disk.write_bytes(compose(LAYOUT, *programs(BUILD)))
        sshd = Sshd(work)
        ports = {443: https.port, 993: imap.port, 465: smtp.port, 21: ftp.port, scripted.DATA_PORT: ftp.data_port,
                 80: radio.port, 2376: daemon.port, APP_PORT: apps_server.port}
        if sshd.ready:
            ports[22] = sshd.port
        else:
            with socket.socket() as closed:
                closed.bind(("127.0.0.1", 0))
                ports[22] = closed.getsockname()[1]
        forwards = ",".join(f"guestfwd=tcp:{FORWARD}:{guest}-cmd:{sys.executable} -I {relay} {host}"
                            for guest, host in ports.items())
        net = ["-net", "nic,model=open_eth",
               "-net", f"user,restrict=on,{forwards}",
               "-net", f"socket,udp=127.0.0.1:{hub.port},localaddr=127.0.0.1:{hub.qemu}"]
        # S3_QEMU_ICOUNT=n counts guest time by instructions, 2^n ns each,
        # so the radio stage's cycle shares follow the code, not the host.
        shift = os.environ.get("S3_QEMU_ICOUNT")
        icount = ["-icount", f"shift={int(shift)},sleep=on"] if shift else []
        args = [os.path.abspath(qemu), "-machine", "esp32s3", "-nographic", "-monitor", "none",
                "-serial", "stdio", "-no-reboot", *icount, *net,
                "-drive", f"file={disk.name},if=mtd,format=raw,snapshot=on"]
        started = time.monotonic()
        with subprocess.Popen(args, cwd=work, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as p:
            try:
                found, times = expect(p, ["@svc-start", "@svc-offline", "@svc-lease", "@svc-time",
                                          "@svc-weather", "@svc-peak", "@svc-queue", "@svc-news",
                                          "@svc-albums", "@svc-cover", "@svc-play", "@svc-nami-stream",
                                          "@svc-chat", "@svc-mail-list", "@svc-mail-read", "@svc-mail-star",
                                          "@svc-mail-send", "@svc-ftp-list", "@svc-ftp-get",
                                          "@svc-ftp-put", "@svc-ftp-cut", "@svc-radio", "@svc-github-list",
                                          "@svc-github-issue", "@svc-github-diff", "@svc-github-jobs",
                                          "@svc-docker-list", "@svc-docker-logs", "@svc-docker-restart", *SSH_MARKERS,
                                          *VPN_MARKERS, *HTTP_MARKERS, "@svc-apps", "@svc-done"], timeout)
            except RuntimeError:
                print(f"The network at {time.monotonic():.3f}: hub {hub.error!r}, dns {dns.error!r} "
                      f"alive {dns.is_alive()} asked {dns.asked}, https {https.error!r}, "
                      f"docker {daemon.error!r}, last frames:", *list(hub.seen), sep="\n  ")
                raise
            finally:
                p.terminate()
                try:
                    p.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    p.kill()
        https.server.close()
        daemon.server.close()
        apps_server.server.close()
        for server in (imap, smtp, ftp, radio):
            server.server.close()
        sshd.stop()
        wg.stop()
        ssh_peaks = check_ssh(found[29:34], sshd)
        vpn_said = check_vpn(found[34:38], wg, hub)
        http_said = check_http(found[38:44], apps_server)
    for part in (https, daemon, apps_server, imap, smtp, ftp, radio, hub, dns, sntp):
        if part.error:
            raise part.error
    lease = found[2].split()
    if lease[1:] != ["0a00020f", "ffffff00", "00000000", "00000000", "0a000202"]:
        raise RuntimeError(f"Unexpected lease {found[2]}: slirp must offer no router or DNS")
    utc = int(found[3].split()[1])
    # Counted guest time falls behind the host's. Compare with the host's
    # clock when the line came, not at the end of a long run.
    then = time.time() - (time.monotonic() - times[3])
    if abs(utc - then) > 30 and not os.environ.get("S3_QEMU_ICOUNT"):
        raise RuntimeError(f"The guest's clock is {utc}, the host's {then:.0f}")
    weather = found[4].split()
    values = [int(v) for v in weather[2:-1]]
    if values != EXPECTED or weather[-1] != "Warsaw":
        raise RuntimeError(f"Unexpected forecast {found[4]}")
    def first(e):
        return e["request"].split(b"\r\n", 1)[0].decode("ascii", "replace")
    # Nami's track: once, or again if it played out before the stop.
    streams = [e for e in https.exchanges if " /rest/stream.view?" in first(e)]
    exchanges = [e for e in https.exchanges if e not in streams]
    lines = [first(e) for e in exchanges]
    if len(exchanges) != 16 or not 1 <= len(streams) <= 2:
        raise RuntimeError(f"Unexpected requests {lines} {[first(e) for e in streams]}")
    for e in streams:
        line = first(e)
        if (not line.endswith(STREAM) or not signed(line.split(" ")[1]) or not e["notified"] or
                "\r\nHost: music.example.test\r\n" not in e["request"].decode("ascii", "replace")):
            raise RuntimeError(f"Unexpected track request {e['request']!r} {e['notified']}")
    for e, line in zip(exchanges, lines):
        head = e["request"].decode("ascii", "replace")
        if not e["host"] or f"\r\nHost: {e['host']}\r\n" not in head:
            raise RuntimeError(f"Unexpected request {head!r}")
        if not e["notified"]:
            raise RuntimeError(f"The guest did not end TLS with close_notify after {line}")
        if "/rest/" in line and not signed(line.split(" ")[1]):
            raise RuntimeError(f"Bad Subsonic signature in {line}")
    github_peaks = check_github(found[22:26], exchanges[10:])
    docker_peaks = check_docker(found[26:29], daemon)
    # Weather and the mirror ran at once, so their order is the server's.
    if lines[0] != f"GET {PATH} HTTP/1.1" or sorted(lines[1:3]) != sorted([lines[0], MIRROR]):
        raise RuntimeError(f"Unexpected requests {lines}")
    lines = [lines[0], *lines[3:]]
    want = [f"GET {PATH}", "GET /rss", "GET /atom.xml", "GET /rest/getAlbumList2.view?",
            "GET /rest/getAlbum.view?", "GET /rest/getCoverArt.view?", "GET /rest/getAlbum.view?",
            "POST /v1/chat"]
    if not all(line.startswith(w) for line, w in zip(lines, want)):
        raise RuntimeError(f"Unexpected requests {lines}")
    if (not lines[3].endswith("&type=newest&size=20&offset=0 HTTP/1.1") or
            not lines[4].endswith("&id=al-1 HTTP/1.1") or not lines[5].endswith("&id=cv-1&size=96 HTTP/1.1")):
        raise RuntimeError(f"Unexpected Subsonic requests {lines[3:7]}")
    chat = exchanges[9]
    head = chat["request"].decode("ascii", "replace")
    if ("\r\nContent-Type: application/json\r\n" not in head or
            "\r\nAuthorization: Bearer test-key\r\n" not in head or chat["body"] != CHAT_BODY):
        raise RuntimeError(f"Unexpected chat request {head!r} {chat['body']!r}")
    news = found[7].split(" ", 4)
    if news[2] != str(len(NEWS)) or news[4] != NEWS:
        raise RuntimeError(f"Unexpected feeds {found[7]}")
    albums = found[8].split(" ", 4)
    if albums[4] != "al-1|First Light|Quiet Band|2024/al-2|Second|Other|/":
        raise RuntimeError(f"Unexpected albums {found[8]}")
    cover = found[9].split()
    # Then the same cover in the page Nami leaves: no room, a clean failure.
    if cover[2] != "18432" or cover[4:] != ["0000f800", "000007e0", "0000001f", "0000ffff", "-5"]:
        raise RuntimeError(f"Unexpected cover {found[9]}")
    play = found[10].split()
    if play[2] != "0" or play[4:] != ["2", "1", "Noon", "nami"]:
        raise RuntimeError(f"Unexpected play list {found[10]}")
    # Playing (2) track 1 from the compact ring of 16 KiB on Nami's page.
    nami = found[11].split()
    if nami[2:5] != ["2", "1", "16384"] or int(nami[6]) * 3 // 2 > 10240:
        raise RuntimeError(f"Unexpected Nami stream {found[11]}")
    chat_line = found[12].split(" ", 4)
    if chat_line[2] != "2" or chat_line[4] != "Hello there":
        raise RuntimeError(f"Unexpected chat answer {found[12]}")
    mail_peaks, ftp_peaks = check_mail(found[13:17], imap, smtp), check_ftp(found[17:21], ftp)
    radio_line = found[21].split(" ", 13)
    (span, samples, digest, underruns, ring, block, connections, decode, service, idle,
     per_ms, stream_peak) = radio_line[1:13]
    says = radio_line[13] if len(radio_line) > 13 else ""
    want = subprocess.run([BUILD / "reference", ROOT / "tests/data/mp3/cbr128.mp3", samples],
                          capture_output=True, text=True, check=True).stdout.strip()
    # Nami's page: the station takes the smallest ring.
    if digest != want or says != TITLE or ring != "8192" or connections != "1":
        raise RuntimeError(f"Unexpected radio stream {found[21]}, reference {want}")
    if len(radio.requests) != 1 or not radio.requests[0].startswith("GET /icy HTTP/1.1\r\n") or \
            "\r\nIcy-MetaData: 1\r\n" not in radio.requests[0]:
        raise RuntimeError(f"Unexpected radio requests {radio.requests}")
    # The spare slot ran the mirror in the queue step: idle or done, never parked.
    apps = found[-2].split()[1:]
    if apps[:5] != ["0", "0", "0", "0", "0"] or apps[5] not in ("0", "3"):
        raise RuntimeError(f"Memory left in use {found[-2]}")
    # Weather and the mirror at once on one connection: the mirror waits.
    queue = [int(v) for v in found[6].split()[1:]]
    if queue[1:7] != [0, 0, len(FORECAST), 1, 0, 1]:
        raise RuntimeError(f"Unexpected line through the room {found[6]}")
    # A retry on a busy host repeats a question, so compare first sightings.
    names = list(dict.fromkeys(dns.asked))
    if names != ["pool.ntp.org", *HOSTS, VPN_HOST, *APP_HOSTS]:
        raise RuntimeError(f"Unexpected DNS questions {dns.asked}")
    if not sntp.asked:
        raise RuntimeError("No SNTP request reached the server")
    allowed = {"255.255.255.255", RESOLVER, FORWARD}
    if not hub.destinations or not hub.destinations <= allowed:
        raise RuntimeError(f"The guest addressed {sorted(hub.destinations - allowed)}")
    peak = found[5].split()
    print(f"svc_qemu offline without a service link after {found[1].split()[1]} guest ms; "
          f"lease {lease[1]}, router {ROUTER} and resolver {RESOLVER} from the test")
    print(f"svc_qemu SNTP set the clock to {utc}; DNS answered {', '.join(names)} "
          f"through the hub; the guest addressed only {', '.join(sorted(hub.destinations))}")
    print(f"svc_qemu Weather over {https.version} in {(times[4] - times[3]) * 1000:.0f} ms "
          f"({weather[1]} guest ms), forecast checked and saved, close_notify received")
    print(f"svc_qemu News {news[1]} guest ms, albums {albums[1]}, cover {cover[1]}, play {play[1]}, "
          f"chat {chat_line[1]}; Subsonic tokens, feeds, cover pixels and the chat answer checked")
    print(f"svc_qemu fiber peaks of {peak[2]} bytes: Weather {peak[1]}, News {news[3]}, "
          f"albums {albums[3]}, cover {cover[3]}, play {play[3]}, chat {chat_line[3]}; "
          f"whole run {(times[-1] - started):.1f} s")
    print(f"svc_qemu one connection, Weather and a second download (on a borrowed stack) at once: one waited, "
          f"both done in {queue[0]} guest ms, a third task refused; peaks {queue[7]} and "
          f"{queue[9]} of {queue[8]} bytes")
    print(f"svc_qemu Nami's track over TLS playing after {nami[1]} guest ms in a {nami[4]}-byte ring "
          f"({nami[5]}-byte lease), stream fiber peak {nami[6]} bytes; signed track request checked")
    mhz = int(per_ms) / 1000
    print(f"svc_qemu radio over ICY: {samples} samples in {span} guest ms match the reference decode "
          f"({digest}), title \"{says}\", {underruns} underruns, ring {ring} in a {block}-byte lease, "
          f"stream fiber peak {stream_peak} of 10240 bytes; closing Radio ended the stream and freed its page")
    if shift:
        # Instructions per second of audio, and their share of a 240 MHz core at one a cycle.
        def per_second(k):
            return int(k) * 1000 / (int(per_ms) * 1000) * 1e9 / (1 << int(shift)) / 1e6
        player, service_m = per_second(decode), per_second(service)
        print(f"svc_qemu per second of audio, counted instructions: player {player:.2f} M "
              f"({player / 2.4:.1f} % of a 240 MHz core), service task with TCP and the stream fiber "
              f"{service_m:.2f} M ({service_m / 2.4:.2f} %)")
    else:
        print(f"svc_qemu per second of audio, {mhz:.0f} MHz guest clock on host time (S3_QEMU_ICOUNT=4 "
              f"counts instructions): player {int(decode) / 1000:.1f} M, service task "
              f"{int(service) / 1000:.1f} M, idle {int(idle) / 1000:.1f} M")
    print(f"svc_qemu Mail list, read, star and a reply, fiber peaks {mail_peaks}; FTP list, get, put "
          f"and a cut get, fiber peaks {ftp_peaks}; logins, transcripts, files and close_notify checked")
    print(f"svc_qemu GitHub inbox, issue, diff and jobs with the token, fiber peaks {github_peaks}; "
          f"Docker list, logs and restart over mutual TLS (RSA-3072 client), fiber peaks {docker_peaks}")
    print(f"svc_qemu SSH against sshd: exec, an answer cut at 4096, a failing command, a wrong pin "
          f"and a wrong password, fiber peaks {ssh_peaks}")
    print(f"svc_qemu WireGuard against the build's server through the hub: {vpn_said}")
    print(f"svc_qemu os_http for an app with declared hosts: refusals, the account's header on its own host "
          f"only, a PUT, a redirect, a 404 and a cancel checked, {http_said}")


if __name__ == "__main__":
    main()
