"""A local web address for the Portal of net_bridge, for the browser tests.

    python3 net_proxy.py build/host/net_bridge pl [air]

With `air` the Portal runs over the simulated Wi-Fi and not the cable.
Each connection of the browser is one over the simulated cable, with its bytes as they come, so
opening, waiting, ending and cutting reach the browser as they would. Only Host and Origin change.
Under /test/ the test reaches past the cable: `code` is what the device's screen shows, `update`
puts the other version of the apps in place, `card` pulls the card out or puts it back, `volume`
turns the volume down with the device's keys, `unset` takes its time away, `later` dates files a minute later from then on, `look` shows the launcher what is on the card,
`open` and `close` stand for an app on the device, `docker` copies certificates to /accounts, `list` puts the signed list in flash, `joined`
adds two networks on the device, `full` leaves flash without room or gives it back, `seen` says whether a text was in any frame from the
device, `sent` in any that was on its way there, `vault` makes the files of Passwords,
`private` puts a page with a code on the device's screen or takes it away, `dark` turns the screen off or on, `package` gives the file of an app in base64, and `stats` what the connections went
through."""
import base64
import json
import re
import select
import socket
import socketserver
import struct
import sys
import threading
import time

AIR = sys.argv[3:] == ["air"]
LANGUAGE = sys.argv[2]
del sys.argv[2:]
import test_net as net

LONG = "very-long-name-of-a-server-somewhere.on-a-really-long-domain-name.example.com:8443"
SHOP = {"hosts": ["api.example.com", "{server}"], "account": "server user? token* key?* all!",
        "auth": {"header": "Authorization", "value": "Bearer {token}", "hosts": ["{server}"]}}
NEWER = {"hosts": [LONG, "{server}"], "account": "server token* key?* region?",
         "auth": {"header": "X-Token", "value": "{token}", "hosts": ["{server}"]}}
PLAIN = net.package("weather-of-15ch", "Weather", {"hosts": ["a.example.com"]})
SERVICES = [net.package(name) for name in ("mail", "nami", "news")]
DOCKER = net.package("docker")
FILES = {"shop": net.package("shop", version="1.1.0", declares=NEWER), "large": net.package("large", code=100032),
         "docker": DOCKER,
         "other": net.package("other", "Foreign")}
stats = {"open": 0, "most": 0, "requests": 0, "cut": 0}
counting = threading.Lock()


def count(**changes):
    with counting:
        for key, change in changes.items():
            stats[key] += change
        stats["most"] = max(stats["most"], stats["open"])


def readable(sock, seconds):
    return bool(select.select([sock], [], [], seconds)[0])


class Relay(socketserver.BaseRequestHandler):
    stream = None
    counts = False

    def over(self):
        """It has no place on the device any more."""
        if self.counts:
            self.counts = False
            count(open=-1)

    def handle(self):
        try:
            self.relay()
        except (BrokenPipeError, ConnectionResetError):
            if self.stream and not self.stream.reset:
                self.stream.abort()
        finally:
            self.over()

    def dial(self):
        if not self.stream:
            self.stream = net.Stream(cable, tries=60)
            self.counts = True
            count(open=1)

    def head(self):
        """The head of the request, and what came with it. None when the connection ended first."""
        data = b""
        while b"\r\n\r\n" not in data:
            if readable(self.request, 0.05):
                more = self.request.recv(65536)
                if not more:
                    if self.stream:
                        self.stream.close()
                    return None
                data += more
                continue
            self.dial()  # Open and silent, as a browser keeps one in advance.
            self.stream.step()
            if self.stream.ended or self.stream.reset:
                return None
        return data

    def relay(self):
        data = self.head()
        if data is None:
            return
        line = data.split(b"\r\n", 1)[0].decode()
        if " /test/" in line:
            return self.control(line, data)
        head, body = data.split(b"\r\n\r\n", 1)
        address = b"127.0.0.1:%d" % server.server_address[1]
        head = head.replace(b"Host: " + address, b"Host: " + cable.host.encode()).replace(
            b"Origin: http://" + address, b"Origin: http://" + cable.host.encode())
        self.dial()
        count(requests=1)
        s, sock = self.stream, self.request
        s.send(head + b"\r\n\r\n" + body)
        while True:
            with cable.lock:
                out, s.data = s.data, b""
            if out:
                sock.sendall(out)
            if s.ended or s.reset:
                break
            if readable(sock, 0):
                more = sock.recv(65536)
                if not more:
                    s.abort()  # The browser gave up.
                    return
                s.send(more)
            elif not out:
                s.step()
                time.sleep(0.0005)
        if s.reset:
            count(cut=1)
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
            return
        s.step()  # A computer acknowledges the end before the browser closes.
        self.over()
        sock.shutdown(socket.SHUT_WR)
        # The rest of an upload that is refused.
        while readable(sock, 10) and not s.reset:
            more = sock.recv(65536)
            if not more:
                break
            s.send(more)
        if not s.reset:
            s.close()

    def control(self, line, data):
        head, body = data.split(b"\r\n\r\n", 1)
        length = re.search(rb"content-length: (\d+)", head, re.I)
        while length and len(body) < int(length[1]):
            body += self.request.recv(65536)
        what = line.split()[1].split("/")[2]
        if what == "code":
            answer = cable.code.decode()
        elif what in ("update", "card", "volume", "clock", "unset", "small", "look", "docker", "list", "open", "close",
                      "joined", "full", "later", "vault", "private", "dark"):
            cable.command({"update": 3, "card": 4, "volume": 8, "clock": 10, "unset": 2009, "small": 11, "look": 12, "docker": 2000,
                           "list": 2001, "open": 2004, "close": 2006, "joined": 2011, "full": 9, "later": 2012,
                           "vault": 7, "private": 2031, "dark": 2032}[what])
            answer = True
        elif what == "package":
            answer = base64.b64encode(FILES[body.decode()]).decode()
        elif what == "stats":
            answer = {**stats, "unanswered": cable.unanswered}
        else:
            answer = any(body in frame for frame in (cable.sent if what == "sent" else cable.frames))
        answer = json.dumps(answer).encode()
        self.request.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n"
                             b"Content-Length: %d\r\n\r\n" % len(answer) + answer)


class Server(socketserver.ThreadingTCPServer):
    daemon_threads = True
    request_queue_size = 64


cable = (net.Air if AIR else net.Cable)(LANGUAGE, [net.partition(net.package("shop", declares=SHOP), PLAIN, *SERVICES),
                             net.partition(FILES["shop"], PLAIN, *SERVICES), net.partition(FILES["large"], DOCKER)])
if AIR:
    cable.turn_on()
server = Server(("127.0.0.1", 0), Relay)
print(server.server_address[1], flush=True)
server.serve_forever()
