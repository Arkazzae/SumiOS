"""Run the native Store and system update in QEMU, end to end, then boot what they wrote.

The network is the svc_qemu hub: slirp under restrict=on gives the lease,
this script answers DNS and SNTP through a third hub port, and guestfwd
carries HTTPS. guestfwd starts relay.py for each guest connection, so one
forward address serves every request. The HTTPS server has a certificate
for raw.githubusercontent.com from a CA made for each build. The update key
is made for each build too. Nothing leaves the machine.

Disks persist between boots, so the loader sees what the services wrote:

1. A fresh disk: the signed list comes in, and only what it and the index
   agree on is offered. Clock installs into the apps partition, goes and
   installs again. The update
   is found, written into B and chosen. Boot it again: the loader starts B
   on trial and the image confirms itself. Once more: B is stable.
2. The same written disk, but the trial is cut off before the image
   confirms it. The next boot falls back to A.
3. A fresh disk where the image has one changed byte under a valid header
   and a matching description: the native verifier refuses it, the slot
   metadata stays erased and A keeps booting.
"""
import hashlib
import importlib.util
import os
from pathlib import Path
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

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
BUILD = ROOT / "build/store_qemu"
sys.path.insert(0, str(ROOT / "targets/s3/boot"))
sys.path.insert(0, str(ROOT / "targets/s3"))
sys.path.insert(0, str(ROOT / "tools"))

spec = importlib.util.spec_from_file_location("svc_run", ROOT / "tests/device/svc_qemu/run.py")
svc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(svc)
svc.NAMES["raw.githubusercontent.com"] = svc.FORWARD

SOURCE = "/Arkazzae/SumiOS/HEAD/"
OTA_A, OTA_B = 0x20000, 0x2c0000
META_B = 0xa000
TRIED, ACCEPTED = 256, 512
MARK = b"MOCS"
APPS = 0x530000  # The first page of the apps partition, where the only app goes.
PAGE = 0x10000


class Https(threading.Thread):
    """Every request on its own connection, by path."""

    def __init__(self, work, image):
        super().__init__(daemon=True)
        chain = Path(work) / "chain.pem"
        chain.write_bytes((BUILD / "leaf.pem").read_bytes() + (BUILD / "ca.pem").read_bytes())
        self.context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        self.context.load_cert_chain(chain, BUILD / "leaf.key")
        self.context.maximum_version = ssl.TLSVersion.TLSv1_2
        self.server = socket.socket()
        self.server.bind(("127.0.0.1", 0))
        self.server.listen(4)
        self.port = self.server.getsockname()[1]
        version = "test" if "-" in (ROOT / "version.txt").read_text() else "stable"
        app, number = (BUILD / "app.txt").read_text().split()
        self.routes = {
            SOURCE + "updates/sumios-apps.list": (BUILD / "sumios-apps.list").read_bytes(),
            SOURCE + "updates/sumios-apps.list.sig": (BUILD / "sumios-apps.list.sig").read_bytes(),
            SOURCE + "sumios.json": (BUILD / "sumios.json").read_bytes(),
            SOURCE + f"store/{app}/{number}.app": (BUILD / f"apps/{app}.app").read_bytes(),
            SOURCE + f"updates/s3-{version}.json": (BUILD / f"{image}.json").read_bytes(),
            SOURCE + f"updates/s3-{version}.json.sig": (BUILD / f"{image}.json.sig").read_bytes(),
            SOURCE + "updates/next.s3u": (BUILD / f"{image}.s3u").read_bytes(),
        }
        self.asked = []
        self.notified = 0
        self.error = None

    def one(self, conn):
        tls = self.context.wrap_socket(conn, server_side=True)
        head = b""
        while b"\r\n\r\n" not in head:
            chunk = tls.recv(4096)
            if not chunk:
                raise EOFError("request ended early")
            head += chunk
        line = head.split(b"\r\n")[0].decode("ascii")
        method, path, _ = line.split(" ")
        if method != "GET" or b"\r\nHost: raw.githubusercontent.com\r\n" not in head:
            raise RuntimeError(f"Unexpected request {head!r}")
        self.asked.append(path)
        body = self.routes.get(path)
        if body is None:
            tls.sendall(b"HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n")
        else:
            tls.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: %d\r\n\r\n" % len(body) + body)
        tls.settimeout(30)
        try:
            self.notified += tls.recv(1) == b""
        except (ssl.SSLError, OSError):
            pass
        conn.close()

    def run(self):
        self.server.settimeout(1)
        while True:
            try:
                conn, _ = self.server.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            conn.settimeout(120)
            try:
                self.one(conn)
            except Exception as error:  # Reported by the main thread.
                self.error = error


