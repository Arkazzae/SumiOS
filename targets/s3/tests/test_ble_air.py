"""A Bluetooth LE central against the native link layer, packet by packet.

test_ble.py talks to the host over HCI. Here the host runs on the link
layer in ble/ll.c and the central has a link layer of its own, written in
Python from the Bluetooth Core Specification (Vol 6 Part B), not from the C
code: channel selection, sequence numbers, encryption, instants and
timing. Both sides have their own drifting clock and packets are lost or
damaged on the way. Time is virtual. ble_bridge.c with the model of the
radio core, ble_core.c, is on the other end of the pipe.

The pairing, GATT and refusal tests of test_ble.py run again on top.
"""
import collections
from pathlib import Path
import random
import struct
import subprocess
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import test_ble as T
from test_ble import Central, HANDLE, ONLINE, ADVERTISING

ADV_ACCESS, ADV_CRC = 0x8E89BED6, 0x555555
T_IFS = 150
ALL = (1 << 37) - 1
SCA = (500, 250, 150, 100, 75, 50, 30, 20)

# LL control opcodes.
UPDATE, MAP, TERMINATE, ENC_REQ, ENC_RSP, START_REQ, START_RSP, UNKNOWN = range(8)
FEATURE_REQ, FEATURE_RSP, PAUSE_REQ, PAUSE_RSP, VERSION, REJECT = range(8, 14)
PARAM_REQ, REJECT_EXT, PING_REQ, PING_RSP, LENGTH_REQ, LENGTH_RSP = 15, 17, 18, 19, 20, 21
PHY_REQ, PHY_RSP, PHY_UPDATE = 22, 23, 24


# Packets on the air.
def whitening(channel):
    """Vol 6 Part B 3.2 as 127 bits, then repeated."""
    reg = [1] + [channel >> (5 - i) & 1 for i in range(6)]
    out = []
    for _ in range(127):
        bit = reg[6]
        out.append(bit)
        reg = [bit] + reg[:6]
        reg[4] ^= bit
    mask = 0
    for i in range(265 * 8):
        mask |= out[i % 127] << i
    return mask


WHITE = [whitening(c) for c in range(40)]


def whiten(channel, data):
    n = len(data)
    v = int.from_bytes(data, "little") ^ (WHITE[channel] & ((1 << 8 * n) - 1))
    return v.to_bytes(n, "little")


def _crc_table():
    # The register reversed, so that octets go in least significant bit first.
    poly = int(f"{0x00065B:024b}"[::-1], 2)
    table = []
    for i in range(256):
        for _ in range(8):
            i = i >> 1 ^ (poly if i & 1 else 0)
        table.append(i)
    return table


CRC = _crc_table()


def crc(init, data):
    r = int(f"{init:024b}"[::-1], 2)
    for b in data:
        r = r >> 8 ^ CRC[(r ^ b) & 0xFF]
    return r.to_bytes(3, "little")


def frame(access, init, channel, pdu):
    return struct.pack("<I", access) + whiten(channel, pdu + crc(init, pdu))


def unframe(access, init, channel, raw):
    assert raw[:4] == struct.pack("<I", access), raw.hex()
    body = whiten(channel, raw[4:])
    pdu = body[:-3]
    return pdu if crc(init, pdu) == body[-3:] and len(pdu) == pdu[1] + 2 else None


def air_us(raw):
    return 8 * (len(raw) + 1)


# AES-CCM (Vol 6 Part E). AES with tables, checked against test_ble.aes.
_X2 = [T._gmul(v, 2) for v in range(256)]
_MIX = []
for _r in range(4):
    _t = []
    for _v in range(256):
        _s = T.SBOX[_v]
        _c = [_X2[_s], _s, _s, _X2[_s] ^ _s]
        _t.append(int.from_bytes(bytes(_c[-_r:] + _c[:-_r] if _r else _c), "big"))
    _MIX.append(_t)
_KEYS = {}


def _schedule(key):
    rk = [int.from_bytes(key[i:i + 4], "big") for i in range(0, 16, 4)]
    rcon = 1
    while len(rk) < 44:
        t = rk[-1]
        if len(rk) % 4 == 0:
            t = (t << 8 | t >> 24) & 0xFFFFFFFF
            t = int.from_bytes(bytes(T.SBOX[b] for b in t.to_bytes(4, "big")), "big") ^ rcon << 24
            rcon = _X2[rcon]
        rk.append(rk[-4] ^ t)
    return rk


def aes(key, block):
    if key not in _KEYS:
        _KEYS[key] = _schedule(key)
    rk = _KEYS[key]
    s = [int.from_bytes(block[4 * i:4 * i + 4], "big") ^ rk[i] for i in range(4)]
    a, b, c, d = _MIX
    for r in range(1, 10):
        s = [a[s[i] >> 24] ^ b[s[(i + 1) % 4] >> 16 & 255] ^ c[s[(i + 2) % 4] >> 8 & 255] ^
             d[s[(i + 3) % 4] & 255] ^ rk[4 * r + i] for i in range(4)]
    box, out = T.SBOX, b""
    for i in range(4):
        w = (box[s[i] >> 24] << 24 | box[s[(i + 1) % 4] >> 16 & 255] << 16 |
             box[s[(i + 2) % 4] >> 8 & 255] << 8 | box[s[(i + 3) % 4] & 255])
        out += (w ^ rk[40 + i]).to_bytes(4, "big")
    return out


def xor(a, b):
    return bytes(x ^ y for x, y in zip(a, b))


