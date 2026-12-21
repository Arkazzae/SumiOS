"""Run the native IPv4 stack in QEMU against slirp, QEMU's own TCP/IP.

The guest gets a lease from slirp's DHCP server, then reaches two
servers on 127.0.0.1 through guestfwd: a bulk server here and openssl
s_server. restrict=on blocks all other TCP to the host and the Internet.
A guestfwd chardev connects once, when QEMU starts, so both servers
listen before QEMU runs and the bulk protocol carries lengths.
"""
import hashlib
import os
import re
import selectors
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BUILD = ROOT / "build/ip_qemu"
sys.path.insert(0, str(ROOT / "targets/s3/boot"))
sys.path.insert(0, str(ROOT / "targets/s3"))
sys.path.insert(0, str(ROOT / "tools"))
STREAM = 256 * 1024
# 10.0.2.15/24. Under restrict=on slirp offers no router and no DNS server.
LEASE = "0a00020f" "ffffff00" "00000000" "00000000"


class Bulk(threading.Thread):
    """Read a length and a stream, answer with its SHA-256, then send a stream."""

    def __init__(self):
        super().__init__(daemon=True)
        self.server = socket.socket()
        self.server.bind(("127.0.0.1", 0))
        self.server.listen(1)
        self.port = self.server.getsockname()[1]
        self.data = os.urandom(STREAM)
        self.received = None
        self.error = None
        self.up = None
        self.sending = None
        self.fin = False

    def read(self, conn, size):
        out = bytearray()
        while len(out) < size:
            chunk = conn.recv(min(65536, size - len(out)))
            if not chunk:
                raise EOFError("bulk stream ended early")
            out += chunk
        return bytes(out)

    def run(self):
        try:
            self.server.settimeout(30)
            conn, _ = self.server.accept()
            conn.settimeout(300)
            size, = struct.unpack("!I", self.read(conn, 4))
            start = time.monotonic()
            self.received = hashlib.sha256(self.read(conn, size)).digest()
            self.up = time.monotonic() - start
            self.sending = time.monotonic()
            conn.sendall(self.received + struct.pack("!I", len(self.data)) + self.data)
            # The guest closes after reading. Its FIN must come through
            # guestfwd as an end of stream.
            self.fin = conn.recv(1) == b""
            conn.close()
        except Exception as error:  # Reported by the main thread.
            self.error = error


def server(directory):
    args = ["openssl", "s_server", "-accept", "127.0.0.1:0", "-naccept", "1", "-tls1_3",
            "-ciphersuites", "TLS_CHACHA20_POLY1305_SHA256", "-groups", "X25519",
            "-cert", str(directory / "leaf.pem"), "-key", str(directory / "leaf.key"),
            "-cert_chain", str(directory / "ca.pem"), "-www"]
    p = subprocess.Popen(args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                         stderr=subprocess.STDOUT)
    deadline = time.monotonic() + 10
    text = b""
    while time.monotonic() < deadline:
        line = p.stdout.readline()
        text += line
        found = re.match(rb"ACCEPT .*:(\d+)", line)
        if found:
            return p, int(found.group(1))
        if not line:
            break
    p.kill()
    raise RuntimeError(f"openssl s_server did not start: {text!r}")


def expect(process, markers, timeout):
    trace = bytearray()
    found = []
    times = []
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
                    raise RuntimeError(f"Expected {markers[len(found)]} after {found}, got {line}")
                found.append(line)
                times.append(time.monotonic())
                deadline = time.monotonic() + timeout
    return found, times


def main():
    qemu = shutil.which(os.environ.get("QEMU_XTENSA", "qemu-system-xtensa"))
    if not qemu:
        print("skip  QEMU network test: set QEMU_XTENSA to Espressif qemu-system-xtensa")
        return
    if not shutil.which("openssl"):
        print("skip  QEMU network test: no openssl command on PATH")
        return
    version = subprocess.run(["openssl", "version"], capture_output=True, text=True).stdout
    found = re.match(r"OpenSSL (\d+)\.", version)
    if not found or int(found.group(1)) < 3:
        # LibreSSL's s_server lacks -cert_chain and port 0.
        print(f"skip  QEMU network test: needs OpenSSL 3 or later, found {version.strip()!r}")
        return
    if not (BUILD / "primary.bin").exists():
        print("skip  QEMU network test: build.sh made no image")
        return
    from disk import programs, compose, LAYOUT
    timeout = int(os.environ.get("S3_QEMU_TIMEOUT", "60"))
    bulk = Bulk()
    bulk.start()
    tls, tls_port = server(BUILD)
    with tempfile.TemporaryDirectory(prefix="sumi-ip-") as work:
        disk = Path(work) / "ip.raw"
        disk.write_bytes(compose(LAYOUT, *programs(BUILD)))
        # Only the two forwarded ports reach the host. The probe sends no
        # DNS, since slirp's DNS forwarder could ask the host's resolvers.
        nic = (f"user,model=open_eth,restrict=on,"
               f"guestfwd=tcp:10.0.2.100:5000-tcp:127.0.0.1:{bulk.port},"
               f"guestfwd=tcp:10.0.2.100:5001-tcp:127.0.0.1:{tls_port}")
        args = [os.path.abspath(qemu), "-machine", "esp32s3", "-nographic", "-monitor", "none",
                "-serial", "stdio", "-no-reboot", "-nic", nic,
                "-drive", f"file={disk.name},if=mtd,format=raw,snapshot=on"]
        with subprocess.Popen(args, cwd=work, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as p:
            try:
                found, times = expect(p, ["@ip-lease", "@ip-isolated", "@tcp-sent", "@tcp-received",
                                   "@tls-ok", "@ip-done"], timeout)
            finally:
                p.terminate()
                try:
                    p.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    p.kill()
                tls.kill()
                tls.wait()
    bulk.join(5)
    if bulk.error:
        raise bulk.error
    lease = found[0].split()
    if lease[1] != LEASE:
        raise RuntimeError(f"Unexpected lease {found[0]}")
    sent, received = found[2].split(), found[3].split()
    if sent[1] != bulk.received.hex():
        raise RuntimeError("The host received other bytes than the guest sent")
    if received[1] != hashlib.sha256(bulk.data).hexdigest():
        raise RuntimeError("The guest received other bytes than the host sent")
    if not bulk.fin:
        raise RuntimeError("The guest's FIN did not reach the host")
    # Wall time on the host. The guest's own milliseconds come from CCOUNT,
    # which QEMU advances by instructions, not by real time.
    up, down = bulk.up, times[3] - bulk.sending
    print(f"ip_qemu lease {lease[1][:8]} lease time {lease[2]} s, no router or DNS offered, "
          f"no TCP to the host outside guestfwd")
    print(f"ip_qemu TCP {STREAM >> 10} KiB guest to host in {up * 1000:.0f} ms "
          f"({STREAM / up / 1024:.0f} KiB/s), host to guest in {down * 1000:.0f} ms "
          f"({STREAM / down / 1024:.0f} KiB/s), SHA-256 equal both ways, FIN reached the host")
    print(f"ip_qemu TLS 1.3 with openssl s_server in {(times[4] - times[3]) * 1000:.0f} ms, reply checked")


if __name__ == "__main__":
    main()