def expect(process, markers, timeout):
    """markers in order among the loader's S3: lines and the probe's @ lines.
    A marker starting with - must not appear before the next one."""
    trace = bytearray()
    found, times = [], []
    with selectors.DefaultSelector() as selector:
        selector.register(process.stdout, selectors.EVENT_READ)
        deadline = time.monotonic() + timeout
        seen = 0
        while len(found) < len(markers):
            if time.monotonic() > deadline or not selector.select(max(0, deadline - time.monotonic())):
                raise RuntimeError(f"Timeout after {found}: {bytes(trace[-800:])!r}")
            chunk = os.read(process.stdout.fileno(), 4096)
            if not chunk:
                raise RuntimeError(f"QEMU exited: {bytes(trace[-800:])!r}")
            trace += chunk
            lines = [l.strip() for l in trace.decode("ascii", "replace").split("\n")[:-1]]
            events = [l for l in lines if l.startswith(("@", "!", "S3:"))]
            for line in events[seen:]:
                seen += 1
                want = markers[len(found)]
                if line.startswith("!"):
                    raise RuntimeError(f"{line} after {found}: {bytes(trace[-600:])!r}")
                if line.startswith(want):
                    found.append(line)
                    times.append(time.monotonic())
                    deadline = time.monotonic() + timeout
                    if len(found) == len(markers):
                        break
                elif line.startswith("@") or line in ("S3:slot-a", "S3:slot-b"):
                    raise RuntimeError(f"Expected {want} after {found}, got {line}")
    return found, times


class Network:
    def __init__(self, work, image):
        self.dns, self.sntp = svc.Udp(svc.resolve), svc.Udp(svc.ntp)
        self.dns.start()
        self.sntp.start()
        self.hub = svc.Hub(self.dns, self.sntp)
        self.hub.start()
        self.https = Https(work, image)
        self.https.start()

    def args(self):
        relay = f"{sys.executable} -IBS {HERE / 'relay.py'} {self.https.port}"
        return ["-net", "nic,model=open_eth",
                "-net", f"user,restrict=on,guestfwd=tcp:{svc.FORWARD}:443-cmd:{relay}",
                "-net", f"socket,udp=127.0.0.1:{self.hub.port},localaddr=127.0.0.1:{self.hub.qemu}"]

    def check(self):
        for part in (self.https, self.hub, self.dns, self.sntp):
            if part.error:
                raise part.error
        allowed = {"255.255.255.255", svc.RESOLVER, svc.FORWARD}
        if not self.hub.destinations <= allowed:
            raise RuntimeError(f"The guest addressed {sorted(self.hub.destinations - allowed)}")


def boot(qemu, disk, markers, network=None, timeout=60):
    args = [qemu, "-machine", "esp32s3", "-nographic", "-monitor", "none", "-serial", "stdio",
            "-no-reboot", *(network.args() if network else ["-nic", "none"]),
            "-drive", f"file={disk.name},if=mtd,format=raw,copy-on-read=on"]
    with subprocess.Popen(args, cwd=disk.parent, stdin=subprocess.PIPE,
                          stdout=subprocess.PIPE) as p:
        try:
            return expect(p, ["S3:loader", *markers], timeout)
        finally:
            p.terminate()
            try:
                p.wait(timeout=2)
            except subprocess.TimeoutExpired:
                p.kill()


def fields(line):
    return line.split()[1:]


