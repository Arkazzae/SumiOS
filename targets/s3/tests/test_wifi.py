"""An access point and WPA2-PSK authenticator against the native station.

The authenticator here is written separately from the C code, from
IEEE 802.11-2020 clause 12 and RFCs 3394 and 3610. Only the standard
library is used: hashlib for SHA-1 and PBKDF2, hmac for HMAC, and a
small AES-128 below. If the `cryptography` package is importable, the
AES is also checked against it. Nothing here opens a network or device.
"""
import hashlib
import hmac
from pathlib import Path
import struct
import subprocess
import sys
import unittest

BRIDGE = Path(sys.argv.pop(1)).resolve()

AP = bytes.fromhex("021122334455")
STA = bytes.fromhex("02aabbccddee")
PEER = bytes.fromhex("020102030405")
SSID = b"SumiNet"
PASS = "correct horse battery"
CHANNEL = 6


# AES-128, FIPS 197. State is four columns of four bytes.
def _xtime(b):
    b <<= 1
    return (b ^ 0x11B) if b & 0x100 else b


def _mul(a, b):
    out = 0
    while b:
        if b & 1:
            out ^= a
        a = _xtime(a)
        b >>= 1
    return out


def _make_sbox():
    exp, log = [0] * 255, [0] * 256
    x = 1
    for i in range(255):
        exp[i] = x
        log[x] = i
        x = _mul(x, 3)
    sbox = []
    for value in range(256):
        inv = 0 if value == 0 else exp[(255 - log[value]) % 255]
        out = 0x63
        for shift in range(5):
            out ^= ((inv << shift) | (inv >> (8 - shift))) & 0xFF
        sbox.append(out)
    return sbox


SBOX = _make_sbox()


class AES128:
    def __init__(self, key):
        assert len(key) == 16
        words = [list(key[i:i + 4]) for i in range(0, 16, 4)]
        rcon = 1
        for i in range(4, 44):
            temp = list(words[i - 1])
            if i % 4 == 0:
                temp = [SBOX[b] for b in temp[1:] + temp[:1]]
                temp[0] ^= rcon
                rcon = _xtime(rcon)
            words.append([a ^ b for a, b in zip(words[i - 4], temp)])
        self.round_keys = [sum(words[4 * r:4 * r + 4], []) for r in range(11)]

    def encrypt(self, block):
        state = [b ^ k for b, k in zip(block, self.round_keys[0])]
        for rnd in range(1, 11):
            state = [SBOX[b] for b in state]
            # Shift row r of column c from column c + r.
            state = [state[((c + r) % 4) * 4 + r] for c in range(4) for r in range(4)]
            if rnd != 10:
                mixed = []
                for c in range(4):
                    a = state[4 * c:4 * c + 4]
                    mixed += [
                        _mul(a[0], 2) ^ _mul(a[1], 3) ^ a[2] ^ a[3],
                        a[0] ^ _mul(a[1], 2) ^ _mul(a[2], 3) ^ a[3],
                        a[0] ^ a[1] ^ _mul(a[2], 2) ^ _mul(a[3], 3),
                        _mul(a[0], 3) ^ a[1] ^ a[2] ^ _mul(a[3], 2),
                    ]
                state = mixed
            state = [b ^ k for b, k in zip(state, self.round_keys[rnd])]
        return bytes(state)


def xor(a, b):
    return bytes(x ^ y for x, y in zip(a, b))


def key_wrap(kek, plain):
    """RFC 3394 section 2.2.1, index-based form."""
    aes = AES128(kek)
    n = len(plain) // 8
    a = b"\xa6" * 8
    r = [plain[8 * i:8 * i + 8] for i in range(n)]
    for j in range(6):
        for i in range(n):
            b = aes.encrypt(a + r[i])
            a = xor(b[:8], (n * j + i + 1).to_bytes(8, "big"))
            r[i] = b[8:]
    return a + b"".join(r)


