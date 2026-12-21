#!/usr/bin/env python3
"""The WireGuard engine against a real peer.

On Linux the peer is the kernel's WireGuard. The script moves itself into
a new network namespace first, so the machine's own network is untouched,
and the namespace goes away with the script, however that ends. This
needs root, which the script never asks for itself.

Elsewhere --peer COMMAND runs a peer in user space, one process a case.
It reads the commands of the Peer class below, one a line, and answers
each with one line, as wg_try does.

Every case has its own fresh keys, interface and wg_try. The one that
floods the peer goes first and alone, the others then run side by side:
the longest waits 120 s for a session to age. Keys exist in memory and in
pipes only and are never printed.

Usage: wg_interop.py [--quick] [--load] [--require] [--peer COMMAND] WG_TRY
  --quick    leave out the two rekeys
  --load     flood the kernel too for its cookie reply; with --peer always
  --require  fail, not skip, when a part is missing
"""
import argparse
import base64
import os
import re
import resource
import select
import shlex
import shutil
import signal
import socket
import struct
import subprocess
import sys
import threading
import time

SIZES = (0, 1, 15, 16, 17, 1392)  # a payload of 1392 fills the tunnel's MTU of 1420
RETRY = 5  # Rekey-Timeout, in seconds
REKEY = 120  # Rekey-After-Time
LIMIT = 240  # for the whole run
INITIATION, RESPONSE, COOKIE, DATA = 1, 2, 3, 4
SIZE, MAC, BUSY, INDEX, STRANGER, AUTH, COUNTER = 1, 2, 3, 4, 5, 7, 8  # wg_result_t


class Failed(Exception):
    pass


def check(ok, what):
    if not ok:
        raise Failed(what)


def new_key():
    return base64.b64encode(os.urandom(32)).decode()


class Counts(dict):
    """Numbers by name. As text, only those that are not zero."""

    def __str__(self):
        return " ".join(f"{k} {v}" for k, v in self.items() if v)


def fields(line):
    words = line.split()
    return dict(zip(words[0::2], words[1::2]))


class Children:
    """Every process started, so that all of them end with the script."""

    def __init__(self):
        self.lock, self.running, self.closed = threading.Lock(), [], False

    def start(self, command):
        with self.lock:
            check(not self.closed, "stopped")
            child = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)
            self.running.append(child)
            return child

    def close(self):
        with self.lock:
            self.closed = True
            for child in self.running:
                child.kill()
            for child in self.running:
                child.wait()


class Tool:
    """A process that answers each line with one line."""

    def __init__(self, children, command):
        self.child, self.rest = children.start(command), b""

    def ask(self, line, seconds=10.0):
        # An error names the command only: the line may hold a key.
        word = line.split()[0]
        end = time.monotonic() + seconds
        try:
            self.child.stdin.write(line.encode() + b"\n")
        except OSError:
            raise Failed(f"{word}: the program ended") from None
        while b"\n" not in self.rest:
            left = end - time.monotonic()
            check(left > 0 and select.select([self.child.stdout], [], [], left)[0], f"{word}: no answer")
            data = os.read(self.child.stdout.fileno(), 4096)
            check(data, f"{word}: the program ended")
            self.rest += data
        answer, _, self.rest = self.rest.partition(b"\n")
        check(answer != b"what", f"{word}: refused")
        return answer.decode()


class Us(Tool):
    """Our engine in wg_try."""

    def echo(self, kind, size, ms=5000):
        return self.ask(f"echo {kind} {size} {ms}", ms / 1000 + 10)

    def up(self, ms=5000):
        return self.ask(f"up {ms}", ms / 1000 + 10) == "up"

    def stat(self):
        return Counts((k, int(v)) for k, v in fields(self.ask("stat")).items())