def main():
    qemu = shutil.which(os.environ.get("QEMU_XTENSA", "qemu-system-xtensa"))
    if not qemu:
        print("skip  QEMU store test: set QEMU_XTENSA to Espressif qemu-system-xtensa")
        return
    if not (BUILD / "primary.bin").exists():
        print("skip  QEMU store test: build.sh made no image")
        return
    qemu = os.path.abspath(qemu)
    from disk import programs, compose, LAYOUT
    timeout = int(os.environ.get("S3_QEMU_TIMEOUT", "60"))
    running = (ROOT / "version.txt").read_text().strip()
    next_version = (BUILD / "next.txt").read_text().strip()
    package = (BUILD / "apps/clock.app").read_bytes()
    if len(package) > PAGE:
        raise RuntimeError("Expected an app of one page")
    good = (BUILD / "good.s3u").read_bytes()
    fresh = compose(LAYOUT, *programs(BUILD))
    if fresh[APPS:APPS + PAGE] != b"\xff" * PAGE or fresh[META_B:META_B + 4096] != b"\xff" * 4096:
        raise RuntimeError("Expected a blank page for the app and B metadata")

    with tempfile.TemporaryDirectory(prefix="sumi-store-") as work:
        root = Path(work)

        def online(name, image):
            disk = root / f"{name}.raw"
            disk.write_bytes(fresh)
            net = Network(work, image)
            done = "@update-done"
            found, times = boot(qemu, disk, [
                "S3:primary", f"@ota-running a factory {running}", "@svc-online", "@store-ready",
                "@store-done", "@store-removed", "@store-done", "@update-found", done, *(["@p256", "@probe-done"] if image == "good" else [])],
                net, timeout)
            net.check()
            return disk, found, net

        # 1. Store and a good update, then the loader's view of them.
        disk, found, net = online("good", "good")
        ready, done = fields(found[4]), fields(found[5])
        if ready[:5] != ["ready", "2", "2", "0", "3"]:
            raise RuntimeError(f"Unexpected store list {found[4]}")
        for line in (found[5], found[7]):
            if fields(line)[:4] != ["done", "0", str(len(package)), "1"]:
                raise RuntimeError(f"Unexpected store install {line}")
        if fields(found[6]) != ["done", "0"]:
            raise RuntimeError(f"Unexpected store removal {found[6]}")
        offered, written = fields(found[8]), fields(found[9])
        if offered[:2] != ["3", next_version]:
            raise RuntimeError(f"Unexpected update look {found[8]}")
        if written[:3] != ["5", "0", "100"]:
            raise RuntimeError(f"Unexpected update install {found[9]}")
        if fields(found[10])[0] != "1":
            raise RuntimeError("The written header does not authorize")
        flash = disk.read_bytes()
        if flash[APPS:APPS + PAGE] != package.ljust(PAGE, b"\xff"):
            raise RuntimeError("Clock is not alone in its page")
        if flash[META_B:META_B + 256] != good[:256] or flash[OTA_B:OTA_B + len(good) - 256] != good[256:]:
            raise RuntimeError("Slot B does not hold the update")
        if flash[META_B + TRIED:META_B + TRIED + 4] != b"\xff" * 4:
            raise RuntimeError("Slot B was tried before a reset")
        if net.https.notified < len(net.https.asked):
            raise RuntimeError("A request ended without close_notify")
        written_disk = flash
        print(f"store_qemu Clock {len(package)} bytes into flash in {ready[5]} + {done[4]} guest ms; "
              f"requests {', '.join(net.https.asked)}")
        print(f"store_qemu update {running} -> {next_version}: {len(good)} bytes into B in {written[3]} guest ms, "
              f"header P-256 check {fields(found[10])[1]} guest ms without a park")
        print(f"store_qemu fiber peaks: store look {ready[6]}, install {done[5]}, update look {offered[3]}, "
              f"install {written[4]} of {written[5]} bytes")

        trial = disk.with_name("good-rollback.raw")
        trial.write_bytes(written_disk)
        boot(qemu, disk, ["S3:slot-b", f"@ota-running b trial {next_version}", "@ota-confirmed"],
             timeout=timeout)
        flash = disk.read_bytes()
        if flash[META_B + TRIED:META_B + TRIED + 4] != MARK or flash[META_B + ACCEPTED:META_B + ACCEPTED + 4] != MARK:
            raise RuntimeError("B was not tried and accepted")
        boot(qemu, disk, ["S3:slot-b", f"@ota-running b stable {next_version}"], timeout=timeout)
        print(f"store_qemu the new slot boots: B on trial, confirmed, then stable")

        # 2. The trial ends before the image confirms it: back to A.
        boot(qemu, trial, ["S3:slot-b", f"@ota-running b trial {next_version}"], timeout=timeout)
        flash = trial.read_bytes()
        if flash[META_B + TRIED:META_B + TRIED + 4] != MARK or flash[META_B + ACCEPTED:META_B + ACCEPTED + 4] != b"\xff" * 4:
            raise RuntimeError("The cut trial left unexpected marks")
        boot(qemu, trial, ["S3:primary", f"@ota-running a factory {running}"], timeout=timeout)
        print(f"store_qemu an unconfirmed trial falls back to A")

        # 3. A bad image under a valid header: refused, A keeps booting.
        disk, found, net = online("bad", "bad")
        refused = fields(found[9])
        if refused[:2] != ["6", "3"]:
            raise RuntimeError(f"Expected a damaged update, got {found[9]}")
        flash = disk.read_bytes()
        if flash[META_B:META_B + 4096] != b"\xff" * 4096:
            raise RuntimeError("A refused image left slot metadata")
        boot(qemu, disk, ["S3:primary", f"@ota-running a factory {running}"], timeout=timeout)
        print(f"store_qemu a bad image is refused by the native verifier and A keeps booting")


if __name__ == "__main__":
    main()
