"""Fetch a page over HTTPS from the native TLS server running in QEMU.

The guest takes a lease from slirp, loads the identity portal-tls.sh made
for this build and listens on port 443. slirp's hostfwd maps a free port
on 127.0.0.1 to it; restrict=on keeps the guest off the host and the
Internet otherwise. openssl s_client fetches the page with each suite and
group, with a HelloRetryRequest, and twice at once; Python's ssl module
does once more when its library has TLS 1.3. Each client checks the
certificate against portal.crt and the name sumi.local.
"""
import os
import re
import shutil
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BUILD = ROOT / "build/https_qemu"
CERT = BUILD / "card/accounts/portal.crt"
sys.path.insert(0, str(ROOT / "targets/s3/boot"))
sys.path.insert(0, str(ROOT / "targets/s3"))
sys.path.insert(0, str(ROOT / "tools"))
PAGE = 3000
REQUEST = b"GET / HTTP/1.1\r\nHost: sumi.local\r\nConnection: close\r\n\r\n"


class Console(threading.Thread):
    """Collect the guest's marker lines."""

    def __init__(self, process):
        super().__init__(daemon=True)
        self.process = process
        self.lines = []
        self.trace = bytearray()
        self.changed = threading.Condition()

    def run(self):
        for raw in self.process.stdout:
            self.trace += raw
            line = raw.decode("ascii", "replace").strip()
            if line.startswith(("@", "!")):
                with self.changed:
                    self.lines.append(line)
                    self.changed.notify_all()
        with self.changed:
            self.lines.append("!exit")
            self.changed.notify_all()

    def wait(self, prefix, timeout):
        deadline = time.monotonic() + timeout
        with self.changed:
            while True:
                for line in self.lines:
                    if line.startswith("!"):
                        raise RuntimeError(f"Guest failed with {line}: {bytes(self.trace[-800:])!r}")
                    if line.startswith(prefix):
                        self.lines.remove(line)
                        return line
                left = deadline - time.monotonic()
                if left <= 0:
                    raise RuntimeError(f"No {prefix} from the guest: {bytes(self.trace[-800:])!r}")
                self.changed.wait(left)


def check_page(text, suite, group, hellos, alpn):
    head, _, body = text.partition("\r\n\r\n")
    if not head.startswith("HTTP/1.1 200 OK") or len(body) != PAGE:
        raise RuntimeError(f"Unexpected answer: {text[:300]!r}")
    first = body.split("\n", 1)[0]
    want = f"sumi-https suite={suite} group={group} hellos={hellos} alpn={alpn}"
    if first != want or body[len(first) + 1:] != "x" * (PAGE - len(first) - 2) + "\n":
        raise RuntimeError(f"Unexpected page: {first!r}, want {want!r}")


def s_client(port, suite, groups):
    args = ["openssl", "s_client", "-connect", f"127.0.0.1:{port}", "-servername", "sumi.local",
            "-verify_hostname", "sumi.local", "-CAfile", str(CERT), "-verify_return_error", "-tls1_3",
            "-ciphersuites", suite, "-groups", groups, "-alpn", "h2,http/1.1", "-quiet"]
    return subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)


def finish(process, timeout):
    out, err = process.communicate(REQUEST, timeout=timeout)
    if process.returncode:
        raise RuntimeError(f"openssl s_client failed: {err.decode(errors='replace')[-600:]}")
    return out.decode("ascii", "replace")