class Peer(Tool):
    """A peer in user space, behind the same kind of pipe."""

    def config(self, secret, their_key, psk, own, theirs):
        got = fields(self.ask(f"config {secret} {their_key} {psk} {own} {theirs}"))
        return got["public"], int(got["port"])

    def endpoint(self, port):
        self.ask(f"endpoint {port}")

    def echo(self, kind, size, ms=5000):
        return self.ask(f"echo {kind} {size} {ms}", ms / 1000 + 10)

    def show(self):
        return Counts((k, int(v)) for k, v in fields(self.ask("show")).items())


def run(*command, text=None):
    result = subprocess.run(command, input=text, capture_output=True, text=True, timeout=20)
    if result.returncode:
        # What wg says about a bad config can quote a key.
        raise Failed(f"{' '.join(command[:4])} failed" + ("" if text else ": " + result.stderr.strip()))
    return result.stdout


def ping(identifier, sequence, data):
    """An ICMP echo request."""
    tail = struct.pack(">HH", identifier, sequence) + data
    body = b"\x08\0\0\0" + tail
    total = sum(struct.unpack(f">{(len(body) + 1) // 2}H", body + b"\0" * (len(body) % 2)))
    while total >> 16:
        total = (total & 0xffff) + (total >> 16)
    return body[:2] + struct.pack(">H", total ^ 0xffff) + tail


class KernelPeer:
    """A wireguard interface in this namespace. The kernel answers pings,
    a thread here answers UDP."""

    def __init__(self, index):
        self.name, self.served, self.sequence = f"wg{index}", 0, 0

    def config(self, secret, their_key, psk, own, theirs):
        self.own, self.theirs, self.their_key = own, theirs, their_key
        run("ip", "link", "add", self.name, "type", "wireguard")
        shared = "" if psk == "-" else f"PresharedKey = {psk}\n"
        run("wg", "setconf", self.name, "/dev/stdin", text=f"[Interface]\nPrivateKey = {secret}\n"
            f"[Peer]\nPublicKey = {their_key}\n{shared}AllowedIPs = {theirs}/32\n")
        run("ip", "address", "add", own + "/24", "dev", self.name)
        run("ip", "link", "set", self.name, "mtu", "1420", "up")
        self.server = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.server.bind((own, 7))
        threading.Thread(target=self.serve, daemon=True).start()
        return run("wg", "show", self.name, "public-key").strip(), int(run("wg", "show", self.name, "listen-port"))

    def serve(self):
        while True:
            data, sender = self.server.recvfrom(2048)
            self.served += 1
            try:
                self.server.sendto(data, sender)
            except OSError:
                pass

    def endpoint(self, port):
        run("wg", "set", self.name, "peer", self.their_key, "endpoint", f"127.0.0.1:{port}")

    def echo(self, kind, size, ms=5000):
        self.sequence += 1
        data = bytes((self.sequence * 17 + i) & 255 for i in range(size))
        end = time.monotonic() + ms / 1000
        udp = kind == "udp"
        with socket.socket(socket.AF_INET, *((socket.SOCK_DGRAM,) if udp else
                                             (socket.SOCK_RAW, socket.IPPROTO_ICMP))) as s:
            s.bind((self.own, 0))
            message = data if udp else ping(os.getpid() & 0xffff, self.sequence, data)
            try:
                s.sendto(message, (self.theirs, 7 if udp else 0))
                while (left := end - time.monotonic()) > 0:
                    s.settimeout(left)
                    # A raw socket sees every ICMP packet, each with its IPv4 header.
                    got, sender = s.recvfrom(2048)
                    if sender[0] == self.theirs and (got == data if udp else
                                                     got[20] == 0 and got[24:] == message[4:]):
                        return "back"
            except OSError:  # late, or no endpoint to send to
                pass
        return "lost"

    def show(self):
        def last(what):
            return run("wg", "show", self.name, what).split("\n")[0].split("\t")[1:]
        port = re.search(r":(\d+)$", last("endpoints")[0])
        rx, tx = last("transfer")
        return Counts(handshake=int(last("latest-handshakes")[0]), rx=int(rx), tx=int(tx),
                      port=int(port[1]) if port else 0, served=self.served)