def ccm(key, nonce, aad, data, decrypt=False, tag=None):
    """RFC 3610 with M = 8 and L = 2."""
    aes = AES128(key)
    blocks = bytes([0x40 | (3 << 3) | 1]) + nonce + len(data).to_bytes(2, "big")
    head = len(aad).to_bytes(2, "big") + aad
    head += bytes(-len(head) % 16)

    def keystream(i):
        return aes.encrypt(bytes([1]) + nonce + i.to_bytes(2, "big"))

    out = bytearray()
    for i in range(0, len(data), 16):
        out += xor(data[i:i + 16], keystream(i // 16 + 1))
    plain = bytes(out) if decrypt else data
    body = plain + bytes(-len(plain) % 16)
    x = aes.encrypt(blocks)
    for i in range(0, len(head + body), 16):
        x = aes.encrypt(xor(x, (head + body)[i:i + 16]))
    mic = xor(x[:8], keystream(0))
    if decrypt:
        return plain if hmac.compare_digest(mic, tag) else None
    return bytes(out), mic


def prf(key, label, data, size):
    out = b""
    i = 0
    while len(out) < size:
        out += hmac.new(key, label + b"\0" + data + bytes([i]), hashlib.sha1).digest()
        i += 1
    return out[:size]


def pmk(passphrase, ssid):
    return hashlib.pbkdf2_hmac("sha1", passphrase.encode(), ssid, 4096, 32)


def ptk(pmk_value, aa, spa, anonce, snonce):
    data = min(aa, spa) + max(aa, spa) + min(anonce, snonce) + max(anonce, snonce)
    return prf(pmk_value, b"Pairwise key expansion", data, 48)


# Frames.
def mgmt(kind, body, da=STA, sa=AP, bssid=AP, seq=0):
    return bytes([kind, 0]) + b"\0\0" + da + sa + bssid + struct.pack("<H", seq << 4) + body


RSN_WPA2 = bytes([48, 20, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 4,
                  1, 0, 0, 0x0F, 0xAC, 2, 0x0C, 0])


def beacon(rsn=RSN_WPA2, ssid=SSID, channel=CHANNEL, bssid=AP, privacy=True):
    capability = 0x0001 | (0x0010 if privacy else 0)
    body = bytes(8) + struct.pack("<HH", 100, capability)
    body += bytes([0, len(ssid)]) + ssid
    body += bytes([1, 8, 0x82, 0x84, 0x8B, 0x96, 0x0C, 0x12, 0x18, 0x24])
    body += bytes([3, 1, channel])
    body += rsn
    return mgmt(0x80, body, da=b"\xff" * 6, sa=bssid, bssid=bssid)


def elements(body):
    out = {}
    while len(body) >= 2:
        out.setdefault(body[0], body[2:2 + body[1]])
        body = body[2 + body[1]:]
    return out


SNAP = b"\xaa\xaa\x03\x00\x00\x00"


def ccmp_aad_nonce(header, pn, qos):
    fc0 = header[0] & 0x8F
    fc1 = (header[1] & ~0x38 & 0xFF) | 0x40
    if qos:
        fc1 &= 0x7F
    aad = bytes([fc0, fc1]) + header[4:22] + bytes([header[22] & 0x0F, 0])
    tid = 0
    if qos:
        tid = header[24] & 0x0F
        aad += bytes([tid, 0])
    nonce = bytes([tid]) + header[10:16] + pn.to_bytes(6, "big")
    return aad, nonce


def ccmp_encrypt(tk, header, payload, pn, key_id=0):
    qos = header[0] & 0x80
    header = bytes([header[0], header[1] | 0x40]) + header[2:]
    aad, nonce = ccmp_aad_nonce(header, pn, qos)
    p = pn.to_bytes(6, "little")
    ccmp_header = bytes([p[0], p[1], 0, 0x20 | key_id << 6, p[2], p[3], p[4], p[5]])
    cipher, mic = ccm(tk, nonce, aad, payload)
    return header + ccmp_header + cipher + mic


def ccmp_decrypt(tk, frame):
    qos = frame[0] & 0x80
    size = 26 if qos else 24
    header, ccmp_header, rest = frame[:size], frame[size:size + 8], frame[size + 8:]
    assert header[1] & 0x40 and ccmp_header[3] & 0x20
    pn = int.from_bytes(ccmp_header[:2] + ccmp_header[4:8], "little")
    aad, nonce = ccmp_aad_nonce(header, pn, qos)
    plain = ccm(tk, nonce, aad, rest[:-8], decrypt=True, tag=rest[-8:])
    return pn, ccmp_header[3] >> 6, plain


# EAPOL-Key, 12.7.2.
INFO_V2, PAIRWISE, INSTALL, ACK, MIC, SECURE, ENCRYPTED = 2, 8, 64, 128, 256, 512, 4096


def eapol_key(info, replay, nonce=bytes(32), data=b"", rsc=bytes(8), kck=None):
    body = bytes([2]) + struct.pack(">HHQ", info, 16 if info & PAIRWISE else 0, replay)
    body += nonce + bytes(16) + rsc + bytes(8) + bytes(16) + struct.pack(">H", len(data)) + data
    frame = bytes([2, 3]) + struct.pack(">H", len(body)) + body
    if kck is not None:
        mic = hmac.new(kck, frame, hashlib.sha1).digest()[:16]
        frame = frame[:81] + mic + frame[97:]
    return frame


def parse_key(frame):
    assert frame[1] == 3 and frame[4] == 2
    info, length, replay = struct.unpack(">HHQ", frame[5:17])
    size = struct.unpack(">H", frame[97:99])[0]
    return {"info": info, "replay": replay, "nonce": frame[17:49], "mic": frame[81:97],
            "data": frame[99:99 + size], "raw": frame}


def mic_ok(kck, frame):
    zeroed = frame[:81] + bytes(16) + frame[97:]
    return hmac.compare_digest(hmac.new(kck, zeroed, hashlib.sha1).digest()[:16], frame[81:97])


def gtk_kde(key_id, gtk):
    return bytes([0xDD, 6 + len(gtk), 0x00, 0x0F, 0xAC, 1, key_id, 0]) + gtk


def pad_key_data(data):
    if len(data) % 8 or len(data) < 16:
        data += b"\xdd"
        data += bytes(-len(data) % 8)
        data += bytes(max(0, 16 - len(data)))
    return data


class Bridge:
    def __init__(self, active=False, offload=False):
        self.proc = subprocess.Popen([str(BRIDGE)], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.now = 0
        self.channel = 0
        self.call("I", STA + bytes([active, offload]))

    def close(self):
        self.proc.stdin.close()
        self.proc.wait(timeout=10)
        self.proc.stdout.close()
        assert self.proc.returncode == 0

    def call(self, kind, payload=b""):
        self.proc.stdin.write(kind.encode() + struct.pack("<H", len(payload)) + payload)
        self.proc.stdin.flush()
        out = []
        while True:
            head = self.proc.stdout.read(3)
            assert len(head) == 3, "bridge stopped"
            size = struct.unpack("<H", head[1:])[0]
            data = self.proc.stdout.read(size)
            kind_out = chr(head[0])
            if kind_out == "Z":
                return out
            if kind_out == "H":
                self.channel = data[0]
            out.append((kind_out, data))

    def tick(self, ms):
        return self.call("T", struct.pack("<I", ms))

    def receive(self, frame, rssi=-40, channel=CHANNEL, decrypted=False):
        return self.call("R", bytes([rssi & 0xFF, channel, decrypted]) + frame)

    def connect(self, ssid, passphrase):
        return self.call("C", bytes([len(ssid)]) + ssid + passphrase.encode())

    def state(self):
        return self.call("Q")[0][1][0]


def frames(out):
    """Frames sent as given."""
    return [d for k, d in out if k == "F"]


def hardware_frames(out):
    """Frames the station asked the hardware to encrypt."""
    return [d for k, d in out if k == "X"]


def events(out):
    return [(d[0], struct.unpack("<I", d[1:])[0]) for k, d in out if k == "V"]


# Station events and states, as in station.h.
SCAN_DONE, CONNECTED, DISCONNECTED, NOT_FOUND, UNSUPPORTED, WRONG_PASSWORD, FAILED = range(7)
IDLE, DERIVING, SCANNING, AUTHENTICATING, ASSOCIATING, HANDSHAKE, CONNECTED_STATE, WAITING = range(8)


class AccessPoint:
    """One BSS with a passphrase, driving the station through a bridge."""

    def __init__(self, bridge, passphrase=PASS):
        self.bridge = bridge
        self.pmk = pmk(passphrase, SSID)
        self.replay = 0
        self.anonce = bytes(range(0x80, 0xA0))
        self.gtk = bytes(range(0x30, 0x40))
        self.gtk_id = 1
        self.tk = None
        self.pn = 0
        self.group_pn = 0

    def scan_until_auth(self, rsn=RSN_WPA2):
        """Tick through the passive scan, beacon on our channel, return the auth request."""
        for _ in range(200):
            if self.bridge.channel == CHANNEL:
                self.bridge.receive(beacon(rsn))
            out = self.bridge.tick(130)
            auth = [f for f in frames(out) if f[0] == 0xB0]
            if auth:
                return auth[0], out
        raise AssertionError("no authentication request")

    def associate(self):
        auth, _ = self.scan_until_auth()
        assert auth[4:10] == AP and auth[10:16] == STA
        assert auth[24:30] == b"\0\0\1\0\0\0"
        out = self.bridge.receive(mgmt(0xB0, b"\0\0\2\0\0\0"))
        assoc = frames(out)[0]
        assert assoc[0] == 0x00 and assoc[4:10] == AP
        found = elements(assoc[28:])
        assert found[0] == SSID
        assert bytes([48, 20]) + found[48] == bytes([48, 20, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F,
                                                     0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 2, 0, 0])
        self.sta_rsn = bytes([48, len(found[48])]) + found[48]
        out = self.bridge.receive(mgmt(0x10, struct.pack("<HHH", 0x0011, 0, 0xC001)))
        assert frames(out) == []
        assert self.bridge.state() == HANDSHAKE

    def data_frame(self, payload, encrypted=None, qos_tid=None, da=STA, group_key=False, sa=PEER):
        kind = 0x88 if qos_tid is not None else 0x08
        header = bytes([kind, 0x02]) + b"\0\0" + da + AP + sa + struct.pack("<H", 0x0120)
        if qos_tid is not None:
            header += bytes([qos_tid, 0])
        body = SNAP + payload
        if encrypted is None:
            return header + body
        if group_key:
            self.group_pn += 1
            return ccmp_encrypt(encrypted, header, body, self.group_pn, self.gtk_id)
        self.pn += 1
        return ccmp_encrypt(encrypted, header, body, self.pn)

    def eapol(self, key_frame, encrypted=False):
        return self.data_frame(b"\x88\x8e" + key_frame, self.tk if encrypted else None)

    def sent_eapol(self, out, encrypted=False):
        result = []
        for f in frames(out):
            if f[0] & 0x0C != 0x08:
                continue
            assert f[1] & 0x01 and f[4:10] == AP and f[10:16] == STA
            if encrypted:
                assert f[1] & 0x40
                _, _, body = ccmp_decrypt(self.tk, f)
                assert body is not None
            else:
                assert not f[1] & 0x40
                body = f[24:]
            assert body[:8] == SNAP + b"\x88\x8e"
            result.append(parse_key(body[8:]))
        return result

    def message1(self):
        self.replay += 1
        out = self.bridge.receive(self.eapol(eapol_key(INFO_V2 | PAIRWISE | ACK, self.replay,
                                                       self.anonce)))
        return self.sent_eapol(out)

    def message3(self, kck=None, rsn=RSN_WPA2, replay=None, encrypted=False):
        if replay is None:
            self.replay += 1
            replay = self.replay
        data = key_wrap(self.ptk[16:32], pad_key_data(rsn + gtk_kde(self.gtk_id, self.gtk)))
        frame = eapol_key(INFO_V2 | PAIRWISE | INSTALL | ACK | MIC | SECURE | ENCRYPTED, replay,
                          self.anonce, data, rsc=(5).to_bytes(8, "little"),
                          kck=self.ptk[:16] if kck is None else kck)
        return self.bridge.receive(self.eapol(frame, encrypted))

    def handshake(self):
        m2 = self.message1()
        assert len(m2) == 1
        m2 = m2[0]
        assert m2["info"] == INFO_V2 | PAIRWISE | MIC and m2["replay"] == self.replay
        assert m2["data"] == self.sta_rsn
        self.snonce = m2["nonce"]
        self.ptk = ptk(self.pmk, AP, STA, self.anonce, self.snonce)
        if not mic_ok(self.ptk[:16], m2["raw"]):
            return None
        out = self.message3()
        m4 = self.sent_eapol(out)
        assert len(m4) == 1 and mic_ok(self.ptk[:16], m4[0]["raw"])
        assert m4[0]["info"] == INFO_V2 | PAIRWISE | MIC | SECURE
        assert m4[0]["replay"] == self.replay and m4[0]["data"] == b""
        self.tk = self.ptk[32:48]
        return out


    def rekey(self, anonce, hardware=False):
        """PTK rekey while connected. All four messages travel under the
        current TK: CCMP in software, or marked decrypted and sent with
        encrypt on when the hardware holds the key. Message 3 carries
        the current GTK with an RSC of 5."""

        def send(frame):
            if hardware:
                return self.bridge.receive(self.eapol(frame), decrypted=True)
            return self.bridge.receive(self.eapol(frame, encrypted=True))

        def replies(out):
            if hardware:
                assert frames(out) == []
                bodies = [f[24:] for f in hardware_frames(out)]
            else:
                bodies = []
                for f in frames(out):
                    assert f[1] & 0x40
                    bodies.append(ccmp_decrypt(self.tk, f)[2])
            for body in bodies:
                assert body[:8] == SNAP + b"\x88\x8e"
            return [parse_key(body[8:]) for body in bodies]

        self.anonce = anonce
        self.replay += 1
        m2 = replies(send(eapol_key(INFO_V2 | PAIRWISE | ACK, self.replay, anonce)))
        assert len(m2) == 1
        new = ptk(self.pmk, AP, STA, anonce, m2[0]["nonce"])
        assert mic_ok(new[:16], m2[0]["raw"])
        self.ptk = new
        self.replay += 1
        data = key_wrap(new[16:32], pad_key_data(RSN_WPA2 + gtk_kde(self.gtk_id, self.gtk)))
        out = send(eapol_key(INFO_V2 | PAIRWISE | INSTALL | ACK | MIC | SECURE | ENCRYPTED,
                             self.replay, anonce, data, rsc=(5).to_bytes(8, "little"),
                             kck=new[:16]))
        m4 = replies(out)
        assert len(m4) == 1 and mic_ok(new[:16], m4[0]["raw"])
        assert m4[0]["info"] == INFO_V2 | PAIRWISE | MIC | SECURE
        self.tk = new[32:48]
        self.pn = 0
        return out


def ether(dst, src, kind, payload):
    return dst + src + struct.pack(">H", kind) + payload


class Handshake(unittest.TestCase):
    def setUp(self):
        self.bridge = Bridge()
        self.ap = AccessPoint(self.bridge)

    def tearDown(self):
        self.bridge.close()

    def test_connect_and_exchange_data(self):
        out = self.bridge.connect(SSID, PASS)
        self.assertEqual(out[-1], ("B", b"\1"))
        self.assertEqual(self.bridge.state(), DERIVING)
        self.ap.associate()
        out = self.ap.handshake()
        self.assertIsNotNone(out)
        keys = [d for k, d in out if k == "K"]
        self.assertEqual(keys, [bytes([1, 0]) + self.ap.tk,
                                bytes([0, self.ap.gtk_id]) + self.ap.gtk])
        self.assertEqual(events(out), [(CONNECTED, 0)])
        self.assertEqual(self.bridge.state(), CONNECTED_STATE)

        # Access point to station: CCMP, QoS TID 5, delivered as Ethernet II.
        ip = bytes.fromhex("4500001c000100004001") + bytes(18)
        frame = self.ap.data_frame(b"\x08\x00" + ip, self.ap.tk, qos_tid=5)
        out = self.bridge.receive(frame)
        self.assertEqual(out, [("P", ether(STA, PEER, 0x0800, ip))])
        # The same packet again is a replay.
        self.assertEqual(self.bridge.receive(frame), [])
        # A lower PN on another TID is fresh; on the same TID it is not.
        self.ap.pn = 0
        out = self.bridge.receive(self.ap.data_frame(b"\x08\x00" + ip, self.ap.tk, qos_tid=3))
        self.assertEqual(len(out), 1)
        self.ap.pn = 0
        self.assertEqual(self.bridge.receive(self.ap.data_frame(b"\x08\x00" + ip, self.ap.tk,
                                                                qos_tid=5)), [])
        self.ap.pn = 10
        # A flipped bit in the MIC or the body.
        bad = bytearray(self.ap.data_frame(b"\x08\x00" + ip, self.ap.tk))
        bad[-1] ^= 1
        self.assertEqual(self.bridge.receive(bytes(bad)), [])
        bad = bytearray(self.ap.data_frame(b"\x08\x00" + ip, self.ap.tk))
        bad[40] ^= 1
        self.assertEqual(self.bridge.receive(bytes(bad)), [])
        # Plaintext data after the keys are in place is dropped, even when
        # marked as decrypted: no key is in the hardware.
        self.assertEqual(self.bridge.receive(self.ap.data_frame(b"\x08\x00" + ip)), [])
        self.assertEqual(self.bridge.receive(self.ap.data_frame(b"\x08\x00" + ip),
                                             decrypted=True), [])
        # Broadcast with the GTK. Its PN must exceed the RSC of 5 from message 3.
        arp = bytes(28)
        self.ap.group_pn = 5
        out = self.bridge.receive(self.ap.data_frame(b"\x08\x06" + arp, self.ap.gtk,
                                                     da=b"\xff" * 6, group_key=True))
        self.assertEqual(out, [("P", ether(b"\xff" * 6, PEER, 0x0806, arp))])
        self.ap.group_pn = 4
        out = self.bridge.receive(self.ap.data_frame(b"\x08\x06" + arp, self.ap.gtk,
                                                     da=b"\xff" * 6, group_key=True))
        self.assertEqual(out, [])
        # Our own broadcast, relayed by the AP, is not delivered back.
        self.ap.group_pn = 20
        out = self.bridge.receive(self.ap.data_frame(b"\x08\x06" + arp, self.ap.gtk,
                                                     da=b"\xff" * 6, group_key=True, sa=STA))
        self.assertEqual(out, [])

        # Station to access point.
        payload = bytes(range(60))
        out = self.bridge.call("E", ether(PEER, STA, 0x0800, payload))
        self.assertEqual(out[-1], ("B", b"\1"))
        sent = frames(out)[0]
        self.assertEqual(sent[:2], b"\x08\x41")
        self.assertEqual(sent[4:10] + sent[10:16] + sent[16:22], AP + STA + PEER)
        pn, key_id, body = ccmp_decrypt(self.ap.tk, sent)
        self.assertEqual((pn, key_id), (1, 0))
        self.assertEqual(body, SNAP + b"\x08\x00" + payload)
        out = self.bridge.call("E", ether(PEER, STA, 0x0800, payload))
        self.assertEqual(ccmp_decrypt(self.ap.tk, frames(out)[0])[0], 2)

        # The AP lost message 4 and sends message 3 again with a new counter:
        # message 4 goes out in the clear again and nothing is reinstalled.
        out = self.ap.message3()
        m4 = self.ap.sent_eapol(out)
        self.assertEqual(len(m4), 1)
        self.assertEqual(m4[0]["replay"], self.ap.replay)
        self.assertEqual([k for k, _ in out], ["F"])
        # A replayed message 3, or message 1, with an old counter is ignored.
        self.assertEqual(self.ap.message3(replay=self.ap.replay), [])
        self.assertEqual(self.ap.message3(replay=1), [])
        self.assertEqual(self.bridge.receive(self.ap.eapol(
            eapol_key(INFO_V2 | PAIRWISE | ACK, 1, self.ap.anonce))), [])
        # Message 3 with a wrong MIC is ignored, and does not move the counter.
        self.assertEqual(self.ap.message3(kck=bytes(16), replay=self.ap.replay + 5), [])
        out = self.ap.message3(replay=self.ap.replay + 1)
        self.assertEqual(len(self.ap.sent_eapol(out)), 1)
        self.ap.replay += 1

        # Group key handshake, inside CCMP: new GTK with key ID 2.
        self.ap.gtk, self.ap.gtk_id = bytes(range(0x50, 0x60)), 2
        self.ap.replay += 1
        data = key_wrap(self.ap.ptk[16:32], pad_key_data(gtk_kde(2, self.ap.gtk)))
        group1 = eapol_key(INFO_V2 | ACK | MIC | SECURE | ENCRYPTED, self.ap.replay, data=data,
                           kck=self.ap.ptk[:16])
        out = self.bridge.receive(self.ap.eapol(group1, encrypted=True))
        group2 = self.ap.sent_eapol(out, encrypted=True)
        self.assertEqual(len(group2), 1)
        self.assertEqual(group2[0]["info"], INFO_V2 | MIC | SECURE)
        self.assertTrue(mic_ok(self.ap.ptk[:16], group2[0]["raw"]))
        self.assertIn(("K", bytes([0, 2]) + self.ap.gtk), out)
        self.ap.group_pn = 0
        out = self.bridge.receive(self.ap.data_frame(b"\x08\x06" + arp, self.ap.gtk,
                                                     da=b"\xff" * 6, group_key=True))
        self.assertEqual(len(out), 1)
        # The same group message replayed: ignored.
        self.assertEqual(self.bridge.receive(self.ap.eapol(group1, encrypted=True)), [])

        # Deauthentication: report, wait, scan again.
        out = self.bridge.receive(mgmt(0xC0, b"\x07\x00"))
        self.assertEqual(events(out), [(DISCONNECTED, 7)])
        self.assertIn(("K", bytes([1, 0])), out)
        self.assertEqual(self.bridge.state(), WAITING)
        self.assertEqual(self.bridge.call("E", ether(PEER, STA, 0x0800, payload)), [("B", b"\0")])
        self.bridge.tick(999)
        self.assertEqual(self.bridge.state(), WAITING)
        self.bridge.tick(1)
        self.assertEqual(self.bridge.state(), SCANNING)
        # The PMK is kept: the second association needs no new derivation.
        ap2 = AccessPoint(self.bridge)
        ap2.anonce = bytes(range(32))
        ap2.associate()
        self.assertIsNotNone(ap2.handshake())

        # Leaving sends a deauthentication with reason 3.
        out = self.bridge.call("D")
        sent = frames(out)
        self.assertEqual(len(sent), 1)
        self.assertEqual(sent[0][0], 0xC0)
        self.assertEqual(sent[0][24:26], b"\x03\x00")
        self.assertEqual(self.bridge.state(), IDLE)

    def test_wrong_passphrase(self):
        self.bridge.connect(SSID, "not the passphrase")
        for attempt in range(2):
            self.ap.associate()
            self.assertIsNone(self.ap.handshake())
            # No message 3 comes. The station gives up after its timeout.
            out = self.bridge.tick(1999)
            self.assertEqual(out, [])
            out = self.bridge.tick(1)
            sent = frames(out)
            self.assertEqual(len(sent), 1)
            self.assertEqual(sent[0][0], 0xC0)
            self.assertEqual(sent[0][24:26], b"\x0f\x00")
            if attempt == 0:
                self.assertEqual(self.bridge.state(), WAITING)
                self.bridge.tick(1000)
        self.assertEqual(events(out), [(WRONG_PASSWORD, 0)])
        self.assertEqual(self.bridge.state(), IDLE)

    def test_repeated_message1_is_bounded(self):
        self.bridge.connect(SSID, PASS)
        self.ap.associate()
        sent = 0
        out = []
        for _ in range(10):
            sent += len(self.ap.message1())
            out = self.bridge.tick(1500)
            if frames(out):
                break
        # The overall limit is three handshake timeouts after association.
        self.assertEqual(sent, 4)
        self.assertEqual(frames(out)[0][24:26], b"\x0f\x00")
        self.assertEqual(self.bridge.state(), WAITING)

    def test_key_offload(self):
        self.bridge.close()
        self.bridge = Bridge(offload=True)
        self.ap = AccessPoint(self.bridge)
        self.bridge.connect(SSID, PASS)
        self.ap.associate()
        out = self.ap.handshake()
        self.assertEqual(events(out), [(CONNECTED, 0)])
        # The driver now decrypts: frames reach the station in the clear,
        # marked as decrypted.
        payload = bytes(range(40))
        out = self.bridge.receive(self.ap.data_frame(b"\x08\x00" + payload), decrypted=True)
        self.assertEqual(out, [("P", ether(STA, PEER, 0x0800, payload))])
        out = self.bridge.receive(self.ap.data_frame(b"\x08\x06" + payload, da=b"\xff" * 6),
                                  decrypted=True)
        self.assertEqual(len(out), 1)
        # Plaintext injected with the AP's address is not marked: dropped,
        # unicast and group alike.
        self.assertEqual(self.bridge.receive(self.ap.data_frame(b"\x08\x00" + payload)), [])
        self.assertEqual(self.bridge.receive(self.ap.data_frame(b"\x08\x06" + payload,
                                                                da=b"\xff" * 6)), [])
        # Encrypted frames are the driver's job; the station drops them.
        self.assertEqual(self.bridge.receive(self.ap.data_frame(b"\x08\x00" + payload,
                                                                self.ap.tk)), [])
        # Data goes to the hardware in the clear, with encrypt on.
        out = self.bridge.call("E", ether(PEER, STA, 0x0800, payload))
        self.assertEqual(frames(out), [])
        self.assertEqual(hardware_frames(out)[0][:2], b"\x08\x01")
        self.assertEqual(hardware_frames(out)[0][24:], SNAP + b"\x08\x00" + payload)
        # The AP lost message 4 and repeats message 3 in the clear: message 4
        # goes out with encrypt off, so the AP can read it.
        out = self.ap.message3()
        self.assertEqual(hardware_frames(out), [])
        m4 = self.ap.sent_eapol(out)
        self.assertEqual(len(m4), 1)
        self.assertEqual(m4[0]["replay"], self.ap.replay)
        self.assertEqual([k for k, _ in out], ["F"])
        # Group rekey removes the old key by its own ID, then installs the new one.
        self.ap.replay += 1
        gtk = bytes(range(0x60, 0x70))
        data = key_wrap(self.ap.ptk[16:32], pad_key_data(gtk_kde(3, gtk)))
        group1 = eapol_key(INFO_V2 | ACK | MIC | SECURE | ENCRYPTED, self.ap.replay, data=data,
                           kck=self.ap.ptk[:16])
        out = self.bridge.receive(self.ap.eapol(group1))
        keys = [d for k, d in out if k == "K"]
        self.assertEqual(keys, [bytes([0, 1]), bytes([0, 3]) + gtk])
        self.assertEqual(frames(out), [])
        self.assertEqual(hardware_frames(out)[0][1], 0x01)
        self.ap.gtk, self.ap.gtk_id = gtk, 3
        # A PTK rekey carrying the same GTK installs the new pairwise key
        # only. The group key stays in the hardware with its counter.
        out = self.ap.rekey(bytes(range(0x10, 0x30)), hardware=True)
        keys = [d for k, d in out if k == "K"]
        self.assertEqual(keys, [bytes([1, 0]) + self.ap.tk])
        # A rekey with a new GTK installs it.
        new_gtk = bytes(range(0x90, 0xA0))
        self.ap.gtk, self.ap.gtk_id = new_gtk, 1
        out = self.ap.rekey(bytes(range(0x20, 0x40)), hardware=True)
        keys = [d for k, d in out if k == "K"]
        self.assertEqual(keys, [bytes([1, 0]) + self.ap.tk, bytes([0, 3]),
                                bytes([0, 1]) + new_gtk])
        out = self.bridge.call("D")
        keys = [d for k, d in out if k == "K"]
        self.assertEqual(keys, [bytes([1, 0]), bytes([0, 1])])

    def test_ptk_rekey_keeps_group_counter(self):
        self.bridge.connect(SSID, PASS)
        self.ap.associate()
        self.assertIsNotNone(self.ap.handshake())
        arp = bytes(28)

        def broadcast(pn):
            self.ap.group_pn = pn - 1
            return self.ap.data_frame(b"\x08\x06" + arp, self.ap.gtk, da=b"\xff" * 6,
                                      group_key=True)

        seen = broadcast(50)
        self.assertEqual(len(self.bridge.receive(seen)), 1)
        # Message 3 of the rekey carries the same GTK with an RSC of 5.
        # Only the new pairwise key is installed; the group counter stays.
        out = self.ap.rekey(bytes(range(0x10, 0x30)))
        keys = [d for k, d in out if k == "K"]
        self.assertEqual(keys, [bytes([1, 0]) + self.ap.tk])
        self.assertEqual(self.bridge.receive(seen), [])
        self.assertEqual(len(self.bridge.receive(broadcast(51))), 1)
        ip = bytes(20)
        out = self.bridge.receive(self.ap.data_frame(b"\x08\x00" + ip, self.ap.tk))
        self.assertEqual(out, [("P", ether(STA, PEER, 0x0800, ip))])

        # A rekey with a new GTK removes the old one by its ID and installs
        # the new one with the RSC from message 3.
        self.ap.gtk, self.ap.gtk_id = bytes(range(0x70, 0x80)), 2
        out = self.ap.rekey(bytes(range(0x20, 0x40)))
        keys = [d for k, d in out if k == "K"]
        self.assertEqual(keys, [bytes([1, 0]) + self.ap.tk, bytes([0, 1]),
                                bytes([0, 2]) + self.ap.gtk])
        self.assertEqual(self.bridge.receive(broadcast(5)), [])
        self.assertEqual(len(self.bridge.receive(broadcast(6))), 1)

    def test_deauth_during_handshake(self):
        self.bridge.connect(SSID, "not the passphrase")
        self.ap.associate()
        self.assertIsNone(self.ap.handshake())
        out = self.bridge.receive(mgmt(0xC0, b"\x0f\x00"))
        self.assertEqual(frames(out), [])
        self.assertEqual(self.bridge.state(), WAITING)

    def test_message3_rsn_mismatch(self):
        self.bridge.connect(SSID, PASS)
        self.ap.associate()
        m2 = self.ap.message1()[0]
        self.ap.ptk = ptk(self.ap.pmk, AP, STA, self.ap.anonce, m2["nonce"])
        other = RSN_WPA2[:-2] + b"\x00\x00"
        out = self.ap.message3(rsn=other)
        sent = frames(out)
        self.assertEqual(len(sent), 1)
        self.assertEqual(sent[0][0], 0xC0)
        self.assertEqual(sent[0][24:26], b"\x11\x00")
        self.assertNotIn("K", [k for k, _ in out])

    def test_message3_without_message1(self):
        self.bridge.connect(SSID, PASS)
        self.ap.associate()
        self.ap.ptk = bytes(48)
        self.assertEqual(self.ap.message3(), [])

    def test_auth_retries(self):
        self.bridge.connect(SSID, PASS)
        self.ap.scan_until_auth()
        retries = 0
        for _ in range(3):
            out = self.bridge.tick(300)
            retries += len([f for f in frames(out) if f[0] == 0xB0])
        self.assertEqual(retries, 2)
        self.assertEqual(self.bridge.state(), WAITING)
        # Rejected with status 17 on the next attempt.
        self.bridge.tick(2000)
        self.ap.scan_until_auth()
        self.bridge.receive(mgmt(0xB0, b"\0\0\2\0\x11\0"))
        self.assertEqual(self.bridge.state(), WAITING)


class Networks(unittest.TestCase):
    def setUp(self):
        self.bridge = Bridge()

    def tearDown(self):
        self.bridge.close()

    def test_wpa3_without_protection_is_unsupported(self):
        sae = bytes([48, 20, 1, 0, 0, 0x0F, 0xAC, 4, 1, 0, 0, 0x0F, 0xAC, 4,
                     1, 0, 0, 0x0F, 0xAC, 8, 0, 0])
        self.bridge.connect(SSID, PASS)
        out = []
        for _ in range(20):
            if self.bridge.channel == CHANNEL:
                self.bridge.receive(beacon(sae))
            out += self.bridge.tick(130)
        self.assertEqual(events(out), [(UNSUPPORTED, 2)])
        self.assertEqual(frames(out), [])

    def test_not_found_gives_up(self):
        self.bridge.connect(SSID, PASS)
        out = []
        for _ in range(2000):
            out += self.bridge.tick(130)
            if self.bridge.state() == IDLE:
                break
        self.assertEqual(events(out), [(NOT_FOUND, 0)])

    def test_scan_reports_networks(self):
        out = self.bridge.call("S")
        self.assertEqual(out[-1], ("B", b"\1"))
        seen = []
        for _ in range(20):
            channel = self.bridge.channel
            if channel in (1, 6, 11):
                ssid = b"net%d" % channel
                bssid = bytes([2, 0, 0, 0, 0, channel])
                self.bridge.receive(beacon(ssid=ssid, channel=channel, bssid=bssid), channel=channel)
                seen.append(channel)
            out = self.bridge.tick(120)
            if events(out):
                break
        self.assertEqual(events(out), [(SCAN_DONE, 3)])
        self.assertEqual(self.bridge.state(), IDLE)

    def test_active_probe(self):
        self.bridge.close()
        self.bridge = Bridge(active=True)
        self.bridge.connect(SSID, PASS)
        out = self.bridge.tick(1)
        probe = frames(out)
        self.assertEqual(len(probe), 1)
        self.assertEqual(probe[0][0], 0x40)
        self.assertEqual(elements(probe[0][24:])[0], SSID)

    def test_open_network(self):
        self.bridge.connect(SSID, "")
        for _ in range(200):
            if self.bridge.channel == CHANNEL:
                self.bridge.receive(beacon(rsn=b"", privacy=False))
            out = self.bridge.tick(130)
            if frames(out):
                break
        self.bridge.receive(mgmt(0xB0, b"\0\0\2\0\0\0"))
        out = self.bridge.receive(mgmt(0x10, struct.pack("<HHH", 0x0001, 0, 0xC001)))
        self.assertEqual(events(out), [(CONNECTED, 0)])
        out = self.bridge.receive(bytes([0x08, 0x02, 0, 0]) + STA + AP + PEER + b"\0\0" + SNAP +
                                  b"\x08\x00" + bytes(20))
        self.assertEqual(out, [("P", ether(STA, PEER, 0x0800, bytes(20)))])
        out = self.bridge.receive(bytes([0x08, 0x02, 0, 0]) + b"\xff" * 6 + AP + PEER + b"\0\0" +
                                  SNAP + b"\x08\x06" + bytes(28))
        self.assertEqual(out, [("P", ether(b"\xff" * 6, PEER, 0x0806, bytes(28)))])
        # A network with privacy but no RSN element is WEP or WPA1.
        self.bridge.call("D")
        self.bridge.connect(SSID, "")
        out = []
        for _ in range(20):
            if self.bridge.channel == CHANNEL:
                self.bridge.receive(beacon(rsn=b"", privacy=True))
            out += self.bridge.tick(130)
        self.assertEqual(events(out), [(UNSUPPORTED, 1)])


class Primitives(unittest.TestCase):
    """The authenticator's own primitives against published vectors."""

    def test_aes(self):
        aes = AES128(bytes.fromhex("000102030405060708090a0b0c0d0e0f"))
        self.assertEqual(aes.encrypt(bytes.fromhex("00112233445566778899aabbccddeeff")).hex(),
                         "69c4e0d86a7b0430d8cdb78070b4c55a")
        try:
            from cryptography.hazmat.primitives.ciphers import Cipher, algorithms, modes
        except ImportError:
            return
        key = bytes(range(16, 32))
        block = bytes(range(100, 116))
        encryptor = Cipher(algorithms.AES(key), modes.ECB()).encryptor()
        self.assertEqual(AES128(key).encrypt(block), encryptor.update(block))

    def test_key_wrap(self):
        self.assertEqual(key_wrap(bytes.fromhex("000102030405060708090a0b0c0d0e0f"),
                                  bytes.fromhex("00112233445566778899aabbccddeeff")).hex(),
                         "1fa68b0a8112b447aef34bd8fb5a7b829d3e862371d2cfe5")

    def test_ccmp_annex(self):
        header = bytes.fromhex("0808c32c0fd2e128a57c5030f1844408abaea5b8fcba8033")
        plain = bytes.fromhex("f8ba1a55d02f85ae967bb62fb6cda8eb7e78a050")
        tk = bytes.fromhex("c97c1f67ce371185514a8a19f2bdd52f")
        frame = ccmp_encrypt(tk, header, plain, 0xB5039776E70C)
        self.assertEqual(frame[24:].hex(), "0ce70020769703b5f3d0a2fe9a3dbf2342a643e43246e80c"
                                           "3c04d0197845ce0b16f97623")

    def test_psk(self):
        self.assertEqual(pmk("password", b"IEEE").hex(),
                         "f42c6fc52df0ebef9ebb4b90b38a5f902e83fe1b135a70e23aed762e9710a12e")


if __name__ == "__main__":
    unittest.main(verbosity=0)
