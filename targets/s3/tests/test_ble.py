"""A Bluetooth LE central against the native host.

The central is written from the Bluetooth Core Specification (Vol 3
Parts A, F, G and H, Vol 4 Part E) and HOGP, not from the C code. It
plays the role of the controller below the host and of the computer on
the other side of the radio: it sends HCI events and ACL data through a
pipe to targets/s3/tests/ble_bridge.c and checks every HCI command and
ACL packet the host produces. It connects, discovers the database,
pairs with LE Secure Connections or legacy Passkey Entry, encrypts
through the LTK request, takes reports, reconnects with its bond and
is forgotten, as macOS, Windows and Android do.

Only the standard library is used: AES-128, AES-CMAC and P-256 are
implemented below. They are slow and not constant time, which does not
matter for a test.
"""
from pathlib import Path
import random
import struct
import subprocess
import sys
import unittest

BRIDGE = Path(sys.argv.pop(1)).resolve()
ROOT = Path(__file__).resolve().parents[3]
HANDLE = 0x0040


# AES-128 (FIPS 197), byte-oriented.
def _gmul(a, b):
    r = 0
    while b:
        if b & 1:
            r ^= a
        a = ((a << 1) ^ 0x11B) if a & 0x80 else a << 1
        b >>= 1
    return r


def _sbox():
    box = [0] * 256
    for x in range(256):
        inv = 0
        if x:
            inv = next(y for y in range(1, 256) if _gmul(x, y) == 1)
        s = inv
        for k in range(1, 5):
            s ^= ((inv << k) | (inv >> (8 - k))) & 0xFF
        box[x] = s ^ 0x63
    return box


SBOX = _sbox()


def aes(key, block):
    rk = [list(key[i:i + 4]) for i in range(0, 16, 4)]
    rcon = 1
    while len(rk) < 44:
        t = list(rk[-1])
        if len(rk) % 4 == 0:
            t = [SBOX[v] for v in t[1:] + t[:1]]
            t[0] ^= rcon
            rcon = _gmul(rcon, 2)
        rk.append([a ^ b for a, b in zip(rk[-4], t)])
    s = [b ^ k for b, k in zip(block, sum(rk[0:4], []))]
    for rnd in range(1, 11):
        s = [SBOX[v] for v in s]
        s = [s[(c * 4 + r + 4 * r) % 16] for c in range(4) for r in range(4)]
        if rnd < 10:
            out = []
            for c in range(4):
                col = s[4 * c:4 * c + 4]
                out += [_gmul(col[0], 2) ^ _gmul(col[1], 3) ^ col[2] ^ col[3],
                        col[0] ^ _gmul(col[1], 2) ^ _gmul(col[2], 3) ^ col[3],
                        col[0] ^ col[1] ^ _gmul(col[2], 2) ^ _gmul(col[3], 3),
                        _gmul(col[0], 3) ^ col[1] ^ col[2] ^ _gmul(col[3], 2)]
            s = out
        s = [b ^ k for b, k in zip(s, sum(rk[4 * rnd:4 * rnd + 4], []))]
    return bytes(s)


def cmac(key, msg):
    """RFC 4493."""
    def double(v):
        n = int.from_bytes(v, "big") << 1
        if n >> 128:
            n = (n ^ 0x87) & ((1 << 128) - 1)
        return n.to_bytes(16, "big")
    l = aes(key, bytes(16))
    k1 = double(l)
    k2 = double(k1)
    blocks = [msg[i:i + 16] for i in range(0, len(msg), 16)] or [b""]
    last = blocks[-1]
    if len(last) == 16:
        last = bytes(a ^ b for a, b in zip(last, k1))
    else:
        last = bytes(a ^ b for a, b in zip(last + b"\x80" + bytes(15 - len(last)), k2))
    x = bytes(16)
    for b in blocks[:-1] + [last]:
        x = aes(key, bytes(a ^ c for a, c in zip(x, b)))
    return x


# Vol 3 Part H 2.2, with values as integers in the specification's order.
def e(k, plain):
    return int.from_bytes(aes(k.to_bytes(16, "big"), plain.to_bytes(16, "big")), "big")


def c1(k, r, preq, pres, iat, ia, rat, ra):
    p1 = pres << 72 | preq << 16 | rat << 8 | iat
    p2 = ia << 48 | ra
    return e(k, e(k, r ^ p1) ^ p2)


def s1(k, r1, r2):
    m = (1 << 64) - 1
    return e(k, (r1 & m) << 64 | (r2 & m))


def ah(k, r):
    return e(k, r) & 0xFFFFFF


def _cmac_int(key, parts):
    data = b"".join(v.to_bytes(n, "big") for v, n in parts)
    return int.from_bytes(cmac(key.to_bytes(16, "big"), data), "big")


def f4(u, v, x, z):
    return _cmac_int(x, [(u, 32), (v, 32), (z, 1)])


def f5(w, n1, n2, a1, a2):
    salt = 0x6C888391AAF5A53860370BDB5A6083BE
    t = _cmac_int(salt, [(w, 32)])
    out = []
    for counter in (0, 1):
        out.append(_cmac_int(t, [(counter, 1), (0x62746C65, 4), (n1, 16), (n2, 16),
                                 (a1, 7), (a2, 7), (256, 2)]))
    return out  # MacKey, LTK


def f6(w, n1, n2, r, io, a1, a2):
    return _cmac_int(w, [(n1, 16), (n2, 16), (r, 16), (io, 3), (a1, 7), (a2, 7)])


def g2(u, v, x, y):
    return _cmac_int(x, [(u, 32), (v, 32), (y, 16)]) & 0xFFFFFFFF


def le(value, size):
    return value.to_bytes(size, "little")


def num(data):
    return int.from_bytes(data, "little")


# P-256 (FIPS 186-4 D.1.2.3), affine coordinates.
P = 2**256 - 2**224 + 2**192 + 2**96 - 1
N = 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551
B = 0x5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B
G = (0x6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296,
     0x4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5)


def on_curve(pt):
    x, y = pt
    return x < P and y < P and (y * y - x * x * x + 3 * x - B) % P == 0


def add(p1, p2):
    if p1 is None:
        return p2
    if p2 is None:
        return p1
    if p1[0] == p2[0] and (p1[1] + p2[1]) % P == 0:
        return None
    if p1 == p2:
        lam = (3 * p1[0] * p1[0] - 3) * pow(2 * p1[1], P - 2, P) % P
    else:
        lam = (p2[1] - p1[1]) * pow(p2[0] - p1[0], P - 2, P) % P
    x = (lam * lam - p1[0] - p2[0]) % P
    return x, (lam * (p1[0] - x) - p1[1]) % P


def mul(k, pt):
    out = None
    while k:
        if k & 1:
            out = add(out, pt)
        pt = add(pt, pt)
        k >>= 1
    return out