class Lab:
    def __init__(self, tool, peer):
        self.tool, self.peer = tool, peer
        self.children, self.lock, self.pairs = Children(), threading.Lock(), 0

    def pair(self, psk=False, peer_first=False, drop=(), wrong=None, reach=False):
        """Both sides, configured, ours started. Without an endpoint the
        peer cannot start a handshake, so we do. With peer_first our own
        initiations are lost. wrong names what one side has wrong."""
        with self.lock:
            self.pairs += 1
            index = self.pairs
        own, theirs = f"10.66.{index}.2", f"10.66.{index}.1"
        us = Us(self.children, [self.tool])
        peer = Peer(self.children, self.peer) if self.peer else KernelPeer(index)
        got = fields(us.ask("secret " + new_key()))
        stranger = fields(Us(self.children, [self.tool]).ask("secret " + new_key()))["public"] if wrong else None
        shared = new_key() if psk else "-"
        key, port = peer.config(new_key(), stranger if wrong == "ours" else got["public"], shared, theirs, own)
        us.ask(f"peer {port}")
        if peer_first:
            us.ask("drop out 1 1000")
        for fault in drop:
            us.ask("drop " + fault)
        us.key, us.address = key, port
        expected, ours = stranger if wrong == "theirs" else key, new_key() if wrong == "psk" else shared
        us.ask(f"start {expected} {ours} {own} {theirs}")
        # The engine takes no handshake until it has computed its own keys:
        # then its first initiation leaves.
        end = time.monotonic() + 10
        while not us.stat()["out1"]:
            check(time.monotonic() < end, "no initiation")
            time.sleep(0.01)
        if peer_first or reach:
            peer.endpoint(got["port"])
        return us, peer


def exchange(us, peer, sizes=SIZES):
    for size in sizes:
        for kind in ("icmp", "udp"):
            check(us.echo(kind, size) == "back", f"our {kind} echo of {size}")
            check(peer.echo(kind, size) == "back", f"the peer's {kind} echo of {size}")


def healthy(us, peer, handshakes=1, initiator=1):
    """What both sides say about a session that worked."""
    stat, show = us.stat(), peer.show()
    check(stat["up"] == 1 and stat["handshakes"] == handshakes and stat["initiator"] == initiator, f"our state {stat}")
    check(stat["bad"] == 0 and stat["extra"] == 0, f"packets inside the tunnel {stat}")
    check(abs(time.time() - show["handshake"]) < LIMIT and show["rx"] and show["tx"], f"the peer's state {show}")
    return stat, show


def we_start(lab, psk):
    us, peer = lab.pair(psk=psk)
    check(us.up(), f"no session {us.stat()}")
    exchange(us, peer)
    stat, show = healthy(us, peer)
    check(stat["out1"] == 1 and stat["in1"] == 0, f"one initiation, ours {stat}")
    check(min(show["rx"], show["tx"]) > 4 * sum(SIZES), f"transfer {show}")


def peer_starts(lab, psk):
    us, peer = lab.pair(psk=psk, peer_first=True)
    check(peer.echo("icmp", 16) == "back", f"the first echo {us.stat()}")
    exchange(us, peer)
    stat, _ = healthy(us, peer, initiator=0)
    check(stat["in1"] == 1 and stat["out2"] == 1 and stat["in2"] == 0, f"one initiation, the peer's {stat}")