def python_client(port, timeout):
    context = ssl.create_default_context(cafile=str(CERT))
    context.minimum_version = ssl.TLSVersion.TLSv1_3
    context.set_alpn_protocols(["h2", "http/1.1"])
    with socket.create_connection(("127.0.0.1", port), timeout=timeout) as raw:
        with context.wrap_socket(raw, server_hostname="sumi.local") as tls:
            if tls.selected_alpn_protocol() != "http/1.1":
                raise RuntimeError(f"ALPN chose {tls.selected_alpn_protocol()!r}")
            tls.sendall(REQUEST)
            data = bytearray()
            while True:
                chunk = tls.recv(65536)
                if not chunk:
                    break
                data += chunk
            return data.decode("ascii", "replace"), tls.version(), tls.cipher()[0]


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def main():
    qemu = shutil.which(os.environ.get("QEMU_XTENSA", "qemu-system-xtensa"))
    if not qemu:
        print("skip  QEMU HTTPS test: set QEMU_XTENSA to Espressif qemu-system-xtensa")
        return
    if not shutil.which("openssl"):
        print("skip  QEMU HTTPS test: no openssl command on PATH")
        return
    version = subprocess.run(["openssl", "version"], capture_output=True, text=True).stdout
    found = re.match(r"OpenSSL (\d+)\.", version)
    if not found or int(found.group(1)) < 3:
        print(f"skip  QEMU HTTPS test: needs OpenSSL 3 or later, found {version.strip()!r}")
        return
    if not (BUILD / "primary.bin").exists():
        print("skip  QEMU HTTPS test: build.sh made no image")
        return
    from disk import programs, compose, LAYOUT
    timeout = int(os.environ.get("S3_QEMU_TIMEOUT", "120"))
    port = free_port()
    times = []
    with tempfile.TemporaryDirectory(prefix="sumi-https-") as work:
        disk = Path(work) / "https.raw"
        disk.write_bytes(compose(LAYOUT, *programs(BUILD)))
        nic = f"user,model=open_eth,restrict=on,hostfwd=tcp:127.0.0.1:{port}-:443"
        args = [os.path.abspath(qemu), "-machine", "esp32s3", "-nographic", "-monitor", "none",
                "-serial", "stdio", "-no-reboot", "-nic", nic,
                "-drive", f"file={disk.name},if=mtd,format=raw,snapshot=on"]
        with subprocess.Popen(args, cwd=work, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as p:
            console = Console(p)
            console.start()
            try:
                console.wait("@ip-lease", timeout)
                ready = console.wait("@https-ready", timeout).split()
                runs = [("TLS_AES_128_GCM_SHA256", "X25519", "1301", 29, 1),
                        ("TLS_CHACHA20_POLY1305_SHA256", "X25519", "1303", 29, 1),
                        ("TLS_AES_128_GCM_SHA256", "P-256", "1301", 23, 1),
                        ("TLS_CHACHA20_POLY1305_SHA256", "P-256", "1303", 23, 1),
                        ("TLS_AES_128_GCM_SHA256", "P-384:X25519", "1301", 29, 2),
                        ("TLS_CHACHA20_POLY1305_SHA256", "P-384:P-256", "1303", 23, 2)]
                for number, (suite, groups, code, group, hellos) in enumerate(runs, 1):
                    start = time.monotonic()
                    client = s_client(port, suite, groups)
                    console.wait(f"@https-open {number} ", timeout)
                    text = finish(client, timeout)
                    check_page(text, code, group, hellos, "http/1.1")
                    console.wait("@https-page", timeout)
                    times.append(time.monotonic() - start)
                # Two at once, on the two connection slots, once both have
                # finished closing and take new connections again. slirp keeps
                # only one that it has not accepted yet and the host refuses
                # another, so the second starts when the guest has the first.
                # That one stays open: it has not sent its request.
                console.wait(f"@https-idle {len(runs)} ", timeout)
                start = time.monotonic()
                both = []
                for suite, group in (("TLS_AES_128_GCM_SHA256", "X25519"),
                                     ("TLS_CHACHA20_POLY1305_SHA256", "P-256")):
                    both.append(s_client(port, suite, group))
                    console.wait(f"@https-open {len(runs) + len(both)} ", timeout)
                for process, (code, group) in zip(both, [("1301", 29), ("1303", 23)]):
                    check_page(finish(process, timeout), code, group, 1, "http/1.1")
                console.wait("@https-page", timeout)
                console.wait("@https-page", timeout)
                together = time.monotonic() - start
                python = None
                if ssl.HAS_TLSv1_3:
                    text, version_name, cipher = python_client(port, timeout)
                    code = {"TLS_AES_128_GCM_SHA256": "1301", "TLS_CHACHA20_POLY1305_SHA256": "1303"}[cipher]
                    check_page(text, code, 29, 1, "http/1.1")
                    console.wait("@https-page", timeout)
                    python = f"{ssl.OPENSSL_VERSION} {version_name} {cipher}"
            finally:
                p.terminate()
                try:
                    p.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    p.kill()
    # Wall time on the host; QEMU runs the guest at its own pace.
    print(f"https_qemu identity from portal-tls.sh loaded in {ready[1]} guest ms, "
          f"tls_server_t {ready[2]} bytes")
    print(f"https_qemu {len(times)} pages with openssl s_client, every suite and group and two "
          f"HelloRetryRequests, {min(times) * 1000:.0f} to {max(times) * 1000:.0f} ms each; "
          f"two at once in {together * 1000:.0f} ms")
    print(f"https_qemu Python ssl: {python}" if python else "https_qemu Python ssl: no TLS 1.3, skipped")


if __name__ == "__main__":
    main()
