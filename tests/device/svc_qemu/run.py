"""Run the release Weather service on the native image in QEMU, end to end.

Nothing leaves the machine. QEMU's network is a hub with three ports:
the guest's OpenCores MAC, slirp with restrict=on, and a UDP socket on
127.0.0.1 that this script reads. slirp gives the lease and forwards one
TCP port through guestfwd to an HTTPS server here. Under restrict=on it
drops every other packet, and guestfwd carries only TCP, so DNS and SNTP
reach this script through the hub instead: it answers ARP for a test
address on the guest's subnet and relays the UDP payloads to a resolver
and an SNTP server that it runs on 127.0.0.1. Every frame the guest sends
is checked: none may be addressed to anything but these test addresses.

The resolver knows two names: the NTP pool, which points at the test
address, and the Weather host, which points at the guestfwd address. The
HTTPS server presents a certificate for the Weather host from a CA made
for each build, which only the test image trusts.
"""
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

GUEST = "10.0.2.15"
RESOLVER = "10.0.2.53"  # answered by this script through the hub
FORWARD = "10.0.2.100"  # guestfwd to the HTTPS server
ROUTER = "10.0.2.2"     # slirp, which forwards nothing under restrict=on
MAC = bytes.fromhex("020000000053")
NAMES = {"pool.ntp.org": RESOLVER, "api.open-meteo.com": FORWARD}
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
PATH = ("/v1/forecast?latitude=52.229&longitude=21.012"
        "&hourly=temperature_2m,precipitation_probability,weather_code"
        "&timeformat=unixtime&forecast_hours=6")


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

    def __init__(self, dns, sntp):
        super().__init__(daemon=True)
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.socket.bind(("127.0.0.1", 0))
        self.port = self.socket.getsockname()[1]
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        probe.bind(("127.0.0.1", 0))
        self.qemu = probe.getsockname()[1]
        probe.close()
        self.relay = {53: dns.address, 123: sntp.address}
        self.guest_mac = None
        self.destinations = set()
        self.relayed = 0
        self.error = None

    def send(self, frame):
        self.socket.sendto(frame, ("127.0.0.1", self.qemu))

    def arp(self, frame):
        op, = struct.unpack("!H", frame[20:22])
        if op == 1 and frame[38:42] == socket.inet_aton(RESOLVER):
            reply = (frame[6:12] + MAC + b"\x08\x06" + frame[14:20] + b"\x00\x02" + MAC +
                     frame[38:42] + frame[22:28] + frame[28:32])
            self.send(reply)

    def udp(self, frame, header):
        source, destination = frame[26:30], frame[30:34]
        sport, dport, length = struct.unpack("!HHH", frame[14 + header:20 + header])
        payload = frame[22 + header:14 + header + length]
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
        while True:
            frame, _ = self.socket.recvfrom(2048)
            try:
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
    """One HTTPS exchange on the single connection guestfwd opens."""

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
        self.server.listen(1)
        self.port = self.server.getsockname()[1]
        self.request = b""
        self.version = None
        self.notified = False
        self.error = None

    def run(self):
        try:
            self.server.settimeout(30)
            conn, _ = self.server.accept()
            conn.settimeout(120)
            tls = self.context.wrap_socket(conn, server_side=True)
            self.version = f"{tls.version()} {tls.cipher()[0]}"
            while b"\r\n\r\n" not in self.request:
                chunk = tls.recv(4096)
                if not chunk:
                    raise EOFError("request ended early")
                self.request += chunk
            tls.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                        b"Content-Length: %d\r\n\r\n" % len(FORECAST) + FORECAST)
            # The client ends with close_notify before its FIN.
            tls.settimeout(30)
            try:
                self.notified = tls.recv(1) == b""
            except ssl.SSLError:
                self.notified = False
            conn.close()
        except Exception as error:  # Reported by the main thread.
            self.error = error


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
    hub = Hub(dns, sntp)
    hub.start()
    with tempfile.TemporaryDirectory(prefix="sumi-svc-") as work:
        https = Https(work)
        https.start()
        disk = Path(work) / "svc.raw"
        disk.write_bytes(compose(LAYOUT, *programs(BUILD)))
        net = ["-net", "nic,model=open_eth",
               "-net", f"user,restrict=on,guestfwd=tcp:{FORWARD}:443-tcp:127.0.0.1:{https.port}",
               "-net", f"socket,udp=127.0.0.1:{hub.port},localaddr=127.0.0.1:{hub.qemu}"]
        args = [os.path.abspath(qemu), "-machine", "esp32s3", "-nographic", "-monitor", "none",
                "-serial", "stdio", "-no-reboot", *net,
                "-drive", f"file={disk.name},if=mtd,format=raw,snapshot=on"]
        started = time.monotonic()
        with subprocess.Popen(args, cwd=work, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as p:
            try:
                found, times = expect(p, ["@svc-start", "@svc-offline", "@svc-lease", "@svc-time",
                                          "@svc-weather", "@svc-peak", "@svc-done"], timeout)
            finally:
                p.terminate()
                try:
                    p.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    p.kill()
        https.join(5)
    for part in (https, hub, dns, sntp):
        if part.error:
            raise part.error
    lease = found[2].split()
    if lease[1:] != ["0a00020f", "ffffff00", "00000000", "00000000", "0a000202"]:
        raise RuntimeError(f"Unexpected lease {found[2]}: slirp must offer no router or DNS")
    utc = int(found[3].split()[1])
    if abs(utc - time.time()) > 30:
        raise RuntimeError(f"The guest's clock is {utc}, the host's {time.time():.0f}")
    weather = found[4].split()
    values = [int(v) for v in weather[2:-1]]
    if values != EXPECTED or weather[-1] != "Warsaw":
        raise RuntimeError(f"Unexpected forecast {found[4]}")
    head = https.request.decode("ascii", "replace")
    if not head.startswith(f"GET {PATH} HTTP/1.1\r\n") or "\r\nHost: api.open-meteo.com\r\n" not in head:
        raise RuntimeError(f"Unexpected request {head!r}")
    if not https.notified:
        raise RuntimeError("The guest did not end TLS with close_notify")
    # A retry on a busy host repeats a question, so compare first sightings.
    names = list(dict.fromkeys(dns.asked))
    if names != ["pool.ntp.org", "api.open-meteo.com"]:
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
    print(f"svc_qemu Weather fiber peak {peak[1]} of {peak[2]} bytes; "
          f"whole run {(times[6] - started):.1f} s")


if __name__ == "__main__":
    main()