def wrong_key(lab, wrong, refused):
    """No session either way, not even after a retry of ours."""
    us, peer = lab.pair(psk=wrong == "psk", wrong=wrong, reach=True)
    check(not us.up((RETRY + 2) * 1000), f"a session {us.stat()}")
    if wrong == "psk":
        stat = us.stat()
        check(stat["in2"] >= 1 and stat[f"refused{AUTH}"] >= 1, f"the peer's response refused {stat}")
    # From here only the peer starts, once Rekey-Timeout has passed since
    # it last answered us.
    us.ask("drop out 1 1000")
    time.sleep(RETRY + 0.5)
    check(us.echo("udp", 16, 500) == "none", "we sent data")
    check(peer.echo("udp", 16, 3 * RETRY * 1000) == "lost", "the peer's data came back")
    stat, show = us.stat(), peer.show()
    check(stat["up"] == 0 and stat["handshakes"] == 0 and stat["asked"] == 0 and stat["out4"] == 0, f"our state {stat}")
    check(stat["in1"] >= 1 and stat[f"refused{refused}"] >= 1, f"the reason {stat}")
    check(stat["out2"] >= 1 if wrong == "psk" else stat["out2"] == stat["in2"] == 0, f"responses {stat}")
    check(show["handshake"] == 0 and show["served"] == 0, f"the peer's state {show}")


def twice(lab):
    us, peer = lab.pair()
    check(us.up(), "no session")
    us.ask("mangle out dup 0")
    check(us.echo("udp", 100) == "back", "our echo")
    us.ask("mangle in dup 0")
    check(us.echo("udp", 101) == "back", "the answer")
    time.sleep(0.5)
    check(us.echo("udp", 102) == "back", "the echo after them")
    stat, show = healthy(us, peer)
    check(show["served"] == 3, f"the peer got {show['served']} of 3")
    check(stat[f"refused{COUNTER}"] == 1, f"our replay window {stat}")


def damaged(lab):
    us, peer = lab.pair()
    check(us.up(), "no session")
    served = 0
    # Cut by a byte and to under a header and a tag. Then a bit changed in
    # the index, the counter, the text and the tag.
    faults = (("cut 1", AUTH), ("cut 100", SIZE), ("flip 4", INDEX), ("flip 8", AUTH),
              ("flip 16", AUTH), ("flip -1", AUTH))
    for fault, reason in faults:
        us.ask("mangle out " + fault)
        check(us.echo("udp", 64, 500) == "lost", f"out {fault}: answered")
        check(us.echo("udp", 64) == "back", f"out {fault}: the next echo")
        served += 1
        check(peer.show()["served"] == served, f"out {fault}: reached the peer")
        before = us.stat()[f"refused{reason}"]
        us.ask("mangle in " + fault)
        check(us.echo("udp", 64, 500) == "lost", f"in {fault}: accepted")
        check(us.stat()[f"refused{reason}"] == before + 1, f"in {fault}: the reason {us.stat()}")
        check(us.echo("udp", 64) == "back", f"in {fault}: the next echo")
        served += 2
    healthy(us, peer)


def new_port(lab):
    us, peer = lab.pair()
    check(us.up(), "no session")
    exchange(us, peer, (64,))
    before = peer.show()["port"]
    port = int(fields(us.ask("rebind"))["port"])
    check(port != before, "the same port")
    exchange(us, peer, (64,))
    check(peer.show()["port"] == port, "the peer did not follow")
    healthy(us, peer)


def lost_message(lab, fault, peer_first, retried):
    """One handshake message lost. The side that started tries again
    after Rekey-Timeout."""
    start = time.monotonic()
    us, peer = lab.pair(peer_first=peer_first, drop=[fault])
    if peer_first:
        # The first echo waits in the peer for the session. It is itself
        # the message lost when that is the first data.
        first = peer.echo("icmp", 32, 1500 if not retried else 6 * RETRY * 1000)
        check(first == ("back" if retried else "lost"), f"the first echo {us.stat()}")
        # Until the peer's data arrives we may not send.
        check(retried or us.stat()["up"] == 0, "a session before the peer's data")
        check(peer.echo("udp", 32) == "back", f"the peer's next echo {us.stat()}")
    else:
        check(us.up(3 * RETRY * 1000), f"no session {us.stat()}")
    seconds = time.monotonic() - start
    check(seconds >= RETRY if retried else seconds < RETRY, f"{seconds:.1f} s")
    exchange(us, peer, (64,))
    stat, _ = healthy(us, peer, initiator=0 if peer_first else 1)
    # Our own retry falls due with the peer's. One that arrives while ours
    # is computed is refused, and the peer has to send another.
    tries = (2 if retried else 1) + (stat[f"refused{BUSY}"] if peer_first else 0)
    check(stat["in1" if peer_first else "out1"] == tries, f"initiations {stat}")


