"""The access point's side of WPA3-Personal, for the Wi-Fi tests.

Written from IEEE 802.11-2020 12.4, 12.5.4 and 12.7 and from RFCs 4493,
5869 and 9380, separately from the C code: plain integers and affine
points here, no Montgomery form, no masks. Slow and not constant time.
"""
import hashlib
import hmac
import struct

P = 2**256 - 2**224 + 2**192 + 2**96 - 1
N = 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551
B = 0x5AC635D8AA3A93E7B3EBBD55769886BC651D06B0CC53B0F63BCE3C3E27D2604B
G = (0x6B17D1F2E12C4247F8BCE6E563A440F277037D812DEB33A0F4A13945D898C296,
     0x4FE342E2FE1A7F9B8EE7EB4A7C0F9E162BCE33576B315ECECBB6406837BF51F5)

STATUS_CHALLENGE, STATUS_TOKEN, STATUS_GROUP, STATUS_H2E = 15, 76, 77, 126


# P-256. A point is (x, y), or None for the point at infinity.
def right(x):
    return (x * x * x - 3 * x + B) % P


def root(a):
    """A square root of a, or None."""
    y = pow(a, (P + 1) // 4, P)
    return y if y * y % P == a % P else None


def add(p, q):
    if p is None or q is None:
        return p or q
    if p[0] == q[0]:
        if (p[1] + q[1]) % P == 0:
            return None
        slope = (3 * p[0] * p[0] - 3) * pow(2 * p[1], -1, P)
    else:
        slope = (q[1] - p[1]) * pow(q[0] - p[0], -1, P)
    x = (slope * slope - p[0] - q[0]) % P
    return x, (slope * (p[0] - x) - p[1]) % P


def times(k, p):
    out = None
    for bit in bin(k)[2:]:
        out = add(out, out)
        if bit == "1":
            out = add(out, p)
    return out


def pack(p):
    return p[0].to_bytes(32, "big") + p[1].to_bytes(32, "big")


def unpack(data):
    """None unless both coordinates are in range and on the curve."""
    x, y = int.from_bytes(data[:32], "big"), int.from_bytes(data[32:64], "big")
    return (x, y) if x < P and y < P and y * y % P == right(x) else None


def sswu(u):
    """The simplified SWU map as RFC 9380 6.6.2 states it."""
    z, a = P - 10, P - 3
    t = (z * z * pow(u, 4, P) + z * u * u) % P
    if t:
        x = -B * pow(a, -1, P) * (1 + pow(t, -1, P)) % P
    else:
        x = B * pow(z * a, -1, P) % P
    y = root(right(x))
    if y is None:
        x = z * u * u * x % P
        y = root(right(x))
    return x, y if y % 2 == u % 2 else P - y


def sha256(key, *parts):
    return hmac.new(key, b"".join(parts), hashlib.sha256).digest()


def kdf(key, label, context, size):
    out = b""
    for i in range(1, size // 32 + 2):
        out += sha256(key, struct.pack("<H", i), label, context, struct.pack("<H", 8 * size))
    return out[:size]


def expand(key, info, size):
    """HKDF-Expand, RFC 5869."""
    out = last = b""
    for i in range(1, size // 32 + 2):
        last = sha256(key, last, info, bytes([i]))
        out += last
    return out[:size]


def element_hunted(password, a, b):
    """Hunting and pecking, 12.4.4.2.2: the first counter that gives a point."""
    counter = 1
    while True:
        seed = sha256(max(a, b) + min(a, b), password, bytes([counter]))
        x = int.from_bytes(kdf(seed, b"SAE Hunting and Pecking", P.to_bytes(32, "big"), 32), "big")
        y = root(right(x)) if x < P else None
        if y is not None:
            return x, y if y % 2 == seed[31] % 2 else P - y
        counter += 1


def element_direct(password, ssid, a, b):
    """Hash-to-element, 12.4.4.2.3 and 12.4.5.2."""
    seed = sha256(ssid, password)
    u1 = int.from_bytes(expand(seed, b"SAE Hash to Element u1 P1", 48), "big") % P
    u2 = int.from_bytes(expand(seed, b"SAE Hash to Element u2 P2", 48), "big") % P
    pt = add(sswu(u1), sswu(u2))
    value = int.from_bytes(sha256(bytes(32), max(a, b), min(a, b)), "big") % (N - 1) + 1
    return times(value, pt)


class Sae:
    """One exchange of the access point `own` with the station `peer`."""

    def __init__(self, password, ssid, own, peer, h2e, secret=(0x1234567, 0x89ABCDE)):
        self.h2e = h2e
        self.rand, self.mask = secret
        if h2e:
            self.pwe = element_direct(password.encode(), ssid, own, peer)
        else:
            self.pwe = element_hunted(password.encode(), own, peer)
        x, y = times(self.mask, self.pwe)
        self.commit = ((self.rand + self.mask) % N).to_bytes(32, "big") + pack((x, P - y))
        self.counter = 0
        self.kck = None

    def process(self, commit):
        """The station's scalar and element."""
        scalar, point = int.from_bytes(commit[:32], "big"), unpack(commit[32:96])
        assert 1 < scalar < N and point, "a commit nobody may send"
        k = times(self.rand, add(times(scalar, self.pwe), point))[0].to_bytes(32, "big")
        total = (scalar + int.from_bytes(self.commit[:32], "big")) % N
        total = total.to_bytes(32, "big")
        out = kdf(sha256(bytes(32), k), b"SAE KCK and PMK", total, 64)
        self.kck, self.pmk, self.pmkid = out[:32], out[32:], total[:16]
        self.peer = commit[:96]

    def confirm(self):
        self.counter += 1
        count = struct.pack("<H", self.counter)
        return count + sha256(self.kck, count, self.commit, self.peer)

    def genuine(self, confirm):
        return hmac.compare_digest(
            sha256(self.kck, confirm[:2], self.peer, self.commit), confirm[2:34])


# AES-CMAC, RFC 4493, over the AES of test_wifi.py.
def cmac(aes, data):
    def twice(v):
        n = int.from_bytes(v, "big") << 1
        return ((n ^ 0x87) & (2**128 - 1) if n >> 128 else n).to_bytes(16, "big")

    k1 = twice(aes.encrypt(bytes(16)))
    whole = len(data) > 0 and len(data) % 16 == 0
    blocks = [data[i:i + 16] for i in range(0, len(data), 16)] or [b""]
    last = blocks.pop()
    if whole:
        last = bytes(a ^ b for a, b in zip(last, k1))
    else:
        last = bytes(a ^ b for a, b in zip((last + b"\x80").ljust(16, b"\0"), twice(k1)))
    x = bytes(16)
    for block in blocks + [last]:
        x = aes.encrypt(bytes(a ^ b for a, b in zip(x, block)))
    return x


def bip(aes, key_id, ipn, frame):
    """A group-addressed management frame with its MIC element."""
    mme = bytes([76, 16]) + struct.pack("<H", key_id) + ipn.to_bytes(6, "little")
    aad = bytes([frame[0], frame[1] & ~0x38]) + frame[4:22]
    return frame + mme + cmac(aes, aad + frame[24:] + mme + bytes(8))[:8]