def ccm(key, iv, counter, central, header, data, opening=False):
    nonce = (counter | central << 39).to_bytes(5, "little") + iv
    def stream(text):
        return b"".join(xor(text[i:i + 16], aes(key, b"\x01" + nonce + struct.pack(">H", i // 16 + 1)))
                        for i in range(0, len(text), 16))
    def mac(text):
        x = aes(key, b"\x49" + nonce + struct.pack(">H", len(text)))
        x = aes(key, xor(x, bytes([0, 1, header & 0xE3]) + bytes(13)))
        for i in range(0, len(text), 16):
            x = aes(key, xor(x, text[i:i + 16].ljust(16, b"\0")))
        return xor(x[:4], aes(key, b"\x01" + nonce + bytes(2)))
    if not opening:
        return stream(data) + mac(data)
    text = stream(data[:-4])
    return text if mac(text) == data[-4:] else None


def used(chmap):
    return bin(chmap).count("1")


def remap(chmap, index):
    return [c for c in range(37) if chmap >> c & 1][index]


def csa1(unmapped, chmap):
    return unmapped if chmap >> unmapped & 1 else remap(chmap, unmapped % used(chmap))


def csa2(access, counter, chmap):
    ident = (access >> 16) ^ (access & 0xFFFF)
    v = counter ^ ident
    for _ in range(3):
        v = int(f"{v >> 8:08b}"[::-1], 2) << 8 | int(f"{v & 255:08b}"[::-1], 2)
        v = (17 * v + ident) & 0xFFFF
    v ^= ident
    return v % 37 if chmap >> (v % 37) & 1 else remap(chmap, used(chmap) * v >> 16)


class Link:
    """The central's side of one connection. Times are the central's."""

    def __init__(self, air, anchor, access, init, interval, latency, timeout, chmap, hop, second):
        self.air, self.anchor = air, anchor
        self.access, self.init = access, init
        self.interval, self.latency, self.timeout = interval, latency, timeout
        self.chmap, self.hop, self.second = chmap, hop, second
        self.counter, self.unmapped = 0, hop % 37
        self.pending = {}
        self.sn = self.nesn = 0
        self.queue = collections.deque()  # (LLID, payload)
        self.flight = None                # The PDU sent and not acknowledged.
        self.heard = anchor
        self.closing = None               # Our own LL_TERMINATE_IND is queued.
        self.reason = None                # Why the peripheral ended the link.
        self.control = []                 # Control PDUs received.
        self.data = []                    # Data PDUs received.
        self.key = self.iv = None
        self.enc_tx = self.enc_rx = False
        self.tx_count = self.rx_count = 0
        self.skd = b""
        self.wait_key = self.encrypted = False
        self.hold_key = True
        self.quiet = 0                    # Finished events with nothing in them.
        self.events = self.answered = 0
        self.longest = 27
        self.drop_answers = False
        self.why = None                   # Why our side ended it.
        self.silent = 0                   # Events without an answer.

    def channel(self):
        if self.second:
            return csa2(self.access, self.counter, self.chmap)
        return csa1(self.unmapped, self.chmap)

    def next(self):
        """After an event, heard or not."""
        self.counter = (self.counter + 1) & 0xFFFF
        self.unmapped = (self.unmapped + self.hop) % 37
        self.anchor += self.interval * 1250
        change = self.pending.pop(self.counter, None)
        if change and change[0] == MAP:
            self.chmap = change[1]
        elif change:
            size, offset, self.interval, self.latency, self.timeout = change[1:]
            self.anchor += offset * 1250 + self.air.rng.uniform(0, size * 1250)
            self.heard = max(self.heard, self.anchor)
        self.events += 1

    def send(self, opcode, params=b""):
        self.queue.append((3, bytes([opcode]) + params))

    def pdu(self):
        if not self.flight:
            llid, body = self.queue.popleft() if self.queue else (1, b"")
            if body and self.enc_tx:
                body = ccm(self.key, self.iv, self.tx_count, True, llid, body)
                self.tx_count += 1
            self.flight = (llid, body)
        llid, body = self.flight
        self.md = bool(self.queue)
        return bytes([llid | self.nesn << 2 | self.sn << 3 | self.md << 4, len(body)]) + body

    def receive(self, pdu):
        """A PDU with a good CRC. True if the event may go on."""
        head, body = pdu[0], pdu[2:]
        self.answered += 1
        assert not head & 0xE0, "RFU bits and no constant tone"
        assert (head & 3) != 0
        if (head >> 2 & 1) != self.sn:
            self.sn ^= 1
            self.flight = None
        if (head >> 3 & 1) == self.nesn:
            self.nesn ^= 1
            if body:
                self.quiet = 0
                if self.enc_rx:
                    text = ccm(self.key, self.iv, self.rx_count, False, head, body, opening=True)
                    assert text is not None, "MIC"
                    self.rx_count += 1
                    body = text
                assert len(body) <= self.longest, "longer than we accept"
                if head & 3 == 3:
                    self.on_control(body)
                else:
                    self.data.append(body)
                    self.air.fragment(head & 3, body)
            else:
                assert head & 3 == 1, "an empty PDU has LLID 1"
        return bool(head & 0x10) or self.md

    def on_control(self, body):
        self.control.append(body)
        op = body[0]
        if op == TERMINATE:
            self.reason = body[1]
        elif op == ENC_RSP:
            self.skd = self.skd_c + body[1:9]
            self.iv = self.iv_c + body[9:13]
        elif op == START_REQ:
            self.wait_key = True
            if self.key_ltk is not None:
                self.start()
        elif op == START_RSP:
            assert self.enc_tx
            self.encrypted = True
        elif op == PAUSE_RSP:
            self.enc_tx = self.enc_rx = self.encrypted = False
            self.send(PAUSE_RSP)
            self.send(ENC_REQ, self.request)

    # Encryption, 5.1.3. The LTK is an integer.
    def encrypt(self, rand, ediv, ltk=None):
        rng = self.air.rng
        self.skd_c, self.iv_c = rng.randbytes(8), rng.randbytes(4)
        self.key_ltk = ltk
        self.request = rand + struct.pack("<H", ediv) + self.skd_c + self.iv_c
        self.wait_key = False
        if self.encrypted:
            self.send(PAUSE_REQ)
        else:
            self.send(ENC_REQ, self.request)

    def start(self, ltk=None):
        """Our LL_START_ENC_RSP, encrypted with SK = e(LTK, SKD)."""
        ltk = self.key_ltk if ltk is None else ltk
        self.key = aes(ltk.to_bytes(16, "big"), self.skd[::-1])
        self.enc_tx = self.enc_rx = True
        self.tx_count = self.rx_count = 0
        self.wait_key = False
        self.send(START_RSP)


class Air(T.Bridge):
    """The bridge with a link layer, and the time and the air around it."""

    options = {}

    def __init__(self, *_, **__):
        o = dict(loss=0, corrupt=0, central_ppm=0, ppm=0, sca=7, clock=0, second=True, seed=1,
                 hop=9)
        o.update(Air.options)
        for name, value in o.items():
            setattr(self, name, value)
        self.rng = random.Random(self.seed)
        self.t = 0.0  # True microseconds.
        self.proc = subprocess.Popen([str(T.BRIDGE), "air", str(self.clock)], stdin=subprocess.PIPE,
                                     stdout=subprocess.PIPE)
        self.commands, self.pdus, self.acl = [], [], []
        self.rx, self.rx_want = b"", None
        self.link = None
        self.last = None        # The link that ended.
        self.request = None     # CONNECT_IND to send.
        self.scan = None        # SCAN_REQ to send.
        self.adverts = []       # (true time, channel, PDU) seen.
        self.responses = []
        self.packets = []
        self.event_now = (0,) * 6
        self.raw = b""

    # Clocks. The peripheral's runs at 1 + ppm, the central's at 1 + central_ppm.
    def local(self, t):
        return int(t * (1 + self.ppm * 1e-6)) + self.clock & 0xFFFFFFFF

    def true(self, local):
        d = (local - self.local(self.t)) & 0xFFFFFFFF
        if d >= 1 << 31:
            d -= 1 << 32
        return self.t + d / (1 + self.ppm * 1e-6)

    def true_of_central(self, c):
        return c / (1 + self.central_ppm * 1e-6)

    def central(self, t):
        return t * (1 + self.central_ppm * 1e-6)

    # The pipe.
    def send(self, kind, payload=b""):
        assert kind != "H", "HCI has no place here"
        self.proc.stdin.write(kind.encode() + struct.pack("<H", len(payload)) + payload)
        self.proc.stdin.flush()
        result = None
        while True:
            kind_out = self._read(1)
            data = self._read(struct.unpack("<H", self._read(2))[0])
            if kind_out == b"Z":
                self.wait = struct.unpack("<I", data)[0]
                return result
            if kind_out == b"H":
                if data[0] == 1:
                    self.commands.append((struct.unpack("<H", data[1:3])[0], data[4:]))
            elif kind_out == b"X":
                result = (struct.unpack("<I", data[:4])[0], data[4], data[5:])
            elif kind_out == b"N":
                self.event_now = struct.unpack("<BBBIII", data)
            else:
                result = data

    def state(self):
        s = self.send("V")
        return dict(state=s[0], reason=s[1], encryption=s[2], queued=s[3])

    def fragment(self, llid, body):
        """L2CAP reassembly of what the peripheral sent."""
        if llid == 2:
            assert self.rx_want is None, "a start inside a PDU"
            self.rx = body
        else:
            assert self.rx_want is not None
            self.rx += body
        self.rx_want = 1 << 20
        if len(self.rx) >= 4:
            self.rx_want = 4 + struct.unpack("<H", self.rx[:2])[0]
            assert len(self.rx) <= self.rx_want
            if len(self.rx) == self.rx_want:
                self.pdus.append((struct.unpack("<H", self.rx[2:4])[0], self.rx[4:]))
                self.rx_want = None

    def done(self):
        """Ends the running event, unless the host has just stopped it."""
        if self.event_now[2]:
            self.send("D")

    # Time.
    def goto(self, t):
        self.t = max(self.t, t)
        self.send("G", struct.pack("<I", self.local(self.t)))

    def step(self, until):
        """One radio event of either side. False when none is left before `until`."""
        kind, channel, _, start, window, _ = self.event_now
        t_radio = self.true(start) if kind else float("inf")
        t_link = self.true_of_central(self.link.anchor) if self.link else float("inf")
        if min(t_radio, t_link) > until:
            self.goto(until)
            return False
        if t_link < t_radio:
            self.t = max(self.t, t_link)
            self.unheard()
        elif kind == 1:
            self.advertising(t_radio)
        else:
            self.t = t_radio
            self.send("L")
            if self.link and self.local(t_link) - start & 0xFFFFFFFF <= window:
                self.heard_event(t_link, channel)
            else:
                self.t = t_radio + window
                self.goto(self.t)
                self.done()
        return True

    def finish(self, reason=None):
        if self.link:
            self.last, self.link = self.link, None
            self.last.why = reason
            self.rx, self.rx_want = b"", None

    def unheard(self):
        link = self.link
        link.pdu()
        link.next()
        self.supervise()

    def supervise(self):
        link = self.link
        if not link:
            return
        if not link.answered and link.events >= 6:
            self.finish("never started")
        elif link.anchor - link.heard > link.timeout * 10000:
            self.finish("timeout")
        elif (link.closing is not None and not link.flight and
              not any(b[:1] == bytes([TERMINATE]) for _, b in link.queue)):
            self.finish("closed")
        elif link.reason is not None and link.silent >= 3:
            self.finish("peer")

    def damage(self, raw):
        """None if lost, else the packet, perhaps with a wrong bit after the
        access address."""
        if self.rng.random() < self.loss:
            return None
        if self.rng.random() < self.corrupt:
            raw = bytearray(raw)
            raw[self.rng.randrange(4, len(raw))] ^= 1 << self.rng.randrange(8)
            raw = bytes(raw)
        return raw

    def heard_event(self, t, channel):
        link = self.link
        right = link.channel()
        assert right == channel, f"event {link.counter}: channel {channel}, not {right}"
        link.silent += 1
        while True:
            pdu = link.pdu()
            raw = frame(link.access, link.init, channel, pdu)
            sent = self.damage(raw)
            end = t + air_us(raw)
            answer = None
            if sent is not None:
                answer = self.send("A", struct.pack("<IB", self.local(t), channel) + sent)
            self.t = max(self.t, end)
            if answer is None:
                break
            when, ch, back = answer
            assert ch == channel
            assert abs(self.true(when) - end - T_IFS) < 3, "T_IFS"
            t = end + T_IFS + air_us(back)
            self.t = t
            back = self.damage(back)
            if back is None or link.drop_answers:
                break
            got = unframe(link.access, link.init, channel, back)
            if got is None:
                break
            link.silent = 0
            link.heard = link.anchor
            more = link.receive(got)
            if self.link is not link:
                break
            if not more:
                if not pdu[1] and not got[1] and not link.queue and not link.flight:
                    link.quiet += 1
                break
            t += T_IFS
            next_anchor = self.true_of_central(link.anchor + link.interval * 1250)
            if t + 2500 + 8 * 265 * (link.longest > 27) > next_anchor:
                break
        self.goto(self.t)
        self.done()
        link.next()
        self.supervise()

    def advertising(self, t):
        self.t = t
        when, channel, raw = self.send("L")
        pdu = unframe(ADV_ACCESS, ADV_CRC, channel, raw)
        assert pdu is not None
        self.adverts.append((t, channel, pdu))
        end = t + air_us(raw)
        if self.scan:
            reply = self.send("A", struct.pack("<IB", self.local(end + T_IFS), channel) +
                              frame(ADV_ACCESS, ADV_CRC, channel, self.scan))
            if reply:
                self.responses.append(unframe(ADV_ACCESS, ADV_CRC, channel, reply[2]))
            self.scan = None
        elif self.request:
            pdu, make = self.request
            raw = frame(ADV_ACCESS, ADV_CRC, channel, pdu)
            sent = self.damage(raw)
            if sent is not None:
                self.send("A", struct.pack("<IB", self.local(end + T_IFS), channel) + sent)
            end += T_IFS + air_us(raw)
            self.t = end
            self.request = None
            if make:
                self.link = make(self.central(end))
        self.goto(max(self.t, end))
        self.done()

    def run(self, us):
        until = self.t + us
        while self.step(until):
            pass

    def run_while(self, condition, limit=60e6):
        until = self.t + limit
        while condition():
            assert self.step(until), "nothing happened in time"

    def settle(self):
        """Until both sides have nothing left to say."""
        if not self.link:
            self.goto(self.t)
            return
        link = self.link
        link.quiet = 0
        self.run_while(lambda: self.link is link and link.quiet < 2)

    # Connections.
    def connect_pdu(self, address, kind=1, interval=24, latency=0, timeout=400, chmap=ALL, window=2,
                    offset=3, access=None, to=None, **override):
        access = 0x50655DAB if access is None else access
        init = self.rng.getrandbits(24)
        to = to or self.adverts[-1][2][2:8]
        fields = dict(window=window, offset=offset, interval=interval, latency=latency,
                      timeout=timeout, chmap=chmap, hop=self.hop, sca=self.sca, header=0)
        fields.update(override)
        f = fields
        body = (address[::-1] + to + struct.pack("<I", access) + init.to_bytes(3, "little") +
                struct.pack("<BHHHH", f["window"], f["offset"], f["interval"], f["latency"], f["timeout"]) +
                f["chmap"].to_bytes(5, "little") + bytes([f["hop"] | f["sca"] << 5]))
        head = (5 | self.second << 5 | kind << 6 | 1 << 7) ^ f["header"]
        def make(end):
            start = end + 1250 + offset * 1250
            return Link(self, start + self.rng.uniform(0, window * 1250), access, init, interval, latency,
                        timeout, chmap, self.hop, self.second)
        return bytes([head, len(body)]) + body, make

    def join(self, address, **options):
        """Connects at an advertisement, like a central that has scanned, and
        again if the CONNECT_IND was lost."""
        link = None
        while not link or link.why == "never started":
            self.run_while(lambda: self.event_now[0] != 1)
            for _ in range(1 + self.rng.randrange(3)):
                self.step(float("inf"))
            self.request = self.connect_pdu(address, **options)
            self.run_while(lambda: self.request)
            link = self.link
            self.settle()

    # HCI as test_ble.py uses it, turned into link layer traffic.
    def le_event(self, sub, params):
        if sub == 0x0A:  # The host resolves addresses itself here.
            sub, params = 0x01, params[:4] + b"\x01" + params[17:23] + params[23:]
        if sub == 0x01:
            interval, latency, timeout = struct.unpack("<HHH", params[11:17])
            self.join(params[5:11][::-1], kind=params[4] & 1, interval=interval, latency=latency,
                      timeout=timeout)
        elif sub == 0x05:
            link = self.link
            if link:
                before = len(self.commands)
                link.encrypt(params[2:10], struct.unpack("<H", params[10:12])[0])
                self.run_while(lambda: self.link is link and not any(
                    o in (0x201A, 0x201B) for o, _ in self.commands[before:]))
                self.run_while(lambda: self.link is link and not link.wait_key and
                               not any(p[0] == REJECT for p in link.control[-1:]))
        else:
            raise AssertionError(sub)

    def event(self, code, params):
        link = self.link
        if code == 0x05:
            if link:
                link.closing = params[3]
                link.send(TERMINATE, bytes([params[3]]))
                self.run_while(lambda: self.link)
            self.goto(self.t)
            self.run(5000)
        elif code == 0x08 and link:
            if params[0]:
                assert link.control[-1] == bytes([REJECT, params[0]])
            else:
                # Both hosts have shown the same LTK by now.
                link.start(T.num(self.last_ltk))
                self.run_while(lambda: self.link is link and not link.encrypted)
            self.settle()

    def take(self, opcode):
        found = super().take(opcode)
        if opcode == 0x201A and found:
            self.last_ltk = found[-1][2:]
        return found

    def call(self, payload):
        r = self.send("C", payload)
        self.settle()
        return r

    def advance(self, ms):
        self.run(ms * 1000)

    def acl_out(self, cid, payload, piece=None, flushable=True):
        if not self.link:
            return
        pdu = struct.pack("<HH", len(payload), cid) + payload
        size = min(piece or 27, 27)
        for i in range(0, len(pdu), size):
            self.link.queue.append((1 if i else 2, pdu[i:i + size]))
        self.settle()


T.Bridge = Air


class Base(T.Base):
    options = {}

    def setUp(self):
        Air.options = self.options
        super().setUp()


def again(cls, *skip, **options):
    """A class of test_ble.py over the air, without the tests that need HCI."""
    body = {name: None for name in skip}
    body["options"] = options
    return type(cls.__name__ + "Air" + "".join(options and ["Bad"] or []), (Base, cls), body)


# Over a perfect link, then with loss, damage, drift and algorithm 1.
BAD = dict(loss=0.1, corrupt=0.1, central_ppm=-240, ppm=95, sca=1, second=False, clock=0xFFF00000,
           seed=5)
PairingAir = again(T.Pairing, "test_identity_from_resolving_list", "test_legacy_pairing_and_reconnect")
PairingBad = again(T.Pairing, "test_identity_from_resolving_list", "test_legacy_pairing_and_reconnect",
                   **BAD)
RefusalsAir = again(T.Refusals)
ServiceAir = again(T.Service, "test_parameter_update_falls_back_to_l2cap",
                   "test_flow_control_and_fragments")
ServiceBad = again(T.Service, "test_parameter_update_falls_back_to_l2cap",
                   "test_flow_control_and_fragments", **BAD)


class LinkBase(Base):
    """A bonded central, whose link layer the tests below drive directly."""

    def online_link(self, **options):
        if not hasattr(self, "c"):
            self.c = self.paired()
            self.c.exchange_mtu(247)
            self.c.discover()
            self.keyboard = self.c.handles(0x2A4D)[0]
            self.assertEqual(self.c.write(self.c.cccd_of(self.keyboard), b"\x01\x00"), b"\x13")
            self.c.disconnect()
        self.b.join(self.c.address, **options)
        self.c.mtu = 23
        self.link = self.b.link
        self.assertIsNotNone(self.link)
        self.secure()
        self.b.pdus.clear()
        return self.link

    def secure(self):
        link = self.b.link
        link.encrypt(self.c.rand, self.c.ediv, self.c.ltk)
        self.b.run_while(lambda: self.b.link is link and not (link.encrypted and not link.queue))
        self.b.settle()
        self.assertEqual(self.b.facts()["state"], ONLINE)

    def exchange(self, opcode, params=b""):
        """A control PDU and what came back."""
        n = len(self.link.control)
        self.link.send(opcode, params)
        self.b.settle()
        return self.link.control[n:]

    def key(self, code):
        report = bytes([0, 0, code, 0, 0, 0, 0, 0])
        self.assertEqual(self.b.send("C", b"k\x01" + report), b"\x01")
        return report

    def typed(self):
        reports = [p[3:] for cid, p in self.b.pdus if cid == 4 and p[0] == 0x1B]
        self.b.pdus.clear()
        return reports

    def assertAlive(self):
        self.assertIsNotNone(self.b.link, self.b.last and self.b.last.why)
        report = self.key(4)
        self.b.settle()
        self.assertIn(report, self.typed())
        self.key(0)
        self.b.settle()
        self.b.pdus.clear()
        self.assertEqual(self.b.facts()["state"], ONLINE)

    def assertEnded(self, reason):
        self.b.run_while(lambda: self.b.event_now[0] == 2 or self.b.state()["state"] == 3)
        self.assertEqual(self.b.state()["reason"], reason)
        self.b.goto(self.b.t)
        self.assertEqual(self.b.facts()["state"], ADVERTISING)


class Link_Primitives(unittest.TestCase):
    def test_vectors(self):
        """Vol 6 Part C: the central's own functions first."""
        for i in range(20):
            k, p = random.randbytes(16), random.randbytes(16)
            self.assertEqual(aes(k, p), T.aes(k, p))
        self.assertEqual([csa2(ADV_ACCESS, n, ALL) for n in range(4)], [25, 20, 6, 21])
        key = bytes.fromhex("99ad1b5226a37e3e058e3b8e27c2c666")
        iv = bytes.fromhex("24abdcbabebaafde")
        self.assertEqual(ccm(key, iv, 0, True, 0x0F, b"\x06").hex(), "9fcda7f448")
        self.assertEqual(ccm(key, iv, 0, False, 0x07, b"\x06").hex(), "a34c13a415")
        pdu = bytes.fromhex("16050102030405")
        self.assertEqual(frame(0xAA08192B, 0xC4C181, 16, pdu)[4:],
                         bytes(int(b[::-1], 2) for b in ("01100011 11011001 01001010 10001100 11011011 "
                               "01111101 10111001 10110010 00101111 10011000").split()))


class LinkAdvertising(LinkBase):
    def test_events_and_responses(self):
        b = self.b
        b.run(3e6)
        seen = b.adverts
        self.assertEqual([c for _, c, _ in seen[:6]], [37, 38, 39] * 2)
        starts = [t for t, c, _ in seen if c == 37]
        gaps = [y - x for x, y in zip(starts, starts[1:])]
        # 30 ms and a random delay of up to 10 ms (4.4.2.2).
        self.assertGreaterEqual(min(gaps), 30000 - 1)
        self.assertLessEqual(max(gaps), 40000 + 1)
        self.assertGreater(max(gaps) - min(gaps), 5000)
        self.assertGreater(len(set(round(g) for g in gaps)), len(gaps) // 2)
        for (t, _, _), (u, _, _) in zip(seen, seen[1:]):
            self.assertGreater(u - t, 1228)
        pdu = seen[0][2]
        self.assertEqual(pdu[0], 0x60, "ADV_IND, algorithm 2, a random address")
        self.assertEqual(pdu[2:8], self.address[::-1])
        self.assertEqual(T.adv_fields(pdu[8:])[0x09], b"Cardputer")
        scanner = bytes(range(6))
        b.scan = bytes([0x83 | 0x40, 12]) + scanner + pdu[2:8]
        b.run_while(lambda: b.scan)
        self.assertEqual(b.responses, [bytes([0x44, 6]) + pdu[2:8]])
        b.scan = bytes([0x83, 12]) + scanner + bytes(6)
        b.run_while(lambda: b.scan)
        self.assertEqual(len(b.responses), 1, "for someone else")
        b.run(1e6)
        self.assertGreater(len(b.adverts), len(seen) // 2)

    def test_connect_ind_is_checked(self):
        b = self.b
        b.run(50000)
        who = bytes.fromhex("d1d2d3d4d5d6")
        bad = [dict(window=0), dict(window=9), dict(interval=5), dict(interval=3201, timeout=3200),
               dict(window=6, interval=6), dict(offset=25), dict(latency=500, timeout=3200, interval=6),
               dict(timeout=9, interval=6), dict(timeout=3201), dict(timeout=12, interval=24, latency=1),
               dict(hop=4), dict(hop=17), dict(hop=0), dict(chmap=0), dict(chmap=1 << 36),
               dict(chmap=7 << 37 | 1), dict(access=ADV_ACCESS), dict(access=ADV_ACCESS ^ 0x100),
               dict(to=bytes(6)), dict(header=0x80), dict(header=1)]
        for options in bad:
            pdu, _ = b.connect_pdu(who, **options)
            b.request = (pdu, None)
            b.run_while(lambda: b.request)
            self.assertEqual(b.state()["state"], 1, options)
        good, _ = b.connect_pdu(who)
        for size in (0, 1, 12, 33, 35, 37):
            pdu = bytes([good[0], size]) + (good[2:] + bytes(8))[:size]
            b.request = (pdu, None)
            b.run_while(lambda: b.request)
            self.assertEqual(b.state()["state"], 1, size)
        b.call(b"p")
        c = Central(b, who)
        c.connect()
        self.assertEqual(c.take_pdus(6), [b"\x0b\x0d"])

    def test_link_that_never_starts(self):
        b = self.b
        b.run(50000)
        b.request = (b.connect_pdu(bytes.fromhex("d1d2d3d4d5d6"))[0], None)
        b.run_while(lambda: b.request)
        t = b.t
        self.assertEqual(b.state()["state"], 2)
        self.assertEnded(0x3E)
        self.assertLess(b.t - t, 6 * 30000 + 20000, "six events")


class LinkTiming(LinkBase):
    def test_drift_loss_and_both_algorithms(self):
        """Reports and requests get through in order, whatever the clocks do."""
        for i, (second, central, ours, sca, clock) in enumerate((
                (True, 490, -95, 0, 0), (False, -490, 95, 0, 0xFFFF0000), (True, 20, -100, 7, 0xFFFFF000),
                (False, 0, 0, 7, 5))):
            for interval, latency in ((6, 0), (24, 4), (800, 0)):
                with self.subTest(i=i, interval=interval, latency=latency):
                    if hasattr(self, "c"):
                        del self.c
                    self.b.close()
                    Air.options = dict(second=second, central_ppm=central, ppm=ours, sca=sca, clock=clock,
                                       loss=0.15, corrupt=0.1, seed=i, hop=5 + 3 * i)
                    self.b = Air()
                    self.b.call(b"i")
                    self.b.call(b"n")
                    self.address = self.b.take(0x2005)[-1][::-1]
                    chmap = ALL if i % 2 else 0x1E0060_0600
                    self.online_link(interval=interval, latency=latency, timeout=3200, chmap=chmap)
                    want = [self.key(k) for k in range(1, 30)]
                    self.b.settle()
                    self.assertEqual(self.typed(), want)
                    r = self.c.read(self.c.handles(0x2A4B)[0])
                    self.assertEqual(r[1:], T.release_map())

    def test_only_loss_widens_the_window(self):
        self.online_link(interval=80)
        b = self.b
        wide = []
        for _ in range(10):
            wide.append(b.event_now[4])
            b.loss = 1
            b.step(float("inf"))
        # 2 * (120 ppm of one more 100 ms each time + 16 us).
        self.assertEqual(wide, [2 * (12 * n + 16) for n in range(1, 11)])
        b.loss = 0
        b.settle()
        self.assertEqual(b.event_now[4], 2 * (12 + 16))

    def test_supervision_timeout(self):
        self.online_link(interval=24, timeout=100)
        b = self.b
        b.settle()
        b.loss = 1
        t = b.t
        self.assertEnded(0x08)
        self.assertLess(abs(b.t - t - 1e6), 70000)
        self.assertEqual(b.last.why, "timeout")

    def test_latency_saves_events_and_a_key_does_not_wait(self):
        link = self.online_link(interval=12, latency=30, timeout=400)
        b = self.b
        b.settle()
        events, answered = link.events, link.answered
        b.run(6e6)
        heard = (link.answered - answered) / (link.events - events)
        self.assertLess(heard, 1.2 / 31)
        self.assertGreater(heard, 0.8 / 31)
        worst = 0
        for code in range(4, 24):
            b.run(b.rng.uniform(50000, 400000))
            t = b.t
            self.key(code)
            b.run_while(lambda: not b.pdus)
            worst = max(worst, b.t - t)
            self.typed()
        self.assertLess(worst, 15000 + 2000, "the next event")
        # A lost event ends the sleeping until a packet arrives (4.5.1).
        b.settle()
        b.run(1e6)
        starts = [b.event_now[3]]
        b.loss = 1
        while len(starts) < 3:
            b.step(float("inf"))
            if b.event_now[3] != starts[-1]:
                starts.append(b.event_now[3])
        self.assertLess(starts[2] - starts[1], 15000)
        b.loss = 0
        self.assertAlive()

    def test_event_counter_wraps(self):
        """65536 events, then a change sent before the wrap for after it."""
        for second in (True, False):
            self.b.second = second
            link = self.online_link(interval=6, latency=400, timeout=3200)
            self.b.run_while(lambda: link.counter < 65000, 1e9)
            link.queue.append((3, bytes([MAP]) + (0x1F0F0F0F0F).to_bytes(5, "little") +
                               struct.pack("<H", 100)))
            link.pending[100] = (MAP, 0x1F0F0F0F0F)
            self.b.run_while(lambda: link.counter != 110, 1e9)
            self.assertEqual(link.chmap, 0x1F0F0F0F0F)
            self.assertAlive()
            self.c.disconnect()

    def test_missed_events(self):
        """Something else had the radio: the link goes on."""
        link = self.online_link()
        b = self.b
        for _ in range(10):
            b.run_while(lambda: not b.event_now[0])
            b.goto(b.true(b.event_now[3]) - 100)
            b.send("M")
            b.step(float("inf"))
            b.step(float("inf"))
        self.assertAlive()
        self.assertIs(b.link, link)


class LinkControl(LinkBase):
    def update(self, instant, window=2, offset=5, interval=40, latency=2, timeout=300, real=True):
        link = self.link
        instant &= 0xFFFF
        link.send(UPDATE, struct.pack("<BHHHHH", window, offset, interval, latency, timeout, instant))
        if real:
            link.pending[instant] = (UPDATE, window, offset, interval, latency, timeout)

    def test_answers(self):
        self.online_link()
        x = self.exchange
        self.assertEqual(x(FEATURE_REQ, b"\xff" * 8), [bytes([FEATURE_RSP, 0x31, 0x40]) + bytes(6)])
        self.assertEqual(x(FEATURE_REQ, b"\x01" + bytes(7)), [bytes([FEATURE_RSP, 0x01, 0x40]) + bytes(6)])
        self.assertEqual(x(VERSION, bytes([12, 1, 2, 3, 4])), [bytes([VERSION, 13, 255, 255, 0, 0])])
        self.assertEqual(x(VERSION, bytes([12, 1, 2, 3, 4])), [], "once in a connection")
        self.assertEqual(x(PING_REQ), [bytes([PING_RSP])])
        r = x(LENGTH_REQ, struct.pack("<HHHH", 251, 2120, 251, 2120))[0]
        self.assertEqual(r[0], LENGTH_RSP)
        rx, rx_time, tx, tx_time = struct.unpack("<HHHH", r[1:])
        self.assertIn(rx, (27, 251))
        self.assertEqual((rx_time, tx, tx_time), ((rx + 14) * 8, 27, 328))
        self.assertEqual(x(PHY_REQ, b"\x07\x07"), [bytes([PHY_RSP, 1, 1])])
        self.assertEqual(x(PHY_UPDATE, bytes(4)), [])
        for op in (PARAM_REQ, 0x0E, 0x10, 0x1A, 0x1D, 0x1F, 0x23, 0x26, 0x2A, 0x99, 0xFF, ENC_RSP, START_REQ):
            self.assertEqual(x(op, bytes(23)), [bytes([UNKNOWN, op])])
        for op in (UNKNOWN, REJECT, REJECT_EXT, FEATURE_RSP, PING_RSP, LENGTH_RSP, START_RSP, PAUSE_RSP):
            self.assertEqual(x(op, bytes(9)), [], "no answer to an answer")
        self.assertEqual(x(ENC_REQ, bytes(22)), [bytes([REJECT, 0x24])], "already encrypted")
        self.assertAlive()

    def test_longest_data(self):
        """PDUs as long as LL_LENGTH_RSP allows, under loss."""
        link = self.online_link()
        r = self.exchange(LENGTH_REQ, struct.pack("<HHHH", 251, 2120, 251, 2120))[0]
        longest = struct.unpack("<H", r[1:3])[0]
        self.b.loss = self.b.corrupt = 0.1
        pdu = struct.pack("<HHB", 240, 4, 0x52) + bytes(239)
        for _ in range(5):
            for i in range(0, len(pdu), longest):
                link.queue.append((1 if i else 2, pdu[i:i + longest]))
        self.b.settle()
        self.b.loss = self.b.corrupt = 0
        self.assertAlive()

    def test_wrong_lengths(self):
        self.online_link()
        want = {UPDATE: 12, MAP: 8, TERMINATE: 2, FEATURE_REQ: 9, VERSION: 6, LENGTH_REQ: 9, PHY_REQ: 3}
        for op, size in want.items():
            for n in range(1, size):
                self.assertEqual(self.exchange(op, bytes(n - 1)), [bytes([UNKNOWN, op])], (op, n))
        # Nor is what an older PDU left in the buffer taken for the missing part.
        far = struct.pack("<H", (self.link.counter + 20000) & 0xFFFF)
        for op, params in ((UPDATE, struct.pack("<BHHHH", 2, 5, 40, 2, 300) + far),
                           (MAP, ALL.to_bytes(5, "little") + far)):
            for n in range(len(params)):
                for _ in range(4):
                    self.assertEqual(self.exchange(0x80, params), [bytes([UNKNOWN, 0x80])])
                self.assertEqual(self.exchange(op, params[:n]), [bytes([UNKNOWN, op])], (op, n))
        # Longer than needed is read as far as known.
        self.assertEqual(self.exchange(PING_REQ, bytes(26)), [bytes([PING_RSP])])
        self.assertEqual(self.exchange(UPDATE, struct.pack("<BHHHHH", 2, 0, 5, 0, 400, 9)),
                         [bytes([UNKNOWN, UPDATE])], "an interval no link can have")
        self.assertEqual(self.exchange(MAP, b"\x01" + bytes(3) + b"\xe0" + struct.pack("<H", 9)),
                         [bytes([UNKNOWN, MAP])], "one channel")
        self.assertAlive()

    def test_burst_of_requests(self):
        """More than the answer buffers hold: the central waits, nothing is lost."""
        link = self.online_link()
        for rounds in range(3):
            n = len(link.control)
            for i in range(20):
                link.send(PING_REQ)
                link.send(0x80 + i)
            self.b.loss = 0.2
            self.b.settle()
            self.b.loss = 0
            want = [p for i in range(20) for p in (bytes([PING_RSP]), bytes([UNKNOWN, 0x80 + i]))]
            self.assertEqual(link.control[n:], want)
        self.assertAlive()

    def test_connection_update(self):
        for loss in (0, 0.3):
            link = self.online_link()
            self.b.loss = loss
            self.update(link.counter + 12)
            self.b.run_while(lambda: link.interval != 40)
            self.b.run(1e6)
            self.b.loss = 0
            self.assertIs(self.b.link, link)
            self.assertAlive()
            # The same again at once: only the anchor moves. And up to 4 s.
            self.update(link.counter + 8, interval=3200, latency=0, timeout=3200, offset=100, window=8)
            self.b.run_while(lambda: link.interval != 3200)
            self.b.run(20e6)
            self.assertAlive()
            self.c.disconnect()

    def test_update_at_the_instant(self):
        """First received in the event it applies to: that packet is the anchor."""
        link = self.online_link()
        self.b.settle()
        at = link.counter
        link.queue.append((3, struct.pack("<BBHHHHH", UPDATE, 2, 5, 40, 0, 400, at)))
        self.b.step(float("inf"))
        self.assertEqual(link.counter, at + 1)
        # next() has added the old interval.
        link.anchor += (40 - link.interval) * 1250
        link.interval = 40
        self.b.run(1e6)
        self.assertAlive()

    def test_channel_map_update(self):
        for second in (True, False):
            self.b.second = second
            link = self.online_link()
            for chmap in (0x1F00000000, 0x0000000003, 0x1555555555, ALL):
                at = link.counter + 9 & 0xFFFF
                link.send(MAP, chmap.to_bytes(5, "little") + struct.pack("<H", at))
                link.pending[at] = (MAP, chmap)
                self.b.run(1e6)
                self.assertEqual(link.chmap, chmap)
                self.assertAlive()
            self.c.disconnect()

    def test_instants_without_the_task(self):
        """The host's task is stuck for four seconds across both changes."""
        link = self.online_link()
        self.b.settle()
        self.b.send("Y", b"\x01")
        at = link.counter + 10
        link.send(MAP, (0x1F).to_bytes(5, "little") + struct.pack("<H", at))
        link.pending[at] = (MAP, 0x1F)
        self.b.run_while(lambda: link.chmap != 0x1F)
        self.update(link.counter + 10, interval=20)
        self.b.run(4e6)
        self.assertEqual((self.b.link, link.interval), (link, 20))
        self.b.send("Y", b"\x00")
        self.assertAlive()

    def test_passed_and_colliding_instants(self):
        for back in (1, 100, 32767):
            link = self.online_link()
            self.b.settle()
            self.update(link.counter - back, real=False)
            self.assertEnded(0x28)
            self.b.finish()
        for second in (MAP, UPDATE):
            link = self.online_link()
            self.update(link.counter + 32000, real=False)
            self.b.run(1e6)
            self.assertAlive()
            if second == MAP:
                link.send(MAP, ALL.to_bytes(5, "little") + struct.pack("<H", link.counter + 20))
            else:
                self.update(link.counter + 20, real=False)
            self.assertEnded(0x2A)
            self.b.finish()

    def test_termination(self):
        link = self.online_link()
        link.closing = 0x13
        link.send(TERMINATE, b"\x13")
        self.assertEnded(0x13)
        self.b.finish()
        link = self.online_link()
        self.b.loss = 0.3
        self.b.send("C", b"p")
        self.b.run_while(lambda: link.reason is None)
        self.assertEqual(link.reason, 0x13)
        self.b.run_while(lambda: self.b.state()["state"] == 2)
        self.b.loss = 0
        self.b.finish()
        self.assertEqual(self.b.facts()["state"], ADVERTISING)

    def test_termination_without_an_answer(self):
        """Nobody acknowledges: over after the supervision timeout at the latest."""
        link = self.online_link(timeout=200)
        self.b.settle()
        link.drop_answers = True
        self.b.send("C", b"p")
        t = self.b.t
        self.assertEnded(0x16)
        self.assertLess(self.b.t - t, 2.2e6)

    def test_procedure_timeout(self):
        link = self.online_link()
        self.b.settle()
        t = self.b.t
        link.send(PHY_REQ, b"\x01\x01")
        self.b.run(39e6)
        self.assertEqual(self.b.state()["state"], 2)
        self.assertEnded(0x22)
        self.assertGreater(self.b.t - t, 40e6)
        self.b.finish()
        # The central goes silent in the middle of an encryption start.
        link = self.online_link()
        self.b.settle()
        link.encrypt(self.c.rand, self.c.ediv)
        self.b.run(39e6)
        self.assertEqual(self.b.state()["state"], 2)
        self.assertEnded(0x22)


class LinkEncryption(LinkBase):
    def test_legacy_pairing(self):
        """The key changes from the STK to an LTK with EDIV and Rand."""
        self.c = c = self.paired(secure=False)
        self.online(c)
        self.assertNotEqual((c.ediv, c.rand), (0, bytes(8)))
        c.disconnect()
        c.connect()
        self.link = self.b.link
        self.secure()
        self.assertEqual(c.read(3)[1:], b"Cardputer")

    def test_refresh_under_loss(self):
        link = self.online_link()
        for i in range(6):
            self.b.loss = self.b.corrupt = 0.15
            old = link.key
            want = [self.key(k) for k in range(4, 12)]
            self.secure()
            self.b.loss = self.b.corrupt = 0
            self.b.settle()
            self.assertNotEqual(link.key, old)
            self.assertEqual(self.typed(), want)
            self.assertAlive()
        self.assertEqual(len([p for p in link.control if p[0] == PAUSE_RSP]), 6)

    def test_reports_wait_for_the_new_key(self):
        """No data PDU between LL_PAUSE_ENC_RSP and LL_START_ENC_RSP."""
        link = self.online_link()
        self.b.settle()
        link.encrypt(self.c.rand, self.c.ediv)  # Without the key: stops halfway.
        self.b.run_while(lambda: not link.wait_key)
        n = len(link.data)
        want = [self.key(k) for k in range(4, 9)]
        self.b.run(1e6)
        self.assertEqual(len(link.data), n)
        link.start(self.c.ltk)
        self.b.run_while(lambda: not link.encrypted)
        self.b.settle()
        self.assertEqual(self.typed(), want)

    def test_wrong_key_and_wrong_mic(self):
        link = self.online_link()
        self.b.settle()
        link.key = bytes(16)
        link.send(PING_REQ)
        self.assertEnded(0x3D)
        self.b.finish()
        link = self.online_link()
        self.b.settle()
        link.encrypt(self.c.rand, self.c.ediv, self.c.ltk ^ 1)
        self.assertEnded(0x3D)
        self.b.finish()

    def test_replay_and_plain_text(self):
        link = self.online_link()
        self.b.settle()
        link.tx_count -= 1  # The counter of a PDU already received.
        link.send(PING_REQ)
        self.assertEnded(0x3D)
        self.b.finish()
        link = self.online_link()
        self.b.settle()
        link.enc_tx = False
        link.send(PING_REQ, bytes(10))
        self.assertEnded(0x3D)
        self.b.finish()

    def test_unexpected_pdus_during_the_start(self):
        """5.1.3.1: data or another procedure after LL_ENC_REQ ends the link."""
        for llid, body in ((2, b"\x03\x00\x04\x00\x0a\x03\x00"), (3, bytes([PING_REQ])), (3, bytes([START_RSP]))):
            self.online_link()
            self.c.disconnect()
            self.b.join(self.c.address)
            link = self.link = self.b.link
            link.encrypt(self.c.rand, self.c.ediv)
            link.queue.append((llid, body))
            self.assertEnded(0x3D)
            self.b.finish()

    def test_terminate_during_the_start(self):
        self.online_link()
        self.c.disconnect()
        self.b.join(self.c.address)
        link = self.b.link
        link.encrypt(self.c.rand, self.c.ediv)
        self.b.run_while(lambda: not link.wait_key)
        link.send(TERMINATE, b"\x15")  # Not encrypted yet on our side.
        # The peripheral already decrypts, so this one cannot pass.
        self.assertEnded(0x3D)
        self.b.finish()
        self.b.join(self.c.address)
        link = self.b.link
        link.encrypt(self.c.rand, self.c.ediv)
        link.send(TERMINATE, b"\x15")  # Before LL_START_ENC_REQ it does.
        self.assertEnded(0x15)
        self.b.finish()

    def test_no_key(self):
        """Refused at the start: the link stays. Refused in a pause: it ends."""
        self.online_link()
        self.c.disconnect()
        self.b.join(self.c.address)
        link = self.link = self.b.link
        n = len(link.control)
        link.encrypt(bytes(8), 77)
        self.b.run_while(lambda: self.b.link is link and link.control[-1:] != [bytes([REJECT, 6])])
        self.assertEqual([p[0] for p in link.control[n:]], [ENC_RSP, REJECT])
        self.b.finish()
        link = self.online_link()
        self.b.settle()
        link.encrypt(bytes(8), 77)
        self.b.run_while(lambda: link.reason is None)
        self.assertEqual(link.reason, 6)
        self.b.finish()

    def test_random_source_fails(self):
        self.online_link()
        self.c.disconnect()
        self.b.join(self.c.address)
        link = self.b.link
        self.b.send("C", b"R\x01")
        link.encrypt(self.c.rand, self.c.ediv)
        self.b.run_while(lambda: link.control[-1:] != [bytes([REJECT, 0x1F])])
        self.b.send("C", b"R\x00")


class LinkNoise(LinkBase):
    def test_random_control_pdus(self):
        """Anything a central may send. The link ends or lives, and the next one works."""
        rng = random.Random(11)
        for _ in range(60):
            link = self.online_link()
            link.on_control = link.control.append
            for _ in range(rng.randrange(1, 12)):
                op = rng.choice((UPDATE, MAP, ENC_REQ, START_RSP, PAUSE_REQ, PAUSE_RSP, PHY_REQ,
                                 LENGTH_REQ, rng.randrange(256)))
                link.send(op, rng.randbytes(rng.randrange(27)))
            self.b.run(2e6)
            self.b.finish()
            self.b.run_while(lambda: self.b.event_now[0] != 1)


if __name__ == "__main__":
    # A name such as "Link" picks the classes that start with it.
    only = sys.argv.pop(1) if len(sys.argv) > 1 and sys.argv[1][0].isupper() else ""
    suite = unittest.TestSuite()
    for name, cls in list(globals().items()):
        if (isinstance(cls, type) and issubclass(cls, unittest.TestCase) and name.startswith(only) and
                name not in ("Base", "LinkBase")):
            suite.addTests(unittest.defaultTestLoader.loadTestsFromTestCase(cls))
    flags = [a for a in sys.argv[1:] if a.startswith("-")]
    result = unittest.TextTestRunner(verbosity=2 if "-v" in flags else 1,
                                     failfast="-f" in flags).run(suite)
    sys.exit(not result.wasSuccessful())