def rekey(lab, peer_first):
    """An echo each way four times a second until the session is replaced
    and a little longer."""
    us, peer = lab.pair(psk=True, peer_first=peer_first)
    if peer_first:
        check(peer.echo("icmp", 16) == "back", "no session")
        us.ask("drop out 1 0")
    else:
        check(us.up(), "no session")
    start, renewed, count, lost = time.monotonic(), None, 0, []
    first, ours = peer.show()["handshake"], us.stat()["out1"]
    while renewed is None or time.monotonic() < renewed + 3:
        age = time.monotonic() - start
        check(age < REKEY + 15, f"no new handshake {us.stat()}")
        kind, size = ("icmp", "udp")[count % 2], SIZES[count % len(SIZES)]
        for side, name in (us, "ours"), (peer, "the peer's"):
            if side.echo(kind, size, 3000) != "back":
                lost.append(f"{name} at {time.monotonic() - start - 3:.1f} s")
        count += 2
        if renewed is None and us.stat()["handshakes"] == 2:
            renewed = time.monotonic()
            check(age > REKEY - 2, f"a new handshake after {age:.0f} s")
        time.sleep(0.25)
    stat, show = healthy(us, peer, handshakes=2, initiator=0 if peer_first else 1)
    check(not lost, f"{len(lost)} of {count} echoes lost: {', '.join(lost[:5])}")
    check(show["handshake"] >= first + REKEY - 2, f"the peer's handshake {show}")
    check(stat["out1"] == ours + (0 if peer_first else 1), f"who started {stat}")


def under_load(lab):
    """Junk initiations keep the peer under load. It then answers ours
    with a cookie, and takes the next one only with a mac2 made from it.
    Without a cookie reply there was no load, and that shows nothing about
    our side: then once more from the start."""
    for _ in range(4):
        us, peer, up, stat = flooded(lab)
        if stat["in3"]:
            break
    check(stat["in3"], f"no cookie reply: the peer was never under load {stat}")
    # A second cookie would mean that the mac2 made from the first is wrong.
    check(up and stat["mac2"] and stat["in3"] == 1, f"no session from one cookie {stat}")
    exchange(us, peer, (64,))
    healthy(us, peer)


def flooded(lab):
    us, peer = lab.pair(drop=["out 1 1"])
    other, stop = Us(lab.children, [lab.tool]), threading.Event()
    other.ask(f"peer {us.address}")
    # Enough to pass an eighth of the peer's handshake queue, which counts
    # as load for a second, and seldom enough to leave room for ours: the
    # queue holds 1,024 in wireguard-go and 4,096 in the kernel.
    burst = 1500 if lab.peer else 4000

    def flood():
        try:
            while not stop.is_set():
                other.ask(f"flood {us.key} {burst}")
                stop.wait(0.5)
        except Failed:
            pass

    thread = threading.Thread(target=flood, daemon=True)
    thread.start()
    try:
        up = us.up(8 * RETRY * 1000)
    finally:
        stop.set()
        thread.join()
    return us, peer, up, us.stat()