# HCI and the bridge.
class Bridge:
    def __init__(self, acl_size=27, acl_count=4, optional=7):
        self.proc = subprocess.Popen([str(BRIDGE)], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.commands = []
        self.acl = []          # Fragments not yet completed by the "controller".
        self.pdus = []         # Reassembled (cid, payload) from the host.
        self.rx = b""
        self.rx_want = None
        self.facts_record = None
        self.acl_size, self.acl_count = acl_size, acl_count
        self.auto_complete = True
        self.max_outstanding = 0
        self.call(b"B" + struct.pack("<HB", acl_size, acl_count))
        self.call(b"O" + bytes([optional]))

    def close(self):
        self.proc.stdin.close()
        self.proc.wait(timeout=10)
        self.proc.stdout.close()
        assert self.proc.returncode == 0, self.proc.returncode

    def _read(self, n):
        data = self.proc.stdout.read(n)
        assert len(data) == n, "bridge ended"
        return data

    def send(self, kind, payload=b""):
        self.proc.stdin.write(bytes([ord(kind)]) + struct.pack("<H", len(payload)) + payload)
        self.proc.stdin.flush()
        result = None
        while True:
            kind_out = self._read(1)
            size = struct.unpack("<H", self._read(2))[0]
            data = self._read(size)
            if kind_out == b"Z":
                self.wait = struct.unpack("<I", data)[0]
                break
            if kind_out == b"H":
                self._hci(data)
            elif kind_out in (b"R", b"F", b"S"):
                result = data
        if self.auto_complete and self.acl:
            self.complete()
        return result

    def complete(self):
        while self.acl:
            n = len(self.acl)
            self.acl = []
            self.event(0x13, struct.pack("<BHH", 1, HANDLE, n))

    def _hci(self, data):
        if data[0] == 0x01:
            opcode, length = struct.unpack("<HB", data[1:4])
            assert length == len(data) - 4
            self.commands.append((opcode, data[4:]))
        elif data[0] == 0x02:
            header, length = struct.unpack("<HH", data[1:5])
            payload = data[5:]
            assert length == len(payload)
            assert 0 < length <= self.acl_size, length
            handle, boundary = header & 0xFFF, header >> 12 & 3
            assert handle == HANDLE
            self.acl.append(payload)
            self.max_outstanding = max(self.max_outstanding, len(self.acl))
            assert len(self.acl) <= self.acl_count, "more ACL packets than buffers"
            if boundary == 0:
                assert self.rx_want is None, "new PDU before the last one ended"
                self.rx = payload
            else:
                assert boundary == 1 and self.rx_want is not None
                self.rx += payload
            if len(self.rx) >= 4:
                self.rx_want = 4 + struct.unpack("<H", self.rx[:2])[0]
                assert len(self.rx) <= self.rx_want
                if len(self.rx) == self.rx_want:
                    self.pdus.append((struct.unpack("<H", self.rx[2:4])[0], self.rx[4:]))
                    self.rx_want = None
            else:
                self.rx_want = 1 << 20
        else:
            raise AssertionError("unknown HCI packet")

    def event(self, code, params):
        return self.send("H", bytes([0x04, code, len(params)]) + params)

    def le_event(self, sub, params):
        return self.event(0x3E, bytes([sub]) + params)

    def call(self, payload):
        return self.send("C", payload)

    def advance(self, ms):
        self.send("T", struct.pack("<I", ms))

    def facts(self):
        f = self.send("Q")
        code = struct.unpack("<i", f[4:8])[0]
        count = f[8]
        devices = [(f[16 + 7 * i], f[17 + 7 * i:23 + 7 * i]) for i in range(count)]
        return dict(state=f[0], failure=f[1], pairing=bool(f[2]), full=bool(f[3]), code=code,
                    count=count, connected=struct.unpack("b", f[9:10])[0], leds=f[10],
                    battery=f[11], suspended=bool(f[12]), protocol=f[13], devices=devices)

    def record(self, replace=b""):
        return self.send("S", replace)

    def take(self, opcode):
        found = [p for o, p in self.commands if o == opcode]
        self.commands = [(o, p) for o, p in self.commands if o != opcode]
        return found

    def acl_out(self, cid, payload, piece=None, flushable=True):
        pdu = struct.pack("<HH", len(payload), cid) + payload
        piece = piece or len(pdu)
        first = True
        for i in range(0, len(pdu), piece):
            part = pdu[i:i + piece]
            flags = (2 if flushable else 0) if first else 1
            self.send("H", bytes([0x02]) + struct.pack("<HH", HANDLE | flags << 12, len(part)) + part)
            first = False


OFF, ADVERTISING, CONNECTED, ONLINE = range(4)

# ATT opcodes
ERROR, MTU_REQ, MTU_RSP = 0x01, 0x02, 0x03
FIND_INFO, FIND_TYPE, READ_TYPE, READ, READ_BLOB, READ_GROUP = 0x04, 0x06, 0x08, 0x0A, 0x0C, 0x10
WRITE_REQ, WRITE_RSP, NOTIFY, INDICATE, CONFIRM, WRITE_CMD = 0x12, 0x13, 0x1B, 0x1D, 0x1E, 0x52


class Central:
    """A computer that pairs as KeyboardDisplay, like the common desktops."""

    def __init__(self, bridge, address, kind=1, io=4, secure=True, keys=7):
        self.b = bridge
        self.address, self.kind = address, kind
        self.io, self.secure, self.keys = io, secure, keys
        self.irk = random.Random(address).getrandbits(128)
        self.ltk = None
        self.ediv = self.rand = None
        self.peer_irk = self.peer_identity = None
        self.mtu = 23

    # Link
    def connect(self, interval=24, address=None, kind=None, enhanced_identity=None):
        a = self.address if address is None else address
        k = self.kind if kind is None else kind
        self.air = (k, a)
        if enhanced_identity:
            ident_kind, ident = enhanced_identity
            params = struct.pack("<BHBB", 0, HANDLE, 1, 2 + ident_kind) + ident[::-1] + bytes(6) + a[::-1]
            self.b.le_event(0x0A, params + struct.pack("<HHHB", interval, 0, 400, 0))
        else:
            params = struct.pack("<BHBB", 0, HANDLE, 1, k) + a[::-1]
            self.b.le_event(0x01, params + struct.pack("<HHHB", interval, 0, 400, 0))
        self.mtu = 23

    def disconnect(self, reason=0x13):
        self.b.event(0x05, struct.pack("<BHB", 0, HANDLE, reason))
        self.b.pdus.clear()

    def take_pdus(self, cid):
        found = [p for c, p in self.b.pdus if c == cid]
        self.b.pdus = [(c, p) for c, p in self.b.pdus if c != cid]
        return found

    # ATT
    def att(self, pdu, piece=None):
        self.b.acl_out(4, pdu, piece)
        replies = [p for p in self.take_pdus(4) if p[0] not in (NOTIFY, INDICATE)]
        assert len(replies) <= 1, replies
        return replies[0] if replies else None

    def exchange_mtu(self, mtu=247):
        r = self.att(struct.pack("<BH", MTU_REQ, mtu))
        assert r[0] == MTU_RSP
        self.mtu = min(mtu, struct.unpack("<H", r[1:])[0])
        return struct.unpack("<H", r[1:])[0]

    def read(self, handle):
        r = self.att(struct.pack("<BH", READ, handle))
        if r[0] == ERROR:
            return r
        value = r[1:]
        while len(r) - 1 == self.mtu - 1:
            r = self.att(struct.pack("<BHH", READ_BLOB, handle, len(value)))
            if r[0] == ERROR:
                break
            value += r[1:]
        return bytes([READ + 1]) + value

    def write(self, handle, value):
        return self.att(struct.pack("<BH", WRITE_REQ, handle) + value)

    def discover(self):
        """Primary services, characteristics and descriptors (Part G 4.4 to 4.7)."""
        services, start = [], 1
        while start <= 0xFFFF:
            r = self.att(struct.pack("<BHHH", READ_GROUP, start, 0xFFFF, 0x2800))
            if r[0] == ERROR:
                assert r[4] == 0x0A, r
                break
            size = r[1]
            for i in range(2, len(r), size):
                h, end = struct.unpack("<HH", r[i:i + 4])
                services.append((h, end, num(r[i + 4:i + size])))
                start = end + 1
        db = {}
        for h, end, uuid in services:
            db[h] = (0x2800, le(uuid, 2))
            start = h
            chars = []
            while start <= end:
                r = self.att(struct.pack("<BHHH", READ_TYPE, start, end, 0x2803))
                if r[0] == ERROR:
                    assert r[4] == 0x0A, r
                    break
                size = r[1]
                for i in range(2, len(r), size):
                    dh = struct.unpack("<H", r[i:i + 2])[0]
                    props, vh, cu = struct.unpack("<BHH", r[i + 2:i + 7])
                    db[dh] = (0x2803, r[i + 2:i + size])
                    chars.append((dh, props, vh, cu))
                    start = dh + 1
            for j, (dh, props, vh, cu) in enumerate(chars):
                db[vh] = (cu, None)
                last = chars[j + 1][0] - 1 if j + 1 < len(chars) else end
                start = vh + 1
                while start <= last:
                    r = self.att(struct.pack("<BHH", FIND_INFO, start, last))
                    if r[0] == ERROR:
                        assert r[4] == 0x0A
                        break
                    assert r[1] == 1
                    for i in range(2, len(r), 4):
                        a, t = struct.unpack("<HH", r[i:i + 4])
                        db[a] = (t, None)
                        start = a + 1
        self.services, self.db = services, db
        return services, db

    def handles(self, uuid):
        return [h for h, (t, _) in sorted(self.db.items()) if t == uuid]

    def cccd_of(self, value_handle):
        h = value_handle + 1
        while self.db.get(h, (0,))[0] not in (0x2902,):
            h += 1
        return h

    # SMP
    def smp(self, payload):
        self.b.acl_out(6, payload)
        return self.take_pdus(6)

    def a_value(self):
        k, a = self.air
        return k << 48 | num(a[::-1])

    def pair(self, host_address, passkey=None, wrong=False, stop_after=None, bad_check=False):
        """Initiator side of Part H 2.3 to 3.6. Returns the failure reason or 0."""
        b = self.b
        auth = 0x01 | 0x04 | (0x08 if self.secure else 0)
        preq = bytes([0x01, self.io, 0, auth, 16, self.keys, self.keys])
        r = self.smp(preq)
        assert len(r) == 1, r
        if r[0][0] == 0x05:
            return r[0][1]
        pres = r[0]
        assert pres[0] == 0x02 and len(pres) == 7
        assert pres[1] == 0x00, "the Cardputer only displays"
        assert pres[3] & 0x05 == 0x05 and pres[4] == 16
        secure = self.secure and pres[3] & 0x08
        code = b.facts()["code"]
        assert 0 <= code <= 999999, code
        if passkey is None:
            passkey = code
        if wrong:
            passkey ^= 1 << 7
        kind_b, addr_b = 1, host_address
        b_value = kind_b << 48 | num(addr_b[::-1])
        a_value = self.a_value()
        rng = random.Random(self.address + bytes([secure]))
        if secure:
            sk = rng.randrange(1, N)
            pk = mul(sk, G)
            r = self.smp(b"\x0c" + le(pk[0], 32) + le(pk[1], 32))
            assert len(r) == 1 and r[0][0] == 0x0C, r
            pkb = (num(r[0][1:33]), num(r[0][33:65]))
            assert on_curve(pkb)
            dhkey = mul(sk, pkb)[0]
            for i in range(20):
                if stop_after == i:
                    return None
                ri = 0x80 | (passkey >> i & 1)
                na = rng.getrandbits(128)
                ca = f4(pk[0], pkb[0], na, ri)
                r = self.smp(b"\x03" + le(ca, 16))
                assert len(r) == 1 and r[0][0] == 0x03, r
                cb = num(r[0][1:])
                r = self.smp(b"\x04" + le(na, 16))
                if r and r[0][0] == 0x05:
                    return r[0][1]
                assert len(r) == 1 and r[0][0] == 0x04, r
                nb = num(r[0][1:])
                assert cb == f4(pkb[0], pk[0], nb, ri), "the responder's confirm value"
            mackey, ltk = f5(dhkey, na, nb, a_value, b_value)
            io_a = num(preq[1:4])
            io_b = num(pres[1:4])
            ea = f6(mackey, na, nb, passkey, io_a, a_value, b_value) ^ bad_check
            r = self.smp(b"\x0d" + le(ea, 16))
            if r and r[0][0] == 0x05:
                return r[0][1]
            assert len(r) == 1 and r[0][0] == 0x0D, r
            assert num(r[0][1:]) == f6(mackey, nb, na, passkey, io_b, b_value, a_value)
            key = ltk
        else:
            mrand = rng.getrandbits(128)
            iat, ia = self.air[0], num(self.air[1][::-1])
            ra = num(addr_b[::-1])
            pq, ps = num(preq), num(pres)
            mconfirm = c1(passkey, mrand, pq, ps, iat, ia, kind_b, ra)
            r = self.smp(b"\x03" + le(mconfirm, 16))
            assert len(r) == 1 and r[0][0] == 0x03, r
            sconfirm = num(r[0][1:])
            r = self.smp(b"\x04" + le(mrand, 16))
            if r and r[0][0] == 0x05:
                return r[0][1]
            assert len(r) == 1 and r[0][0] == 0x04
            srand = num(r[0][1:])
            assert sconfirm == c1(passkey, srand, pq, ps, iat, ia, kind_b, ra)
            key = s1(passkey, srand, mrand)
        # Encryption through the LTK request (Vol 6 Part B 5.1.3).
        b.le_event(0x05, struct.pack("<H", HANDLE) + bytes(8) + struct.pack("<H", 0))
        reply = b.take(0x201A)
        assert reply and reply[0][2:] == le(key, 16), "the host's key must be the central's"
        b.event(0x08, struct.pack("<BHB", 0, HANDLE, 1))
        # Key distribution: the responder's first (3.6.1).
        got = self.take_pdus(6)
        codes = [p[0] for p in got]
        want = ([0x06, 0x07] if not secure else []) + [0x08, 0x09]
        assert codes == want, codes
        if secure:
            self.ltk, self.ediv, self.rand = key, 0, bytes(8)
        else:
            self.ltk = num(got[0][1:])
            self.ediv = struct.unpack("<H", got[1][1:3])[0]
            self.rand = got[1][3:11]
        self.peer_irk = num(got[-2][1:])
        self.peer_identity = (got[-1][1], got[-1][2:8][::-1])
        assert self.peer_identity == (1, host_address)
        sent = []
        if self.keys & 2:
            sent += self.smp(b"\x08" + le(self.irk, 16))
            sent += self.smp(b"\x09" + bytes([self.kind]) + self.address[::-1])
        if self.keys & 4:
            sent += self.smp(b"\x0a" + bytes(range(16)))
        assert not sent, sent
        return 0

    def encrypt(self, expect_key=True):
        b = self.b
        b.le_event(0x05, struct.pack("<H", HANDLE) + self.rand + struct.pack("<H", self.ediv))
        if expect_key:
            assert b.take(0x201B) == []
            reply = b.take(0x201A)
            assert reply and reply[0][2:] == le(self.ltk, 16)
            b.event(0x08, struct.pack("<BHB", 0, HANDLE, 1))
        else:
            assert b.take(0x201B)
            b.event(0x08, struct.pack("<BHB", 0x06, HANDLE, 0))

    def rpa(self):
        prand = 0x400000 | random.getrandbits(22)
        return (prand << 24 | ah(self.irk, prand)).to_bytes(6, "big")


def release_map():
    """The bytes the release firmware serves, kept as a fixture of this test."""
    text = (ROOT / "targets/s3/tests/ble_report_map.hex").read_text()
    return bytes.fromhex("".join(l for l in text.splitlines() if not l.startswith("#")))


def adv_fields(data):
    fields, i = {}, 0
    while i < len(data):
        n = data[i]
        fields[data[i + 1]] = data[i + 2:i + 1 + n]
        i += 1 + n
    return fields


class Base(unittest.TestCase):
    def setUp(self):
        self.b = Bridge()
        self.assertEqual(self.b.call(b"i"), b"\x01")
        self.assertEqual(self.b.call(b"n"), b"\x01")
        self.address = self.b.take(0x2005)[-1][::-1]

    def tearDown(self):
        self.b.close()

    def adv(self):
        data = self.b.take(0x2008)
        params = self.b.take(0x2006)
        enables = self.b.take(0x200A)
        return data, params, enables

    def paired(self, address=None, secure=True, kind=1):
        address = address or bytes([0xC0 | random.getrandbits(6)]) + random.randbytes(5)
        c = Central(self.b, address, kind=kind, secure=secure)
        self.assertTrue(self.b.call(b"p")[0])
        c.connect()
        self.assertEqual(c.take_pdus(6), [b"\x0b\x0d"])
        self.assertEqual(c.pair(self.address), 0)
        return c

    def online(self, c):
        f = self.b.facts()
        self.assertEqual(f["state"], ONLINE)
        return f


class Pairing(Base):
    def test_first_pairing_reports_reconnect_and_forget(self):
        b = self.b
        # Identity: a static random address with the top bits set.
        self.assertEqual(self.address[0] & 0xC0, 0xC0)
        data, params, enables = self.adv()
        fields = adv_fields(data[-1][1:1 + data[-1][0]])
        self.assertEqual(fields[0x01], b"\x04")      # Not discoverable, no BR/EDR.
        self.assertEqual(fields[0x19], b"\xc1\x03")  # Keyboard.
        self.assertEqual(fields[0x03], b"\x12\x18")  # HID service.
        self.assertEqual(fields[0x09], b"Cardputer")
        self.assertEqual(params[-1][4:6], b"\x00\x01")  # ADV_IND from our random address.
        self.assertEqual(enables[-1], b"\x01")
        self.assertEqual(b.facts()["state"], ADVERTISING)

        self.assertEqual(b.call(b"p"), b"\x01")
        data, _, enables = self.adv()
        self.assertEqual(adv_fields(data[-1][1:1 + data[-1][0]])[0x01], b"\x06")
        self.assertEqual(enables[-1], b"\x01")

        c = Central(b, bytes.fromhex("d1d2d3d4d5d6"), kind=1)
        c.connect()
        self.assertEqual(b.facts()["state"], CONNECTED)
        self.assertEqual(c.take_pdus(6), [b"\x0b\x0d"], "security request with bonding, MITM, SC")
        self.assertEqual(c.exchange_mtu(517), 247)
        services, db = c.discover()
        uuids = [u for _, _, u in services]
        self.assertEqual(uuids, [0x1800, 0x1801, 0x180A, 0x180F, 0x1812])
        self.assertEqual(len(c.handles(0x2A4D)), 4)
        report_map = c.handles(0x2A4B)[0]
        # Protected before encryption: no key yet, so authentication.
        r = c.read(report_map)
        self.assertEqual((r[0], r[4]), (ERROR, 0x05))
        keyboard = c.handles(0x2A4D)[0]
        r = c.write(c.cccd_of(keyboard), b"\x01\x00")
        self.assertEqual((r[0], r[4]), (ERROR, 0x05), "no subscription without a bond")
        self.assertEqual(c.read(c.handles(0x2A00)[0])[1:], b"Cardputer")
        self.assertEqual(c.read(c.handles(0x2A01)[0])[1:], b"\xc1\x03")
        self.assertEqual(c.read(c.handles(0x2A50)[0])[1:], bytes([2, 0, 0, 0, 0, 0, 1]))
        # Database hash, recomputed from what discovery saw (Part G 7.3).
        msg = b""
        for h in sorted(db):
            t, v = db[h]
            if t in (0x2800, 0x2803):
                msg += struct.pack("<HH", h, t) + v
            elif t == 0x2902:
                msg += struct.pack("<HH", h, t)
        digest = cmac(bytes(16), msg)
        self.assertEqual(c.read(c.handles(0x2B2A)[0])[1:], digest[::-1])

        self.assertEqual(c.pair(self.address), 0)
        f = self.online(c)
        self.assertEqual((f["pairing"], f["count"], f["connected"], f["code"]), (False, 1, 0, -1))
        self.assertEqual(f["devices"][0], (1, c.address[::-1]))
        # The map is the release's, byte for byte, read in blobs at MTU 247 too.
        self.assertEqual(c.read(report_map)[1:], release_map())
        info = c.read(c.handles(0x2A4A)[0])
        self.assertEqual(info[1:], bytes([0x11, 0x01, 0x00, 0x02]))
        refs = [c.read(h)[1:] for h in c.handles(0x2908)]
        self.assertEqual(refs, [b"\x01\x01", b"\x02\x01", b"\x03\x01", b"\x01\x02"])
        self.assertEqual(c.read(c.handles(0x2A4E)[0])[1:], b"\x01")

        # Nothing flows before the host subscribes.
        self.assertEqual(b.call(b"k\x01" + bytes(8)), b"\x00")
        inputs = c.handles(0x2A4D)[:3]
        for h in inputs:
            self.assertEqual(c.write(c.cccd_of(h), b"\x01\x00"), bytes([WRITE_RSP]))
        # Indications are not allowed on an input report.
        self.assertEqual(c.write(c.cccd_of(inputs[0]), b"\x02\x00")[4], 0x13)
        battery = c.handles(0x2A19)[0]
        self.assertEqual(c.write(c.cccd_of(battery), b"\x01\x00"), bytes([WRITE_RSP]))
        changed = c.handles(0x2A05)[0]
        self.assertEqual(c.write(c.cccd_of(changed), b"\x02\x00"), bytes([WRITE_RSP]))

        key = bytes([0x02, 0, 0x04, 0, 0, 0, 0, 0])  # Shift + a
        self.assertEqual(b.call(b"k\x01" + key), b"\x01")
        self.assertEqual(c.take_pdus(4), [struct.pack("<BH", NOTIFY, inputs[0]) + key])
        self.assertEqual(b.call(b"k\x02" + bytes([1, 5, 0xFB, 0])), b"\x01")
        self.assertEqual(c.take_pdus(4), [struct.pack("<BH", NOTIFY, inputs[1]) + bytes([1, 5, 0xFB, 0])])
        self.assertEqual(b.call(b"k\x03\xe9\x00"), b"\x01")  # Volume up
        self.assertEqual(c.take_pdus(4), [struct.pack("<BH", NOTIFY, inputs[2]) + b"\xe9\x00"])
        self.assertEqual(b.call(b"k\x01" + bytes(7)), b"\x00", "wrong size")
        self.assertEqual(b.call(b"k\x04" + bytes(2)), b"\x00", "no such report")
        b.call(b"b\x37")
        self.assertEqual(c.take_pdus(4), [struct.pack("<BH", NOTIFY, battery) + b"\x37"])
        b.call(b"b\x37")
        self.assertEqual(c.take_pdus(4), [], "only changes are notified")
        # Keyboard LEDs and the control point.
        leds = c.handles(0x2A4D)[3]
        self.assertEqual(c.write(leds, b"\x02"), bytes([WRITE_RSP]))
        self.assertEqual(b.facts()["leds"], 2)
        b.acl_out(4, struct.pack("<BH", WRITE_CMD, c.handles(0x2A4C)[0]) + b"\x00")
        self.assertTrue(b.facts()["suspended"])

        c.disconnect()
        data, _, enables = self.adv()
        self.assertEqual(adv_fields(data[-1][1:1 + data[-1][0]])[0x01], b"\x04")
        self.assertEqual(b.facts()["state"], ADVERTISING)

        # Back with a new private address and the bond: no pairing.
        c.connect(address=c.rpa(), kind=1)
        self.assertEqual(b.take(0x0406), [], "a bonded host is kept")
        self.assertEqual(c.take_pdus(6), [b"\x0b\x0d"])
        r = c.read(report_map)
        self.assertEqual((r[0], r[4]), (ERROR, 0x0F), "a key exists, so encryption")
        r = c.write(c.cccd_of(inputs[0]), b"\x00\x00")
        self.assertEqual((r[0], r[4]), (ERROR, 0x0F))
        c.encrypt()
        self.online(c)
        self.assertEqual(c.take_pdus(4), [], "same database: no Service Changed")
        self.assertEqual(b.call(b"k\x01" + key), b"\x01", "subscriptions kept with the bond")
        self.assertEqual(len(c.take_pdus(4)), 1)
        # Forget: the link ends and the bond is gone.
        self.assertEqual(b.call(b"g\x00"), b"\x01")
        self.assertEqual(b.take(0x0406), [struct.pack("<HB", HANDLE, 0x13)])
        c.disconnect()
        f = b.facts()
        self.assertEqual((f["count"], f["state"]), (0, ADVERTISING))
        c.connect(address=c.rpa(), kind=1)
        self.assertEqual(b.take(0x0406), [struct.pack("<HB", HANDLE, 0x05)], "unknown again")

    def test_legacy_pairing_and_reconnect(self):
        c = self.paired(secure=False)
        f = self.online(c)
        self.assertEqual(f["count"], 1)
        # At the default MTU the map takes a read and five blob reads.
        c.discover()
        self.assertEqual(c.read(c.handles(0x2A4B)[0])[1:], release_map())
        c.disconnect()
        c.connect()
        c.encrypt()
        self.online(c)
        c.disconnect()
        # A wrong EDIV gets the negative reply and no link.
        c.connect()
        c.ediv ^= 1
        c.encrypt(expect_key=False)
        self.assertEqual(self.b.take(0x0406)[-1][2], 0x05)

    def test_controller_resolved_address(self):
        c = self.paired()
        c.disconnect()
        c.connect(address=c.rpa(), enhanced_identity=(c.kind, c.address))
        c.encrypt()
        self.online(c)

    def test_identity_from_resolving_list(self):
        self.b.commands.clear()
        c = self.paired()
        lists = self.b.take(0x2027)
        self.assertTrue(lists)
        entry = lists[-1]
        self.assertEqual(entry[0], 1)
        self.assertEqual(entry[1:7], c.address[::-1])
        self.assertEqual(num(entry[7:23]), c.irk)
        self.assertEqual(num(entry[23:39]), c.peer_irk)
        self.assertEqual(self.b.take(0x202D)[-1], b"\x01")


class Refusals(Base):
    def test_wrong_passkey_and_repeated_attempts(self):
        b = self.b
        b.call(b"p")
        c = Central(b, bytes.fromhex("c1c2c3c4c5c6"))
        c.connect()
        c.take_pdus(6)
        self.assertEqual(c.pair(self.address, wrong=True), 0x04)
        f = b.facts()
        self.assertEqual((f["count"], f["code"], f["pairing"]), (0, -1, True))
        # Straight away again: Repeated Attempts.
        self.assertEqual(c.pair(self.address), 0x09)
        b.advance(1100)
        self.assertEqual(c.pair(self.address, wrong=True), 0x04)
        b.advance(1100)
        self.assertEqual(c.pair(self.address), 0x09, "the wait doubles")
        b.advance(1000)
        self.assertEqual(c.pair(self.address), 0)
        self.online(c)

    def test_wrong_dhkey_check(self):
        b = self.b
        b.call(b"p")
        c = Central(b, bytes.fromhex("c1c2c3c4c5d2"))
        c.connect()
        c.take_pdus(6)
        self.assertEqual(c.pair(self.address, bad_check=True), 0x0B)
        b.le_event(0x05, struct.pack("<H", HANDLE) + bytes(10))
        self.assertEqual(b.take(0x201B), [struct.pack("<H", HANDLE)], "no key after a failed check")
        self.assertEqual(b.facts()["count"], 0)

    def test_wrong_passkey_legacy(self):
        b = self.b
        b.call(b"p")
        c = Central(b, bytes.fromhex("c1c2c3c4c5c7"), secure=False)
        c.connect()
        c.take_pdus(6)
        self.assertEqual(c.pair(self.address, wrong=True), 0x04)

    def test_closed_window(self):
        b = self.b
        c = Central(b, bytes.fromhex("c1c2c3c4c5c8"))
        c.connect()
        self.assertEqual(b.take(0x0406), [struct.pack("<HB", HANDLE, 0x05)])
        c.disconnect()
        # A bonded host cannot pair again outside the window.
        c = self.paired()
        c.disconnect()
        c.connect()
        c.take_pdus(6)
        self.assertEqual(c.pair(self.address), 0x05)

    def test_just_works_is_refused(self):
        b = self.b
        b.call(b"p")
        for io in (0, 1, 3):
            c = Central(b, bytes.fromhex("c1c2c3c4c5c9"), io=io)
            c.connect()
            c.take_pdus(6)
            self.assertEqual(c.pair(self.address), 0x03)
            c.disconnect()
        # A short key is refused too.
        c = Central(b, bytes.fromhex("c1c2c3c4c5ca"))
        c.connect()
        c.take_pdus(6)
        self.assertEqual(c.smp(bytes([1, 4, 0, 0x0D, 7, 7, 7])), [b"\x05\x06"])

    def test_fifth_bond_is_refused_and_old_bonds_stay(self):
        b = self.b
        centrals = []
        for i in range(4):
            c = self.paired(address=bytes([0xC0, 0, 0, 0, 0, i + 1]))
            centrals.append(c)
            c.disconnect()
        self.assertEqual(b.call(b"p"), b"\x00")
        f = b.facts()
        self.assertEqual((f["full"], f["pairing"], f["count"]), (True, False, 4))
        stranger = Central(b, bytes.fromhex("c5c5c5c5c5c5"))
        stranger.connect()
        self.assertEqual(b.take(0x0406), [struct.pack("<HB", HANDLE, 0x05)])
        stranger.disconnect()
        for i, c in enumerate(centrals):
            c.connect()
            c.encrypt()
            self.assertEqual(self.online(c)["connected"], i)
            c.disconnect()
        # Forgetting one makes room again.
        self.assertEqual(b.call(b"g\x01"), b"\x01")
        self.assertEqual(b.call(b"p"), b"\x01")

    def test_old_bond_during_window_is_sent_away(self):
        b = self.b
        c = self.paired()
        c.disconnect()
        self.assertEqual(b.call(b"p"), b"\x01")
        c.connect()
        c.encrypt()
        self.assertEqual(b.take(0x0406)[-1], struct.pack("<HB", HANDLE, 0x13))
        c.disconnect()
        self.assertTrue(b.facts()["pairing"])
        # Pairing again replaces the bond instead of adding one.
        c.connect()
        c.take_pdus(6)
        self.assertEqual(c.pair(self.address), 0)
        self.assertEqual(b.facts()["count"], 1)

    def test_pairing_starts_ends_current_link(self):
        b = self.b
        c = self.paired()
        b.commands.clear()
        self.assertEqual(b.call(b"p"), b"\x01")
        self.assertEqual(b.take(0x0406), [struct.pack("<HB", HANDLE, 0x13)])

    def test_invalid_public_key(self):
        b = self.b
        b.call(b"p")
        c = Central(b, bytes.fromhex("c1c2c3c4c5cb"))
        c.connect()
        c.take_pdus(6)
        r = c.smp(bytes([1, 4, 0, 0x0D, 16, 7, 7]))
        self.assertEqual(r[0][0], 2)
        r = c.smp(b"\x0c" + le(5, 32) + le(7, 32))
        self.assertEqual(r, [b"\x05\x0b"])

    def test_disconnect_mid_pairing_counts(self):
        b = self.b
        b.call(b"p")
        c = Central(b, bytes.fromhex("c1c2c3c4c5cc"))
        c.connect()
        c.take_pdus(6)
        self.assertIsNone(c.pair(self.address, stop_after=3))
        c.disconnect()
        c.connect()
        c.take_pdus(6)
        self.assertEqual(c.pair(self.address), 0x09)

    def test_timeouts(self):
        b = self.b
        b.call(b"p")
        c = Central(b, bytes.fromhex("c1c2c3c4c5cd"))
        c.connect()
        c.take_pdus(6)
        c.smp(bytes([1, 4, 0, 0x0D, 16, 7, 7]))
        b.advance(29000)
        self.assertEqual(b.take(0x0406), [])
        b.advance(1500)
        self.assertEqual(b.take(0x0406), [struct.pack("<HB", HANDLE, 0x13)], "SMP timeout")
        c.disconnect()
        # A link that never pairs is ended after a minute.
        b.advance(70000)
        c.connect()
        b.advance(59000)
        self.assertEqual(b.take(0x0406), [])
        b.advance(2000)
        self.assertEqual(b.take(0x0406), [struct.pack("<HB", HANDLE, 0x13)])

    def test_store_failure_drops_the_bond(self):
        b = self.b
        b.call(b"W\x01")
        b.call(b"p")
        c = Central(b, bytes.fromhex("c1c2c3c4c5ce"))
        c.connect()
        c.take_pdus(6)
        self.assertEqual(c.pair(self.address), 0)
        f = b.facts()
        self.assertEqual((f["count"], f["failure"]), (0, 2))
        self.assertEqual(b.take(0x0406)[-1], struct.pack("<HB", HANDLE, 0x05))


class Service(Base):
    def test_service_changed_only_when_the_hash_differs(self):
        b = self.b
        c = self.paired()
        c.exchange_mtu()
        c.discover()
        changed = c.handles(0x2A05)[0]
        c.write(c.cccd_of(changed), b"\x02\x00")
        c.disconnect()
        # An older database, as after a firmware update: change the stored hash.
        rec = bytearray(b.record())
        rec[-1] ^= 0xFF
        b.record(bytes(rec))
        self.assertEqual(b.call(b"i"), b"\x01")
        b.call(b"n")
        c.connect()
        c.encrypt()
        got = c.take_pdus(4)
        self.assertEqual(got, [struct.pack("<BHHH", INDICATE, changed, 1, 0xFFFF)])
        b.acl_out(4, bytes([CONFIRM]))
        c.disconnect()
        c.connect()
        c.encrypt()
        self.assertEqual(c.take_pdus(4), [], "confirmed: the host has the new hash")

    def test_parameter_update_falls_back_to_l2cap(self):
        b = self.b
        c = Central(b, bytes.fromhex("c1c2c3c4c5cf"))
        b.call(b"p")
        c.connect(interval=80)
        c.take_pdus(6)
        self.assertEqual(c.pair(self.address), 0)
        b.advance(2500)
        update = b.take(0x2013)
        self.assertEqual(len(update), 1)
        self.assertEqual(struct.unpack("<HHHHH", update[0][:10]), (HANDLE, 9, 24, 4, 400))
        b.le_event(0x03, struct.pack("<BHHHH", 0x1A, HANDLE, 80, 0, 400))
        sig = c.take_pdus(5)
        self.assertEqual(len(sig), 1)
        code, ident, length = struct.unpack("<BBH", sig[0][:4])
        self.assertEqual((code, length), (0x12, 8))
        self.assertEqual(struct.unpack("<HHHH", sig[0][4:]), (9, 24, 4, 400))
        b.acl_out(5, struct.pack("<BBHH", 0x13, ident, 2, 0))
        self.assertEqual(c.take_pdus(5), [])

    def test_no_controller_update(self):
        self.b.close()
        self.b = Bridge(optional=0)
        self.b.call(b"i")
        self.b.call(b"n")
        self.address = self.b.take(0x2005)[-1][::-1]
        c = Central(self.b, bytes.fromhex("c1c2c3c4c5d0"))
        self.b.call(b"p")
        c.connect(interval=6)
        c.take_pdus(6)
        self.assertEqual(c.pair(self.address), 0)
        self.b.advance(2500)
        self.assertEqual(self.b.take(0x2013), [])
        self.assertEqual(c.take_pdus(5)[0][0], 0x12)

    def test_flow_control_and_fragments(self):
        self.b.close()
        self.b = Bridge(acl_size=27, acl_count=2)
        self.b.call(b"i")
        self.b.call(b"n")
        self.address = self.b.take(0x2005)[-1][::-1]
        b = self.b
        c = self.paired()
        c.exchange_mtu(247)
        c.discover()
        report_map = c.handles(0x2A4B)[0]
        r = c.att(struct.pack("<BH", READ, report_map), piece=2)
        self.assertEqual(r[1:], release_map())
        self.assertEqual(b.max_outstanding, 2)
        for h in c.handles(0x2A4D)[:3]:
            c.write(c.cccd_of(h), b"\x01\x00")
        # Without completions the queue fills; the release still fits.
        b.auto_complete = False
        sent = 0
        while b.call(b"k\x01" + bytes([0, 0, 4, 0, 0, 0, 0, 0])) == b"\x01":
            sent += 1
        self.assertGreater(sent, 20)
        self.assertEqual(b.call(b"k\x01" + bytes(8)), b"\x01", "a release is kept room for")
        b.auto_complete = True
        b.complete()
        self.assertEqual(len(c.take_pdus(4)), sent + 1)
        self.assertEqual(b.call(b"k\x01" + bytes(8)), b"\x01")

    def test_turning_off(self):
        b = self.b
        c = self.paired()
        b.commands.clear()
        b.call(b"f")
        self.assertEqual(b.take(0x0406), [struct.pack("<HB", HANDLE, 0x15)])
        c.disconnect()
        self.assertEqual(b.facts()["state"], OFF)
        self.assertEqual(b.take(0x200A), [])
        self.assertEqual(b.call(b"p"), b"\x00")


class Malformed(Base):
    def setUp(self):
        super().setUp()
        self.c = self.paired()
        self.c.exchange_mtu(64)

    def error(self, pdu, request, handle, code):
        r = self.c.att(pdu)
        self.assertEqual(r, struct.pack("<BBHB", ERROR, request, handle, code), pdu.hex())

    def test_att(self):
        c = self.c
        self.error(struct.pack("<BH", READ, 0), READ, 0, 0x01)
        self.error(struct.pack("<BH", READ, 0x99), READ, 0x99, 0x01)
        self.error(b"\x0a\x01", READ, 0, 0x04)
        self.error(struct.pack("<BHH", FIND_INFO, 5, 4), FIND_INFO, 5, 0x01)
        self.error(struct.pack("<BHH", FIND_INFO, 0x80, 0xFFFF), FIND_INFO, 0x80, 0x0A)
        self.error(struct.pack("<BHHH", READ_GROUP, 1, 0xFFFF, 0x2803), READ_GROUP, 1, 0x10)
        self.error(struct.pack("<BHHH", READ_TYPE, 1, 0xFFFF, 0x1234), READ_TYPE, 1, 0x0A)
        self.error(struct.pack("<BHH", READ_BLOB, 3, 40), READ_BLOB, 3, 0x07)
        self.error(struct.pack("<BHH", 0x16, 3, 0) + b"x", 0x16, 0, 0x06)  # Prepare Write
        self.error(b"\x0e\x01\x00\x02\x00", 0x0E, 0, 0x06)  # Read Multiple
        c.discover()
        changed = c.handles(0x2A05)[0]
        self.error(struct.pack("<BH", READ, changed), READ, changed, 0x02)
        self.error(struct.pack("<BH", WRITE_REQ, 3) + b"x", WRITE_REQ, 3, 0x03)
        cccd = c.cccd_of(c.handles(0x2A4D)[0])
        self.error(struct.pack("<BH", WRITE_REQ, cccd) + b"\x01", WRITE_REQ, cccd, 0x0D)
        leds = c.handles(0x2A4D)[3]
        self.error(struct.pack("<BH", WRITE_REQ, leds) + b"\x01\x02", WRITE_REQ, leds, 0x0D)
        # 128-bit UUID form of a 16-bit one.
        base = bytes.fromhex("fb349b5f80000080001000000000000000")[:12]
        r = c.att(struct.pack("<BHH", READ_TYPE, 1, 0xFFFF) + base + struct.pack("<HH", 0x2A00, 0))
        self.assertEqual(r[0], READ_TYPE + 1)
        self.assertEqual(r[4:], b"Cardputer")
        # Unknown commands are ignored, unknown requests refused.
        self.assertIsNone(c.att(b"\x7f\x00"))
        self.assertIsNone(c.att(b"\xd2" + bytes(20)))
        self.error(b"\x3c", 0x3C, 0, 0x06)
        self.assertEqual(c.exchange_mtu(100), 247)

    def test_l2cap(self):
        b, c = self.b, self.c
        # Longer than any PDU we take: dropped whole, the link still works.
        b.acl_out(4, bytes([READ]) + bytes(400), piece=27)
        self.assertEqual(c.take_pdus(4), [])
        # A continuation with no start, and a fragment longer than announced.
        b.send("H", bytes([0x02]) + struct.pack("<HH", HANDLE | 1 << 12, 3) + b"abc")
        b.send("H", bytes([0x02]) + struct.pack("<HH", HANDLE | 2 << 12, 9) + struct.pack("<HH", 1, 4) + b"\x0a\x01\x00\x00\x00")
        # A header split over two fragments.
        pdu = struct.pack("<HHBH", 3, 4, READ, 3)
        b.send("H", bytes([0x02]) + struct.pack("<HH", HANDLE | 2 << 12, 1) + pdu[:1])
        b.send("H", bytes([0x02]) + struct.pack("<HH", HANDLE | 1 << 12, 6) + pdu[1:])
        self.assertEqual(c.take_pdus(4), [b"\x0bCardputer"])
        # Unknown channel and wrong handle.
        b.acl_out(0x40, b"hello")
        b.send("H", bytes([0x02]) + struct.pack("<HH", 0x41 | 2 << 12, 7) + pdu)
        self.assertEqual(b.pdus, [])
        # Signaling: an update request is for centrals, a disconnection for
        # an unknown channel, a credit-based connection for no LE_PSM.
        b.acl_out(5, struct.pack("<BBHHHHH", 0x12, 7, 8, 6, 6, 0, 100))
        self.assertEqual(c.take_pdus(5), [struct.pack("<BBHH", 1, 7, 2, 0)])
        b.acl_out(5, struct.pack("<BBHHH", 0x06, 8, 4, 0x40, 0x41))
        self.assertEqual(c.take_pdus(5), [struct.pack("<BBHHHH", 1, 8, 6, 2, 0x40, 0x41)])
        b.acl_out(5, struct.pack("<BBHHHHHH", 0x14, 9, 10, 0x80, 0x40, 23, 23, 1))
        self.assertEqual(c.take_pdus(5), [struct.pack("<BBH", 0x15, 9, 10) + bytes(8) + b"\x02\x00"])
        b.acl_out(5, struct.pack("<BBH", 0x55, 10, 0))
        self.assertEqual(c.take_pdus(5), [struct.pack("<BBHH", 1, 10, 2, 0)])
        b.acl_out(5, struct.pack("<BBH", 0x0A, 11, 5) + b"x")
        self.assertEqual(c.take_pdus(5), [struct.pack("<BBHH", 1, 11, 2, 0)])
        b.acl_out(5, struct.pack("<BBH", 0x0A, 12, 30) + bytes(30))
        self.assertEqual(c.take_pdus(5), [struct.pack("<BBHHH", 1, 12, 4, 1, 23)])
        b.acl_out(5, struct.pack("<BBH", 0x0A, 0, 0))
        self.assertEqual(c.take_pdus(5), [])
        self.assertEqual(c.exchange_mtu(100), 247)

    def test_smp(self):
        b, c = self.b, self.c
        self.assertEqual(c.smp(b"\x00"), [b"\x05\x07"])
        self.assertEqual(c.smp(b"\x20\x01"), [b"\x05\x07"])
        self.assertEqual(c.smp(b"\x01\x04\x00"), [b"\x05\x0a"])
        self.assertEqual(c.smp(bytes([1, 9, 0, 0x0D, 16, 7, 7])), [b"\x05\x0a"])
        self.assertEqual(c.smp(bytes([1, 4, 0, 0x0D, 17, 7, 7])), [b"\x05\x0a"])
        self.assertEqual(c.smp(b"\x03" + bytes(16)), [b"\x05\x08"], "nothing running")
        self.assertEqual(c.smp(b"\x0e\x00"), [])
        # Window open: out of order and wrong sizes inside a pairing.
        c.disconnect()
        b.call(b"p")
        c.connect()
        c.take_pdus(6)
        self.assertEqual(c.smp(bytes([1, 4, 0, 0x0D, 16, 7, 7]))[0][0], 2)
        self.assertEqual(c.smp(b"\x04" + bytes(16)), [b"\x05\x08"])
        b.advance(70000)
        c.disconnect()
        c.connect()
        c.take_pdus(6)
        self.assertEqual(c.smp(bytes([1, 4, 0, 0x0D, 16, 7, 7]))[0][0], 2)
        self.assertEqual(c.smp(b"\x0c" + bytes(10)), [b"\x05\x0a"])
        self.assertEqual(b.facts()["code"], -1)


class OutOfOrder(Base):
    def test_events_without_a_link(self):
        b = self.b
        b.le_event(0x05, struct.pack("<H", HANDLE) + bytes(10))
        self.assertEqual(b.take(0x201B), [struct.pack("<H", HANDLE)])
        b.event(0x08, struct.pack("<BHB", 0, HANDLE, 1))
        b.event(0x05, struct.pack("<BHB", 0, HANDLE, 0x13))
        b.event(0x13, struct.pack("<BHH", 1, HANDLE, 50))
        b.le_event(0x03, struct.pack("<BHHHH", 0, HANDLE, 6, 0, 100))
        b.acl_out(4, struct.pack("<BH", MTU_REQ, 100))
        self.assertEqual(b.pdus, [])
        # A central-role connection and a second link are refused.
        b.le_event(0x01, struct.pack("<BHBB", 0, 0x41, 0, 0) + bytes(6) + struct.pack("<HHHB", 24, 0, 400, 0))
        self.assertEqual(b.take(0x0406), [struct.pack("<HB", 0x41, 0x13)])
        c = self.paired()
        b.le_event(0x01, struct.pack("<BHBB", 0, 0x42, 1, 0) + bytes(6) + struct.pack("<HHHB", 24, 0, 400, 0))
        self.assertEqual(b.take(0x0406), [struct.pack("<HB", 0x42, 0x14)])
        # Encryption lost on the live link ends it.
        b.event(0x08, struct.pack("<BHB", 0x3D, HANDLE, 0))
        self.assertEqual(b.take(0x0406), [struct.pack("<HB", HANDLE, 0x05)])

    def test_random_traffic(self):
        rng = random.Random(7)
        b = self.b
        c = Central(b, bytes.fromhex("c1c2c3c4c5d1"))
        b.call(b"p")
        for _ in range(3000):
            pick = rng.randrange(9)
            if pick == 0:
                c.connect(interval=rng.randrange(6, 100))
            elif pick == 1:
                b.event(0x05, struct.pack("<BHB", 0, HANDLE, 0x13))
            elif pick == 2:
                b.le_event(0x05, struct.pack("<H", HANDLE) + rng.randbytes(10))
            elif pick == 3:
                b.event(0x08, struct.pack("<BHB", rng.choice((0, 0, 6)), HANDLE, rng.randrange(2)))
            elif pick == 4:
                cid = rng.choice((4, 5, 6, 6, 6))
                size = rng.randrange(0, 80)
                b.acl_out(cid, rng.randbytes(size), piece=rng.randrange(1, 30))
            elif pick == 5:
                b.advance(rng.randrange(0, 40000))
            elif pick == 6:
                b.call(rng.choice((b"p", b"s", b"g\x00", b"k\x01" + bytes(8), b"b\x10", b"n", b"f")))
            elif pick == 7:
                b.send("H", bytes([0x02]) + struct.pack("<HH", HANDLE | rng.randrange(4) << 12, 5) + rng.randbytes(5))
            else:
                b.event(0x13, struct.pack("<BHH", 1, HANDLE, rng.randrange(5)))
            b.pdus.clear()
            b.commands.clear()
            b.rx, b.rx_want = b"", None
        b.call(b"n")
        self.assertIn(b.facts()["state"], (ADVERTISING, CONNECTED, ONLINE))


class Primitives(unittest.TestCase):
    """The central's own functions against Vol 3 Part H Appendix D."""

    def test_vectors(self):
        self.assertEqual(cmac(bytes.fromhex("2b7e151628aed2a6abf7158809cf4f3c"), b"").hex(),
                         "bb1d6929e95937287fa37d129b756746")
        u = 0x20b003d2f297be2c5e2c83a7e9f9a5b9eff49111acf4fddbcc0301480e359de6
        v = 0x55188b3d32f6bb9a900afcfbeed4e72a59cb9ac2f19d7cfb6b4fdd49f47fc5fd
        x = 0xd5cb8454d177733effffb2ec712baeab
        y = 0xa6e8e7cc25a75f6e216583f7ff3dc4cf
        self.assertEqual(f4(u, v, x, 0), 0xf2c916f107a9bd1cf1eda1bea974872d)
        w = 0xec0234a357c8ad05341010a60a397d9b99796b13b4f866f1868d34f373bfa698
        mackey, ltk = f5(w, x, y, 0x0056123737bfce, 0x00a713702dcfc1)
        self.assertEqual(mackey, 0x2965f176a1084a02fd3f6a20ce636e20)
        self.assertEqual(ltk, 0x6986791169d7cd23980522b594750a38)
        self.assertEqual(f6(mackey, x, y, 0x12a3343bb453bb5408da42d20c2d0fc8, 0x010102,
                            0x0056123737bfce, 0x00a713702dcfc1),
                         0xe3c473989cd0e8c5d26c0b09da958f61)
        self.assertEqual(g2(u, v, x, y), 0x2f9ed5ba)
        self.assertEqual(ah(0xec0234a357c8ad05341010a60a397d9b, 0x708194), 0x0dfbaa)
        self.assertEqual(c1(0, 0x5783d52156ad6f0e6388274ec6702ee0, 0x07071000000101,
                            0x05000800000302, 1, 0xa1a2a3a4a5a6, 0, 0xb1b2b3b4b5b6),
                         0x1e1e3fef878988ead2a74dc5bef13b86)
        self.assertEqual(s1(0, 0x000f0e0d0c0b0a091122334455667788, 0x010203040506070899aabbccddeeff00),
                         0x9a1fe1f0e8b0f49b5b4216ae796da062)
        sk = 0x3f49f6d4a3c55f3874c9b3e3d2103f504aff607beb40b7995899b8a6cd3c1abd
        pk = mul(sk, G)
        self.assertEqual(pk[0], u)
        self.assertEqual(pk[1], 0xdc809c49652aeb6d63329abf5a52155c766345c28fed3024741c8ed01589d28b)


if __name__ == "__main__":
    unittest.main(verbosity=1)