def cases(quick, load):
    if load:
        yield "cookie reply under load", under_load, ()  # alone
    yield "we start", we_start, (False,)
    yield "we start, pre-shared key", we_start, (True,)
    yield "the peer starts", peer_starts, (False,)
    yield "the peer starts, pre-shared key", peer_starts, (True,)
    yield "the peer has another key for us", wrong_key, ("ours", MAC)
    yield "we have another key for the peer", wrong_key, ("theirs", STRANGER)
    yield "wrong pre-shared key", wrong_key, ("psk", AUTH)
    yield "data sent twice", twice, ()
    yield "data truncated and damaged", damaged, ()
    yield "our port changes", new_port, ()
    yield "our initiation lost", lost_message, ("out 1 1", False, True)
    yield "the peer's response lost", lost_message, ("in 2 1", False, True)
    yield "our first data lost", lost_message, ("out 4 1", False, False)
    yield "the peer's initiation lost", lost_message, ("in 1 1", True, True)
    yield "our response lost", lost_message, ("out 2 1", True, True)
    yield "the peer's first data lost", lost_message, ("in 4 1", True, False)
    if not quick:
        yield "rekey, ours", rekey, (False,)
        yield "rekey, the peer's", rekey, (True,)


def missing():
    """What the kernel peer lacks here, or None."""
    if sys.platform != "linux":
        return "the kernel peer needs Linux; --peer takes another one"
    if not hasattr(os, "unshare"):
        return "Python older than 3.12"
    for program in ("ip", "wg"):
        if not shutil.which(program):
            return f"no {program} (iproute2, wireguard-tools)"
    if os.geteuid():
        return "needs root for a network namespace; run it with sudo"
    try:
        os.unshare(os.CLONE_NEWNET)
        run("ip", "link", "set", "lo", "up")
        run("ip", "link", "add", "probe", "type", "wireguard")
        run("ip", "link", "delete", "probe")
    except (OSError, Failed) as error:
        return f"no WireGuard interface in a namespace: {error}"
    return None


def stop(number, frame):
    raise KeyboardInterrupt


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--quick", action="store_true")
    parser.add_argument("--load", action="store_true")
    parser.add_argument("--require", action="store_true")
    parser.add_argument("--peer")
    parser.add_argument("tool")
    options = parser.parse_args()
    reason = None if options.peer else missing()
    if reason:
        print(f"{'FAIL' if options.require else 'skip'}  WireGuard interop: {reason}")
        return 1 if options.require else 0
    # A crash must not leave the keys in a core file.
    resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
    for number in (signal.SIGINT, signal.SIGTERM, signal.SIGHUP):
        signal.signal(number, stop)
    lab = Lab(os.path.abspath(options.tool), shlex.split(options.peer) if options.peer else None)
    todo = list(cases(options.quick, options.load or options.peer))
    results, start = {}, time.monotonic()

    def work(name, case, arguments):
        begin, verdict = time.monotonic(), None
        try:
            case(lab, *arguments)
        except Failed as error:
            verdict = str(error)
        except Exception as error:  # a fault of the test itself
            verdict = f"{type(error).__name__} in the test, line {error.__traceback__.tb_next.tb_lineno}"
        results[name] = (verdict, time.monotonic() - begin)

    threads = [threading.Thread(target=work, args=one, daemon=True) for one in todo]
    try:
        for thread, (_, case, _) in zip(threads, todo):
            thread.start()
            if case is under_load:
                thread.join()
        for thread in threads:
            thread.join(max(0, start + LIMIT - time.monotonic()))
        done = dict(results)
    except KeyboardInterrupt:
        print("WireGuard interop: interrupted")
        return 130
    finally:
        lab.children.close()
    failures = 0
    for name, _, _ in todo:
        verdict, seconds = done.get(name, ("still running", LIMIT))
        failures += bool(verdict)
        print(f"  {name:34} {'FAIL' if verdict else 'pass'} {seconds:6.1f} s  {verdict or ''}".rstrip())
    peer = "the peer given" if options.peer else f"the kernel's, Linux {os.uname().release}"
    print(f"WireGuard interop with {peer}: {len(todo) - failures} of {len(todo)} cases pass, "
          f"{time.monotonic() - start:.0f} s")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
